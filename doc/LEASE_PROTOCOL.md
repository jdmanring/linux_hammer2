# The lease protocol

Two to eight computers can each keep a master copy of one PFS. Only one of them
may write at a time, and the right to write is the lease. This page is the
specification of the lease as the driver has it: every rule, the function that
carries it out, and the test that reads it. It is written for whoever changes
`hammer2_lease_*()` or has to judge whether two writers are possible.

The reasons, the alternatives that were turned down and the history are in
[LEASE_PROTOCOL_DESIGN.md](LEASE_PROTOCOL_DESIGN.md). Where the two disagree
about what the driver does, this page is right. To run a cluster, read
[the user guide](USER_GUIDE.md#a-cluster-across-hosts).

| question | section |
|---|---|
| What is promised, and under which conditions? | [1](#1-what-is-promised) |
| What is on the disk? | [2](#2-the-record) |
| Who votes, and who counts as a member? | [3](#3-members) |
| How does a computer become the writer? | [5](#5-the-election) |
| When is a lost writer stopped? | [6](#6-time) |
| What does an `fsync` wait for? | [7](#7-the-holder) |
| What does a reader on another computer see? | [8](#8-the-replica) |
| What happens to writes nobody acknowledged? | [9](#9-a-new-term) |
| Which error does a program get? | [11](#11-what-a-program-is-told) |
| How does a member leave, or get replaced? | [12](#12-adding-leaving-and-replacing) |
| What is not covered? | [14](#14-limits) |
| Which test reads which rule? | [15](#15-the-tests) |

Words used throughout:

- A **member** is a PFS of type MASTER on one computer whose volume has a row for
  another master of the same cluster. A cluster has `n` members, and a majority
  is `n / 2 + 1`, rounded down before the one is added.
- A **term** is one period of one writer. It has a number, and numbers only grow.
- The **holder** is the member that was elected for the present term. It is the
  one mounted read-write. Every other mounted member is a **replica**.
- A **cut** is the transaction id of a snapshot of the holder that a replica has
  copied and compared.
- `L` is the length of the lease: the module parameter `remote_timeout_ms`, 10
  seconds unless it is changed.
- `W` is how long a voter keeps a promise: `L` made longer by what two clocks may
  differ, and one clock tick.

## 1. What is promised

1. At any moment at most one member accepts reads and writes as the holder.
2. No member votes for two candidates in one term, a crash in between included.
3. Data whose `fsync` or `syncfs` returned 0 on the holder is on the disks of a
   majority, the holder's among them. It is in the tree of every later holder.
4. A former holder ends with the tree of the new one. Files it wrote that no
   majority had are removed by its first copy in the new term.

These hold on five conditions:

- The clocks of two members run at rates within 0.05 % of each other. Their
  absolute times do not matter, and a suspend counts as time.
- A disk keeps what it reported as flushed, and it never goes back to an older
  state. A member restored from an old image breaks this (section 14).
- All members run the same version of the module, with the same
  `remote_timeout_ms`.
- The rows on all members describe the same set of members. The driver compares
  the count and cannot compare the names (section 14).
- The links use TLS with a key that is bound to the cluster. Only a debug build
  can be told to take a link without TLS (`lease_plaintext`).

## 2. The record

Each row that names the cluster in the volume header (`copyinfo[]`,
`hammer2_volconf_t`) carries the same record, in bytes DragonFly reserves and
ignores:

| field | meaning | who writes it |
|---|---|---|
| `lease_term` | the highest term this member has voted for or learned of | a vote, or a higher term seen |
| `lease_data_term` | the term this member's tree belongs to | an election won; a pass that verified |
| `lease_flags`, `HELD` | this member wrote in `lease_data_term` | an election won sets it, a pass that verified clears it |
| `lease_flags`, `RELEASED` | held, and a majority has the same tree | a planned handover sets it, an election won or a pass that verified clears it |
| `lease_cut` | the last cut this member verified | a pass that verified; a release; an election, when a released member of the same tree recorded a higher cut (`hammer2_lease_cut_raise()`); the first row of a PFS that has files (1, see below) |

`hammer2_lease_read_locked()` reads the record as the highest term, and the
highest data term, flag and cut, over the cluster's rows, so a write that was cut
between two rows does no harm. It compares the rows of one member, so it has no
need of the last two rules below. Every write of it is under the lock of the volume data.

The **level** is what two members are compared by. `hammer2_lease_cmp()` compares,
in this order:

1. the higher `lease_data_term`;
2. held before not held, where a released record counts as not held;
3. the higher `lease_cut`;
4. two members that both had files before the first term (see below) lead each
   other;
5. at the same cut other than zero, neither leads;
6. at no cut, the lower `pfs_fsid` leads.

A cut of 1 beside data term 0 means that the member had files before the cluster
had a holder (`HAMMER2_LEASE_CUT_OWN`). Such a member leads every blank one. Two
of them lead each other, so neither is elected and neither is copied, and the
kernel log of each says that no pass replaces its files. The operator decides:
the files of one are copied elsewhere, and its PFS is made anew, empty.

## 3. Members

`hammer2_lease_nmembers()` counts this member and the rows of type MASTER that
name the cluster. A disabled row still counts if it holds a term: switching a row
off ends the service of that member and does not make a majority smaller.

A member is known by the `pfs_fsid` its link announces. It has one vote, one
renewal and one acknowledgment, over however many links it is reached. When the
same member registers over a second link, the older link is ended
(`hammer2_remote_twice()`). A member that was made anew announces another
`pfs_fsid` under the same key. It takes the place its key had, both for renewals
(`hammer2_lease_slot_locked()`) and for acknowledgments
(`hammer2_lease_ack_of()`).

A PFS of type SLAVE beside two or more masters is a follower
(`hammer2_lease_follower()`). It copies the holder and votes, renews and
acknowledges nothing.

## 4. The messages

| message | from, to | what it asks | answer |
|---|---|---|---|
| `LEASEREC`, form 0 | any member | the record | the record |
| `LEASEREC`, form 1 | a candidate | the record, and whether a later term would be granted now | `OK`, or why not |
| `LEASEREC`, form 2 | a replica or a SLAVE | the record, and whether the member holds its term now | `OK`, or `STALE` |
| `LEASETERM` | a candidate | a vote for the term in `key_beg` | `OK`, or why not |
| `VERIFIED` | a replica, to the holder | credit for the cut in its record | `OK`, or `STALE` |
| `HINT` | the holder | one more pass, soon | not waited for |
| `PING` with a record | a replica, to the holder | a renewal | the term, serving or refusing, `L`, a token |
| the end of a snapshot request | the holder | | the term it holds and the cut it was elected at, 0 for none |

`hammer2_remote_lease()` serves the first six under the mount lock. It refuses a
request before it looks at it unless the link bound the cluster by its key, the
volume has an enabled MASTER row for the cluster, the link announces a MASTER of
it, and the record sent names the same cluster. A SLAVE may ask form 2 and
nothing else.

Form 1 and `LEASETERM` also carry how many members the candidate counts and its
`L`. A voter that counts another number, or has another `L`, refuses.

If a PFS on the same disk is frozen, the answer is `BUSY`, nothing is written, and
the candidate reads it as no answer.

## 5. The election

A mount for writing, or a remount from read-only to read-write, asks for the
term (`hammer2_lease_elect()`). One attempt is `hammer2_lease_elect_once()`:

1. Count the members. Refuse if this PFS has two masters on this computer.
2. Ask every other member for its record and whether it would vote now (form 1).
   The mount lock is not held while asking.
3. Stop if fewer than a majority answered, if another member's level leads, or if
   fewer than a majority would vote. No term has moved so far.
4. Take one more than the highest term seen. Publish it as the term this PFS is
   being elected to, stop renewing any other holder, and vote for it:
   `hammer2_lease_grant()` writes the term in the rows and commits the volume.
5. Ask the members that answered for their votes (`LEASETERM`). Each commits the
   term to its own disk before it answers.
6. Stop if the votes are not a majority.
7. Put this member's own tree back to its last verified state
   (`hammer2_lease_rollback()`, section 9). If that used more than half of `L`,
   ask for the votes of the same term again.
8. Stop if the number of members changed meanwhile.
9. Write the record as held in the new term and commit it.
10. Raise the transaction id above everything in the tree, count each vote as a
    renewal made when the vote was asked for, let go of the former source, and
    allow writes.

Every stop takes back the term that was published in memory, and the mount or
remount is refused. What the rows have learned stays: the terms of the members
that answered (step 2), and this member's vote for itself (step 4).

A voter decides in this order (`hammer2_remote_lease()`, `hammer2_lease_grant()`):

1. A term above 32 bits is refused.
2. A holder inside its own lease refuses every later term.
3. A member whose level leads the candidate's refuses.
4. A vote already given to this candidate for this term is given again, if the
   rows still name the term and the promise is from a vote and not from a
   renewal (`hammer2_lease_regrant()`).
5. A term that is not above the one in the rows is refused, and so is one more
   than 65,536 above it.
6. A promise to another member that has not run out refuses.
7. The term is written and committed. If the commit fails there is no vote.
8. The vote becomes a promise to this candidate for `W`.

A term that was asked for and not won stays in the rows of those that voted for
it. Such a member would copy nothing from the holder of the lower term, so it
steps down to the holder's term once the holder says that it serves
(`hammer2_lease_follow()`). That is allowed only when its own promises to others
have run out, it has voted for nobody since it asked, and its own tree is not
from a later term. The holder's answer shows that nobody won the later term: it
serves only while enough renewals are fresh, and each of them is a promise to
vote for no other.

With two members a term that is merely seen raises the member that sees it, to
one below it if nobody is known to have won it (`hammer2_lease_promise()`). Among
three or more a question raises nothing, and neither does a request that was
refused for a promise or a level.

If a promise stands in the way, the election waits it out. It asks again every
half second for `W`, lengthened once more by the bound on the clock rates, since
the promise was made on another clock. If the answer is still the same then, the
mount fails. A signal ends the wait.

## 6. Time

The holder may serve until `L` after the newest moment at which enough others to
make a majority with it were known to support it. A voter votes for no other until `W` after
it last supported the holder. `W` is longer than `L` by the clock rates' bound, so
the old holder has stopped before a new one can have a majority.

1. A replica sends a renewal every quarter of `L` (`hammer2_lease_renew_work()`).
2. The holder's answer carries a token, the moment the renewal arrived
   (`hammer2_lease_renew_serve()`). A holder past its bound, or whose disk failed,
   answers that it refuses.
3. When the answer arrives, the replica starts a new promise of `W` to the holder
   (`hammer2_lease_renew_pong()`), and brings the token back in its next renewal.
   The first token of a term is brought back at once.
4. Only a token that comes back counts for the holder, and it counts from the
   moment it names. By then the replica had the answer, so its promise began no
   earlier than that moment.
5. The holder's bound is `L` after the oldest of the newest moments it needs
   (`hammer2_lease_until_locked()`). The bound never moves back.

A vote counts as a renewal at the moment it was asked for.

Each test of the bound compares a clock with it. No rule waits for a timer, which
can only be late. The clock is the one that goes on while the computer is
suspended (`hammer2_lease_now()`).

A promise names the member it was made to, and it is kept in memory for each
cluster on each device. An answer for an older term never replaces a promise for
a later one. Since a crash forgets promises, opening a device counts as a promise
to nobody for `W` (`hammer2_lease_setup()`). With two members it counts only if
the disk names a term. The promise also ends when the member it was made to shows
a released record (`hammer2_lease_promise_end()`).

A holder whose disk fails ends its own bound at once
(`hammer2_lease_dev_error()`). The mark of a failed disk is one for the whole
module, so a host that holds two clusters ends both terms.

## 7. The holder

The holder reads and writes its own disk. It has no source and its copy thread
takes no pass.

An `fsync`, `fdatasync` or `syncfs` commits on the holder's disk first and then
waits for the acknowledgment of the others a majority takes
(`hammer2_lease_ack_wait()`):

- Each commit has a ticket, a number that grows. A snapshot taken for a replica
  remembers the last ticket that was committed when it was taken.
- A replica's `VERIFIED` gives that replica the ticket of the snapshot it copied
  (`hammer2_lease_credit()`). It counts only in the holder's present term and only
  for a snapshot that this link asked for.
- The `fsync` returns 0 when enough members have its ticket or a later one. It
  also returns 0 when as many have verified, in this term, a tree equal to the
  one that is there now: a commit that changed nothing needs no new copy.
- After `lease_ack_ms`, 30 seconds unless changed, it answers `ETIMEDOUT`. The
  data is on the holder's disk and may still reach the others.

The holder asks each replica for a pass when the first `fsync` needs one
(`hammer2_lease_hint()`), so the wait is one pass and not the thread's poll of 5
seconds.

How many others are needed is fixed by the members at the election. A row added in
the term raises it (`hammer2_lease_need_raise()`), and a row deleted lowers it
only with the next term.

The holder refuses a write with `ENOSPC` when its own disk or too many of the
others' have no room for it. Each `VERIFIED` says how much room that member has,
and `hammer2_lease_enospace()` lowers the room that the holder's own test sees to
what a majority has. Until enough members have said so, the holder's own room
counts.

## 8. The replica

A replica is read-only to programs. Its device is open for writing all the same,
since the copy and the votes write to it.

**Its source.** Among three or more members a replica copies only the member that
answers that it holds the term (form 2), in a term no older than its own tree's.
With two members it registers the other one unless its own level leads it, and it
copies only while that one holds a term. While it has no source it asks every
link again at each poll (`hammer2_lease_reregister()`).

**A pass** (`hammer2_sync_pass_snap()`) asks the holder for a snapshot. The
answer says which term the holder held as it took it. An answer with no term, or
with one below the replica's rows, ends the pass with nothing copied. Before the
pass changes anything, the replica takes a snapshot of its own tree, the
**target**. The pass compares and copies until one round finds nothing to do.
Then, in this order:

1. delete the target;
2. write the level (term, not held, cut) in the rows, unless the term in them has
   moved or this member was elected meanwhile (`hammer2_lease_record_level()`);
3. take the target for the next pass;
4. commit the volume, which puts the copy, the level and the new target on the disk
   together;
5. send `VERIFIED`.

If step 1 or 4 fails, the later ones are not done. Step 2 withholds the
acknowledgment when the term has moved. A target that cannot be taken in step 3 is
taken as the next pass begins. So a cut on the disk is never beside an
older target, and nothing is acknowledged that the disk does not have.

**Its reads.** After a pass that verified, a replica reads its own disk
(`hammer2_own_enter()`). While a pass runs, a read that memory cannot answer goes
to the holder. If the link is gone such a read fails, so a replica does not
answer from its own disk for ever. Before the acknowledgment leaves, the pass
marks everything in memory as old (`cache_gen`), and each name and inode is read
again at its next use. So a file whose `fsync` has returned on the holder is seen
by the next `open` or `stat` on each member that acknowledged it.

What was not synced on the holder may be seen late, or during a pass and then not
again.

## 9. A new term

**The new holder's tree.** A member may have been elected in the middle of a pass.
Its tree then holds part of a snapshot that it never verified. The target is its
last verified state, and `hammer2_sync_pass_p3()` puts the tree back to it before
the record is written as held. If there is no target, no pass was under way. If the
tree cannot be put back within `lease_p3_ms`, 60 seconds, the mount is refused
with `EBUSY`.

Its transaction ids then start above its cut and above everything in its tree, so
it never uses an id that stands for other data elsewhere. What was in memory is
dropped or read again (`hammer2_lease_refresh()`).

**Everybody else's tree.** The former holder may have writes that no majority
acknowledged, and a replica may have part of an unfinished pass. So the first
pass in a new term trusts no equal transaction id at or above `C`, the cut the
new holder was elected at:

- Two members: this is done by a member whose own record says held. It asks the
  new holder for `C` first, and without an answer from a holder of a later term it
  runs no pass.
- Three or more, and every follower: every member does it, and `C` comes with the
  snapshot.

In that pass every inode is compared, everything at or above `C` counts as
different, and nothing the source lacks is kept. If a member missed a whole term,
or `C` is not known to it, the blocks are compared by content.

The old holder's processes do not matter to this: what they still write gets ids
above `C` and is replaced.

## 10. Handing over

A holder that is remounted read-only lets its term go (`hammer2_lease_release()`).
It commits, and compares its tree with the ones the others last verified. If
enough of them for a majority hold the same tree, it writes the record as
released, with the latest of their cuts. The next candidate that holds this tree
can then be elected at once, without waiting for `W`.

If too few hold the same tree, the record stays held, and only this member can be
elected until the others have caught up. The kernel log says which it was.

Each replica copies a snapshot of its own, so two that hold one tree may have
different cuts. The member that let go remembers which ones had its tree and says
so to a candidate that asks (`hammer2_lease_asker_level()`).

An unmount releases nothing. The former holder then has to answer, or a majority
of the others has to be left, before somebody is elected.

## 11. What a program is told

| where | call | answer |
|---|---|---|
| holder | `fsync`, `syncfs` | 0 once a majority has the data; `ETIMEDOUT` after `lease_ack_ms`; `EINTR` when a signal ends the wait; `EIO` once the term is lost |
| holder past its bound | `open`, `read`, `write`, `mmap`, a listing, every change | `EIO`; a page fault gets `SIGBUS` |
| the same | `stat`, and the name lookup before it | still answers, from its own tree |
| the same | a remount | `EROFS`. Only an unmount ends this state |
| replica | every change | `EROFS` |
| replica | a read that memory cannot answer, with no source | `ENOTCONN` |
| a mount or remount for writing | another member leads, or a member refused | `EROFS` |
| the same | no majority answered | `ENOTCONN` |
| the same | a promise still holds after the wait | `EAGAIN` |
| the same | a signal during the wait | `EINTR` |
| the same | another election of this PFS, two masters on this computer, or a tree not put back in `lease_p3_ms` | `EBUSY` |
| the same | a tree whose way back met an error | `EIO` |
| the same | the disk failed | `EIO` |

`EIO` from a lost term is recorded, so every open file is told once more at its
next `fsync`. `ETIMEDOUT` is not recorded.

## 12. Adding, leaving and replacing

The rows are written by the operator, one computer at a time, and the
[user guide](USER_GUIDE.md) has the steps. The driver checks what it can:

- The last row of a cluster with a term is not deleted, and its last MASTER row is
  not turned into another type except `NONE` (`EBUSY`). The term would be lost
  with it.
- `NONE` is how a member leaves. From then on it answers no other member, and it
  is a cluster of one. A MASTER row for that cluster is refused to it while its rows
  keep the term (`hammer2_lease_left_locked()`). The PFS has to be deleted before the
  rows; the driver does not check that it was.
- The holder cannot leave while it holds the term.
- The first MASTER row is refused while the PFS is mounted read-write without a
  lease, since that mount would be a second writer.
- A row that is added takes the record of the cluster's other rows. What the
  calling program sent for it is ignored.
- A new PFS of a cluster is refused while the volume has rows with a term for it.

One member is added or removed at a time, and the next change waits until the new
member's log says that it holds the tree of the term whole. The driver does not
enforce this order. Section 14 says what it protects.

## 13. Locks

- `hammer2_mntlk`, the mount lock, covers the election's decisions, every vote,
  the release, the rows' effect on the members, and the start of a pass.
- It is never held while another host is asked. Two hosts that ask each other
  while each holds its own lock would wait until both time out.
- A thread that an unmount waits for only tries the lock.
- The thread that reads the link takes no sleeping lock that an unmount holds. So
  a renewal is answered from a small structure of its own, `struct
  hammer2_lease_clock`, which is found under RCU and has a spinlock.
- After every wait the election finds its PFS again by a ticket, since the PFS may
  have been unmounted.

## 14. Limits

- **A member restored from an old image.** If the image is from a time when that
  member held the last term, its record leads. The others then copy its older
  tree over data they acknowledged. Nothing on the disks tells this from a holder
  that lost its power. Take such a member out and add it blank.
- **Rows that agree in number and differ in names.** Two majorities can then exist
  that share no member, and with them two holders. A member replaced while the
  cluster serves passes through such a state, because the rows count the members
  and name none. Only the order of the steps in the user guide avoids it. The cure
  is a list of members in the term, and a change of the list that a majority of the
  old and of the new list grants (`DEFER` at `hammer2_lease_members_locked()`).
- **A virtual machine that its host paused.** Its clock does not count the pause.
  When it goes on it may serve for the rest of its lease beside a new holder.
- **A page already mapped** in a process on a stopped holder stays readable until
  the process unmaps it.
- **Names and attributes** on a stopped holder are those of its own tree.
- **Two writers at once**, and an `fsync` that waits for one computer only, are not
  built.
- **Mixed versions** are not supported. Unmount the cluster on every host, change
  the module, and mount.

## 15. The tests

A rule is tested by a cell of `cluster-wire.sh` (two hosts, `H2_LEASE=<cell>`) or
`cluster-three.sh` (three to eight, `H2_THREE=<cell>`). The cells and their
controls, each a driver with one rule taken out, are described in
[README.harnesses.md](README.harnesses.md#the-cells-of-h2_lease).

| rule | cells |
|---|---|
| a term is on the disk before the vote is answered (5) | `script/ioctl-remote.sh` with `H2_LEASE_CUT=1`; `elcut` |
| a majority elects, and no fewer (5) | `down`, `nolink`, `elcut` with `alone`; `minority`, `many` |
| the level decides (2, 5) | `elect`, `healthy` with `behind`; `lost`, `quorum`, `vote`, `form` |
| no term moves before a majority would vote (5) | `handover`, `nobody` |
| the holder stops at its bound (6) | `lapse`, `outage`; `minority`, `suspend` |
| a voter keeps its promise for `W` (6) | `wait` |
| an `fsync` waits for a majority's disks (7) | `copy`, `ackcut`, `clientcut`; `lost`, `many` |
| a commit with no change needs no new copy (7) | `idle`, `ackidle`, `rootattr` |
| the others' room counts (7) | `full` |
| a replica copies the holder alone (8) | `replica`, `copy`; `slave`, `replace` |
| the order at the end of a pass (8) | `pruneraise`, `promote` with `level` |
| a reader sees what was synced (8) | `healthy` with `shared`; `stale` |
| a new holder puts its tree back (9) | `promote`; `midpass` |
| a former holder's stray writes go (9) | `demote`, `stale`; `missed` |
| a planned handover needs no wait (10) | `healthy`; `handover` |
| a failed disk ends the term (6) | `mediaerr` |
| leaving and replacing (12) | `member`, `leave`, `replace` |
| several clusters on the same hosts (13) | `two` |

The rules for three and more members were also run in a model, before the code:
random delays, crashes and lost links, asking after each step whether there are
two writers or a lost acknowledged write. What it found and what it did not reach
is in `doc/history/verification-record.md`. The model is not the code.

# The lease: one writer among several computers

When several computers each keep a master copy of one PFS, only one of them may
write at a time. The right to write is the lease. The others vote for its
holder, copy what it writes, and refuse a holder they have not heard from. This
page specifies how the lease is given, kept, lost and handed over. It is written
for whoever changes `hammer2_lease_*()` or reviews whether two writers are
possible.

**What is built.** All of it for up to eight masters; two to five and eight
have been run. The member mounted read-write is the holder.

**A replica.** A member mounted read-only is a replica. An `fsync` on the
holder returns when a majority of the masters, itself counted, has the data.
A holder that loses its majority for 10 seconds answers `EIO` to reads and
writes until it is unmounted. The roles change by remounting.

**What is not built.** Two writers at once, an fsync that waits for one computer
only, and a daemon for everyday use. Until 1.1.0 all of this is a development
surface.

To run one, read [the user guide](USER_GUIDE.md#a-cluster-across-hosts). The
rules as they are built, without the argument, are in
[LEASE_PROTOCOL.md](LEASE_PROTOCOL.md): read that first.

| question | section |
|---|---|
| Which decisions were taken, and what was the other choice? | [The rulings](#the-rulings) |
| Who can be elected, and what makes a computer lose the vote? | [3. Who may be elected](#3-who-may-be-elected) |
| Where does the disk keep the term? | [2. Where the term is recorded](#2-where-the-term-is-recorded) |
| What does an `fsync` wait for, and what does it answer when that does not come? | sections [6](#6-what-an-fsync-on-the-holder-waits-for) and [9](#9-what-each-mount-answers-when-it-cannot-write) |
| How long until a lost writer is stopped, and another may take over? | [8. The lease's time](#8-the-leases-time) |
| What happens when the link breaks, a computer dies, or an old writer returns? | [13. The failure matrix](#13-the-failure-matrix-under-the-lease), a heading for each |
| What becomes of data the lost writer had not passed on? | sections [7](#7-demotion-and-ordering-across-a-term) and [11](#11-what-a-promoted-replicas-element-holds) |
| What changes with three or more masters? | [17. Three members](#17-three-members-on-one-message-interface) |
| Which version built which part? | [16. The build order](#16-32-and-4-re-cut-against-the-leans) |

## How to read this note

It was written on 2026-12-07, before the code, as an argument: each section says
what is needed, what the driver did then, which ways there are, which one is
preferred (its "lean") and what had to be read first. **Every lean was then taken
as the ruling**; the table below lists them. What was built is told in the
paragraphs that begin "As built", under headings that end "as built", and in the
section "As built" at the end. Where the argument and an as-built paragraph
disagree, the as-built paragraph is what the driver does. Later changes are told
where they apply: 1.0.176 (a suspended holder), 1.0.178 (a full replica), 1.0.182
(what a member keeps in memory, and who counts as a member).

Words: a **term** is one period of one holder, and has a number that only grows.
The **cut** is the last commit of the holder that a replica has verified. The
**level** of a member is what an election compares: the term its data is from,
whether it held that term, and its cut. "The archive" is an unpublished plan
that set the obligations; each is quoted where it matters. Where a section
leaves something to "the checkpoint", the table is its answer. "The cluster note" is
[CLUSTER_PROTOCOL_DESIGN.md](CLUSTER_PROTOCOL_DESIGN.md), whose decision A asks
for this design.

The note was reviewed three times on that day. Two properties it relied on had
no test then and have one now: that the first pass after a change of holder
reaches a block the old one wrote late (section 7; the `demote` cell at 1.0.166
and the `stale` cell at 1.0.174), and what an acknowledged `fsync` costs (section
1; [PERFORMANCE.md](PERFORMANCE.md)).

Line citations are at `77951990`; sections 2, 3, 6 and 7 were read at `435d332b`
and their citations moved to it.

<!-- citations at 77951990 -->

## The rulings

| section | question | ruled | the alternative kept |
|---|---|---|---|
| 1 | may a pruned pass acknowledge an `fsync` | yes, writing the replica's cut, after N8d's detection exists | acknowledge on unpruned passes only |
| 2 | where the term is recorded | the cluster's `copyinfo` rows, `reserved08` (a1), with section 12's three ioctl rules in the same commit | the PFS root inode's metadata |
| 3 | how the election compares members | `(data_term, held, cut)` in the term row; `update_tid` left unwritten | `update_tid` stamped on verification |
| 4 | how a mount becomes writable | a read-write mount asks for the term and waits for the grant | refused at mount, promoted by a userland remount |
| 4 | what a replica's frontend reaches | the holder's element alone | nothing |
| 4 | a replica's device under a read-only mount | opened read-write for the pass and the term, the VFS flag kept | a replica mounted read-write and held read-only inside the PFS (M2) |
| 5 | the replica's source | the term's holder, named, not a quorum focus | |
| 5 | free space | the holder's reserve reads a majority's least free space | the bound reports it |
| 6 | the acknowledgment's wake | a one-way hint from the holder, the poll behind it | |
| 7 | the carried inode sync on a demoted holder | left as it is; the demotion pass replaces what it writes | stopped by a marked carried line, the archive's form, if the stalled-writer cell shows a write the pass does not remove |
| 8 | the lease's time | renewal on the replica's ping, anchors on both sides, a voter's wait `W >= L(1+ρ)/(1-ρ)` | |
| 9 | `fsync` at the bound | `ETIMEDOUT`, unrecorded, while the term is held; `EIO`, recorded, once it is lost | `EIO` in both |
| 11 | a replica elected mid-pass | rolled back by a pass from its own target | refused until verified |
| 11 | the idle stamp's live pass | not run on a lease PFS | made exact |
| 12 | which links carry lease commands | only a link that bound the cluster by key (A1) | plaintext under the `.none` marker (A2) |
| 12 | replay protection | deferred in the security table, trigger "a lease command admitted on a link that did not bind its cluster by key" | built in 3.2.4 |
| 13 | the lease harness's form | `cluster-wire.sh H2_LEASE=<cell>`, which already carries the two guests, the relay, the keyed links and the log stream every cell reads | a new `script/cluster-lease.sh` |
| 14 | a SLAVE beside a lease cluster | in P8: the healthy cell with a SLAVE added, read through one handover; at stage 4, which has the host that is no member (section 13) | out of P8, with the slave's source rule stated |
| 17 | three members on one interface | one connection per peer (H3), ruled first as H1 and taken again at stage 4 ("The ruling, taken again") | a hub, inside the trust base (H1) |

## 1. What the pass costs, and what an acknowledged `fsync` would wait

### The archive's obligation

The archive's section 1: the acknowledgment latency
the pass implies, whether `fsync` signals the thread rather than waiting
out its sleep, and whether the signal asks for an unpruned pass, since
the 3.0b exit reads the unpruned pass's time on that assumption. If the
note drops the unpruned request, the inherited cost is up to K pruned
passes plus an unpruned one, and the exit is re-read on that figure.

### What the thread does now

- It sleeps 5 s between passes, `tsleep_word(..., "h2idle", hz * 5)`
  (`hammer2_synchro.c:1961`), and wakes early on a flag; the measured
  cadence is 5.12 s (the record, from 2026-10 on).
- The acknowledgment's wake is section 6's W1': a one-way hint from the
  holder that sets the flag, the 5 s poll behind it if the hint is lost.
- A pruned pass neither acknowledges nor stamps `update_tid`
  (`doc/SYNC_DESIGN.md:1479-1481`); that is the rule this section either
  keeps or replaces. Since 1.0.161 a lease replica's pruned verification
  acknowledges, choice (b) as built (`doc/SYNC_DESIGN.md:1548`).

### The figures on record

The pass that can acknowledge today is the unpruned one, its later
rounds narrowed by lever 1 (branch N).

| pass, one changed file | 100,000 files | 1,000,000 files | build |
|---|---|---|---|
| unpruned, lever 1 | 0.82 to 0.83 s | 11.3 s | `h2release-7.3tls`, 1.0.72 (`doc/PERFORMANCE.md`, CHANGELOG 1.0.60 to 1.0.72) |
| unpruned (`noprune` arm) | 25.6 to 26.2 s | not run | `h2debug-7.3tls`, N8b (record, 1.0.128 entry) |
| pruned, one change (`prune-one`) | 87 to 98 ms | not run | `h2debug-7.3tls`, N8b |
| pruned, 200 files spread (`prune-spread`) | 1.22 to 1.25 s | not run | `h2debug-7.3tls`, N8b |
| pruned, 8,000 of 100,000 changed (`prune-bulk`) | 20.0 to 20.4 s | not run | `h2debug-7.3tls`, N8b |
| unpruned, two full rounds (local elements, no C_N) | 1.67 to 1.70 s | 23.6 to 24.3 s | `h2release-7.3tls`, 7b.1 at `23b2cd7e` |
| one full round of the root walk | 0.84 to 0.85 s | 11.9 to 12.1 s | as above |
| pruned, one change | 11 ms | 11 to 13 ms | as above |
| carried | 2.45 to 2.47 s | 34.8 to 34.9 s | as above |

The two unpruned figures at 100,000 files differ thirtyfold across build
and harness (26 s on the debug build under `cluster-sync.sh`'s frozen
shape, 0.83 s on the release build at 1.0.72), so the pruned figures
above compare only with the debug row beside them. The release rows of
7b.1 (record, "Lever 2's rates on the release build, and the audit's
interval") read the walk's full round where 1.0.72 read it; two local
elements have no C_N, so their unpruned pass walks two full rounds,
where a replica, whose element is remote, narrows its second. What the pass costs is three walks of the root's inode index
(`doc/SYNC_DESIGN.md:565-570`); a pruned pass skips the subtrees the
last verified pass compared and nothing changed since.

The commit on the replica that section 6 adds (item 1: the pass's flush
does not write the replica's header) is an `fsync`'s commit. No figure
exists for the commit alone; the nearest is the write-and-`fsync`
median, 2.4 ms on the release build (`doc/PERFORMANCE.md`,
`latency.sh`), which includes a data write and is used below as an
estimate of the commit, not a reading of it.

### The latency an acknowledged `fsync` inherits

Under W1', from the holder's local commit to the majority's answer:

1. the hint's delivery, one message;
2. the pass running when the hint lands, if it was cut before the
   ticket, to its end: up to one pass;
3. the holder's snapshot, which is a PFS sync and a flush transaction on
   the holder (`hammer2_ioctl.c`, `hammer2_pfs_snapshot()`);
4. the pass itself;
5. the replica's commit, estimated at 2.4 ms (above);
6. `VERIFIED`, one message.

Items 2 and 4 dominate. With the archive's rule, both are unpruned:

| tree | worst (2 and 4 unpruned) | best (4 alone) |
|---|---|---|
| 100,000 files, release | about 1.7 s | about 0.83 s |
| 1,000,000 files, release | about 22.6 s | about 11.3 s |

No run reads either column as a latency. "Best" is the release
pass of the table above at that size; "worst" is twice it, items 2 and
4 each one such pass, an estimate with nothing measured behind the
doubling.

One more cost lands on the first `fsync` after a demotion with two
masters: the majority is both, so the new holder's acknowledgment waits
for the demoted holder's demotion pass (section 7), which is full,
unpruned and unnarrowed over the marked paths. No figure exists for it;
section 13's demotion cells read its duration.

A median `fsync` of ext4 on the same build, `h2release-7.3tls`, is 2.2 ms
(`doc/PERFORMANCE.md`, 2,248 us). An `fsync` that
returns in one to twenty seconds is the phase-2 promise kept at a cost
no interactive load accepts, which is what section 6's alternative (iv)
was written for.

### The choice this section puts to the checkpoint

**(a) Acknowledge on unpruned passes only** (the archive's rule). The
hint asks for an unpruned pass, the thread runs one for it, and the
latency is the table above. Safe on the proofs written today; slow in
proportion to the tree.

**(b) Acknowledge on a pruned pass under the lease.** The `fsync`'s own
chains are in subtrees flushed after the last verified generation, so a
pruned pass never skips them. Either they were flushed before that
generation was sampled, and are then in a snapshot the replica already
verified whole, or after it, and then their `mirror_tid` is above the
pass's prune threshold (`list->prune_tid = thr->last_gen`,
`hammer2_synchro.c:1584-1586`), so the subtree holding the
acknowledged write is compared whole, pruned or not. What a pruned pass does not
re-compare is the rest of the tree, which matters for the election's
level (`update_tid`, S5 and S8), not for this write's presence. The
lease removes one reason pruning was made unsafe: a replica mounts for
the pass alone and takes no frontend write (section 4). The others stay
and are N8d's: a replica's media altered under a pruned range, caught by
the periodic unpruned round and its detection line. So (b) has two
halves with different proofs:
- the acknowledgment: needs only that the changed subtrees are scanned,
  which the prune predicate gives (`doc/SYNC_DESIGN.md`, "The prune
  predicate and its proof"), with a cell that cuts the holder after an
  acknowledgment taken on a pruned pass and reads the write on the
  replica;
- the level: the replica's recorded cut (section 3's `cut`, in the term
  row, not `update_tid`) cannot stay with the unpruned round. Section
  3's three-master case shows why: R1 acknowledges on a pruned pass at
  C1' but records its older unpruned cut C1, R2 verified C2 after C1 and
  before the write, and the election takes R2 at C2 over R1, losing the
  acknowledged write. So the pass that acknowledges writes the cut, and
  a cut written by a pruned pass claims the replica's whole tree equals
  the holder's at that cut. That rests on the whole prune proof, the
  lease's bar on replica writes and N8d's detection of a slave altered
  under a pruned range; it replaces `SYNC_DESIGN.md`'s rule that a
  pruned pass neither acknowledges nor stamps, outright.

Latency under (b): one change's pruned pass reads 11 to 13 ms at
100,000 and 1,000,000 files on the release build (7b.1), against about
0.1 s on the debug build. Over the link on release it is 3.2.7's
reading; on the debug build a pruned pass over the link took 1.14 s at
the wire cell's tree size, against 19.9 s for the unpruned one before
it.

**(c) Bound the round** (section 6's (iv)): either of the above, with
the bound's errno when the round overruns and a per-mount option that
takes the holder's local commit as enough. It changes the promise, not
the mechanism, and is offered beside (a) or (b), not instead.

Lean: (b), acknowledgment and cut together. It turns the phase-2
`fsync` from seconds into the cost of a pass over what changed, and the
proof it needs is the one lever 2 already carries, under a lease that
removes the replica's own writes. It waits on N8d: no acknowledgment
rests on a pruned pass before the detection line and the periodic
unpruned round exist. (a) is the fallback if the checkpoint will not
take lever 2's proof as the safety of an acknowledged write; its cost is
the table above, and the hint must then ask for an unpruned pass, the
archive's obligation.

As built: (b) at 1.0.161 (the credit), and since 1.0.163 a lease replica
prunes by default, whatever `sync_prune` reads, with its narrowed
verifications adopting their generation, without which a remote
replica's small passes never had one to prune below.

### Readings 3.2 takes first

- The unpruned pass at 1,000,000 files at the current tree on
  `h2release-7.3tls`: read at 7b.1, one full round 11.9 to 12.1 s,
  1.0.72's figure.
- The pruned pass for one change at 100,000 and 1,000,000 files on the
  release build: read at 7b.1, 11 to 13 ms.
- The holder's snapshot cost alone (item 3): read on the debug build
  only, the holder serving a replica's snapshot request in 9 to 16 ms at
  the wire cells' tree size (`H2 SERVE snapshot`, 1.0.161's batch); on
  release it is 3.2.7's.

## 2. Where the term is recorded

### What the term has to be

A number each member writes to its own media before it answers a grant,
so that after any crash it refuses a holder of a lower term (S2,
`HAMMER2_CLUSTER_STATE_MODEL.md:75-76`). Three properties follow, and
they decide between the candidates more than the bytes do:

1. **Written by the member, not by replication.** A replica must make
   the new term durable before a holder of that term exists, so before
   any pass from it. The write is a local act on a volume whose PFS may
   be mounted for the pass alone, or be a demoted holder's in the
   shutdown state.
2. **Outside what the pass compares.** A member's term may differ from
   another's for a time on a healthy cluster. Anything the pass reads
   as part of the tree would then read as a difference to repair.
3. **Per cluster, per volume.** One volume can carry elements of two
   clustered PFSes.

### Candidate (a): the volume header's copy rows

`struct hammer2_volconf` (`hammer2_disk.h:506-519`) is 128 bytes, 256
rows in `voldata.copyinfo[]`; `reserved08[23]` is offsets 0x09 to 0x1F,
and `pfs_clid` at 0x20 keys a row to a cluster. A row is written under
the volume data lock by `hammer2_voldata_modify()` and reaches the
media with the volume header.

What reads a row today:

| reader | what it does with the row | with the lease record in 0x0C-0x1F (section 3's L2 layout) |
|---|---|---|
| port, `hammer2_ioctl_remote_add()` (`hammer2_ioctl.c`, the body after `hammer2_ioctl_remote_check()`) | copies the whole row from userland over the slot | resets the term to whatever userland sent: must preserve it (default 12 of the archive) |
| port, `hammer2_ioctl_remote_del()` | zeroes `copyid` only; every other byte of the row stays on the media | the term survives a delete as dead bytes, and a later add into the slot overwrites it |
| port, `hammer2_ioctl_remote_scan()` | returns the row | returns the term; nothing to do |
| port, admission (`hammer2_remote_admitted()`) | reads `pfs_clid`, flags and type of enabled rows | unaffected |
| DragonFly kernel, `sys/vfs/hammer2/hammer2_ioctl.c:305-306` add, `:347` delete, `:257` scan | as the port's, without the field checks | a DragonFly `hammer2 connect` on such a volume writes a row with zero reserved bytes (`sbin/hammer2/cmd_remote.c:47` zeroes the structure) |
| DragonFly kernel, `hammer2_volconf_update()` (`sys/vfs/hammer2/hammer2_iocom.c:371-382`) | sends the whole 128-byte row to its userland service | the term travels to the daemon as opaque bytes |
| DragonFly `hammer2 service` (`sbin/hammer2/cmd_service.c:395-411`) | compares the whole row with `bcmp` and restarts that row's connection on any difference; dials only rows with a nonzero `copyid` whose path begins `span:` | a row is static under DragonFly, which never changes a term, so no restart; a row whose path does not begin `span:` is never dialed |
| DragonFly `hammer2 show` (`sbin/hammer2/cmd_debug.c:615`) | prints `voldata->copyid` and no row | prints nothing of it |
| `fsck_hammer2`, `newfs_hammer2` | no read of `copyinfo` (searched: `copyinfo`, `volconf`, `copyid`; only blockref `copyid` in newfs); DragonFly's `fsck_hammer2` write modes (`reconstruct.c`, `destroy.c`) touch no row (searched the same) | none: the header's CRCs are computed by the flush over the in-memory header (`hammer2_flush.c:749-760`), so the record is inside them and a checker reads a valid header |

Against the three properties: (1) holds, a row is the volume's own and
needs no PFS mounted read-write; (2) holds, the volume header is not in
any PFS's tree; (3) holds through `pfs_clid`.

What it needs that does not exist: **an allocation rule.** No volume
made today has a row for a cluster it is itself a member of, only rows
for peers. Two shapes:

- (a1) *the term lives in the peer rows.* Every member of a cluster
  reached over a link already has at least one enabled row naming that
  cluster (the row it dials, or the row that admits a dialer). The term
  is written to every row of the volume whose `pfs_clid` is the
  cluster's and read as their maximum. No new kind of row, nothing a
  DragonFly tool lists that it did not list before. Its hazard: delete
  the last row for a cluster and add it back, with any tool, and the
  term is gone; the kernel has to refuse or carry it. The same loss
  comes without a last-row delete: add a second row for the cluster,
  which arrives with userland's zero term in a free slot, then delete
  the first, which is no longer the last. So "written to every row"
  binds the add as well: a row added for a cluster the volume already
  has rows for takes the cluster's term under the volume data lock, and
  userland's bytes for it are ignored.
- (a2) *a row for the cluster itself.* One row per cluster with an
  empty path and a flag bit that says so, holding the term. Survives
  peer rows coming and going. Its cost: a new flag bit in a field
  DragonFly copies unchecked, a row `hammer2 remote` lists with an
  empty path, and the same delete hazard by `copyid`.

### Candidate (b): the PFS root inode's metadata

`struct hammer2_inode_meta` has `reservedE8[3]`, 24 bytes at 0xE8
(`hammer2_disk.h:999`), per PFS by construction.

Against the three properties: (1) fails. A replica writing its own root
inode outside the pass modifies its tree at a tid of its own, which is the
propagated-tid trap the P8 note fell into twice (the snapshot does the same
at `hammer2_ioctl.c`, the root inode modified at a tid of its own). And a
demoted holder in the shutdown state has no transaction to write it in. (2)
fails for the same reason: the pass compares the root inode and would either
carry the source's term over the member's own or see a standing difference,
unless the field joins the identity fields the pass's inode sync keeps
(`doc/upstream/README-provenance.md`,
"hammer2_xops-chain-sync-keep-pfs-identity"). (3) holds.

### The term is the epoch, and the level is a second number

The state model's S2 is "epoch monotone" (`A:75-76`). The cluster note
uses "term" for decision A's lease (`CLUSTER_PROTOCOL_DESIGN.md:1501`,
`:1541-1551`) and "epoch" in decision B for what S1 to S3 need, where it
says an epoch derived from in-memory state is lost with every host and
that the durable record is the one decision A's shape names
(`:1721-1726`, `:1607-1608`). They are one number: the term is S2's
epoch made durable. What is not the term is the level inside it, how far
along a member is, which decision B gives to `update_tid` stamped by the
pass (`:1726-1728`) and the archive to section 3. The note uses "term"
throughout and says once that it is S2's epoch.

### The write order

A member grants by raising its term, then answering. On this tree:

1. the rows change under the volume data lock and
   `hammer2_voldata_modify()` marks the volume chain
   (`hammer2_vfsops.c:604-609`);
2. `hammer2_vfs_sync_pmp()` flushes the PFS root with
   `HAMMER2_XOP_VOLHDR` (`:3955-3957`), which writes one of the header
   copies and, since 1.0.102, flushes the device cache after it
   (`hammer2_flush.c:1401-1406`);
3. the answer is sent only if the flush reported no error and the device is
   not in error. The first is not a return value today:
   `hammer2_vfs_sync_pmp()` returns 0 (`hammer2_vfsops.c:3982`, `error = 0;
   /* XXX */`), and a failed header write or cache flush reaches the PFS's
   error sequence alone, through the flush's return
   (`hammer2_flush.c:1404-1415`) and `hammer2_sync_error()`
   (`hammer2_vfsops.c:3533-3546`). `hammer2_fsync_commit()` tests only the
   device marks (`hammer2_pfs_in_error()`, `hammer2_vnops.c:1557-1565`), and
   an `fsync` caller learns of the failure from the descriptor's check of
   that sequence after it (`:1648`).

   The term write has no descriptor, so it samples the device mapping's
   error sequence before step 2 and checks it after, beside the device test;
   either failing withholds the answer. A flush of the device's chains that
   fails (an allocation refused on a full volume) skips the header and marks
   neither, so the volume step counts its own failures on the device
   (`volflush_errors`, in `hammer2_xop_inode_flush()`) and a count that
   moved across step 2 withholds the answer too.

   Not the PFS's sequence, which also carries the cluster's errors: since
   row 8's increment 2 a holder that detached its peer's element and
   remounted read-only collects `ENOTCONN` from the inode flush while its
   header is written, and that read answered a committed term `EIO`.

   Its control is a header write failed under the grant (`dm-flakey`
   `error_writes` placed as `fsync-errseq.sh` places it) and no grant read
   by the candidate.

So "persisted" in the archive's 3.2.3 means the header copy and the
cache flush behind it, which finding 3 of the plan asked this note to
state. Each flush writes one header copy in rotation and a mount reads
the copy with the highest `mirror_tid` among those whose check codes
hold (`hammer2_read_volume_header()`, `hammer2_ondisk.c:813-816`), so
the term a mount reads is the newest written. Two things to prove in 3.2.3 and not here: a cut between
steps 2 and 3 leaves a term no holder was told of (harmless: the next
election raises past it), and a member whose step 2 failed never
answers.

It needs a PFS on the member to sync, since the PFS sync is per PFS,
and a device the member may write: a device opened read-only
(`hmp->rdonly`) already refuses the pass (`hammer2_synchro.c:1942-1946`)
and so cannot be a member. Section 4 opens a lease member's device
read-write whatever its PFS mount's flag, which is what lets a replica
mounted read-only be one.

### The row on the wire

The port's `hammer2_volconf_update()` (`hammer2_iocom.c:582-619`) sends
the whole 128-byte row, reserved bytes included, on the open connection,
for a row whose cluster id the link proved. It is called where a row is
added or deleted (`hammer2_ioctl.c:218`, `:261`) and for each row when a
connection is made (`hammer2_iocom.c:414`). Nothing under `src/` receives
the message (searched: `VOLCONF`, every `.c` and `.h`; the only uses are
the definition and this sender), so a Linux peer drops it. With the term
in a row:

- the term reaches the peer in the clear of the link, which is no
  secret, and is acted on by nothing;
- a term change is not a row add or delete and must not call the update,
  or a DragonFly service at the far end, which restarts a row's
  connection on any difference in its bytes (`sbin/hammer2/cmd_service.c:395-411`),
  would redial at every election. A term change writes the header and
  sends nothing.

### Where this leans

(a), and within it (a1), which is buildable only with section 12's
three ioctl rules in the same commit as the first term written: an add
over a row keeps its term, an add of a new row for the cluster takes
the cluster's term, and the delete of the cluster's last row is refused
while the term is nonzero. Without any one of them a tool resets the
term. (a1) was ruled with those rules.

One thing (a1) assumes and no run has shown: that every member of a
lease cluster holds an enabled row naming it, whichever way its link
runs, the dialer's row (`hammer2_iocom.c:597-598` binds by it) and the
row that admits a dialer (`hammer2_remote.c:3026`). A member with
neither has no row to hold the term in, so the mount refuses such a
member a lease PFS; the control is that mount, refused, on a member
whose only row for the cluster is disabled.

## 3. Who may be elected

### The archive's default, and the case it loses a write in

The default: "candidates are the enabled MASTER rows of
the highest term reachable; level is `update_tid` of the PFS root ...
the member furthest along wins".

Three masters H, R1, R2. Read as written, the rule elects the wrong
member in this order of events:

1. Term T, holder H. An `fsync` is acknowledged by H and R1: R1 verified
   cut C1. R2's last verified cut is C2, older than the write.
2. H is cut off. R1 and R2 each persist T+1; R1 is further along and
   holds T+1.
3. R1 dies before R2's first pass in T+1 verifies. Nothing was
   acknowledged in T+1, since that needs R1 and one other.
4. H returns. The majority reachable is H and R2. The highest term
   reachable is T+1, held by R2 alone, so R2 is the only candidate and
   is elected at T+2 with data at C2.
5. The pass overwrites H from R2. The acknowledged write is on no
   member of the new line; R1 has it and returns stale.

S1 and S5 are broken with no member having lied. The fault is that one
number is doing two jobs: the term a member has promised (it will grant
nothing lower) and the term its data belongs to. R2 promised T+1 and
holds data of T.

It cannot happen with two masters, where the majority is both, so stage
3.2's cells do not meet it and stage 4's do.

### What the record has to hold

Per member, per cluster, durable before the answer that depends on it:

| field | written | meaning |
|---|---|---|
| `term` | when the member grants | the highest term it has promised; it grants each term at most once, by raising to it |
| `data_term` | by the holder when it takes a term; by a replica when its first pass in that term verifies | the term its tree was last written or verified in |
| `held` | with `data_term`, by whoever writes it: set by the holder taking a term, cleared by a replica's first verified pass in a term, a demoted holder's demotion pass included | this member was the writer in `data_term` |
| `cut` | by a replica at each verified pass | the snapshot's transaction id, the holder's own counter at the cut (`hammer2_ioctl.c:1161`, sent on the closing frame, kept by the thread as `snap_cut`, `hammer2_synchro.c:1643`) |

The election compares `(data_term, held, cut)` in that order among a
majority, and the winner takes `max(term) + 1`. In the case above H is
`(T, held)` and R2 is `(T, not held, C2)`: H wins and has the write.
A demoted holder keeps `(T, held)` until its demotion pass verifies in
the new term, which is what section 7's rule 2 reads to know it is one,
and is `(T+1, not held, C)` after.

Why each comparison is sound on this tree:

- **`held` beats any cut of the same term.** A cut is a snapshot of the
  holder, taken after the holder's own PFS sync
  (`hammer2_ioctl.c:1101-1110`), which since 1.0.102 writes the header
  and flushes the device cache behind it (`hammer2_flush.c:1401-1406`),
  after the device writeback and a first cache flush
  (`hammer2_flush.c:1347`). That every block the header names is in that
  writeback rests on the record's entry "A volume header named a block
  its writeback had not written": a chain's release marks its folio
  dirty since `4a42db98`, and the probe read 0 headers naming an
  unwritten block in at least 6,720 checks, with all 13,840 flush
  boundaries mounted. So what a replica verified was on the holder's
  media first, and a returning holder holds a superset of every
  replica's tree in its term.
- **Two cuts of one term compare as numbers.** Both are one holder's
  counter in one run of it. That needs the rule below.
- **Nothing compares across terms but the term.** No tid the flush
  moves is read (C1), no stamp taken at `hammer2_chain_modify()` (C2),
  no root tid (C8), no tid the pass re-stamps (C9).

**A holder's restart is a term change.** A holder that remounts seeds
`pmp->modify_tid` past the newest tid its media holds (at this tree from the
root inode's own tid, `hammer2_vfsops.c:2252-2253`, which lags the tids
below it; since C2's 3.2.1 from the root's block table at each element's
attach as well). That can be below a cut it handed out before the crash,
since a cut consumes a tid and its stamp on the root inode
(`hammer2_ioctl.c:1169-1174`) is in memory until a later flush. Section 4
already has the term read before the first write after a mount; this adds
that the holder does not resume its old term, it asks for the next one. Cuts
of two terms are then never compared.

### Where the level lives: two candidates

- **(L1) `update_tid` of the PFS root's blockref**, Dillon's field for it
  ("clc record updated (propagated upward on verification)",
  `hammer2_disk.h:597`; the synchronizer's header comment has a quorum of
  masters agreeing on it, `hammer2_synchro.c:41-47`). Written by no tree
  today (searched `update_tid` under `src/`: two definitions and three
  comments). It holds `cut`. It cannot hold `data_term` or `held`, which
  have no field in a blockref, so L1 needs either those two in the term row
  anyway, or the term folded into the high bits of the tid counter at each
  election so that a bare tid orders across terms.

  Folding changes what every `modify_tid` written after an election looks
  like to every reader of the media, and the snapshot's copy-on-write test
  compares `modify_tid` with `pfs_lsnap_tid`, so it is a format-wide change
  for one field's sake.

  L1 is also in the tree: stamping it modifies the root's blockref in the
  super-root's block table, which the cluster note says must first answer
  C2, C8 and C9 (`CLUSTER_PROTOCOL_DESIGN.md:1548-1550`).
- **(L2) beside the term, in the row section 2 chooses.** `reserved08` is 23
  bytes at 0x09 to 0x1F (`hammer2_disk.h:515`): `term` and `data_term` as
  32-bit numbers at 0x0C and 0x10, flags with `held` at 0x14, `cut` as 64
  bits at 0x18. One record, one writer (the member), one header write. It is
  outside every tree, so C2, C8 and C9 do not arise and the pass compares
  none of it.

  The pass's own flush writes no header (section 6, item 1), and the syncer
  can write one at any time, so the order is what keeps a tear safe. The
  replica writes `cut` into the row after the verdict and before the commit
  section 6 adds, never before the verdict, and that commit's header carries
  the tree and the cut together. Any flush's header, the syncer's included,
  is written from `volsync`, which the flush copies from `voldata` at the
  volume chain after the tree beneath it is flushed (`hammer2_flush.c:764`,
  written at `:1396`); the pass's chains are all modified before the
  verdict, so a header holding the new cut holds a tree with them, whenever
  the flusher writes that folio back.

  A cut in the power between the verdict and the commit, with the syncer's
  header in between, leaves the new tree beside the old cut, which
  understates the member's level. (A header written between a pass's rounds
  can also name a tree holding an unfinished pass's chains past the cut,
  which section 7's rule 1 counts when that member wins.) The election may
  pass over it, and loses nothing, since every write it could have
  acknowledged is acknowledged only after that commit. The unsafe tear, a
  cut above the tree the header reaches, needs the cut written before the
  verdict, which this order forbids. A cut written by a pass whose later
  rounds were narrowed rests on 1b's proof, as the archive's stamp did;
  under the lease the replica takes no frontend write, which is the change
  to the target that proof guards against.

Lean: L2 for P8, and `update_tid` left unwritten with the reason
recorded. The roadmap's rule is to reproduce the original before
replacing it, and Dillon's level is `update_tid`; but his design has no
term at all (the words "lease" and "timeout" are absent from it), the
level is only meaningful beside a term, and decision A already took the
lease as P8's shape and `update_tid` as a candidate with three
obligations open. L2 does not foreclose L1: stage 4's successor
(Dillon's concurrent masters, decision A's shape 4) needs a per-record
level and would stamp `update_tid` then, with C2, C8 and C9 answered for
it. The note must say this is a departure in where the level sits and
not in what it means.

### What a pass in progress does to the level

The pass writes the replica's element in place. Between its first write
and its verdict the replica's tree is neither the old cut nor the new
one, and the syncer can write a header in that window. The record still
says the old cut. What is true on the media then is the target
snapshot: taken and synced before the pass writes
(`hammer2_synchro.c:1498-1534`), deleted only after a verified pass
(`:1683-1688`). So a member with a `.h2sync-tgt` on its media is at its
recorded cut only through that snapshot. Section 11 decides between
rolling back to it at election and refusing election until a pass
verifies; this section's rule is only that such a member's level is its
record's and its live element is not evidence of anything.

### Ties and the handover

Two replicas at the same cut tie, and the archive's rule takes the
lowest `pfs_fsid`, which each element already carries on its media, so
the tie-break needs nothing new written.

A handover with every member alive (the trigger of three cells) is started
by an ioctl on the holder's mount naming the new holder by its element's
`pfs_fsid` (the archive's default, `HAMMER2IOC_LEASE_HANDOVER`, whose frames
are the term commands of section 12); it is a grant like any other, made
while the holder H can still answer. H shuts its frontend first (section 7's
state), then runs one acknowledgment round: its snapshot sync carries every
write the frontend took, and the round's cut C_last is the last tid of H's
term that names data, since nothing on H issues a tid after it but the cut's
own stamp of `pfs_lsnap_tid` on H's root inode
(`hammer2_ioctl.c:1169-1174`).

A majority verified at C_last grants T+1 to the new holder W, which is then
at `(T, not held, C_last)` and becomes `(T+1, held)` by section 2's write
order: the row raised under the volume data lock, the `VOLHDR` flush, no
error from it and the device not in error. Only then does W admit a write; a
W whose flush fails holds nothing, admits nothing, and the next election
raises past T+1.

H demotes with rule 2 of section 7, and on this path the demotion pass has
nothing of H's to remove: the cut's stamp is at C_last, at or above `C_w`,
so the root arm replaces it, and below the root the pass should act on
nothing. That is the cell's expected reading: a planned handover whose
demotion pass acts below the root means a write reached H's media past the
shutdown, which is a defect in the state and not in the pass.

As built (1.0.173) there is no ioctl and no frame. The holder's remount
to read-only already ends its term, and all that kept the replica from
the next one was the holder's record, still held. `hammer2_lease_release()`
runs in that remount, after the PFS's last sync and with no write left to
come. It compares the element's root with the root of the last snapshot a
credited `VERIFIED` named, by the test `fsync` uses
(`hammer2_lease_acked_root()`). Equal, the element is the tree the replica
holds at that term and cut, so every row takes the two and a second flag,
`HAMMER2_LEASEF_RELEASED`, and is committed before the term is given up.
Different, or with the device in error or the bound passed, the rows stay
held: this member has writes no other has, and it alone may lead. The
kernel log says which.

- **The flag stands beside `held` and does not replace it.** The compare
  reads a released record as not held. Everything else that reads `held`
  goes on as before: such an element takes no pass until another member
  holds a later term, and that pass is rule 2's demotion. A module that
  predates the flag reads the record as held and refuses more, never
  less.
- **`data_term` may go down.** A member elected at T+1 that wrote nothing
  and lets go releases at the term its last credit was in. Its tree is
  that term's tree, and `lease_term` keeps T+1.
- **A tie at one nonzero cut is no one's.** Both members hold one tree, so
  the one asked to mount read-write is elected, whatever the `pfs_fsid`.
  The `pfs_fsid` decides between blank members, where no pass has ever
  verified. One that had files before its first row leads them ("Leaving
  and replacing, as built"). Both asked at
  once may both be refused, since each has granted itself the term the
  other asks for; one asked again is elected.
- **The voter's wait ends with the term.** The candidate promised the old
  holder's term `W` from its last renewal (section 8). A gathered record
  that reads released was written as that term ended, under the lock the
  answer to the gather takes, so the candidate drops the promise.
- **An unmount releases nothing.** A member that is not mounted has no
  vote, so with two masters nothing could follow it. The writer moves by
  a remount: `doc/USER_GUIDE.md` has the steps.

A `VERIFIED` lost on the wire leaves the replica's cut above the one the
holder releases at. The replica leads then, on the same tree, and the
member that let go is refused until the replica has held a term.

### The term a candidate asks for, and how far a grant may move

Added after the checkpoint, before step 3.2.4.

The term is 32 bits in the row, and the grant as 3.2.3 built it
(`hammer2_lease_grant()`) refuses only a term not above the record. One
grant of `0xFFFFFFFF` therefore leaves a member nothing it can grant:
driven on the module of 1.0.137 through the debug knob, that grant
answered 0, every grant after it `EALREADY`, after a remount as well,
and the media kept the term. With two masters the majority is both, and
since the row that holds a term cannot be deleted or overwritten while
it does (section 12), nothing online resets it. The sender will be a
member, since A1 is to keep every lease command off a link that did not
bind the cluster by key, so the case is a member wrong once (a bug, a
corrupted record, a tool) and not a forger. A member wrong over and over
is outside what this protocol defends, as every crash-fault protocol
leaves it.

Three rules. The grant's half of rule 2 is built (1.0.138), rule 3 on a
request with 3.2.4's lease commands (1.0.139), whose requests carry the
asker's record and whose replies carry the receiver's, and rule 1, rule
2 at the asker and rule 3 on a reply with the election (1.0.140).

1. **No term moves in an election until the candidate holds a
   majority's records.** The compare above already needs a majority's
   `(data_term, held, cut)`. The gather that collects them is a read and
   persists nothing, and a candidate that cannot gather a majority asks
   for nothing. Without this rule a candidate that raised its own term on
   each attempt would burn one per retry, and with two masters and one
   down for days, the member that comes back would be thousands of terms
   behind. This is the shape of Raft's pre-vote (Ongaro's thesis, section
   9.6). The rule governs the term the candidate creates and asks for. A
   raise by rule 3 toward a record the gather read is not one: it creates
   no term, only moves the promise toward a term already granted
   elsewhere, and is bounded by K.
2. **A grant moves the record by at most K = 2^16.** A request for `T`
   is granted only for `R < T <= R + K`, with `R` the record, and is
   refused with `ERANGE` past it; the grant prints the term and the
   record, and the command that carried the request names the asker. The
   requested term is computed and carried in 64 bits, and one above
   `0xFFFFFFFF` is refused, never wrapped to 0.
3. **A member raises its promise toward a higher term it reads, by at most K
   per frame.** A record carried in a lease frame from an admitted member of
   the cluster, request or reply, whose term is above the reader's own
   raises the reader's term to the smaller of that term and its own plus K.

   It is a promise, not a vote: the member grants nothing by it, only
   refuses lower terms from then on, so losing it in a crash before the next
   header is harmless and nothing waits on its commit. The term a request
   asks for is never adopted, only the record beside it, or the receiver
   would read its own grant as already made.

   A record whose term is not its data term names one nobody has won, and
   raises the reader to one short of it (since 1.0.191). Its member may be
   about to ask the reader for that very term, and a frame it sends between
   its own grant and that request, such as the question its sync thread asks
   at every poll, had the reader refuse the request as one already granted:
   the election ended with no majority and the mount stayed read-only. This
   is Raft's rule that a server seeing a higher term takes it, with the
   bound applied; Raft's server records its vote beside the term and needs
   no such step, and a record here holds no vote.

Why rule 3 is needed: rules 1 and 2 alone let two members of one majority
drift apart with nobody wrong. A candidate that persists its own grant and
dies before the other member persists leaves the pair one apart; with
nothing else, each such crash adds one, and after K of them the member
behind refuses every request it must grant, which with two masters ends
elections.

Under rule 3 every gather resets the pair: each side reads the other's
record and raises to it, or to one short of a term nobody won, so two
members in contact are never more than the crashes since their last frame,
and one, apart. The gather still counts the full term when it chooses the
one to ask for.

A member out of contact for more than K elections, which needs three masters
electing without it, catches up by K per frame it receives, so ceil(lag / K)
rounds and no operator. A single wrong value moves every member it reaches
by at most K, and using up the term space takes 65,536 wrong frames, the
looping fault this protocol does not defend against. Legitimate traffic
reaches `2^32` only after `2^32` elections.

At that ceiling, or after a looping fault, a member has no term left,
and the cluster is formed again under a new cluster id: the term space
is per cluster id, since a cluster with no row on a member starts at
zero. The candidate route uses existing operations: a snapshot of the
holder's element, which is made a MASTER with a fresh cluster id; a
`pfs-create` of a MASTER naming that id on each other member; rows; and
the pass. 3.2.4 drives that route once before this note calls it the
recovery. The alternatives weighed and not taken are serial-number
comparison (RFC 1982) and a 64-bit term. Serial-number comparison
changes every comparison 3.2.3 pushed. A 64-bit term does not fit the
row's 23 reserved bytes. Neither answers the jump, only exhaustion.

Controls. Built: `R + K + 1` refused with the record unchanged on the media,
`R + K` granted, and with the comparison removed the reading above
(`ioctl-remote.sh`, 1.0.138). A record at `0xFFFFFFFF` read in a lease frame
raises the reader by K and no further (`cluster-dmsg.sh H2_DMSG_LEASE=1`,
1.0.139).

The election's, in `cluster-wire.sh H2_LEASE=down|gap` (1.0.140): a
candidate whose one peer is down sends no request over three attempts and
its record is unchanged on the media, and with the majority test removed its
record climbs one a try. Two members set K + 1 apart and an election between
them, which rule 3 on the gather's reply completes in one round (the
candidate raised by K, its own grant then 2 above that) and which is refused
`ERANGE` on its own grant with that raise removed.

`H2_LEASE=healthy` with `H2_LEASE_HEALTHY=overtake` holds an election after
the candidate's own grant, sends the voter the candidate's question, has the
voter try an election of its own that gathers the candidate's record, and
reads the voter's record at the older term after each and its grant of the
request that follows. With the raise to the full term the request is
refused.

### Still to read

Nothing further for this section before the audit; its cells are in
section 13. One case the election as built (1.0.140) does not reach: two
elements of one cluster on one host. They are one PFS
(`hammer2_pfsalloc()` keys the list by cluster id) and one vote, while
the members are counted from the rows of its first local device. Stage 4
reads it with the three-master harness.

## 4. The holder's mount and the replicas'

### The archive's obligation

The archive's section 4: read-write only at the
holder, the stage-2 gate generalized; the holder admits no element in
its term; the term read before any write after a mount; replicas mount
for the pass alone.

### The gate as it stands

Stage 2 keys read-write on whether a remote element is registered, at
three sites, all under `hammer2_mntlk`:

- the mount refuses read-write with a remote slot present,
  `EROFS` (`hammer2_vfsops.c:2195-2201`);
- a remount to read-write refuses the same way (`:3233-3236`);
- a registration refuses a PFS mounted read-write, `EROFS`
  (`hammer2_remote.c:2820-2824`).

The predicate is a link's state, not a term's. Under the lease it admits
two mounts it must refuse: a replica whose link was down when it mounted
(no remote slot yet, so read-write passes), and a holder that restarted
and has not been granted the next term (section 3: a restart is a term
change). Both write with no majority behind them, which is S1. So the
gate's predicate becomes "this member holds the current term", read
from the record of section 2 under `hammer2_mntlk`, for a PFS whose
cluster has a row; a PFS with no row keeps today's behavior.

Because a restart is a term change, the predicate is false at every
mount. Whatever the shape, the first read-write moment of a mount comes
after a grant, and a grant needs the network.

### Three shapes

**(M1) Refused at mount, promoted by a userland remount.** A read-write
mount of a clustered element that does not hold the term fails `EROFS`;
the member mounts read-only, takes part in the election, and on a grant
userland remounts read-write through the remount gate (`hammer2_vfsops.c:3233`), whose
test reads the term. Demotion is section 7's shutdown state, a flag of
the PFS's own: a read-only state set at run time stops no writer that
already holds a descriptor (C12, `CLUSTER_PROTOCOL_DESIGN.md:1413-1425`),
and ext4 sets no `SB_RDONLY` from its error path for the lock reasons
its comment gives (`fs/ext4/super.c:794-799` at the kernel of record).
This tree's one run-time flip departs from that: a device in error sets
`SB_RDONLY` from `->sync_fs` (`hammer2_vfsops.c:4118`), and `fsync`
answers `EIO` there by its device test, which precedes the `rdonly`
return (`hammer2_vnops.c:1610-1613`). Up to a demotion the VFS
flag is true. Its cost: a grant becomes writable only after a userland
round, so failover needs an agent with the authority to remount.

**(M2) Read-write at the VFS, held read-only inside the PFS.** The mount
succeeds read-write and `pmp->rdonly` stays set until the grant, which
the kernel clears; no path clears it at run time today, so M2 adds one.
Every write vnop already tests `pmp->rdonly` and not
the superblock (`hammer2_vnops.c:405`, `:531`, `:662`, `:873`, `:1238`,
`:1436`, `:1705`, `:2530`, `:3451`, C12's list), so the mechanism exists. Its costs: the
mount table reports read-write for a member that refuses every write;
`fsync` on such a mount returns 0 (`hammer2_vnops.c:1612-1613`), which is
exactly the answer section 7 forbids after a demotion; and a
`pmp->rdonly` PFS admits a remote registration (below), so the grant
would also have to detach what registered before it.

**(M3) The read-write mount asks for the term.** A read-write mount of a
clustered element requests the next term and waits for a majority's
grant within the lease bound (section 8); granted, it mounts read-write;
refused or timed out, it fails, and section 9 names the errno. A remount
to read-write does the same. A replica mounts read-only. Demotion is as
in M1, the shutdown state and no superblock flag. Precedents: GFS2's mount waits to join its lock space before it
returns, and DRBD's auto-promote takes the primary role inside an open
for write and fails the open when a peer holds it. The term is read and
raised before the first write after the mount by construction, which is
the archive's obligation in one place.

Lean: M3. It keeps the VFS flag true until a demotion, needs no userland
step between a grant and service, and puts the one blocking wait where
Linux callers already expect one. Promotion of a replica after the holder is lost is
then a remount of that replica, by an operator or an agent; who drives
it is section 8's, since it waits on the bound.

### The holder admits no element in its term

Three routes add an element to a PFS, and the lease closes each while
the PFS holds the term:

1. **A remote registration.** Refused today on a read-write mount
   (`hammer2_remote.c:2820`). Under M1 and M3 the holder is mounted
   read-write, so it holds as written while the holder is mounted. The
   gate reads `pmp->mp && !pmp->rdonly`, so a PFS with no mount admits a
   registration; under the lease the gate also refuses while the PFS's
   record says `held` in its own term, mounted or not, so an unmount
   leaves no window before the term moves. Under M2 it does not: a
   `pmp->rdonly` PFS admits a registration, and the grant would have to
   detach every slot registered before it.
2. **A local join.** `hammer2_pfsalloc()` finds the PFS by cluster id
   (`hammer2_vfsops.c:630-633`) for every PFS on every device the host
   opens, so a second volume carrying an element of the cluster joins the
   holder's mount whenever it is opened. With two local elements the
   holder's frontend compares them (C1). The join is refused while the
   PFS holds the term; the volume's element waits for the term to move.
3. **A thread on the holder's own slot.** With the root inode's
   `pfs_nmasters` above 1 a thread starts on every local MASTER slot
   (`hammer2_vfsops.c:806-809`), the holder's included. Today it would
   run `noquorum` passes, the cluster holding one visible master. Under
   the lease the holder is the source and its slot takes no pass in its
   term. The thread stays, since a demotion needs it to pull from the new
   holder (section 7), and its pass returns at once while this member
   holds the term: one test at the pass's head, beside the refusal on a
   device opened read-only (`hammer2_synchro.c:1942-1946`).

### Replicas mount for the pass alone

A replica's PFS holds its own MASTER element and, once registered, the
holder's. A frontend read there runs the cluster check across a lagging
element and the holder's, which is C1. Two answers:

- **(R1) The frontend reaches the holder's element alone.** (Since 1.0.194
  its own, between passes: "R1 as built" in "As built".) The replica
  host is then a client of the holder over the link, which is the
  stage-2 shape decision C describes: an uncached read returns
  `ENOTCONN` when the link is down
  (`CLUSTER_PROTOCOL_DESIGN.md:1821-1822`). The mechanism is the
  N8a.5 skip (`hammer2_admin.c:672-685`, the knob at
  `hammer2_vfsops.c:390-399`), today on the debug build only, keyed to a
  SLAVE element and to modifying XOPs. The lease needs it built in,
  keyed to the replica's own slot rather than a type, for every frontend
  XOP, with its VOLHDR exemption for the pass's own sync kept.
- **(R2) The replica's mount serves nothing.** Every vnop refuses. The
  mount exists for the thread.

Lean: R1, because it is the stage-2 shape the record already reads and
the replica's errnos then match a stage-2 client's; R2 is the fallback if
a replica serving the holder's data over the link turns out to need
anything stage 2 did not build. Either way the replica writes nothing
through its frontend: the mount is read-only at the VFS, and the pass
writes through its own chain calls and flush, which section 2's term
write shares through `hammer2_vfs_sync_pmp()`, a function with no
read-only test (`hammer2_vfsops.c:3549`). The periodic sync work does
skip a read-only PFS (`:2900`), so a replica's only header writes are
the pass's and the term's.

That rests on no inode being modified on a read-only mount, since the PFS
sync writes every inode on the side queue whatever the mount
(`hammer2_inode_chain_sync()`, a modifying XOP). Read at `77951990`, every
`hammer2_inode_modify()` site is behind one of four checks. They are a write vnop's
`pmp->rdonly` test (the list under M2), the write strategy
(`hammer2_chain_modify_ip()` from `hammer2_strategy.c`, reached only from
dirty folios), a frontend XOP (rename's, `hammer2_xops.c:1355`, which R1's
skip keeps off the replica's slot), or an ioctl that refuses on
`hammer2_is_rdonly()` (`hammer2_ioctl.c:49-51`, tested at `:898` for the
snapshot and `:1520` for `inode_set`). Eviction queues an inode only once it
is marked unlinked (`hammer2_vfsops.c:2724-2728`), which only the gated
unlink, rename and create-failure vnops do. The ioctls read the VFS flag and
not `pmp->rdonly`, so the claim holds for a replica mounted read-only at the
VFS, which M1 and M3 give and M2 does not. Each new modifying path added
under the lease is read against this list.

### What a read-write device open writes before any term is read

A replica's device must open read-write for the pass
(`hammer2_synchro.c:1942-1946`). Today a device takes its read-only state
from the mount that opens it (`hammer2_vfsops.c:1563`, `:1770`), so a
replica mounted read-only, as R1 and M3 have it, would open its device
read-only and every pass would be refused. The lease opens a lease member's
device read-write whatever its PFS mount's flag, leaving `pmp->rdonly` and
the VFS flag set (`:2219`): one line of the port's own in the mount, with
the precedent of ext4, which replays its journal on a read-only mount unless
told `noload`.

Its cost, stated in the operator pages: a read-only mount of a lease member
writes its device (recovery, the fixup, the pass, the term).

A read-write open runs recovery and the PFS fixup
(`hammer2_vfsops.c:1956-1961`) before any PFS mounts. Recovery re-scans the
topology between the last flushed `freemap_tid` and `mirror_tid` and
re-marks the blocks it finds as allocated, flushing at each PFS boundary
(`:2307-2318`, the comment, and `:2480-2485`); the fixup restores
`HAMMER2_BREF_FLAG_PFSROOT` on a PFS inode that lost it, modifying the chain
at its own `modify_tid` (`:2492-2530`). Neither adds, removes or changes a
key of any PFS's tree or issues a tid of its own, so neither is a write in
the lease's sense: what a member holds after them is what its last flush
left, which is what its record describes. The term is read after them and
before the first frontend write, which is the order the archive asks for.

A read-only mount stores no time either. The VFS asks for no atime on a
read-only superblock (`IS_NOATIME()` covers `SB_RDONLY`,
`include/linux/fs.h:2152` at the kernel of record, tested in
`atime_needs_update()`, `fs/inode.c:2288`), and the port's
`->update_time`, the one path that would store one under
`HAMMER2_ATIME`, refuses `EROFS` on `pmp->rdonly`
(`hammer2_vnops.c:3451-3452`). The tid the mount seeds
(`hammer2_vfsops.c:2252-2253`) and its raise on a grant are section 10's
first obligation.

## 5. The replica's pass against the holder

### The archive's obligation

The archive's section 5: the replica's pass against
the holder in the slave direction, reversing decision B's
no-thread-for-MASTER for that direction; the late-registration thread;
the master's free space reaching the replica (the `ENOSPC` obligation).

### Decision B's rule is written and not built

The cluster note says "In P8 a MASTER element gets no synchronization
thread" and that the creation skips every MASTER slot with a `DEFER`
(`CLUSTER_PROTOCOL_DESIGN.md:1695-1700`). The tree does not: the thread
loop skips a MASTER slot only at `pfs_nmasters <= 1`
(`hammer2_vfsops.c:806-809`), and `cluster-quorum.sh` asserts two threads
for two masters (`:822`). Today such a thread is inert: its collect
excludes its own slot (`hammer2_xop_start_except(..., idx)`,
`hammer2_synchro.c:1254`), and with two masters the one other cannot make
a quorum of two, so the pass finds no source (`:1326-1340`) and copies
nothing. So "reversing" the rule builds the opposite of nothing. The note
states the as-built fact and the cluster note's sentence is corrected
with it (a correction, not this section's design).

### The source is the holder, named by the term

The snapshot pass picks its source as the focus of a cluster collect
over every slot but its own (`hammer2_synchro.c:1249-1265`): the
element a quorum of the others agrees on. With three masters on a
replica R1, the others are the holder H and the other replica R2. While
R2 lags they disagree, so no quorum forms and R1 never passes; and if R2
and H agreed while H was cut off, a stale pair could be a quorum. Both
are C1, the comparison the lease exists to remove.

Under the lease the source is not elected per pass. It is the element of
the member that holds the current term, from the record of section 2,
and the replica registers that element and no other:

- registration admits any MASTER span of the cluster today
  (`hammer2_remote.c:3010`, `:3026`); under the lease it admits the
  holder's span alone, which needs the span or a request to say which
  member holds the term (C10: a span carries no status), and section 3's
  election messages are where that answer comes from;
- the pass's source is that registered slot, read directly, and the
  quorum collect is not consulted for it. A replica refuses a source
  whose term is lower than its own record's
  (`CLUSTER_PROTOCOL_DESIGN.md:1550-1551`, section 10's list);
- with two masters the replica's PFS then holds its own element and the
  holder's, as stage 2's slave does; with three it holds the same two,
  never the other replica's.

What does not change is the pass itself: snapshot on the source over
the link (stage 2b), target snapshot kept on failure, verification over
three rounds, the prune of lever 2 within its proof. The pass stamps the
replica from the source where it replaces, so within one term every tid
the pass compares is the holder's (`CLUSTER_PROTOCOL_DESIGN.md:1517-1520`).
The two departures of the replica's pass from a slave's are section 7's
(the keep arms under a demotion) and C2's (insert and destroy at mtid 0,
section 10).

### The late-registration thread

A thread starts only in `hammer2_pfsalloc()`. A registration adds the
slot, raises `pfs_nmasters` to the masters it now counts
(`hammer2_remote.c:2859-2863`) and starts nothing. A replica whose root
inode says `pfs_nmasters` 1 (masters are usually made with 1,
`hammer2_vfsops.c:760-766`) and that saw no other master at mount has no
thread on its own slot, so registering the holder later leaves it with
no pass at all. Stage 2 never met this: its local element is a SLAVE,
which gets a thread at mount whatever the count.

Two answers:

- **(T1) The registration starts the thread** on the local slot when
  none runs. It holds `hammer2_mntlk` already, under which every thread
  start and stop of `hammer2_pfsalloc()` runs, so the same teardown rules
  apply; the detach stops no thread (`CLUSTER_PROTOCOL_DESIGN.md:522`)
  and the thread's pass on a PFS with no source returns as today.
- **(T2) Every clustered MASTER mounts with a thread,** the loop's skip
  reading "this PFS has a row" rather than `pfs_nmasters <= 1`.

Lean: T2. It is one line in the loop that already owns thread creation,
the holder needs the thread anyway for its own demotion (section 4), and
it leaves the registration path, which runs on a connection's work item,
with no thread to create. T1 is the fallback if a clustered PFS can be
mounted before its row exists.

### Free space: the obligation runs the other way

The archive wrote this obligation for stage 2's shape, where the client
counts a remote master's free space and reads 0 from a connection's
zeroed header, refusing every create (`hammer2_vfs_enospace()`,
`hammer2_vfsops.c:2750`, the master-only loop below it). Under the lease
the writer is the holder, which registers no element (section 4), so its
reserve counts its own device alone and that refusal does not arise.

The obligation that does arise is the reverse: a holder with more free
space than a replica admits a write the replica cannot store. The
replica's pass then fails with `ENOSPC` on its own allocator, keeps its
target, and sends no verified answer, so every later `fsync` on the
holder waits its bound and fails, and the cluster stops writing while
the holder still reports free space. That is the state model's "ENOSPC
during sync" scenario (`HAMMER2_CLUSTER_STATE_MODEL.md:221-245`), which
the archive gives to 3.2.6.

Candidates:

- **(F1) The holder's reserve reads the least free space of a
  majority.** Each replica's verified message carries its device's free
  and reserved bytes; the holder's `hammer2_vfs_enospace()` takes the
  minimum over itself and the replicas that make its majority, so a
  write is refused at the holder before it is admitted. Cost: one field
  pair in a message the note adds anyway (section 6), and a refusal at
  the holder that reads a peer's state as of its last pass.
- **(F2) The holder admits, the bound reports.** The write lands on the
  holder, the acknowledgment never comes, and `fsync` returns the
  bound's errno. Simple and closed, but the errno is not `ENOSPC` and
  the holder keeps admitting writes no majority can hold.

Lean: F1, with F2's behavior as what remains when the replica's figure is
stale: a replica that fills between two passes still fails its pass, and
the holder's `fsync` still fails closed on the bound. Its cell is 3.2.6's
"ENOSPC during sync", with a replica on a smaller volume than the holder.

Which members F1 reads, settled while drafting: neither the last
majority nor every member heard in the term, but the best majority the
holder could still be acknowledged by. An `fsync` needs a majority
counting the holder, `k` members of `n`, so a write fits when the holder
and `k - 1` replicas can hold it: the figure is the smaller of the
holder's own and the `(k - 1)`-th largest among the replicas whose
figure arrived in this term within the lease bound. A replica gone
silent drops out of that set when its figure ages past the bound. With
fewer than `k - 1` figures fresh the holder judges by its own space
alone, since no `fsync` can be acknowledged then anyway and F2's bound
reports it; refusing writes with `ENOSPC` because peers are silent would
give a partition the errno of a full disk. With two masters this is the
one replica's figure.

The figure has to ride the renewal as well as `VERIFIED`. A pass longer
than the bound (section 1: 11.3 s at a million files against `L`'s
10 s) sends no `VERIFIED` inside it, so a replica alive and working
would age out of the set and the holder would admit by its own space
the writes that replica cannot store. Section 8's renewal is the
replica's `LNK_PING`, sent every half bound here and every quarter as
built, and carrying its record; its free and reserved bytes go in the
same payload, so "fresh" means "renewed", which is "reachable", and a
figure ages out only with the link's silence.

As built, F1: a replica's `VERIFIED` carries its device's `allocator_free`
and `free_reserved` in the request's `key_beg` and `key_end`, which only
`LEASETERM` reads otherwise. The holder records its own device's
`allocator_free` when it takes the snapshot for a peer, after that
snapshot's PFS sync, and a credited `VERIFIED` keeps the difference between
the two (how much less room the replica had for the same tree at that cut),
the replica's reserve and the term.

`hammer2_vfs_enospace()` folds them into the least free space and the
largest reserve it already takes over the holder's own elements
(`hammer2_lease_enospace()`): the difference comes off the holder's free
space, so bytes the holder flushes after the cut are charged before the next
`VERIFIED`, which a figure compared absolutely would admit a second time. A
`VERIFIED` with a reserve of 0, an older replica's, carries no figure. A
write the holder promotes to a data-sync near the reserve, which is the
filesystem's choice and not the caller's, commits without the section 6
wait: the reserve does not need the round, and section 9's `ETIMEDOUT`
belongs to the caller's `fsync`, `syncfs` and `O_DSYNC` alone.

Departure: freshness is the link and not the renewal. A figure holds while
its term is held and the lease slot's link can carry a request, read by the
call's own test (`hammer2_rconn_dead()`), and the ping of row 8c renews the
term and carries no figure. The test is that and not the remote state alone.
A holder whose relay hung up kept the state open until a reconnect, while
the call's test refused its hint `ENOTCONN` at once. `hammer2_lease_hint()`
sends only past its test of an open state and a connection, and in the
`copy` cell's holder log of 1.0.153's batch
(`fixtures/wire-run-20261214-080804-a.klog`) it printed `error 107` twice
after the hang-up. One figure is kept a member, and the one read is the `(k
- 1)`-th largest among the members whose link can carry a request; a member
  with no figure in this term counts as having the holder's own room.
  `statfs` still reports the holder's first device, so `df` on the holder
  shows room the gate refuses, as it does for a local two-master cluster; it
  moves with the next change to `hammer2_statfs()`. A member that sends a
  small figure makes the holder refuse writes with `ENOSPC`, which adds
  nothing to what an admitted member can do by withholding `VERIFIED`.

### Still to read

- What the replica's pass leaves on a full device, over many rounds.
  One round is read (1.0.154, F1's `late` arm): the pass fails
  unverified, keeps its target, sends no `VERIFIED`, both images check
  clean, and an unmount whose last sync failed no longer leaves a chain
  naming the freed PFS. A failure path met round after round, with the
  replica on the smaller volume, is the reading of 3.2.6's cell; the
  term record needs no allocation (section 2).

## 6. What an `fsync` on the holder waits for

### What is fixed already

- Decision A, shape 5 (`doc/CLUSTER_PROTOCOL_DESIGN.md:1538-1540`): "An
  `fsync` on the holder returns when a majority including the holder has
  stamped at or above that flush's tid, Dillon's phase-2 mode."
- Dillon (the design document, lines 683-776): four wait modes, and
  the default for `fsync` is the phase-2 acknowledgment, "which at least
  guarantees that a network failure after that point will not disrupt
  operations issued before the fsync". He also says what it is not: a
  quorum-verified flush to media is not what a system call waits for.
- Decision D (`CLUSTER_PROTOCOL_DESIGN.md:1855-1857`): `async` and
  phase 1 are refused `EINVAL` on a PFS with a remote element until
  measured. A decision, not yet code: no such refusal is under `src/`
  (searched `async` in `hammer2_vfsops.c`: none in the option path). On
  Linux `async` is the default and a generic flag the VFS consumes, so the
  refusal has no flag to test until a second acknowledgment mode
  exists; the mode and its flag are written together.
- With two masters the majority is both (`CLUSTER_PROTOCOL_DESIGN.md:1552`).

### What changed under it since the cluster note was written

The note's sentence was written when `fsync` flushed one inode's chains
and left the commit to the syncer. Since 1.0.102 an `fsync` commits, on
a lease holder always the whole PFS: `hammer2_vop_fsync()` writes the file's data and chains, then
`hammer2_fsync_commit()` (`hammer2_vnops.c:1548-1571`) runs the PFS sync
and the device sync, shared between concurrent callers by a ticket: a
caller whose ticket a finished commit covered returns without running
another. Three consequences for the lease:

1. **The local half of the acknowledgment exists.** "The holder is at or
   above the flush's tid" is what `fsync_done >= ticket` already says,
   durably, with the cache flush after the header.
2. **The ticket is the right unit for the remote half too.** One
   replication round covers every ticket at or below the newest one
   taken before the round's cut, so sixteen callers cost one pass and
   not sixteen. The remote wait belongs inside `hammer2_fsync_commit()`,
   after the local commit, under the same `fsync_lock`.
3. **"That flush's tid" needs a definition that survives C1.** A tid the
   flush propagates cannot be compared across hosts
   (`CLUSTER_PROTOCOL_DESIGN.md:1713-1728`). What can: within one term
   every tid a replica holds was copied from the holder's counter
   (`CLUSTER_PROTOCOL_DESIGN.md:1517-1520`), and the pass reads a snapshot, so the replica's
   answer is "verified against the holder's snapshot cut at C". The
   holder then needs only to know that its commit preceded C on its own
   host, which is a local ordering and no cross-host tid compare.

### The mechanism this suggests (a candidate, not a design)

Written before the reading below it; items 1, 2 and 4 there correct
steps 2 to 4 here, and the corrected shape is "The wire, two shapes".

The replica's thread today polls every 5 s or wakes on a flag
(`hammer2_synchro.c:1956-1962`), takes a snapshot of its source over the
wire, runs the pass and deletes the snapshot. The snapshot is itself a
sync of the source (`doc/SYNC_DESIGN.md`, the residue veto paragraph:
"the snapshot helper already syncs before it cuts").

1. `fsync` on the holder: data, chains, local commit, as today. It takes
   its ticket T.
2. The caller holding `fsync_lock` sends each replica one request, "pass
   now, unpruned, term N", and records the newest ticket taken, K.
3. Each replica's thread wakes on the request in place of its poll,
   snapshots the holder (the holder's snapshot ioctl syncs, so the cut
   is after every ticket at or below K), runs an unpruned pass, flushes
   its own volume to the header with the cache flush, and answers
   "verified, term N, cut C".
4. The holder returns 0 to every ticket at or below K once a majority
   counting itself has answered for term N; else the bound's errno.

What this buys: no tid crosses hosts except inside the pass, which
already compares the source's own tids; group commit carries over; the
replica's answer is durable because its flush precedes it.

What it costs, and has to be read before it is recommended:

- An acknowledged `fsync` costs a snapshot (a sync on the holder), an
  unpruned pass and a flush on the replica. The cluster note's reading
  of one pass against the 5.12 s cadence, and the 3.0b exit's figure for
  the unpruned pass (11.3 s for a million files at 1.0.72), are the
  numbers section 1 has to restate at the current tree. If the round is
  seconds, phase 2 as the default `fsync` is unusable for an interactive
  load and the alternatives below matter.
- The holder's snapshot ioctl takes `hammer2_mntlk` and each request a
  peer sends holds it until answered (the security table's row "a peer's
  hold on the host"), so replication rounds serialize against mounts on
  the holder.
- A round already running when the request arrives was cut before K and
  cannot answer for it. The thread needs "run again after this one",
  which is the ticket logic again on the replica's side.

### Alternatives the note must cost beside it

- **(i) The pass as above** (the archive's default).
- **(ii) Ship the flush's blocks, not a pass.** Smaller per `fsync`, and
  it is the transaction log Dillon made "a separate development task"
  (`:778-781`); the cluster note's shape 4. Out of P8 by decision A.
- **(iii) `fsync` returns at the local commit; replication is
  asynchronous; an explicit call waits for the majority.** What
  DragonFly's mode (1) or (2) would mean here. Refused today by decision
  D (`EINVAL`), and it breaks the "A dies after commit acknowledgment"
  cell: an acknowledged write would be on one media.
- **(iv) Bound the round, not the mode**: phase 2 as default with the
  bound's errno when the round overruns, and a mount option that takes
  the holder's local commit as enough for a named PFS. A weaker promise
  the administrator chooses per mount, which Dillon's wait modes are.

### Read since, and what each changes above

1. **The pass's flush does not write the replica's volume header.** The
   comment above the pass-end flush (`hammer2_synchro.c:622-632`) says the
   thread flushes its element from the slave's PFS root down "and flags the
   root's parent so the next flush of the device writes the volume header".
   The verdict (`:1629`) follows that flush and nothing after it writes a
   header.

   So step 3's "flushes its own volume to the header with the cache flush"
   is not what the pass does today: a verified pass is on the replica's
   device and unreachable from its header until a later sync. The
   acknowledgment needs the commit an `fsync` runs, `hammer2_vfs_sync_pmp()`
   then `hammer2_vfs_sync_devs()` (`hammer2_vnops.c:1557-1561`), on the
   replica between the verdict and the answer, and an error from either
   withholds the answer.

   The PFS sync reports a failed header write only in `pmp->fsync_err`
   (section 2's write order, step 3), so the replica samples that sequence
   before its commit and checks it after, beside the device test; a failure
   there withholds `VERIFIED` as the term write withholds a grant. A new
   obligation; the pass's cost in section 1 gains that commit.
2. **The snapshot is a sync and returns the holder's own tid.**
   `hammer2_pfs_snapshot()` runs `hammer2_vfs_sync_pmp()`
   (`hammer2_ioctl.c:1101-1110`), opens a flush transaction and takes
   `mtid = hammer2_trans_sub(pmp)` (`:1134`, `:1161`); the server sends
   it on the closing frame (`dmsg.h:623`, the feed's `tid`). The server
   keeps one entry per snapshot it took for the link, keyed by the
   snapshot's own fresh cluster id (`hammer2_remote.c:721-764`).
   So the cut has a name both ends already hold, the snapshot's cluster
   id, and "that flush's tid" can be dropped from the mechanism: the
   holder records, in the entry, the newest `fsync` ticket taken before
   the snapshot's sync began (the rule `hammer2_fsync_commit()` already
   states, `hammer2_vnops.c:1536-1540`), and the replica's answer names
   the snapshot by its id. No tid is compared across hosts, and a ticket
   never leaves the holder.
3. **Every served request holds `hammer2_mntlk` from the PFS's lookup to
   its closing frame**, bounded by `remote_timeout_ms`
   (`hammer2_remote.c:871-885`, `:966-970`), because `hammer2_pfs` has
   no reference count. A request that waits for work (a long poll)
   cannot be served that way.
4. **Requests flow one way.** Every HM2 command is sent by the element's
   reader and served by its holder: the 21 XOP descriptors, `SNAPSHOT`
   and `SNAPDEL` (`dmsg.h:640-659`). Nothing the holder's kernel sends
   opens a transaction on the replica.
5. **The idle test already answers the no-change case in one request.**
   A pass whose source root's block table and meta equal the last
   verified snapshot's returns without a snapshot (`hammer2_synchro.c:1356-1394`), after one read of the source's root (`:1252-1290`).
   The holder cannot tie that read to a ticket, so the answer for an
   idle round has to come from the holder's side: it compares its own
   flushed block table with the one recorded for the last acknowledged
   snapshot and, equal, the ticket is covered with no round at all.
   The comparison is made inside `hammer2_fsync_commit()` after the
   local commit that covers the caller's ticket, and it credits only
   the tickets that commit covered (`fsync_done`), never one taken
   after it: a later ticket's data may be in no flushed table yet, and
   it gets its own commit and its own comparison.
6. **A refused delete defers `SNAPDEL`** to the next pass or the unmount
   (`:1752-1764`), on a try of the replica's own `hammer2_mntlk`. An
   answer that rode `SNAPDEL` would inherit that, so the answer is its
   own command, sent at the verdict.
7. **Verified today means the unpruned pass**, narrowed in its later
   rounds by 1b (`:1590-1642`); lever 2's pruned pass is on its branch
   and writes no acknowledgment by the archive's rule. `kept` ends the
   rounds unverified (`:1611`, `:1705`); under the lease a replica takes
   no frontend write, so a kept chain is a demoted holder's and section
   7's.

As built, row 7's first part: item 1's commit runs in the verified arm of
`hammer2_sync_pass_snap()` on a lease replica, after the level record,
through `hammer2_fsync_commit()`, the `fsync` path's commit, which the
replica's read-only frontend never reaches. `pmp->fsync_err` is read on
the sync thread's own cursor, as each descriptor reads it at `fsync`. An
error recorded since the last verdict fails this one, and a later commit
reads as success. A sample taken at each commit, the term write's shape,
would read an error left unseen as new at every verdict after it, since no
descriptor of a read-only replica advances the sequence; the first build
read nothing. The `copy` cell reads L's files on the replica's device right
after the verified pass and before any other sync, which the module before
it did not; one pass's commit read 6.9 ms on the debug build, against
section 1's estimate of 2.4 ms.

As built, row 7's second part: after that commit returns 0 and before
the snapshot's delete, the replica sends `VERIFIED`, a fifth HM2
command past the descriptors served by the lease commands' admission
(A1, the MASTER row, the MASTER span), its aux the replica's record
read after the level write. It carries no snapshot id: a link holds
one snapshot entry per source, so the holder finds the entry by the
PFS's cluster id and the record's cut, which is the tid the snapshot's
closing frame carried, and credits it only when the record's
`data_term` is the term the holder holds. Credit raises the PFS's
acknowledged tickets to those read just before that snapshot's PFS
sync; anything else is answered `STALE` and logged. Nothing waits on
the count until the third part.

As built, row 7's third part: `hammer2_vop_fsync()` keeps the ticket its
commit took and, that commit having returned 0, waits in
`hammer2_lease_ack_wait()` after the freeze's count ends and under no lock,
until the acknowledged tickets reach it (0), the holder's term ends under it
(`EIO`, recorded in `fsync_err`), the bound passes (`ETIMEDOUT`,
unrecorded), or a fatal signal arrives (`EINTR`). The bound is the module
parameter `lease_ack_ms`, 30000 by default, above one poll and one pass at
the cells' sizes; section 1's worst row at a user's tree size is what sets
it, and that reading is still owed.

While a descriptor is open the remount to read-only is the one event that
ends a holder's term (an unmount is refused while one is open, and the
election writes the term only at a mount, read-only throughout), and it
wakes the waiters.

A commit that changed nothing waits for no round: each credit keeps the
acknowledged snapshot's root blockset, and the holder compares its own PFS
root with it, at entry and again after every credit that does not cover its
ticket, since a credit for a lower ticket of the same tree can land while it
waits. The root's own fields (its mode, owner, times and quotas) are in no
blockset, where every other inode's are in its parent's, so a credit keeps
those beside the blockset and the compare reads both, by the function the
replica's idle test uses. Before 1.0.172 it read the blockset alone, and a
change of the root's mode was acknowledged up to one poll before the replica
held it. Since 1.0.173 the compare takes a credit of the term the `fsync`
runs in and no other.

The PFS keeps its last credit while its device is open, so a term taken
after the replica's media was replaced would have answered an unchanged tree
from the media that is gone. The first `fsync` or `syncfs` of a term
therefore waits for one round.

Two of this section's requirements are not in this part and remain row 7's:
the hint (W1'), so a holder's `fsync` waits for the replica's next 5 s poll
and its pass, and `syncfs`, whose `->sync_fs` runs under `s_umount` and
returns without waiting. Decision D's `EINVAL` waits for a second
acknowledgment mode, since until one exists it has no flag to test. The
bound's control is a link hung up rather than a held pass: with
`lease_ack_ms` at 10000 the `copy` cell's third write answers `ETIMEDOUT` in
10 to 20 s, and an `fsync` waiting when the holder remounts read-only
answers `EIO` before it.

As built, the hint (W1'), as a lease command and not the one-way frame
sketched above: `HINT`, the index after `VERIFIED`, sent by the holder's
`fsync` after its commit and before its wait, from its member device's link,
the connection device counted for the ask as the election's is, and served
by `hammer2_remote_lease()` under the lease commands' admission. The server
signals the receiver's own slot thread with a new bit, which the thread
clears before the pass it asks for, so a hint landing during a pass runs
exactly one more and any number of hints run one pass at a time.

The ask's reply is not waited on beyond its own bound, and the wait's
deadline is taken before the send, so a slow link spends the bound and never
extends it; a hint that fails (the link down, `ENOTCONN`) costs the
replica's 5 s poll. Taking the route through the lease commands rather than
a frame on the open `LNK_CONN` keeps the carried receive path and its
admission unchanged.

On the `copy` cell the holder's two `fsync`s returned in 137 and 76 ms on
the debug build, against 1,713 and 4,930 ms with the debug build's
`lease_hint_off` set.

A hinted pass takes no idle test (1.0.172). Until then a replica whose
source root equaled the one it last verified slept on, and a holder
whose own compare could not answer waited out its bound for a tree the
replica held, at every call until something was written. Three routes
lead there: the holder's 30 s sync commits a write no `fsync` asked for,
and the pass that copies it credits no newer ticket, so the holder keeps
no root for it; the holder's mount is replaced and has seen no
`VERIFIED`; and a `VERIFIED` or the commit before it is lost. The hint
stays with the thread until its `VERIFIED` is answered, and such a pass
is pruned to nothing. A lost hint therefore costs the poll, and the
bound where the tree is one the replica calls unchanged; the next call
sends another. The cell is `cluster-wire.sh H2_LEASE=quiet`.

As built, `syncfs` (1.0.153): `hammer2_sync_fs()` with `wait` set commits
through `hammer2_fsync_commit()`, as `fsync` does, keeps the ticket that
commit took and waits on it in `hammer2_lease_ack_wait()` with the same
bound and errnos, but only while the superblock is active and not frozen.

Both exceptions are the kernel's own callers of `->sync_fs` under conditions
where a wait would be wrong. An unmount's sync runs after `s_active` has
reached 0 (`fs/super.c:556`, `:702`), so an unmount with the replica gone
does not wait out the bound. A freeze sets `SB_FREEZE_PAGEFAULT` before
its sync (`:2245`, `:2249`), so a freeze, and a `syncfs` on a frozen
filesystem, return at once. Without the frozen test the freeze itself waited
the bound and failed. The port's own callers, the syncer's work, the
read-only remount and `hammer2_sync()` under the ioctls, go through
`hammer2_sync_filesystem()`, a copy of the kernel of record's
`sync_filesystem()` whose `->sync_fs` calls never wait: the remount ends the
term, and a sync that waited there would wait on the round its own remount
ends, and fail it.

`sync(2)`, suspend and `emergency_sync()` reach `->sync_fs` with `wait` and
wait on a holder as `syncfs` does, their errno discarded; this is accepted,
as an NFS client's commit is. Its control is the link hung up, as `fsync`'s:
the `syncfs` cell's second `syncfs` answers `ETIMEDOUT` at the bound.

### The wire, two shapes

Both add one answer command past `SNAPDEL`, `VERIFIED`: the snapshot's
cluster id and the term, sent after the replica's commit (item 1),
served under the lock like any request, crediting the entry's ticket to
the PFS and waking `fsync`'s waiters. They differ in how the replica
learns there is work:

- **W1, the holder asks.** The holder opens a transaction on the
  replica: "pass now". It is what the archive's default says, and it is
  the first request in the reverse direction (item 4): the replica's
  kernel grows a server for one command, the node-type rule gains a row
  (a MASTER span may ask, a SLAVE span may not), and the security table
  gains what a holder can make a replica spend.
- **W2, the replica waits.** The thread's 5 s sleep
  (`hammer2_synchro.c:1956-1962`) becomes a request parked on the
  holder, answered when a ticket is taken past the last acknowledged
  cut or at the poll's bound. Replica-initiated like every other
  command, no reverse server. Its cost is item 3: the parked request
  must hold the link's state and not the PFS, so it is served outside
  `hammer2_mntlk` on the link's own lifetime (`hmp->remote`), and the
  holder's `fsync` wakes it through `pmp->pfs_hmps[]`, which is the
  slot rule's read (`CLUSTER_PROTOCOL_DESIGN.md`, the slot lifetime
  rule). One parked request per link is a bounded hold by a peer and
  goes in the security table as that.

Read after that paragraph, and it moves the lean:

- The server's queue is ordered, one request at a time for the device
  (`alloc_ordered_workqueue("hammer2-srv", 0)`, `hammer2_remote.c:172`).
  A request parked as a work item would hold back every other request
  on the link, a slave mount's uncached reads among them. So W2's
  parked request cannot be a work item: it is admitted at the reader
  (`hammer2_remote_rcvmsg()`, `:408-421`), left on `reqq` unqueued, and
  queued by the event that answers it. The quiesce wakes every request
  on `reqq` and then flushes the queue (`:215-220`), which closes a
  running request and would not close one that was never queued, so the
  quiesce gains an arm. That is a second request lifecycle in the
  server, beside the one increments 14 to 17 spent four rounds making
  safe.
- The server is symmetric: every device with a link has one
  (`hammer2_remote_init()`, `:166-189`), the replica's included. So
  the reverse direction of W1 needs no new server, only a command the
  replica's reader admits.

- **W1', a hint.** W1 with the transaction taken out: the holder sends
  one one-way message, "work for cluster C", after its local commit.
  The replica's reader hands it to its queue, the work item finds the
  slot's thread under the lock and signals it as `hammer2_thr_remaster()`
  signals one (`hammer2_admin.c:1409-1413`), and nothing is answered. A
  lost hint costs the wait until the 5 s poll and nothing else, since
  the answer that releases an `fsync` is `VERIFIED`, which the replica
  sends. C15 applies: the carried receive path ignores a one-way
  message, so this is one marked arm in `hammer2_rcvdmsg()`
  (`CLUSTER_PROTOCOL_DESIGN.md:1441-1447`). What a holder can make a
  replica spend is one pass at a time, which the thread already bounds;
  a hint that arrives during a pass sets the flag and the thread runs
  once more.

Lean: W1'. It adds one arm and one flag, no parked state and no reply
to lose, and the only thing it can fail to do is be fast. W2 is kept as
the alternative if a one-way message proves unwelcome in the carried
receive path.

How the holder sends the hint: as `hammer2_volconf_update()` sends a
row (`hammer2_iocom.c:582-619`), a message allocated on the device's own
open `LNK_CONN` state, `hmp->iocom.conn_state`, under `msglk`, sent only
when the link's record binds the row's cluster id, and queued with
`kdmsg_msg_write_locked()`: a one-way message inside the connection's
transaction, needing no connection device. The holder's device is the
one a replica's link reaches, so the hint and the election's frames from
the holder take this shape; a frame that needs an answer (a term
request from the holder in a handover) opens its own transaction on the
same state, which the volconf message does not.

The ticket rule holds with the snapshot taken by the server's work item
and not under `fsync_lock`. The entry reads `fsync_ticket` before the
snapshot's sync; a ticket taken between that read and the sync is
committed by the sync and not credited, so its caller waits one more
round, which is late and never wrong. The opposite order, a ticket read
after the sync began, could credit a ticket whose data the sync did not
take, and is the one the entry must not use. The read stays on the
holder's side under every shape: W1' moves only the wake, its hint
names no ticket, and the snapshot that the read precedes is still the
replica's request served by the holder's work item. A caller takes its
ticket after its own data and inode flush
(`hammer2_vnops.c:1617-1638`), so a ticket at or below the value read
names data already in the chains the sync then takes.

The acknowledgment's bound, the wait after which `fsync` returns
section 9's `ETIMEDOUT`, is its own module parameter, as the archive's
default 6 has it, and is not `L`. `L` is `remote_timeout_ms`
(section 8), 10 s, which is below section 1's unpruned pass at a
million files (11.3 s alone, about 22.6 s at worst): an `fsync` bounded
by `L` would time out on every round of such a tree. Its default is set
from section 1's worst row at the tree size the cells use, and the
reading that sets it is 3.2's. A default read from the figure it must
exceed proves nothing about the bound itself, so its control is two
arms at one setting: a round held past it (the replica's pass held by a
debug hold) must return `ETIMEDOUT` at the bound and not before, and a
round finishing under it must return 0.

`syncfs` takes the same round. On a lease PFS `->sync_fs` with `wait`
set takes a ticket after its local commit and waits on it as `fsync`
does, with the same bound and section 9's errnos; without `wait` it
waits for nothing, which is the first of `sync(2)`'s two calls. Its
control is `fsync`'s with `syncfs` in its place: the replica's pass
held, `syncfs` on the holder returns only at the bound.

### Still to read

- Step 7b's exit reading for the unpruned pass at the current tree, and
  the replica's commit added to it (item 1).
- Settled since: an answer naming an older term than the holder's is
  not counted, since it says nothing about this term's cut, and the
  round waits for the others or the bound. One naming a higher term is
  not counted either. It was to end the holder's term; as built it does
  not, and the holder's own bound does (section 7, "What sets the state,
  and what it discards"). The caller is answered `ETIMEDOUT` or `EIO`,
  whichever of the two bounds passes first. Never 0 either way.

## 7. Demotion, and ordering across a term

### The obligation, as the cluster note leaves it

A holder H that lost term T has, on its own media and in its own memory,
writes no majority holds. Three facts make them hard to remove:

- they reached H's media whatever any flag says (C13), and the core has
  no undo (C3);
- H's frontend outlives the term: open descriptors, dirty folios,
  `MODIFIED` inodes whose meta the carried sync writes back whole
  (`hammer2_inode.c:1942-1952`; the pass itself calls that sync,
  `hammer2_synchro.c:1534`), which is C5 on H's own host;
- the pass keeps a target chain it reads as newer than its source, at
  three arms (`:2286`, `:2608`, `:2722-2735`, enumerated below), and H's stray writes are
  newer by H's counter. The cluster note: "decision B's raise cannot
  order them, since tids never carried to the majority are never raised
  past" (`CLUSTER_PROTOCOL_DESIGN.md:1571-1573`).

### A candidate for the ordering: the cut is the fork point

Section 3's record gives each replica a durable `cut`: the transaction
id H's snapshot took for the last pass that replica verified
(`hammer2_ioctl.c:1161`). When replica W wins term T+1, its tree is H's
at cut C_w. Everything the two lines share was written by H below C_w,
and that is enough to order them with two rules and no new field.

**Rule 1, the winner's counter starts above its cut.** Before its first
write in T+1, W raises `pmp->modify_tid` to at least C_w + 1. Every tid W
holds was copied from H's snapshot and is at or below C_w (C_w is the
snapshot's own transaction, which modifies the PFS root's meta,
`hammer2_ioctl.c:1169-1174`, so a copied tid equal to C_w is not excluded;
it is the same value the pass records as its next cut, `root_tid` at
`hammer2_synchro.c:1643`). So this is the counter raise the cluster note
asks for (`CLUSTER_PROTOCOL_DESIGN.md:1731-1737`) with its bound named.

That holds for what W verified. It does not hold for a pass W began after
its last verdict and did not finish: those rounds copy chains of a later
snapshot of H's, with tids above C_w, and they are in W's memory and, once
any flush writes W's header between rounds (`hammer2_synchro.c:622-632`
marks the root for it), on W's media beside the old cut.

So the raise is to one above the larger of C_w and W's PFS root's
`modify_tid`, which the flush keeps at or above every tid beneath it (C1)
and from which a mount already reseeds (`hammer2_vfsops.c:2252-2253`). It
follows that W issues no tid at or below C_w, nor at any tid its tree holds,
ever.

What the unfinished pass left is H's data of a cut past C_w, none of it
acknowledged through W, and it stays on the line as unacknowledged writes
do; the demotion pass below compares it on H like any chain at or above C_w.

The PFS's inode allocator is the second counter W must start above. It
is set from the root's `pfs_inum` as an element joins and written back over that
field by every flush, and a pass from another host copies H's inodes
with their numbers without moving it, so W's first create took a number
it had copied and failed `EEXIST` (row 8's promote cell, the first run
of a promoted holder's write). A verified pass from a remote source
raises the allocator to the snapshot root's `pfs_inum`, which the
snapshot sets above every inode it holds, before its level and commit,
so the number reaches W's media with the cut it verified. A local
cluster shares one allocator and is left alone.

**Rule 2, the demotion pass trusts tid equality only below the cut.** A
member whose record says `held` in a term older than its source's is a
demoted holder, and its first verified pass in the new term runs with two
changes. A target chain whose `modify_tid` is at or above C_w is treated as
different from its source whatever the source's tid, and the keep arms are
off, so nothing on the target survives for being newer. H does not have to
have kept C_w; it learns it from W. No frame carries it today: the
snapshot's closing frame carries the new snapshot's own tid, which is W's
counter in T+1 and above C_w, and its generation (`dmsg.h:615-626`). So the
holder's answer to a ping or term request that names a higher term than the
asker's carries the holder's record from its election, `(term, cut)` with
the cut C_w (section 12's command table). H's demotion pass refuses to
run without one: a demoted holder with no C_w runs no pass, since the
ordinary compare would keep its stray writes.

Why that removes H's stray writes and nothing else:

- A chain H wrote after the cut carries a tid above C_w, since the cut
  is C_w, the value it took from H's counter. The flush raises every ancestor to the
  largest tid beneath it (C1), which is the one place that propagation
  helps: the path from the root to each stray chain is marked at or
  above C_w, so the pass descends to it. A chain H deleted after the
  cut left its parent modified at the delete's tid, which is H's own
  transaction's after the cut and so above C_w (`hammer2_chain.c:3569`), so the parent is marked the same way and
  the pass puts the key back.
- A transaction of H's that began before the cut and reached H's media
  after it has a tid below C_w and is not in the snapshot W verified:
  the stalled writer `doc/SYNC_DESIGN.md:1345-1353` records, with no
  bound on how long it stalls, which is why lever 2 could not prune by
  the cut. Rule 2 does not prune by the cut either: below C_w it falls
  back to the ordinary compare. W lacks the key or holds an older tid
  for it, so the leaf differs; W cannot have written that key at the
  same tid, by rule 1; and with the keep arms off the source wins.
  What has to be read is whether the ordinary compare reaches that
  leaf: the pass skips at an inode whose tid matches, and the stalled
  write's inode is re-stamped only if the frontend's sync of its meta
  ran after the cut. That is the unpruned pass's own property inside a
  term and is not new here, but this rule leans on it, and no reading
  on record shows it: the stalled-writer cell below is the first.
- A chain the two lines share has one tid on both. Below C_w it is
  skipped as it is today; at C_w, which only the snapshot's own write
  can carry, rule 2 compares it and rewrites the same bytes.
- What W wrote in T+1 carries tids above C_w. If H holds the same key
  at the same tid by coincidence, H's is at or above C_w and is
  replaced by rule 2.

A third member that was a replica in T needs rule 2 too, whenever its
last pass of T did not finish. That pass copied chains of a snapshot of
H's later than C_w, carrying H's tids above C_w, and rule 1 raises W's
counter above W's own tree and not above theirs, so W can write the
same key at the same tid and the leaf compare advances past it with H's
bytes left on the replica. And an inode that pass left at its source's
tid over a kept or failed key reads equal to W's (the C2 reading,
the record's entry "A restarted slave kept a key under an inode that read as its master's"). So the first verified pass of every member in
a new term runs rule 2 at the new holder's C_w with every inode
compared (the pass's rescan-all), the demoted holder's being one case
of it. A replica whose last pass of T verified at C_w or earlier holds
only H's tids at or below its cut, and the rule then changes nothing
for it but the cost of one full compare.

A holder re-elected after its own restart needs neither rule either: it
is the line. Its counter reseeds past every tid on its media (since
3.2.1, from the root's block table at the attach; at this tree from the
root's own tid, `hammer2_vfsops.c:2252-2253`, which lags them), and what
it lost in the crash is on no member, since a snapshot serves only what
its sync wrote.

What this costs: the demotion pass is a full, unpruned, unnarrowed pass
over the marked paths, once per demotion. What it needs proved before it
is believed, each a cell with a control:

- that every arm of the pass that skips on a tid reads the rule
  (`hammer2_sync_pass()` and the arms under it; to enumerate from the
  code, not from the cluster note's three);
- that lever 2's pruning and 1b's narrowing are off for it (a pruned
  pass acknowledges nothing already; this pass must also not narrow);
- that H's own flush cannot lower or re-stamp a marked path between the
  demotion and the pass (C2's three sites stamp at the transaction's
  tid, which on a shut-down frontend has no transaction to come from;
  to read);
- that the stamps the pass's own insert and destroy arms leave on a replica,
  at mtid 0 today (C2, `CLUSTER_PROTOCOL_DESIGN.md:1534-1537`), cannot make
  a chain of W's compare equal to a stray one of H's in H's demotion pass.
  Read in the record's entry "A restarted slave kept a key under an inode
  that read as its master's": the leaves carry the source's tid already, and
  what the zero stamps leave is an inode reading equal over keys it does not
  share, which the every-inode compare of each member's first pass in the
  new term answers. That rescan-all is built for the stage-2 case first, as
  3.2.1, before rule 2 is believed;
- that the compare reaches a stalled writer's leaf: a block of H's that
  took its transaction id before the cut and landed after it. Settled.
  The first pass of a member in a new term compares every inode, so no
  inode's tid hides the leaf. At one key a different tid is a difference,
  whichever is the later, and a key W lacks goes, the keep arms being
  off. That leaves one tid with two contents, which below C_w takes a
  term this member missed (the paragraph on three members below): H draws
  an id for each operation, and W's own are at or past C_w.
  `H2_LEASE_DEMOTE=small` writes a block of H's at an id below the cut
  after the last pass that verified, by `write_tid_next`, and reads W's
  bytes there on both after the demotion pass. The N8a.3 hold does not
  make the shape: the pass's sync waits the held writer out. An inode
  whose meta H's carried sync writes after the state is set carries that
  sync's tid, above C_w;
- that a demoted holder with no C_w runs no pass (the refusal above);
- the control: rule 2 off, H cut off mid-write and returned, and a key
  H and W both wrote in the gap survives on H with H's bytes.

As built by row 8's third increment, in `hammer2_sync_pass_snap()`. A
replica whose own record says `held` asks its source slot's record by
LEASEREC before the idle test (`hammer2_lease_source_rec()`, over the
connection device, with no lock held) and runs no pass, with a line
saying why, unless the source holds the term at a later data term; a
held element runs no idle test. Under `hammer2_mntlk` it reads its
record again and that the source slot is still the device it asked,
applies rule 3 to the source's term, and starts the pass as
rescan-all, which also keeps it unpruned; its rounds do not narrow.
The first round runs with the rollback's fields at the cut the
source's record names, C_w: a target chain at or past C_w compares as
different whatever its tid, and the keep arms are off. The verified
pass records the level, which clears `held`, as any replica's does.

One departure from the text above: the keep arms are off in the first round
only.

A chain round 1 replaced carries the holder's tid, which is at or past C_w
for every write of the holder's term, so a later round under the rule would
replace it again and the pass would never verify. And a later round with the
keep arms off would act on every chain this element's own flush raised past
its source's, the shape 3.2.1's wire cells read on a directory inode, every
round. Round 1 has destroyed every key the holder lacks and replaced every
chain at or past C_w, so the rounds after it are an ordinary replica's.

Among three members C_w is the fork point of a member that was in the term
before. One that missed a whole term left the line at an earlier cut, and
between the two cuts its strays and the holders' writes may share a tid
below C_w. Its first pass therefore also compares, at an equal tid, what the
two blockrefs say of a data block or a directory entry (method, size, check
code, or the entry itself) and copies on a difference; a block stored
without a check code is copied.

An inode needs no such test, a first pass stamping each from its source
whole. A key round 1 failed ends the pass unverified. The cell is
`cluster-wire.sh` `H2_LEASE=demote`, with rule 2 and the registration retry
each removed as a control, and `H2_LEASE_DEMOTE=lost` for the refusal of a
holder that answers no later term.

### The shutdown state, as far as this goes

Decision C fixed its acceptance list (`CLUSTER_PROTOCOL_DESIGN.md:1786-1812`): a flag of the
port's own, tested at every VOP that modifies, at `open` and `mmap` for
writing, at `write_iter`, `page_mkwrite`, `writepages`, and at the
reads; `fsync` never 0 after it; nothing of it a superblock flag (C12).

What the port already has that is close, and is not it: a device marked
in error (`hmp->wrerror`, 1.0.116) refuses writes, writes no header and
has its dirty folios discarded at the next sync. That is the right
behavior for H's frontend and the wrong object: the demoted holder's
device must stay writable, because the pass that repairs it writes it.
So the state is the PFS's, set when the term is lost, and it has to do
three things the device mark does for a device:

1. refuse at the frontend's entries (decision C's list), `EIO`;
2. drop the dirty file folios instead of writing them. The
   `MODIFIED` inodes are left to the carried sync, unchanged: what it
   writes after the loss is read below ("Chains the frontend modified
   before the state was set"), and the stalled-writer cell decides it;
3. leave the sync thread's own writes alone, which are chains and not
   frontend state.

Item 2 departs from the archive. The archive's section 7 asks for "the
carried inode sync stopped on a demoted mount (a carried line)", and decision C's text says the pass overwrites
the demoted holder "once that sync is stopped"
(`CLUSTER_PROTOCOL_DESIGN.md:1806-1809`). Under rule 2 the stop is not
needed: whatever the carried sync writes after the loss carries a tid
from H's counter, above C_w, and the demotion pass replaces it, so the
note keeps the carried line unmoved. Stopping it stays the fallback,
taken if the stalled-writer cell shows a write the pass does not
remove; the cluster note's sentence is amended in the commit that adds
this note, to name rule 2 as the answer and the stop as its fallback.

Leaving it: a demoted holder becomes a replica, whose mount is the
read-only kind section 4 defines. Whether a shut-down mount can be
turned into that in place, or must be unmounted and mounted again, is
open; the default is the second, the one ext4 and XFS take after a
shutdown, with the cost stated: descriptors held by processes on H are
dead until they reopen.

As built by row 8's first increment (1.0.164), for the bound alone:
`hammer2_lease_down()` compares its clock with the term's bound under the
clock's lock and latches `pmp->lease_down` once, recording `EIO` in the
PFS's `fsync_err` and printing one line; the unmount clears it. Nothing
sooner sets it, among any number of members: a later term needs the grants
of a majority, each given only once that member's promise to this holder ran
out, so the renewals the bound rests on have stopped before another term is
won. A device in error sets it where the failure is read (section 14, "The
holder's media failure, as built").

The modifying entries refuse through `hammer2_pfs_refuses()`, the device
mark or the state, and `open`, `mmap`, the two reads, `readdir`, `llseek`,
`fiemap` and `readlink` refuse whatever the mode, as XFS refuses `open`
(`fs/xfs/xfs_file.c:1831`), `readdir` (`fs/xfs/xfs_dir2_readdir.c:523`) and
`readlink` (`fs/xfs/xfs_symlink.c:42-43`) and ext4 a forced shutdown's
`mmap` of either kind (`fs/ext4/file.c:912-915`); `stat` still answers. A
mapping made before the latch faults nothing in after it, cached or not
(`->fault` answers `SIGBUS`, and `->map_pages` maps nothing so the fault
reaches it), where ext4 and XFS leave `filemap_fault()` unguarded: a page
the process already has mapped stays readable until it unmaps.

A waiting `fsync` wakes at the latch, `->sync_fs` answers `EIO` after its
body, and a remount that changes the read-only state is refused `EROFS`, as
ext4 refuses one while shut down (`fs/ext4/super.c:6822-6826`). Item 2
departs: `writepages` answers `EIO` and leaves its folios dirty, as ext4's
does (`fs/ext4/inode.c:3012`), and the unmount's eviction drops them, which
is item 2 at the unmount rather than at the latch.

### The keep arms, at `77951990`

Three, all on the snapshot pass alone, all there because stage 2's
frontend writes the slave element beside the master:

1. an inode whose slave copy is newer than the snapshot is left for the
   next pass and counted kept (`hammer2_synchro.c:2286-2292`);
2. a key absent from the snapshot whose slave chain is at or above the
   previous pass's cut is kept rather than destroyed (`:2608-2650`);
3. a key both hold, the slave's newer than the snapshot's, is kept
   rather than replaced (`:2722-2738`).

Under the lease a replica's frontend writes nothing (section 4, R1), so
on a replica none of the three has a frontend write to protect, and a
kept count there means either a demoted holder's stray write or a
fault. That simplifies rule 2: the keep arms are off on every lease PFS,
not only in a demotion pass, and a kept count on a lease replica is a
line of its own. What rule 2 still needs is its other half, the
equal-tid skip trusted only below the cut, which is a property of the
compare and not of these arms.

### The equal-tid skips, at `77951990`

On the unpruned snapshot pass a target is skipped for agreeing with
its source at three places, and nowhere else:

1. **The idle test** (`hammer2_synchro.c:1362-1383`): the source root's
   block table and meta equal to the last verified snapshot's, and the
   target root's tid equal to the source's, and no snapshot is taken.
   A demoted holder's thread recorded nothing against W (its attachment
   is new, and its slot took no pass in its own term, section 4), so the
   test cannot hold on the first pass; rule 2 still turns it off for
   that pass, since nothing else needs to.
2. **The inode compare** (`:2258-2259`): an inode whose target tid
   equals the snapshot's is not scanned. Rule 2 adds one predicate: a
   target tid at or above C_w scans. A stray write raises its inode's
   tid to its own transaction's, above C_w, so the inodes holding stray
   keys are scanned.
3. **The leaf compare** (`:2746-2747`, falling to the match arm at
   `:2771-2777`): a key both hold at one tid advances both cursors. Rule
   2 sends a target leaf at or above C_w to the replace arm.

The rescan set (`:2269-2273`) and the root walk's continuation
(`:2266-2268`) only force a scan and need nothing. So rule 2's compare
half is two predicates and one switch, each a line of the port's own
in a function it already marks, and its control is the one listed
above.

### What sets the state, and what it discards

By the design three events end a holder's term, and each sets the state
(as built the third does, and a device in error; below): a renewal
refused by a majority, a `VERIFIED` that names a higher term, and the
lease's bound running out on the holder's own clock (section 8). A
holder cut off from every member sees only the third, which is why the
bound is computed on the holder's side and fails early, never late.

The device mark's discard cannot be reused. It truncates the whole
block device's page cache (`hammer2_io_discard()`,
`hammer2_io.c:1226-1236`, called for each device in error from
`hammer2_sync_fs()`, `hammer2_vfsops.c:4110-4116`), which is the cache
the demotion pass writes through and which other PFSs on the device
share. The PFS's discard is narrower, and its two halves differ:

- File folios are dropped mapping by mapping, over the PFS's own
  superblock, since `writepages` refuses under the state and a dirty
  folio would otherwise stay dirty and be offered again at every sync.
- Chains the frontend modified before the state was set need no
  discard: whatever H's flush writes after the loss carries a tid from
  H's counter above `C_w`, which rule 2 replaces, or is a transaction
  that began before the cut, the stalled writer above, which falls to
  the ordinary compare. The `MODIFIED` inodes item 2 lists are the same case, so the
  carried `hammer2_inode_chain_sync()` stays as it is. The demotion cell
  reads both: L's 100 files and its last one, made after the last pass,
  are gone or H's after it, and so is a block at an id below the cut.

### Still to read

- Settled since: C_w does not ride the higher-term answer. The ping's
  answer carries no cut; a demoted member reads the holder's by LEASEREC
  and beside each snapshot (section 17).
The demotion cell's reading is in section 13.

## 8. The lease's time

### The archive's obligation

The archive's section 8, for S7 and S5: a lease
duration, renewal over the keepalive, the bound after which a cut-off
holder stops serving reads and writes, and the rule that no new holder
is elected before that bound has passed on the old holder's clock as the
majority can bound it; a cell that reads it by relay silence.

### What time protects, and what it does not

The term fences writes without any clock. A replica verifies against,
and answers `VERIFIED` to, a source of its own term or higher only
(section 5); once a majority has granted T+1, no `fsync` of term T can
collect a majority, so an acknowledged write of an old holder cannot
happen after the new term exists. S1 holds on the term alone.

What the term cannot stop is the old holder serving its own readers:
reads of its own unacknowledged writes, and reads of data a new holder
has since replaced. That is S5 for any caller that took the cluster's
answer as current, and the cut-off holder blocking a cluster that has
moved on is S7. Time bounds both: the old holder stops before the new
one starts. So the clock is in the read path's safety and in S7's
liveness, and in no write's safety.

### What the tree has

A keepalive on the dialing side of a link only. A PROTO_2 link's client
sends `LNK_PING` as a `CREATE|DELETE` transaction every half bound, the
reply (the peer's `DMSG_ERR_NOSUPP` refusal) clears it, and a ping
unanswered for the bound ends the link
(`hammer2_remote.c:267-330`); the bound is `remote_timeout_ms`, 10 s by
default (`hammer2_vfsops.c:224-225`). The serving side keeps no time:
it answers the ping and records nothing. Under the lease the replica
dials the holder (section 5), so the holder is the serving side and
today learns nothing from a replica's keepalive.

### A candidate: renewal on the replica's ping, anchored on both sides

Each clock is assumed to run within a rate bound ρ of real time; no two
clocks are compared, only durations on one clock.

- The ping carries the replica's record (`term`, `data_term`, `cut`), and
  the holder's reply carries its term and one state: serving, or
  refusing because it cannot persist (its device in error, or the
  shutdown state). A refusal is no renewal, and the replica records it
  as such (section 14's first row). The replica treats a serving reply
  naming its own term as a renewal and anchors its promise at the moment the
  reply arrives, `r`; the holder anchors at the moment the ping arrived,
  `h`. The reply is sent after `h`, so `h` precedes `r` in real time
  whatever the clocks say.
- **The holder's lease** ends at `h_m + L` on its own clock, where `h_m`
  is the anchor of the renewal that completes a majority counting
  itself: with two masters the replica's last, with three the newer of
  the two replicas'. At that moment it enters the shutdown state
  (section 7), reads included, which is the bound the archive names.
- **A replica's promise**: it grants no term above T until `W` has passed on
  its own clock since its last renewal of T's holder.

  In real time the holder's lease, `L` on a clock running at least `1 - ρ`,
  ends no later than `h + L / (1 - ρ)`; the replica's wait, `W` on a clock
  running at most `1 + ρ`, ends no earlier than `r + W / (1 + ρ)`. With `h`
  before `r`, the old lease ends before any grant when `W >= L (1 + ρ) / (1
  - ρ)`. The argument needs `h` before `r`, which the message order gives,
  and nothing about the two clocks' readings.

  That is one replica against its own anchor. For the majority: the holder's
  lease rests on the `k - 1` replicas with the newest anchors, every one at
  or after `h_m`, and a new term needs `k` grants from members other than
  the holder.

  Two sets of `k` among `n < 2k` members meet, and the holder is not among
  the grantors, so at least one grantor is a replica whose anchor is at or
  after `h_m`; it grants only after its own `W` has run from its `r`, which
  follows its `h`. So no new term is granted before `h_m + L` has passed on
  the holder's clock, whichever replica renewed last.
- **A grant is a renewal.** The candidate anchors its first lease at the
  moment it sent the request, before any grant, and each voter anchors
  its promise at the moment it sends its grant.

`L` is `remote_timeout_ms` (10 s) as the holder reads it when it takes
the term, fixed for the term and carried in every renewal's reply, so a
later change of the parameter moves neither side's arithmetic. A replica
renews every `L/4` from a work item of its own that never waits for the
last answer: on the keepalive, which keeps one ping outstanding, a reply
queued behind feed frames held back the next renewal by as much. The
keepalive's own end of a silent link falls within one bound of the
replica's promise running out, though not at the same instant: `W`
exceeds `L` by the rate factor, and the replica waits that much longer
than the holder before it grants.

What it adds to the tree:

- a payload on `LNK_PING` and a reply-only one on its answer, 32 bytes
  naming the cluster, the term and `L` from the holder's renewal clock. The
  election publishes the clock before its grant writes the term, so the
  record itself would name term 0. The answer adds `CREATE` where its state
  has none, since the carried kernel refuses a one-way `PING` (C15) and a
  reply without `CREATE` on a state that never sent one;
- an anchor on the holder for each member, by the key serial its election
  counted;
- the shutdown test on the holder's frontend entries (section 7). No new
  message, no new link, no change on a link with no lease. Row 8c's part (a)
  builds the exchange and the anchors and enforces nothing; part (b) is the
  holder's bound and part (c) the replica's wait.

As built, part (b): the holder's lease ends `L` after `h_m`, the newest
member anchor that `k - 1` members' anchors, its own included, are at or
after (with two masters the replica's).

The first anchor is the moment the election sent its term request, set once
the grant has committed and only where no renewal anchored later, so a
renewal that beat the grant's answer is kept. The holder's serve tests the
bound before it moves an anchor: a renewal at or past it is answered
refusing, anchors nothing, and every renewal after it in the term is refused
the same way; the replica logs the refusal and anchors nothing.

A delayed work item prints the lapse once. At a 10 s delay the timer wheel
can run it up to 512 jiffies late, so the line is an announcement, and the
serve compares its clock with the bound itself. The shutdown state at the
bound came with row 8 (1.0.164, section 7), and the refusal at once of a
holder whose device is in error with 1.0.171 (section 14); `W` is part c's.

The cell is `cluster-wire.sh H2_LEASE=lapse`: the replica's next renewal
held 13 s on a live link, or with `H2_LEASE_LAPSE=grant` held 30 s from
before the remount that elects the holder, so the grant's anchor is the only
one.

As built, a member has one anchor and one entry in the table of credits,
found by its element's id and, for an id not seen before, by the key its
link proved. A key names one host and a host has one member of a
cluster, so a new id on a known key is that member made anew, and it
takes the place the old one had. A span is announced once: the link that
stood while the PFS was replaced goes on naming the old id, and the next
dial names the new one. Read as a member the holder had not met, the new
id got no anchor until the old one was `L` old, and with two masters
that is the moment the holder's own lease ends. An id that is new on a
new key still waits for the place of a member silent for the whole
bound. The cell is `cluster-three.sh H2_THREE=leave`, which dials again
after the replacement and writes 12 s later with no other member there,
and makes its last replacement on new keys.

Two changes made at once are not covered. A member given a new PFS and a
new key in one step is a stranger beside its own old entries: the old
anchor counts until it is `L` old, and the old credit for the tickets it
had verified. In a cluster of four or more a save already waiting for one
of those tickets could then count that host twice. A save waits no
longer than `lease_ack_ms`, so a new member added that long after the old
one was taken out cannot meet it, which is what the user guide asks.

As built, part (c): the voter's promise lives on its device (`struct
hammer2_promises`), survives the link's end and dies with the device. Three
things anchor it:

- a serving reply to the replica's renewal, with `W` from the reply's `L`;
- a `LEASETERM` this member served and granted, with `W` from the
  `remote_timeout_ms` the candidate named, which is its own (section 8);
- the device's setup, when the media named a term then, since a voter whose
  device was closed and opened again inside `W` of a renewal has lost that
  anchor.

`W` is `L (1 + ρ) / (1 - ρ)` rounded up to a jiffy, 10,012 ms at the
default. `hammer2_lease_grant()` tests it for every caller (the served
request, the candidate's grant to itself, the debug path): a term above the
promise's for the same cluster, inside `W` of its anchor, is refused
`EAGAIN` and answered on the wire as `DMSG_HM2_LEASE_PROMISED`. A holder
also refuses a served grant above the term it holds while its own bound
runs.

A candidate that a member answered "promised" waits `W` scaled once more by
the rate bound, holding no lock, and asks again every 500 ms of it: most of a
promise may be over when the holder's loss is seen, and the gather asks
without moving a term. A refusal once the wait is over is its caller's
`EAGAIN`. A refusal at the gather has moved no term (section 17, rule 4);
one that came after the candidate's own grant has, and the asking after the
wait takes the term after it.

A round of the election ends before its bound once a majority has answered
OK and the rest have had as long again as that took, 250 ms at the least. A
member whose link stands but which says nothing costs that and not `L`. What
is left then is what the bound's end would have left, a majority without it.

No asker is exempt: the serial a renewal records is the key of the pair the
link joins (`hammer2_link_proved()` in `hammer2_iocom.c`), so it names the
replica that renewed and not the holder it renewed with, and a voter cannot
tell from it that the asker is that holder. With two masters `W` is not what
keeps one holder, since a candidate needs the holder's own grant and the
gather keeps it from asking (the `mount` cell's `EROFS`).

Section 3's compare orders records by `data_term`, held, cut and `pfs_fsid`,
so a candidate reaches a holder's refusal of a served grant only when that
order moves between its gather and its request by something other than the
holder's own election, whose gather of the candidate decides the same
compare the same way: a replica's verified cut. No cell drives that and none
of the part (c) batch's klogs holds the refusal's line: it is unread, kept
for such a sequence and for stage 4, where a candidate's majority can leave
the holder out.

With two masters `W` costs a re-election, a holder that lets its term go and
asks again inside `W` of its last renewal or grant waiting it out (the
`elect`, `restart` and `join` cells). The cell is `cluster-wire.sh
H2_LEASE=wait`: the renewal shape for 30 s, then the holder's remount
read-only and read-write, the voter's refusal and grant read on its own
clock; `H2_LEASE_WAIT=open` closes and opens the voter's device between the
two, so its promise is the setup's. A candidate whose gather reads the other
member's term released drops its promise (section 3, the handover).

Among three or more members a setup's promise holds whatever term the media
name, since such a member can have renewed a term it only promised and lost
that in a crash (section 17, "The lease over N members, as built").

### Which clock

The boot clock, `ktime_get_coarse_boottime_ns()` in `jiffies`' unit
(`hammer2_lease_now()`). The keepalive and every wait on a peer stay on
`jiffies`. Three things can break the rate bound, and the note says what
each does:

- **A clock step.** `CLOCK_BOOTTIME` is not stepped by `settimeofday`,
  and NTP slews it within 500 ppm, which is inside any ρ worth choosing.
  `CLOCK_REALTIME` is never used.
- **A suspend.** `jiffies` and `CLOCK_MONOTONIC` stop while the system is
  suspended to memory or disk, and the other members' clocks do not. The
  lease ran on `jiffies` before this version, so a holder of three that
  slept past `W` woke with the rest of its lease before it and answered
  reads for up to `L` beside the holder the other two had elected. No
  `fsync` it answered 0 could be lost by that, since the acknowledgment
  still took a majority. `CLOCK_BOOTTIME` counts the sleep, so the first
  entry after it reads the bound passed. The cell is `cluster-three.sh
  H2_THREE=suspend`.
- **A paused holder.** A holder's process that stops between its lease
  test and its read serves one stale read after it resumes; a test before
  each entry narrows the window to that one operation and cannot close
  it. A virtual machine its host pauses, or restores from a saved state,
  has no clock that counts the pause, so it can answer reads for the rest
  of its lease. This is the known limit of a lease without a fencing
  token on the reader's side, and for writes the term is that token. The
  note states it rather than claim a bound it does not have.

ρ is a constant with a reading: the drift between the two guests'
`jiffies` over an hour of the fleet's own load, read before a value is
chosen, beside the 500 ppm slew limit. Read over an hour with one vCPU of
each guest busy: they ran 27.56 and 27.93 ppm slow against the host and
0.59 ppm apart, HZ 1000 on both. The guests take their clock from one host, so the
reading bounds nothing between two machines, and ρ is the slew limit.

### How a lost writer is stopped, beside other cluster filesystems

A cluster filesystem has to answer one question when a writer goes
silent: how is it known that the old one writes nothing more, before
another begins? The answer depends on where the data is.

| filesystem | what goes silent | what stops it | what a clock decides |
|---|---|---|---|
| GFS2 | a node on a shared disk | an agent outside the filesystem cuts its power or its path; if that fails the filesystem stays frozen | when to start |
| OCFS2 | a node on a shared disk | the node resets itself once it has lost its heartbeat | the safety itself: the others go on after a time in which it must have done so |
| CephFS | a client of storage servers | the servers refuse it (a blocklist), and the next writer waits until it has seen that list | when to start |
| Lustre | a client of storage servers | the server drops its connection and its locks; between servers, an outside agent | when to start |
| NFSv4 | a client of one server | the server refuses its old state | when to start |
| HAMMER2, this lease | a master with a disk of its own | nothing has to reach it | reads only |

The first two share one disk, so a node that wakes late can write over
what the next one wrote, and something has to keep it away from the
disk. No disk is shared here. What a silent holder still writes lands on
its own device, below the next term, and two rules make that harmless:

- **Writes rest on counting, not on time.** An `fsync` returns 0 once a
  majority holds the write, and a term is granted by a majority. Any two
  majorities share a member, and that member's record refuses a
  candidate that lacks the write. A holder cut off from the majority can
  acknowledge nothing, whatever its clock says, and its demotion replaces
  what it wrote alone (section 7).
- **Reads rest on the clock.** A holder answers reads from its own
  memory, asking nobody, so only its bound stops an old answer. A machine
  that is suspended finds the bound passed when it wakes. A virtual
  machine its host pauses has no clock that counts the pause, and among
  three or more masters it can answer old reads for the rest of its
  bound (above). An agent that powers the old holder off before the
  election would close that window; it is not needed for a write.

The price is a second copy: each `fsync` waits for one, where a shared
disk needs none. The figures for the others are their sources' and
manual pages' at Linux 7.4 and at the heads of Ceph and Lustre on
2026-12-23.

### With two masters

The majority is both, so a replica alone never elects: when the holder
is cut off, no new holder exists, and the bound only decides when the
holder stops serving. No write is acknowledged from the cut on (no
`VERIFIED` can arrive), and reads and writes are refused at the bound. The three-master case is the one where `W` matters,
and `cluster-three.sh` reads it.

### The cell

As planned; as built three cells share it, since the silence knob
rewrites frames in the relay and cannot run on the TLS link a lease
needs. `H2_LEASE=lapse` holds the renewals of a live link,
`H2_LEASE=outage` powers the peer off, and `H2_THREE=minority` stops the
relay to both others.

By relay silence, the partition that keeps the socket:

- silence the holder's link;
- read on the holder the time from its last renewal anchor to its shutdown
  line, which must be at most `L` on its clock, and a read after it, `EIO`;
- read on a replica (three masters) that no grant of T+1 is sent before `W`
  after its last renewal;
- control: the lease test compiled out, under which the holder serves reads
  past `L`.

The anchors are printed lines, so the cell reads durations on one clock and
compares no two.

### Still to read

- How the holder writes on a link it serves: the reply to a ping is the
  serving side's existing answer path, but section 6's `VERIFIED` and
  the election's messages need the holder to originate frames on that
  link (section 6's open item).
- Whether `remote_timeout_ms` changed at run time (it is `0644`) can
  shorten `W` below the holder's `L`: the two sides read it at different
  moments, so the note fixes `L` per term at the grant and carries it in
  the grant. As built, a renewal's promise takes `L` from the reply, a grant's
  the candidate's value, the setup's the voter's own parameter, and the
  candidate's wait its own. A voter with a shorter one than the holder's
  would vote again before the holder's bound had passed, so since 1.0.182
  a candidate names its own beside its request and a voter that has
  another grants nothing: every member runs one `remote_timeout_ms`. The
  test is against the candidate's and not against the holder's of the term
  before, so a value lowered on every member under a term leaves a setup's
  promise shorter than that term's bound. It is changed with the cluster
  unmounted on every member.

Settled since: a renewal in flight when a voter grants. The holder used to
anchor at `h`, when the ping arrived, and the voter's promise started at
`r`, when the reply did, so a voter could grant a third member's term
between the two with the holder counting that renewal. The holder now
anchors once a later ping shows the reply arrived (section 17, "The lease
over N members, as built").

## 9. What each mount answers when it cannot write

### The archive's obligation and default

The archive's section 9: fail-closed writes and
their errno per mount (the holder's once no majority acknowledges, a
replica's pass-only mount, the stage-2 shape with `ENOTCONN` for an
uncached read), and the `EIO` of disagreement re-read. The default: a replica's write `EROFS` at the VFS; a holder past
its bound in the shutdown state with `EIO` for reads, writes and
`fsync`, never 0; `async` and phase 1 `EINVAL`; the stage-2 shape keeps
`ENOTCONN`.

### Per mount, with sections 4 and 7 as they lean (M3, R1)

| mount | operation | answer | from |
|---|---|---|---|
| holder, in its term | writes and reads | as an unclustered PFS | its frontend reaches its own element alone (section 4) |
| holder, in its term | `fsync`, `fdatasync`, `syncfs` (below) | 0 once a majority counting itself has verified at or above the commit's cut; else at the bound `ETIMEDOUT`, not recorded | below |
| holder, in its term | `async` or phase 1 asked for | `EINVAL` | decision D, as taken |
| holder, shutdown (term lost, section 7, or the lease's bound passed, section 8) | every entry of decision C's list, reads included | `EIO` | `CLUSTER_PROTOCOL_DESIGN.md:1790-1800`; ext4 `fs/ext4/file.c:138`, XFS `fs/xfs/xfs_file.c:277` |
| holder, shutdown | `fsync` | `EIO`, never 0, recorded in the PFS's `fsync_err` (`hammer2.h:1326`) so every descriptor reads it once | ext4 `fs/ext4/fsync.c:134`, XFS `fs/xfs/xfs_file.c:95-100` |
| a read-write mount asking for the term (M3) | the mount, or a remount to read-write | `EROFS` when a majority answers that another member holds it; `ENOTCONN` when no majority answers within the bound; while a member's promise holds (section 8, `W`), a wait of up to `W` with no lock held and one more asking, then `EAGAIN`; a signal during that wait ends it `EINTR`, the mount refused or the remount left read-only | below |
| replica (pass alone, R1) | `open` for write, `mmap` shared writable, every modifying call | `EROFS`, from the VFS: the mount is read-only from the start | `may_open()` and `mnt_want_write()` on a read-only mount |
| replica | a read, a lookup, a `stat` | from memory while nothing newer has been verified, else asked of the holder's element, `ENOTCONN` while the link is down; the mount's root answers from memory then | the stage-2 shape, `hammer2_cluster.c:378`; "What a member keeps in memory" under "As built" |
| replica | `fsync` | 0: nothing on a read-only mount was dirtied by its frontend | `hammer2_vnops.c:1612-1613`, which returns before the descriptor's error check (`:1643-1645`); a mount read-only from the start records no writeback error, and a remount to read-only after one is C12's case, where that early return would hide it (a candidate for C12, not a lease change) |
| stage-2 shape (a SLAVE beside a remote master, no lease) | unchanged | as today; its `fsync` is the replica row's, the same early return on a mount read-only from the start | decision C |

### The holder's `fsync` at the bound

Two different things can be true when the bound passes, and the errno
should say which:

- **The term is still held.** The majority answers the keepalive but
  its passes have not caught up (a large change, a slow replica). The
  write is on the holder's media and will be on a majority's once a pass
  verifies; it is lost only if the holder is lost first, as an unsynced
  write would be. A later `fsync` waits for a round that covers it,
  since a pass carries everything below its cut. So the answer is a
  timeout the caller may retry, and it is not recorded: recording it
  would make a later successful round report a failure it does not have.
  Precedent: an NFS soft mount with `softerr` returns `ETIMEDOUT` when
  the server does not answer in time (`net/sunrpc/clnt.c:2646-2647`).
  NFS treats that error as fatal to the pages (`fs/nfs/internal.h:970`)
  because it drops them; this port keeps them, which is why it is not
  recorded here.
- **The term is lost.** The holder is in the shutdown state (section 7),
  the write may be discarded by the pass that demotes it, and `EIO` is
  recorded, as for a device in error since 1.0.116.

Alternative: `EIO` in both, recorded in both, which is what an NFS soft
mount without `softerr` returns. It is simpler and tells the caller too
much in the first case: a database that panics on `EIO` from `fsync`
would stop a healthy cluster over one slow pass. Lean: `ETIMEDOUT`
unrecorded while the term is held, `EIO` recorded once it is lost.

What the lean costs a maintainer: `fsync(2)`'s ERRORS list `EIO`,
`ENOSPC`, `EDQUOT`, `EROFS`, `EINVAL`, `EBADF` and `EINTR`, and not
`ETIMEDOUT`; only `nfs(5)` documents it, for `softerr`. A caller written
against the man page reads an errno it does not know as a failure,
which is the right reading (the write is not yet on a majority), but a
caller that switches on `EIO` takes the default arm. The checkpoint
presents the two with this cost beside the lean, and the third route
that avoids the question, the bound set above section 1's worst row so
a healthy cluster does not reach it (section 6).

### The mount's answer under M3

`EROFS` is stage 2's errno for "another member writes this PFS"
(`hammer2_vfsops.c:2195-2201`), so a refusal by a majority that names
another holder keeps it. When no majority answers, the mount cannot know
who holds the term; `ENOTCONN` is the cluster's errno for "the members
that decide are unreachable" (`hammer2_cluster.c:378`), so a mount and
an uncached read say the same thing for the same condition. `mount(8)`
prints the strings of both.

### The `EIO` of disagreement, re-read

The archive named an `EIO` for elements that disagree. That collapse is
gone since 2026-10-18: disagreement reads upstream's split, `EINPROGRESS`
while replies may still arrive and `ESRCH` or `EDEADLK` after
(`hammer2_cluster.c:349-380`), and the `EIO` left in the check is a
quorum that agreed and whose chains all failed (`:415-418`). Under the
lease neither mount's frontend reaches two elements (section 4: the
holder admits none, a replica's frontend reaches the holder's or its own,
one at a time), so
disagreement does not arise on a lease mount; it stays where it is for
the non-lease shapes, two local masters with no row among them
(`cluster-quorum.sh`).

### The paths the errno travels, read at the kernel of record

- `fsync(2)` and `fdatasync(2)`: `vfs_fsync_range()` returns `->fsync`'s
  value unchanged (`fs/sync.c:178-187`), so `ETIMEDOUT` reaches the
  caller as written.
- `syncfs(2)`: returns `sync_filesystem()`'s value, else the superblock's
  error sequence (`fs/sync.c:158-164`). It reaches `->sync_fs`
  (`hammer2_sync_fs()`, `hammer2_vfsops.c:4089`), which runs the PFS
  sync and the device sync and waits for no majority. So on a lease PFS
  `syncfs` is the local commit unless `->sync_fs` waits too. Since
  1.0.102 an `fsync` is a PFS commit, the same work `syncfs` asks for,
  so the lean is that `->sync_fs` with `wait` set waits for the same
  round, with the same bound and errnos; section 6 states it, with its
  control. In the shutdown state `->sync_fs` returns `EIO` as
  `fsync` does: the state is the PFS's, so it is a test of its own
  beside the device test the function has today
  (`hammer2_pfs_in_error()`, `hammer2_vfsops.c:4103-4104`), which the
  shutdown state does not set. `sync(2)` discards both calls' values;
  as built its second call waits on a holder's round as `syncfs` does
  (section 6).
- `sync_file_range(2)` starts and waits on writeback and calls no
  `->fsync`; it promises nothing about durability on any filesystem and
  is left alone.

### Still to read
- The keepalive and the lease's bound (section 8) decide which row of
  the first table a cut-off holder is in at a given moment; the cell
  that reads it is section 8's.
- That a replica's mount refuses `mmap` with `PROT_WRITE|MAP_SHARED` at
  the VFS (read-only mount) and not later at `page_mkwrite`.

## 10. The cluster note's obligations not placed elsewhere

The archive's section 10 lists eight. Each with its
answer, where it is decided, and the reading that shows it:

1. **The counter raise.** The mount seeds `pmp->modify_tid` from the root's
   `modify_tid` plus one (`hammer2_vfsops.c:2252-2253`), and at this tree
   nothing raises it after; since 3.2.1 each element's attach raises it past
   the root's block table as well, by compare-and-swap, which rule 1 below
   reuses.

   Under the lease only one member issues tids at a time: a replica's
   frontend writes nothing (section 4) and the pass stamps the replica from
   the source where it replaces. So the raise is needed once, by the member
   that wins, before its first write: to its recorded cut plus one (section
   7, rule 1), which after section 11's rollback is above every tid on its
   media.

   Under M3 the promotion is a remount, which does not reseed (the seed sits
   in the mount, `hammer2_vfsops.c:2236-2256`), so the raise is an explicit
   step of the remount's grant path, by compare-and-exchange as the cluster
   note asks. Reading: the first `modify_tid` the new holder writes,
   printed, above the cut it was elected at; control: the raise off, and a
   key written by both lines at one tid.
2. **A replica refuses a source with a lower term**
   (`CLUSTER_PROTOCOL_DESIGN.md:1550-1551`). Section 5: the source is
   named by the term, and a replica whose record is above the source's
   term neither passes nor answers. Reading: a demoted holder's link to a
   replica of the new term, the replica's refusal line, the media
   unchanged.
3. **The pass deletes what the source lacks, its guarded arm under a
   snapshot included.** Within a term this is the pass as built; the
   arms that keep a target chain for being newer are section 7's rule 2,
   and their enumeration at the current lines is still to do there.
4. **How the election's messages travel (C10).** HM2 commands past
   `SNAPDEL`, since a span carries no status. The open part is the
   direction: a replica dials the holder (section 5), so the holder must
   originate frames on a link it serves, which nothing does today
   (section 6's open item, with `hammer2_volconf_update()` on the open
   `LNK_CONN` transaction as the model). Candidates on the lease
   requests from the candidate's side: a candidate dials every member,
   or uses the links its replicas already hold to it. Section 17's
   topology decides which links exist with three masters.
5. **Write forwarding from a replica.** Declined in P8. The wire has no
   VOP command, and the inode number is allocated at the receiving VOP
   (`hammer2_vnops.c:416`, as the cluster note cites it), so a forwarded
   create needs a reply carrying the holder's inode number and errno:
   a protocol and a frontend path of their own. Clients mount at the
   holder (decision A, shape 5). Cost of the decline: a replica host's
   users have read access only, through the holder (section 4, R1).
6. **The new holder's element as a membership change on a live mount.** On
   the new holder: the old holder's slot, its source until now, is detached
   at the grant, since the holder admits no element (section 4); the detach
   is the existing one under `hammer2_mntlk`.

   On the old holder: it is in the shutdown state, and the default of
   section 7 is unmount and mount again read-only as a replica. The new
   holder's element registers only once the link is dialed again: the
   registration work runs when a span arrives or the link comes up
   (`hammer2_remote_span()`, `hammer2_remote_connected()`) and takes only
   spans not yet tried (`hammer2_remote_reconcile()`), so a mount after its
   spans were tried, or a remount to read-only in place, gets none.

   Row 8's promote cell closes the old holder's device and dials both sides
   (`cluster-wire.sh` `reopen`); a remount in place left the old holder
   renewing nothing, and the new holder's term lapsed at its bound
   (lease23's trial 3). As built by row 8's third increment, a lease
   member's read-only mount and its read-write to read-only remount call
   `hammer2_lease_reregister()`: for each local device whose link is open
   and holds no slot of the PFS, the cluster's spans on that link are marked
   untried and the link's registration work is queued.

   A peer sends its spans once, when the link comes up, and an unmount on
   the other side withdraws none, so the spans are still in the table and
   only their marks stood in the way. The demote cell drives both routes
   (`H2_LEASE_DEMOTE=mount` and `remount`), with the retry removed as its
   control. A demotion with neither an unmount nor a remount is not
   attempted in P8.
7. **How modifying commands serialize against the inode dependency.**
   The server takes no inode dependency, because one taken across hosts
   forms a cycle (`CLUSTER_PROTOCOL_DESIGN.md:979-991`). The lease's
   commands touch no inode: a term write is the volume data lock and a
   PFS sync (section 2's write order), a `VERIFIED` and a renewal update
   the holder's per-replica record under a spin of its own. So none of
   them took the dependency, which has since gone from every XOP, and the PFS sync serializes with the
   frontend through the flush transaction as every sync does. What does
   need a rule is the term write running on a connection's work item
   while that item holds `hammer2_mntlk` (the table's "a peer's hold on
   the host" row): the sync under it must not wait on anything that
   waits on the lock. To read at the sync's lock order.
8. **A write between a link's loss and its detection**
   (`CLUSTER_PROTOCOL_DESIGN.md:1134-1136`). Under the lease it lands on
   the holder's media and is acknowledged by no majority, since no
   `VERIFIED` can cross the lost link; it is visible to the holder's own
   readers until the lease's bound (section 8) puts the holder in the
   shutdown state, and is discarded by the demotion pass if a new
   holder is elected. The window is at most `L` and holds no
   acknowledged write. Cell: `H2_LEASE=outage` and `H2_THREE=minority`
   (section 8), with a writer running through each, the writer's `fsync` failing at its bound, the
   write absent from the new holder.

### Still to read

- Item 7's lock order, at the PFS sync's entry: what it takes that a
  holder of `hammer2_mntlk` may already be waiting behind. The case to
  read first: a term write on a connection's work item that then runs
  the PFS sync, while a peer's request holds `hammer2_mntlk` up to the
  bound (`hammer2_remote.c:966-970`) and a mount waits behind it.
- Item 4 is the one that adds wire code with no model in the tree;
  section 6 and section 17 settle it together.

## 11. What a promoted replica's element holds

### The archive's obligation

The archive's section 11: a replica whose last pass
did not verify (kept target, a level from an older verification, the
element written in place) either rolls back to its target or refuses
election until verified, and the fork-and-swap `DEFER` is re-read under
it.

### What the replica holds, by the code

- **The target.** Before the first pass after a verified one the pass
  snapshots its own element as `<name>.h2sync-tgt` and syncs so that the
  name is on the media before it writes (`hammer2_synchro.c:1498-1533`).
  It deletes the target only after a pass verifies (`:1683-1694`), keeps
  it across a failed pass, a crash and an unmount, and refuses to run
  without one (`:1500-1508`). Under the lease a replica's frontend
  writes nothing (section 4), so the target is the element as the last
  verified pass left it, which is the cut in the member's record
  (section 3).
- **The live element.** Written in place by the pass. Between the
  pass's first write and its verdict it is neither the old cut nor the
  new one.
- **The idle stamp, which takes no target.** When the source looks idle
  but the replica's root tid differs, the thread runs the live pass
  against the source's live tree (`:1356-1394`), with no target and no
  snapshot of the source. Its comment says it acts on no inode. N8c's
  first batch read it acting: in the prune arm at `c9d2a7e9`, B's log has the idle stamp at
  57.50 s, its root scan ending `acted 26270 failed 1` at 58.42 s, then
  `syncthr: update inode` and `sync_insert` lines to 60.08 s, all
  before the next snapshot pass at 66.20 s, which the harness read as
  `round 1 acted 0`.
  So a replica can hold content written in place from a moving source
  with no rollback point and no verdict. Under the lease
  the holder writes continuously, and this path is S10 (immutable
  source) and S8 (repair from an unverified source) at once.

### The idle stamp first

Before either answer below, the idle stamp has to be one of:

- **(I1) acting on nothing, shown.** The idle test made exact: idle only
  when the source's root, as the server's capture reads it under the
  term, equals the last verified pass's, so that the live pass has
  nothing to copy; a cell that writes into the window between the
  blockset read and the live pass and reads acted 0.
- **(I2) gone on a lease PFS.** The replica's root stamp is written by
  the snapshot pass that verifies, and an idle source costs one snapshot
  pass that acts on nothing, which lever 2's prune makes a root compare.

Lean: I2. The live pass's only job on a lease PFS would be the root
stamp, which the verified snapshot pass already writes; a path whose
safety rests on an idle test that was read failing is not one to make
exact.

As built, I2 removes more than the idle stamp: every live pass a
replica's thread would run goes through `hammer2_sync_pass_live()`,
which returns without a pass on a replica. That is the idle stamp,
the two other returns of the snapshot pass to the live pass (no
quorum, and a snapshot name too long), and the thread's own pass
under `sync_snapshot=0`. Under two masters each of those copies
nothing, its collects finding no quorum; with three it could. An idle
source then costs the idle test alone, not a snapshot pass. In the
`idle` cell's first reading, before I2, the replica's root tid read
0x23 against the holder's 0x22 on every poll after the verified pass,
equal on none, and each poll ran the live pass as an idle stamp (three
in 14 s, each one remote round trip acting on nothing). The debug build's `sync_lease_live`
turns the live pass back on, the cell's control.

### A replica mid-pass, elected

Two answers, as the archive frames them, and a third:

- **(P1) Refuse candidacy while a target exists.** Simple, and the
  record's cut is then always the element's state. Its cost: passes run
  every few seconds while the holder writes, so at a random moment a
  replica is likely mid-pass; with the holder lost there is no source to
  finish against, so a mid-pass replica can never become eligible. With
  three masters, if both replicas are mid-pass when the holder dies, the
  cluster has no candidate until an operator intervenes. Fail closed,
  and too often.
- **(P2) Swap the element's root for the target's.** The fork-and-swap
  the sync design names and did not build: "No tree swaps a cluster
  element's root under a live mount" (`hammer2_synchro.c:1059-1065`,
  `DEFER(a consumer that reads a slave element directly, a static mount
  or a standalone slave mount)`). A promoted replica serving its element
  as the holder is exactly a consumer that reads it directly, so the
  `DEFER`'s trigger fires under the lease if P2 is chosen. It changes
  the carried core where the element's root is installed.
- **(P3) Roll back by a pass from the target.** The member runs one snapshot
  pass with its own target as the source, on its own device: the local pass
  already takes a source snapshot on the source element's device, and here
  source and target are on the same device. It overwrites the live element
  to equal the target, verifies, and leaves the element at the recorded cut.
  No root swap, no new primitive. Its cost is one pass at promotion,
  unpruned since the generation of the last verified pass belongs to the old
  holder's term, and comparing every inode. The unfinished pass replaced
  inode meta at tid 0 and the flush raised inodes to their newest copied
  child, so an inode can read equal to the target's while holding the later
  snapshot's meta and keys (the record's entry "A restarted slave kept a key
  under an inode that read as its master's").

Lean: P3, run between the grant and the first write: under M3
(section 4) the read-write mount's wait covers it, before the counter
raise of section 7's rule 1. P1 stays as the rule for a member whose
target is missing while its live element is mid-pass (a crash between
the pass's first write and the target's name reaching the media, which
`:1520-1531` says the sync after the target's creation prevents): such a
member is not a candidate.

As built by row 8's second increment (1.0.165).

A mount's election that won its term, where the element's device lists
`<label>.h2sync-tgt`, calls `hammer2_lease_rollback()` before the held rows.
It raises the transaction id past the element root's newest, sets the PFS's
rollback ticket and slot, signals the slot's thread and waits on a queue of
its own with `hammer2_mntlk` let go, bounded by `lease_p3_ms` (60 s). It
finds the PFS again by cluster id and ticket at each wake.

The thread's `hammer2_sync_pass_p3()` runs ahead of the holder's skip: it
names the target directly, which settles this section's first item to read,
and runs `hammer2_sync_pass()` rounds from it with every keep arm off, an
inode the element changed at or past the recorded cut compared, and a key at
or past the cut replaced, until a round acts on nothing. A pass already
running on that slot ends at its next round.

Verified, the election deletes the target under the lock, writes held,
commits, and raises the id past the larger of the recorded cut and the root
(rule 1) before it clears the mount's read-only state; a rollback timed out,
refused or unverified answers `EBUSY` (`EIO` where the device failed) and
the remount fails. A credited verdict deletes the target before it records
its level (M1', `(m1')` of the design reading), and a refused delete
withholds the credit, so no header carries a cut beside a target taken below
it.

An election that runs between that delete and the level finds no target and
asks no rollback; the level then reads the member as the holder, under the
volume data lock the held record was written under, and is refused `ESTALE`,
which withholds the pass's commit and `VERIFIED` as well. The first build
wrote that level over the held record, a holder whose own media said it held
nothing; the cell's `level` arm holds the pass in that window
(`sync_level_hold_ms`).

When this was built a replica of two was elected only when the holder's
record was lost, a replaced device: the compare runs `data_term`, `held` and
the cut, only a replica's level clears `held`, and `REMOTE_DEL` refuses a
member's last row while it holds a term. Since 1.0.173 a holder remounted
read-only also marks its record released, and the replica is then elected
with that record whole (section 13, "The planned handover, as built").

The cell models the replaced device with the debug build's `lease_rec_lost`,
which answers each lease command with a zero record.

The target of the next pass is taken at the verdict, between the level and
the commit (`hammer2_sync_tgt_next()`), so that one header carries the
level, the copy and that target, and the pass that a holder's `fsync` waits
for begins with no commit of its own. A replica at rest therefore has a
target on its device, which is its element. `tgt_touched` says whether a
pass has written the element since, and `hammer2_sync_tgt_same()` compares
the two roots for a mount that finds the target on the media. Where they are
one tree an election deletes the target and asks no rollback, a pass
compares inodes by their ids as it does with a fresh target, and an unmount
deletes it. M1' holds as before: the old target goes before the level, and
the new one is taken after it.

### On media after a crash

What a crash mid-pass leaves depends on whether the pass's writes reach
a volume header before its verdict. Read at the flush, they can:

- each round of the snapshot pass is one `hammer2_sync_pass()` call
  (`hammer2_synchro.c:1590`, `:1605`), and each call ends in the pass's
  own flush of its element from the PFS root down, which flags the
  root's parent so that the next flush of the device writes the header
  (`:622-632`, `:1008`);
- a device flush with `HAMMER2_XOP_VOLHDR` skips a mounted PFS's
  subtree but processes its root chain "for block table updates in
  their parent" (`hammer2_flush.c:488-516`), so the replica's root as
  its round-1 flush left it reaches the super-root's table;
- the replica's own periodic sync skips its read-only PFS
  (`hammer2_vfsops.c:2900`), but the read-write PFS that opened the
  device for the pass syncs every 30 s, and section 2's term write is a
  `VOLHDR` flush too.

So a header written between round 1 and the verdict carries an
unverified element, and a crash then leaves it on the media. P3 is
needed after a restart as well as on a live mount, and the record's cut
is what the element is not. The target is the rollback point in both
cases.

### Still to read

- That the local pass can take its own element's snapshot as its source
  with the element as its target: the source pick (`hammer2_synchro.c:1249-1265`) elects
  a slot of the cluster, so P3 needs a source named directly, which is
  section 5's change (the source named by the term) in another form.
  Settled at 1.0.165: `hammer2_sync_pass_p3()` finds the target by name
  and passes it to `hammer2_sync_pass()` as the source.
- The idle stamp's acting, at the line: the N8c reading names the
  effect and not the window; the window is the source's blockset read
  (`hammer2_synchro.c:1362-1365`) against the live pass's own collect.

## 12. What the lease adds to the security table

### The archive's obligation

The archive's section 12: node-type authorization
for the lease commands, `link_verifier` and the abandoned-state rule,
`REMOTE_DEL` as a membership change made a protocol operation, and
where the term lives against `REMOTE_ADD`, which copies a whole row
from userland and so could reset a term. Default 12.

"The abandoned-state rule" is the security table's freshness row as it
read before `b442a697` ("a reply after its request aborted matches the
abandoned state and is dropped there"); that commit rewrote the row into
today's account of a call that gives up (`CLUSTER_PROTOCOL_DESIGN.md`,
the "message freshness" row of the table after `:1866`).

### Why the lease is the first thing here that needs authentication for safety

Everything the link carries today is either a read of a peer's data or
a snapshot on the serving side; a forged frame can lie about data, and
the pass's verification and the TLS binding are what stop it. The lease
adds frames whose forgery breaks S1 directly: a forged grant makes a
holder of a member no majority chose, and a forged `VERIFIED` makes an
`fsync` return 0 for a write on one medium. A plaintext link binds any
cluster id its peer asserts (`hammer2_iocom.c:204-205`, the
`HAMMER2_LINK_REC_PLAIN` arm), and plaintext
is admitted by default (`cluster_tls_required` 0, the security table's
first row).

### The lease's commands, and who may send each

| command | sent by | accepted when |
|---|---|---|
| term request (election, M3's mount) | a candidate MASTER | the link bound the cluster id by its key (stage 5.5), the peer's span is a MASTER of that cluster with an enabled row naming it MASTER (`hammer2_remote_admitted()`), and the request's term is above the receiver's by at most K, else `ERANGE` (section 3, the term a candidate asks for) |
| grant | a voter | the same link test, for the request this member sent; one grant per member counted, the member named by its element's `pfs_fsid` as the link bound it, so two links to one member never make two votes |
| `VERIFIED` (section 6) | a replica | the same link test; the term in it equals the holder's; its cut is at or above the commit it answers; its free-space figure (section 5, F1) is the member's claim, and a small one refuses the holder's writes `ENOSPC`, no more than withholding the message stops its `fsync`s |
| ping payload and reply (section 8) | a replica, and the holder's answer | the same link test; a renewal counts only for the term it names |
| higher-term answer (section 7) | a member whose term is above the asker's, to a ping or a term request | the same link test; a ping's answer carries the term and no cut, the C_w a demoted holder's pass needs coming by LEASEREC and beside each snapshot; the asker raises its own term toward it by at most K (section 3, rule 3) |

A SLAVE's span registers no slot and is admitted only to the read set
plus the two snapshot commands (the authorization row of the security
table), and to one question of the lease's: whether the member it asks
holds the term now (`LEASEREC` with `key_beg` 2). A SLAVE beside a lease
has to find the holder, and the answer is what the closing frame of its own
snapshot already carries. It is given over a link that bound the cluster by
its key, and the asker's record moves no term. Every other lease command
from a SLAVE's span is refused.

### Plaintext links

Two answers:

- **(A1) The lease runs only on a link that bound the cluster by its
  key.** On a plaintext link every lease command is refused, so a lease
  PFS needs TLS between its members, whatever `cluster_tls_required`
  says for the read path. A keyed link that bound no cluster binds none:
  `hammer2_link_binds()` answers from the bound list alone, which is
  empty (`hammer2_iocom.c:205-208`), so the same refusal covers it.
- **(A2) Plaintext admitted under the `.none` marker,** as the read path
  is, with the table stating that a lease over it is as safe as the
  network.

Lean: A1. A forged grant or acknowledgment is a split brain, not a bad
read the pass would catch. A2 is the fallback if James wants a lease
cluster on a network he trusts without keys.

A1 has a harness cost the archive's 3.2.10 shows: most cells run under
the plaintext relay because `h2loop`'s knobs act on parsed frames and
TLS hides them ("one cell per class repeated over TLS as a function
check, the rest under the plaintext relay"). Under
A1 every lease command in those cells is refused. Two ways through: a
`HAMMER2_LOCKDEBUG` knob admitting lease commands on a plaintext link,
which the A1 control then also reads (refused with the knob off); or a
relay that terminates TLS, which is section 17's H1 hub. The knob is the
smaller and is what was built.

### Replay

TLS numbers its records and a replayed record fails its integrity
check, so within a TLS link a frame cannot be replayed; a frame
replayed onto a new connection fails the new session's keys. Under A1,
then, replay is TLS's and `link_verifier` (the table's deferred row)
adds nothing to the lease. What each lease command must still carry is
its own freshness, since a late frame from an honest peer is the
ordinary case:

- a grant names the term requested and is ignored for any other;
- a `VERIFIED` names term and cut, and an older cut satisfies no newer
  commit;
- a renewal names its term (section 8);
- a frame for a request that gave up (the abandoned call): a late grant
  leaves a term no holder was told of, which the next election raises
  past (section 2's write order); a late `VERIFIED` is still true and is
  kept for the next commit, not dropped.

Recommendation for the checkpoint: replay protection deferred in the
security table with the trigger "a lease command admitted on a link
that did not bind its cluster by key", which only A2 fires.

### `REMOTE_ADD` and `REMOTE_DEL` against the term

`REMOTE_ADD` copies the whole 128-byte row from userland over the slot
(`hammer2_ioctl.c:217`) and `REMOTE_DEL` clears only `copyid`
(`:260`); both need `CAP_SYS_ADMIN` (`hammer2_vnops.c:973-996`). With the
term in the rows (section 2's (a1)):

- **add over an existing row of the cluster** keeps the row's lease
  bytes under the volume data lock it already holds; userland's copy of
  them is ignored. Control: an add that sends a nonzero term over a row
  holding another, then the term read back.
- **add of a new row for a cluster the volume has rows for** takes the
  cluster's term, the maximum over its rows, under the same lock;
  userland's bytes for it are ignored. Otherwise an add into a free
  slot followed by the delete of the old row, which is then not the
  last, resets the term with no refusal on the way. Control: a second
  row added with a zero term, the first deleted, then the term read
  back.
- **delete of the last row of a cluster** would take the term with it,
  and an add would bring it back as 0, letting the member grant a term
  it already promised (S2). Under the lease, the delete of a cluster's
  last row is refused while the member has a nonzero term for that
  cluster, `EBUSY`; leaving a lease cluster was to be a protocol
  operation, the member's last answer being a refusal of every later
  term, and the row deleted after it. As built the member's own rows are
  turned into no master's and it answers nothing more ("Leaving and
  replacing, as built", section 17). Control: the delete refused with a term held, the
  volume header's row read back unchanged after the refusal, and the
  add-delete-add sequence that would reset the term refused at the
  delete.
- **delete of a row the holder's own term depends on** (the holder's rows
  name its replicas) is the membership change decision B made local. Under
  the lease the holder's majority is counted over the enabled rows at the
  term's grant, carried in the grant, and a row deleted mid-term changes
  nothing until the next term, which then needs a majority of the new set.
  That is the joint-consensus problem in its smallest form, and P8 takes the
  smallest answer: membership changes only between terms, by a handover that
  carries the new set. As built nothing carries the set: rows are the
  operator's, and section 17 has what the driver checks and what it cannot.

### One vote per member, by what the link proved

The TLS link's record holds the key serial it proved and the cluster
ids bound to that key (`struct hammer2_link_rec`, `hammer2.h:1040-1045`;
`hammer2_link_binds()` compares cluster ids only,
`hammer2_iocom.c:198-213`). It names no member. What makes a member out
of it, as argued here, is the key rule (as built votes are counted by
`pfs_fsid`, section 17, and a second link to one member ends the first): a PSK is one pair's and never shared across pairs
(`CLUSTER_PROTOCOL_DESIGN.md:2272-2274`), so on a holder one key serial
is one peer member. A vote or acknowledgment is then counted once per
key serial, and the span's `pfs_fsid` that registered on that link is
checked against it, so a member reached by two links with two keys (a
misconfiguration the key rule forbids) shows as two serials with one
`pfs_fsid` and is refused rather than counted twice.

What follows is the rule H1 would have needed, kept with the
alternative; under one connection per peer the paragraph above stands
alone. Under H1's hub
(section 17) every span reaches the holder on the hub's one link, so the
serial names the hub and no member. The kernel then counts by
`pfs_fsid` alone, one vote per `pfs_fsid` whatever path brought it
(section 17's duplicate detection), and what the serial did is the
hub's to do: bind each span's `pfs_fsid` to the key its connection
proved, and refuse a connection presenting a `pfs_fsid` already bound to
another key. That rule is part of what H1 puts in the trust base, and
its control is the hub's own: one member's element offered on two
hub connections with two keys, refused by the hub, beside the kernel
control (section 15) that counts one member's two links once.

### Still to read

- The DragonFly side of a row whose lease bytes change: section 2's
  reading says a term change must not call `hammer2_volconf_update()`,
  or a DragonFly service would redial at every election; the same holds
  for the `EBUSY` refusal above, which writes nothing.

## 13. The failure matrix under the lease

The archive's section 13: each cell with the state
model's five fields (`HAMMER2_CLUSTER_STATE_MODEL.md:247-253`), its
topology, fault placement and instrument; the lease messages under the
state model's network faults; C5, C6 and C11 measured absent; each
required scenario assigned.

Abbreviations: H holder, R replica, T the term, L the lease, W a
replica's wait (section 8), "level" the record's `(data_term, held,
cut)`.

The instrument is one for every cell, so it is named once here rather
than in a column: the lease harness, whose form the checkpoint decides, on `h2loop`'s relay for every network fault.
Each column has its reading. The final logical tree: each member's
image read on the host after the cell, file fingerprints compared and
`fsck_hammer2` run on every image. The authoritative set: each member's
term record read from its image's volume header, not from its memory.
The transaction state: the writer's own log of each `fsync` and its
return, against the fingerprints. The errno: the return each caller
printed. The recovery path: the kernel's lease and `syncsnap:` lines in
each guest's captured log. The fault placement column names the knob.

### The cells

| cell | topology, fault and its placement | final logical tree | authoritative set | transaction state | errno | recovery path | stage |
|---|---|---|---|---|---|---|---|
| healthy (`2_master_matrix`, `3_master_matrix`) | none; a writer with `fsync` on H, then a planned handover to one R | every acknowledged write on a majority's media, compared by fingerprint and `fsck_hammer2` | H and every R at H's term, then the new holder's | each `fsync` 0 after its majority | none | none; H's demotion pass acts on nothing below the root (section 3, the handover) | 3.2, 4 |
| A dies during prepare | L, term T's holder after a read-only remount, runs the election its read-write remount starts and loses power after its gather, before any member persisted T+1 (`fail_lease_at=prepare`) | H's line at T | both members at T; no T+1 anywhere; L's record released at data term T | nothing asked; acknowledged writes of T stand | H's read-write remount `ENOTCONN` (fewer than a majority's records) while L is down | L boots, registers, and its read-write remount is elected at T+1 | 3.2 |
| A dies after prepare | L's own grant of T+1 committed on L alone, short of a majority (`fail_lease_at=persist`) | H's line at T | H at T; L's `term` T+1 with no holder, data term T, released | no holder of T+1; nothing acknowledged in it | H's remount `ENOTCONN` as above | L's next election raises past T+1 (section 2: a term no holder was told of) | 3.2 |
| A dies before commit | L counted a majority's grants of T+1 and loses power before it sets HELD and commits (`fail_lease_at=grant`) | the line as of the last cut verified in T | both members at T+1, no holder alive; L's data term still T | nothing acknowledged in T+1 | H's mounts `ENOTCONN` until L answers | L's election at T+2 (section 3) | 3.2 |
| A dies after commit acknowledgment | power cut of H after an acknowledged `fsync` | with two masters the write is on R's media and reachable from its header, since R's `VERIFIED` follows its commit (section 6, item 1); with three on the R that acknowledged | two: none writable until H returns (majority is both); three: the acknowledging R wins at T+1 after W | the acknowledged write committed | two: R's mount `ENOTCONN` for a term; three: none after the grant | two: H returns, rejoins by level; three: H rejoins as a replica (`stale_rejoin`) | 3.2 (two), 4 (three) |
| B loses connectivity to A | the holder's renewals held on a live link (`H2_LEASE=lapse`) or its peer powered off (`H2_LEASE=outage`), a writer running through it | writes before the silence acknowledged where a majority verified; writes after it only on H | two: H until its bound, then none; three: H keeps its lease only if the other R still renews | `fsync` past the bound unacknowledged | H's `fsync` `EIO` once its bound passes (10 s), reads `EIO` in the shutdown state; `ETIMEDOUT` first only where `lease_ack_ms` is set below that bound | heal: a renewal inside the bound resumes; after it H demotes and rejoins | 3.2 |
| A/B partition while C reachable to one side | three masters (`H2_THREE=minority`); the control is the module without the majority test, since a row removed on one side is refused and forks nothing | the majority side's line | the side with two members | the lone side's unacknowledged writes discarded at rejoin | lone side `EIO` after its bound; mounts `ENOTCONN` | the lone side rejoins as a replica and does not regain write on heal | 4 |
| all but one master disappear (`quorum_loss`) | every R gone | as of the last acknowledged cut | none writable | nothing acknowledged after the loss | H `EIO` once its bound passes; a surviving R holds no term | members return, election by level | 3.2 (two), 4 (three) |
| stale master reconnects (`stale_rejoin`) | a demoted H returns after T+1 wrote | the new holder's line; the stale writes absent | the members at T+1 | the stale writes never acknowledged | the stale host's mounts `EROFS` (another holds the term) | demotion pass under section 7's rule 2, then a replica; the pass's duration printed beside the tree's size, and with two masters the new holder's first `fsync` latency beside it (section 1) | 3.2, 4 |
| master storage stale but reachable | a guest that was a replica, restored from an older image (`H2_THREE=quorum`) | the current line | unchanged | unchanged | none to clients; the stale member's candidacy refused | it never wins, is never a source, is overwritten as a replica; an image of the last holder wins (section 17), so no disk is put back under a member | 4 |
| client disappears during a transaction | the client is H's own host (no forwarding, section 10 item 5): a power cut between a write and its `fsync`'s acknowledgment | as of the last acknowledged cut; the unacknowledged write absent or present, both media equal after settle | as "A dies after commit acknowledgment" | the in-flight `fsync` never returned | none (the caller is gone) | as that cell | 3.2 |
| client reconnects after MESI expiration | none in P8 | | | | | the deferral row under decision D with its trigger | 7 (row) |
| transport reconnect during synchronization | a redial during a pass (`H2_WIRE_CUT=disconnect`) | unchanged; the pass resumes or reruns | unchanged | the pass's target kept until a verified pass | none inside the bound | the redial renews; the pass reruns | 3.2 |

Each cell also runs on `h2kasan-7.4tls`, with a control placed at its
mechanism (section 15).

### The lease messages under the network faults

The state model's eight classes (`HAMMER2_CLUSTER_STATE_MODEL.md:141-156`)
against each lease frame (request, grant, `VERIFIED`, ping and reply),
with `h2loop`'s existing knobs where they exist:

| fault | expected | reads |
|---|---|---|
| lost | a lost grant is a vote not counted; a lost `VERIFIED` delays an `fsync` to the next pass; a lost ping is a renewal missed | S2 (no term granted twice), the `fsync`'s answer |
| duplicated | a second grant from one member counts once (section 12); a second `VERIFIED` is idempotent | S4 |
| delayed, reordered | a grant for an older request is ignored by its term; an older cut satisfies no newer commit | S2, S4 |
| truncated, corrupted | the frame's CRC refuses it, as every frame today | the link's error line |
| replayed | under TLS (section 12, A1) a replayed record fails its integrity check | the link ends; nothing counted |
| delivered after a peer restart | a restarted holder asks for a new term (section 3), so a frame naming its old term is refused by its term | S2 |

As built, the table splits by who can produce the fault. The link is one TCP
connection under TLS, so a packet the network loses, repeats or reorders
reaches the reader late and in order, and nothing else about it reaches the
reader.

`H2_WIRE_DELAY=<ms>` beside `H2_WIRE_TLS=1` makes that lateness: the relay
holds each read up to that long and passes none before an earlier one. A
record repeated or altered on the way fails its integrity check and ends the
link, which `H2_LEASE_RELINK=replay` and `=flip` drive with one record each,
read by the kernel's own count of records it could not decrypt; the rest of
that cell is the hang-up's.

A frame that is well formed and says the wrong thing can come only from the
peer itself: `cluster-dmsg.sh`'s lease mode asks for a granted term again,
for one out of range and with a record far ahead, from a program that speaks
the protocol. A `VERIFIED` that comes twice credits nothing new:
`hammer2_lease_credit()` keeps one slot per `pfs_fsid`, and the second
carries the ticket the slot already holds, or finds the snapshot gone and is
not counted. A link that ends is `relink`'s and `outage`'s.

### C5, C6 and C11, measured absent

C5 (the carried inode sync writing a demoted holder's inode back whole), C6
(a check after every element's storage function) and C11 are each read by a
cell that would show it if it arose.

C5 is read by `stale_rejoin`, with a writer holding a descriptor across the
demotion. Its inode is left `MODIFIED` when H's bound runs out and the state
is set, so the carried sync writes it on H after the state, while H is cut
off. The reading, after H returns and its demotion pass verifies, is that
inode on H equal to W's.

C6 is read by the `replica` cell, whose reader finds no element left once
L's is detached. C11 does not arise: `hammer2_xop_inode_create()` reads the
parent of the host that runs it, and no peer can ask for it, since a
modifying descriptor is served to nobody.

### The state model's required scenarios

| scenario (`:221-245`) | assigned |
|---|---|
| A+B, healthy | `2_master_matrix`, 3.2 |
| A+B, A crashes before prepare | "A dies during prepare", 3.2 |
| A+B, A crashes after prepare | "A dies after prepare", 3.2 |
| A+B, A crashes after commit | "A dies after commit acknowledgment", 3.2 |
| A+B, network partition | "B loses connectivity to A", 3.2 |
| A+B+C, A isolated | the A/B/C cell with H the isolated one, 4 |
| A+B+C, A/B isolated from C | the A/B/C cell, 4 |
| stale A reconnects | `stale_rejoin`, 3.2 and 4 |
| client disconnects mid-transaction | "client disappears during a transaction", 3.2 |
| MESI holder disconnects | out of P8: the MESI row, 7 |
| source changes during sync | every pass cell (the snapshot is the immutable source); the idle stamp's live pass is the exception (section 11), read by a 3.2 cell with a writer during the idle test |
| sync interrupted during metadata copy | a replica cut mid-pass, then promoted: section 11's rollback, 3.2 (two masters with a handover) and 4 |
| sync interrupted during data copy | the same with the cut inside the data phase |
| repair interrupted | the demotion pass held after its first round and its host's power cut there (`H2_LEASE_DEMOTE=cut`): the record still says the older term, held, so the first pass after the boot demotes again at the same cut, 3.2 |
| repair source fails during repair | the new holder lost during a demotion pass: two masters, no writer until it returns; three, the next election excludes the demoted member (not level), 4 |
| volume removed during background sync | 3.2.6, the archive's assignment |
| ENOSPC during sync | section 5's F1 with a replica filled under the holder: `H2_LEASE=full`, and its `late` arm for the figure that came too early, 3.2 |
| ENOSPC during repair | the demotion pass on a device 32 MiB above its reserve, its source 256 MiB ahead (`H2_LEASE_DEMOTE=full`): the pass stops short of its own reserve, none verifies and no level is recorded until ROOT's filler is removed and freed, 3.2 |
| power cut after volume-header write attempt | 3.2.3, a cut between a term's persist and its answer (section 2's write order), plus the local `crash-matrix.sh` cells |

### The election cut, as built

`fail_lease_at=<phase>` is a `HAMMER2_LOCKDEBUG` parameter naming `prepare`,
`persist` or `grant`. The next election to reach that phase prints its term,
clears the parameter and holds 120 s, and the harness (`cluster-wire.sh
H2_LEASE=elcut`, `H2_LEASE_ELCUT=<phase>`) cuts the candidate's power inside
the hold, boots it again with its TLS key and dials, and reads both images
on the host before the recovery.

The candidate is L, not H as this section first had it. When the cell was
built (1.0.167) a remount to read-only left L's record held, which
`hammer2_lease_cmp()` ranks first at one data term, so H's election ended
"another member leads" after its gather and never reached persist. Since
1.0.173 that remount releases the record and blocks nobody, and the cell
keeps L.

`grant` fires only once a majority's grants are counted, so an attempt a
promise refuses leaves it set for the retry. The control is
`H2_LEASE_ELCUT=alone`: L's election held after its gather
(`lease_elect_hold_ms`) while the relay hangs the pair up, so L's own grant
is the only one and the remount is refused "no majority granted the term";
the module without the majority test elects L at one vote.

### The acknowledgment cut, as built

`cluster-wire.sh H2_LEASE=ackcut` is the row "A dies after commit
acknowledgment" with two masters. In the harness's names L is the holder
(the table's H) and H the replica (the table's R). L, elected at term 1,
writes a file whose `fsync` returns under a 10 s bound once H's
`VERIFIED` is credited; H's own device is read at that return, L's guest
is destroyed with no remount between, and H's device is read again while
L is down: the file is named both times. H alone is refused a
read-write remount for want of a majority's records, and L, booted on
what the cut left with its TLS key provisioned again, reads H's record
and is elected at term 2, with both devices naming the file. The
control is the module whose replica does not commit at its verdict
(section 6, item 1): L's `fsync` still returns 0, and H's device names
the file neither at the return nor with L down.

### The client's cut, as built

`cluster-wire.sh H2_LEASE=clientcut` is the row "client disappears during
a transaction". Nothing forwards a write (section 10, item 5), so the
client is the holder's own host and its loss is the holder's. The
replica's sync threads are frozen (`sync_freeze`, debug build), which
keeps what the holder commits off the replica until the cut. The holder
writes one file with an `fsync` and another with none, and its guest is
destroyed while the `fsync` still waits: the first is on the holder's
media, committed there before the wait began, and on no other; the second
is on neither unless the holder's 30 s sync ran in between. The holder
boots again as the acknowledgment cut's does and is elected at term 2,
since its record is held and the replica's, at the same data term, is
not (section 3), and the threads are thawed.

Neither write was acknowledged, so the row allows each to be there or
not. What the cell asks is that the two images end holding one tree, and
that it is the one the cut left on the holder: an unacknowledged write
the holder had committed survives, because the holder leads the next
election. `H2_LEASE_CLIENTCUT=held` is the control, the threads left
frozen after the return, and its images differ by the first file.

With a third master (1.0.182, `cluster-three.sh H2_THREE=client`) both
others are frozen, and the return is the same but for the vote: all three
answer, and the holder leads by its record.

### The candidate and a third member, as built

`cluster-three.sh H2_THREE=prepare`, `persist` and `grant` cut the power
of a candidate that has just let its own term go, at each of the three
phases. With two masters nobody is left to elect; with three the other
two elect one of themselves by each other's vote, at the term after the
one the candidate asked for where that was already granted, and after the
wait section 8 gives a promise. The candidate, booted, is refused and
rejoins by the demotion pass.

These cells found a fault that two masters could not show. A member grants a
vote by committing its own rows, and one asked for its vote after it had let
its old source go had no element but its own. Its sync counted two masters
of its own accord and recorded an `ENOTCONN`, which the first `fsync` after
its own election then answered, for a file that was on its media and on the
third member's. A frontend XOP carries the rule itself now
(`HAMMER2_CLUSTER_LEASEONE`), where the rule had been read off a slot the
XOP left out.

### The reconnect, as built

`cluster-wire.sh H2_LEASE=relink` is the row "transport reconnect during
synchronization", and section 14's reconnection. The holder takes its
term with a bound of 30 s and writes a file whose `fsync` waits. The
replica's pass is held after the round that copied the file
(`sync_round_hold_ms`, debug build), the relay hangs the pair up inside
the hold, and both ends dial again over TLS. The held pass finds its
source gone and ends unverified, its target snapshot standing; the next
pass takes that target up and verifies, and the `fsync` returns 0 in the
term it began in.

Nothing in the lease is told of the new connection. A renewal is counted
by the key its link is bound to and not by the connection
(`hammer2_lease_renew_serve()`), so the first one over the new link moves
the bound as the next one over the old link would have.
`H2_LEASE_RELINK=late` is the control: the bound at its default 10 s and
the dial 15 s after the hang-up, so the term lapses under the `fsync`.

### The planned handover, as built

`cluster-wire.sh H2_LEASE=healthy` is the healthy row with two masters.
The holder makes 100 files with an `fsync` each and a `syncfs`, every one
answered 0, and is remounted read-only; its term is released at a cut the
replica's level line carries. The other member is remounted read-write
inside `W` of the last renewal and is elected at the next term with no
wait. The first pass on the member that let go is the demotion's and acts
on nothing below the root. The new holder makes 100 files in its turn and
hands the term back the same way, and the last release is read from the
media. Both images then hold one tree.

`H2_LEASE_HEALTHY=behind` freezes the replica's threads and writes one
more file with no sync before the remount. The term ends held and the
other member is refused `EROFS`. Thawed, the first member takes a term
again, syncs, and hands over.

The controls are modules with one thing taken out: the release, the end
of the promise, and the release's compare, which under `behind` hands the
term to a member without the file.

### The outage and the stale writer, as built

`cluster-wire.sh H2_LEASE=outage` is `quorum_loss` with its return. L
makes files with an `fsync` each, one after another, and H's guest loses
power under them. Every file whose `fsync` answered 0 is on H's cut
image; the first `fsync` after the cut answers `EIO` when L's bound
passes, and none answers 0 again. H, booted alone, is refused a
read-write remount. L, its device closed and opened, is elected by its
level, and the file no one acknowledged stays on L and is carried to H.
The control runs the same with `fsync`s that wait for no replica.

`H2_LEASE=stale` is C5's reading. A process on L keeps an acknowledged
file open and writes it, with no `fsync`, across the hang-up and L's
bound, so its inode is modified when the term ends. The 30 s sync then
writes it on L's device with the term down, which nothing stops. H is
elected at term 2, and L's demotion pass leaves the file as H has it, so
the two images hold one tree. The control is rule 2's.

### The SLAVE beside a lease, as built

A lease member admits no second local element of its cluster
(`hammer2_pfsalloc()`), and the PFS-create ioctl refuses a listed member's
cluster before its transaction, so a SLAVE of the cluster needs a host that
is no member. `cluster-three.sh H2_THREE=slave` puts one on the third guest
beside a lease of two masters.

`hammer2_lease_follower()` is the test: the PFS's local element is a SLAVE
and its device's rows name two or more masters. Before it, the SLAVE
registered every master it was sent. Two masters agree on no root while one
of them leads, so its pass found no quorum and copied nothing for as long as
the cluster ran.

A follower takes its source by the rule of a replica among three members
("The lease over N members, as built"). It asks each master whether it holds the term
and registers the one that does. Its pass copies only from a snapshot whose
taker held a term no older than its own rows'. The first pass in a term runs
rule 2 at the cut that holder was elected at, since a follower may have
copied from the old holder what no majority acknowledged. It runs no live
pass.

It differs from a replica in what it sends. It renews nothing, so no pong
tells it that its source's term has ended, and an old holder's root never
changes again. An idle follower therefore asks its source at every poll and
lets it go when it holds no more. It grants nothing, sends no `VERIFIED` and
is sent no hint, so it is up to one poll behind the holder, and it commits
its own device only when that device syncs.

The cell copies from the first holder, through a planned handover to the
second, then cuts the second from the other master with its link to the
SLAVE up. The term lapses, the SLAVE lets the idle source go, and it finds
the holder of the next term once the masters are linked again.

A master older than this change refuses the question, and a follower beside
only such masters copies nothing. So does one whose rows name a single plain
master twice, once for each of two addresses: the rows are the count of
masters, that master belongs to no lease and says so, and its log has "no
enabled MASTER row for that cluster". A master that moves to another address
has its row replaced, the new one added and then the old one deleted, which
leaves the link that is up alone. Taking such an answer for a plain master's
would let a SLAVE follow one that was removed from a lease.

## 14. The handoff's "must distinguish" list

The archive's section 14: each item of
`HAMMER2_AGENT_HANDOFF.md:470-481`, one line, the cell that tells it
apart or out of P8 with the reason. The cells named are the archive's
cell map as section 13 confirms or corrects it.

| item | under the lease | cell, or why not P8 |
|---|---|---|
| local media failure | the holder's device in error (1.0.116's mark): it cannot persist a term or a commit, so it stops renewing, its replicas read its refusal on a live link (the renewal reply's state, section 8), and it enters the shutdown state; a replica's device in error refuses its pass and sends no `VERIFIED` | a device error placed under the holder (`dm-flakey` `error_writes`, as `fsync-errseq.sh` places it) with the replicas reading a refusal on a link that stays up, against the node-failure cell's silence; 3.2 |
| node failure | silence on every link; the replicas cannot tell it from a partition and do not need to, since the bound treats both alike | "A dies after commit acknowledgment", the holder's guest destroyed; 3.2 with two masters, 4 with three |
| network partition | the holder is alive and sees the silence itself: it reaches its bound and enters the shutdown state, which is what separates it from node failure, on the holder's side only | "B loses connectivity to A" (section 8's cells), reading both sides; 3.2 |
| quorum loss | no majority: the holder enters the shutdown state at its bound, a replica holds no term and grants nothing it cannot, writes and acknowledgments stop | `quorum_loss`, all but one master gone; 3.2 (two), 4 (three) |
| stale master | a demoted holder, or a replica restored from an older image: it never wins (section 3's record), its source is the term's holder, and its own writes are overwritten by the demotion pass (section 7) | `stale_rejoin` and "master storage stale but reachable"; 3.2 and 4 |
| soft-master operation | a local read under lost quorum that may present stale data as current | out of P8: Dillon's soft-master mode, which the cluster note sets outside P8's modes (`CLUSTER_PROTOCOL_DESIGN.md:1749-1752`); a lease PFS answers `EIO` in the shutdown state (section 9) |
| synchronized slave | a SLAVE beside a lease cluster: its source is the term's holder by the same rule as a replica's (section 5), never a quorum focus, and it answers nothing in the election | a SLAVE on a host that is no member, read through one handover and one lapse, at stage 4 (section 13, "The SLAVE beside a lease, as built") |
| snapshot and autosnap state | a snapshot is a local single-MASTER PFS with no row and no thread (`hammer2_vfsops.c:806-809`), so it is outside the lease; the pass's own `.h2sync-*` snapshots are the pass's | out of P8: snapshots of a lease PFS are not replicated, and autosnap is DragonFly's userland; the pass's snapshots are read by every pass cell already |
| reconnection | a redial inside the lease's bound keeps the term (the renewal resumes on the new connection); one after it finds the holder in the shutdown state | "transport reconnect during synchronization", re-read with the write-capable replica pass; 3.2 |
| reintegration | a stale master rejoins as a replica of the current holder and becomes level by the pass, which is the lease's form of Dillon's "a final synchronization pass ... with quorum operations blocked" (the design document, lines 628-681); concurrent masters reintegrating each other is P9's | `stale_rejoin`; 3.2 and 4 |

### The holder's media failure, as built

Two halves, since the failure reaches the replica by two routes.

The term stops where the device is marked in error, by the sync that read
the failed write or cache flush: `hammer2_lease_dev_error()` finds the
clock of a term held on that device, ends its bound at that moment, and
the lapse work sets the shutdown state. The next renewal is answered
refusing over a link that is still up, which tells this row from a node
failure. `hpanic()` marks every device from any context, so the serve
reads that mark itself.

A source's snapshot is served only of a state its device committed. The
snapshot runs the PFS's sync before its cut, and `hammer2_vfs_sync_dev()`
now says whether that sync reached the volume header; when it did not the
snapshot is refused `EIO` and the pass has no source. Before 1.0.171 the
result was dropped. The snapshot copies the root as last flushed in
memory, so a holder whose header could not be written handed its replica a
tree its own media never named, and the replica committed it. The holder,
booted again at its last header, takes its transaction ids from there, so
it issues ones the replica already holds. In the runs on record a pass
between the holder's return and its first write removed what the holder
had lost, and the media ended equal; nothing made that pass come first
but the wait an election takes for a promise. The refusal covers a
flush that failed without marking the device too, and a pass over a local
or a non-lease master alike; the pass's own target snapshot is not
refused.

`cluster-wire.sh H2_LEASE=mediaerr` reads both, by a failed cache flush
(`fail_cache_flush`) under the holder's `syncfs` of 100 files: the
replica's device must not name them, the holder's reads answer `EIO`, and
after the holder's guest is destroyed, booted, elected at term 2 and has
written the same names with other bytes, the two images hold one tree.

## 15. One negative control per mechanism

The archive's section 15: one control per mechanism,
placed where the mechanism executes. Each control is a scratch build or
a `HAMMER2_LOCKDEBUG` knob that removes the mechanism at its own line,
and the cell named must then fail on the check named and on no other.

| mechanism (section) | control: the mechanism removed at | the cell, and the check that must fail |
|---|---|---|
| term written to a majority before the grant's answer (2) | the persist moved after the answer | a cut between them leaves a holder acting on a term no majority holds (archive 3.2.3's control) |
| a grant on a majority's persist, not one member's (3) | grant on the first member's persist | "A dies after prepare": a holder exists at a term one member persisted |
| election by level, not by highest term (3) | the archive's default rule | section 3's three-master order: the acknowledged write absent from the new line |
| the acknowledging pass writes the cut (1, 3) | the cut left with the unpruned round | the same order with the acknowledgment on a pruned pass |
| a restart is a term change (3) | the holder resumes its term after a mount | a cut handed out before the crash compared with one after it, the older winning |
| the gate reads the term, not the link (4) | today's predicate, a remote slot present | a replica mounted with its link down accepts a write |
| the holder admits no element (4) | the local join's refusal off | `join`: the refusal's line absent, and with the element joined the three checks that follow from it, the second election refused for more than one local master, threads on the holder, and the media left at the first term |
| the holder's own slot takes no pass (4) | the pass's head test off | `noquorum` passes counted on the holder |
| a replica's frontend reaches the holder alone (4, R1) | the skip off | a replica's read reaches two elements, from the printed count |
| the source named by the term (5) | the quorum focus as source, three masters | the replica never passes while the other replica lags (`EINPROGRESS` counted) |
| a clustered MASTER mounts with a thread (5, T2) | the `pfs_nmasters <= 1` skip | no pass after a late registration |
| the reserve reads a majority's least free space (5, F1) | the holder's own device only | a write admitted on the holder that the smaller replica's pass refuses `ENOSPC` |
| `fsync` waits for a majority (6) | return at the local commit | "A dies after commit acknowledgment": the acknowledged write on one medium only |
| the lease's bound on the holder (8) | the lease test compiled out | the holder serves reads past `L`, by its printed anchors |
| the replica's wait `W` (8), the cell printing both anchors, the transit and the `ρ` taken beside the verdict | `W` set to 0, failing on the promise check alone | a grant of T+1 sent before `L` has passed since the replica's last renewal |
| the shutdown state (7, 9) | the state's `fsync` arm, leaving `pmp->rdonly`'s | `fsync` on the shut-down holder returns 0 (`hammer2_vnops.c:1612-1613`) |
| the demotion pass's rule 2 (7) | rule 2 off | a key both lines wrote in the gap survives on the demoted holder with its bytes |
| the counter raise (10) | the raise off | a key written by both lines at one tid |
| rollback by a pass from the target (11) | the rollback skipped | a promoted replica cut mid-pass serves a key of the unverified pass |
| no live pass on a lease PFS (11, I2) | the idle stamp's live pass on, through a debug knob built with the removal so the control has a placement in the built code | a replica acts on keys with no target (the `acted` count of section 11's reading) |
| lease commands only on a keyed link (12, A1) | the accept predicate's plaintext arm mutated to admit, with the harness's plaintext knob off (the knob and the control must not be one switch) | a grant forged by `h2loop`'s frame rewrite is counted |
| a lease payload checked by its handler (12, state model's frame classes) | the handler's range test removed | a term or cut rewritten by `h2loop` and the frame signed again, passing every CRC, is acted on |
| one vote per member (12, 17) | votes counted per link | one member's two links elect a holder alone with three masters |
| one element on two links (12, 17, H3) | the device keeps both links | one element on two connections with two keys is counted twice |
| `REMOTE_ADD` keeps the lease bytes (12) | the whole row copied | the term reads userland's value |
| a new row takes the cluster's term (12) | the new row keeps userland's zero | add a second row, delete the first, and the term reads 0 |
| `REMOTE_DEL` refused while a term is held (12) | the delete allowed | add, delete, add resets the term to 0 and the member grants a term it promised |

Placement is the rule's: each control's break sits on the line that
section names, so a control that fails elsewhere is a control of
something else and is redone.

### Still to do

Nothing. Which controls are a knob and which a scratch build is in
`doc/history/harness-notes.md`, a control at a time. The row of the cut that the
acknowledging pass writes is read by `H2_THREE=lost`, where the pass that
acknowledged was a pruned one and its cut decides the election. Four rows
of the table above could not run as written, and stand as follows:

- A restart is a term change: no mechanism to take out. A mount starts
  with no term in memory and a writer exists only by an election; the
  `restart` cell reads it and has no control.
- The shutdown state: with it removed, `fsync` still waits for the
  majority and cannot answer 0. Its control is read by `syncfs`, which
  answers `ETIMEDOUT` where the state gives `EIO`.
- Forged lease frames, both rows: driven by `cluster-dmsg.sh`'s lease
  mode, one end of the link being the test's own, and not by the relay,
  which cannot rewrite a TLS record.
- One vote per member: votes are counted by `pfs_fsid`, and two links
  that carry one member cannot be made, since the device ends the older
  one. That rule's own control is the row after it.

## 16. 3.2 and 4 re-cut against the leans

### Stage 3.2, two masters

| # | the archive's | under the leans | moved by |
|---|---|---|---|
| 1 | C2: insert and destroy carry the source's tid | replaced: leaves already carry the source's tid and an inode's is withheld until its subtree is clean, so stamping at insert or destroy is the early stamp upstream's 0 prevents. What C2 threatens is an inode reading equal over a kept or failed key once the rescan set is gone; a kept target at a pass's start makes that pass compare every inode (reproduced on `0b1a0a9c`: a punched block kept on the slave after a restart, and the pass verified). The tid fingerprint reading stands for leaves and inodes, indirect blocks excluded. Built: the pass changed as this row says, at 3.2.1 (1.0.130) | C2 reading |
| 2 | `update_tid` stamped on verification, C8 and C9 answered | replaced: the verifying pass writes the record's `cut` (with `data_term` and `held`) into the term row, outside the tree, so C8 and C9 do not arise; `update_tid` stays unwritten with the reason recorded. Control kept in kind: the cut written before verification, and an unverified replica then reads level. Returns as written if L1 is ruled. Built: 1.0.135 | 3 (L2) |
| 3 | the durable term, persisted before the grant's answer | stands, in the `copyinfo` rows of the cluster ((a1)), with `REMOTE_ADD` keeping the lease bytes and `REMOTE_DEL` of a cluster's last row refused while a term is held. Built: 1.0.136, and a failed cache flush counted as a failed write under it (1.0.137) | 2, 12 |
| 4 | lease commands, authorization, `link_verifier`, abandoned states, counter raise, handover | changes: lease commands only on a keyed link (A1) with a debug knob for the plaintext relay cells; one vote per member by `pfs_fsid`; `link_verifier` deferred with its trigger; the counter raise moves to 8 (it belongs to promotion); the gather before any term moves, the step bound K at the grant, and a promise raised toward a higher record read by at most K a frame. Built: the grant's bound (1.0.138), LEASEREC and LEASETERM (1.0.139), the election (1.0.140); the handover is a remount and no command (row 8) | 12, 10, 3 |
| 4b | the loopback first | stands; built as `cluster-dmsg.sh`'s lease mode, on one guest (1.0.139) | |
| 5 | holder read-write, replicas read-only, no element admitted, term read first | changes: the read-write mount asks for the term and waits for the grant within the bound (M3); the gate reads the term; three admission routes closed (registration, local join, the holder's own slot's pass); a replica's frontend reaches the holder's element alone (R1, the N8a.5 skip built in and keyed to the slot). Built: the read-write mount's election (1.0.141), the replica's mount (1.0.142), the local join refused (1.0.143) | 4 |
| 6 | the write-capable wire pass, late-registration thread, free-space carry | changes: the source named by the term, not elected by quorum; a thread on every clustered MASTER at mount (T2) in place of a thread started by registration; the free-space obligation reversed (F1: the holder's reserve reads a majority's least free space, carried in `VERIFIED`); the idle stamp's live pass removed on a lease PFS (I2). Control for F1: off, and a write admitted on the holder that a smaller replica's pass refuses. Built: T2 (1.0.144), the source named by the term (1.0.145), I2 (1.0.146), F1 (1.0.154) | 5, 11 |
| 7 | the acknowledgment, `fsync` signalling the thread, the bound, `EINVAL` | stands with: W1' (a one-way hint, the poll behind it); `VERIFIED` naming term, cut and free space; `ETIMEDOUT` unrecorded at the bound while the term is held, `EIO` recorded once it is lost; `syncfs` waiting on the same round when `->sync_fs` is called with `wait`. Built: the replica's commit at its verdict (1.0.147), the acknowledgment and its bound (1.0.149), the hint (1.0.150), `syncfs` (1.0.153); `EINVAL` waits for a second acknowledgment mode (section 6) | 6, 9 |
| 7b | lever 2's S5 event; whether a pruned pass may acknowledge | stands as the decision point, with the lean that it may (section 1's (b)), the acknowledging pass then writing the cut; gated on N8d's detection line and periodic unpruned round existing. Built (1.0.161, and pruning by default at 1.0.163): a pruned verification on a lease replica is credited in the term it pruned in, the first verified pass of a term is unpruned, and the detection line names the recorded cut (`doc/SYNC_DESIGN.md`, "As built (step 7b)") | 1, 3 |
| 8 | shutdown state and demotion, three commits | stands, plus: the rollback by a pass from the target at promotion (P3) and the counter raise to the cut, both in the promotion path; demotion leaves by unmount and a read-only mount, not in place. Built: the shutdown state at the bound (1.0.164); P3 and rule 1's raise in the promotion path (1.0.165); rule 2 and the retry (1.0.166); the release a remount to read-only makes, for the planned handover (1.0.173) | 7, 10, 11 |
| 8c | none | new: the lease's time. The ping and its reply carry the term and the record, anchors on both sides, the replica's wait `W`, the holder's bound into the shutdown state. Loopback arm first, as 4b. Built: the renewal (1.0.155), the holder's bound (1.0.156), the voter's wait (1.0.157) | 8 |
| 9 | `fail_lease_at` and the harness | stands, one phase name per section 13 placement; the harness is `cluster-wire.sh H2_LEASE=<cell>`; `fail_lease_at` and the elcut cell at the election (1.0.167) | 13 |
| 10 | the two-master cells | stands, as section 13 writes them, with the lease expiry cell from 8c; the healthy cell's SLAVE arm (section 14) moves to stage 4, which has the third host a SLAVE needs. Built: the acknowledgment cut (1.0.170), the holder's media failure (1.0.171), the client's cut and the reconnect (1.0.172), the planned handover (1.0.173), the outage and the stale writer (1.0.174, with stage 4's first increment), a late link, a record repeated or altered, and the demotion pass cut (1.0.175) and starved (written at 1.0.175, where it failed; passed since 1.0.178) | 13, 14 |
| 11 | record, rows, matrix rows | stands | |

Order: 1, 2, 3, 4, 4b, 5, 6, 7, 8c, 7b, 8, 9, 10, 11. 8c moves ahead of 7b
and 8 because both need the bound. 7b's credited pass writes a cut under the
term, lowering nothing, and 8's shutdown is entered by the bound. 7b stays
after N8d in any order. 7 before 8c is safe in stage 3.2 because with two
masters the majority is both: no term changes without the holder's own
grant, so no second holder can exist while 7 runs without a bound. Stage 4's
three masters do not start before 8c.

### Stage 4, three masters

Its first item was the hub on two guests with the duplicate-registration
check. Section 17's ruling, taken again, replaces the hub with one
connection per peer, and the stage is three increments: the connection
per peer read between two hosts, with the lease unchanged; the lease
over N members, read on three guests by `cluster-three.sh`; the
three-member failure matrix. Built: the first at 1.0.174, the other two at
1.0.175. The duplicate check
stands as a safety check, since votes and acknowledgments are counted
per member.

The three-master cells of section 13 replace the
archive's list where they differ (the A/B/C cell's two shapes, the
promoted mid-pass replica of section 11). The healthy cell's SLAVE arm
(section 14) runs here, on the third guest, since a lease member admits
no SLAVE of its own cluster beside its MASTER.

### What the checkpoint ruled

Every lean, as the header's table lists: the term and level in the rows
(2, 3); M3 (4); `ETIMEDOUT` while the term is held (9); a pruned pass
that acknowledges (1, 7b); A1 with the replay row deferred (12); H1
(17), since replaced by H3; the SLAVE beside a lease cluster in P8 (14). So the table above,
reviewed in the note's three audit rounds, is stage 3.2 and stage 4 as
built, in the order written, and the archive's text for both is read
through it.

## 17. Three members on one message interface

### The archive's obligation and default

The archive's section 17: a device has one message
interface (`hammer2.h:1068` at this tree, `kdmsg_iocom_t iocom`) and a
reconnect replaces its descriptor, so three masters need more than one
connection per device or a hub that forwards spans over one. Default 17: a hub, DragonFly's own `hammer2 service` shape, grown
in P8 from `h2loop`'s relay mode to N peers as a test forwarder, the
kernel detecting a duplicate registration by `pfs_fsid` (stage 4.2); a
production forwarder out of scope; more than one iocom per device
declined unless the hub fails a stage-4 reading.

### The precedent, read

libdmsg's span code (`lib/libdmsg/msg_lnk.c:41-89`, the design comment)
aggregates every `LNK_SPAN` a daemon receives by cluster and node,
keeps the received spans sorted by hop distance, and opens its own
outgoing spans on each connection for the best N, with a maximum
distance of 16 to stop closed loops (`:44-48`). Transactions then travel
on circuits: a message names the open transaction it rides
(`msg->any.head.circuit`), which the carried `kern_dmsg.c` already
looks up (`:932-937`) and sets (`:1905`). In DragonFly every mount's
kernel holds one connection, to the local `hammer2 service`, and the
daemons connect to each other; the kernel never holds a connection per
peer. So the hub is Dillon's design, and the kernel side of it exists in
the carried code; what the port lacks is the forwarder.

### What the lease's traffic needs from the topology

With three masters H, R1, R2:

- R1 and R2 each reach H: the pass, `VERIFIED`, the ping (sections 5,
  6, 8);
- any member reaches every other for an election (section 3) and for a
  handover;
- no replica needs the other replica's element (section 5: a replica
  registers the holder's alone), but each sees its span through a hub,
  and must refuse to register it, which the term-named source already
  gives.

### The trust consequence the archive's default does not state

Section 12 leans to A1: a lease command is accepted only on a link that
bound its cluster by key. Under a hub, the link a kernel holds is to the
hub, not to the member that sent the frame, and kernel TLS ends at each
kernel. `h2loop` today relays a TLS pair's bytes it cannot read
(`test/h2loop.c:108-115`, `--raw 1`), which works because one pair is one
end-to-end session. A forwarder that routes by span among N members has
to read frames, so it must terminate each member's TLS: the hub holds
every member's key and vouches for every frame it forwards. That is
DragonFly's trust model (the daemon holds the keys and the kernel trusts
its local daemon), and it puts the forwarder inside the lease's safety:
a hub that forges a grant or a `VERIFIED` is a split brain.

So the choice is three-way, not two:

- **(H1) Hub, trusted.** The archive's default with the trust stated: in
  P8 the hub is a test forwarder on the host the harness controls, and
  the note says a lease cluster's safety includes the forwarder's
  integrity. A production forwarder is out of scope and inherits this.
- **(H2) Hub that cannot forge.** Lease commands carry an end-to-end
  authenticator between members (a MAC under a cluster key the members
  share, outside the link's TLS), so the hub routes frames whose lease
  payload it cannot alter. New crypto in the kernel for one message
  class; nothing in the carried design asks for it. Its parts: an HMAC
  through the kernel's `crypto_shash` (which the port uses nowhere
  today), a per-cluster key and its loading path beside the link PSKs,
  a tag and a sequence number in every lease command against replay,
  and the controls for a forged, a replayed and an unsigned frame. No
  estimate in days is written for it, since no stage reads it unless
  the checkpoint refuses both H1 and H3.
- **(H3) One connection per peer.** End-to-end TLS per pair, no
  forwarder in the trust base. Changes the carried core at the single
  `iocom` (`hammer2.h:1068`) and at every reader of `hmp->iocom`, which
  the archive declined for that reason.

Lean: H1 for P8, because it is Dillon's model and the forwarder is a
test tool in P8; H3 is the answer if the checkpoint will not put a
userland forwarder inside the safety of acknowledged writes, and its
cost is the stage-4 estimate's largest unknown. H2 is listed so the
checkpoint sees that the trust question has a third answer, not as a
recommendation.

### The ruling, taken again

H1 was ruled over H3 because H3 "changes the carried core at the single
`iocom` and at every reader of it". That cost had not been counted.
Counted before stage 4 began, it is this. The carried message core,
`kern_dmsg.c`, needs no edit: it holds the device only as an opaque
`handle`, and every thread, state tree and queue hangs off the
`kdmsg_iocom_t` it is given. What assumed one connection was
`hammer2_iocom.c` and 36 functions of `hammer2_remote.c`, both the
port's own files.

H1 needs most of the same split. Under a hub one link carries two replicas,
so the renewal record, the ping and the snapshot list become per member and
are found by circuit. H1 then adds what H3 does not need: every request sent
under its span's transaction, a liveness per member that the hub's own
answer cannot stand in for, and an identity other than the link's key wherever a
vote or a renewal is counted. It also adds a forwarder of N peers that ends TLS and
is a test tool by its own text, so that no three-member cluster could be run
by a user. H3 keeps section 12's one key, one vote, one link as it is, keeps
every link's TLS end to end, and is run by the dialer that ships.

So H3 is ruled: one connection per other member, no forwarder, nothing
between two members in the trust base.

### Duplicate registration

A member can see one node's span more than once: two links to it by two
keys, or a reconnect before the old span's delete (and, through a hub,
two paths). The kernel
detects it by `pfs_fsid` (stage 4.2). For the lease the same identity
counts votes and acknowledgments (section 12: one per member), so the
detection is a safety check there and not only a cleanliness one.

### One connection per peer, as built

A device holds `HAMMER2_MAXPEERS` entries, 7, the most elements a
cluster has less the member itself. An entry (`hammer2_peer_t`) is one
connection: its `kdmsg_iocom_t`, the spans its peer announced, the
remote state and the record of what the link proved. The mount hands
entry 0 to what it sets up, and an entry lives as long as its device.

The key a handshake proved names the peer. `hammer2_link_peer()` gives a
new link the entry whose last link proved the same key, so a redial
replaces that peer's link and no other; with none it takes the first
entry with no link, and with every entry in use the intake is refused
with a line. A plaintext link proved nothing, so all plaintext links are
one peer and replace each other, and none ends a keyed one.

Several handshakes run at once. An intake used to cancel the one
pending, so two members dialing a third together would each have ended
the other's; it now cancels nothing, up to `HAMMER2_MAXPEERS` attempts
wait on the device, one more is refused `EBUSY`, and each runs out its
own deadline. One work item walks them, and swaps a descriptor in under
`hammer2_mntlk`, one at a time.

One element reached by two links is one member
(`hammer2_remote_twice()`): when a second link announces the cluster id
and `pfs_fsid` of an element registered through another, the older link
is hung up and the element registers through the newer. That is also how
a member that changes its key moves over, since its old link would
otherwise stay up beside the new one for as long as both hosts did. The
old link's slot is let go by that link's own work item, which a busy
`hammer2_mntlk` puts off, so a registration first detaches every slot
whose link has no span registered for the cluster. Without that the one
master is counted twice, and the count is never lowered: a slave would
want two masters and answer `ENOTCONN` until its volume is unmounted.

One consequence is the operator's. Each end picks the link to hang up
by the order its own registrations ran in, so two links dialed within a
moment of each other can each be ended by one end, and nothing in the
kernel dials again: the dialer brings one back. A lease replica that
comes back under a new key is the voter it was, since a holder counts
renewals by `pfs_fsid`.

The promise a voter makes moved from the link to the device, since a
voter promises a term and not a link. The snapshot a holder keeps for a
replica carries the entry in its name after the first
(`<label>.h2sync-peer<n>`), since a second replica's request would
otherwise delete the snapshot the first is reading. The number stands
behind the suffix, where no PFS's own name can run into it. A crash
leaves the snapshot under its number, and the replica's next link may be
another, so a request deletes every number of its label that no link
records. An ended link's record is dropped by the same request, since a
member that moved to a new key never uses the old entry again.

### Several clusters on one link, as built

A key binds up to ten cluster ids, so one link carries every cluster the
two hosts share. A pass, an election and a lease command name their
cluster, and a promise is kept one a cluster. The renewal was not: a
link's tick stopped at the first replica it found, so of two clusters one
host held, every other member renewed the same one and the other's holder
passed its bound ten seconds into its term. Since 1.0.182 the tick keeps
an entry a cluster (`struct hammer2_remote_lease`): the record sent, the
last answer's token, the count of answers that served no term. A member
that finds no clock of the term asked about answers with the cluster's id
all the same, so that the miss is counted against that cluster and lets
go of its source alone. A holder's hint waits in a list, one a cluster.

`cluster-three.sh H2_THREE=two` reads it: one host holding two clusters
for three times the bound, then two hosts writing one each, then the same
with the link between the two writers stopped. The control is a link that
stops at the first cluster it finds.

What the clusters of a link still share is the server's queue, which runs
one request at a time (`hammer2_remote_init()`): a pass of one waits
behind a request of the other's, at most a 4 MiB piece of a scan.

What the clusters of a host share is the module's mount lock. Each has a
sync thread of its own, and a pass takes `hammer2_mntlk` several times. An
unmount holds that lock while it waits for a thread to stop, so no thread
may sleep on it. Up to 1.0.181 a thread that found it held gave up what it
was doing, a verified pass's credit among it, and slept to its 5 s poll.
Two threads that met once met again at the next poll, and with two hosts
writing the first run of this cell read an `fsync` of 21.5 s. A thread now
tries for up to a second, gives up at once when told to stop, and after a
refusal runs its next pass without the poll (`hammer2_sync_mntlk()`).

Nor may a thread hold the lock while it waits for another host. A master
serves a snapshot request under its own mount lock, and up to 1.0.181 a pass
asked under its. Two hosts that each held one lease and copied the other's
cluster could ask at once, and then each request stood at a lock the other
pass held, until the 10 s bound failed both. The KASAN run of this cell read
an `fsync` of 21.6 s from it.

The pass now lets the lock go to ask and takes it again to register the
snapshot (`hammer2_sync_snap_remote()`). The slot, the holder and the lease
record may have changed in between: each is read again, and a snapshot that
no longer serves the pass is given back. The snapshot's delete goes over the
link too, so every end of a pass sends it with the lock let go, and a caller
that must keep the lock sends none: the master drops what is left at the
link's end or at the next request.

Two busy hosts seldom meet, since a pass of one cannot end while the other
holds its lock. The cell freezes the sync threads of both writers, thaws
them together and holds each first pass 3 s at its request
(`snapreq_hold_ms`); its control keeps the lock over the wait.

### The lease over N members, as built

n is the cluster's MASTER rows and this member, a majority is
`n / 2 + 1`, and the holder's need is one less, the other members its term
rests on. A row counts while it is enabled, and a disabled one as long as
it names a term: disabling a row stops the service of a member and takes
nobody out of the count. A member is the `pfs_fsid` its span announces, never a link or a
key, so one reached by two links has one vote, one renewal and one credit.

A third member breaks eight things two could not show, and each has a rule:

1. A renewal counted before its sender knew. A voter's promise to the
   holder starts when the pong arrives, and the holder anchored when the
   ping did, so in between the voter could grant another member's term with
   the holder still counting it. The pong now carries a token, the holder's
   own `jiffies` at the ping, and the next ping carries the last token its
   sender got; the holder anchors at the moment that token names, which the
   sender's promise outlasts. The bound falls one renewal period (`L / 4`)
   earlier after a cut than it did. A replica answers a first token at
   once, so the first anchor is not a period late.
2. A promise names no member. A record that read released ended any promise,
   whoever it was made to. A promise now carries the `pfs_fsid` it was
   made to, only that member's released record ends it, and a member that is
   electing or holds answers its record without the released flag, or a
   voter that has just granted it would drop that grant's promise.
3. An older renewal over a newer grant. A pong for term T that arrives after
   the member granted T+1 used to move the promise back to T. A promise's
   term now never goes down, and a pong for a lower one is dropped.
4. A candidate that burns a term. One cut from the holder alone could gather
   a majority, grant itself T+1 and be refused, and its record, above the
   holder's, could then neither follow nor renew it. A gather now asks beside
   each record whether that member would grant now (`LEASEREC` with
   `key_beg` 1), and without a majority willing the answer is `EAGAIN` and no
   term has moved. This is Raft's pre-vote (Ongaro's thesis, section 9.6).
5. A record that moved between the gather and the request. The candidate
   made the only compare, on records it had read. Held up after its gather,
   it could ask for T+1 while the old holder was elected again, had an
   `fsync` acknowledged by the third member and let the term go, and both
   would have granted a tree without that write. The voter now compares its
   own record with the one in the request and refuses a candidate it leads,
   which is where Raft puts the test (section 5.4.1 of the paper).
6. A grant repeated. A candidate whose rollback outran its bound asks for
   its term again, and a voter repeated any grant its promise named. It now
   does so only while its rows still name that term, since a member that has
   itself taken a later one keeps the old entry, and only where the promise
   is a grant's: a term a member raised itself to and merely renewed is on
   no media, and a crash would let it vote in that term twice. A grant
   renewed by the member it was made to stays a grant. With two members the
   voter renews the candidate from the moment it granted, so by the second
   asking the promise has always been a renewal's as well.
7. An old source renewed. A voter that grants detaches the holder it was
   renewing, since that member may be a candidate for the same term and
   would take the promise over with its next pong. Rule 6 then still
   refuses it the term, so either rule is enough; and a candidate stops
   its own renewals before it grants itself, so that an answer on its way
   is not carried back to the holder it is leaving.
8. A count of members that differs. A row names a cluster and not a member,
   so a member whose rows are not yet written, or already gone, still
   answers on its link. The candidate states the number it counts in
   `key_end`, and a voter whose rows say another number grants nothing.
   Zero, from a version before the count was sent, reads as two.

The replica's source is the holder, and with three members the other element
on a link need not be it.

A replica registers the member that answers it holds the term now
(`LEASEREC` with `key_beg` 2), in no earlier term than its own tree is of.
While it has none it asks every link again at each poll, and once as it
lets go of a source whose term went, in a pass, at a renewal or, for a
SLAVE, in its idle test. A holder's first hint often comes ahead of its
slot, and is what shows the old source to hold nothing; a registration that
finds a hint not yet answered runs the pass it asked for.

Up to 1.0.181 both were left to the thread's poll, and a member copied
nothing from a new holder for up to 10 s. One that has granted a term asks
at once, and each tenth of the bound after, until the asker holds it: a
renewal goes to a registered source alone, so of two members a candidate
that the other one's record leads has no renewal while it rolls back. It
asks for the term again where that took more than half the bound.

A holder may let its term go between two passes, so a snapshot's reply also
carries the term its source held as it was taken and that holder's `C_w`,
both read under the hold of `hammer2_mntlk` that took it. A pass from a
source that holds nothing, or an older term than the replica's rows, copies
nothing and drops the element. The level is recorded only while the rows
still name that term, and the first pass in a term runs rule 2 at `C_w` with
every inode compared, on every member and not the demoted holder alone
(section 7).

Among two, a question carries the asker's term and raises the member asked,
in full if the term was won and to one short of it if not (section 3, rule
3). Among three or more it raises nothing, nor does a
request refused for a promise or for a record that leads the asker's: the
term may have been won by nobody, and a member raised to it could no longer
renew the holder it follows. One refused for asking too far above still
raises, which is how a member that lags catches up.

A member can still hold rows that name a term nobody won: a candidate that
granted it to itself and was refused, a member that granted it to one that
then failed, or one that read it in a gather. A pass from an older term than
the rows copies nothing, so up to 1.0.181 such a member copied nothing until
a later term was won, which on a healthy cluster is never.

It now follows the holder it finds, and its rows step down to that holder's
term (`hammer2_lease_follow()`). What allows it is the holder's own answer
that it serves: it serves while `need` others' renewals to it are fresh,
each of those promises for W to grant no other member, and a majority for
the later term would have needed one of them. So the later term was won by
nobody, and cannot be won now with the votes it had.

A member that promised another one steps down only once that promise has run
out, and one that granted a term after it asked, or read of a later one,
asks again: the answer it holds may be older than a new holder's term. The
rows never go below the term of the member's own tree. The step waits for no
commit: after a power cut the media may name the later term again, and the
device's setup is then a promise that holds the member back for W.

The election model (40,000 walks each, three members and five) finds no two
writers and no lost acknowledgment with the step in it. With the holder's
answer that it serves left out, so that a record of holding is enough, it
loses an acknowledged write with three members. Leaving out the wait for the
other promise loses nothing in the model; it is kept, since it costs nothing
and is easier to argue from. No run drives the test for a later term read
meanwhile, which rests on the argument alone. `cluster-three.sh H2_THREE=nobody` drives the
candidate's case on guests.

The holder counts credits by member: an `fsync` is answered when `need`
members' `VERIFIED` cover its ticket, the idle compare and the planned
release want the same tree from `need` of them, and a release claims the
latest cut among those. Each replica copies a snapshot of its own, so two
that hold one tree hold it at two cuts, and by the number alone only the
one that copied last could take the term. The member that lets go keeps
which credits were of the tree it released, in memory. Its answer to a
candidate's gather says so (`HAMMER2_LEASEF_LEVEL`, never on the media),
and the candidate takes the released cut for its own before the compare
(`hammer2_lease_cut_level()`), and into its rows once it granted itself
the term (`hammer2_lease_cut_raise()`). Where that member was unmounted or
restarted in between, the numbers decide and the later copy leads. The
hint leaves from a work item a link, since a silent member's request runs
to its bound and the others' acknowledgment must not wait behind it.

A planned handover needs no wait: the member that released is a voter, and
with the candidate it makes a majority of three. The third member, whose
promise to the old holder stands for up to `W`, refuses and is not needed.
If the releasing host goes away before the election, the candidate waits
that promise out.

All of it rests on two things a member's device must do. It keeps what it
acknowledged once a cache flush returned, and its media never goes back in
time. A member that loses either has forgotten a grant or an acknowledged
write and votes all the same.

One restored from an image of an earlier term never wins, since the voters
lead it, but its own vote can elect a member that lacks the write it forgot.

One restored from an image taken while it held the cluster's last term does
win: its record says held, which ranks above a replica's cut (section 3),
and the others then copy its older tree over writes they acknowledged. The
voters cannot tell it from a holder that lost its power. The cut a replica
records is a transaction id the holder draws after the commit its snapshot
copies, so a holder's own media may name nothing as late, and a test of the
candidate's newest id against that cut would refuse a sound holder after a
power cut.

To tell the two apart each replica would have to record how far the holder's
media had come at its last pass, which the record has no room for. So a disk
is not put back under a member: the operator takes the member out and adds
it blank (doc/USER_GUIDE.md).

#### Leaving and replacing, as built

A cluster grows one member at a time: majorities of n and n + 1 members
intersect and those of n and n + 2 need not. A row is written on each
device by its own operator command, so the order is the operator's.

What the driver checks, all but the last since 1.0.182 (the last row's
delete was refused before it):

- A holder's need rises with its rows and falls only with its term. A
  majority taken at the election alone would let a holder two additions
  behind acknowledge with one member of five, beside a holder the other
  three elect (`cluster-three.sh H2_THREE=member`).
- A device whose PFS is mounted read-write with no lease refuses a first
  MASTER row for its cluster, `EBUSY`: that mount would be a second
  writer.
- A PFS that has files as the row that makes it a member is written had
  them from no holder. That row records it, a cut of 1 beside a data term
  of 0 (`HAMMER2_LEASE_CUT_OWN`), which no pass writes, since a verified
  one records the holder's term. So this member leads every blank one, is
  the one elected first, and is copied. Before 1.0.182 the lower `pfs_fsid` was
  elected whatever the trees held, and the first pass of a member that
  had files deleted them under a blank holder's. Two members that each
  brought files lead each other: neither is elected and neither is
  copied, since which tree is the cluster's is the operator's to say.
  Beside a holder, a member that brought files is never copied over
  (`H2_THREE=form`). A row added later records nothing, since the member's
  first pass may have begun.
- The last row of a cluster that has a term is not deleted, `EBUSY`: the
  term would go with it, and a row added later could grant it twice. The
  last MASTER row is not deleted beside another type's either, nor turned
  into one: only the type `NONE` leaves the cluster.
- With the cluster's PFS deleted from the device its rows may go, and
  until they have a new PFS of that cluster is refused, `EBUSY`. The rows
  carry the record of the tree that was deleted, and an empty PFS under
  them would lead the members that hold the cluster's.
- A member whose rows name a term and no other master has left. It answers
  no request of a peer, and a MASTER row for that cluster is refused it,
  `EBUSY`.
- A voter whose rows count another number of members than the candidate's
  grants nothing (rule 8).
- A replica of two copies the other member only while that one holds a term,
  as a replica among more does, and registers it only where its own record
  does not lead that one's: data term, held, then cut, a tie registered. Two
  members that hold one tree go on answering each other across a handover. A
  member that leads has no source until the other has taken a term, and its
  reads answer `ENOTCONN`. Until 1.0.182 the other member was registered and
  copied whatever it held. A blank member in a lost holder's place was then
  the source of the one member that had the acknowledged writes, whose reads
  found no such file. A member that ended its term with writes of its own
  read the older tree; and a copy of a member that had let its term go was
  recorded at a cut above the one it let go at, so that member was refused
  the next (`H2_THREE=replace`, `leave`).

What it cannot check: rows count members and name none, so two devices
that agree on the number may mean different members. With C replaced by D
and C's own rows and key left in place, A and C make a majority of three
and B and D make another. And a member just added holds nothing: with an
acknowledged write on A and B alone, taking A out and putting a blank D
in leaves C and D a majority that never had it.

So the steps are the operator's, one member at a time:

1. To add: write the rows on every device, the holder's first and the new
   member's included, and link the new member last. Before the next
   change, wait for the new member's log to say that it holds the term's
   tree, a line printed at the first commit of a term with no debug bit
   set. An `fsync` on the holder shows nothing of it among three or more:
   an older member may have answered.
2. To take one out of three or more: with that member's links ended, by an
   unmount of its volume, since neither a row's delete nor a key's end one
   that is up, write
   a new file and see its `fsync` return 0, so that a majority without the
   member holds everything. The new file is what makes it a test: an
   `fsync` of an unchanged tree is answered by the credits that tree has,
   the member's own among them. On its own
   device turn its rows into no master's (`remote_pfs_type` `NONE`, one
   `REMOTE_ADD` a row), which ends its vote. Delete its row on every
   device that stays, and revoke its keys there. For a member that is lost
   or cannot be reached the keys are all that keeps it from voting.
3. A replacement among three or more is a removal and then an addition,
   never one step.
4. Of two members neither can be taken out this way: no `fsync` returns 0
   without it, and the row the other device has for it is that device's
   last, which is not deleted. Replacing it needs neither. Every
   acknowledged write is on the one that stays and each majority of two
   has that one in it, so a blank member under the row as it stands forms
   none without it. The old member's link ends first, or its vote and its
   `VERIFIED` stand in for the blank one's. The one that stays is mounted
   read-only and is elected again by the blank member's vote, whose record
   leads nothing. One whose term lapsed refuses the remount and is
   unmounted first.

A member that left keeps its tree and is a cluster of one. A read-only mount
reads its own element.

A read-write mount elects it alone, at a term past the last it granted, once
the promise it last made has run out; the election puts an unfinished pass
back as any other does, and its `fsync` waits for nobody. It does not come
back: the term and the record it writes alone may lead the cluster's, and
would put its tree over writes the others acknowledged. To serve that
cluster again, its PFS is deleted, its rows after it, and a blank one is
added as a new member.

Of a last survivor that is the only copy, so it keeps the cluster and takes
new members instead (step 4), or leaves and goes on alone, and a cluster
made later is made around a snapshot of it. That the others are lost is the
operator's word: two members told so of each other are two writers of two
trees. The holder leaves from a read-only mount, and its last MASTER row is
not turned, `EBUSY`, while the PFS holds a term.

A peer's renewal is admitted by the link's key and not by a row, so a holder
that left would keep its term, and no write of it could be acknowledged
again. `H2_THREE=leave` reads this, with the leaving member cut inside a
pass, a holder that tries to leave, and one of two members replaced beside
the writer; `H2_THREE=replace` has the writer itself replaced.

One operation that carries the member set in the term, as Raft's joint
configuration does (Ongaro's thesis, chapter 4), would replace the steps,
and is deferred in `hammer2_lease_members_locked()` with its trigger.

Every member runs one version. The rules above are in frames an older
module sends zeros in, and a holder that gets no token in its replica's
pings never moves its bound, so a pair upgraded one host at a time loses
its writer `L` after the upgraded host takes the term. Unmount the cluster
on both, load the module on both, and mount.

The rules were run before the code in a model of one-way delays, clocks at
rates within ρ, crashes, restarts and cuts of single links, asking that no
two members are inside their bounds at once and that every acknowledged
write is in each later holder's tree. Rules 5 to 8 came from a review of
the code and from the model given what the review found missing in it: a
delay between the gather and the request, the second asking, and what a
crash forgets. No run broke either property with every rule in; which rules
broke one when taken out alone, and which no run reached, is in the
record. The model is not the code.

### Still to read, under a hub alone

- Whether `kern_dmsg.c`'s circuit code, carried and unexercised by the
  port (every HM2 call today rides the connection's own transactions),
  runs as upstream's under the port's reader: the stage-4 hub's first
  reading.
- libdmsg's routing function in `msg.c` (the comment's "handled by
  msg.c in the state code"), which the forwarder reproduces.

<!-- citations end -->

## As built

3.2.2, section 16's row 2 with row 3's ioctl rules. The record takes
`reserved08`'s bytes 0x0C to 0x1F of each `copyinfo` row
(`hammer2_disk.h:523-526`): `lease_term`, `lease_data_term`,
`lease_flags` with `HAMMER2_LEASEF_HELD`, and `lease_cut`. A verified
pass on a replica whose slot is not a connection writes (term, not held,
its cut) into every row of its own device naming the cluster
(`hammer2_synchro.c:2870`, `hammer2_lease_record_level()`), and the next
volume header carries it; an unverified pass writes nothing, and
`update_tid` stays unwritten, as row 2 has it. `REMOTE_ADD` takes the
cluster's record over userland's bytes and refuses `EBUSY` over another
cluster's last row while that row holds a term; `REMOTE_DEL` refuses the
last row the same way (`hammer2_ioctl.c:196`,
`hammer2_ioctl_remote_holds_term()`). The add over another cluster's row
is a fourth rule, found building the three: without it that add is a
delete with no refusal.

Read on two volumes by `cluster-wire.sh` under `H2_WIRE_PASS=1`: as many
level lines as verified passes, and B's row on the media carrying the
last cut while A's carries none; a module without the record fails that
check alone. DragonFly 6.4 checks and mounts a volume carrying the cut,
and refuses one with a byte of it changed. No term was granted at
3.2.2, so `lease_term` read 0 everywhere and neither `EBUSY` could
fire.

3.2.3, row 3: the term written on grant, in section 2's write order.
`hammer2_lease_grant()` (`hammer2_remote.c:3944`) refuses a device opened
read-only with `EROFS` and one already in error with `EIO`, as `REMOTE_ADD`
does, since neither can commit a term. Under the volume data lock it answers
`ENOENT` when no row of the PFS's device names its cluster, `EALREADY` for a
term not above the record's and, since 1.0.138, `ERANGE` for one more than
65,536 above it (section 3, rule 2). It writes the term into every row naming
the cluster, then commits it by the PFS sync, whose second stage writes a
volume header and flushes the device cache after it. Since that sync returns
no error of its own, the answer reads the device's mapping error sequence,
sampled before the sync, beside the device test; either withholds it with
`EIO` (the PFS's sequence until row 8's increment 2, step 3 of the write
order above).

A header write that fails in any sync on the device, another PFS's included,
is in the block device's own error sequence
(`mark_buffer_write_io_error()`), which the grant's sync reads before its
header step and marks the device by (`hammer2_devvp_sync()`). A failed cache
flush reaches no sequence, and since 1.0.137 marks the device instead
(`hammer2_dev_flush_failed()`), so one in another PFS's sync, or in this
PFS's own sync between the term's write and the sample, withholds the answer
through the device test, as it fails an `fsync` on a sibling PFS; one before
the header also leaves the header unwritten. A withheld term stays in
memory, so the next header written carries it and this member then refuses
it; that refusal is safe, since a term only rises.

Until row 4's lease commands exist the grant is reached from the debug
build's `lease_grant` parameter, `"<label> <term>"`, which takes
`hammer2_mntlk` as the synchronization pass does around its own PFS sync;
`lease_persist_hold_ms` holds between the commit and the answer, the
placement section 13's `fail_lease_at=persist` names. The record lives in
the rows, and the rows on the PFS's first local device
(`hammer2_pfs_first_bdev()`, as every `copyinfo` ioctl reads them), so a
member whose PFS spans two local devices keeps its record on the first and
loses it with that device; a lease with such a member needs the record on
each.

Read by `script/ioctl-remote.sh`:

- both `EBUSY` refusals keep the row and its term, a grant to the volume
  mounted read-only answers `EROFS`, a second row of the cluster takes the
  term from the record, and the header on the media carries it;
- a grant whose header write failed under `dm-flakey` answers `EIO` with the
  device unmarked, so the error sequence alone withheld it;
- a grant on the device once a write marked it answers `EIO` with the row's
  term in memory unmoved;
- with the guest destroyed inside the hold (`H2_LEASE_CUT=1`) the media
  carries the term with no answer given, which are section 2's two proofs.

Each has a module that fails it: the last-row test answering no, the
read-only refusal removed, the error sequence unread, the refusal on a
marked device removed, and the hold placed before the commit.

3.2.4's lease commands, part of section 16's row 4: LEASEREC reads a
member's record and LEASETERM asks it for a term, both in the HM2 space
after the snapshot commands (`DMSG_HM2_LEASEREC_IDX`,
`DMSG_HM2_LEASETERM_IDX`).

A request is the 128-byte `dmsg_hm2_xop` with the cluster in `pfs_clid`, the
term in `key_beg`, and the asker's record, a whole `hammer2_volconf_t` with
the cluster id set, as its aux. The reply is one feed frame whose `bref`
bytes are the receiver's record after the command, then the closing frame,
whose new `lease` field carries the answer.

The answer is a wire code and not an errno, since errno values differ by
architecture: `DMSG_HM2_LEASE_OK` 0, `STALE` 1, `RANGE` 2, `NOROW` 3,
`RDONLY` 4 and `EIO` 5, for the grant's 0, `EALREADY`, `ERANGE`, `ENOENT`,
`EROFS` and `EIO`. `BUSY` 6 answers any lease command on a member a mount of
whose device is frozen, with the record fed and nothing granted, promised or
credited; the election reads it as no answer, as it reads a member it cannot
reach.

A refused request is closed with `DMSG_ERR_NOSUPP` and a line naming the
reason, as every unserved command is.

`hammer2_remote_lease()` serves both under `hammer2_mntlk`, with the PFS
found and admitted by `hammer2_remote_pfs()`. Its tests, in order:

- the link bound the cluster by its key (`hammer2_link_binds_key()`, true
  only for a PSK record binding the id), which is A1, with the debug build's
  `lease_plaintext` parameter admitting a plaintext link as the knob section
  12 names;
- an enabled MASTER row for the cluster (`hammer2_remote_admitted()`);
- a MASTER span of the cluster on the link;
- a record of exactly 128 bytes naming the same cluster.

The row test answers for the cluster and not for the link, so without the
span test a peer holding the cluster's key over a SLAVE span would be
served; section 12's table names the row alone, and the span test is the
addition. A SLAVE span is answered one question since, whether this member
holds the term, ahead of anything that writes. LEASETERM grants through
`hammer2_lease_grant()`, a term above `0xFFFFFFFF` answered `RANGE` before
it rather than truncated to 32 bits. Rule 3 (`hammer2_lease_promise()`) is
applied after the grant is decided, never before: a candidate grants itself
before it asks, so the record it sends carries the term it asks for, and a
raise ahead of the grant would answer every election `STALE`. The raise
skips a device opened read-only or in error and persists nothing of its own.
A LEASETERM answered anything but `OK` prints the term, the asker's label
and the receiver's record.

The asking side is `hammer2_lease_ask()`, which sends on a connection
device's link and returns the receiver's record and answer; a refusal,
the link's end and the bound (`remote_timeout_ms`) each read as no
answer. Rule 3 on a reply is the election's, below. With two volumes on
one host a cluster's elements are one PFS, since `hammer2_pfsalloc()`
keys the list by cluster id, so the asker's record and the receiver's
are the same rows and a raise on the reply has no reading on one guest,
which is why the election is read on two. One command alone is asked by
the debug build's `lease_ask` parameter, `"<label> rec"` or
`"<label> term <n>"`, which takes a reference on the link's device under
`hammer2_mntlk` and asks with the lock released, since on one host the
server at the far end takes it.

3.2.4's election, the rest of row 4. This and the read-write mount below it
are the form 1.0.140 and 1.0.141 built, for two masters. For the count of
votes, the gather and what a refusal leaves, the tree is section 17's "The
lease over N members, as built"; for what a holder that lets go leaves,
section 13's planned handover.

`hammer2_lease_elect()` runs one election for the mounted PFS of a cluster
with two masters, one link and one vote per link. Section 12 counts one vote
per `pfs_fsid`; with two masters on two hosts the link and the element are
one, and the count by `pfs_fsid` comes with stage 4's third master, where a
member can reach a candidate by two routes. Under `hammer2_mntlk` it finds
the PFS by cluster id, refuses `EBUSY` while another election of that PFS
runs, counts the members (this one and the cluster's enabled MASTER rows on
its first local device), and takes a reference on that device's link when
the link is open and carries a MASTER span of the cluster. With the lock
released it gathers the peer's record by LEASEREC.

With the lock again, and the PFS found again by the election's own ticket
(`ENOENT`, with the flag cleared and the lock released, if it was unmounted
meanwhile), it applies rule 3 to the reply, and refuses with fewer than a
majority's records (rule 1, `ENOTCONN`). It stops with `EROFS` when the
peer leads by the compare, whose last key is the lower `pfs_fsid` as the
peer's span announced it. Otherwise it takes one past the higher of the two
terms, refused `ERANGE` above `0xFFFFFFFF` (rule 2 at the asker), and grants
that to itself through `hammer2_lease_grant()`. It asks the peer by LEASETERM
with the lock released, applies rule 3 to that reply, and with a majority's
grants writes `(data_term T, held)` into the rows and commits them by the
grant's own route (`hammer2_lease_commit()`, which the grant shares).

A term granted by this member alone stays, and the next election raises past
it, and so does a held write whose commit failed: it stays in memory and the
next header written carries it, since a record never moves down. One line
reports each election: the outcome and its errno, the term asked, the
members, records and votes, the peer and the record after.

A grant refused by the member that answered is `EROFS`, one no member
answered `ENOTCONN` (section 9).

The triggers are a read-write mount (below) and the debug build's
`lease_elect` parameter, the PFS's label. `held` is cleared only by a
verified pass in a later term (section 7), so a holder stays held across its
own later elections; since 1.0.173 a release marks the record beside it, and
every compare then reads it as not held.

The read-write mount (1.0.141, row 5's first increment; the replica's mount
with R1 and the local join are its second and third). A PFS is a lease
member when its element on its first local device is a MASTER and its
cluster has an enabled MASTER row there, the election's own count. A SLAVE
is none, beside one remote master, stage 2's shape, or beside a lease of
several (section 13), and keeps the remote-element refusal, as the failure
table has it; a SLAVE is never asked either, since an election asks only a
MASTER span.

Membership is read from the rows, so a row must name its peer's real type:
one typed MASTER for a SLAVE peer makes the PFS on its volume a member.

Its read-write mount holds `pmp->rdonly` set, and once the root dentry
exists and `hammer2_mntlk` is released, before the superblock is visible,
runs the election with a mount flag; refused, it unmounts having written
nothing through the superblock. Its remount to read-write makes the device
read-write if it is not and runs the same election. From the member's own
grant on, the term asked is kept in `pmp->lease_holder`, which
`hammer2_cluster_check()` reads as a count of one master, for the quorum and
for its test of a master counted and absent. Each commit is a PFS sync whose
flush is a collect, and a slot detached at an earlier unmount, with
`pfs_nmasters` kept, would otherwise turn the member's own device's commit
into `ENOTCONN` (the first trial's `restart` cell, its term on the media and
the grant refused `EIO`). Elected, in the election's hold of the lock and
before the held commit, every remote slot is detached, so the holder's
frontend answers from its own element; after the commit `pmp->rdonly` is
cleared.

Any refusal clears `lease_holder`, and a refused remount keeps its slots and
so its link to the holder. An unmount or a remount to read-only clears
`lease_holder` after its last sync. An attempt refused after its own grant
leaves the term one higher, one refused at the gather leaves it alone, and
`mount(8)` makes two attempts.

The mount answers `EROFS` when another member leads or the member that
answered refused, `ENOTCONN` when no majority answered, and `EBUSY` while
another election of the PFS runs (the debug parameter's). Its wait is the
election's two asks, each bounded by `hammer2_remote_timeout_ms` (10 s by
default); since 1.0.157 it also waits out a member's promise and asks once
more (section 8).

Departures and windows. Section 4's route 1 also asked the registration
to refuse while the record says held, mounted or not. Under M3 a slot
registered into an unmounted former holder's PFS is detached by its next
read-write mount's election before that mount writes, and a registration
starts no thread, so the test is not built. A read in flight when the
grant detaches a slot may answer `ENOTCONN` for it (the slot found empty
is fed that error); only reads can be in flight, the PFS being read-only
until the transition. A holder remounted read-only keeps no slot and its
quorum returns to the cluster's, so its reads answer `ENOTCONN`; as a
replica since 1.0.142, it reaches a holder's element only once that
element is registered again. A lease request is
served only for a mounted PFS, so an unmounted former holder answers no
gather, and with two masters no other member is elected while it stays
unmounted (rule 1): safe, and live only once it mounts again. Of three,
the other two are a majority.

Read by `cluster-wire.sh H2_WIRE_TLS=1 H2_LEASE=<cell>` on two guests, B's
CL a MASTER of A's cluster id, both mounted read-only before the dial, since
a PFS mounted read-write is not registered as a remote element (the stage-2
gate), with no snapshot pass; each device stays read-write by its ROOT
mount, so a grant commits.

`elect`: the member with the higher `pfs_fsid` answers that the other leads,
which then takes term 1 with its grant, is answered again that the other
leads, now held, and takes term 2; the media carry both records. `down`:
with the link hung up, three elections are refused by rule 1 and the record
is unchanged on the media. `gap`: one member raised to K + 1 by two grants,
the other elected at K + 2 in one round.

`gone`: an election held after its gather by the debug build's
`lease_elect_hold_ms`, its PFS unmounted in the hold; the election ends with
`ENOENT`, the PFS mounts again, and the next election elects. Each has a
module that fails it: the tie-break reversed, the majority test removed,
rule 3 on the election's replies removed, and for `gone` the election before
its fix, which returned holding `hammer2_mntlk`.

`mount`: L's remount to read-write elected at term 1, H's element detached,
a file written and fsynced as holder, H's remount refused `EROFS`. `nolink`:
with the link hung up B's remount refused `ENOTCONN`. `restart`: L elected,
unmounted, H refused `ENOTCONN` since an unmounted PFS answers no request,
and L's fresh read-write mount elected at term
2. Their controls: the mount's election removed (B mounts read-write
with the link down), the detach removed, the holder's quorum of one
removed (the grant's commit answers `EIO`), and the errnos left at
`EAGAIN`. The default shape's two read-write refusal checks read
the member test: before it tested the element's type, B's SLAVE `CL`
ran the election for both and failed them, and A's teardown mount, under
a row typing B a MASTER, ran one too; A's row is typed SLAVE outside
`H2_LEASE` since.

### What a member keeps in memory

A replica's names, attributes and pages come from the holder's element,
its passes write its own element beneath them, and a holder's come from
before it lost the term. Until 1.0.182 nothing dropped them when another
member wrote, and the handover by remounts keeps the superblock. The
harness's `H2_LEASE_HEALTHY=shared` cell read the consequence on the
1.0.181 driver: a member took the term back and appended at the length a
file had before the other holder grew it, over acknowledged bytes.

Each PFS in a cluster has a generation (`cache_gen`). Four things move
it: a verified pass whose source is behind a link, before its
acknowledgment is sent; a live pass that changed something while the PFS
has a remote slot; and a promotion. A dentry and an inode carry the
generation they were read at, and one at an older generation is asked for
again before it is used (`hammer2_inode_revalidate()`): the attributes
are replaced, and the pages go unless the inode's `modify_tid` is the one
they were read under. Moving it before the acknowledgment is what gives
the order a reader needs: a write whose `fsync` has returned is seen by
the next call on each member that acknowledged it.

A promotion does not wait to be asked. Between the election and the
return of the mount or remount, `hammer2_lease_refresh()` drops every name
and every inode not in use and reads each one in use from the member's
own element, which the rollback has just made the term's starting point.
That is the only place a file read through the link and never copied can
be found out: the rollback had nothing to undo for it, so no pass moves
the generation (`cluster-three.sh H2_THREE=stale`).

Reading an inode again has to read the element before it knows whether
there is an inode to lock, so its XOP is in flight when it takes the
inode's lock, where a caller of the filesystem holds the lock and then
starts its XOP. That is safe because an XOP that only reads makes nothing
wait: `hammer2_xop_start_except()` has no queue of XOPs on an inode. The
ports have one, and while this port did the first form of the reread
stopped a promotion for good, once behind an `ls` of the root and once behind the
snapshot a replica's poll asked for, whose sync flushes the root under its
lock. `H2_LEASE_HEALTHY=shared` holds the reread of the root there for
longer than one poll, while two readers list it.

An inode number can name another file afterwards. The allocator of the
new holder starts past what its element holds, and the files of a dead
term are not in it, so their numbers are drawn again. An inode in memory
whose type or birth time differs from the element's is another file: it
is taken off the number's hash and answers `ESTALE` from then on
(`hammer2_inode_forget()`). A file handle carries the birth time for the
same reason (`hammer2_encode_fh()`).

A PFS in no cluster pays one compare per call and has no dentry
operations, so overlayfs does not take it for a remote filesystem.

What this is not: a lease on cached state. Between passes a replica's
read is answered by its own element (R1 as built, below), and so shows the
tree its last verified pass brought. While a pass runs, a read that is not
answered from memory runs on the holder's element as it is at that
moment, which can include a write no pass has verified and a later
rollback discards. What is in memory stays until a pass moves the
generation. So a file changed on the holder may read old here, nothing
recalls it, and a listing that lasts through a pass is no view of one
instant. A read that must see the last write is a read on the holder.

The replica's mount (1.0.142, row 5's second increment).

**A replica.** A member mounted read-only is a replica: `pmp->lease_replica`
is set under `hammer2_mntlk` once the root dentry exists.

Its device opens read-write whatever the mount's flag: when the member's
device is read-only the mount runs the remount's upgrade
(`hammer2_remount_impl()`), and a device that refuses it leaves the mount
read-only with one line. `pmp->rdonly` and `SB_RDONLY` stay set, so the VFS
refuses every write.

A row is added by an ioctl on a mounted PFS, so a read-only mount can
precede the row that makes it a member: `REMOTE_ADD` and `REMOTE_DEL`
recompute the flag for every PFS mounted read-only
(`hammer2_lease_replica_update()`), under `hammer2_mntlk` once the volume
data lock is released, the order the mount takes the two in. No upgrade is
needed there, since both ioctls refuse a read-only device and an open device
does not return to read-only. A remount to read-only sets the flag from the
rows; the election's success, beside `pmp->rdonly` cleared, and the unmount
clear it.

R1 as built: `hammer2_xop_start_except()` leaves each local slot of a
replica's PFS out of every frontend XOP and marks it
`HAMMER2_CITEM_LEASESKIP`, whether or not the inode holds a chain there,
since an inode first resolved through the holder holds none at the replica's
slot. The PFS sync's chain sync and its two flushes are the other way round:
their commits, the pass's and the term's, are the replica's own writes, so
they run the local slots alone and mark the holder's.

Until row 7 they ran every element, and the chain sync of a modified root
failed on the holder's proxy at every snapshot a replica's pass took, which
the PFS's error sequence recorded and nothing read until the replica's
commit did. The thread's XOPs name their own slot and are never marked.

A replica's read goes to its own element since 1.0.194. Until then each
block, name and inode not in memory was asked of the holder, one answer
after another, though the element beside it held the same: 20,000 small
files read one by one took 3.7 s where the holder's own disk gives them
in 0.28. The rule R1 was made for the check, which cannot count a lagging
element beside the holder's, and a pass whose verdict is that the two are
equal leaves one that does not lag. So the verdict sets `pmp->own_ok`, and
a read then runs the local slot alone and marks the holder's
(`hammer2_own_enter()`). Four rules keep it right:

- The next pass clears `own_ok` before it changes anything, and waits for
  the reads under way (`hammer2_own_end()`), since they look at blocks and
  names without a lock. A promotion's rollback is a pass and does the same.
- No read may stay in one for as long as a program likes, or the program
  would hold up the holder's `fsync`. A listing whose names have to be
  copied out one by one goes to the holder; the common one takes them
  from the index block first (`hammer2_readdir_brefs()`).
- An inode whose chain at the local slot is missing or deleted, and a read
  its own element answers with an error, go to the holder as before: a
  bad sector on a replica costs a round trip and not the file.
- With the link down the read fails as section 9 has it. `own_ok` also
  falls when the source's slot is detached, since the next source may
  hold less.

`hammer2_cluster_check()` passes over a marked element in both its passes
and takes a base of one when the XOP was started for a member of a lease
(`HAMMER2_CLUSTER_LEASEONE`; until 1.0.182, when any element was marked). So
the holder's chain alone is a quorum, and a replica whose holder's slot is
detached or was never registered reads `ENOTCONN`, never its own element's
copy. A lookup on such a replica answers the same, so a create there fails
`ENOTCONN` before the VFS can refuse it `EROFS`.

Departures. Route 3, the holder's own slot taking no pass, is not
built. A MASTER slot's thread starts only when `hammer2_pfsalloc()` is
called with a chain while `pfs_nmasters` is above one; the device
mount's call comes before registration, and a mount of a PFS still
listed passes no chain, so on two hosts a holder's own slot has no
thread at all. It is built with the local join, row 5's third
increment, below, beside the refusals that keep it unreached. The `DEFER` above the
order in `hammer2_xop_start_except()` is narrowed rather than retired:
no read of a lease PFS spans two elements, since a replica registers one
source however many masters there are. Its premise as first
written, a peer's write run on a local element through the server path,
was never true: the server runs the read descriptors alone.

Read by `cluster-wire.sh H2_WIRE_TLS=1 H2_LEASE=replica|rodev`. Both
`CL`s are mounted read-only before the dial and become replicas when
the dial adds their rows, which every lease cell now has; `restart`,
`mount`, `elect` and `gone` read as before. `replica`: L elected by its
remount writes two files; H reads the first through L's element alone
with L's digest and then, the link hung up, reads the second
`ENOTCONN`. `rodev`: B's row added and its `ROOT` unmounted first, so
B's `CL` mounted read-only is its device's first mount and a member's;
a grant of term 1 commits through the replica's own element, a change
to the mount's root is refused `EROFS`, and the media carry the term.
Their controls: the skip removed, the check's pass over marked elements
removed, the recompute at a row's add removed, the election's clear of the
flag removed, the upgrade removed, and the exemption removed.

The local join (1.0.143, row 5's third increment). A lease member admits no
second local element (route 2): once `hammer2_pfsalloc()`'s walk has found
the PFS by cluster id, a chain that would join a member is left unattached
with one line, and its element waits for its device to be opened again. The
member test takes the first local device's volume lock with the joining
chain held, the order `hammer2_flush_core()` takes, and no volume-lock span
takes a chain lock. A snapshot's root carries a fresh cluster id, so the
walk finds no PFS for it.

`pfs-create` refuses `EBUSY`, before its transaction, a cluster id whose
listed PFS is a member, mounted or not, as in `hammer2_pfsalloc()`. A member
can still hold two local masters, joined before the rows that made it one;
an election refuses it `EBUSY` through its own exit and line, so its remount
to read-write fails and it stays a replica.

Route 3 is the test at the pass's head beside the read-only refusal: a
holder's own slot skips its pass, with one rate-limited line. With the join
and that election refused, a holder's own slot had a thread only where a PFS
root's `pfs_nmasters` on media is above one, a field nothing in this tree or
in DragonFly's userland writes and a foreign image can carry, until row 6's
first increment, below, gave every member's own slot one.

Departures. Section 4 refuses the join while the PFS holds the term; it
is refused while the PFS is a member, held or not, since a replica's
record and rows are its first device's as a holder's are. Section 4 has
the holder's thread stay for a demotion and its pass return at once,
which is what the skip does; the election's refusal of two local
masters is not in section 4, and closes the shape a join before the rows
leaves.

Read by `cluster-wire.sh H2_WIRE_TLS=1 H2_LEASE=join|joinpre`, with a third
disk carrying a MASTER of `CL`, made on B before B's own `CL` and copied for
A, opened on L. `join`: L elected by its remount, then the disk's `ROOT`
mounted. The join was refused with its line, and `pfs-create` of the cluster id
refused `EBUSY`. A second election elected on one local master (at term 2
through the debug parameter until section 8's `W`, at term 3 by a read-only
and a read-write remount and one wait since), the holder writing, and its
own slot's one thread skipping its passes. `joinpre`: the disk opened on L
before the dial, so its master joins before the rows; L registers its peer
at clindex 2 among three masters and its remount is refused `EBUSY`. Their
controls: the join's refusal removed (the second election refused, the
holder's slots taking threads that skip their passes), the create's refusal
removed, and the election's count removed, alone (`joinpre` elected, its own
slots skipping their passes) and with route 3's skip removed as well.

The member's own thread (row 6's first increment, T2). A member's root and
its one local MASTER count one master, so the thread loop of
`hammer2_pfsalloc()` leaves its slot without a thread, and registration,
which raises `pfs_nmasters`, runs on a connection's work item and starts
none.

`hammer2_lease_thr_start()` starts the thread on the slot the member test
reads, once that slot's device is read-write, under `hammer2_mntlk`: at the
mount, after its upgrade of a replica's device and its two refusals, and at
a row's add or delete, beside the replica recompute. A member made by a
mount after its rows or by a row after its mount has the thread either way,
and the unmount's freeze and the device's teardown stop it as any other.
Section 5 puts the start at mount; the thread loop cannot hold it, since a
read-only mount opens the device read-only there and upgrades it afterwards.

The holder's thread skips each pass, so route 3 is reached on every holder.
A replica's thread copies nothing yet: with two masters and one remote slot
its collect makes no quorum, until row 6's second increment finds its source
by the term.

Read by every `cluster-wire.sh H2_WIRE_TLS=1 H2_LEASE` cell: each `CL`'s
own slot runs one `h2nod-CL` thread, two on L in `joinpre`, and a `CL`
read-write, the holder, logs a skip. Its controls: the mount's start
removed (`rodev`, whose B row is the mount step's), the row's start removed
(`replica`), and route 3's skip removed (`mount`).

The replica's source (row 6's second increment). The snapshot pass elected
its source by a collect over every slot but its own, which on a replica
leaves the holder's element alone against two masters, no quorum, and the
no-source return: the replica copied nothing.

Section 5 names the source by the term, and the design reading for row 6
found it by a scan of the slots. Built instead on R1: on a replica the
election's collect is started with no index named, so R1 leaves every local
slot out, the thread's own with them, and the check counts the holder's root
as the quorum (`hammer2_synchro.c:1895-1928`). A detach leaves no chain
there and the no-source return; a redial is found at its new index by the
same marking the frontend's reads use. The live pass (`sync_snapshot=0`) is
unchanged and copies nothing on a replica.

Read by `cluster-wire.sh H2_LEASE=copy`: the replica's verified pass writes
the holder's two files to its own device, with the link hung up its passes
find no source and leave the holder's third write off it, and its rows carry
its verified cut. Control: the election left naming its own slot.

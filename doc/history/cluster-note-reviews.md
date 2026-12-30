The reviews of the cluster protocol note
========================================

`doc/CLUSTER_PROTOCOL_DESIGN.md` was reviewed thirteen times on 2026-10-20
and after, before the code it describes was written. This page says what
each round found and what it changed, for a reader who asks why the note
does not take a simpler way: most of the simpler ways were tried on paper
here, and the line of the core that refuses each one is named. The reviews
were automated; every finding was checked at its line before it changed the
note. Line numbers are those of that day.

## Before the first audit

Written 2026-10-20 from the plan approved the same day after a review that
returned ten findings against the plan, every one verified on the lines it
cited and folded in before this note was written.

- The findings that shaped the design: a chain with data and no `dio` panics
  in `hammer2_chain_drop_data()` at its first last-unlock, which is why
  replies are ordinary chains of a media-less device served by the DIO
  layer;
- a slot registered without a chain never runs and holds the PFS at
  `EINPROGRESS`, which is why registration waits for the root;
- a write beside a read-only remote master lands on the slave with
  `EOPNOTSUPP`, which is why stage 2 mounts read-only;
- membership from `copyinfo[]` changes who votes and the meaning of an
  on-disk field, which is why it is decision B and not a settled point;
- `libdmsg` refuses an unknown host, which is why admission is closed by
  default.

## The first audit

- The first audit of this note (2026-10-20) returned NO SIGN-OFF with nine
  findings and four wording notes;
- every one was verified on the lines it cited and changed the text: no sync
  thread for a remote slot and only MASTER spans register (a thread on
  proxies would reach the volume lookup's host-wide panic);
- reads under quorum loss fail closed already, with `ENOENT`, so decision C
  gained the reachability code and two matrix rows lost their "reads
  continue" result;
- a MASTER's pass in a two-master cluster copies nothing today and the
  stale-rejoin instrument built a forked master, not a behind one, so
  decision B gained the catch-up quorum and the forked-versus-behind
  distinction and the matrix row moved its behind case to three masters;
- `msgid` is a state address and `link_verifier` unused, so the replay row
  names a new mechanism;
- the carried version test closes every non-`PROTO_1` span, so admitting
  `PROTO_2` is a marked core edit;
- the unmount's slot loop is the body of `hammer2_pfsfree_scan()` and is not
  callable alone, so teardown is a port function;
- the timeout feeds `ETIMEDOUT`, not the aborted path's POSIX value in a
  bitmask field;
- the DIO dispatch is three sites and `buf` is freed at the last drop, so
  refetch by handle is the normal path;
- registration values come from the root inode, not the span.

## The second audit

- The second audit found all nine fixes holding and returned NO SIGN-OFF on
  five new findings, each verified and applied: the detach left a dangling
  focus that `RECLUSTER` dereferences, so the detach clears it and the ioctl
  binds to the first local device;
- the catch-up quorum of one let each master's pass overwrite the other, so
  a master target copies forward only and compares before it writes, with
  the two-direction signature as the fork detector;
- registration on the service kthread deadlocked two masters spanning each
  other, so it runs on a work item;
- a server taking the inode dependency formed a cycle across hosts, so it
  takes none and the prepare rule serializes;
- a remote slot on an unmounted PFS held it on the list after its last
  device left, so registration requires a mounted PFS and the detach frees
  an emptied one.

Also from that round: the handle records the parent inode and the tid, the
waiter fills `buf`, the mount-time `mount_count` site, `devvp_list`, and the
XOP-level dispatch at `hammer2_admin.c:708`.

## The third audit

- The third audit found one of the five round-two mechanisms holding and
  returned NO SIGN-OFF on six new findings, three blocking, each verified
  and applied, and the largest changed the note's shape: `modify_tid` is a
  per-PFS counter, so the prepare carries the coordinator's tid and
  participants raise their counter past it, a Lamport clock;
- the catch-up pass could not run from a remote source under the default
  (the snapshot is taken on the source element's device) and belonged to
  P9's reintegration exit, so P8 creates no synchronization thread for a
  MASTER element and, in that round's text, fenced a master that is not
  level by its root tid, which the fourth round refuted;
- the detach and registration had no named lock and the obvious one
  deadlocks the unmount through `kdmsg_iocom_uninit()`'s wait for the
  reader, so both run on the connection's work item under `hammer2_mntlk`
  with the `pmp` found again under the lock, and the detach never frees a
  `pmp`;
- the refetch under `dio->lock` serialized the device and could cycle with
  the window, so the fetch precedes any DIO lock;
- the server had no way to an inode without the dependency, so it resolves
  the chain under the local root into a server-side handle;
- a span has no status update, so the only retry is reconnect;
- a master with its PFS unmounted is offline.

## The fourth audit

- The fourth audit found five of the six round-three mechanisms holding and
  returned NO SIGN-OFF on six new findings, two blocking, each verified on
  the lines it cites and applied: the root tid cannot say whether a master
  is level (the flush raises by maximum on each host's own schedule, and a
  snapshot moves the root at a local tid), so the fence by root tid and the
  FENCED `pfs_types` value are gone and the prepare carries the tid of the
  chain it modifies, refused where a participant's differs, the carried
  check's own unit;
- the Lamport raise is to the carried tid plus one by compare-and-exchange,
  since the counter holds the next tid to issue;
- a work item flushed under `hammer2_mntlk` deadlocks the unmount, so the
  item try-locks and requeues and the teardown cancels it;
- `hammer2 -v show` cannot read a state the kernel holds, so the instrument
  is the log line;
- the harness's thread check inverts and takes a `pfs_nmasters` print as its
  witness;
- and the refetch fills the dio `hammer2_io_putblk()` leaves in the hash
  rather than entering a second.

Its two notes without a finding, that `nresolve`'s hardlink arm indexes the
server's own slot and that a bulkfree scan holding the lock delays a detach
for its run (for its sync only, as the scan's code has it and the detach
paragraph now says), are recorded where they apply.

## The fifth audit

- The fifth audit found four of round four's six fixes holding and returned
  NO SIGN-OFF on six findings, one blocking: the chain-level test compared
  parents and inode chains whose `modify_tid` each host's flush raises on
  its own schedule, so a healthy cluster would refuse creates and fail reads
  between two flushes, and one tid cannot name what `nrename` or
  `inode_unlinkall` touch;
- the late-commit repair leaned on the SLAVE thread's rescan set, which a
  commit on another host cannot reach.

- Both led back to the format's own distinction: `update_tid` is the
  cluster-level field, written by no tree and not propagated by the flush,
  so the port writes it at the core's one modify site and the check compares
  it;
- level is a per-PFS `quorum_tid` raised only by commits and compared at a
  registration transaction;
- commits apply in tid order with stale prepares refused;
- a commit needs every connected unfenced master's acknowledgment or fences
  the one that withheld it;
- an in-doubt transaction holds and resolves against the coordinator's
  chain;
- and a prepared chain counts as in flight to a reader.

- Also from that round: the collect's skip on `EDEADLK` is carried and would
  hide a disputed key, so the collect returns it on a PFS with a remote
  element;
- `cancel_work_sync()` re-enables the work, so the teardown uses
  `disable_work_sync()`;
- the eviction path means any hash miss enters a dio;
- and the security table's row on a stale node named a catch-up P8 does not
  have.

## The sixth audit

- The sixth audit found two of round five's six mechanisms holding and
  returned NO SIGN-OFF on ten findings, three blocking, which together
  refuted the comparison unit and the level test a third time and the
  apply-at-prepare commit for the first: `update_tid` stamped at every
  `chain_modify()` still moved with the flush, because the carried delete
  and rename helpers modify a parent at the transaction's tid only when the
  child is already `BLKMAPPED` on that host;
- a fence held in one coordinator's memory let a three-master interleave
  with one restart leave two masters equal on `quorum_tid` with different
  applied sets;
- and a prepare applied to a chain has no undo in the carried core for a
  modify or a delete, so an abort could not hold the media unchanged and an
  aborted tid would have flushed into the root.

The design after that round is decision A's candidate 3 with the record in
memory: prepare is an intent, commit applies it in tid order, a fence is a
membership transaction every unfenced master applies, the stamp excludes the
two blockmap sites by a modify flag, commit is visible only once every
master has applied it, an in-doubt intent resolves by the level the
registration reads, the connection device carries its own reference count,
and the refetch compares `update_tid` and takes the peer's `bref` whole.

- Also from that round: the `EIO` mapping is the collect's, since the errno
  map has no `pmp`;
- five negative controls for the new mechanisms;
- the marked lines the design implies, listed per file;
- and the format's stated meaning for `update_tid` recorded as changed under
  the first rule.

## The seventh audit

- The seventh audit found one half of one of the six round-six mechanisms
  holding and returned NO SIGN-OFF on eleven findings, four blocking: the
  intent model collides on per-host inode numbers, leaves the other host's
  in-memory inode stale for its next sync to overwrite, cannot be made
  visible on every host at once because the collect re-feeds nothing, and
  applies the same request differently where a storage function reads
  host-local state;
- the agreed fence degenerates to one coordinator's memory in a two-master
  cluster and admits an out-of-order prepare before it commits;
- the `update_tid` stamp is moved by the slave's replace and differs on PFS
  roots from birth;
- the slave's pass would snapshot on the connection device;
- and a leftover candidate text presented two recommendations.

- The finding count had not fallen in four rounds (6, 6, 10, 11), which the
  working rules read as divergence, so this round's changes are not an
  eighth mechanism: the quorum section now lists the eleven constraints the
  carried core imposes, each with its line, records the four candidates with
  the evidence against each, accepts none, recommends that the protocol be
  designed in its own note over stage 2's running remote element with P9's
  record weighed as a prerequisite, and puts that resequencing to the
  maintainer;
- membership and `ENOTCONN` stay recommended, the matrix states each cell's
  invariant and instrument, the slave's pass takes its source from the
  master by a command, and the device count leaves dios out.

## The eighth audit

The eighth audit verified the eleven constraints on their lines, eight
holding as written, two overstated (the rename helper's condition is "was
blockmapped before the rename's delete", line 3401 of `hammer2_chain.c`
asserting the flag clear; the mount-time repair keeps `modify_tid`) and one
cited at the wrong line (`C10` at line 508 of `hammer2_iocom.c`, then the
volume configuration; the span arms were lines 367 and 405), each corrected,
and returned NO SIGN-OFF on seven findings, one blocking: three matrix rows
promised unchanged media under partition and quorum loss that an errno
computed after the storage functions have run cannot deliver.

The fix is the audit's own: a gate before dispatch that refuses a modifying
XOP when the reachable masters are below quorum, settled under decision C,
and the stage-2 read-only gate moved to the same site so the slave's pass
can still write its element under a writable device.

- The round also put a fifth candidate in front of decision A, one writer
  per PFS under a durable lease replicated by P7's pass, which answers C1 to
  C11 at the price of Dillon's concurrent commit;
- it is recorded with its obligations and costs and recommended as where the
  protocol note starts, beside the resequencing of P9.

The finding count fell from eleven to seven.

## The ninth audit

The ninth audit returned NO SIGN-OFF on ten findings, two blocking, both in
the gate the eighth round added: a strategy write ends its folios only
inside its storage function, so a refusal at dispatch would leave every
buffered write under writeback until unmount, and buffered writes and
attribute changes dispatch no XOP, so they would have returned 0 and lost
the update at the next sync.

The gate is gone; stage 2 mounts a PFS with a remote element read-only at
the VFS and decision C's write half is the read-only state Linux already
has, with queued writeback completed through the strategy path's existing
error arm.

- Also from that round: a keepalive so a silent loss is detected within the
  bound;
- the modifying set defined as the descriptors and not the call's flag,
  which the slave's own scans carry;
- candidate 5 amended so that replicas serve no reads of their own in P8's
  term and forwarding is named as a VOP-level command the wire lacks, with
  the pass's mtid-0 arms as its first obligation;
- the `update_tid` sentence in decision B reduced to a candidate field;
- and three wording corrections.

## The tenth audit

The tenth audit verified the stage-2 read-only mount on the kernel of record
and the port's own arms, and returned NO SIGN-OFF on nine findings, two
blocking, both in the run-time read-only state the ninth round's changes
gave decision C: a writer holding a descriptor is not stopped by
`SB_RDONLY`, the port's arms test a mount-time flag that makes `fsync`
return 0 without the mapping's error, ext4 keeps its own flag for the same
reason, and what was dirty at the loss is flushed to the local media by the
unmount's unconditional syncs.

The write half under quorum loss is therefore recorded as four more
constraints, C12 to C15, and designed nowhere in this note; decision C
settles the uncached read's errno alone, since a cached read never reaches
the check.

- Also from that round: the carried kernel answers no one-way `LNK_PING`, so
  the keepalive is a transaction whose refusal is the answer, sent as
  delayed work;
- the `CL`-alone control could not fire because the port's bios do not
  consult the file's mode, so the pass refuses to run on a read-only device
  instead;
- the matrix instruments are noted as the holder's alone under candidate 5;
- and the leftover word "gate" is gone.

## The eleventh audit

- The eleventh audit verified C12 to C15 on their lines, the stage-2
  read-only mount, the keepalive's transaction shape and decision C's
  placement, and returned **SIGN-OFF** with seven non-blocking findings, two
  medium and five low, which it asked to be folded in before stage 2's code
  and which are applied in the commit that records this: the remount's write
  of `pmp->rdonly` and registration's test of it under one lock, since
  without it a remount could pass its test while a slot was installed;
- the keepalive on a work item of its own, as a `CREATE|DELETE` transaction
  with a state callback, ending the connection by the reader's shutdown path
  and never by the teardown;
- the detach's requeue after a delay;
- the `RCVMSG` print debug-gated;
- C12's arm list and its remount sites completed;
- the one remaining "gate" reworded;
- decision D's refusal scoped to a PFS with a remote element and its mode
  left to the protocol note;
- and the detach keeping `pfs_nmasters`, without which the read's errno
  would fall back to today's.

The text those seven changed was not audited again; it is local to stage 2
and each change names its line. The finding counts over the eleven rounds
were 9, 5, 6, 6, 6, 10, 11, 7, 10, 9, 7, the last with no blocking finding.

- After the sign-off a design review of the decisions themselves, asked to
  weigh the choices as a senior developer rather than to check citations,
  found that decision A's text carried two recommendations at once, that
  candidate 5 was framed as possibly against the mission when it is the
  stage that builds candidate 4 and discards one rule, that the demotion of
  a live holder was 5's unsolved obligation and unnamed, that the write half
  of fail-closed had a mechanism in Linux's shutdown state the note had
  stopped short of, and that the matrix's thirteen two-phase cells read as
  evidence for 5 when they are the handoff's;
- and the maintainer, shown the decisions, read A as an order of work and
  not a choice, which it is.

The four defects are fixed in the commit that records this and A is taken as
5 then 4.

## The twelfth audit

- The twelfth audit read that text and returned NO SIGN-OFF on nine
  findings, one blocking, each a sentence or two and none touching stages 1
  and 2: the shutdown paragraph's `fsync` rule had reinstated the
  fsync-returns-0 defect against the very precedent it cited, which returns
  `EIO` unconditionally;
- the demotion's two supports were false on carried lines, since the pass
  that overwrites a demoted holder runs on that holder's own host under a
  frontend that outlives the term and whose inodes the carried sync writes
  back whole, and the snapshot pass keeps a chain it reads as newer at three
  arms;
- the election by "highest stamp" met C1 on a replica alone;
- what 4 discards of 5 is its shape and not one rule;
- the holder's mount and the check under 5 were unstated;
- the measurement named a script that does not time a pass and a volume it
  does not use;
- and two sentences still called A open.

Each is applied in the commit that records this.

## The thirteenth audit

- The thirteenth audit verified every change of the twelfth on its lines and
  returned **SIGN-OFF** with five non-blocking findings, all inside the
  demotion and failover obligations the note calls unsolved, applied in the
  commit that records this: decision B's raise cannot order a demoted
  holder's tids, which were never carried, so the ordering across a term is
  an open obligation;
- nothing in stage 2 keeps the holder's mount to its own element, so that
  refusal and the demotion's membership change are obligations;
- the frontend write-back is the pass's own sync call and not the unmount's;
- the election's stamp is one the pass would write and no tree writes today;
- and D's phase-2 acknowledgment is taken, not deferred.

The counts over thirteen rounds were 9, 5, 6, 6, 6, 10, 11, 7, 10, 9, 7, 9,
5, with the eleventh and the thirteenth signed off.

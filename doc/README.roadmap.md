Roadmap
=======

What comes next for this driver, in what order, and what has to be shown before
a step counts as done. There are no dates here, and no estimates.

| I want to know ... | read |
|---|---|
| what works today | [WHAT_WORKS.md](WHAT_WORKS.md) |
| what each release changed | [../CHANGELOG.md](../CHANGELOG.md) |
| what a version number promises | [RELEASE_POLICY.md](RELEASE_POLICY.md) |
| how the driver compares with other file systems | [COMPETITIVE_GAP_ANALYSIS.md](COMPETITIVE_GAP_ANALYSIS.md) |
| what one step after 1.1 contains | [ROADMAP_STEPS.md](ROADMAP_STEPS.md) |
| how 0.2 to 1.0 were met, and by which runs | [history/roadmap-met.md](history/roadmap-met.md) |

## At a glance

The driver is at 1.0.193. The next milestone is 1.1: two or three computers each
keep a copy of a volume, one of them writes, and `fsync` returns once a majority
has the data. The code for that is built. Before 1.1 is released, three things
are left: the speed work, one more run of the failure tests, and a last audit
with the maintainer's own review.

| version | what it added | state |
|---|---|---|
| 0.1 | the layer between the DragonFly code and Linux compiles | met, 2026-08-25 |
| 0.2 | all of the DragonFly code compiles | met, 2026-08-26 |
| 0.3 | the module builds, loads and unloads | met, 2026-09-04 |
| 0.4 | a volume made by DragonFly can be read | met, 2026-09-04 |
| 0.5 | writing, checked on DragonFly | met, 2026-09-05 |
| 0.6 | recovery after a crash | met, 2026-09-05 |
| 0.7 | snapshots | met, 2026-09-06 |
| 0.8 | several file systems (PFSs) in one volume | met, 2026-09-06 |
| 0.9 | large trees, low memory, nearly full volumes | met, 2026-09-07 |
| 1.0 | the first release | met, 2026-10-05 |
| 1.1 | writing to a volume that several computers copy | in progress |
| not numbered yet | [what comes after 1.1](#what-comes-after-11) | open |

## What 1.1 still needs

The full text of each criterion is [below](#11-cluster-writes-under-a-lease).

| # | criterion | state | what is left |
|---|---|---|---|
| 1 | copying to another computer (step P7) is closed | met at 1.0.84 | the last audit reads it again |
| 2 | the design note of the lease is audited, and every choice in it is decided | every choice was decided on 2026-12-07. Three audits each found something, so none has signed the note off | an audit that finds nothing |
| 3 | every failure in the test matrix is run with two and with three masters, on the debug and the KASAN kernel | all have run: with two from 1.0.167 to 1.0.174, with three at 1.0.175 | run them again after the last change, and list the run of each |
| 4 | every threat in the security table has an answer | all have one. Protection against replayed messages is put off, and the note says what would bring it back | list the code and the run behind each answer |
| 5 | the seven cluster ioctls check what they are given | built, from 1.0.133 to 1.0.175 | list the run of each check |
| 6 | a change to the disk format is named, and DragonFly still reads the volume | shown at 1.0.136 and 1.0.175: DragonFly 6.4 mounts a volume that carries a lease term, and `fsck_hammer2` finds nothing wrong | the last audit reads it again |
| 7 | the record, the gates, the release and its audit | open | the last step below |

### The order from here

1. **Speed.** The whole driver is measured and profiled area by area: reads,
   writes, names, the cluster, processor time. A change stays only if repeated
   runs beside the version before it agree that something got faster and nothing
   got slower. None is taken that weakens the order of a flush or what `fsync`
   promises. The first results are in 1.0.185 and in 1.0.187 to 1.0.193. A fault
   found on the way is fixed before 1.1.
2. **The failure tests again**, after the last change to the code.
3. **The close.** Each criterion above gets the runs that show it, the documents
   are checked, someone who did not write the claim tries to prove it wrong, and
   the maintainer reviews the release. Only then come the 1.1.0 row in the
   changelog and the tag `v1.1.0`.

## 1.1 Cluster writes under a lease

A master is a member of the cluster that holds a full copy and has a vote. The
lease is the right to write: one master holds it at a time, for a term. 1.1
closes step P8 of [the plan](#the-completion-plan). Its criteria, as they were
set:

1. P7 closed, its row in the completion plan mapping the five criteria
   to their local and two-host runs and to the pass over kernel TLS.
2. The lease protocol note written and audited to sign-off, with its
   choices that change media meaning or commit semantics put to the
   maintainer and ruled.
3. Every cell of the failure matrix in `CLUSTER_PROTOCOL_DESIGN.md`
   rewritten under the lease and read by an automated test on the
   debug and KASAN kernels, on two masters and on three, each cell
   stating its expected result before its first run and carrying a
   negative control placed where its mechanism executes; the MESI row
   stays deferred under decision D with its trigger.
4. Every row of that note's security table answered in code or
   deferred there with a named trigger.
5. The seven cluster ioctls validated as the note's ioctl section
   lists: each field's range, a request racing an unmount, and the
   32-bit caller either served or refused by statement.
6. Any change of on-disk meaning named as an extension with its
   compatibility plan before its code, DragonFly reading a volume that
   carries it (`script/f4-roundtrip.sh`) and `fsck_hammer2` clean on it.
7. The record entry, the gates green on a clean tree, the `1.1.0` row
   in `../CHANGELOG.md`, and a hostile audit of the closure claim that
   maps each criterion above to its runs.

## Open decisions

The maintainer decides these.

| decision | what waits for it | where it stands |
|---|---|---|
| when to offer the driver to mainline Linux | nothing here | not before 1.1. Once a driver is merged, its ioctls and mount options may never change in a way that breaks a program, and those of the cluster still change. The code is converted to the kernel's style then, all at once |
| sending the fixes found here to DragonFly and the BSD ports | nothing here | the patches and reports are written and not sent yet; [upstream/README-provenance.md](upstream/README-provenance.md) lists them |
| what 1.2 will be | nothing until 1.1 is met | recommended: stretch 1 below, because each of its steps closes a gap that can leave a volume unusable, and none waits for the cluster |
| whether one computer or the cluster comes first after 1.1 | the order of the stretches | recommended: one computer. Nobody runs three of them on a file system that is worse than others on one |

## Decisions taken

[The past](history/roadmap-met.md#decisions-taken) has the long form of most of
these.

| decision | when | why |
|---|---|---|
| older kernels | 2026-09-05, again 2026-12-21 | only the newest release is supported while the driver is developed, now 7.4. When development is complete, support for the last few longterm kernels is added. 6.15 is the oldest one possible, because before it the block layer could not hold a 64 KiB folio |
| file data uses the classic address-space operations, not iomap | 2026-09-05 | iomap assumes that the kernel sends the data to the disk itself. Here each block is checked, and may be compressed or shared, on its way |
| the work of a request runs in the program that asked, not in a pool of threads | 0.9 | a copy of a large tree took 85 s, against 79 s on ext4 in the same virtual machine. P35 looks at it again |
| the locks of chains and inodes are the driver's own, not the kernel's `rw_semaphore` | 1.0 | the DragonFly code takes a lock twice and turns a shared lock into an exclusive one, and a `rw_semaphore` can do neither. [README.porting.md](README.porting.md#locks) tells how it came to that |
| the cluster code is carried | 2026-10-06 | the BSD ports left it out; this port finishes it |
| the parameter `cluster_write` was removed | 2026-10-04 | no code read it, and the kernel already joins neighboring writes |
| a 32-bit program may not call the ioctls | 1.0.175 | it gets `ENOTTY`; [README.capabilities.md](README.capabilities.md) says what would change that |
| `O_DIRECT` will be served through the page cache | 2026-12-23 | many databases and virtual machines ask for it. A block is checked and shared as a whole, so a program's own buffer can never be one. This is step P22 |

## What comes after 1.1

The aim is that someone who chooses a file system for Linux can choose this one
on its merits: against OpenZFS, Btrfs and bcachefs on one computer, and against
the cluster file systems on several.
[COMPETITIVE_GAP_ANALYSIS.md](COMPETITIVE_GAP_ANALYSIS.md) says row by row where
the driver is ahead, level or behind. Each step exists because a row there needs
it. Four rules set the order:

- A gap that can lose data or leave a volume unusable comes before a missing
  feature, and a missing feature before speed.
- What is already better is kept: nothing to replay at a mount, snapshots that
  cost the same at any size, deduplication without a large table in memory, and
  an `fsync` that a majority of computers holds.
- A row of the comparison changes when a test has shown it, never because of a
  plan.
- Each step measures the speed of what it touched, before and after. A step that
  makes something slower gives the reason, or it is not taken.

The steps fall into seven stretches. At the end of each,
one more kind of user has no reason left to avoid HAMMER2.

| stretch | steps | who can choose it at the end | what shows it |
|---|---|---|---|
| 1. Safe to leave alone | P21, P11's scrub, P17's counters, P24, P30's bench | someone with one machine who does not want to think about it | a volume filled and emptied for a week with no command run by hand; a block damaged under a mounted volume named by the scrub before anything reads it; a disk filled by root recovered in place |
| 2. A disk may die | P23's note, P10, P11's repair, P36, P12 | someone with several disks who uses a ZFS or Btrfs mirror today | a disk pulled under load and replaced, every acknowledged write read back; a damaged volume repaired, and one past repair read from its blocks |
| 3. Every program runs | P22, P28, P23, P31 | anyone whose software assumes what ext4, XFS and Btrfs provide, a distribution's package manager and a database among them | xfstests' generic tests run with each one skipped named as a decision; a distribution installed and upgraded on it |
| 4. A server's storage | P16, P13, P25, P29, P18, P17's digests, P14, P15, P35, P30's costs | an operator who needs backups, quotas, encryption and a fast small `fsync` | a volume restored from its stream alone and compared file by file; a limit that refuses where it is set |
| 5. Three hosts | P19, P27, P9, P26 | someone who runs a replicated pair with a failover script, or a storage cluster too large for the job | the writer's machine unplugged, and service back with nobody touching it, on real machines and in a time read from them |
| 6. Every host at once | P32, P33, P34 | someone who runs GFS2, OCFS2 or CephFS so that several machines work on one tree | the same tree changed from three machines under a cut network, and every reader agreeing with the model |
| 7. Shown | P20 | someone who believes no claim here without the run beside it | each row of the comparison on a run of both sides |

Stretch 5 shares almost no code with the others and can run beside them. The
rest are ordered by what a failure costs. A volume that fills up, goes bad
unnoticed or cannot be repaired loses data for everyone.

## The completion plan

Matthew Dillon described a complete distributed file system when he announced
HAMMER2 in 2011, and again in his design and status mails of 2015. Much of the
distributed part was never finished. The direction set on 2026-10-06 is to
finish that design and then to extend it, and every system that reads the format
today must go on reading it. The cluster comes before copies of data on several
disks, because it has to agree correctly before anything can rely on it.

Rules for every step:

- A change to what is on the disk is an extension and is named as one. Before any
  code it has a written design, a plan for compatibility, and an answer to what
  an older reader does with it.
- Cluster code is tested with the network cut, slow, losing, repeating and
  reordering messages, with restarts and with the majority lost. First that
  happens inside one program, where a failed run can be repeated exactly from
  its seed, and then over a network.
- A decision about the disk format, about security or about when a write counts
  as done stops at a design note, which lists the alternatives and what each
  would have to prove.
- Dillon's own protocol is built before a newer one is considered.
- The criteria of a step are written when the step starts, not earlier.

P0 to P7 are closed; [the past](history/roadmap-met.md#the-steps-closed-so-far)
has each with its runs. "After" names the steps that have to come first, and
"design review first" means that a design note is reviewed before any code.
[ROADMAP_STEPS.md](ROADMAP_STEPS.md) says what each open step contains.

| step | work | after | state |
|---|---|---|---|
| P8 | quorum across masters, and the seven cluster ioctls (`REMOTE_ADD`, `_DEL`, `_REP`, `_SCAN`, `SOCKET_GET`, `_SET`, `RECLUSTER`) | P7 | in progress: 1.1 |
| P9 | transaction replay and the reintegration of a stale master | P8, P19, P23's note | open |
| P10 | physical copies on one host: read fallback, write replication, rebuild | P8 | open |
| P11 | scrub on a mounted volume, and repair from a verified copy | the scrub P8, the repair P10 | open; scrub is `fsck_hammer2` offline today |
| P12 | device add, remove, replace and evacuate | P11 | open |
| P13 | subtree quota enforcement over the accounting the media already keeps | P4; its limits by project P23 | open |
| P14 | logical encryption, once its interaction with copies and dedup is specified | P10, P13, P23's note | open |
| P15 | the fsync shortcut through volume-header auxiliary space, only if the current format still supports it | P2, P30's bench | design review first |
| P16 | snapshot send and receive, and remote checkpoints | P8 | open |
| P17 | observability, and stronger digests as an extension | the counters and events P8, the digests P23's note | open |
| P18 | erasure coding and failure-domain placement, as extensions | P12, P17 | design review first |
| P19 | an executable model of the cluster state machine and a full fault campaign | P8, and before P9 or any change to the lease | open; the lease's election and membership have one since 1.0.175 |
| P20 | production qualification, held to `COMPETITIVE_GAP_ANALYSIS.md`: each row it calls ahead or level has the same workload run on both, on one machine | the rest | open |
| P21 | space that comes back by itself, and a full volume that recovers mounted | P8 | open |
| P22 | what the format already allows and Linux programs ask for | P8 | open |
| P23 | extended attributes, ACLs, capabilities, labels, project ids, and first the note on how a volume says it carries an extension | P22; the note P8 | design review first |
| P24 | snapshots an operator can rely on | P8 | open |
| P25 | compression and deduplication by policy, zstd, and the batch deduper Dillon specified | P23's note; its background half P12 | design review first |
| P26 | the cluster as something to install, with takeover nobody has to perform | P19, P23's note, P27's two hosts | design review first |
| P27 | other machines, and two physical hosts in the fleet | P8 | open |
| P28 | what databases, virtual machines and image tools ask for | P22, P23's note | design review first |
| P29 | placement across fast, slow and zoned devices | P12 | design review first |
| P30 | speed: one bench over every rival on one machine, then the costs it ranks | P8 | open |
| P31 | a release someone can install, keep and report a fault in | P8 | open |
| P32 | coherent caches across hosts: Dillon's MESI protocol, with the lease's one writer first | P19, P26 | design review first |
| P33 | any host may write: Dillon's quorum protocol, a two-phase commit among the masters | P9, P32, P35 | design review first |
| P34 | the rest of the cluster Dillon drew: every node type, the proxy, groups of groups, the block device over the network | P33 | design review first |
| P35 | the backend workers: no program waits on a stalled device or host | P8 | open |
| P36 | a volume that will not mount: a checker that repairs, and a rescue that reads what is left | P11's scrub, P23's note | design review first |

Several steps wait for each of these four, so each is done first in its
stretch.

- **The note on extensions** (P23's first act) comes before anything new is
  written to the media: P17's digests, P25, P26's member set, P9's log, P36's rescue
  marks.
- **One mover of blocks.** Emptying a device, shrinking, spreading data over a
  new one, moving cold data, compressing again and repacking small blocks
  are the same act: a block moves, and every snapshot that shares it still
  shares it. That is hard without reference counts, and Dillon left it as "a
  problem that needs solving". P12 solves it once, and P25, P29 and P18 use it.
- **The counters** (P17) and **the bench** (P30) are what every later step
  is judged by.
- **The model** (P19) comes before each change to who may write.

```mermaid
flowchart LR
  P8 --> P21 & P22 & P24 & P16 & P17 & P30 & P31 & P35 & P10 & P19 & P27
  P8 --> S[P11 scrub] --> R[P11 repair] --> P12 --> P29 & P18 & P25
  P10 --> R
  P22 --> P28
  N --> P14 & P28
  P30 --> P15
  P8 --> N[P23 note] --> P17 & P25 & P26 & P36 & P9
  P27 --> P26
  P22 --> P23
  N --> P23
  S --> P36
  P10 --> P14
  P13 --> P14
  P17 --> P18
  P19 --> P9 & P26 --> P32 --> P33 --> P34
  P9 --> P33
  P35 --> P33
```

## What could stop this

- **One machine.** Every cluster test runs virtual machines on one computer, so
  they share one clock. The lease relies on the clocks of its members running at
  nearly the same speed ([the lease note](LEASE_PROTOCOL_DESIGN.md), section 8),
  and no test between two real computers has shown that yet. P27 is that test.
- **One maintainer.** One person directs and releases this, and no kernel
  developer from outside has reviewed the code. P31 asks for a second person.
  Until then each stretch ends in something usable, in case the next never comes.
- **DragonFly moves on.** Its developers took up the synchronization code again
  in December 2026, and solve some faults in another way than we do. Our changes
  to their files are marked `XXX` and counted in
  [README.status.md](README.status.md), so that they can be compared.
- **The kernel moves on.** Each new release means new test kernels and another
  run of the tests.
- **A slow link.** With a lease, an `fsync` waits for another computer. Nothing
  stops someone from building a cluster over a slow connection today; P26 will
  measure from which delay on it is refused.
- **Review.** A change is reviewed at most three times, and the record of some
  1.0 releases says that their last fixes were not reviewed by anyone else. The
  audit for 1.1 reads those again.

## Not on the roadmap

- Other parts of the DragonFly kernel, beyond what this code needs.
- 32-bit kernels. The build refuses them.
- Memory that is used as a disk without the page cache (DAX). The hardware is no
  longer made.
- Replacing `hammer2-fuse`. It is a separate reader of the same format, and that
  makes it useful: where the two disagree, one of them is wrong.
- Changing the DragonFly code to the kernel's style piece by piece.

## Changing this file

Changing the criteria of a milestone changes what "done" means, so it gets a
commit of its own that says why. A decision about the code goes into
[README.porting.md](README.porting.md) first. To pick up work, start with
[CONTRIBUTING.md](../CONTRIBUTING.md) and [the order from
here](#the-order-from-here).

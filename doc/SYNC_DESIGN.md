# Synchronization: how a copy of a volume is kept in step

A kernel thread compares a master with a slave and writes to the slave what
differs. One such run is called a pass. This page is the design of the pass:
what Matthew Dillon's design asks for, what the driver does, and why.

**What is built.** A pass works on one computer, from disk to disk, and between
two computers. It reads a snapshot of the master, so a change made while it runs
cannot mix two states into the copy. A snapshot on the slave keeps the last
verified copy until a newer one is verified, and a pass that is cut off is
followed by another. Skipping what has not changed is built too, and is off
unless `sync_prune` is set or the copy is a lease replica.

**What is not built.** The copy cannot be mounted without its master, and no
tree swaps in a new copy under a mounted one.

To set a copy up, read [the user guide](USER_GUIDE.md#replication-between-two-local-volumes)
and not this page.

| question | section |
|---|---|
| How does a pass work today, step by step? | [What the implementation decided](#what-the-implementation-decided-2026-10-18) |
| What does a slave hold when a pass was cut off or failed? | the same section, "The target is written in place" |
| How does a pass know that it is finished? | the same section, "Verify is the pass re-run" |
| Why does a pass over one changed file read the whole index, and what was done about it? | [The walks a one-file pass repeats](#the-walks-a-one-file-pass-repeats-design-1063) |
| When may a pass skip a subtree, and what does `sync_prune` risk? | [Skipping unchanged subtrees](#skipping-unchanged-subtrees-design-30b2) |
| Which ways to reach a master on another computer were weighed? | [Alternatives](#alternatives-and-what-each-would-have-to-prove) |
| What did DragonFly's design ask for? | [What the original defines](#what-the-original-defines) |
| What is still open? | [What this note does not settle](#what-this-note-does-not-settle) |

## How to read this note

It was written on 2026-10-17, before the code, and is kept as the record of the
decision. The sections up to "What the implementation decided" describe the
driver of that day; the later ones say what was built. "P7" is the step of the
project's plan that this work was, and "the handoff" is that plan
([GLOSSARY.md](GLOSSARY.md)).

The sources are DragonFly at `250a8b4`, with `sys/dev/disk/xdisk`,
`sbin/hammer2` and `lib/libdmsg`, Dillon's design document of 2015, and this
tree at `4659c8b`. The line citations in the older sections are those of that
reading, and `script/test-citations.sh` checks them against that tree. Sentences
added later carry their own dates and cite no line.

Four findings of the older sections no longer hold: the wire protocol carries
HAMMER2 commands (`DMSG_HM2_XOP`, `DMSG_HM2_FEED`, `DMSG_HM2_SNAPSHOT`;
[CLUSTER_PROTOCOL_DESIGN.md](CLUSTER_PROTOCOL_DESIGN.md)), the thread scans a
snapshot of its source, the snapshot copies the blockset of the element the
thread names and not of element 0, and `hammer2_remote_snapshot_take()` reads
`pfs_subtype` to check the snapshot a peer took for it.

<!-- citations at 4659c8b -->
## What was found before the design

Three readings, each of which changes what "remote synchronization" can
mean here.

**The original protocol for remote PFS access was never written.** The wire
protocol reserves seven protocol spaces (`src/sys/sys/dmsg.h:302-308`) and
defines commands in four. The link layer has `PAD`, `PING`, `AUTH`, `CONN`,
`SPAN` and `ERROR` (`:372-377`) plus HAMMER2's `VOLCONF` (`:383`). The debug
layer has `DBG_SHELL` (`:543`), which the kernel answers with
`DMSG_ERR_NOSUPP`. The block-device layer has `OPEN`, `CLOSE`, `READ`,
`WRITE`, `FLUSH`, `FREEBLKS` and `ERROR` (`:594-600`).

The HAMMER2 layer has one command, `DMSG_HM2_OPENPFS` (`:570`), and the four
the comment above it names, `HM2_DUPLICATE`, `HM2_DELDUP`, `HM2_DELETE` and
`HM2_SNAPSHOT`, are defined nowhere; the `VOP` layer has its macro (`:338`)
and no command.

Dillon's 2015 roadmap puts this in order: error handling, then
"synchronization to out-of-sync masters and slaves (w/local storage)", then
"multi-master with local storage", and "once I have it working well with
local storage I will start on the higher-level network protocols which
themselves are quite complex" (design document lines 24-30). Upstream HEAD
is where that sentence left it. The plan's rule that the original protocol
is reproduced before a replacement is weighed is therefore satisfiable for
exactly one remote protocol, the block device, and for none of the
chain-level operations a synchronization pass performs.

**The synchronization thread synchronizes live to live.** Dillon's design is
explicit that the source is forked and read from the fork, and that the
target is forked, updated, verified and swapped in (design document lines
628-662). `hammer2_synchro.c`, carried since 0.9.61 and hardened by P4, 1749
lines here to upstream's 1069 with 66 `XXX Linux` marks, keeps upstream's
scan, source and target and does neither. `hammer2_primary_sync_thread()`
(`src/sys/fs/hammer2/hammer2_synchro.c:257`) scans from `pmp->iroot` at
`:343`. `hammer2_sync_slaves()` (`:580`) takes its source from the
cluster's focus, `xop2->head.cluster.focus` at `:649`. That is the chain
the quorum code selected among the live MASTER elements. It writes into the
live element at `thr->clindex`. The 2015 status table lists "Synchronization
- under development" (line 77), and a 2026-10-03 reading of the forge
(`doc/history/roadmap-met.md`) found no functional commit to the four
cluster files since 2018 (DragonFly took up `hammer2_synchro.c` again in
December 2026). So the fork, the verify and the replace are not an original
to reproduce; they are a design to implement from the document's sentences,
and the thread as carried is the increment inside them.

**A snapshot leaves its cluster.** The media defines a snapshot as a PFS
root with `pfs_subtype` `HAMMER2_PFSSUBTYPE_SNAPSHOT`
(`src/sys/fs/hammer2/hammer2_disk.h:918`, `:1066`), which is the design
document's "SLAVE sub-type that is no longer synchronized against current
masters" (lines 561-563). `hammer2_ioctl_pfs_snapshot()`
(`src/sys/fs/hammer2/hammer2_ioctl.c:493`) sets that subtype on a root of
type MASTER (`:580-581`) and gives it a fresh `pfs_fsid` and a fresh
`pfs_clid` (`:586-587`).

The comment above it says the same cluster id is used "when snapshotting a
PFS root, which theoretically allows the snapshot to be used as part of the
same cluster" (`:544-547`). The code below the comment does not do that, in
this tree or upstream, where the branch that would is under `#if 0` with the
sentence "As a snapshot no further synchronization with the original cluster
will be done." The cluster is assembled by `pfs_clid`
(`src/sys/fs/hammer2/hammer2_vfsops.c:313-314`), so a snapshot is not an
element of the cluster it was taken from. No line of the assembly, the
thread, the cluster code or the admin code reads `pfs_subtype` (`command
grep` over `src/`, 2026-10-17). The field appears in `hammer2_disk.h` and
`hammer2_ioctl.h` as a definition, and in `hammer2_ioctl.c` on five lines
that report it, bound it and set it. The thread's XOPs address
`pmp->iroot->cluster`, so the thread as carried cannot read a snapshot at
all.

"An immutable source snapshot" is therefore not a configuration of what
exists; it needs either a snapshot that stays in its cluster, which changes
what a shared `pfs_clid` means on media, or a thread that reads a tree
outside its cluster. The snapshot also copies one element's blockset,
`pfs_iroot_blocksets[0]` at `:594`, under upstream's own `/* XXX doesn't
work with real cluster */` (`:591`).

## What the original defines

### Node types and the four protocols

A cluster is the set of PFS roots sharing a `pfs_clid`, wherever their media
is (design document lines 525-533): mounting any one of them integrates
every entry under that media's super-root, and "ALL CLUSTER ELEMENTS ARE
TREATED ACCORDING TO TYPE NO MATTER WHICH ONE YOU MOUNT", a sentence version
6 of the document drops (`doc/DESIGN.md`, "Clustering"). The types are
DUMMY, CACHE, SLAVE, MASTER, SOFT_SLAVE and SOFT_MASTER (lines 546-559),
with SNAPSHOT and AUTOSNAP as SLAVE sub-types, and any copy can become its
own MASTER by taking a new cluster id (lines 561-567).

The four protocols are the quorum protocol between MASTERs, the cache
sub-protocol under it, the proxy protocol by which every other type reaches
a MASTER through one adjacent node, and the media protocol (lines 569-626).
The document also says the cluster connections used to live "in the volume
header's configuration space" and no longer do (lines 537-539). The
`copyinfo[]` array of 256 `hammer2_volconf` entries is still in the volume
header (`hammer2_disk.h:1223`, the structure at `:506-519`) and
`hammer2_iocom.c` still sends each enabled entry as a `VOLCONF` message on
`LNK_CONN`, so the format kept the field the document retired.

### Synchronization

Lines 628-681 of the document. Consistency is guaranteed by forking: the
source is forked and the fork is read; the target is forked and the fork is
updated; when synchronization is complete the forked source is thrown away
and the forked target replaces the original.

A fork is a copy of the PFS root inode under the super-root, "virtually
free". For a SLAVE the replacement is a delete and a rename, unless the
SLAVE is mounted and not optioned as a static mount, in which case "a
reconciliation must occur on the live mount to clean up the vnode, inode,
and chain caches and shift any remaining vnodes over to the updated copy",
typically every 30 to 60 seconds.

A MASTER that fell out of the quorum is synchronized by the same mechanic,
with passes concurrent with modifying operations and a final pass with
quorum operations blocked. Synchronization is logical and incremental,
driven in version 3 by `modify_tid` (lines 327-348): a sub-tree whose root
`modify_tid` matches is skipped, an out-of-sync node is updated bottom-up,
the pass can be interrupted and restarted at any time, and media flushes can
and must occur while it runs. The carried thread has every one of those four
properties on local elements; `cluster-sync.sh` measured them.

Version 6 (2018) gives the skip to a third field, `update_tid`, set
bottom-up by the synchronizer, and says a flush no longer propagates
`modify_tid` upward; neither tree's code sets or reads `update_tid`, the
carried thread skips by `modify_tid` as version 3 says, and upstream's own
flush still raises a parent's `modify_tid` to its child's (`doc/DESIGN.md`,
"MIRROR_TID, MODIFY_TID, UPDATE_TID").

### The network block device

The one remote protocol that exists. On the exporting host,
`sys/kern/subr_diskiocom.c` (669 lines) answers `DIOCRECLUSTER` on a disk
device (`:116`, routed from `sys/kern/subr_disk.c:1191`) by running a
`kdmsg` iocom on the descriptor it is handed, advertising the disk as a
`LNK_SPAN` and serving `BLK_OPEN`, `BLK_READ`, `BLK_WRITE`, `BLK_FLUSH` and
`BLK_FREEBLKS` against it.

On the importing host, `sys/dev/disk/xdisk/xdisk.c` (1347 lines) is a
control device whose `XDISKIOCATTACH` (`:271`) takes a descriptor, watches
the `LNK_SPAN`s that arrive on it (`:401`), creates a `/dev/xa%d` disk for
each remote device (`disk_create` at `:473`), and issues each `BLK_OPEN`
under the best span it holds (`:1307-1327`).

The `hammer2 service` daemon (`sbin/hammer2/cmd_service.c`, 1074 lines) ties
the two together: it is a UDP discovery protocol, a TCP rendezvous that
authenticates against `/etc/hammer2/remote/<label>.pub`, and a spanning tree
of relayed links (`:108-147`); it hands one pipe end to `/dev/xdisk`
(`xdisk_connect()` at `:948`) and one to each mounted HAMMER2 through
`HAMMER2IOC_RECLUSTER` (`:246-251`, `master_reconnect()` at `:803`). Its
head comment says what it is not: "This daemon does not run the higher level
quorum or locking protocols."

Encryption and authentication of a link are the library's,
`lib/libdmsg/crypto.c` (777 lines, AES-256-GCM), and nothing in the kernel
checks a frame beyond its magic, header size and aux bound; the CRCs are
verified in `lib/libdmsg/msg.c` alone. The port kept that until stage 1 of
`doc/CLUSTER_PROTOCOL_DESIGN.md`, 1.0.44: on a connection whose peer
announced `DMSG_SPAN_PROTO_2` the kernel verifies both CRCs, and on any
other it checks what upstream checks (`doc/README.porting.md`, the transport
section).

So the original design reaches a master on another host by making its
media a local disk, and the cluster code never knows the element is
remote. The 2015 status table lists "Network blk device - operational"
(line 74).

## What the port carries today

- `hammer2_synchro.c` since 0.9.61, hardened by P4: the thread starts for
  every element that is not a lone MASTER (`hammer2_vfsops.c:468-490`),
  and passes every five seconds or on wakeup. It converges a SLAVE on a second
  local device with the master changed under it, interrupted, with
  allocations refused in its insert, replace and destroy arms (`H2_FAULT`,
  `H2_FAULT2`): 22 checks 0 failed on the debug and KASAN kernels by
  `script/cluster-sync.sh` as the P4 entry of `doc/history/roadmap-met.md`
  records. The record also holds readings at 23 after a check was added.
  `doc/history/verification-record.md` holds the P4 entries.
- The two-MASTER local shape, `hammer2_cluster_check()` deciding between
  two elements that agree, 22 checks 0 failed by `script/cluster-quorum.sh`.
  A quorum that cannot be met is unrun here; `cluster-wire.sh` reads it under the lease.
- The message core and its intake since 1.0.33, P6:

  - `kern_dmsg.c`, `hammer2_iocom.c`, `hammer2_msgops.c` and
    `sys/sys/dmsg.h`, behind `HAMMER2IOC_RECLUSTER` and `cluster_fd=`;
  - a connected stream socket only, because the kernel's own teardown is
    `kernel_sock_shutdown()`;
  - the kernel initiates `LNK_CONN`, advertises one `LNK_SPAN` per PFS,
    sends the `VOLCONF`s, answers `PING`, and runs DragonFly's two message
    threads;
  - 32 checks 0 failed on both kernels by `script/cluster-dmsg.sh` against
    `test/h2attach.c`, which plays the daemon's end, 55 since 1.0.44 added
    the stage 1 checks of `doc/CLUSTER_PROTOCOL_DESIGN.md`, and 79 since its
    stage 2a added the HM2 XOP API's read side.
- The snapshot ioctl, with the identity described above, and the PFS
  ioctls that create, list and delete roots, exercised by `pfs-domains.sh`
  on both sides.
- Multi-volume mounts, one filesystem spanning up to `HAMMER2_MAX_VOLUMES`
  (64, `hammer2_disk.h:1116`) devices; this is one `hammer2_dev` over
  several devices, not several elements.

What it did not carry when this note was written: any way for an element of
a cluster to live on another host, carried since 1.0.46 as the remote
element of `doc/CLUSTER_PROTOCOL_DESIGN.md`; and a verify step, carried
since 1.0.40 (the decisions below), whose per-pass snapshot of the master is
the fork of the source. What it did not carry on 2026-10-27:

- a Linux `hammer2 service`, or any userland that holds the other end of the
  socket in production (`doc/README.porting.md` records that none exists;
  `test/h2service.c` is the harness's);
- the block-device protocol's client or server;
- a fork of the target, which is written in place with a snapshot kept until
  a pass verifies;
- a replacement of a target;
- any authentication or encryption in the kernel path, which on DragonFly
  are the daemon's and the library's, as the CRC check was until 1.0.44
  verified it for a `PROTO_2` peer.

## What "remote synchronization" has to decide

### 1. Where the remote master's bytes come from

Three answers are possible, and they are not interchangeable.

Block-level: the master's media appears on the slave's host as a block
device, and the cluster code sees a local element. This is the original's
own answer and the only one with a written protocol. On Linux it is
either the `BLK` client as a block driver, or a userland bridge from `BLK`
to the kernel's native network block device, `drivers/block/nbd.c` (2806
lines in the kernel of record; `CONFIG_BLK_DEV_NBD` is not set in the
guest kernels' configuration), or the native device alone with no `BLK`.

Chain-level: a protocol in the `HM2` or `VOP` space that answers a
lookup, a read and the chain operations the thread's arms perform. This is
what the document calls the higher-level network protocols and what
nobody wrote; it is an extension by the plan's own rule, since it is a new
wire protocol with a versioning obligation.

Logical, in userland: a sender on the master's host reads a snapshot and
a receiver on the slave's host writes through the frontend. That is P16,
snapshot send and receive, which the plan orders after P9 and P10; taking
it here inverts the dependency order the plan was written in.

### 2. What makes the source immutable

A snapshot on the master's host holds its blocks: the freemap does not
release a block a live snapshot references, so a reader of the snapshot's
tree reads one consistent state however long the pass takes. That is the
document's answer and the state model's S10. The alternative, pinning the
master's volume header and reading its live tree, is not immutable: a
block the master frees is reusable after a bulkfree pass, and a reader
holding the older root would read reused blocks under old blockrefs; the
check codes catch most of that and promise nothing. So the source is a
snapshot, and finding three above is the obstacle: a snapshot has its own
`pfs_clid` and the thread cannot address it.

Two ways through. Keep the snapshot in its cluster, as upstream's `#if 0`
branch once did, and teach the assembly and the thread that a MASTER-typed
root with `pfs_subtype` SNAPSHOT is a source and never a target and never a
vote. That changes what a shared `pfs_clid` means on media, so by the plan's
first rule it is an extension with a written design. The compatibility
question is sharp: every reader that exists today, DragonFly and the three
BSD ports, would mount such a snapshot as a second MASTER element and count
it toward `pfs_nmasters` (`hammer2_vfsops.c:439-449` here, the same logic
upstream).

Or leave the snapshot's identity alone and give the thread a source that is
not the focus: the snapshot is a PFS root under the super-root of the same
`hammer2_dev` as the master element, reachable by name through the
super-root the way the mount reaches any root, and `hammer2_sync_slaves()`
would take that chain where it takes `xop2->head.cluster.focus`. That
changes no media meaning, touches the carried file in one place the arms
already parameterize on, and leaves the quorum code untouched.

### 3. How the target is forked and replaced

The document forks the target too, so a failed pass leaves the last
known-good target intact, and replaces it by delete and rename when the
pass is verified. For an unmounted SLAVE, or one mounted static, that is
a super-root operation the PFS ioctls already perform. For a SLAVE mounted
live, the document requires the cache reconciliation, and the handoff says
not to treat it as a rename in the VFS. On Linux that is the dentry and
inode cache of the mount: every open file and cached dentry holds the old
root's chains, and the swap has to move them or invalidate them. Nothing
in any tree does this; it is the hardest part of the work package and the
part the exit criteria do not name.

### 4. Who authenticates the link

On DragonFly, the daemon and the library: keys under `/etc/hammer2`,
AES-256-GCM on the link, CRCs checked in userland. The kernel trusts the
descriptor it is handed. The port keeps that boundary for the peer's
identity: a connected socket arrives from whoever can issue the mount's
ioctl or the mount option, and the kernel verifies nothing about who the
peer is. Since 1.0.44 it does verify the frames of a peer that announced
`DMSG_SPAN_PROTO_2`, and since 1.0.46 it registers a remote master only
against an enabled `copyinfo[]` row with its cluster id. Any alternative
that puts a master on another host inherits this: the remote end's identity
is established outside the kernel, on 2026-10-27 by the harness's
`test/h2service.c` from a marker file, and by `tlshd` once the link runs
over kernel TLS. A design that reaches another host must say who holds the
keys and where the frames are checked before the first byte of a remote
master's tree is written into a local slave.

## Alternatives, and what each would have to prove

### A. The master's media as a local block device

Reproduces the original's network block device. The cluster code and the
thread are untouched; the element is local as far as either knows.

It would have to prove four things. That the slave's host mounts the remote
device without writing to it: a HAMMER2 mount writes volume headers on flush
and the freemap on bulkfree, and two writers of one volume header is
corruption, so a read-only element is a new mode of `hammer2_dev`, not a
mount flag, and every write path has to be shown closed. That the slave's
host sees the master's new roots: a `hammer2_dev` reads its volume header at
mount, so a read-only remote element would synchronize once and never again
unless the thread re-reads the remote volume header each pass. That is new
code in the thread or the device layer, and the page cache of the block
device has to be dropped or bypassed for it.

That the source is still immutable: it is not, by decision two, unless the
master's host takes a snapshot the slave's host can find, which brings
finding three back in full. And that the device layer is authenticated: the
original daemon does this; on Linux the native network block device has TLS
in its userland server and none in the kernel client, and a carried `BLK`
client would have neither. The cost is the smaller of the remote
alternatives in kernel code and the largest in new semantics, and it buys a
one-shot synchronization until the second obligation is met.

### B. A chain-level protocol in the reserved space

Defines the `HM2` or `VOP` commands the thread's arms need: a lookup by key
range, a read of a chain's data, and the three arms' operations, or the
source-side half of them only, with the writes staying local. It is the
document's "higher-level network protocols" and it is new design.

It would have to prove a wire format with a version and a compatibility
plan, which the plan's first rule asks of any extension; frame checking in
the kernel, since the kernel would act on these frames and today checks no
CRC; a flow-control story for a scan of a million-file tree over a stream
whose `aux` bound is 1 MiB; and the same authentication as A. It is the
right shape for the quorum protocol of P8, which also needs a peer that
answers chain-level questions, so its design should be weighed with P8's
rather than for P7 alone.

### C. Logical send and receive in userland

A sender reads the snapshot on the master's host and a receiver writes
through the frontend on the slave's host, over any transport userland likes,
authenticated by whatever that transport provides. It needs no kernel
protocol and no cluster element on another host. It is P16 in the plan,
after P9 and P10, and taking it as P7's answer would need the plan's order
rewritten with a reason. The reason the order exists is that the distributed
state machine is to be correct before anything leans on it, and a userland
copy leans on nothing, so the conflict is one of sequencing rather than
safety. What it would have to prove is that a receiver writing through the
frontend produces a slave the thread's `modify_tid` comparison accepts as
synchronized, since otherwise the next local pass redoes the copy.

### D. Local first, as the original's own roadmap did

Build the fork, verify and replace protocol on two local devices, where
`cluster-sync.sh` already drives the thread and `fsck_hammer2` already reads
the result, and reach another host afterwards by A, B or C on measurements.
This is the order Dillon set for himself in 2015 and the order the handoff's
own section 27 argues for. Four of the work queue's five exit criteria for
P7 are measurable this way: initial convergence, incremental convergence,
interrupted resume and crash recovery are properties of the pass and the
fork, not of the wire, and `snapshot_source` is the fifth and is local by
decision two. What D has to prove:

- that a source read from a snapshot rather than the focus converges the
  slave to the snapshot's state and leaves the master's live writes alone,
  read by `fsck_hammer2` and the fingerprint `cluster-sync.sh` already
  takes;
- that a pass into a forked target leaves the original target intact when
  the pass is killed at every arm, with the fault knobs P4 built;
- that the replacement of an unmounted target is atomic on media, read by a
  crash between the delete and the rename;
- that a snapshot source and a forked target cost what the document says
  they cost, an inode copy each, measured against the live-to-live pass.

The live-mount handoff of decision three is the part D does not prove and
says so.

The recommendation: D, with the second route of decision two for the source,
the fork and replace on an unmounted or static target first, and the live
handoff written as its own design question with the dentry and inode cache
named. Then B is weighed together with P8's protocol rather than A, because A's
second and third obligations lead back to the same snapshot and the same
protocol question, and A's read-only device mode is new semantics the
original never had either.

The remote reach stopped at this note under the plan's rules, since each of
A, B and C is a decision they reserve. A changes what a mount does with a
device another host writes, B is a new wire protocol and so an extension
under the first rule, and either puts a trust boundary in the kernel that no
Linux daemon holds yet, which is the security model the third rule names.
The local half of D meets none of those rules, changing no media meaning, no
trust boundary and no commit semantics, and was built first.

**Ruling, 2026-10-19: B.** A chain-level protocol in the reserved space,
designed together with P8's quorum protocol as one wire format and one
design note, with the daemon that holds the keys specified in that note
before any kernel code. A was refused because its obligations lead back
to the snapshot and to the protocol question B answers directly, and it
adds a read-only device mode the original never had, so it would follow
the network block device only to add work. C was refused because it is
P16 arriving early: a userland copy leans on nothing in the distributed
state machine the plan exists to get right, and it would have stopped
the local half's target-side work.

## The compatibility and versioning position

Nothing in D changes what any byte on the media means: a snapshot keeps its
private `pfs_clid` and its SNAPSHOT subtype, a forked target is a snapshot
of the slave, and a replacement is the delete and rename the PFS ioctls
already perform. So DragonFly and the three BSD ports read a volume that
went through a pass exactly as they read one that did not. The first route
of decision two, a snapshot sharing its cluster's id, is the one change on
this page that would need the extension rule, and it is not taken. B is a
protocol extension and would carry a version in its frames from the first
one; the `dmsg` header has the room. A changes no media and no protocol and
changes the mount's semantics instead.
<!-- citations end -->

## What the implementation decided (2026-10-18)

The local half of the fork, verify and replace protocol is built on two
devices, behind the `sync_snapshot` module parameter, and these are the
decisions the code took where this note left a choice or where the
trace of the carried code closed one. The remote reach was ruled B on
2026-10-19; the ruling follows the alternatives above.

**The source is a per-pass snapshot of the master element, addressed by
chain.** The thread snapshots the element the root's quorum focus names
into `<name>.h2sync-src` under the super-root of that element's device,
reads it through the carried `ipcluster` and `scanall` XOPs over an inode
of the snapshot PFS, and deletes it after the pass. The snapshot keeps
its private `pfs_clid` and SNAPSHOT subtype; no media meaning changes.
The first form held a chain cursor locked across the arms and failed in
its first run on the lock classes, which carry a chain's type and level
and not its tree. The slave side is found by inode number under this
element, since the snapshot's inode holds no element of the cluster.

**The target is written in place, and a snapshot of it taken before the
first pass after a verified one is the last known-good copy.**
`<name>.h2sync-tgt` on the slave's own device, deleted when a pass verifies,
kept across a failed or interrupted pass, a crash and an unmount, and found
by name on the next mount. The thread runs the PFS sync once more after
taking it, since the snapshot helper's own flush stops at the new inode and
a cut before the next volume header would leave the blocks of a target and
no name. This meets the handoff's "a failed transfer does not destroy the
last known-good destination" with the primitives the port has. The
fork-and-swap of a live target this note describes is not built: no tree can
swap a cluster element's root under a live mount (`hammer2_pfsalloc`
appends, `hammer2_pfsdealloc` leaves a hole, the inode cache has no repoint
walk, there is no PFS rename), and the reader-visible property it protects
has no reader here.

A lone SLAVE label is refused at mount with ENOENT at the root inode, beside
a control mount of the same device's ROOT label that succeeds; the cluster
mount serves reads from the master, and `hammer2_cluster_check()` serves a
slave only when its root tid agrees with the quorum. `DEFER(a consumer that
reads a slave element directly, a static mount or a standalone slave
mount)`, the marker standing in `hammer2_synchro.c` above the pass driver
and in the ledger of `doc/README.status.md`.

**Verify is the pass re-run against the same snapshot at the root level.** A
pass that acted is run again with the root pushed onto the thread's rescan
set, so the tid gate cannot pass it, until a round acts on nothing or three
have run. A pass whose last round acted on nothing and failed nothing is
verified, unless it kept a slave key the snapshot lacks, which ends it
`newer`. A round that keeps any key ends the rounds, since no later round
against that snapshot replaces it; a key kept as newer alone does not stop
the verdict (see below). A re-run that compared every inode would have
deferred and re-stamped the whole slave tree per round; the root-level
compare by tid is what the rescan set already makes sound.

**The idle test is the master root's flushed blockset and copied fields, not
its tid.** The sync's final flush of the root rewrites
`pfs_iroot_blocksets[m]` for any change written back under the root, and
since the slot stopped moving on an `fsync` of the root, no other flush
does. The fourteen root fields the PFSROOT arm copies are compared beside
it, from the snapshot that last verified, which carries the source root's
fields rather than a new PFS's defaults. The root's own `modify_tid` moves
with every snapshot's `pfs_lsnap_tid` write.

An idle master whose root tid still differs from the slave's gets the
carried live pass once: its root scan is one level by tid and its PFSROOT
arm stamps the slave root with the live tid. Measured over the eighteen kept
klogs of the step that carry an idle stamp, on the rc5 and 7.3 debug and
KASAN kernels: one such pass per burst in every one, the two root tids equal
on the idle line after it, and an idle pass costing no snapshot. The stamp's
one-level scan is the cost of an idle master after a change: 0.4 s at most
on the debug kernel, 9.3 s over 20107 root entries on the KASAN kernel.

**Sync inside the snapshot is the PFS flush, not `hammer2_sync()`.**
`hammer2_sync()` takes `s_umount` for read, which an unmount holds for
write while it waits for the thread; the thread's snapshot flushes
through `hammer2_vfs_sync_pmp()`, which also lets the pass run on a
cluster whose devices are mounted and whose cluster is not. The
snapshot's own flush is what rewrites the master's blockset before the
copy, and the thread's pass-end flush writes the slave element alone.

**Two masters: no quorum, no snapshot pass.** The source element is the one
the root `ipcluster` focus names; without one the live pass runs and copies
nothing. The snapshot covers that element only, which is what a snapshot is
in both trees. Two-master convergence stays `cluster-quorum.sh`'s and P8's.

A thread's own flush of an element root (`hammer2_sync_flush()`,
unconditional each pass) did not refresh that element's blockset slot, which
the idle test compares and the snapshot copies, until 1.0.84; over the wire,
where nothing else writes the slave, every target after a link's first
copied an older slave (the record's entry "P7's closure"). On two local
masters no pass reached either: each thread's collect excludes its own
element, the other alone cannot make a quorum of two, and
`cluster-quorum.sh` with `H2_QUORUM_IDLE=40` read 19 passes, every one
`noquorum` (18 with `EINPROGRESS`, the last with `ENOTCONN` at the unmount),
and no idle test (1.0.62).

With a third local element, a slave beside two masters or a third master, a
thread makes its quorum from masters other than its own element and reads a
slot whose master's thread may have flushed a frontend change past it, so
the stale slot was reachable there. That is a `candidate` argued from the code in
the verification record's entry for 1.0.62. The refresh of 1.0.84 removes
the mechanism it rested on for every element a thread flushes; the
third-element shape itself is still unread.

**The frontend writes the slave element too.** A frontend write on the
mounted cluster lands on both elements at once, so a pass whose snapshot
predates one meets its own staleness: a key the frontend wrote is kept as
newer and the pass waits for the next snapshot. A key the frontend deleted
is absent on the slave and present in the snapshot, and the insert arm has
nothing to compare. That last case is closed one level up (`d766bb7`). An
inode whose slave chain is newer than the snapshot's is skipped whole and
put on the rescan set, so a directory the frontend changed after the
snapshot is neither scanned nor refilled. The insert arm of
`hammer2_sync_slaves()` counts the residue as `syncsnap: reinsert` lines,
which the harness reads as `reinserts`, 0 wanted.

It was 0 in each of the 17 klogs kept since the print landed at `1066eb2`.
In the eight default-shape runs since the mutation phase landed at
`36ee77c`, that phase drove ten deletions and ten writes into an open pass.
The crash shape stops before that phase. The live-pass control drives it
through a live pass, which the print does not count, since it fires only on
a snapshot pass.

**A copy knows which master it was made from.** A pass compares transaction
ids, and an id is one volume's counter.

A master made anew on another disk under a lost one's cluster id starts its
counter low, so one of its blocks can carry the id the lost one's block had;
the pass then kept the lost one's block and read as verified, with no line
in the log. The mark against that is the birth time of the master's root,
which no two masters share.

The pass's snapshot takes it from its source, and the SLAVE keeps the one of
the master it was last verified against as the birth time of its own root,
which nothing else reads on a copy and which costs no change of the format.
Where the two differ, round 1 compares by content: it takes the path a
demotion's first pass has, with the cut above every id.

Every leaf of equal id is compared by its check code, a leaf that has none
is copied, an inode whose table the source's cannot take over is made anew,
and nothing is kept as newer or pruned.

The mark is not written by that pass but by the next one that verifies,
after all it copied was flushed, so a pass that was cut off is followed by
another of the kind.

The pass that writes the mark goes by ids over every inode. What the
cluster was given while the first one ran, that one took back from the
SLAVE, since its snapshot lacks it, and the SLAVE's flush can leave the
directory above at the id the master's has, where a pass that trusts ids
would never look again.

Three limits. An element whose cluster has several masters is not held
to it, since each master's root has a birth time of its own over one
tree, and a lease's member goes by the cut its rows record. A copy of a
master on another host is held to it only where that master's build says
that its snapshot carries the mark (`DMSG_HM2_FEEDF_BTIME`). And a write
to the cluster by an older build put the master's birth time on the
copy's root ahead of any compare, so a copy that has been mounted beside
its new master before cannot be told, and neither can a master put back
from an older image of itself. A root's birth time stays its element's
own now, as its type and its ids do.

Every copy made by an older build takes one such pass, which reads the
metadata of both sides and writes what differs. Its log line is
`syncsnap: clindex N was not copied from this master: compared by content`.

## The walks a one-file pass repeats (design, 1.0.63)

A snapshot pass for one changed file costs three walks of the PFS root's
whole inode index, measured at 100,000 and 1,000,000 files (1.0.60) and
split into feed and merge at 100,000 (1.0.63). Each root scan feeds every
chain of the root into the FIFO inside the XOP start and then merges, 0.76
to 0.89 s a scan there and about 11 s at the million.

The lease's acknowledgment waits on a pass that verifies
(`doc/CLUSTER_PROTOCOL_DESIGN.md`, stage 3.0), so this is the cost the lease
inherits. Neither repeated walk is redundant today, and each is named here
by what it does.

The design builds on the scan as it is, including five defects found while
it was audited and recorded as candidates in the verification record
(1.0.64). The kept-absent arm passes over a source key, a pass with the
whole rescan set asked for never ends, the sweep once destroyed keys the
first round had just inserted, a pass verifies with its root's stamp failed
or skipped, and a read-only remount leaves dirty mappings to be written
after it. Each is fixed or closed by a placed reading before this design's
code, and the preconditions below keep the design clear of each meanwhile.
Three are fixed at 1.0.65, each read against its unfixed control: the
kept-absent arm advances the local cursor alone, a pass asked to compare
every inode defers each root key once, and a failed stamp fails the pass, as
does a stamp or a scan's entry that finds no slave element, which is read
from the code and not driven. The kept-absent skip is the candidate cause of
the third, read on another key of the same parent, and the read-only
remount's is refuted on its path, the remount calling `sync_filesystem()`
since.

**Two parts.** 1a replaces the root rescan after the drain and needs
no condition on other writers, since the carried second round stays as
its backstop. 1b narrows the second round, and is taken only where the
slave element can have no writer but its own thread by construction.

**1a, the root rescan after the drain.** `hammer2_sync_pass()` scans the
root (`hammer2_synchro.c:1014`), drains the inodes that scan deferred, and
scans the root again until a root scan defers nothing.

That rescan does two jobs. It continues a root scan that stopped at the
deferral cap, which breaks the loop once more than 1000 deferrals are listed
(`:4625-4661`), before either cursor advances. And it stamps the root, since
a scan that deferred returns `EAGAIN` (`:4762-4763`) and the stamp is taken
only by a scan that did not (`:4773`).

**When it can go.** On a snapshot pass whose root scan ended at the end of
both key spaces (`exit` 1; `exit` 2 is the source scan's error,
`:3986-3989`), with nothing failed and `rescan_now` set or not, the second
job is the only one. Every root key the scan found unequal was replaced,
inserted, destroyed or deferred, and every deferred inode was scanned and
stamped by its own call, or left unstamped as newer than the snapshot
(`:3808-3815`, `:3831`), before the drain removed it. A key the scan found
equal is either still equal, and the rescan finds nothing, or a writer
changed it after the scan.

**Where it differs.** Then the two differ: the carried rescan would put back
a key the writer deleted (`:4434-4439`) and keep one it wrote, where 1a
stamps the root over both. The next pass scans the root whatever its tid
(`:2577`), and a change the master also took is in the next snapshot. One
the slave took alone is settled only in part, and the same under both forms.
A key it added is destroyed by the cut rule (`:4183`) once older than the
cut, but a key it rewrote is kept as newer at the key (`:4308-4333`) and at
the inode (`:3808-3816`), with no cut test, until the master writes that key
again. That is carried behavior, which 1a neither causes nor cures.

When round 1 acted on nothing no second round runs (`:2679`), so 1a's
backstop is the next pass and not the second round.

**What replaces it.** The rescan is replaced by the stamp alone: the stamp
block run for the root with no iteration, with the first scan's count of
kept and failed keys passed to the root's rescan note (`:4874`), which a
stamp with no scan would otherwise clear. The carried rescan counts the
root's kept keys a second time, so `list->kept` reads lower under 1a, and
the harness's kept readings move with it.

A scan that stopped at the cap is resumed rather than repeated, from the
lowest key not yet compared on either cursor, since the cap's `break` comes
before both cursors advance and the destroy arm advances the local side
alone. The stamp is taken only when the final segment ends with `exit` 1, or
stops at the cap with neither cursor holding a key, and no segment was
abandoned. Resuming is scoped to snapshot passes: on the live pass, and with
`sync_snapshot` 0, the master moves between the segments, and a resumed
segment would stamp the root with a tid newer than the one the first segment
compared against, so the live pass keeps the carried rescan.

With `rescan_now` set a segment defers each root inode it reaches
(`:4402-4406`); the carried rescan reached the same set from key 0 past a
watermark of the keys it deferred (1.0.65), walking every key below each cap
again, and kept that pass until the record's "A restarted pass resumes its
capped root scan". Expected: two walks a one-file pass where the carried
pass takes three.

**1b, the second verify round.** Before each round the snapshot root is put
on the rescan set (`:2577`), and the rounds end at one that acts on nothing
(`:2679-2680`). That round, if it also kept no key the snapshot lacks, is
what "verified" means (`:2736-2737`), and on it the target, the slave's last
known-good copy, is deleted unless that round was pruned (N8d, below). A
one-file pass acts in round 1 and pays a whole round 2 to show it is done
(1.0.63, acted 2 then 0). The narrowed round compares again only the root
keys round 1 replaced, inserted, destroyed or deferred, held in a set of
fixed size. What it catches that round 1's own counts cannot was an inode
stamp whose error the stamp block discarded (`nerror`, `:4833`), caught by
that inode's root key comparing unequal again; a failed root stamp no round
caught. Since 1.0.65 a failed stamp fails the pass (`:4845-4848`), so the
narrowed round need not catch it. The narrowed round equals the carried one
when all of these hold, and the carried round runs otherwise:

- round 1's root scan ended with `exit` 1, every segment of it, and the
  pass did not end on a failed key (`:1102-1106`);
- `rescan_now` and `rescan_all` are clear, since with either set the
  carried round compares every inode (`:274-275`);
- the set of acted keys, 64 a round (`HAMMER2_SYNC_NARROW_MAX`), did not
  overflow and holds at least one key;
- the rescan set holds nothing but the snapshot root the rounds put
  there, since an inode it names is one the carried round scans whatever
  its tid; this condition was added when 1b was built and asks more than
  the argument below needs;
- a remote element is registered on the PFS when the pass starts and
  again when round 2 is chosen, a per-PFS count of slot detaches,
  raised in `hammer2_remote_detach()` (`hammer2_remote.c:7058`), the
  one function that clears a slot, reads the same at both, and
  `HAMMER2_CTL_NOROGATE` is off.

The count is read a third time at the verdict (`hammer2_synchro.c:2749-2755`). If it moved
since the pass began, a narrowed round that acted on nothing does
not verify: the pass ends `detached`, a print of its own beside
`newer` and `interrupted` (`hammer2_synchro.c:3012-3040`), so a harness does not read it
as a pass that ran out of rounds, the target stands, and the next pass
decides afresh. As built the choice of each round is printed under
`hammer2_debug` 0x8000, `syncsnap: narrowed` with its key count or
`syncsnap: carried round` with the first condition that failed. A narrowed round that acted is followed by a round
narrowed to the keys it replaced, inserted, destroyed or deferred, with
the conditions read again when it is chosen, within the carried limit
of three rounds (`hammer2_synchro.c:1211`).

A narrowed round makes one root call per key, and only its first passes
the root's tid gate by the rescan set: that call takes the root off the
set, and round 1 has already stamped the slave root with the snapshot's
tid. Each later call, and a 1a segment resumed in a round after the
first, which meets the same gate, is let through as going on with the
round's walk (`list->root_cont`, `hammer2_synchro.c:3781-3783`). As first
built the later calls returned at the gate unscanned, so a round of two
or more keys compared only its first; every narrowed round the fleet had
read named one key, so nothing failed, and the review that read the code
found it. A narrowed call is bounded to its key on both cursors, and the
slave cursor is held to that bound after every arm
(`hammer2_synchro.c:3977-3981`), since `hammer2_sync_destroy()`
repositions to `HAMMER2_KEY_MAX` and the sweep would otherwise destroy
the slave keys past the one it was given.

The last is C_N, the condition that nothing but this thread writes a root
key of the slave element between the rounds, made structural rather than
detected. While a remote element is registered no frontend can write the
PFS: a read-write mount and a read-write remount are refused
(`hammer2_vfsops.c:3072-3079`, `:4926`), and a lease member's, which are
not, detach every remote element before the PFS turns read-write
(`hammer2_remote.c:6681`), and the vnode operations refuse a write on a
read-only PFS (`hammer2_vnops.c:697`, `:888`, `:2959`). The registration
itself refuses a PFS mounted read-write (`hammer2_remote.c:6947-6951`).

A mapping a read-write mount dirtied before a read-only remount leaves no
gap: the write fault stamps the inode through `->update_time`, which queues
it (`hammer2_vnops.c:5626`), so the remount's sync walks it, and since
1.0.65 the remount also syncs the filesystem first (`hammer2_vfsops.c:4892`,
since 1.0.153 through `hammer2_sync_filesystem()`, the same steps without
the lease's wait), as ext4 does on that transition. The fifth candidate is
refuted on its path, with its probe kept in `script/test-enospc.sh`.

A slot can also be detached while the link stays up, when the peer's span
goes, and the pass's reads of its source snapshot continue
(`hammer2_remote.c:7799-7817`); the read-write gates open while it is
detached and the slot can be registered again later, which is why the
condition reads the detach count and not two samples of the slot. Another
element's sync thread reaches only chains of its own element, each found by
its `clindex` (`hammer2_synchro.c:341`, `:3723`, `:3916`), and the pass's
own snapshot, other threads' syncs and the remote server's snapshot commands
(`hammer2_remote.c:192-194`) touch the slave's root chain (`:1121`,
`hammer2_ioctl.c:1449-1454`) and no root key.

Under these a key round 1 found equal is still equal. The source is the
snapshot, and the thread's round-1 writes touch the keys it acted on and the
indirect blocks and root above them. A move of a key between indirect
blocks keeps the leaf's bref, its `modify_tid` included (the collapse,
`hammer2_chain.c:5241-5242`; an indirect block's creation, by its rename and
the deletion ahead of it, `:4925`; the reconnect of an existing chain,
`:4039-4040`), so a root scan's comparison of a leaf reads the same. This is
the lease's replica, which mounts for the pass alone; locally the condition
is never met, and the local shapes keep the carried round unless the debug
build's `sync_assert_cn` asserts it.

Three questions stayed open for 1b's code step, recorded here as constraints
rather than settled.

**Writes during a pass.** The first, whether any write reaches the slave
element while its only master's slot is detached, is read: it does. A detach
keeps `pfs_nmasters`, so on a PFS that holds no lease term every collect
fails `ENOTCONN` (`hammer2_cluster.c:400-401`) and a create fails at its
lookup, but the gates open, and a change to an inode the mount already holds
needs no lookup: `hammer2_inode_chain_sync()` starts its modifying XOP on
every element before its collect fails (`hammer2_inode.c:2726-2728`).

Under `H2_WIRE_SILENCE=1 H2_WIRE_DETACHWRITE=1` in `script/cluster-wire.sh`
(`wire-run-20261028-164316`), after the keepalive detached the master's
element, B's `CL` remounted read-write, a `chmod` of its root returned 0 and
moved the root's mode on B's media from 755 to 700, and to 711 in emergency
mode, with two inode syncs reported failed; a create failed not connected
and left no entry. So the detach count is needed, and the narrowing's
control can fail. The chmod's success with its sync failed is the carried
`XXX return error somehow?` of that function, upstream's.

**The snapshot's name.** Over the wire the source snapshot is taken on the
peer by the peer's server (`hammer2_remote.c:1121`) and is a PFS a mount
there could write. The refusal is built by name rather than by the server's
list of the snapshots it holds: a PFS whose name carries the pass's suffix,
`<pfs>.h2sync-src`, is refused any mount (`hammer2_remote_is_source()`,
`hammer2_remote.c:7521`, tested at `hammer2_vfsops.c:3088` under
`hammer2_mntlk`). The name covers the local pass's own source, which 1a's
resume and 1b's narrowing also take as immutable, and a crash's leftover,
which the next pass deletes by that name; a list would cover only a peer's,
is kept per connection while a mount names a PFS, and is edited under its
own lock.

A read-only mount is refused too, since any mount holds the PFS against the
delete by name that begins every later pass (`EBUSY`,
`hammer2_ioctl.c:1046-1050`): the local pass then skips its pass, printing
only under bit 0x8000, and the server answers the peer's snapshot `EIO`, so
one read-only mount would stop the slave's passes. With no mount of a source
there is no remount to refuse; an element of the suffix's name can still
join a mounted PFS by `pfs-create` with that PFS's cluster id, a name
collision rather than a pass's source, which takes a fresh cluster id
(`hammer2_ioctl.c:1615`).

The suffix's name is still reserved: an element named `<pfs>.h2sync-src` on
the master's device is what that PFS's pass deletes by name at its start, so
while it is mounted every pass stops as under a read-only mount, and
unmounted it is deleted. The `.h2sync-tgt` target is not gated: a pass
deletes and retakes it and never reads it as a source. And whether `hammer2
pfs-delete` of the slave element through the device's super-root
(`hammer2_ioctl.c:1103`) stops the thread before it writes is read from the
code.

**How it is tested.** The local rate runs cannot reach 1b under its own
condition, so they read it through a `HAMMER2_LOCKDEBUG`-only parameter that
asserts C_N, set only by `cluster-sync.sh`'s tree arm, which keeps the
cluster PFS unmounted for the timed passes; both arms of that comparison are
then `HAMMER2_LOCKDEBUG` builds, unlike the 1.0.60 and 1.0.63 runs. The wire
runs read 1b under the real condition. `sync_walks` is read once at the
pass's start, since the parameter can change while a pass runs.

This is branch N. Branch K, a narrowed verification that keeps the
target with a full round every K passes, needs no proof but leaves an
acknowledging pass paying the full round, no saving for the lease.

**The idle stamp pass stays.** After a verified pass the next cadence can
find the master idle and run the live pass as the idle stamp
(`hammer2_synchro.c:2132-2141`).

A shortcut taking the root's stamp without that walk was weighed and
dropped: of 336 idle stamps in the logs kept since 2026-10-20, 23 deferred
or acted, 17 of them after a pass that verified while keeping keys, which
"verified" allowed for any kept key until 1.0.130. A pass that kept a key
the snapshot lacks no longer verifies (`hammer2_synchro.c:2736-2737`), and
one that kept a key as newer still does, since a slave inode can read newer
by its own flush's raise over a master inode that lags its children. On
`fixtures/wire-run-20261026-151912-b.klog`, over the wire with read-write
mounts refused, an idle stamp at 255.684 s replaced one key and deferred and
scanned inode 0x534.

The stamp pass is what settles those keys, and nothing would revisit them
once the root's stamp equaled the master's (`hammer2_synchro.c:2129-2130`).
A lease replica runs no live pass, the idle stamp included
(`doc/LEASE_PROTOCOL_DESIGN.md`, section 11, I2), since its source writes
throughout the holder's term.

**Readings and controls.** With 1a and 1b a one-file snapshot pass is one
root walk plus the acted keys where the carried pass is three. That was
expected to take a third of its time read in the same boot and build, about
11 s at the million on 1.0.60's per-walk time and still above the 5.12 s
cadence, so lever 2 is expected to follow.

1a is built at 1.0.67 (`doc/history/verification-record.md`, "The root
rescan replaced on a snapshot pass"):

| change | with 1a | the carried pass |
|---|---|---|
| one file, or one in each of 100 directories | two walks | three |
| a file removed or moved | one walk | two |
| 4000 files | one walk in four segments, three of them resumed | five scans from key 0 in its first round |
| one file of a million, `h2release-7.3`, one boot | 19.9 s | 29.5 s |

1b is built at 1.0.68 (`doc/history/verification-record.md`, "The second
verify round narrowed"). With C_N asserted, a one-file change's second round
scanned its one key and an eight-file change's its eight, 2 iterations each
against the root walk's 10,103: one walk from key 0 where the carried pass
makes three. A change past the key set kept the carried round.


The walks are counted from the scan itself: iterations summed per pass
against the root's key count, since a resumed segment prints its own
`START_SCAN`. The new behavior sits behind `sync_walks` (1 the design, 0 the
carried), and the comparison is made within one boot, the same tree read
under each setting in turn, since times on a loaded host do not compare
across runs.

A fake pass is a narrowed or stamp-only pass that verifies a slave which
differs from its snapshot; the fingerprints at the end of every arm catch
it, and each control is placed where its change executes:

- the resume, in an arm that changes 4000 inodes, more than the 1001
  deferrals a capped segment takes (`hammer2_synchro.c:4625`) times the
  three verify rounds (`:1211`), so the cap fires in every round. The
  control is a scratch build that drops both the resume and 1a's end-reached
  test, so the stamp is taken after a capped segment. Each round after the
  first must then act again on the keys past the break, which the round's
  own `acted` count reads without a fingerprint, and the pass must end
  unverified where the design's verifies in two rounds (read on a scratch
  build of `876ed99` in 1.0.67's record, acted 2002 in each of three rounds,
  then unverified);
- the narrowing, placed by the reading above, which found that a write can
  reach the slave with the master's slot detached.

  As built it is local: the debug build's `sync_narrow_alter` makes the
  first narrowed round of a change do what a detach and a write through the
  gates it opens would do, raising the PFS's detach count and destroying one
  slave inode outside the round's keys under a transaction of its own
  (`H2_NARROW_ALTER` in `script/cluster-sync.sh`). With the verdict's
  reading of the count the pass must end `detached`; with that one line
  removed in a scratch build it must verify a slave one inode short of its
  master, counted inside `CL`'s own block of `hammer2 -v show`, and the next
  change's pass, which compares every root key, puts it back.

  The design's wire form, a hold point between the rounds at which the
  harness deletes the peer's span with the link up and writes through the
  opened gate, is not built. `H2_WIRE_CUT=withdraw` deletes the peer's span
  with its link left up, but at the close of a `scanall` call and not at a
  hold between the rounds. Linux has no single-element `local` mount to
  write the slave alone from a local cluster (`hammer2_vfsops.c:2217`).
  `DEFER(3.2.7, the first increment where an acknowledgment rests on a
  narrowed pass)`: until then the local control reads the verdict's count on
  the path the wire form would reach, and 1.0.70 read the walks of both
  levers on the wire without it;
- the resume on the live pass, allowed in a scratch build under
  `sync_snapshot=0`, with a hook writing the master alone below the
  break key during the drain and forcing a master flush before the
  resumed segment: the slave must stay unequal after the next pass.
  A scratch build of `876ed99` was read for 1.0.67's record without
  the hook, which is not built. It removed the scope test and also set
  the list's walks on the live branch, which `sync_snapshot` 0 never
  does: its live passes took 3 stamps alone and resumed 20 segments in
  one run, where the design's took none. That shows a live pass takes
  1a once the list's walks is set and the scope test is gone. The
  shipped exposure is a live pass inside a snapshot thread, the idle
  stamp among them, which inherits the list's walks from the snapshot
  pass before it; no run has driven one to defer, and the miss the scope
  prevents is not read.

## Skipping unchanged subtrees (design, 3.0b.2)

**Status: amended and audited to SIGN-OFF on 2026-11-01.** The tree carries:

- the capture (the amendment's items 1 and 3, in `hammer2_pfs_snapshot()`);
- the adoption (item 2) and the pass's `syncsnap: prune` line;
- the attachment instance (item 4, `pfs_attach[]`);
- item 5's shape;
- the remote veto and the wire record (item 6, N8c);
- the skip with its scope counter (items 7 and 8);
- item 10's controls as `sync_veto_hook`;
- the kept target with its audit and detection line (N8d, "Backstops and S5"
  below).

All of it is behind the parameter `sync_prune`, which is 0 by default and
declared unsafe, so setting it taints the kernel. A lease replica prunes
whatever it reads, the lease barring the replica's frontend (1.0.163).

The audit's interval `sync_prune_k` is ruled at 12, its default, on the held
space read under a rewriting load at K 4, 12 and 48 (1.0.162). Under
`HAMMER2_LOCKDEBUG` alone an instrument prints what the capture read on each
snapshot (`hammer2_snap_gen()`, `hammer2_snap_queues()`,
`hammer2_ioctl.c:1188, 1228`). The plan review of 2026-11-01 (five rounds)
found the residue veto unsound as the design of 2026-10-30 wrote it:
`hammer2_pfs_snapshot()` itself calls `hammer2_inode_modify()` on the source
PFS root inside the window (`hammer2_ioctl.c:1449`), which queues that root
on the PFS's sideq (`hammer2_inode.c:2646-2647`), so the queue leg read
after the copy would veto every pass. The failure is closed (nothing would
prune), not a wrong prune.

The same review asked for the generation to be bound to the attachment
instance, since a master restored from an older image can move it backwards,
for the capturing caller to be named, and for the remote veto and the
harness shape that can produce a pruned pass to be stated. The instrument,
read on `cluster-sync.sh`'s default shape at `5e125ed` (27 snapshot calls),
confirmed the queue leg's failure and found the counter leg's the same. The
source root goes from neither queue to the sideq on every call, and the
module-wide dirty count rises by 2 or 3 across the copy on every call
outside the backlog window, the snapshot root's create and modify under the
super-root.

The amendment below settles both legs and the review's other points, and
replaces the paragraphs of 2026-10-30 where they disagree. It was reviewed
seven times before any of its code was written, the last time with no
finding.

**The amendment of 2026-11-01.** Each item says which text of
2026-10-30 it replaces, or that it adds what that text left out.

1. *Where the legs are read, and what they read.* Replaces "reads both legs
   after the snapshot copy" and the delta across the window. Every leg is
   read once, at the cut: after the PFS sync returns and before
   `hammer2_trans_sub()` (`hammer2_ioctl.c:1441`), the point the instrument
   reads as `trans` (`:1437`), with the source root's inode not yet locked
   (`:1444`).

   A pass is pruned-eligible only if, at that point, both of the source
   PFS's queues are empty, `hammer2_count_chain_modified` is 0, the source
   device has never failed a flush since its mount (the latch below), and
   the blockset the copy will take, `pmp->pfs_iroot_blocksets[clindex]`
   (`:1637`), equals the source element's root chain's own blockset, both
   read inside the root chain's lock. That is the lock the flush holds when
   it refreshes the slot (`hammer2_flush.c:1630-1636`). Since that flush
   writes the slot only under `FSSYNC`, an `fsync` of the PFS root directory
   (`hammer2_vnops.c:2849`) no longer refreshes it between the cut and the
   copy, and the sync whose final flush does cannot open its flush
   transaction until the snapshot closes its own. Before that change such an
   `fsync` could, and the copy then held entries whose inodes were not
   written (the verification record, "A root fsync moved the slot a snapshot
   copies").

   These are absolute readings, not deltas. The body's own work all follows
   the cut (the source root's `hammer2_inode_modify()` at
   `hammer2_ioctl.c:1449`, which touches no chain, and the snapshot root's
   create at `:1548`), so no leg can see it and no excuse for the body is
   needed. On the source calls of the run above the count read 0 at this
   point on all 8 calls outside the backlog window and 362 to 687 on the 7
   inside it, which veto.

   Why the window after the cut needs no leg: the generation is read
   equal at the cut and after the copy, so every chain modified in
   between is stamped `G + 1` (`hammer2_chain.c:2154`), above the
   generation `G` the pass may adopt, and every ancestor a later flush
   restamps for it is stamped at that flush's generation plus one,
   higher still. Such a chain cannot fall inside a later pass's pruned
   range whether or not this snapshot holds it, and a frontend
   `setattr` on the source root inside the window need not veto. What
   can fall inside one is a chain stamped at or below `G` whose content
   this snapshot lacks, modified before the cut and not carried into
   the copied blockset. There are four ways to be there, one per leg:
   - still `MODIFIED`: the count sees it (incremented where the flag
     is first set, `hammer2_chain.c:1814`, which a modify and the
     volume chain's mark both reach; decremented as the flush writes
     the chain, `hammer2_flush.c:867`). Two paths leave a chain changed with
     `MODIFIED` clear and `UPDATE` set: the dedup branch
     (`hammer2_chain.c:2085-2088`) and a rename into a new parent
     (`:4039-4040`, described at `hammer2_flush.c:1070-1072`). Both run
     under an inode the frontend has queued, which the queue leg sees.
     That rests on a premise: every modify below an inode queues that
     inode. The port's dirty-folio fix made it hold for the write path
     (`hammer2_writepages()` queues the inode), and `storm.sh` checks it;
     a path that modifies under an unqueued inode breaks this way and
     not the count's.
   - its inode still queued, including after an `fsync`, which leaves
     the inode on the sideq for the syncer (`hammer2_vnops.c:2754-2756`):
     the queues see it.
   - written, `MODIFIED` cleared, with the parent's update failed: a parent
     modify that fails in the flush sets `UPDATE` on the child again and
     skips the update (`hammer2_flush.c:1168-1178`), and nothing re-flags
     the path, since the sync's second stage clears `ONFLUSH` on its way
     down (`:707`) and stops at inode boundaries without re-flagging
     (`:670-685`). The chain then waits until its inode is next dirtied,
     while later syncs move the generation past its stamp, and the sync
     still returns 0, unconditionally (`hammer2_vfsops.c:6372`), its errors
     going only to `hammer2_sync_error()` (`:5899-5912`). The latch sees it:
     any `hammer2_flush()` that ends with an error for a chain of a device
     sets a flag in that device's `hammer2_dev_t`, set inside
     `hammer2_flush()` itself, since the lastdrop caller discards its return
     (`hammer2_chain.c:887`), and zeroed only when the structure is
     allocated at the device's mount.

     It is not tied to item 4's attachment instance: every snapshot
     registers its PFS through the same join (`hammer2_ioctl.c:1796` calls
     `hammer2_pfsalloc()`), so an attachment value moves on every pass,
     while the stranded chain lives as long as the device structure. After a
     flush failure, ENOSPC among them, lever 2 is off on that device until
     it is mounted again. That is availability, not correctness; a reading
     of `UPDATE`-pending chains by count would be finer and is not built.
   - flushed, but the copied blockset stale: the copy takes the cached slot,
     which is refreshed when the root's inode flush finds a flush flag on
     the root chain (`hammer2_flush.c:1601-1641`) and, since 1.0.84, when
     the thread's own flush of the element succeeds. A stale slot was a
     recorded candidate (the 1.0.62 idle-test entry, "The idle test on two
     masters") and was read on the wire's second target before that fix. The
     equality leg sees one. The paragraph of this item's first draft that
     claimed the volume flush reaches every flagged path, and proposed the
     root chain's `ONFLUSH` as a third reading, was wrong on both counts:
     the volume recursion skips mounted PFS roots
     (`hammer2_flush.c:641-669`), the FREEMAP arm moves the generation too
     (`:919`), and a mounted PFS's sync clears the path it walks
     (`hammer2_synchro.c:757-763`). It is withdrawn.

2. *Adoption.* Replaces "adopted beside that arm", which left the vetoed
   pass unstated. A pass adopts its candidate (`last_gen` takes it) only in
   the verified arm (`hammer2_synchro.c:2861`), and only when the candidate
   is valid: the two reads at each point agreed, the two points agreed, and
   every leg of item 1 was clear.

   A pass with an invalid candidate may still verify, unpruned, and keeps
   the `last_gen` it had: snapshot N-1's verification covered every chain
   stamped below that older generation, and nothing in pass N changed that.
   A pass that fails verification also keeps it.

   A narrowed pass that verifies adopts as the item says: its first round
   compared every subtree changed since the last generation, and its
   narrowed rounds stand on C_N held with no detach to the verdict, which
   its verdict, level and acknowledgment already rest on. From N8a.2 to
   1.0.162 it adopted nothing, stricter than this item, on the reading that
   a full round's generation would always follow; on a remote slave, whose
   small passes narrow, none did, and a lease replica with `sync_walks` 1
   never pruned.

3. *Which caller captures.* Adds what the 2026-10-30 text left out.
   `hammer2_pfs_snapshot()` has four callers: the user ioctl
   (`hammer2_ioctl.c:1177`), the server for a remote slave
   (`hammer2_remote.c:1121`), and the thread's source and target calls
   (`hammer2_synchro.c:2274, 2395`). It gains an out-parameter beside
   `mtidp` for the candidate and its validity; the ioctl and the target
   call pass NULL and capture nothing, so a target call, which reads
   the slave device's own unrelated generation (0x12 to 0x44 against
   the source's 0x14 to 0x5d in the run above), cannot overwrite the
   master's candidate. A source behind a connection is asked by
   `hammer2_remote_snapshot_take()`, which
   carries the same out-parameter and fills it from the closing frame
   (item 6).

4. *The attachment instance.* Replaces "reset whenever the source element
   changes". A module-wide 64-bit counter is drawn once for every element a
   PFS gains: at the local join (`pmp->pfs_hmps[j] = chain->hmp`,
   `hammer2_vfsops.c:1463`) and at a remote registration
   (`hammer2_remote.c:7016`), into a per-slot field beside `pfs_hmps[]`.

   The candidate records the source slot's and the slave slot's values;
   `last_gen` is used only while both slots still carry them, and is zeroed
   otherwise, as it is at thread start (beside `thr->snap_cut = 0`,
   `hammer2_synchro.c:3173`). A volume cannot be replaced under a mounted
   device, so an older image swapped in for either element, flushed past
   `last_gen` or not, arrives through a detach (`hammer2_vfsops.c:2000`,
   `hammer2_remote.c:7076`) and a new join, and a new value. A field every
   attach initializes alike, or the `hmp` pointer, which a later allocation
   can reuse, would match across that detach.

   The below-`last_gen` test is kept as a second guard. The slave's slot is
   bound too, since a slave element replaced by an older image holds keys
   inside ranges the thread no longer compares.

5. *The harness shape that produces a pruned pass.* Adds what the 2026-10-30
   text left out.

   The default shape has two pruned-eligible source passes under item 1's
   legs, at 68.2 s and 119.9 s of the instrument's run (a verified snapshot
   pass of the same thread before each, the count 0 at the cut, the source
   root on neither queue before the body's modify and the sideq after the
   copy holding only that root, the body's own). N8a's expected count for
   the default shape is those two, by phase; it rests also on the latch and
   equality legs, which the instrument never read, so a mismatch there is
   read first as a finding about those two legs.

   No shape that times a pass does: the tree arm unmounts both mounts on
   every change and reads that no thread is left
   (`cluster-sync.sh:1584-1585`), so each timed pass is a new thread's first
   pass and item 4 resets it, and a slave element left attached is written
   directly by the frontend (`cluster-sync.sh:2444-2448`), so a pass finds
   nothing to copy. The shape built for the local rates is the plan's
   candidate (i): a `HAMMER2_LOCKDEBUG` knob under which an XOP allocated
   with `HAMMER2_XOP_MODIFYING` skips every element whose `pfs_types[]` is
   `SLAVE` when its element set is built (`hammer2_admin.c:682-742`). There is
   one exception. The PFS root's own inode flush in the sync's second stage,
   the `VOLHDR` call (`hammer2_vfsops.c:6332-6334`), runs on every element
   when the sync is the snapshot body's on the thread
   (`hammer2_ioctl.c:1374`). Without it the target call's sync would leave
   the slave device's volume header unwritten, and that dirt would sit in
   the count at the next cut.

   It does not keep the slave's root slot current by itself: the exempt
   flush refreshes the slot only inside the flush-flag test
   (`hammer2_flush.c:1605-1641`) and finds the root clean after the previous
   pass's `hammer2_sync_flush()`. Since 1.0.84 that flush refreshes the slot
   itself on success, ungated, under the root chain's lock as
   `hammer2_flush.c:1630-1636` does (the paragraph "Two masters" above; the
   wire had read every target after a link's first copied from an older
   slave). What stays lever 2's first increment, under `sync_prune` or the
   knob armed so that with both off every carried path is unchanged, is item
   1's equality test applied to the target call too, for a root the frontend
   dirtied after the pass's flush.

   On a mismatch the target call flushes the slave root chain inside the
   body's own flush transaction, already open at the cut
   (`hammer2_ioctl.c:1414`). It runs `hammer2_sync_setflush()` on the root (static
   in `hammer2_synchro.c` today, so it gains a prototype in `hammer2.h`),
   then `hammer2_flush()` with `FLUSH_TOP`, `FLUSH_ALL` and `FLUSH_FSSYNC`
   under the root chain's lock. It does not call `hammer2_sync_flush()`,
   whose own `HAMMER2_TRANS_ISFLUSH` (`hammer2_synchro.c:855`) would wait on
   the body's for good, since flush transactions on one PFS do not nest
   (`hammer2_flush.c:121-125`). It then refreshes the slot from the root
   after that flush, prints the mismatch, and takes the target from the
   refreshed slot, so the copy is always of a flushed root, never of a root
   the frontend dirtied after the call's sync. It cannot refuse the target:
   the thread runs no pass without one (`hammer2_synchro.c:2387-2389`),
   which would also stop the pass-end flush, the slot's other refresh. The
   ungated refresh of 1.0.84 is that answer to the stale-slot candidate in
   every build; track R item 6's third-element reading stays open.

   The exemption is no wider: the sync's first stage on the thread drains
   the frontend's queued inodes through the insert, destroy, sync and flush
   XOPs (`hammer2_inode.c:2792, 2842, 2682, 2878`;
   `hammer2_vfsops.c:5493-5566`). Run on the slave those would put a
   frontend change's metadata, at the master's transaction id, on a slave
   whose data the knob withheld, an inode the pass would then skip by its
   tid. Under the knob they skip the slave whoever starts them, and the pass
   copies the change, data included. Twenty-one allocation sites carry the
   flag, the strategy write (`hammer2_vnops.c:4652`) among them; the reads,
   lookups and readdirs still run on every element. The shape also reads
   both queues empty at every sync the thread starts while the knob is
   armed, so a stage 1 that found work there is a reading, not an
   assumption.

   The shape has one slave; with two, the thread's election XOP
   (`hammer2_synchro.c:1926`), which excludes only its own index, would meet
   the other, and the knob's effect there is not designed. An inode the
   frontend creates under the knob gets its in-memory cluster from the XOP's
   elements, so its slave index holds no chain. A snapshot pass reaches the
   slave by inode number (`hammer2_sync_slave_chain()`,
   `hammer2_synchro.c:331`) and is not affected, while the live idle stamp
   pass reaches it through the inode (`:3723`) and finds NULL, which the
   ternary at `:3773-3774` reads as nothing to update: a skip, not a
   failure.

   The shape unmounts the cluster PFS before the timed pass, which evicts
   those inodes, and one idle stamp pass after a knob change is read with
   the fingerprints compared. The thread is frozen across the change and the
   unmount, the freeze trigger, its side effects and the timing as the
   plan's N8.0 states them. The wire (candidate (ii)) reads function only.

   As built, two `HAMMER2_LOCKDEBUG` parameters. `sync_slave_nofront`
   leaves a SLAVE element out of a modifying XOP's element set where
   `hammer2_xop_start_except()` builds it; the exemption is a `VOLHDR`
   XOP started by the task that `hammer2_pfs_snapshot()` names in the PFS
   while its `PMPSYNC` sync runs, which is the thread. The target call's
   equality test runs right after the element's root chain is resolved,
   with that chain and the PFS root alone held, as `hammer2_sync_flush()`
   holds them, rather than at the copy, where the super-root's new chain
   and the snapshot's inode are held too; it prints `syncsnap: stale slot
   flushed`. `sync_freeze` takes 1 or 0 and reads back the count of
   threads frozen, every thread of every PFS, under `hammer2_mntlk`.
   `cluster-sync.sh H2_PASS_SHAPE=frozen` is the shape, `H2_NOFRONT=0` its
   control. An XOP whose elements are all SLAVEs runs them under the
   knob anyway, since a strategy write completes its folio only inside
   an element's run and would otherwise stay under writeback.

6. *The remote veto.* Replaces "travels on the snapshot reply's closing
   frame", which named no field. Over the wire the capture and every
   leg run in the master's server call (`hammer2_remote.c:1121`), on the
   master's device. The snapshot reply's closing frame, `dmsg_hm2_feed`
   (`src/sys/sys/dmsg.h:615-629`), whose `tid` already carries the
   snapshot's transaction id (1.0.49), carries the candidate in eight
   bytes taken from `reserved[24]` (now `gen`) and a new flag `DMSG_HM2_FEEDF_GEN`
   in `flags`, set only when the candidate is valid as item 2 defines
   it. A peer that predates the field sends zeroed reserved bytes and
   no flag, since a message is allocated zeroed
   (`hammer2/kern_dmsg.c:1878-1879`),
   so the slave adopts nothing and never prunes; the request needs no
   version for this field. The slave adopts the candidate in its own
   verified arm under item 2, and never one the master's legs refused,
   since a refused one is never sent.

   As built (N8c, held for review): the server's snapshot call now passes a
   capture, so the master's legs run for a peer, and the client clears
   `HAMMER2_SNAPGEN_REMOTE` only for a candidate taken from a clean end. The
   threshold goes back in a second request structure on the scan's `CREATE`
   alone, and the master honors it only as a candidate it sent on that link
   for the same source and attachment (`doc/CLUSTER_PROTOCOL_DESIGN.md`,
   "Lever 2 over the wire"). Four departures from archive c:

   - the range record is an indirect blockref in the existing feed rather
     than a feed type of its own, behind the threshold rather than a
     version;
   - the request is a second structure rather than a grown one, since the
     command encodes the size and a grown `dmsg_hm2_xop` would make every
     request one an older master refuses;
   - the candidate flag is the version;
   - a range record the client refuses ends its call and not the link, as
     every refused feed has since 1.0.58, where archive c had the link end.

   The pass the refusal fails adopts nothing, and the generation the last
   verified pass adopted still bounds what the slave holds, so the next pass
   prunes below it again. Not yet taken: archive c's readings,
   `cluster-wire.sh H2_WIRE_PASS=1` on both kernels with a pruned pass after
   one verified pass, the CUT cells over the frame relay, and the controls
   (a retyped range record refused, a held writer's veto, a cut and redialed
   link). The master records its candidates per device and matches a
   threshold by source cluster id and attachment, so two slaves that are
   elements of one cluster, which share both, could each have the other's
   candidate honored; the shape has one slave, and a second is out of this
   design's scope until a cluster with two remote slaves is built.

7. *The shape of the skip.* Replaces "a lookup flag carrying the prune
   threshold into the carried lookup" in "Where a skip lives".
   `hammer2_chain_lookup()` takes no XOP (`hammer2_chain.c:3280`).

   The scan's XOP carries the threshold, and `hammer2_xop_scanall()` passes
   it to a lookup and a next variant only the scan calls (it iterates with
   both, `hammer2_xops.c:1059, 1092`, and `hammer2_chain_next()` re-enters
   the lookup). These return an indirect block whose `mirror_tid` is below
   the threshold as a range record, the way `LOOKUP_MATCHIND` returns one on
   an exact range (`hammer2_chain.c:3010-3020`), instead of recursing into
   it (`hammer2_chain.c:3246-3267`). The record travels through the feed and
   collect to the slave side, which suppresses its sweep inside the range.
   The clearing line scanall carried goes with the variant: the variant is
   selected by the threshold, not by a lookup flag, and the flag
   `HAMMER2_LOOKUP_PRUNE` is removed with it rather than left defined and
   cleared.

   The carried lookup's body is shared with the variant, so the frontend
   gates and `xfstests.sh` still join N8b's readings.

   As built, `hammer2_chain_lookup_core()` is the carried body with the
   threshold as a seventh argument: `hammer2_chain_lookup()` and
   `hammer2_chain_next()` pass 0, and `hammer2_chain_lookup_prune()` and
   `hammer2_chain_next_prune()` (`hammer2_chain.c:3312`, `:3410`) are the
   variants. The test reads the bref the lookup chose before it locks the
   chain, so a block below the threshold is locked `RESOLVE_NEVER` and its
   data is never read (`:3166`). The same test at the recursion returns it
   with the key after its range (`:3249-3261`), and a chain modified since
   has its `mirror_tid` raised, which the bref comparison after the lock
   catches.

   The slave side's arm (`hammer2_synchro.c:4255`) takes a record as the
   merge's focus. A slave key below it has taken the carried arms; a key
   inside it moves the slave cursor past the range in one lookup (`:4678`),
   so nothing there is compared, replaced or swept; a key past it, or none,
   moves the source on.

   A slave chain that overlaps a record without lying inside it ends the
   scan failed: two trees holding the same keys cannot produce one, since a
   leaf's range is smaller than any indirect block's. `sync_prune`
   (`hammer2_vfsops.c:237`) sets the threshold to the thread's last verified
   generation on an eligible pass only. The skip's relookup
   (`hammer2_synchro.c:4685`) writes `serror` and nothing reads it, as with
   the carried `hammer2_chain_next()` beside it (`:4671`, under upstream's
   `XXX serror / merror rollup` at `:3468`). A slave lookup error reads as
   the slave's scan ending, and the source's remaining keys go to the insert
   arm. Since 1.0.182 the insert reads the error of its own lookup, fails
   the key, and the pass does not verify; before, it created the key under
   the block it could not read.

8. *Scope, cited.* Replaces the uncited "Scope" paragraph's assertion. The
   threshold is set only on the snapshot pass's source scan, where `snap` is
   true (`hammer2_synchro.c:3653`, the scan's inode belonging to the
   snapshot PFS rather than the thread's), never on the live pass nor on the
   idle stamp pass, which is a live pass inside a snapshot thread
   (`:2106-2141`).

   A count of `syncsnap: prune` lines cannot carry the assertion, since only
   a snapshot pass prints one and it reads 0 under `H2_SYNC_SNAPSHOT=0`
   whatever the code does. The variant counts every range record it returns
   in a module-wide counter, printed by every pass, live and idle stamp
   passes included, beside the pass's kind; the assertion is that counter
   unmoved across every live pass of every run and across the whole of an
   `H2_SYNC_SNAPSHOT=0` run. Its positive control is the same build's pruned
   arm of N8b, which must move it; a counter that no path increments reads 0
   in both, which is the fake pass this control exists to expose.

   As built, the counter is `hammer2_prune_ranges`
   (`hammer2_chain.c:3309`), the threshold is set at
   `hammer2_synchro.c:3879`, and every `hammer2_sync_pass()` prints
   `syncsnap: ranges clindex N live|snapshot fed F skipped S total T`
   (`:1163`), `fed` being the counter's move while it ran.
   `cluster-sync.sh` reads it on every run: no live line may be fed, and
   without `sync_prune` or without the snapshot pass no line may be fed
   and no pass may print `syncsnap: pruning`. The counter is
   module-wide, so a pass's `fed` is every range record returned while
   it ran, its own or a concurrent pass's on another PFS. The harness's
   shapes never run two passes at once (a lone PFS's thread passes in
   phase 1 only, and every later pass is the cluster's slave thread), so
   a live line it reads fed is the skip leaking; a shape that runs passes
   concurrently reads the line per thread before judging it.

9. *Copy-on-write and EMERG.* Answers the review finding that the proof
   leaned on immutability without saying so. It does not: soundness
   rests on the stamp. An emergency-mode modify that cannot allocate
   reuses the block in place (`hammer2_chain.c:2111-2115`; the
   snapshot warning is at `:2107-2109`), and the in-place paths of
   `:1967-1992` are guarded by `pfs_lsnap_tid`, but every successful
   modify, in place or not, stamps the live chain (`:2154`) and sets
   `UPDATE`, so the next pass reads the changed range unpruned. A pass
   never reads a range it skipped, so an in-place change there cannot
   affect the pass that skipped it. What EMERG corrupts is the source
   device's snapshots themselves, with or without lever 2 (the kept
   target is a snapshot of the slave, on the slave's device); it is not
   excluded here.

10. *Controls under the cut-point reading.* Replaces the two
    `HAMMER2_LOCKDEBUG` controls of 2026-10-30, which the plan's N8a
    and N8c also name. Each is a hook of its own under
    `HAMMER2_LOCKDEBUG`, armed for one pass, and each vetoed pass prints
    unpruned with its leg.
    - The writer held between `hammer2_trans_sub()` and
      `hammer2_chain_modify()` across the snapshot, held before its
      `hammer2_inode_modify()` so that its inode is on no queue when the
      sync returns: it modifies after the cut, is stamped `G + 1`, moves
      no leg, and stays as a negative control reading eligible, a later
      pass still copying its key. Held after `hammer2_inode_modify()`
      instead, its inode is on the sideq at the cut and the queue leg
      must fire.
    - Queue leg: an inode put back on the sideq after the sync returns
      and before the cut.
    - Count leg: one source chain modified directly before the sync
      under an inode on no queue, so the sync leaves it `MODIFIED`; the
      hook flushes that chain after the vetoed pass, since no stage 2
      would reach it (`hammer2_flush.c:670-685`), and the next pass must
      then be eligible and still copy the key.
    - Latch: a flush error forced on the source device, after which
      every pass reads the latch until the device is mounted again.
    - Equality leg: the root slot overwritten with the blockset the
      previous pass copied, before the cut, which the leg must refuse.

    As built, one `HAMMER2_LOCKDEBUG` parameter, `sync_veto_hook`, takes
    the hooks as values 1 to 7 (`HAMMER2_VETO_HOOK_*`), and
    `cluster-sync.sh H2_VETO_HOOK=n` arms one. The writer is a create
    held in `hammer2_inode_create_normal()`, before or after its new
    inode's modify. The queue hook puts the PFS root back on the sideq
    after the sync rather than a frontend inode; the count hook modifies
    the device's volume chain, which no inode's flush reaches; the slot
    is overwritten at the copy, where the leg reads it, and put back
    under the same spin. A seventh value draws the source slot's
    attachment instance again, as a detach and a join would without the
    device changing, which drives item 4's guard: no shape in the tree
    reaches it with a generation standing. The writer held after its
    modify does not fire the queue leg, against the first bullet: the
    pass that began during the hold waited in the snapshot's sync on the
    held inode, 16.4 s, flushed it, and read 0000 at a cut 10 ms after
    the hold ended (2026-12-05, `h2debug-7.3tls`). A writer can stall a
    pass for as long as it holds its new inode; it cannot make a cut
    miss its change.

The other paragraphs of this section are the design of 2026-10-30,
corrected where an item above names them.

A snapshot pass that can acknowledge still walks the whole root index once a
round even when one file changed. Lever 2 prunes subtrees the last verified
snapshot already compared, keyed on `mirror_tid` rather than the cut. The
cut is the snapshot flush transaction's id, taken right after the PFS sync
(`hammer2_ioctl.c:1365-1441`). A writer that took its tid before cut N
can land in snapshot N+1 under blocks whose propagated `modify_tid` sits
below cut N, with no fixed slack bounding a stalled writer
(`hammer2_flush.c:137-140`, `hammer2.h:1394-1403`,
`hammer2_chain.c:3010-3020, 3246-3267, 4034-4041, 4648-4659, 5237-5242`).
`mirror_tid` is stamped at every modify from the device's flush generation
(`hammer2_chain.c:2154`) and is monotone per device (design document, lines
299, 302-306, 332-335, 386-387).

**The prune predicate and its proof.** The pass records a per-thread
last-verified generation, sampled as a candidate around the snapshot and
adopted only in the verified arm. `hammer2_synchro.c:2736-2737` computes
`verified`, `:2756` sets the next pass's cut, and `:2799-3004` is the
verified arm, the target's delete first, with the adoption beside it.
`thr->snap_cut` cannot serve, because `:2756` runs on every pass, verified
or not.

Which pass adopts, and on what candidate, is the amendment's item 2. The
generation is zeroed at thread start (beside `:3173`) and bound to the
source's and the slave's attachment instances (item 4). Under the lease a
term or holder change is another device and counter.

**Where the candidate is read.** From `voldata.mirror_tid`, at two points
inside the shared snapshot helper `hammer2_pfs_snapshot()`
(`hammer2_ioctl.c:1282`), past its early returns: after the pre-snapshot PFS
sync returns, before `hammer2_trans_sub()` takes the cut (`:1374-1441`), and
after the snapshot copy before its flush transaction closes. A pass prunes
only when both read equal.

No read sits before the PFS sync, because that sync can itself move the
generation: `hammer2_vfs_sync_pmp()` stage 2 flushes with `VOLHDR`
(`hammer2_vfsops.c:6219-6334`), whose volume-root pass flushes fchain and
vchain when flagged (`hammer2_flush.c:1711-1737`), executing the
FREEMAP/VOLUME bump arms (`:919`, `:946-948`). So the candidate is the
post-sync generation, and any inequality across the snapshot window proper,
from whatever flusher, runs that pass unpruned. The check fails closed. Its
cost is availability (one unpruned pass per syncer volume flush in-window),
not correctness.

Each read takes the voldata lock (`hammer2_voldata_lock()`,
`hammer2_vfsops.c:1130`, declared at `hammer2.h:2574`) and is done twice
requiring equal. The FREEMAP bump runs outside that lock (taken only in the
VOLUME arm, `hammer2_flush.c:935`), so the reads rest on the counter's
monotonicity and double-read equality, not on exclusion.

**Why it is sound.** A subtree prunes only when its root's `mirror_tid` is
strictly below the adopted generation. Soundness rests on one claim: any
chain modified after the last verified snapshot's comparison carries a
`mirror_tid` above its generation. The stamp is `voldata.mirror_tid + 1`
read at modify time (`hammer2_chain.c:2154`), and `voldata.mirror_tid` moves
only at the volume flush, monotone nondecreasing. So a later modify stamps
strictly above a generation sampled before the snapshot whose comparison
verified. Two halves carry the content:

Source half: a `hammer2_chain_modify` restamps exactly one chain
(`hammer2_chain.c:2154-2156`): the rename-and-reinsert helper (`:4163`), the
destroy (`:4202`), the indirect create (`:4418`, its parent, and `:4680`,
the new indirect block that becomes the moved chains' parent), and the
flush-time blockmap update with mtid 0 (`hammer2_flush.c:1168`) each restamp
the immediate parent, and the collapse (`hammer2_chain.c:5137`) likewise.
Higher ancestors follow only through flush propagation: every modify sets
UPDATE (`hammer2_chain.c:2013-2015`), and flushing a child modifies its
parent with mtid 0 (`hammer2_flush.c:1168`).

A below-threshold range root therefore proves no *flushed* structural change
below it since the generation was adopted; a destroy two levels down
in-window does not lift the root at modify time, but is stamped above the
generation itself and so cannot sit inside a later pass's pruned range
(amendment, item 1).

What the residue veto excludes is dirt from before the cut that the sync
left out of the copied blockset, with four legs (amendment, item 1): the PFS
queues, the module-wide dirty-chain count, the device's flush-error latch
and the root slot's equality. An inode the sync requeues on a failed vget
(`hammer2_vfsops.c:5354-5379`, setting `dorestart`) or finds re-dirtied
mid-flush (`:5438-5471`) restarts the flush (`:6178-6195`), and anything
still queued or requeued when the sync returns leaves observable residue in
the PFS queues. Anything dirtied with no queue entry still keeps the
module-wide `hammer2_count_chain_modified` above zero (incremented where the
flag is first set, `hammer2_chain.c:1814`, decremented as the flush clears
MODIFIED, `hammer2_flush.c:866-867`).

The snapshot helper already syncs before it cuts
(`hammer2_ioctl.c:1374-1441`); lever 2 reads every leg at the cut, as
absolute values, and prunes nothing on any pass that finds a leg set there
(amendment, item 1). The counter is module-wide (a file-scope global across
devices), so dirt on a sibling PFS or a sibling device fires the veto too:
fail-closed availability, never a wrong prune, and the per-pass line below
tells the two apart.

The controls, one per leg, are the amendment's item 10. Every snapshot pass
prints one `syncsnap: prune` line naming pruned or unpruned and, when
unpruned, which leg vetoed or which generation read disagreed: a capture
that never agrees (a deterministic in-window bump) then reads as a count of
unpruned passes, not as a lever that silently never fires.

Slave half: the slave side iterates its own key space and sweeps what
the source lacks, so a skipped source range must reach the slave as an
explicit record through the feed and collect, suppressing the sweep
(`hammer2_synchro.c:3994-4135, 4133-4135, 4146-4148`) inside it. In
a local shape where the frontend writes the slave, the default shape's
and not the knob's of amendment item 5, that record is also what the
slave-side test reads: a slave key altered inside a pruned range
must survive to the K-th round and trip the detection line below. The
slave-side test is the half the local shape can fail while the source
half holds.

**Where a skip lives.** Indirect blocks recurse inside the carried lookup
(`hammer2_chain.c:3246-3267`), which every frontend path shares, and
`LOOKUP_MATCHIND` returns an indirect block only on an exact range
(`:3010-3020`). The skip is a lookup and next variant that only the
scan calls, selected by the threshold the scan's XOP carries
(amendment, item 7), and the frontend gates and `xfstests.sh` join the
readings since the variant shares the carried lookup's body. The forced
control is placed in that predicate: a source-only skip with the merge unchanged
must produce sweeps the fingerprints read.

**Scope.** Snapshot passes only: the live pass and the idle stamp pass
read in-memory chains whose parents the flush has not yet raised, so they
never prune. Where the threshold is set and what counts as the assertion
under `H2_SYNC_SNAPSHOT=0` are the amendment's item 8.

**Backstops and S5.** A wrong prune deletes the last known-good target (a
credited verdict deletes it, `hammer2_synchro.c:2799-2827`; the snapshot
carries `pfs_lsnap_tid`, `hammer2_ioctl.c:1454, 1596`; the next pass's cut
is set at `hammer2_synchro.c:2756`), so the lever takes the target lifecycle
of branch K: the target is kept across pruned verifications and retaken at
an unpruned one every K passes and on any `rescan_all`, with the target's
staleness and held space stated. Only an unpruned full round deletes it.
Like branch K's narrowed pass, a pruned pass neither acknowledges an `fsync`
nor stamps `update_tid`: both wait for the 3.2.7 machinery that can protect
them, and the 3.0b exit reads the full round's cost for the same reason.

S5 then rests on the two-half proof without spending it: no acknowledgment
leaves the holder on a pruned "verified at T", so a holder dying before the
next full round leaves the election reading an older stamp that no released
write depends on. A full round that acts after pruned verifications is still
a safety event: one named line, pruned passes disabled (unpruned
verification only) until the design is re-audited, and the K-th round
retakes the target. The stamp is never lowered here because a pruned pass
writes none; any lowering belongs to 3.2.7b, where acknowledgments first
exist, and is read there. Read in 3.0b.2 only what exists then: a slave key
altered inside a pruned range, then the K-th round, and the detection line
and the retaken target must read.

**As built (N8d).** Off a lease replica a pruned verification keeps the
target (the delete is taken only when credited, `hammer2_synchro.c:2799`),
and `thr->pruned_since` counts pruned verifications since the last unpruned
one (`:2983-2986`). The pass after `sync_prune_k - 1` of them is audited
(`:2553`): once its pruned rounds verify, it clears the threshold and the
narrowing and runs one more round on the same frozen snapshot (`:2663`).

**The audit.** The archive's rule, any act in an unpruned pass after pruned
verifications, is not what was built, because the master's ordinary writes
since the snapshot make every such pass act; a round on the snapshot the
pruned rounds read has nothing to copy unless they skipped it. Every act of
the audit round, and every key it keeps that the snapshot lacks above the
cut, is then a skipped difference (`:2613`), unless the frontend wrote the
slave in the window. A key kept as newer is not one. The slave's own flush
raises a chain over a master chain lagging its children, which every round
that compares it keeps and only the master's next write settles. Counting
it read such a chain as a missed prune, and requiring a pruned round to keep
none before the audit held the audit off for good while one stayed in view.
The audit follows a pruned round that would verify.

**The window.** The window: a pair of counters on the PFS,
`slave_front_start` and `slave_front_done`, counts the modifying XOPs
dispatched to a SLAVE element (the two flushes, the chain sync and
`hammer2_ipcluster_desc` excepted, `hammer2_admin.c:729`, `:775`, `:787`),
and the window is whole when the two were equal before the pass took its
source snapshot (`hammer2_synchro.c:2268`) and the first has not moved after
the audit round. A frontend write after the cut leaves the slave a key the
snapshot lacks, which the audit round keeps wherever the pruned rounds
reached, so the window opens at the cut and not at a round.

**What a difference does.** A difference in a whole window prints `hammer2:
syncsnap: prune missed` at warning level, sets `sync_prune_missed`, and
every later pass runs unpruned ("prune off ... disabled",
`hammer2_synchro.c:2544-2550`) until the parameter is cleared by hand; in a
broken window it prints "audit void" and disables nothing; a round that only
failed or erred prints "audit unread". The audited pass's later rounds are
unpruned, so a missed difference is copied by the same pass and the target
goes at its whole verification. Off a lease replica whether the last round
was unpruned (`:2717`) decides the credit (`:2726`), which gates the level
record (`:2869`), a lease replica's commit and VERIFIED (`:2913`) and the
target's delete (`:2799`); the generation's adoption (`:2776`) is unchanged.

**On a lease replica.** On a lease replica a pruned verification is credited
too, as built in step 7b below. A pass asked to compare every inode runs
unpruned (`:2544`), which is the first pass of a thread that finds a kept
target by name: an unmount after a pruned verification leaves the target on
the slave's media, and the next mount's first pass deletes it once it
verifies whole. The default of `sync_prune_k`, 12, is ruled (1.0.162).

R3's rule (review of 2026-12-17) took the largest of 4, 12 and 48 whose kept
target's held space stays under a quarter of the slave's reserve. Read under
a load that rewrites and deletes, the held space was 9.5 MB at each K,
bounded by what the load changes after the target is taken and not by K. So
K is chosen for what it does bound: how long a slave key altered under a
pruned range stands, and the audit's cost.

**As built (step 7b).** On a lease replica a pruned verification is
credited: it records the level, commits and sends VERIFIED as an unpruned
one does (`hammer2_synchro.c:2726`, choice (b) of
`doc/LEASE_PROTOCOL_DESIGN.md` section 1), and the target goes, since the
level it recorded is that pass's cut and the target is that cut's snapshot
only once retaken.

This is where "the stamp is never lowered here" above is answered: nothing
is lowered, the acknowledging pass writes the cut, and a later audit that
finds a skipped difference prints the recorded cut beside the detection line
(`:1886-1894`). Pruning stays off on a replica until a verification in the
term its rows carry was unpruned (`:1829`, the thread's `whole_term`), so
every member's first verified pass in a term compares every subtree. The
level record takes the term the prune was decided under and writes nothing,
ESTALE, when a peer's frame moved the rows' term in the meantime
(`:2018-2033`); the pass then credits nothing.

The target's delete follows the commit, so a crash between them leaves a
target below the recorded cut; the next mount's first pass finds it by name
and runs unpruned, and the promotion's rollback (row 8) must not trust such
a target. Off a lease replica nothing changed from N8d.

Since 1.0.163 a lease replica prunes with `sync_prune` 0 (`:1843`), and a
verified pass whose later rounds were narrowed adopts its generation as an
unnarrowed one does (`:2018`, item 2 above): with `sync_walks` at its
default every small pass on a remote slave narrows, and before it no
generation was ever adopted there.

**The audit on a lease replica goes round by pieces.** An `fsync` on the
holder waits for the replica's pass, and every twelfth pass compared the
whole tree: with 20,000 files present that one save waited for all of
them. On a lease replica the audit round now compares one piece of the
PFS root's scan, as much as one request returns, and the next audit begins
where it ended (`audit_key` in `hammer2_thread`), so the audits go round
the tree. A piece sets `pruned_since` back as a whole audit does, and it
does not set `whole_term`, for which the term's first verification still
compares everything. What this gives up is time: a slave key altered under
a pruned range stands until the round reaches it, which is as many audits
as the root's index has pieces, in place of one. Off a lease replica
nobody waits for the pass and the audit compares the whole tree as before.

**The comment conflict.** Upstream says `modify_tid` "is not propagated"
(`hammer2_flush.c:301-303`) while `hammer2_flush.c:1123-1125, 1180-1181`
propagate it upward at flush time; the lever's dependence on the carried
flush's ancestor restamp is named and XXX-marked. As built the skip
reads `mirror_tid`, not `modify_tid`, and the restamp it depends on is
the parent's modify for each child flushed into it, where the mark sits
(`hammer2_flush.c:1168`, which sets `mirror_tid` at
`hammer2_chain.c:2154`). Dillon's "skipping
elements with matching modify_tids" (design document lines 341-342)
relies on a syncing node raising `modify_tid` only when the whole
sub-hierarchy is synchronized (lines 326-329, 320-322, 337-339), which the
port's flush does not do; a generation cut is a different mechanism, and
the section states so rather than claiming his premise.

**The destroy bound and the resumed segment.** A destroy marks its parent
modified at its own tid (`hammer2_chain.c:4202`), restamping the parent,
with higher ancestors following only at flush time (see the source half
above). A below-threshold root therefore holds no *flushed* insert or
destroy since the last verification and needs no tombstone feed for keys the
skip never visits; an in-window destroy restamps its parent at `G + 1` and
so falls outside a later pass's pruned range (amendment, item 1).

The merge's destroy-before-sweep order applies within traversed ranges, and
the destroy-in-a-narrowed-call shape the plan leaves undriven is driven here
as the control: a destroy inside a would-be-pruned range must either keep
the range unpruned or arrive through the traversed path, never vanish inside
a skip. A segment the 1000-deferral cap stops
(`hammer2_synchro.c:4625-4631`) resumes from the lowest key not yet compared
on either cursor past the cap's break, on snapshot passes only (the resume
consumer is gated on `walks` at `:1115-1121`, and `walks` is snapshot-only
at `:974-982`). The prune threshold and the resume key travel together per
round, and a 1a segment resumed in a round after the first is read with
pruning on, since no run has produced one.

**The wire record.** Over the wire the skip record is a feed the client
refuses today, so the feed type, the client's shape test and the version
gate move together. The generation does not fit `dmsg_hm2_xop.reserved`
(`dmsg.h:594`, size pinned at
`hammer2_remote.c:209-210, 553-554`, the new-type gate
at `hammer2_remote.c:551-554`, PROTO2 gates at `:482-483, 2159, 7686`,
unknown-feed refusal at `:3060-3065`); the request grows behind the
version while `dmsg_hm2_feed` had room for the record
(`dmsg.h:615`), whose last spare bytes a lease source's term and cut
have taken since. A remote source's generation travels on
the snapshot reply's closing frame from the master's device, in the
field and under the flag the amendment's item 6 names, and the
last-verified generation is bound to the attachment instance (item 4),
since under the lease a term or holder change means another device and
counter.

## What this note does not settle

- B's design: the commands, the frame check, the flow control and the
  daemon. The ruling of 2026-10-19 chose B, and the joint note with P8's
  quorum protocol, `doc/CLUSTER_PROTOCOL_DESIGN.md`, is where it is
  designed. It covers the XOP API as the HM2 commands, `DMSG_SPAN_PROTO_2`, CRCs
  verified by the kernel, a span-derived element whose replies are chains of
  a media-less device, and the quorum protocol's four decisions, the first
  taken in that note as one writer per PFS under a durable lease and the
  other three carrying recommendations. Its stages 1 and 2 are built and
  this note's pass runs over them.
- The live-mount handoff. Where the chains of an open file go when the
  root under it is swapped is unanswered in every tree. The local half
  did not build the swap: the slave is written in place and a snapshot
  of it is the last known-good copy, and the property the swap protects
  has no reader here, so it stands as `DEFER(a consumer that reads a
  slave element directly, a static mount or a standalone slave mount)`
  in the section above.
- Whether the snapshot's blockset copy, one element's at `hammer2_ioctl.c:1637` under
  upstream's "doesn't work with real cluster", is enough for a snapshot
  taken as a source. For a single-element master it is; for a two-master
  cluster the snapshot is of one element, and whether that is the right
  source is P8's question as much as P7's.
- Who holds the keys. The harness's daemon, `test/h2service.c`, dials
  only a peer with a `.pub` or `.none` file in its key directory, and a `.none` link is plaintext; since 1.0.78 a `.pub` link runs over
  kernel TLS with its key held by `tlshd`, and the pass ran over it at
  1.0.80.
- The `copyinfo[]` array the document retired and the format kept now
  has a role: the kernel registers a remote master's span only against
  an enabled row whose cluster id matches (`hammer2_remote_admitted()`,
  `hammer2_remote.c`), and `HAMMER2IOC_REMOTE_ADD` writes the row.

## Provenance

- **Version 6 of the same document (08-Dec-2018)**, DragonFly's
  `sys/vfs/hammer2/DESIGN` at blob `5570027e`, carried whole with this
  port's notes in `doc/DESIGN.md`. Where it differs from version 3 on a
  point this note relies on, the note says so at that point.
- **Matthew Dillon's HAMMER2 design document, 2015-04-03 (v3)**, read from
  the page named in this section above, with the line numbers in that
  reading: the roadmap at 24-30, the status table at 60-77, the logical
  synchronization bullet at 132-135, `modify_tid` at 327-348, cluster
  membership and node types at 519-567, the four protocols at 569-626,
  synchronization and reintegration at 628-681, and the quorum operations at
  683-781. That page is not kept in this repository.
- **`src/sys/sys/dmsg.h`** in this tree, vendored from upstream's
  `sys/sys/dmsg.h` at `250a8b4`: the protocol spaces, the four command
  sets, `DMSG_HM2_OPENPFS` and the comment naming four undefined `HM2`
  commands.
- **The DragonFly clone at `250a8b4`**, its sparse checkout widened on 2026-10-17 to `sys/dev/disk/xdisk`,
  `sbin/hammer2` and `lib/libdmsg`: `xdisk.c` 1347 lines,
  `subr_diskiocom.c` 669, `cmd_service.c` 1074, `libdmsg/crypto.c` 777,
  `libdmsg/msg.c` 2759, by `wc -l`; the `#if 0` cluster-id branch in
  `hammer2_ioctl_pfs_snapshot()` and its comment, read from
  `sys/vfs/hammer2/hammer2_ioctl.c` there.
- **This tree at `4659c8b`**: `hammer2_synchro.c`, `hammer2_vfsops.c`,
  `hammer2_ioctl.c` and `hammer2_disk.h` at the lines cited, and
  `command grep -rn pfs_subtype src/` for the reader count.
- **The kernel of record**, `~/kernels/linux-7.3` (read at rc5, unchanged at the
  release): `drivers/block/nbd.c`
  2806 lines by `wc -l`, and `CONFIG_BLK_DEV_NBD` unset in its `.config`.
- **The handoff**, `proposals/hammer2-completion-handoff/`: the P7 entry
  and its five exit criteria in `HAMMER2_AGENT_WORK_QUEUE.yaml`, section 9
  of `HAMMER2_AGENT_HANDOFF.md`, section C of `HAMMER2_COMPLETION_SPEC.md`,
  and S10, L2, L4 and the reintegration model of
  `HAMMER2_CLUSTER_STATE_MODEL.md`.
- **The port's own readings**: `cluster-sync.sh`, `cluster-quorum.sh` and
  `cluster-dmsg.sh` as recorded in the P4, P5 and P6 entries of
  `doc/history/roadmap-met.md` and in `doc/history/verification-record.md`, and its
  2026-10-03 reading of the forge on the four cluster files' history.

**Audit.** An independent adversarial reading of this note, the 1.0.39 row,
the roadmap and README edits and the two commit messages, before any was
published, refused sign-off on three counts and raised three more, each
checked against the sources before it was taken. A count of five lines had
been written as six. The debug protocol space, whose one command the
enumeration had left out, made the spaces with commands four and not three.
And `hammer2_synchro.c` had been called byte-identical to upstream when it
is 1749 lines to upstream's 1069 with 66 `XXX Linux` marks, the three
behavioral claims resting on it having been read true independently.

The roadmap naming the local half the next code while the note disclaimed
every decision is resolved above by the plan's own rules; the 22-check
figure is tied to the row it comes from; and the forge reading on the file's
history now cites the roadmap's recorded reading rather than standing alone.
Every citation, count and quotation the reading verified is listed in its
report, from the design document's line ranges to the kernel configuration.
The second round found one defect the corrections had introduced, the
provenance list still counting three command sets where the body had been
corrected to four, and two wordings, a rule count and two lines past the
wrap; the third round read the corrected text.

# Porting decisions

Where Linux and the BSDs differ, this driver had to choose. This page lists the
choices: what was decided, why, and what was not taken. Each section can be read
alone. If you know HAMMER2 or the Linux VFS and think that one of them is wrong,
[CONTRIBUTING.md](../CONTRIBUTING.md) says how to tell us.

The measurements, the earlier attempts and the longer arguments are in
[history/porting-decisions.md](history/porting-decisions.md), under the same
headings. What was changed in each file that comes from DragonFly is in
[PORT_DIFFERENCES.md](PORT_DIFFERENCES.md).

### How the code is divided

| decision | in short |
|---|---|
| [The shape](#the-shape) | DragonFly's core stays readable as DragonFly's; Linux lives in two header files and a few files beneath it |
| [Locks](#locks) | the core's lock is built here, because no Linux lock allows an upgrade or a second take by its owner |
| [Sleeping on an address](#sleeping-on-an-address-tsleep-wakeup-and-the-sync-thread) | `tsleep` and `wakeup` use the kernel's wait-on-variable queues |
| [Types and conventions](#types-and-conventions) | positive errors inside, negative at the edge; no kernel name redefined |
| [The module license](#the-module-license-and-why-it-is-dual-bsdgpl) | Dual BSD/GPL, since the driver needs functions that are exported to GPL modules only |
| [The module entry](#the-module-entry-and-the-four-things-freebsds-vfs_init-does-that-linux-does-not) | parameters instead of sysctls; the leak check runs at unload |
| [One clock](#one-clock-for-every-time-stamp) | every time stamp comes from one function |
| [The kernel floor](#the-kernel-floor-is-the-kernel-of-record) | one kernel version is supported |

### Mounting, unmounting and errors

| decision | in short |
|---|---|
| [The log of a full volume](#the-log-a-full-volume-writes) | the core's messages are rate limited |
| [Crashing the kernel](#crashing-the-kernel-kkassert-hpanic-and-what-linux-expects) | where DragonFly panics, this driver stops writing |
| [The mount options](#the-mount-options-a-numeric-hflags-becomes-one-named-flag) | names, not a number |
| [The teardown path](#the-teardown-path-and-the-two-things-kill_anon_super-already-did) | the kernel's teardown first, then ours |
| [Why the device is resolved twice](#why-the-device-is-resolved-twice-and-why-the-open-cannot-come-first) | the open needs a superblock that does not exist yet |
| [A loop that never moved on](#a-loop-that-never-moved-on-in-the-check-of-the-pfs-list) | an inherited hang on a damaged volume, fixed |
| [A recovery that fails](#a-recovery-that-fails-refuses-the-mount) | the mount for writing is refused and the disk left alone |

### Reading and writing

| decision | in short |
|---|---|
| [The DIO layer](#the-dio-layer) | blocks are 64 KiB folios of the device's page cache |
| [The device layer](#the-device-layer) | one Linux call opens and checks the device; its write errors are read by the filesystem |
| [fsync commits the PFS](#fsync-commits-the-pfs) | `fsync(2)` is durable when it returns, which DragonFly's is not |
| [A refused change](#a-refused-change-is-told-undone-or-tried-again) | an error the core dropped is reported, undone or tried again |
| [A small file leaves its inode](#a-small-file-leaves-its-inode-by-taking-its-bytes-into-a-block) | its bytes move in one step, or stay |
| [A block is shared](#a-block-is-shared-only-with-a-write-that-took-it) | deduplication never lets one file change another |
| [A directory is read a FIFO at a time](#a-directory-is-read-a-fifo-at-a-time) | a listing reads what its caller asked for |
| [Seeking and mapping a file](#seeking-and-mapping-a-file) | written for Linux, without iomap |
| [The sync holds the PFS root's entries](#the-sync-holds-the-pfs-roots-entries-until-their-inodes-are-written) | no name on the disk without its inode |
| [A root fsync](#a-root-fsync-no-longer-moves-the-slot-a-snapshot-copies) | the same for a snapshot |
| [A commit writes the device's cache itself](#a-commit-writes-the-devices-cache-itself) | in large requests, without the kernel's writeback throttle |
| [What of a file's data a commit writes](#what-of-a-files-data-a-commit-writes) | only what the commit needs, so a save does not wait for other files |
| [Which code checks a block](#which-code-checks-a-block) | the fastest of several, timed when the module loads |
| [Whether a block is worth compressing](#whether-a-block-is-worth-compressing) | a sample of 4 KiB decides |
| [When a block is compressed again](#when-a-block-is-compressed-again) | in the background, where it saves half the room |
| [How a save compresses a block](#how-a-save-compresses-a-block-it-has-saved-before) | it goes on from the last save |
| [Blocks compressed side by side](#blocks-compressed-side-by-side) | up to eight at a time |
| [The shape of the inode index](#the-shape-of-the-inode-index) | new inodes fill their blocks |

### Copies on other disks and computers

| decision | in short |
|---|---|
| [A PFS the media would not unlink](#a-pfs-the-media-would-not-unlink-is-counted-by-its-device) | a delete that failed can be repeated |
| [The cluster transport](#the-cluster-transport-is-a-descriptor-and-on-linux-it-must-be-a-socket) | a stream socket, never a pipe |
| [The message core's threads](#the-message-cores-threads-end-themselves-and-the-shim-lets-them) | DragonFly's protocol is kept, with one line changed |
| [The synchronization pass](#the-synchronization-pass-reads-a-snapshot) | the copy is made from a snapshot of the master |
| [A key the masters disagree on](#a-key-the-masters-disagree-on) | an error, and never a silent hole |
| [What a cluster member keeps in memory](#what-a-cluster-member-keeps-in-memory-is-asked-for-again) | names and pages are checked again when another computer may have written |

## The shape

The three BSD ports take DragonFly's core as it is and put every difference into
`hammer2_os.h` and `hammer2_compat.h`. This port does the same, with the same
file names, section order and symbol names, so that whoever knows one of those
trees can read this one. A line that had to differ in a file from DragonFly is
marked `XXX`.

`hammer2.h` follows the FreeBSD port, which had already done what every port
needs: the thread pool that runs operations (XOPs) is replaced by running them
in the calling task. Two things are taken from DragonFly instead:

- **The cluster code.** The BSD ports removed it. Here it came back a file at a
  time. Its synchronization thread runs for each member of a cluster. The single
  MASTER that `newfs_hammer2` makes starts none.
- **Operations on one inode run side by side.** The ports let one run at a time.
  Reading one file on every processor, and looking up names in one directory
  from many tasks, depend on it.

`hammer2_ccms.c`, a lock of the cluster code, needed three edits. `panic()` became
`hpanic()`, which returns. Two lockdep notes, `LOCKENTER` and `LOCKEXIT`, were
dropped: they order this lock against the vnode lock, and this port has none. And
since `hpanic()` returns, the two error paths that relied on `panic()` not
returning now return too; otherwise the lock would have been released twice.

## Locks

**The spin locks are spin locks**, as in DragonFly: a `rwlock_t`, or a `spinlock_t`
where nobody shares it. FreeBSD maps them to `sx(9)`, which can sleep. This port
did the same at first, until the dozen that one lookup takes showed as a cost. No
holder sleeps. None is taken from the completion of a disk request, so interrupts
stay on; if one ever is, that has to change.

**The chain and inode locks are a lock of our own**, `hammer2_mtx`, with the
layout and rules of DragonFly's `mtx`. The core asks three things that Linux's
`rw_semaphore` does not offer:

| the core asks | why Linux's lock does not do |
|---|---|
| who holds the lock | it knows only that somebody does |
| to turn a shared hold into an exclusive one, or to be refused and keep the shared one | it has no upgrade |
| to take a lock it already holds | it deadlocks |

Three answers built on a `rw_semaphore` failed first:

- An upgrade that is always refused made the first read of a file loop for ever.
- An upgrade that lets go and takes the lock again deadlocked with a parent and
  child locked in opposite orders.
- Reading the private counter inside `rw_semaphore` worked, and would never be
  accepted by the people who maintain that code.

One rule differs from DragonFly's. A task that has waited 4 ms marks the lock, and
new exclusive requests then leave it to those that wait; the kernel's
`rw_semaphore` uses the same bound. lockdep sees the lock as a sleeping lock. The
order between the lock families is not written down in one place; a section that
depends on one states it.

NetBSD leaves out the flag for small files stored in their inode, to avoid the
second take of a lock. That is no way out here: the flag is on the disk, and a
volume from DragonFly has it.

## Sleeping on an address: tsleep, wakeup and the sync thread

DragonFly lets a thread sleep on any address and be woken through it. Linux has
the same behind `wake_up_var()`, so `tsleep()` and `wakeup()` are built on that.
A sleeping thread counts neither as load nor as hung (`TASK_IDLE`).

`tsleep_interlock()` is not offered, since it needs state for each thread that a
module cannot keep. Every place that used it waits for a word to change, so each
calls `tsleep_word()`, which tests the word after it has queued.

Three things follow from running operations in the calling task:

- **Every element of a cluster is written before a write ends.** DragonFly lets
  the first one answer. Here the others would never be written.
- **The synchronization thread flushes what it copied by itself**, since it
  changes blocks directly and no inode is queued for the normal sync. It marks
  the path above first, or the flush would find nothing to do.
- **Writeback queues the inode it wrote for.** DragonFly finds changed files by
  walking all vnodes. Linux has no such walk, and two more ways to change a page:
  a store through a mapping and the zeroing by `fallocate(2)`. Without this their
  blocks reached the disk and nothing pointed at them.

## The DIO layer

**A block is a folio of the device's page cache.** The driver sets the block
size of each device to 64 KiB, so that every folio of the device's cache is one
HAMMER2 block. The kernel then does the caching, the writeback and the reclaim,
and the DIO hash holds only references.

- This needs `CONFIG_TRANSPARENT_HUGEPAGE`. Since kernel 6.16 the largest block a
  device may have is one page without it. Two checks say so: one at build time,
  and one at the mount, which asks `mapping_max_folio_size_supported()` and
  names both sizes. A block is never split into smaller buffers, since that
  would change what is on the disk.
- It needs a 64-bit kernel, because the core keeps pointers into a folio while
  it sleeps. A 32-bit build with high memory is refused.
- Read-ahead has to be asked for. A read that misses calls
  `page_cache_sync_ra()` with a state kept for each device. DragonFly's two
  cluster parameters turn it on or off here and do not set a distance.
- If the kernel has no 64 KiB in one piece, the layer uses a buffer of its own
  that cannot fail, because a commit answers for other tasks too. Memory for the
  volume headers is taken at the mount and kept.

**Whoever holds a lock of this driver allocates without entering a filesystem**
(`memalloc_nofs_save()`), set by the lock itself. Memory reclaim evicts inodes,
which takes their locks. Three single places were fixed one after another before
the rule went into the lock, where it covers them all. The pages of a file are
the exception: they are allocated with no lock held and may start reclaim, since
large folios are otherwise refused while memory is free.

**Writers wait for the syncer when too much is unwritten**, as on DragonFly. The
BSD ports dropped this. DragonFly's kernel calls it before every change; Linux
has no such hook, so the eight entry points that can begin a write call it. The
limits are derived from the size of memory. The syncer runs every thirty
seconds, or at once when a writer waits.

**A volume keeps a reserve**, and a write is refused before it could run out:

- A small change counts as the whole block it will need. The rest of the block
  is made dirty with it (`hammer2_block_dirty()`), so that the page cache's own
  count is right. Without this 16,000 small changes were accepted on a nearly
  full volume, and none was kept.
- A removal is still allowed far into the reserve, and always in emergency mode.
  The BSD ports refuse it, and then a full volume cannot be emptied. DragonFly
  has no test at all, and a removal needs a little room too.
- A block that changes its size on the disk is given new room once. DragonFly
  takes it twice.
- The synchronization pass stops ahead of root's share, where DragonFly fills
  the disk.

**A truncation** reads the block its new end falls into before it changes
anything, so that an unreadable block fails the call with the file as it was. It
cuts the page cache under the mapping's invalidate lock, as ext4 does, and a
write fault takes the same lock. The order is `i_rwsem`, the invalidate lock,
the inode's lock.

**The lists that made operations on one inode wait for each other are gone.**
The three ports have them; DragonFly does not. They guarded nothing here and
cost lookups in one directory most of their speed: 38,000 to 55,000 a second
with them, 235,000 to 394,000 without.

## The device layer

FreeBSD needs three calls to find a device, check that it is a disk and check
the permission. Linux's `bdev_file_open_by_path()` does all three and opens it.
So `hammer2_lookup_device()`, `hammer2_gaccess_devvp()`, `hammer2_getw_devvp()`
and `hammer2_putw_devvp()` are not carried. `hammer2_access_devvp()` only asks
whether the device can be written to.

- The device is held in the name of the filesystem type, since several mounts can
  share it. Each mount registers its superblock with the kernel for that device, so
  that a freeze or the loss of the device reaches all of them.
- The volume header is read before the driver's device structure exists, so it
  does not go through the DIO layer.
- UUIDs are compared as bytes and printed with the kernel's `%pUl`.

**The filesystem reads the device's write errors itself.** All blocks go through
the device's page cache, and a failed write is recorded there, where neither
`fsync(2)` nor `syncfs(2)` looks. `hammer2_vfs_sync_devs()` asks after every
commit and passes the error on: to every file opened before it, once, and to
`syncfs`. The cost is that a commit writes and waits for the changed blocks of the
whole device, and not for those of one file.

## fsync commits the PFS

**DragonFly's `fsync` is not durable.** It writes the file and its inode, and
leaves the way from the volume header to that inode to the syncer, up to thirty
seconds later. A crash in between loses what `fsync` acknowledged; DragonFly
6.4.2 did so in five of five tries. The three BSD ports have the same code. Linux
promises durability, so `fsync` here runs the whole commit: the inode, the PFS
root, the volume header and the caches of the disks.

**It commits a part of what is waiting.** DragonFly already groups inodes that
must reach the disk together, such as a new file and its directory. `fsync` marks
the group of its file and commits the marked groups only. With everything
committed, a small save beside eight busy tasks took three seconds.

A part is only safe with these rules:

- A directory that gets a new parent is committed with the next commit, whoever
  asks for it, because a later move may depend on it.
- The file is queued before the commit, since writeback may have written it
  without queueing it.
- An inode whose last name is gone goes with whatever is committed next.
- Everything is committed for an `fsync` of a directory, `sync(2)`, `syncfs(2)`,
  a freeze, a snapshot, an unmount, a cluster of several elements, a lease
  holder, and a volume that ran out of room or is in emergency mode.

`script/commit-group.sh` makes each of these cases and reads the disk after it.

**Callers share a commit.** Each takes a ticket once its own data is written and
its inode marked. One of them runs the commit, and all tickets taken before it
began are answered by it. With sixteen threads this gave 1,344 commits a second
where 254 were possible before.

**The leader of a commit waits for the others.** Programs that save one file after
another come back together, just after the commit that let them go. Those that had
waited behind it led the next one at once, so the others missed it and the two
halves took turns: a save by eight programs waited for two commits. The leader now
waits for as many tickets as the last commit had, no longer than that commit took
and never over a millisecond (`hammer2_fsync_gather()`), as `jbd2_journal_stop()`
does for its handles. Each wait that was in vain makes more of the next commits go
without one, up to 128, and a program that saves alone never waits. On a disk that
takes 200 us a request, eight programs went from 5,876 to 10,380 saves a second.

**The disks' caches are flushed before and after the header.** Before it, on
every disk of the volume, so that nothing the header names can be missing;
DragonFly flushes the first disk alone. After it, so that the header itself is
durable when `fsync` returns.

**A failed device write stops the volume.** Linux does not write a buffer again
after its write failed, where DragonFly keeps trying. The next commit would
write a header that names lost blocks, and that volume did not mount again. So
the device is marked: it gets no more headers and no more blocks, every later
write answers `EIO`, and the disk stays at its last commit. btrfs does the same.
The mark is for one device; another volume goes on. A data block that got no
room on the disk is only its own file's error. One limit is known: a failed data
block stops the volume as a failed metadata block does, though only the second
has to.

**Every open file is told of a failed commit once.** A commit covers many files,
so its error belongs to none. The PFS keeps a sequence of its own for it
(`fsync_err`), and each open file remembers how far it has read. The superblock's
own sequence belongs to `syncfs(2)` and must not be advanced by `fsync`.
`script/fsync-errseq.sh` compares every answer with ext4's.

**A freeze stops the driver's own writers too.** The synchronization thread, the
cluster server and the ioctls write without the VFS knowing. Each counts itself
in on its devices and then looks whether any mount of them is frozen; a freeze
waits until none is counted. They refuse and never sleep there. A mount of
another PFS on a frozen device is not covered.

**On a lease holder** an `fsync` also waits until enough other members have the
data. That wait is left out where it would be wrong: in an unmount, during a
freeze, in the driver's own syncs, and for a write that is made durable only
because the volume is nearly full. The holder also counts the room on the other
members' disks as its own limit.
[LEASE_PROTOCOL_DESIGN.md](LEASE_PROTOCOL_DESIGN.md) has the rules.

`hammer2_sync_filesystem()` is a copy of the kernel's `sync_filesystem()` and has
to follow it when the kernel of record moves.

## Types and conventions

**Errors are positive inside the module**, as the core expects, and are made
negative where Linux calls in or out.

**A failed checksum is `EIO`.** DragonFly answers `EDOM`, which on Linux reads as
"Numerical argument out of domain". The core keeps its own value, and
`hammer2_vfs_errno()` translates it at the edge.

**Times are microseconds in 64 bits without a sign.** The superblock states the
range, so that the kernel cuts an earlier or later time to it.

**`hammer2_xop_strategy` carries a folio** where the BSDs carry a `struct buf`. A
`struct bio` would be the wrong match in spite of its name: it is a request to a
disk, one layer below.

**An inode points to its VFS inode** and does not contain it, as on FreeBSD. The
Linux habit saves an allocation, but the core creates inodes before a VFS inode
exists and keeps them after it is gone.

**The trees and lists are the BSDs' own** (`sys/tree.h`, `sys/queue.h`, from
FreeBSD). Linux's `rbtree.h` has a different interface, and changing to it would
rewrite the core. One feature of DragonFly's tree was added in `hammer2_rb.h`: a
scan survives the removal of the node it stands on.

**No name of the kernel may be redefined.** `LIST_HEAD`, `RB_ROOT` and `__unused`
of those files collided with the kernel's and are spelled `BSD_LIST_HEAD`,
`BSD_RB_ROOT` and `__always_unused` here. The danger is real for `__unused`: it
is a field name in two kernel headers, and as a macro it would silently change
the size of a structure.

## The log a full volume writes

The core reports each object it could not write. On a full volume that is a line
for every inode. `hprintf` is therefore rate limited for each place that prints,
like most messages under `fs/`. The kernel says how many lines were left out. The
other way, editing the places in the core, is what this port avoids.

A line that a user can cause once for each call, such as the outcome of a cluster
link, is not limited, because the limit can drop a line even when few were
printed.

Two things stay as they are: all these messages have the level "info", and the
core drops some of the errors behind them.

## Crashing the kernel: KKASSERT, hpanic, and what Linux expects

DragonFly and the BSD ports stop the machine when the volume makes no sense. On
Linux a damaged filesystem must not take the machine with it: ext4, XFS and btrfs
stop that filesystem and leave the rest running.

| in the source | here |
|---|---|
| `KKASSERT`, `KASSERTMSG` | nothing in a normal build; `BUG_ON()` in a build with `HAMMER2_INVARIANTS=1` |
| `hpanic` | prints a message and one stack trace, sets the error mark, and returns |

- **The core keeps its assertions.** They are DragonFly's, and to rewrite
  hundreds of them would be a different project.
- **Code written for Linux has none.** It warns once and fails the operation.
- **`hpanic` returns**, so each of its call sites got a way out: an error to the
  caller, or an early return. These edits are marked `XXX`.

### The design behind the DEFER

A device in error is closed for writing at the one place where a block becomes
dirty. Whatever a caller does with its memory after an `hpanic`, none of it
reaches the disk. What was dirty before is dropped from the device's cache, and
no volume header is written. `sync_fs` answers `EIO` and the mount becomes
read-only.

Of the places that call `hpanic`, some can be reached by a damaged disk (a wrong
block table, an unknown check code) and some only by a mistake in the code.

### What Linux expects

The same as `ext4_forced_shutdown()` and XFS's shutdown give: after a fault every
operation answers `EIO`, nothing more reaches the disk, and the machine stays up.
`checkpatch.pl` has one message for this, AVOID_BUG, which the style gate cannot
show because of the mode it runs in.

### The mechanism, in three parts

1. One mark, read before a block becomes dirty. It is the module's, because `hpanic`
   does not know its device: every HAMMER2 volume on the machine stops writing. (A
   failed write marks only its own device.)
2. `hpanic` sets it and returns.
3. Each call site leaves its function.

### What proves it

`script/hpanic-contain.sh` makes such a fault inside a sync (`debug_hpanic=3`).
The sync answered `EIO`, the next create was refused, the volume unmounted, the
module unloaded, and the disk had not changed by a byte. Without the fault the
same steps changed five blocks. `script/fuzz-mount.sh` mounts damaged volumes and
writes to them.

## The module license, and why it is Dual BSD/GPL

The code from DragonFly has a BSD license. Several kernel functions this driver
needs, among them the page cache's read-ahead, are exported only to modules that
declare a GPL-compatible license. `MODULE_LICENSE("Dual BSD/GPL")` satisfies both
and changes the license of nothing.

## The module entry, and the four things FreeBSD's vfs_init does that Linux does not

**Sysctls become module parameters**, under `/sys/module/hammer2/parameters/`,
without the `hammer2_` prefix. A parameter holds for every mount. FreeBSD also
exports its counters of live objects; they are not parameters here, because even
a read-only parameter can be set when the module is loaded, and a counter with a
wrong start hides a leak or invents one. A directory under `/sys/fs/hammer2/`
would be the place for them, and for values of a single mount.

**The leak check runs at the last unmount and at unload.** FreeBSD runs it at
load, where every counter has just been set to zero. A count that is left is one
kernel warning, so that every test sees it. A machine with `panic_on_warn` stops
there. Two rare cases that left a count in 2026 were never explained and have not
come back.

**Creating a cache can fail** on Linux and cannot on FreeBSD, so the module's
load has an error path.

**The limits come from the size of memory.** FreeBSD derives them from
`desiredvnodes`, which Linux does not have. The limits at which writers wait are
higher than DragonFly's (a tenth of memory in new files), since at DragonFly's
eight busy tasks were stopped together, up to 0.4 s at a time.

## The mount options: a numeric hflags becomes one named flag

FreeBSD passes one number, `hflags`, with two bits, of which one is always
refused. Linux passes names, so the other bit is the option `emerg`. The
remaining options are the cluster link's (`cluster_fd` and `cluster_tls` with its
relatives). `source` is left to the kernel's own handling.

Linux hands the options over one at a time, before a superblock exists, so they
are kept in `struct hammer2_fs_context` until the mount runs.

A remount between read-only and read-write runs DragonFly's
`hammer2_remount_impl()`. The device stays open as it was: Linux does not allow a
filesystem to open its device a second time for writing. A write-protected device
is found with `bdev_read_only()`, as ext4 does.

## The teardown path, and the two things kill_anon_super() already did

`hammer2_kill_sb()` calls `kill_anon_super()` and then `hammer2_unmount()`, the
order btrfs uses. The kernel's call drops all inodes, which hold references that
the driver's part then frees. So `vflush()` and the flag `MNT_FORCE` have nothing
left to do, and the unmount returns nothing, because Linux has already decided
that it happens.

The three syncs in DragonFly's unmount stay. The freemap is one flush behind the
tree, and the third is for safety, as DragonFly's comment says.

## Why the device is resolved twice, and why the open cannot come first

The mount has to know which device a path means before it opens it, to see
whether that device is mounted already. FreeBSD gets that from `namei()`.
Linux's open would do both at once, but it registers the mount's superblock for
the device, and there is none until `sget_fc()` has run. So
`hammer2_init_devvp()` finds the device number with `lookup_bdev()`, and
`hammer2_open_devvp()` opens it later. btrfs has the same order.

The cost: a path that changes its meaning between the two calls is resolved to
two devices. FreeBSD has the same gap.

## A loop that never moved on, in the check of the PFS list

`hammer2_fixup_pfses()` skipped an entry that is not an inode with `continue`,
without moving to the next one:

    while (chain) {
            if (chain->bref.type != HAMMER2_BREF_TYPE_INODE)
                    continue;

On a damaged volume the mount hung there with a lock held. DragonFly and the
three ports have the same loop. It is fixed here and marked `XXX`; patches for
the others are in `doc/upstream/`.

## A recovery that fails refuses the mount

After a crash the freemap can be older than the tree, and `hammer2_recovery()`
marks the blocks written since as used. DragonFly and the ports mount the volume
for writing even if that failed. The next sync then declares the freemap current,
and blocks of living files can be handed out again.

Here the error is returned. The device is put in error first, so that the
teardown cannot write the half-finished freemap, and then the mount is refused.
The message offers a read-only mount, which reads the files and refuses to become
writable. An error in the list of PFSes alone does not refuse the mount.

Two mistakes in the marking itself are fixed as well, both inherited: half of the
blocks to be marked stayed free, and small blocks could be placed over newer
ones. The state is rare, because a sync writes the freemap and the tree under one
header.

Every mount that makes a device writable runs the recovery, not only the first:
also a second PFS after a read-only one, and a remount.
`script/recovery-refuse.sh` tests all of this.

## A refused change is told, undone or tried again

A change can be refused room on the disk, and the core drops that answer in
several places. The list is in
`doc/upstream/dragonfly-hammer2_xops-dropped-statuses.md`. Here:

- **Told.** A truncation, the removal of an inode, a block overwritten with
  zeros, the flush of an inode and the insertion of a new one return their error
  to the call or to the sync.
- **Tried again.** An inode that got no room goes back into the queue of the
  sync. Other errors are told once, so that one unreadable inode does not fail
  every later `fsync`.
- **Undone.** A new block that got no room is taken out of its table. A rename
  adds the new name before it removes the old one and puts everything back if a
  later step fails; DragonFly removes the old name first. A link count changes
  only if the link was made.

A page whose writeback failed is lost, as on every Linux filesystem; the next
`fsync` says so. `script/refused-writes.sh` tests these cases.

## A small file leaves its inode by taking its bytes into a block

A file of up to 512 bytes is stored in its inode, and so is the target of a
symbolic link. When it grows, DragonFly clears the copy in the inode and trusts
the buffer in memory. A Linux folio whose write failed is gone, and the first
bytes of the file were gone with it.

So the bytes are moved to a first block of 1 KiB in one step, and are put back if
that write fails. Each copy of a cluster does this for itself. If one of
two MASTERs gets the block and the other does not, both keep their bytes, but the
two then disagree until the file is written again.

A long symbolic link is written before `symlink(2)` returns, and its name is
removed if that fails.

## A PFS the media would not unlink is counted by its device

`hammer2_pfs_delete_byname()` forgets a PFS in memory and then removes it from
the disk. If the second step got no room, the PFS was in no list, and a second
try answered "not found". Now the device counts such a PFS (`pfsdel_owed`), and a
delete of a name that no list has removes it from the disk. The synchronization
pass, which deletes its old snapshots, uses the same path.

## A block is shared only with a write that took it

Deduplication offers a block that already holds the same bytes. The write may
still go elsewhere: files without check codes, and all files in emergency mode,
are changed in place. Then:

- The write compares the address it got with the one offered and writes its data
  if they differ.
- A file whose check setting is `none` neither takes nor offers a block.
- The check and compression settings are read once for each block, so that a
  change meanwhile cannot mix two of them.
- In emergency mode a data block with a check code gets a new place, as outside
  it. The mark for a shared block does not survive an unmount, and changing such
  a block in place damaged the other file.

`doc/upstream/dragonfly-hammer2_strategy-dedup-in-place.md` describes the faults
this fixes.

## The cluster transport is a descriptor, and on Linux it must be a socket

DragonFly's kernel never opens a connection. A program, `hammer2 service`, hands
one end of a pipe to the kernel, and two kernel threads read and write messages
on it (`sys/kern/kern_dmsg.c`). That code is carried, with the additions named
below. The descriptor must be a connected stream socket; `holdfp()` refuses
everything else with a line in the log. The ioctl then answers `EINVAL`, and a
mount with `cluster_fd=` goes on without the link.

A pipe will not do for two reasons. On Linux it carries one direction only. And
nothing can end a kernel thread that waits in one (`fs/pipe.c:420`), so an unmount
could wait for ever; a socket can be shut down, which wakes the reader
(`net/unix/af_unix.c:2747`). Sending a signal to the thread was the alternative.
It was not taken, because the core's threads do not expect signals and the signal
can arrive too late.

There is no `hammer2 service` for Linux yet.

- **Checksums.** DragonFly's kernel does not check those of a message. This one
  does on a link whose peer announced the second version of the protocol, and
  otherwise behaves as DragonFly.
- **Requests from another computer** are answered in `hammer2_remote.c`, which is
  this port's own. The reading thread only queues a request; a work item runs the
  same code that a local call runs. It keeps the mount lock while it does, for as
  long as the request may last, since a PFS has no reference count.
- **A write to a closed TLS socket** would send `SIGPIPE` to whoever closes it,
  such as `umount`. The flag `RWF_NOSIGNAL` prevents that.

`test/h2loop.c` tests the protocol without a kernel, and `test/h2attach.c` plays
the other end for `script/cluster-dmsg.sh`.
[CLUSTER_PROTOCOL_DESIGN.md](CLUSTER_PROTOCOL_DESIGN.md) describes the messages.

## The message core's threads end themselves, and the shim lets them

`kern_dmsg.c` uses the names of DragonFly's kernel: `lockmgr()`, `lksleep()`,
`lwkt_create()`. `hammer2_os.h` provides them, so that the file stays as it is. A
thread ends by clearing its own pointer, waking whoever waits, and dropping the
reference to itself.

Two things differ from DragonFly:

- A new connection shuts the old one down before it waits for its threads. On
  DragonFly the program closes the old one first; without that the wait never
  ended. This is the one changed line, marked `XXX`.
- A socket is shut down with no lock of the link held. TCP holds the socket's
  lock while it copies from memory, and a page fault there can need the link.

If the other end neither reads nor closes, an unmount shuts the socket down after
ten seconds.

## One clock for every time stamp

Linux may hand out a time that is ahead of the one the driver reads a moment
later, because any filesystem on the machine can raise a common floor. Then the
ctime of a rename came before the mtime of the write ahead of it. The function
that would solve this is not exported to modules.

So every stamp comes from one place, `hammer2_update_time()`, also where the
kernel would normally stamp the inode itself: a write, a store through a mapping,
a change of attributes. The disk and the inode in memory get the same value under
one lock.

**The access time is the exception.** A normal build reports the modification
time in its place and stores nothing for a read, as DragonFly and the BSD ports
do. A build with `HAMMER2_ATIME=1` stores it. `test/hammer2-times.sh` tests all
stamps.

## A directory is read a FIFO at a time

On DragonFly another thread reads the directory while the caller takes entries,
and stops when the caller does. Here the read runs to its end first, so each
`getdents(2)` read the rest of the whole directory. Now it reads as many entries
as fit into the caller's buffer, estimated from the space the kernel says is left,
255 at the most, and continues from a key it remembers. The limit is marked `XXX`.

**A 32-bit program gets the upper 31 bits of the position**, as with ext4,
because its C library stops at a larger one. Several names can share those bits,
so the open file remembers where the last call stopped. A `seekdir(3)` to such a
position starts at the first of them.

## The kernel floor is the kernel of record

One kernel version is supported, 7.4 at present. `hammer2_os.h` refuses an older
one with an `#error`. No file of the driver checks for a version besides; one old
check is left in the SHA-256 header, `src/sys/crypto/sha2/sha256.h`. The floor moves
when a new kernel is released.

It was 6.15 at first, with version checks for newer features. Building for
6.15 cost a day for a kernel that nobody ran, and code with version checks is not
what the kernel accepts. Support for older kernels is planned for after the
development, as a separate layer; [the roadmap](README.roadmap.md) has that
decision.

## The synchronization pass reads a snapshot

DragonFly copies a MASTER to a SLAVE while the MASTER changes. Here each pass
takes a snapshot of the MASTER, copies that, and deletes it. The copy is then a
state the MASTER really had. `sync_snapshot=0` brings DragonFly's way back, which
is also used where no snapshot can be taken. [SYNC_DESIGN.md](SYNC_DESIGN.md) has
the design.

| part | what it does |
|---|---|
| **Two snapshots** | the source, `<pfs>.h2sync-src`, on the MASTER, and the target, `<pfs>.h2sync-tgt`, on the SLAVE. The target is the last good copy: it is kept until a pass is verified, and through a crash or an unmount |
| **Idle test** | no pass is made while the MASTER's root is what the last verified pass copied |
| **Verification** | a pass that changed something runs again over the same snapshot, three times at most, until a round finds nothing to do |
| **Newer keys** | what is newer on the SLAVE than in the snapshot was written meanwhile and is kept; the next pass looks at it again |
| **Pruning** | a pass may skip index blocks that have not changed since the last verified one. It is off by default and always on for a lease replica. Every so often a pass compares everything and turns pruning off if it finds a difference. `sync_prune` marks the kernel as tainted when set, because nothing stops others from writing to an ordinary SLAVE |

What else differs from DragonFly:

- **A SLAVE's error stays the SLAVE's.** DragonFly adds it to the answer of the
  call, though the MASTERs agreed.
- **A change that only one side got** leaves equal transaction numbers over
  different contents. The driver remembers it for each SLAVE and compares
  everything twice. A crash or an unmount before that forgets it.
- **The next inode number** is read when an element joins, not when the PFS is
  mounted. DragonFly's way wrote 0 after a pass on an unmounted PFS, and new
  files then got the numbers of old ones. A create that meets a used number takes
  another.
- **An inode removed during a pass** ends the pass and not the machine.
- **The flush at the end of a pass** marks the path to every inode it copied
  first, inside its own transaction. A sync beside it had cleared those marks,
  and the copy was lost at the unmount.
- **The lock order** is `s_umount`, `hammer2_mntlk`, `bulklk`. The snapshot ioctl
  therefore syncs before it takes `bulklk`.

Each pass over a changed MASTER costs the space of a snapshot until bulkfree
runs, about 18 blocks of 64 KiB in the test. A quiet one costs nothing.

## Seeking and mapping a file

`SEEK_DATA`, `SEEK_HOLE` and FIEMAP are written for Linux. Of the BSDs only
FreeBSD's port has the first two, and none has FIEMAP.

**They do not use iomap**, the usual way on Linux. File data is not read through
iomap here (the roadmap has that decision), and a compressed block has no place on
the disk that iomap could describe.

- The driver walks the file's block tree itself, from the position asked for, and
  stops at the answer. A `SEEK_HOLE` skips an index block whose counter says that
  it is full, if nothing under it is changed and no other MASTER has to agree.
- A block that is written and has not reached the tree is only in the page cache,
  so the cache is asked too. For a hole the tree is read again after that. A store
  through a mapping between the two reads can be missed, as with iomap.
- After a failed writeback every cached page counts as data. Otherwise `cp` left
  the block out and reported success.
- With several MASTERs each walks its own tree, and the answers must be equal. If
  not, a slower scan decides key by key. A PFS with a MASTER on another computer
  always takes that scan.
- The file's `i_rwsem` is held shared for the whole call, as in btrfs, XFS and
  ext4, so a writer to the same file waits for it.
- A block table that contains itself is refused after sixteen levels.

One question is open: on a PFS with several devices, FIEMAP gives an address
without saying on which device it lies.

## A key the masters disagree on

DragonFly steps over a key on which the MASTERs do not agree, with the comment "a
repair is needed, for now we loop". A read then returned zeros where a block was,
and a small write could store those zeros. Here:

| the MASTERs | the answer |
|---|---|
| have the key at different transaction numbers, or some have it and some do not, with no majority | `EIO` |
| none has it, or a majority of three or more does not | the key does not exist |
| one of them failed with an error and the rest are no majority | that error |

The same holds for lookups, listings, seeks and the synchronization pass. What
repairs such a block is in the cluster design; until then it answers `EIO`.

**A write under way is not a disagreement.** The copies are written one after the
other, so a reader can meet a change on one of them alone. Each inode therefore
has an order lock, `xop_sem`. An operation that changes a tree holds it for
writing while it goes over the copies, and so does the flush of an inode. A
reader that meets a disagreement takes it for reading and asks once more; if the
MASTERs still differ, it is real.

- A block write on a PFS with one copy takes it for reading only, so that several
  can run side by side.
- A lookup waits for the inode it found, not for the directory.
- An unlink holds the order of the directory and of the file, or a sync between
  the two copies left an inode without a name.
- The flush of the PFS root is not ordered. No reader compares it.
- `FIBMAP` can report no error and says "no block" there.
- On a debug build with lockdep, `order_check` counts changes made without the
  lock.

**A small write into a block goes through the same reading.** If the page cache
holds only part of a block, the rest is read by agreement of the MASTERs and then
written to all copies. Before, each copy filled in its own old bytes, and a
disagreement or an old SLAVE was hidden under one new transaction number.

Three cases have not been tested: a second reading of a lookup by number, an old
volume whose inodes lie in their directory, and the first index block of a file
appearing on one copy before the other.

## The sync holds the PFS root's entries until their inodes are written

DragonFly's sync writes the inodes first and the PFS root last. If a program
creates, renames or removes a file in the root between the two, the root is
written with a name whose inode is not. A snapshot taken there keeps that name,
which cannot be opened. DragonFly 6.4 shows it on its own disks.

Here the sync looks at the root once more, with its lock held. If it was changed,
the sync starts again for those inodes, eight times at most, with the root open to
others; after that it keeps the root closed until it is written. The limit of
eight was measured: closing the root at once allowed fewer changes than DragonFly
does, and no limit let one sync take 6.4 s.

A restart takes only the inodes that depend on each other. Two moves of
directories can depend on each other without sharing an inode, so a directory
that gets a new parent is always taken along.
`script/sync-root-entry.sh` tests both, and the change is prepared for DragonFly
in `doc/upstream/`.

## What a cluster member keeps in memory is asked for again

A member of a cluster keeps names, attributes and pages in memory while another
computer writes. DragonFly planned a cache protocol for this (CCMS) that is not
used. Here a PFS has a generation number, and what was read under an older one is
checked again. [LEASE_PROTOCOL_DESIGN.md](LEASE_PROTOCOL_DESIGN.md) says when it
changes.

- The check is made where Linux allows one: when a name is looked up, and when a
  file is read, mapped or asked for its attributes. A fault on an existing mapping
  is not checked, because it holds a lock that a request to another computer must
  not wait under.
- The functions that check names are set only on a PFS with a peer. overlayfs
  takes a filesystem that has them for a network one and refuses it as an upper
  layer.
- The root of the mount can always be asked for its attributes, even without the
  peer, because `umount(8)` asks first.

## A root fsync no longer moves the slot a snapshot copies

A snapshot copies a slot in the root inode that holds the state of the last sync.
DragonFly also writes that slot when a program syncs the root directory, which
does not write the inodes of its names. A snapshot at that moment kept names
without inodes, in 20 of 20 tries on one test kernel and 19 of 20 on another.
Programs that rename a file into place and sync the directory do exactly this.

Now only the last flush of a whole sync writes the slot, marked `XXX`. The change
is prepared for DragonFly in `doc/upstream/`.

## A commit writes the device's cache itself

`sync_blockdev()` sends one request for each dirty buffer and is slowed by the
kernel's writeback limits, although somebody waits. `hammer2_dev_write_start()`
walks the same folios, sends neighboring blocks as one request, and marks them as
urgent, as ext4's journal does.

A commit sends its blocks to every device, prepares the header meanwhile, and
waits once for everything. The header is written after that and after the flush of
the disks' caches, so the order of the blocks among themselves does not matter.

## What of a file's data a commit writes

DragonFly's sync writes all changed data of every file it takes. With `fsync`
built on it, a small save waited for other programs: 58 seconds beside one that
filled a 100 MB/s disk.

**A commit writes only the part by which a file has grown** since its last commit
(`sync_size`). That part must go with the new size, or a crash would leave zeros
at the end of the file. Everything else belongs to whoever asked: `fsync(2)`
writes its file first; `sync(2)`, `syncfs(2)`, a freeze, a snapshot, an unmount
and the syncer's own round write all files first. ext4 reaches the same with a
second size that it raises when the blocks are allocated.

**A writer that is faster than the disk is slowed during a sync**, to an eighth of
the disk's speed (`hammer2_sync_pace()`), once more than 64 MiB of it are
unsaved. Without this a `sync(2)` never catches up. ext4 lets such a writer wait
until the disk is done. Stores through a mapping are not slowed.

**At most a quarter of a second of writes is on its way to the disk**, 4 MiB at the
least (`hammer2_write_room()`), because a page on its way cannot be changed. An
`fsync(2)` does not have to wait for that. The limit also holds where no
program saves, from 4 MiB on, and there for the tasks of a commit and for the blocks
it has named: sent by its last step alone, they made 46 of the 170 ms of a sync after
80,000 new files a wait for a disk that had been idle until then.

### What of the device's page cache a commit sends

Small files, compressed blocks and inodes reach the disk through the device's
page cache. A commit needs only those that its header names. A block that nothing
points at yet carries a flag on its folio (`owner_2`), and the commit passes over
it. The flag is taken away when a table or an inode names the block. Without this
a 4 KiB save beside a large copy sent 30 to 139 MiB of the copy first.

### Who waits beside a program that saves

What other programs leave unwritten is what a save has to wait for. So for 30
seconds after an `fsync(2)` these rules hold for all writers to the device:

- A write that makes a file longer waits, a second at most, while more than a
  second of the disk's work is unwritten, or 32 MiB if that is more. From half of
  it on the data is sent. Changes inside a file do not count, since they would be
  sent again and again.
- The speed of the disk is measured by the driver, from the time the disk was
  busy. The kernel's estimate begins at 100 MB/s, which is too low for a fast one.
- A write to a file waits, a second at most, while a commit takes what that file
  has grown by.
- Blocks of small files are sent on to the disk as soon as there is room.
- A group of files that is too large for one commit is written ahead of it.

Without a program that saves, none of these holds. `script/commit-group.sh` tests
what is on the disk afterwards.

## Which code checks a block

When the module loads, it times its own versions of XXH64 against the kernel's,
one with four lanes in a vector register and one that sums eight blocks at once,
and uses each where it is faster and gives the same sums. In a context that may
not use vector registers the kernel's version is used. A debug build computes
every sum twice.

A block in the device's cache remembers which of its quarters have passed, so an
index block that did not change is not summed again. The checksum of the volume
header covers 64 KiB, of which a commit changes 8, and the part between is kept.

## Whether a block is worth compressing

DragonFly tries every block until eight have failed, then one in eight. A try
that fails costs much where the bytes are nearly random. Here 4 KiB of the block
are compressed first, and the whole block only if they shrink by a quarter
(`hammer2_compress_probe()`). About one in a hundred of the blocks that LZ4 would
halve is missed and stored as it is, which every reader accepts.

## When a block is compressed again

A block takes a power of two on the disk, so one that LZ4 leaves just above such a
step takes nearly twice its size. If it is within two fifths of the step below
(one fifth where LZ4 did not halve it), the kernel's LZ4 HC tries again and writes
the same format. That takes several times the work, so it is done only where
nobody waits: when the kernel writes old data back, and in the syncer's own round.
An `fsync(2)`, a `sync(2)` or a waiting writer never starts it, but can meet a
round that has begun and then waits for the blocks that round has taken.

## How a save compresses a block it has saved before

A program that adds to its log and saves each time had the log's last block
compressed whole at every save. Now the compressed form is kept with a copy of its
input, for eight blocks at most. The next save compares the bytes before its first
change with that copy, keeps the compressed part up to there and compresses the
rest behind it (`hammer2_compress_join()`). The result is an ordinary LZ4 block.
Because the comparison alone decides, nothing has to be dropped when a file
changes. A save that reaches the last 4 KiB of a block compresses it whole, so a
finished block is not larger than before.

## Blocks compressed side by side

Writeback gathers up to eight blocks, and the caller and up to seven helpers
compress them before they are written (`hammer2_compress_begin()`). DragonFly's
strategy threads do the same. A helper that has not begun when the blocks are done
is taken back, so that writeback for freeing memory never waits for a worker to be
found.

In a long writeback the helpers begin on the next eight blocks while the last eight
are written, since one task places and writes them in the order of the file
(`hammer2_write_pipe()`). 256 MiB of programs reached the disk in 80 ms and not 95
with LZ4, and in 1.26 s and not 1.71 with zlib.

## The shape of the inode index

New inode numbers rise, and splitting a full index block in the middle would leave
each half empty for ever. A run of 128 new numbers gets an index block of its own
while there is room for one.

The index blocks of a file keep DragonFly's size, 16 KiB. Blocks of 4 and 8 KiB
were built. They wrote 19 and 15 percent less for a small `fsync(2)`, but cold
reads and the `fsync` itself took more instructions, so both were taken out again.

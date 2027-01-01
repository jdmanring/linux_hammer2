# Architecture

How the DragonFly source is carried on Linux: what is carried, what is
shimmed, and where the boundary is. `doc/IO_MODEL.md` covers
the I/O layer, and `doc/GLOSSARY.md` explains the words: chain, XOP, PFS,
freemap.

## System Topology and Data Flow

```
+-----------------------------------------------------------------------+
|                        Linux VFS                                      |
|   (open, read, write, mmap, ->fsync, ->freeze_fs, NFS file handles)   |
+-----------------------------------------------------------------------+
                                   |
                                   v
+-----------------------------------------------------------------------+
|                 VFS entry points (the port's own half)                |
|   - hammer2_vfsops.c   (mount API, superblock operations)             |
|   - hammer2_vnops.c    (inode, file and address-space operations)     |
|   - hammer2_strategy.c (read_folio, readahead, strategy XOPs)         |
|   - hammer2_export.c   (export_operations, file handles)              |
|   - hammer2_savelog.c  (fsync by one write, and its replay)           |
+-----------------------------------------------------------------------+
                                   |
                                   v
+-----------------------------------------------------------------------+
|                 DragonFly HAMMER2 core (carried)                      |
|   - hammer2_chain.c   (block reference tree, modify, lookup, delete)  |
|   - hammer2_inode.c   (inode lifecycle, direct data, PFS root create) |
|   - hammer2_flush.c   (topology flush, mirror_tid advancement)        |
|   - hammer2_freemap.c (block allocator)                               |
|   - hammer2_xops.c    (XOP backends, scanall)                         |
+-----------------------------------------------------------------------+
           |                                           |
           v                                           v
+-----------------------+                   +---------------------------+
| Synchronization pass  |                   | Cluster message core      |
|   - hammer2_synchro.c |                   |   - kern_dmsg.c (dmsg)    |
|   - .h2sync-src/-tgt  |                   |   - hammer2_iocom.c       |
|   - Lever 1a/1b walks |                   |   - hammer2_remote.c      |
|                       |                   |   - over a TCP socket     |
+-----------------------+                   +---------------------------+
           |                                           |
           +-----------------------+-------------------+
                                   |
                                   v
+-----------------------------------------------------------------------+
|                      Boundary I/O                                     |
|   - hammer2_io.c      (64 KiB physical buffers, dio hash)             |
|   - hammer2_ondisk.c  (device open, volume header verification)       |
+-----------------------------------------------------------------------+
                                   |
                                   v
+-----------------------------------------------------------------------+
|                   Linux block layer and storage                       |
|               (submit_bio, hammer2_bio_wait, physical disks)          |
+-----------------------------------------------------------------------+
```

`hammer2_os.h` and `hammer2_compat.h`, the shim, sit beside the stack
rather than in it: `hammer2.h` includes them, so both halves are built
on them. The message core reads and writes its socket through the
shim's wrappers over `kernel_read()` and `vfs_iter_write()`, not through
`hammer2_io`.

The lease that lets one of a cluster's masters write
(`doc/LEASE_PROTOCOL_DESIGN.md`) has no file of its own. Its commands,
its election and its clock are in `hammer2_remote.c`, the replica's
side of it is the synchronization pass in `hammer2_synchro.c`, and the
VFS half calls in at three places: the mount and the remount ask for
the term, `fsync` and `syncfs` wait for a replica, and the entries that
read or write test whether the term was lost.

## Where a first reading starts

The module is some fifty thousand lines and most calls pass through a
few symbols. The table names them by what a reader is looking for.
The names are checked against the source by hand when this page is
edited and by no gate, so trust a `git grep` over this table when the
two disagree.

| looking for | start at | in |
|---|---|---|
| the block tree: one node, its lookup and its copy-on-write | `hammer2_chain_t`; `hammer2_chain_lookup()`, `hammer2_chain_modify()`, `hammer2_chain_create()`, and `hammer2_chain_create_indirect()`, which gives a full parent the indirect block its next child needs | `hammer2.h`, `hammer2_chain.c` |
| the integer types a signature is written in, and the media structures they index | `hammer2_tid_t`, a transaction id, `hammer2_off_t`, a media offset, and `hammer2_key_t`, a key, are each a `uint64_t`; the low six bits of a block reference's `data_off` hold the block's size as a power of two. `hammer2_blockref_t` is one pointer of the tree. `hammer2_inode_meta_t` is the first 256 bytes of an inode on media, the fields `stat` and the ioctls report. `struct hammer2_volume_data` is the volume header, 64 KiB, kept in up to four copies | `hammer2_disk.h` |
| holding a chain, an inode or a transaction across a call | `hammer2_chain_ref()` and `hammer2_chain_drop()` count a chain; `hammer2_chain_lock()` and `hammer2_chain_unlock()` lock it, and the lock's `HAMMER2_RESOLVE_*` argument says whether its block is read in. An inode has the same four as `hammer2_inode_ref()`, `hammer2_inode_drop()`, `hammer2_inode_lock()` and `hammer2_inode_unlock()`. `hammer2_trans_init()` and `hammer2_trans_done()` bracket any operation that modifies | `hammer2_chain.c`, `hammer2_inode.c`, `hammer2_flush.c` |
| an inode, and its chain on each element of a cluster | `hammer2_inode_t`; `hammer2_inode_get()`, `hammer2_inode_chain()` | `hammer2.h`, `hammer2_inode.c` |
| a PFS in memory, one per cluster id whatever the number of devices holding an element of it | `hammer2_pfs_t`; `hammer2_pfsalloc()` | `hammer2.h`, `hammer2_vfsops.c` |
| a PFS made, snapshotted or deleted on the media | `hammer2_ioctl_pfs_create()`; `hammer2_pfs_snapshot()`, which the snapshot ioctl, the synchronization pass and a peer's request all reach; `hammer2_pfs_delete_byname()` | `hammer2_ioctl.c` |
| a device, and the mount that opens it | `hammer2_dev_t`; `hammer2_get_tree()`, `hammer2_open_devvp()`; `hammer2_unmount_helper()` takes a mount off its PFS and lets go of the devices behind it, at an unmount and for a mount that failed part way | `hammer2.h`, `hammer2_vfsops.c`, `hammer2_ondisk.c` |
| one operation run on every element and its answers collected | `hammer2_xop_head_t`, which every operation's structure begins with, `hammer2_xop_t`, the union of those structures, and `hammer2_thread_t`, which holds an element's index and the queue of operations waiting for it; `hammer2_xop_alloc()`, `hammer2_xop_start()`, `hammer2_xop_feed()`, `hammer2_xop_collect()`, `hammer2_xop_retire()`; the quorum that judges the answers, `hammer2_cluster_check()` | `hammer2_admin.c`, `hammer2_cluster.c`; the backends are `hammer2_xops.c` |
| a commit | `hammer2_vfs_sync_pmp()`, whose flush operation, `hammer2_xop_inode_flush()`, runs `hammer2_flush()`; it runs from the syncer, `sync`, an unmount and a save | `hammer2_vfsops.c`, `hammer2_flush.c` |
| a save: `fsync`, `fdatasync`, a write under `O_SYNC` | `hammer2_vop_fsync()`, then `hammer2_fsync_file()`, which writes the file's dirty pages, then `hammer2_fsync_commit()`, which runs one `hammer2_vfs_sync_pmp()` for all the callers waiting at that moment and says how much of the PFS it must take in | `hammer2_vnops.c` |
| a file's changed data on its way to the disk | `hammer2_writepages()`, which the kernel calls first; it starts `hammer2_xop_strategy_write()`, which hands each block to `hammer2_write_file_core()` to be compressed, matched against a block already stored, or written | `hammer2_vnops.c`, `hammer2_strategy.c` |
| the block allocator | `hammer2_freemap_alloc()`, called by `hammer2_chain_modify()` and `hammer2_chain_resize()` alone; `hammer2_bulkfree_pass()` gives blocks back | `hammer2_freemap.c`, `hammer2_bulkfree.c` |
| a block's bytes meeting Linux memory | `hammer2_io_t`, one 64 KiB buffer of a device; `hammer2_io_getblk()`, `hammer2_io_putblk()` | `hammer2.h`, `hammer2_io.c` |
| memory, and what an error is inside the module | `hmalloc()` and `hfree()` are the core's allocator over `kvmalloc()`. The core returns `HAMMER2_ERROR_*` bits, `hammer2_error_to_errno()` turns them into a positive errno, and the entry the VFS calls negates it | `hammer2_os.h`, `hammer2.h` |
| the pass that copies a master to a slave | `hammer2_primary_sync_thread()`, the thread; `hammer2_sync_pass_snap()`, one pass against a snapshot of the master; `hammer2_sync_slaves()`, the compare and copy of one inode | `hammer2_synchro.c` |
| an element on another host | `hammer2_remote_xop()` sends an operation to the peer and feeds its answer to the quorum; `hammer2_remote_rcvmsg()` is where the reader thread hands over a frame the peer sent | `hammer2_remote.c` |
| the lease | `hammer2_lease_elect()`, called by `hammer2_get_tree()` and `hammer2_reconfigure()`, whose one attempt is `hammer2_lease_elect_once()`; `hammer2_lease_grant()`, the voter's answer; `hammer2_lease_ack_wait()`, called by `hammer2_vop_fsync()` and `hammer2_sync_fs()`; `hammer2_lease_down()`, the test for a lost term | `hammer2_remote.c` |

### Small calls you meet everywhere

These have many callers, and somebody who reads the code for the first time stops at
each. Most have a comment above them with the detail.

| call | what it does, and when you need it |
|---|---|
| `hammer2_voldata_lock()`, `hammer2_voldata_unlock()` | hold the volume header in memory, the rows of a cluster included. Its place in the order of locks is [below](#the-order) |
| `hammer2_xop_gdata()`, `hammer2_xop_pdata()` | the bytes of the block an operation found, and their release. Between the two the buffer stays; after the second, do not read the pointer |
| `hammer2_dev_is_conn()` | true for the device that stands for a host at the other end of a link. It has no disk under it, so ask before anything that reads or writes the disk |
| `hammer2_remote_dev_ref()`, `hammer2_remote_dev_drop()` | count such a device, which is freed at the last drop |
| `hammer2_chain_setflush()` | marks the way from a changed block up to its inode or volume root, so that the next commit finds it. The commit does not see a change without it |
| `hammer2_chain_delete()` | takes one block out of its parent. It does not go down into what the block holds |
| `hammer2_pfs_memory_wait()` | stops a caller while too many changed inodes or blocks wait for a commit. The calls that make, remove or change files use it |
| `hammer2_pfs_wbegin()`, `hammer2_pfs_wend()` | count in and out a writer that the kernel does not know of, the synchronization thread for example, so that a freeze waits for it. `EBUSY` means that the volume is frozen |
| `hammer2_nofs_enter()` | every lock of the type `hammer2_mtx` enters it, and the unlock leaves it. An allocation made in between may not call back into a file system |
| `hammer2_folio_big()` | true for a page-cache folio of several blocks, each of which is read and written by an operation of its own |
| `hammer2_debug_hold()` | the wait behind every `..._hold_ms` of [PARAMETERS_DEBUG.md](PARAMETERS_DEBUG.md) |

## The rule the whole port turns on

The filesystem core is DragonFly's and is kept readable as DragonFly's. The
Linux work lives in a shim beneath it, so that a diff against upstream shows
the port and not a rewrite, and so Kusumi can take a fix in either
direction.

Concretely: a change to `hammer2_chain.c` that upstream would not recognize
is a defect here even when it works. Where Linux and DragonFly disagree, the
shim absorbs it. Where the shim cannot, the site is marked `/* Linux */` on
the line and `XXX` if it is a compromise rather than a translation.

## Layers

    src/sys/fs/hammer2/     the filesystem, DragonFly's, minimally touched
    src/sys/fs/hammer2/hammer2_os.h      OS primitives: locks, malloc, print
    src/sys/fs/hammer2/hammer2_compat.h  kernel look-alikes: KKASSERT, atomics
    src/sys/sys/{queue,tree}.h           vendored BSD data structures

The two-file shim split is Kusumi's, from the FreeBSD and NetBSD ports, and
it is followed here rather than invented: `hammer2_compat.h` holds things
that look like DragonFly kernel facilities and are implemented on Linux
primitives, `hammer2_os.h` holds the primitives themselves. Section order
inside `hammer2_os.h` follows the other ports exactly, so this file and
theirs read side by side.

## The vendored headers must not collide with the kernel's

`src/sys/sys/queue.h` and `tree.h` are BSD's, and the kernel has its own
macros with the same names. Any collision is latent rather than loud:
`hammer2_io.c` includes kernel headers after the vendored ones, so a
BSD definition is live for the rest of the translation unit and the break
appears somewhere unrelated to either file.

Two were found on 2026-08-25 by compiling with a second compiler and a
`W=1`-class warning set: `LIST_HEAD` and `RB_ROOT`, both real kernel macro
names, both actually used. They are `BSD_LIST_HEAD` and `BSD_RB_ROOT` now.
An earlier instance, `__unused`, had already been found the same way.

The rule this leaves: nothing in `src/sys/sys/` may define a name the kernel
defines. `script/test-syntax.sh` compiles with both compilers and fails on
any warning in a file under `src/`, which is what keeps the class closed.

## Object and lifetime model

Three objects matter and only one of them is ours.

`hammer2_chain` is the core's, carried byte for byte except for the
`XXX` lines the origin table lists, and its lifetime is DragonFly's.

`hammer2_io` is the boundary object. It wraps one 64 KiB physical buffer and
is where the core's blocks, metadata and data, meet Linux memory; the
write path also hands the core a file folio's address for the block it
writes. See `doc/IO_MODEL.md`
for its lifetime, which is where the port's real design decisions are.

`hammer2_dev` holds the per-device state, the `struct file` for each
volume and the dio hash under its one `iohash_lock`, which
`doc/IO_MODEL.md` explains against DragonFly's lockless io layer. A
block device's `hammer2_dev` lives from the first mount of a PFS on it
to the last unmount; a cluster link has one with no media, the
connection device,
made at the link's first registration and freed after its last chain,
which the chain cache and the inode clusters can hold past the link. After each unmount `hammer2_kill_sb()`
prints the module's allocation counters, which describe the whole
module rather than that superblock; `test-enospc.sh` prints the line
when a run fails and asserts nothing on it.

## Locking

`hammer2_mtx_t`, the chain lock and the inode lock, is DragonFly's `mtx`
carried as a primitive of the shim's own: the lock word in DragonFly's
layout, the exclusive bit over a count that is the shared holders or the
exclusive holder's depth, an owner, and one wait queue, annotated for
lockdep as a sleeping lock. It was a `rw_semaphore` inside a wrapper
until 0.9.6, and the wrapper was removed because the core asks three
things of this lock that a semaphore does not promise: who holds it,
an upgrade that turns the sole reader into the writer in one compare
and swap ahead of any queued writer, and recursion by the exclusive
holder. Each had been patched onto the semaphore separately as a mount
or a tree found it, and the upgrade ended up reading a count layout the
kernel keeps private, which is what made the semaphore go.
`README.porting.md`'s "Locks" section has the three answers that were
tried and why each fell. Its calls are `hammer2_mtx_ex()`,
`hammer2_mtx_sh()` and `hammer2_mtx_unlock()` in `hammer2_os.h`, and
`hammer2_chain_lock()` and `hammer2_inode_lock()` are where the core
takes it.

Recursion is what DragonFly does: the exclusive holder's re-lock adds
one to the count, and a lock initialized without `hammer2_mtx_init_recurse()`
that recurses warns once and is admitted rather than hanging. The path
that needs it is `hammer2_chain_lookup()` returning the inode chain
itself for a DIRECTDATA inode, which the first buffered write to a
small file reached. The shared side does not recurse under an exclusive
hold, on DragonFly either.

`hammer2_spin_*` is a `rw_semaphore`, not a `spinlock_t`, as FreeBSD's
`sx(9)` mapping sleeps too. Its calls are `hammer2_spin_ex()` and
`hammer2_spin_unex()`, and `hammer2_spin_sh()` and `hammer2_spin_unsh()`
for the shared side. An audit of the acquire sites found none
under an I/O completion; `script/hammer2-spin-audit.py` is the tool, and
no gate runs it over the tree, so a site added since is unaudited.

`hammer2_lk_t` is the third family, DragonFly's `lockmgr(9)` lock as a
bare `rw_semaphore` that is only ever taken for writing
(`hammer2_lk_ex()`, `hammer2_lk_unlock()`). A device has three, over
its volume header and its bulkfree (`vollk`, `bulklk`, `bflk`). A PFS
has one over its transaction flags and one that lets a single `fsync`
commit at a time (`trans_lock`, `fsync_lock`). A chain has `inp_lock` over
its I/O-in-progress bits. The module has `hammer2_mntlk`, the one lock
over its lists of devices and PFSes. Mount, remount, unmount, the PFS
ioctls and the lease's election take `hammer2_mntlk` and wait for it.
The module's own threads and work items, the synchronization thread
and the cluster link's among them, take it with `hammer2_lk_tryex()`
and retry or give the attempt up when refused, because an unmount
stops them while it holds the lock. Each initializer is a macro with
its own static key, so lockdep classes these locks by call site; the
comments in `hammer2_os.h` have both reasons.

### The order

Take locks from the top of this table down. While you hold one, never wait for
one above it: use the `tryex` form, and give up or start again if it is refused.

| | lock | covers |
|---|---|---|
| 1 | `s_umount`, the VFS's | a mount, a remount, an unmount, a `sync` |
| 2 | `hammer2_mntlk` | the lists of devices and PFSes |
| 3 | `bulklk` of the device | a bulkfree or a snapshot |
| 4 | `fsync_lock` of the PFS | one commit of `fsync` at a time |
| 5 | the VFS's locks of the directory, then of the file | the operation the VFS called |
| 6 | a transaction, `hammer2_trans_init()` | a wait and not a lock, so lockdep does not see it |
| 7 | the inode, `hammer2_inode_lock()` | its settings and its cluster |
| 8 | `xop_sem` of every inode the XOP names, in the order of their addresses | the order of changes to one inode |
| 9 | chains of the file tree, `hammer2_chain_lock()`, the parent before the child, each with its `diolk` | the block tree and its data |
| 10 | chains of the freemap, the same way | which blocks are free |
| 11 | the block cache: the lock of the hash, then the one of the block (`hammer2_io_t`) | blocks of the device |
| 12 | `vollk`, `trans_lock` and every `hammer2_spin_*` | one field or list each; no other lock of this table is taken under them |

Of two chain spins (`core.spin`) the child's comes first. `hammer2_mntlk` is not
held while an `fsync` commits.

The order was read from `/proc/lockdep` of debug kernels that had run the
write, rename and crash tests: every pair of these locks that they took
agrees with it. The place of `bulklk` is from
[README.porting.md](README.porting.md), "The synchronization pass reads a
snapshot", since those tests take no snapshot.

To check a change, run its test on the debug kernel. A report of `possible
circular locking dependency` names the two places. Lockdep cannot see two
things: a wait for a transaction, and two locks of one class, which is why
chains carry their level.

## Build knobs

`HAMMER2_INVARIANTS` turns on `KKASSERT` and `KASSERTMSG`.
`HAMMER2_MALLOC` turns on the allocation leak counters.
`HAMMER2_ATIME` stores the atime a read stamps and reports it, rather than
the mtime in its place. HAMMER2 does not maintain atime. DragonFly returns mtime for it, with
its set path disabled, and all three BSD ports return mtime unless this
knob is set, so the default here does the same. The knob here goes one
step past theirs, since a build that reported the
stored atime without storing a read's read the create's back after every
remount.

These three are the knobs a user builds with, and all three are
Kusumi's names from the other ports. Do not add one that none of them
has without saying why in the same commit. The Makefile also defines test builds. Never install one: nothing stops
you, since `make install` installs the last module built. They are
`HAMMER2_LOCKDEBUG` for the fault and probe parameters,
`HAMMER2_CCMS_LOCKTEST` for two kernel threads taking the CCMS lock,
`HAMMER2_CONNWAIT` and `HAMMER2_CLOSEWAIT`, two delays, and negative
controls such as `HAMMER2_FOLIO_CONTROL` and the `HAMMER2_NO*` set,
each of which takes back a check so that a harness can show the check
is what passes it. Some of the `HAMMER2_NO*` flags reach the code as a
`HAMMER2_CTL_` constant of the same name, 1 or 0, defined in
`hammer2_os.h`, so that the refusal each takes back stays one
condition in the code; the rest are tested where they act.

Two switches are set by no make variable. `HAMMER2_FOLIO_SAMPLE` is
defined in `hammer2.h` when the kernel has lockdep or KASAN, and
compiles the write path's sample: each block hashed before and after
the core reads it, and a difference counted in the read-only parameter
`folio_changed`. `HAMMER2_SCAN_DEBUG` is DragonFly's, around counters
in `hammer2_flush.c`, and nothing here defines it.

## The mount, and what is deliberately not `get_tree_bdev()`

`hammer2_vfsops.c` is a rewrite with a carried body: FreeBSD's one
`hammer2_mount()` maps onto `->init_fs_context`, `->parse_param`,
`->get_tree` and a fill-super, with `MNT_UPDATE` split off to
`->reconfigure`. HAMMER2 spans up to `HAMMER2_MAX_VOLUMES` devices and
the carried `hammer2_open_devvp()` opens all of them with the superblock
as holder, so the port does not use `get_tree_bdev()`, which opens
exactly one device and takes `sb->s_bdev` for it; it follows btrfs, the
multi-device filesystem in tree, with `sget_fc()` and no `sb->s_bdev`.
The PFS half below the entry is DragonFly's and reads against the BSD
ports. The file's opening comment collects the differences.

`doc/README.status.md` is the authority on what is done, and its origin
table has a row for every file here. The `DEFER` markers are collected
in that document's ledger, which
`test-inventory.sh` compares against the source in both directions.


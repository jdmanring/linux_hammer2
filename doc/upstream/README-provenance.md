# Faults found here that others share

Most of this driver is code from DragonFly BSD, and Tomohiro Kusumi's ports to
FreeBSD, NetBSD and OpenBSD ("the ports") share it. So a fault found in that code
here is often in the others too. This page lists 44 faults. **None has been sent
yet**; the maintainer sends them.

| word | meaning |
|---|---|
| patch | a change that can be applied to that system. Most have not been compiled there, and the section says so |
| note, report, question | a text for the developers, without a patch |
| seen on | where the fault was made to happen. "This driver" means that the others have the same lines, and nobody ran them there |

Each name leads to the details: which versions were read, on which day, and what
was searched for an earlier report.

## The list

### Can lose or damage files

| name | what goes wrong | in | what is here | seen on |
|---|---|---|---|---|
| [freemap-adjust-marks](#hammer2_freemap-adjust-marks) | after a crash, a mount marks the wrong blocks as used, and later writes can go over existing files | DragonFly, 3 ports | 2 patches | this driver, DragonFly 6.4 |
| [vfsops-recovery-error-ignored](#hammer2_vfsops-recovery-error-ignored) | when that repair after a crash fails, the volume is used all the same | DragonFly, 3 ports | note | this driver |
| [flush-one-disk-flushed](#hammer2_flush-one-disk-flushed) | a commit empties the write cache of the first disk only, on a volume of several disks | DragonFly, 3 ports | patch for DragonFly | this driver |
| [flush-skip-header-on-failed-cache-flush](#hammer2_flush-skip-header-on-failed-cache-flush) | when a disk fails to empty its write cache, the new volume header is written anyway | DragonFly, 3 ports | 2 patches | this driver |
| [vfsops-sync-root-bounded-restart](#hammer2_vfsops-sync-root-bounded-restart) | a sync can save a name before the file it names. A snapshot of that moment keeps names that do not open | DragonFly, 3 ports | 2 patches | this driver, DragonFly 6.4 |
| [flush-snapshot-slot-fssync-only](#hammer2_flush-snapshot-slot-fssync-only) | a snapshot taken beside an `fsync` of the root directory can keep such names too | DragonFly, 3 ports | 2 patches | this driver |
| [xops-dropped-statuses](#hammer2_xops-dropped-statuses) | on a full volume, several changes fail and are reported as made | DragonFly, 3 ports | note | this driver |
| [strategy-dedup-in-place](#hammer2_strategy-dedup-in-place) | writing to a file in place can change a block that another file shares | DragonFly, 3 ports | note | this driver |
| [vnops-move-order-across-restart](#hammer2_vnops-move-order-across-restart) | a power cut between two moves of directories can leave them out of reach | DragonFly, 3 ports | note | this driver |
| [chain-unreadable-block](#hammer2_chain-unreadable-block) | five faults around a block that cannot be read: a damaged block is saved again with a check code that fits it, and a `sync` may never end | DragonFly, 3 ports; one of the five in the ports alone | note | this driver |
| [synchro-table-of-another-inode](#hammer2_synchro-table-of-another-inode) | a synchronized copy can mix up two files that have the same number | DragonFly | note | this driver |
| [vfsops-next-inode-number-unmounted](#hammer2_vfsops-next-inode-number-unmounted) | in a copy that was never mounted, a new file can get the number of an old one | DragonFly; the ports have the lines but do not reach them | note | this driver |
| [vnops-fsync-root-topology](#hammer2_vnops-fsync-root-topology) | a file saved with `fsync` can be gone after a power cut | DragonFly, 3 ports | note | DragonFly 6.4.2, five times of five |
| [chain-resize-one-allocation](#hammer2_chain-resize-one-allocation) | a block saved at another size takes its space twice until the next bulkfree | DragonFly, 3 ports | 2 patches | this driver, which lost writes by it |

### Can stop or crash the kernel

| name | what goes wrong | in | what is here | seen on |
|---|---|---|---|---|
| [chain-create-keep-caller-chain](#hammer2_chain-create-keep-caller-chain) | on a full volume, a lock is never given back | DragonFly, 3 ports | 2 patches | this driver |
| [chain-repchange-release-reptrack-spin](#hammer2_chain-repchange-release-reptrack-spin) | a lock is never given back when an index block is removed | 3 ports; fixed in DragonFly | patch for the ports | DragonFly, its issue 3353 |
| [vfsops-fixup_pfses-continue-loop](#hammer2_vfsops-fixup_pfses-continue-loop) | the mount of a damaged volume can go round for ever | DragonFly, 3 ports | 2 patches | read in the code |
| [admin-xop-ipdep-wakeup](#hammer2_admin-xop-ipdep-wakeup) | a waiting task may never be woken | 3 ports | patch | this driver |
| [io-hash-cleanup-lock-dio](#hammer2_io-hash-cleanup-lock-dio) | a buffer can be freed while it is written | 3 ports | patch | this driver |
| [freemap-adjust-null-chain-on-recover](#hammer2_freemap-adjust-null-chain-on-recover) | the repair after a crash can follow a null pointer | DragonFly, 3 ports | 2 patches | found by clang's analyzer |
| [ioctl-pfs-create-mntlk](#hammer2_ioctl-pfs-create-mntlk) | making a PFS beside an unmount can use freed memory | DragonFly, 3 ports | 2 patches | this driver |
| [ioctl-snapshot-mntlk](#hammer2_ioctl-snapshot-mntlk) | making a snapshot beside an unmount changes a list without its lock | DragonFly, 3 ports | patch for DragonFly | this driver |
| [vfsops-hole-sync-thread](#hammer2_vfsops-hole-sync-thread) | a synchronization thread can outlive the PFS it works on | DragonFly | patch | this driver |
| [synchro-removed-inode-at-stamp](#hammer2_synchro-removed-inode-at-stamp) | the synchronization thread stops the kernel when a directory is removed during its pass | DragonFly | note | this driver |
| [chain-create-after-failed-lookup](#hammer2_chain-create-after-failed-lookup) | a block that cannot be read is taken for a missing one, and a null pointer follows | DragonFly, 3 ports | note | this driver |
| [chain-last-drop-uncounted-lock](#hammer2_chain-last-drop-uncounted-lock) | the last user of a block can lose its data while still using it | DragonFly, 3 ports | note | a development version of this driver |
| [ioctl-inode-set-algo](#hammer2_ioctl-inode-set-algo) | an ioctl takes any number as a check or compression method. The ports then panic, and DragonFly writes blocks without a check | DragonFly, 3 ports | 2 patches | this driver |
| [kern_dmsg-deferred-abort-after-create](#kern_dmsg-deferred-abort-after-create) | a cluster message can be given up twice | DragonFly | patch | this driver |
| [PFS lifetime](README-pfs-lifetime-provenance.md) | an unmount can use a PFS after it was freed | DragonFly, 3 ports | 2 patches | this driver |
| [NetBSD read panic](netbsd-10.1-read-panic.md) | reading the data of a file stops NetBSD 10.1 | NetBSD port | report | NetBSD 10.1 |

### Wrong answers, lost space and small faults

| name | what goes wrong | in | what is here | seen on |
|---|---|---|---|---|
| [bulkfree-nameless-inodes](#hammer2_bulkfree-nameless-inodes) | a file removed while open keeps its space for good after a crash | DragonFly, 3 ports | note | this driver |
| [vfsops-unmount-scrap-parked-chains](#hammer2_vfsops-unmount-scrap-parked-chains) | an unmount that finds no room leaves kernel memory behind | DragonFly, 3 ports | 2 patches | this driver, DragonFly 6.4.2, both with allocations made to fail |
| [xops-chain-sync-keep-pfs-identity](#hammer2_xops-chain-sync-keep-pfs-identity) | a sync writes the identity of the master over that of its copy | 3 ports; fixed in DragonFly | patch for the ports | this driver |
| [cluster-slave-error](#hammer2_cluster-slave-error) | a bad block in a copy fails a read that the master has answered | DragonFly | patch | this driver |
| [vnops-getattr-zero-bytes](#hammer2_vnops-getattr-zero-bytes) | `stat` says that a small or a new file uses no space | DragonFly, 3 ports | note | this driver |
| [ioctl-pfs-get-read-error](#hammer2_ioctl-pfs-get-read-error) | a PFS that cannot be read is reported as missing | DragonFly, 3 ports | 2 patches | this driver |
| [ioctl-volume-list-string-copy](#hammer2_ioctl-volume-list-string-copy) | an ioctl copies past the end of a string and hands out what lies there | DragonFly, 3 ports | 2 patches | this driver |
| [vnops-removal-on-a-full-volume](#hammer2_vnops-removal-on-a-full-volume) | on a volume that root has filled, no file can be removed | 3 ports | question | this driver |
| [chain-modified-count-one-step](#hammer2_chain-modified-count-one-step) | a counter of changed blocks drifts upward | DragonFly, 3 ports | 2 patches | this driver |
| [admin-xop-place-given-up-once](#hammer2_admin-xop-place-given-up-once) | a rename gives up its place in a queue twice | 3 ports | patch | this driver |
| [chain-data-pointer-publish](#hammer2_chain-data-pointer-publish) | a pointer is stored with nothing to keep the order; harmless on amd64 | 3 ports | note | this driver |
| [freemap-bmap-pointer-past-bound](#hammer2_freemap-bmap-pointer-past-bound) | a pointer past the end of an array is formed, and not used | DragonFly, 3 ports | 2 patches | this driver |
| [bulkfree-bigmask-last-shift](#hammer2_bulkfree-bigmask-last-shift) | a shift by the full width of a number, which C leaves undefined; no effect on amd64 | DragonFly, 3 ports | 2 patches | this driver |
| [libfs](libfs-linux-get_mnt_info.md) | on Linux, `hammer2 pfs-delete` without `-s` does not find a PFS that exists | libfs, which hammer2-utils uses | report | hammer2-utils on Linux |

### Fixed in DragonFly since

DragonFly made the same change as three patches that were kept here, in December
2026, without having been sent them. Those patches are gone from this folder.

| name | DragonFly's change |
|---|---|
| [chain-repchange-release-reptrack-spin](#hammer2_chain-repchange-release-reptrack-spin) | `db2e91aaa90d` |
| [synchro-replace-resize-to-focus](#hammer2_synchro-replace-resize-to-focus) | `8c2cea395a7f` |
| [xops-chain-sync-keep-pfs-identity](#hammer2_xops-chain-sync-keep-pfs-identity) | `66c239177576` |

## How this was checked

`script/test-inventory.sh` fails on a file in this folder that no page here names.
A path that begins with `linux_hammer2-data/`, `p7-notes/` or `p8-notes/` is a
file of the maintainer that is not in this repository.

### On 2026-09-05, for each section below that gives no later date

The three port trees are `kusumi/freebsd_hammer2`,
`kusumi/netbsd_hammer2` and `kusumi/openbsd_hammer2`. Each is at
`v1.2.13` of 2025-08-22, and each local clone is at the remote head
exactly, so the trees here are current and not a stale snapshot. All
three have issues disabled and carry no pull requests, so there is no
tracker on that side and nothing there means anything either way.

DragonFly's tracker at `bugs.dragonflybsd.org` refuses automated
fetches behind an Anubis proof of work, through a reader proxy as well.
A search of it for `hammer2 unmount` was read by hand. None of the first
three below were searched for by their own terms, so none of them is claimed
to be unreported.

Upstream head content was read through the forge API rather than from
the local DragonFly clone, which is a shallow clone with one commit and
no history to search.

### Again on 2026-12-22

DragonFly had moved for the first time in the files these patches touch:
fifteen commits to `sys/vfs/hammer2` between 2026-12-09 and 2026-12-15,
most of them for clusters.
Three make a change staged here and retire its patch, named in their
sections. The seventeen DragonFly patches left apply to the files at its
head, `6389efeed219`, one of them after the names in it were brought up to
date. That they apply says the lines are still there and nothing about
whether the defects are. What else the fifteen hold, and what this port
takes, is in `doc/README.status.md` under the origin table. The three ports
are where they were, v1.2.13.

## hammer2_chain-create-keep-caller-chain

`dragonfly-hammer2_chain-create-keep-caller-chain.patch` and
`ports-hammer2_chain-create-keep-caller-chain.patch`.

`hammer2_chain_create()` clears the caller's chain pointer when it cannot
create an indirect block, which on a full volume is the first thing
`hammer2_chain_modify()` refuses. Two of the three callers that pass in a
chain release it under `if (chain)` and are skipped; a third reads
through the cleared pointer to assert a flag, which is a null dereference
in an invariants build.

Still present at DragonFly head: the `if (allocated)` block at
`hammer2_chain.c:3295` is unchanged.

Found here by measurement, not by reading: eight runs of
`script/test-enospc.sh` reported a lockdep cycle and none has since the
change. The stranded lock is what made it visible, and that half is about
this port's XOP scheduling rather than about the release. At the time it
was found the port gated every XOP on the inode dependency, which the
synchronous ports do and DragonFly does not, so both lock orders could
land on one task. 0.9.19 exempted strategy XOPs from that dependency as
DragonFly does, and the lockdep cycle has not recurred since. The missed
release is not specific to anything and is present in all four trees.

## hammer2_chain-repchange-release-reptrack-spin

`ports-hammer2_chain-repchange-release-reptrack-spin.patch`. DragonFly made
the same change in `db2e91aaa90d` on 2026-12-11, without having been sent
this one, after a cluster filling a new SLAVE panicked in it (its issue
3353), so the patch for DragonFly was dropped. The three ports still have the
fault, and the patch above is for them.

`hammer2_chain_repchange()` takes `reptrack->spin`, links the reptrack
into the parent, and returns without releasing it. Every pass through the
loop leaks the write lock on that reptrack, and the next visitor to the
structure blocks on it for good.

Applied here on 2026-09-27, marked `XXX`, on the same rule as the freemap
entry above: a defect in carried code is fixed here and marked so the
port does not wait on anyone. The change is one line and the mark, 5198
lines to 5200. Verified by the syntax gate at 65 checks 0 failed and the
`XXX` table and origin line count moved with it. No run here drives
`hammer2_chain_repchange()` on a chain that carries a reptrack, which is
the permanent deletion of an indirect block or freemap node with live
children, so this rests on the reading rather than a reproduction: the
spin is taken on the line above and the only other release of a
`reptrack->spin` in the tree is a different local structure in
`hammer2_chain_repparent()`.

Present at DragonFly's head when this was written: `hammer2_chain.c:2328`
was followed by the two other unlocks and not by this one.

## hammer2_vfsops-fixup_pfses-continue-loop

`dragonfly-hammer2_vfsops-fixup_pfses-continue-loop.patch` and
`ports-hammer2_vfsops-fixup_pfses-continue-loop.patch`.

`hammer2_fixup_pfses()` skips a non-inode chain with a bare `continue`
inside `while (chain)`, which returns to the condition without advancing
and without releasing the super-root inode lock.

Still present at DragonFly head, unchanged.

Reachability is the part to state plainly, because it is what a
maintainer will ask first: `hammer2_chain_lookup()` without `MATCHIND`
recurses into indirect blocks rather than returning them, so only a
damaged image reaches the branch. That is mount time recovery, which is
exactly when a damaged image turns up, but nothing here has produced one
that does.

## hammer2_admin-xop-ipdep-wakeup

`ports-hammer2_admin-xop-ipdep-wakeup.patch`, for the three ports only.
DragonFly has no `ipdep` mechanism: its XOPs run on their own threads,
and the per-inode dependency wait in `hammer2_admin.c` is the ports'
own, part of the synchronous XOP design, so there is no DragonFly
counterpart to patch.

`hammer2_xop_testset_ipdep()` sets `HAMMER2_PMPF_WAITING`, one bit on
the PFS, before sleeping on a condition variable that is one of several,
one per dependency index, under that index's lock.
`hammer2_xop_unset_ipdep()` on any index clears the bit and wakes its
own condition variable. A retire on index j while a task sleeps on
index i clears the bit and wakes nobody on i; the retire on i that
follows finds the bit clear and does not wake either, and the sleeper
has no timeout. The bit is also written from under different locks, so
the read-modify-write on `pmp->flags` is itself a race. The patch drops
the bit and wakes unconditionally, a wakeup on an empty queue costing
one uncontended lock.

Seen on Linux on 2026-09-06 as a writeback worker asleep in that wait
with the inode it waited on held by no XOP, while the syncer waited on
the worker's folios and a `link(2)` retried the four-inode lock behind
the syncer; `doc/history/verification-record.md` has the record. Linux reaches it
because writeback runs XOPs on a kernel thread beside the caller's;
the ports run XOPs on the calling thread, so the three tasks it needs
are rarer there but nothing rules them out.

Still present at `v1.2.13` in all three ports, read in the local clones
at the remote head, `hammer2_admin.c:257` and `:279` in FreeBSD's; the
clones are single-commit snapshots with no history to search, and the
three repositories have issues disabled and no pull requests, so nothing
can be concluded from silence there.

## hammer2_io-hash-cleanup-lock-dio

`ports-hammer2_io-hash-cleanup-lock-dio.patch`, for the three ports
only. DragonFly's `hammer2_io_putblk()` keeps `HAMMER2_DIO_INPROG` set
in `dio->refs` from the last drop until the buffer is disposed of, and
its `hammer2_io_hash_cleanup()` skips a dio with that bit; the ports
replaced the bit with `dio->lock`, held across the same window, and
their cleanup reads `dio->refs` under the hash lock alone.

So a dio whose last reference has been dropped, whose buffer is still
being written back under `dio->lock`, and whose `act` has aged to zero
reads as free to a cleanup running on another thread: it is unhashed,
put on the clean list and freed, and the holder's `hammer2_mtx_unlock()`
lands on freed memory. The patch takes `dio->lock` before reading the
count, the order `hammer2_io_hash_lookup()` already takes it in under
the hash lock, so the cleanup waits for the disposal to finish.

Seen on Linux on 2026-09-06 with four `cp` processes writing a Nix
closure at once, as the writeback worker releasing a reader it had
never taken, the rwsem's count zero and its owner clear;
`doc/history/verification-record.md` has the record. One writer had not reached it
in nine runs. The ports write back on the calling thread, which
narrows the window and does not close it.

Still present at `v1.2.13` in all three ports, read in the local clones
at the remote head, `hammer2_io_hash_cleanup()` in each; the clones are
single-commit snapshots with no history to search, and the three
repositories have issues disabled and no pull requests, so nothing can
be concluded from silence there.


## hammer2_vfsops-unmount-scrap-parked-chains

`dragonfly-hammer2_vfsops-unmount-scrap-parked-chains.patch` and
`ports-hammer2_vfsops-unmount-scrap-parked-chains.patch`, the second
applying to all three ports, whose unmount tails are the same text.
`hammer2_chain_lastdrop()` parks a chain that has a parent and `UPDATE`
or `MODIFIED` set at zero references on the parent's tree, because a
later flush needs it, and `hammer2_flush_core()` re-sets `UPDATE` on
the child when the parent's modify fails with `ENOSPC`. The unmount's
final sync is the last flush there will be. When it fails the same way,
`hammer2_unmount_helper()` clears the two flags on the embedded volume
and freemap roots only, drops them, and leaves every parked chain below
allocated. The patch walks the two trees after that sync, children
first, takes the reference a parked chain does not hold, clears the
flags and drops it, printing each as unflushed.

Seen on Linux on 2026-09-07 with the debug build's allocator refusing
from its 20,000th call: four inode chains in one line of descent from
the super-root, each at zero references, counted by the unload check
and named by the same build's list of every chain;
`doc/history/verification-record.md` has the record. The DragonFly patch does not
call `hammer2_pfs_memory_wakeup()` for a scrapped `MODIFIED` chain,
where the root clears above it do, because the PFS a parked chain
points at was freed by `hammer2_pfsfree_scan()` earlier in the same
function; the surviving-chain `pmp` patch above is the same hazard.

Still that way at DragonFly's head `250a8b49` and the three ports'
`v1.2.13`, read on 2026-09-07 through the forge API and the local
clones. DragonFly's `hammer2_vfsops.c` history was read through the
forge for the file's last five commits: the newest, `40e5c562` of
2026-09-02, disables the two chain dumps at unmount and names a memory
leak fixed in `bfcedfb4`, which is a queued dmsg message in
`kdmsg_iocom_uninit()` and not this. Nothing was searched for by this
defect's own terms on DragonFly's tracker, so it is not claimed to be
unreported there; the ports have no tracker.

Tried on DragonFly 6.4-RELEASE on 2026-09-07, on a 2 GiB volume with
four writers reading `/dev/random` until refused: 119 files kept, the
volume 98% used, unmount clean, remount with the same 119 files,
`fsck_hammer2` clean, and nothing in the kernel log. That is not a
reproduction and is not evidence either way. The defect needs the
unmount's final sync to fail for want of a block, and a real fill
leaves the reserve the sync needs; the Linux reproduction had to make
the allocator refuse on a call count to reach it.

The release kernel carries `INVARIANTS` (`X86_64_GENERIC` line 56 in
the 6.4.2 source; the kernel binary holds the assertion strings), so
a chain left allocated at unmount is reported there, by the chain dump
`hammer2_unmount_helper()` prints after the final sync and by the
allocator teardown in `kmalloc_destroy_obj()`. What the release kernel
lacks is a way to make the allocator refuse. A kernel built from the
6.4.2 source with that added was the second try, on the same day: two
sysctls, `vfs.hammer2.fail_alloc_after` and `vfs.hammer2.alloc_count`,
and a refusal at the top of `hammer2_freemap_alloc()`, before its size
assertion, returning `HAMMER2_ERROR_ENOSPC` once the count passes the
threshold, the shape the Linux knob has. `script/dfly-enospc.sh` drives
the fill against that kernel.

With the threshold at 20000 and left in place, the kernel reports the
refusal where the Linux port did, in `hammer2_chain_create_indirect()`
and `xop_strategy_write()`, and the unmount is never reached: a
strategy write that fails is completed with `B_ERROR` and `EIO`
(`hammer2_strategy.c`, the write XOP's completion), the buffer cache
redirties it, and `sync(8)` looped on the same buffers for the rest of
a 30 minute run at one kernel line per retry, with shutdown looping
the same way until the guest was destroyed. A refusal that never
lifts is a hung sync on DragonFly, the buffer cache's own retry
policy and not this defect.

With the threshold at 20000 during the fill and lifted before the
sync, the run reproduces the defect. The writers kept 83 files, the
sync and the unmount returned, and the unmount printed a chain dump
of eighteen chains still under the volume root, every one at zero
refs: ten leaves with `UPDATE` set and nothing on the media, eight
directory entries and two blocks, and above them the eight
on-media chains (five inodes, three indirect blocks) that stay on
their parents' trees only because a parked child hangs under each,
which is the shape the staged scrap walks. The allocator teardown then
reported 8064 bytes of `HAMMER2-chains` still allocated across seven
slabs. The remount counted 75 files and `fsck_hammer2` read clean:
the eight files whose data never reached the media were the ones
the refused strategy writes belonged to, and their `dd` was told
nothing, since DragonFly reports the error at the strategy layer
and not to `write(2)`. The leak is the reading the staged patch
addresses; the silent loss is `hammer2_strategy.c`'s and is a
separate matter.

The patch as first staged was built into that kernel, hunk 2 placed
by hand because 6.4.2 keeps the chain dump unconditional where head
has it under `#if 0`. The fill on that run wedged in the same way as
the permanent refusal, four writers in disk wait at 84 files with the
syncer retrying, and the threshold was lifted by hand at that point;
the writers then ran to a real full volume at 119 files. The scrap
printed thirteen lines, the ten `UPDATE` leaves and the three chains
above them, and freed nothing: the dump that followed showed the same
thirteen chains with `UPDATE` clear and `ONLRU` set, the teardown
reported 5824 bytes across five slabs, and the remount counted 109
files. 6.4.2's `hammer2_chain_lastdrop()` does not free a zero-ref
chain that has a PFS unless `DESTROY` or `RELEASE` is set on it; it
parks the chain on the PFS's LRU list as a cache entry, and the PFS
holding that list had already been freed by `hammer2_pfsfree()`.
Head removed the LRU list, so the patch was right against the tree
it was written for and wrong against the release, and the fix is one
line both trees honor: `RELEASE` set before the drop, which is what
`hammer2_pfsfree()`'s own LRU drain and the recovery scan do. That is
the version staged here.

With that line in, on a third kernel from the same source and with the
threshold lifted on a timer 120 s into the fill so the fill cannot
wedge, the unmount scrapped twenty-three chains, the twenty `UPDATE`
leaves and the three chains above them, the dump that followed showed
nothing under the volume root or the freemap root, and the allocator
teardown printed no line, which is what it prints when nothing is
left. The remount counted 263 of 283 files and `fsck_hammer2` read
clean. That is the reading the staged patch is filed with: the leak
is closed on 6.4.2 and, by the same code, on head; the twenty files
the refused strategy writes belonged to are still lost without a
word to their writers, and that remains `hammer2_strategy.c`'s.

## hammer2_ioctl-volume-list-string-copy

`dragonfly-hammer2_ioctl-volume-list-string-copy.patch` and
`ports-hammer2_ioctl-volume-list-string-copy.patch`.

`hammer2_ioctl_volume_list()` fills each entry's `path` and the list's
`pfs_name` with `bcopy()` of `sizeof` the destination, 1024 and 256
bytes, from `vol->dev->path` and `pmp->pfs_names[0]`, which are
`kstrdup()` strings sized to their length. The copy reads past the
source allocation by the difference, and on a kernel with KASAN the
read of `/dev/vdb` from a 9-byte object is reported at once. What
lands in the entry past the terminator is whatever followed the
string in the slab, copied out to the caller. The FreeBSD port has
the same four copies across both list versions; the NetBSD and OpenBSD
ports are byte-identical there and the ports patch applies to both.

Still present at head on 2026-09-26: DragonFly `b47adf86e5` has the
`bcopy` at `hammer2_ioctl.c:1439` and `:1449`; `kusumi/freebsd_hammer2`
`3df307f7db`, `netbsd_hammer2` `64095c3947` and `openbsd_hammer2`
`a3747df966` each have all four, read through the forge API. Not
searched for on DragonFly's tracker, which is behind a proof of work.

Found here by the sanitizer kernel and not by reading: `test-fixtures.sh`
drives the ioctl on every image and had passed 100 results on the
debug kernel for three weeks, because a read past a slab object
returns bytes and lockdep and kmemleak do not watch reads. The Linux
tree takes `strscpy_pad()`, which is `strlcpy()` with the tail zeroed
as `bzero()` of the entry had already done; the upstream patches use
`strlcpy()`, which every BSD has.

## hammer2_freemap-bmap-pointer-past-bound

`dragonfly-hammer2_freemap-bmap-pointer-past-bound.patch` and
`ports-hammer2_freemap-bmap-pointer-past-bound.patch`.

`hammer2_freemap_try_alloc()` scans the 256 `bmdata[]` entries of a
freemap leaf outward from a starting index, and forms
`&chain->data->bmdata[n]` before testing whether `n` is inside the
array, in both directions; the comment beside each says the pointer is
invalid then, and it is never dereferenced. Forming it is still an
out-of-bounds index in C, and UBSAN with bounds checking reports it on
the first allocation of any mount, three times in the first file
created, with `n` at -1 and -34. The patch forms the pointer only
inside the bound, which is the same statement moved after the test.

Still present at head on 2026-09-26 in all four trees, the same two
lines as above, read through the forge API. Not searched for on the
tracker.

Found by the same kernel as the string copies: the debug kernel has
no bounds sanitizer, and a pointer formed and not dereferenced is
invisible to every other instrument here.


## hammer2_freemap-adjust-null-chain-on-recover

`dragonfly-hammer2_freemap-adjust-null-chain-on-recover.patch` and
`ports-hammer2_freemap-adjust-null-chain-on-recover.patch`.

`hammer2_freemap_adjust()` looks up the level1 freemap chain and stops
early when the lookup returns null, but only when `how` is not
`HAMMER2_FREEMAP_DORECOVER`:

	if (chain == NULL && how != HAMMER2_FREEMAP_DORECOVER) {
		...
		goto done;
	}
	if (chain->error) {

A recovery pass that finds no leaf for the block it is marking therefore
reaches the `chain->error` dereference with `chain` null. The block that
creates the missing leaf runs below it, and only for the recovery case, so
it cannot have run yet. The patch tests the pointer as well as the error.
The window is a recovery pass over a freemap leaf the volume does not
hold, which is a damaged freemap being repaired, and the three ports have
the same five lines.

Found by `script/analyze.sh` on 2026-09-26 and not by a run: clang's
static analyzer reports the null reaching a dereference along that path,
which the two compilers and sparse do not ask about.

Applied here on 2026-09-27, marked `XXX`, as the maintenance document's
rule for a carried defect requires: the port does not wait on anyone, and
a defect present in all four trees is a defect here. The staging was the
delay, not a decision to leave it out. The change is the pointer test and
the mark, 1033 lines to 1034, and the instrument that found it is the one
that confirms it: `script/analyze.sh` over that file reports 0 candidates
with its planted-null control still firing, where the same run before the
edit reported this one. The syntax gate reports 65 checks 0 failed.

The reach condition, measured rather than assumed: `script/cut-flush.sh`
runs the freemap replay in its fourth stage. It lowers the header's
`freemap_tid` by `H2_CUT_LAG` transactions and the guest prints
`hammer2_recovery: freemap recovery <lo>-<hi>`, so the recovery path this
function sits on is exercised on every run and needs no damaged volume.
That run is not a control for this fix, and was reverted to check: with
the guard removed the same run passes, 0 failures and no report, because
the lookup returns a chain for these images and the null branch is not
taken. The replay is reachable; the null leaf inside it is not what that
image produces. So the fix stands on the analyzer, which does exercise
the path, and the fleet run establishes only that the applied guard does
not disturb a recovery that was working.

Still present at head on 2026-09-26 in all four trees, read in the local
clones at each head and confirmed by dry-run applying the patch to each.
Not searched for on the tracker.

## hammer2_synchro-replace-resize-to-focus

Retired: DragonFly made the same change in `8c2cea395a7f`, 2026-12-15 on
its master, without having been sent this one, and none of the three BSD
ports carries `hammer2_synchro.c`. The entry stays for its readings. In
`hammer2_sync_replace()`, when the slave's chain and the master's focus
differ in size, the resize takes `hammer2_getradix(chain->bytes)`, the
slave's own size, so the chain is "resized" to what it already is and the
`HAMMER2_BREF_TYPE_DATA` copy that follows, `bcopy(data, chain->data,
chain->bytes)`, reads the slave's old length out of the master's block.
When the master's block is the smaller the read runs past it. The patch
takes the radix of `focus->bytes`, the size the slave is being brought to.

Seen on Linux on 2026-10-16 the first time the replace arm was driven on a
file that had shrunk: a cluster brought down, the MASTER mounted alone, a
file of 237571 bytes rewritten at 60867, the slave's device returned.
KASAN reported a 65536-byte read from a block with 6144 bytes left, inside
`hammer2_sync_replace()` from `hammer2_sync_slaves()`, and the two volumes'
media differed by four lines afterwards; with the change the same run
reads equal (`cluster-run-20261016-152207` and `-153559` in the
verification record). The thread's first pass after a slave joins is all
inserts, which is why no earlier run here reached the line; whether any
DragonFly cluster has, nobody has measured.

Still present at DragonFly head on 2026-10-16, read through the GitHub
mirror's raw `master`: the three lines are as above and `focus->bytes` is
passed to `hammer2_getradix()` nowhere in the file. The patch applies to
the local clone at `250a8b4` of 2026-09-04. `bugs.dragonflybsd.org` was
not searched for this one, for the proof-of-work reason above, so it is
not claimed unreported. The `/* XXX what if compressed? */` beside it is
upstream's and is not addressed: a compressed master block is smaller than
the data it holds, and the copy of such a block is a separate question the
patch leaves where it found it.

## hammer2_xops-chain-sync-keep-pfs-identity

`ports-hammer2_xops-chain-sync-keep-pfs-identity.patch`, applying to all
three BSD ports. DragonFly made the same change in `66c239177576`,
2026-12-15 on its master, keeping the same four fields, without having
been sent this one, so the patch for DragonFly was dropped and the one above is
for the ports. `hammer2_xop_inode_chain_sync()` writes
the inode's in-core meta into the chain of every cluster element with one
assignment, `parent->data->ipdata.meta = xop->meta`. For a PFS root inode
that meta is the focus element's, so the sync gives every other element
the master's `pfs_type`, `pfs_subtype`, `pfs_clid` and `pfs_fsid`. A
cluster root is dirtied by a mkdir in the root directory, or by the
`pfs_lsnap_tid` a snapshot writes, and the next sync rewrites the slave's
root with the master's identity. The patch keeps those four fields of the
element's own when the inode is a PFS root and copies the rest as before.

Measured on Linux on 2026-10-18: a PFS created `SLAVE` on the second device
read `pfs_type 6 (MASTER)` with `pfs_fsid ce0466a0-c6b1-5d40-ad96-aa2e873f7caf`,
the master's own, in `hammer2 -v show` of the kept slave image
`cluster-diff-slave-20261018-041632.img`, once the synchronization thread's
snapshot pass had dirtied the cluster root and the PFS sync had run; the
device's next mount counted two masters, found no quorum between them,
started a thread for the master's own element and returned EIO from every
read through the cluster. The slave images kept from the live-path runs of
2026-10-15 and 10-16 read the same, each with its master's fsid
(`25decca1-c0ad-ac45-8a23-ac84c1151d15`, `957f581b-7ff2-5d4c-8540-14d858c91a8a`),
so the live path flips the slave too, after the root mkdir of its last
phase, too late for the harness's checks to see. The run after the change
read one thread after the slave's device returned where the run before
read two.

Still present at DragonFly head on 2026-10-18, read through the GitHub
mirror's raw `master`: the assignment in `hammer2_xop_inode_chain_sync()`
is unguarded, with no test of `op_flags`, `pfs_type` or either id in the
function; the same reading at the heads of Kusumi's FreeBSD, NetBSD and
OpenBSD repositories, where the function is byte-identical across the
three. The patches apply to the local clones at `250a8b4` of 2026-09-04
and at `3df307f`, `64095c3` and `a3747df` of 2025-08-22.
`bugs.dragonflybsd.org` was not searched, for the proof-of-work reason
above, so it is not claimed unreported. Whether a DragonFly cluster of two
elements has ever had its slave's root rewritten this way, nobody has
measured; the field layout makes the rewrite silent until the next mount.

## hammer2_bulkfree-bigmask-last-shift

`dragonfly-hammer2_bulkfree-bigmask-last-shift.patch` and
`ports-hammer2_bulkfree-bigmask-last-shift.patch`, the second applying
to all three BSD ports. `bigmask_get()` tests each 64-bit element of a
freemap bitmap at radices from 2 to 64 and after every test shifts its
scan mask by the radix; at radix 64 the one shift is by the element's
own width, which C leaves undefined for the type. The value is not read
after it, since the inner loop ends on it, so the patch skips the last
shift of every radix and the mask returned is unchanged. On x86-64 the
shift count is masked to six bits, so every build without the sanitizer
computes the same mask and nothing has ever shown it; UBSAN is what sees
it.

Measured on Linux on 2026-10-19, the first bulkfree run under UBSAN
here: `UBSAN: shift-out-of-bounds in hammer2_bulkfree.c:1222:10`, `shift
exponent 64 is too large for 64-bit type 'long long unsigned int'`, at
953.75 s of `cluster-run-20261019-024742.klog` in the fixtures tree,
under the `hammer2` process running `hammer2 bulkfree` on a mounted
volume with two PFS roots; the run after the change scanned the same
media twice with no report (`cluster-run-20261019-031052.klog`).

Still present at DragonFly head on 2026-10-19 (`f82e06c`), read through
the forge API: `sys/vfs/hammer2/hammer2_bulkfree.c:1430` shifts by
`iter` unconditionally inside a loop bounded by
`HAMMER2_BMAP_BITS_PER_ELEMENT`; the same line at `:1222` of Kusumi's
FreeBSD, NetBSD and OpenBSD heads (`3df307f`, `64095c3`, `a3747df`),
which are the local clones' commits. The patches apply to the local
clones at `250a8b4` and those three. `bugs.dragonflybsd.org` was not
searched, for the proof-of-work reason above, so it is not claimed
unreported.

## hammer2_vnops-fsync-root-topology

[`dragonfly-hammer2_vnops-fsync-root-topology.md`](dragonfly-hammer2_vnops-fsync-root-topology.md), an observation and not
a patch: DragonFly's `fsync` flushes the inode's chain and not the root
topology, so a file `fsync` returned on is absent after a power cut that
follows it, five rounds of five on DragonFly 6.4.2. The port's change is
a Linux decision beside upstream's design, not a fix to send.

Still that way at DragonFly head on 2026-11-16 (`b4111474907e`), read
through the forge API: `sys/vfs/hammer2/hammer2_vnops.c` keeps the
comment at its line 211 and the `HAMMER2_XOP_INODE_STOP` flush at its
line 257, and Kusumi's three heads at `v1.2.13` carry the same body.
`bugs.dragonflybsd.org` was not searched, for the proof-of-work reason
above, so it is not claimed unreported.

## hammer2_ioctl-pfs-create-mntlk

`dragonfly-hammer2_ioctl-pfs-create-mntlk.patch` and
`ports-hammer2_ioctl-pfs-create-mntlk.patch`.

`hammer2_ioctl_pfs_create()` calls `hammer2_pfsalloc()` without
`hammer2_mntlk`, which mount, unmount, the delete ioctl and bulkfree
hold around every other change to `hammer2_pfslist` and `mount_count`.
The call walks the list for the PFS of the new root's cluster id and
then joins the root to it, so an unmount that tears down the last device
of that cluster between the walk and the join frees the PFS through
`hammer2_pfsfree_scan()` while the create goes on to lock its root inode
and write its element array. The name lookup before it runs unlocked
too, so two creates of one name can both find it free. The patches take
the lock before the lookup and release it after the transaction, the
order the delete ioctl and the unmount take it in: each of the four
blocking sites is an entry point that holds no transaction when it takes
the lock. The ports patch also releases it on the MASTER-only refusal
the ports carry between the lookup and the transaction.

Still present at head on 2026-11-24, read through the forge API:
DragonFly `9f0e625c6fca` calls `hammer2_pfsalloc()` at
`sys/vfs/hammer2/hammer2_ioctl.c:698` with no `hammer2_mntlk` in the
function and keeps `XXX check locking` above `hammer2_pfsalloc()` at
`hammer2_vfsops.c:376`; Kusumi's FreeBSD, NetBSD and OpenBSD heads
(`3df307f7db`, `64095c3947`, `a3747df966`) call it at `:334`, `:335` and
`:338` of `src/sys/fs/hammer2/hammer2_ioctl.c`, also unlocked. The ports
patch applies to all three and the DragonFly patch to its head; after
either, every return between the lock and the transaction's end releases
it. `bugs.dragonflybsd.org` was not searched, for the proof-of-work
reason above, so it is not claimed unreported.

The snapshot ioctl reaches `hammer2_pfsalloc()` unlocked as well and is
not in these patches. In this port its body runs `hammer2_sync()`, which
takes `s_umount`, and an unmount takes `s_umount` before `hammer2_mntlk`,
so the lock cannot span that call. DragonFly's body calls
`hammer2_vfs_sync()` at its `hammer2_ioctl.c:847`, and the order of that
call against DragonFly's unmount was not read. A snapshot gets a new
cluster id and joins no PFS, so what remains there is the list insert
racing the scan's removals.

## hammer2_ioctl-snapshot-mntlk

`dragonfly-hammer2_ioctl-snapshot-mntlk.patch`.

`hammer2_ioctl_pfs_snapshot()` calls `hammer2_pfsalloc()` inside its
flush transaction and `bulklk`, which makes a blocking take of
`hammer2_mntlk` there deadlock: unmount holds the lock while it waits for
the transaction, and the sync thread holds it while it waits for
`bulklk`. The patch keeps the chain's reference until both are released,
takes the lock for the registration alone, and moves the new PFS's
`inode_tid` write with the registration. The port's sync thread and
remote server pass a flag because they already hold the lock and skip
the take; neither DragonFly nor the ports call this function from a
thread, so the patch needs no such flag.

Still present at head on 2026-11-28, read through the forge API:
DragonFly `98c93bc10417d9695300a4e359c9862265dc720e` registers at
`sys/vfs/hammer2/hammer2_ioctl.c:942` with no mount lock in the function.
`patch --dry-run -p1` applies the staged patch to that file. Kusumi's
FreeBSD, NetBSD and OpenBSD heads (`3df307f7db`, `64095c3947`,
`a3747df966`) register at `:547`, `:568` and `:565` of
`src/sys/fs/hammer2/hammer2_ioctl.c`, also with no mount lock in the
function; no ports patch is staged here, because the ports carry no
sync thread that calls `hammer2_pfs_snapshot()`: the only call in each
head is the ioctl's own. The DragonFly patch is generated from its
head's file. `bugs.dragonflybsd.org` was not searched for this term, for the
proof-of-work reason above, so it is not claimed unreported. Whether
DragonFly reproduces the race was not run; the control here is on Linux
with a hold inside the carried list walk.

## hammer2_vfsops-hole-sync-thread

`dragonfly-hammer2_vfsops-hole-sync-thread.patch`.

A cluster element whose device leaves empties its slot, and an element
that rejoins takes a new slot at `nchains`, so the slot stays empty below
it. `hammer2_pfsalloc()` starts a synchronization thread for every slot
below `nchains` that is not a lone MASTER, the empty one included, since
its type was cleared to none. Each teardown stops the thread of the slot
it empties, so none stops that one, and `hammer2_pfsfree()`'s own loop is
bounded by an `nchains` that `hammer2_pfsfree_scan()` has already
trimmed to 0. The PFS is freed under the running thread. The patch
starts no thread for a slot with no element and has `hammer2_pfsfree()`
stop the threads of the slots past `nchains`.

Still present at head on 2026-11-28, read through the forge API:
DragonFly `98c93bc10417d9695300a4e359c9862265dc720e` starts the thread at
`sys/vfs/hammer2/hammer2_vfsops.c:557-579` with no test of the slot's
chain, trims `nchains` at `:838-844` and frees the PFS at `:850` only when
it reaches 0, and bounds `hammer2_pfsfree()`'s thread loop by `nchains`
at `:693-694`. `patch --dry-run -p1` applies the staged patch to that
file. Its XOP helper threads have the same shape and the patch does not
touch them: `hammer2_xop_helper_create()` starts one per slot below
`nchains` (`sys/vfs/hammer2/hammer2_admin.c:437-446`) and
`hammer2_pfsfree()` deletes them in the same bounded loop. This port
carries no XOP helper threads, so nothing here ran them. Kusumi's
FreeBSD, NetBSD and OpenBSD heads (`3df307f7db`, `64095c3947`,
`a3747df966`) carry no synchronization thread: their
`src/sys/fs/hammer2/hammer2_vfsops.c` holds neither `h2nod` nor
`sync_thrs`, read from each file, since the forge's code search returned
0 for all three and a search returning nothing is not a reading. No ports
patch is staged. `bugs.dragonflybsd.org` was not searched, for the
proof-of-work reason above, so it is not claimed unreported. Whether
DragonFly reproduces the freed thread was not run; the readings are on
Linux, in `doc/history/verification-record.md`.

## hammer2_vfsops-sync-root-bounded-restart

`dragonfly-hammer2_vfsops-sync-root-bounded-restart.patch` and
`ports-hammer2_vfsops-sync-root-bounded-restart.patch`.

Stage 2 of `hammer2_vfs_sync_pmp()` flushes the PFS root last, and that
flush writes the root's directory entries with the inode index. A
frontend operation that edits the root after stage 1 has processed it
puts the root and the inodes it paired with on a new dependency that is
not PASS2, which stage 1 does not take, so stage 2 writes an entry whose
inode is not yet written, or a link or rename whose other inodes wait
for the next sync. A snapshot taken from that sync, and from the code a
crash after it, keep a name that does not open, an inode no name
reaches, or a name for an inode that counts another number of links. The
patches check the root for SIDEQ under its lock before that flush. Up to
eight times in one sync they restart stage 1 with the root's group
marked PASS2; the next time they move the group to the SYNCQ under the
lock and keep the root there, passed over by stage 1, until stage 2
flushes it, so a sync restarts for the root at most nine times. The
verification record ("A sync wrote the PFS root's entries ahead of their
inodes") has the measurements the bound was chosen on and its controls.

Still present at head on 2026-11-25, read through the forge API:
DragonFly `d23da7dd7ddf` flushes the root at
`sys/vfs/hammer2/hammer2_vfsops.c:2783-2791` with no check, and its
newest commits to `hammer2_vfsops.c` and `hammer2_inode.c` are
`40e5c5625b09` (2026-09-02, debug dumps at unmount) and `cb7c91339534`
(2026-11-23, the setgid bit on create, ten lines in
`hammer2_inode_create_normal()` and no dependency code), read again on
2026-11-26 with DragonFly's head at `e17b9176356e` and kept with the
second commit's diff in
`p7-notes/crash-instrument/inc9/upstream-commits-20261126.out`. Kusumi's
FreeBSD, NetBSD and OpenBSD heads (`3df307f7db`, `64095c3947`,
`a3747df966`, v1.2.13) carry the same stage 2 block, the same bytes in
all three, at `:1947`, `:2064` and `:1909` of
`src/sys/fs/hammer2/hammer2_vfsops.c`. DragonFly 6.4-RELEASE reproduced
the defect on its own media (the record, "A snapshot through a churn
keeps a new directory's name without its inode"). The DragonFly patch
applies to its head and the ports patch to all three heads with
`patch -p1`, NetBSD's at offsets of 106 to 117 lines and OpenBSD's at 38
to 39: `patch --dry-run` over the file read from each head, which
`inc9/upstream-heads/` keeps with the head commits in its `HEADS`, and
the output, with each file's hash, is
`inc9/upstream-apply-bcb667b8.out`. Neither has been compiled on a BSD:
each transcribes the port's compiled code without its debug parameters.
`bugs.dragonflybsd.org` was not searched, for the proof-of-work reason
above, so the defect is not claimed unreported.

## hammer2_flush-snapshot-slot-fssync-only

`dragonfly-hammer2_flush-snapshot-slot-fssync-only.patch` and
`ports-hammer2_flush-snapshot-slot-fssync-only.patch`.

The flush XOP writes `pmp->pfs_iroot_blocksets[clindex]`, the blockset
the snapshot ioctl copies into a new PFS root, after any flush of the PFS
root. An `fsync(2)` of the root directory flushes it with
`HAMMER2_XOP_INODE_STOP` alone, which writes the root's new directory
entries and stops at the inodes they name. The snapshot ioctl syncs the
filesystem, opens its flush transaction and then locks the root and
copies the slot; a normal transaction does not wait for a flush
transaction, so a root `fsync` that lands between the two leaves the
slot naming entries whose inodes are not written, and the snapshot keeps
names that do not open. The patches write the slot only from a flush
carrying `HAMMER2_FLUSH_FSSYNC`, which is the sync's final flush of the
root and what the sync's own comment asks for ("we also don't want the
flush code to update pfs_iroot_blocksets until the final flush later").
A non-FSSYNC flush of an inode takes `skipupdate` before UPDATE is
cleared, so the root an `fsync` flushed still carries UPDATE and the
sync's FSSYNC flush still writes the slot. The verification record ("A
root fsync moved the slot a snapshot copies") has the control and the
fix's readings.

Still present at head on 2026-11-26, read through the forge API, the
responses kept in the port's working notes outside this repository
(`linux_hammer2-data/p7-notes/crash-instrument/inc10/upstream-flush-20261126.out`):
DragonFly `e17b9176356e` writes the slot unconditionally at
`sys/vfs/hammer2/hammer2_flush.c:1334-1338`, and the newest commit to
that file is `a13468b066d0` (2023-12-21, comments on chain statistics).
Kusumi's FreeBSD, NetBSD and OpenBSD heads (`3df307f7db`, `64095c3947`,
`a3747df966`) carry the same block at `src/sys/fs/hammer2/hammer2_flush.c`
`:1130-1134` (FreeBSD `:1133-1137`); each head's file is byte-identical
to the local clone of that port. The DragonFly patch was generated from
its head's file and the ports patch from FreeBSD's, and applies to the
NetBSD and OpenBSD files with `patch -p1` at an offset of three lines.
Neither has been compiled on a BSD. Whether DragonFly reproduces it was
not run: its `fsync` runs no sync after the flush, so the window there
is the same or wider, which is read from code. `bugs.dragonflybsd.org`
was not searched, for the proof-of-work reason above, so the defect is
not claimed unreported.

## hammer2_chain-modified-count-one-step

`dragonfly-hammer2_chain-modified-count-one-step.patch` and
`ports-hammer2_chain-modified-count-one-step.patch`.

`HAMMER2_CHAIN_MODIFIED` has two setters, `hammer2_chain_modify()` and
`hammer2_voldata_modify()`, and each tests the flag, raises the count of
modified chains, then sets the flag. A chain's exclusive lock makes that
one step for every chain but the volume chain. `hammer2_voldata_modify()`
sets the volume chain's flag as well, and the allocator calls it under
the volume data lock without the chain's, from `hammer2_bmap_alloc()` and
`hammer2_freemap_adjust()`, while a flush modifies the volume chain under
the chain's lock as it writes a child's blockref into it. Two setters
that read the flag clear together count the chain twice and the flush
that clears the flag takes one off, so each collision leaves the count
one higher until the module is unloaded. The patches add
`hammer2_chain_setmodified()`, which counts, sets the flag by
compare-and-set and gives the count back where another setter's set
came first, and both setters call it;
the one that loses takes the branch it already takes for a chain found
modified. The verification record ("Two setters counted the volume
chain's modified flag twice") has the control and the fix's readings.

What the count is read by differs. DragonFly exports
`hammer2_count_modified_chains` as `vfs.hammer2.count_modified_chains`
and reads it nowhere else in the five files fetched, so there the defect
is a statistic that drifts upward. The three ports print "modified chain
left" and assert on the count in `hammer2_assert_clean()`, which each
calls from its unmount once `hammer2_mntlist` is empty.

Still present at head on 2026-12-04, read through the forge API, the
responses and the fetched files kept in the port's working notes outside
this repository
(`linux_hammer2-data/p7-notes/crash-instrument/inc19/upstream-fetch-20261204.out`
and `inc19/upstream/`): DragonFly `41b8eec702f4` tests, counts and sets
at `sys/vfs/hammer2/hammer2_chain.c:1484-1489` and
`hammer2_vfsops.c:3067-3069`, and its allocator takes the volume data
lock alone at `hammer2_freemap.c:816-817` and `:1234-1235`. Kusumi's
FreeBSD, NetBSD and OpenBSD heads (`3df307f7db9d`, `64095c3947f2`,
`a3747df96660`) do the same at `src/sys/fs/hammer2/hammer2_chain.c`
`:1261-1264` (NetBSD `:1280-1283`), at `hammer2_vfsops.c:2176-2178`,
`:2377-2379` and `:2194-2196`, and at `hammer2_freemap.c:666-667` and
`:958-959` in all three. The DragonFly patch was generated from its
head's files and the ports patch from FreeBSD's, each by editing a copy
and taking the difference (`inc19/upstream-mkpatch.py`); the ports patch
applies to the NetBSD and OpenBSD heads with `patch -p1` from each
repository's root, at offsets (`inc19/upstream-mkpatch-20261204.out`).
The two helpers differ by one line: DragonFly's raises the PFS's count
of dirty chains with `hammer2_pfs_memory_inc()` where it has set the
flag, as both of its sites did, and the ports' does not, none of the
three having that call. Neither has been compiled on a BSD. The collision was not reproduced on DragonFly or a port: it is read
from code there, and reproduced on this port, whose two sites were
upstream's test, count and set until this fix. `bugs.dragonflybsd.org`
was not searched, for the proof-of-work reason above, so the defect is
not claimed unreported. On 2026-12-22 the DragonFly patch was taken
again against `6389efeed219`: two context lines and one it adds name the
volume's `modify_tid`, which DragonFly renamed that month.

## hammer2_chain-resize-one-allocation

`dragonfly-hammer2_chain-resize-one-allocation.patch` and
`ports-hammer2_chain-resize-one-allocation.patch`.

A file block whose compressed size changes is moved by
`hammer2_chain_resize()`, which calls `hammer2_chain_modify()` with no
flags and then `hammer2_freemap_alloc()`. The modify allocates a block of
the old size, reads the old block and copies it there; the allocation
after it takes the block that is kept, and the first is unreferenced from
then on. The rewrite costs the old size and the new in media until a
bulkfree, a read, a copy and the write of a block nothing names. The
patches set the chain's size first and let one modify, with
`HAMMER2_MODIFY_OPTDATA`, allocate it, for data blocks alone.

On this port the second allocation lost accepted writes: its reserve
counts a dirty page once, and a sync near a full volume ran out of room
(the verification record, "A block written at another size took its media
twice"). Whether DragonFly or a port loses a write by it was not run:
each has a reserve of its own, and what is read from code there is the
double allocation, not its consequence.

Still present at head on 2026-12-26, read through the forge API (kept in
the port's working notes outside this repository,
`linux_hammer2-data/p8-notes/resize/upstream-fetch-20261226.out` and
`resize/upstream/`): DragonFly `fdf1f914321d` at
`sys/vfs/hammer2/hammer2_chain.c:1375` and `:1387`, and Kusumi's FreeBSD,
NetBSD and OpenBSD heads (`3df307f7db9d`, `64095c3947f2`,
`a3747df96660`) at `src/sys/fs/hammer2/hammer2_chain.c:1159` and `:1171`
(NetBSD `:1178` and `:1190`). The DragonFly patch was generated from its
head's file and the ports patch from FreeBSD's
(`resize/upstream-mkpatch.py`); the ports patch applies to the NetBSD
and OpenBSD heads with `patch -p1`, at an offset of 19 lines in NetBSD's
(`resize/upstream-mkpatch-20261226.out`). None has been compiled on a
BSD. `bugs.dragonflybsd.org` was not searched, for the proof-of-work
reason above, so the defect is not claimed unreported.

## hammer2_admin-xop-place-given-up-once

`ports-hammer2_admin-xop-place-given-up-once.patch`, for the three ports.
DragonFly has no `ipdep` list.

`hammer2_xop_start_except()` takes a place for `ip3` only where it is not
`ip1`, and for `ip4` only where it is not `ip2`. `hammer2_xop_retire()` makes
the same comparisons after it has set `ip1` and `ip2` to NULL, so they are
always true. A rename inside one directory, where `ip3` is `ip1`, gives the
directory's place up twice, and by the second time it can be another XOP's.
The patch moves the two blocks above the ones that clear `ip1` and `ip2`.

A debug build of this port that warns of a place not held printed it once at
the first such rename and at none of the other calls tried. Nothing worse than
two XOPs on one inode at once was read from the code, and none was seen.

Still present at head on 2026-12-26, read through the forge API: Kusumi's
FreeBSD and NetBSD (`3df307f7db9d`, `64095c3947f2`) at
`src/sys/fs/hammer2/hammer2_admin.c:454` and `:460`, and OpenBSD
(`a3747df96660`) at `:458` and `:464`. Generated from FreeBSD's file; it
applies to the other two, four lines down in OpenBSD's. Not compiled on a BSD.

## hammer2_ioctl-pfs-get-read-error

`dragonfly-hammer2_ioctl-pfs-get-read-error.patch` and
`ports-hammer2_ioctl-pfs-get-read-error.patch`.

`hammer2_ioctl_pfs_get()` answers `ENOENT` whenever it has no PFS to return,
and drops the error the search came back with and the one on the chain. A PFS
whose root inode cannot be read is reported as one that is not there, and
`hammer2 pfs-list` stops with that message. An error of the walk to the next
key also leaves as a bare `HAMMER2_ERROR_*` code. The patches return the error
and keep `ENOENT` for a search that found nothing.

Driven on this port with one PFS's root inode damaged on an unmounted volume:
`ENOENT` before, `EIO` after.

Still present at head on 2026-12-26, read through the forge API: DragonFly
`fdf1f914321d` at `sys/vfs/hammer2/hammer2_ioctl.c:518`, and the FreeBSD,
NetBSD and OpenBSD ports at the heads above, at
`src/sys/fs/hammer2/hammer2_ioctl.c:169`, `:170` and `:171`. The ports patch is
generated from FreeBSD's file and applies to the other two. Not compiled on a
BSD. `bugs.dragonflybsd.org` was not searched, for the reason above.

## hammer2_cluster-slave-error

`dragonfly-hammer2_cluster-slave-error.patch`.

`hammer2_cluster_check()` adds the error of every element at the quorum's
transaction id to the call's, a SLAVE's included, after the masters have
agreed on the key. A slave whose block fails its check code then fails a
read the master served. A slave still holding an entry in a directory the
master has emptied answers `ENOTEMPTY` to its removal, and the frontend
takes its error path after the master has removed the name. The patch
leaves an errored slave invalid and its error out. It does not make the
slave's copy right: both elements are stamped with one transaction id
after the change, so a slave that failed a part of it, or made a part its
master failed, reads as current. This port keeps a bit for that in the
PFS, which the patch leaves out.

Driven on this port by `script/bad-copy.sh`. Not driven on DragonFly, whose
own route to it was not read past this function.

Still present at head on 2026-12-26, read through the forge API: DragonFly
`e66064d1ea37` at `sys/vfs/hammer2/hammer2_cluster.c:566-569`. Kusumi's
ports carry no quorum pass, so the line is not in them. Not compiled on
DragonFly. `bugs.dragonflybsd.org` was not searched, for the reason above.

## hammer2_ioctl-inode-set-algo

`dragonfly-hammer2_ioctl-inode-set-algo.patch` and
`ports-hammer2_ioctl-inode-set-algo.patch`.

`hammer2_ioctl_inode_set()` stores the caller's check and compression
bytes as given, and the next write switches on them. A check algorithm
past `HAMMER2_CHECK_FREEMAP` takes the `default:` arm of
`hammer2_chain_setcheck()`, and a compression method past
`HAMMER2_COMP_ZLIB` takes the `default:` of the write's compression
switch. The patches refuse both with `EINVAL` before the transaction
opens. The level a compression byte carries is not read, since the write
path clamps it.

The consequence differs between the trees, read from each at the head
below. In Kusumi's ports the check arm is `hpanic()`, a panic, in
`src/sys/fs/hammer2/hammer2_chain.c` on the write and in
`hammer2_chain_testcheck()` on a read (`:4651` and `:4703` in FreeBSD and
OpenBSD, `:4670` and `:4722` in NetBSD); this port's `hpanic()` marks
its devices in error instead (`script/inode-set-algo.sh`). In DragonFly
the two arms print and the read's returns a pass, so every block written
under such a byte carries no check and reads back unverified, with a
line each time. A volume DragonFly wrote that way puts a port into its
check arm on the first read of such a block. An unknown compression
method is printed and the block written uncompressed in all four.

Still present at head on 2026-12-08, read through the forge API:
DragonFly `984534808845` stores both bytes in
`hammer2_ioctl_inode_set()` at `sys/vfs/hammer2/hammer2_ioctl.c:989`,
unchanged since `c5cc81fefa16` (2026-05-28); Kusumi's FreeBSD, NetBSD
and OpenBSD heads (`3df307f7db`, `64095c3947`, `a3747df966`) at
`src/sys/fs/hammer2/hammer2_ioctl.c:594`, `:615` and `:612`, the same
body in all three. The ports patch applies to all three and the DragonFly patch to
its head. Neither has been compiled on a BSD. `hammer2 setcheck` and
`hammer2 setcomp` accept only known names, so the bytes are reachable
through the ioctl by a root caller and not through the utility.
`bugs.dragonflybsd.org` was not searched, for the proof-of-work reason
above, so it is not claimed unreported.

## hammer2_flush-skip-header-on-failed-cache-flush

`dragonfly-hammer2_flush-skip-header-on-failed-cache-flush.patch` and
`ports-hammer2_flush-skip-header-on-failed-cache-flush.patch`.

`hammer2_xop_inode_flush()` flushes the device's cache before it writes
the volume header, so that everything the header names is on stable
media first. When that flush fails, the four trees keep its status in
`fsync_error` and write the header anyway, replacing the status only if
the header write fails; the caller is told, and the media has a header
that may name blocks still in the drive's volatile cache. The patches
skip the header when the flush failed and leave `VOLUMESYNC` set, so a
later flush issues the cache flush again and writes the header if it
succeeds. That is all they do. This port also puts the device in error
on such a failure, as it does on a failed write, since a block lost from
the cache is not rewritten here and no error sequence carries a flush's
status to another PFS of the device; upstream has no such state, and
whether a retry is enough there is upstream's call. The verification
record ("A failed cache flush in the volume step") has the control and
the fix's readings on this port.

Still present at head on 2026-12-09, read through the forge API, the
responses and the fetched files kept in the port's working notes outside
this repository (`linux_hammer2-data/p8-notes/flushfail/upstream-fetch-20261209.out`
and `flushfail/upstream/`): DragonFly `fb8679654455` issues the flush at
`sys/vfs/hammer2/hammer2_flush.c:1497` and writes the header at `:1524`,
the file unchanged since `a13468b066d0` (2023-12-21); Kusumi's FreeBSD
head `3df307f7db9d` at `src/sys/fs/hammer2/hammer2_flush.c:1274` and
`:1296`, and the NetBSD and OpenBSD heads (`64095c3947f2`,
`a3747df96660`) at `:1262` and `:1284`. The DragonFly patch was generated
from its head's file and the ports patch from FreeBSD's, each by editing
a copy and taking the difference (`flushfail/upstream-mkpatch.py`); each
applies with no fuzz, the ports patch to the NetBSD and OpenBSD heads at
an offset. Neither has been compiled on a BSD. The failure was not
reproduced on DragonFly or a port: it is read from code there, and
driven on this port by the debug build's `fail_cache_flush`.
`bugs.dragonflybsd.org` was not searched, for the proof-of-work reason
above, so it is not claimed unreported.

## hammer2_vfsops-recovery-error-ignored

[`dragonfly-hammer2_vfsops-recovery-error-ignored.md`](dragonfly-hammer2_vfsops-recovery-error-ignored.md), a note and no patch: what
a mount does when its recovery fails is each system's policy.

Still present at head on 2026-12-24, read through the forge API: DragonFly
`655836cb9055` at `sys/vfs/hammer2/hammer2_vfsops.c:1357` to `:1360`, and
Kusumi's FreeBSD, NetBSD and OpenBSD heads (`3df307f7db9d`, `64095c3947f2`,
`a3747df96660`) at `:910`, `:1016` and `:865` of
`src/sys/fs/hammer2/hammer2_vfsops.c`, each with the comment "XXX do something
with error". Reproduced on this port and not on a BSD.
`bugs.dragonflybsd.org` was not searched, for the proof-of-work reason above,
so it is not claimed unreported.

## hammer2_flush-one-disk-flushed

`dragonfly-hammer2_flush-one-disk-flushed.patch`.

Still present at head on 2026-12-24, read through the forge API: DragonFly
`e8d31c975795` at `sys/vfs/hammer2/hammer2_flush.c:1493` to `:1496`, and
Kusumi's FreeBSD, NetBSD and OpenBSD heads (`3df307f7db9d`, `64095c3947f2`,
`a3747df96660`) at `:1264`, `:1262` and `:1262` of
`src/sys/fs/hammer2/hammer2_flush.c`. Reproduced on this port, by the counts
of `script/flush-disks.sh`, and not on a BSD. The patch is written against
DragonFly and has not been compiled there. The write-back loop above the flush
keeps the last disk's error alone, so a first disk's failed write is lost where
a second succeeds; this port marks the device in error instead. `bugs.dragonflybsd.org` was not
searched, for the proof-of-work reason above, so it is not claimed unreported.

## kern_dmsg-deferred-abort-after-create

`dragonfly-kern_dmsg-deferred-abort-after-create.patch`.

`kdmsg_state_abort()` on a state still `NEW` only marks it, and
`kdmsg_state_cleanuptx()` finishes the abort once the state's `CREATE` has
been transmitted. The test there asks whether the state is `ABORTING` or
`DYING` and not whether the message just written was the `CREATE`. An
abort of any other state drops `msglk` between marking it and handling its
simulated reply, and a thread that writes to the transaction in that
window, a caller giving up on it with a `DELETE` among them, meets the
same flags and runs a second abort itself: the state's callback runs on
the writing thread, under whatever locks that thread holds. In this port
the callback takes the mutex its caller holds, and the thread waits for
itself. The patch keeps the deferred abort to the message that made the
state, which carries `DMSGF_CREATE` without `DMSGF_REPLY`.

Still present at DragonFly's head `6389efeed219` on 2026-12-22, read
through the forge API, the file kept in the port's working notes outside
this repository (`linux_hammer2-data/p8-notes/aborthold/upstream/`): the
test is at `sys/kern/kern_dmsg.c:1741`. The two commits the file has taken
since this port imported it, `bcbcc84a901c` and `7a91466016b0`, do not
touch the function. The patch was generated from the head's file by
editing a copy and taking the difference, and applies to it with no fuzz.
It has not been compiled on DragonFly and the failure was not reproduced
there: whether a callback in DragonFly takes a lock that a writer of its
state holds was not read, so what is claimed for upstream is the second
abort and not a hang. No BSD port carries the file.
`bugs.dragonflybsd.org` was not searched, for the proof-of-work reason
above, so it is not claimed unreported.

## hammer2_vnops-removal-on-a-full-volume

[`ports-hammer2_vnops-removal-on-a-full-volume.md`](ports-hammer2_vnops-removal-on-a-full-volume.md), a question and not a
patch. The BSD ports refuse a removal at the threshold root's own writes
stop at, where DragonFly refuses none, and a comment there names
DragonFly's commit, so the difference is a choice. The note says what
follows from it on a volume root has filled, what was read on this port,
and at which heads the lines were read on 2026-12-22.

## hammer2_chain-data-pointer-publish

[`ports-hammer2_chain-data-pointer-publish.md`](ports-hammer2_chain-data-pointer-publish.md), a note and not a patch. A
chain's data pointer is stored after the check code's verdict with nothing to
keep the order, and a second shared holder takes the pointer as leave to use
the block. Harmless on amd64, where DragonFly runs. The note says what the
race detector showed on this port, what is argued from code, and at which
heads the lines were read on 2026-12-22.

## hammer2_xops-dropped-statuses

[`dragonfly-hammer2_xops-dropped-statuses.md`](dragonfly-hammer2_xops-dropped-statuses.md), a note and no patch, since its eleven
places are eleven small changes and the retry is a policy. Still present at head on
2026-12-24, read through the forge API: DragonFly `e8d31c975795`, and Kusumi's
FreeBSD, NetBSD and OpenBSD heads (`3df307f7db9d`, `64095c3947f2`,
`a3747df96660`), where the two dropped deletions are at `hammer2_xops.c:1187` and
`:1360`, the flush's at `hammer2_flush.c:1130` (`:1127` in the other two), and
the rename's deletion follows `hammer2_xops.c:552`. Reproduced on this port and
not on a BSD. `bugs.dragonflybsd.org` was not searched, for the proof-of-work
reason above, so it is not claimed unreported.

## hammer2_strategy-dedup-in-place

[`dragonfly-hammer2_strategy-dedup-in-place.md`](dragonfly-hammer2_strategy-dedup-in-place.md), a note and no patch. Still
present at the same four heads: DragonFly's `hammer2_strategy.c:760` and `:782`,
and the ports' `:441` and `:460`, `:447` and `:466`, `:470` and `:489`, in the
order FreeBSD, NetBSD, OpenBSD. Reproduced on this port and not on a BSD.
`bugs.dragonflybsd.org` was not searched, for the reason above. The note's third
case, emergency mode's two in-place arms, was read on 2026-12-25 through the
forge API and is present at DragonFly's `d0da00df5c4e`, `hammer2_chain.c:1516`
and `:1649`, and at the three ports' heads named above, `:1287` and `:1407`,
`:1306` and `:1426`, `:1287` and `:1407`. DragonFly's head had moved since the
day before: its blockref's `modify_tid` and `mirror_tid` have exchanged names
(`827e994bb9f2`), so the arm's snapshot test reads `mirror_tid` there.

## hammer2_freemap-adjust-marks

`dragonfly-hammer2_freemap-adjust-marks.patch` and
`ports-hammer2_freemap-adjust-marks.patch`, two faults of
`hammer2_freemap_adjust()`, the function by which a mount after a crash marks
blocks as allocated.

- A 64-bit element of `bitmapq[]` covers 32 blocks of 16 KiB, and the function
  finds a block's place in it with `& 15`. A block in the upper 256 KiB of each
  512 KiB has a block of the lower half marked for it and stays free. The
  mask was right for the 32-bit `bitmap[8]` that DragonFly's `5cebbe36266c`
  (2015-05-27) replaced; the allocator and bulkfree were moved to the new
  width and this line was not.
- Blocks under 16 KiB share a chunk, and `bmap->linear` is the offset of the
  next one. The function resets it only where it sets a bit. A small block
  written since the freemap's last flush into a chunk that already had its
  bits is left ahead of the offset, and the allocator hands it out again.

Still present on 2026-12-24, read through the forge API: DragonFly
`e8d31c975795`, `hammer2_freemap.c:1073` and `:1113`; Kusumi's FreeBSD, NetBSD
and OpenBSD heads (`3df307f7db9d`, `64095c3947f2`, `a3747df96660`), whose copies
of the file are the same bytes, `:880` and `:913`. Reproduced on this port by
`script/recovery-refuse.sh`, the first by a module with neither repaired and
the second by one with the first repaired;
the patches themselves were built on none of the four.

Reproduced on DragonFly 6.4 too, on a volume no other system had written. Its
header was given the freemap root and `freemap_tid` of two transactions before,
which is the state the function exists for and was made by hand. With only data
written in between, the mount printed `freemap recovery`, and DragonFly's own
bulkfree then counted 2,247 blocks as `ERR(00)->allocated`, against 0 on the
volume as written. On a second copy, 256 MiB and 3,000 small files written
after the recovery left a volume that did not mount again; the unaltered copy
read all 3,001 files. With new files made in between, the mount ended in
`assertion "radix != 0" failed in hammer2_freemap_adjust`, since a directory
entry with a short name has no block. That may be why the wrong marks went
unreported: the recovery is seldom due, and on such a volume does not finish.

A volume recovered by
an unrepaired module keeps the wrong map: 128 MiB then written by the repaired
one took 64 of 3,400 small files, and none after one `hammer2 bulkfree`.
`bugs.dragonflybsd.org` was not searched, for the reason above.

## hammer2_synchro-removed-inode-at-stamp

[`dragonfly-hammer2_synchro-removed-inode-at-stamp.md`](dragonfly-hammer2_synchro-removed-inode-at-stamp.md), a finding without a
patch. DragonFly's head on 2026-12-26 (`2adb8d5c8e34`, `hammer2_synchro.c:692`)
asserts a parent where an inode removed since the scan has none. The file was
read there through the forge API; DragonFly's bug tracker answers a script with
a proof of work and was not searched. The three BSD ports carry no
`hammer2_synchro.c`. Driven on this port alone, by `script/bad-copy.sh`.

## hammer2_vfsops-next-inode-number-unmounted

[`dragonfly-hammer2_vfsops-next-inode-number-unmounted.md`](dragonfly-hammer2_vfsops-next-inode-number-unmounted.md), a finding with its
repair in the text. DragonFly's head on 2026-12-26 (`2adb8d5c8e34`) writes the
counter at every flush of a PFS root and sets it at the PFS's mount alone; both
files were read there through the forge API. DragonFly's bug tracker was not
searched, for the reason above. The three ports' heads that day (FreeBSD
`3df307f7db9d`, NetBSD `64095c3947f2`, OpenBSD `a3747df96660`) hold the same two
pieces and no `hammer2_synchro.c`. Driven on this port alone, by `script/inode-number.sh`.

## hammer2_synchro-table-of-another-inode

[`dragonfly-hammer2_synchro-table-of-another-inode.md`](dragonfly-hammer2_synchro-table-of-another-inode.md), a finding with its
repair in the text. `hammer2_synchro.c` at DragonFly's head on 2026-12-27
(`e196244f5ce9`) was read through the forge API and is the file the note cites.
DragonFly's bug tracker was not searched, for the reason above. The ports carry
no such file.

## hammer2_chain-create-after-failed-lookup

[`dragonfly-hammer2_chain-create-after-failed-lookup.md`](dragonfly-hammer2_chain-create-after-failed-lookup.md), a finding without a
patch, for DragonFly and the three ports. All four heads were read through the
forge API on 2026-12-26 and hold every line the note names. DragonFly's bug
tracker was not searched, for the reason above. Driven on this port alone, by
`script/refused-writes.sh` and `script/bulkfree-badmap.sh`; of the six
functions, the write of a file's block, the freemap's allocator and the
slave thread's insert have a driver, and the three that make names and
inodes were read. The insert is DragonFly's alone, read at
`2adb8d5c8e34` (`sys/vfs/hammer2/hammer2_synchro.c:765`): the ports carry
no such file.

## hammer2_vnops-move-order-across-restart

[`dragonfly-hammer2_vnops-move-order-across-restart.md`](dragonfly-hammer2_vnops-move-order-across-restart.md), a finding with its
repair in the text, for DragonFly and the three ports. All four heads were read
through the forge API on 2026-12-26: none of the four renames marks a group,
and all four restarts pass over a group that is not marked. DragonFly's bug
tracker was not searched, for the reason above. Driven on this port alone, by
`script/sync-root-entry.sh` with `H2_ROOT_KINDS=tree`, and there through the
restart for the PFS root, which is this port's own
("hammer2_vfsops-sync-root-bounded-restart"); the route the note gives for the
other trees was read and not run.

## hammer2_vnops-getattr-zero-bytes

[`dragonfly-hammer2_vnops-getattr-zero-bytes.md`](dragonfly-hammer2_vnops-getattr-zero-bytes.md), a finding with its repair in
the text, for DragonFly and the three ports. All four heads were read through
the forge API on 2026-12-26 and take the count of a file from
`hammer2_inode_data_count()` alone. DragonFly's bug tracker was not searched,
for the reason above. Driven on this port alone, by `test/hammer2-seek.c` under
`script/seek-matrix.sh` and by the block counts of `script/test-fixtures.sh`.

## hammer2_bulkfree-nameless-inodes

[`dragonfly-hammer2_bulkfree-nameless-inodes.md`](dragonfly-hammer2_bulkfree-nameless-inodes.md), a finding with its repair in
the text, for DragonFly and the three ports. DragonFly's head was read through
the forge API on 2026-12-26: `hammer2_inode_unlink_finisher()` writes the link
count of 0 and leaves the inode, and neither `hammer2_bulkfree.c` nor the mount
reads a link count. DragonFly's bug tracker was not searched, for the reason
above. Driven on this port alone, by `script/nameless.sh`.

## hammer2_chain-last-drop-uncounted-lock

[`dragonfly-hammer2_chain-last-drop-uncounted-lock.md`](dragonfly-hammer2_chain-last-drop-uncounted-lock.md), a finding with its
repair in the text, for DragonFly and the three ports. Read on 2026-12-27
through the forge API at DragonFly `67ef6765af9f`; the three ports were read
in local clones, whose code for it is the same. DragonFly's bug tracker was
not searched, for the reason above. Not reproduced anywhere on released code:
both crashes on record are of this port's development tree, with a change
that has not shipped.

## hammer2_chain-unreadable-block

[`dragonfly-hammer2_chain-unreadable-block.md`](dragonfly-hammer2_chain-unreadable-block.md), five findings with their
repairs in the text, for DragonFly and the three ports. DragonFly's head for
the files, `827e994bb9f2` and later, was read through the forge API on
2026-12-30 and holds every line the note names; the three ports' heads are the
local clones', which were read. DragonFly's bug tracker was not searched, for
the reason above. Driven on this port alone, by `script/refused-writes.sh`
("an index block is in memory", "40 files are moved") and, for the freemap leaf of the first, by
the step `moved` of `script/commit-group.sh`.

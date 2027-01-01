Porting notes
=============

The decisions a reader of the source will want justified, in one place so
the headers can stay terse.

## The shape

The three BSD ports carry the DragonFly core and put every OS difference
in `hammer2_os.h` and `hammer2_compat.h`. This port does the same, with
the same file names, the same section order and the same symbol names, so
that a person who knows one of those trees can read this one. Where a
mapping is not mechanical it is marked `XXX` in place, as they do.

`hammer2.h` follows the FreeBSD port rather than DragonFly directly,
because that port already performs the surgery every port repeats: the
dmsg/iocom/ccms cluster layer deleted, the XOP thread pool replaced by
synchronous XOPs, the vnode-lifecycle gates. That is a mapping decision
and it is the right one for the OS-facing half. It is not a decision
about what this port carries: the cluster layer is coming back, and the
XOP thread pool is a decision this project has to make for itself,
because multi-master needs the fan-out the pool provides and the
synchronous XOPs the ports substituted do not provide it. One thing is DragonFly's
rather than the FreeBSD port's: XOPs run concurrently on one inode, where
the synchronous ports let one run at a time. It is what lets the
readahead workers verify one file's blocks on every CPU, and lets tasks
that look up names in one directory do it side by side.

The cluster layer is coming back a file at a time, beside the synchronous
XOPs rather than on the pool. `hammer2_synchro.c` is DragonFly's and is
carried; its thread runs for a SLAVE or soft PFS, and a single MASTER,
which is what `newfs_hammer2` makes, starts none.

`hammer2_ccms.c` is the second of the two transport-free halves and is
carried for the same reason: it reaches no network and calls nothing of
the port's, so a SLAVE's convergence does not wait on the message layer.
Three edits are the port's, and the third is the one that matters.

`panic()` becomes `hpanic()`, which prints, marks the device in error and
returns rather than taking the machine, as it does at every carried call
site. `LOCKENTER` and `LOCKEXIT` are dropped: they exist to class CCMS's
spin against the vnode locks it is held under, and this port has no vnode
lock in that sense, the inode lock being its own and taken at a different
level.

The third is the consequence of the first, and it is the defect the carry
was parked for. `ccms_thread_lock()` and `ccms_thread_lock_nonblock()`
each end their bad-state arm with `panic()`, which upstream never returns
from, and the arm has already released the CST's spin before it. Under
`hpanic()` the call returns, so control fell through to the release after
the `if`/`else` chain and the spin was released twice. Both arms now
return, marked `XXX Linux: hpanic returns` in place, which is the shape
every other carried `hpanic` site already has. The bad state is a
programming error rather than a media fault, so the return value is the
one the function's own contract gives for a lock it did not take:
`ccms_thread_lock()` is `void` and returns, and
`ccms_thread_lock_nonblock()` returns `EBUSY`, which is what it returns
for a lock it could not take for any other reason.

The file's own header comment names all three. The two `hpanic` sites
that are not in a bad-state arm are unaffected: one has `/* NOT REACHED
*/ return(0)` after it, and the other holds no spin when it fires.

## Locks

`hammer2_spin_*` is a `rw_semaphore`, not a `spinlock_t`. FreeBSD maps the
family onto `sx(9)`, which sleeps, so this is not a Linux liberty. All 62
port-relevant acquire sites were audited: none sleeps under the lock, and
none is reachable from an I/O completion path, because the strategy code
takes no spin lock at all and `hammer2_io.c`'s are on the submission side
of the DIO hash. If a future change puts one under `bi_end_io`, the
typedef is the thing that has to move.

`hammer2_mtx`, the chain lock and the inode lock, is DragonFly's `mtx`
carried as a primitive of the shim's own: the lock word in DragonFly's
layout (`sys/mutex.h`, `kern_mutex.c`), the exclusive bit over a count
that is the shared holders or the exclusive holder's depth, an owner,
and one wait queue where DragonFly keeps its link lists, annotated for
lockdep as a sleeping lock. It was a `rw_semaphore` inside a wrapper
until 0.9, and the history of that wrapper is why it is not one now.
The core asks three things of this lock that a `rw_semaphore` does not
promise, and each was patched onto the semaphore separately as a mount
or a tree found it.

The first is ownership. `rwsem_is_locked()` says whether a lock is held
and never by whom, and the core asks the second question, so the
wrapper tracked the owning task itself. FreeBSD gets this from
`sx_xlocked()` for free.

The second is the upgrade. `hammer2_mtx_upgrade_try()` has no Linux
primitive, and the omission is deliberate upstream: `downgrade_write()`
exists and no upgrade does, because upgrading a lock two readers hold
can only succeed by deadlocking one of them. The shim's first answer
was a predicate that succeeded only when the caller already held the
lock exclusively, on the argument that every caller of a `_try` handles
failure by dropping and re-acquiring. The first mount disproved it.
`hammer2_chain_unlock()` takes the shared path, asks for an upgrade and
retries on refusal, so a wrapper that could never grant one made the
first read of a file spin without end, unkillable, holding the mount
until the guest was rebooted. A predicate is not an implementation, and
the interface's shape was an argument for not writing one.

The second answer released the read side and took the write side,
restoring the caller's shared hold when it could not, which is what the
OpenBSD port does at the same place, on the reading that the window
between the two was one the caller's loop revalidates after. The caller
revalidates its own count; it cannot revalidate what another task did
with the lock in the window. `hammer2_chain_lookup()` unlocks a parent
while holding the child it has just locked, a writer queued on the
parent took it in the gap and went down to the child, and the restoring
`down_read()` queued behind that writer. Two tasks holding parent and
child in opposite orders, an order the core never produces. A
million-file tree with a deletion running beside the sync worker reached
it and the status document has the report.

The third answer was DragonFly's: one compare and swap on the lock word,
turning the sole reader into the writer ahead of any queued writer and
leaving a refused caller holding what it held. FreeBSD's
`sx_try_upgrade()` and NetBSD's `rw_tryupgrade()` give their ports the
same two guarantees natively; on a `rw_semaphore` it meant reading a
count layout `kernel/locking/rwsem.c` keeps private, pinned to the
kernel of record and checked at module load by locking a fresh
semaphore each way and reading the word back, with `PREEMPT_RT`, which
keeps a different word, stopping the build. That is a reading of another
subsystem's private state, which no reviewer of the kernel's locking
code accepts, and it is the reason the semaphore had to go.

The third is recursion, decided twice. The first decision followed
NetBSD: a Linux `rw_semaphore` deadlocks against its own holder as a
NetBSD `krwlock` does, so `hammer2_mtx_init_recurse()` was a plain init
and the one path that recursed was to be closed at its call site. That
held for every read, because the reading side of that path arrives with
`HAMMER2_RESOLVE_LOCKAGAIN`, and a shared re-lock by a task already
holding the lock shared was credited rather than re-acquired, since a
second `down_read()` behind a queued writer deadlocks the task on
itself.

The first buffered write reversed it. `hammer2_chain_lookup()`, under
`hammer2_assign_physical()` in the write XOP, returns the inode chain
itself, locked a second time and exclusively, for an inode in DIRECTDATA
mode, where the inode's own block holds the file's data. The caller
already holds that chain exclusively. Lockdep reported `possible
recursive locking` on `h2ch_inode/2` at that line, the writeback worker
sat in `rwsem_down_write_slowpath` against itself, and `sync` never
returned. DragonFly's `mtx` counts a second exclusive acquire by its
holder (`kern_mutex.c`, `__mtx_lock_ex`), and the FreeBSD port keeps that
by initializing the chain lock and the inode lock with `SX_RECURSE`. The
wrapper did what the FreeBSD port does, a depth beside the semaphore
that its owner incremented without touching it.

With the lock word the shim's own, all three are what DragonFly does on
its own word and nothing is beside it: the exclusive holder's re-lock
adds one to the count (`__mtx_lock_ex`), a shared holder's re-lock adds
one past any queued exclusive request (`mtx_lock_sh_again`), and the
upgrade is the compare and swap of `_mtx_upgrade_try`. Exclusive
requests have priority over shared ones, as there. One thing is not
DragonFly's. Its `mtx` hands the lock to the first waiter in its link
list, and a shim whose releaser only wakes its waiters lets a task that
releases and asks again take the lock from each of them for as long as
it runs. A waiter refused for 4 ms, the bound the kernel's own
`rw_semaphore` uses (`RWSEM_WAIT_TIMEOUT`), marks the lock, and new
exclusive requests then leave it to the marked waiters. A lock initialized
with `hammer2_mtx_init()` that recurses warns once and is admitted,
where `sx` without `SX_RECURSE` would panic; the alternative is the
hang. The shared side does not recurse under an exclusive hold, on
DragonFly either. The reading the primitive was judged on is the one
the roadmap named for it, the churn of the tree instrument under
lockdep, and the full-volume gate ran on it first; `doc/history/verification-record.md`
has both.

The DIRECTDATA flag itself is on disk, so a filesystem written by
DragonFly or a BSD port has such inodes whoever mounts it, and the lookup
reads the flag off the media. NetBSD's `#if 0` around the flag's setter
in `hammer2_inode_create_normal()` is therefore not needed here and will
not be carried with that function; the setter is what DragonFly does.

## Sleeping on an address: tsleep, wakeup and the sync thread

DragonFly's `tsleep(ident)` and `wakeup(ident)` make any kernel address a
wait channel. The port mapped `tsleep` to a plain timed sleep while its
three callers were sleeps nothing wakes, bulkfree's throttle and two
short back-offs in the inode and sync code; the sync thread
is woken to stop, freeze and resume, and a sleep that ignores its channel
turned each of those into the full timeout, or into a spin where the
timeout is zero. Linux's own sleep on an address is the hashed pool
behind `wake_up_var()`, whose waiters ask to be woken for one address
only, so `tsleep` and `wakeup` in `hammer2_os.h` are that, and the thread
keeps no wait queue of its own. `wakeup()` takes the full barrier
`wake_up_var()` asks of its caller, because DragonFly's asks nothing.
Without `PCATCH`, which no caller here passes, the sleep is `TASK_IDLE`,
so a thread frozen for the life of a mount is neither load nor a hung
task.

`tsleep_interlock()` with `tsleep(PINTERLOCKED)` is not shimmed. It
queues the thread before the caller's test so a wakeup between test and
sleep is not lost, and carrying that queue entry from one call to the
next needs per-thread state a module does not have. Every site has the
same shape, a cmpset storing a value in the flag word and a sleep while
the word holds it, and every waker changes the word before it wakes. So
each site calls `tsleep_word()`, which tests the word after the thread
is queued, `wait_var_event()`'s order, and is marked `XXX` where it sits.

Two things the synchronous XOPs had never been asked surfaced with the
second cluster element. `hammer2_xop_start()` took the inode dependency
inside its loop over the elements, as the FreeBSD port does, and the
retire releases it once; with two elements the second slept on the
first's for good, and the periodic sync did so holding the PFS root,
which wedged the sync thread and the unmount behind it. The dependency
was then taken once per XOP, and has since been removed (below). `hammer2_xop_start_except()`, the sync
thread's start, is the same routing with one element left out, run in
the caller as every XOP here is: a pool would let the elements of one XOP
overlap, and the port runs them one after another.

The thread writes what it copies itself. A frontend change reaches media
through its inode on the sync queue, whose flush carries the change across
the inode boundary where `hammer2_chain_setflush()` stops; the sync thread
changes chains directly and queues no inode, and a mounted PFS's own sync
clears the flush flags on its way down and stops at each child inode. So
at the end of each pass the thread flushes its own element from the
slave's PFS root down through every inode and flags the path above it.
DragonFly does not need this, its slave being a PFS no one mounts.

The same boundary decides what Linux must do for a dirty page. On
DragonFly every path that dirties file data goes through `vop_write()`,
which marks the inode modified and queues it, or leaves a dirty buffer on
the vnode, which `hammer2_vfs_sync_pmp()` finds when it scans every vnode
and requeues the inode behind it (the `vclrisdirty()` branch). Linux has
no vnode scan and two more ways to dirty a folio: a store through a
shared mapping, and the zeroing `fallocate(2)` does through the page
cache. Both reached the strategy with the inode on no queue, the strategy
wrote or deleted the blocks, and the flush stopped at the inode above
them: `sync(2)` and unmount both left the new blocks unreferenced, and a
mapped write to a file that had been synced read back as the old bytes
after a remount, with the unmount's scrap log naming the inode as
unflushed. `hammer2_writepages()` now queues the inode after its writes,
where `write_iter` queues after its write, so the queue sees every folio
the strategy touched whatever dirtied it. The zero range of `fallocate`
also takes the modification time a write takes, which is its own
contract and not the queueing's.

The order of those two steps is load-bearing and was wrong until
2026-10-15. The flush is gated on the element root's own flags, and the
descending flush clears the root's `ONFLUSH` before the pass ends, so a
pass whose copies are still unwritten below the root reads the root as
unflagged. Re-marking the path only after the flush therefore never made
the gate reachable: the flush was skipped and the unmount scrapped the
copies. Upstream's `hammer2_xop_inode_flush()` re-marks the topology above
the inode before flushing, for the same reason, and the port now does the
same. The flush itself stays gated, so an idle pass costs a lock rather
than a tree walk.

A file write goes to every element in turn and the folio completes at the
last. Upstream lets the first element to complete answer for the others,
which in its parallel threads is a race the slower elements usually still
run; run in order, the others would never be written, and the sync thread
would not catch them up, since the inode XOPs already gave the slave the
master's transaction id. The XOP's FIFOs grow together for the same
reason the dependency is per XOP: the size is one, the arrays are many.

## The DIO layer

On the BSDs a `hammer2_io` holds a `struct buf *`, and the DIO layer
decides when it is written and released. Here `hammer2_open_devvp()` calls
`set_blocksize(bdev_file, HAMMER2_PBUFSIZE)` on each device as it opens it,
which reaches
`mapping_set_folio_min_order()` on the block device's mapping, so every
folio in that mapping is a 64KB folio and one `hammer2_io` holds exactly
one. Caching, writeback and reclaim belong to the page cache; this file
holds a folio reference for the life of `DIO_GOOD`, dirties it on
every drop of a dirty dio, and kicks writeback on `DIO_FLUSH` at the
last; a block held in the dio's own buffer is pushed by the volume flush
before its header (`doc/IO_MODEL.md`). The DIO hash
therefore caches metadata and no longer owns memory.

Read-ahead does not come with the mapping. `read_cache_folio()` and
`mapping_read_folio_gfp()` read the one folio asked for and nothing
ahead of it, so until 2026-09-06 every block of a sequential read was
one synchronous device read, and a comment beside the call said the
opposite. The BSDs hand `cluster_read()` a hint in blocks,
`hammer2_cluster_data_read` for data and `hammer2_cluster_meta_read`
for metadata, both carried as module parameters. On Linux the
counterpart is the kernel's own read-ahead on the device mapping: on a
miss `hammer2_bread()` calls `page_cache_sync_ra()` for the block that
was missed, with a `file_ra_state` kept per device in `hammer2_devvp`,
initialized by `file_ra_state_init()` where the device is opened, and
the read that follows finds its folio in flight. The distance read
ahead is the kernel's own `ra->size`, bounded by `ra_pages`, which
`hammer2_ondisk.c` raises to 4 MiB at open; the two cluster hint
parameters are switches rather than distances, a value below 1 turning
the read-ahead off. They were passed as the page count the request
needs until 2026-10-02, which made a random 4 KiB read ask for 256 KiB
because the hint was a multiple of the 16 pages one 64 KiB block
occupies; the request's own pages are what that argument takes. The
window ramps within `ra_pages` as it does for
any file, and one state per device means two interleaved sequential
readers of one volume share it, which the kernel's algorithm tolerates
as it does for two readers of one file. Both entry points are
`EXPORT_SYMBOL_GPL`, which is what the module's license tag exists
for. `doc/history/verification-record.md` has the numbers.

`hammer2_io_data()` hands the core a pointer it keeps across sleeps, so
the folio must be permanently mapped: `folio_address()`, not
`kmap_local_folio()`. True on every 64-bit target; a 32-bit HIGHMEM
kernel would need mapping around every access, and a `static_assert`
refuses that build rather than corrupting quietly.

`HAMMER2_PBUFSIZE` sits exactly on `BLK_MAX_BLOCK_SIZE`, which is 64KB
only under `CONFIG_TRANSPARENT_HUGEPAGE`. Without it the mount fails
`EINVAL` saying nothing about why, so a second `static_assert` moves that
to the build.

That assert is a bootstrap instrument and not the intended one. The kernel
supplies `mapping_max_folio_size_supported()` (`linux/pagemap.h`), whose
own comment reads: "The filesystem should call this function at mount time
if there is a requirement on the folio mapping size in the page cache." It
returns `PAGE_SIZE` without `CONFIG_TRANSPARENT_HUGEPAGE` and
`1U << (PAGE_SHIFT + MAX_PAGECACHE_ORDER)` with it, so the compile-time
test reaches the correct answer on today's kernels by asking the wrong
question: it reads a config symbol where the kernel offers a capability.

**The mount path must call it and refuse by name**, rather than inheriting
a build-time assert. The block layer's own direction is to derive the
ceiling from the maximum supported folio size rather than from a THP test,
so "THP required" is a fact about a range of releases and not an
architecture. The range is 6.16 through 7.4, measured by reading
`include/linux/blkdev.h` at each tag to 7.3-rc1 and again at 7.4: v6.15 defines `BLK_MAX_BLOCK_SIZE`
as `SZ_64K` unconditionally, and v6.16 is the first to put it behind
`#ifdef CONFIG_TRANSPARENT_HUGEPAGE` with `PAGE_SIZE` on the other side.
Every release the floor admits needs the option. What must never happen is silently splitting one HAMMER2
physical buffer, which would change on-disk semantics.

The file mapping is the other mapping this port owns, and its folios
carry no private data: the strategy layer reads and writes them through
the DIO layer's own folios, so there is no `->invalidate_folio` and
`->migrate_folio` is the kernel's `filemap_migrate_folio()`, the choice
xfs makes for the same reason, where ext4 and ext2 carry buffer heads
and need `buffer_migrate_folio()`. Without one the kernel refuses
every dirty folio of the mapping to compaction and warns once per boot
from `mm/migrate.c`; the full-volume gate carried that warning in 39
of 62 kept logs before it counted plain warnings.

A task holding any HAMMER2 lock is in a NOFS scope, entered and left
by the shim's lock primitives and counted per task in
`current->journal_info` so the release order does not matter. Reclaim
evicts inodes under the inode lock class, so an allocation that may
enter filesystem reclaim while an inode or chain lock is held is an
inversion, and a real one: the flush holds the evicted inode's lock and
wants the holder's. A hundred-thousand-file tree had lockdep report it
three ways in three runs, each fix moving it to the next site: an XOP
allocated under the directory's lock, answered by `GFP_NOFS` on every
blocking allocation in the shim; the VFS allocating an inode under it,
answered by a scope around the `iget`; and `readdir` faulting a user
page under it while filling the caller's buffer, which is not an
allocation this module makes and no mask can reach. The scope at the
lock is the one shape that covers all three, so the site fixes came
out again and the shim's allocations stay `GFP_NOFS` for the reason
`vmalloc` documents, its own scope for that flag. The device
mapping's page cache grabs in the DIO layer keep a scope of their own,
since the volume header reads at mount take no lock. Each inode's own
mapping keeps `__GFP_FS`: its grabs happen with no HAMMER2 lock held,
the write path's included, and the scope covers the ones that do. It
was cleared for a day, copied from xfs, and a million-file tree showed
what that costs when every folio is an order-4 allocation: the
writer's direct reclaim scanned dirty pages it could not write at
seven percent efficiency and the grab failed with three gigabytes
free. ext4 and xfs need no lock scope because reclaim takes no lock
of theirs that their operations hold; this port's writeback takes the
inode lock shared, as upstream's strategy does, so reclaim must never
write it back under one of its locks, and the scope is what keeps
that true.

A block of the device needs 64 KiB in one piece, which the kernel may
refuse where a BSD buffer cache waits for a buffer. The DIO layer then
uses a buffer of its own, asked for with `__GFP_NOFAIL`, because a commit
runs in the task that asked for it and answers others too. The volume
header does not go through that layer, so the mount holds the folio of
each header place until the unmount (`hammer2_volhdr_hold()`, 256 KiB at
the most), and growing a volume takes the ones it adds before it changes
anything. A mount that gets no memory for a header fails with `ENOMEM`:
passing over the copy, as it does for one the media cannot give, could
go on from before the last save, which after a power cut the newest copy
alone holds.

The dirty-chain throttle and the syncer are upstream's, carried after
the BSD ports dropped them. DragonFly's kernel calls
`hammer2_vfs_modifying()` before every modifying VOP, and that calls
`hammer2_pfs_memory_wait()`, which kicks the syncer at half of a
dirty-chain or dirty-inode limit and stalls at the limit, woken with
hysteresis by the flush as chains go clean. While programs call `fsync` the
port kicks it at 8,192 queued files as well: the files of a large copy go to
the media in one commit, and a save beside it waits for that commit. Linux has
no such hook, so
each modifying entry in `hammer2_vnops.c` calls the wait beside the
reserve check, at the eight places a write can begin: a create, a
remove, a rename, a link, `write(2)`, an attribute change, a mapped
write's fault, and an `fallocate()` that can grow the file.
`trigger_syncer()`
is a delayed work on the PFS, run at once by the stall and every
thirty seconds besides, DragonFly's period, doing what `sync(2)`
does: the page cache's dirty folios first, then the chains. A round that a
stall asked for has 64 MiB of file data written ahead of it and does not put
off the next thirty-second one. Its
`tsleep` interlock is `wait_event`'s re-test under the queue's lock.
The counters it reads are kept at the same five sites the port already
counts modified chains, marked `XXX` where they sit in carried files.
The limits derive from physical memory as the saved-chain limit does,
since Linux has no `desiredvnodes`, with upstream's clamps.

The reserve's test is DragonFly's at each of the eight but the remove.
DragonFly compiled it out of its removals; the BSD ports compile it in, and
this port had it from FreeBSD's. A volume root had filled then took no
removal from anybody, and emergency mode, which refuses every other change
of a name so that removals can go on, was refused as well, the test coming
first. `hammer2_remove_refused()` stops a removal at a quarter of the
reserve, half of what no write enters, and not at all in emergency mode. It
is not DragonFly's answer either: a removal writes metadata, and the flush
that commits it needs what is left.

The test counts the bytes dirty in the page cache, and a block is written
whole. A read or a read fault leaves page folios, so a write or a mapped store
that landed in one counted a page where a block would be allocated: on a 2 GiB
volume 54 MiB above the point where writes become data-sync, one byte rewritten
in each of 13,568 files of 20 KiB that had just been read was accepted, as were
16,000 stores through mappings, and the commit that ran out kept none of them.
A folio smaller than its block, when it goes from clean to dirty, now dirties
the rest of what the block takes on the media (`hammer2_block_dirty()`): the
block's other folios, read in where the cache does not hold them as the block's
write would read them, and zero folios from the end of the file to the block's
size. The count is then the block's by the page cache's own arithmetic, with no
counter of the port's beside it to drift. A cold write was never affected,
since `hammer2_write_begin()` makes a folio of the block's size.

That helper makes folios, and a write fault holds nothing a size change takes:
a fault that had read the size before a truncation went on to make and dirty
folios of a block the file no longer reached. A read fills a folio past the end
with zeros (`hammer2_read_done()`), so no byte of the file was at risk, but the
block's write then had a physical size of zero. A truncation now cuts the page
cache under the mapping's invalidate lock (`hammer2_vop_setattr()`), as
`ext4_setattr()` does, and the write fault takes it shared around the helper,
as `ext4_page_mkwrite()` does, so the fault runs before the cut, which takes
its folios, or after it, where it reads the new size. The lock is let go before
the truncation's chain sync: a fill made in between reads zeros past the new
size, so it has nothing wrong to find. The order is `i_rwsem`, the invalidate
lock, the inode's lock. Every read takes the last two in that order, since the
page cache calls `->readahead` and `->read_folio` under the invalidate lock and
`hammer2_read_block()` takes the inode's lock there, and the revalidation of a
replica's inode does the same. One path had them the other way.
`hammer2_vop_ncreate()` writes a symbolic link's target with the directory's
inode lock held, and when the target landed in a folio smaller than a block the
write took the new inode's invalidate lock for the helper. A block folio is
asked for first, so that took a failed allocation, and the two locks were two
inodes'. Lockdep's class for an inode lock is its level in the tree, a
directory beside the files of its level, so it reported the order, and a
report turns lockdep off for the rest of that boot. A link's write skips the
helper (`hammer2_write_end()`): a target is a page at the most, which is its
whole block, and the helper had nothing to dirty for it. A write and a write
fault also hand the block's missing folios to `page_cache_ra_unbounded()` under
the lock, which reads each run of them with one lookup of the block where a
read apiece made one for each folio.

A truncation reads the block its new end falls in before it changes anything.
`hammer2_zero_tail()` reads that block to zero its tail, and it ran after the
page cache was cut and the size set in memory, so a block that could not be
read, on a check code that does not match or a device error, failed the call
with the size changed in memory and not in the inode: `stat` answered the new
size until the inode left memory and the old one afterwards.
`xfs_setattr_size()` zeroes its tail ahead of its size change for the same
reason. Past the cut only an allocation can still fail the call.

A block written at another physical size takes its media once. The reserve
admits a dirty page for the block it will be written as, and
`hammer2_chain_resize()` took two: its call of `hammer2_chain_modify()`
allocated a block of the old size, read the old block and copied it there, and
the block that was kept was then allocated beside it, the first being left to a
bulkfree. A write entry close to the reserve is a data-sync write, so `write()`
found its error at once; stores through a mapping are admitted by the fault and
written later. On a 2 GiB volume near its reserve 6,268 stores into blocks that
then compressed from 32 KiB on the media to 8 were accepted, the sync that
wrote them ran out of room at 40.1 KiB of media a file against the 32 admitted,
and none was kept. The resize copies nothing its caller wants, as its own comment says, so a
data block's size is now set first and one modify, with the data optional,
allocates it. Two things follow from reading nothing: the write is cheaper by
the read of the old block, and a block whose old copy cannot be read can be
written over at another size, as it could at its own. A directory entry and an
indirect block keep the two calls. DragonFly and the three BSD ports have the
two calls for every type.

In the three ports an XOP holds a place in its inodes' dependency lists from
its start to its retire, and every other XOP on those inodes, one that only
reads among them, waits for it. This port carried the lists and has removed
them. DragonFly has none: it sends the XOPs of an inode to one worker, and only
where the inode has more than one element, because there a modifying XOP is done
once a quorum has answered and a later one could overtake it on the rest. Here
the elements run one after another on the caller, the XOPs that change a tree
are ordered by `xop_sem` across all of them, and what a reader reads is guarded
by the chain locks, so the lists guarded nothing. They cost every lookup in a
directory its turn: on a release build in one boot, eight tasks looking up
uncached names in one directory did 38,000 to 55,000 a second with them and
235,000 to 394,000 without, and one task the same either way. Two faults of the
lists went with them, a rename inside one directory that gave its place up
twice, which the ports still have, and a wake sent to the wrong list
(`doc/upstream/ports-hammer2_admin-xop-ipdep-wakeup.patch`).

The synchronization pass had no test at all, here or upstream, and filled a
device smaller than its master's to the last block. `hammer2_sync_noroom()`
stops new keys and data at six sixteenths of the reserve, under root's own
eight, any other copy at four, and the start of a pass at five, so that a
pass failing every five seconds does not take the rest a few blocks at a
time. The rollback that begins a promotion is a pass too, and goes down to
four for everything it copies: what it puts back was admitted once, and what
it replaces is a bulkfree's to return. One that stops there fails the
remount with `EBUSY`, as any rollback that does not verify.

## The device layer

`hammer2_ondisk.c` landed on 2026-08-26 and is the first file where the OS
half was rewritten rather than carried. FreeBSD reaches the device through
GEOM: `namei()` resolves a path to a vnode, `vn_isdisk_error()` checks it
is a disk, `VOP_ACCESS()` checks the permission, and `g_vfs_open()` later
attaches a consumer. Linux has one call that does the first three,
`bdev_file_open_by_path()`, and it opens as well as resolves.

That collapses two functions and splits one differently:

- `hammer2_lookup_device()` is not carried. It is the three checks the one
  Linux call already performs.
- `hammer2_init_devvp()` here parses the colon-separated device list and
  records paths, opening nothing. `hammer2_open_devvp()` does the opening.
  FreeBSD splits it the other way, holding a vnode reference from `init`
  and calling `g_vfs_open()` from `open`. The `struct super_block *` the
  header declares on `init_devvp` is unused and kept so the four trees read
  side by side. The error reporting moved with the resolution: FreeBSD
  diagnoses a bad device path in `init_devvp`, and here nothing in that
  function can fail, so a bad path is diagnosed at open.
- `hammer2_gaccess_devvp()`, `hammer2_getw_devvp()` and
  `hammer2_putw_devvp()` are not carried. They adjust a GEOM consumer's
  write count around a volume-header write. Linux states the access it
  wants once, as a `blk_mode_t` at open time, and has nothing to adjust
  afterwards.
- `hammer2_access_devvp()` is declared in the carried `hammer2.h` and so
  has a body, but not FreeBSD's. `VOP_ACCESS()` plus
  `priv_check(PRIV_VFS_MOUNT_PERM)` asks two questions Linux answered
  earlier: the mount capability before `->get_tree()` ran, and the device
  permission inside `bdev_file_open_by_path()`. What is left is whether
  the file that call returned is open for writing, which is what a caller
  passing `rdonly == 0` means.

The holder passed to the open is the superblock and the holder ops are the
kernel's own `fs_holder_ops`, which is what every in-tree filesystem
passes and what makes the device's freeze, sync and `mark_dead` callbacks
reach a mounted filesystem at all.

Two reads replace GEOM provider fields: `bdev_logical_block_size()` for
the sector-size check `hammer2_open_devvp()` inherits from FreeBSD, and
`bdev_nr_bytes()` for the media size that both `hammer2_read_volume_header()`
and `hammer2_verify_volumes_common()` compare volume sizes against.

`hammer2_read_volume_header()` runs before any `hammer2_dev_t` exists, so
it cannot use the DIO layer. It reads the same block device page cache
directly with `read_mapping_folio()`, which is legal for the same reason
the DIO layer's reads are: process context, and the mapping's minimum
folio order already set. It also length-checks the folio it gets, for the
same reason `hammer2_io_folio_check()` does.

The kernel has no in-kernel uuid formatter or parser of the shape the BSDs
use. `snprintf_uuid(9)` appears twice in this file, once to compare the
filesystem type uuid against `HAMMER2_UUID_STRING` and once to print a
mismatch. The comparison is done as bytes against a `static const struct
uuid` spelled out beside the string it equals, and both print paths use
the kernel's `%pUl` extension, which reads the DCE layout `struct uuid`
already has.

The device's errors are read by the filesystem, not the block layer's
caller. Every write this port makes, data and metadata, goes into the
block device's page cache through the DIO layer, and the block layer
writes that cache back and records a failed write on the device
mapping's error sequence. Nothing a file's `fsync(2)` or a `syncfs(2)`
reads looks there: `file_write_and_wait_range()` reads the file's own
mapping, which was marked written the moment its folios were copied
into the device cache, and `syncfs` reads the superblock's. Upstream's
`fsync` ends in `vfsync()`, which writes the vnode's buffers through to
the device and returns the device's answer, and its flush does the same
through `VOP_FSYNC` on the device vnode, printing the error and dropping
it, as every tree does. `hammer2_vfs_sync_devs()` is the Linux half of
both: the commit has sent each device's cache and waited for it
(`hammer2_devvp_sync()`), and it asks `errseq_check_and_advance()` on the
device mapping against a cursor each `hammer2_devvp` sampled when it opened,
the shape ext4 keeps in `s_bdev_wb_err`. A new error is set on the superblock, so `syncfs`
reports it once to each descriptor, and `fsync` sets it on the file's
mapping too, so each descriptor on that file reports it once through
`file_check_and_advance_wb_err()`. xfstests generic/441 and generic/484
were the readings: before this both passed over a device returning `EIO`,
because `fsync` returned with the blocks still in the device cache and
the test had restored the device before the kernel wrote them. Since 1.0.185
the first write 441 fails is a block of the file and not a read of the
free map, so the volume stops, and a descriptor opened afterwards is told
`EIO` where the test expects none. The suite has a rule for a filesystem
that stops there, which the adapter names, and `fsync-errseq.sh` reads the
rest: each descriptor told once, a volume that goes on after a failed read.
The cost
is that `fsync` now writes every dirty block of the device, not the
file's own, since the DIO layer keeps no per-inode set of device ranges;
the latency reading in `doc/history/verification-record.md` is where that
shows, and the `DEFER` beside the helper names the number that reopens
it.

## fsync commits the PFS

Upstream's `hammer2_vop_fsync()` writes the file's data and flushes the
inode's chains with `HAMMER2_XOP_INODE_STOP`, and says in its own comment
that it does not flush the root topology: the inode stays on the sideq
and the syncer carries it to the volume root up to thirty seconds later.
Until then nothing the volume header points at reaches the new blocks,
and a crash loses what `fsync` acknowledged. DragonFly 6.4.2 does exactly
that, five rounds of five
(`doc/upstream/dragonfly-hammer2_vnops-fsync-root-topology.md`), and the
three BSD ports carry the same body, so there is no port to follow.

Linux defines `fsync(2)` as durable on return, and the port's `fsync`
therefore commits. After the file's data is written it runs the pair `->sync_fs`
runs, `hammer2_vfs_sync_pmp()` and then `hammer2_vfs_sync_devs()`: the
sideq, the PFS root flushed with `HAMMER2_XOP_VOLHDR`, the volume header
and the devices beneath it. The carried sync is called, not changed, so
the change is a caller in the OS half and upstream's sync reads as it
did.

The commit takes a part of the sideq. Upstream puts the inodes the media
must show together in one dependency group (a new inode with its
directory, a rename's two directories with what it moved), and a sync
that restarts already takes the marked groups alone. `fsync` marks the
group of its file (`hammer2_sync_mark()`) and commits the marked ones; an
inode left behind is in the state a change during any sync leaves it in.
Taking the whole sideq made a save beside eight tasks creating files wait
for two syncs of some 30,000 inodes each, about three seconds. The syncer
commits in the same way, 2,048 inodes at a time, and lets the waiting
`fsync` calls go between two batches.

Four things make a part safe. A directory that changes its parent has
its group marked at the rename, since a later move may be valid only after
it and share no inode with it. An `fsync` queues its file before the
commit, whose pages a writeback may have written without having queued it
yet. An inode whose last name went to the media in an earlier commit goes
with whatever is committed after its eviction, since a crash before then
leaves it there with no name and nothing to free it. And the commit is of
everything (`hammer2_sync_whole()`) for a
cluster of several elements, for a lease holder, after a sync that left an
inode out for want of room, and on a device that is or was in emergency
mode: in the last two a group is not whole by itself. `sync(2)`,
`syncfs(2)`, a freeze, a snapshot and an unmount always commit everything.
So does an `fsync` of a directory: a file moved from one of its
subdirectories to a directory elsewhere shares no inode with it, and ext4
and XFS keep that move (xfstests generic/335; Btrfs does not promise it).
`script/commit-group.sh` makes each of these on a volume and reads a copy
of the image as it stands after the `fsync`; its control is a module whose
commit takes the marked groups whatever state the PFS is in. DragonFly and the BSD ports have no
commit in `fsync` to compare with.

Three things come with it. The commit is a filesystem-internal write, so
`fsync` runs under `sb_start_intwrite()`, as ext4's and btrfs's commits
do: `hammer2_freeze_fs()` stops only the syncer, and without the
protection an `fsync` on a frozen volume committed under the freeze. The
protection starts before upstream's inode flush and not at the commit,
because that flush runs in a normal transaction, which a freeze's own
sync does not wait for, so a freeze arriving during it could complete and
leave the flush writing to a frozen volume. A flush error in
the commit is recorded by `hammer2_sync_error()` on the inode that failed,
and the kernel's `mapping_set_error()` records it on the superblock too;
`hammer2_vfs_sync_pmp()` itself returns no error (`error = 0; /* XXX */`,
carried). The two calls of upstream's body return the core's codes, which
upstream's VFS takes as they are, and `fsync` negated them as if they
were errnos until 1.0.116: `HAMMER2_ERROR_EIO` is 1, so a flush that
could not read the device answered `EPERM`, and since the nonzero return
skipped the commit and the recording with it, no later `syncfs` heard of
the failure. Both now go through `hammer2_sync_error()`, which converts
and records.

A commit's failure names no file, so every descriptor opened before it is
told at its next `fsync`, and that needs a cursor on each descriptor. The
superblock's sequence has one, `f_sb_err`, and `fsync` advanced it until
1.0.116. That cursor is `syncfs(2)`'s, and in the kernel of record
`syncfs` alone advances it (`fs/sync.c`): an `fsync` that advanced it
marked the error seen, so a descriptor opened afterwards read nothing
from `syncfs`, which is what xfstests generic/484 asks, and a `syncfs` on
the reporting descriptor read 0 where ext4's reads `EIO`. The PFS
therefore keeps a sequence of its own, `fsync_err`, set by
`hammer2_sync_error()` and by `hammer2_vfs_sync_devs()` beside the
superblock's. `hammer2_vop_open()`, which the file and
directory operation tables carry for nothing else, samples it into the file's `private_data`, and
`fsync` checks and advances that sample under `f_lock`, the lock
`file_check_and_advance_wb_err()` takes for the mapping's cursor.

A freeze holds out the writers the VFS knows. The port has others that
write a device with no `sb_start_write()`: the cluster server's snapshot,
delete and lease commands, the sync thread's pass and the writing
ioctls. A device's mounts are several superblocks, any one of which a
freeze (`fsfreeze(8)`, or a device freeze reaching every registered
superblock) may hold while the others stay thawed. Each such writer
counts itself in on every local device of its PFS, then reads the frozen
state of every mounted PFS with an element there, under `hammer2_mntlk`,
and refuses if one reads frozen (`hammer2_pfs_wbegin()`);
`hammer2_freeze_fs()` waits until none is counted on its own devices.
The count comes before the read, so a freeze either sees the writer or
is seen by it. Writers refuse and never sleep on the gate: the server
answers `EAGAIN` for a snapshot or delete and `BUSY` for a lease command,
the thread tries its pass again a twentieth of a second later, the ioctl
returns `EBUSY`. An ioctl on a read-write mount also takes
`sb_start_write_trylock()` on its own superblock, since its snapshot
and growfs paths take that superblock's `s_umount`
(`hammer2_sync()`), which the freezer holds while `->freeze_fs` waits.
A superblock mounted read-only is frozen with no call into the module
(`freeze_super()` in `fs/super.c`), so a writer counted in just before
such a freeze is not waited for, and a device freeze reports success
when one holder failed and others froze (`fs_bdev_freeze()`): the
guarantee is for every holder whose freeze succeeded. A mount of another
PFS on a frozen device, and the election it runs, are not gated.

On a lease holder `->sync_fs` with `wait` set waits for a replica's
acknowledgment as `fsync` does, and the kernel calls it from places
where that wait would be wrong. It waits only while `s_active` is
nonzero and the superblock reads unfrozen, since an unmount syncs after
`s_active` reaches 0 and a freeze syncs once `SB_FREEZE_PAGEFAULT` is
set (`fs/super.c`). The module's own syncs, the syncer's work, the
read-only remount and `hammer2_sync()`, call
`hammer2_sync_filesystem()`, a copy of the kernel of record's
`sync_filesystem()` that calls `->sync_fs` through a body that never
waits: the remount ends the holder's term, and a sync that waited there
would wait on a round its own remount ends. The copy is `/* Linux */`,
has no upstream counterpart, and must follow `sync_filesystem()` when
the kernel of record moves.

A lease holder's reserve reads its replica's room. Upstream's
`hammer2_vfs_enospace()` takes the least free space and the largest
reserve over the PFS's master elements, and a holder registers no
element for its replica, so it counted its own device alone and admitted
writes the replica's pass then failed to store. One `/* Linux */` call
after that loop, `hammer2_lease_enospace()`, folds in the figure the
replica's last credited `VERIFIED` carried, as the difference between
the two devices' free space at that cut, while the link can carry a
request. The difference, and not the replica's free space as reported,
is what charges the bytes the holder flushes between two
acknowledgments.

A replica elected by its mount rolls its element back before it writes
(row 8 of the lease note, section 11's P3). The rollback runs in the
element's own sync thread, the one writer of the element a replica has,
as a pass whose source is the element's kept target, so nothing new
writes a cluster element and the compare is upstream's with its keep
arms switched off. The election cannot run it itself: it holds
`hammer2_mntlk`, which the thread takes by a try to find and hold its
target, and a pass may be running on the element. It asks the
thread by a ticket on the PFS and sleeps on a wait queue of its own with
the lock let go, and finds the PFS again by cluster id and ticket when
it wakes, since an unmount may free it meanwhile. Before asking, it
raises the transaction id past the element root's newest, so the
rollback's own writes carry tids above every chain the unfinished pass
left; after the held commit it raises again past the recorded cut, rule
1. The verified pass deletes its target before it records its level, so
no volume header carries a cut beside a target taken below it. All of
it is `/* Linux */`; no BSD port has the lease.

The write path's promotion within twice the reserve (upstream's case 1,
`IOCB_DSYNC` here) used to reach a lease holder's wait for a replica
round through `->fsync`, so a plain `write(2)` could answer `ETIMEDOUT`,
the wait ran inside the write's freeze count, and a fill near the
reserve cost a round per write: 168 MiB took 122 s and moved 14.5 GB
over the link. The promotion needs the strategy to allocate now and no
more, so it runs fsync's commit (`hammer2_fsync_file()`) and does not
wait; the difference above charges what it commits. A caller's own
`O_DSYNC` or `O_SYNC` write still waits.

What each descriptor hears is measured against ext4 on one dm target
(`fsync-errseq.sh`; the record, "fsync answered EPERM, hid the error
from syncfs, and a failed write left a volume that did not mount"). Where
the failure is the commit's, a flush that could not read the device or a
device write that failed, both filesystems report `EIO` to the failing
`fsync`, to a `syncfs` on that descriptor and to the first `syncfs` on
any other, and to nothing after; the port also reports it once to an
`fsync` of an unrelated file on a descriptor opened before the failure,
where ext4, whose failure was a page of one file, reports nothing. That
is the port's choice, since a commit covers other files too. Where the
failure is a data block's own, its allocation refused in the file's
writeback, the strategy code records it on that file's mapping and
nowhere else, and the port reads as ext4 does. Neither drops a failure
on a descriptor that has not been told of it. A waiter whose commit
failed hears of it through `fsync_err` and no other way: the failed
commit leaves `fsync_done` where it was, and the waiter's own commit then
finds the device's error already consumed by `hammer2_vfs_sync_devs()`,
which is a reading of that function, not a run.

And the volume header is followed by a second device cache flush, since
the flush before it orders only what the header points at, and a drive
with a volatile cache holds the header itself until a later flush. On a
device without a write cache the block layer completes that flush at
once, as it already did the one before the header.

The flush before the header goes to every disk of the volume. Upstream
writes the dirty buffers of each back and then issues the flush on the
root volume's device alone, so on a volume of two disks the second could
still hold in its cache a block the header names.
`script/flush-disks.sh` reads the flush requests each disk completed: 20
commits that wrote the second disk flushed it 0 times before the change
and 20 after.

A device write that fails is final, and the volume stops there. The
buffer cache does not write a buffer again once its write has failed:
`bh_end_async_write()` (`fs/buffer.c`) leaves it clean and not up to
date, where DragonFly's buffer daemon requeues a `B_ERROR` buffer until
it is written, and the mapping's `AS_EIO` bit is cleared by whoever reads
it first. So the blocks of a flush whose writeback failed were lost, and
the next sync, finding its chains clean and the device writing again,
committed a volume header that named them: a volume given one failed
writeback under dm-flakey and then a sync did not mount again, its
super-root failing its check code. `hammer2_devvp_sync()` now marks the
device when a write to it fails (`hmp->wrerror`), whichever flush found
it. `hammer2_dev_in_error()` reads that mark beside the module's flag,
and `hammer2_pfs_in_error()` reads it for each device the PFS has an
element on, at every place the flag was read. The ten writing ioctls
read neither, and on a device in error `REMOTE_ADD`, `_DEL` and `_REP`,
the PFS create and growfs answered success for a change no header would
carry; each of the ten now answers `EIO` beside its read-only refusal,
`script/ioctl-remote.sh` the run that reads them. That read looks at
devices the PFS does not own. A local device stays while the PFS is
mounted, since each element's device carries a mount count from it. A
remote element's does not: its slot empties when its link ends with the
PFS still mounted, and the connection's device is freed when its last
proxy goes, which on a mount nothing has been looked up in is at once.
The remote element's own code reads a slot under the root inode's
cluster spin and takes a reference. A frontend path that looks at every
slot takes neither, so it reads the slot and the device inside one RCU
read section, in `hammer2_pfs_in_error()`, in `hammer2_remote_has_slot()`
and in `hammer2_pfs_bdev()`, which hands its caller local devices only
and is what the device sync, `statfs`, the discard after a fault and
the emergency-mode ioctl now go through; and a connection's device is
freed a grace period after its last reference
(`kvfree_rcu_mightsleep()`). The synchronization pass looked into its
source's slot the same unguarded way at two places where it does not
hold `hammer2_mntlk`, under which a slot is detached before its device
can go. It asks through `hammer2_pfs_slot_is_conn()` at the blockset
copy, and its stale delete takes the device from one read of the slot
through `hammer2_pfs_bdev()`, where a first fix had tested one read and
passed on a second. A grace period added
before a local device's free at first is taken out again: no reader
needs it, and every unmount paid for it. `cluster-wire.sh` under
`H2_WIRE_SLOTHOLD=1` is the reading: a debug knob holds an `fsync` between
its read of the slot and its look at the device while a second dial ends
the link, and the control, a module that frees the device at once, is
reported by KASAN. The arm holds an `fsync`; the ioctl and the pass's
two reads follow the same rule and no run holds either. The delete of
a PFS had the same fault from the other side. It was handed a
connection device by a caller whose snapshot held it, freed that
snapshot's PFS, and then tested the device and sent SNAPDEL on it;
with the link ended, the PFS's chains had been the device's last
references. `hammer2_pfs_delete_byname()` now takes its own reference
before the free. Two callers arrive that way, the pass after a second
dial and the unmount's cleanup, which runs after the unmount has ended
the link, and `cluster-wire.sh` under `H2_WIRE_SNAPHOLD` drives each
with two debug waits around the delete. The pass's delete is a try of
`hammer2_mntlk`, and a refusal was recorded for the unmount's cleanup
alone, so a refusal by a mount or a PFS create left the snapshot's PFS
in memory with its chains on the connection's device, and the next
pass's end overwrote the record. The pass now deletes a recorded
snapshot ahead of its test for a source, so with the link down as well,
found by the cluster id it recorded before the refused delete
(`hammer2_pfs_dev_byclid()`); `H2_WIRE_SNAPHOLD=refuse` reads it with a
mount as the holder and `=refusecut` with the link then hung up. A pass
also holds its source snapshot's PFS until its own delete, and a delete
by name answers `EBUSY` for a held PFS as for a mounted one, since a
`pfs-delete` of the name during a local pass freed the PFS under its
scan (`cluster-sync.sh` under `H2_SYNC_SRCDEL=1`). The discard after a fault, which took the PFS's first
slot alone, now takes each of its local devices, so a cluster's second
device in error no longer keeps its dirty folios until the unmount; no
run has a cluster on two devices with one in error. So a marked device gets
no volume header and no dirty block, a write to any PFS on it is
refused with `EIO` from the failed write on, and the media stays at its
last commit, which is what btrfs does with its superblock when a
commit's writeback fails (`btrfs_commit_transaction()`). The chains stay
in memory above blocks that never reached the media, so on a marked device
`hammer2_chain_load_data()` answers `EIO` for a changed block it has to
read again and tests the check code of every other one, tested before or
not. Without that a directory's block read back as zeros and listed empty
(`fsync-errseq.sh`, the flakey arms; `sync-io-fault.sh`). A PFS has no
mark of its own: one was kept at first, set by the sync that found the
failure, and a second PFS on the device, or the same PFS when a flush
outside `->sync_fs` found it, went on accepting writes until its own
next sync. The mark is per device where `hpanic`'s flag is the module's:
a second volume mounted beside the failed one goes on writing, and the
failed one, unmounted and mounted again in the same module load, reads
its last commit and takes writes. A failed cache flush in the volume
step marks the device too (`hammer2_dev_flush_failed()`), the one before
the header or the one after it, since a request the module sends sets no
error sequence that another PFS of the device could read; and where the
flush before the header failed, no header is written over it. Upstream
writes the header after a failed flush and returns the flush's status
(`doc/upstream/`, the flush patches). One limit is known and not driven:
the mark does not tell a data block's device write from a metadata
block's, and either stops the volume, where only the second has to, which is
the `DEFER` beside `hammer2_devvp_sync()`. A data block the allocator could
not place never reaches the device and is its file's error alone.

Concurrent callers share a commit (`hammer2_fsync_commit()`). Each takes
a ticket once its own data is written and its inode is queued and marked,
and joins the next commit in the same step; the first to join leads it. The
leader waits for the running commit, closes its own to newcomers and runs
the sync, so every ticket up to then belongs to an inode marked before the
sync began, and a caller that commit covered returns without running one.
The commit syncs and flushes a marked inode itself. A caller that finds
another commit running does that first for its own, beside it, since it
could only wait; alone it would do the work twice. The callers sleep on a
wait queue for their commit, as `jbd2_log_wait_commit()`'s do: in a lock's
queue they spun for the length of the commit, about 45% of the processor
time of a profile with 32 of them, and each then took the lock in turn to
learn that it was covered. On a lease holder the caller that has something to
commit asks its replicas as it takes its ticket, and not after the commit, so
that their request is on its way while the commit runs. This is the group commit a
journaling filesystem runs, kept in the OS half: the carried sync
serializes on its flush transaction, and without the ticket each waiter
ran a whole commit of its own after the one that had already covered it.

Programs that save one file after another come back together, just after
the commit that let them go. Those that had waited behind it lead the next
one at once, so the others miss it, and the two halves take turns: a save
by eight programs waited for two commits. The leader therefore waits for as
many tickets as the last commit had, no longer than that commit took and
never over a millisecond (`hammer2_fsync_gather()`), which is what
`jbd2_journal_stop()` does for its handles. Programs that pause between
their saves do not come back in time. Each wait that fails makes more of
the following commits go without one, up to 128, and a lone program never
waits. On a disk that takes 200 us a request, eight programs saving
without a pause went from 5,876 to 10,380 saves a second, and eight that
pause for up to 2 ms kept their 3,800.

On the release guest, sixteen threads each writing 4 KiB and calling
`fsync` on their own file committed 254 times a second before and 1344
after, one thread 263 and 272, ext4 beside them 2036 and 289; one
`fsync` costs a median of 3.4 ms, as ext4's does on the same virtual
disk, where it cost 84 us when it committed nothing
(`doc/history/verification-record.md`, "fsync commits the volume").

The directory's `fsync` came with it. `hammer2_dir_fops` had none, so the
VFS answered `EINVAL`, where DragonFly's one vop table serves directories
with the same function. Added alone it is a false acknowledgment: with
the directory `fsync` and not the commit, xfstests generic/065 read five
links and two files missing after the power cut where it had stopped on
`EINVAL` before.

## Reading the kernel, not guessing at it

The kernel tree of record on this machine is a headers package: the
`include/` hierarchy is complete and the `fs/` and `block/` directory
skeletons are there, but no `.c` file is. Both trees present were checked
on 2026-08-26 and neither ships one.

That is a fact about the tree and not about the question. Every one of
those files is published at the tag `KERNEL_REF` names, so a question
about what a kernel function actually does is answerable in one fetch,
and the answer is the kernel of record's rather than a nearby version's.
Three questions were settled that way the same day: whether HAMMER2 can
mount through `get_tree_bdev()` (`fs/super.c`, `fs/btrfs/super.c`),
whether `M_WAITOK` can be made not to fail (`mm/slub.c`), and whether
`bdev_file_open_by_path()` reflects `BLK_OPEN_WRITE` into `f_mode`
(`block/bdev.c`, `fs/file_table.c`). The last had been a `DEFER` on the
grounds that the file could not be read.

So: a question about kernel behavior is not a `DEFER` candidate merely
because the source is not on disk. Compiling proves a field exists and
never what sets it, and reading a BSD port proves what BSD does. Cite the
file and the tag in the comment, as those sites do, since a reading from
an unnamed version is worth about as much as a guess.

## Types and conventions

Errnos inside the module are **positive**, the BSD convention the carried
core assumes (`hammer2_chain.c` returns `EAGAIN` bare). The VFS entry
points negate at the boundary, and `hammer2_io.c` negates what the page
cache returns. `hammer2_error_to_errno()` therefore returns a positive
value and its callers negate.

One value does not cross the boundary unchanged. Upstream maps a check
code mismatch, and any error it has no name for, to `EDOM`, and
DragonFly's `read(2)` hands that to the caller. Linux's `read(2)` has no
such value: a block that failed its checksum is `EIO` to every filesystem
in the tree, and `EDOM` out of a read presents as a libm failure to
anyone who sees it. `hammer2_vfs_errno()` in `hammer2_os.h` translates
`EDOM` to `EIO` and negates, and every entry point the VFS calls returns
through it, lookup, readdir, the folio read and the root inode at mount,
so a corrupted directory block presents the same way a corrupted data
block does. The core keeps its own mapping, which is the pattern for
every such difference: the carried function stays upstream's and the
Linux entry point owns what Linux sees. Measured on `f9`, the fixture
with one data byte altered: before the translation `cat` reported
"Numerical argument out of domain"; after it, "Input/output error", with
`hammer2_chain_testcheck` naming the block in `dmesg` both times.

A timestamp on the media is unsigned microseconds in 64 bits. The super
block is told that range through `s_time_min` and `s_time_max`, so
`notify_change()` clamps a time before `hammer2_timespec_to_time()` sees
it, rather than a negative or far-future time wrapping and reading back
different after a remount (xfstests generic/634). The top second is left
out of the range so its microseconds cannot carry past the width.

`FIBMAP` counts in filesystem blocks, as `bmap()` in `fs/inode.c` says,
and `->bmap` here returns the block offset shifted by the inode's block
bits; the first version returned 512-byte sectors and `filefrag -B` read
every block 128 times too far out (xfstests generic/519). Where that test
goes on to fail is the format's: its three 1 MiB writes of one byte value
are forty-eight identical blocks, which dedup stores once, so every block
reports the same physical address and the test's overlap check, written
for a filesystem without dedup, fires.

`hammer2_xop_strategy` carries a `struct folio *` where the BSD ports carry
a `struct buf *`. The initial import wrote `struct bio *` there, taken from
the H0 API map's row pairing BSD's `struct bio` with Linux's, which is a
mapping by name. The field is the destination of a logical file read, and
no caller that can produce this xop has a bio to put in it: `->read_folio`
is handed a folio and `->writepages` iterates them. A `bio` is the block
layer's request object, which is the layer beneath `hammer2_io.c`, not the
one above it. Nothing had used the field, so this cost nothing to correct;
it is recorded because the same reasoning applies to every remaining row of
that map, which was written before the DIO layer existed and pairs types by
name rather than by role.

`hammer2_inode` keeps the FreeBSD port's *pointer* to the VFS object,
reached the other way through `i_private`, rather than embedding `struct
inode`. Embedding is the Linux idiom and saves an allocation, but it would
hand the lifetime to `alloc_inode`/`evict`, and the core creates inodes
before any VFS object exists and after it is gone.

`<sys/uuid.h>` gives the BSDs the DCE 1.1 `struct uuid`. The kernel's
`<linux/uuid.h>` defines an unrelated opaque `uuid_t` and no `struct
uuid`, and the core reaches `uuid->node[2]` by name, so the BSD layout is
defined in `hammer2_disk.h` and checked by size assertions.

`RB_*` and `TAILQ_*` come from `sys/tree.h` and `sys/queue.h`, vendored
from freebsd-src. Linux's `rbtree.h` is a different interface and the core
has twelve `RB_` sites in `hammer2_chain.c` alone; converting them turns a
carry into a rewrite for no gain. The `makefs` port vendors the same two
files for the same reason. One thing FreeBSD's `tree.h` lacks that the
core relies on is DragonFly's scan bookkeeping, a list of the scans in
progress on the tree head that `RB_REMOVE` moves past the node it
removes, so a callback may release the tree's lock and a sibling may go
in the meantime; `hammer2_rb.h` carries that over the vendored tree
rather than editing it, after a flush walked into a freed chain
(`doc/history/verification-record.md`, the closure's seventh defect).

Two names in those vendored files collide with the kernel's own macros and
are spelled `BSD_LIST_HEAD` and `BSD_RB_ROOT` here, with the two core use
sites updated (`hammer2.h`, `hammer2_rb.h`) and marked. Both compilers
reported the redefinition independently once the W=1 warning set was
turned on. This is not cosmetic: `hammer2_io.c` includes four kernel
headers *after* `sys/queue.h` and `sys/tree.h`, so the BSD definitions are
live for the rest of every translation unit, and the day a kernel header
uses `LIST_HEAD` or `RB_ROOT` at file scope the build breaks somewhere
that has nothing to do with either file. `sys/cdefs.h` states the rule the
vendored copies were violating: nothing here may be a name the kernel
uses.

The other edit to those vendored files is that `__unused` is spelled
`__always_unused`. `__unused` is a *field name* in the Linux uapi headers,
and defining it as an attribute macro makes an array field so declared a
compile error and a scalar one vanish with only a warning, silently
changing the struct's layout. Both shapes are real: a sweep of
`include/uapi` for a bare `__unused` field returns exactly two headers,
one of each. `struct icmphdr` has the scalar, `__be16 __unused` inside its
`frag` member; `struct __sysctl_args` has the array, `unsigned long
__unused[4]`. The `__unused4` and `__unused5` fields in `struct stat` are not instances: a
macro named `__unused` does not collide with them, and counting them would
overstate the exposure.

## The log a full volume writes

`hprintf` is this port's own macro and carries the module name for the
reason above it in `hammer2_os.h`. It is rate limited, which the BSD
ports have no equivalent of and which the carried core cannot ask for.

The core reports per object. That reads as a handful of lines while a
volume has room in it and as one line per inode when it does not:
`hammer2_chain_create_indirect()` and `hammer2_inode_chain_ins()` each
report on every inode that cannot be inserted, and a 2 GiB volume filled
to `ENOSPC` put 120 of them inside a 220-line window of one run, bounded
by nothing but the inode count. A filesystem that floods the kernel log
when a disk fills is a defect in the eyes of anyone reading that log to
find out why the disk filled.

The limit is printk's, so its state is per call site: a flood is
suppressed, and the printk layer reports its own suppression, so a
reader is told what was dropped rather than shown a quiet log. 58 files
under `fs/` in the kernel of record limit their printks the same way.
It is not exact below the burst. On a call site's first use the state
is set up under a trylock, and a second CPU that loses it is counted
suppressed (`lib/ratelimit.c`, `___ratelimit()`): two cluster link
refusals made at once on two devices lost one that way, with nine of
the ten slots unused. So a line a privileged caller bounds to one per
call, each cluster link intake's outcome and each link's end, prints
unlimited, through `hprintf_each` or `pr_warn`, and a line a peer or
the media can repeat without bound keeps the limit. The alternative, editing the
call sites in the carried core, is the edit this tree exists to avoid,
and the shim is where a Linux answer belongs.

Two things this does not fix and does not hide. The messages go out at
`pr_info`, which is the level the carried core's own wording implies and
is below what an I/O error deserves; separating the error sites from the
informational ones means classifying every call site in the core and is
not done. And the `ENOSPC` behind these lines is dropped under upstream's
own `XXX return error somehow?`, so the log knows the volume is full and
the caller is not told.

## Crashing the kernel: KKASSERT, hpanic, and what Linux expects

The mapping is the BSD ports' and the consequence is not. All three map
DragonFly's `KKASSERT` onto their own `KASSERT`, gated on the kernel's
assertion build (`freebsd_hammer2` defines `KKASSERT(exp)` as `KASSERTMSG`,
`netbsd_hammer2` as bare `KASSERT`, both in their own
`src/sys/fs/hammer2/hammer2_compat.h`), and all three define `hpanic` as
`panic()`
verbatim. This port follows both.

| site | what it is |
|---|---|
| `hammer2_compat.h:94` | `KKASSERT`, `BUG_ON` under `HAMMER2_INVARIANTS`, nothing without |
| `hammer2_compat.h:96` | `KASSERTMSG`, `pr_emerg` and `BUG()` under the same knob |
| `hammer2_os.h:176` | `hpanic`, `pr_emerg`, the device-in-error mark and a `WARN_ONCE`, then a return; `hammer2_os.h:170` is the `HAMMER2_INVARIANTS` form, which is `BUG()` after the mark |

Measured 2026-08-26: eight `BUG_ON` and four `panic()` sites under `src/`.
On 2026-09-05 the two `panic()` macros became `BUG()` and none remain.

What differs is the host. A BSD `panic` drops to the debugger or reboots,
and the operator of a machine running an assertion kernel expects that.
Linux `panic()` halts or reboots the machine unconditionally, in every
build, and `BUG()` kills the calling task with an oops while whatever locks
it held stay held. Neither is how a Linux filesystem is expected to react
to a corrupt volume or a broken invariant: the convention is to fail the
operation and take the mount read-only, as `ext4_error()` and btrfs do,
because the volume being wrong must not take the rest of the machine with
it. `checkpatch.pl` says the same thing in one line, AVOID_BUG, and the
style gate cannot see it (`doc/README.kernel-style.md`).

The decision, split by which half the code is in:

- **The carried core keeps its `KKASSERT`s.** They are DragonFly's, they
  are compiled out in the default build, and rewriting hundreds of them
  into recovery paths is the rewrite this port exists to avoid. A wrong
  one is upstream's bug in all four trees.
- **The OS half this port writes uses `WARN_ONCE` plus recovery**, and
  fails the operation with an errno instead of asserting. The first
  instance is `hammer2_io_folio_check()` in `hammer2_io.c`, which replaced
  a `KKASSERT` on a length that a buffer overrun depends on.
- **`hpanic` marks the device in error and returns, and every site has a way out.**
  The three parts below are all in since 2026-09-07, and the reading at
  the end of this section lifted the deferral that stood here. What
  follows is the history of the decision. It was `panic()` until 2026-09-05, which took the machine down for
  one filesystem's corruption where every in-tree filesystem shuts the
  filesystem down and leaves the machine up; `BUG()` keeps the
  non-returning contract the sites below depend on, kills the task,
  and lets the message reach the disk. Measured on 2026-09-05 with the
  debug build's `debug_hpanic` parameter, which fires it at mount: the
  mount process died with `SIGSEGV`, the kernel printed the message
  and `kernel BUG at hammer2_vfsops.c:1664!` (a line of `dd0fdf2`'s
  source, quoted as printed) with the site, the guest
  answered ssh afterwards, and the module stayed pinned with one
  reference, so `rmmod` refused and the guest needed a hard stop to
  shed it. That is the trade: a wedged module and a reboot to clear it,
  against a machine that is down at once with nothing in its log.
  Since 2026-09-07 the first part of the design below is in: `hpanic`
  marks the device in error before `BUG()`, `hammer2_io_putblk()`
  drops the dirty mark of any block after that, and `sync_fs` returns
  `EIO`. Measured the same day with `debug_hpanic=2` on the debug
  build: twenty files synced before the fault were on the media after
  a hard stop, twenty written after it were not, `fsck_hammer2` was
  clean, and the control without the knob put all forty there.
  It had two call sites when this was written, both reporting a corrupt
  block reference with no mount to invalidate. The carried core brought
  its own, fifty-four across seven files on 2026-09-04, forty of them in
  `hammer2_chain.c`. It was written here that when `hpanic` becomes
  the place that marks the mount in error, every one of them becomes
  that at once. Measured on 2026-09-05, that is false: not one of the
  fifty-four is followed by a `return` or a `goto`. Twenty-seven sit in
  a `switch` default arm followed by `break`, so the code after the
  switch runs on; twenty-three run straight into code that reads the
  thing the panic said was wrong; four close a block. Every site is
  written on the assumption that `hpanic` does not return, so a
  returning `hpanic` is fifty-four core edits in all four trees, and
  the one name buys nothing until each has a return path; those edits
  are in, marked `XXX` in place. What one
  name does still buy is the choice of what a non-returning `hpanic`
  does: `panic()` takes the machine, and the Linux-shaped alternative
  that keeps the contract is to mark the superblock in error and kill
  the task with `BUG()`, which leaves the mount wedged with its locks
  held rather than the machine down. That is a policy choice about
  what an operator would rather have, `errors=panic` against
  `errors=remount-ro` in ext4's terms, and it is recorded here as open
  rather than taken.

  What one costs was measured on 2026-09-04: the first flush of a
  written file reached the `hpanic` in `hammer2_io_alloc()`, the guest
  printed the panic and sat in it with `kernel.panic` at 0, nothing
  reached its disk, and the message existed only because the serial
  console had been turned on for that run. `doc/README.testing.md`
  records the capture.

### The design behind the DEFER

Measured 2026-09-07 on the tree at 906684d: 56 `hpanic` sites, one of
them the debug hook that fires at mount. By the enclosing function's
return type:

| return type | sites | way out today |
|---|---|---|
| `int`, the core's error code | 26 | return `HAMMER2_ERROR_CHECK` or `EIO`, as a failed check already does |
| a chain, dio or blockref pointer | 15 | set `chain->error`, return NULL; every caller tests NULL |
| `void` | 13 | none; see below |
| the debug hook | 1 | not a site |

The 13 void sites: `hammer2_base_insert` (3) and `hammer2_base_delete`
(1) on the block table, `hammer2_chain_setcheck` (1),
`hammer2_chain_load_data` (1), `hammer2_chain_assert_no_data` (1),
`hammer2_compress_and_write` (3) and `hammer2_write_bp` (1) in the
strategy write path, `hammer2_io_dedup_delete` (1), and the mount
helper's debug hook. Two classes by what can reach them:

- **From disk.** The block table content (insert overlapping, delete
  not found), the check method byte, the blockref type in load_data,
  and the dedup data offset are all read from media, so a corrupt
  image reaches them. `fuzz-mount.sh` with `H2_FUZZ_WRITE=1` mounts
  each mutated image read-write and writes into it; the first fifty,
  read 2026-09-07 in `README.testing.md`, reached none of them, thirty
  of the forty that mounted refusing every write at the freemap check
  before any of these sites.
- **From memory only.** "no room" after a scan that found room, the
  insert validation, a compressed size outside the radix table, an
  inode in the data write path, an unexpected type in the strategy
  switch: each is an invariant on state the code just computed, and a
  `KKASSERT` in shape.

### What Linux expects

`ext4_forced_shutdown()` in `fs/ext4/ext4.h` at the kernel of
record and XFS's shutdown bit answer the same question: after an
unrecoverable fault, every operation returns `EIO`, nothing dirty
reaches the media again, and the machine stays up. `checkpatch.pl`
names `BUG()` in one message, AVOID_BUG, for the same reason.

### The mechanism, in three parts

1. **A device in error.** One bit on `hammer2_dev` set by `hpanic`
   after its message, read at the one place a block becomes dirty:
   `hammer2_io.c` sets `HAMMER2_DIO_DIRTY` at three places in the
   buffer path and through `hammer2_io_setflags()` for the three write
   entry points. A device in error refuses the dirty mark, so a chain
   modified after the fault is never written, whatever the site did
   with in-memory state afterwards. The superblock records the error
   in `s_wb_err` (already done for sync errors) and the mount is left
   read-only. This is Linux-half work: the bit and the read are in the
   port's own io layer, marked `/* Linux */`.
2. **`hpanic` returns.** With part 1 in place, `hpanic` becomes
   `pr_emerg`, `WARN_ONCE` for the stack, set the bit, return. The 41
   returning sites are then each a two-line core edit (set the error,
   return), staged upstream as one series by file; the ports carry
   `hpanic` as `panic()` and can take or leave each hunk.
3. **The void sites.** With the device in error, running on past a
   void site corrupts memory the flush will never write. Each of the
   13 still gets a `return` after `hpanic` where the function has
   nothing further it must do (nine of them), and the four inside
   loops get a `break` out to the function's end. The memory-only
   class keeps its `KKASSERT` shape under `HAMMER2_INVARIANTS`, where
   a developer wants the oops.

### What proves it

`debug_hpanic=1` fires at mount; `debug_hpanic=2`, on the debug
build, fires from `sync_fs` on the second call after the knob is set,
which is the first `sync(2)` after a sync that has reached the media,
and is what read part 1 above. The acceptance test for the whole
design is `debug_hpanic=3`, which fires once from
`hammer2_base_insert` on the next block-table insert, inside the
flush of the first file written after the knob is set, and
`script/hpanic-contain.sh` with `H2_KNOB=3` is the reading. Read on
2026-09-07 on the debug build at the kernel of record: the writer's
`sync` got `EIO`, the next create was refused, the mount read `ro`,
`umount` and `rmmod` returned, the log held no `BUG` and no oops, one
`WARNING` for the stack, and the device read back through `O_DIRECT`
byte-identical to what the sync before the fault left, `fsck_hammer2`
clean on the host. The control, the same sequence without the fault
(`H2_ACCEPT_CONTROL=1 H2_KNOB=0`), had the sync and the create
succeed, the mount `rw`, and five 64 KiB blocks changed on the
device, so the identical reading is not one the instrument gives for
free.

The instrument found two things the first two parts had not. A folio
dirtied before the fault belongs to the block device's page cache, and
the kernel writes it back at the next periodic writeback or when the
device closes at unmount, so refusing the io layer's own dirty mark
kept nothing off the media that was already dirty: `hammer2_io_discard()`
empties the device mapping without writing it, from `sync_fs` and
before the device closes, and the last drop cancels a folio's dirty
bit. And the volume header write in `hammer2_flush.c` was gated on
the flush's error, which a fault in a void site cannot set, so the
unmount's own syncs wrote a header pointing at a freemap leaf whose
content had been refused, and `fsck_hammer2` reported the check; the
header write now reads the device bit too. Both are read in the
runs recorded in `README.testing.md`.

The deferral this section carried, `DEFER(every hpanic site has an
error its caller propagates)`, was lifted by that reading on
2026-09-07. The write-side fuzz, the instrument for the from-disk class of void
sites, is the harness's `H2_FUZZ_WRITE=1` mode since the same day.

A reviewer who has not read this file will raise this, and should: the source
shows `BUG_ON` and `panic` with nothing beside them saying the objection was
considered.

## The module license, and why it is Dual BSD/GPL

`MODULE_LICENSE("Dual BSD/GPL")`, `MODULE_AUTHOR` and
`MODULE_DESCRIPTION` are in `hammer2_vfsops.c`, added with the module
entry on 2026-08-26. They were recorded here and left out of the tree
until then, because a license tag on a module that cannot be built is a
claim nothing exercises.

What decides the value is not sentiment about the code's origin. The file
data path this port was heading for was iomap, reversed in
`README.roadmap.md` on 2026-09-05 for classic address-space operations;
the license reasoning stands either way. `iomap_read_folio`,
`iomap_file_buffered_write` and `iomap_writepages` are all
`EXPORT_SYMBOL_GPL`: a module that does not declare a GPL-compatible
license cannot link them, and the failure is at load time rather than at
compile time. The carried code is DragonFly's under a BSD license, so the
declaration that keeps both true is `MODULE_LICENSE("Dual BSD/GPL")` - the
kernel treats it as GPL-compatible for symbol purposes and it does not
relicense anything. Settled by reading xfs at v6.15, the one mainline
filesystem above page size, which runs its data path on iomap; the tag
outlives the iomap ruling because a later need for any other GPL-only
symbol would put the port back in the same position.

## The module entry, and the four things FreeBSD's vfs_init does that Linux does not

`hammer2_vfsops.c` gained `module_init`, `module_exit` and
`register_filesystem` on 2026-08-26. That is the point at which the tree
has an entry point at all: until then every tunable and counter the
carried core reads was declared `extern` in `hammer2.h` and defined
nowhere, so nothing could have linked. Four decisions came with it, and
none of them is a translation.

**The read-write half of the sysctl block becomes module parameters, and
the read-only half cannot.** FreeBSD exports fifteen values under
`vfs.hammer2`, read-write for the tunables and read-only for the four
allocation counters and `supported_version`. Linux's nearest mechanism
that costs nothing to build is `module_param_named()`, which puts
eleven settable parameters under `/sys/module/hammer2/parameters/` at
0644 and drops the `hammer2_` prefix exactly as `sysctl` does, beside
six at 0444 that are not tunables. One of the eleven, `cluster_write`,
is read nowhere and is a defect of the class this tree names rather than
a tunable; `README.roadmap.md` carries its disposition.

The counters are not there, and the reason is that `perm` is visibility
in sysfs and nothing else. `include/linux/moduleparam.h` says it in as
many words at the kernel of record: `@perm` is 0 if the variable is not
to appear in sysfs, and the name "becomes the module parameter, or
(prefixed by `KBUILD_MODNAME` and a `.`) the kernel commandline
parameter." So a 0444 parameter is still settable at `insmod`. A counter
that can be handed a value at load is a counter `hammer2_assert_clean()`
cannot trust in either direction: a positive one at load reports a leak
that never happened, and a negative one hides a real leak under a sum
that reaches zero. That is precisely the check this file moved to the
unload path to make it work, so exposing the counters this way
would have taken it straight back. `supported_version` goes with them
rather than being settable to a version the code does not support, and
there is no variable for it at all until there is somewhere read-only to
put it.

The upgrade for all of it is `/sys/fs/hammer2/`, where ext4 and btrfs put
theirs. It is the only place the counters can go and the only place a
*per-mount* value can live, and it carries a `DEFER` naming the second
trigger. A module parameter is one value for every mount on the machine,
which is what `sysctl` gave upstream too, so nothing is lost on the
tunables until a knob wants to differ between two mounts.

**`hammer2_assert_clean()` moves from load to unload.** Upstream calls it
from `vfs_init`. On Linux the module loader has just zeroed every global
at that point, so the check can only ever read zero and can only ever
pass: it would be a leak check that cannot report a leak. At unload the
counters can be anything, which is the only place the check discriminates.
Zero is the healthy signature in one place and the inert one in the other,
and the two are indistinguishable from the check's own output. It runs
before the two `uma_zdestroy()` calls, not after: a nonzero counter means
live objects in a cache about to be destroyed, `kmem_cache_destroy()`
complains about that itself, and the message naming which counter is more
use ahead of the one saying the cache was not empty.

**A count left is a kernel warning.** Upstream asserts each of the four
counts, and this port compiles the assertions out, which left a leak as
one printed line. Only inodes come from a cache, so only an inode left
at unload drew a warning, the slab's own; a chain or a DIO left drew
nothing, and no harness reads the printed lines: a `cluster-dmsg.sh` run
of 2026-10-25 passed every check, kmemleak's among them, with
`29 chain left` printed at its last unmount and again at unload.
`hammer2_assert_clean()` now ends in one `WARN_ONCE()` when any count is
nonzero, at the last unmount and at unload, so a run that counts
kernel warnings through its last unmount and its unload fails on a leak
without a check of its own. Not every harness counted that far:
`hpanic-contain.sh` judged nothing on its count and `sync-io-fault.sh`
took its last count ahead of its unmount. Both are corrected, and the
verification record names the harnesses read from a tree that warns
always and the fleet scripts not yet read that way. It is the
Linux form of the assertion: once per load, and the module goes on.
A warning has to be right when it fires, and the read at the last
unmount was not placed to be: it came after the mount lock was let go,
where a mount could add to a count, and it did not wait for the
module's work queue, where a connection device releases its DIOs, so a
free queued by that same unmount could be read as so many DIOs left.
The unmount now flushes the queue and reads the counts before it lets
the lock go; nothing on the queue takes that lock.
`cluster-wire.sh` under `H2_WIRE_FREEHOLD=1` holds the free 15 s with a
debug wait and reads the unmount waiting for it.
A host booted with `panic_on_warn` stops at this warning, where
DragonFly's assertion stops any host, so what can reach it matters. A
refused mount and a pass resumed after a power cut do not: `fuzz-mount.sh`
and `cluster-sync.sh` under `H2_CRASH=1` ran without it. Three shapes on
record have left a count, and two are not closed. The unmount's scrap of
unflushed chains, intermittent in one shape of a stopped pass, left 29
chains in each of 18 `cluster-dmsg.sh` logs of 2026-10-20 to 2026-10-25,
and three logs of 2026-11-03 show one inode left with no scrap before
it, cause unread. No kept log since then holds either, outside the
controls built to leave a count, and `cluster-dmsg.sh` fails on one
now. The third was the count's own: one modified chain counted at an
unmount with no chain left, in `storm.sh` runs of more than one cycle.
The volume chain's `MODIFIED` flag has two setters under two locks, a
flush's `hammer2_chain_modify()` under the chain's and the allocator's
`hammer2_voldata_modify()` under the volume data's, and each tested the
flag, counted, then set it, as upstream's do, so two that read it clear
together counted the one chain twice. `hammer2_chain_setmodified()` now
counts, sets the flag by compare-and-set, and gives the count back
where another setter's set came first, and both setters call it. A run
of one cycle, which is all any batch had run since the warning was
added, had not shown it.

**`uma_zcreate(9)` cannot fail and `kmem_cache_create()` can.** Upstream
asserts the zone pointer is non-NULL. `kmem_cache_create()` returns NULL
on failure, so the assertion becomes an error path with an unwind, and
`hammer2_module_init()` is the one place in the shim's `uma_` mapping
where the Linux primitive is weaker than the BSD one rather than equal to
it. Everywhere else the mapping is exact; see the `M_WAITOK` note above.

**`desiredvnodes` has no Linux equivalent, so the derivation moves to
physical memory.** Upstream sets its dirty-chain limit to
`desiredvnodes / 10`, clamped to `[1000, HAMMER2_LIMIT_DIRTY_CHAINS]`, and
multiplies by five for `hammer2_limit_saved_chains`, which is what
`hammer2_bulkfree.c` actually reads. `desiredvnodes` is FreeBSD's target
size for the vnode cache and is itself derived from physical memory, so
this port derives from `totalram_pages()` directly and keeps upstream's
clamp and factor for the saved chains, whose high end is reached at 40 GiB
of RAM. The two limits a writer stops at are twice and two and a half times
upstream's share, `pages / 5` chains and `pages / 10` inodes, the counts at
which new files take a tenth of memory, and the inodes' ceiling is 262144
for upstream's 65536. At upstream's, eight tasks changing files stopped 0.2
to 0.4 s together whenever one of them had made 40,000. The syncer commits
2,048 inodes at a time, and at 8,192 queued files while programs call `fsync`,
so such a call does not wait for the larger set.

`hammer2_mntlist`, the global list of `hammer2_dev`, was deliberately
left undefined here, because a static definition with no user is what the
syntax gate flags and silencing that warning would have hidden that the
file was part written. It got its user on 2026-08-26 with the teardown
path and is defined now; the paragraph is kept because the reasoning is
the reusable part, and the same trick is what will keep the next
half-written global honest. `hammer2_mntlk` was defined from the start,
since the module entry initializes and destroys it.

## The mount options: a numeric hflags becomes one named flag

FreeBSD's `mount_hammer2` hands the kernel an `int` of `HMNT2_*` bits
under the name `hflags`, because that is what `nmount(2)` gives it. Two
bits are defined and `hammer2_mount()` rejects one of them outright:
`HMNT2_LOCAL` is broken in DragonFly, so the whole of `hflags` a mount
can actually set is `HMNT2_EMERG`. A single named flag is how Linux
spells that, so `hammer2_fs_parameters[]` has exactly one entry,
`fsparam_flag("emerg", ...)`, and there is no numeric option to get
wrong. `hammer2_mount.h` keeps the bit definitions, because the carried
core tests `pmp->hflags` against them.

`source` is not in the table. Returning `-ENOPARAM` for a key the table
does not know sends the parameter to `vfs_parse_fs_param_source()`,
which is the generic handling and sets `fc->source`; read at v7.2 in
`fs/fs_context.c`, `vfs_parse_fs_param()`. The device-and-label split
FreeBSD does on its `from` option belongs where `fc->source` is final,
which is `->get_tree`.

The `fs_context` needs private state at all for a reason that is
structural rather than incidental: FreeBSD reads its options out of the
mount structure inside `hammer2_mount()`, with the whole set in hand at
once. Linux delivers them one at a time, before there is a
`super_block`, so anything parsed has to be kept somewhere until
`->get_tree` runs. That is `struct hammer2_fs_context`, freed by
`->free`.

`->reconfigure` is where the `MNT_UPDATE` branch of `hammer2_mount()`
goes, and upstream's `hammer2_remount_impl()` is what landed there at
0.7.1. It was written as a refusal first, and being written rather than
absent is what made that possible: `reconfigure_super()` applies
`SB_RDONLY` whether or not the operation exists, so a filesystem with no
`->reconfigure` reaches the read-write state sideways and without a
diagnostic.

The carry drops upstream's two loops over the device vnodes, which take
and drop a write reference. There is none to take here. The block device
file is opened once at mount and never reopened, which is what the four
filesystems calling `sb_open_mode()` all do, and reopening is not
available either: that macro always sets `BLK_OPEN_RESTRICT_WRITES`,
which leaves `bd_writers` negative and makes `bdev_may_open()` refuse a
second open asking for `BLK_OPEN_WRITE`. The module's writes leave as its
own bios and never consult the file's `f_mode`, so what stops a write is
the device being write-protected, and that is what `hammer2_access_devvp()`
asks through `bdev_read_only()`. It is the same question ext4 asks in the
same place, and the remount is that function's first caller: it had been
carried with no caller since the import, and its `f_mode` test would have
refused every transition.

## The teardown path, and the two things kill_anon_super() already did

`hammer2_kill_sb()` calls `kill_anon_super()` and then
`hammer2_unmount()`, which is the order `btrfs_kill_super()` uses at the
kernel of record: the generic call drops every inode and the root
dentry, and those hold the references the private teardown is about to
free.

That order deletes two things from upstream's `hammer2_unmount()`.
`vflush()`, which flushes a mount's vnodes and is what upstream fails
the unmount on, has nothing left to do; and with it goes the return
value, because Linux's `->kill_sb` returns `void` and is called after
the unmount has already been decided. `MNT_FORCE`, whose only use
upstream is to add `FORCECLOSE` to that `vflush()` call, goes with it.

The three `hammer2_vfs_sync_pmp()` calls stay. Until 0.4.7 that symbol
was declared in `hammer2.h` and defined nowhere, deliberately, and then
a floor; it is upstream's sync now. The choice it recorded was the same
choice `hammer2_pfsfree_scan()` made while the tree did not yet link: a
missing symbol is visible at link time where a stub returning success
would be silent on the one path that decides whether an unmount lost
data. Three is upstream's number, and its comment says
why: freemap updates lag a flush by one, plus one for safety.

`mp->mnt_data` becomes `sb->s_fs_info`, which is the slot the VFS hands
a filesystem for exactly this. `MNT_LOCAL`, which upstream sets and
clears on the mount, has no carried equivalent: Linux has no per-mount
flag a filesystem sets for that and works it out from the absence of a
network superblock.

`hammer2_mount_helper()` is the other half of `hammer2_unmount_helper()`,
and connects a PFS to a superblock: it sets `sb->s_fs_info = pmp` and
`pmp->mp = sb`, and bumps the `mount_count` on all underlying device
chains. It landed with the PFS half of `->get_tree` and `hammer2_sops`
(`->evict_inode`). Nothing mechanical enforces that a helper lands only
with its caller: `script/test-syntax.sh` passes `-Wno-unused-function`,
because the carried files arrive with statics whose unported callers would
have used them, so an unused static *variable* fails the gate and an unused
static *function* does not. The rule that no unreachable helper lands ahead
of its caller is a discipline here rather than a check, and that is written
into the file's opening comment so the next reader is not misled by the
one it can see enforced.

The converse is a check, and it is worth knowing which half is which,
because reaching the conclusion from one direction gets the other
backwards. A static *declared and never defined* is
`-Wundefined-internal` under clang and "used but never defined" under
gcc, neither suppressed here, and the gate caught a missing carry that
way the first time this file used a forward declaration. So the gate is
silent about a helper that arrives too early and loud about one that
never arrives at all.

## The gate needed a Kbuild define before a file could include <linux/module.h>

`arch/x86/include/asm/ftrace.h` refuses to compile under
`CONFIG_FUNCTION_TRACER` unless `CC_USING_FENTRY` is defined, and that
header is reached the moment a file includes `<linux/module.h>`. Kbuild
defines it beside `-mfentry` (the kernel `Makefile`, `CC_FLAGS_USING`,
read at the kernel of record). `script/test-syntax.sh` now passes the
define and not the flag: `-mfentry` is codegen and the gate is
`-fsyntax-only`, and gcc rejects `-mfentry` outright without `-pg`, which
would have taken the second compiler out of the gate to buy nothing.

## Why the device is resolved twice, and why the open cannot come first

FreeBSD's `hammer2_init_devvp()` calls `namei()` on each device path and
holds the vnode it gets back. Two things in the mount path need that
vnode before anything is opened. A bad path is diagnosed there, before
the mount lock is taken. And the second-or-later mount of the same
device is recognized by matching `devvp->v_rdev` against the devices
already on `hammer2_mntlist`, which is what tells the mount path to reuse
an existing `hmp` instead of building one.

The obvious Linux reading is that `bdev_file_open_by_path()` does all of
`namei()` plus `vn_isdisk_error()` plus `VOP_ACCESS()` in one call, so
`hammer2_init_devvp()` has nothing left to do but record the path. That
was this port's first reading and it is wrong on both counts, because it
makes the resolution and the open one event when the mount path needs
them to be two.

The reason they cannot be one event is the holder. Opening a block
device claims it for a holder, and the holder ops every filesystem passes
are `fs_holder_ops`, whose four callbacks all begin at `bdev_super_lock()`
in `fs/super.c`, which does `sb = bdev->bd_holder` and then requires
`sb->s_root` and `SB_ACTIVE`. The holder is dereferenced as a
`struct super_block *`, so it has to be one, and there is no superblock
until `sget_fc()` has run. btrfs does exactly this ordering:
`sget_fc()` first, then `btrfs_open_devices(fs_devices, mode, sb)` with
the superblock as the holder. Both read at the kernel of record.

So the open stays in `hammer2_open_devvp()`, after the superblock exists,
and `hammer2_init_devvp()` recovers what `namei()` was doing with
`lookup_bdev()`, which resolves a path in the caller's namespace and
yields the `dev_t` without opening anything and without a reference to
release. `struct hammer2_devvp` gains a `devno` field, which is
`v_rdev` under the name Linux uses, and the mount path's device match is
the same comparison FreeBSD makes on the same quantity. `lookup_bdev()`
fails with `ENOTBLK` for a path that is not a block device and `EACCES`
under a `nodev` mount, which is the diagnosis FreeBSD gets from
`vn_isdisk_error()` and `VOP_ACCESS()` and gets in the same place.

There is a cost and it is worth naming: the path is resolved twice, once
here and once inside `bdev_file_open_by_path()`, and a device that is
renamed between the two calls is resolved to two different devices. The
window is the same one FreeBSD has between `namei()` and `g_vfs_open()`,
and it closes at the open, which is the call that decides what the
filesystem actually reads.

## An upstream defect was carried rather than fixed

`hammer2_fixup_pfses()` walks the super-root with `hammer2_chain_lookup()`
and `hammer2_chain_next()`, and its first statement inside the loop is

    while (chain) {
            if (chain->bref.type != HAMMER2_BREF_TYPE_INODE)
                    continue;

`continue` in a `while` returns to the condition with `chain` unchanged and
still non-NULL, so reaching that branch hangs the mounting thread with
`spmp->iroot` locked. DragonFly, and Kusumi's FreeBSD, NetBSD and OpenBSD
ports all carry it identically.

It is reachable, but only on a damaged image. `hammer2_chain_lookup()`
without `HAMMER2_LOOKUP_MATCHIND`, which is what this call passes, makes an
indirect block the new parent and loops on it rather than returning it, so
the walk yields leaves only, and every leaf directly under the super-root
of a well-formed filesystem is a PFS inode. A `DIRENT` or `DATA` bref there
is corruption, which is the case mount-time recovery exists to meet.

The code is carried unchanged anyway, because the rule that keeps the four
trees readable side by side does not have an exception for defects, and
because the refusals in `hammer2_get_tree()` and `hammer2_reconfigure()`
mean nothing calls it. The fix is staged in `doc/upstream/` as two patches,
one against DragonFly and one against the three ports, which is where
work waiting to be filed upstream goes. They are not applied here.

## A recovery that fails refuses the mount

After a crash the freemap can be behind the tree, and `hammer2_recovery()`
marks every block written since the freemap's last flush as allocated. The
original and the three ports mount the volume read-write whatever that
returned ("XXX do something with error"), and `hammer2_freemap_adjust()`
returns nothing at all, so a block it could not mark is a line in the log. The
next sync then commits a header that calls the freemap current. No later mount
runs the recovery again, and the allocator can hand out blocks of live files.

Here `hammer2_freemap_adjust()` returns its error, the scan keeps it and the
status of the flush it makes at each PFS root, and a recovery that ends in error
puts the device in error before the mount is refused. The device in error is
the part that matters: the teardown after the refusal flushes what is dirty, and
without it that flush would commit the half-made freemap. A read-only mount is
offered in the message, reaches the files, and refuses a remount to read-write
for as long as the device is open. A failure of `hammer2_fixup_pfses()` alone
does not refuse: it leaves a snapshot's label unread and costs no block.

The marks themselves were wrong in the original and are wrong in the three
ports. `hammer2_freemap_adjust()` finds a block's two bits with a mask of 15
where an element holds 32 blocks, so half of what a recovery was to mark
stayed free and a block 256 KiB below was marked for it. It also leaves
`bmap->linear`, the offset at which the next block under 16 KiB is placed,
where the older freemap had it when the chunk's bits are already set, though
small blocks written since lie past it. Both hand blocks of live files to the
next writer, whose data then stands under the old file's check code. The state
is rare: a sync flushes the freemap ahead of the volume chain and one header
names both, so a cut leaves the two at one transaction. Where the freemap was
found behind without a crash, the volume chain alone had changed and no block
was missing from the map. DragonFly 6.4's recovery does not get far enough to
show the wrong marks on most volumes, since its assertion on a zero radix
stops the machine at the first directory entry that has no block. Here the
mask follows the element's size, and the offset is reset where a marked block
lies at or past it.

`hammer2_freemap_adjust()` has one more caller, a write that shares a block an
earlier write stored. The mark is made before the chain takes the shared
block's address, so a mark that fails fails the write and the chain keeps the
block it had.

Every mount that makes a device writable owes it that recovery, and not the
first alone. `hammer2_remount_pfs()` runs it, over each local device of the
PFS, ahead of a read-write mount of a second PFS on a volume first mounted
read-only and ahead of a remount. The FreeBSD port has the step in its mount
(lines 1030 to 1037 of its `hammer2_vfsops.c`); it had been left out here, and such a mount wrote
to a volume whose freemap was still behind. A device opened read-only does not
join a PFS that is being written, for the same reason.

`script/recovery-refuse.sh` reads it, with a damaged tree block, a damaged
freemap leaf and a second PFS on the volume, and the module from before the
change as its control.

## A refused change is told, undone or tried again

A chain that needs a new block can be refused one, and the core drops that
answer in several places. The table of them is in
`doc/upstream/dragonfly-hammer2_xops-dropped-statuses.md`. What the port does
instead has three parts.

- **Told.** A truncation, the removal of an unlinked inode, a block overwritten
  with zeros, an inode's own flush and the insertion of a new inode each hand
  their error to the call or to the sync that asked.
- **Tried again.** An inode refused for want of room goes back on the sync's
  queue, once its `SYNCQ_PASS2` mark is off, since one queued with the mark on
  restarts the same sync for ever. The flush marks the path above a child it
  could not record, or no later flush would come down to it. Other errors are
  told once and not tried again until the inode changes, so one unreadable
  inode does not fail every later `fsync`.
- **Undone.** `hammer2_chain_create()` takes a chain whose block was refused
  out of its parent again, where it had stayed in memory without one.
  `hammer2_xop_nrename()` inserts the new name before it removes anything, and
  puts the old one back when a later step is refused. Upstream removes the old
  name first, so a refusal after that left the file with none. A link count is
  changed only by a link or a rename that was made.

What a refusal still costs is the contents of a page: a folio whose writeback
fails is clean afterwards and its bytes are gone, with the error told to the
next `fsync`, as on any Linux filesystem.

`script/refused-writes.sh` drives them with an allocator that refuses on
command (`fail_alloc_after`, debug builds only).

## A small file leaves its inode by taking its bytes into a block

A file of up to 512 bytes lies in its inode, and so does a symbolic link's
target. Upstream's chain sync clears the inode's copy when either grows past
that and leaves the bytes to the logical buffer. On Linux that buffer is a
folio, and a folio whose writeback fails is clean afterwards: a block refused
at writeback lost the file's first bytes with no error to the writer, and
before 1.0.182 a writer running beside `truncate(2)` or `fallocate(2)` could
lose them with nothing refused at all.

The chain-sync backend now moves the bytes itself, on each cluster element,
into a first block of 1 KiB (`hammer2_strategy_leave_inode()`), and puts them
back in the inode, with the element's flag, when that block is refused. Each
element decides by its own flag and not the caller's, so an element an earlier
refusal left behind is converted by the next write
(`hammer2_write_file_core()`). Only the bytes below the new size are carried,
and an element refused the block keeps that size with them: after a shrink it
is the file the truncation left, not the old length over a cut tail.

With two masters on one host one element can be given the block and the other
refused. Each keeps its bytes and the write fails, but the two then hold the
first block at different transaction ids, which the quorum check reads as no
agreement until the file is written again whole. No operation of the carried
core is all or nothing across elements.

A symbolic link longer than its inode holds is written and waited for before
`symlink(2)` returns, and its name is removed in the same transaction when
that write fails. DragonFly writes the target with `hammer2_write_file()` and
drops the error (`XXX handle error`); what its buffer cache does with a buffer
whose write is refused was not read here. `page_symlink()` leaves the target
in a folio that nobody syncs, so a refused block left a link with no target.

## A PFS the media would not unlink is counted by its device

`hammer2_pfs_delete_byname()` forgets a PFS in memory and then unlinks it
under the super-root, in upstream's order. An unlink refused room left a PFS
in no list: a second delete by name answered `ENOENT`, the PFS held its blocks
until the device was opened again, and a synchronization pass whose snapshot's
delete met that took a second snapshot of the same name beside it. The device
counts such a PFS (`pfsdel_owed`), and while the count stands a delete by a
name no list has unlinks that name on the media, under `hammer2_mntlk`, which
a create of the name holds from its lookup to its registration. A name the
media does not hold either answers `ENOENT` from the unlink's own lookup and
leaves the count. The pass's delete of a stale
snapshot, which runs before it takes a new one, is such a delete, and it puts
the pass off while the media refuses again.

## A block is shared only with a write that took it

The live dedup offers a block with the same bytes, and
`hammer2_chain_modify()` may not take it: it writes in place where the chain
has no check code, and everywhere in emergency mode. `hammer2_assign_physical()`
therefore compares the chain's address with the one it offered and writes the
data when they differ. A file whose check setting is `none` neither takes nor
offers a block, since it is rewritten in place and the other holder's check code
would no longer fit. A block's write reads the setting once
(`hammer2_write_file_core()`) and both the lookup and the block's name use that
reading: `hammer2_ioctl_inode_set()` changes the field under the inode's lock,
which a block's write does not hold, and a block looked up under one value and
named under another was shared and named as having no check code. The
compression setting is read once beside it, where a change between two readings
cost a line in the log and a block stored uncompressed.

Emergency mode modified in place any chain no snapshot held, and the mark of a
shared block, `HAMMER2_CHAIN_DEDUPABLE`, does not outlast the mount: a file
rewritten in that mode after a remount went over the block it shared, and the
other file failed its check code. A data block named with a check code is
given a new block in emergency mode as outside it (`hammer2_chain_twin()`), and
the write is refused for room when no block can be had. Metadata is not shared
and a block named without a check code was neither taken nor offered, so both
are still written where they lie, and a removal writes no data block.
`doc/upstream/dragonfly-hammer2_strategy-dedup-in-place.md` has the three ways
this went wrong.

## The cluster transport is a descriptor, and on Linux it must be a socket

DragonFly's kernel never opens a cluster connection. The userland daemon,
`hammer2 service`, creates a `pipe()`, passes one end to the kernel through the
`HAMMER2IOC_RECLUSTER` ioctl, or the mount program passes it as `cluster_fd`,
and runs `dmsg_master_service` on the other end
(`sbin/hammer2/cmd_service.c:803-840` in the DragonFly tree). The kernel side,
`sys/kern/kern_dmsg.c`, reads and writes frames on that descriptor from two
kernel threads, `hammer2-msgrd` and `hammer2-msgwr`.

The complete set of calls `kern_dmsg.c` makes into its transport is
`fp_read()` with the read-all flag three times per frame: the 64-byte header,
the extended header, and the aligned auxiliary data. It calls `fp_write()`
twice, for the header and then the auxiliary data. At teardown it calls
`fp_shutdown(fp, SHUT_RDWR)` three times, two of them to unstick a reader
blocked in a read and one from the reader's own exit to end the far side, and
calls `fdrop()` twice. Nothing else is called. The shim
carries `fp_read()` over `kernel_read()` and `fp_write()` over `vfs_iter_write()`,
`fp_shutdown()` over `kernel_sock_shutdown()`, `fdrop()` over `fput()`, and
`holdfp()` over `fget()`, which is where the intake below is enforced. On a
link that runs over kTLS, `fp_read()` also reads a record that is not data
through `sock_recvmsg()` with a control buffer, since `kernel_read()` gets
`EIO` for one (`CLUSTER_PROTOCOL_DESIGN.md`, the reader on a TLS link).
`fp_write()` passes `RWF_NOSIGNAL`. A kernel thread takes no signal, but kTLS
keeps the flags of a record it could not send and tries it again when the
socket is closed, in the task that drops the last reference. Without the flag
that task was an `umount` whose work was done, and it exited on `SIGPIPE`.

The Linux descriptor must therefore be a `SOCK_STREAM` socket, with an
`AF_UNIX` socketpair for the loopback. `holdfp()` refuses anything else at
intake, and the carried callers, `hammer2_ioctl_recluster()` and the mount's
`cluster_fd=` option, turn that into `EINVAL`: a descriptor that is not a
socket, a socket that is not a stream, and a stream socket with no peer,
each named in the log. The peer test asks the socket, through
`kernel_getpeername()`, because `struct socket`'s own `state` field is not
the reading: `AF_UNIX` leaves it `SS_UNCONNECTED` for a stream socket paired
or not, and the first fleet run with a test on that field refused every
socketpair handed in. A Linux pipe is one-directional, and `kern_dmsg.c` reads and writes one
descriptor, where DragonFly's pipe carries both directions. A Linux pipe
also has no shutdown: a kernel thread blocked in `pipe_read()` leaves when
data arrives, when the last writer closes, or when a signal is pending
(`fs/pipe.c:420` in the kernel of record, waiting on `pipe_readable()` at
`:262-268`), and the daemon holds the write end while `kthread_stop()`
sends no signal. A stream socket's reader leaves when
`RCV_SHUTDOWN` is set (`net/unix/af_unix.c:2747`, the exit test in
`unix_stream_data_wait()`), which `unix_shutdown()` sets and then wakes through
`sk_state_change()` (`net/unix/af_unix.c:3234-3240`), reached from the kernel by
`kernel_sock_shutdown()`.

The alternative, `allow_signal()` plus `send_sig()` on the reader thread, as
`fs/lockd/clntlock.c:240` and `fs/jffs2/background.c` do, was rejected. It puts
signal state on a thread the carried code does not expect to carry one and
races the stop. This diverges from upstream, whose daemon hands in a pipe, and
costs nothing today because no Linux `hammer2 service` exists yet.

The kernel does not verify a frame's `hdr_crc` or `aux_crc`. `kern_dmsg.c`'s
reader checks the magic (`0x4832`), the header size field, and the 1 MiB aux
bound. The CRCs are verified only by userland `libdmsg`
(`lib/libdmsg/msg.c`). The port keeps that for every connection the
transport makes today. Verifying them in the kernel is a protocol change,
not a transport change, and the cluster protocol note weighs it: a
connection whose peer announced `DMSG_SPAN_PROTO_2` carries frames the
kernel acts on, so the kernel verifies both CRCs on every frame of one
and a mismatch ends the connection as a bad magic does, while a `PROTO_1`
connection keeps this behavior and `cluster-dmsg.sh`'s readings with it
(`doc/CLUSTER_PROTOCOL_DESIGN.md`, the wire format). Built as stage 1 of
that note: the peer's `LNK_CONN` carrying `DMSG_SPAN_PROTO_2` sets a flag
on the connection, held for the connection's life and cleared at the next
reconnect, under which the reader verifies both CRCs before the state
machine sees the frame and ends the connection on a mismatch with a `bad
crc` line; a frame in the HM2 space on a connection without the flag ends
it the same way, that space being `PROTO_2`'s vocabulary, and only such a
connection's `PROTO_2` spans enter the span table. The announcement was
the peer's alone in stage 1; since stage 2a gave the kernel the HM2
vocabulary its own `LNK_CONN` and spans announce `DMSG_SPAN_PROTO_2` too,
and nothing in `lib/libdmsg` reads either `proto_version`
field, so a DragonFly peer is unaffected either way. `cluster-dmsg.sh`
reads the header and the aux refusal each by the `DBG_SHELL` sent after
the bad frame going unanswered, the `PROTO_1` connection consuming the
same frame and answering that `DBG_SHELL`, and the control built with
`HAMMER2_NOCRC` consuming both bad frames and answering it too.

Stage 2a of the same note is the server side of the HM2 XOP API, and it
is the port's own file, `hammer2_remote.c`, since no BSD tree has a
remote element. The carried `hammer2_rcvdmsg()` hands it every frame in
the HM2 space and nothing else. The reader thread never runs chain code:
a request is copied, its name detached from the frame, and queued to a
per-device ordered workqueue, Linux's own form of the one service thread
the note describes, and the work item runs the descriptor's own storage
function, the one the local frontend runs, on a handle whose single
element is this device's chain in this device's slot, so the carried
`hammer2_xops.c` and `hammer2_strategy.c` are not edited and the
`clindex` they index by is the server's own. The inode is found by
number through `hammer2_chain_inode_find()`, the nresolve hardlink arm's
path, so no frontend inode is locked and no inode's order is taken;
the request's PFS is found on `hammer2_pfslist` under `hammer2_mntlk`,
taken by try-lock within `remote_timeout_ms` because the unmount holds
that lock while it drains the server's queue, and held for the request,
since the PFS structure carries no reference count and that lock is what
every mount, unmount and pfs-delete takes. Each fed chain is one reply frame,
its blockref and bytes with the data as aux, copied under a shared lock
so a local writer cannot change the block under the copy; the reply
direction stops at sixteen frames until the peer's continuation, and
closes with a feed frame carrying the element's final error, where a
request the server will not serve (a modifying command, a one-shot
request, a cluster this device has no mounted PFS of, a request
arriving while the connection closes) is closed by the
message core's own `DMSG_ERR_NOSUPP` reply. The transaction's state is
held by that open reply direction alone, since the core does not export
its state references, and the request record is unhooked from the state
before the closing frame is queued. The queue closes under its own lock
at a reconnect and at the teardown, reopens when the new connection's
peer announces `PROTO_2`, on the reader that admits, and is freed only
after the message threads are gone; a request holds `hammer2_mntlk` for
its run, so a peer that stops continuing holds it for the bound, which
is the cost of a PFS structure with no reference count. `cluster-dmsg.sh` reads each of the
eight read commands beside the guest's own reading of the same volume,
and the control built with `HAMMER2_NOWINDOW` must deliver a forty-entry
directory with no continuation sent.

The deterministic loopback required by the roadmap for cluster testing is
therefore a userland program sitting where the daemon sits, `test/h2loop.c`,
holding the peer ends of the socketpairs. It decides each frame's fate from a
seed and writes a trace that replays, and `script/test-transport.sh` reads it.
No kernel code is needed for it. A run that fails replays from its recorded
seed. With the kernel in the loop the daemon's end is `test/h2attach.c`,
driven by `script/cluster-dmsg.sh` on the guest, which hands a pair's end to
a mount through `HAMMER2IOC_RECLUSTER` and answers the kernel's `LNK_CONN`
and `LNK_SPAN`s as `libdmsg` does, with `REVTRANS` set on a reply to a
transaction the kernel initiated, since `kdmsg_state_msgrx()` looks such a
frame up among the transactions it opened.

## The message core's threads end themselves, and the shim lets them

`kern_dmsg.c` is carried from DragonFly's `sys/kern`, not from the
filesystem, and it names its primitives as the kernel does: `lockmgr(9)` on
a `struct lock`, `lksleep()` to sleep with that lock dropped, `lwkt_create()`
and `lwkt_exit()`. The shim supplies each under its own name rather than
rewriting the file to `hammer2_lk`, which would be a divergence upstream
would not recognize: `struct lock` wraps the port's rwsem, `lockmgr()` takes
`LK_EXCLUSIVE` and `LK_RELEASE`, and `lksleep()` enqueues on the kernel's
var-waitqueue pool, drops the lock, schedules and relocks, the order the
port's `hammer2_lkc_sleep()` keeps so that a `wakeup()` between the test and
the sleep is not lost. The kernel defines no `struct lock`, checked against
the kernel of record's `include/` before the carry.

The thread protocol is upstream's and is carried whole. `kdmsg_iocom_reconnect()`
and `kdmsg_iocom_uninit()` set `KILLRX`, queue a `PING`, and poll
`while (msgrd_td || msgwr_td)` under the iocom lock, sleeping a tick at a
time; each thread ends by storing NULL over its own identity under that
lock, waking the poller and calling `lwkt_exit()`. Nothing reads the task
after the store, so the poll is not the use-after-free an earlier comment in
`hammer2_os.h` took it for. What Linux needs is the reference: the port's
`lwkt_create()` takes one with `get_task_struct()` so that a thread joined by
`kthread_stop_put()` is safe to join after it has returned, and a kdmsg
thread is never joined that way, so `lwkt_exit()` is where that reference is
dropped, by the thread itself. The sync thread keeps the other arrangement.

One line of the carried protocol is changed, marked `XXX` in place:
`kdmsg_iocom_reconnect()` shuts the descriptor it is replacing down before
it waits for the two threads. Upstream does not, and does not need to: its
daemon closes the pipe before asking for a new connection, so the read
thread has already seen EOF. The first fleet run here asked for a second
connection while the daemon still held the old one, and the ioctl sat in
that wait, an uninterruptible sleep taken under the iocom lock, with the
read thread in `unix_stream_read_generic()` waiting for a frame that would
never come; the guest's process table is in the record. The shutdown is the
one `kdmsg_iocom_uninit()` already issues after its retries, taken at once
because the connection is being replaced either way.

Every shutdown of a link's socket is made with no lock of the link held, which
upstream's are not. A socket's own lock is held while `tcp_sendmsg()` copies
from the sender's memory, and a fault there may read a mapped file of a
clustered PFS, which sends a request and takes the message lock.
`kdmsg_iocom_shutdown()` lets that lock go around the call, on a file it holds
by a reference, and `hammer2_remote_hangup_file()` hands the file back so that
a caller under the request lock shuts it down after. A sender that shares the
link's own socket is what the cycle needs; lockdep reads the order from any
TCP sender on the host.

The ten-retry branch of `kdmsg_iocom_uninit()`, which after ten seconds of a
daemon that neither reads nor writes calls `fp_shutdown(SHUT_RDWR)` on the
descriptor and logs it, is the reason the descriptor must be a socket, and
`cluster-dmsg.sh` measures it: an unmount under a held, silent daemon
completes in about ten seconds with that line in the log, and the control,
the daemon closing first, completes in under a second with the line absent.

## One clock for every time stamp

The core stamps `meta` through `hammer2_update_time()`, which is
DragonFly's `vfs_timestamp()` at its default precision: the tick clock,
truncated to the microsecond the format stores
(`sys/kern/vfs_subr.c:238-253` upstream). The kernel stamps an inode
through `current_time()` and `inode_set_ctime_current()`, and in the
kernel of record those return the later of the coarse clock and a global
floor that any multigrain filesystem on the machine raises when it needs
a fine-grained stamp (`fs/inode.c:2452`,
`kernel/time/timekeeping.c:2741`); ext4, xfs, btrfs and tmpfs all raise
it. So a stamp the kernel takes can be ahead of one the module takes a
moment later, which put a rename's ctime before a write's mtime, and the
reader that would make the two agree, `ktime_get_coarse_real_ts64_mg()`,
is not exported. The port therefore takes every stamp from
`hammer2_update_time()`. `->update_time` answers `file_update_time()` in
place of `generic_update_time()`, so a write(2), a write through a
mapping and a write into a fifo store their stamp in `meta` under the
inode lock before the VFS copy is set; without it the last two stamped
the VFS inode alone, and the file read its old mtime back after a
remount. `->setattr` replaces the `ia_ctime`, and the `ia_mtime` and
`ia_atime` the caller did not set, that `notify_change()` filled from
`current_time()`. Each vop
that stamps `meta` sets the VFS copy from that stamp under the lock that
stored it, so two writers cannot leave `stat` with one writer's stamp and
the media with the other's. The access time a read stamps keeps the
kernel's reading in the default build, which reports the modification
time in its place and stores nothing for a read, as DragonFly and the
three BSD ports do; xfstests generic/003 fails on that and
`test/xfstests/hammer2.exclude` says so. Under `HAMMER2_ATIME` the read's
stamp is stored like the others, since reporting a stored atime that no
read ever stored read the create's back after every remount. One the
caller sets is stored either way; the inode an unlink empties
keeps the kernel's reading too, since nothing on the media is read
against it. `s_time_gran` is a microsecond,
so a time the caller sets is truncated to what the media can hold before
anything compares it. `test/hammer2-times.sh` is the instrument, with a
control that raises the floor from tmpfs and counts the inversions.

## A directory is read a FIFO at a time

DragonFly runs an XOP's backend on a worker thread while its frontend
collects from a FIFO as the backend feeds it, so a readdir whose caller
stops early retires the XOP and the backend's next feed is refused. This
port runs the backend in the caller's thread, inside
`hammer2_xop_start()`, so the frontend cannot collect until the backend
has returned, and a backend that scanned to the end of the directory on
every call made each `getdents(2)` walk every entry past its position and
grow the FIFO to hold them. xfstests generic/676, which seeks in a
directory of 4000 entries one entry at a time, ran 711 s in one quick
run with lockdep live, 696 s in another where lockdep had already died,
and past the runner's 900 s bound in a third with lockdep live, 94
percent of its time under the readdir XOP's chain walk; the FreeBSD port
scans the same way. The backend now feeds the `nmax` entries the frontend asked
for and leaves in `rkey` the key the frontend's next XOP starts from, the
lowest across the cluster's elements so no entry a slower element has not
fed is emitted ahead of it; `HAMMER2_KEY_MAX` there is the end. `nmax` is
sized from the caller's buffer: the kernel of record passes the space
left in it as `dir_context.count`, with the comment that a filesystem may
read it as a hint, and draws it down as entries are emitted. The first
chunk assumes the smallest entry `getdents64(2)` writes, 24 bytes, and
each later chunk the mean size of the entries the call has emitted so
far, both capped at 255, which with the end marker fills a 256-slot FIFO.
A first cut stopped at a fixed fifteen instead and made a 32 KiB `ls`
buffer pay a descent per fifteen entries it holds, each reloading the
directory's indirect blocks, so it bought back in the common case what it
saved in the seeking one; a second cut fed the whole 24-byte estimate at
once, 1365 entries for a 32 KiB buffer that holds about 500 of generic/676's
entries and about 1000 short names, and glibc's `readdir()` after
`seekdir()` asks for that buffer and keeps one entry of it, so each call
instantiated hundreds of chains for nothing, at tens of microseconds
apiece on the lockdep and kmemleak kernel. A caller that passes no hint,
`nfsd`'s readdir among them, gets a FIFO's worth and double that each
time its buffer outlasts a chunk, to the same cap; `exportfs` passes the
hint's unlimited value, which the cap answers. The
frontend loops until the caller's buffer is full or the end is reached,
and `ctx->pos` keeps its meaning, the key of the entry last emitted, so a
position handed back to a later call resumes where it did before. The
stop is marked `XXX` in the carried backend; `test/getdents-resume.c`'s
sweep reads a directory at five buffer sizes and requires the same
entries from each, and the readings before and after are in the
verification record.

A 32-bit program is given the upper 31 bits of that key as its position,
as ext4 gives it. The key fills 63 bits, and glibc ends the `readdir()` of
a program built without large files with `EOVERFLOW` at the first position
its `off_t` cannot hold, so such a program saw one entry of any directory.
Two names can share the upper bits, which are a sum over the parts of the
name, so the key a call stopped at is kept in the open file's read-ahead
state, which nothing else uses on a directory, and the next call goes on
there (`hammer2_dirpos_set()`). A `seekdir()` to a position several names
share starts at the first of them, as it does on ext4. An NFS client that
can hold only 32 bits is served the same way.

## The kernel floor is the kernel of record

The floor is 7.4, the same kernel `KERNEL_REF` in `script/test-syntax.sh`
pins as the kernel of record, and the two move together when a release
ships. There is no conditional compilation on the kernel version in the
tree: the `#error` in `hammer2_os.h` is the whole of it.

It was 6.15 from the first import, chosen because `BLK_MAX_BLOCK_SIZE`
arrived there and is what lets a 64 KiB physical buffer reach the block
layer, and four guards accumulated above it as the tree used what newer
kernels offered: `struct sha256_ctx` at 6.17, `->write_begin` taking a
`kiocb` at 6.17, `inode_state_read_once()` at 6.19, `kzalloc_obj()` at
7.0, and the per-mount device claim at 7.3. Each was measured by reading
the header at the tags and each drew a `LINUX_VERSION_CODE` hit from
`checkpatch.pl`, which is right to draw it: a port carried across a
range of releases is not code for the version it will be merged into.

The earlier text here recorded the decision to move the floor to 7.3 on
its release, on the expectation that 7.3 becomes a longterm series, and
to keep 6.15 and the guards until then so that a released kernel could
build the tree. That reasoning held until the floor was first compiled.
CI's build at 6.15 went red on a codec a `defconfig` leaves out, then on
a config edit `olddefconfig` silently undid, then on the `->write_begin`
signature, and a day went to a kernel that nothing here runs, nothing in
Saxum runs, and no fixture has ever been mounted on. The maintainer's
ruling on 2026-09-05: a floor two releases below the features the code
uses is not worth a second tree, so raise it when a newer facility is
needed and stop carrying the range. 7.3 was at rc1 when this was written
and at rc4 on 2026-09-26 and rc5 on 2026-09-29, the pin following each
candidate; 7.3 shipped on 2026-10-18 and the pin followed it on
2026-10-19. It was expected to be longterm; if kernel.org's release table
said otherwise, that would change which release the pin names, not the
rule.

It did. 7.4 shipped on 2026-12-20, and kernel.org's table the next day
listed 7.3 as an ordinary stable series with 6.18 the newest longterm,
so the pin moved to 7.4 on 2026-12-21 and a floor at 7.4 strands no
kernel that a longterm series would have kept supported. The move needed
one change in the source: 7.4's VFS takes the idmap as a
`const struct mnt_idmap *` in every inode operation, and the twelve
declarations the port's operation tables and its create path carry took
the qualifier. The `#error` now names 7.4, and a build against the 7.3
tree stops there. `hammer2_sync_filesystem()`, the copy above that
must follow `sync_filesystem()`, needed nothing: `fs/sync.c` is the same
in 7.4 as in the 7.3 tree the port last built against. What else 7.4
changed under the paths the port calls is read in the verification
record's entry for the move.

What the move deleted: the second CI job that fetched, configured and
built a 6.15 tree on every cache miss, `script/floor-symbols.py`, which
resolved every called name against a floor tree's headers and could not
see a signature, and five `LINUX_VERSION_CODE` hits with two typedefs in
the style baseline. What it did not change: the mount-time folio check,
which is about the running kernel's page cache and not its version, and
the `CONFIG_TRANSPARENT_HUGEPAGE` requirement, which every release above
6.15 shares.

## The synchronization pass reads a snapshot

Upstream's synchronization thread copies a slave element from the live
master, key by key, through the `ipcluster` and `scanall` XOPs over the
cluster's inodes. The port keeps that pass as the fallback behind the
`sync_snapshot` module parameter and, with the parameter set, reads
each pass from a snapshot of the master element instead: a PFS named
`<pfs>.h2sync-src` under the super-root of the master's device, taken by
the snapshot ioctl's own body made callable from the thread, read
through the same two XOPs over an inode of the snapshot PFS, and
deleted after the pass. Dillon's 2015 roadmap ordered the fork, verify
and replace protocol before the remote reach, and this is its local
half; `doc/SYNC_DESIGN.md` has the decisions and what each refused.

**Naming.** The source snapshot is `<pfs>.h2sync-src` on the master's
device and the target `<pfs>.h2sync-tgt` on the slave's. A name that
would not fit the inode name field falls back to the live pass with a
print. One a crash left is deleted before a new source is taken, and a
target is found by name before one is taken: `hammer2_inode_create_pfs()`
walks the hash collision space to an unused key without comparing
names, so the create cannot return `EEXIST` and a second PFS of the name
would be made beside the first. The lookup the pfs-delete body carried
inline is a function, `hammer2_pfs_find_byname()`.

**The sync inside the snapshot.** The ioctl flushes through
`hammer2_sync()`, which takes the superblock's `s_umount` for read; an
unmount holds it for write while it waits for the thread to stop, so a
thread sleeping in that read would hang the unmount. The thread's
snapshot flushes through `hammer2_vfs_sync_pmp()`, the PFS flush, under
a flag of the helper, which also lets a pass run on a cluster whose
devices are mounted and whose cluster is not; the helper's refusal of an
unmounted PFS stays for the ioctl. The ioctl's sync runs ahead of the
device's `bulklk`, where upstream syncs under it: a remount holds
`s_umount` while it takes `hammer2_mntlk`, and the server's snapshot for
a peer holds `hammer2_mntlk` while it takes `bulklk`, so the sync under
`bulklk` closed a cycle lockdep reported on a lease holder. `bulklk`
holds off no frontend writer, so a write landing between the sync and
the flush transaction is in the snapshot or not as it was before.

**The idle test.** A pass is skipped while the master's flushed root
blockset and the fourteen root fields the PFSROOT arm copies equal the
snapshot's that last verified. The flush rewrites that blockset for any
change it writes back under the root and nothing else does; the root's
own `modify_tid` cannot serve, since every snapshot writes
`pfs_lsnap_tid` on the master root and the next inode sync stamps the
root chain anew. The thread's snapshot carries the source root's fields,
where the ioctl's carries a new PFS's defaults, so the arm copies the
master's and the test reads them back. An idle master whose root tid
still differs from the slave root's gets the carried live pass once: its
root scan is one level by tid and its PFSROOT arm stamps the slave root
with the live tid, which is the condition under which
`hammer2_cluster_check()` serves a slave.

**A slave's error.** Upstream adds the error of every element at the
quorum's transaction id to the call's, under a comment that says "for
now", and a few lines on has another that says not to select an errored
slave. This port leaves an errored SLAVE invalid and its error out. It is
reached only where a quorum of masters agreed on the key, so a cluster
with no master in reach still fails as before. `script/bad-copy.sh`
drives both ways in, a block that fails its check code on the slave and
an entry the slave still holds under a directory the master has emptied.

**A change that reached one of master and slave.** The inode's chain sync
stamps every element with one transaction id, whether or not the change
before it reached them all, so a slave that failed one, or that made one
its master failed, reads as equal to the master and a pass that trusts
equal ids verifies over the difference. An XOP records the elements that
fed an error. Where some failed and some did not, the PFS carries a bit
for each SLAVE (`hammer2_pfs.slave_missed`), and the slave's thread owes
it two passes (`hammer2_thread.missed`) that compare every inode and are
not skipped as idle. What the master refused is newer on the slave, and a
snapshot pass keeps what is newer, so these two keep it only if it was
written at or after the pass before's snapshot; the second pass's is past
the change, and only that one may verify. A pass that fails counts for
neither, so a slave with a block it cannot read has every inode compared
at each poll until it is made again. The bit is in memory: a crash or an
unmount before the second pass loses it. Upstream has no counterpart.

**The next inode number.** Upstream keeps it in the PFS root, reads it
into memory at the PFS's own mount and writes it back from memory at every
flush of the root. A device mounted by another label runs the passes of a
PFS nobody has mounted, and a snapshot pass flushes the master's root, so the
flush wrote 0. The mount after it began at `HAMMER2_INODE_START` and gave
new files the numbers of old ones: the create was refused, and an old file
that was in memory lost its inode. The counter is now read where an element
joins the PFS, in `hammer2_pfsalloc()`, and only ever raised. A create given
a number that a file has draws another, twice as far on each time, so a
volume that carries the 0 is written again without a repair; upstream
asserts there. The new inode is queued for the sync only once it is on the
media. Upstream queues it first; done so here, the sync of a refused one
found no element to write, and the next `fsync(2)` of any file failed.
The settings of the root had the same shape as the counter: until a mount
read them they were those of the element that joined first, which the
pass's snapshot wrote over the master's. They are now a local MASTER's.
`script/inode-number.sh` drives both.

**An inode removed under a pass.** The thread holds no inode lock while
it scans, so a frontend can remove an inode, and a sync can write the
removal, before the pass comes to stamp it. The inode's cluster then
still names its chain, which has no parent any more. Upstream asserts a
parent there. This port skips the stamp and fails the pass, and since
1.0.182 also lets go of the chain: kept locked, it stopped the pass's own
flush, and every sync and unmount of the cluster behind that. The same
script drives it.

**The cost.** Every snapshot pass creates a PFS root under the master's
super-root and deletes it, and a deleted root's blocks are garbage until
bulkfree scans them, so a busy master pays a snapshot's space per pass
and a quiet one, by the idle test, pays none. Measured on the debug
kernel over the harness's default shape, the same work with the live
pass as the control: twelve snapshot passes held 214 blocks of 64 KiB
more at the end of the run, 13 MiB and about 18 blocks a pass, and two
bulkfree scans run with the thread up returned both runs to the same
free count, 27178 blocks, so what a deleted snapshot holds is what the
scan frees (`doc/history/verification-record.md`, runs 20 and 21 of
the 2026-10-19 entry; the numbers are notes taken from those runs' reports, which were lost, their klogs kept). A scan holds `hammer2_mntlk` across its sync of every PFS on the
device, before its pass; the thread's try-lock on it then skips the pass and a target whose delete the
lock refused is deleted by the next pass or the unmount.

**Verify.** A pass that acted is run again against the same snapshot
with the root pushed onto the thread's rescan set, so the tid gate
cannot pass it, until a round acts on nothing or three have run; the
pass is verified when its last round acted on nothing and failed
nothing and kept no key the snapshot lacks. A key kept as newer than the
snapshot comes from a frontend write on the mounted cluster, which lands
on both elements at once, so a pass whose snapshot predates one finds
the slave ahead of it; or from the slave's own flush, which raises an
inode to its newest child over a master inode that lags its children on
media, and which no later snapshot changes. Such a key stops neither the
verdict nor the rounds: a round that kept one and acted runs again,
since ending there, as the rounds did until N8d, left a slave whose
every pass acts under a steady writer unverified for good, the raised
chain kept in each pass's first round (nine passes in a row, N8d's raise
control). A key the cut rule kept, absent from the snapshot, ends the
rounds and the pass `newer`. A kept key is not a failed copy: nothing is retried for it, its
inode goes on the rescan set for the next pass, and no stamp is withheld,
where a refused copy withholds every stamp of the rest of the pass and
ends it after one deferral drain. Treating the two alike was measured on
a resumed copy as a thousand inodes handled and replaced again per pass
with none stamped. The set carries the number of the pass that noted each
entry and speaks only to later passes: the pass that kept a key holds the
one snapshot it was kept against, and a set read by that pass's own root
rescan deferred the directory without end, measured as 176763 root
rescans in one run.
The same rule holds one level up: an inode whose slave chain is newer
than the snapshot's is skipped whole, since a scan would keep each newer
key and put back each key the frontend deleted after the snapshot. A
re-run that compared every inode was rejected: it would defer and
re-stamp the whole slave tree per round, where the root-level compare by
tid is what the rescan set already makes sound.

**The flush path.** The thread's copies have no inode on the sync
queue, so the pass-end flush of the slave element is what writes them,
and that flush recurses from the element root into children flagged
`ONFLUSH`. A mounted PFS's sync descends the same root with
`FLUSH_INODE_STOP`: at an inode child it stops without recursing and
leaves the inode's flag set, but it has pre-cleared the flag on the
blocks above and does not re-flag them, which upstream never needs
since every dirty inode there flushes itself from the inode down. A
sync landing mid-pass, the cluster's unmount or its syncer, therefore
cut the path to every subtree copied before it, and the first copy long
enough to meet one lost 22201 chains at the device teardown with the
flush reporting completion in 15 ms. Every deferral the pass finishes
is kept with its slave inode chain referenced until the pass-end flush,
which re-flags the path from each to the volume root first, inside its
own flush transaction. Run before the transaction, the re-flag was
erased by the cluster unmount's sync, which took the transaction between
the two: 11039 kept inodes of 11039 were left modified, the first
unflagged block one level above each, and 42280 chains were scrapped at
the teardown (2026-11-12). `hammer2_trans_init()` admits one flush
transaction per PFS at a time, so nothing runs between them now; the
debug build's `sync_interflush` puts a sync there, and with the re-flag
moved back before it is the control. That control also showed the pass's
verify rounds verifying a copy still unwritten, since they compare the
slave's chains in memory, so a kept chain the pass-end flush leaves
modified now fails the pass.

**The target.** Before the first pass after a verified one the slave
element is snapshotted on its own device; the target is deleted when a
pass verifies and kept across a failed or interrupted pass, a crash and
an unmount, and found by name on the next mount. The snapshot helper's
own flush stops at the new PFS inode and leaves the volume header to
the next sync of a mounted PFS, so the thread runs the PFS sync once
more after taking a target, and that sync writes each device's header
and waits for it (`hammer2_xop_inode_flush()` under
`HAMMER2_XOP_VOLHDR` writes every device back, flushes its cache and
waits on the header's folio), so both names are on the media before
such a pass when it succeeds (the header write is skipped on a flush
error, a writeback error or a device in error, can itself fail, and
the sync's return is not read). A kept target leaves the source's
name, taken under a sync that ran before its create, to the next sync
of a PFS mounted from the master's device, its syncer's every thirty
seconds or a caller's, so a cut inside such a pass can leave the
source's blocks
and no name, which is nothing to delete; a cut before a taken target's
header is on the media leaves the blocks of a target and no name, and
the restarted thread takes a fresh target of the slave as the cut left
it, which the pass's one flush keeps at a whole pass's state (the run
`cluster-run-20261025-185105` cut 2003 updates into the pass found the
target by name and the first pass then had nothing stale to delete,
and `cluster-run-20261025-193845` read no source on the master's
image; what the cut pass had done with its target neither run
printed, and the harness prints it since). This is the handoff's
"a failed transfer does not destroy the last known-good destination",
met with the primitives the port has. The lazier alternative, no target
at all, was rejected because the property is explicit. The design
note's fork-and-swap of a live target is not built: no tree can swap a
cluster element's root under a live mount, and the property it protects
has no reader here, a lone SLAVE label being refused at mount. A pass
whose target snapshot fails does not run, since the next pass would
otherwise snapshot the half-written slave as the last known-good one.

**Skipping what has not changed.** A snapshot pass compares the whole
snapshot with the slave whatever changed, which on a large tree costs
more than the thread's cadence. Behind the `sync_prune` module
parameter, off by default, and by default on a lease replica, a pass whose source capture reads eligible
skips every indirect block of the snapshot whose `mirror_tid` is below
the generation the thread's last verified pass adopted: that pass
compared it, and the slave holds what it held (`doc/SYNC_DESIGN.md`,
"Skipping unchanged subtrees" and its amendment). The carried lookup
takes the threshold through a static core that its two entry points
share, marked `XXX`, upstream's callers passing 0 and getting the
carried body; the slave's side moves its cursor past each skipped range
in one lookup. A slave key altered inside a pruned range is compared by
the unpruned round that audits every `sync_prune_k`-th pruned
verification, whose difference prints a detection line and turns pruning
off module-wide (1.0.158). Off a lease nothing bars the slave's
frontend, so the parameter is declared with
`module_param_named_unsafe()`: setting it, at load or through sysfs,
logs that it is dangerous and taints the kernel (`TAINT_USER`, lockdep
left on), the kernel's own mark for an option known to be unsafe. A lease
replica takes no frontend write and prunes whatever the parameter reads
(1.0.163). A source behind a connection sends the generation and its
range records over the wire since 1.0.129.

**What the snapshot pass is not.** It is not a protocol of its own: a
source on another host takes the snapshot on its own device and serves
it over the link (`doc/CLUSTER_PROTOCOL_DESIGN.md`, the client side),
and the pass is the same from there on. It is not two-master convergence: the source element
is the one the root's quorum focus names, and without one the live pass
runs and copies nothing. And it is not a reader of the slave: the
cluster mount serves reads from the master, and a slave element's
mixed state is visible to nothing in this port.

## Seeking and mapping a file

`SEEK_DATA`, `SEEK_HOLE` and `FIEMAP` have no BSD source to carry.
Neither DragonFly nor any BSD port has `FIEMAP`; of the four, only the
FreeBSD port answers the seek ioctls `FIOSEEKDATA` and `FIOSEEKHOLE`,
through `vn_bmap_seekhole()`, and the other three refuse them with
`EOPNOTSUPP`. On Linux all three are written for the port: `->llseek`
for the seek and `->fiemap` for the map, in `hammer2_vnops.c`, over one
backend, `hammer2_xop_seek()` in `hammer2_xops.c`.

They do not go through iomap, whose `iomap_seek_hole()`,
`iomap_seek_data()` and `iomap_fiemap()` are what a mainline filesystem
would use. iomap reads a file's mapping from `->iomap_begin` and assumes
the kernel submits I/O to the device range it is given; the decision
against it for file data is the "iomap versus classic address-space
operations" row of the decisions table in `README.roadmap.md`. Taking
iomap for the seek and the map alone would mean an `->iomap_begin` that
describes blocks no other path reads through iomap, a compressed block
included, whose bytes at its media address are not the file's. The seek
reads what iomap would have read, the blockref tree, itself.

The backend walks the inode's blockref arrays with
`hammer2_chain_scan()`, which hands back a block on the media as a
blockref with no in-memory chain and merges the parent's live children,
so a block written back and not yet flushed is seen. Each level starts
at the walk's cursor, so a seek from deep in a file loads no indirect
block below it. SEEK_DATA stops at the first data block, SEEK_HOLE at the
first key no block covers, and the map fills an array of blockrefs that
`hammer2_fiemap()` merges into extents. The answer comes back in the
XOP, as `hammer2_xop_bmap()` returns its offset, and no chain is fed.
Where the PFS has one element and it is local, `hammer2_seek_tree()` calls
the walk itself (`hammer2_seek_element()`) under the same two locks: there is
nobody to compare the answer with, and the operation around it was a third of
what a seek in a small file cost.

On a cluster of several local elements each voting element, a MASTER or
the SUPROOT, the elements `hammer2_cluster_check()` counts, walks its own
tree into its own request and array, and the frontend compares them
(`hammer2_seek_vote()`, `hammer2_seek_agree()`): the same answer and the
same deciding blocks at the same keybits and `modify_tid`, physical
addresses aside, is the quorum's answer at every key, since each block in
the range is then held by every voting element at one tid. Anything else
goes to `hammer2_seek_scanall()` from the cursor, the chunked scan through
`hammer2_xop_scanall()` that every seek used before, whose collect decides
key by key as a read does: a block a quorum lacks is a hole, and one the
masters disagree on fails the call with EIO, as its read does (below). A
hole the scan reaches before a disputed key is still the answer. The
backend's branch for an inode whose data is embedded
(`HAMMER2_OPFLAG_DIRECTDATA`) is reached by no test: the frontend answers
such a file from `ip->meta` before any walk, so the branch runs only when
an element's inode chain disagrees with `ip->meta` on that flag, which no
harness builds. A slave does not walk:
it never decides a key, and one behind its master would send every seek to
the scan. Feeding the deciding chains to the collect instead, as the
carried readdir does, was rejected: every element runs to completion
before the first collect, so a walk that stops at its first answer cannot
give the collect's skip its next key, and feeding a chain per block is the
scan's cost. The elements walk one after another in the caller's thread
(`hammer2_xop_start_except()`), so a writer beside a seek waits for the
sum of the voting walks. FIEMAP reports the physical address of the
highest-index element that walked, the focus the collect would pick, with
that element's methods, since methods are not compared: the compression
heuristic is the inode's, so two masters can hold one block at one tid
compressed and not. Which device that address lies on is an open
question for a PFS on several devices: the super block has no `s_bdev`
(`hammer2_get_tree()`), so `fe_physical` is an offset on one element's
device that FIEMAP's caller cannot tell from another's. The scan reports
its focus's address the same way, and the quorum harness cannot see the
question, since two volumes written in lockstep hold the same offsets.

A remote element has no blockref array on this host, so a PFS with one
takes the scan, under a `DEFER` with two triggers for it: the remote 1 GiB
SEEK_HOLE of `cluster-wire.sh` under `H2_WIRE_SEEKTIME=1` above 2.5 s on
`h2debug-7.4tls`, or a PFS with a remote element mounted read-write. The
marker's other two clauses watch the two-master walk, and
`doc/README.status.md`'s ledger quotes it whole. A PFS with a
remote element is read-only today, so no writer waits behind its scan.

Both hold `i_rwsem` shared for the whole call, as
`btrfs_file_llseek()` holds it for the seek and `xfs_vn_fiemap()`,
`ext4_fiemap()` and `btrfs_fiemap()` hold it for the map. A writer to
the same file waits for the seek it arrives behind, and the file's
writeback, which modifies the inode chain the walk holds shared, waits
for the walk. Until N10.6 the scan built a chain for every block and
gave `i_rwsem` up between chunks when a writer waited, which bounded the
writer's wait by hiding the scan's cost. The walk removed the cost
instead, on one local element and on several. The scan a remote element
and a disagreement still take keeps it and no longer gives the lock up;
it stops on a fatal signal between chunks, as the walk does at each
indirect block it enters. The verification record has the readings on
both sides.

A hole seek with one voting element does not enter an indirect block
whose blockref says every slot beneath it holds a block. The count is
`leaf_count`, which the carried block-table functions keep and nothing
else reads, and the walk believes it only on a chain that carries no
flush flag and has no child in memory: a deleted block leaves its own
parent's count at once and an ancestor's only when the flush rewrites
the parent's blockref, and the flush clears an ancestor's flags before
it descends. A count saturated at 65535 never comes down, so a range of
4 GiB or more is always entered, and a dense file is crossed a gigabyte
a test. Several voters compare the blocks this would step over and
FIEMAP needs every extent, so both keep the full walk. The scan is
asked for no data, which leaves an indirect block unread until the walk
has decided, and the walk reads one it enters with a second lock. The
debug parameter `seek_leaf` turns the skip off or, at 2, believes the
count on a dirty tree, which is the control `seek-matrix.sh` runs.

The walk is recursive and the media bounds nothing: an indirect block
whose array names itself passes its check. The walk refuses a blockref
with EIO past sixteen levels, bulkfree's bound for its own recursion
over the same tree, or one whose keybits cannot be shifted. A child
indirect block at its parent's keybits is accepted, since the carried
`hammer2_chain_create_indirect()` could build one before 1.0.21.

The tree records a block when it is written back, so a written block not
yet written back is data only in the page cache. The seek and the map
read the dirty and writeback tags with `filemap_get_folios_tag()` and
count a tagged block as data, the map as `FIEMAP_EXTENT_DELALLOC`.
SEEK_DATA reads the tags before the tree, and SEEK_HOLE accepts a hole
only from a tree read made after the tags called it clean, since a folio
leaves its tags only once its block is in the tree. A write through a
shared mapping takes no `i_rwsem` and can dirty a block between the two
reads; iomap's seek leaves the same window.

A writeback that fails leaves its folio clean with no block in the tree,
and read(2) goes on returning the cached bytes until the folio goes. Up
to 1.0.180 the seek and the map called that block a hole, and `cp`, which
finds a file's data by SEEK_DATA, left it out of the copy and ended with
status 0. Once a mapping has recorded a writeback error (`wb_err`) every
folio it holds is data to both, a cached hole with them, which lseek(2)
allows. ext4 read the same way in the same run (`script/fsync-errseq.sh`,
`seek`): it had the block allocated when the write failed, so its tree has it.

## A key the masters disagree on

Upstream's `hammer2_cluster_check()` returns ESRCH when fewer than a
quorum of masters hold the key and EDEADLK when a quorum holds it at
differing transaction ids, and its collect steps over both ("a repair is
needed, for now we loop"). The port carried that step for ESRCH, which a
listing needs: a key only a slave holds is not the cluster's, and
stopping there left `getdents(2)` beginning at the same entry forever.
Carried for EDEADLK, and for the ESRCH of two masters where one holds the
block, the step made a disputed block read as a hole: read(2) zero-filled
it, measured in 1.0.91's quorum runs. From the code, read by the fourth
review of N10.6 and not run, a partial write into it read those zeros
through `->read_folio` in `hammer2_write_begin()` and wrote them back
over both masters' copies; `cluster-quorum.sh` now requires that write to
fail and both copies to keep their tids.

`doc/CLUSTER_PROTOCOL_DESIGN.md` took decision C: `EIO` for a reachable
quorum that disagrees on media. The check now tells a disagreement from
an absence by counting, beside the masters that hold the key, those that
answered without it: a key some masters hold and the rest do not, where
neither side is a quorum, returns EDEADLK as a disagreement on the tid
does. On two masters that is any key one holds alone. A key no master
holds stays ESRCH and is stepped over, and so does a key a quorum lacks
on three or more, a minority's. The collect fails EDEADLK at its key
rather than looping, with `collect_key` already past it, and the errno
map turns it into EIO. A master that ended on an error counts on neither
side, so it cannot turn a disagreement into an absence, and where another
master holds the key without a quorum the check returns the errored
master's own error rather than EDEADLK. That master has said nothing of
the key or of any past the point it failed, so a seek fails with its
error, as a read of the key does, rather than answering a hole it may
hold data in. `cluster-quorum.sh` ends one master's scan on EIO
(`scan_fail_elm`) before a block the other holds past a hole at 0, and
requires SEEK_HOLE from 0 to fail EIO, and with the knob unset to answer
0.

An XOP runs its elements one after another on the calling thread, so a
call beside one that changes a tree can find the change on one master and
not yet on the next, or a removed block still on the next. That is not a
disagreement. Each inode carries a read-write semaphore, the order
(`xop_sem`, `hammer2.h`). An XOP whose descriptor is declared with
`H2XOPDESCRIPTOR_ORDERED()` in `hammer2_admin.c`, which marks the XOPs
that change a tree, the strategy write and the inode chain sync among
them, holds the order for write on every inode it names across its
element loop, taken in address order before the XOP dependency and
released after the loop. One XOP holds the read side instead: a block
write allocated with fewer than two elements, which runs one at most and
so has nothing to be ahead of. Two writebacks of one file, the flusher
beside an `fsync`, then overlap block by block as DragonFly's do, where
each had spun for the write side at every block, and each still waits out
the fill of a block from smaller folios, the inode chain sync, the flush
and every other ordered XOP on that file, which hold the order for write
whatever the cluster's size. The count is the XOP's own, fixed when it
was allocated, and its element loop runs no element added after
(`hammer2_xop_start_except()`): a block write allocated before a cluster
gained its second master writes the one element, with either hold, and
a reader of both then meets the same disagreement whether or not its
rerun waited for that write. The flush of an inode holds that inode's order
too: it raises the inode chain's `modify_tid` to its newest child's, and
collapsing an emptied indirect block beneath it modifies the chain at
that block's transaction id (`hammer2_chain_indirect_maintenance()`), so
a lookup of the inode meets it at two tids between the masters' flushes.
The guarded readers compare data leaves, whose tids a flush does not
move; the lookups compare the inode chain and rerun by their target
(below). A
flush of the PFS root is not ordered, whichever caller makes it: the
root's chain is keyed by its name and no reader compares it, and the
sync's last flush of the root begins the super-root's flush transaction
for the volume header, which no holder of an order may begin. The read, `bmap` and the scan the seek and the
map fall back to run once more on EDEADLK, with the inode lock shared and
then the order's read side, which waits out the ordered XOP in flight on
that file and holds off the next; an EDEADLK under it is a disagreement
on media and fails. Each chunk of the scan has a rerun of its own, so the
chunks of a long file under writeback share no count, where 1.0.93's
eight runs were one budget for the whole scan. The read side sleeps
uninterruptibly, so a cycle would show as a hung-task report with its
stacks. `cluster-quorum.sh` holds a strategy write between its two masters
with the debug build's `xop_gap_ms` and requires a SEEK_HOLE and a FIEMAP
made in that window to rerun and answer, a read, a FIBMAP and the read
`hammer2_write_begin()` makes to do the same, and a SEEK_HOLE and FIEMAP
loop beside a 256 MiB writeback to answer every call, each with the order
taken out (`xop_order_off`) as its control. FIBMAP has no error to give
(`->bmap` returns a block number, and `hammer2_bmap()` answers 0 for an
error as for a hole), so its control is the block reported unmapped.
At 1.0.94 each of these passed on the debug, KASAN and release builds,
and the module from before the order, under the same harness, failed
153 of 228 calls in the stream with EIO (`doc/history/verification-record.md`,
"The order lock, and a flush that moved an inode's tid"). In a debug build on
a kernel with lockdep, `order_check` counts a modify of a hashed inode's
chain at a nonzero transaction id made without that inode's order held,
which would show the order missing a change it was meant to cover. Either
side counts as held: the one-element block write holds the read side, and
its other holder, a guarded rerun, modifies nothing. While an ordered XOP anywhere in the module runs with its order
withdrawn by `xop_order_off`, such a modify of any inode counts in
`order_check_off` instead, without a warning, which the harness requires
to be nonzero as the check's own control; a genuine miss inside such a
window counts there too. It leaves out the synchronization threads, the
PFS root, the super-root and a detached chain's modify while its inode
has no VFS inode, and it cannot see a flush's raise of a
parent's `modify_tid`, an assignment rather than a modify, or any chain
but an inode's. A new inode's chain has no parent until the next sync
inserts it (`hammer2_xop_inode_create_det()`), and a file's first
writeback is made on such a chain, so the check reads a detached chain
like any other while its inode has a VFS inode. With none the modify is
the create's own, made under the directory's order, or follows the
eviction of an inode no sync has inserted yet, a file unlinked or
dropped from the inode cache inside its first sync interval; the
pointer is read once with no lock, so the verdict is that instant's. A synchronization thread's pass flushes its own element
with `FLUSH_ALL`, which raises and collapses dirty inode chains there
outside any order, master or not: a lookup can meet that between the
two elements' passes, which predates the order and is not read yet. The server path
(`hammer2_remote.c`) runs only read descriptors, but a peer writing its own
element takes none of this host's order locks, so a read of two
elements, the peer's through that path, can meet the write between
them. A PFS with a remote element refuses a read-write mount outside
the lease; under it only the holder writes and a replica reads the
holder's element alone (R1), the one remote element it registers however
many masters there are, so a lease PFS has no such read.

The lookups rerun by their target. The inode chain sync holds its
inode's order across its elements, but a lookup holds only the directory
and reads the target's inode chain, so a cold lookup between two of them
met that chain at two tids and failed EIO on a healthy cluster. On
EDEADLK the lookup by name (`hammer2_vop_lookup()`), by inode number
(`hammer2_vget()`) and the ancestor walk a rename makes
(`hammer2_checkpath()`) take the read side of the target's order through
`hammer2_xop_rerun_begin()` in `hammer2_admin.c`, which finds the inode by
number in the hash, and run the XOP once more; the target of a lookup by
name is the inode number the failed collect stopped at. A target not yet
in the hash has no order to wait on, and the XOP runs once more unguarded:
the EDEADLK stands if the window is still open or the masters disagree
on media. The lookup by number and the ancestor walk start their XOP
only when the hash misses, and an inode with a local ordered XOP in
flight is in the hash, so their rerun is guarded only when the inode
entered the hash during the first XOP; no run has driven either. An
inode embedded in its directory, which older media carry, is fed keyed
by its name's hash rather than its number, so the lookup's rerun misses
it and runs once more unguarded, which answers only if the window has
closed and the masters agree; at 1.0.94 the lookup had no rerun at all.
The readdir has the same exposure. The rerun holds the order
in a NOFS scope, as `hammer2_xop_order_take()` does. The unlink
holds its target's order with the directory's across its collect
(`HAMMER2_XOP_ORDERHOLD`, `order_ip`): its first element removes the name
and then feeds the target's inode chain, so a chain sync between the two
elements or during the collect failed the collect with the name gone and
the inode linked with no name. The unlink is the only taker of two orders
that are not both XOP operands, and the release moves ahead of
`hammer2_inode_get()`, which locks the target. `cluster-quorum.sh` holds a
chain sync between the masters and requires a cold lookup and an unlink
in that window to wait it out and answer, the lookup with a rerun
counted, the unlink leaving the inode absent or at zero links on both
volumes' media beside two files at one link, one made before it and one
after, from dumps that exited 0; with the order out the lookup fails EIO.
The unlink's control is the orphan: the name gone and the inode still
linked on a volume. The unlink's check under the order counts only beside
a control that fired, since it cannot by itself tell the order's wait
from another as long. No check separates holding the order through the
collect from releasing it at the end of the element loop: the unlink
waits at `hammer2_xop_order_take()` either way, and the collect's window
is microseconds. In the first run (seq19) that control
did not fire because `rm` stats its argument before `unlinkat`, and
`getattr` takes the inode lock shared, which the chain sync held
exclusive through the window, so the unlink started after it; the harness
calls `unlink(1)` since, and the record names the run that first fired
it. An insert that creates a file's first indirect block reaches the
two-tid state through the strategy write; no run has made it.

The rule is the same for every XOP. A read, the lookup by name or by
inode number, `bmap`, a listing, the name-collision scan a create and a
rename run, and the sync thread's collects each fail on the disputed key,
where the step answered "no such key" or went on past it; the
collision scan stepping over a disputed entry could hand out its key a
second time. SEEK_DATA, SEEK_HOLE and FIEMAP fail with EIO when their
answer depends on a disputed block, since a seek that called it a hole
would have `cp --sparse` and `tar --sparse` skip it silently; a hole the
scan reaches before a disputed key is answered. What repairs the
disagreement is the protocol note's (C12 and C13); until then the block
fails.

A write meets the quorum only through a read. Upstream's strategy write
sends every element one buffer the frontend read through the quorum. The
port writes a whole-block folio the same way, but a folio smaller than its
block, which a cold read leaves as often as a whole-block one since
readahead grows from the mapping's minimum order of a page, has the rest
of its block filled at writeback, once, and every element writes that
block (`hammer2_strategy_fill()`); before the fill each element assembled
the block from its own chain.
On a PFS with more than one voting element, `hammer2_write_begin()`
therefore reads such a folio through `->read_folio` even when the write
covers it, unless its whole block lies past the end of the file, so a
write through a folio not yet uptodate into a disputed block fails. With
one voting element that element's bytes are already the quorum's and
nothing is read. Without that read, the 1.0.92 quorum runs measured a 4 KiB write
into a disputed block, made after the failed reads had left page-sized
folios, succeeding and leaving both masters at one new tid with their
other 60 KiB still different.

The per-element assembly had two cases that read did not reach, both
read from the code by the fifth review of N10.6. A folio already uptodate
is not read, so one cached before its block came to be disputed, which a
writeback that succeeded on one element and failed on the other leaves
behind, was assembled per element at the next write, and the dispute
disappeared under one tid. And the same assembly gave a SLAVE behind its
master its own stale bytes under the master's new tid, which the sync
pass, replacing only a block whose tid differs, did not repair after one
pass; `cluster-sync.sh` read that at 1.0.93, both volumes at one tid
with two contents (`doc/history/verification-record.md`, "A write in
flight is not a disagreement, and a stale slave under a partial write").

The fill closes both the way upstream's buffer does. `hammer2_writepages()`
takes the file's order for write (`hammer2_xop_order_lock()`), fills a
64 KiB buffer from the folio, the siblings it gathered and any other
uptodate folio of the block, and starts the write XOP holding the order
(`HAMMER2_XOP_ORDERED`), so no ordered XOP on the file runs between the
fill and the write. A slot below the end of the file with no uptodate
folio makes the fill read the whole block through the quorum first, so a
disputed block fails the writeback with EIO; a block the page cache
holds whole is written as it stands, which heals a dispute with the
writer's bytes, as a whole-block folio does. `cluster-sync.sh`'s S1 and
`cluster-quorum.sh`'s S2 are the checks; their fleet run is recorded in
the verification record when it has been made.

## The sync holds the PFS root's entries until their inodes are written

Stage 2 of upstream's `hammer2_vfs_sync_pmp()` flushes the PFS root with
`HAMMER2_XOP_VOLHDR`, and that chain holds the root directory's entries
as well as the inode index. A create, unlink, link or rename that edits
the root after stage 1 has processed it puts the root and the inodes it
paired with on a new dependency, which stage 1 does not take, so stage 2
wrote the root's entries while those inodes waited for the next sync. A
snapshot taken from that sync, and from the code a crash after it, keep
a name that does not open, an inode no name reaches, or a link count its
names disagree with. DragonFly 6.4 does the same on its own media, and
the three BSD ports carry the same block, so there is no port to follow.

Unlike the defect in "An upstream defect was carried rather than
fixed", this one is reached by any program that edits the root
directory during a sync, and since `fsync` runs the PFS sync (the
section "fsync commits the PFS") a sync is as frequent as an
application makes it. So the port changes the carried sync, marked
`XXX` in place. With the root's lock held before that flush, a root on
the SIDEQ has been edited since stage 1 took it. Up to eight times in
one sync the check marks the root's group PASS2 and restarts stage 1,
the root open to frontends meanwhile; the next time it moves the group
to the SYNCQ under the lock, and the root stays there, closed to
frontend locks, until stage 2 has flushed it. The move is made before
the lock is let go, or a frontend queued on the lock edits the root
between the check and stage 1's capture of the group. A SYNCQ inode
cannot go SIDEQ, so a sync restarts for the root at most nine times.
Nothing on the media changes; only the order of one sync's flushes
does.

The bound of eight was measured, not argued. Under back-to-back syncs,
holding the root from the first restart, the form the design review
recommended, completed fewer root `mkdir` operations than upstream's
flush at 1, 8 and 32 loops in two boots and at 8 and 32 in a third;
restarting without a bound completed the most and restarted up to
13,153 times in one sync, with a `syncfs` taking 6.4 s; eight free
restarts completed 2.9 to 7.4 times upstream's operations at every
load in two boots, and its longest `syncfs` stayed at or under 156 ms
where upstream's reached 297 ms in one boot and 519 ms in the other.
The readings and the controls are in the verification record, "A sync
wrote the PFS root's entries ahead of their inodes", and
`script/sync-root-entry.sh` is the check. The change is staged for
upstream in `doc/upstream/`.

A restart takes the PASS2 groups and leaves the others, which is right
only while operations that depend on each other share an inode. Two moves
of directories need not: `X/W/Z` to `q/Z` and then `X` to `q/Z/Y/X` are
valid in that order alone, and the second committed without the first
leaves X, W, Z and Y in a loop no path reaches. So the rename marks the
group of a directory that changes its parent. It does not ask for a
restart: with none, neither move is committed. The other trees can split
the same pair by the restart they have for an inode met on the SYNCQ,
which was read there and not run.

## What a cluster member keeps in memory is asked for again

No BSD port has a second host, so none has the question: names,
attributes and pages the kernel keeps while another host writes the tree.
DragonFly's answer is the CCMS cache states, carried and called by
nothing. The port's is a generation on the PFS, and
`doc/LEASE_PROTOCOL_DESIGN.md`, "What a member keeps in memory", says
what moves it and what follows. Three choices are Linux's.

The check is made where the VFS lets a filesystem make one:
`->d_revalidate` and `->d_weak_revalidate` for a name, and the entries of
`->read_iter`, `->mmap`, `->getattr` and their like for an inode. A fault
on a mapping made earlier makes none, since it holds `mmap_lock` and the
check sends a request to another host and waits for it.

The dentry operations are set on a PFS that has a peer's row, and not for
every mount. overlayfs takes a filesystem whose dentries have
`->d_revalidate` for a remote one and refuses it as an upper layer when it
lacks extended attributes or a whiteout rename, as this port does; on a
volume in no cluster it goes on without them. A row added to a mounted PFS drops its unused dentries, so the names
read from then on have them.

The mount's root is the exception to answering `ENOTCONN` for what cannot
be asked. `umount(2)` looks the path up as a mount point and gets by, but
`umount(8)` and `mountpoint(1)` call `stat(2)` first, and refusing that
made a mount whose peer was gone one that could not be taken down.

## A root fsync no longer moves the slot a snapshot copies

The snapshot ioctl syncs the PFS, opens its flush transaction, then
locks the root and copies `pfs_iroot_blocksets`, the root's blockset as
the flush XOP last left it. Upstream's flush XOP writes that slot after
any flush of the root, and an `fsync(2)` of the root directory flushes
it with `HAMMER2_XOP_INODE_STOP` alone, which writes the root's new
entries and stops at the inodes they name. A normal transaction does
not wait for a flush transaction, so a root `fsync` between the
snapshot's sync and its copy left the slot naming entries without
their inodes, and the snapshot kept them: 20 of 20 rounds on the debug
build and 19 of 20 on KASAN under `snapshot_hold_ms`, with a churner
fsyncing the root. Programs that rename a file into place and `fsync`
the directory do exactly this in a PFS root.

The port writes the slot only from a flush carrying `FSSYNC`, marked
`XXX` in the carried flush. That is the sync's final flush of the root,
and the sync's own comment already asks that the flush code leave the
slot alone until then. The change is safe for the slot's other reader,
the synchronization thread's idle test, because the flush an `fsync`
runs, `INODE_STOP` without `FSSYNC` on a mounted PFS's inode, skips the
parent update before UPDATE is cleared, so a root the `fsync` flushed
still carries UPDATE and the sync's final flush still writes the slot; a snapshot taken after a root `fsync` with no hold
lists every name the live root lists. DragonFly and the three BSD ports
write the slot as upstream does, so there is no port to follow; the
change is staged for upstream in `doc/upstream/`, and the verification
record has the readings ("A root fsync moved the slot a snapshot
copies").

## A commit writes the device's cache itself

`sync_blockdev()` writes a device's cache as the flusher does: a request
for each dirty buffer, buffers made for a folio that is dirty whole, and
flags that leave the requests to writeback throttling, which holds a
commit back though somebody waits for it. `hammer2_dev_write_start()`
walks the same folios with `writeback_iter()`, sends each run of dirty
bytes as one request, and marks it `REQ_SYNC | REQ_IDLE`, as jbd2 marks a
journal's writes. A failed write is recorded in the mapping's error
sequence, where `hammer2_devvp_error()` reads it.

The volume step sends these blocks to every device, makes the next header
ready while the device works, and then sleeps once, for them and for the
file data that went out ahead of them (`hammer2_direct_wait()`): each
request of either kind is counted in the generation of its time. Neither is
named on the media until the header is written, and the header goes after
both and after the cache flush, so their order among themselves says
nothing about what a power cut leaves.

## What of a file's data a commit writes

Upstream's sync writes every dirty page of every queued file before it flushes
the file's inode, and `fsync` runs that sync here. So a save waited for the
data of other files, and beside a program that filled a slow disk without a
pause it waited 58 seconds at 100 MB/s: a file written meanwhile was queued
again, and the sync went round until the program stopped.

A commit now writes what a file has grown by since the last one and nothing
else (`sync_size` in the inode). That part has to go with the new size, or a
crash would leave a file whose end reads as zeros. The rest names blocks that
the media has or no block at all, and belongs to whoever asked for it:
`fsync(2)` writes its file first, `sync(2)`, `syncfs(2)`, a freeze, a snapshot
and an unmount write every file first, and the syncer's own round does so
too, outside any commit. A pass's snapshot does not, and data nobody asked to
save goes with a later pass. A truncation lowers `sync_size`, so what is
written after it is new. ext4 reaches the same end from the other side: it
keeps a second size for the media and raises it when the blocks are allocated.

What a file grows by could fill a commit alone, and a program that writes
faster than the disk fills the memory again behind each pass of a sync over the
data. So while the volume is synced, by a user or in the syncer's own round,
writers of a file with more than 64 MiB no commit has had go on slowed: they
share an eighth of the disk's speed (`hammer2_sync_pace()`). While a user waits,
one that has written over more than 64 MiB since the sync began is slowed too.
ext4 lets such a writer stand still for as long as the disk takes to write the
memory. A slowed write sleeps for a second at most, so many writers on a slow
disk take more than the eighth: eight of them took 8 MiB a second at 20 MB/s.
Mapped stores are not slowed, and neither is anybody during the first pass of
`sync(2)`, which goes over every mounted volume. A sync that begins beside the
syncer's own round waits for that round in the kernel's flusher, where the
round sees it in the flusher's list of work and slows the writers from then on
(`hammer2_sync_behind()`).

A block of a file is written from its folio in the page cache, and the folio
is closed to its writer until the device has it, since the check code is of the
bytes that go out. Writeback therefore keeps no more under way than the device
writes in a quarter of a second, and 4 MiB at the least
(`hammer2_write_room()`): a block sent behind 300 MiB on a 20 MB/s disk was
closed for ten seconds. An `fsync(2)` is left out, or a small save would wait
for a big copy. The wait ends by the writes that end and not after a computed
time, because the kernel's estimate of a disk's speed begins low and a fast
disk ran dry in the sleep. Of a PFS with copies on two local disks the first is
the one counted.

### What of the device's page cache a commit sends

Small files, compressed blocks and inodes go to the media through the device's
page cache, and the volume step sent all that waited there. A header needs on
the media what it names and no more. A data block is named by nothing until a
table takes its address, and a new inode by nothing until its chain is flushed,
so the folio of such a block carries a flag, `owner_2`, set while the folio is
clean and not on its way out (`hammer2_io_later()`). `hammer2_base_insert()` and
the flush of an inode take the flag back (`hammer2_io_setnow()`,
`hammer2_io_named()`), and so does any other change of the block. The volume
step passes over a flagged folio, both where it sends and where it waits. What
nobody names goes out with the kernel's writeback of the device or with the
commit of its file. Without this a 4 KiB save beside a copied tree sent 30 to
139 MiB of the copy first. The buffer layer sets the same flag on a folio it has
read, which is clean, and reads it only there.

### Who waits beside a program that saves

What the others leave in memory is what a save waits for once a commit takes
it, and the kernel's limit on it is a share of the memory, half a minute of a
slow disk's work. For 30 seconds after an `fsync(2)` on a device these hold for
the programs that write to it:

- A write that makes a file longer than its last sync had it waits, for a second
  at the most, while more than a second of the disk's work of such data is
  unwritten, and 32 MiB at the least (`hammer2_save_wait()`). From half of that
  on the data is sent, a big file's by its writer, small files' by a work item. A
  change below that size does not count: sent early, a block goes out again for
  each change in it, and 50,000 of them took 28 seconds in place of 0.4.
- The disk's speed is its own count of sectors over the time it was busy, the
  best quarter second since the mount (`hammer2_dev_second()`). The kernel's
  estimate begins at 100 MB/s and held a fast disk to that.
- A write to a file waits, for a second at the most, while a commit takes what
  that file has grown by. The commit takes the file once more if it has grown
  meanwhile, and a program as fast as the disk had it do so six times.
- Writeback that has put small files' blocks into the device's page cache sends
  them on, a MiB at a time in the room every write has
  (`hammer2_dev_write_ahead()`). The device keeps their places in a queue of
  fixed size; what finds it full waits for the commit that names it. This one
  holds without a program that saves too, from 4 MiB on, and there for the
  commit's own tasks and for blocks that commit has named: sent by its last
  step alone, 46 of the 170 ms of a sync after 80,000 new files were a wait
  for a disk that had been idle until then.
- The files of a group too big for one batch are written ahead of its commit
  (`hammer2_sync_files()`), and a round a writer asked for leaves a small group
  with a far grown file to the syncer's own (`hammer2_sync_leave()`).

Without a program that saves none of the others is in force. Stores through a mapping
are counted and never held.

`script/commit-group.sh` reads the media after a file was cut to nothing,
written longer and renamed beside another file's `fsync`; its control leaves the
grown part to the flusher and loses it. Its step `waiter` reads that a file
grows on beside a sync that is held. Its step `twin` writes a file back
without saving it and saves a second one with the same bytes, which shares the
first one's blocks: a commit that leaves those blocks to the file that stored
them names on the media what is not there.

## Which code checks a block

The kernel's `xxh64()` takes 8 bytes at a time into each of four lanes.
`hammer2_xxh64_pick()` times a form that keeps the four lanes in one
vector register against it when the module loads, on 64 KiB and eight
times over, and takes the vector form where every sum agrees and it is
the faster. Without AVX-512 the eight blocks are taken as two fours in the
registers of AVX2 on the same terms, and a block alone has the kernel's
form, as has every block in a context that may not use the registers. A `HAMMER2_LOCKDEBUG` build computes every
sum both ways and warns at a difference. The eight blocks at a time are
those of a read window and those of a big folio on its way out, whose sums
are made before the first of them is sent; fewer than five are taken one by
one.

A device buffer remembers the check codes that passed over it, one for each
16 KiB, so an index block that has not changed is not summed again when its
chain is made again. A change clears the marks of the quarters it covers and
no others. The volume header's code covers 64 KiB of which a commit changes
two ends of 4 KiB: the CRC of the 56 KiB between them is kept and joined to
the ends', and is made again when the rows in it change.

## Whether a block is worth compressing

DragonFly tries every block until eight have failed, and one in eight from
then on. A try that fails is dear where the bytes are not quite random: half
the block's size is written out before there is no room left. The port
compresses 4 KiB of the block first, four pieces of 1 KiB, and tries the
whole where they lose a quarter (`hammer2_compress_probe()`). Of the blocks
LZ4 halves, about one in a hundred fails the sample and is stored whole,
which any reader of the format takes. A block that follows one that
compressed is tried without the sample.

## When a block is compressed again

What is stored is a power of two, so a block LZ4 leaves a little above one
takes nearly twice its size. Such a block, within a fifth of the next step
down, is tried a second time by the kernel's LZ4 HC at level 4, which writes
the same format. It takes several times the work, so it runs where nobody
waits: in the flusher's round for old data, and in the syncer's own round when
no program asked for one. The syncer's round starts with the files' data, by
the kernel's `writeback_inodes_sb()`, and commits after it, so an `fsync(2)`
beside it waits for a commit and not for the second try. A writer that asks for
room ends the second tries of the round. An `fsync(2)`, a `sync(2)` and a
writer held back over the dirty limit do not start it. One that arrives while
such a round runs waits for the blocks the round has taken, second try
included, and a `sync(2)` beside the syncer's round cannot be told from it by
the kernel's writeback, so its blocks may get the second try as well.

## How a save compresses a block it has saved before

A program that saves its log a little at a time had the log's last block
compressed whole at each save, two thirds of the program's work for one. The
LZ4 form of such a block is kept with a copy of the bytes it stands for, for
eight blocks at the most. The next save compares the bytes ahead of its first
change with the copy, keeps the LZ4 sequences up to there and compresses the
rest behind them, with the 2 KiB ahead of it as dictionary
(`hammer2_compress_join()`). In a file's first block the page cache does not say
which part changed, and the first difference from the copy is looked for, from
where the last search ended. The result is one plain LZ4 block. What was kept
is trusted by that comparison alone, so nothing has to drop it when a file
changes or goes. A save that changes a block's last 4 KiB compresses it
whole, so a finished block takes no more room than it would have.

## Blocks compressed side by side

A writeback gathers up to eight blocks, and they are compressed ahead of
their writes by the caller and up to seven helpers on the reading queue
(`hammer2_compress_begin()`). Upstream's strategy threads give it the same:
each takes a block of its own. A helper that has not begun by the time no
block is left is taken back, so a writeback that frees memory waits for no
worker to be found. In a long writeback the helpers begin on the next eight
blocks while the last eight are written, since one task places and writes
them in the file's order (`hammer2_write_pipe()`): 256 MiB of programs
reached the disk in 80 ms and not 95 with LZ4, in 1.26 s and not 1.71 with
zlib. The bytes hold still meanwhile, since a regular file's
mapping asks for stable pages under writeback.

## The shape of the inode index

New inode numbers rise, and a full block divided in the middle would leave
each one half empty behind them, so a run of new numbers is given an
indirect block of its own, for 128 of them, while its parent has a slot for
one (`HAMMER2_INSERT_RUN`). A lookup reads a file's number from the
directory entry in the parent's table and makes no chain for the entry
(`HAMMER2_LOOKUP_NODIRENT`).

A file's own index blocks are DragonFly's 16 KiB. A save writes the whole
block to change one entry of it, so 4 KiB and 8 KiB were both built. They
wrote 19 and 15 percent less for a small `fsync(2)`, and both were taken
out: a cold read of 4 KiB cost its caller 11 and 9 percent more
instructions, and the `fsync(2)` itself 6 and 3.6 percent more.

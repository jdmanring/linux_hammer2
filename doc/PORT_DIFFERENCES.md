# What this port changed, file by file

For whoever edits a file that came from DragonFly, or reviews one. Open the
page at the heading of the file. Where a file came from is in
[README.status.md](README.status.md#what-is-in-the-tree); this page says what
is different in it and why.

Every change in a carried file is marked in the source: `XXX` where it is a
compromise, `/* Linux */` where the line exists for Linux alone. `grep -n XXX`
on the file finds the lines, and the number of them is in
[README.status.md](README.status.md#how-many-places-differ-from-the-original).
A name in `doc/upstream/` means that DragonFly has the same fault and a report
or a patch is ready.

"The cluster note" is
[CLUSTER_PROTOCOL_DESIGN.md](CLUSTER_PROTOCOL_DESIGN.md), "the lease note"
[LEASE_PROTOCOL_DESIGN.md](LEASE_PROTOCOL_DESIGN.md) and "the sync note"
[SYNC_DESIGN.md](SYNC_DESIGN.md). Other words are in
[GLOSSARY.md](GLOSSARY.md). A name after "debug build" exists only with
`HAMMER2_LOCKDEBUG`, for the tests.

## `hammer2.h`

DragonFly's, in the FreeBSD port's shape, with the types that face the
operating system rewritten.

What was added for one computer:

- **`fsync` commits together.** The PFS holds the commit's lock, its ticket
  counter and the last ticket that is covered.
- **The block cache** counts the dios (`hammer2_io_t`) whose block is in the
  port's own buffer and not in the page cache.
- **The rename XOP** has `tip_inum`, the number of the inode a rename
  replaces.
- **The order of XOPs on one inode** ([README.porting.md](README.porting.md),
  "A key the masters disagree on"): `xop_sem` on `struct hammer2_inode`, the
  `ordered` field of `struct hammer2_xop_desc`, the held set on `struct
  hammer2_xop_head`, and the descriptor of the ordered flush. `order_ip` is
  the target an unlink holds beside its operands, with
  `HAMMER2_XOP_ORDERHOLD`, `hammer2_xop_order_release()`,
  `hammer2_xop_rerun_begin()` and `hammer2_xop_rerun_end()`.
- **The device's bdi** is on `hammer2_dev`, and every PFS mounted from the
  device shares it. `struct hammer2_bdiuse`, one for each cluster slot of
  `hammer2_pfs`, lists the mounted PFSs that are mastered on the device.
- **A count of volume steps that failed** is on `hammer2_dev`. The lease's
  commit reads it.
- **Saves beside other programs:** `hammer2_dev`, the PFS and the inode hold
  what `hammer2_save_wait()` counts by, and `hammer2_dev` the queue of data
  blocks to send ahead of a commit.

What was added for a cluster:

- **The message core:** `kdmsg_iocom_t` and its zone are back on
  `hammer2_dev`.
- **Errors:** DragonFly's two quorum codes are back with their errnos, and
  `HAMMER2_ERROR_ENOTCONN` is new. It is a quorum that lacks a master
  (decision C of the cluster note).
- **The synchronization thread** carries the cut of its previous snapshot, the
  inodes to scan again and the pass that noted each, a snapshot that an
  unmount kept it from deleting, the last verified snapshot's root blockset
  and root fields for the idle test, and whether its target snapshot stands.
  The snapshot and delete helpers that it calls are declared beside the ioctl
  entry, `hammer2_sync_walks` beside `hammer2_sync_snapshot`.
- **The peer's spans:** `struct hammer2_span`, with `spanq` and `nspans` on
  `hammer2_dev`, one entry for each open `PROTO_2` span. It has the cluster
  id, the PFS name and the registration marks. A spin lock covers the table,
  because the registration work reads it beside the reader thread.
- **The connection device's pointer** is on `hammer2_dev`.
- **`hammer2_chain_alloc()`** is declared, as in DragonFly. The FreeBSD port
  made it static.
- **An attempt to make a link** waits on `hammer2_dev`: its pointer, the spin
  lock and mutex over it, and the delayed work that runs it.
  `hammer2_cluster_reconnect()` returns an errno and takes the TLS inputs.
  `hammer2_link_devinit()` and the two TLS module parameters are declared.
- **What a link proved** is a record on `hammer2_dev`, with a second one that
  waits for the swap of the descriptor. `hammer2_link_binds()` and
  `hammer2_link_binds_key()` read it.
- **Skipping unchanged subtrees** (lever 2): the threshold in the scanall XOP,
  the lookup and next that skip, their count of ranges and
  `hammer2_sync_prune`. `struct hammer2_snapgen`, which the snapshot fills for
  the pass, with its refusal bits. The latch on the device that a failed flush
  sets. `pfs_attach[]` beside `pfs_hmps[]`, the number of each attachment; and
  the generation a thread adopted last, with the two attachments it was adopted
  under.
- **The lease:** the grant, the promise, the client and the election are
  declared, with a flag on the PFS that keeps one election at a time. The PFS
  holds the holder's renewal clock, the key serial on which a member last
  granted a term, the thread's cursor on the PFS's error sequence, and the
  rollback's request, slot, answer and verdict; the thread holds its rollback
  flag and cut. `hammer2_fsync_commit()`, `hammer2_lease_p3_answer()`,
  `hammer2_pfs_raise_tid_cut()`, `hammer2_lease_source_rec()` and
  `hammer2_lease_reregister()` are declared.
- **Debug build:** `xop_reruns`, `xop_withdrawn`, `order_check`,
  `pfsalloc_hold_ms`, `pfsalloc_walk_hold_ms`, `sync_veto_hook`,
  `hammer2_sync_lease_live`, `lease_renew_hold_ms`, `hammer2_lease_fail_at()`
  and `HAMMER2_LEASE_FAIL_AT()`, which is empty in an ordinary build.

## `hammer2_admin.c`

The FreeBSD port's. The twelve `hammer2_thr_*` functions are DragonFly's.

- **A key that no quorum holds is skipped** in `hammer2_xop_collect()`, as in
  DragonFly. The port had made it `EIO`, and a directory listing through a
  cluster stopped at an entry that a slave had left over.
- **A key the masters disagree on fails** (`EDEADLK`, which becomes `EIO`),
  where DragonFly passes over it. A disputed block that is passed over reads
  as zeros, and a partial write into it would put those zeros on both masters
  (decision C of the cluster note). Its line in the log is limited in rate.
- **An element that ran, fed something and has nothing left is at its end.**
  An XOP of one chain (the strategy read, `nresolve`, the lookup by inode
  number, `bmap`) sends no end after its chain, and failed `EINPROGRESS` after
  a skip. An element that fed nothing is still in progress.
- **The elements to run are read once,** in `hammer2_xop_start_except()`,
  under the cluster's spin and before any of them runs. A strategy XOP holds
  no inode lock, and the end of a write asks which element is last. No element
  past the allocated FIFOs is run.
- **XOPs run on the caller,** not on DragonFly's pool of workers.
  `hammer2_xop_start_except()` chooses the elements, and `hammer2_xop_start()`
  calls it with -1, as DragonFly's does.
- **The ports' list of XOPs that wait for one another on an inode is gone.**
  DragonFly has none for an inode of one element, and the order below does the
  work here.
- **XOPs that change a tree have an order.** `H2XOPDESCRIPTOR_ORDERED()` marks
  them. `hammer2_xop_start_except()` takes `xop_sem` for writing on every
  inode such an XOP names, in the order of their addresses, and on `order_ip`.
  It lets go after the elements have run, or the caller does under
  `HAMMER2_XOP_ORDERHOLD`; the retire warns about one that is still held. The
  flush of an inode that is not the PFS root has a second, ordered descriptor.
  `hammer2_xop_rerun_begin()` finds an inode by its number and takes the
  reading side of its order, for a lookup that runs again.
- **A FIFO that grows, grows for every element,** since the size belongs to
  the XOP: a FIFO left at the old size was written past its end. The entries
  in it move to where the new mask reads them.
- **The three sleeps of the thread functions** are marked, as are the start of
  a thread, which can fail, and the join, which waits for the task to exit.
- **`hammer2_thr_wait_neg()` has a limit,** as `hammer2_thr_wait()` has. The
  unmount waits there for a frozen thread, and one that faulted never answers.
- **A slot on another host** goes to `hammer2_remote_xop()`.
- **On a lease replica** an operation of a program runs on the holder's
  element alone, and the PFS sync's chain sync and its two inode flushes run
  on the local ones alone. When they ran on all, the chain sync failed at the
  holder's proxy at every snapshot.
- **The transaction id of a change is drawn once,** where the operation
  starts.
- **The one element of a PFS in no cluster** is read without the cluster's
  lock.
- **The XOP zone** is the shim's.
- **Debug build:** `xop_gap_ms`, `xop_gap_desc`, `xop_order_off`,
  `xop_withdrawn` and `xop_reruns`.

## `hammer2_freemap.c`

The FreeBSD port's.

- **A failed read of a freemap leaf is handled.** Such a leaf comes back with
  an error and no data. The two allocation sites and the recovery pass test
  for that before they read through it, and the recovery pass tests the
  freemap's chain itself.
- **The three `hammer2_chain_modify()` calls of the allocation read their
  error again,** as DragonFly's do; the FreeBSD port had dropped it. When a
  modify cannot get a new block, its chain has no data, and the allocator
  zeroed the new leaf through NULL.
- **The recovery pass handles a leaf that cannot be made or changed.**
  DragonFly has "XXX handle error" there.
- **`hammer2_freemap_adjust()`** returns its error. A lookup that failed makes
  no new leaf. An entry with no block is passed over, where DragonFly asserts.
  A mark is placed by the 32 blocks an element holds; DragonFly's mask covers
  16. The linear offset goes back where a marked block lies at or past it.
- **The two `bmdata[]` pointers** are made only inside the array. UBSAN caught
  them one past either end.
- **A data block behind a free one** takes the first free place of its
  segment. Upstream gives it the place that it has in the file, wherever that is
  free. Once one chunk of a file began inside a segment, every later chunk was
  split over two, its end ahead of its beginning: 512 MiB behind two other
  files lay in 256 pieces, and lie in 2 now.
- **Segments** are this port's. A thread takes 4 MiB of one block type out of
  the freemap at a time (`hammer2_ahead_take()`) and allocates from a copy of
  its bitmap in memory. Neither the freemap nor the free count of the volume
  header then changes for each block. An unmount, a remount to read-only and a
  bulkfree give back what is left. After a crash it stays allocated until a
  bulkfree, on any system.
- **After `hpanic()`** the function returns.
- **Debug build:** `fail_alloc_after` refuses an allocation, and a refusal
  prints what it saw.

## `hammer2_xops.c`

The FreeBSD port's.

- **A scan that stops at its limit** reports the key it reached.
- **A readdir stops one entry before its FIFO is full,** with the key where
  the next one goes on. The backend runs in the caller's thread, and a scan to
  the end made every `getdents(2)` walk the whole directory.
- **The sync of an inode keeps a PFS root's own type, subtype and ids.** The
  carried line copied the master's identity over a slave's root.
- **A rename removes a chain whose name could not be read only if it is the
  entry of the inode it replaces.** The test for a name takes such a chain as
  a match, and it may be another file's.
- **Locks:** the level at which the detached create locks the inode's chain,
  and the subclass of the entry a rename holds detached.
- **`hammer2_xop_seek()`** is this port's: the walk of a file's block
  references behind `SEEK_DATA`, `SEEK_HOLE` and FIEMAP on a cluster of local
  elements. Each MASTER and the SUPROOT walks into its own slot. It makes no
  chain for a block on the disk and stops at the answer. With one voting
  element a search for a hole steps over an indirect block whose `leaf_count`
  fills its range, when that chain is unchanged and has no child in memory.
- **A search for a name** begins at the index block where the last lookup in
  the directory ended (`hammer2_xop_name_parent()`), and reads an inode's
  number from the entry in its table with no chain made for it
  (`hammer2_xop_name_inum()`).
- **The bodies of the insert and the removal of an inode** are functions of
  their own (`hammer2_inode_insert_chain()`, `hammer2_inode_destroy_chain()`),
  for a sync that calls them without an XOP.
- **Scanall** hands lever 2's threshold to its lookup and next. Zero is the
  carried scan.
- **Debug build:** `scan_fail_elm` ends one element's scan with `EIO`.

## `hammer2_ioctl.c`

The FreeBSD port's, with Linux's copies in and out and its read-only test. The
seek ioctls and GEOM are gone, and an unknown command answers `ENOTTY`, not
`EOPNOTSUPP`.

A PFS made, listed or deleted:

- **`pfs-create` takes the five types an element of a cluster can have.** The
  BSD ports refuse all but MASTER, having no synchronization thread, and
  DragonFly tests nothing. A subtype past AUTOSNAP is refused.
- **It holds `hammer2_mntlk`** from its name lookup to the end of its
  transaction. An unmount could otherwise free the PFS that
  `hammer2_pfsalloc()` joins, and two creates of one name could both find it
  free. No other tree takes a lock (`doc/upstream/README-provenance.md`).
- **It refuses a name whose lookup failed,** other than by not finding it,
  since it walks the hash range by key alone.
- **Its error passes through `hammer2_error_to_errno()`.** A full volume
  reached the program as `EPIPE`.
- **The create and the snapshot read their new root back** after its flush,
  and fail when there is nothing to read.
- **The PFS lookup releases a chain that carries an error,** and returns the
  error. DragonFly leaves it locked and says that the name is absent. The
  listing answers the error a PFS was read with, where DragonFly answers
  `ENOENT`.
- **A name that ends in `.h2sync-src` or `.h2sync-peer`** belongs to the
  synchronization pass. A user cannot make or snapshot one. A delete asked for
  a stale one keeps a PFS whose root is not a snapshot.
- **A delete by name refuses, with `EBUSY`, a PFS that a pass reads as its
  source.** DragonFly frees it under the pass.

A snapshot:

- **The thread can call the snapshot and the delete.** The snapshot can then
  take a named element, where DragonFly always takes element 0; it carries the
  source root's own fields, not a new PFS's defaults, and flushes the PFS
  instead of calling `hammer2_sync()`, so no mount is needed. The delete can
  free a PFS left with no element, under a caller that holds the mount lock.
  An unmount deletes a snapshot of the thread's.
- **A PFS can be found by its name on a device,** for the delete and to see
  whether a target snapshot stands. A create would walk to an unused key and
  make a second PFS of the name.
- **The ioctl syncs before it takes `bulklk`.** The port's sync takes
  `s_umount`; a remount holds that while it takes the mount lock, and the
  server holds the mount lock while it takes `bulklk`.
- **The new PFS is registered after the transaction and `bulklk` are
  released,** and takes the mount lock unless the caller holds it. That is the
  order of the mount's scan. DragonFly registers inside both and deadlocks
  against an unmount.
- **It fails where its new root cannot be changed or its source root not
  read.** DragonFly asserts the one and reads the other. A device sync between
  the two steps can leave either without data. The failed snapshot's root
  stays on the disk with type NONE and no ids, and is registered nowhere until
  a remount.
- **On a connection device** only the pass's own snapshot is sent to the
  master. Any other is refused `EOPNOTSUPP`, since such a device has none of
  the locks.
- **For lever 2** it reads the device's flush generation twice at the cut,
  with the four reasons to refuse, and gives them to a caller that passes a
  `struct hammer2_snapgen`. For an element on another host they come from the
  master's reply.

Other commands:

- **`hammer2_ioctl_nameless()`** is new. It removes, after a bulkfree scan,
  the files that a crash left with no name.
- **Growfs** clears the header copies it grows over through the device's page
  cache, since the block cache refuses an offset past the volume's end. It
  leaves `total_size` 0 on a version 1 volume, which would not mount again
  with it, as DragonFly does since 24a9bebad. It answers the error of the sync
  it ends with.
- **The inode-set ioctl refuses an unknown check or compression method** with
  `EINVAL`. DragonFly stores it, and a later write calls `hpanic()` for it.
- **Every command that writes refuses a device in error** with `EIO`.
  `REMOTE_ADD`, `_DEL`, `_REP`, the PFS create and growfs answered success for
  a change that no volume header would carry. The BSD ports panic in that
  state.
- **The volume lists** copied as many bytes as the destination has from a
  string of its own length. KASAN caught 64 bytes read of 9.

The commands of a cluster:

- **`hammer2_ioctl_recluster()`** is DragonFly's without the `VFS_ROOT()` pin,
  which the open file gives already. It returns the link's error, where
  DragonFly returns 0, and passes the TLS inputs on.
- **The six remote ioctls are DragonFly's.** `REMOTE_SCAN`, `_ADD` and `_DEL`
  keep the `copyinfo[]` rows through `hammer2_volconf_update()`, with the
  strings ended and the type and flags checked. `REMOTE_REP` and `SOCKET_SET`
  do nothing and `SOCKET_GET` answers `EOPNOTSUPP`, as there.
- **They act on the first slot whose device is a block device,** and so does
  `RECLUSTER`. With a master on another host the focus is a proxy.
- **Copyid 0 is an empty row and 255 the local disk.** `_ADD` and `_DEL`
  refuse both with `EINVAL`, and the add picks none past 254; DragonFly stores
  a row at either. `_DEL` of an empty row answers `ENOENT` and `_REP` on a
  read-only device `EROFS`. `_SCAN` finds the next row under the volume data
  lock, which DragonFly has let go by then.
- **Debug build:** hooks that make one of lever 2's reasons to refuse fire
  alone, and lines under debug bit 0x8000: the flush generation at three
  points, and whether the slot that was copied is the root of the last flush.

## `hammer2_bulkfree.c`

The FreeBSD port's, with `printf` and `tsleep` from the shim.

- **The scan notes the inodes with a link count of 0** that it reads, and the
  ioctl removes them.
- **It asks for the index blocks and the inodes ahead** of its lookups.
- **The last shift of each element in the bigmask scan is skipped.** Its value
  is never read, and UBSAN reports a shift by 64. DragonFly and FreeBSD have
  the same line.

## `hammer2_chain.c`

The FreeBSD port's.

What was wrong in the carried code:

- **A new indirect block fits under its parent.** `ncount` is kept below
  `2^(parent keybits - 1)`, which puts the block one radix level under its
  parent. A parent of 32 keys was asked for a child of 128 whose range is its
  own, so the split made no room, and a pass did it 4188 times for each key.
  Making the block narrower afterwards was tried and taken back: each create
  then added a level.
- **An indirect block that cannot be made** leaves the caller's chain alone.
- **The spin of a reptrack** is released before its chain is dropped. The port
  never let go of it.
- **`hammer2_chain_dirent_test()` takes a chain whose read failed as the name
  searched for,** and the caller gets the error. DragonFly compares the name
  through NULL. Reading it as another name would let a create make a second
  entry.
- **A new PFS root gets the chain's PFS flag** as well as the one of its block
  reference. DragonFly sets it only when a chain is read from the disk, so a
  sync of a new PFS or snapshot left out the volume header.
- **`hammer2_chain_setmodified()` counts a chain once.** DragonFly tests,
  counts and then sets, and counted the volume's chain twice when a flush met
  an allocation. The count was above zero at the last unmount.
- **The last drop of a chain with no parent** releases no parent's spin, as in
  DragonFly since fde6d850e.
- **A loaded chain's data pointer is stored with release and read with
  acquire.** A second holder of the shared lock takes the pointer as leave to
  use the block, and has to see the check's verdict first.
- **A block that failed its check is not changed** by
  `hammer2_chain_modify()`. DragonFly copies it and gives the copy a check
  code that fits the damage. One damaged index block then lost 38 of 200
  files, and `fsck_hammer2`, which had named the block before, called the
  volume sound.
- **A block that was read again is checked again.** A chain outlives its block
  in the page cache. The block cache draws a number, `birth`, for each folio
  it takes in, and a chain keeps the one it was tested with
  (`hammer2_chain_tested()`). `hammer2_chain_load_data()` clears `TESTEDGOOD`
  where they differ. DragonFly does it by `B_IOISSUED`; the FreeBSD port left
  that out, and so did this one before 1.0.193.

What makes it faster:

- **`hammer2_chain_resize()`** gives a data block its new size in one
  allocation. DragonFly takes a block of the old size first and copies the old
  data into it.
- **A directory's index blocks stay in memory** past their last use, on a list
  that memory pressure empties (`hammer2_chain_keepable()`). DragonFly kept
  every chain but data until 2023.
- **A table is searched** where the key would lie, and then by halves.
- **`hammer2_chain_ahead()`** asks the disk for the index blocks that a
  listing or a bulkfree comes to next.
- **A split, a merge or a collapse moves a table's entries in runs,** each up
  to the next entry that has a chain in memory (`hammer2_base_squeeze()`,
  `hammer2_base_insert_run()`, `hammer2_base_delete_run()`,
  `hammer2_chain_move_run()`). DragonFly makes a chain for each entry to copy
  its 128 bytes.
- **A new chain's data is read after its insert,** so an insert that loses a
  race costs no read.
- **A table that takes the address of a data block** tells the block's folio
  so (`hammer2_io_setnow()`).

For a cluster:

- **`hammer2_chain_alloc()`** is public, as in DragonFly. A chain on a
  connection device holds a reference on the device.
- **Lever 2's skip:** the lookup's body is `hammer2_chain_lookup_core()` with
  a threshold, which is zero for `hammer2_chain_lookup()` and
  `hammer2_chain_next()`. Through `hammer2_chain_lookup_prune()` and
  `hammer2_chain_next_prune()` an indirect block below the threshold is locked
  without its data, returned as one record of its range, and counted in
  `hammer2_prune_ranges`.

For Linux, and to find faults:

- **Lockdep** is told the class of each chain lock where it is made, the level
  at which a chain is placed under its parent, the level below for children
  that an indirect block takes over, and that a new block's first lock is no
  order. The core of an emptied block is taken after its parent's in
  `hammer2_chain_repchange()`, with a subclass: everybody else takes the
  child's first, and nothing can stand under an emptied block.
- **The last drop of a chain** names a caller that still holds its lock, or a
  lock left behind by a task that has let go of the chain.
- **An insert that collides** prints the chain it met. The carried assert
  throws that away.
- **After each `hpanic()`** there is a way out. The recursive lock has
  NetBSD's answer, and `pause` and `__diagused` come from the shim.
- **Debug build:** a list of every chain, printed at the unload.

## `hammer2_flush.c`

The FreeBSD port's. The device flush and the write of the volume header are
this port's.

What stops a commit:

- **A failed cache flush ahead of the header** leaves the header out, and the
  device is marked (`hammer2_dev_flush_failed()`). The header's write reads
  the device's error bit.
- **A change that cannot be written because its block does not read or fails
  its check** puts the device in error (`hammer2_dev_unread()`), and no header
  follows. DragonFly drops that error in `hammer2_vfs_sync_pmp()` and commits
  the rest. The two halves of a rename are in different inodes: of 40 files
  moved into a directory with an unreadable index block, 14 had neither name
  after the next mount.
- **An inode with no room (`ENOSPC`)** holds the header back for that sync
  alone (`pmp->sync_short`), and the next sync takes it with the rest.
  DragonFly commits the rest: with one allocation refused and the power cut
  after it, 40 of 40 files just moved were in neither directory. A snapshot
  and a bulkfree scan whose sync ended so are refused `ENOSPC`. The scan reads
  the last header written, and two scans freed blocks that only memory reached
  yet.
- **A PFS's root goes into its parent whole or not at all**
  (`hammer2_flush_core()`). With one index block refused and the next one not,
  the header committed one half.

What a chain that is torn down does:

- **`hammer2_flush_scrap()` takes it out of the flush** when it, or its
  parent, cannot be read. Nothing names its block any more. DragonFly refuses
  it like a live one, and `hammer2_chain_lastdrop()` flushes the parent again
  without end: one unreadable index block over changes of a removed file kept
  a `sync` or an unmount from returning.

The rest:

- **`pfs_iroot_blocksets`** moves only with the sync's own flush of the root,
  not with an `fsync(2)` of it.
- **The volume header** goes out through `hammer2_volhdr_start()` and
  `hammer2_volhdr_end()`. Where this mount wrote the header in that place
  before, only its two ends are written. A volume with room for one header
  gets it whole.
- **Lever 2** reads two things from here: the latch that a failed flush sets
  and only a mount of the device clears, and the `mirror_tid` that a parent
  gets with each child flushed into it. A volume step that ends in an error is
  counted for the lease's commit.
- **A child with nothing below it** is flushed while its parent stays locked,
  and a flush that comes back to its parent tries the parent's lock before it
  lets the child go.
- **The flush of an inode's chain** says that its block goes with this commit
  (`hammer2_io_named()`).
- **The three `hpanic()` sites** record their error.

## `hammer2_cluster.c`

The FreeBSD port's, with DragonFly's `hammer2_cluster_check()`. The port had
kept the first pass and the end of the third and dropped the quorum between
them, and it asserted that no slot past the first was used. The three passes,
the count of masters, the three early returns (`EINPROGRESS`, `ESRCH`,
`EDEADLK`) and the fourth pass are DragonFly's again. Errors have this port's
sign. Nothing in the file touches the operating system.

- **A quorum that still waits for a master** is `EINPROGRESS`, as in
  DragonFly. The port had `EAGAIN`, which the synchronization thread reads as
  a request to start again.
- **A master whose element timed out or lost its link counts as unreachable,**
  not as one that agrees on the end of a scan. A missing master gives
  `ENOTCONN` (decision C of the cluster note).
- **A key that some masters hold and others do not,** with a quorum on neither
  side, is a disagreement (`EDEADLK`), not a missing key (`ESRCH`). A master
  that ended on an error of its own has that error returned.

## `hammer2_synchro.c`

DragonFly's, carried. A pass copies a master to a slave; the sync note has its
design.

The snapshot pass, `sync_snapshot=1`, the default:

- **The source is a snapshot of the master,** read by the carried XOPs over an
  inode of the snapshot's PFS. No element is left out, since the slave is no
  element of that inode. The slave is found by the inode's number, and its
  chain stays pinned while the inode waits. The pass takes the snapshot and
  deletes it. It shares its body with DragonFly's live pass.
- **What the slave has and the snapshot lacks** is removed only if it is older
  than the cut of the pass before. A chain or an inode of the slave that is
  newer than the snapshot's is kept, since programs can write between the two.
  The kept key puts its inode on the list for the next pass and holds back no
  stamp.
- **A copy that failed** holds back every stamp for the rest of the pass, and
  the next pass reaches the key again. DragonFly throws the count away. The
  pass ends after one round of its waiting list, because scanning unstamped
  directories again would put them off for ever (4492 scans in one run).
- **A source that cannot be read** makes a pass that cannot verify.
- **The idle test** compares the master root's flushed blockset, and the root
  fields a pass copies, with those of the last verified snapshot. A quiet
  master costs no snapshot. While the two roots' ids still differ, the live
  pass runs once.
- **Verify rounds:** the pass runs again against the same snapshot, up to
  three times. It is verified when a round changes nothing, fails nothing and
  keeps nothing that the snapshot lacks. A round that kept such a key ends as
  `newer`, and a later snapshot settles it.
- **The target snapshot** is the slave as it was before the first pass after a
  verified one. It is deleted when a pass verifies, and kept over a failed
  pass, a crash and an unmount.
- **The list of inodes to scan again** is read by the next pass, whether or
  not the ids agree, and not by the pass that wrote it. A flush raises a
  parent's id to its newest child's, so a slave's inode could have the
  master's id with a kept block still under it.
- **A pass that finds a target snapshot from an unfinished pass** compares
  every inode, since the restarted thread has lost its list.

Faults of the carried code that are fixed here:

- **`hammer2_sync_replace()` gives a changed block the master's size.**
  DragonFly's line gave it the slave's old one, and read past the end of a
  shorter master's block (KASAN; `doc/upstream/`).
- **The insert and the destroy helpers return their failure.**
- **`hammer2_sync_insert()` refuses a block under an inode whose data is
  embedded,** with `EIO` and a line in the log. The carried create would take
  the embedded bytes for block references. It happens when the master's file
  grew between two scans, and a master on another host could send one on
  purpose.
- **The end of a pass flushes the slave,** always. The copied chains have no
  inode on the sync's queue. The flush marks the path above every inode the
  pass put off, inside its own transaction, since the sync of a mounted PFS
  clears those marks: 22201 copied chains were dropped unwritten at an
  unmount, and 42280 when the marking ran outside the transaction. A chain
  that the flush leaves changed fails the pass. The flush refreshes the
  element's blockset slot, which a snapshot copies.
- **A root scan that fails empties the waiting list.** The carried loop leaves
  it to the next pass, by which time the pass has deleted the snapshot's PFS,
  and the next pass used an inode of it.
- **The scan's parent can be deleted while a helper has it unlocked,** when
  the flusher folds an index block into its parent. The scan, the insert and
  the destroy test for that and end the scan as failed. It had faulted in
  `hammer2_chain_repparent()`.
- **A stamp that found no element or failed,** and a slave root chain that the
  scan did not find, count as failures.

Less work for a pass, `sync_walks=1`, the default (the sync note, "The walks a
one-file pass repeats"):

- **After the waiting list** the root is stamped alone, when its scan reached
  the end of both sides, or scanned from where the limit stopped it. DragonFly
  scans the whole root again. The list carries the scan's end, the key to go
  on from and the count of kept keys. A pass that compares every inode puts
  off each root key once.
- **A verify round after the first** compares only the root keys that the
  round before it changed or put off. This needs a master on another host that
  was registered at the start of the pass and has not left since. If one left
  meanwhile, the pass ends as `detached`.

Skipping unchanged subtrees, under `sync_prune` or on a lease replica (the
sync note, "Skipping unchanged subtrees"):

- **The source's snapshot fills a `struct hammer2_snapgen`.** The thread
  adopts it when the pass verified, no reason to refuse stood, and both slots
  are still the attachments they were. It drops the one it had when either
  slot was attached again.
- **An eligible pass sets the threshold** to the last verified generation. The
  merge steps the slave's cursor over a skipped range in one lookup, and fails
  the scan if a chain of the slave overlaps its edge.

On a lease replica:

- **The live pass is refused** (`hammer2_sync_pass_live()`), because its
  source writes all the time.
- **A pass that kept a key the snapshot lacks** is not verified.
- **A verified pass commits the replica's own device** through
  `hammer2_fsync_commit()`, since a pass's flush writes no volume header. It
  reads the PFS's errors with a cursor of its own, because the PFS sync
  returns none.
- **A promotion's rollback** is `hammer2_sync_pass_p3()`. It runs the pass
  from the target snapshot, keeps nothing newer, compares the inodes changed
  at or past the recorded cut, and answers the election. A pass that is
  running ends at its round when a rollback is asked for. A verdict that
  counts deletes the target before the level is recorded.
- **A source on another host** raises the PFS's next inode number to the
  snapshot's `pfs_inum`.
- **A former holder** asks its source for its record before the idle test
  (LEASEREC), and runs no pass until a later holder answers. Then it promises
  that term and runs its first round as a rollback, from the cut in its own
  record.

Other hosts, Linux, and the log:

- **A master on another host** is read live where no snapshot can be had. A
  pass on a device that is mounted read-only refuses, with a line.
- **`tsleep_word()`, `hmalloc()`, and `hammer2_chain_next()` without
  `key_beg`** as in the FreeBSD port. Four prints are changed because Linux
  has no `%jx`.
- **Under debug bit 0x8000** the log has every kept key with both ids, the
  snapshot's `begin` and `end`, the times of the root scan, and the lines
  `syncsnap: prune`, `syncsnap: ranges` and `filekeys`. The `destroy rec` line
  also prints under 0x4000.
- **Debug build:** `sync_interflush`, `sync_narrow_alter`, `sync_lease_live`,
  `sync_veto_hook`, a count of verified passes, and holds that make each of
  the cases above happen.

## `kern_dmsg.c`

DragonFly's `sys/kern/kern_dmsg.c`, the message core, carried whole.

- **`kdmsg_iocom_reconnect()` shuts the old descriptor down before it waits
  for the threads.** The reader leaves `fp_read()` only on data, the end or
  that shutdown, and the wait cannot be interrupted. DragonFly fixed the same
  in `bcbcc84a90` (bug 3434), inside the loop, since a second reconnect may
  come meanwhile. Here one work item is the only caller.
- **DragonFly's `7a91466016` (bug 3435)** is carried. The `LNK_CONN` state is
  published, and its reference dropped, under `msglk`; no `LNK_CONN` starts
  once the writer has set `EXITNOACC`; and a `DELETE` clears `conn_state` only
  while it is the callback's own. Without it a link that closed early left its
  state allocated.
- **`kdmsg_iocom_shutdown()`** lets go of the message lock around the shutdown
  of the socket.
- **`kdmsg_msg_alloc_open()`** makes a transaction only where the writer will
  still end it.
- **`kdmsg_state_cleanuptx()`** runs a deferred abort only after a state's
  first `CREATE`. After any later message the abort belongs to another thread
  and still runs.
- **On a connection whose peer announced `DMSG_SPAN_PROTO_2`** the reader
  checks both CRCs of every frame, and ends the connection on a mismatch. A
  frame of the HM2 space from a peer that announced nothing ends it too. A
  reconnect clears that flag.
- **The reconnect calls a hook at the swap of the descriptor,** with the old
  threads gone, the new ones not yet made and `msglk` held.
- **`kdmsg_msg_write_locked()`** is open to a caller that holds the lock
  already.
- **For Linux:** `kmalloc` and `kfree` are `hmalloc()` and `hfree()`, the
  `kdmsg_debug` sysctl is a module parameter, `ticks` is `getticks()`,
  `RB_ROOT` is `BSD_RB_ROOT`, and `%jx` is `%llx`.
- **A control build** (`HAMMER2_CLOSEWAIT`) waits in `hammer2_ctl_closewait()`
  before the writer takes a message.

## `hammer2_iocom.c`

DragonFly's, carried, with the node's name from `utsname` and
`hammer2_chain_next()` without `key_beg`.

Spans and the protocol of the cluster note:

- **`PROTO_2`** is announced in the kernel's own `LNK_CONN` and spans, and
  noted when the peer announces it. Such spans are let in beside `PROTO_1` and
  kept in a table for each device, which is emptied when the span or the
  connection ends. `hammer2_debug` 0x0100 prints it.
- **Frames of the HM2 space** go to `hammer2_remote.c`.
- **The server** is set up, closed to new requests and drained before the
  threads stop at a teardown or a reconnect. It opens again only when the new
  connection's peer announces `PROTO_2`, so that the old one cannot open it.
  It is freed after the reader is gone.
- **The callback that reads the peer's `LNK_CONN` is there before the reader
  starts.** DragonFly installs it afterwards, and a `LNK_CONN` that was in the
  socket already was never read.
- **Members on another host** are registered, and their keepalive runs, only
  after the kernel's own `LNK_CONN` is queued.
- **`hammer2_update_spans()`** steps past a chain that is no inode, does not
  read an inode whose read failed, and unlocks the inode when the super-root
  has no chain. DragonFly does none of the three.

Making a link:

- **`hammer2_cluster_reconnect()` queues the attempt** on the device. Its work
  item takes `hammer2_mntlk` by a try, stops the old link and runs DragonFly's
  body, now `hammer2_cluster_tail()`. The `cluster_fd=` mount option holds the
  lock already, and taking it again hung the mount. A teardown removes a
  waiting attempt first.
- **The TLS handshake** with a pre-shared key: refusals are tested before
  anything is torn down, the request goes to `tlshd` through the kernel's
  upcall, and its callback queues the work. An attempt that failed, timed out
  or was not admitted ends with a line that says so. A teardown cancels a
  waiting request. The records of a TLS link are read by `fp_read()` in
  `hammer2_os.h`.
- **What the link proved** is noted by the work item and installed at the
  swap. A span with a cluster id that is not proved stays out of the table.
  Only proved ids are announced, and a `VOLCONF` row is sent only for one. The
  connection, the row and the queue are chosen under one hold of `msglk`,
  which closes what DragonFly marks `XXX` there.
- **`hammer2_link_binds_key()`** says whether the link proved a cluster id by
  its key. The commands of the lease ask it.
- **A lease replica's renewal** comes as a `LNK_PING` with its record and goes
  to `hammer2_remote.c`. Any other ping is answered `NOSUPP`, as before.
- **Debug build:** `link_hold_ms` and `volconf_hold_ms`.

## `hammer2_ccms.c`

DragonFly's, carried, the state machine whole.

- **The lockdep annotations `LOCKENTER` and `LOCKEXIT`** are gone, and so is
  `int ccms_debug`, which nobody reads.
- **`panic()` is `hpanic()`** at four sites, which returns. The arms for a bad
  state in `ccms_thread_lock()` and `ccms_thread_lock_nonblock()` return after
  it, so that the spin is not released twice.
- **`ssleep()`** lets go of the CST's spin, which works because that spin is a
  `rw_semaphore` here. FreeBSD chose the same.
- **With `HAMMER2_CCMS_LOCKTEST`** two kernel threads take the lock, so that
  lockdep sees it. An ordinary build has none of it.

## `hammer2_inode.c`

The FreeBSD port's.

- **`hammer2_inode_create_normal()`** has the rule for the owner written
  against Linux's id mapping. A number that a file has already, in memory or
  on the disk, is refused without touching that file. DragonFly asserts that
  it cannot happen.
- **`hammer2_igetv()` is this port's,** on `iget5_locked()`. It reports and
  stores the atime under `HAMMER2_ATIME`, as the BSD ports do, and otherwise
  the mtime. A device node, a fifo or a socket gets `init_special_inode()`
  with its device number.
- **`hammer2_inode_get()` releases and takes again the holds of every element
  but the caller's.** The synchronization pass hands its slave chain over
  locked and not held, and releasing that hold spun for ever.
- **A pass that names its element does not wait for a held inode lock.** It
  gets no inode and leaves the key for the next pass. DragonFly waits there
  with its slave chain locked. Here a program's operation runs every element
  in its own thread and waited for that chain, a deadlock that lockdep does
  not see (`cluster-sync.sh` with `H2_LIVE_HOLD=1`). DragonFly's wait ends,
  because its program returns at the quorum.
- **`hammer2_inode_create_pfs()` returns the error of its two early ends:** a
  failed scan of the hash range, and a range with no free key. DragonFly
  returns nothing, which the PFS create read through and the snapshot took for
  success.
- **The order of XOPs:** `hammer2_xop_order_init()` for each new inode,
  `hammer2_inode_chain_flush()` with the ordered descriptor for every inode
  but the root, and `hammer2_inode_order_check()`, which the debug build calls
  from `hammer2_chain_modify()`. `hammer2_checkpath()` runs a step again on
  `EDEADLK`, under the ancestor's order.
- **`hammer2_inode_repoint_deleted()`** points an inode at the chain that a
  pass inserted, when the one it holds is deleted. It only tries the inode's
  lock.
- **The sync's queue:** a changed inode that no other has to go with is put on
  a list of its CPU (`hammer2_soloq_move_locked()`). One that was made and
  removed between two syncs is dropped (`hammer2_inode_discard()`). The sync
  puts an inode of a PFS with one local master into the index, and takes it
  out, without an XOP (`hammer2_inode_alone()`).
- **Debug build:** holds before and after the modify of a create.

## `hammer2_vfsops.c`

The FreeBSD port's PFS half and recovery, with DragonFly's lines for the
synchronization threads. The module entry, the globals, the mount path,
`evict_inode` and the superblock operations are this port's: Linux spreads
`hammer2_mount()` over four `fs_context` callbacks.

PFSs that come and go:

- **`hammer2_pfsfree_scan()`** freezes the threads before its sync, not after
  it, and deletes a snapshot that a frozen thread could not. It takes the PFS
  out of every chain in memory (`hammer2_pfs_unbind_chains()`) before the root
  is dropped, since a chain that the last sync could not write outlives its
  inode. It detaches members on other hosts before the last local device
  leaves.
- **`hammer2_pfsdealloc()`** frees the removed element's name.
- **A slot that an element left** gets no new thread. `hammer2_pfsfree()`
  stops the thread of every slot, not only of those that `nchains` counts.
- **`hammer2_pfsalloc()`** starts no thread for a member on another host. It
  raises the PFS's transaction id past each element it attaches, and reads the
  next inode number (`hammer2_pfs_raise_inum()`). DragonFly reads both at the
  PFS's mount, and a thread on an unmounted cluster took its cut from an id
  below every key. The root's settings come from a local MASTER until a mount
  reads them. Each attachment gets a number, for lever 2.
- **An unreadable inode** is not read through by the search for a label, which
  stops there, nor by the recovery scan, which returns the error.
  `hammer2_fixup_pfses()` steps past a chain that is no inode.

The mount and the unmount:

- **A recovery that fails refuses the mount** or the remount and puts the
  device in error. DragonFly mounts the volume. The scan keeps every error it
  meets.
- **A read-write mount or remount is refused** while a member on another host
  is registered, tested under `hammer2_mntlk`. A member of a lease is the
  exception: it runs the election. A PFS that a pass reads as its source is
  not mounted at all.
- **A mount whose link failed** goes on without it and prints the error.
- **`->freeze_fs` and `->unfreeze_fs`** stop the port's own syncer, which the
  VFS's freeze does not know.

The sync:

- **A PFS root that changed after its turn** is seen under its lock before the
  root is flushed. The first stage then runs again for it, at most eight
  times, and the ninth time programs that lock the root wait until it is
  written. A sync no longer writes a name ahead of its inode.
- **`hammer2_dev_flush_failed()`** marks a device whose cache flush failed.
- **`hammer2_voldata_modify_head()`** is for a change of the header ahead of
  its cluster rows. The volume step then writes the header's two ends and not
  all 64 KiB.
- **The tasks of a sync** each take a run of inodes that has an index block of
  its own, and put in, take out and flush those (`hammer2_sync_queue()`).
- **`-o savelog`** puts a log for small saves into spare blocks of the four
  zones (`hammer2_savelog.c`). `hammer2_vfs_sync_pmp()` holds `save_gate`
  against savers, writes every changed page of a file that has a record, and
  commits nothing while one is left out. The version in the header is then
  `HAMMER2_VOL_VERSION_OPTIONS`, which other drivers refuse.
- **`-o emerg`** sets emergency mode on the device. Upstream and the BSD ports
  leave its flag out of `HMNT2_DEVFLAGS`, and the option does nothing there
  (`hammer2_mount.h`, marked `XXX`).
- **On a volume where a program calls `fsync`:** `hammer2_save_work()` sends
  an eighth of what small files have grown by, `hammer2_sync_files()` writes
  the files of a big group ahead of its commit, and `hammer2_sync_leave()`
  leaves a small group with a file that has grown far to the 30-second round.

Room and counters:

- **Every PFS uses its device's bdi,** so the check of the reserve counts the
  changed pages of all of them against the room they share. Each device has a
  list of the PFSs mastered on it. A cluster on two devices is counted on
  both.
- **`folio_changed` and `iohash_waits`** can be read beside `data_rewrites`:
  blocks that changed between two reads of the write XOP, and waits for the
  lock of the block cache's hash.

Parameters and mount options ([PACKAGING_NOTES.md](PACKAGING_NOTES.md) lists
them all):

- **`sync_snapshot`, `sync_walks` and `sync_prune`** choose how a pass works.
  The last is 0 and marked unsafe, so setting it taints the kernel.
- **`lease_ack_ms` and `lease_p3_ms`** are the limits of a save and of a
  rollback. `hammer2_pfs_raise_tid_cut()` raises a PFS's transaction id past a
  cut and its root's newest. A lease member's read-only mount and remount call
  `hammer2_lease_reregister()`.
- **The link's TLS:** `cluster_tls_timeout_ms`, `cluster_tls_required`, and
  the mount options `cluster_tls`, `cluster_tls_role`, `cluster_tls_keyring`,
  `cluster_tls_key` and `cluster_tls_clid`, which go to the `cluster_fd=`
  intake.
- **Debug build:** `sync_assert_cn`, `sync_narrow_alter`, `sync_veto_hook`,
  `sync_lease_live`, `sync_round_hold_ms`; `rootsync_mode`, `rootsync_free`,
  `rootsync_hold_ms`; `link_hold_ms`, `volconf_hold_ms`, `seek_hold_ms`,
  `pfsalloc_hold_ms`, `pfsalloc_walk_hold_ms`, `snapshot_hold_ms`,
  `own_hold_ms`;
  `lease_grant`, `lease_ask`, `lease_elect`, `lease_plaintext`,
  `lease_persist_hold_ms`, `lease_elect_hold_ms`, `lease_renew_hold_ms`,
  `lease_p3_hold_ms`, `lease_rec_lost`, `fail_lease_at`; `fail_cache_flush`
  and `inum_seed`.
  [PARAMETERS_DEBUG.md](PARAMETERS_DEBUG.md) says what
  they do.

## `hammer2_strategy.c`

This port's, with `hammer2_dedup_clear()` carried.

- **Reading ahead:** each block of the window goes to a worker. A window of
  one block or less is read by the caller, unless an advisory call made it.
  One read fills every folio that the window holds of the block.
- **A whole block that is written** goes to the core at the folio's own
  address, without a copy. In a kernel with lockdep or KASAN each folio is
  summed before and after, so that a change under the core is counted.
- **A write ends its folio after the last element of a cluster has written
  it.** In DragonFly the first element to finish lets the others skip.
- **A folio may hold several blocks.** A word in `folio->private` says which
  are changed and which are on their way, and the last one ends the writeback.
  `hammer2_folio_map()` marks the changed ones. A folio with no map is changed
  whole.
- **`hammer2_write_direct()`** sends a block from its folio. Only a whole
  block of 64 KiB under XXH64 goes that way.
- **The check code** comes from a vector form of XXH64 where the processor has
  one and it is faster.
- **With `-o smallblocks`** the changed pages of a stored block are written alone
  (`hammer2_write_pieces()`). Several DATA blockrefs then name one 64 KiB block of
  a file, each of a power of two from 4 KiB up; `hammer2_piece_cut()` makes them in
  one step or puts the old one back, and `hammer2_read_pieces()` reads them. No
  other driver reads such a block, so the header has version 4.
- **With `-o pagesums`** the 56 bytes behind a data block's XXH64, which
  DragonFly leaves 0, hold sixteen sums of 28 bits (`hammer2_page_sums()`; the
  layout is in `hammer2_disk.h`). A cold read of one page then reads that page
  alone (`hammer2_ra_direct()`). Without the option they are written as 0.
- **A small block** is compressed into a buffer of its own size.
- **Blocks that go out through the device's page cache** count among the
  writes under way, like those sent from their files.
- **A read that fails** prints under `hammer2_debug` 0x0100 what each element
  answered.

## `hammer2_vnops.c`

This port's. The seven tables of operations have no counterpart in the BSD
ports, where a vnode takes its operations from the mount.

Names:

- **`->lookup`** is DragonFly's `hammer2_lookup()` with the cases of Linux's
  dcache. It runs again on `EDEADLK` under the order of the inode where it
  stopped.
- **An unlink** holds its target's order with the directory's while it
  collects its answers, and lets go before `hammer2_inode_get()`.
- **A rename** gives its XOP the number of the inode it replaces. It marks the
  group of a directory that gets another parent, so that a sync that starts
  again takes it with any later move.
- **A listing** moves past an entry it has given out, so a scan that an error
  ends does not give the same entry again.

Reading and mapping:

- **`->bmap`** uses the carried `hammer2_xop_bmap()`.
- **`->llseek`** answers `SEEK_DATA` and `SEEK_HOLE` by a walk of the block
  references (`hammer2_xop_seek()`) where every element is local, and several
  MASTERs answer only where they agree (`hammer2_seek_vote()`). For a member
  on another host, or a range they disagree on, it reads with
  `hammer2_xop_scanall()` in pieces. Blocks that are not in the tree yet are
  found by the page cache's marks. It holds `i_rwsem` shared for the whole
  call. Of the BSD ports only FreeBSD's answers these.
- **`->fiemap`** uses the same reading. A compressed block is `ENCODED` and
  one not yet written `DELALLOC`.
- **`->fadvise`** counts a `WILLNEED` on its inode while it runs, so that a
  worker reads the window and the call does not wait.
- **`->get_unmapped_area`** asks for an address where one entry can map 2 MiB.
  `hammer2_folio_break()` puts folios of one block in the place of a larger
  unchanged one before a store through a mapping.

Writing:

- **`->fallocate`** has no counterpart in a BSD port. A block of zeros is not
  stored in this format, so a hole and a zeroed range are the same, and a
  punch deletes the block.
- **`hammer2_zero_tail()`** waits for a folio's writeback, since the write
  sums the folio itself.
- **The check of the reserve** adds up the changed pages of every PFS on each
  of the devices (`hammer2_pfs_dirty_bytes()`). Before a write is told that
  the volume is full, `hammer2_enospace_dirty()` writes everything out and
  looks again. A write within twice the reserve commits like an `fsync`,
  without a lease holder's wait for a replica (`hammer2_fsync_file()`).
- **`hammer2_save_wait()`** makes a write of new data wait, a second at the
  most, while programs that save share the device and more than a second of
  its work is unwritten. The device's speed is measured
  (`hammer2_dev_second()`).

Attributes and leases:

- **`->getattr`** is in all four tables of inodes. A symbolic link with a long
  target has a block of its own.
- **`->update_time`** stores the time that `file_update_time()` asks for, from
  the one clock that every stamp here has. The kernel's own reading runs ahead
  of it, and a write through a mapping never reached the disk otherwise
  ([README.porting.md](README.porting.md), "One clock for every time stamp").
- **`->setlease`** is the kernel's `generic_setlease()`. Since 7.2 a file
  system that leaves it out refuses every lease.
- **A device node, a fifo or a socket** gets the kernel's own file operations
  and its device number from the inode's `rmajor` and `rminor`.

## `hammer2_io.c`

The hash and the deduplication are carried. The half that faces the operating
system is written on the page cache.

- **A block on a connection device** is fetched from the peer before any lock
  and held in the buffer. Making or writing one is refused.
- **A commit writes the device's changed blocks itself,** one request for each
  run of bytes (`hammer2_dev_write_start()`).
- **It passes over a folio whose blocks no table names yet,** marked by
  `owner_2`, and does not wait for one. Writeback sends the data among them on
  (`hammer2_dev_write_ahead()`).
- **`hammer2_bio_wait()`** is `submit_bio_wait()` without the timer the kernel
  sets for each request.
- **A reference that is not the last** is dropped without the lock, and never
  while the block is changed (`hammer2_io_putfast()`).
- **A part of a block that is marked as changed** is not marked again.
- **A block that is given up before it was written** comes off the mapping's
  list of changed folios (`hammer2_io_forget()`).

## `hammer2_remote.c`

This port's; no BSD tree has a member on another host. The cluster note
describes the server and the client, and the lease note the lease.

The server:

- **A `PROTO_2` peer's read requests** are queued by the reader thread on one
  ordered workqueue for each device. They run the carried storage functions on
  a handle whose one element is this device's. The inode is found by its
  number and not locked. `hammer2_mntlk` is held for the request, so that its
  PFS cannot be freed. Each chain is one reply frame, sixteen under way at
  most, and the final error goes with the `DELETE`.
- **The handle's `chk_mask` is set** as the XOP loop sets it. The retire
  empties only the FIFOs it names, and a request that ended early kept a
  reference on every chain it had sent.
- **Who is served:** a mounted PFS only when the link proved its cluster id
  and an enabled `copyinfo[]` row names it; an unmounted one only as a
  snapshot that this link took. A registration needs a row whose
  `remote_pfs_type` is MASTER.
- **`SNAPSHOT`** is served only from a mounted MASTER. The server names it
  `<label>.h2sync-peer` and keeps one for each source on a link. `SNAPDEL`
  deletes the link's own.

The client:

- **A connection device** stands for each `PROTO_2` link. Its chains are
  proxies for the peer's. A block comes with its feed and is fetched again
  when a later load needs it. Lockdep has a class of its own for them.
- **`hammer2_remote_xop()`** is what the XOP loop runs for a slot on such a
  device.
- **A work item registers a master's span** as an element of a PFS that has a
  local one, and detaches it when the span, the link or the local device goes.
  The attachment's number comes from the counter that a local join uses.
- **The keepalive** is a `LNK_PING` every half of the limit. A refusal is an
  answer. A ping with no answer inside the limit ends the link by shutting the
  reader down.
- **The `DELETE` is sent on a link that has ended too,** since a state is
  freed only when both sides have closed it, and the redial and the unmount
  waited for it. A request on a link whose reader is gone is refused at once.

Skipping unchanged subtrees:

- **The server's snapshot** captures the generation as a local one does, and
  sends it only when no reason to refuse stood.
- **A long scan request** carries a threshold. The server honors it only if
  this link was sent it for the same source, under the same attachment, and it
  is not past the snapshot's own. Ranges below it go out as index records that
  are not resolved, and the client takes those only under the threshold it
  sent.

The lease:

- **The grant** refuses a term that is not above the cluster's record, or more
  than 65,536 above it. It writes the term into every row of the cluster on
  the PFS's device, and answers after the PFS sync has committed it. That sync
  returns no error, so the PFS's error sequence is read.
- **LEASEREC and LEASETERM** are served under `hammer2_mntlk`, only on a link
  that proved the cluster by its key, and only to a peer that a row and a span
  both call a MASTER. Each carries the asker's record. The receiver's term is
  raised toward it by 65,536 at the most, after the request's own answer is
  decided. `hammer2_lease_ask()` is the client.
- **`hammer2_lease_elect()`** gathers the other records, raises its term from
  each, and compares levels; at a tie the lower `pfs_fsid` wins. It grants
  itself one past the highest term, asks the others for it, and with a
  majority commits that it holds the term. It finds its PFS again by a ticket
  after each question.
- **The renewal** is a `LNK_PING` with the replica's record, sent every
  quarter of the lease by a work item. It tries `hammer2_mntlk` and never
  waits for the last answer. The holder answers with its term, its state and
  the length of the lease, from a clock with one anchor for each member.
- **The holder's own limit** is the length of the lease after the newest
  anchor that a majority shares, itself counted. The request of the grant is
  the first anchor. A renewal that comes later counts for nothing. A delayed
  work item announces the end once.
- **A promotion** raises the transaction id past the root's newest, asks the
  thread for the rollback, waits `lease_p3_ms` at the most with
  `hammer2_mntlk` released, deletes the verified target, commits that it holds
  the term, and raises the id past the recorded cut.
- **`hammer2_lease_reregister()`** asks again for the spans of a cluster whose
  slot no link holds, since a peer sends them once.
  `hammer2_lease_source_rec()` is what a former holder asks its source.
- **Debug build:** `lease_rec_lost`, the three places of `fail_lease_at`, and
  `sync_veto_hook` for a peer's snapshot.

## `sys/dmsg.h`

DragonFly's `sys/sys/dmsg.h`, the message format and the structures of the
message core, carried.

- **For Linux:** `uuid_t` is `struct uuid`, and the two `_KERNEL` guards are
  open.
- **For `PROTO_2`:** `DMSG_SPAN_PROTO_2`, the connection's flag
  `KDMSG_IOCOMF_PROTO2`, the swap's hook, and `kdmsg_msg_write_locked()`.
- **The frames of the HM2 space are this port's,** beside the carried ones:
  the request and the feed with its end flag, the key where a listing stops, a
  snapshot's generation, the threshold of the long scan request, the lease's
  commands, answer codes and answer field, and the tag and count that every
  reply repeats.

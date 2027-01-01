What differs from the origin, file by file
==========================================

The reference behind the origin table of [README.status.md](README.status.md).
The table says where each file came from; this page lists what this port
changed in it and why. Open it at the heading of the file you are about to
edit. Every change to carried code is marked `XXX` in the source, or
`/* Linux */` where the line exists for Linux alone, so `grep -n XXX` on the
file finds the lines a paragraph here is about.

## `hammer2.h`

- DragonFly, in the FreeBSD port's shape, OS-facing types rewritten, the
  `fsync` commit's lock, ticket counter and last covered ticket, the count
  of dios held in the port's own buffer, DragonFly's two quorum error codes
  restored with their errno mapping, the synchronization thread carrying its
  previous snapshot cut, the set of inodes to rescan with the pass that
  noted each, the snapshot an unmount's hold of the mount lock kept it from
  deleting, the last verified snapshot's root blockset and root fields for
  the idle test, and whether its target snapshot stands;
- the `kdmsg_iocom_t` and its zone restored to `hammer2_dev` for the message
  core;
- the snapshot and delete helpers the synchronization thread calls declared
  beside the ioctl entry;
- the span table of stage 1 of the cluster protocol note, `struct
  hammer2_span` with `spanq` and `nspans` on `hammer2_dev`, one entry per
  open `PROTO_2` span from the peer;
- for stage 2b, `HAMMER2_ERROR_ENOTCONN` with its errno mapping both ways, a
  quorum with a master absent or cut off, decision C of the note;
- the span's cluster id, PFS name and registration marks and a spin lock
  over the table, since the registration work item reads it beside the
  reader thread;
- the connection device pointer on `hammer2_dev`;
- and `hammer2_chain_alloc()` declared as DragonFly declares it, where the
  FreeBSD port made it static;
- and the rename XOP's `tip_inum`, the number of the inode a rename
  replaces;
- and `hammer2_sync_walks` declared beside `hammer2_sync_snapshot`;
- and lever 2's threshold in the scanall XOP, with the pruning lookup and
  next, their range count and `hammer2_sync_prune` declared;
- and the cluster link's pending attempt on `hammer2_dev`, its pointer, the
  spin lock and mutex over it and the delayed work that runs it, with
  `hammer2_cluster_reconnect()` returning an errno and
  `hammer2_link_devinit()` declared;
- and the intake's TLS inputs in `hammer2_cluster_reconnect()`'s
  declaration, with the two TLS module parameters declared;
- and stage 5.5's record of what a link proved, embedded on `hammer2_dev`
  with the one staged for the descriptor swap, and `hammer2_link_binds()`
  declared;
- and the order of `doc/README.porting.md`, "A key the masters disagree on":
  `xop_sem` on `struct hammer2_inode`, the `ordered` field of `struct
  hammer2_xop_desc`, the held set on `struct hammer2_xop_head`, the ordered
  flush's descriptor, and the debug build's `xop_reruns`, `xop_withdrawn`
  and `order_check` declarations;
- `order_ip` on `struct hammer2_xop_head`, the target an unlink holds beside
  its operands, `HAMMER2_XOP_ORDERHOLD`, and `hammer2_xop_order_release()`,
  `hammer2_xop_rerun_begin()` and `hammer2_xop_rerun_end()` declared;
- and the device's bdi on `hammer2_dev`, which every PFS superblock mounted
  from it shares, with the list of mounted PFS slots mastered on the device
  (`struct hammer2_bdiuse`, one per cluster slot of `hammer2_pfs`);
- and, under `HAMMER2_LOCKDEBUG`, `pfsalloc_hold_ms` and
  `pfsalloc_walk_hold_ms` declared beside the other hold parameters;
- and, for lever 2, the snapshot generation `struct hammer2_snapgen` the
  snapshot body fills for the synchronization pass, its refusal bits, and
  the device's flush-failure latch;
- the per-slot attachment instance `pfs_attach[]` beside `pfs_hmps[]`, and
  the generation a thread last adopted with the two instances it was adopted
  under;
- in the debug build the candidate also carries the `sync_veto_hook` value
  its pass spent and the last verified copy, and the device the latch hook;
- and the lease functions of `doc/LEASE_PROTOCOL_DESIGN.md` declared, the
  grant, the promise, the client and the election, with the PFS's flag that
  keeps one election of it at a time, and `hammer2_link_binds_key()` and,
  under `HAMMER2_LOCKDEBUG`, the lease parameters';
- and `hammer2_sync_lease_live`, the debug build's control for the live pass
  a lease replica refuses;
- and `hammer2_fsync_commit()` declared, which a lease replica's sync thread
  calls, with the thread's cursor on the PFS's error sequence;
- and the holder's renewal clock and the key serial a member last granted a
  term on, on the PFS;
- and, under `HAMMER2_LOCKDEBUG`, `lease_renew_hold_ms`;
- and on the PFS the rollback's request, its slot, answer and verdict, on
  the thread its rollback flag and cut, and `hammer2_lease_p3_answer()` and
  `hammer2_pfs_raise_tid_cut()` declared;
- and on `hammer2_dev` the count of volume steps that failed, which the
  lease commit reads;
- and `hammer2_lease_source_rec()` and `hammer2_lease_reregister()`
  declared;
- and, under `HAMMER2_LOCKDEBUG`, `hammer2_lease_fail_at()` declared and
  `HAMMER2_LEASE_FAIL_AT()`, empty without it;
- and on `hammer2_dev`, the PFS and the inode what `hammer2_save_wait()`
  counts by, and on `hammer2_dev` the queue of data blocks to send ahead of
  a commit

## `hammer2_admin.c`

- FreeBSD port, carried with twenty `XXX` lines: `hammer2_xop_collect()`
  skipping a key the quorum of masters does not hold, as upstream's does,
  which the port had collapsed to `EIO` and which stopped a directory
  listing through a cluster at a slave's leftover entry, and failing a key
  the masters disagree on (`EDEADLK`, mapped to `EIO`) where upstream loops
  past it, since a skipped disputed block read as zeros and a partial write
  into it would write those zeros back over both masters (decision C of
  `doc/CLUSTER_PROTOCOL_DESIGN.md`), with its print rate-limited;
- reading an element started, retired and having fed with an empty FIFO as
  at its end, since a one-chain XOP (the strategy read, `nresolve`, the
  lookup by inode number, `bmap`) feeds no end after its chain and failed
  `EINPROGRESS` after a skip, an element that fed nothing staying in
  progress;
- `hammer2_xop_start_except()` reads the elements to run once, under the
  cluster spin, before any runs, since a strategy XOP holds no inode lock
  and the write's completion asks which element is last, and it runs no
  element past the FIFOs the allocation made;
- the ports' list of XOPs on an inode, where each waited for the one before
  it, is not carried, since DragonFly has none for an inode of one element
  and here the elements run on the caller under the order below;
- a FIFO that grows grows every element's, since the size is the XOP's and a
  sibling left at the old size was written past, and the grow moves queued
  entries to where the new mask reads them;
- the xop allocation zone is shimmed;
- the twelve `hammer2_thr_*` functions are DragonFly's, carried with an
  `XXX` at each of their three interlocked sleeps, at the thread start that
  can fail and at the join that waits for the task to exit, and
  `hammer2_xop_start_except()` is carried as the routing over the
  synchronous XOP rather than upstream's worker pool, with
  `hammer2_xop_start()` wrapping it at a notidx of -1 as upstream's does
  rather than carrying a second copy of the selection;
- and since stage 2b the element loop hands a slot whose device is a
  connection device to the remote storage function, `hammer2_remote_xop()`;
- `hammer2_thr_wait_neg()`, which the unmount's unfreeze waits in for the
  sync thread to clear its frozen bit, is bounded as `hammer2_thr_wait()`
  is, since a thread that faulted while frozen never clears it;
- and the order: `H2XOPDESCRIPTOR_ORDERED()` marks the XOPs that change a
  tree, and `hammer2_xop_start_except()` takes `xop_sem` for write on every
  inode such an XOP names, in address order, and releases it after the
  element loop, the retire warning on any still held, a second descriptor
  for the flush of an inode other than the PFS root ordered on that inode,
  with the debug build's `xop_gap_ms`, `xop_gap_desc`, `xop_order_off`,
  `xop_withdrawn` and `xop_reruns` beside it;
- the order take covers `order_ip`, the release is a caller's under
  `HAMMER2_XOP_ORDERHOLD`, and `hammer2_xop_rerun_begin()` finds an inode by
  number in the hash and takes the read side of its order for a lookup's
  rerun;
- and a lease replica's XOPs (R1 of the lease note): a frontend XOP runs the
  holder's element alone, each local slot left out and marked, and the PFS
  sync's chain sync and two inode flushes run the local slots alone, the
  holder's left out and marked, where until row 7 they ran every element and
  the chain sync of a modified root failed on the holder's proxy at every
  snapshot a replica's pass took;
- and a modifying XOP's transaction id drawn once, where the operation
  starts, and the one element of an unclustered PFS read without the
  cluster's lock

## `hammer2_freemap.c`

- FreeBSD port, carried;
- its `XXX` lines are the allocation refusal the debug build takes from
  `fail_alloc_after`, the print of what a refusal saw, the return after
  `hpanic`, the two `bmdata[]` pointers formed only inside the array's
  bounds, which UBSAN caught being formed one past either end, and the
  recovery pass testing the freemap chain for null as well as for an error
  before reading through it.

`hammer2_freemap_adjust()` returns its error, a lookup that failed creates
no leaf in its place, and an entry with no block is passed over where
upstream asserts. It places a mark by the 32 blocks an element holds, where
upstream's mask covers 16, and takes the linear offset back where a marked
block lies at or past it.

Upstream gives a data block the place in its 4 MiB segment that it has in the
file, wherever that place is free. Once one chunk of a file begins inside a
segment, every chunk behind it is then split over two segments, its end ahead
of its beginning. `hammer2_bmap_alloc()` takes that place only behind a block
in use, and the first free one otherwise. A file of 512 MiB written behind two
others lay in 256 pieces with 127 steps back, and lies in 2 with none.

The two allocation sites gain the same null test on `chain->data` on
2026-10-14: a freemap leaf whose I/O failed is returned with error EIO and
its data still NULL, and `&chain->data->bmdata[n]` then points into NULL.

The allocation path's three `hammer2_chain_modify()` calls read their error
again as DragonFly's do, which the FreeBSD port dropped, and the recovery
pass handles a failed leaf create and a failed modify where upstream carries
"XXX handle error": a modify whose new block cannot be had returns with
`chain->data` NULL, and a create that fails returns no chain.

The allocator's first modify then zeroed the new leaf through NULL, where
the null test above covered the other two, and the recovery pass read
through NULL after each of its three.

- Counted in the table below;
- and segments, this port's: a thread takes 4 MiB of one block type at a
  time out of the freemap (`hammer2_ahead_take()`) and allocates from the
  copy of its bitmap in memory, so neither the freemap nor the volume
  header's free count changes for each block;
- an unmount, a remount read-only and a bulkfree give back what is left, and
  after a crash it stays allocated until a bulkfree on any implementation

## `hammer2_xops.c`

- FreeBSD port, carried byte-for-byte but twenty `XXX` lines of this port's,
  the scan that stops at its limit and reports the key it reached, the lock
  level of the inode chain the detached create makes, the subclass of the
  entry the rename holds detached, the readdir backend's stop one short of a
  full FIFO with the key the next XOP resumes from, since the backend runs
  in the frontend's thread and a scan to the end made every getdents(2) walk
  the whole directory, and the inode sync keeping a PFS root element's own
  type, sub-type and ids, since the carried assignment of the focus's meta
  wrote the master's identity over a slave's root (read off the kept slave
  images of 2026-10-15, 10-16 and 10-18), and the rename's sweep of the
  target's hash range deleting a chain whose name could not be read, which
  the dirent test takes as the name and which may hold another, only as the
  DIRENT of the inode the rename replaces, scanall's lookup and next taking
  lever 2's threshold from its XOP, zero being the carried scan, and, in the
  debug build only, `scan_fail_elm`, which ends one element's scan on EIO so
  `cluster-quorum.sh` can make a master end on an error;
- and one backend of this port's, `hammer2_xop_seek()`, the walk of a file's
  blockref arrays with `hammer2_chain_scan()` behind SEEK_DATA, SEEK_HOLE
  and FIEMAP on a cluster of local elements, each MASTER and the SUPROOT
  walking into its own slot, which makes no chain for a block on the media
  and stops at the answer, a hole seek with one voting element stepping over
  an indirect block whose `leaf_count` fills its range when that chain is
  clean and has no child in memory, its descriptor added to
  `hammer2_admin.c`'s list;
- and a search of names that begins at the index block the last lookup in
  the directory ended in (`hammer2_xop_name_parent()`) and reads an inode's
  number from the entry in its table with no chain made for it
  (`hammer2_xop_name_inum()`);
- and the bodies of the insert and the removal of an inode split from their
  XOPs (`hammer2_inode_insert_chain()`, `hammer2_inode_destroy_chain()`) for
  a sync that calls them without one

## `hammer2_ioctl.c`

- FreeBSD port, carried with eighty-eight `XXX`, `hammer2_ioctl_nameless()`,
  which removes after a bulkfree scan the files a crash left with no name,
  the snapshot and delete bodies callable by the synchronization thread, the
  thread's snapshot carrying the source root's own fields where upstream's
  carries a new PFS's defaults, a PFS found by name on a device for the
  delete and for the thread's check that a target snapshot stands (the
  snapshot's create walks the hash collision space to an unused key and
  would make a second PFS of the name), the snapshot's refusal of an
  unmounted PFS kept for the ioctl's `hammer2_sync()` and lifted for the
  thread's PFS flush, which needs no mount, the first snapshotting a named
  element where upstream hard-wires element 0 and the second freeing a PFS
  left with no element and running under a caller that already holds the
  mount lock, the unmount deleting a thread's snapshot,
  `hammer2_ioctl_recluster()` restored from DragonFly without the
  `VFS_ROOT()` pin an open file of the super block already supplies:
  `pfs-create` takes the five types a cluster element can be, where the
  three BSD ports refuse all but MASTER for want of a sync thread and
  DragonFly tests nothing, and refuses a subtype past AUTOSNAP;
- the seek ioctls and GEOM dropped, the read-only test and the copy-out on
  Linux primitives, growfs clearing the header copies it grows over through
  the device's page cache, as the flush writes a header, since the DIO layer
  refuses an offset past the volume's end, the mount-wide sync through the
  kernel's, an unrecognized command answered ENOTTY rather than EOPNOTSUPP,
  the snapshot's lock order corrected under lockdep, and the four string
  copies in the volume lists that read `sizeof` the destination from a
  source `kstrdup()` sized to its length, which KASAN caught reading 64
  bytes of a 9-byte allocation;
- the six remote ioctls carried from DragonFly for stage 2b of the cluster
  protocol note, `REMOTE_SCAN`, `_ADD` and `_DEL` the `copyinfo[]`
  bookkeeping through `hammer2_volconf_update()` with a row's strings
  terminated and its type and flags checked before the volume header takes
  it, `REMOTE_REP` and `SOCKET_SET` upstream's returns of nothing and
  `SOCKET_GET` upstream's `EOPNOTSUPP`, each acting on the first slot whose
  device is a block device, as `RECLUSTER` now does in place of the focus's
  device, since with a remote master registered the focus is a proxy on a
  connection device;
- and a snapshot on a connection device that is not the synchronization
  pass's, routed to the master, refused with `EOPNOTSUPP` before a body that
  takes locks such a device never initialized;
- the PFS create and the snapshot each read their new root back after its
  flush and fail with the error when the read leaves no data, the create
  returning the core's error through `hammer2_error_to_errno()`, which it
  alone of the file's bodies did not, so a full volume's
  `HAMMER2_ERROR_ENOSPC`, 0x20, reached userland as `EPIPE`;
- and the snapshot fails where upstream asserts its new root's modify and
  reads its source root, both of which a device sync between the create and
  the modify can leave without data, since the transaction it holds is the
  source PFS's and not the super-root's, and a snapshot failed there leaves
  its new root on media with the create's defaults, type NONE and zero ids,
  registered nowhere until a remount;
- the PFS lookup releases a matched chain that carries an error and returns
  the error, where upstream leaves it locked and referenced and reports the
  name absent, the PFS listing answers the error a PFS was read with, where
  upstream answers `ENOENT`, and the PFS create refuses a name whose lookup
  failed other than by ENOENT, since its create walks the hash range by key
  alone;
- and, under `HAMMER2_LOCKDEBUG` alone, lever 2's instrument in the snapshot
  body, which changes nothing it reads and reads nothing without debug bit
  0x8000: the device's flush generation read twice at three points, the
  dirty-chain count beside each, the source root's queue flags around the
  body's own modify, and the PFS's two queues after the copy;
- and `RECLUSTER` returns the link intake's errno where upstream returns 0,
  and hands the intake its TLS inputs;
- and since stage 5.5 `pfs-create` and the snapshot ioctl refuse a name
  ending in `.h2sync-src` or `.h2sync-peer`, the synchronization pass's, and
  the delete body, asked for a stale delete of such a name, keeps a PFS
  whose root is not a snapshot;
- and, with debug bit 0x8000, a line per snapshot saying whether the
  blockset slot it copied is the element's root as its last flush left it;
- and the PFS create holds `hammer2_mntlk` from its name lookup to the end
  of its transaction, so an unmount cannot free the PFS its
  `hammer2_pfsalloc()` is joining and two creates of one name cannot both
  find it free, where DragonFly and the three BSD ports take no lock
  (`doc/upstream/README-provenance.md`);
- the snapshot body registers its new PFS after releasing its transaction
  and `bulklk`, then takes the mount lock unless the caller already holds
  it, which is the order the mount scan uses, where upstream registers
  inside both and deadlocks against unmount;
- and a delete by name refuses a PFS a synchronization pass holds as its
  source, `EBUSY` as for a mounted one, where upstream's frees it under the
  pass;
- and lever 2's capture: the snapshot body reads the device's flush
  generation twice at the cut and the four refusal legs beside it, and
  returns them to a caller that passes a `struct hammer2_snapgen`, and for
  an element on a connection device fills it from the master's reply,
  leaving the remote veto set unless the master sent a candidate;
- the debug build's queue, count and slot hooks in the snapshot body, each
  making one leg fire alone;
- and the inode-set ioctl refuses with `EINVAL` a check algorithm or
  compression method past the last the format defines, which upstream stores
  and a later write takes to the write path's default arm, `hpanic()` for a
  check algorithm;
- and the `copyinfo[]` ioctls keep to the format's reserved copyids, 0 an
  empty row and 255 the local media: `REMOTE_ADD` and `_DEL` refuse either
  with `EINVAL` and the add's pick stops at 254, where upstream stores a row
  at either and its pick reaches 255, `_DEL` of an empty row answers
  `ENOENT` as its path search does, `_REP` answers `EROFS` on a read-only
  device as the add and delete do, and `_SCAN` finds the next row under the
  volume data lock, where upstream reads `copyinfo[]` after the unlock;
- and the ten bodies with a read-only refusal refuse a device in error with
  `EIO` beside it, as every VFS writer does, where on such a device
  `REMOTE_ADD`, `_DEL` and `_REP`, the PFS create and growfs answered
  success for a change no volume header would carry;
- the state is the port's own, since the three BSD ports panic where it is
  set;
- and the snapshot ioctl syncs ahead of `bulklk`, where upstream syncs under
  it, since the port's sync takes `s_umount`, which a remount holds while it
  takes the mount lock that the server's snapshot for a peer holds while it
  takes `bulklk`;
- and growfs leaves `total_size` 0 on a version 1 volume, which would not
  mount again with it, as DragonFly does since 24a9bebad,
  and it answers the error of the sync it ends with, where 0 was answered
  with the old size still on the disk

## `hammer2_bulkfree.c`

- FreeBSD port, carried, with two `XXX` of this port's: the scan notes the
  inodes it reads with a link count of 0, for the ioctl to remove, and the
  bigmask scan's last shift of each element, by the element's own width, is
  skipped, since its value is never read and UBSAN reports the shift
  (exponent 64 for a 64-bit type) on the first bulkfree scan the
  synchronization harness runs;
- DragonFly and FreeBSD carry the same line.

`printf` and `tsleep` shimmed; and the scan's lookups ask for the index
blocks and the inodes ahead of it

## `hammer2_chain.c`

- FreeBSD port, carried byte-for-byte but the `XXX` lines below, the debug
  build's list of every chain and the print of what is left at the unload,
  the lockdep class set where a chain lock is initialized, the nesting level
  handed to the shim where a chain is first placed under its parent or
  created under one, the level below for the children an indirect block
  takes over, the new block's own first lock recording no order, the
  caller's chain left alone when an indirect block cannot be created, the
  reptrack spin released before the chain is dropped where the port took it
  and never let it go, the emptied block's core taken after its parent's in
  `hammer2_chain_repchange()` told to lockdep as a subclass, since every
  other holder of two cores takes the child's first and nothing can stand
  beneath an emptied block, the last drop of a chain naming the caller that
  still holds its lock and, in its spin, a lock stranded by a task that let
  go, a new chain's data resolved after its insert rather than before so a
  lost insert race costs no read, and the way out after each of its `hpanic`
  sites, and a print of the chain an `RB_INSERT` collided with, which the
  carried assert computes and discards, and the bound the cluster's
  convergence needed, which is `ncount` against the parent's span at the
  allocation: capping the radix after the helpers returned was tried and
  reverted on 2026-10-13, since a narrower block under a parent whose
  keyspace it must cover gains a level per create, and with `ncount` left at
  128 a 32-key parent is asked for a 128-slot child whose keyspace is its
  own, so the split frees nothing and the pass repeats it 4188 times per
  key;
- bounding `ncount` below `2^(parent keybits - 1)` lands the block one radix
  level under its parent, which converged the slave to its master entry for
  entry and block for block at 18 checks 0 failed;
- the recursive lock is NetBSD's non-recursive answer, `pause` and
  `__diagused` shimmed;
- `hammer2_chain_alloc()` is public again as DragonFly has it, and a chain
  allocated on a connection device takes a reference on the device that its
  free drops, the two `XXX` lines of stage 2b of the cluster protocol note;
- `hammer2_chain_dirent_test()` takes a chain whose read failed as the name
  searched for, where upstream compares the name through NULL: the chain's
  key lies in the name's hash range and the callers carry its error out,
  where matching nothing read the name as absent and let a create insert a
  second entry of it;
- and a PFS root inserted by `hammer2_inode_create_pfs()` takes the chain's
  PFS boundary flag beside its bref's `PFSROOT`, which upstream sets only
  when a chain is read from media, so a PFS or snapshot made since its
  device's mount was no PFS root to the flush's `VOLHDR` test and a sync of
  it skipped that device's volume header;
- and `hammer2_chain_setmodified()` sets `MODIFIED` by compare-and-set and
  leaves the chain counted once for the flag's two setters,
  `hammer2_chain_modify()` and `hammer2_voldata_modify()`, where upstream
  tests, counts, then sets, which counted the volume chain twice when a
  flush's modify of it met an allocation's mark and left
  `hammer2_count_chain_modified` above zero at the last unmount;
- and lever 2's skip: the carried lookup's body as
  `hammer2_chain_lookup_core()` with a threshold, zero from
  `hammer2_chain_lookup()` and `hammer2_chain_next()`, an indirect block
  below it locked without its data and returned whole as a range record,
  counted in `hammer2_prune_ranges`, through `hammer2_chain_lookup_prune()`
  and `hammer2_chain_next_prune()`;
- and a loaded chain's data pointer stored with release and tested with
  acquire, since a second holder of the shared lock takes the pointer as
  leave to use the block and has to see the check code's verdict first,
  which only a processor that keeps stores in order gives it;
- and the last drop of a chain with no parent releases no parent's spin when
  a reference arrives under it, as DragonFly does since fde6d850e;
- and `hammer2_chain_resize()` giving a data block its new size in one
  allocation, where upstream takes a block of the old size first and reads
  and copies the old data into it;
- and, `XXX` each: a directory's index blocks kept past their last drop on a
  list of the device's that a shrinker takes from
  (`hammer2_chain_keepable()`), where DragonFly kept every chain but data
  until 2023;
- a table searched where the key would lie and then by halves;
- `hammer2_chain_ahead()`, which asks the device for the index blocks a
  listing or a bulkfree comes to next;
- and a split, a merge or a collapse that moves a table's entries as runs,
  each bounded by the next one with a chain in memory
  (`hammer2_base_squeeze()`, `hammer2_base_insert_run()`,
  `hammer2_base_delete_run()`, `hammer2_chain_move_run()`), where upstream
  makes a chain for each entry to copy its 128 bytes;
- and, `XXX`, a table that takes the address of a data block says so to the
  block's folio (`hammer2_io_setnow()`)

A chain outlives its block in the page cache, and the block read back is
checked again: a dio draws a new number, `birth`, with each folio it takes in,
a chain keeps the one it was tested with (`hammer2_chain_tested()`), and
`hammer2_chain_load_data()` clears `TESTEDGOOD` where the two differ. DragonFly clears the flag for a buffer that came from the disk, by
`B_IOISSUED`; the FreeBSD port left that out, and so did this one before
1.0.193. `hammer2_chain_modify()` refuses a block that failed its check, where
upstream copies it and gives the copy a check code that fits the damage:
one damaged index block then lost 38 of 200 files, and `fsck_hammer2`, which
had named the block before, called the volume sound.

## `hammer2_flush.c`

- FreeBSD port, carried;
- the device flush and the volume header write are the port decision below,
  marked `XXX` in place, a failed cache flush before the header skipping the
  header (the device is marked by `hammer2_dev_flush_failed()`),
  `pfs_iroot_blocksets` moves only on the sync's `FSSYNC` flush of the root,
  not on an `fsync(2)` of it, the header write reads the device-in-error
  bit, and the three `hpanic` sites record their error;
- a failed flush sets the device's flush-failure latch, which lever 2's
  capture reads and only a device mount clears, and a volume step that ends
  in error is counted on the device for the lease commit;
- the debug build's latch hook sets the latch where a failed flush does;
- and the mark at the parent's modify for each child flushed into it, whose
  `mirror_tid` lever 2's skip reads;
- the volume header goes out through `hammer2_volhdr_start()` and
  `hammer2_volhdr_end()`, as its two ends alone where this mount wrote the
  header in that place, and whole where the volume has room for one header
  only;
- and, `XXX` each: a child with nothing below it to flush is flushed while
  its parent stays locked, and a flush that comes back to its parent tries
  the parent's lock before it lets the child go;
- and, `XXX`, the flush of an inode's chain says that its block goes with
  this commit (`hammer2_io_named()`)

A chain that is being torn down and cannot be read, or whose parent cannot,
is taken out of the flusher's hands by `hammer2_flush_scrap()`: nothing names
its block any more. Upstream refuses it as it does a live one, it stays under
its parent with its flags, and `hammer2_chain_lastdrop()` flushes the parent
again without end. One unreadable index block over changes of a removed file
was enough to keep a `sync` or an unmount from returning.

A flush that has to leave a change out, because a block the change goes into
does not read or fails its check, puts the device in error
(`hammer2_dev_unread()`), and no volume header follows. Upstream drops that
error in `hammer2_vfs_sync_pmp()` and commits the rest. The halves of a rename
are in different inodes: of 40 files moved into a directory whose index block
the disk did not read, 14 were under neither name after the next mount. A chain
that is being torn down is left out of nothing and stops nothing.

An inode the flush refuses for want of room (`ENOSPC`) holds the header back
too, for that sync alone (`pmp->sync_short`), and is taken by the next one with
all the rest. Upstream commits the rest: with one allocation of a sync refused
and the power cut after it, 40 of 40 files just moved were in neither directory.
The root of a PFS goes into its parent whole or not at all (`hammer2_flush_core()`):
with one of its index blocks refused and the next one not, the header committed
the same half. A snapshot and a bulkfree scan whose sync ended so are refused `ENOSPC`. The scan
reads the last header written, so two of them freed blocks that only memory
reached yet, under a file that then read as `EIO`; upstream does this too.

## `hammer2_cluster.c`

FreeBSD port, with `hammer2_cluster_check()` restored from DragonFly's, its
three-way early return (`EINPROGRESS`, `ESRCH`, `EDEADLK`) included since
2026-10-18: the port carried the first pass and the tail of the third and
dropped the quorum between them, and its dropped tail asserted every slot
past the first was NULL, which is what made `nchains > 1` impossible.

The three passes, the quorum from the PFS's master count and the fourth
validation pass are now upstream's, with the error returns in the port's own
positive-bit convention.

- Nothing in it touches the OS;
- its `XXX` lines are a quorum still waiting on a master returned as
  upstream's `EINPROGRESS` rather than the `EAGAIN` the sync thread reads as
  a request to go round again, the two codes upstream splits, and, for stage
  2b of the cluster protocol note, a master whose element ended timed out or
  with its link closed counted as unreachable rather than agreeing on the
  end of a scan, and `ENOTCONN` returned when a master the PFS counts is
  unreachable or absent, decision C of the note;
- and, for decision C's `EIO`, a count of the masters that answered without
  the key, so a key some masters hold and the rest do not, neither side a
  quorum, returns `EDEADLK` as a disagreement rather than `ESRCH` (three
  lines), and a master that ended on an error, whose own error is returned
  in place of `EDEADLK` where another master holds the key without a quorum
  (one line)

## `hammer2_synchro.c`

- DragonFly, carried, with two hundred and seventy-one `XXX` lines, the
  snapshot pass among them (the source read through the carried XOPs over an
  inode of the snapshot PFS with no element excluded, since the slave is no
  element of that inode and excluding its index would exclude the snapshot
  itself when the slave is element 0, the slave found by inode number with
  its chain pinned across the deferral, a source that cannot be read making
  the pass one that cannot verify, the pass body shared with the live pass,
  the pass that takes and deletes the snapshot, and two guards the live pass
  has no need of: a slave key absent from the snapshot is destroyed only if
  it predates the previous pass's snapshot cut, and a slave chain newer than
  the snapshot's is kept, since writers are not interlocked against the
  snapshot's flush here, as is a whole inode whose slave chain is newer than
  the snapshot's, which a scan would otherwise pull back toward a snapshot
  the frontend has since passed; a kept key puts its inode on the rescan set
  and withholds no stamp, where a refused copy withholds every stamp of the
  rest of the pass), its idle test (the master root's flushed blockset and
  the root fields the PFSROOT arm copies, against the last verified
  snapshot's, so a quiet master costs no snapshot, with the live pass run
  once as the idle stamp while the two root tids still differ), its verify
  rounds (the pass run again against the same snapshot with the root on the
  rescan set, up to three, ended early when a round keeps a key the snapshot
  lacks, verified when a round acts on nothing, fails nothing and keeps no
  slave key the snapshot lacks, and read as `newer` when it kept such a key,
  which a later snapshot settles) and its target snapshot (the slave before
  the first pass after a verified one, on its own device, deleted when a
  pass verifies and kept across a failed or interrupted pass, a crash and an
  unmount), the thread's rescan set (the inodes whose last scan kept or
  failed a key, scanned by the next pass whether or not their tids agree and
  never by the pass that noted them, which holds the snapshot the key was
  kept against, since the flush raises a parent's tid to the newest child it
  writes back and a block replaced beside one kept left the slave's inode at
  the master's tid with the kept block still under it) and the unmount's
  deletion of a snapshot the last pass's try-lock could not: its two
  interlocked sleeps on `tsleep_word()`, the deferral allocations on
  `hmalloc()`, the FreeBSD port's `hammer2_chain_next()` without `key_beg`,
  four prints whose `%jx` printk does not implement, and five counters over
  the action switch's `nerror`, added 2026-10-14 to separate the two ways
  into the `n < 0` arm;
- that `nerror`, which upstream discards, is read since 2026-10-16 into one
  bit on the pass's deferral list that withholds every inode root's
  `modify_tid` stamp for the rest of the pass and ends the pass after one
  deferral drain, since a rescan of unstamped directories defers them
  forever (measured, 4492 rescans), so a key whose copy failed is reached
  again by the next pass, with two per-arm counters on the `filekeys` line
  for the replace and destroy arms a first pass never takes;
- `hammer2_sync_replace()` resizes a changed block to the master's size
  rather than the slave's own, upstream's line having read the slave's old
  length out of a shorter master block (KASAN, staged under
  `doc/upstream/`);
- and two of the three action helpers are corrected to return the failure
  (the insert read a fresh chain's `error` over a failed modify, the destroy
  discarded the delete's);
- the `destroy rec` print fires on `0x4000` as well as the carried `0x0001`;
- and the sync thread's direct chain copies require a pass-end flush because
  they have no inode on the VFS sync queue, and that flush re-flags the path
  above every inode the pass deferred before it runs, inside its own flush
  transaction, since a mounted PFS's sync skips each inode child it meets
  and pre-clears `ONFLUSH` on the blocks above it without re-flagging them,
  which upstream's inode-driven flushes never need: measured 2026-10-18 as
  22201 copied chains scrapped unflushed at a device teardown after the
  cluster's unmount had synced mid-pass, and 2026-11-12 as 42280 scrapped
  when the unmount's sync took the flush transaction between a re-flag run
  outside it and the flush;
- the debug build's knob `sync_interflush` runs that sync there, with the
  re-flag before it as the control;
- and a kept chain the flush leaves modified fails the pass, since a verify
  round reads the slave's chains in memory, not its media, and in that
  control a pass verified a copy the teardown then scrapped (60582 chains).

That flush is unconditional since 2026-10-16: the root's flags cannot gate
it, and an idle pass's flush measures a few hundredths of a millisecond
against a five-second cadence, recorded as a `DEFER` below. See
`doc/history/verification-record.md`.

- Stage 2b of the cluster protocol note adds four `XXX` lines: a pass whose
  source master is a remote element runs live rather than snapshotting on a
  connection device, a pass on a device opened read-only refuses, with a log
  line, since nothing below it consults the open mode, and
  `hammer2_sync_insert()` refuses with `EIO` a block beneath an inode whose
  data is embedded, where the carried create would take the embedded bytes
  for a blockset, with a log line;
- a file the master grew between its directory's scan, which replaces the
  inode, and its own reaches that insert, and a remote master can feed one
  on purpose.

A fifth drains the deferral list when a root scan fails other than by
`EAGAIN`: the carried loop leaves the list to the next pass, which is
harmless over the live PFS and is not over a snapshot, whose PFS the pass
deletes, and the next pass's drain allocated an XOP on an inode of that
freed PFS (a scanall feed refused under the pass, the sync thread's fault in
`hammer2_trans_sub()`).

Two more `XXX` lines print, under `hammer2_debug` 0x8000, each key the pass
keeps on the slave because the slave's copy is newer than the source or
absent from the snapshot, with both tids, which the wire harness counts
after a resumed pass.

- Two lines under the same bit bracket the snapshot form, `begin` before the
  stale snapshot's delete and `end` after the pass's own snapshot's delete
  is tried, printed whether or not the lock admits it, so the span from the
  verdict to `end` holds that delete and, on a verified pass, the target's;
- the pair is what the tree arm of `cluster-sync.sh` times against the
  thread's cadence.

Three more `XXX` lines time the root scan under the same bit, two locals and
the comment at the XOP start, printing the start's time, the time to the
first collect, the merge's time and the FIFO's final size on the root scan's
line.

Eight more: the debug build's knob that starts a pass as if the rescan set
had overflowed, the source's last key kept for the sweep's destroy line
(two), the highest root key a pass that compares every inode has deferred,
which a root rescan defers only above, a stamp that found no element or
failed counted as a failed key (two), a slave root chain the scan's entry
did not find counted as a failure, and the debug build's knob that fails the
root stamp of a round that acted on nothing.

Seven more for the scan's parent deleted while the insert or destroy helper
had it unlocked, which the flusher's collapse of an indirect block into its
own parent does and which faulted the thread in `hammer2_chain_repparent()`
on the climb that followed: the scan's test, which ends the scan failed, the
insert's and the destroy's two, and the debug build's knob that runs that
collapse in the insert's window, its function and its two calls.

- Seventeen more for 1a of the design note's "The walks a one-file pass
  repeats": on a snapshot pass the root rescan after the deferral drain is
  replaced by the root's stamp alone when the root scan reached the end of
  both key spaces, and by the rest of the scan from the lowest key neither
  cursor compared when the deferral cap stopped it, behind `sync_walks`;
- the deferral list's fields that carry the root scan's end, resume key and
  kept count between the pass's calls, the pass's choice and its markers
  around the root call, the scan's first key on both cursors, the stamp-only
  entry and its label, the cap's resume point and its two helpers, and the
  parameter read once a pass.

- Twenty-five more for 1b of the same section: a verify round after the
  first compares again only the root keys the round before it replaced,
  inserted, destroyed or deferred, one bounded root scan per key, when the
  rounds' conditions and C_N hold, C_N being a remote element registered at
  the pass's start and at the choice with no slot detached between, the
  detach count read a third time at the verdict, which ends a pass
  `detached` when it moved;
- the key sets and their recording, the scan's last key on both cursors, the
  per-key loop around the carried root loop, the choice and its reasons, the
  verdict's reading, and, in the debug build, `sync_narrow_alter`, the
  narrowing's control;
- and, under `HAMMER2_LOCKDEBUG` alone, the count of each thread's verified
  snapshot passes, printed at each snapshot pass's begin with the cut of the
  last pass that reached its verdict;
- and the thread's own flush of its element refreshes that element's
  blockset slot, which a snapshot copies, as a frontend inode flush does;
- and the source snapshot's call passes lever 2's `struct hammer2_snapgen`,
  the target's passes none;
- the pass drops an adopted generation when either slot was attached again,
  prints what the cut read as its `syncsnap: prune` line, and adopts the
  candidate only when it verified, no leg refused and both slots are as they
  were at the capture;
- the debug build's `sync_veto_hook` spent at the source capture, the
  writer's hold, and the reattach the guard is driven by;
- and lever 2's skip under `sync_prune` or on a lease replica: the threshold
  set to the last verified generation on an eligible pass, the merge's range
  arm, which moves the slave's cursor past a range record in one lookup and
  fails the scan on a slave chain that overlaps one, and the `syncsnap:
  ranges` line every pass prints.

Five more for stage 3.2.1 of the lease note: a pass that finds the target
snapshot kept from an unfinished pass starts as rescan-all, since a
restarted thread has lost the rescan set and an inode the flush raised to
its source's tid over a kept key would read equal for good, and a pass that
kept a key the snapshot lacks does not read as verified, counted apart from
a key kept as newer, which ends neither the rounds nor the verdict.

The live pass is refused on a lease replica (`hammer2_sync_pass_live()`, I2
of the lease note's section 11) at the snapshot pass's three returns to it
and at the thread's own pass under `sync_snapshot=0`, since its source, the
holder's element, writes throughout the term, with the debug build's
`sync_lease_live` as the control.

One more `XXX` line for row 7: a lease replica commits its own device when
its pass verifies, through `hammer2_fsync_commit()`, since the pass's flush
writes no volume header, with the PFS's error sequence read on the thread's
own cursor, since the PFS sync returns none of its flushes' errors and no
descriptor of a read-only replica advances the sequence.

- Row 8's rollback: `hammer2_sync_pass_p3()`, ahead of the holder's skip,
  runs the pass from the element's target with the keep arms off and an
  inode the element changed at or past the recorded cut compared, until a
  round acts on nothing, and answers the election;
- a pass ends at its round when a rollback is asked of its slot, and a
  credited verdict deletes the target before the level is recorded (M1'),
  and from a source on another host raises the PFS's inode allocator to the
  snapshot root's `pfs_inum` before the level.

- Rule 2's demotion: a lease replica whose own record is held asks its
  source slot's record by LEASEREC before the idle test and runs no pass
  while no later holder answers;
- when the source holds a later data term it promises that term (rule 3) and
  runs its first round as the rollback's, from the cut its record holds.

## `kern_dmsg.c`

- DragonFly's `sys/kern/kern_dmsg.c`, the dmsg message core, carried whole
  with thirty-eight `XXX` lines: `kdmsg_iocom_shutdown()`, which lets the
  message lock go around a shutdown of the socket, `kdmsg_msg_alloc_open()`,
  which makes a transaction only where the writer thread will still end it,
  `kmalloc`/`kfree` on `hmalloc()`/`hfree()` at ten sites, the `kdmsg_debug`
  sysctl as a module parameter, `ticks` as `getticks()`, `RB_ROOT` as the
  vendored `BSD_RB_ROOT`, `%jx` as `%llx`, the include block, and four of
  behavior: `kdmsg_iocom_reconnect()` shuts the descriptor it is replacing
  down before waiting for the threads, since the read thread leaves
  `fp_read()` only on data, EOF or that shutdown and the wait is an
  uninterruptible sleep inside an ioctl;
- the reader verifies both CRCs of a frame on a connection whose peer
  announced `DMSG_SPAN_PROTO_2` and ends the connection on a mismatch, stage
  1 of `doc/CLUSTER_PROTOCOL_DESIGN.md`;
- the reader ends a connection on a frame in the HM2 space when its peer
  announced nothing, that space being `PROTO_2`'s vocabulary;
- and the reconnect clears that protocol flag, which is the connection's and
  not the device's;
- the reconnect calls the caller's hook at the descriptor swap, with the old
  threads reaped, the new ones not yet made and `msglk` held, stage 5.5 of
  the note, and `kdmsg_msg_write_locked()` is extern for a caller that
  queues under its own hold;
- the writer calls the shim's `hammer2_ctl_closewait()` before it dequeues a
  message, 0 unless a control build sets `HAMMER2_CLOSEWAIT`;
- and, carried as DragonFly wrote it, its `7a91466016` (bug 3435), which
  publishes the `LNK_CONN` state and drops `conn_state`'s reference under
  `msglk`, starts no `LNK_CONN` once the writer has set `EXITNOACC`, and on
  a `DELETE` clears `conn_state` only while it is still the callback's own
  state: without it, a link whose socket closed before its `LNK_CONN` was
  queued left that state allocated, and the next link's overwrote
  `conn_state`.

- The reconnect's shutdown was written here independently of DragonFly's
  `bcbcc84a90` (bug 3434), which shuts the descriptor down inside the wait
  loop because a second reconnect may replace the connection while the first
  sleeps;
- here the link's work item is the one caller, so the shutdown before the
  loop is not replaced;
- and `kdmsg_state_cleanuptx()` runs the abort DragonFly defers to it after
  a state's first `CREATE` only, not a reply's, since after any later
  message it is another thread's abort, still running, and the state's
  callback would run on the thread writing the message, under that thread's
  locks

## `hammer2_iocom.c`

- DragonFly, carried, with forty-six `XXX` lines: the FreeBSD port's
  `hammer2_chain_next()` without `key_beg`, the node name from `utsname`,
  the include block, and the cluster protocol note's stages 1 and 2: the
  peer's `LNK_CONN` announcing `DMSG_SPAN_PROTO_2` sets the connection's
  flag, a `PROTO_2` span is admitted beside `PROTO_1` and kept in a
  per-device span table, with its count and its lock, printed under
  `hammer2_debug` 0x0100, the table is emptied with the span's `DELETE` and
  with the connection, the kernel's own `LNK_CONN` and spans announce
  `PROTO_2` since the kernel serves the HM2 space, every frame in that space
  goes to `hammer2_remote.c`, the per-frame `RCVMSG` print is debug-gated,
  and the server is initialized, closed to new requests and drained before
  the message threads are stopped at a teardown or replaced at a reconnect,
  set awaiting by the hook the reconnect calls at the descriptor swap and
  reopened only when the new connection's peer then announces `PROTO_2`,
  since the old connection's peer could otherwise reopen it before the swap
  (stage 5.5), and freed after the reader is gone;
- the callback that reads the peer's `LNK_CONN` is installed before the
  reconnect starts the reader, where upstream installs it after, since a
  `LNK_CONN` already in the socket was otherwise answered with no callback
  and its `PROTO_2` never read, and a control build holds the reconnect a
  second at that point;
- the remote element's registration and keepalive are enabled only after the
  kernel's own `LNK_CONN` is queued, which that hold showed a span read
  first could precede;
- and two in `hammer2_update_spans()`, which upstream carries as written:
  the loop skipped a non-inode with a `continue` that never advanced the
  chain, and read the data of an inode whose read had failed, and the jump
  taken when the super-root has no chain passed the inode unlock;
- and a link attempt for stage 5: `hammer2_cluster_reconnect()` hooks the
  attempt on the device and queues the device's work item, which takes
  `hammer2_mntlk` by try-lock, quiesces the old link with it held and runs
  upstream's body, now `hammer2_cluster_tail()`, since the `cluster_fd=`
  intake holds the lock and the quiesce took it again on the same task,
  hanging the mount, and the teardown unhooks a pending attempt before its
  quiesce;
- and the attempt's PSK handshake, refusals checked before anything is torn
  down, the request submitted to `tlshd` through the kernel's handshake
  upcall where the kernel has it, the done callback queuing the work, which
  ends a failed, timed-out or unadmitted attempt with a named line, and the
  teardown canceling a pending request before its wait;
- the reader that dispatches a TLS link's records by type is `fp_read()`'s,
  in `hammer2_os.h`;
- and stage 5.5's record of what the link proved, staged by the work item
  and installed by the swap's hook, which keeps a span of an unproved
  cluster id out of the table, announces only proved cluster ids, and sends
  a `VOLCONF` row only for one, choosing the connection, the row and the
  queue within one hold of `msglk`, which closes the interlock upstream
  marks `XXX` there;
- under `HAMMER2_LOCKDEBUG` the link work holds after its quiesce and the
  `VOLCONF` send between its alloc and its queue for stage 5.5's controls,
  the send printing a line when the circuit it queues on is already dying;
- and `hammer2_link_binds_key()`, whether the link bound a cluster id by its
  key, which a plaintext link never does, the lease commands' admission;
- and a lease replica's renewal, a `LNK_PING` transaction carrying its
  record, handed to `hammer2_remote.c` by a case ahead of the default arm,
  any other ping answered `NOSUPP` as before

## `hammer2_ccms.c`

DragonFly, carried, the state machine whole. The lockdep
`LOCKENTER`/`LOCKEXIT` annotations are dropped; `panic()` becomes
`hpanic()`, which marks the device in error and returns, at four sites; and
the dead `int ccms_debug = 0` nobody reads is gone.

Three `XXX` lines: upstream's own inside `ccms_cst_uninit()`, and the two
bad-state arms of `ccms_thread_lock()` and `ccms_thread_lock_nonblock()`,
which return after `hpanic()` rather than falling through to release the
spin a second time, upstream's `panic()` never having returned.

Its four `ssleep()` calls are the primitive the shim already had for it: a
sleep that releases the CST's spin, which works because that spin is a
`rw_semaphore` here and may be released, FreeBSD's choice whose `sx(9)`
sleeps too.

Behind `HAMMER2_CCMS_LOCKTEST`, 105 lines of this port's own: two kernel
threads that take the lock so lockdep can see its class, started and stopped
from `hammer2_module_init()` and `hammer2_module_exit()`; a default build
compiles none of it

## `hammer2_inode.c`

FreeBSD port; carried, `hammer2_inode_create_normal()` with the owner rule
written against the idmap.

- `hammer2_igetv()` is this port's, written on `iget5_locked()`, and its
  atime is reported, and a read's stored, under the `HAMMER2_ATIME` gate the
  three BSD ports carry, since HAMMER2 does not maintain atime and DragonFly
  reports the mtime in its place;
- it gives a device node, fifo or socket `init_special_inode()` with the
  device number the create stored, where until 2026-10-17 every type but a
  directory and a symlink took the regular-file operations.

`hammer2_inode_get()` releases and retakes the holds of every element but
the caller's own, marked `XXX`: the synchronization pass puts its slave
chain there locked and not held, and the release of it spun forever the
first time the inode lock was contended, a hang the remote element of stage
2b exposed.

A caller naming its element, the sync pass's live deferral alone, is not
made to wait: a held inode lock returns no inode, marked `XXX`, and the pass
leaves the key for its next pass.

It waited with its slave chain locked, as DragonFly's does, and a frontend
XOP holding that inode's lock runs every element in its own thread here, so
it waited on the chain: a deadlock lockdep cannot see, since the pass takes
the inode lock at subclass 1, reproduced once by a create under the idle
stamp's pass (2026-12-17) and driven by `cluster-sync.sh` `H2_LIVE_HOLD=1`.

- DragonFly runs each element in a worker and returns to the frontend at its
  masters' quorum, so its wait ends;
- and `hammer2_inode_create_pfs()` returns the error of its two early exits,
  a failed scan of the hash range and a range with no free key, where
  upstream returns no inode and no error, which the PFS create dereferenced
  and the snapshot reported as taken;
- and the order's parts here (`hammer2.h`): `hammer2_inode_order_check()`,
  the debug build's falsifier called from `hammer2_chain_modify()`, the
  `hammer2_xop_order_init()` call on each new inode, and
  `hammer2_inode_chain_flush()` starting the flush of any inode but the PFS
  root with the ordered flush descriptor, marked `/* Linux */`;
- `hammer2_checkpath()` reruns a step on EDEADLK under the ancestor's order;
- the debug build holds a create before and after its inode's modify for
  lever 2's writer controls;
- `hammer2_inode_repoint_deleted()` is this port's, the snapshot pass's
  counterpart of the repoint upstream's deferral gets from
  `hammer2_inode_get()`: it points an inode's element at the chain the pass
  inserted when the chain the inode holds there is deleted, trying the inode
  lock only;
- a create whose number a file has, in memory or on media, is refused
  without touching that file, marked `XXX` twice, where upstream asserts it
  cannot happen;
- and, for the sync's queue, a changed inode no other has to go with put on
  a list of its CPU (`hammer2_soloq_move_locked()`), and one made and
  removed between two syncs dropped from the queue
  (`hammer2_inode_discard()`);
- and an inode of a PFS with one local master put into the index and taken
  out of it by the sync without an XOP (`hammer2_inode_alone()`)

## `hammer2_vfsops.c`

- FreeBSD port, with DragonFly's sync-thread lines restored in
  `hammer2_pfsalloc()`, `hammer2_pfsdealloc()`, `hammer2_pfsfree()` and
  `hammer2_pfsfree_scan()`, the last freezing the threads before its sync
  rather than after, marked `XXX`, and deleting the snapshot a frozen
  thread's last pass could not, under the mount lock that refused it,
  `hammer2_pfsfree_scan()` clearing the PFS from every chain in memory under
  its root before the root is dropped (`hammer2_pfs_unbind_chains()`), since
  a chain the last sync could not flush outlives its evicted inode,
  `hammer2_pfsdealloc()` freeing the removed element's name, which upstream
  leaves to a teardown that never runs for a PFS freed at its last element,
  and its `debug` tunable and `sync_snapshot`, the synchronization pass's
  source (1, the default since both kernels read it clean, a snapshot of the
  master element; 0, the carried live pass, kept as the fallback) and
  `sync_walks`, the root rescan a snapshot pass makes after its deferral
  drain (1, the default, the root's stamp alone or the rest of a capped
  scan; 0, the carried rescan, kept as the comparison and the control), as
  module parameters, and in the debug build `sync_assert_cn`, which asserts
  C_N for a local cluster the tree arm keeps unmounted, and
  `sync_narrow_alter`, 1b's control;
- the PFS half and the recovery carried, the module entry, globals, mount
  path, mount helper, evict_inode, and sops this port's.

A rewrite with a carried body, since Linux redistributes `hammer2_mount()`
across four `fs_context` callbacks.

- `folio_changed` and `iohash_waits` are exported read-only beside
  `data_rewrites`, the first counting a block that changed between the write
  XOP's two reads of it and the second counting an acquisition of the
  device-wide io hash lock that had to wait;
- `->freeze_fs` and `->unfreeze_fs` are this port's, canceling the syncer a
  VFS freeze cannot see, and the comment there records the wedge they were
  wrongly withdrawn for and the probes that cleared them.

For stage 2b of the cluster protocol note, six `XXX` lines: the mount and
unmount accounting skip a connection device, `hammer2_pfsfree_scan()`
detaches a PFS's remote elements before its last local device leaves, a
read-write mount or remount is refused while a remote element is registered,
under `hammer2_mntlk`, and `hammer2_pfsalloc()` starts no synchronization
thread on a remote element's slot, which the remote host writes.

One more refuses any mount of a PFS named as a synchronization pass's source
snapshot, which the pass reads as immutable and a mount would hold against
the next pass's delete of it.

- Two more read a lookup's inode only when its read left data, where
  upstream reads through NULL after an I/O error: the search for a PFS by
  label stops at an unreadable inode, which the error print after it names,
  and the recovery scan returns the inode's error as it does for an indirect
  block;
- and `hammer2_fixup_pfses()`, run on every read-write mount, skipped a
  non-inode under the super-root with a `continue` that never advanced the
  chain, as upstream's span update does.

Three more for stage 5's link attempt: its state initialized once the
volumes are read, before the first failure path that tears the device down,
its mutex destroyed with the device, and the `cluster_fd=` intake's error
printed with the mount completing without a link.

The link's TLS is this port's: the `cluster_tls_timeout_ms` and
`cluster_tls_required` module parameters and the `cluster_tls`,
`cluster_tls_role`, `cluster_tls_keyring` and `cluster_tls_key` mount
options, which the `cluster_fd=` intake passes on, and `cluster_tls_clid`,
which binds a cluster id to the key before it (stage 5.5), and under
`HAMMER2_LOCKDEBUG` the `link_hold_ms` and `volconf_hold_ms` parameters
stage 5.5's controls hold the link work and the `VOLCONF` send with,
`seek_hold_ms`, which holds a seek after it reads `i_size`,
`pfsalloc_hold_ms`, which holds `hammer2_pfsalloc()` between its walk of the
PFS list and its join, the control for the PFS create's hold of the mount
lock, `pfsalloc_walk_hold_ms`, which holds inside that walk for the
snapshot's registration control, and `snapshot_hold_ms`, which holds the
snapshot ioctl between its sync and its flush transaction.

- Every PFS superblock takes a reference on its device's bdi rather than a
  bdi of its own, so the reserve check counts every PFS's dirty pages
  against the free count they share;
- each device keeps an RCU list of the mounted PFS mastered on it, linked
  beside the mount helper's and a late element attach's `mount_count`
  increments and unlinked at unmount, so a cluster mastered on two devices
  is counted on both.

- Four more in `hammer2_vfs_sync_pmp()`: before stage 2 flushes the PFS root
  it checks, under the root's lock, whether the root went back on the SIDEQ
  after stage 1 processed it, and if it did restarts stage 1 with the root's
  dependency group marked PASS2, up to eight times in one sync, and on the
  next restart moves that group to the SYNCQ before it lets go of the lock,
  so every frontend that locks the root waits until stage 2 has flushed it;
- a sync no longer writes a root entry ahead of the inode it names, and
  restarts for the root at most nine times;
- in the debug build `rootsync_mode` 0 is upstream's flush, the control,
  `rootsync_free` sets the bound, `rootsync_hold_ms` holds stage 2 so a root
  operation can be aimed inside the window, and the `rootsync_*` counters
  read the restarts and the hold.

- Two more for a cluster slot an element's departure left empty, which a
  rejoining element does not refill: `hammer2_pfsalloc()` starts no
  synchronization thread for it, where upstream starts one that no teardown
  stops and the PFS is freed under, and `hammer2_pfsfree()` stops the thread
  of every slot, not only those `nchains` still counts;
- and lever 2's attachment counter, from which the local join draws a slot's
  instance;
- and the `sync_veto_hook` knob, lever 2's leg controls;
- and `sync_prune`, lever 2's skip, 0 by default and declared unsafe, so
  that setting it taints the kernel;
- and the PFS's transaction id raised by each element `hammer2_pfsalloc()`
  attaches, past its root's tid and its root's block table, where only a
  mount of the PFS seeded it and a synchronization thread on an unmounted
  cluster took its snapshot's cut from an id below every key;
- and, under `HAMMER2_LOCKDEBUG`, `lease_grant`, which grants a term to a
  mounted PFS named by its label until the lease commands exist, and
  `lease_persist_hold_ms`, which holds between the grant's commit and its
  answer;
- `lease_ask`, which sends one lease command for a PFS named by its label
  over its device's link, and `lease_elect`, which runs an election for the
  mounted PFS of that label's cluster until section 7's demotion calls one,
  `lease_elect_hold_ms`, which holds an election after its gather, and
  `lease_plaintext`, which admits a plaintext link to the lease commands so
  a harness playing the peer reaches them;
- `hammer2_dev_flush_failed()` marks the device when a cache flush of the
  volume step fails, and the debug build's `fail_cache_flush` fails one,
  before the header or after it;
- and, under `HAMMER2_LOCKDEBUG`, `sync_lease_live`, which lets a lease
  replica run the live pass again, the control for the lease note's I2, and
  `lease_renew_hold_ms`, which holds a lease replica's next renewal once;
- `lease_p3_ms`, the rollback's bound, and `hammer2_pfs_raise_tid_cut()`,
  which raises a PFS's transaction id past a cut and its element root's
  newest;
- and `hammer2_pfs_raise_inum()`, which `hammer2_pfsalloc()` calls to read
  the next inode number as an element joins, where upstream reads it at the
  PFS's mount, and there too the root's settings are taken from a local
  MASTER until a mount reads them, one `XXX` each;
- the debug build's `inum_seed` at 0 is the control;
- and, under `HAMMER2_LOCKDEBUG`, `sync_round_hold_ms`, `lease_p3_hold_ms`
  and `lease_rec_lost`;
- and a recovery that fails puts the device in error and refuses the mount
  or the remount, where upstream mounts the volume, with the scan keeping
  each error it meets;
- and a lease member's read-only mount and its read-write to read-only
  remount call `hammer2_lease_reregister()`;
- and, under `HAMMER2_LOCKDEBUG`, `fail_lease_at`, which names one phase of
  the next election (`prepare`, `persist`, `grant`) at which the candidate
  prints its term and holds 120 s for a power cut, clearing itself as it
  fires;
- and `hammer2_voldata_modify_head()`, for a change of the header ahead of
  its cluster rows, after which the volume step writes the header's two ends
  and not all of its 64 KiB;
- and a sync's threads each take a run of inodes that has an index block of
  its own, and put in, take out and flush those (`hammer2_sync_queue()`);
- and, for a volume where a program calls `fsync`, `hammer2_save_work()`,
  which sends an eighth of what small files have grown by,
  `hammer2_sync_files()`, which writes the files of a big group ahead of its
  commit, and `hammer2_sync_leave()`, which leaves a small group with a far
  grown file to the syncer's own round;
- `-o savelog` puts a log for small saves into the four zones' spare blocks
  (`hammer2_savelog.c`): `hammer2_vfs_sync_pmp()` holds `save_gate` against
  savers, writes every dirty page of a file that has a record, and commits
  nothing while one is left out; the header's version is then
  `HAMMER2_VOL_VERSION_OPTIONS`, which others refuse;
- `-o emerg` sets emergency mode on the device, where upstream's and the BSD
  ports' `HMNT2_DEVFLAGS` leaves its flag out and the option does nothing
  (`hammer2_mount.h`, marked `XXX`)

## `hammer2_strategy.c`

- this port's;
- `hammer2_dedup_clear()` carried, `->readahead` hands each block of the
  window to a worker, or reads a window of one block or less in its caller
  unless an advisory call made it, one strategy read filling every folio of
  the block the window holds, and the write XOP hands the core a whole-block
  folio's address rather than a copy, sampling every folio it reads around
  the read so a folio changed under the core is counted rather than argued
  about;
- the write XOP completes its folio at the last cluster element, after every
  element has written it, marked `XXX`, where upstream's first completing
  element lets the rest skip the write;
- a folio read that fails prints, under `hammer2_debug` 0x0100, what each
  cluster element fed, so a failure on a cluster names its element;
- a file folio may hold several blocks, a word in `folio->private` naming
  the dirty ones and those out, the last of which ends its writeback;
- a block is sent to the device from the folio itself where that saves a
  copy, and its check code comes from a vector form of XXH64 where the
  machine has one and it is faster;
- `hammer2_folio_map()` marks which blocks of a folio changed, and a folio
  with no map is dirty whole;
- `hammer2_write_direct()` is the write that sends a block from its folio,
  and only a whole 64 KiB block under XXH64 takes it;
- a small block is compressed into a buffer of its own size;
- with `-o pagesums` the 56 bytes behind a data block's XXH64, which
  DragonFly leaves 0, hold sixteen sums of 28 bits (`hammer2_page_sums()`,
  layout in `hammer2_disk.h`), and a cold read of one page reads that page
  alone (`hammer2_ra_direct()`). Without the option they are written as 0;
- the blocks of the device's page cache count among the writes under way as
  those sent from their files do

## `hammer2_vnops.c`

- this port's, `->fadvise` counting a `WILLNEED` on its inode while it runs
  so the window it makes is read by a worker and the call does not wait, the
  reserve check summing the dirty pages of every PFS mastered on each of the
  checking PFS's devices (`hammer2_pfs_dirty_bytes()`), a write promoted
  within twice the reserve running fsync's commit without a lease holder's
  wait for a replica (`hammer2_fsync_file()`), the readdir position
  advancing past an emitted entry so a scan ended by an error does not hand
  the next getdents(2) the same entry;
- `->lookup` is upstream's `hammer2_lookup()` with the dcache's own cases
  and the nameiop pre-checks dropped, the seven operations tables have no
  BSD counterpart, a vnode taking its vop vector from the mount rather than
  from its type, `hammer2_zero_tail()` waits for a folio's writeback before
  zeroing it, since the write XOP hashes the folio itself, `->bmap` is built
  on the carried `hammer2_xop_bmap()`, which FreeBSD's port asks a block at
  a time through `FIOSEEK*` and the kernel's `vn_bmap_seekhole()`
  (DragonFly's, NetBSD's and OpenBSD's refuse those ioctls), and `->llseek`,
  which Linux reaches through the whences of `lseek(2)`, on a walk of the
  file's blockref arrays (`hammer2_xop_seek()`) for a cluster of local
  elements, several MASTERs answering only where their walks agree
  (`hammer2_seek_vote()`), and the carried `hammer2_xop_scanall()` in
  bounded chunks for a remote element or a range the walks disagree on, with
  the page cache's dirty and writeback tags for blocks not yet in the tree,
  under `i_rwsem` shared for the whole seek;
- `->getattr` is on all four inode tables, including the symlink one, since
  a symlink's target past `HAMMER2_EMBEDDED_BYTES` owns a data block,
  `->fallocate` is marked `XXX` because no BSD port carries the vop at all:
  on this format a write whose block is all zeros is not stored, so a hole
  and a zeroed range are the same thing and a punch is a zeroing that
  deletes the chain, and `->fiemap` is built on the seek's tree read,
  reporting a compressed block `ENCODED` and a dirty one `DELALLOC`;
- `->setlease` is the kernel's `generic_setlease()` on the file and
  directory tables, since 7.2 refuses every lease and delegation on a
  filesystem that leaves it unset;
- a device node, fifo or socket gets the kernel's own file operations from
  `init_special_inode()` and its device number from the `rmajor` and
  `rminor` the create stored, as DragonFly gives a device node the spec
  vnode ops and a fifo the fifo ops;
- `->update_time` on all four inode tables stores the stamp
  `file_update_time()` asks for, from the one clock every stamp here is read
  from, since the kernel's own reading runs ahead of it by the multigrain
  floor and a write through a mapping otherwise never reached the media
  (`doc/README.porting.md`, "One clock for every time stamp");
- the rename hands its XOP the number of the inode it replaces, and marks
  the group of a directory that changes its parent so that a sync restarting
  takes it with any later move;
- the lookup by name reruns on EDEADLK under the order of the inode the
  collect stopped at, and the unlink holds its target's order with the
  directory's through the collect and releases it before
  `hammer2_inode_get()`;
- `hammer2_enospace_dirty()` writes everything dirty back and judges again
  before a write is told the volume is full;
- `hammer2_folio_break()` puts block folios in the place of a clean larger
  one ahead of a store through a mapping;
- `->get_unmapped_area` asks for an address one entry can map 2 MiB at;
- `hammer2_save_wait()` makes a write of new data wait, for a second at the
  most, while programs that save share the device and more than a second of
  its work is unwritten, by the device's own count of its speed
  (`hammer2_dev_second()`)

## `hammer2_io.c`

- hash and dedup halves carried;
- OS half written on the page cache;
- a connection device's block is fetched from the peer before any lock and
  held in the dio's buffer, and its creation and its write are refused,
  three sites marked `/* Linux */`;
- a commit writes the dirty blocks of the device itself, a request for each
  run of bytes (`hammer2_dev_write_start()`);
- `hammer2_bio_wait()` is `submit_bio_wait()` without the timer the kernel
  arms for each request;
- a reference that is not the last is dropped without the lock, and never
  while the block is dirty (`hammer2_io_putfast()`);
- a part of a block that is marked changed is not marked again;
- a block given up before it was written is taken off the mapping's list of
  dirty folios (`hammer2_io_forget()`);
- a commit passes over a folio whose blocks no table names yet, flagged by
  `owner_2`, and does not wait for one, and writeback sends the data among
  them on by `hammer2_dev_write_ahead()`

## `hammer2_remote.c`

- this port's;
- the HM2 XOP API server of `doc/CLUSTER_PROTOCOL_DESIGN.md`, stage 2a: a
  `PROTO_2` peer's read requests, queued by the reader thread to a
  per-device ordered workqueue, run the carried storage functions on a
  handle whose one element is this device's, with the inode found by number,
  no inode dependency taken and `hammer2_mntlk` held for the request so its
  PFS cannot be freed under it, each fed chain one reply frame under a
  window of sixteen, and the final error on the transaction's `DELETE`;
- and the client side of stage 2b: a connection device per `PROTO_2` link
  whose chains are proxies for the peer's, each block stashed by its feed
  and fetched again by handle when a later load needs it, the remote storage
  function the XOP loop runs for a slot on that device, each proxy classed
  for lockdep apart from the media's chains at its level on the peer, the
  work item that registers a master's admitted span as an element of a PFS
  with a local element and detaches it when the span, the link or the local
  device goes, and the keepalive on a work item of its own, a `LNK_PING`
  transaction every half of the bound whose refusal is the answer, a ping
  unanswered for the bound ending the link by the reader's own shutdown.

- The server sets the handle's `chk_mask` as the XOP loop does, since the
  retire drains only the FIFOs it names and a request ended early otherwise
  kept a reference on every chain it had fed;
- the client's `DELETE` goes out on a link already ended, since the message
  threads free a state only once both directions close and the exiting
  writer waits for every state, so a withheld `DELETE` wedged the redial and
  the unmount behind it;
- and a request on a link whose reader has exited is refused at once rather
  than at the writer's next half-second tick.

- Since stage 5.5 the server serves a mounted PFS only when the link proved
  its cluster id and an enabled `copyinfo[]` row names it, and an unmounted
  one only as a snapshot that link took, found by the snapshot's own cluster
  id;
- registration requires the row's `remote_pfs_type` to be MASTER and the
  cluster id proved;
- SNAPSHOT is served only from a mounted MASTER element, the server naming
  the snapshot `<label>.h2sync-peer` and keeping one per source on a link,
  and SNAPDEL deletes the link's own snapshot found by its cluster id.

No BSD tree has a remote element; a registration draws the slot's attachment
instance from the same counter as the local join.

- Under lever 2 the server's snapshot runs the master's own capture and
  sends its generation on the closing frame only when every leg passed;
- a scanall `CREATE` in the 192-byte long form carries a threshold the
  server honors only when this link was sent it as a candidate for the
  scanned snapshot's source under the same attachment and it is not past
  that snapshot's own candidate, and the ranges below it go out as
  unresolved indirect records, which the client accepts only under the
  threshold it sent;
- the debug build takes `sync_veto_hook`'s queue and count values for a
  peer's snapshot, so a run can make the master's own legs refuse a
  candidate;
- and the lease grant of `doc/LEASE_PROTOCOL_DESIGN.md` section 2, which
  refuses a term not above the cluster's record or more than 65,536 above
  it, writes it into every row naming the cluster on the PFS's device and
  answers only after the PFS sync has committed it, reading the PFS's error
  sequence since that sync returns no error of its own;
- and the lease commands of section 12, LEASEREC and LEASETERM, served under
  `hammer2_mntlk` only on a link that bound the cluster by its key, from a
  peer a row admits as a MASTER whose span on the link is one, each carrying
  the asker's record, raising the receiver's term toward it by at most
  65,536 after a term request's grant is decided (section 3, rule 3), and
  answered with the receiver's record and a wire code;
- and `hammer2_lease_ask()`, the client;
- and `hammer2_lease_elect()`, section 3's election with two masters: the
  peer's record gathered by LEASEREC, rule 3 on each reply, no term moved
  below a majority's records (rule 1), the compare with the lower `pfs_fsid`
  winning a tie, one past the higher term granted to itself and asked of the
  peer by LEASETERM, and with a majority's grants the held record committed
  by the grant's route, the PFS found again by the election's ticket after
  each ask;
- and the renewal of section 8: a lease replica's record sent on a
  `LNK_PING` transaction every quarter lease by a work item of its own,
  which finds the replica's PFS under a try of `hammer2_mntlk` and never
  waits for the last answer, the holder's answer from a clock published
  under RCU by the one writer of `lease_holder`, with an anchor per member
  by the key serial its election counted, and the reply-only record of the
  holder's term, state and lease length, sent with `CREATE` where the state
  has none;
- and the holder's bound: its lease ends `L` after the newest anchor a
  majority counting the holder shares, the grant's request time being the
  first anchor, a renewal at or past the bound refused and anchoring
  nothing, and the bound announced once by a delayed work item the clock's
  teardown disables before the clock is freed;
- and row 8's promotion: a mount's election that won its term, where the
  element's device lists its target, raises the transaction id past the
  element root's newest, asks the slot's thread for the rollback and waits
  with `hammer2_mntlk` let go, bounded by `lease_p3_ms`, deletes the
  verified target, and after the held commit raises the id past the recorded
  cut (rule 1);
- under `HAMMER2_LOCKDEBUG`, `lease_rec_lost` answers each lease command
  with a zero record;
- and `hammer2_lease_reregister()`, which asks again for the spans of a
  lease cluster whose local element holds no open link's slot, since a peer
  sends its spans once when the link comes up;
- and `hammer2_lease_source_rec()`, the LEASEREC a demoted holder asks of
  its source slot;
- and the election's three `fail_lease_at` sites: after its gather, after
  its own grant, and after a majority's grants are counted

## `sys/dmsg.h`

- DragonFly's `sys/sys/dmsg.h`, the dmsg wire format and the kdmsg kernel
  structures, carried with twenty-one `XXX` lines: `uuid_t` as `struct uuid`
  at five fields, the include block, the two `_KERNEL` guards opened, the
  two stage 1 of the cluster protocol note added, `DMSG_SPAN_PROTO_2` and
  the connection flag `KDMSG_IOCOMF_PROTO2`, and stage 2's three, the
  comment opening the HM2 XOP API and its two frames in the message union,
  and stage 5.5's swap hook in the iocom and `kdmsg_msg_write_locked()`
  declared, and lever 2's three, the comments opening the long scan request
  and the feed's candidate flag and the long request's arm in the message
  union, and the comment opening the lease commands;
- the HM2 request and feed frames of stage 2, with the feed's end flag, a
  readdir's stopping key, a snapshot's candidate generation, the long scan
  request's threshold, the lease commands' indices, answer codes and the
  feed's answer field, and the call's tag and feed count that every reply
  frame echoes, are the port's own lines beside the carried ones

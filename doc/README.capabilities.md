# What HAMMER2 on Linux declares

This is the port's own statement of what it provides, for anyone who
builds above it. Each capability is declared at one of six levels
under one rule: the port is never reported as providing a guarantee
it cannot provide. The six levels and the capability names are the
vocabulary of the storage model of the first distribution built on
this port, used here because it is precise; nothing in this tree
depends on that model, and a consumer maps from this table to its
own. Every level below is read off a measurement in
`doc/history/verification-record.md` on the build the row names, and a row moves only
when a measurement moves it. Where a capability is not here, the row
says so and says what a consumer could compose above it.

The levels: native, provided directly with
documented semantics; composed, provided through an explicit lower
layer; emulated, implemented above the backend at a stated weaker
cost; limited, available only under stated constraints; unavailable;
and unsafe, possible but not acceptable for transactional use.

Measured on `artix-s6-kde` at 7.3.0-rc1 against the build the
0.9.0 row of `CHANGELOG.md` pins, unless a row says otherwise. The
kernel of record moved to 7.3.0-rc4 on 2026-09-26, to 7.3.0-rc5 on
2026-09-29, to the 7.3 release on 2026-10-19 and to 7.4 on 2026-12-21;
the rows below still
name rc1 where that is where the measurement was taken, since a reading
records the build it ran on, and a row moves only when a reading moves
it. The writing ioctls were a hand run on 2026-09-05 for these rows and
are still not a gate, since the fixture gate's images are read-only,
and what issues each of them now is in the last table of this page; the
fill, the round trip, the
closure and the PFS roots are fleet runs named in `README.testing.md`.

| capability | level | what backs the row | what would move it |
|---|---|---|---|
| Snapshot | native | `HAMMER2IOC_PFS_SNAPSHOT` created `SNAP1`; the live PFS was changed and synced and the snapshot still read the old content, mounted as a filesystem of its own (status, "The ioctls, and a snapshot read back on DragonFly") | nothing; a snapshot is one PFS, see ConcurrentSnapshot |
| WritableSnapshot | native | `pfs-domains.sh` takes a snapshot of a PFS root written here, mounts it read-write by label, changes one file in it and adds another; the live root's file reads unchanged here, and DragonFly checks the snapshot's 22 files against this side's manifest, reads the changed file apart from the live root's and finds the added file absent from the live root (status, "Verified again on `3d364be`") | nothing |
| Clone | native | the same object as WritableSnapshot: the snapshot is a full clone of the PFS root, sharing blocks by copy on write, and the run above is the measurement | nothing |
| Rollback | composed | nothing reverts a PFS in place; a generation rolls back by mounting another PFS by label, which `script/pfs-domains.sh` measures on both sides, and the model's boot contract chooses the label | an in-place revert is not in the format and is not planned |
| DurableCheckpoint | composed | the snapshot ioctl and a `sync`, whose flush writes the volume header last; `script/cut-flush.sh` measured what a cut flush leaves, the newest valid header (status, "A flush cut off, and what each recovery made of it") | nothing |
| AtomicNamespaceSwitch | unavailable | the port switches no mounted namespace; the model composes the switch at boot from mount by label (its section 27.10) | nothing on this side |
| DurableFlush | native | `->sync_fs` carried over the core's flush, and `->fsync` running the same commit after upstream's inode flush, since DragonFly's `fsync` stops at the inode and Linux's must survive a crash (`doc/README.porting.md`, "fsync commits the PFS"); the device flush through `blkdev_issue_flush()` at the volume flush, before the header and after it; the order the flush writes in was read from the block layer (status, "The order the flush writes in"); under load, `script/storm.sh` ran write-then-`fsync`, `fdatasync` batches and mapped writes together for 800 cycles on the debug and on the KASAN build at 7.3.0-rc5, every cell whole after a remount with the cache dropped, 0 failures on both (`doc/history/verification-record.md`, "The 800-cycle soak" and "The 800-cycle KASAN soak") | nothing |
| Deduplication | native | on by default and asked by the write path before every data block is allocated; a 4 MiB file written twice cost 64 blocks for the first copy and 2 for the second on a live mount, the data pseudo-random so no zero-elision, and `tmpfs` and `btrfs` both charge a duplicate its full price, which is what makes the reading specific to this port (`doc/history/verification-record.md`, "Deduplication, which was on by default and never run") | nothing; the heuristic table is upstream's |
| DataChecksum | native | XXH64 on every data block, verified on read; one byte changed in a data block was refused naming the check (status, "Media altered on purpose") | nothing |
| SparseRead | native | `SEEK_DATA` and `SEEK_HOLE` answer the whences of `lseek(2)` and `->bmap` is registered, so a tool that asks where the data is gets the offsets the media holds: `test/hammer2-seek.c` runs 144 checks on a live mount with `HAMMER2_LOCKDEBUG` and 139 without, and passes them, among them a file written and not yet synced, one written back and not yet flushed, a byte either side of a 64 KiB boundary and on it, a file shrunk and regrown, a write through a shared mapping with no `msync()`, a hole after 40 data blocks, and after every `SEEK_DATA` and `SEEK_HOLE` where the file position was left; the host's `tmpfs` passes its 124 (it has no compression phase, FIEMAP or `seek_media_only`), and before the 40-block file the guest's `tmpfs` passed its 101 and `btrfs` all but the two negative-offset `SEEK_HOLE` answers it gives as its own (1.0.85) (`doc/history/verification-record.md`, "SEEK_DATA and SEEK_HOLE: the file position, the inode lock and a scan per block", with the earlier "SEEK_DATA and SEEK_HOLE, and the block count that was not refreshed" and "SEEK_DATA on a file not yet written back called its data a hole", and for the written-back state and the counts above "A seek in the window upstream disabled FIOSEEKHOLE for"). On a PFS of several local MASTERs each master's blockref array is walked and the answer is given only where every walk agrees block for block (1.0.90), and a block the masters disagree on fails `SEEK_DATA`, `SEEK_HOLE` and FIEMAP with EIO rather than reading as a hole, as a read of it does (1.0.92), while a block a writeback has put on one master and not yet the next is answered, not failed: one held write measured at 1.0.93, and since then the call runs once more under the inode's order lock, which every change a local frontend makes to a tree holds across its elements (a synchronization thread's copy and flush, a flush of the PFS root, and a peer's write through the server path do not), so a stream of writebacks cannot fail it either: 331 calls beside one answered on the debug build and 1184 on the release build at 1.0.94, where 1.0.93's wait failed 153 of 228, each read by `script/cluster-quorum.sh` (`doc/history/verification-record.md`, "The order lock, and a flush that moved an inode's tid", "Two MASTERs walk the seek and the map, and agree or fall back to the scan", "A key the masters disagree on fails EIO" and "A write in flight is not a disagreement, and a stale slave under a partial write") | a hole is an offset no chain covers, which is the format's own answer; on several local MASTERs a disputed block fails EIO until the repair `doc/CLUSTER_PROTOCOL_DESIGN.md` describes (C12, C13) is built |
| MetadataChecksum | native | the same check code on every blockref, inode and indirect block; a volume header failing its CRC is not mounted | nothing |
| SelfHealing | unavailable | the inode's `ncopies` field is stored and set through the ioctl and nothing writes a second copy; a failed check is refused, not repaired. The mechanism the copies would use is now carried: a cluster may hold up to `HAMMER2_MAXCLUSTER` chains, `hammer2_cluster_check()` runs DragonFly's quorum passes over them, and `hammer2_xop_alloc()` allocates a FIFO per chain. What is missing is the writer that emits a second blockref for a block, which neither this port nor DragonFly has, the format's own comment reading "Up to 4 copies are supported. Not implemented." The two-chain state itself is reachable: a cluster is formed without `HAMMER2IOC_REMOTE_ADD` or `HAMMER2IOC_RECLUSTER`, by creating a second PFS with the first's cluster id and mounting both volumes' ROOT, which `script/cluster-sync.sh` and `script/cluster-quorum.sh` do | the write side is absent upstream too; the format's comment is DragonFly's, carried unchanged |
| Scrub | limited | offline only: `fsck_hammer2` over the unmounted volume, run after every fleet run on the host and on DragonFly; nothing scrubs a mounted volume | an online walk verifying every check code, which no port has |
| OnlineRepair | unavailable | nothing repairs a mounted volume | as Scrub |
| SpaceAccounting | limited | every `statfs` field checked against its source (status, "What statfs reports"); the free count moves at allocation and at the second bulkfree pass, not at a remove, so a removed file is counted until two passes have run; `script/bulkfree.sh` measured two passes returning a removed 800 MB set to the free count, each pass under a second on a 2G volume (status, "Space a remove does not free") | nothing; this is the format's accounting |
| MetadataAccounting | limited | `f_files` reports the inode count; data and metadata space are one pool, not the two the model's 27.5 asks a transaction to measure separately, and the reserve below is what keeps the flush's metadata allocatable | nothing on this side; the model measures headroom against the one pool |
| Reservation | limited | `hammer2_vfs_enospace()` carried, a twentieth of the volume set at mount, refusing a create, a rename, a link, a `write(2)`, a mapped write's fault (`SIGBUS`), an attribute change outside emergency mode and an `fallocate()` that can grow the file under it; a remove is refused only under a quarter of it and never in emergency mode, where the BSD ports refuse it wherever they refuse root's writes, so root can empty a volume root filled; a synchronization pass copies no new key and no data under six sixteenths of its own device's reserve and does not start under five; a fault is judged one folio at a time on the per-CPU dirty count, which leaves out fewer than `WB_STAT_BATCH` pages per CPU, the mapping's own among them; near the threshold the verdict is judged again on the exact dirty count, whose walk is taken only there, so an admission inside the counter's error is overturned where a 128 KiB `write(2)` under the same error would be (the counter's error grows with the CPU count, see testing); the dirty count is every mounted PFS's that will allocate on the checking PFS's master devices, so two PFS on one volume are judged on each other's pages and a cluster mastered on two devices is counted on both; `script/test-enospc.sh` is a gate with ten clean fills as root and as a user, every accepted file read back whole (status, "A full volume") | one reserve, not the model's three categories; a reserve per mount would be a mount option, and no consumer has asked for one |
| Quota | unavailable | the inode carries quota fields the ioctl reads and sets, and the core enforces none of them, on DragonFly either | upstream enforcement |
| Compression | native | LZ4 written here and read on DragonFly (`script/f4-roundtrip.sh`); LZ4 and ZLIB written there, and by `makefs`, and read here, block counts and checksums matching (status, "Compressed blocks" and "The same tree written by makefs and by the kernel") | a ZLIB block this module writes, read on DragonFly |
| Encryption | unavailable | the format has none | upstream |
| MultiDevice | native | `pfs-domains.sh` with `H2_PFS_VOLUMES=2`: a filesystem formatted across two 1 GiB images, mounted here by the device pair, `volume-list` reporting 2, the first root filled with 1200 MB so the writes cross into the second volume, and DragonFly mounting the same pair, reporting 2 volumes and checking every manifest including the fill with 0 mismatches (status, "Verified again on `3d364be`") | a volume added to a mounted filesystem, which the format allows and neither side has run here |
| FailureDomains | unavailable | one volume, no copies; the chain-and-quorum half is carried as SelfHealing records, and the writer that would place a copy on a second volume is not | as SelfHealing |
| Replication | limited | between devices attached to one host, which is the whole of what upstream's synchronization code does without its message transport, and since 1.0.47 from a master on another host, read-only unless its masters share P8's lease, over a plaintext link or, since 1.0.80, kTLS, as the end of this cell says. `hammer2_synchro.c` is carried: a SLAVE or soft PFS whose cluster id matches a MASTER on another device gets a thread that copies the master's inodes, directory entries and data onto it every five seconds, and writes what it copied. Since 1.0.40 the thread reads each pass from a snapshot of the master element and verifies against it, skips an idle master by its flushed blockset and copied root fields, and keeps a snapshot of the slave as the last known-good copy across a failed or interrupted pass, a crash and an unmount; `script/cluster-sync.sh` reads P7's five local criteria as counts on both kernels, with the live pass behind `sync_snapshot=0` as its negative control (`doc/README.roadmap.md`, P7 under "The steps closed so far"; `doc/README.porting.md`, the snapshot section). Before that, `script/cluster-sync.sh` measured the live pass on the debug kernel: a MASTER holding 55 files written before the SLAVE existed, then a SLAVE on a second volume, then the master changed with both mounted, files removed, rewritten, added and renamed, and the slave's PFS ended identical to the master's entry for entry and block for block, every check code equal, both volumes clean by `fsck_hammer2`, nothing scrapped at unmount, no warning, lockdep report or kmemleak entry, 22 checks 0 failed on the debug kernel and on the KASAN and UBSAN kernel (`doc/history/verification-record.md`, "The slave's copies were never written" and "A slave kept in step through change"). `script/cluster-quorum.sh` then made the other shape, two MASTERs of one cluster id across two volumes, which is what the quorum code decides for: `pfs_nmasters` is 2, so the quorum is both, and each master element takes a support thread where a lone master takes none. A set written through the cluster's own mount read back after an unmount and a cache drop with every file's sum equal to the one taken before it was written, each volume's media holding all of it, and the two identical entry for entry and block for block, 22 checks 0 failed on the debug kernel and on the KASAN and UBSAN kernel at 0.9.67, the run that compares the sums (0.9.66's 20 counted them). Within that: the masters are this host's, so the quorum is over local devices; a master that changes while the slave is mounted reaches the slave's media at its unmount, since a mounted PFS's own sync stops at inode boundaries; and a slave that fails to take a chain is retried by the next pass since 2026-10-16 (P4): the pass withholds its stamps and ends after one deferral drain, measured by a refused allocation under `H2_FAULT`, where the rollup measured on 2026-10-13 had aborted the whole pass and re-walked the same early keys, 75 inode keys over 44 passes, and upstream's own fail-open there stamped the root regardless. Since 1.0.47 the master can be on another host: a slave's thread on one guest copies the master's `CL` on another through the remote element of `doc/CLUSTER_PROTOCOL_DESIGN.md`, the two images then equal entry for entry and data block for data block, and P7's five criteria read on two hosts since 1.0.56 (`doc/README.roadmap.md`, P7 under "The steps closed so far"). On that shape the link is plaintext with the peer admitted by a marker file, or kTLS with the peer admitted by a pre-shared key, and the pass was read over kTLS at 1.0.80; a PFS with a remote master is mounted read-only. A snapshot pass walks every inode the PFS indexes at least once whatever changed: between two local devices one changed file cost 32.7 to 33.0 s on a million-file tree as carried (1.0.60) and costs 12.7 s narrowed, the module's default (1.0.71), 11.3 s on the release build with TLS (1.0.72), and the same pass over the link is not yet timed | P7's closure, which maps its five criteria and the pass over kTLS to their runs; a stop forced into the pass's second round, which leaves the snapshot's state of the files the pass had marked on the slave's media once the pass has copied them, an earlier reading of them lost having been a stop before the pass reached them (`doc/history/verification-record.md`, "The teardown scrap counted whole"); a teardown that scrapped thousands of copied inodes in two runs of ten, fixed since 1.0.98, the pass-end flush having skipped them after a mounted PFS's sync took the flush transaction first, and a pass whose flush leaves a kept chain modified now failing rather than verifying ("The pass-end flush lost the copy"); a pass whose cost follows the change rather than the tree; writes through a PFS with a remote master outside P8's lease, which is built for two masters since 1.0.141 and for up to eight since 1.0.175 (`doc/LEASE_PROTOCOL_DESIGN.md`; `doc/STATUS_SNAPSHOT.md` has what each member answers); and a quorum that cannot be met, a master absent from a cluster whose quorum counts it, which no run here has made |
| IncrementalReplication | limited | a slave on another host is brought level by passes that copy what changed: under `cluster-wire.sh H2_WIRE_PASS=1` a second set written on the master after the first pass reaches the slave's media by a later pass, the master then passed idle by its flushed blockset, 34 checks and 0 failed on both 7.3 kernels (1.0.49, `doc/history/verification-record.md`). Incremental in what it writes and not in what it reads: each snapshot pass compares every inode the PFS indexes at least once, so its cost follows the tree, 32.7 to 33.0 s for one changed file of a million between two local devices (1.0.60). The link and the read-only mount are as Replication says | the pass's cost following the change |
| RemoteCheckpoint | unavailable | no retained point-in-time copy is kept on another host. The pass keeps a snapshot of the slave as its last known-good copy only while a pass is unverified, on the slave's own device, and deletes it when a pass verifies; the source snapshot the master takes for a pass is deleted at the pass's end or the link's | a consumer asking for a retained copy on a remote member |
| CacheCoherence | unavailable | no cache state is granted and none is asked for. The MESI layer the plan asked to carry was never written upstream: `ccms_rstate_get()`, which was to resolve a local lock against remote grant state, assigns the requested state to the granted one under `#if 0`, and the front end that calls it, `ccms_lock_get()`, reaches through a `ccms_inode_t` no revision defines and indexes a `data_cst[]` no structure declares. The surviving thread lock has no caller in any of the four trees; 1.0.6 carried it here anyway, where it builds as `hammer2_ccms.o` with nothing calling it, so the carry is a file in the build and not a coherency capability. `doc/CCMS_DESIGN.md` is the P3 design note, with the four states, the six type flags, the three-way topology/attribute/data split and the front end's ordering and failure contract that are reproducible. The note's first version offered three grant positions for the maintainer to choose between; the design document specifies the shape instead, the cache sub-protocol running under the quorum protocol, with the masters keeping the cache state and the administrative controller able to downgrade a leaf preemptively | the quorum protocol of P8, which the cache layer runs under and which no tree has written, and the transport of P5 with the message core of P6 behind it |
| ConcurrentSnapshot | unavailable | one PFS per snapshot ioctl; a set across PFSes is the model's transactionally coordinated class, never its atomic one | nothing on this side; the model's class is the honest claim |
| SnapshotDelete | native | `pfs-delete` removed `SNAP1` and `NEWPFS` in the hand run; the space returns over the next two bulkfree passes | nothing |
| SnapshotRetentionHold | unavailable | the backend keeps no hold; the model's registry does | nothing on this side |
| GC candidates | limited | two bulkfree passes through `HAMMER2IOC_BULKFREE_SCAN` are what free removed blocks, the first staging and the second freeing, and they are a run, not a gate; `script/bulkfree.sh` measured them, 52134 blocks staged by the first and freed by the second | a scheduled pass is the consumer's; the port answers the ioctl, to a caller with `CAP_SYS_ADMIN` only (DragonFly answers any user) |
| Health | limited | the header CRC at mount and the offline checker; no online health reading | an online reading, which no port has |
| NFSExport | native | `export_operations` is registered (`hammer2_export.c`), so `exportfs_may_export()` is true: the table carries `fh_to_dentry`, `fh_to_parent` and `get_parent` and sets no `->open` or `->permission`, which is the whole of that predicate (include/linux/exportfs.h), so `exp_export()` no longer returns `EINVAL` for the type; the handle carries the inode number masked with `HAMMER2_DIRHASH_USERMSK`, DragonFly's `hammer2_vfs_vptofh()` encoding, under the kernel's `FILEID_INO64_GEN` types, and the reverse lookup is the FreeBSD port's `hammer2_vget()` on the carried `hammer2_lookup_desc` XOP, with `fh_to_parent` and `get_parent` so a connectable handle encodes and a directory handle reconnects. Measured through the two syscalls that drive the same table, since the acceptance predicate above is not the same thing as an export having run: `name_to_handle_at(2)` calls `encode_fh` and `open_by_handle_at(2)` calls `fh_to_dentry` and, for a directory, the reconnect path calling `get_parent`, and `test/hammer2-fh.c` opens two files by handle and each reads its own bytes and reports its own `st_ino`, opens a directory handle and lists it, refuses a handle with a bit flipped in its inode number, refuses a buffer too short for the connectable form with the size needed, sees a handle to a removed file go stale and not answer the file made after it, and opens a file by a handle taken before it was renamed, 9 checks 0 failed on the volume `test-enospc.sh` mounts (status, "a file handle, as a file is looked up by number rather than by name"). Measured over a running `nfsd`, which is the export the syscalls cannot stand in for: `script/nfsd-export.sh` serves a HAMMER2 mount to the guest itself on 127.0.0.1 and works through the client mount, under both export modes, 12 checks 0 failed, with `fsck_hammer2` clean and the kernel log clean. The run needs a kernel with `CONFIG_NFSD` and an NFS client, so `KDIR` names a tree built with both and the guest boots it; the pinned trees are untouched. The decode members are counted by the function tracer rather than assumed: `no_subtree_check` reached `fh_to_dentry` 54 times and neither of the other two, and `subtree_check` reached `fh_to_dentry` 51 and `fh_to_parent` twice, which is the member the syscall gate never reaches. The two modes are the two code paths and they answer a renamed file differently on purpose: `subtree_check` has nfsd verify the name against the parent, so a file renamed after the client took its handle answers stale, and `no_subtree_check` reads it because it never looks. ext4 under the same export answers the same stale, measured on the guest, so that is the export mode and not this port. The reconnect walk was read step by step as well: `get_parent` climbed 1026 to 1025 to 1024 to 1 and returned a dentry at every step, and the stale answer comes from the generic `exportfs_get_name`, which this port does not override and does not need to. Within that, `fh_to_parent` was registered but its decode body ran in no test before this run, and that was a property of the interface rather than a gap this tree left: `exportfs_decode_fh_raw()` reaches `fh_to_parent` only from its non-directory branch and only after `find_acceptable_alias()` fails, and the two callers differ in whether that can happen. nfsd passes `flags = 0` and `nfsd_acceptable`, which returns 0 unless the walk up from the decoded dentry reaches `exp->ex_path.dentry`, so it can refuse and the parent decode is reached on a subtree-checked export. `open_by_handle_at(2)` can refuse too: `handle_to_path()` sets `HANDLE_CHECK_SUBTREE` for any handle whose type carries `FILEID_IS_CONNECTABLE`, and `vfs_dentry_acceptable` then walks up from the decoded dentry and accepts only if the walk reaches the mount directory the handle was opened by (fs/fhandle.c). The decode goes through `d_obtain_alias`, which returns a cached dentry for the inode when one exists; the gate creates each file just before encoding it and never drops the cache, so the decode gets the create's connected dentry back and the walk accepts it at once. On a cold cache the dentry would be disconnected, the walk would reject it, no alias would exist, and the decode would fall to `fh_to_parent` (fs/exportfs/expfs.c). So it is unreachable through what that gate drives and not through the interface, which is what `script/nfsd-export.sh` is for. `exp_export`, nfsd's export admission, is the other live call site the syscalls do not reach, and the export run reaches it too. The generation field is zero and read as accept-any: HAMMER2 allocates inode numbers from `pmp->inode_tid` with `atomic_fetchadd_64()` (`hammer2_trans_newinum()`), so a number is not reused within a PFS and a stale handle resolves to ENOENT rather than to a different inode. Read off a live mount, not argued from the allocator alone: a file at inode 203029 was removed and 4,000 files made after it took 203030 through 207029, consecutive and strictly increasing, none of them the removed number, and the gate's own check removes a file and confirms the file made next does not answer its handle | a handle held across a reformat, which would reuse numbers and is what a generation derived from the PFS `fsid` would catch |

What the table says at a glance: the checkpoint primitives the model
needs, snapshot, delete, durable flush and the two checksums, are
native and measured on both sides; rollback and the durable checkpoint
are composed from those and the mount by label; the accounting is the
format's lazy accounting with a fixed reserve; quota and online repair
are absent, in every port, and are declared absent rather than
emulated. Replication and IncrementalReplication are the cluster
capabilities here, both `limited`: between local devices, and from a
master on another host read-only, over a plaintext link or kTLS,
which no BSD port reaches. No row is now absent
here and present upstream: NFS export, the one such gap, is closed at
`native` above, and the operation DragonFly reaches through `vfs_vptofh`,
`vfs_fhtovp` and `vfs_checkexp` is reached here through the kernel's
`export_operations` and measured by `test/hammer2-fh.c`.

This file is the port's side of any adapter a consumer writes over
these rows; `README.roadmap.md`'s 0.7 milestone closed on it.

## The ioctl surface, against DragonFly's

The rows above are capabilities; this is the interface, because a
consumer asks both and only the second is a list. DragonFly declares 27
`HAMMER2IOC_*` names, of which 22 are commands and 5 are the
`HAMMER2IOC_INODE_FLAG_*` bits that `INODE_SET` reads out of
`ino->flags` rather than dispatching. This port declares 27 names on the
same split, 22 commands and the same 5 flag bits, and dispatches one
command DragonFly does not have, `HAMMER2IOC_VOLUME_LIST2`. The one
DragonFly command it does not carry is enumerated here rather than
left to be discovered, and maps onto a row above so the two cannot
drift apart:

| ioctl | what it does upstream | covered by |
|---|---|---|
| `HAMMER2IOC_BULKFREE_ASYNC` | start a bulkfree scan and return | GC candidates: the port answers the synchronous `HAMMER2IOC_BULKFREE_SCAN`, which `script/bulkfree.sh` measures |

The seven cluster ioctls are carried as upstream wrote them, for stage
2b of `doc/CLUSTER_PROTOCOL_DESIGN.md`, and three of them do upstream's
nothing, which is recorded here with upstream's line at DragonFly
`250a8b4` rather than
given a meaning no document asks for:

| ioctl | what it does here | upstream |
|---|---|---|
| `HAMMER2IOC_REMOTE_SCAN`, `HAMMER2IOC_REMOTE_ADD`, `HAMMER2IOC_REMOTE_DEL` | read, write and clear one `copyinfo[]` row of the volume header, the row's strings terminated and its type and flags checked before the header takes it; copyids 0 and 255, which the format reserves for an empty row and the local media, refused with `EINVAL`, the add's pick stopping at 254 with `ENOSPC`, and a delete of an empty row answered `ENOENT`; a written row goes to the peer as `LNK_HAMMER2_VOLCONF` | `sys/vfs/hammer2/hammer2_ioctl.c:244-353` |
| `HAMMER2IOC_REMOTE_REP` | marks the volume header modified and returns 0, or `EROFS` on a read-only device | `sys/vfs/hammer2/hammer2_ioctl.c:359-377` |
| `HAMMER2IOC_SOCKET_GET` | `EOPNOTSUPP` | `sys/vfs/hammer2/hammer2_ioctl.c:383-386` |
| `HAMMER2IOC_SOCKET_SET` | takes and releases the volume header lock and returns 0 | `sys/vfs/hammer2/hammer2_ioctl.c:392-408` |
| `HAMMER2IOC_RECLUSTER` | hands a connected stream socket to the message core, the first slot on a block device chosen as the device, since a remote master's proxy can be the focus | `sys/vfs/hammer2/hammer2_ioctl.c:204-238` |

What the rows drive, a remote member registered from a span and read
through the XOP API, is the remote element of the same note, built since
1.0.46; the Replication and IncrementalReplication rows above read it.

The one name not carried is the asynchronous form of an ioctl this port
does carry, so a consumer that wants bulkfree without waiting composes it
by running the scan on its own thread; it is not a missing operation, it
is a missing convenience, and the difference matters when sizing a port
against upstream.

A 32-bit process on a 64-bit kernel is refused: the port sets
`.unlocked_ioctl` and no `.compat_ioctl`, so every command answers it
`ENOTTY`, read on a guest with one program built both ways. The structures
hold a pointer in one place, `hammer2_ioc_volume_list`, whose translation
would be written for no known caller.
DEFER(a consumer with a 32-bit userland): `.compat_ioctl`, that structure
translated and the others' layouts compared under `-m32`.

A mount remounted read-only still takes the row commands. They ask the
device, which stays open read-write until its last mount is gone, and not
the mount; a volume first mounted read-only answers `EROFS`.

So the answer to "is every upstream ioctl implemented" is no, by that one
name, and the answer to "is anything missing that a consumer would
expect" is the same name. Both statements are here so neither has to be
inferred.

### Each command, and what issues it

`hammer2_ioctl()` in `hammer2_vnops.c` is the entry. It copies the
argument in by the size in the command word, asks for `CAP_SYS_ADMIN`
on every command but `VERSION_GET` and `INODE_GET`, and hands the
command to `hammer2_ioctl_impl()` in `hammer2_ioctl.c`, whose handlers
are named `hammer2_ioctl_` and the command in lower case. DragonFly
leaves `BULKFREE_SCAN` open to any user and the FreeBSD port checks no
command; the comment above the entry has the reasoning. The commands
marked "writes" refuse a read-only mount with `EROFS`, a device in
error with `EIO`, and a frozen filesystem with `EBUSY` where a VFS
write would sleep.

The directive column is DragonFly's `hammer2(8)` at `250a8b4`
(`sbin/hammer2`). The last column is what issues the command in this
tree: a file under `test/` that names it, or a script that runs the
directive. The seven cluster commands are in the table above and are
not repeated. No gate compares these rows with the dispatch.

| command | directive | what it does here | issued here by |
|---|---|---|---|
| `VERSION_GET` | the utility's open of any path | returns the volume header's version | `test/hammer2-ioctl-exercise.c` |
| `INODE_GET` | `stat`, `printinode`, and `setcomp` and `setcheck` before they set | returns the inode's metadata as the media holds it | `test/hammer2-ioctl-exercise.c`, `test/h2ioctl-remote.c` |
| `INODE_SET` | `setcomp`, `setcheck`, `clrcheck` | writes: the fields the bits of `ino->flags` select, `HAMMER2IOC_INODE_FLAG_CHECK` the check algorithm, `HAMMER2IOC_INODE_FLAG_COMP` the compression algorithm, `HAMMER2IOC_INODE_FLAG_IQUOTA` and `HAMMER2IOC_INODE_FLAG_DQUOTA` the inode and data quotas and `HAMMER2IOC_INODE_FLAG_COPIES` the copies count; a check or compression method the format does not name is refused with `EINVAL` | `script/inode-set-algo.sh`, both files above |
| `PFS_GET` | `pfs-list`, `snapshot` | reads one PFS under the super-root, by key or as the next after a key | `test/hammer2-ioctl-exercise.c`; the scripts that run `pfs-list` |
| `PFS_LOOKUP` | `pfs-clid`, `pfs-fsid`, `pfs-delete` | finds a PFS by name | `test/h2attach.c`, `test/h2ioctl-remote.c` |
| `PFS_CREATE` | `pfs-create` | writes: creates a PFS under the super-root | `test/h2ioctl-remote.c`; the scripts that run `pfs-create` |
| `PFS_DELETE` | `pfs-delete` | writes: destroys a PFS under the super-root | `test/h2ioctl-remote.c`; the scripts that run `pfs-delete` |
| `PFS_SNAPSHOT` | `snapshot`, `snapshot-debug` | writes: the Snapshot row above | both exercisers; the scripts that run `snapshot` |
| `BULKFREE_SCAN` | `bulkfree` | writes: syncs every PFS on the device, then runs one bulkfree pass | both exercisers; `script/bulkfree.sh` |
| `DESTROY` | `destroy`, `destroy-inum` | writes: deletes a directory entry by name or an inode by number without an unlink's checks, on a `HAMMER2_INVARIANTS` build, and is `EOPNOTSUPP` on any other | nothing in this tree |
| `GROWFS` | `growfs` | writes: grows the filesystem to the size of its partition and syncs | `script/growfs.sh`; a device in error, `test/h2ioctl-remote.c` |
| `EMERG_MODE` | `emergency-mode-enable`, `emergency-mode-disable` | sets or clears emergency mode on the PFS and on each local device under it | `script/cluster-wire.sh`, through the directive |
| `DEBUG_DUMP` | `dumpchain` | prints the inode's chains to the kernel log on a `HAMMER2_INVARIANTS` build, and is `EOPNOTSUPP` on any other | nothing in this tree |
| `VOLUME_LIST` | `volume-list` | lists the filesystem's volumes into an array the caller points at | `script/pfs-domains.sh`, through the directive |
| `VOLUME_LIST2` | none | the same list in one fixed structure, with no pointer to follow | `test/hammer2-ioctl-exercise.c` |


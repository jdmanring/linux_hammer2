# What HAMMER2 on Linux declares

What a mounted volume does, what it refuses and with which error, for
anyone who builds on it or runs programs over it. The rule of the page is
that the port is never reported as providing a guarantee it cannot
provide: a level is read off a run, and a level moves only when a run
moves it.

The answers in "What a program may ask" are compared with a mounted volume by
`script/capabilities.sh`, which fails on any that differs. The scripts
named in the rows are described in [README.testing.md](README.testing.md), and a
quoted title is a heading of
[history/verification-record.md](history/verification-record.md), where the run
is. All of them ran on Linux 7.4, except where a row names an older kernel. The
runs made for this page as a whole are in the record under "What a mounted
volume answers, read whole at 1.0.173".

## At a glance

| what | where it stands |
|---|---|
| Files, directories, links, device nodes, renames, mappings, execution, locks | works; a system boots and runs from a volume |
| Snapshots, writable clones, a rollback by mounting another label | works |
| Checksums on all data and metadata, compression, deduplication | works, and on by default |
| `fsync`, `sync`, crash recovery | works; a cut leaves the last commit, and the first writable mount after it brings the free map up to date or is refused |
| Exchange of volumes with DragonFly | works both ways |
| NFS export, overlayfs above or below, loop images, freeze | works, with the limits in the tables below |
| A filesystem over several devices | works when formatted so; a device cannot be added later |
| A copy kept on a second device, or on a second host | works, limited: the copy is read through its master and is not a backup that mounts alone; no daemon is shipped for the link |
| One writer among several hosts | works, limited, a development surface until 1.1.0 |
| Filling a volume | works, as a user or as root; removes go on after writes stop. See Reservation |
| Growing a volume | works on one device, mounted; see "Growing a volume" |
| Extended attributes, ACLs, file capabilities | not here; the format has no place for them |
| File flags (`chattr`) | not here. The format has a field, which DragonFly's `chflags` sets, and this port keeps it and does not act on it: a file marked immutable there can be written and removed here |
| `O_DIRECT`, reflink, `O_TMPFILE`, swap files, idmapped mounts | not here |
| Quotas, encryption, a second copy of a block, online scrub or repair | not here |

## Capabilities

Each row names one capability and gives it one of six levels:

- **native**: provided directly, with documented semantics
- **composed**: provided through an explicit lower layer
- **emulated**: implemented above the backend at a stated weaker cost; no
  row uses it
- **limited**: available under stated constraints
- **unavailable**
- **unsafe**: possible and not acceptable for transactional use; no row
  uses it

| capability | level | what it does, and what read it | limits |
|---|---|---|---|
| Snapshot | native | `hammer2 snapshot` makes a PFS holding the tree as it stood, mounted by its own label. `script/pfs-domains.sh`; "The ioctls, and a snapshot read back on DragonFly" | one PFS at a time, see ConcurrentSnapshot |
| WritableSnapshot | native | a snapshot mounts read-write; a change in it leaves the original alone, checked on DragonFly too. `script/pfs-domains.sh` | none known |
| Clone | native | the same object as WritableSnapshot, sharing blocks by copy on write | a whole PFS; one file is not cloned, see `FICLONE` below |
| Rollback | composed | mount another PFS by its label. `script/pfs-domains.sh`, on both systems | nothing reverts a PFS in place, and the format has no such operation |
| DurableCheckpoint | composed | a snapshot and a `sync`, which writes the volume header last; a cut leaves the newest valid header. `script/cut-flush.sh`; "A flush cut off, and what each recovery made of it" | none known |
| AtomicNamespaceSwitch | unavailable | the port switches no mounted namespace | a consumer picks the label at boot |
| DurableFlush | native | `fsync`, `fdatasync`, `msync`, `O_SYNC`, `syncfs` and `sync` return once a volume header naming the change is on the device, with a cache flush before the header and after it. DragonFly's `fsync` stops at the inode. "fsync commits the volume"; `script/storm.sh`, `script/fsync-errseq.sh` | a device that fails a write takes no more: writers get `EIO`, and the next mount starts at the last commit |
| Deduplication | native | on by default: the write path looks for an identical block among those lately written before it allocates one. "Deduplication, which was on by default and never run" | the table is a hint and not an index, so not every duplicate is found; `dedup_enable=0` turns it off |
| DataChecksum | native | XXH64 on every data block unless `setcheck` says otherwise, verified at each read from the device; an altered block is refused with `EIO`. `script/test-fixtures.sh`; "Media altered on purpose, and what refuses it" | under `setcheck none` a block is not checked, is written over in place until a snapshot covers it, shares no block with another file, and a block of zeros takes room |
| MetadataChecksum | native | the same on every inode and indirect block; a volume header failing its CRC is passed over for an older copy, and a volume with none is not mounted. `script/fuzz-mount.sh` | none known |
| SparseRead | native | `SEEK_DATA`, `SEEK_HOLE` and FIEMAP answer what the media holds, and before a sync what the file holds. After a write the device failed, a block still in the page cache is data to them, so a copy takes what a read returns (`script/fsync-errseq.sh`). `script/seek-matrix.sh`; "A seek in the window upstream disabled FIOSEEKHOLE for" | a block of zeros is stored as a hole. With two local masters, a block they disagree on fails `EIO` |
| SelfHealing | unavailable | a failed check is refused and not repaired: no block has a second copy. The inode's `ncopies` is stored and acted on by nothing, as on DragonFly | a repair from another member of a cluster is the roadmap's P11, not built |
| Scrub | limited | offline: `fsck_hammer2` on an unmounted volume | reading every file checks the blocks it reads; nothing walks a mounted volume |
| OnlineRepair | unavailable | nothing repairs a mounted volume, in this port or another | |
| SpaceAccounting | limited | `statfs` and `df` report the format's own counts. "What statfs reports, and how each number was checked" | a removed file's space returns after two `bulkfree` passes and not at the remove. `script/bulkfree.sh` |
| MetadataAccounting | limited | `df -i` reports the inodes in use | data and metadata share one pool, and there is no count of free inodes, so `df -i` shows 0 free |
| Reservation | limited | a twentieth of the volume is held back from ordinary users and half of that from root, so that a flush finds room; a write or a mapped store counts the whole block it changes, whatever the page cache held of it. `script/test-enospc.sh` | a remove goes on until a quarter of the reserve is left, and in emergency mode past that; the BSD ports refuse it wherever root's writes are refused. A cluster's pass brings no new file or data to a device under six sixteenths of its reserve and does not start under five, so a copy on a full device stands still and says so in the log |
| Quota | unavailable | the inode's quota fields are read and set through the ioctl and enforced by nothing, as on DragonFly; `quotactl` answers `ENOSYS` | |
| Compression | native | LZ4 by default, or zlib, set for a directory or a file; each reads on the other system. `script/f4-roundtrip.sh`, `script/inode-set-algo.sh`; "Compressed blocks, and the fixture that was said not to exist" | no mount option; a setting reaches blocks written after it, and `script/hammer2-recompress.py` stores a file again that is there already and that nobody has open |
| Encryption | unavailable | the format has none; put `dm-crypt` below the volume | |
| MultiDevice | native | a filesystem formatted over up to 64 devices mounts by their list, here and on DragonFly. `script/pfs-domains.sh` with `H2_PFS_VOLUMES=2` | read with two devices; space is added up and not mirrored, so losing one loses the filesystem |
| FailureDomains | unavailable | no block is placed on two devices | a copy of a PFS on another device is Replication |
| Replication | limited | a PFS made with a master's cluster id is a copy that a thread brings level every five seconds, from a snapshot of the master, on a second device of this host or on another host. See "Copies and clusters" | as that section says |
| IncrementalReplication | limited | a pass writes what changed and skips an idle master. `script/cluster-sync.sh`, `script/cluster-wire.sh` with `H2_WIRE_PASS=1` | it reads more than it writes: outside the lease each pass compares every inode once, 11.3 s for one changed file of a million on 7.3 (`doc/PERFORMANCE.md`), until `sync_prune=1` |
| RemoteCheckpoint | unavailable | the snapshots a pass takes are its own and are deleted when it verifies | a copy cannot be snapshotted by hand on its own host: it mounts read-only, and `snapshot` on a read-only mount is `EROFS` |
| CacheCoherence | unavailable | no host is granted cache state, and nothing recalls any: one member of a cluster writes, and what another keeps in memory is asked for again after each pass it verifies and at a promotion (1.0.182). The CCMS lock is carried and nothing calls it (`doc/CCMS_DESIGN.md`). `script/cluster-wire.sh` with `H2_LEASE_HEALTHY=shared` | a replica's read can be older than the holder's last write, or show one that a change of term discards |
| ConcurrentSnapshot | unavailable | a snapshot covers one PFS; several are several moments | stop the writers first for one moment across them; a freeze does not serve, since a snapshot is refused while its volume is frozen |
| SnapshotDelete | native | `hammer2 pfs-delete`; refused with `EBUSY` for a mounted PFS. `script/pfs-domains.sh` | the space returns after two `bulkfree` passes |
| SnapshotRetentionHold | unavailable | nothing marks a snapshot as kept | a consumer keeps its own list |
| GC candidates | limited | two `bulkfree` passes free what removes left, the first staging and the second freeing. A pass also removes the files a crash left with no name, those that a program had open or that were being removed when it came, and two more free their blocks. `script/bulkfree.sh`, `script/nameless.sh` | nothing schedules them; the command needs `CAP_SYS_ADMIN`. A pass that removes such files stops at 8,000 and says when more are left |
| Health | limited | a device that failed a write is named in the kernel log and refuses further writes | no counter or query reports health |
| NFSExport | native | a volume exports under both subtree modes, by handles that hold the inode number and the file's birth time. `script/nfsd-export.sh`, `test/hammer2-fh.c`; "An export served by nfsd, and a renamed file under subtree_check" | a handle made before 1.0.182 holds the number alone, and across a reformat or a lost term can name another file |

## What a program may ask

Read on one mounted volume by `script/capabilities.sh`, which runs the
same calls on a `tmpfs` beside it, so that a refusal is known to be the
volume's. An error is what the call returns; a program that tests for the
feature, as `cp`, `systemd` and container engines do, meets that error and
takes its other path.

### Files and names

| call | answer |
|---|---|
| names | 1 to 255 bytes, any but `/` and NUL, case kept and compared; longer is `ENAMETOOLONG` |
| symbolic links | targets to 4095 bytes |
| hard links | files, not directories (`EPERM`) |
| FIFOs, sockets, character and block devices, the 0/0 whiteout | made and kept |
| setgid directories | a file made in one takes its group, a directory its bit |
| `renameat2` | plain and `RENAME_NOREPLACE`; `RENAME_EXCHANGE` and `RENAME_WHITEOUT` are `EINVAL` |
| `O_TMPFILE` | `EOPNOTSUPP` |
| `open` with `O_DIRECT` | `EINVAL`; `statx` reports no direct I/O alignment. P22 in `doc/README.roadmap.md` |

### Attributes and times

| what | answer |
|---|---|
| extended attributes: `user`, `trusted`, `security` | `EOPNOTSUPP`, and an empty list. File capabilities (`setcap`) and SELinux labels are therefore not kept |
| POSIX ACLs | `EOPNOTSUPP`; mode bits are the only permissions |
| inode flags (`chattr`, `lsattr`), project ids | `ENOTTY`; flags set on DragonFly are kept and not enforced |
| modification and change times | stored in microseconds; a time before 1970 is stored as 0, and the top is past the year 500,000 |
| access time | moves in memory as `relatime` or `noatime` says, and reads as the modification time after a remount, as on DragonFly. `make HAMMER2_ATIME=1` stores it |
| birth time | not reported by `statx`; the format stores one, which `hammer2 printinode` prints |
| `statfs` | type `0x48414d32`, 64 KiB blocks |

### Data

| call | answer |
|---|---|
| file size | to 2^63 - 1 bytes; a write at 1 PiB takes one block |
| `mmap`, shared and private, `msync` | coherent with `read` and `write`; a write fault on a full volume is `SIGBUS` |
| running programs from the volume | yes, PID 1 included. `script/root-boot.sh` |
| `fallocate` | default, `KEEP_SIZE`, `PUNCH_HOLE`, `ZERO_RANGE` and `UNSHARE_RANGE` are taken; `COLLAPSE_RANGE`, `INSERT_RANGE` and `WRITE_ZEROES` are `EOPNOTSUPP`. An allocated range reserves nothing, since the format stores no block of zeros, so a later write into it can fail `ENOSPC` |
| `copy_file_range`, `sendfile`, `splice` | work, by copying |
| `FICLONE`, `FIDEDUPERANGE` | `EOPNOTSUPP`; `cp --reflink=always` fails and `--reflink=auto` copies |
| `RWF_DSYNC`, `RWF_APPEND` | taken |
| `RWF_NOWAIT` | a read answers from the page cache or with `EAGAIN`; a buffered write is `EOPNOTSUPP`, as ext4's |
| `RWF_DONTCACHE`, `RWF_ATOMIC`, `MAP_SYNC` | `EOPNOTSUPP` |
| `sync_file_range` | taken; as everywhere, it is not a durability call |
| swap file | `swapon` answers `EINVAL` |

### Locks and notice

`flock`, POSIX and open-file-description locks, leases (`F_SETLEASE`) and
`inotify` are the kernel's own and work. They hold on one host: a lock
taken on one member of a cluster is not seen on another.

### The mounted volume

| what | answer |
|---|---|
| `fsfreeze` | freezes and thaws; a write waits meanwhile, and the commands that write answer `EBUSY` |
| loop device over a file | works, an ext4 image written through it and checked |
| overlayfs | as the lower layer and as the upper one, read with a file copied up and changed. With no extended attributes and no `RENAME_WHITEOUT` above it, an upper layer here is overlayfs's degraded mode, and only that copy-up has been read |
| `fstrim` | `ENOTTY`; a removed file's space is not discarded on the device |
| a label or a UUID by ioctl, forced shutdown, `fs-verity`, `fscrypt` | `ENOTTY` |
| idmapped mounts | `EINVAL`, so a container engine that asks for one falls back or fails |
| quota calls | `ENOSYS` |

## The save log

A commit writes a file's data, its inode, the index above it, the free map and a
volume header, in at least two turns of the disk. On a volume mounted with
`savelog`, an `fsync` or `fdatasync` of a file that was saved before writes one
record in place of all that: the bytes written since the last save, the size and
the times. Saves that come at once share a write. The blocks follow with the next
commit, at the latest when the log is full or the syncer comes by.

After a power cut the next writable mount puts the recorded bytes into their
files, commits, and says so in the kernel log. A read-only mount shows the last
commit and says that saves are waiting. Where a record cannot be put back, the
mount is read-only, no file is changed and the records stay.

These saves are a commit as before: the first of a new file, one after a
truncation, a hole, a rename or a change of owner or mode, one of a file of 512
bytes or less, one of a file that is mapped shared for writing, one of more than
eight separate pieces or about 64 KiB, and every save on a volume that is nearly
full.

- The log is in space the format sets aside and nothing else uses, 1.4 MiB at each
  2 GiB of the first 8. It takes no room.
- It needs a volume of one device that is no member of a cluster. Elsewhere the
  kernel log says `save log: not for this volume` and every save commits.
- All copies of the volume header carry version 4 while the log is on, so that a driver
  which would not see the records refuses the volume. That is DragonFly, the BSD
  ports and this driver before 1.0.194. To move the disk to one of them, mount it
  once with `nosavelog` and unmount it.
- Without either option a volume stays as it is.
- One PFS of a volume uses the log at a time; the saves of another commit.

## Mounting

The source is `<device>@LABEL`, or `<device>:<device>@LABEL` for a
filesystem over several, and a label names a PFS. A source without a label
asks for `DATA`, which `newfs_hammer2 -L` does not create, so the mount
then fails.

| option | what it does |
|---|---|
| `emerg` | writes over old blocks when a full volume has no new one. A crash meanwhile can corrupt the volume. See below |
| `pagesums` | keeps a sum for each 4 KiB of the blocks it writes, so that a cold read of one page reads and checks that page alone. See below |
| `smallblocks`, `nosmallblocks` | write a changed page of a block alone. **Other drivers then refuse the volume for good.** See below |
| `savelog`, `nosavelog` | put the save log on the volume, and take it off. Under "The save log" below |
| `cluster_fd=`, `cluster_tls=psk`, `cluster_tls_role=`, `cluster_tls_keyring=`, `cluster_tls_key=`, `cluster_tls_clid=` | hand a connected socket, and its key, to the cluster link (`doc/PACKAGING_NOTES.md`, "Userland"). They count on the device's first mount alone, and a bad descriptor or a link that fails is a line in the log and not a failed mount; `HAMMER2IOC_RECLUSTER` gives a link to a mounted device |
| `ro`, `noatime`, `nodev` and the kernel's other general options | as on any filesystem |

The module's options count on the first mount of a volume, and hold until its
last unmount.

`pagesums` in full:

- The sums of an uncompressed 64 KiB block are in bytes of its reference that
  nothing else uses. The block keeps its ordinary check code, so the volume needs no
  option to be read, here or elsewhere, and a block written without the option is
  read as before.
- In random reads of 4 KiB from a memory disk one reader took 35.5 us a read
  against 45.6. Writing a big file anew took 179 us a MiB against 156.
- A sum has 28 bits. A damaged page that is read alone is refused but for one chance
  in 268 million.

`smallblocks` in full:

- Without it a change of 4 KiB in a 64 KiB block writes the whole block to a new
  place. With it a write of one to four changed pages of a block that is stored as it
  is, not compressed, writes those pages alone; the rest of the block stays where it
  lies. 5,000 single pages changed in a file of 512 MiB took a `sync` of 96 to 108 ms
  on a disk of 500 MB/s, against 427 to 478 without the option.
- It is for files that are written at random: databases, virtual disks. A file that
  is read from end to end afterwards takes more requests, since its blocks lie in
  pieces. Writing a block whole again joins them, and so does a write of more than
  four of its pages.
- **It cannot be taken back.** The volume header then carries version 4, and DragonFly,
  the BSD ports and this driver before 1.0.194 refuse the volume. `nosmallblocks`
  stops the cutting on that mount; what is in pieces stays so and is read. To go back,
  copy the files to a new volume.
- It is for a volume of one device that is in no cluster. Elsewhere the kernel log says
  so and the option does nothing.
- `hammer2 bulkfree` and snapshots work as before. The place of a changed page is free
  again once the whole old block is no longer used.

`emerg` in full:

- It writes over a block where it lies if no snapshot holds it. Once no new block
  can be allocated it writes over any block, a snapshot's too.
- File data with a check code is the exception, since another file may hold its
  block. It goes to a new block, and its write is refused when there is none.
- It holds for every PFS on the device. Only the device's first mount sets it. A
  later mount succeeds without it and says so in the log.
- `hammer2 emergency-mode-enable` sets the same on a mounted PFS's device. On that
  PFS it also refuses creates, links and renames with `EROFS`, and it lets changes
  of attributes and truncation through on a full volume, which the option does not.

An option the module does not know fails the mount. A remount applies `ro`,
`rw` and the kernel's general options; the module's own are accepted at a
remount and do nothing. `/proc/mounts` shows none of the module's own.

- One PFS is mounted once: a second mount of it, read-write or read-only,
  is refused `EBUSY`. Use a bind mount. Different PFS of one volume are
  mounted side by side.
- A remount to `ro` writes everything first and leaves the other PFS of
  the volume as they are.
- A remount to `rw` is refused `EROFS` where the PFS has a master on
  another host and no lease, and runs the election where it has one.
- A volume whose device failed is mounted again after an unmount, at its
  last commit. The mark is the module's: after one device fails in the
  core itself (`hpanic` in the kernel log), every HAMMER2 volume on the
  machine refuses writes until the module is unloaded. A module built with
  `HAMMER2_INVARIANTS` stops there with a kernel `BUG` instead.

## Limits and numbers

| what | value |
|---|---|
| volume header versions | 1 and 2 mount. 3 is DragonFly's work in progress; it mounts, and nothing here has read one |
| devices in a filesystem | 64, from version 2 |
| smallest volume `newfs_hammer2` makes | 1 GiB |
| data block | 1 to 64 KiB stored, 64 KiB of file; a file of 512 bytes or less lives in its inode |
| members of a cluster | 8 in the format, and in the lease; what each shape has been run with is in "Copies and clusters" |
| check algorithms | none, disabled, iscsi32 (CRC-32C), xxhash64 (the default), sha192, and freemap, which the format keeps for itself |
| compression | none, autozero, lz4 (the default), zlib at levels 6 to 9; a lower level is taken as 6 |
| kernel | 7.4 or newer, 64-bit, with 4 KiB pages: x86-64 is the only architecture it has been built and run on. `doc/PACKAGING_NOTES.md` lists the configuration options |

### Growing a volume

`hammer2 growfs <mount>` grows a mounted filesystem of either format
version to the size of its partition. It moves nothing already written, and
a bulkfree is not needed first. A filesystem over several devices is
refused, `EOPNOTSUPP`; copy to a larger one. Nothing shrinks a volume, here
or on DragonFly.

Do not grow a volume with a module older than 1.0.179. A growth past 2, 4
or 6 GiB failed there and stopped writes on every mounted HAMMER2 volume
until the module was unloaded, and a version 1 volume that did grow was
refused at its next mount.

## Copies and clusters

Three shapes work. `doc/STATUS_SNAPSHOT.md` has what each member of the
third answers in each state, version by version, and
`doc/SECURITY_MODEL.md` what a peer may do.

| shape | who writes | read by | limits |
|---|---|---|---|
| a master and a slave on two devices of one host | the master's mount | `script/cluster-sync.sh` | the copy is in memory when a pass ends, and in the slave's volume header at the next sync of a PFS mounted from the slave's device, 30 s at most while one is |
| two masters on two devices of one host, under one mount | the mount, both devices at once | `script/cluster-quorum.sh` | both must agree: a block they disagree on fails `EIO` until the file is written again whole. A write one volume refuses for room and the other takes leaves such a block, with each volume keeping the bytes it had |
| a copy of a master on another host, over TCP | with no lease, the master's own host; the copy mounts read-only. With the lease, whichever master holds the term | `script/cluster-wire.sh`, `script/cluster-dmsg.sh` | below |

A pass that is cut off leaves the copy a mixture of old and new, and the
next pass finishes it; until one verifies, a snapshot of the copy as it
last verified is kept beside it. A pass can lag any amount behind a busy
master, and no pass is promised a time.

No copy is read by itself. A slave's label alone does not mount (`ENOENT`): its reads
go through a mount that has a majority of the masters, and are `ENOTCONN`
without one. A lease replica reads from its own device what
its last pass brought, and from the writer's while a pass runs, and is
`ENOTCONN` while no writer can be reached. So a copy does not keep a tree
readable when the master's device or host is lost, and a backup is made
some other way.

The link is TCP, in the clear or under kernel TLS with a pre-shared key.
No daemon is shipped: `test/h2service.c` makes the connection for the test
scripts and, with nothing else to do it, for an operator. In the clear the kernel checks no
identity, so whoever the service connects is admitted.

The lease (`doc/LEASE_PROTOCOL_DESIGN.md`) gives up to eight masters one
writer. Two to five and eight have been run, on as many hosts;
six and seven are read in a model alone.

- The member that a majority elects writes. Each other is a read-only
  replica that copies it.
- The writer's `fsync`, `syncfs`, `msync` and `O_SYNC` return once a
  majority, itself among them, holds the change on its own devices.
  `ETIMEDOUT` after `lease_ack_ms` (30 s) means that the change is on the writer's device and
  that too few replicas have yet said they hold it.
- The writer loses its term when no majority has answered for
  `remote_timeout_ms` (10 s). It then answers `EIO` to reads and writes
  until it is unmounted; a remount to `ro` is `EROFS`. With two masters,
  neither can be elected alone, so one host lost stops reads and writes on
  the other until it returns. With three, one host lost or cut off
  leaves the other two working. If it was the writer, one of the two becomes
  the writer by a remount, and reads are `ENOTCONN` until it has.
- A term counts the time a machine sleeps: a writer suspended past its bound
  wakes to `EIO`. A virtual machine paused by its host cannot tell, so unmount
  first (`doc/USER_GUIDE.md`, "Replication between two local volumes").
- The writer moves by two remounts: the holder to `ro`, then the other to
  `rw`. The second is refused `EROFS` where the replica does not hold the
  last tree the writer wrote; let a pass finish and try again. In a cluster
  with no term yet it means that another member brought files of its own,
  and that one is mounted read-write first (1.0.182). It is
  `ENOTCONN` where too few hosts answer, `EAGAIN` where a promise
  to the last writer still stands after a wait of about ten seconds, and
  `EBUSY` where another election or a rollback is not over.
- One more or one fewer master is a change made by hand, in the order that
  `doc/LEASE_PROTOCOL_DESIGN.md` gives.
- A master can leave its cluster and be written alone, a choice it cannot
  take back (`doc/USER_GUIDE.md`).

## The ioctl surface, against DragonFly's

DragonFly declares 27 `HAMMER2IOC_*` names: 22 commands and the 5
`HAMMER2IOC_INODE_FLAG_*` bits that `INODE_SET` reads out of `ino->flags`.
This port declares 27 on the same split. It has one command DragonFly does
not, `HAMMER2IOC_VOLUME_LIST2`, and lacks one:

| ioctl | what it does upstream | covered by |
|---|---|---|
| `HAMMER2IOC_BULKFREE_ASYNC` | start a bulkfree scan and return | GC candidates: the port answers the synchronous `HAMMER2IOC_BULKFREE_SCAN`, which `script/bulkfree.sh` measures |

The seven cluster ioctls are carried as upstream wrote them, for stage
2b of `doc/CLUSTER_PROTOCOL_DESIGN.md`, and three of them do upstream's
nothing, which is recorded here with upstream's line at DragonFly
`250a8b4` rather than given a meaning no document asks for:

| ioctl | what it does here | upstream |
|---|---|---|
| `HAMMER2IOC_REMOTE_SCAN`, `HAMMER2IOC_REMOTE_ADD`, `HAMMER2IOC_REMOTE_DEL` | read, write and clear one `copyinfo[]` row of the volume header, the row's strings terminated and its type and flags checked before the header takes it; copyids 0 and 255, which the format reserves for an empty row and the local media, refused with `EINVAL`, the add's pick stopping at 254 with `ENOSPC`, and a delete of an empty row answered `ENOENT`; a written row goes to the peer as `LNK_HAMMER2_VOLCONF` | `sys/vfs/hammer2/hammer2_ioctl.c:244-353` |
| `HAMMER2IOC_REMOTE_REP` | marks the volume header modified and returns 0, or `EROFS` on a read-only device and `EIO` on one in error | `sys/vfs/hammer2/hammer2_ioctl.c:359-377` |
| `HAMMER2IOC_SOCKET_GET` | `EOPNOTSUPP` | `sys/vfs/hammer2/hammer2_ioctl.c:383-386` |
| `HAMMER2IOC_SOCKET_SET` | takes and releases the volume header lock and returns 0 | `sys/vfs/hammer2/hammer2_ioctl.c:392-408` |
| `HAMMER2IOC_RECLUSTER` | hands a connected stream socket to the message core, the first slot on a block device chosen as the device, since a remote master's proxy can be the focus | `sys/vfs/hammer2/hammer2_ioctl.c:204-238` |

A consumer that wants bulkfree without waiting runs the scan on a thread
of its own.

A 32-bit process on a 64-bit kernel is refused every command with
`ENOTTY`, since the port sets `.unlocked_ioctl` and no `.compat_ioctl`;
read on a guest with one program built both ways. The structures hold a
pointer in one place, `hammer2_ioc_volume_list`, whose translation would be
written for no known caller.
DEFER(a consumer with a 32-bit userland): `.compat_ioctl`, that structure
translated and the others' layouts compared under `-m32`.

A mount remounted read-only still takes the row commands. They ask the
device, which stays open read-write until its last mount is gone, and not
the mount; a volume first mounted read-only answers `EROFS`.

### Each command, and what issues it

`hammer2_ioctl()` in `hammer2_vnops.c` is the entry. It copies the
argument in by the size in the command word, asks for `CAP_SYS_ADMIN`
on every command but `VERSION_GET` and `INODE_GET` (`EPERM`), and hands the
command to `hammer2_ioctl_impl()` in `hammer2_ioctl.c`, whose handlers
are named `hammer2_ioctl_` and the command in lower case. DragonFly
leaves `BULKFREE_SCAN` open to any user and the FreeBSD port checks no
command; the comment above the entry has the reasoning. The commands
marked "writes" refuse a read-only mount with `EROFS`, a device in
error with `EIO`, and a frozen filesystem with `EBUSY` where a VFS
write would sleep. `REMOTE_ADD`, `REMOTE_DEL` and `REMOTE_REP` do too, and
the first two answer `EBUSY` where the change would drop the last row that
holds a lease term of a PFS that is there, and `REMOTE_ADD` where it would make a member of a
PFS written with no lease or of one that left its cluster.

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
| `PFS_LOOKUP` | `pfs-clid`, `pfs-fsid`, `pfs-delete` | finds a PFS by name | `test/h2attach.c`, `test/h2ioctl-remote.c`; the scripts that run `pfs-clid` |
| `PFS_CREATE` | `pfs-create` | writes: creates a PFS under the super-root; `EBUSY` for the cluster id of a lease member on this host, and for a master where a row still records the files of the PFS it replaces, until that row is deleted | `test/h2ioctl-remote.c`; the scripts that run `pfs-create`; both refusals: `cluster-wire.sh` `H2_LEASE=join`, `cluster-three.sh` `H2_THREE=form` |
| `PFS_DELETE` | `pfs-delete` | writes: destroys a PFS under the super-root | `test/h2ioctl-remote.c`; the scripts that run `pfs-delete` |
| `PFS_SNAPSHOT` | `snapshot`, `snapshot-debug` | writes: the Snapshot row above | both exercisers; the scripts that run `snapshot` |
| `BULKFREE_SCAN` | `bulkfree` | writes: syncs every PFS on the device, then runs one bulkfree pass | both exercisers; `script/bulkfree.sh` |
| `DESTROY` | `destroy`, `destroy-inum` | writes: deletes a directory entry by name or an inode by number without an unlink's checks, on a `HAMMER2_INVARIANTS` build, and is `EOPNOTSUPP` on any other | nothing in this tree |
| `GROWFS` | `growfs` | writes: grows the filesystem to the size of its partition and syncs | `script/growfs.sh`; a device in error, `test/h2ioctl-remote.c` |
| `EMERG_MODE` | `emergency-mode-enable`, `emergency-mode-disable` | sets or clears emergency mode, "Mounting" above, on the PFS and on each local device under it | `script/cluster-wire.sh`, through the directive |
| `DEBUG_DUMP` | `dumpchain` | prints the inode's chains to the kernel log on a `HAMMER2_INVARIANTS` build, and is `EOPNOTSUPP` on any other | nothing in this tree |
| `VOLUME_LIST` | `volume-list` | lists the filesystem's volumes into an array the caller points at | `script/pfs-domains.sh`, through the directive |
| `VOLUME_LIST2` | none | the same list in one fixed structure, with no pointer to follow | `test/hammer2-ioctl-exercise.c` |


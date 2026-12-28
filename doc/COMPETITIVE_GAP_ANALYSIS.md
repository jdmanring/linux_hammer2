# HAMMER2 on Linux beside its rivals

Where this driver stands against the filesystems a user would choose
instead, item by item, and which step of `README.roadmap.md` answers each
place it is behind. The roadmap owns the order of work; this page owns the
comparison, and a row moves only when a run here or a release there moves
it.

## How it was read

This driver's column is `README.capabilities.md` at 1.0.182, whose rows
name the run behind them; that page says when each was last read. The
rivals' columns are their own source and manuals, at the version named,
read on 2026-12-23. Nothing in them was run here.

This driver lives outside mainline Linux as well, and it has no record of
use beside its rivals: what is known of it comes from its own runs. Every
row below should be read with that in mind.

| system | version read | where it lives |
|---|---|---|
| OpenZFS | 2.4.5 | outside mainline Linux; names 7.3 as its newest kernel |
| Btrfs | the code in Linux 7.4, the manual of btrfs-progs 7.3 | mainline |
| bcachefs | 1.40.2 | outside mainline since 6.18; calls itself experimental |
| GFS2, OCFS2, CephFS, NFS 4.1 | the code in Linux 7.4; Ceph's own tree for its servers | mainline clients and nodes |
| Lustre | its master branch | outside mainline |

Ext4 and XFS are not in the tables. `PERFORMANCE.md` has the timings taken
beside ext4, and a column for each is owed before the qualification below.

Each row has one word for this driver:

- **ahead**: it does something the others named do not
- **level**: a user would not choose by this row
- **different**: another way to the same end, with its own costs
- **behind**: a rival does it and this driver does less
- **absent**: a rival does it and this driver does not
- **unmeasured**: no reading of this driver and a rival on one machine

## On one host

| item | this driver | OpenZFS | Btrfs | bcachefs | standing | step |
|---|---|---|---|---|---|---|
| Checksums on data and metadata | XXH64 by default, sha192 by choice | fletcher4 by default, sha256, sha512, skein, edonr, blake3 | crc32c by default, xxhash, sha256, blake2b; none on NOCOW files | crc32c by default, crc64, xxhash; none on nocow data | level by default, behind in choice | P17 |
| Repair of a bad block on read | refused with `EIO`, never repaired | from a mirror or parity | from a second copy or parity | from a replica or parity | absent | P10, P11 |
| Scrub of a mounted volume | none; `fsck_hammer2` on an unmounted one | yes, and repairs | yes, and repairs | yes, and repairs | absent | P11 |
| A checker for an unmounted volume | `fsck_hammer2`, which repairs nothing | `zdb` reads and checks, and repairs nothing | `btrfs check`, whose repair its manual warns against | fsck, offline and online, repairs | behind | P36 |
| A second copy, mirror or parity | none; space over several devices is added up | mirror, raidz 1 to 3, draid | two to four copies; its RAID 5 and 6 are marked unstable | up to four copies, erasure coding for data | absent | P10, P18 |
| Devices added, removed or replaced while mounted | none; one device grows with its partition | yes; a pool with raidz removes no main device | yes, and shrinks | yes; does not shrink | absent | P12 |
| Fast and slow devices in one volume | none | a device for metadata and small blocks, one for the intent log, a read cache; nothing moves back | none found | targets for new writes, for data at rest, for metadata and for a read cache, with moves between them | absent | P29 |
| Zoned devices | none | none | yes, without NOCOW files or `fallocate` | none | behind Btrfs | P29 |
| Placement by failure domain | none | by how the pool is built | none found | a label for each device | absent | P18 |
| Space after a remove | returns after two `bulkfree` passes that nobody schedules | in the background | in the background | in the background | behind | P21 |
| A full volume | a twentieth held back, half of it from root; removes go on to a quarter of that, and past it in emergency mode | a thirty-second held back | an internal reserve for removes | 8 percent held back | level, read by a gate here | P21 |
| Discard of freed space | none | `zpool trim`, or automatic | `fstrim`, or automatic | automatic | absent | P21 |
| Snapshots | whole PFS, writable, constant cost | read-only with writable clones | subvolumes, writable | subvolumes, writable | level | |
| Snapshots kept from deletion; several at one moment; rollback in place | none of the three | all three | none found | none found | behind OpenZFS | P24 |
| Send and receive | none; a cluster member copies a live master | incremental, resumable, encrypted | incremental | none found | absent | P16 |
| Quotas | fields in the format, enforced by nothing | user, group, project, dataset, with reservations | by subvolume | user, group, project; writes to a snapshot escape them | absent | P13 |
| Compression | LZ4 by default, zlib | lz4, zstd, gzip | zstd, lzo, zlib | lz4, zstd, gzip | behind: no zstd | P25 |
| Deduplication as data is written | on by default, among recent blocks, no table to hold in memory | complete, off by default, 1.25 GiB of memory a TiB by its manual | after the fact, by tools (`FIDEDUPERANGE`) | after the fact, by the same call | different: cheaper and incomplete | |
| Clones of a file (`FICLONE`) | none | yes | yes | yes | absent | P22 |
| Encryption | none; dm-crypt below | by dataset, authenticated; names and sizes stay clear | none | whole volume, authenticated; nocow data stays clear | absent | P14 |
| Extended attributes, ACLs, file capabilities | none | yes | yes | yes | absent | P23 |
| File flags such as immutable | in the format, neither shown nor enforced | yes | yes | yes | behind | P22 |
| `O_TMPFILE`, exchange and whiteout renames, birth time | none | yes | yes | yes | absent | P22 |
| Idmapped mounts | none | yes | yes | yes | absent | P22 |
| Names that ignore case | none | yes | none | yes | absent | P23 |
| Swap files, fs-verity | none | neither | both | neither found | behind Btrfs | P28 |
| Direct I/O | refused | yes | yes | yes | absent by ruling | P22 to open and serve it, P28 for reads past the cache |
| `fsync` | commits the file with what was changed together with it and flushes the device twice; nothing to replay at a mount | an intent log, replayed | a log tree, replayed | a journal, replayed | different | P15 |
| Counters and events for an operator | the kernel log | counters, an event stream, JSON | counters, some JSON | counters, some JSON | behind | P17 |
| Processors and page sizes | x86-64 with 4 KiB pages | several | several, 4 to 64 KiB pages | three packaged | behind | P27 |
| Read on another system | DragonFly, FreeBSD's port and Linux, by runs here | FreeBSD and Linux | Linux | Linux | level with OpenZFS | |

Three things in this table are worth keeping, whatever is added.

- **No change is replayed.** A mount after a crash takes the newest volume
  header that checks, and the files are those of that commit. One step is
  left: where the free map is older than the tree, the first writable mount
  marks the blocks written since. No power cut on record here left a volume
  in that state, but the step had faults too.
  Up to 1.0.181 it marked the wrong blocks in half of each 512 KiB and passed
  over its own errors, and a test that asked for a right map to begin with
  did not see it. DragonFly does both. In the two years to December 2026
  Btrfs fixed seven faults of its `fsync` and log replay, four of them
  not yet in a release (`cdf31e7ac250`, `1dc49a72e437`, `79541ad4ad86`,
  `f2f4336e8a1c`, `c0c1d820ec64`, `5254d4181add` and `5e85262e542d` in
  Linux), and OpenZFS fixed two of its intent log in 2.4.5 (its requests
  19356 and 19481). A log is faster for a small `fsync` on a busy
  volume. How much faster is unmeasured.
- **No reference counts.** A block may be named from any number of places
  and only `bulkfree` finds out which are free. That makes a snapshot
  constant in cost and a file clone possible in the format as it is. The
  price is that freed space comes back late, which P21 has to answer.
- **Deduplication costs no table.** Finding every duplicate is not the
  aim. Being on for everyone is.

## Across hosts

None of the three filesystems above has a live writer and replicas on
other hosts: OpenZFS and Btrfs send a stream, and bcachefs has no sender.
The lease of `LEASE_PROTOCOL_DESIGN.md` is compared with the cluster
filesystems instead. Every time in the table is that system's default, and
an administrator can set it.

| item | this driver | GFS2 | OCFS2 | CephFS | Lustre | NFS 4.1 | step |
|---|---|---|---|---|---|---|---|
| Where the data is | each host's own disk | one shared disk | one shared disk | servers of an object store | servers | one server | |
| Who may write at once | one host for a whole PFS | every host | every host | every client | every client | every client | P33 |
| What is granted, and by whom | the term of one PFS, by a majority of its masters | a lock for each inode, by a lock manager | locks for each inode, by a lock manager | capabilities for each inode, by a metadata server | byte ranges and inode bits, by the servers | a file, by the server | P32, P33 |
| A holder that stops answering | its term ends by the clock, 10 s by default | the others wait for it to be fenced; a node that meets an error withdraws by itself | it resets itself after 60 s without the disk or its quorum | evicted after 300 s | evicted after at least 100 s | its delegation goes after 90 s | P26 |
| What stops a lost writer's late write | it reaches the lost writer's own disk alone, and no `fsync` over it is answered once a majority has a later term | power or storage fencing from outside | the reset, by timers | the object store refuses it | the server refuses it | the server refuses it | |
| Hosts that hold a change when `fsync` returns | a majority, each on its own disk | the shared disk alone | the shared disk alone | the store's replicas | the server's storage | the server's storage | |
| Takeover when the writer is lost | by a remount, by hand | a survivor replays its journal | a survivor replays its journal | a standby takes over, after 15 s of silence | a failover server, 300 s window at most by default | clients wait up to 90 s and reclaim | P26 |
| Another host's reads | from the writer's device, and what the reader has cached is as of its last pass; `ENOTCONN` while no writer is reached | current | current | current; shared mappings are not | current | as of its last open | P32 |
| Adding or removing a member | by hand, in a written order | by its cluster manager | on every node, in one of its modes | by its monitors | by its management server | not a question | P26 |
| How it is tested | each failure cell with a control that must fail; two and three hosts on one machine | its suite was not read | a multi-node suite | a large suite that kills servers at random | fault injection and long recovery suites | its suite was not read | P19, P27 |

**Ahead.** An `fsync` that returns when a majority of ordinary hosts hold
the change on their own disks, inside the filesystem, with no shared disk,
no metadata server and no fencing device. CephFS reaches the same promise
through a separate storage cluster.

**Behind.** One writer for a whole PFS where the others lock by inode or
by byte range. No takeover without an operator. What a replica has
cached is old by up to a pass, and it reads nothing while no writer is
reached. No daemon is shipped. No reading between two physical
machines, so the clock the lease rests on has been tested on one clock.

**The clock.** OCFS2 rests its safety on timers as this lease does. CephFS
and the servers use the clock to decide when to evict and something else to
refuse the late write. Here each member writes to its own disk, so a lost
writer's late write reaches no other member's disk; what the clock protects
is the reader of the lost writer and the order of two terms.

## Speed

Unmeasured against OpenZFS and bcachefs, and against Btrfs only in
`latency.sh`'s passes. `PERFORMANCE.md` has every timing there is. Two known
costs stand against it, in the processor's work at 1.0.187: a cold read of a
big file takes about five times ext4's, and a `sync` after many small changes
seven. Creating, renaming and removing files and writing a big one in order
take less than ext4's; whether
creating them goes faster with more writers, which it did not at 1.0.182, has
not been timed since.
P30 begins with one bench over all of them on one machine, and then takes
its costs in the order it ranks them.

## What would make it the better choice

The roadmap's qualification step (P20) is held to this page. For a row to
read "ahead" or "level" there, the same workload has run on both on one
machine, the versions and settings are recorded, the rival was configured
as its own manual advises, and the result is published when it is the worse
one too.

## Where being ahead is not promised

No filesystem wins every row, and some of these are choices.

- **Years of use.** OpenZFS and Btrfs have been relied on for more than
  fifteen years on more machines than any plan here can reach. Tests shorten
  that distance and do not remove it.
- **Mainline.** Btrfs comes with every kernel. This driver is built beside
  one, as OpenZFS and bcachefs are.
- **A small `fsync` on a busy volume.** The rivals write a short log and
  replay it after a crash. This one writes a new tree for the file and replays none.
  P15 may close the gap and is built only if that promise stands.
- **An `fsync` across hosts.** It waits for another host to copy the change,
  where a shared disk needs nobody else. That is the price of surviving the
  loss of a disk without a storage network, and it stays.
- **Many servers and many clients.** CephFS and Lustre spread one filesystem
  over hundreds of servers and serve thousands of clients. No step here
  spreads a file over hosts: every master holds the whole tree, and there are
  at most eight. The work is for a few hosts that each keep a copy.
- **Years of use across hosts.** GFS2, OCFS2, CephFS and Lustre have run in
  production for more than ten years, and all but Lustre are in the kernel.
- **Finding every duplicate as it is written.** OpenZFS can, for a table in
  memory. Here the recent ones are found at no such cost, and P25's pass
  finds the rest later.
- **Things OpenZFS has and no step here builds.** A record size chosen for
  each dataset, where a block here is 64 KiB or the size of a smaller file's
  data. A block device carved out of the pool; a file under the loop driver
  serves. A separate device for the intent log, since there is no such log.
  An administrator's rights handed out by dataset.
- **Writes past the page cache.** Not planned. Reads past it are built if
  they are measured to pay (P28).

The aim is a better choice for a named kind of user at the end of each
stretch, shown by P20's runs, and not a claim about every workload.

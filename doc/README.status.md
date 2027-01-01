Status
======

The driver mounts HAMMER2 volumes read-write on Linux 7.4 and newer, those
DragonFly wrote included, and DragonFly has read back every operation it
carries. The tree is at 1.0.193 in `CHANGELOG.md`; the newest tag is
`v1.0.4`, the last release.

One machine is the finished half: files, directories, snapshots,
compression, a full disk, a power cut and a disk that fails each have a
row in the first table below with the script that reads it.

A cluster is the newer half. A SLAVE on a second disk of the same machine
is kept in step with its MASTER, and two MASTERs on one machine answer by
quorum. Across machines a master is reached over a link that runs over
kernel TLS (`cluster-wire.sh` with `H2_WIRE_PASS=1 H2_WIRE_TLS=1`,
`wire-run-20261103-111156`), and one machine at a time writes, under a
lease. `doc/STATUS_SNAPSHOT.md` has what each member does and answers, and
`doc/LEASE_PROTOCOL_DESIGN.md` the design and what is not built. No tree
has written the cache coherency of Dillon's design; `doc/CCMS_DESIGN.md`
says what is left of it.

What does not work yet is in `doc/WHAT_WORKS.md`, the order of the work in
`doc/README.roadmap.md`. How the cluster's parts were built and read, up
to 1.0.84, is in `doc/history/cluster-build-up.md`.

| what | state | read by |
|---|---|---|
| mount read-only by PFS label, list, read, symlinks, LZ4 and ZLIB blocks | every fixture file compares byte for byte with the tree it was made from, on `makefs` media and on media DragonFly wrote, including a DragonFly guest's installed root | `test-fixtures.sh` |
| media that fails its checks | a block whose check code does not match is refused on read; a volume header that fails its crc is not mounted | `fuzz-mount.sh` |
| mount read-write, every write operation from a byte written to a directory renamed | written here, read back and checked by DragonFly | `f4-roundtrip.sh` |
| a writer killed, a kernel panicked, the power cut, a header torn | each left a volume that both this port and the FreeBSD port recovered to the same tree | `crash-matrix.sh`, `cut-flush.sh` |
| remount from read-only to read-write | runs the same recovery the mount path runs; refused when the device itself is write-protected, while a remote element is registered, or when that recovery fails | `doc/history/verification-record.md`; the remote-element refusal by `cluster-wire.sh`'s `H2_WIRE_ROGATE` control |
| HAMMER2's ioctls | answer as Linux ioctls, so `hammer2-utils` drives the volume; a snapshot taken here mounts on DragonFly and reads back the tree as it stood | `pfs-domains.sh` |
| a file handle, as a file is looked up by number rather than by name | `name_to_handle_at(2)` and `open_by_handle_at(2)` open the object a handle names and no other: two files' handles open two different inodes, a handle with a bit flipped in its inode number is refused, one to a removed file goes stale and does not answer the file made after it, and a directory handle reopens and lists | `test-enospc.sh`, `test/hammer2-fh.c` |
| mmap and exec | files map and execute; a kernel has booted with a HAMMER2 root | `root-boot.sh` |
| a full volume | the fill is refused as the other trees refuse it, and the volume unmounts clean; the reserve counts the dirty pages of every PFS that allocates on a device, two PFS on one volume and a cluster mastered on two, so the second of two writes that together cross the margin is refused and both files read back; the defects the fill found are in the record | `test-enospc.sh`, `test/hammer2-reserve-share.sh` |
| a million files, and a Nix closure of two hundred thousand | written through the write path, counted on both sides, identical on both, lockdep on throughout | `million-tree.sh`, `nix-closure.sh` |
| one large file | on the release build of the kernel of record, a 512 MiB file written with `fsync` in 0.68 to 0.70 s (731 to 753 MiB/s) in five of six runs and 0.88 s in the sixth, and read back at 5689 to 6400 MiB/s, 5.1 to 6.5 times DragonFly's own kernel reading the same file in the same run (895 to 1107), every block verified on its own CPU (2026-11-12); ext4's and btrfs's write rates in the same runs moved tenfold from run to run, the host's cache rather than the filesystem, so no ratio to them is claimed; every reading before 2026-09-07 was the debug kernel's | `throughput.sh` |
| space a remove does not free | the bulkfree scan frees it | `bulkfree.sh` |
| a device in error | `hpanic` marks the device and returns; the writer is told `EIO`, the mount goes read-only, the media stays at the last good sync | `hpanic-contain.sh` |
| a device that fails a write | the volume commits nothing more: no block and no volume header after the failed write, `EIO` to a write and to every `fsync`, once from `syncfs` to each descriptor, a second volume beside it unaffected, and the failed one mounts again from its last commit; a data block the allocator finds no place for is its file's failure alone, as on ext4, and one the device refuses stops the volume like any other | `fsync-errseq.sh` |
| where a file's data is, and what it occupies | `SEEK_DATA` and `SEEK_HOLE` answer the whences of `lseek(2)` and `->bmap` is registered, so a sparse file copies and archives as one, including a file asked about before it has been written back, which the blockref tree alone reported as all hole and which the seek now reads from the page cache's dirty and writeback tags rather than writing back; a successful seek leaves the file position at its answer and a failed one leaves it where it was, and the size, the tags and the tree are read under `i_rwsem` shared for the whole seek, the tree on a cluster of local elements by a walk of each voting element's blockref arrays that makes no chain for a block on the media, several MASTERs answering only when their walks agree; a seek or a map through a remote element asks its server for block positions without their data, which a server older than that request still ships; `st_blocks` is recomputed on every stat, so a file that grew in the mount reports what it holds, on a regular file and a symlink alike, and a file's blocks written and not yet written back count from the page cache's dirty and writeback tags, where they read 0 until the flush, at the cost of a walk of those tags on each stat of a file that has them (1.0.98); `->fiemap` answers FIEMAP from the same tree read, under `i_rwsem` shared for the whole call, with block addresses, compressed blocks `ENCODED`, unwritten ones `DELALLOC` and a file whose data lives in its inode one `DATA_INLINE` extent, so `filefrag -v` reads this port's layout and reports the hole as a gap | `test-enospc.sh`, `test/hammer2-fiemap.c` |
| a filesystem freeze | `fsfreeze(8)` freezes and thaws (`->freeze_fs`/`->unfreeze_fs`), canceling the port's own syncer while frozen; a write to a frozen volume blocks and is released by the thaw; the port's own writers outside the VFS (the cluster server's snapshot, delete and lease commands, the sync thread's pass, the writing ioctls) refuse a device any mount of which is frozen, and `->freeze_fs` waits for those already counted in | `test/hammer2-fiemap.c` |
| two files holding the same data | the second copy points at the first one's media; a 4 MiB duplicate cost 2 blocks against the first copy's 64, with `tmpfs` and `btrfs` charging it full price as the control | `test-enospc.sh` |

Every row above was measured, and the measurements are in
`doc/history/verification-record.md`, section by section in the order
they were taken, with the instrument, the date and the defects each one
found. `CHANGELOG.md` is the enumeration of what landed. This file is the
one to correct rather than to argue with: if a claim here is stale, it is
a defect.

## What is in the tree

| file | lines | origin |
|---|---|---|
| `hammer2.h` | 2866 | DragonFly, in the FreeBSD port's shape: the types that face the OS are rewritten, and the port's own state (the partial commit, the synchronization pass, the lease) is added. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_disk.h` | 1343 | DragonFly, carried; `struct uuid` defined locally, and the `LNK_VOLCONF` section the FreeBSD port deleted carried back for `hammer2_iocom.c`, the `copyinfo[]` array taking the 32768 bytes the port had kept as reserved |
| `hammer2_ioctl.h` | 290 | DragonFly, carried; `<linux/ioctl.h>`, `HAMMER2_MAXPATHLEN` pinned; `HAMMER2IOC_RECLUSTER` restored for the message core, and the six remote ioctls with `hammer2_ioc_remote_t` as upstream declares them, for stage 2b of the cluster protocol note; and the cluster link's TLS inputs, `struct hammer2_link_tls`, which `RECLUSTER` takes from its reserved bytes, the file's one `XXX`, with stage 5.5's pairs binding each key to the cluster ids its link may carry and an assertion that the argument keeps upstream's 256 bytes |
| `hammer2_admin.c` | 1457 | FreeBSD port, carried, with marked changes in how answers of several masters are collected. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_freemap.c` | 1390 | FreeBSD port, carried, with marked changes for a refused allocation and for the recovery pass. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_xops.c` | 2253 | FreeBSD port, carried byte for byte but the marked lines. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_ioctl.c` | 2551 | FreeBSD port, carried, with the snapshot and delete bodies split out so that the synchronization thread can call them. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_bulkfree.c` | 1292 | FreeBSD port, carried, with a marked note of the inodes no name leads to. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_chain.c` | 6811 | FreeBSD port, carried byte for byte but the marked lines, most of them what happens after a failure that upstream answers with a panic. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_flush.c` | 1822 | FreeBSD port, carried; the device flush and the volume header write are the port's. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_cluster.c` | 581 | FreeBSD port, with the quorum of `hammer2_cluster_check()` restored from DragonFly. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_synchro.c` | 5375 | DragonFly, carried, with the most marked lines of any file: the pass that works from a snapshot, its pruning and audit, and the lease's part in it. [Differences](PORT_DIFFERENCES.md). |
| `kern_dmsg.c` | 2340 | DragonFly's `sys/kern/kern_dmsg.c`, the message core, carried whole with marked lines. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_iocom.c` | 1211 | DragonFly, carried, with the link's admission and the cluster protocol's first two stages added. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_msgops.c` | 81 | DragonFly, carried whole but for the include block; its two functions have no caller upstream either |
| `hammer2_ccms.c` | 428 | DragonFly, carried whole; `panic()` becomes `hpanic()`, and nothing in the module calls it but a test build. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_ccms.h` | 183 | DragonFly, carried; the `<sys/...>` includes dropped for this port's single `"hammer2.h"`, the guard renamed, and the `#ifdef _KERNEL` wrapper around the API dropped, there being no such split here |
| `hammer2_subr.c` | 458 | FreeBSD port, carried; the timestamp, the signal check and the two `timespec64` signatures are marked `XXX` in place, and `hammer2_getnewfsid()` is not carried |
| `hammer2_inode.c` | 2988 | FreeBSD port, carried; `hammer2_igetv()` is this port's, on `iget5_locked()`. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_vfsops.c` | 7160 | FreeBSD port, with DragonFly's synchronization threads restored; the mount, the options and the sync are written for Linux. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_strategy.c` | 4452 | this port's: reading and writing a file's blocks through the page cache, compression included. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_vnops.c` | 5501 | this port's: the inode, file and address space operations. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_ondisk.c` | 1108 | FreeBSD port; the volume-header verification half carried, the device half rewritten on `lookup_bdev()` and `bdev_file_open_by_path()`, and four functions not carried: `hammer2_lookup_device()` and the three GEOM access helpers |
| `hammer2_export.c` | 416 | this port's; the Linux file-handle surface, which no BSD tree has in this shape: the interface is the kernel's `export_operations` where DragonFly reaches NFS through `vfsops`, and the encoding is DragonFly's (`hammer2_vfs_vptofh()`), the inode number masked with `HAMMER2_DIRHASH_USERMSK`; the reverse lookup is the FreeBSD port's `hammer2_vget()`, built on the carried `hammer2_lookup_desc` XOP, run once more under the target's order on EDEADLK, marked `/* Linux */` |
| `hammer2_savelog.c` | 894 | this port's; the log for small saves behind `-o savelog`, which no BSD tree has: the record, the gate between savers and commits, and the replay. "The save log" in `doc/README.capabilities.md` |
| `hammer2_mount.h` | 66 | FreeBSD port, carried, with DragonFly's `cluster_fd` restored; `hammer2_chain.c` includes it |
| `hammer2_xxhash.h` | 344 | ours: the kernel's `xxh64()` under the core's `XXH64` name and HAMMER2's seed |
| `hammer2_io.c` | 2680 | the block cache: hash and dedup halves carried, the OS half written on the page cache. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_remote.c` | 7635 | this port's: the server and the client of an element on another host, and the lease. [Differences](PORT_DIFFERENCES.md). |
| `hammer2_os.h` | 2295 | ours, the OS shim |
| `hammer2_compat.h` | 225 | ours, kernel look-alikes; the BSD `vtype` enum and the `MNT_WAIT` pair, which no Linux header has |
| `hammer2_rb.h` | 228 | FreeBSD port's `RB_SCAN`, carried, with DragonFly's scan bookkeeping over the vendored tree |
| `sys/tree.h`, `sys/queue.h` | 2165 | vendored from freebsd-src, unchanged but for `__unused` |
| `sys/dmsg.h` | 1010 | DragonFly's `sys/sys/dmsg.h`, the message format, carried with marked lines. [Differences](PORT_DIFFERENCES.md). |
| `sys/cdefs.h` | 36 | ours, three names the two vendored headers need |

### Upstream heads, as last read

Read from the forge on 2026-12-22, before 1.1.0's tag. The three ports are
at v1.2.13 and `hammer2-utils` at v0.5.0, unmoved. DragonFly's
`sys/vfs/hammer2` has eighteen commits since the last reading, up to
`d846337ff` of 2026-12-15, each read against this tree:

| DragonFly | what it does | here |
|---|---|---|
| `fde6d850e` | the last drop of a parentless chain released a NULL parent's spin | the same line stood; taken in 1.0.179 |
| `911533c71` | a device node's numbers in `stat` | read from the inode here (`hammer2_igetv()`) |
| `cb7c91339` | setgid dropped on create for a creator outside the group | never open here: `mode_strip_sgid()` in `hammer2_inode_create_normal()`, and the group is the directory's only where the directory is setgid |
| `24a9bebad` | growing a version 1 volume made it unmountable | the same line stood; taken in 1.0.179 |
| `c6b1b40a3` | a new indirect block can be wider than its parent | fixed here first and another way: `ncount` is bounded under the parent's span, so the block is one level narrower where DragonFly's covers the parent whole |
| `db2e91aaa` | a spin never released in `hammer2_chain_repchange()` | fixed here first, the same line |
| `352895648`, `723492562` | the XOP thread array replaced under running threads, and a slave's threads never stopped | no such threads: XOPs run on the caller or a workqueue |
| `827e994bb`, `3d36a3b2b` | `mirror_tid` and `modify_tid` trade names, in the block reference and the volume header; the offsets stay | not taken: the media is the same, and the port keeps the names its origin, the FreeBSD port, has. A patch for DragonFly is written in its names |
| `3debef466` | an inode with no chain on an element faulted | fixed here first, the same answer |
| `32c261823` | a slave's copies never reached its media | fixed here first, another way: both passes mark what they copy for the flush and flush it themselves (`hammer2_sync_flush()`) |
| `8c2cea395` | a replaced block resized to its own size | fixed here first, the same line |
| `66c239177` | a slave's root rewritten with the master's identity | fixed here first, the same four fields |
| `655836cb9` | a slave mounted with `local` is read-only | the port has no `local` mount option |
| `f6121679f` | frontend changes go to masters only, and a slave gets everything from its thread | not taken yet. Here a frontend's changes still go to a local slave as well, and the pass puts right what they leave; it is the better division, and the first thing to weigh after 1.1.0 |
| `874b3ab02`, `d846337ff` | the frontend may not drop a slave's chain from an inode, taken back three days later | nothing to take |

The reading before it. Read from the forge on 2026-10-04, the check `doc/README.maintenance.md`
names and the one made before a tagged release: the FreeBSD, NetBSD and
OpenBSD ports are all at v1.2.13, tag and branch head alike, which is what
the snapshots beside this repository hold (`3df307f`, `64095c3`,
`a3747df`), so nothing there has moved since the carry.
`kusumi/hammer2-utils` is at v0.5.0, also tag and head alike.
DragonFly's newest commit under `sys/vfs/hammer2` is `40e5c5625` of
2026-09-02, which puts the unmount chain dump under `#if 0` in
`hammer2_vfsops.c`, and the one before it, `30436b52c` of 2026-09-01,
touches `hammer2_vnops.c` and `hammer2.h`. Nothing had moved since the
reading of 2026-09-29 below; the four figures are the same and the date is
the only change.

The earlier reading of this section said those commits touch nothing in the
carried set, and that is wrong: `hammer2.h` is carried from DragonFly at
`22b0532`, so the claim was false for a file the sync decision turns on.
The commit is harmless here, which was checked rather than assumed:
`30436b52c` removes `struct lockf advlock` from `struct hammer2_inode` and
replaces the port's `hammer2_vop_advlock` with `vop_stdadvlock`, and this
port's copy of the struct carries no `lockf` member and has no advlock vop,
because the BSD-only type is not the format. It is recorded because a
decision that rests on a wrong reading of which files are carried is a
decision that will be wrong the first time a change is not harmless.

`hammer2_disk.h` and `hammer2_ioctl.h`, the format and ioctl surfaces, have
had no commit since the carry but the renaming above, which moves no byte. The kernel of record is a separate pin and **has** moved,
from the 7.3 release candidates to 7.3 and then to 7.4, which shipped on
2026-12-20 and became the pin and the floor the next day:
`KDIR=~/Projects/systems/kernels/linux-7.4`, with its release, KASAN and kernel TLS trees
beside it and the guests booting `h2debug-7.4tls` and its five siblings
built from them, the 7.3 builds kept beside them. Against 7.4 the syntax
gate reports 130 checks and 0 failed. Its `checkpatch.pl` reports the same
63 rows and 1,957 hits as 7.3's on this tree, so the style baseline moved
only its two header lines. The readings of the move, and of what 7.4
changed in the paths the port calls, are in
`doc/history/verification-record.md`.

## What has been verified

Sixteen of the eighteen gates pass with no environment variables set on a
machine that has the kernel of record installed, as they have since
2026-08-26: the syntax gate finds that tree, and the style gate finds its
`checkpatch.pl`. The other two, `test-fixtures.sh` and `test-enospc.sh`,
report COULD-NOT-RUN there and on every machine without a guest, a set of
fixture images and a `KDIR` matching the guest's kernel, which is most of
them and all of CI. Measured on 2026-10-14 on this machine: 15 pass, 2
COULD-NOT-RUN, and both of those pass once `KDIR` names the guest's kernel
tree, which is what makes 17 the count of gates rather than of gates that
happen to run unattended.
What that unattended style run can say depends on which checker it finds.
The gate searches for the kernel of record the way the syntax gate does,
`/lib/modules/$(uname -r)/build` then `H2_KERNEL_TREES` then
`$HOME/Projects/systems/kernels/*` then the store, and prefers the checker whose `sha256`
matches the baseline's, then one whose own tree reports the baseline's
version. Either can report an unchanged set. Only the first can charge a
moved set to the code: a version-matched checker with a different hash
exits 2 on a diff, because its counts are not the baseline's counts. So the
run after a carried file lands needs the baseline's checker reachable,
which on a machine holding the trees of record under `$HOME/Projects/systems/kernels` it
now is, and otherwise `CHECKPATCH` pointed at it. `KDIR` does not select
the checker the way it selects the tree in the syntax gate: it is only the
first place searched, and a checker matching the baseline's `sha256`
anywhere else in the search wins over it. Before 2026-09-29 the
search skipped `$HOME/kernels`, so on that machine the unattended run
found only the host's 7.2 checker and refused outright. Saxum's delegator, which runs these same gates from another
repository, enumerates `script/test-*.sh` instead of naming them, so a gate
added here is picked up there without an edit. Each gate prints its own
count, and the gates are the authority; the dated figures below are snapshots
of one run.

`test-checkpatch.sh` is the one that commonly cannot run on a machine that
does not carry the kernel of record: `checkpatch.pl` ships with no kernel
headers package, so without a reachable tree it exits 2 unless `CHECKPATCH`
or `KDIR` points at one. That is could-not-run, not a pass.

- `script/test-shim.sh` and `script/test-syntax.sh`: 6 and 28 on 2026-08-26,
  two of the thirty-four being controls that must fail and do. The shim
  gate's sixth check is the one that reads its own coverage: an inline the
  driver never calls is barely checked by the compile, and the count says
  whether any are missed.
- `script/test-checkpatch.sh`: holds the style deviation set at its recorded
  856 hits under the checkpatch.pl the baseline names, and under the kernel
  of record's own patched copy, which differs by sha256 and produces an
  identical set. Neither figure travels without the checker that produced it;
  856 quoted bare reads as a mainline number and is not one. With no baseline
  present the gate refuses rather than writing one.
- `script/test-history.sh`: resolves every commit the changelog pins and
  checks its subject still matches, fails on any commit hash a tracked
  document names that is not on HEAD's history, since a message replay
  keeps every tree and moves every hash, then prints how many commits
  touching `src/` or `script/` have landed since the newest row. That last
  part never fails, since whether a commit deserves a version row is a
  judgment.
- `script/test-inventory.sh`: the directory is the population, and three
  hand-maintained lists claim to cover it: the origin table in this file, the
  Makefile's `hammer2-y`, and the filenames `script/test-syntax.sh` names one
  by one. A `.c` missing from the second is dead code; missing from the third
  is a file no compiler ever sees while every check reports passing. It also
  checks the origin table's line count against the file, which is the column
  that rots on an ordinary edit, and two rows had drifted before the check
  existed. A count column that is not a number is left alone.

  `test/` is a second population, added 2026-08-26 after two vector files
  were found tracked and named in no document here. Every file there is now
  either named by a gate or listed in `README.testing.md`. Both vector files
  turned out to be compiled by a gate in Saxum, which no search of this
  repository could have said, so that table records a contract with a
  consumer this tree does not reference.

- `script/test-citations.sh`: every `file:line` citation in a table of
  `doc/*.md` or `doc/history/*.md` resolves, and where the row names a
  symbol, that symbol is on the line. The 64 KiB inventory is thirteen
  such rows and nothing had ever read them. A line number rots on the
  next edit while still looking like a citation, and the 0.2 import
  edits exactly those files. It compares against the source
  line, never a stored baseline, and a row naming no symbol is reported as
  unanchored rather than dropped. A citation in the running prose of a
  living document is read as well, since 1.0.66: it must name a file of
  this port and a line of it that is not blank, a closing brace or a
  comment close, and it fails where its line has moved, been deleted, or
  been rewritten into a region whose shape changed, since the commit
  that wrote it; a line rewritten in its own place is a note to re-read
  the sentence, not a failure. A row naming a function beside its line
  is read for whether the line is inside that function, and a commit
  that changes a line of `doc/history/` in a line citation alone fails.
  Over the history to `d9f4944` that last check read 130 such lines in
  16 commits, eight of which had renumbered the dated record to follow
  the tree; 101 lines
  were put back, and the verification record's entry of that date has the
  count by commit.

That the gates pass means the shim is valid C in both knob positions, and
that `hammer2.h` and `hammer2_io.c` type-check against the real kernel
headers of the kernel of record with both clang and gcc.

It does not mean anything runs. `-fsyntax-only` compiles nothing and links
nothing, which is why `doc/history/verification-record.md` records what
`make` does, and everything observed running from the first mount on,
with the instrument that observed it. The shipped build mounts read-write and remounts read-write from
read-only, and upstream's recovery is carried and runs on both paths.

## What is not here

`hammer2_strategy.c`, `hammer2_vfsops.c` and `hammer2_vnops.c`. All
three are OS-facing and all three are rewrites. That is what makes them
the remaining three; it is not a claim that nothing in them can be read
off a BSD port. `hammer2_strategy.c` in particular has chain logic
around its buffer handling, and how much of that carries is a question
for the file, not for this list.

`hammer2_ioctl.c` was in this list until 0.7.0 and is not a rewrite: it
came from the FreeBSD port whole and carries fifteen `XXX`, which is
where the OS shows through rather than a reimplementation.

The carried set is eight files at 11,204 lines, measured against all three BSD
ports: `hammer2_chain.c`, `hammer2_flush.c`, `hammer2_freemap.c`,
`hammer2_bulkfree.c`, `hammer2_xops.c`, `hammer2_admin.c`,
`hammer2_cluster.c` and `hammer2_subr.c`. `hammer2_ondisk.c` landed on
2026-08-26 and is not in it: half of it is carried and the device half is
this port's, which is what `doc/provenance.csv` records as `derived`.
Whether `hammer2_inode.c` joins the carried set is what that same carry
column will say.

### Logging

Every line `hprintf` prints names the module, and a line the core builds
out of several calls stays one line. Neither was true before 2026-08-26,
and neither is visible in a compile, so `test-shim.sh` reads both out of
the preprocessor's own output rather than taking a comment's word.

Linux's native mechanism for the first is `#define pr_fmt` at the top of
every `.c` file, ahead of the first kernel header. That is unavailable to
the files that do most of the logging here: they are carried
byte-for-byte, and adding a line to one is the edit this tree exists to
avoid. Measured with only `hammer2_io.c` carrying the define, five
carried files held every other call site and printed anonymously. The
name now lives in `hprintf` itself, which is this port's macro, so there
is one copy of it and no file has to remember anything.

**The literal prefix is `hammer2: `**, and a gate matching dmesg from 0.3
on should match that. It is `KBUILD_MODNAME`, which kbuild derives from
`obj-m += hammer2.o` in `src/sys/fs/hammer2/Makefile`, so it cannot drift
without the module's own filename drifting with it. Under
`HAMMER2_INVARIANTS` the function name, command and pid follow it; without
the knob, the function name alone. Both shapes start with `hammer2: `.

The second is `printf`, which on a BSD kernel appends to the open line;
`hammer2_bulkfree.c` prints a range with `hprintf` and no newline and
finishes it with `printf`. `pr_info` closes a record per call, so that
mapping turned one line into two and dropped the second's prefix.
`pr_cont` is Linux's name for the semantics the core is written against.

It is not free. `pr_cont` deliberately does not apply `pr_fmt`, so a `printf`
that opens a line prints without the module name. Every plain
`printf` in the carried core was classified by hand on 2026-08-26, all
thirteen of them:

| where | sites | kind | under `pr_cont` |
|---|---|---|---|
| `hammer2_bulkfree.c` | 1292 | continuations of an `hprintf` that opened the line | correct, and one line |
| `hammer2_chain.c`, in `hammer2_dump_chain` | 2 | continuations | correct, and one line |
| `hammer2_chain.c`, in `hammer2_dump_chain` | 4 | line starts | correct line structure, no module name |

So four lines in the tree print anonymously, all four inside one debug
tree dumper, and no status or error path is among them. The alternative
mapping reverses that trade: `pr_info` names those four and splits the
other nine into eighteen lines, half of them unprefixed anyway. Neither
macro can be right at both kinds of site, since the discriminator is whether
the previous call ended in a newline, which is a runtime fact.
The `DEFER` in `hammer2_os.h` names the only mapping that is right at
both: build the line in a buffer and emit it once, which is a core edit.

checkpatch flags `pr_cont` deliberately and by name, and the deviation is
recorded in `README.kernel-style.md`.

### `DEFER` markers: the deliberate floors and what lifts each one

An `XXX` marks a mapping a reader should distrust. A `DEFER` marks
something this port chose not to build yet, and the rule the tree follows
is that a deferral without a named trigger is rot rather than pragmatism,
so each one carries the condition that lifts it. `test-inventory.sh`
checks that every `DEFER(` in `src/`, `script/`, `test/` and `.github/` appears in this table and that the
table has no row for a marker that is gone, because a ledger nothing reads
against the source is the same shape as an empty one.

| where | marker, verbatim | what is deferred |
|---|---|---|
| `hammer2_io.c`, at `hammer2_io_push_bufs()` | `DEFER(a commit stall measured under io_buf_only)` | the volume flush's push of dirty dios held in the port's own buffer walks the hash under `iohash_lock` and can write a block synchronously inside it; no such dio exists unless the page cache refused a block or `io_buf_only` is set, and the upgrade is a reference per dio with the push outside the lock |
| `hammer2_os.h`, at the print macros | `DEFER(a message is seen interleaved in a real mount)` | `pr_cont` is not the right mapping at both kinds of site; the table above measures the trade. The fix is a line buffer, which is a core edit |
| `hammer2_os.h`, at `hammer2_fp_tlsrec()` | `DEFER(a peer that sends KeyUpdate in practice)` | a KeyUpdate ends the link with a named line, since nothing in the module rekeys and kTLS refuses every read after one; `tlshd` sends none, and a rekey upcall is the upgrade |
| `hammer2_os.h`, at `hammer2_fp_tlsrec()` | `DEFER(a peer that coalesces or splits handshake messages)` | a NewSessionTicket is dropped only when its record holds that one message whole, by its header's length, so a record of two messages or part of one ends the link with the record-type line; GnuTLS 3.8.13, which `tlshd` links, writes each handshake message in a record of its own (`lib/buffers.c`, `_gnutls_handshake_io_write_flush()`), and a walk over every message in the record is the upgrade |
| `script/hammer2-provenance.py`, in the scope note | `DEFER(a userland file is imported into the module tree)` | the CSV generator walks the kernel core only. `sbin/hammer2`, makefs, libhammer2 and hammer2-utils are packaged separately and audited in the license audit's own tables, so `TREES` widens the day one of their files is carried into `src/` |
| `src/sys/fs/hammer2/Makefile`, at `CARRIED_CFLAGS` | `DEFER(the tree is prepared for submission)` | kbuild's `-Wimplicit-fallthrough=5` reads only the `fallthrough` attribute and upstream marks its switches with a `/* fall through */` comment, and kbuild's `-Wunused` sees `hammer2_inode_lock_temp_release()` and `_restore()`, whose only caller in either upstream is `hammer2_igetv()`, the one function this port rewrote on `iget5_locked()`, where the dance they perform has nothing to race against. They have no caller here and are not expected to gain one; they stay because deleting two functions from a carried file is a core edit. Both are suppressed on the carried files rather than edited into Linux spelling, because converting either early splits the core into two dialects. They become edits in the single conversion that also settles BSD style |
| `hammer2_vfsops.c`, at the `sync_snapshot` parameter | `DEFER(a release read through the snapshot pass alone for a stated period)` | the carried live-to-live synchronization pass stays behind `sync_snapshot=0` as the fallback and as `cluster-sync.sh`'s negative control for the snapshot phase, since the snapshot pass is one release old; it goes when a release has read every fleet result through the snapshot pass alone for a stated period, and the loop in `hammer2_primary_sync_thread()` loses its branch |
| `hammer2_synchro.c`, at the target snapshot | `DEFER(a consumer that reads a slave element directly, a static mount or a standalone slave mount)` | the design note's fork-and-swap of a live target: the slave is written in place and its snapshot is the last known-good copy; no tree swaps a cluster element's root under a live mount, and nothing in this port reads a slave element's mixed state, the cluster mount serving reads from the master and a lone SLAVE label being refused at mount |
| `hammer2_vfsops.c`, at the module parameters | `DEFER(a second filesystem-wide knob wants a per-mount value)` | the tunables are `module_param_named()` under `/sys/module/hammer2/parameters/`, one value for every mount on the machine, which is what `sysctl` gave upstream too. A per-mount knob needs `/sys/fs/hammer2/`, where ext4 and btrfs put theirs |
| `hammer2_synchro.c`, where the scan reads each action's return | `DEFER(a failing pass is measured rewriting unrelated inodes)` | the record of a failed copy is one bit on the pass's deferral list, so once a key has failed no inode root is stamped for the rest of that pass, and the next pass replaces every one of those roots again as well as retrying the failed key. Scoping the bit to the failed key's ancestry needs each deferral entry to name its parent, which the carried list does not carry |
| `hammer2_synchro.c`, the comment that opens the pass-end flush, before the debug build's `hammer2_sync_interflush_run()` and `hammer2_sync_flush()` | `DEFER(an idle pass's flush measured above a tenth of the cadence)` | the pass-end flush runs unconditionally. The root's flags cannot gate it, since a mounted PFS's sync clears the root's `ONFLUSH` on the way down (a pre-mark test skipped the flush that was needed) and a post-mark test reads the bit the walk set; a real gate needs a per-pass count of actions and stamps proved to cover every mutation. Measured 0.03 ms median idle (0.94 ms with two more prints in the window) against a 5.12 s cadence, so the count is not written until that ratio moves |
| `script/test-inventory.sh`, in the kmemleak rule's comment at the floor | `DEFER(a harness's run reuses one clear and its load twice, once under a redirection)` | the clear's marker is counted in the guest's `.out`, so the harness's one clear and load reused from a function or a loop with one run's output redirected or filtered keeps the host's count at one and adds no load line for the text rule to count; written to `/dev/kmsg` and counted from the kept kernel log, no enclosing redirection takes it, which costs a follower and a host copy in `cluster-quorum.sh` and the two fault harnesses, the ring clears those two run after the load moved, and the crash run's first half kept |
| `hammer2_remote.c`, at the flush descriptor in `hammer2_remote_xop()` | `DEFER(stage 3: a flush over the wire)` | a flush or a chain sync has no remote part in stage 2, whose remote element is read-only, so the element feeds a clean end without asking the peer, a vote of success no peer gave; every other end the element feeds is the peer's answer or reads as unreachable through `hammer2_remote_end()`. Stage 3, where a write reaches the peer, sends the flush and the chain sync as two commands, 17 and 14, and takes each end as the peer's. |
| `hammer2_admin.c`, at the order in `hammer2_xop_start_except()` | `DEFER(a guarded read failing EIO on a PFS with a remote MASTER mounted read-write)` | a peer writing its own element while this host's read runs two elements, the peer's reached through its server path, which takes none of this host's order locks, so a guarded rerun can meet the write between the elements and fail EIO. A PFS with a remote element refuses a read-write mount outside the lease. Under it only the holder writes, and a replica's frontend reads the holder's element alone (R1, 1.0.142), and it registers one source however many masters there are, so no read of a lease PFS spans two elements |
| `hammer2_vnops.c`, above `hammer2_seek_scanall()` | `DEFER(H2_WIRE_SEEKTIME's 1 GiB SEEK_HOLE above 2.5 s on h2debug-7.4tls, a PFS with a remote element mounted read-write, cluster-quorum.sh's two-master 16 GiB SEEK_HOLE above 50 ms on h2release-7.4tls with or without H2_QUORUM_SPLIT, or a third MASTER in cluster-quorum.sh)` | a PFS with a remote element reads the tree through `hammer2_xop_scanall()`, which feeds a chain per block and runs to the end of its range before the first collect, so it reads a chunk of key space at a time, growing to 1 GiB across holes and to 1024 blocks across data; so does a range on which several local voting elements disagree. A cluster of local elements walks the blockref arrays instead (`hammer2_xop_seek()`), each MASTER into its own request, the frontend taking the answer only when every walk agrees block for block at one `modify_tid` (`hammer2_seek_vote()`). The remote element has no blockref array here, so the scan stays its own until a seek request the cluster transport carries lets it walk. Until N10.6 the trigger was a remote dense seek of 1 GiB above 1 s, written before any reading; `cluster-wire.sh` under `H2_WIRE_SEEKTIME=1` then read SEEK_HOLE at 0 across a 1 GiB file through the remote element at 1.217 s median of three (`n10-6-seq2.log:1195`, `h2debug-7.3tls`), about 19.5 s at 16 GiB if the scan stays linear, an extrapolation: a 16 GiB run would read the file over the wire twice more for its digests. A PFS with a remote element refuses a read-write mount (`hammer2_get_tree()`, `hammer2_vfsops.c:2955`) and remount (`hammer2_reconfigure()`, `hammer2_vfsops.c:4477`), and a lease member's election detaches every remote element before the PFS turns read-write (`hammer2_lease_elect()`, `hammer2_remote.c:6447`), so no writer waits there; the 2.5 s clause catches the remote scan growing beyond twice its one reading. Two local MASTERs took the scan until the vote, and a writer beside their SEEK_HOLE loop waited 27.87 ms at 512 MiB, 228.39 ms at 4 GiB and 914.05 ms at 16 GiB (`n10-6-seq8.log`, `h2release-7.3tls`). On two MASTERs the quorum is both, so the first block their walks differ on is held by one alone or by the two at two tids, which the collect fails (decision C of `doc/CLUSTER_PROTOCOL_DESIGN.md`), and a call that falls back ends there with EIO: SEEK_HOLE and the map inside the batch that disagreed, SEEK_DATA after crossing the holes before the block, a lookup per chunk and no chain; a hole the scan reaches first is the answer. The 50 ms clause is the rule the walk is held to, read on agreeing masters and with one block split (`H2_QUORUM_SPLIT`, which needs `H2_QUORUM_SEEKVOTE`'s `HAMMER2_LOCKDEBUG` module, so the split reading is that build's), and it fires if either reading passes it. A writer beside the two-master loop waited 68.85 and 74.13 ms beside SEEK_HOLE medians of 34.36 and 35.53 ms (`n10-6-seq11.log:1435-1436`, `n10-6-seq12.log:1438-1439`), about twice the seek's median, and so did the writer beside the split at 1.0.92, 65.65 ms beside 32.84 ms (`n10-6-seq14.log:1239-1241`), whose seeks each read the tree once (51 fallbacks, 10 + 41, `:1242`), which refuted the account that a seek beside the writer reading the tree twice was the cause; the cause is not attributed. Across the nine 16 GiB writer readings the ratio was 1.68 to 2.09 (`n10-6-seq9.log:1726-1727`, `n10-6-seq11.log:1435-1436`, `:1512-1515`, `n10-6-seq12.log:1438-1439`, `:1515-1518`, `n10-6-seq14.log:1237-1241`, `n10-6-seq15.log:1246-1250`), the least beside a split's 41.45 ms median; `cluster-quorum.sh` holds the writer's median to three times the rule under `H2_QUORUM_RULE_MS`, a check of its own, so no clause here names the writer. On three MASTERs a block a quorum holds at one tid is data and one a quorum lacks is a hole while the slots differ, so the scan runs on key by key and a run only a minority hold costs it a chain per block; `cluster-quorum.sh` builds two, so nothing reads that case, and the last clause names the run that would |
| `hammer2_vfsops.c`, above `hammer2_devvp_sync()` | `DEFER(a failed data write is told from a failed metadata write)` | any write the device fails stops the volume at its last commit, since a block of either kind goes to the device through the same buffers and a volume header after a lost metadata block names it. ext4 and btrfs stop for a metadata block and report a data block to its file alone; telling the two apart here means reading the block's type where the write completes |
| `hammer2.h`, above `hammer2_dev_in_error()` | `DEFER(a write on a PFS with a remote element)` | `hammer2_vfs_enospace()` reads each slot of `pfs_hmps[]` and then the device it names with no lock and no read section, as upstream's does (its `hammer2_vfsops.c`, the loop in `hammer2_vfs_enospace()`), where every other frontend path that looks at a slot's device does both inside one RCU read section. A remote element's device can be freed under such a reader when its link ends. The function is reached by writes alone, and a PFS with a remote element mounts read-only, a lease holder emptying its remote slots before it turns read-write (1.0.141), so nothing reaches it there today; the read section is a core edit owed when that gate opens |
| `hammer2_vfsops.c`, at the `lease_ack_ms` parameter | `DEFER(section 1's worst row read at a user's tree size)` | a lease holder's `fsync` waits at most 30 s for a replica's `VERIFIED` and then answers `ETIMEDOUT`; 30 s is above one 5 s poll and one pass at the test cells' size, and the lease note's section 1 estimates an unpruned pass of a million files near 22.6 s at worst, so the default is read again at the tree size a user runs |
| `hammer2_vfsops.c`, at the `lease_p3_ms` parameter | `DEFER(section 1's worst row read at a user's tree size)` | a promotion waits at most 60 s for its rollback and the mount then answers `EBUSY`; the rollback is a full compare, 11.9 to 12.1 s at a million files on the release build (1.0.162), so 60 s is five times that, read again at the tree size a user runs |
| `hammer2_remote.c`, above `hammer2_lease_members_locked()` | `DEFER(a member replaced while its cluster serves)` | a lease cluster's members are the rows an operator writes on each device, which count members and name none; adding, removing and replacing are ordered steps (`doc/LEASE_PROTOCOL_DESIGN.md`, "Leaving and replacing, as built"). The upgrade carries the member set in the term and has a majority of both sets grant a change |

The middle column is the marker as it is spelled in the source, because
that is what the gate matches on: a reworded trigger in either place is a
failure rather than a drift.

A second marker is older and no gate reads it. A comment beginning
`ponytail:` marks code that is deliberately simpler than it could be,
and names the ceiling of the simple form and the measurement that would
justify the fuller one: the chain lock's single wait queue is one, to be
split by kind if the lock ever shows in a profile. Where a `DEFER` says
a thing is not built, a `ponytail:` says it is built plainly.
`git grep -n 'ponytail:' src` lists them. No table here repeats them,
since a table nothing checks against the source is what the paragraph
above warns about.

Lifted 2026-09-07: `DEFER(every hpanic site has an error its caller
propagates)`, at `hpanic` in `hammer2_os.h`. Its trigger was the
reading `README.porting.md` names, a fault fired from
`hammer2_base_insert` with the writer told `EIO`, the mount read-only,
`umount` and `rmmod` returning and the device byte-identical to the
last good sync, and `script/hpanic-contain.sh` with `H2_KNOB=3` read
it that day against its control.

### `XXX` marks: how much of the core is not a carry

0.2's fourth exit criterion asks for this count. An `XXX` is the BSD ports'
mark for a mapping that is not mechanical, so the number says how many places
a reader should distrust. Counting raw occurrences answers the wrong
question, the carried files arriving with upstream's own. Measured 2026-08-26
against the FreeBSD port at
`3df307f` (v1.2.13), by file, ours minus upstream's; the first column
re-read 2026-09-07 after every `hpanic` site got its way out and
`hpanic` returned, seventy lines in eight files, each a mark, and again
2026-09-20 for the two marks that describe the io hash lock, which is one
for the device where DragonFly has one per bucket:

| file | `XXX` | upstream's | this port's |
|---|---|---|---|
| `hammer2_chain.c` | 202 | 18 | 184 |
| `hammer2_freemap.c` | 27 | 5 | 22 |
| `hammer2_bulkfree.c` | 13 | 4 | 9 |
| `hammer2_xops.c` | 59 | 1 | 58 |
| `hammer2_io.c` | 16 | 2 | 14 |
| `hammer2_os.h` | 3 | 0 | 3 |
| `hammer2_flush.c` | 53 | 8 | 45 |
| `hammer2_subr.c` | 7 | 0 | 7 |
| `hammer2_cluster.c` | 12 | 0 | 12 |
| `hammer2_ccms.c` | 3 | 1 | 2 |
| `hammer2_ccms.h` | 0 | 0 | 0 |
| `hammer2_synchro.c` | 278 | 7 | 271 |
| `hammer2_ondisk.c` | 23 | 1 | 22 |
| `hammer2_inode.c` | 60 | 6 | 54 |
| `hammer2_vfsops.c` | 139 | 9 | 130 |
| `hammer2_ioctl.c` | 95 | 3 | 92 |
| `hammer2_strategy.c` | 56 | 0 | 56 |
| `hammer2_vnops.c` | 10 | 0 | 10 |
| `hammer2.h` | 77 | 3 | 74 |
| `hammer2_export.c` | 0 | 0 | 0 |
| `hammer2_savelog.c` | 0 | 0 | 0 |
| `hammer2_remote.c` | 0 | 0 | 0 |
| `hammer2_disk.h` | 13 | 1 | 12 |
| `hammer2_admin.c` | 22 | 0 | 22 |
| `hammer2_compat.h` | 0 | 0 | 0 |
| `hammer2_ioctl.h` | 1 | 0 | 1 |
| `hammer2_mount.h` | 1 | 0 | 1 |
| `hammer2_rb.h` | 4 | 0 | 4 |
| `hammer2_xxhash.h` | 0 | 0 | 0 |
| `sys/tree.h` | 1 | 1 | 0 |
| `sys/dmsg.h` | 23 | 2 | 21 |
| `kern_dmsg.c` | 45 | 5 | 40 |
| `hammer2_iocom.c` | 50 | 3 | 47 |
| `hammer2_msgops.c` | 1 | 0 | 1 |
| total | 1294 | 80 | 1214 |

The right-hand column is this port's own, summed in the table's last
row. Its per-file figures are not repeated here in words: a list kept
beside the column fell behind it twice, the second time by twenty-one
marks across the lever 2 commits. `test-inventory.sh` checks only the
first column and its total against the source; the other two are the
dated subtraction above, and a mark this port adds moves the right-hand
column by the same amount as the first.

`hammer2_admin.c`,
`hammer2_xops.c`, `hammer2_bulkfree.c`, `hammer2_chain.c`,
`hammer2_cluster.c` and `hammer2_mount.h` were byte-identical to that
upstream commit under `cmp` on 2026-08-26. None of the six is on
2026-10-27, read against `3df307f` in the FreeBSD clone; the table
above counts their marked lines, and `hammer2_mount.h`'s origin row
names its change.

The table covers every `.c` and `.h` under `src/sys/fs/hammer2/` whatever
its count, and any file elsewhere under `src/` that holds a mark, so
`src/sys/sys/queue.h` is absent by the rule rather than missing from it
while its sibling `tree.h` has a row;
`test-inventory.sh` checks the total column against `grep -c` and both
directions of that population. It did not until 2026-08-26, and had
drifted in the way an ungated count does: `hammer2_disk.h` and
`src/sys/sys/tree.h` were missing while both carry a mark, and
`hammer2_cluster.c` was listed at zero, which is what made a partial table
read as an inventory. Neither omission moved the count, which was fifty-two when this was measured. The two marks that prompted this
are their authors': `hammer2_disk.h`'s first is Dillon's note on the
reserved area, present in the FreeBSD commit above, and `tree.h`'s is
FreeBSD's own `XXXLAS`, which the vendoring left alone. `hammer2_disk.h`
gained a second, this port's, when `->statfs` landed and needed an
`f_type`: `<uapi/linux/magic.h>` carries no entry for this filesystem, so
the constant is the high half of the volume identifier, which spells HAM2. The two remaining columns are a
subtraction against a tree that is not on most machines, so they are not
gated and carry their measurement date instead.

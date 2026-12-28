# What works, what works with a caution, and what is missing

The long form of the README's "State" line. `README.status.md` is the
authority on what exists and what has been verified, and
[CHANGELOG.md](../CHANGELOG.md) has the version that brought each part.

## What the project is

HAMMER2 is Matthew Dillon's copy-on-write filesystem for DragonFly BSD:
snapshots, transparent compression, block-level deduplication, an
integrity check on every block, and a design that has been in production
use for a decade. Tomohiro Kusumi has since ported it to
[FreeBSD](https://github.com/kusumi/freebsd_hammer2),
[NetBSD](https://github.com/kusumi/netbsd_hammer2) and
[OpenBSD](https://github.com/kusumi/openbsd_hammer2), and written the
Linux userland ([hammer2-utils](https://github.com/kusumi/hammer2-utils),
[hammer2-fuse](https://github.com/kusumi/hammer2-fuse)). The kernel side on
Linux is the piece that has been missing.

This is that piece, built the way his three ports are built: the DragonFly
core is carried and kept readable as DragonFly's, with every port edit
marked in place, and an OS shim makes it compile. Same file
names, same shim split, same section order, so a fix found here is legible
to the other three and can travel.

## What it can do

It mounts a HAMMER2 volume read-write, lists it, reads it, follows its
symlinks, writes to it, takes snapshots of it, and refuses media whose
checksums do not match. Files on it can be mapped and executed, so a
volume can be a root filesystem, and one has booted as one: a static
init on an otherwise empty volume, once, on a guest.

At a glance, on a kernel of 7.4 or newer:

+ works: mount read-write by PFS label, read, write, mmap and exec,
  snapshots and writes into them, a filesystem across two volumes,
  PFS create, delete and list through `hammer2-utils`,
  LZ4 and ZLIB media, deduplication, crash recovery to the same tree as the FreeBSD port,
  `SEEK_DATA` and `SEEK_HOLE` so a sparse file copies and archives as one, `FIEMAP`
  so `filefrag` reads the layout, and a freeze `fsfreeze` can drive
+ works with a caution: a volume filled to capacity refuses the fill and
  keeps every accepted file whole, after seven defects in that path were
  found and fixed; read "A full volume" below before trying it. A
  real Nix closure of two hundred thousand files copies in and reads
  back beside squashfs, erofs and ext4, identical on a 4 GiB guest with
  four writers, the write path taking a folio smaller than its block
  and the device side a buffer of its own when the page cache cannot
  give a 64 KiB folio; `doc/IO_MODEL.md` has both and the run
+ new and narrow: a SLAVE PFS on a second device of the same host is kept
  in step with its MASTER by DragonFly's synchronization thread, and a
  cluster of two MASTERs on two devices is written and read through the
  quorum that requires both to agree, every file reading back what was
  written; both on the debug and the sanitizer kernel. A master on
  another host is read too: over the transport and message core carried
  since P5 and P6, a slave's synchronization pass on one guest copies the
  master's PFS on another through a remote element, from a snapshot the
  master takes at the slave's request, and P7's five criteria read on
  two hosts as well as on one (`doc/CLUSTER_PROTOCOL_DESIGN.md`, stages 1
  and 2). The link between hosts can run over kTLS with a pre-shared
  key, its peer then admitted by key and held to the cluster ids that
  key is bound to. The synchronization pass was read over that link between two guests
  at 1.0.80, the images equal and both volumes clean on the debug and
  KASAN builds, and P7 is closed at 1.0.84 with that reading and the
  five criteria mapped to their runs. A lost quorum
  is read under the lease below, and not yet without one. A PFS with a master on another host
  mounts read-only unless its masters share P8's lease, built for two
  masters since 1.0.141 and for up to eight since 1.0.175
  (`doc/LEASE_PROTOCOL_DESIGN.md`), two to five and eight being what the
  runs read. Under it the member mounted read-write asks the others for the
  term and, elected by a majority, writes alone; a member mounted
  read-only is its replica, whose pass copies the holder's writes and
  commits them to its own device; the holder's `fsync` returns once a
  majority of the masters holds the write; the replicas renew the
  holder's term, and a holder that goes 10 s without
  a renewal refuses its reads and writes until it is unmounted; and the
  two change roles by remounting, the new holder first undoing a pass
  it had not finished and the old one replacing what it wrote past the
  new holder's start (1.0.165, 1.0.166). `doc/STATUS_SNAPSHOT.md` has each
  behavior with the version that brought it and the errno it answers
+ not yet: a package, and any write to media that is not a scratch
  image
+ not built: `O_DIRECT`, which is refused by decision. What a root
  filesystem needs and where each need stands is in
  `doc/ROOTFS_MILESTONES.md`
+ measured: small-file create and delete
  rates, mixed read/write with mmap and fsync storms, and an export
  served by `nfsd`, by `million-tree.sh`, `storm.sh` and
  `nfsd-export.sh`; a sustained soak is the same load over
  `H2_STORM_CYCLES` cycles, each checked and reclaimed on its own, and
  the readings are in `doc/history/verification-record.md`

Every write operation has been run on scratch media and read back by
DragonFly, in both directions of a round trip, and the crash matrix, a
writer killed, a kernel panicked, the power cut and a volume header
torn, leaves media that this port and the FreeBSD port both recover to
the same tree. `find` walks the whole tree and every file compares byte
for byte against the tree it was made from, at 511 bytes, at 512, at one
page, at one 64 KiB block and at 200 KB, on images written with LZ4 and
with ZLIB compression, and on media created and written by DragonFly
itself.

`v1.0.0` and `v1.0.4` are tagged, and the media it has written to are
scratch copies on a guest. To try a later point that has
been through the fleet, take the newest row of
[CHANGELOG.md](../CHANGELOG.md): every row pins the commits that delivered
it and names the runs that verified them, which is what a tag would say. See
[doc/README.status.md](README.status.md) for exactly what exists and
what has been verified, and [doc/README.roadmap.md](README.roadmap.md)
for the order the rest lands in. There is no schedule attached to any of
it.

## A full volume

Be careful about filling a HAMMER2 volume to capacity. HAMMER2 needs free
space for the flush that commits a fill, and every tree this port
carries from keeps a reserve for it. The port carries that check, with
the page cache's dirty pages counted against the reserve, so a fill is
refused with every accepted file whole on the media. Seven defects in
that path were found and fixed on the way there. `script/test-enospc.sh`
fills a volume on every run and compares each file's hash with the
media, and [doc/README.status.md](README.status.md) has the account.

## Versions

The version is a position on the roadmap, not a release: the first two
numbers name the milestone reached and the third counts point releases
inside it. The newest row of [CHANGELOG.md](../CHANGELOG.md) is the version
of the tree, and every row is pinned to the commits that delivered it and the
runs that verified it.

## The `hammer2` tool and the kernel log

Add `-o ro` to read without writing; `mount -o remount,rw` goes the
other way and runs the flush recovery on the transition, refusing only
when the device itself is write-protected, while a remote element is
registered on the PFS, or when that recovery fails. A volume DragonFly made
mounts the same way.

Give `-s <mount>` before the subcommand, which is not optional here even
though it is on the BSDs. Without it the utility looks the mount up
through `libfs`, whose Linux build reports no mounted filesystems at
all, so anything that routes by mount reports the PFS as not found.
That is a defect in the utility rather than in this driver, and
`doc/upstream/libfs-linux-get_mnt_info.md` is the report against it. The kernel log carries every refusal by name, and a report of
anything the driver does that DragonFly would not, with the image if you
can share it, is the most useful thing a tester can send: the
[issue tracker](https://github.com/jdmanring/linux_hammer2/issues) is
open, and `doc/README.status.md` says what has already been measured so
you can see whether your case is new.

## A kernel module beside hammer2-fuse

[hammer2-fuse](https://github.com/kusumi/hammer2-fuse) already reads
HAMMER2 on Linux in userspace, and for inspecting a volume it is the
easier answer. A kernel driver buys three things FUSE cannot: the page
cache holds the filesystem's own buffers rather than copying through a
userspace daemon, the volume can be a root filesystem, and the write path
can order its flushes against the block layer directly, which is what a
copy-on-write filesystem's crash consistency depends on.

Neither replaces the other. They are independent implementations, not two
front ends on one core: hammer2-fuse is Rust over `libhammer2`, this port
is C carried from DragonFly. That independence is what makes hammer2-fuse
a useful cross-check - a second reader sharing no code with this one, so
agreement between the two says something about the on-disk format rather
than about a shared bug.

## What the kernel must have

+ Linux 7.4 or newer, enforced by an `#error`. The floor is the kernel
  of record: one tree, the version `script/test-syntax.sh` pins as
  `KERNEL_REF` and refuses to report a pass against anything else, and
  the two move together when a release ships. There is no conditional
  compilation on the kernel version in the tree. 7.4 shipped on
  2026-12-20 and the floor moved to it in 1.0.169. **1.0.168 is the last
  version that builds against 7.3**, and under `doc/RELEASE_POLICY.md`
  it takes no fixes: a 7.3 kernel, still an ordinary stable series on
  kernel.org, runs 1.0.168 or moves to 7.4. 7.3 had been chosen on the
  expectation that it would be the next longterm series, which kernel.org
  never listed it as. What 7.4 changed for the port is one signature, the
  `const struct mnt_idmap *` its inode operations take, and nothing 7.4
  adds is taken up; `doc/history/verification-record.md` has the reading
  of the 7.3 to 7.4 changes against the paths the port calls. Below 7.3,
  two VFS changes block the build as well: the shared block device open
  that lets several PFSes on one device be mounted, and the `create`
  operation's signature. Older
  kernels are not blocked by anything deeper: measured from below, 6.18
  needed two compatibility conditionals in September and seven in
  October, as the port took up what 6.19 to 7.3 added, and 6.15 is where
  the block layer first holds a 64 KiB folio. While development
  continues the kernel of record is the only kernel supported. Once it is
  complete, the module gains compatibility shims for the last few
  longterm kernels, and that is all the backward compatibility it will
  carry; `doc/README.roadmap.md` records the ruling and the list

+ kernel headers for the running kernel

+ `CONFIG_TRANSPARENT_HUGEPAGE`, without which the block layer caps the
  block size below HAMMER2's 64KB physical buffer

+ `CONFIG_LZ4_COMPRESS`, `CONFIG_LZ4_DECOMPRESS`, `CONFIG_ZLIB_DEFLATE`,
  `CONFIG_ZLIB_INFLATE` and `CONFIG_XXHASH`, built in or as modules: the
  codecs HAMMER2 compresses and decompresses with and the digest in every
  blockref. Distribution kernels carry all five; a `defconfig` leaves the
  LZ4 compressor out, and the build names the missing one.
  `CONFIG_LZ4HC_COMPRESS` is optional and compresses some blocks harder; the
  module then needs `lz4hc_compress`, which `modprobe` loads and `insmod`
  does not

+ `CONFIG_CRC32` and `CONFIG_CRYPTO_LIB_SHA256`, for the `crc32c` and
  SHA-256 the module imports

+ userland from [hammer2-utils](https://github.com/kusumi/hammer2-utils),
  which already supports Linux

## Build switches

Three build knobs, the same three the FreeBSD and NetBSD ports carry:
`HAMMER2_INVARIANTS` turns on `KKASSERT` and `KASSERTMSG`,
`HAMMER2_MALLOC` turns on the allocation leak counters, and
`HAMMER2_ATIME` stores the access time a read stamps and reports it,
instead of returning the modification time in its place, which is what
DragonFly does and the default here does. Pass them on the `make` line.

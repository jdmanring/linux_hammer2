# What works, what works with a caution, and what is missing

What a user can expect of the module: what works, what needs care and what is
missing. A word that is new to you is in [GLOSSARY.md](GLOSSARY.md).
[README.status.md](README.status.md) has the evidence for each statement, and
[CHANGELOG.md](../CHANGELOG.md) the version that brought each part.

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

**Works, on one machine**

- a volume mounted read-write by PFS label, and one across two disks
- read, write, `mmap` and exec; `SEEK_DATA`, `SEEK_HOLE` and `FIEMAP`, so a
  sparse file is copied and archived as one
- snapshots, and writes into them; PFS create, delete and list through
  `hammer2-utils`
- LZ4 and ZLIB compression, and deduplication
- recovery after a crash, to the same tree the FreeBSD port recovers
- `fsfreeze`, and an export through `nfsd`

**Works, with a caution**

- A full volume refuses further writes and keeps every accepted file whole.
  Read "A full volume" below before filling one.
- A Nix closure of two hundred thousand files was copied in and read back
  identical on a 4 GiB guest, with four writers.

**New: a cluster**

- On one machine, a SLAVE PFS on a second disk is kept in step with its
  MASTER, and two MASTERs on two disks answer by quorum.
- Across machines, a slave copies a master over a link that can run over
  kernel TLS with a pre-shared key.
- Several masters on several machines share one writer, under a lease. The
  member mounted read-write is elected by a majority and writes alone. The
  members mounted read-only copy what it writes, and its `fsync` returns
  once a majority holds the data. A writer that loses contact for 10 s
  refuses its reads and writes until it is unmounted. The roles change by
  remounting. It is built for up to eight masters; two to five and eight
  have been run.
- Without a lease, a PFS whose master is on another machine mounts
  read-only.

[STATUS_SNAPSHOT.md](STATUS_SNAPSHOT.md) has each of these with the version
that brought it and the error it answers.

**Not yet**

- a package
- any write to a volume that is not a scratch image
- `O_DIRECT` (P22 in [README.roadmap.md](README.roadmap.md))

What a root filesystem needs, and where each need stands, is in
[ROOTFS_MILESTONES.md](ROOTFS_MILESTONES.md).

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

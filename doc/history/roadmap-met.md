# The roadmap's past, to 2026-12-31

Parts of `doc/README.roadmap.md` that are finished: the milestones that were
met, the steps that were closed, and decisions with their long reasons. Kept as
they were written, so "now" and "today" mean the day of writing. See
[README.roadmap.md](../README.roadmap.md) for what is planned.

- [The milestones 0.2 to 1.0](#milestones), each with its criteria and the
  run that met it
- [Fixtures](#fixtures) and [guests](#guests) those milestones needed
- [The steps P0 to P8, as they closed](#the-steps-closed-so-far)
- [Decisions taken](#decisions-taken), with their reasons
- [The work on 1.1 up to 1.0.193](#the-order-from-here)

## Milestones

Each states what a stranger can measure and the gate that measures it.
"Gate" means a script that exits 0 on pass, nonzero on fail, and 2 when
it could not run, which is not a verdict. "Maintainer" is the owner of
this repository; "contributor" is anyone else sending a change. For a
milestone that is met, the criteria are kept as they were written, less
the planning notes its closing settled, and the reading that closed them
follows; the measurements are the record's.

### 0.2 Whole core type-checks, ready to build

1. Every file the provenance CSV classifies as carried is in
   `src/sys/fs/hammer2/`, and every file under `src/` has a row in that CSV
   naming its origin tree, commit and license.
2. `script/test-syntax.sh` covers every `.c` under `src/` and passes under
   both compilers with the W=1 warning set, with its two controls still
   failing.
3. `src/sys/fs/hammer2/Makefile`'s `hammer2-y` lists every object. The build
   itself is 0.3.
4. Every `XXX` mark this port adds is counted apart from the marks the carried
   files arrive with, and the count is in `README.status.md`.

Gate: `script/test-syntax.sh`, and `script/test-provenance.sh` for
criterion 1, which fails on a file with no row and on a row with no file,
re-runs `cmp` for every row claiming a byte-for-byte carry, and reports
COULD-NOT-RUN without an origin clone rather than passing on a table that
only agrees with itself.

Met 2026-08-26, criterion 4 at eleven marks; the count today is
`README.status.md`'s. The check and compression algorithms use the
kernel's own xxHash, LZ4 and zlib.

### 0.3 Module builds, loads and unloads

1. `make` produces `hammer2.ko` against the pinned kernel's headers with no
   warning in a file under `src/`.
2. `insmod hammer2.ko` succeeds, `/proc/filesystems` lists `hammer2`, and
   `rmmod` leaves no reference, no leaked allocation under `kmemleak`, and no
   lockdep report, in a guest with `CONFIG_PROVE_LOCKING`.
3. The mount path calls `mapping_max_folio_size_supported()`, and a kernel
   that cannot supply a 64 KiB folio is refused by name with the kernel's
   answer in the message. A control exercises the refusal.

Gate: `script/test-fixtures.sh`, which builds the module, starts the guest
and loads it before mounting anything, and exits 2 without a guest. The
folio control is the build flag `HAMMER2_FOLIO_CONTROL`, driven by hand.

Met at 0.3.1. The module builds, loads, registers and unloads at 7.2.3,
at a 7.3 merge-window snapshot and at mainline 7.3.0-rc1; kmemleak reports
no unreferenced object across a mount, unmount and unload; and lockdep,
every lock carrying a class and a nesting level since 0.4.3, stays
enabled across mount, a 28210-path walk, two thousand reads and unmount.

### 0.4 Read-only mount of DragonFly-written media

The first milestone that proves anything about the format, and H1's exit.

1. Every F1 fixture mounts read-only, and path, size, content hash and symlink
   target match the manifest for every row. Hard-link identity, `stat` fields
   and `statfs` are checked by hand, and the claim says so, until the manifest
   carries a column for each.
2. The F2 root image mounts read-only and every manifest row matches. The 67
   paths unreadable to an unprivileged user are read as root, and the 58 files
   and 9 directories gain their hashes and contents in the manifest from that
   read.
3. PFS roots and snapshots are discoverable and mountable by label.
4. Each F3 corruption is detected and refused, or detected and reported,
   without modifying the media. The media's hash is unchanged, and the verdict
   agrees with `fsck_hammer2`'s recorded one.
5. Clean unmount leaves no dirty folio, no leaked `hammer2_io` and no lockdep
   report.
6. F1 against F2 for the same tree shapes: every difference between a
   `makefs`-written volume and a kernel-written one is listed.

Gate: `script/test-fixtures.sh`, which attaches every image whose manifest
is committed one at a time, mounts it, compares files, checksums, block
counts, ownership and `statfs` against the manifest, expects the corrupt
fixtures to be refused, asserts that lockdep is still enabled afterwards,
and exits 2 without a guest.

Met at 0.4.1. Hash, size, block count, symlink target, mode, link count,
owner, group, inode number and `statfs` agree with what DragonFly
reported; DragonFly's installed root reads cold, 28209 rows identical
between this reader and Kusumi's FreeBSD port; `f7` carries two PFS
roots; a flipped data byte is refused on read with `EIO` and a flipped
header bit at mount; and `f1`'s tree written by the kernel as `f12`
matches down to compression, check method and blockref topology,
differing only in two inode numbers where allocation order shows. The
risk this section once named that came true was the inode and dentry
lifecycle, which did not fit the core's refcounting as first written.

### 0.5 Write path, verified on DragonFly

Create, write, truncate, `mkdir`, `unlink`, `rename`, `setattr`, `fsync`
and `sync`, then clean unmount, on a volume this port created. Extended
attributes are not in the list: DragonFly's driver has none, and a port
cannot verify against DragonFly what DragonFly does not store. F4 is the
round trip in both directions, and it is the only test that separates the
format from a dialect of it: HAMMER2's default per-blockref check is
XXH64, so a subtly wrong writer reads as corruption on DragonFly rather
than as a bug. The format fuzzing corpus runs against the mount path with
no crash before any writable root is offered, seeded from a 64 MiB volume
the write path populates. The flush path orders its writes so the root
checkpoint becomes durable only after everything it references, shown by
a write trace rather than by reading the source.

Gate: the 0.4 gate extended with F4 and the corpus.

Met at 0.4.19. Every operation in the list is carried and read back by
DragonFly, F4 ran both ways on a volume formatted here, the flush order is
taken from the block tracepoints with the header last, 200 mutated images
went through the mount path with no report, and the interrupted flush
recovered on both sides with the freemap replay driven on a header made
to lag.

### 0.6 Crash recovery

The crash matrix, process kill through kernel panic, power-off and torn
metadata write, run during a write workload in QEMU against a disposable block
device. Every cell must leave a volume that mounts, recovers to a committed
state, and passes `fsck_hammer2` with the same verdict this port gives. F5
captures each cell from the FreeBSD port first, so that what a working port
leaves behind is measured before this one is judged against it. A cell that
cannot be made to repeat is listed with its repeat count and never reported
green; if the matrix cannot be made deterministic at all, the milestone is
claimed only over the cells that do repeat.

Gate: `script/crash-matrix.sh`, which reports a cell green only when its
runs agree. A fifth cell, `sync`, cuts power once the guest reports a task
inside the port's own flush path, which is P4's crash-during-sync
criterion.

Met at 0.6.0: kill, panic, power and torn header, twice each, on media the
FreeBSD port wrote and on media this port wrote; every image mounted and
recovered on both ports, every file readable, `fsck_hammer2` clean after
each recovery. The torn cell's verdict from `fsck_hammer2`, which reports a
torn header rather than skipping it as the mounts do, is recorded as the
expected one.

### 0.7 Snapshots and checkpoints

The ioctl surface is redesigned as Linux ioctls, so `hammer2-utils`
drives a mounted volume: snapshot creation, PFS creation, listing,
lookup and deletion, the inode and volume queries, growfs and the
bulkfree scan. A snapshot this port takes is a PFS of its own: it
mounts by label on both sides, read-write, a write into it leaves the
root it was taken of unchanged, and DragonFly reads the two apart.
`README.capabilities.md` declares what the port provides, each row at
one of six levels and each level read off a recorded run. Gated by
the exerciser in the read-only gate for the ioctls and by
`script/pfs-domains.sh` for the snapshot.

Met at 0.7.49. A consumer's adapter over these ioctls is that consumer's
milestone, written against the declaration, and never a criterion of this
tree: the port is independent of any distribution.

### 0.8 PFS as storage domains

PFS roots are the port's storage domains: created here through its own
ioctl, each mounting by label as a filesystem of its own on both
sides, each holding what was written in it as DragonFly checks it, and
the same on a filesystem across more than one volume. Which labels a
consumer lays down, and the installer that lays them, are the
consumer's. Gated by `script/pfs-domains.sh`, in both its one-volume
and two-volume forms.

Met at 0.7.50: SYSTEM, STORE and CACHE created through the port's own
ioctl and mounted by label on both sides, 21 files per root with 0
mismatches on three runs, a snapshot of one root written into and read
apart, and all of it again on a filesystem across two volumes.

### 0.9 Nix-scale hardening

F6, a real Nix closure of hundreds of thousands of paths, reads at a measured
cost recorded beside the same read on squashfs or erofs. Million-file trees,
parallel builds, store garbage collection, snapshots retained under churn, low
memory and near-capacity operation each pass with the number they produced; a
run without a number is not a pass. Whether the XOP pool becomes
workqueue-backed is decided here, on F6's numbers.

| row | instrument | number |
|---|---|---|
| F6, a real closure beside squashfs and erofs | `script/nix-closure.sh` | 205871 files in at 97 s, hashed read 96 s to squashfs's 71 and erofs's 39, 4 GiB, lockdep on throughout |
| million-file trees | `script/million-tree.sh` | a million files in 248 s, counted on both sides, three of three |
| parallel builds | `script/nix-closure.sh`, `H2_NC_JOBS` | four writers in at 64 and 80 s on two runs, ahead of ext4's single writer beside them each time; the first run found the sixth defect, a buffer freed under its holder, and the second ran clean of it with the fix in |
| store garbage collection | `script/nix-closure.sh`, the collection phase | 989 of 1978 store paths removed in 13 s beside a reader walking the rest; DragonFly counted the 103693 files that stayed and its checker was clean in 44 s |
| snapshots retained under churn | `script/million-tree.sh` | a tenth deleted and rewritten under a snapshot, the snapshot at this side's count on DragonFly, three of three |
| low memory | `script/nix-closure.sh` at 2, 4 and 8 GiB | a 12 GB stream refused three to seven writes at 4 GiB until the write path took folios smaller than the block, then none, with 1427 blocks assembled; three device-block reads then failed for want of a folio until the DIO layer took a buffer of its own, 179 of them on the next run with every file and the collection's survivors hashed as their source; at 2 GiB, 1727 assembled blocks and 144 buffers, nothing refused, nothing lost, exit 0 |
| near-capacity operation | `script/test-enospc.sh` | ten clean fills as root and as a user, a gate since 0.7.10 |
| the XOP pool | `script/nix-closure.sh`, the ext4 reference | synchronous stays, 85 s to ext4's 79 |

Gate: `script/nix-closure.sh`, run on the fleet, exit 0.

Met at 0.9.5. Two services DragonFly's buffer cache gives HAMMER2 for
free, `cluster_readx()`'s read-ahead and `cluster_write()`'s ordered
write-behind, were measured with `script/throughput.sh` rather than
assumed. The write order needed nothing: the Linux-written file is
contiguous at 8185 of 8191 steps where DragonFly's own on the same volume
is scattered. The read rate did: the DIO layer read the device one folio
at a time, 353 MiB/s on the debug kernel, and asking the kernel's
read-ahead on the device mapping for the BSD cluster hint took it to 602
to 683; on the release build the port reads 2.8 GiB/s with one reader
and 5.3 with the readahead workers of 0.9.19, six times DragonFly's own
kernel on the same volume. The write rate beside ext4 and btrfs moved
tenfold from run to run with the host's cache, so the instrument supports
no ratio to them (the record, "The write rate re-read"). F6's first
closure, a KDE desktop of 1978 paths, found eight defects that a million
one-line files could not reach, all fixed and recorded.

### 1.0 Qualification for the first release

The bar, in this tree's own terms and gated by this tree's own
instruments: correct crash recovery, the 0.6 matrix; stable metadata
behavior at Nix scale, the million-file tree and the closure; resource
accounting a consumer can predict, the full-volume gate and the bulkfree
reading; snapshot semantics that hold on both sides, the PFS domains
run; sustained performance beside ext4, squashfs and erofs on the same
guest; reproducible builds; clean provenance; and a credible upstream
maintenance plan.

On top of that: every milestone from 0.4 through 0.9 claimed with its gate
green on a clean tree and no milestone carrying a qualifier; the provenance
CSV covering every file with origin, copyright and license, the carried files
keeping their upstream notices unchanged; the findings staged in
`doc/upstream/` filed by the maintainer and their state recorded beside
each; the maintenance plan in `doc/README.maintenance.md`; and an out-of-tree
release a distribution can package, meaning a tagged version, a
`CHANGELOG.md` entry, and the gates runnable from the tarball. A filing
that is refused or unanswered still meets its criterion: the finding stays
applied here with its provenance note and the refusal recorded beside it.

Met at 1.0.0. From a `git archive` of `5d55c26` on 2026-10-04 thirteen
gates were invoked, ten ran and passed, and three reported could-not-run
for the reasons a tarball has: the history gate wants a repository, and
the two fleet gates want a guest. The module built twice from `make
clean` against the kernel of record's tree compares byte for byte, sha256
`2f9a567c75ae52d30278830e2cc184c49f8198294f34a9fb26d3b1c5f7f4aa67` over
8016136 bytes, and the read carries its control: one statement added to
`hammer2_vfsops.c` moves the sum to
`62b552f42d22dfb0f0d1633fc017b748872bc9af8c6f2ee54be75af4e3b9a0f5`, and
removing it returns the first.

## Fixtures

A read test that compares one HAMMER2 reader against another proves the two
agree, not that either is right, so every fixture carries a manifest taken
from the source tree. A fixture is its writer, its version, its command line
and its manifest.

A manifest row is path, size and content hash for a file, the target for a
symlink, and a type marker for a directory. It carries no mode, owner, times,
link count or filesystem statistics. A criterion that needs one of those needs
the column first.

| set | what | written by | serves | state |
|---|---|---|---|---|
| F1 | six trees of known shape: empty, flat, deep, sizes at each block-size boundary, links, names at the length limit | `makefs -t hammer2` | 0.4 | generator run, output verified through `hammer2-fuse` against the source-tree manifest |
| F2 | the same trees from a DragonFly kernel, plus two PFS roots, a snapshot after modification, a tree after bulk-free, deleted files held by a snapshot | DragonFly 6.4.2 in a guest | 0.4, and the F1-against-F2 comparison | `f5`, media DragonFly wrote, and `f7`, a device carrying a second PFS `DATA` beside `ROOT`; `f8`, a guest's installed root read cold, where `fsck_hammer2` reports 83002 blockrefs, 28167 inodes and 28209 dirents with no error line and this port read all 28209 entries. A snapshot written into and the tree after bulk-free are fleet readings rather than committed images |
| F3 | images with metadata deliberately damaged, with `fsck_hammer2`'s verdict on each recorded first | copies of `f5` altered on the media | 0.4 and 0.6 | built: `f9` with one data byte flipped and `f10` with one volume-header bit flipped, carrying `# corrupt` and `# refuse`; `test-fixtures.sh` reads both and `doc/history/verification-record.md` has the verdicts |
| F4 | a tree written by this port, mounted and verified on DragonFly, then the reverse | this port and DragonFly | 0.5 | `script/f4-roundtrip.sh`, run both ways on a volume formatted here |
| F5 | images captured mid-write under the crash matrix, calibrated first against the FreeBSD port | a crash harness in QEMU | 0.6 | `script/crash-matrix.sh` makes them per run and keeps none, so the images are never the fixture and the rows are: `doc/history/verification-record.md` carries them |
| F6 | a real Nix closure copied in through the write path | `script/nix-closure.sh` | 0.9 | run; clean at 4 GiB with lockdep on to the unload, `doc/history/verification-record.md` has the readings |

Images are never committed, and cannot be. `makefs -t hammer2` writes 8 GiB
and exposes no way to shrink it: `-s` sets a maximum, so it conflicts with the
default rather than lowering it, and there is no `-o Size=`. This is not a
format floor, since `HAMMER2_ZONE_BYTES64` is 2 GiB and `FREEMAP_LEVEL1_RADIX`
is 30; a smaller image is an upstream change. The generator builds, verifies
and deletes each image before starting the next, so peak cost is one image.
`test/fixtures/` therefore holds the scripts, the manifests and the provenance
CSV. Every gate from 0.4 on runs a generator before it has anything to read,
and exits 2 until then.

## Guests

Every milestone from 0.3 on needs a machine this repository does not contain:

| guest | needed by | for |
|---|---|---|
| Linux in the supported range | 0.4 | every mount |
| the same, `CONFIG_DEBUG_KMEMLEAK` on | 0.3 | the allocation half of criterion 2 |
| the same, `CONFIG_PROVE_LOCKING` on | 0.3, 0.4 | the lock order this port's shim imposes on a carried core |
| DragonFly 6.4.2 | 0.4 | writing the F2 reference media |
| DragonFly or FreeBSD | 0.5, 0.6 | the F4 round trip, and calibrating the crash matrix |
| FreeBSD, NetBSD, OpenBSD | any milestone | reading a port against the host it was written for |
| two Linux guests on the kernel of record, one cloned to a third | 1.1 | the two-master cells, then stage 4's three |

The guests are documented in a separate repository, `virtual-workbench`.
The kernels of record the fleet boots are built here with kmemleak,
lockdep and, on one build, KASAN; `README.testing.md` records their
configuration. Stock distribution kernels do not set
`CONFIG_PROVE_LOCKING`, read from five guest images' configs, so the
lockdep half of any criterion needs a debug kernel and the loading half
does not.

Two gates drive a guest, `test-fixtures.sh` and `test-enospc.sh`; they
report COULD-NOT-RUN without one, and every other gate needs none. The
fleet scripts that are not gates are `README.testing.md`'s. Two host
gates can still decline for something other than a guest, each naming
what it could not find: `test-checkpatch.sh` a `checkpatch.pl`, which no
headers package ships, and `test-provenance.sh` an origin clone to
re-verify a carry against.

## Beyond 1.0

H7 is advanced storage: multi-device, replication, remote checkpoints,
clustering. The three BSD ports dropped the cluster layer
(`hammer2_ccms.c`, `hammer2_iocom.c`, `hammer2_msgops.c`,
`hammer2_synchro.c`), and this port carries all four: `hammer2_synchro.c`
at 0.9.61, `hammer2_ccms.c` at 1.0.6, and the message core's
`hammer2_iocom.c` and `hammer2_msgops.c` at 1.0.33. The ports are a
reference for how to map DragonFly onto an OS, not a ceiling on what to
carry: the mission is DragonFly parity and then the original design, and
a file is carried or not on that, not on what the ports chose for their
own trees.

This does not wait on upstream. When it was decided, on 2026-10-03, the four
cluster files had seen no functional commit since 2018 (DragonFly took up its
synchronization thread again in December 2026), and DragonFly's
own design document lists the network message core and block device as
operational and the quorum protocol and synchronization as under
development: the transport exists and the agreement on top of it does
not. The media is untouched by the transport, so a port does not
diverge: the format already defines a cluster as PFS roots sharing a
`pfs_clid`. Synchronization came first because it needs no transport:
`hammer2_synchro.c` calls no `kdmsg` function and drives the core this
port already carries, so it is smaller than the transport and nearer to
what users ask of a cluster.

## The steps closed so far

Each closed on its exit criteria, with the readings in
`doc/history/verification-record.md`.

- **P0**, the baseline, 2026-10-06: the documents naming the version
  agree with the newest row, the gates ran and passed on the tree at
  `9b0bc92`, the two fleet gates included, and provenance is clean.
- **P1**, `SEEK_DATA` and `SEEK_HOLE`, 2026-10-06, against the defect
  upstream disabled `FIOSEEKHOLE` for in `0d0182bdb4`. The window was
  open here: a file written and not yet synced read as all hole.
  Running xfstests against the port found four more: `SEEK_HOLE` called
  a file held in the inode a hole, so `cp` wrote zeros; `fallocate`
  returned `EIO` on an empty file and zeroed data on a written one; and a
  negative offset answered `EINVAL`. Each has a probe that failed before
  its fix and passes after. Since 1.0.97 a whole file written back by
  `sync_file_range()` and not yet flushed is asked as well, and a run on a
  `HAMMER2_LOCKDEBUG` module reads that the file was asked before a flush
  reached it. Mapped writes, block boundaries, a regrown file,
  compression, a dirty snapshot, shared blocks and a writer racing the
  seek pass in `script/seek-matrix.sh`, and xfstests' `seek` group passes,
  8 of 8. On a DragonFly 6.4 backport of the four upstream commits that
  bring seek to HAMMER2, 9 of 11 askings before `fsync()` read a fresh
  file as all hole.
- **P2**, root filesystem and long-run readiness, 2026-10-09:
  1,000,000 files in 248 s with
  four writers and the whole tree deleted in 41 s (`million-tree.sh`);
  low memory at 2, 4 and 8 GiB; a root boot; per-operation `fsync`
  (`latency.sh`); mapped writers, `fsync` and `fdatasync` writers and
  readers on one file set at once (`storm.sh`), with 800-cycle soaks clean
  on the debug build (2 h 39 min) and the KASAN build (6 h 14 min), each
  with `fsck_hammer2` and the kernel log clean; and an export served by
  `nfsd` under both export modes, 12 checks and 0 failed. `O_DIRECT` was
  refused by a decision that P22 takes back.
- **P3**, cache coherency, 2026-10-11 on the work queue's four exit
  criteria, after a first closing on its design note alone was reopened.
  The note is `doc/CCMS_DESIGN.md`. There is no state machine to port: the
  coherency half was deleted upstream in `94491fa098` with the intent to
  return it, and the design document puts the cache sub-protocol under
  the quorum protocol, with the masters keeping cache state and an
  administrative controller able to downgrade a leaf, so the coherency
  layer is a dependency of P8 and not of the transport.
  `doc/CCMS_TRANSITIONS.md` writes every transition of the carried lock;
  `test-ccms-lock.sh` checks each and the four refused calls against the
  shipped source and races the same functions across eight threads; and
  `script/ccms-lockdep.sh` runs two kernel threads taking the lock in
  every mode, lockdep clean on the debug kernel for 142 million rounds and
  on the KASAN kernel for 77 million, its control an unheld spin release
  reported as a bad unlock balance. `doc/CCMS_REFERENCE.md` holds the
  sources and the survey of comparable systems.
- **P4**, local synchronization hardening, 2026-10-16 on the Linux
  reading, after a reopening the same day: the first closing rested on a
  pass-end flush gate an independent review found tautological. A copy
  that fails withholds the inode's `modify_tid` stamp, so the next pass
  retries its key, measured by a refused allocation (`H2_FAULT`) that
  faulted the module before the fix and converged after it; the flush
  gate is removed and the flush runs on every pass, 0.03 ms median when
  idle against a 5.12 s cadence, its upgrade trigger a `DEFER` in the
  status ledger. The replace and destroy arms, which no first pass takes,
  are driven by a phase of `cluster-sync.sh` that changes the master with
  the slave's device absent; the first drive found the replace arm
  copying a slave chain's length out of a smaller master block,
  DragonFly's own line, fixed here and staged under `doc/upstream/`. The
  crash cell's FreeBSD calibration half is COULD-NOT-RUN by the detector's
  design and is scope, not evidence.
- **P5**, the transport interface, 2026-10-16 on the work queue's seven
  exit criteria, measured by `test-transport.sh` on the host with no
  kernel in the loop. The interface is DragonFly's own: the kernel reads
  and writes `dmsg` frames on one descriptor its userland daemon hands
  in, and `kern_dmsg.c` asks of it only read, write, shutdown and
  release. The loopback is `test/h2loop.c`, sitting where the daemon sits
  and deciding each frame's fate from a seed, with a trace that replays
  from its first line; each knob is read beside a knob-off control that
  must read zero. The Linux decisions, a stream socket rather than a pipe
  and why, are a section of `README.porting.md`.
- **P6**, the message core, 2026-10-16 on the work queue's five exit
  criteria, measured by `cluster-dmsg.sh` on the guest with the kernel in
  the loop: `kern_dmsg.c`, `hammer2_iocom.c` and `hammer2_msgops.c`
  carried whole with `sys/sys/dmsg.h`, behind `HAMMER2IOC_RECLUSTER` and
  the mount's `cluster_fd=`. `test/h2attach.c` plays the daemon's end:
  the kernel initiates `LNK_CONN` and advertises one `LNK_SPAN` per PFS, a
  malformed frame ends the connection and the log names why, and an
  unmount under a held, silent daemon completes by the core's own
  ten-retry shutdown. One line of the carried protocol changed, marked in
  place: a reconnect shuts down the descriptor it replaces first.
- **P7**, remote synchronization, closed at 1.0.84. The synchronization
  pass takes a snapshot of the master element, reads it through the
  carried XOPs, verifies against it at the root, skips an idle master by
  its flushed blockset, and keeps a snapshot of the slave as the last
  known-good copy across a failed or interrupted pass, a crash and an
  unmount, written to the media before the pass's first write.
  `script/cluster-sync.sh` reads the five criteria
  (`initial_convergence`, `incremental_convergence`, `snapshot_source`,
  `interrupted_resume`, `crash_recovery`) as counts on the debug and
  KASAN kernels, with `H2_SYNC_SNAPSHOT=0` as its negative control. The
  remote reach was ruled B on 2026-10-19: a chain-level protocol in the
  reserved message space, designed with P8's as one wire format in
  `doc/CLUSTER_PROTOCOL_DESIGN.md`. All five criteria read on two hosts
  through the remote element, and P7 closed once the pass ran over kernel
  TLS with a peer admitted by key (1.0.80), the condition ruled on
  2026-10-27; the record's entry "P7's closure" maps each criterion to
  its runs. The fork-and-swap of a live target stays deferred until a
  consumer reads a slave element directly (`doc/SYNC_DESIGN.md`, "What
  the implementation decided"), a trigger the lease note re-reads for a
  promoted replica (its section 11).
- **P8 so far.** The cluster note (2026-10-20) is the wire format, the
  remote element, the security table and four decisions on the quorum:
  A, who commits, ruled on 2026-12-07 as the lease note's single writer
  per PFS under a durable lease, replicated by P7's pass; B, membership
  from `copyinfo[]` rows filtered by cluster id; C, `ENOTCONN` for an
  uncached read with no quorum reachable; D, phase-2 acknowledgment only,
  with MESI over the wire deferred. Its stage 1 (1.0.44) verifies a
  `PROTO_2` peer's frames in the kernel; stage 2 serves a peer's reads,
  puts two kernels on the wire and runs the pass over the remote element,
  with the reply path's own faults and a silent peer each ending the link
  with its own line; stage 3.0 measured the pass before the lease was
  designed. Stage 3.2, the lease on two masters, and stage 4, the lease on
  three, are built (`CHANGELOG.md`, 1.0.135 to 1.0.175). The stage-by-stage account with every
  run id is the cluster note's and the record's; this file carried a copy
  of it until `77498d28`.

Corrections to the plan as it was written, each checked on 2026-10-06:

- **P3 had nothing to carry.** It asked for the MESI state machine in
  `hammer2_ccms.c` to be ported. The file as it stood before `94491fa098`
  has `ccms_lock_get()` resolving its local locks against remote grant
  state through `ccms_rstate_get()`, and that function's body, under
  `#if 0`, is `/* XXX */` and one assignment. The coherency protocol was
  never written; what upstream kept is a thread lock. The correction's
  further claim, that P4 no longer waited on P3, was withdrawn: the work
  queue makes P4 depend on P3, and the carried lock still owed its exit
  criteria.
- **The lock it described is the other one.** It called the port's lock
  "deliberately not a plain `rw_semaphore`". `hammer2_spin_t` is a
  wrapper around one; the chain and inode locks are the shim's own
  `mtx`, under "Decisions taken" below.
- **Its commit form is not this tree's.** It proposed `hammer2:` subjects
  and a labeled body. Subjects here stay sentences
  until the submission conversion settles style for the whole tree.

Mainline submission is an asset to spend once. The BSD license permits it,
which OpenZFS's CDDL does not, but a mainline submission of an immature
filesystem driver is refused and remembered. The style conversion in
`README.kernel-style.md` happens at that moment, whole tree at once, or not at
all.

The carried files exist to be replaceable by the next sync from the FreeBSD
port, and `doc/README.maintenance.md` says how one is made and at what
cadence.

## Decisions taken

Kept with their reasoning, because documents elsewhere point at them.

| decision | ruled | reasoning |
|---|---|---|
| iomap versus classic address-space operations for file data | 2026-09-05 | classic address-space operations, reversing the iomap ruling of 2026-08-25. iomap exists for filesystems whose file extents map onto device ranges: given that mapping it does the folio handling, direct I/O, `SEEK_HOLE` and `FIEMAP` once, and xfs, the one mainline filesystem above page size, runs on it. Every one of those services assumes the kernel submits the bio to the device itself. HAMMER2 cannot allow that: each data block is checksummed, possibly compressed, possibly deduplicated, and read and written through the module's own DIO cache inside `hammer2_xop_strategy_write()` on one logical block, so `iomap_writepages` would either bypass that cache, splitting reads from writes across two caches, or be wrapped until nothing of it was used. The read path landed as `->read_folio` driving the strategy XOP, and the 0.5 write path landed on the same operations with the file mapping's folio order set to `HAMMER2_PBUFRADIX`, so every folio is a whole logical block, the BSD buffer-cache strategy model the core was written against and the mechanism the DIO layer already uses. `MODULE_LICENSE` stays `Dual BSD/GPL`: the tag exists because the kernel demands it for symbols the port may yet need, BSD is the license, and it must never hinder what can be done with the code or its distribution |
| answering `SEEK_DATA`/`SEEK_HOLE` from the page cache through `mapping_seek_hole_data()` | 2026-11-04 | taken without the symbol, which the kernel of record's `Module.symvers` still lacks (its users, `fs/iomap/seek.c` and `fs/iomap/buffered-io.c`, are built in): the seek reads the dirty and writeback tags with the exported `filemap_get_folios_tag()` and counts a block holding a tagged folio as data, in `hammer2_seek_data_hole()`. From 1.0.2 to then it wrote a dirty range back before scanning the blockref tree, which started and waited for I/O inside `lseek(2)` |
| a workqueue-backed XOP pool against synchronous XOPs | 0.9 | synchronous, the FreeBSD port's choice, kept: the closure copy is 85 s against ext4's 79 on the same guest and the port reads back faster |
| a lock primitive of the shim's own against the `rw_semaphore` | 1.0 | the chain and inode locks are DragonFly's `mtx` carried as a primitive of the shim's own, the lock word in DragonFly's layout over an owner and one wait queue, annotated for lockdep; the recursive exclusive hold, the shared re-lock and the shared to exclusive upgrade are what DragonFly does on its own word. `README.porting.md` has the history. Judged on the churn of twenty thousand files under a hundred directories with four writers, five of five with lockdep alive to the end and zero warnings, both checkers clean each time; the full-volume gate passed on it first |
| the `cluster_write` module parameter | 2026-10-04 | removed. `hammer2_cluster_write` was declared, exported and registered `0644`, so it was settable at runtime, and no code read it. Wiring it would have been wrong rather than deferred: DragonFly's `cluster_write()` asks the buffer layer to write the cluster as well as the buffer, and the port's block layer already merges adjacent dirty folios before the device sees them, measured at 171 KiB average device write for 64 KiB blocks, so there was nothing for the parameter to change. The reading and the removal are in `doc/history/verification-record.md` |
| the debug guest's lockdep chain table | taken | `CONFIG_LOCKDEP_CHAINS_BITS` raised from 16 to 20 on the guest kernel. The default table filled at 172 s of a million-file run, after which nothing lockdep would have reported was reported; the port makes many distinct chains by design, a class per chain type and key size at up to eight levels. The million-file churn then used 78922 chains of 1048576 with lockdep on to the end |
| where the fixture scripts and the provenance CSV live | 2026-08-25 | this tree, so the port carries its own evidence when it changes hands: the manifests in `test/fixtures/`, the CSV in `doc/research/`, the fixture scripts in `script/`. Images are build output |
| when P7 closes | 2026-10-27 | after the two-host pass runs over kernel TLS with a peer admitted by key, not on P7's five criteria alone; TLS needs only the stage-2 link, so P8's TLS stage moved ahead of the lease protocol |
| porting the cluster subsystem | 2026-10-06 | carried, in the completion plan's order; what it delivers is `README.capabilities.md`'s Replication, IncrementalReplication and RemoteCheckpoint rows, each on its runs |
| the first compile of a module against a kernel tree, and booting the DragonFly guest | taken | both are the maintainer's authorization and both are standing: the pre-push hook builds the module on every push, and the DragonFly guest boots for every fleet script that needs it |

## What 1.1 still needed at 1.0.193

1.1's criteria are under "1.1 Cluster writes under a lease" below. This
is their state at 1.0.193, and the row commit of each increment updates
the line its work moves.

| # | criterion, short | state | what remains |
|---|---|---|---|
| 1 | P7 closed | met at 1.0.84 | nothing; the closing audit reads it again |
| 2 | the lease note audited, its choices ruled | in part: `LEASE_PROTOCOL_DESIGN.md` is written and every choice ruled on 2026-12-07, the alternative kept beside each; its three audit rounds each ended with findings, so no round signed it off | the note as built read to sign-off in the closing audit |
| 3 | the failure matrix under the lease, two masters and three, debug and KASAN | read, for the closing audit to map: the lease note's section 13 states each cell; two power cuts with two masters are read, the election's (`fail_lease_at`, 1.0.167) and the holder's right after an acknowledged `fsync` (1.0.170); the holder's media failure (1.0.171), the client cut before its `fsync` returns and the link lost inside a replica's pass (1.0.172), the healthy cell's planned handover (1.0.173), the replica lost under writes and the write that outlives its term (1.0.174) are read, which is every two-master cell; the cells of three masters, with a SLAVE beside them (1.0.175) | each cell mapped to its run |
| 4 | every security-table row answered in code or deferred with a trigger | in part: the table in `CLUSTER_PROTOCOL_DESIGN.md` ("The security model") has an answer for every row, and replay protection is deferred with its trigger in the lease note's section 12 | each answer mapped to the code and the run that shows it |
| 5 | the seven cluster ioctls validated | field ranges and the reserved copyids (1.0.133), a device in error refused (1.0.134), a row's lease bytes kept by `REMOTE_ADD` (1.0.136), requests racing a remount, an unmount and a sibling PFS, the 32-bit caller refused by statement, and stage 6b below (1.0.175) | each item mapped to its run |
| 6 | an on-disk change named as an extension, DragonFly reading it, `fsck_hammer2` clean | the term lives in the cluster's `copyinfo` rows, named with its compatibility plan in the lease note's section 2 before its code, DragonFly 6.4 checks and mounts a volume carrying a granted term (1.0.136), and `script/f4-roundtrip.sh` takes one there and back with `fsck_hammer2` clean (`H2_F4_TERM=1`, 1.0.175) | the closing audit reads it again |
| 7 | record, gates, the 1.1.0 row, the closing audit | open | the last step below |

## The order from here

1. Done at 1.0.168: the acknowledgment wait reads its idle compare
   again after each credit that does not cover its ticket, driven by
   `cluster-wire.sh` `H2_LEASE=ackidle`, which holds a replica's
   credit so the wait meets one.
2. Section 16 row 10: the two-master cells as section 13 writes them,
   each with its expected result written before its first run and a
   control placed where its mechanism executes. The first, the holder
   cut right after an acknowledged `fsync`, is read (1.0.170). The
   second, the holder's device in error, found its replica committing
   what the holder had not, fixed at 1.0.171. The client cut before
   its `fsync` returns and the link lost inside a pass read as section
   13 has them (1.0.172). The planned handover
   by two remounts is the healthy cell (1.0.173). The replica lost
   under a run of `fsync`s and a write that reaches the media after its
   writer's term are the last two (1.0.174).
3. Stage 6a's races, done at 1.0.175: `ioctl-race.sh` loops the row
   commands against an unmount and a remount. The demotion's pass is cut
   by a power loss and starved of room in the same increment
   (`H2_LEASE_DEMOTE`).
4. Section 16 row 11: the record, the rows, the matrix rows.
5. Stage 4, three masters. A device holds one connection per other
   member, with no forwarder between them (the lease note, section 17,
   "The ruling, taken again"). Three increments: the connections, read
   between two hosts with the lease unchanged; the lease over N members;
   the three-member failure matrix. All three are done, the first
   at 1.0.174 and the other two at 1.0.175.
6. Stage 6b, the ioctls against the lease, done at 1.0.175: the `member`
   cell of `cluster-three.sh` deletes a row while its link is up, unmounts
   a member with both peers silent and reads the time that takes, and is
   refused the delete of a cluster's last row. Every harness dials from a
   row through `test/h2service.c`.
7. Done at 1.0.186: the defects two outside reviews, the kernel's data-race
   detector, a reading of DragonFly's year of commits, the audits of the
   lease note, a volume filled to its last block and the benchmark's own
   files turned up, ten rows from 1.0.176.
8. Speed, before the maintainer looks at the release, its first versions
   1.0.185 and 1.0.187 to 1.0.193: the whole
   driver
   read and profiled by area in several rounds, reads, writes, metadata,
   the cluster, processor time and whole operations. Every reading is on
   the release kernel and alternates the module before a change and the
   module after it in one boot, a fresh volume each time. A change stays
   when the rounds agree that something got faster and nothing got
   slower; a cost left alone has its reason in the record. No gain is
   too small to take, and none is taken against the media, the order of
   a flush or what `fsync` promises. The failure matrix runs again after
   the last change.
9. The close: every criterion above mapped to its runs, the documents
   swept by last-edit date, a hostile audit of the closure claim, the
   maintainer's own look at the release, and only then the 1.1.0 row and
   the `v1.1.0` tag.

## Two gaps found with 1.0.182

Both were closed at 1.0.183.

- **Two gaps found with 1.0.182, next.** A bulkfree removes the files a crash
  left with no name; it closes when none is left after one pass, with files that
  are still open left alone. `stat` counts the blocks of a file kept in its
  inode or not yet committed; it closes when `tar --sparse` keeps every size whole.

## Versioning

A version names a place on the milestone ladder, not a date and not a
compatibility class.

- The first two numbers name the milestone the driver has met. Past 1.0
  the second number moves only at a milestone on this ladder, and the
  next is set when the one before it is met: 1.1 was set by the
  maintainer on 2026-11-03 as P8's close, and no version past it is
  defined.
- The third number counts verified deliverables since that milestone: a
  defect fixed, a capability added, a gate added, each with the run that
  verified it. It is not a patch level in the Semantic Versioning sense,
  and a third-number release can add behavior. That is why what a
  release may change is written down in `RELEASE_POLICY.md` and not left
  to the number.
- A release is a row of `CHANGELOG.md`, pinned to the commit that
  delivered it and naming the run that verified it. The row is a second
  commit, since a commit cannot pin its own hash.
- Tags mark milestone closures: `v1.0.0`, and next `v1.1.0` on the tree
  whose newest row is 1.1.0. `v1.0.4`, the two 800-cycle soaks, is the
  one tag on a point release and stays, being published. Between tags,
  evaluate the commit the newest row pins rather than the branch head,
  which can be ahead of every row.
- Before 1.0 the number said how far along the ladder the driver was
  and nothing about stability.

The milestones carry stage names, H0 to H7, from a port plan written
before this repository existed and held outside it, so they are defined
here rather than cited. The completion plan past 1.0 numbers its steps
P0 to P36. One table holds all three:

| stage | what it produces | milestones | completion-plan steps |
|---|---|---|---|
| H0 | archaeology: what the format is, what may be carried, under which license | before 0.1 | |
| H1 | a read-only driver that builds, loads and mounts DragonFly-written media | 0.1 to 0.4 | |
| H2 | the write path, verified against DragonFly | 0.5 | |
| H3 | crash recovery | 0.6 | |
| H4 | snapshots and checkpoints | 0.7 | |
| H5 | PFS as storage domains | 0.8 | |
| H6 | hardening at scale | 0.9 | |
| qualification | the 1.0 bar | 1.0 | P0, the baseline |
| H7 | advanced storage: multi-device, replication, remote checkpoints, clustering | 1.1 and after | P1 to P7 closed as 1.0 releases, P8 is 1.1, P9 on not yet versioned |

H0 finished before the first commit here. What it produced that this
tree carries is the origin table in `README.status.md`, `provenance.csv`
and the vendored-library audit the xxHash header cites in place. `H2` is
two things in this file and in the source: as a stage it is the write
path, and in a comment carried from DragonFly it is the filesystem's own
abbreviation. The stage is only ever written beside a version number.

P8 has stages of its own. Stages 1 to 3.0 are the cluster note's
(`CLUSTER_PROTOCOL_DESIGN.md`), 3.1 and later the lease note's, and the
rows of the lease note's section 16 name the release that built each.

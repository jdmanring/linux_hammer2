Roadmap
=======

Where this port is going, in what order, and the check that ends each
step. A milestone ships when its exit criteria are met and the gate it
names says so on a clean tree. Nothing here carries a date or an
estimate.

This file points at four others and repeats none of them.
`README.status.md` is what exists and what has been verified.
`../CHANGELOG.md` is every release, each pinned to the commit that
delivered it and the run that verified it, and `STATUS_SNAPSHOT.md` is
the one-page account of the same. `RELEASE_POLICY.md` is what a release
promises the people who install it. The reasoning behind a step lives in
its design note (`SYNC_DESIGN.md`, `CLUSTER_PROTOCOL_DESIGN.md`,
`LEASE_PROTOCOL_DESIGN.md`) or in `README.porting.md`.
`COMPETITIVE_GAP_ANALYSIS.md` sets the driver beside the filesystems it
means to beat, and says which step here answers each place it is behind.

## At a glance

The driver is at 1.0.192. 1.0 is met, and the work is 1.1: writes
through a cluster of two or three masters, under a lease one master
holds.

1.1 is not released. The code of its cluster stages is built. Left are
the speed work, one more run of the failure matrix, the closing audit,
and the maintainer's own look at the release. "What 1.1 still needs" below lists each
criterion with what is left of it.

| version | stage | milestone | state |
|---|---|---|---|
| 0.1 | H1, first slice | Shim and DIO layer type-check | met at 0.1.0, 2026-08-25 |
| 0.2 | H1 | Whole core type-checks, ready to build | met, 2026-08-26 |
| 0.3 | H1 | Module builds, loads and unloads | met at 0.3.1, 2026-09-04 |
| 0.4 | H1 | Read-only mount of DragonFly-written media | met at 0.4.1, 2026-09-04 |
| 0.5 | H2 | Write path, verified on DragonFly | met at 0.4.19, 2026-09-05 |
| 0.6 | H3 | Crash recovery | met at 0.6.0, 2026-09-05 |
| 0.7 | H4 | Snapshots and checkpoints | met at 0.7.49, 2026-09-06 |
| 0.8 | H5 | PFS as storage domains | met at 0.7.50, 2026-09-06 |
| 0.9 | H6 | Nix-scale hardening | met at 0.9.5, 2026-09-07 |
| 1.0 | qualification | Flagship qualification | met at 1.0.0, 2026-10-05 |
| 1.1 | H7, P8 | Cluster writes under a lease | one criterion of seven met, four in part |
| none yet | H7 | P9 to P36, "What comes after 1.1" | set when 1.1 is met |

## Where we are

The shipped module mounts DragonFly-written media read-write. Every
write operation is carried and read back by DragonFly, the crash matrix
recovered every cell on this port and on the FreeBSD port, snapshots and
PFS roots made here mount by label on both sides, files on a volume map
and execute, and a kernel has booted with a HAMMER2 root. A volume
filled to its last block is a gate, `script/test-enospc.sh`. `fsync`
commits the volume and flushes the device since 1.0.102, which
DragonFly's does not (`README.porting.md`, "fsync commits the PFS").
`README.capabilities.md` declares what the port provides, every row on a
recorded run, and `doc/history/verification-record.md` holds the runs.

The cluster is DragonFly's design, carried and then finished where
upstream stopped. On one host the synchronization thread keeps a slave
in step with its master. Across hosts a slave copies a master through a
remote element over the message core, on a link that runs over kernel
TLS with a pre-shared key (P7, closed at 1.0.84). A PFS with a remote
master is read-only unless its masters share P8's lease, which is built
for any number of masters up to eight: the member mounted read-write
holds the term and writes alone, a member mounted read-only is its
replica and commits the holder's writes to its own device, and the
holder's `fsync` and `syncfs` return once a majority of the masters
holds the commit. The term is renewed,
bounded and waited out, a holder past its bound refuses its calls, and
the two change roles by remounting. That is stages 3.2 and 4 of the
lease note, its section 16's table, built from 1.0.130 on; the
changelog has a row for each step.

## What 1.1 still needs

1.1's criteria are under "1.1 Cluster writes under a lease" below. This
is their state at 1.0.192, and the row commit of each increment updates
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

### The order from here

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
   1.0.185 and 1.0.187 to 1.0.192: the whole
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
- A release is a row of `../CHANGELOG.md`, pinned to the commit that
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

### 1.0 Flagship qualification

The bar, in this tree's own terms and gated by this tree's own
instruments: correct crash recovery, the 0.6 matrix; stable metadata
behavior at Nix scale, the million-file tree and the closure; resource
accounting a consumer can predict, the full-volume gate and the bulkfree
reading; snapshot semantics that hold on both sides, the PFS domains
run; sustained performance beside ext4, squashfs and erofs on the same
guest; reproducible builds; clean provenance; and a credible upstream
maintenance plan. A distribution that names this port its flagship
applies its own conformance suite on its own side; passing one is that
distribution's criterion, never this tree's. No relaxed standard.

On top of that: every milestone from 0.4 through 0.9 claimed with its gate
green on a clean tree and no milestone carrying a qualifier; the provenance
CSV covering every file with origin, copyright and license, the carried files
keeping their upstream notices unchanged; the findings staged in
`doc/upstream/` filed by the maintainer and their state recorded beside
each; the maintenance plan in `doc/README.maintenance.md`; and an out-of-tree
release a distribution can package, meaning a tagged version, a
`../CHANGELOG.md` entry, and the gates runnable from the tarball. A filing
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

### 1.1 Cluster writes under a lease

1.1 is the closure of P8 in the completion plan below: the first
release in which a write through a cluster commits under a lease held
by one master and an `fsync` returns only once a majority holds the
write. It changes the cluster's commit semantics, and if the lease
note puts the term on the media, what the media means, which is the
compatibility point a second number marks. Its criteria:

1. P7 closed, its row in the completion plan mapping the five criteria
   to their local and two-host runs and to the pass over kernel TLS.
2. The lease protocol note written and audited to sign-off, with its
   choices that change media meaning or commit semantics put to the
   maintainer and ruled.
3. Every cell of the failure matrix in `CLUSTER_PROTOCOL_DESIGN.md`
   rewritten under the lease and read by an automated test on the
   debug and KASAN kernels, on two masters and on three, each cell
   stating its expected result before its first run and carrying a
   negative control placed where its mechanism executes; the MESI row
   stays deferred under decision D with its trigger.
4. Every row of that note's security table answered in code or
   deferred there with a named trigger.
5. The seven cluster ioctls validated as the note's ioctl section
   lists: each field's range, a request racing an unmount, and the
   32-bit caller either served or refused by statement.
6. Any change of on-disk meaning named as an extension with its
   compatibility plan before its code, DragonFly reading a volume that
   carries it (`script/f4-roundtrip.sh`) and `fsck_hammer2` clean on it.
7. The record entry, the gates green on a clean tree, the `1.1.0` row
   in `../CHANGELOG.md`, and a hostile audit of the closure claim that
   maps each criterion above to its runs.

Where each stands is "What 1.1 still needs", above.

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

This does not wait on upstream. Read on the forge on 2026-10-03, the four
cluster files have had no functional commit since 2018, and DragonFly's
own design document lists the network message core and block device as
operational and the quorum protocol and synchronization as under
development: the transport exists and the agreement on top of it does
not. The media is untouched by the transport, so a port does not
diverge: the format already defines a cluster as PFS roots sharing a
`pfs_clid`. Synchronization came first because it needs no transport:
`hammer2_synchro.c` calls no `kdmsg` function and drives the core this
port already carries, so it is smaller than the transport and nearer to
what users ask of a cluster.

### What comes after 1.1

The aim past 1.1 is that someone choosing a filesystem for Linux chooses
this one on its merits, against OpenZFS, Btrfs and bcachefs on one host
and against the cluster filesystems on several.
`COMPETITIVE_GAP_ANALYSIS.md` says row by row where the driver is ahead,
level and behind, and a step exists because a row there needs it. Four
rules order the work.

- A gap that can lose data or strand a volume comes before a gap in
  features, and a gap in features before a gap in speed.
- What is already better is not given up to close a gap: nothing to replay
  at a mount, snapshots at constant cost, deduplication with no table to
  hold in memory, an `fsync` that a majority of hosts holds.
- A row of that page moves on a run, never on a plan.
- Speed is read at every step and not only at its own. A step reads what it
  touched before and after, and one that makes an operation slower says so,
  with the reason, or does not land.

The steps fall into seven stretches. Each ends with a kind of user who had a
reason not to choose HAMMER2 and has lost it.

| stretch | steps | who can choose it at the end | what shows it |
|---|---|---|---|
| 1. Safe to leave alone | P21, P11's scrub, P17's counters, P24, P30's bench | someone with one machine who does not want to think about it | a volume filled and emptied for a week with no command run by hand; a block damaged under a mounted volume named by the scrub before anything reads it; a disk filled by root recovered in place |
| 2. A disk may die | P23's note, P10, P11's repair, P36, P12 | someone with several disks who uses a ZFS or Btrfs mirror today | a disk pulled under load and replaced, every acknowledged write read back; a damaged volume repaired, and one past repair read from its blocks |
| 3. Every program runs | P22, P28, P23, P31 | anyone whose software assumes what ext4, XFS and Btrfs provide, a distribution's package manager and a database among them | xfstests' generic tests run with each one skipped named as a decision; a distribution installed and upgraded on it |
| 4. A server's storage | P16, P13, P25, P29, P18, P17's digests, P14, P15, P35, P30's costs | an operator who needs backups, quotas, encryption and a fast small `fsync` | a volume restored from its stream alone and compared file by file; a limit that refuses where it is set |
| 5. Three hosts | P19, P27, P9, P26 | someone who runs a replicated pair with a failover script, or a storage cluster too large for the job | the writer's machine unplugged, and service back with nobody touching it, on real machines and in a time read from them |
| 6. Every host at once | P32, P33, P34 | someone who runs GFS2, OCFS2 or CephFS so that several machines work on one tree | the same tree changed from three machines under a cut network, and every reader agreeing with the model |
| 7. Shown | P20 | someone who believes no claim here without the run beside it | each row of the comparison on a run of both sides |

Stretch 5 can run beside the others, since it shares almost no code with
them. The rest are in the order of what a failure costs: a volume that
fills, rots unseen or cannot be repaired loses data for everyone, and a
missing `FICLONE` loses a user. The first two stretches are what production
safety needs, the third what a general-purpose filesystem needs, the fourth
and the fifth what large storage needs, and the sixth finishes the cluster Dillon designed.

A step that changes what a user may rely on moves a row of
`README.capabilities.md` by a named run, and is not closed by prose.

### The completion plan

On 2026-10-06 the maintainer set the direction past 1.0: finish the
distributed and storage design Matthew Dillon laid out, in the 2011
announcement on `kernel@` and the 2015 design and status mail on `users@`,
then extend it, with the media staying readable by every implementation
that reads it today. HAMMER2's cluster stalled upstream for want of hands
rather than of a design. The plan below was written for that direction
outside this repository, from its public documents, and is adopted here
with the corrections listed after it. Its order is by dependency: the
distributed state machine has to be right before storage redundancy can
lean on it.

Rules it adds to the ones this tree already keeps:

- A change to on-disk meaning is an extension, named as one, with a
  written design, a compatibility and versioning plan and what an old
  reader does with it, before any code.
- Cluster code is tested under partition, delay, loss, duplication,
  reordering, restart and quorum loss, first on a deterministic loopback
  transport whose failing runs replay from a recorded seed, and only then
  over a network.
- A decision that would change the media format, the security model or
  distributed commit semantics stops at a design note with alternatives
  and what each would have to prove.
- The original protocol is reproduced before any modern replacement for
  it is weighed.
- A step's exit criteria are written in its design note when the step
  starts, as P7's and P8's were; a step not yet started carries none here,
  since criteria written that early would be invention.

| step | work | after | state |
|---|---|---|---|
| P0 | the 1.0 baseline: documents agree with the tree, the gates re-run, provenance clean | none | closed 2026-10-06 |
| P1 | `SEEK_DATA`/`SEEK_HOLE` against upstream's `0d0182bdb4` | P0 | closed 2026-10-06 |
| P2 | root filesystem and long-run readiness: mixed load, small-file rates, mmap and fsync storms, low memory, the root boot, an export through a running nfsd | P1 | closed 2026-10-09 |
| P3 | cache coherency (CCMS): a design note before any code | P2 | closed 2026-10-11 |
| P4 | local synchronization hardening: thread lifetime, allocation and I/O faults, a crash during a sync, convergence after restart | P3 | closed 2026-10-16 |
| P5 | a transport interface with a deterministic loopback: delay, loss, duplication, reordering, disconnect, reconnect, a replayable trace | P4 | closed 2026-10-16 |
| P6 | the message core behind it: `kern_dmsg.c`, `hammer2_iocom.c`, `hammer2_msgops.c` | P5 | closed 2026-10-16 |
| P7 | remote synchronization from an immutable source snapshot into a forked target, replaced only once verified | P6 | closed at 1.0.84, 2026-11-04 |
| P8 | quorum across masters, and the seven cluster ioctls (`REMOTE_ADD`, `_DEL`, `_REP`, `_SCAN`, `SOCKET_GET`, `_SET`, `RECLUSTER`) | P7 | in progress, 1.1; "What 1.1 still needs" |
| P9 | transaction replay and the reintegration of a stale master | P8, P19, P23's note | open |
| P10 | physical copies on one host: read fallback, write replication, rebuild | P8 | open |
| P11 | scrub on a mounted volume, and repair from a verified copy | the scrub P8, the repair P10 | open; scrub is `fsck_hammer2` offline today |
| P12 | device add, remove, replace and evacuate | P11 | open |
| P13 | subtree quota enforcement over the accounting the media already keeps | P4; its limits by project P23 | open |
| P14 | logical encryption, once its interaction with copies and dedup is specified | P10, P13, P23's note | open |
| P15 | the fsync shortcut through volume-header auxiliary space, only if the current format still supports it | P2, P30's bench | design review first |
| P16 | snapshot send and receive, and remote checkpoints | P8 | open |
| P17 | observability, and stronger digests as an extension | the counters and events P8, the digests P23's note | open |
| P18 | erasure coding and failure-domain placement, as extensions | P12, P17 | design review first |
| P19 | an executable model of the cluster state machine and a full fault campaign | P8, and before P9 or any change to the lease | open; the lease's election and membership have one since 1.0.175 |
| P20 | production qualification, held to `COMPETITIVE_GAP_ANALYSIS.md`: each row it calls ahead or level has the same workload run on both, on one machine | the rest | open |
| P21 | space that comes back by itself, and a full volume that recovers mounted | P8 | open |
| P22 | what the format already allows and Linux programs ask for | P8 | open |
| P23 | extended attributes, ACLs, capabilities, labels, project ids, and first the note on how a volume says it carries an extension | P22; the note P8 | design review first |
| P24 | snapshots an operator can rely on | P8 | open |
| P25 | compression and deduplication by policy, zstd, and the batch deduper Dillon specified | P23's note; its background half P12 | design review first |
| P26 | the cluster as something to install, with takeover nobody has to perform | P19, P23's note, P27's two hosts | design review first |
| P27 | other machines, and two physical hosts in the fleet | P8 | open |
| P28 | what databases, virtual machines and image tools ask for | P22, P23's note | design review first |
| P29 | placement across fast, slow and zoned devices | P12 | design review first |
| P30 | speed: one bench over every rival on one machine, then the costs it ranks | P8 | open |
| P31 | a release someone can install, keep and report a fault in | P8 | open |
| P32 | coherent caches across hosts: Dillon's MESI protocol, with the lease's one writer first | P19, P26 | design review first |
| P33 | any host may write: Dillon's quorum protocol, a two-phase commit among the masters | P9, P32, P35 | design review first |
| P34 | the rest of the cluster Dillon drew: every node type, the proxy, groups of groups, the block device over the network | P33 | design review first |
| P35 | the backend workers: no program waits on a stalled device or host | P8 | open |
| P36 | a volume that will not mount: a checker that repairs, and a rescue that reads what is left | P11's scrub, P23's note | design review first |

P21 to P36 were added after the comparison and a second reading of
Dillon's design, and five of the first plan's dependencies were
corrected with them. Copies on one host touch no distributed state, so
P10 does not wait for P9. A scrub that only reads needs no second copy,
and reports damage while a backup still exists. The synchronization pass
already moves a snapshot over a link, so a stream to a file waits for
neither replay nor copies. Counters are what every later step is judged
by, and so is the bench of P30, which no plan here had. A fault found in
the model costs less than one found on guests, so the model comes before
the next change to the lease and not after everything.

Four pieces of work hold up several steps each, and are done first inside
their stretch.

- **The note on extensions** (P23's first act) comes before anything new is
  written to the media: P17's digests, P25, P26's member set, P9's log, P36's rescue
  marks.
- **One mover of blocks.** Emptying a device, shrinking, spreading data over a
  new one, moving cold data, compressing again and repacking small blocks
  are the same act: put a block elsewhere and leave every snapshot that
  shares it still sharing it. With no reference counts that is hard, and
  Dillon left it as "a problem that needs solving". P12 solves it once, and
  P25, P29 and P18 use it.
- **The counters** (P17) and **the bench** (P30) are what every later step
  is judged by.
- **The model** (P19) comes before each change to who may write.

```mermaid
flowchart LR
  P8 --> P21 & P22 & P24 & P16 & P17 & P30 & P31 & P35 & P10 & P19 & P27
  P8 --> S[P11 scrub] --> R[P11 repair] --> P12 --> P29 & P18 & P25
  P10 --> R
  P22 --> P28
  N --> P14 & P28
  P30 --> P15
  P8 --> N[P23 note] --> P17 & P25 & P26 & P36 & P9
  P27 --> P26
  P22 --> P23
  N --> P23
  S --> P36
  P10 --> P14
  P13 --> P14
  P17 --> P18
  P19 --> P9 & P26 --> P32 --> P33 --> P34
  P9 --> P33
  P35 --> P33
```

### What each open step holds

The scope of a step, so that nothing asked for is lost between now and its
design note. A step's own note may move a line to another step, and says so
when it does. Criteria are still written when the step starts.

- **P9, replay and return.** The short transaction log Dillon set apart as its
  own task, kept by the writer until a majority has flushed. A master that
  fell out returns by passes beside live writes and one final pass with writes
  held. A log that cannot be replayed is refused by name.
- **P10, copies on one host.** The `ncopies` the inode already carries, by
  directory and by file, for data and for metadata. Two copies of the metadata
  on a single disk are its first piece: a mirror helps who has two disks, and
  a laptop has one, where Btrfs keeps two by default. A read that fails its
  check takes another copy and writes the bad one again from it, and a device
  that fails its writes goes offline alone. A volume short of a copy says so,
  and refuses by name what it can no longer promise. Fewer copies at the write
  and the rest made behind it, as the 2015 design allows. The design note
  chooses between that design's copy ids and the 2018 design's devices that
  each reach everything from their own root.
- **P11, scrub and repair.** Every block and every copy read and checked at a
  rate the operator sets, paused and resumed, after a restart too, a damaged
  block named by its files. Repair writes only from a copy that checks, is one
  transaction, and is reported with what it replaced. The structure is checked
  with it while mounted: every reference reaches a block that is allocated,
  and none is lost.
- **P12, devices.** Add, remove, replace, evacuate and shrink while mounted; a
  spare taken into use; data spread over a new device; the mover of blocks;
  small blocks repacked. A volume that another host has mounted is refused. A
  lost device's contents rebuilt from the others.
- **P13, quotas and reservations.** By directory tree, PFS, user, group and
  project, for bytes and for inodes, with hard and soft limits and a grace
  time, and space promised to a PFS. Metadata counted, and compressed data
  both ways. The note decides first who pays for a block that snapshots or
  deduplication share, and what `df` then says.
- **P14, encryption.** As Dillon drew it: by file or tree, the keys with the
  client, so that a server or a replica stores what it cannot read; names and
  sizes hidden; compressed first and checked after. Then what he left open:
  changing and revoking a key, keys held by a TPM, erasing by destroying a
  key, a stream or a replica that stays encrypted, authenticity as something
  apart from a check code, and where its nonce and tag live beside a block
  reference of 128 bytes, and what deduplication or a discard may reveal.
  A snapshot nobody writes to can be shown to be genuine without a key of its
  own: with `sha192` below the PFS root, the block table in the root's inode
  vouches for every block under it, so a mount given a signed hash of that
  inode can refuse any other. It changes no format. `newfs_hammer2` would need
  the option, the mount a value to compare and a rule to refuse a block of
  another check, and a cryptographer has to say what a SHA-256 folded to 192
  bits is worth. A cold read of a large file then takes several times the
  processor's work, so it is a choice for such a snapshot and no default.
  `fscrypt` is weighed against it in the note.
- **P15, the fsync shortcut.** Dillon's, through spare space in the volume
  header. It is built only if P30 shows the need and no promise of `fsync` is
  weakened.
- **P16, streams and restore.** Full and incremental, resumed after a cut,
  checked end to end, each increment made without the sender keeping the
  snapshot before it, in a format another machine can keep, verify without
  restoring it, and restore. A replica or a snapshot mounted by itself with
  the master gone, and turned into a filesystem of its own, by one member or
  by a majority together. A list of the copies kept, and for each how much a
  restore would lose and how long it would take. A replica is never called a
  backup.
- **P17, seeing it.** Errors by device and block, a device's own health
  report, scrub, repair and rebuild progress, operations and bytes a second,
  what the caches answer, space by kind, what compression and deduplication
  save, bytes written for each byte asked, latency spread, the holder, the
  term, each member's lag and last acknowledged change, who votes, and what
  failed and recovered when. The error counts are read without privilege, a
  file for each device, so that a disk check needs no root. Machine-readable,
  an event for each fault, and no
  assumption about the init system. A report file to attach to a bug, with no
  name, key or content of the user's in it.
- **P18, codes and failure domains.** Erasure coding, and placement that knows
  a controller, an enclosure, a host, a rack and a site. Scrub, repair and
  rebuild from parity come with it.
- **P19, the model.** The commit, the pass, a changing member set, revoked
  reads and more than one writer, explored to a bound and beside the cells:
  clocks that drift and jump, hosts suspended, frames late, repeated and out
  of order, elections at once, devices failing in a commit. A holder of three
  needs one other member and a holder of four or five needs two, so a cluster
  of three cannot show that the count is right: every size up to eight is
  modelled, and four, five and eight run on guests with the same splits and
  losses.
- **P20, shown.** Six workloads (a small machine, a desktop, builds and a Nix
  store, one large server, a cluster, a very large volume), each with its
  speed, middle and worst latencies, memory, processor time, space used,
  recovery time and what a failure loses. How each grows with the volume, the
  number of files and the number of hosts, how long a failure keeps the
  service away, and how many steps an operator takes to find a fault and undo
  it. All against rivals given the same redundancy and the same promise of
  durability. On several hosts the rival is what people run today, a sent
  stream and a failover script among them: steady writes with `fsync`, a lost
  writer, a network cut two against one, a member's return, and what is there
  afterwards. The time an `fsync` and a takeover may take is published from
  those runs, and a release that exceeds it does not ship.
- **P21, space.** `bulkfree` started by need, in the background and stoppable
  (`HAMMER2IOC_BULKFREE_ASYNC`), in bounded memory. It finds free space by a
  scan of every snapshot, since nothing counts references, so the note says
  first how a scan can read only what changed since the last. Discard of what
  it frees. Growth over several devices. A reserve that always leaves room for
  a remove, for root as well. Emergency mode replaced by something that never
  writes over a block a snapshot holds, which finishes a design Dillon called
  incomplete. A fault in one volume that stops no other, and an allocation
  that failed leaves the counts right.
- **P22, Linux's interfaces.** Birth time, the file flags DragonFly sets,
  `FICLONE`, `FIDEDUPERANGE` and a `copy_file_range()` that shares,
  `O_TMPFILE`, `RENAME_EXCHANGE`, `RENAME_WHITEOUT`, idmapped mounts, the
  label and shutdown ioctls, `fallocate()` that inserts and collapses a range
  and says plainly what it reserves, and a file handle that a reformatted
  volume refuses. The two rename flags come first: overlayfs moves a file of
  an image and removes a directory of one with them (`fs/overlayfs/dir.c`), so
  a container whose writable layer is on this filesystem cannot install a
  package without them. `O_DIRECT` opened and served through the cache without
  staying in it, the kernel's own `RWF_DONTCACHE`, so that a virtual machine
  or a database that insists on it runs and no block is held twice. The
  refusal of today was a decision, and is taken back because it turns those
  programs away.
- **P23, attributes.** `user.*`, `trusted.*` and `security.*`, POSIX ACLs,
  file capabilities, SELinux labels, project ids, inode generations, and names
  that ignore case, by directory. Where each lives beside a 1 KiB inode is the
  note's first answer. A candidate for the small ones is the inode's name
  area: an ordinary inode's name is in its directory entry, the area holds 18
  bytes made from the inode number, and the write-back of an inode copies its
  metadata alone, here and on DragonFly. That is a reading, so the first act is
  a pattern in the other 238 bytes and DragonFly's own changes of mode, owner,
  size and name over it. A PFS root keeps its label there, so the attributes
  of `/` need the second place. A capability kept there must be ignored once another
  system has written the file. An access list DragonFly does not see leaves
  the group with the list's mask, which the guide then has to say. The note says how a volume names what it carries, when
  an older reader may read it, when it must refuse, and how one goes back. A
  volume that DragonFly reads today it goes on reading: a form an older reader
  would have to refuse is never a default, and is put to the maintainer by
  name first.
- **P24, snapshots.** Held against deletion, read-only by choice, several PFS
  at one moment, a PFS put back in place, kept and dropped by age with the
  `AUTOSNAP` type the format reserves, a moment for an application to be
  consistent, an older volume header mounted to fetch what was there, and a
  whole volume held at a moment, every PFS of it, and put back.
- **P25, less space.** zstd with levels, compression and check codes by mount,
  tree and file, data that does not compress recognized early, compression
  again in the background. The batch deduper, in bounded memory; deduplication
  kept inside a tree when asked, every match compared byte by byte; and
  Dillon's unverified form, by tree, for data that can be fetched again.
- **P26, a cluster to install.** A supported daemon with its keys and
  addresses in `/etc/hammer2`, mutual identity by default, a member added,
  removed or returned by one command, the state of all from one query. The
  member set in the term, changed by a majority of the old set and of the new.
  Takeover with no operator where a majority allows it. A member that votes
  and holds no files. A key changed without an outage. What `fsync` promises
  chosen by name, for `write`, `fdatasync` and `syncfs` too: this host's disk,
  one other host, a majority, or this host now and the others after. A cut-off
  member serves reads if it was told to, says how old they are, and a cluster
  that has lost its majority goes on only by an operator's word. None of it is
  lowered in silence. The rate of a pass bounded, and the network delay past
  which a cluster is refused. The daemon carries links and reports: it grants
  nothing, and a cluster outlives its restart. A member restored from an old
  image refused.
- **P27, machines.** arm64 with 16 and 64 KiB pages, RISC-V, a big-endian
  reader or its refusal, a volume on `dm-crypt`, which two pages here advise
  and no run has read, disks of 4 KiB sectors and those that only say 512,
  thin devices, a device reached by several paths, suspend, and two physical
  hosts for the clock the lease rests on. Power pulled from real machines,
  with disks whose write cache is known, and written beside it what that shows
  of the disk and what of this driver.
- **P28, databases and machines.** `NOWAIT` and io_uring paths that do not
  block, swap files, fs-verity, and Dillon's files written in place for those
  who give up snapshots of them. A read that goes past the cache is measured
  before it is built: P30's bench on a fast device, a database and a virtual
  machine, against P22's uncached reads, and it is built only if it is a
  quarter faster or saves a quarter of the processor time on one of them. A
  write past the cache is not built. The block must be copied before its check
  code is taken, since the program may change it meanwhile; Btrfs copies there
  for the same reason (`btrfs_dio_write()`, `IOMAP_DIO_BOUNCE`, Linux 7.4).
- **P29, placement.** Metadata and small blocks on a fast device, a read cache
  that can be lost, data moved by age, wear and policy, zoned devices.
- **P30, speed.** ext4, XFS, Btrfs, OpenZFS and bcachefs, each as its manual
  advises: large and small files, in order and at random, creates and removes,
  a snapshot made and dropped among thousands, `fsync`, a scrub beside work, a
  fast device with every processor writing. The first rounds are 1.1's ("The
  order from here"); this step sets the driver beside its rivals, and its
  readings are from then on what a later version is held to. The costs known
  at 1.0.189, in the processor's work against ext4's, are a cold read of a big
  file, four times, whose every block is checked here; a `sync` after many
  small changes, six times; a cold read of 4 KiB, under twice; and a small
  `fsync`, twice, with 131 KiB sent for ext4's 8. An `fsync` on a lease takes
  ten times one without. Creates did not go faster with more writers at
  1.0.182, which has not been timed since. Mount time after a clean unmount, a scan
  with ten thousand snapshots, and the memory it all takes are read there too.
- **P31, a release.** Packages for two distributions, modules signed for
  Secure Boot, an installer, an initramfs and a rescue system, a distribution
  living on a HAMMER2 root through upgrades and rollbacks, what an upgrade and
  a downgrade may do to a volume, a library and a command line held stable, a
  boot loader that reads a volume or the page that says where `/boot` goes
  instead, a table of what runs on which, the capability table as a file a
  program can read, the kernel's own fuzzer (syzkaller) run over the driver
  beside this tree's, the longterm kernels last of all,
  once development is complete, a private way to report a security fault, a
  branch for its fix and a notice when it is out, steps for installing,
  recovering and retiring a volume that holds someone's only copy, users who
  run it and a place their faults go, a second person who can review and
  release.
- **P32, coherent reads.** Every host reads what the writer last wrote, from
  its own cache, until the masters take that right back. A stale read only
  where it is asked for. What a disconnected host loses, and when.
- **P33, many writers.** A client hands a change to any master; the masters
  commit it among themselves in two phases, keep order where two changes meet,
  and answer in the four ways Dillon lists, from asynchronous to flushed.
  Different files, trees, names and byte ranges from different hosts at once,
  each under a right of its own size, and nothing asked of another host for
  work no other host is near. A lock a program takes on a file holds on every
  host. The one-writer lease stays, and stays right, for those who want it.
- **P34, the whole graph.** `CACHE`, `DUMMY`, `SOFT_SLAVE` and `SOFT_MASTER`:
  a disk that only caches a cluster, a host that works on while cut off and is
  reconciled after. The proxy for a host with fewer rights, and an
  administrator who can take cache state back from it. Groups coherent inside
  and synchronized between. A HAMMER2 device served to another host whole.
- **P35, the workers.** Upstream's pool for each element: compression, checks
  and device writes off the calling program, and a device or host that stops
  answering waited for by nobody who does not need it.
- **Two gaps found with 1.0.182, next.** A bulkfree removes the files a crash
  left with no name; it closes when none is left after one pass, with files that
  are still open left alone. `stat` counts the blocks of a file kept in its
  inode or not yet committed; it closes when `tar --sparse` keeps every size whole.
- **P36, rescue.** Offline repair of a structure, orphans and lost names
  found, a volume read by scanning its blocks when no root is left, for which
  Dillon wanted a mark and a parent in every inode, and an interrupted repair
  that can be run again. It says what it would change before it changes
  anything, and its exit status tells repaired, repaired with a loss, and not
  repaired apart.

### What only HAMMER2 does, and what finishes it

These are the reasons to choose it, so each is finished before it is called
done.

| what | where it stands | what finishes it |
|---|---|---|
| A snapshot at no cost, writable, a filesystem like any other | works; read by many runs | P24, and P30's reading with ten thousand of them |
| Nothing to replay after a crash | works; every flush leaves a whole filesystem | P15 without losing it, P21's scan cost, P36's older headers |
| No reference counts, so a tree of any size is removed at once | works, and the space returns only when somebody runs `bulkfree` twice | P21; P12's mover |
| Deduplication on for everyone, with no table | works among recent blocks | P25's batch pass, P17's figure of what it saves |
| Many roots on one disk, local and clustered together | works; two leased roots with writers on different hosts since 1.0.182, `cluster-three.sh H2_THREE=two` | P13's space for each |
| An `fsync` that a majority of ordinary hosts hold | works on two and three masters, taken over by hand | P26, then P32 and P33 |
| Replication by meaning and not by block, so members may differ in layout | works between single devices | P10 and P12 under a member, P16 |
| Little memory, because the kernel's own cache does the work | works at 2 GiB | P30's reading beside OpenZFS and Btrfs |
| One format, read by DragonFly, the BSD ports and Linux | works both ways | P23's note, held to by every extension |

### What the comparison asks of the lease

The lease is the part of this driver no rival on one host has, and the
cluster filesystems have what it lacks.

- **A clock protects its readers.** GFS2 waits for a lost node to
  be fenced, CephFS's object store refuses an evicted client's write, and
  OCFS2 resets the node by a timer. Here each member writes its own disk,
  so a lost holder's late write reaches nobody else's, and is never
  acknowledged once a majority has a later term. The clock ends the lost
  holder's own reads before that (`LEASE_PROTOCOL_DESIGN.md`, section 8).
  P27 puts that clock on two machines before P26 claims a takeover time.
- **Taking over is by hand.** It is the largest gap a user of three hosts
  meets, and P26 is for it.
- **Membership is counted, not named.** The operator's written order keeps
  the members' rows alike. P26 replaces it with a member set in the term.
- **One writer holds a whole PFS** where the others lock by inode or byte
  range. Dillon's design has every host writing under a coherent cache, and
  P32 and P33 build it, each from a written consistency model and P19's.
  The lease is their ground: no safety rule of it is relaxed for a
  benchmark, and it stays for those who want one writer.
- **The failure matrix does not end with 1.1.** A release that touches the
  lease reruns the cells of two and three masters, each with its control.
  Two of those controls may never be dropped: an election that does not
  compare what each member holds (`three-lost-nolevel`), and a replica that
  does not ask its source's term (`three-handover-nohterm`).

### The steps closed so far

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

## Open decisions

Each is the maintainer's, and each names what it blocks and what this
file recommends.

| decision | blocks | where it stands |
|---|---|---|
| in-tree submission | nothing in this tree | deferred past qualification, which 1.0 met; the style conversion goes with it. Recommended: not before 1.1 closes, since a merged driver's ioctls and mount options are held to never breaking userspace, and the cluster's are the ones still moving |
| the staged upstream filings | nothing in this tree | drafted, unfiled. The patches and reports staged in `doc/upstream/`, enumerated by `doc/upstream/README-provenance.md`, which records where each stands at upstream's head and what was searched; the maintainer files them |
| shims for kernels below the kernel of record | testers on longterm distribution kernels cannot try the module until development is complete | ruled 2026-09-05 and again 2026-12-21: while development continues the target is the kernel of record alone (7.3 then, 7.4 since 2026-12-21), and nothing below it is supported, 7.3 included. Once development is complete, the module gains compatibility shims for the last few longterm kernels, and that is all the backward compatibility it carries. Measured that day: the hard floor is 6.15, where the block layer first holds a 64 KiB folio for a block device; 6.12 is below the block layer's size limit and would need a second DIO layer. Of that range only 6.18 is maintained, to December 2028. Re-measured 2026-10-17 by compiling the module at `935f847` against a prepared v6.18 tree with `make -k` (`doc/history/compat-6.18-2026-10-17.log`): seven things, the four `fs_bdev_*` calls of the per-mount device claim, `->update_time`'s signature with its `fs_update_time` enum and `generic_update_time()`'s third argument, `->create` without `excl`, `filemap_alloc_folio()`'s third argument, `kzalloc_obj()` and `kmalloc_obj()`, `inode_state_read_once()`, and the `linux/folio_batch.h` header; everything else compiles against 6.18 as it stands. Against 6.18 the shims were seven guards at the least at that measurement; the rule that the tree carries no version guards holds until development is complete, and the list of longterm kernels is measured then |
| the 32-bit caller of the cluster ioctls | 1.1, criterion 5 | decided: refused. The port sets only `.unlocked_ioctl`, a 32-bit process reads `ENOTTY` from every ioctl, and `README.capabilities.md` says so with the trigger that would change it |
| a KMSAN guest kernel | 1.1, criterion 5's validation | decided: not run. It is a fourth build of each kernel of record, by clang alone, and the record's entry for the ioctl races says so beside the KASAN reading |
| a KCSAN guest kernel | 1.1 | decided: run once before the tag. Lockdep and KASAN do not see two threads that touch one plain word with no lock between them, and KCSAN had never been run. One build of the kernel of record, the lease's cells and `storm.sh`, every report in the module read to a fix or to why the race is harmless, and the record's entry says which |
| what 1.2 is | nothing until 1.1 is met | recommended: stretch 1 of "What comes after 1.1", since each of its steps closes a gap that can strand a volume and none waits on the cluster |
| `O_DIRECT` | P22 | ruled 2026-12-23: served through the page cache, uncached. The refusal's reason stands for the block itself, which is checked, compressed and shared whole, so a program's buffer never becomes one; a read past the cache is built only on P28's measurement |
| whether one host or the cluster comes first after 1.1 | the order of the stretches | recommended: one host. Nobody runs three hosts on a filesystem that loses to its rivals on one |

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

## What could stop this

Each is a risk this file can name today, with what is done about it.

- **One host.** Every cluster reading runs two guests on one machine, so
  the lease's renewal assumes a clock drift bound (the lease note,
  section 8) that no reading between two machines has tested; the guests
  share one host clock. The bound stays a stated assumption, and the
  matrix's cells carry it, until a second machine joins the fleet.
- **The pass at scale.** A holder's `fsync` waits for a replica's pass.
  A narrowed pass for one changed file on a million-file tree read
  11.3 s on the release build with TLS (1.0.72), above the thread's
  5.12 s cadence; a pruned pass for one changed file reads 11 to 13 ms at
  100,000 and 1,000,000 files (1.0.162), and pruning is on by default on a
  lease replica since 1.0.163. The acknowledgment's bound, `lease_ack_ms`,
  carries a `DEFER` in the status ledger whose trigger is that reading at a
  user's tree size.
- **Upstream silence.** DragonFly's cluster files have had no functional
  commit since 2018, Kusumi's repositories have issues disabled, and the
  findings staged in `doc/upstream/` are unfiled. So fixes to the carried
  core stay here as marked `XXX` lines, counted in `README.status.md`, and
  every sync from the FreeBSD port has to carry them across.
- **The kernel moves.** The tree has no code for two kernels at once, so
  each move of the kernel of record rebuilds the guest kernels and reruns
  the fleet before a release says so.
- **One maintainer, and a long plan.** One person writes, reviews and
  releases this, and no kernel developer outside it has read the code. P31
  asks for a second who can do both. Until then the order of the stretches is
  the protection: each ends in something usable if the next never comes.
- **A cluster on a slow link.** An `fsync` waits for another host, so its
  time is the link's. Nothing stops a cluster being made over a wide-area
  link today; P26 measures the delay past which one is refused.
- **Review capacity.** An increment's review stops at three rounds, and
  some 1.0 releases say in their record that their last fixes were not
  independently audited. 1.1's closing audit is where each of those is read
  again, and the closure claim does not rest on them before then.

## Not on the roadmap

- Porting the DragonFly kernel, or any part of it beyond what the core needs
  from the shim.
- 32-bit or HIGHMEM kernels. `hammer2_io_data()` hands the core a pointer it
  holds across sleeps, so the folio must be permanently mapped, and a
  `static_assert` refuses that build rather than corrupting quietly.
- Kernels older than the kernel of record. The floor is 7.4 and moves with
  the pin; there is no conditional compilation on the version in the tree.
- Persistent memory mapped without the page cache (DAX). The hardware is
  discontinued.
- Replacing `hammer2-fuse`. It is an independent Rust reader of the same
  format over libhammer2, which is what makes it useful as a second reader: a
  disagreement between the two is a finding about one of them.
- Converting the carried core to kernel style piecemeal.

## How this file stays true

What a gate reads here, and what nothing reads:

- `script/test-history.sh` compares the version sentence under "At a
  glance" with the newest row of `../CHANGELOG.md`, and resolves every
  commit hash this file names against `HEAD`'s history.
- `script/test-citations.sh` resolves any `file:line` written into a table
  here.
- `script/test-inventory.sh` skips this file in its scan for a stated gate
  count, so this file states none.
- `script/test-doc-prose.sh` reads it with vale.
- No gate reads the ladder's states, the 1.1 table or the order from here.
  The row commit of each increment updates the 1.1 line its work moves,
  and a milestone's close rereads the whole file. The tag rule is checked
  by hand until a gate reads tags, which is due with `v1.1.0`.

## How this file was built

An upstream maintainer receiving this port will ask who decided the shape of
its roadmap and against what. The answer, once, rather than on request.

The genre is Kusumi's. The `freebsd_hammer2`, `netbsd_hammer2` and
`openbsd_hammer2` trees are the three working precedents for porting this
filesystem, and their READMEs and CHANGES files are what a maintainer taking
this one will read it beside. The shape here is theirs: what is done, what is
next, what is known broken, in the author's own sentences, with no
per-milestone template and no reviewed-on dates.

An earlier version of this file was written from a template with seven
headings per milestone, a revisions list duplicating `git log`, and a section
explaining its own epistemology. It was rejected on sight by the maintainer on
2026-08-26 and rewritten at `e1df2ed`. On 2026-12-20 the file was turned to
put the present first: where the driver stands, what 1.1 still needs and in
what order, then the contract of each milestone. The milestone narrative and
the stage-by-stage account of the completion plan it had grown were already
in the changelog's rows and the record, and the copy here is in `77498d28`.

What this file deliberately does not carry: dates promised for anything,
progress bars, effort estimates in time, and any milestone marked done that a
gate cannot show is done. A milestone's state comes from running the gates,
which cost seconds.

## Changing this file

A change to a milestone's criteria is a change to what "done" means. Make it
here, in one commit, with the source that justifies it. A change to a port
decision goes in `README.porting.md` first, and this file follows. Everything
else is `../CONTRIBUTING.md`.

To pick up work: read "The order from here", read the gate the step names,
and run the gates before writing anything. They cost seconds and tell you
what is true today. Work that reaches for a compile is the maintainer's to
authorize, and a change that needs a decision above should say so instead
of assuming it.

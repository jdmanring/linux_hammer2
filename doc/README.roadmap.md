Roadmap
=======

The path from a tree that type-checks to a driver that can be trusted with a
root filesystem. Milestones, the exit criteria for each, and the gate that
verifies them. No dates: a milestone ships when its criteria are met and the
named gate says so on a clean tree.

What exists and what has been verified today is `README.status.md`. Design
decisions and their reasoning are `README.porting.md`, `ARCHITECTURE.md` and
`IO_MODEL.md`. Point releases are `../CHANGELOG.md`.

## Where we are

0.5 to 1.0 are met. `doc/README.status.md` is the authority on what the
tree is at; this section is the milestone history behind it and is swept
when a milestone moves.

0.9.61 to 0.9.66 carried `hammer2_synchro.c`, one of the two cluster
files that need no transport (`hammer2_ccms.c`, the other, is not
carried), and they retire a claim this section used to make, that a
two-chain state "cannot be reached without the cluster subsystem". What
makes it reachable is not that file: neither `HAMMER2IOC_REMOTE_ADD` nor
`HAMMER2IOC_RECLUSTER` is involved, and a cluster is formed here by creating a second PFS with the
first's cluster id, `hammer2 -t SLAVE -u "$clid" pfs-create` for a slave
and `-t MASTER` for a second master, and mounting both volumes' ROOT,
since the super-root scan calls `hammer2_pfsalloc()` once per PFS root
chain and the second call appends at nchains. `script/cluster-sync.sh`
keeps a SLAVE on a second local device in step with its MASTER through
removes, rewrites, additions and a rename, and `script/cluster-quorum.sh`
builds the two-MASTER cluster `hammer2_cluster_check()` decides for,
where `pfs_nmasters` is 2 and both chains must agree before a lookup is
answered; its two masters agree in every run, so what it reads is
agreement reached, not a disagreement decided. The message core is
carried since 1.0.33 (P6, closed 2026-10-16): `kern_dmsg.c` with its
socket transport runs the message threads on a connected stream socket,
and a quorum that cannot be met is unrun, its expected behavior
to come from upstream rather than from this port's output. A member on
another host is reached through the remote PFS layer (P7) designed with
P8 at `doc/CLUSTER_PROTOCOL_DESIGN.md`: its stage 1 (1.0.44) has the
kernel verify a `PROTO_2` peer's frames and list its spans, its stage
2a has it serve that peer's read requests, the XOP descriptors over the
wire, each reply read on both 7.3 kernels beside `stat`, `sha256sum`
and the `hammer2` utility, and stage 2b, complete since 1.0.59, puts two
kernels on the wire, the second reading the first's PFS as a remote
element of its own cluster and its synchronization pass copying from
it. A PFS with a remote master is read-only unless P8's lease elects it
at its read-write mount (1.0.141), a member mounted read-only reading
the holder's element alone (1.0.142), a member admitting no second
local element (1.0.143), each member's own slot running its sync
thread (1.0.144), a replica's pass copying the holder's writes
(1.0.145), a replica running no live pass (1.0.146), a replica
committing its own device at its verdict (1.0.147), the holder's
`fsync` returning once a replica holds its commit (1.0.149) and
waking the replica's pass (1.0.150), with `syncfs` waiting the same
way (1.0.153), the holder's reserve reading the replica's room
(1.0.154), a replica renewing the holder's lease on a ping of its
own (1.0.155), the holder refusing renewals past its bound (1.0.156), a voter
waiting W before it grants a later term (1.0.157), a replica's pruned
verification credited (1.0.161), a replica pruning by default
(1.0.163) and a holder past its bound refusing its calls (1.0.164), and the
link between hosts can run over kTLS with a pre-shared key, read on one guest
(1.0.75) and between two (1.0.78), each key held to the cluster ids it
is bound to, and the synchronization pass read over that link since 1.0.80.

0.9.52 and 0.9.53 open a capability the port had
asserted away: `hammer2_assert_cluster()` required `nchains == 1` and
`hammer2_cluster_check()` had DragonFly's first pass and the tail of its
third with the quorum dropped between them, so a cluster could not hold
two chains and nothing could ever back a second copy of a block. The
check is now upstream's four passes over a quorum computed from the PFS's
master count, the FIFO allocator allocates per chain to match, and
`SelfHealing`'s reason in `README.capabilities.md` is narrowed to what is
still missing rather than what is now carried: the writer that emits a
second blockref, which DragonFly does not have either. 0.9.53 is the
defect an adversarial review of that work found, a FIFO allocated for one
chain and freed for every chain, which eleven green gates and a clean
`fsck_hammer2` all passed over. Building a volume that HAS two chains was
then attempted, and at the time the attempt seemed to close the question:
`pfs_clid` cannot be set through `HAMMER2IOC_INODE_SET` on either side,
because upstream does not write that field either, so the two-chain state
was recorded as unreachable without the cluster subsystem. That conclusion
did not survive 0.9.61: `pfs-create` takes a cluster id at creation, so a
second PFS is born with the first's, and mounting both volumes' ROOT
assembles the cluster, as the paragraph above describes. The last seven milestones before them are
a performance pass
over calls rather than files: each found a Linux facility used for a
purpose its argument did not carry, which is a class this port had not
looked for and which no gate reads, since the call is legal, compiles
and runs. 0.9.51 is the third call of that kind and the first found by
reading the kernel's own implementation of the callee: `hammer2_fallocate()`'s
`PUNCH_HOLE` path advanced `pos += PAGE_SIZE` over
`read_mapping_folio()`, which returns the folio CONTAINING the index,
so a block folio of sixteen pages was taken sixteen times per block. The
arithmetic suggests sixteen times the work and the measurement refuses
it: 0.734 s to 0.579 s for a 512 MiB punch, a factor of 1.27, because
each repeat is a hash probe on a folio already present. The exerciser
punched one block, so it entered the walk once and could not have found
this; it now also punches a range across several whole blocks and asserts
the boundary, which is a correctness guard for that range and not a
discriminator for the walk, since a byte-compare cannot see how many
times a folio was visited. 0.9.50 and 0.9.49
are one finding and its correction: `page_cache_sync_ra()` was passed
`hint * (psize >> PAGE_SHIFT)`, 64 pages, where the argument is the
pages the request itself needs, 16, so a random 4 KiB read took 256 KiB
from the device where the block it needs is 64 KiB; the fix then left
two documents describing a hint that scaled a window it no longer
scaled. 0.9.48 is the latency instrument's host control, which ran
`/tmp/h2lat`, the path it is copied to on the guest, so on the host it
had never executed: the one check showing the cache control is live.
0.9.47 retires the per-block seek: `SEEK_DATA` walked a hole one 64 KiB
block at a time, 0.345 s per GiB and one XOP per block, where the tree
already carried the forward scan `readdir` uses, for 9,787.7 us to
2.1 us. Its code still carries `EXPERIMENT:` at both sites, which is the
marker for work whose value is not yet established; the measurement is
taken and the disposition of the marker is the author's. 0.9.46 and
0.9.45 are three findings from an adversarial audit of the export file
and the reasoning behind one lock-free read, the first of which was a
generation field written into every handle that nothing read back.
0.9.43 closed the port's last gap against upstream: the
file-handle surface DragonFly reaches through `vfs_vptofh`, `vfs_fhtovp` and
`vfs_checkexp` is reached here through the kernel's `export_operations`, and
an object in a mount is reopened by handle, which is NFSExport's move from
`unavailable` to `native` in `README.capabilities.md`. An export is served by
`nfsd` as well: `script/nfsd-export.sh` runs the guest against a kernel built
with `CONFIG_NFSD` and an NFS client, serves a HAMMER2 mount to itself on
127.0.0.1 and works through the client mount under both export modes, 12 checks
0 failed, reaching `fh_to_parent` on the subtree-checked one, which is the
member the syscall gate `test/hammer2-fh.c` never reaches.
0.9.42 widened the
style gate's search for a checker to
`$HOME/kernels`, the one place its own testing document puts the trees of
record and the one place the gate did not look, so its default run could
refuse the host's 7.2 checker on a machine that held 7.3. 0.9.41 moved the
rc5 pin, which had reached the
verification record and the testing document while eight others still named
rc4, the pre-push tree search among them, so the check that builds the
module before a push would have built it against the retired candidate.
0.9.40 is the third instrument wired to the tree that
cites it: `test/getdents-resume.c` drives `->iterate_shared` across calls,
which one `ls` cannot reach, and its row said the fleet's fixture run was
the check while nothing built or ran it. It runs in `test-fixtures.sh` on
the first manifest that verifies, and the gate asserts what the exerciser
does not: that the calls exceeded one, which is the only thing showing the
mid-directory stop was reached, and that no name repeated, which is what a
read restarting from offset zero produces. Three exercisers in three
milestones had a count published with nothing running the file behind it,
after the fallocate one at 0.9.37 and the fiemap one at 0.9.39, which is
why each was closed with a runner rather than a note. 0.9.39 is the
instrument for the two operations
0.9.38 delivered: `->fiemap` and the freeze vops had their counts, eleven
checks and zero failures, published in the changelog and the readiness
audit while no script in this tree ran the file that produced them, and
`test/hammer2-fiemap.c` now runs in `test-enospc.sh` beside the seek,
dedup and fallocate exercisers. The gate pins the count at eleven rather
than accepting a non-zero one, because a volume that refuses FIEMAP and
FIFREEZE answers one check and zero failures, the assertion that the
file is really sparse running before the call it controls, so the failure
count alone cannot tell an answer from a refusal. 0.9.38 is `->fiemap`
and `->freeze_fs`/`->unfreeze_fs`, both measured together at 11 checks
and 0 failures on a live mount, with `filefrag -v` reading the same map
the port reports. The freeze vops were withdrawn on the day they were
first driven and restored the same day, because the wedge that condemned
them was the test's: it blocked in a write on the frozen filesystem from
the process that had to thaw it, and could never reach its own thaw.
0.9.37 is the
instrument for the operation 0.9.36
fixed: the exerciser whose 12-checks figure both this tree and the
readiness audit published lived outside the repository, so the number
could not be reproduced from it. It is `test/hammer2-fallocate.c` now,
run by `test-enospc.sh`, and it reports the same 12 checks and 0 failures
on the debug kernel with the btrfs control beside it at 12 and 0. 0.9.36 is
the `->fallocate` operation the audit lists
as ordered next step 1, whose punch zeroed nothing: the range of each folio
was computed with `offset_in_folio()`, a mask and not a subtraction, so a
range ending at a folio's end wrapped to zero and the zeroing call was
skipped. It is fixed in `hammer2_vnops.c` and the exerciser passes 12
checks with the btrfs control passing beside it. 0.9.35 is the sibling the
first fix's sweep turned
up: the chain reparent took a reptrack spin and never released it,
staged as an upstream patch and never applied here, now fixed and marked
under the same rule. 0.9.34 fixes the freemap recovery dereferencing a
chain the lookup had just returned null, on the path every mount's
recovery scan takes, and applied it here rather than waiting on the
upstream patch that had been staged for it. 0.9.33 is a gate whose
checked population was
narrower than the rule its documents state: `test-inventory.sh` read
`doc/upstream/*.patch` while the provenance obligation is written over
every staged file, so a report with no such entry went unchecked, and it
covers all of them now. 0.9.32 is the first fleet run on the sanitizer
kernel, which asked about memory where every instrument here had asked
about order and leaks, and answered in its first hour: two defects of
the carried core that all four trees still hold, and a deadlock in this
port's sync loop that twenty-odd fills on the debug kernel had missed.
0.9.31 is the sweep by last-edit date over the
four documents no gate reads for state, which found the architecture
document describing a lock and a mount three weeks gone. 0.9.30 repeats
the latency reading on rc4 and finds every median within a tenth of
rc1's. 0.9.29 advances the kernel of record from 7.3-rc1
to 7.3-rc4, the pin being the newest candidate of the line until the
release, with both fleet gates run on it for the first time and the
checker found to be the same file at both tags. 0.9.28 measures what
one operation costs, which no
milestone's exit criteria had ever asked for: random 4 KiB reads and
write-then-`fsync` on this port and on ext4 and btrfs in the same guest,
where reads are 2 to 4 times btrfs's at the median and a durable write
commits in 384 us against ext4's 7119, checked rather than published
because the port's `fsync` then, like DragonFly's own, issued no device
cache flush and left the file unreachable from the volume header until
the next sync; it commits the volume and flushes the device since 1.0.102
(`doc/README.porting.md`, "fsync commits the PFS"). 0.9.27 is
the same class again, found while running
the gates after a build: `kbuild`'s `.o.d` dependency file was named by
neither `.gitignore` nor the four gates excluding build output, and a
`make` below the kernel floor writes it before the version `#error`
stops the compile, so a failed build left a file that failed
`test-provenance.sh`. 0.9.26 closes a class of documentation defect rather
than a code one: four documents sent a reader to `doc/README.roadmap.md`
for the version rows `test-history.sh` checks, a file it stopped reading
when the table moved to `CHANGELOG.md`, and no gate read prose for truth
so nothing noticed. The gate now compares the newest row's version
against every sentence in a current-state document that names one, which
is what found `README.status.md` and this section both still saying 0.9.24
after 0.9.25 landed. 0.9.25 measures deduplication, which was on by
default and asked before every data block was allocated while no run in
this tree had ever written a duplicate block, `throughput.sh` drawing
fresh data every pass so that a run cannot read as a hit;
`test/hammer2-dedup.c` reads the cost off `statfs` and a 4 MiB duplicate
cost 2 blocks against the first copy's 64, with `tmpfs` and `btrfs`
charging it full price as the control. 0.9.24 answers the seek whences
and refreshes the
block count, and corrects two seek expectations the exerciser had taken
from this driver rather than from `lseek(2)`, which `tmpfs` and `btrfs`
showed up by answering them the other way. 0.9.23 shows that the window
0.9.22 closed is real
rather than argued: a count on the write XOP read 14160919 folios changed
under the core on a build with the stable-writes marking removed and 0 on
the build with it, twenty thousand rounds over eight files. It also
measures the io layer's lock, which is the FreeBSD port's arrangement
rather than DragonFly's, at 2.6 percent of acquisitions waiting under four
writers, and records that as a reading rather than changing code three
ports share. 0.9.22 closed one more way a folio could be changed
while the core reads it, found by reading rather than by a failing run.
0.9.21 removed one of the two full-block copies the
write path was making and measures what its safety costs, on the release
kernel and under four writers at once. 0.9.20 closed the closure
verification: the fixed
build copied 1978 store paths and 205871 files with four writers, kept
lockdep enabled from the first mount through garbage collection and
unload, and passed Linux and DragonFly checks. The driver is at 1.0.166
in `CHANGELOG.md`. The shipped module mounts
DragonFly-written media read-write: every write operation is carried
and read back by DragonFly, the crash matrix recovered every cell on
both ports, and the read-write refusal that stood since 0.3 is lifted
on that evidence. HAMMER2's ioctls answer as Linux ioctls, a snapshot
taken here mounts on DragonFly, files on a volume map and execute, and
a kernel has booted with a HAMMER2 root. The half of 0.8 that belongs
to this side is measured: PFS roots made here mount by label on both
sides and DragonFly checks what was written in each, a snapshot taken
here is written into and read apart from its root there, and the same
run holds on a filesystem across two volumes. `README.capabilities.md`
declares what the port provides, each row on a run, and the port depends
on no distribution's model for it. `README.status.md` is the state,
`doc/history/verification-record.md` the measurements behind it; this
section says only where the work stands.

The newest surface is the full volume. A volume filled to its last
block found seven defects the write path on a volume with room never
reached, all fixed: a stranded chain lock that made the following
`sync(2)` trip a circular lock dependency, a chain outliving its PFS
that faulted the unmount, a chain freed with its lock held, a fill
lost nearly whole to a flush with no room because the free-space
reserve every other tree keeps was declared here and never carried, a
mapped write accepted where `write(2)` was refused, a file mapping
that refused every dirty folio to compaction, and a block held in
page-sized folios written back once per folio, each write after the
first taking fresh media the reserve had not counted. The reproducer
is a gate now, `script/test-enospc.sh`; it
found the sixth on its first run under that name by counting a class
of kernel warning its readings had not named, and the seventh once it
read what a sync allocated against what the count promised.

Since then the readings 0.9 asks for have started, on the 4 GiB debug
guest with the module unchanged between them. A million one-line files
went in and were counted on both sides, after a lock inversion against
reclaim and an unbounded dirty set were fixed and a folio refusal near
seven hundred thousand was attributed to the guest's kmemleak rather
than the IO model. A 512 MiB file read back at btrfs's rate and
DragonFly's own once the device mapping was asked for read-ahead, and
its blocks lie contiguous on the media. F6 has its harness and its
first real closure, 1978 store paths and 205871 files, which found
eight defects the million one-line files could not reach, all
fixed; the copy now completes and reads
back beside squashfs and erofs, clean at 4 GiB with lockdep on to
the unload and nothing refused at 2 GiB. 0.7 and 0.8 closed on the
port's own criteria once the milestones stopped naming a consumer's
adapter and installer as theirs.

The first compile of a module against a kernel tree is the maintainer's
authorization, not a contributor's. `src/sys/fs/hammer2/Makefile`
invokes the kernel's build system, so running `make` is that act.

### Next moves

A snapshot pass for one changed file on a million-file tree reads 12.7 s
narrowed on the release build (1.0.71) and 11.3 s on the release build
with TLS (1.0.72), against 32.7 to 33.0 s carried (1.0.60) and above the
thread's 5.12 s cadence. Skipping unchanged subtrees, the second lever,
is designed in `doc/SYNC_DESIGN.md` and built behind the `sync_prune`
module parameter, against a local master and, since 1.0.129, a master
across the link, and since 1.0.158 with every K-th pruned verification
audited by an unpruned round whose difference prints a detection line;
since 1.0.161 a lease replica's pruned verification records its cut,
commits and acknowledges, in the term it pruned in. On the release build
a pruned pass for one changed file reads 11 to 13 ms at 100,000 and
1,000,000 files, and the audit's interval stays 12, read under a load
that rewrites and deletes (1.0.162). On by default on a lease replica
since 1.0.163, off elsewhere.

The work past 1.0 follows the completion plan under "Beyond 1.0", in its
dependency order. P0 to P6 are closed on the Linux reading and P7 at
1.0.84; P7's local half is built and read, item 7 below, and its remote reach is ruled B,
a chain-level protocol designed with P8's at
`doc/CLUSTER_PROTOCOL_DESIGN.md`, whose remote element a slave on
another kernel reads since 1.0.46 and copies from, by its
synchronization pass over the wire, since 1.0.47, over a link that ends
itself on a silent peer since 1.0.48. P7's five criteria read on two
hosts since 1.0.56, the link runs over kernel TLS since 1.0.78 and the pass over it since
1.0.80, the condition ruled on 2026-10-27 (the open decisions below),
and P7 is closed at 1.0.84, its closure mapping those readings to their
runs at the closing tree (the P7 row).

1. P0, the baseline, closed 2026-10-06: the documents naming the version
   agree with the newest row, the gates ran and passed on the tree at
   `9b0bc92`, the two fleet gates included, and provenance is clean.
2. P1, `SEEK_DATA` and `SEEK_HOLE` against the defect upstream disabled
   `FIOSEEKHOLE` for in `0d0182bdb4`, closed 2026-10-06. The window was
   open here, and a file written and not yet synced read as all hole
   until the seek wrote the dirty range back first. Running xfstests
   against the port found four more: `SEEK_HOLE` called a file held in
   the inode a hole, so `cp` wrote zeros, `fallocate` returned EIO on an
   empty file and zeroed data on a written one, and a negative offset
   answered EINVAL. Each has a probe that failed before its fix and
   passes after. `doc/history/verification-record.md` has every reading,
   the race between a writer and the seek included, and xfstests' `seek`
   group passes, 8 of 8. `0d0182bdb4`'s message names two states, the
   dirty one above and a file written back and not yet flushed. The
   second was reached before 1.0.97 with no reading that no flush came
   between: by the seek's own writeback of a dirty file before its scan
   until 1.0.86, as the code reads, and by probes since. From 1.0.97 a
   whole file written back by `sync_file_range()` is asked, and a run on
   a `HAMMER2_LOCKDEBUG` module reads that the file was asked before a
   flush reached it; the seek answers that file correctly on the debug
   and KASAN builds. On a DragonFly 6.4 backport of the four upstream
   commits that bring seek to HAMMER2, 9 of 11 askings before `fsync()`
   read a fresh file as all hole; which of the two states upstream
   fails in is not read.
3. P2, root filesystem and long-run readiness, closed 2026-10-09: every
   item in its row is measured, the two 800-cycle soaks included, on the
   debug and KASAN builds. `script/xfstests.sh` is the instrument for the
   parts the suite covers. P3, cache coherency, closed 2026-10-11 on
   the work queue's exit criteria, after a first closing on its design
   note alone was reopened. The note is
   `doc/CCMS_DESIGN.md`. Its finding is that there is no state machine to
   port, the coherency half having been deleted in `94491fa098` with the
   intent to return it. The note's first version read that deletion as
   the design being unwritten and offered three grant positions for the
   maintainer to choose between; the design document itself, one link
   away in `proposals/hammer2-completion-handoff/SOURCE_REFERENCES.md`,
   specifies the shape in a single sentence: the cache sub-protocol
   "runs under the Quorum protocol." The masters keep the cache state,
   the administrative controller may preemptively downgrade a leaf, and
   the cache layer is a dependency of the quorum (P8) rather than of the
   transport. Two of the three positions the note offered were the
   note's invention and are now recorded as such.

   P3 was reopened on 2026-10-11, having been closed on the design note
   alone, and closed again the same day on the work queue's exit
   criteria: a full state-transition matrix, lockdep-clean, concurrent
   access tests and a provenance record, with the verification plan's
   pre- and postconditions and negative test for every transition.
   `doc/CCMS_TRANSITIONS.md` writes every transition of the carried lock;
   `test-ccms-lock.sh` checks each and the four refused calls against the
   shipped source and races the same functions across eight threads,
   with controls failing against the source broken two ways; and
   `script/ccms-lockdep.sh` runs two kernel threads taking the lock in
   every mode under lockdep, clean on the debug kernel for 142 million
   rounds and on the KASAN kernel for 77 million, its control (an unheld
   spin release, the defect 1.0.6 fixed) reported as a bad unlock
   balance. What P3 does not cover is the coherency half, which no tree
   has written and which runs under the quorum protocol of P8.
4. P4, local synchronization hardening, closed 2026-10-16 on the Linux
   reading, after a reopening the same day. It was first marked closed on
   eight interrupted runs whose fingerprints matched and whose scrap count
   was 0; an independent review then found the pass-end flush gate
   tautological, `hammer2_sync_setflush(chain)` setting ONFLUSH on the root
   immediately before the gate read it, so those runs were symptom evidence
   and not evidence that the gate chose. Two things closed it again. The
   failed-copy stamp: a refused copy's key is retried by the next pass,
   measured by a refused allocation (`H2_FAULT`) that faulted the pre-fix
   module and converged on the fixed one, with the livelock the withheld
   stamp first caused measured and closed in the same change. The gate: it
   is removed, and the flush runs on every pass, since the root's flags
   cannot gate it in either order and an idle pass's flush measures 0.03 ms
   median against a 5.12 s cadence; the upgrade trigger is a `DEFER` in
   the status document's ledger. The replace and destroy arms, which no
   first pass takes and which the closure had read from the code only, are
   driven since by a phase of `cluster-sync.sh` that changes the MASTER
   with the slave's device absent; the first drive found the replace arm
   sizing the slave's chain to its own length and copying that length out
   of a smaller master block, DragonFly's own line, fixed here and staged
   under `doc/upstream/`, with `H2_FAULT2` refusing allocations inside
   those arms. The crash cell's FreeBSD calibration half
   remains COULD-NOT-RUN by detector design and is scope, not evidence.
5. P5, the transport interface and its deterministic loopback, closed
   2026-10-16 on the work queue's seven exit criteria, measured by
   `test-transport.sh` on the host with no kernel in the loop. The
   interface is DragonFly's own: the kernel reads and writes `dmsg`
   frames on one descriptor its userland daemon hands in, and the
   whole of what `kern_dmsg.c` asks of that descriptor is read, write,
   shutdown and release. The Linux decisions, a stream socket rather
   than a pipe and why, are a section of `doc/README.porting.md`. The
   loopback is `test/h2loop.c`, sitting where the daemon sits and
   deciding each frame's fate from a seed, with a trace that replays
   from its first line. No kernel code was written: the frame reader
   stays inside `kern_dmsg.c` and arrives with it in P6, and the
   three shim primitives the intake needs would have had no caller.
6. P6, the message core, closed 2026-10-16 on the work queue's five exit
   criteria, measured by `cluster-dmsg.sh` on the guest with the kernel
   in the loop. DragonFly's `kern_dmsg.c`, `hammer2_iocom.c` and
   `hammer2_msgops.c` are carried whole with `sys/sys/dmsg.h`, behind
   `HAMMER2IOC_RECLUSTER` and the mount's `cluster_fd=`, and the shim
   gained what the core names and had no Linux spelling for: `lockmgr`
   and `lksleep` under their own names, `lwkt_exit`, and `holdfp`,
   `fp_shutdown` and `fdrop` over the socket calls. `test/h2attach.c`
   plays the daemon's end: the kernel initiates `LNK_CONN` and
   advertises one `LNK_SPAN` per PFS, counted against `pfs-list`; a
   malformed frame ends the connection and the log names why; the
   daemon's `DELETE` of the kernel's transactions is answered and the
   same `DELETE` again is not; a second attach replaces the first with
   no thread left; and an unmount under a held, silent daemon completes
   in about eleven seconds by the core's own ten-retry shutdown, against
   under a tenth of a second when the daemon closes first. One line of
   the carried protocol changed, marked in place: a reconnect shuts the
   descriptor it replaces down first, since the first run of that
   criterion sat forever in an uninterruptible sleep inside the ioctl.
   The remote PFS layer above the core is P7.
7. P7, remote synchronization, closed at 1.0.84 (the P7 row): the local
   half is built and read as of 2026-10-19, and the remote reach is ruled at the design note of
   2026-10-18, `doc/SYNC_DESIGN.md`. The note found that the chain-level
   network protocols the design document calls for were never written in
   any tree, the wire protocol defining one HAMMER2 command above the
   block device; that the carried thread synchronizes a live slave from
   a live master with no fork of either; and that a snapshot leaves its
   cluster by taking a new cluster id, so the immutable source the row
   asks for was not reachable by the thread as carried. It lays out where
   a remote master's bytes could come from, what makes a source
   immutable, how a target is forked and replaced, and who authenticates
   the link, with four alternatives and the measurements that would
   decide between them. Reaching another host stopped at that note under
   the plan's rule, since it is a protocol or a mount semantics the
   original never had and a trust boundary no Linux daemon held then.
   The half the note recommended, on local devices and as Dillon's own
   2015 roadmap ordered the work, is the code: the thread's pass takes a
   snapshot of the master element, reached by name through the
   super-root rather than by changing what a shared cluster id means on
   media, reads it through the carried XOPs, verifies against it at the
   root, skips an idle master by its flushed blockset and copied root
   fields, and keeps a snapshot of the slave as the last known-good copy
   across a failed or interrupted pass, a crash and an unmount, written
   to the media before the pass's first write. `script/cluster-sync.sh`
   reads the five criteria as counts; the P7 row below has the runs.
   The note's "What the implementation decided" section records the
   fork-and-swap of a live target as a `DEFER`, there being no reader of
   a slave element's mixed state here. The remote reach was ruled on
   2026-10-19: B, a chain-level protocol in the reserved space, designed
   together with P8's quorum protocol as one wire format, the daemon
   that holds the keys specified first; A would follow the network block
   device only to add work, and C is P16 arriving early. The joint
   note, `doc/CLUSTER_PROTOCOL_DESIGN.md` (2026-10-20), is that design;
   the P8 row below says what it settles and what stops at it. Its
   stages 1 and 2 built the remote reach, and the five criteria read on
   two hosts since 1.0.56 (the P7 row); the pass ran over kernel TLS at 1.0.80, and P7 closed at
   1.0.84 with its closure mapping that reading to its runs. TLS needs only the stage-2 link, and it was moved
   ahead of the lease protocol on 2026-10-27 so that P7's closure does
   not wait on the lease.

## Versioning

Versions are milestones, not calendar releases. A version is claimed when its
exit criteria are met, each verified by the named gate, and recorded in
`../CHANGELOG.md`. Until 1.0 the number says how far along this ladder the
driver is and nothing about stability.

The third number increments when a verified deliverable lands inside the
current milestone: a file imported with its gate, a gate added, a decision
taken and implemented.

Milestones carry the stage names H0 to H7 beside their version numbers. They
come from a port plan written before this repository existed and held outside
it, so they are defined here rather than cited: a name whose definition is one
directory away becomes unreachable the moment the tree is handed to someone
else, and these names are already in the source comments.

| stage | what it produces |
|---|---|
| H0 | archaeology: what the format is, what may be carried, under which license |
| H1 | a read-only driver that builds, loads and mounts DragonFly-written media |
| H2 | the write path, verified against DragonFly |
| H3 | crash recovery |
| H4 | snapshots and checkpoints |
| H5 | PFS as storage domains |
| H6 | hardening at scale |
| H7 | advanced storage: multi-device, replication, remote checkpoints |

H0 finished before the first commit here. What it produced that this tree
carries is the origin table in `README.status.md`, `provenance.csv` and the
vendored-library audit the xxHash header cites in place.

`H2` is two things in this file and in the source. As a stage it is the write
path; in a comment carried from DragonFly it is the filesystem's own
abbreviation. The stage is only ever written beside a version number.

**Current version: 1.0.x.** 0.3 was met in full when its third criterion
closed, 0.4 when its sixth did, 0.5 when the interrupted flush recovered
on both sides at 0.4.19, 0.6 when the crash matrix ran, and 1.0 when its
qualification reading closed at 1.0.0, so the point
releases move with them by the rule `CHANGELOG.md` states; the rows
before each stay where they were, being records, and 0.5 has no rows of
its own because its last criterion and 0.6's gate closed a session
apart. The rows in the table below say what is done inside each
milestone; the numbered criteria under each heading are the contract,
and a milestone is met when all of them are. Past 1.0 the second
number moves only at a milestone in that list: 1.1 is P8's closure,
ruled by the maintainer on 2026-11-03, and every row before it,
P7's closure among them, is a 1.0 point release. No version past 1.1
is defined; the next is set when 1.1 is met.

| version | stage | milestone | state |
|---|---|---|---|
| 0.1 | H1, first slice | Shim and DIO layer type-check | met |
| 0.2 | H1 | Whole core type-checks, ready to build | met |
| 0.3 | H1 | Module builds, loads and unloads | met. Builds, loads, registers and unloads at 7.2.3, at a 7.3 merge-window snapshot and at mainline 7.3.0-rc1; kmemleak reports no unreferenced object across a mount, unmount and unload; the mount path asks the page cache for a 64 KiB folio and refuses by name, with `HAMMER2_FOLIO_CONTROL` driving the refusal; and lockdep, every lock carrying a class and a nesting level since 0.4.3, stays enabled across mount, a 28210-path walk, two thousand reads and unmount |
| 0.4 | H1 | Read-only mount of DragonFly-written media | met. Criterion 1: hash, size, block count, symlink target, mode, link count, owner, group, inode number and statfs compared against what DragonFly reported, hard-link identity included. Criterion 2: the installed DragonFly root read cold, 28209 rows identical between this reader and Kusumi's FreeBSD port. Criterion 3: PFS roots mountable by label, `f7` carrying two. Criterion 4: a corrupted data block refused on read with `EIO` and a corrupted volume header refused at mount, each with `fsck_hammer2`'s verdict recorded first. Criterion 5: clean unmount with kmemleak empty, lockdep enabled throughout since 0.4.3. Criterion 6: `f1`'s tree written by the kernel as `f12`, the two volumes identical down to compression, check method and blockref topology, differing only in two inode numbers where allocation order shows. The read rate was not a criterion and was first measured under 0.9 on 2026-09-06, when the device mapping was found to read nothing ahead; `README.status.md` has the table |
| 0.5 | H2 | Write path, verified on DragonFly | met. Every operation in the list is carried and read back by DragonFly; F4 ran both ways on a volume formatted here; the flush order is taken from the block tracepoints with the header last; 200 mutated images through the mount path with no report; the interrupted flush recovered on both sides, and the freemap replay driven on a header made to lag. The allocation order of a large file was not a criterion and was first read under 0.9 on 2026-09-06 from the image beside DragonFly's own file: contiguous at 8185 of 8191 steps where DragonFly's is scattered, so the writeback order needed nothing |
| 0.6 | H3 | Crash recovery | met. Kill, panic, power and torn header, twice each, on media the FreeBSD port wrote and on media this port wrote: every image mounted and recovered on both ports, every file readable, `fsck_hammer2` clean after each recovery, and each cell's runs in agreement |
| 0.7 | H4 | Snapshots and checkpoints | met at 0.7.49, on 2026-09-06. The ioctl surface is delivered and gated: snapshot create, PFS create, delete, list and lookup, the inode and volume queries, growfs and bulkfree. A snapshot taken here mounts by label on both sides, read-write; a write into it leaves its root unchanged and DragonFly reads the two apart. `README.capabilities.md` declares what the port provides, every row on a recorded run. The milestone was gated on one consumer's adapter until 2026-09-06; the port is independent of any distribution, so that adapter is the consumer's milestone |
| 0.8 | H5 | PFS as storage domains | met at 0.7.50, on 2026-09-06. `script/pfs-domains.sh` creates SYSTEM, STORE and CACHE through the port's own ioctl, mounts each by label here and on DragonFly, and DragonFly checks what was written in each, 21 files per root with 0 mismatches on three runs, a snapshot of one root written into and read apart, and all of it again on a filesystem across two volumes. Which labels a consumer lays down and its installer are the consumer's |
| 0.9 | H6 | Nix-scale hardening | met at 0.9.5, on 2026-09-07. The million-file row has its instrument and its first numbers: a hundred thousand files clean on both sides, and at a million two defects found and fixed, the unbounded dirty set and the reclaim inversion, and one limit measured and attributed: roughly seven hundred thousand one-line files on the 4 GiB debug guest before the write path's order-4 folio grab fails, and a million with no refusal on the same guest with kmemleak off, so the limit is the debug guest's and not the IO model's; and the large-file row: sequential read held to 353 MiB/s by a device mapping with no read-ahead, 602 to 683 with the kernel's read-ahead asked for the BSD cluster hint, all of it on the debug kernel; on the release build of the same kernel 2.8 GiB/s with one reader and 5.3 with the readahead workers of 0.9.19, six times DragonFly's own kernel on the same volume, with the Linux-written file contiguous on the media where DragonFly's is scattered; `doc/history/verification-record.md` has both tables. F6's harness has run a real closure, a KDE desktop of 1978 store paths and 205871 files, and found eight defects in seventeen runs, the fifteenth and eighteenth clean: a lost XOP wakeup, lockdep's eight subclasses against a store path nine deep, a symlink failure returned as a positive number, unmovable symlink folios, a lookup deadlocked against kswapd's eviction, a buffer freed by the cache cleanup under the writeback worker still holding it, and a flush scan resumed on a sibling freed while the callback had the spinlock released, and a directory's entry in the directory's own lockdep class after a remount, an annotation and not a lock; all eight fixed, the depth by a lockdep class per level registered as the tree is walked and the scan by DragonFly's own bookkeeping carried over the vendored tree. The fifteenth run at 4 GiB, lockdep on from the first mount to the unload, put the copy in at 97 s with nothing refused and read it back hashed at 96 s against squashfs's 71 and erofs's 39, every hash and symlink at the source's and DragonFly's checker clean after the collection; the low-memory row is measured at 2 GiB with both page-cache fallbacks in, 1727 blocks assembled and 144 buffered, nothing refused and nothing lost, with the controls that attribute the refusals in `IO_MODEL.md`. The XOP pool stays synchronous: the same copy into ext4 on the same guest took 79 s to the port's 85. Four writers put the same closure in at 64 and 80 s on two runs, ahead of ext4's single writer beside them, and the collection row is measured: 989 of 1978 store paths removed beside a reader, DragonFly counting what stayed. Every row has its number |
| 1.0 | qualification | Flagship qualification | met at 1.0.0, on 2026-10-05. The bar's items are readings this document records above, each on its named instrument: the crash matrix, the million-file tree and the closure, the full-volume gate and the bulkfree reading, the PFS domains run, the throughput reading beside ext4, squashfs and erofs, the reproducible build with its control, and the provenance CSV over every file. Thirteen gates invoked from a `git archive`, ten run and pass, the same three reporting could-not-run for the reasons a tarball has. Nothing is carried on the gates' silence: the syntax and shim controls still fail, and `test-enospc.sh` was the instrument that found seven defects, none of them on a build it had not been run against. The staged filings under `doc/upstream/` are the maintainer's to file, and `README-provenance.md` records where each stands at upstream's head; a filing refused or unanswered meets its criterion, since the finding stays applied here with its provenance beside it |
| 1.1 | H7 | Cluster writes under a lease | not met. P7 closed at 1.0.84, a 1.0 point release; P8's lease note is written and its choices ruled (`doc/LEASE_PROTOCOL_DESIGN.md`), and its stage 3.2, the lease on two masters, began at 1.0.130; a replica records its level in the cluster's rows since 1.0.135, a member commits a granted term before it answers since 1.0.136, and members read each other's records and ask for terms by the lease commands over a key-bound link since 1.0.139, and a member of two masters elects itself holder since 1.0.140 and asks for the term at its read-write mount since 1.0.141, and a member mounted read-only reads the holder's element alone since 1.0.142, and a member admits no second local element since 1.0.143, and each member's own slot runs its sync thread since 1.0.144, and a replica's pass copies the holder's writes since 1.0.145, and a replica runs no live pass since 1.0.146, and a replica commits its own device at its verdict since 1.0.147, and the holder's `fsync` returns once a replica holds its commit since 1.0.149, its hint waking the replica's pass since 1.0.150 |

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

The Linux guest is 0.3's real dependency. Until 2026-09-03 this paragraph
said it does not exist and that 0.3 is therefore blocked. That was a claim
about the maintainer's machine that nothing in this repository rechecks, and
it was wrong: `virsh list --all` on that machine returns sixty guests,
`dragonflybsd642` among them, which is the F2 guest this paragraph correctly
said already exists, and a dozen Linux ones including CachyOS, NixOS,
Fedora, Debian and openSUSE. They are documented in a separate repository,
`virtual-workbench`, which this one had never named.

The row above was one row until 2026-09-03 and it read `CONFIG_PROVE_LOCKING`
as a condition of loading the module. It is not. Loading and unloading are
0.3's two open criteria and a stock kernel runs them; lockdep makes that test
worth more, and its absence makes the test weaker rather than impossible.
Coupling the two is what has had 0.3 recorded as blocked while kernels in the
supported range sat on the same disk.

Criterion 2 was exercised on 2026-09-03, on the `fedora44` guest carrying two
kernels installed for the purpose. At 7.2.3-300.fc45 and again at
7.3.0-0.rc0.260819gbd5f485f3f02: `insmod` returns 0, `/proc/filesystems`
lists `hammer2`, the module's reference count reads 0, `rmmod` returns 0 and
`/sys/module/hammer2` is gone afterwards. The kernel log carries the two
taint lines an unsigned out-of-tree module always produces and nothing else.
What the criterion asks for beyond that, no leaked allocation under kmemleak
and no lockdep report, was unmeasured when this was written because no
kernel measured then carried either option, the Fedora 7.3 build included.
Both are measured now: the kernel of record's tree sets
`CONFIG_DEBUG_KMEMLEAK=y` and `CONFIG_PROVE_LOCKING=y`, and the fleet
scripts print the lockdep state they ran under, `kernel 7.3.0-rc1 lockdep
1` on the four-writer throughput run. The closure and million-file gates
are the ones that read it, and the 0.9 rows below carry their results.

`PROVE_LOCKING` is genuinely absent from stock kernels, which is now measured
rather than supposed. Five configs read straight out of the guest images with
`virt-cat`, no guest booted: Fedora 44 at 7.1.6, Nobara at 7.1.3, Void at
6.18.42, Gentoo at 6.18.41 and the maintainer's own host at 7.1.9. Every one
is `# CONFIG_PROVE_LOCKING is not set`. Four other guests keep `/boot`
somewhere this sweep did not read, which is unread and not absent. So the
lockdep half needs a debug kernel package or a build, and the loading half
needs neither: Nobara at 7.1.3 and Void at 6.18.42 are both inside the range
this module compiles for.

The fleet scripts under `script/` drive a guest, and two of them are gates:
`test-fixtures.sh` and `test-enospc.sh` start a domain, attach an image and
read the result back. `doc/README.testing.md` enumerates them. This
paragraph said no instrument here drives a guest, and that every runtime
criterion from 0.3 on is therefore unverifiable in this repository. It was
written 2026-08-26, when it was true, and the first fleet gate landed
2026-09-04, so the sentence outlived the state it described. What holds is
the shape of the split: two gates, `test-fixtures.sh` and
`test-enospc.sh`, report COULD-NOT-RUN without a guest, every other gate
needs none, and a machine carrying the guests is what turns those two
from a refusal into a verdict. The count is `doc/README.status.md`'s, read
by `test-inventory.sh`, and is not repeated here. Two host gates can still
decline for something other than a guest, each naming what it could not
find: `test-checkpatch.sh` a `checkpatch.pl`, which no headers package
ships, and `test-provenance.sh` an origin clone to re-verify a carry
against.

## Milestones

Each states what a stranger can measure and the gate that measures it. "Gate"
means a script that exits 0 on pass, nonzero on fail, and 2 when it could not
run, which is not a verdict. "Maintainer" is the owner of this repository;
"contributor" is anyone else sending a change.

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
   files arrive with, and the count is in `README.status.md`. Met 2026-08-26:
   eleven, five of them in `hammer2_flush.c` and the rest in the two shim
   files.

Gate: `script/test-syntax.sh`, extended file by file as each lands, and
`script/test-provenance.sh` for criterion 1. The provenance gate fails on a
file with no row and on a row with no file, and re-runs `cmp` for every row
claiming a byte-for-byte carry. Without an origin clone on the machine it
reports COULD-NOT-RUN rather than passing on a table that only agrees with
itself.

Nothing remains. `hammer2_inode.c` is carried, the CSV's carry column
says so, and the check and compression algorithms use the kernel's own
xxHash, LZ4 and zlib, called from the read path.

Depends on nothing. This is desk work against the FreeBSD port's tree, whose
shape `hammer2.h` already follows.

Risk: a carried file will not type-check without a core edit. The edit goes in
the shim if the shim can express it, otherwise in place with an `XXX`, and
criterion 4's count is what keeps that visible. It does not block the
milestone.

### 0.3 Module builds, loads and unloads

1. `make` produces `hammer2.ko` against the pinned kernel's headers with no
   warning in a file under `src/`.
2. `insmod hammer2.ko` succeeds, `/proc/filesystems` lists `hammer2`, and
   `rmmod` leaves no reference, no leaked allocation under `kmemleak`, and no
   lockdep report, in a guest with `CONFIG_PROVE_LOCKING`.
3. The mount path calls `mapping_max_folio_size_supported()`, and a kernel
   that cannot supply a 64 KiB folio is refused by name with the kernel's
   answer in the message. A control exercises the refusal. Whether the
   build-time assert stays as a second guard on `BLK_MAX_BLOCK_SIZE` is
   decided then, and the syntax gate's ceiling control moves or retires with
   it.

Gate: `script/test-fixtures.sh`, which builds the module, starts the guest
and loads it before mounting anything, and exits 2 without a guest. The
folio control is a build flag driven by hand, recorded in
`README.status.md`.

Work: the first `make` (maintainer); the build-and-load gate, written by a
contributor and run by the maintainer, printing each of criterion 2's
observations; the mount-time capability check and its control.

Depends on 0.2 and on a guest with the kernel of record and the debug options.

Risks: the module links but the load oopses in init, which blocks until fixed.
The init path is the shim's, not the core's, so the fault is in fewer
than a thousand lines and the guest console is the instrument. Separately, if
the floor is wrong in the exercised direction, the bump is made at
`KERNEL_REF` in the syntax gate and the `#error` together and the gate
re-run before the floor is quoted again.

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

Gate: `script/test-fixtures.sh`, which builds the module, starts the guest,
attaches every image whose manifest is committed one at a time, mounts
it, compares files, checksums, block counts, ownership and `statfs`
against the manifest, expects the corrupt fixtures to be refused, asserts
that lockdep is still enabled afterwards, and exits 2 without a guest. It
took the tree's own naming rather than the working name
`test-hammer2-linux-ro.sh` recorded here, that name having been chosen
while the gate was expected to live in Saxum.

Met at 0.4.1 by its criteria, on 2026-09-04, with the closing measurement
for each in `README.status.md`: F1 and F2 on every fixture, the DragonFly
guest's installed root walked at 28210 paths, DragonFly's own `stat` and
`statfs` beside the module's, three other readers of the same media
agreeing, and F3 refusing what it should. The one risk this section named
that came true was the second: the inode and dentry lifecycle did not fit
the core's refcounting as first written, and the use after free it caused
is the second defect the status file records finding at the first mount.

### 0.5 Write path, verified on DragonFly

Create, write, truncate, `mkdir`, `unlink`, `rename`, `setattr`,
`fsync` and `sync`, then clean unmount, on a volume this port created. Xattrs
were in this list until 2026-09-05 and are not a HAMMER2 feature: DragonFly's
own driver has no extended attribute operations, and neither BSD port adds
any, NetBSD's `vfs_extattrctl` being the stub every filesystem there
carries; a port cannot verify against DragonFly what DragonFly does not
store. F4 is
the round trip in both directions, and it is the only test that separates the
format from a dialect of it: HAMMER2's default per-blockref check is XXH64, so
a subtly wrong writer reads as corruption on DragonFly rather than as a bug.
The format fuzzing corpus runs against the mount path with
no crash before any writable root is offered. Its seed is not an F3 image:
it is a 64 MiB volume `newfs_hammer2` formats and the write path populates,
because the mutator samples until it hits a byte that is not zero and a
2 GiB fixture is almost entirely zero. The flush path must order its
writes so the root checkpoint becomes durable only after everything it
references, shown by a write trace rather than by reading the source.

Gate: the 0.4 gate extended with F4 and the corpus. Depends on 0.4, a
DragonFly or FreeBSD guest, and the iomap decision below, taken at the start
of the milestone.

The risk that decides the shape of this milestone is that the freemap
allocation path, carried from the core, assumes the BSD buffer cache's write
ordering. The DIO layer's dirty tracking is where the ordering is expressed on
Linux, and the write trace is what shows whether it holds. If the round trip
fails in one direction only, that direction names the defect: DragonFly
refusing ours is a writer bug here, ours refusing DragonFly's is a reader bug
that 0.4 missed and 0.4 reopens.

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

Gate: `script/crash-matrix.sh`, which ran the four cells twice each at 0.6,
the FreeBSD port writing first, and reports a cell green only when its runs
agree. A fifth cell, `sync`, cuts power once the guest reports a task inside
the port's own flush path, so the crash lands during a synchronization flush
rather than between two of them; it is P4's crash-during-sync criterion and
its reading is in `doc/history/verification-record.md`. It ran 2026-09-05
over twenty rows, sixteen from the first full run
and four from a second run of the torn cell alone, with both recoveries
clean on every one; `doc/history/verification-record.md` carries the table, and the torn cell's
verdict from `fsck_hammer2`, which reports a torn header rather than
skipping it as the mounts do, is recorded there as the expected verdict.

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

Until 2026-09-06 this milestone was also gated on an adapter and a
conformance suite belonging to one consumer's storage model. The port
is independent of any distribution: a consumer's adapter over these
ioctls is that consumer's milestone, written against the declaration,
and never a criterion of this tree. Met at 0.7.49.

### 0.8 PFS as storage domains

PFS roots are the port's storage domains: created here through its own
ioctl, each mounting by label as a filesystem of its own on both
sides, each holding what was written in it as DragonFly checks it, and
the same on a filesystem across more than one volume. Which labels a
consumer lays down, and the installer that lays them, are the
consumer's. Gated by `script/pfs-domains.sh`, in both its one-volume
and two-volume forms. Met at 0.7.50.

### 0.9 Nix-scale hardening

F6, a real Nix closure of hundreds of thousands of paths, reads at a measured
cost recorded beside the same read on squashfs or erofs. Million-file trees,
parallel builds, store garbage collection, snapshots retained under churn, low
memory and near-capacity operation each pass with the number they produced; a
run without a number is not a pass. Whether the XOP pool becomes
workqueue-backed is decided here, on F6's numbers.

Row by row, with the instrument that produced the number:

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

Two services DragonFly's buffer cache gives HAMMER2 for free,
`cluster_readx()`'s read-ahead and `cluster_write()`'s ordered
write-behind, which the core's comment says its allocation depends on,
were measured with `script/throughput.sh` rather than assumed. The
write order needed nothing: the Linux-written file is contiguous at
8185 of 8191 steps where DragonFly's own on the same volume is
scattered. The read rate did: the DIO layer read the device one folio
at a time with nothing ahead of it, 353 MiB/s, and asking the kernel's
read-ahead on the device mapping for the BSD cluster hint took it to
602 to 683, btrfs's rate and DragonFly's on the same guest. Those
numbers were the debug kernel's; on a release build of the same
kernel the port reads at 2.8 GiB/s with one reader and 5.3 with the
readahead workers of 0.9.19 verifying blocks on every CPU, six times
DragonFly's own kernel on the same volume. `doc/history/verification-record.md`
has the tables and the profiles. The write was read then at twice
ext4's and btrfs's; read again on 2026-11-12, their write rates moved
tenfold from run to run, the host's cache, so the instrument supports
no ratio to them (the record, "The write rate re-read").

The rows that need no closure are measured: a million files written
by four writers in 248 s, a tenth of them deleted and rewritten with a
snapshot taken through it, the whole tree deleted, and every state
counted on both sides with both checkers clean. The first run of that
configuration deadlocked in the shim's shared to exclusive upgrade,
which is fixed and recorded in `doc/history/verification-record.md` with the run that
passed after it, three of three in that configuration, and five of
five at twenty thousand files with lockdep alive. The lock order of
the whole million-file churn was read once the guest kernel's chain
table was raised, and was clean.

F6 has run. `script/nix-closure.sh` copies the closure of a store path
the host already holds into the port and reads it cold beside squashfs
and erofs; the first closure, a KDE desktop of 1978 paths, 205871
files and 150219 symlinks, found eight defects in seventeen runs,
none of them reachable by a million one-line files, and the fifteenth
run at 4 GiB reads it back clean with lockdep on to the unload, a
hashed 96 s against squashfs's 71 and erofs's 39.
`doc/history/verification-record.md` has the defects and the table. The XOP pool
decision is taken: the same copy into ext4 on the same guest took
79 s to the port's 85, and the port read back faster, so the pool
stays synchronous and the workqueue-backed pool is not built.

Gate: `script/nix-closure.sh`, run on the fleet, exit 0.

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
`../CHANGELOG.md` entry, and the gates runnable from the tarball. Read
on 2026-09-20 from a `git archive` of `dcf187e`, the kernel of record's
tree named: thirteen gates were invoked, ten ran and passed, and three
reported could-not-run for the reasons a tarball has. The history gate
wants a repository and says so; the two fleet gates want a guest and say
so, and one of them first reported `KDIR` below the floor, which is the
host default and not the tarball's shape, so a consumer names `KDIR`.
The prose gate, which had failed in the earlier read because its
population was the tracked set, reads the tree where there is no
repository since. The earlier read was taken 2026-09-07 against
`b06fe74`, which is hundreds of commits behind. Re-read from a `git archive`
of `5d55c26` on 2026-10-04: thirteen gates invoked, ten ran and passed, and
the same three reported could-not-run for the same three reasons, so the
release shape holds against the tree as it stands rather than against one
hundreds of commits back. Reproducibility read on 2026-09-20 from `a4ae61a`: the module
built twice from `make clean` against the kernel of record's tree
(7.3.0-rc1, an unpacked tarball at `~/kernels/linux-7.3-rc1`, which has
no commit hash of its own) compares byte for byte, the same sha256 both
times, `2f9a567c75ae52d30278830e2cc184c49f8198294f34a9fb26d3b1c5f7f4aa67`
over 8016136 bytes. A hash that repeats proves nothing on its own, a
`make` that did nothing reading the same, so the read carries its control:
a single statement added to `hammer2_vfsops.c` moves the sum to
`62b552f42d22dfb0f0d1633fc017b748872bc9af8c6f2ee54be75af4e3b9a0f5`,
and removing it returns the sum to the first value. A filing that
is refused or unanswered still meets its criterion: the finding stays applied
here with its provenance note and the refusal recorded beside it.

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

## Beyond 1.0

H7 is advanced storage: multi-device, replication, remote checkpoints,
clustering. The three BSD ports dropped the cluster layer
(`hammer2_ccms.c`, `hammer2_iocom.c`, `hammer2_msgops.c`,
`hammer2_synchro.c`) and this port followed them until 0.9.61, which
carried `hammer2_synchro.c`, for the reason the paragraphs below give.
`hammer2_ccms.c` followed at 1.0.6. `hammer2_iocom.c` and
`hammer2_msgops.c` followed at 1.0.33, and P6 closed 2026-10-16. The ports are a reference for how to map
DragonFly onto an OS, not a ceiling on what to carry: the mission is
DragonFly parity and then the original design, and a file is carried or
not on that, not on what the ports chose for their own trees.

Investigated 2026-10-03, and the answer is that this must
not wait on upstream. The forge says the four cluster files have had no
functional commit since 2018 and nothing but whitespace and unused-include
cleanup since; the one cluster commit in 2026 makes an ioctl stop failing on
local mounts. The DESIGN document's own status list says why: the network
message core and network block device are operational while error handling,
the Quorum Protocol and Synchronization are under development, so the
transport exists and the agreement on top of it does not. What a port needs
is `kdmsg`, and read from the forge rather than from this workspace's
depth-1 clone, `sys/kern/kern_dmsg.c` is 2202 lines whose kernel
dependencies are a thread create and exit, a wakeup and an allocator, and
whose transport resolves a descriptor to a socket. The media is untouched by
it, so a port does not diverge: the format already defines a cluster as PFS
roots sharing a `pfs_clid`.

The order changed on 2026-10-03 when the four files' dependency on that
transport was counted rather than assumed. `hammer2_synchro.c`, 1069 lines,
calls no `kdmsg` function at all: it drives the core this port already
carries, `hammer2_chain_*` and `hammer2_inode_*` and the XOP cluster arrays,
over `kprintf`, `KKASSERT`, `tsleep`, `wakeup`, `kmalloc` and `kfree`.
`hammer2_ccms.c`, 311 lines, needs no transport either. It is carried
at 1.0.6, and it is the state record the coherency half was to sit on as
well as the lock the core used before the revamp (19 references in
DragonFly's `hammer2_chain.c` and 18 in `hammer2_inode.c` at
`94491fa098^`). DragonFly took it out of its build in `94491fa098`
("hammer2 - locking revamp", 2015-03-23) and deleted its cache-coherency
half in the same commit (`ccms_domain`, `ccms_lock_get`,
`ccms_rstate_get`), saying it would return with cache coherency. What is
left is a recursive shared/exclusive thread lock with no caller in any
of the four trees, read on 2026-10-06 against the forge and the clone at
`250a8b4`; the header's MESI states survive only as its two lock modes.
Only `hammer2_iocom.c`, which names `kdmsg` on 24 lines and calls 8 of
its functions 14 times, and `hammer2_msgops.c`, which calls
`kdmsg_msg_reply()` twice, gate the message layer (counted 2026-10-11 at
`250a8b4`; an earlier count of 25 and 4 here counted mentions including
type names and was not reproducible). So synchronization, which is what makes a SLAVE converge and is
the first step asked for, is smaller than the transport and nearer to
the capabilities the tables call unavailable.

### The completion plan

On 2026-10-06 the maintainer set the direction past 1.0: finish the
distributed and storage design Matthew Dillon laid out, in the 2011
announcement on `kernel@` and the 2015 design and status mail on `users@`,
then extend it, with the media staying readable by every implementation
that reads it today. HAMMER2's cluster stalled upstream for want of hands
rather than of a design, which is what the paragraphs above found on the
forge. The plan below was written for that direction outside this
repository, from its public documents, and is adopted here with the
corrections listed after it. Its order is by dependency: the distributed
state machine has to be right before storage redundancy can lean on it.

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

| step | work | after | state |
|---|---|---|---|
| P0 | the 1.0 baseline: documents agree with the tree, the gates re-run, provenance clean | none | closed 2026-10-06, "Next moves" above |
| P1 | `SEEK_DATA`/`SEEK_HOLE` against upstream's `0d0182bdb4` | P0 | the unsynced window found open and closed, and a file written back and not yet flushed is asked whole, with a run that reads the file was asked before a flush reached it (1.0.97); mapped writes, block boundaries and a regrown file pass; compression on the enospc gate, and a dirty snapshot, shared blocks and a hard stop in `script/seek-matrix.sh` pass, and so do files held in the inode, negative offsets and a writer racing the seek; xfstests' `seek` group passes, 8 of 8. Closed |
| P2 | root filesystem and long-run readiness: mixed load, small-file rates, mmap and fsync storms, low memory, the root boot, an export through a running nfsd | P1 | small-file create and delete times are measured by `million-tree.sh` (1,000,000 files in 248 s with four writers, whole-tree delete in 41 s); low-memory closure reads at 2, 4 and 8 GiB, a single-purpose root boot and one 128 KiB mapped write are recorded, and `latency.sh` reports per-operation fsync rather than a storm. Mixed concurrent read/write with mmap and fsync storms is measured by `script/storm.sh`, which runs mapped writers, write-then-fsync writers, fdatasync batchers and readers on one set of files at once and checks every cell after a remount with the cache dropped; a 24-cycle run passes with the kernel log clean, and 800-cycle soaks ran clean on both the debug build (2 h 39 min) and the KASAN build (6 h 14 min, `kasan 0 ubsan 0`), each with `fsck_hammer2` clean and the kernel log clean. An export is served by `nfsd` under both export modes, 12 checks 0 failed. A sustained soak is the same load over `H2_STORM_CYCLES` cycles rather than one long cycle, since a cycle is bounded by the volume; the readings are in the verification record. `O_DIRECT` is decided, under "Not on the roadmap" |
| P3 | cache coherency (CCMS): a design note before any code | P2 | closed 2026-10-11 on the work queue's four exit criteria: transitions documented with pre- and postconditions (`doc/CCMS_TRANSITIONS.md`), each checked and the four refused calls refused by `test-ccms-lock.sh`, the same functions raced across eight threads, and lockdep clean on the debug and KASAN kernels by `script/ccms-lockdep.sh`, whose control, an unheld spin release, is reported. A first closing on 2026-10-10 on the note alone did not meet those criteria and was reopened. The note is `doc/CCMS_DESIGN.md`: the MESI state machine the plan asked to port was never written, `ccms_rstate_get()` assigned the requested state to the granted one under `#if 0`, and the front end that calls it, `ccms_lock_get()`, is written but reaches through a `ccms_inode_t` no revision defines and indexes a `data_cst[]` no structure declares, so the block would not compile unguarded. What is reproducible is the four states, the six type flags, the three-way topology/attribute/data split, the front end's lock ordering and its release-and-retry failure contract, and the placements the revision chose (`topo_cst` on the inode, `cst` on the chain core). The remote grant step is not new design after all: the design document puts the cache sub-protocol under the quorum protocol, with the masters keeping cache state and an administrative controller able to downgrade a leaf, and the note's first version, which called the shape open and offered three positions, was corrected on 2026-10-10 against that document. `doc/CCMS_REFERENCE.md` holds the sources and the survey of comparable systems. The thread lock the surviving file holds has no caller in any of the four trees, and 1.0.6 carried it here anyway, so this row said "and is not carried" until 2026-10-10 and no longer does: it builds as `hammer2_ccms.o`, nothing calls it, and the note's alternative A now asks whether it earns the place it has. The correction paragraphs below it still stand: P3 had nothing to carry |
| P4 | local synchronization hardening: thread lifetime, allocation and I/O faults, a crash during a sync, convergence after restart | P3 | closed 2026-10-16 on the Linux reading, item 4 above. Reopened and re-closed the same day: the failed-copy `modify_tid` stamp is withheld for a pass that failed a key and the pass ends after one deferral drain, measured by `H2_FAULT`; the pass-end flush gate is removed and the flush runs every pass, its idle cost measured at 0.03 ms median and its upgrade trigger a `DEFER`. The replace and destroy arms are driven by `cluster-sync.sh`'s phase 2c under `H2_FAULT2`, and the first drive found and fixed a carried over-read in the replace arm, staged under `doc/upstream/`. The crash cell's FreeBSD half is COULD-NOT-RUN by detector design. See `doc/history/verification-record.md`. |
| P5 | a transport interface with a deterministic loopback: delay, loss, duplication, reordering, disconnect, reconnect, a replayable trace | P4 | closed 2026-10-16 on the work queue's seven exit criteria (delay, loss, duplicate, reorder, disconnect, reconnect, reproducible event trace), item 5 above, by `test-transport.sh` over `test/h2loop.c`: each knob read beside a knob-off control that must read zero, and a replay read beside an edited trace that must not reproduce. The kernel intake and the frame reader are P6's, with `kern_dmsg.c`. |
| P6 | the message core behind it: `kern_dmsg.c`, `hammer2_iocom.c`, `hammer2_msgops.c` | P5 | closed 2026-10-16 on the five exit criteria (loopback messages, malformed messages, cancellation, reconnect, socket faults), item 6 above, by `cluster-dmsg.sh` driving `test/h2attach.c` against the mounted volume on the guest: 32 checks, 0 failed on both the KASAN kernel and the lockdep debug kernel, the thirty-second a kmemleak scan before the module unloads, every criterion a count beside a control. The intake is `HAMMER2IOC_RECLUSTER` and `cluster_fd=`, a connected stream socket only. |
| P7 | remote synchronization from an immutable source snapshot into a forked target, replaced only once verified | P6 | closed 2026-11-04 at 1.0.84: the record's entry "P7's closure" maps the five criteria to their local and two-host runs and the pass over kernel TLS to its two-host runs, each read at the closing tree on both `-tls` kernels and each with a control, and the closing re-read found and fixed the slave's blockset slot left stale by the thread's own flush, which made every target after a link's first name an older slave. The local half is built and read, 2026-10-19: the synchronization pass takes a per-pass snapshot of the master element, reads it through the carried XOPs, verifies against it at the root, skips an idle master by its flushed blockset and copied root fields, and keeps a snapshot of the slave as the last known-good copy across a failed or interrupted pass, a crash and an unmount, written to the media before the pass's first write; `script/cluster-sync.sh` reads the five criteria (`initial_convergence`, `incremental_convergence`, `snapshot_source`, `interrupted_resume`, `crash_recovery` under `H2_CRASH=1`) as counts on the 7.3 debug and KASAN kernels, 56 checks each in the default shape, with lockdep, KASAN, UBSAN and kmemleak silent, and `H2_SYNC_SNAPSHOT=0` is its negative control, the live pass that must list no snapshot and write the master's state as it finds it. The design note `doc/SYNC_DESIGN.md` has the findings of 2026-10-18 (one HAMMER2 command on the wire and no chain-level operation, the carried thread live to live, a snapshot's private `pfs_clid`), what the implementation decided, and the fork-and-swap of a live target as a `DEFER`. The remote reach is ruled B, 2026-10-19: a chain-level protocol in the reserved space, designed with P8's quorum protocol as one wire format at `doc/CLUSTER_PROTOCOL_DESIGN.md`; its remote element is built and read in P8's stage 2b, and the pass runs over it since 2026-10-26: `cluster-wire.sh` under `H2_WIRE_PASS=1` reads the slave on one guest copying the master's `CL` on the other through the remote element, the two images equal entry for entry and data block for data block on the host and both clean by `fsck_hammer2`, 31 checks and 0 failed on both 7.3 kernels; three of the five criteria as `cluster-sync.sh` reads them locally are read over the wire since 2026-10-26, the per-pass source snapshot among them, taken by the master at the slave's request (P8's row); the other two are read over the wire since 2026-10-26, `interrupted_resume` as a link cut inside the pass and `crash_recovery` as a power cut of either guest inside it, each verifying after the dials on the slave's kept target, so all five read on two hosts; the reply path's own faults, a feed lost, repeated, reordered, trailing its call's close or delivered on the next call, are read since 2026-10-27 under the sequence checks of P8's stage 2b, each ending the link with its own line and the pass then verifying after the dials. The condition ruled 2026-10-27 (the open decisions below), this link over kernel TLS with a peer admitted by key and the pass read once more over it, holds since 1.0.80 (`wire-run-20261103-111156` and `wire-run-20261103-113404`). The title's forked target is built as a kept target: the slave's snapshot written to the media before the pass's first write and replaced only by a verified pass. The fork-and-swap of a live target stays deferred until a consumer reads a slave element directly, a static mount or a standalone slave mount (`doc/SYNC_DESIGN.md`, "What the implementation decided"), a trigger the lease note re-reads for a promoted replica serving an element written in place (`doc/LEASE_PROTOCOL_DESIGN.md`, section 11) |
| P8 | quorum across masters, and the seven cluster ioctls (`REMOTE_ADD`, `_DEL`, `_REP`, `_SCAN`, `SOCKET_GET`, `_SET`, `RECLUSTER`) | P7 | the local two-master shape measured; a quorum that cannot be met is not. The design note `doc/CLUSTER_PROTOCOL_DESIGN.md` (2026-10-20) is written before any code, joint with P7's remote reach: the wire format in the reserved `dmsg` space (the XOP descriptors as the commands, `DMSG_SPAN_PROTO_2` as the version, both CRCs verified in the kernel on such a connection, a window of sixteen feeds enforced at the client), the remote element as a span-derived slot that registers only with its root chain in hand and whose replies are ordinary chains of a media-less device, a server thread that takes no inode dependency, the client's bound as a module parameter, a read-only mount while the element is read-only, and the quorum protocol as four decisions that change commit semantics or the security model: A, who coordinates prepare and commit, is presented open, since seven audit rounds refuted four shapes of a cross-host commit on the carried core and the note instead lists the eleven constraints that core imposes (the flush propagating `modify_tid` by maximum per host, no undo for a modify or a delete, per-host inode numbers, a frontend inode no commit refreshes, among them) and takes one writer per PFS under a durable lease, replicated by P7's pass, as the stage that builds Dillon's concurrent commit and its durable record, with the detailed protocol designed in its own note over a running stage-2 remote element; B, membership from `copyinfo[]` rows filtered by cluster id, recommended; C, `ENOTCONN` for an uncached read with no quorum reachable, recommended, with the write half and the errno of disagreement deferred to the protocol note under the constraints the note records; D, phase-2 acknowledgment only, with MESI over the wire deferred. The thirteen matrix cells each state the invariant they hold the cluster to and the instrument that reads it; the topology is two guests over a seeded relay. Stages 1 and 2 of its sequence need none of A. Stage 1 is built, 2026-10-20: the kernel verifies both CRCs on a connection whose peer announced `DMSG_SPAN_PROTO_2`, admits and lists that peer's `PROTO_2` spans in a per-device table and closes such a span on any other connection, ends a connection whose peer did not announce `PROTO_2` on a frame in the HM2 space, and otherwise keeps a `PROTO_1` connection as upstream has it; `script/cluster-dmsg.sh` reads it as 55 checks and 0 failed on the 7.3 KASAN and lockdep kernels, a flipped header CRC and a flipped aux CRC each ending the connection with the frame after it unanswered, beside the control built with `HAMMER2_NOCRC`, 54 checks and 0 failed, which must accept both bad frames. Stage 2a is built, 2026-10-20: the kernel's own `LNK_CONN` and spans announce `PROTO_2`, and `hammer2_remote.c`, the port's own file, serves the eight read descriptors of the XOP API to such a peer from a per-device ordered workqueue, the request's inode found by number with no inode dependency taken, the carried storage function run on a handle whose one element is this device's, one reply frame per fed chain under a window of sixteen, and the final error on the transaction's closing feed frame; `cluster-dmsg.sh` reads it as 79 checks and 0 failed on both 7.3 kernels, every reply beside the guest's own `stat`, `sha256sum` or `hammer2 -v show` of the same volume, beside the control built with `HAMMER2_NOCRC` and `HAMMER2_NOWINDOW`, 78 checks and 0 failed, which must deliver a forty-entry directory with no continuation. Stage 2b's link is built, 2026-10-20: the seven ioctls are carried as upstream wrote them, `test/h2service.c` writes one `copyinfo[]` row and hands a connected TCP socket to the kernel, `test/h2loop.c` relays between two guests under its seeded knobs with every decision traced, and `script/cluster-wire.sh` reads two kernels on the wire as 16 checks and 0 failed on the 7.3 KASAN kernel, each span table holding one span per PFS the peer's own utility counts and the `CL` span by the shared cluster id. The remote element's read side is built, 2026-10-20: a `PROTO_2` link is a connection device whose chains are proxies for the peer's, an admitted MASTER span registers the peer's PFS root as an element beside a local one, the remote storage function answers the read descriptors over the wire, and a PFS with a remote element stays read-only; `cluster-wire.sh` with the module built from `608e4b5`'s source (sha256 `d47e9de86433a37e`) reads it as 29 checks and 0 failed on the 7.3 lockdep kernel (`wire-run-20261021-152152` at `97f3df3`), the slave's `CL` refusing to mount alone and then listing the master's 305 files with every sha256 equal to the master's own, warm and after its caches are dropped, in 887 remote XOPs; five controls are driven with the same module, two on the slave's check of what a feed can answer, a data feed moved off its key (`wire-run-20261024-202905` at `1ee005a`, 26 checks and 0 failed) and a lookup answered by a directory entry with no bytes (`-203028`, 29 checks and 0 failed), the latter having faulted the slave before that check existed, and three on how the element ends, a lookup the server refuses (`-203326`, 30 and 0), a reply held past the slave's bound (`-203151`, 29 and 0) and a reply closed without an answer in four shapes (`wire-run-20261021-152315`, `-152437`, `-153331` and `wire-run-20261024-230420`, 30, 30, 22 and 30 checks, 0 failed, the last two read again under the harness at `96e9b80` as `wire-run-20261025-000853` and `-000727`, 22 and 30 checks, 0 failed), the note `doc/CLUSTER_PROTOCOL_DESIGN.md` naming what each reads and, for the six shapes that have one, the module that fails it, four of them earlier modules, one of those rebuilt from its tree, and two built for the control, one passing every end through unchanged and one with a refusal removed. The pass's refusal on a device opened read-only is driven by the wire run, whose slave copies nothing, and the pass itself runs over the wire since 2026-10-26 under `H2_WIRE_PASS=1`, the slave's device left writable and its module loaded with `sync_snapshot=0`: the slave copies the master's 305 files through the remote element in 934 remote XOPs with no refusal and no error, the two images equal entry for entry and data block for data block by `hammer2 -v show` on the host, both clean by `fsck_hammer2`, and `fiemap` of the 512 KiB file then reporting the slave's own address, the local element matched to the remote focus, where the run without the pass reads `unknown_loc`; 31 checks and 0 failed on the lockdep kernel (`wire-run-20261026-015358`) and on the KASAN kernel (`wire-run-20261026-015707`), the harness at `071555d`; the detach from the local device's unmount is driven since 2026-10-26 under `H2_WIRE_LINKDEV=1`, which moves the slave's row and link to a second volume so its `ROOT` and `CL` unmount with the link up, and reads the element detached once by the unmount, the link's two message threads still running, on both 7.3 kernels (a plain wire run reads the detach by the connection's end, and under `H2_WIRE_END=lost` the one by the span's deletion instead, the link's end reaching the element as its span deleted; a span its peer withdraws over a link that stays up takes that path too, driven since 1.0.82 under `H2_WIRE_CUT=withdraw`, whose control, the detach loop removed, leaves the element registered with its span gone until the device dials again), and the refusal of a local snapshot of a remote focus once named beside it became the snapshot the master takes in 1.0.49; a local element holding an older copy of a block is driven since 2026-10-26 under `H2_WIRE_STALE=1`, the slave's device opened read-only again after its pass and the master's 512 KiB file rewritten in its first block, so that `fiemap` on the slave reports that block `unknown_loc` and the other seven at the slave's own addresses, the two images differ by that one data block and the slave reads the master's new digest, 38 checks and 0 failed on both 7.3 kernels; the shape the slave's pass reads is controlled since 2026-10-26 under `H2_WIRE_RETYPE=1`, the relay giving the first directory entry the master feeds to one of the slave's `scanall` requests the type of a data block and signing the frame again, so that the slave refuses the feed, the scan ends `ENOTCONN`, that pass is unverified and a later pass brings the slave level, 34 checks and 0 failed on both 7.3 kernels, and its first run found a defect in the pass, since fixed: a root scan that failed other than by `EAGAIN` left its deferrals on the thread's list, and the next pass's drain allocated an XOP on an inode of the snapshot PFS the failed pass had deleted; P7's `interrupted_resume` reads over the wire since 2026-10-26 under `H2_WIRE_CUT=disconnect`, the relay ending both connections at the close of a `scanall` call inside the pass, so that the slave detaches by the span's deletion, the pass ends unverified with its target kept, every pass in the gap finds no quorum, and after both sides dial again the first pass verifies on that target and the images match, with `H2_WIRE_CUT=control` withholding the dial and the slave left short, 36 and 25 checks and 0 failed on both 7.3 kernels; P7's `crash_recovery` reads over the wire since 2026-10-26 under `H2_WIRE_CUT=slave` and `=master`, the host destroying the slave's or the master's guest once the pass has updated 1000 inodes of 5310, the cut image clean by `fsck_hammer2`, the survivor's keepalive ending the link and the pass after the dials verifying on the slave's kept target with the images equal, 36 and 37 checks and 0 failed on both 7.3 kernels; their runs found three defects in the link's request handling and one in the DIO layer, each fixed, with the run ids in the record's entries; the reply path's own faults read since 2026-10-27 under `H2_WIRE_CUT=loss`, `dup`, `reorder`, `trail` and `late`, the relay faulting the last feed of a `scanall` call inside the pass and the slave ending the link at receipt with the line its sequence check prints, or under `trail` the copy finding its call gone and doing nothing, the pass after the dials verifying with the images equal, 36 checks and 0 failed on both 7.3 kernels, which completes stage 2b; under `HAMMER2_NOCLIENTSEQ` a lost feed and a feed from the previous call each left the slave verified and unequal to its master. The negative controls are run since 2026-10-26: `cluster-wire.sh` runs the five the note names for stage 2's own mechanisms (the client's window count, admission, the read-only mount, the pass's refusal and the snapshot's routing), a sixth for the snapshot command (a `SNAPDEL` naming a snapshot the link never took) and a seventh for the order in which a reconnect reads the peer's `LNK_CONN`, each a scratch build or a harness act that removes one refusal and reads what the refusal stops, one per run, and each reads the opposite of its plain run on both 7.3 kernels; their runs found three defects in the source, each fixed: the callback reading the peer's `LNK_CONN` installed after the reader started, so an announcement already in the socket went unread; the remote element's first HM2 frame sent ahead of the kernel's own `LNK_CONN`, which the peer reads as a `PROTO_1` connection and ends; and a snapshot on a connection device reaching a body that faulted under KASAN, now refused `EOPNOTSUPP`; the run ids are in the record's entry. The keepalive is built, 2026-10-26: a `PROTO_2` link carries a `LNK_PING` transaction every half of `remote_timeout_ms` on a work item of its own, the peer's refusal its answer, and a ping unanswered for the bound ends the link by the reader's own shutdown, never by the teardown, the element then detached by the span's deletion; `test/h2loop.c` drops every frame both ways from the answer to a named lookup on with the sockets open, so nothing is in flight when the frames stop, and `cluster-wire.sh` under `H2_WIRE_SILENCE=1` reads the slave's line once with the peer silent 2047 ms against a 2000 ms bound and the next listing not connected in 10 and 34 ms with no request timed out, 31 checks and 0 failed on both 7.3 kernels (`wire-run-20261026-031847` on the lockdep kernel, `wire-run-20261026-025848` on the KASAN kernel), beside the control built with `HAMMER2_NOKEEPALIVE` under `H2_WIRE_SILENCE=control`, 32 and 0 on both, which sees the silence on neither kernel and reads it only at the next listing's bound, 4121 and 4102 ms, its request ending `ETIMEDOUT`. The master-side snapshot command is built, 2026-10-26: `DMSG_HM2_SNAPSHOT` and `DMSG_HM2_SNAPDEL` past the descriptors carry a name as the request's aux, the master takes a snapshot of the pass's suffix by the body the local pass uses under its mount lock, feeds its root with the transaction id on the closing frame and deletes it on the link's own `SNAPDEL` or at the link's end, and the slave registers the fed root as a PFS of its own by the snapshot's cluster id, so its pass over a remote master reads an immutable source as the local pass does; `cluster-wire.sh` under `H2_WIRE_PASS=1` reads the snapshot taken, verified and deleted, five files written on the master after the first pass on the slave's media by a later pass with the master then passed idle, and neither image holding a snapshot at the end, 34 checks and 0 failed on both 7.3 kernels, the connection device's block count balancing at its free on both; the run ids are in the record's entry. Stage 3.0, the measurement before the lease protocol, is read, 2026-10-27: `cluster-sync.sh` under `H2_PASS_TREE` times one snapshot-form pass for one rewritten file at 32.7 to 33.0 s on a million-file tree and 2.5 to 3.8 s on a tenth of it on the release kernel, against the thread's 5.12 s cadence, three root scans of every inode for that one-file change; narrowed, the same pass reads 12.7 s and 0.90 to 0.95 s (1.0.71), and 11.3 s and 0.82 to 0.83 s on the release build with TLS (1.0.72), still above the cadence at a million files, and the lease note takes the pass's latency as its first question |
| P9 | transaction replay and the reintegration of a stale master | P8 | open |
| P10 | physical copies: read fallback, write replication, rebuild | P9 | open |
| P11 | scrub on a mounted volume, and repair from a verified copy | P10 | open; scrub is `fsck_hammer2` offline today |
| P12 | device add, remove, replace and evacuate | P11 | open |
| P13 | subtree quota enforcement over the accounting the media already keeps | P4 | open |
| P14 | logical encryption, once its interaction with copies and dedup is specified | P10, P13 | open |
| P15 | the fsync shortcut through volume-header auxiliary space, only if the current format still supports it | P2 | design review first |
| P16 | snapshot send and receive, and remote checkpoints | P9, P10 | open |
| P17 | observability and stronger digests, as extensions | P16 | open |
| P18 | erasure coding and failure-domain placement, as extensions | P12, P17 | design review first |
| P19 | an executable model of the cluster state machine and a full fault campaign | P18 | open |
| P20 | production qualification | P19 | open |

`HAMMER2IOC_BULKFREE_ASYNC`, the eighth ioctl absent here, depends on none
of this and can land whenever its cancellation is specified.

Corrections to the plan as it was written, each checked on 2026-10-06:

- **P3 had nothing to carry.** It asked for the MESI state machine in
  `hammer2_ccms.c` to be ported. The file as it stood before `94491fa098`
  has `ccms_lock_get()` resolving its local locks against remote grant
  state through `ccms_rstate_get()`, and that function's body, under
  `#if 0`, is `/* XXX */` and one assignment. The coherency protocol was
  never written; what upstream kept is the thread lock described above.
  So P3 is new design at the boundary the rules above stop at, and P4 no
  longer waits on it. That last clause was wrong and is withdrawn: the
  work queue makes P4 depend on P3, the carried lock still owed its exit
  criteria, and the design document turned out to answer the design
  question this correction thought was open.
- **The lock it described is the other one.** It called the port's lock
  "deliberately not a plain `rw_semaphore`". `hammer2_spin_t` is a
  wrapper around one; the chain and inode locks are the shim's own
  `mtx`, under "Open decisions" below.
- **Its commit form is not this tree's.** It proposed `hammer2:` subjects
  and a labeled body. Subjects here stay sentences, as `CLAUDE.md` says,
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

Each is the maintainer's, and each names what it blocks.

| decision | blocks | where it stands |
|---|---|---|
| the first compile of a module against a kernel tree | 0.3 and everything after | taken: the module has built against the kernel of record since 0.3, and the pre-push hook builds it on every push |
| booting the DragonFly guest for the rest of F2 | 0.4 criteria 3 and 6 | taken: the DragonFly guest boots for every fleet script, and both 0.4 criteria closed on it |
| when P7 closes | P7's row, and whether TLS waits for the lease | ruled 2026-10-27: after the two-host pass runs over kernel TLS with a peer admitted by key, not on P7's five criteria alone, which read locally and on two hosts; TLS needs only the stage-2 link, so P8's TLS stage moves ahead of the lease protocol |
| iomap versus classic address-space operations for file data | 0.5's first commit would otherwise settle it by default | ruled 2026-09-05: classic address-space operations, reversing the iomap ruling of 2026-08-25. iomap exists for filesystems whose file extents map onto device ranges: given that mapping it does the folio handling, direct I/O, `SEEK_HOLE` and `FIEMAP` once, and xfs, the one mainline filesystem above page size, runs on it. Every one of those services assumes the kernel submits the bio to the device itself. HAMMER2 cannot allow that: each data block is checksummed, possibly compressed, possibly deduplicated, and read and written through the module's own DIO cache inside `hammer2_xop_strategy_write()` on one logical block, so `iomap_writepages` would either bypass that cache, splitting reads from writes across two caches, or be wrapped until nothing of it was used. The read path landed as `->read_folio` driving the strategy XOP, and the 0.5 write path landed on the same operations with the file mapping's folio order set to `HAMMER2_PBUFRADIX`, so every folio is a whole logical block, the BSD buffer-cache strategy model the core was written against and the mechanism the DIO layer already uses. `MODULE_LICENSE` stays `Dual BSD/GPL`: the tag exists because the kernel demands it for symbols the port may yet need, BSD is the license, and it must never hinder what can be done with the code or its distribution |
| answering `SEEK_DATA`/`SEEK_HOLE` from the page cache through `mapping_seek_hole_data()` | the module build | taken 2026-11-04 without the symbol, which the kernel of record's `Module.symvers` still lacks (its users, `fs/iomap/seek.c` and `fs/iomap/buffered-io.c`, are built in): the seek reads the dirty and writeback tags with the exported `filemap_get_folios_tag()` and counts a block holding a tagged folio as data, in `hammer2_seek_data_hole()`. From 1.0.2 to then it wrote a dirty range back before scanning the blockref tree (the 1.0.2 row in `CHANGELOG.md`), which started and waited for I/O inside `lseek(2)` |
| a second kernel tier below the kernel of record | testers on longterm distribution kernels cannot try the module | ruled 2026-09-05: the target stays 7.3, and if backward compatibility is ever provided it goes to 6.18 alone, revisited after 1.0.0. Measured that day: the hard floor is 6.15, where the block layer first holds a 64 KiB folio for a block device; 6.18 needs two compat conditionals, the `->create` signature and the inode state accessor, and the port acting as its own device holder; 6.12 is below the block layer's size limit and would need a second DIO layer. Of that range only 6.18 is maintained, to December 2028. `README.status.md` holds the 7.2 build that measured the floor from below. Re-measured 2026-10-17, after 1.0.0, by compiling the module at `32cc081` against a prepared v6.18 tree with `make -k` (`doc/history/compat-6.18-2026-10-17.log`): seven things now, the four `fs_bdev_*` calls of the per-mount device claim, `->update_time`'s signature with its `fs_update_time` enum and `generic_update_time()`'s third argument, `->create` without `excl`, `filemap_alloc_folio()`'s third argument, `kzalloc_obj()` and `kmalloc_obj()`, `inode_state_read_once()`, and the `linux/folio_batch.h` header, which 6.18 keeps inside `pagevec.h`; everything else in the module compiles against 6.18 as it stands, `dir_context.count` included. A tier would therefore be seven guards at the least, since fixing one can surface errors hidden behind it, or a maintained branch, against the ruling of 2026-09-05 that there are no version guards in the tree, and the revisit ends as a design note: the list is what opening the tier would cost, and whether to open it is the maintainer's |
| a workqueue-backed XOP pool against synchronous XOPs | 0.9 | synchronous, the FreeBSD port's choice, kept: the closure copy is 85 s against ext4's 79 on the same guest and the port reads back faster |
| where the fixture scripts and the provenance CSV live | every gate from 0.4 on | confirmed by the maintainer 2026-08-25: this tree, `test/fixtures/`, so the port carries its own evidence when it changes hands. Scripts, manifests and CSV only; images are build output. Moved: the manifests are in `test/fixtures/`, the CSV in `doc/research/`, and the fixture scripts in `script/` |
| a lock primitive of the shim's own against the `rw_semaphore` | 1.0 | closed: the chain and inode locks are DragonFly's `mtx` carried as a primitive of the shim's own, the lock word in DragonFly's layout over an owner and one wait queue, annotated for lockdep; the recursive exclusive hold, the shared re-lock and the shared to exclusive upgrade are what DragonFly does on its own word, and the read of the `rw_semaphore` count layout, its check at module load and the `PREEMPT_RT` build stop are gone with the semaphore. `README.porting.md` has the history. Judged on the reading named for it: the churn of twenty thousand files under a hundred directories with four writers, five of five with lockdep alive to the end and zero warnings, create 12 to 13 s, churn 3 to 4 s, delete 6 to 7 s, both checkers clean each time; the full-volume gate passed on it first |
| the debug guest's lockdep chain table | the lock reading of every tree run past about 300 s | taken: `CONFIG_LOCKDEP_CHAINS_BITS` raised from 16 to 20 on the guest kernel, sixteen times the chain and held-lock slots. The default table filled at 172 s of a million-file run, after which nothing lockdep would have reported was reported; the port makes many distinct chains by design, a class per chain type and key size at up to eight levels, and `hammer2_io_getblk()` releases the hash lock under a buffer lock taken beneath it, which lockdep re-validates on every fetch. The million-file churn then used 78922 chains of 1048576 with lockdep on to the end; `README.testing.md` records the guest kernel's configuration |
| the staged upstream filings | 1.0 | drafted, unfiled. The patches and reports staged in `doc/upstream/`, enumerated by `doc/upstream/README-provenance.md`, which records where each stands at upstream's head and what was searched; the maintainer files them |
| the `cluster_write` module parameter | nothing; it is inert today | taken 2026-10-04: removed. Found 2026-10-02 while accounting for all seventeen parameters, `hammer2_cluster_write` was declared, exported and registered `0644`, so it was settable at runtime, and no code read it. The tree treats a setting accepted whether or not it takes effect as a defect, and this was one. Wiring it would have been wrong rather than deferred: DragonFly's `cluster_write()` asks the buffer layer to write the cluster as well as the buffer, and the port's block layer already merges adjacent dirty folios before the device sees them, measured at 171 KiB average device write for 64 KiB blocks, so there was nothing for the parameter to change. Removal changes the module's parameter list, which is the maintainer's call, and the call was taken: the definition, the registration and the declaration are gone and the list is sixteen, counted from the source's own `module_param_named` lines rather than from `modinfo`, which hides the three behind `#ifdef`. The reading that decided it and the removal are both in `doc/history/verification-record.md` |
| in-tree submission | nothing before 1.0 | deferred past qualification |
| porting the cluster subsystem | Replication, IncrementalReplication and RemoteCheckpoint | Replication has been `limited` since 2026-10-03, at first to devices attached to one host: `hammer2_synchro.c` is carried, its thread starts for a SLAVE or soft PFS, and `script/cluster-sync.sh` measured a SLAVE created after its MASTER's files, then the master removed, rewritten, added to and renamed with both mounted, ending block for block identical to the master, 22 checks 0 failed on the debug kernel and on the KASAN kernel. Getting there found the thread machinery written but never run (a `tsleep` that ignored its channel, a wait no wakeup ended, a join nothing called), the synchronous XOP start waiting on itself with a second cluster element, the thread's copies never written, and with a changed master three more: a folio's writeback ended once per element, a slave never written by the frontend, and a FIFO grown for one element and written past for the other, which the verification record describes. `script/cluster-quorum.sh` added the two-MASTER shape the quorum code decides for, 22 checks 0 failed on both kernels at 0.9.67, where 0.9.66's 20 counted the sums read back rather than comparing them: `pfs_nmasters` 2, a support thread on each master element, a set read back through the quorum after an unmount and a cache drop, every file's sum equal to the one taken before it was written, and both volumes' media identical entry for entry and block for block. Since 1.0.40 the thread's pass reads a snapshot of the master element and keeps a snapshot of the slave as the last known-good copy, `cluster-sync.sh` reading P7's five local criteria as counts (the P7 row above). Since 1.0.47 a slave on another host copies from a remote master through the cluster note's remote element, and IncrementalReplication is `limited` on the 1.0.49 wire pass. Remaining: a quorum that cannot be met, with a master absent; writes through a PFS with a remote master, P8's lease; and RemoteCheckpoint. The link runs over kernel TLS since 1.0.78 and the pass over it since 1.0.80 |

## Not on the roadmap

- Porting the DragonFly kernel, or any part of it beyond what the core needs
  from the shim.
- The cluster layer, before H7. This line was written when the ports'
  deletion of it looked like the answer, and it is wrong. The cluster
  layer is the original design: the design document lists the network
  message core as operational and the quorum protocol, synchronization
  and cache coherency as the clustering core, and the handoff's H2-Linux
  2.x target names multi-master quorum, MESI, master/slave
  synchronization and the remote cluster transport. It is P5 to P9 on the
  roadmap below, and the reason it is not done is that the message core
  under it is not yet carried, not that it is out of scope: P5 closed
  the transport's interface and loopback, and P6 carries the core.
- 32-bit or HIGHMEM kernels. `hammer2_io_data()` hands the core a pointer it
  holds across sleeps, so the folio must be permanently mapped, and a
  `static_assert` refuses that build rather than corrupting quietly.
- Kernels older than the kernel of record. The floor is 7.3 and moves with
  the pin; there is no conditional compilation on the version in the tree.
- Serving `O_DIRECT`. DragonFly's HAMMER2 has no direct path either: its
  `IO_DIRECT` means semi-synchronous, set by the reserve check, and every
  read and write goes through the buffer cache because each block is
  checksummed and possibly compressed on the way. The two systems differ
  in what they do with the OPEN flag, and the difference is stated here
  because the behavior on this port is the opposite of a fallback rather
  than the same thing under another name: a BSD direct open is served
  from the buffer cache, while this port registers no `->direct_IO`, so
  the kernel refuses the open with `EINVAL` at `fs/open.c` before any I/O
  is attempted, and `doc/README.testing.md` records the same of the
  latency instrument, which cannot use it for that reason. Revisited only
  if a mission-profile workload in 1.0 needs it.
- Replacing `hammer2-fuse`. It is an independent Rust reader of the same
  format over libhammer2, which is what makes it useful as a second reader: a
  disagreement between the two is a finding about one of them.
- Converting the carried core to kernel style piecemeal.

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
2026-08-26 and rewritten at `e1df2ed`, 632 lines to 390. The nine milestones
are not written to a uniform depth on purpose: 0.2 through 0.4 can be started
today and carry criteria, gate and risks, while 0.5 through 1.0 are a paragraph
each because detail there would be invention.

What makes it checkable is distributed rather than collected here. Six of the
nine milestones carry a `Gate:` line, and one of those names a gate that exists
today; the rest name what has to be written and what it must exit 2 without.
Every commit hash in the version table is resolved and subject-matched by
`script/test-history.sh`, every `file:line` by `script/test-citations.sh`, and
no two rows may carry the same version. The stage names are defined under
"Versioning" rather than cited, because the plan that defined them is not in
this repository and will not travel with it.

What this file deliberately does not carry: dates promised for anything,
progress bars, effort estimates in time, and any milestone marked done that a
gate cannot show is done. A milestone's state comes from running the gates,
which cost seconds.

## Changing this file

A change to a milestone's criteria is a change to what "done" means. Make it
here, in one commit, with the source that justifies it. A change to a port
decision goes in `README.porting.md` first, and this file follows. Everything
else is `../CONTRIBUTING.md`.

To pick up work: choose a milestone, read its gate, and run the gates before
writing anything. They cost seconds and tell you what is true today. Work that
reaches for a compile is the maintainer's to authorize, and a change that needs
a decision above should say so instead of assuming it.

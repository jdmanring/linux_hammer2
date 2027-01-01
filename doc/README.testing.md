Testing
=======

Every gate is cheap to run, and each is run on its own: there is no
aggregate runner. The lists below are the statement of record; no
count of them is written in this file, because a number beside a list
is a second claim about one population with nothing checking the two
against each other, which this file has already recorded happening
twice.

The tables say what each script is for. What it does step by step, with its
controls and its limits, is in [README.harnesses.md](README.harnesses.md): a
new script gets a row here and its steps there.

| gate | reads | needs |
|---|---|---|
| `test-inventory.sh` | that every list claiming to cover the tree does: `src/`, `test/` and the runner behind each test program, the `DEFER` ledger, the `XXX` table, the operator pages; and that each fleet script counting kernel reports or leaks reads them in the one form that cannot pass on nothing. [In full](README.harnesses.md). | sh, grep, git |
| `test-citations.sh` | every `file:line` in a document's table resolves and the symbol it names is there; a line cited in prose has not moved, gone or been rewritten since the citation was written. [In full](README.harnesses.md). | sh, grep, awk, git with full history |
| `test-history.sh` | every changelog row's commit resolves with a matching subject, no two rows share a version, every commit hash a tracked document names is on HEAD's history, and every document stating the tree's current version names the newest row | git with full history |
| `test-provenance.sh` | every file under `src/` has an origin row, a carried file is re-checked with `cmp`, and `doc/DESIGN.md`'s upstream blocks reassemble to DragonFly's `DESIGN` blob | sh, git |
| `test-absence.sh` | every "X() is not carried" and "->method is not written" claim resolves against `src/` | sh, grep |
| `test-shim.sh` | the shim parses against `test/stub` in both knob positions, with a control that must fail | a C compiler |
| `test-transport.sh` | the cluster transport's loopback, `test/h2loop.c`: each knob (delay, loss, duplicate, reorder, disconnect) moves its own count and no other, reads zero when off, and a recorded trace replays. [In full](README.harnesses.md). | a C compiler and a loopback TCP port |
| `test-ccms-lock.sh` | the CCMS thread lock against the shipped `hammer2_ccms.c`, eight functions extracted by name: every acquire of the CST's spin matched by a release, every transition in `doc/CCMS_TRANSITIONS.md` checked against its stated postcondition, the four refused calls refused, and the same functions raced by eight threads with mutual exclusion asserted throughout | a C compiler, pthreads |
| `test-syntax.sh` | the files it names compile under clang and gcc at the kernel of record, warnings are failures, every `.c` carrying a `HAMMER2_LOCKDEBUG` block compiled with it too and one that gains a block without a check failing, with a control; sparse over the files `hammer2-y` builds and again over those carrying `HAMMER2_LOCKDEBUG` with it defined, failing on an error from any path and on a nonzero exit, with three controls | that kernel's tree, clang and gcc |
| `test-checkpatch.sh` | the style deviation set against `doc/checkpatch-baseline.txt` | `checkpatch.pl` from the kernel of record: found by the same search `test-syntax.sh` uses, `KDIR` first, the baseline's checker by `sha256` winning wherever it sits; only `CHECKPATCH` overrides |
| `test-vectors-contract.sh` | the exit status, output wording and constant spelling of the two vector files a consumer compiles | a C compiler |
| `test-posix.sh` | the gates declaring `#!/bin/sh` parse under dash and busybox ash | dash and busybox |
| `test-doc-prose.sh` | vale over every tracked `.md`; any finding is a failure | vale |
| `test-tools.sh` | every `script/*.py` with a `--selftest` passes it, with the number of them asserted. [In full](README.harnesses.md). | python3 |
| `test-report.sh` | every kernel report under `doc/history/kernel-reports/` is a whole capture and is named by a document. [In full](README.harnesses.md). | sh, grep |
| `test-reverts.sh` | a commit that takes back eight or more lines another recent commit added to `src/` says why in its message. [In full](README.harnesses.md). | sh, grep, git |
| `test-fixtures.sh` | every fixture mounted on a guest, every file compared to its manifest | a guest, the fixture images, `KDIR` matching the guest's kernel |
| `test-enospc.sh` | a volume filled as root and as a user: what it kept, what each writer was told, and what comes back once files are removed; then two PFSs sharing one volume's reserve. [In full](README.harnesses.md). | the same |

Exit 2 from any of them means the instrument could not run, which is
neither pass nor fail and is never recorded as either.

The scripts below need the guest fleet and are not gates. Each builds
the module itself, exits 2 without the fleet, and produces a reading
rather than a verdict; the readings are in
`doc/history/verification-record.md`.

A change to what a harness MEASURES carries the same duty as a change to
what the driver does: the rows describing that harness are reread in the
same commit, because a probe's own defects and a wrong premise about the
filesystem both leave prose that reads as a verdict. Measured 2026-10-13,
when a probe's bracket wait was found to be waiting on a comparison that
could never be true and the phase's premise about which pmp owns the sync
thread was found wrong. By then two live documents carried a cause the
later measurement refuted -- this file's own `cluster-sync.sh` row and
`doc/README.roadmap.md`'s P4 row both said the three failures were "no
pass was in flight when the unmount ran" with the window "the thing to
widen" -- and neither was wrong when written, the probe bug being found
after. Nothing in this tree reads those sentences, so both survived every
gate green. The rows here and in `doc/README.roadmap.md` are the ones that
move with the probe.


| script | does |
|---|---|
| `fuzz-mount.sh` | puts mutated images through the mount path and, with `H2_FUZZ_WRITE=1`, the write path |
| `f4-roundtrip.sh` | writes a tree here, one file of it under zlib, a log saved line by line and a set of programs whose blocks LZ4 tried a second time, and checks it on DragonFly, then the other way; DragonFly also rewrites blocks and parts of blocks across a large file written here, extends it past a hole and cuts a second one inside a block, and both are read here afterwards |
| `cut-flush.sh` | cuts DragonFly off mid-write and mounts the result here |
| `recovery-refuse.sh` | mounts a volume whose freemap is behind its tree and whose recovery cannot finish: the read-write mount and remount refused, the media left alone, the files read through a read-only mount |
| `bulkfree-badmap.sh` | fills 5 GB of an 8 GiB volume so that its freemap has a node block, changes one byte of that block and runs `hammer2 bulkfree` over it, or with `H2_BADMAP=alloc` writes files there. The pass must end and the write must be told, and the volume must unmount; a run that never met the failed lookup fails. It takes a module (`H2_KO`) |
| `refused-writes.sh` | writes that fail part way: a refused allocation, an unreadable block, a full volume or a raced truncation must leave each file as it was or as the answer says. [In full](README.harnesses.md). |
| `rename-cut.sh` | renames new directories into another parent, fsyncs both parents at once and cuts the power: one name for each directory on the media, and each acknowledged one in its new place |
| `flush-disks.sh` | commits to a volume of two disks and reads from each disk's own counters that its write cache was flushed, and from the block layer's trace that the second disk's was flushed before the header |
| `crash-matrix.sh` | runs the crash matrix, a killed writer, a panic, a power cut, a torn header and a power cut inside the port's own flush, against the FreeBSD port and this one |
| `root-boot.sh` | boots a kernel whose root filesystem is a HAMMER2 volume, with the mapping and exec checks that let it be one |
| `pfs-domains.sh` | creates PFS roots here, mounts each by label on both sides, and has DragonFly check what was written in each |
| `million-tree.sh` | writes a million-file tree here and has both sides count it |
| `throughput.sh` | times one large file against ext4 and reads its allocation order from the image beside DragonFly's |
| `storm.sh` | mapped, `fsync` and `fdatasync` writers against readers on one set of files, then a remount with every 4 KiB cell checked against its last write. [In full](README.harnesses.md). |
| `latency.sh` | times random 4 KiB reads, random reads of a whole 64 KiB block with and without a `WILLNEED` before them, each block compared with a sum taken at the fill, write-then-`fsync`, and small-file create, cold `stat` and unlink per operation on this port and on ext4 and btrfs in the same guest, from `test/hammer2-latency.c`, with the file filled with incompressible data and the page cache dropped before the read pass, since a sparse file's holes are read without the device |
| `nix-closure.sh` | copies a real Nix closure in through the port and reads it cold beside squashfs and erofs |
| `nfsd-export.sh` | a volume exported by a running `nfsd` and used through the export, the one path to the file-handle code that no system call takes. [In full](README.harnesses.md). |
| `bulkfree.sh` | writes a set, removes it, and runs the bulkfree scan that frees it |
| `nameless.sh` | files removed while open and then cut off by a power loss: the next bulkfree must find and free them. [In full](README.harnesses.md). |
| `ahead.sh` | that the space the allocator takes ahead of need is given back after a power cut, and that no saved file is lost by it. [In full](README.harnesses.md). |
| `big-folio.sh` | that a file cached in large folios reads and writes as one cached a block at a time. [In full](README.harnesses.md). |
| `compress.sh` | that what the driver compresses reads back as written, by each way it compresses. [In full](README.harnesses.md). |
| `unnamed.sh` | that a sync leaves out the blocks nothing names any more, and only those. [In full](README.harnesses.md). |
| `hpanic-contain.sh` | reads what a device in error keeps off the media |
| `sync-elem-delete.sh` | a cluster's SLAVE deleted by name while its synchronization thread is in a pass. [In full](README.harnesses.md). |
| `bad-copy.sh` | a cluster of one MASTER and one SLAVE where only the SLAVE fails: every call must answer what the MASTER said. [In full](README.harnesses.md). |
| `inode-number.sh` | that a new file never gets the inode number of a file that exists. [In full](README.harnesses.md). |
| `names.sh` | names that share one directory hash, and many files created side by side in one directory. [In full](README.harnesses.md). |
| `commit-group.sh` | what an `fsync(2)` that commits only a part of the tree leaves on the media. `steps` reads a copy of the image after one chosen `fsync`; `load` cuts the power under load; `record` replays every write to each volume header with `dm-log-writes`. [In full](README.harnesses.md). |
| `fault-sweep.sh` | each of seventeen operations with its first disk request failed, then its second, until none is left; the same for the requests of the driver's own workers, for allocations, and for a kill a millisecond later each time. After every round all that was answered for must be there. [In full](README.harnesses.md). |
| `sync-restart-rescan.sh` | that a key the pass kept on the slave is still known after the synchronization thread restarts. [In full](README.harnesses.md). |
| `pfs-create-race.sh` | an unmount aimed inside the create of a PFS that joins a cluster on the device being unmounted. [In full](README.harnesses.md). |
| `capabilities.sh` | every operation a Linux program may ask of a filesystem, about eighty, compared with the answers `doc/README.capabilities.md` gives. [In full](README.harnesses.md). |
| `inode-set-algo.sh` | that a file's check or compression setting is used by the blocks written after it, and that an unknown one is refused. [In full](README.harnesses.md). |
| `growfs.sh` | two mounted volumes grown from 1 GiB to 9 GiB, written past the old size and mounted again. [In full](README.harnesses.md). |
| `ioctl-remote.sh` | the ioctls that write a volume's list of cluster members: 40 cases, among them every refusal the format asks for. [In full](README.harnesses.md). |
| `ioctl-race.sh` | the same ioctls beside each other, a remount and an unmount. [In full](README.harnesses.md). |
| `fsync-errseq.sh` | what `fsync(2)` and `syncfs(2)` tell each open descriptor after the device failed once, with ext4 on the same device as the reference. [In full](README.harnesses.md). |
| `sync-root-entry.sh` | changes to a PFS root made between the two stages of a sync, with a snapshot taken there read for names without inodes. [In full](README.harnesses.md). |
| `sync-writers.sh` | the helpers that write a sync's files: what an answered sync left on the image, and an unmount and three syncs beside held helpers. [In full](README.harnesses.md). |
| `stale-memory.sh` | what the guest's memory held before, looked for in the image after small files were written. Needs a kernel that does not clear memory as it hands it out. [In full](README.harnesses.md). |
| `page-sums.sh` | a volume written with `-o pagesums`: single pages read cold must take 4 KiB from the disk and be right, and a damaged one must be refused. [In full](README.harnesses.md). |
| `save-log.sh` | files saved through the save log while the disk is copied in one instant, which is what a power cut leaves: every copy must have every acknowledged save. Logs with a field changed must be left alone or refused. [In full](README.harnesses.md). |
| `cluster-sync.sh` | the synchronization thread on two volumes of one machine: the first copy, later changes, replaced and deleted files, a crash in the middle of a pass, refused allocations, and the pruned pass with its audit. The two volumes are compared by `fsck_hammer2` at the end. [In full](README.harnesses.md). |
| `cluster-quorum.sh` | a cluster of two MASTERs, where both must agree before a lookup is answered: agreement, disagreement, and one of them gone. [In full](README.harnesses.md). |
| `cluster-dmsg.sh` | the message core inside the kernel against `test/h2attach.c` playing the daemon: the handshake, the refusals, a silent peer, a broken frame. [In full](README.harnesses.md). |
| `cluster-wire.sh` | two machines with a relay between them: the link, the remote read, the pass from another host, kernel TLS, and, under `H2_LEASE=<cell>`, every rule of the lease between two masters. [In full](README.harnesses.md). |
| `cluster-three.sh` | the lease with three masters and more on as many machines: elections, a lost holder, a minority, members that leave, are replaced or come back. [In full](README.harnesses.md). |
| `ccms-lockdep.sh` | the module built with `HAMMER2_CCMS_LOCKTEST=1`, whose two threads take the carried CCMS lock so that lockdep sees it. Nothing else calls that lock. [In full](README.harnesses.md). |
| `analyze.sh` | clang's static analyzer over the port's own files. Its output is a list of candidates to read, not a verdict. [In full](README.harnesses.md). |
| `smatch.sh` | smatch over the module, for what sparse and clang do not read, such as a pointer tested for NULL on one path and used on another. [In full](README.harnesses.md). |
| `cocci.sh` | the kernel's own Coccinelle patches over the module, one at a time. [In full](README.harnesses.md). |
| `dfly-enospc.sh` | fills a volume to capacity on the DragonFly guest under an allocator that refuses on a count, the reproducer behind the staged unmount patch |
| `xfstests.sh` | upstream xfstests on this driver, the tests named on its command line. The clone at `H2_XFSTESTS` is copied and never written to. [In full](README.harnesses.md). |
| `seek-matrix.sh` | `SEEK_DATA` and `SEEK_HOLE` across a snapshot, a deduplicated copy and a hard stop, which a test inside one mounted volume cannot reach. [In full](README.harnesses.md). |
| `make compile_commands.json` | writes the compile database a semantic index needs to read every file of the module. [In full](README.harnesses.md). |
| `sync-alloc-fault.sh` | one refused allocation where a cluster's synchronization thread is created. [In full](README.harnesses.md). |
| `sync-io-fault.sh` | one failed disk request during a synced write, by the kernel's own injector. [In full](README.harnesses.md). |
| `sync-empty-base.sh` | a cluster whose SLAVE is away while the MASTER's syncer flushes, which once wrote an empty block table. [In full](README.harnesses.md). |
| `kmsg-stream.sh` | reads the guest's kernel log as a stream, for a script whose run writes more than the ring holds. Other scripts call it. [In full](README.harnesses.md). |
| `ring-flood.sh` | the control for scripts that count kernel reports in the guest's ring: it overruns the ring, and each script must then answer could-not-read. [In full](README.harnesses.md). |

A build with `HAMMER2_LOCKDEBUG=1` adds the module parameters these
scripts set and read. A row above names one where following the run
needs it. These are the ones no row names; the comment above each in
`hammer2_vfsops.c` is the authority on what it does.

| parameter | driven by | what it does |
|---|---|---|
| `sync_force_rescan` | `cluster-sync.sh`, `H2_FORCE_RESCAN=1` | the next that many passes start as if the rescan set had overflowed, so the pass that compares every inode runs on demand |
| `sync_fail_stamp` | `cluster-sync.sh`, `H2_FAIL_STAMP=1` | the next that many PFS-root stamps of a round that acted on nothing report `EIO`, as a failed stamp would |
| `sync_collapse_parent` | `cluster-sync.sh`, `H2_COLLAPSE=1` or `2`, written late under `H2_COLLAPSE_LATE=1` | collapses the synchronization insert's indirect parent into its own at the insert's second or first release of it, as the flusher can, and clears itself |
| `detach_late` | `cluster-wire.sh`, `H2_WIRE_SNAPHOLD=newkey` | while set, a link's work item leaves a remote slot whose span has gone, as a busy `hammer2_mntlk` does, so the next registration meets the slot |
| `snaps_leave` | the same cell, on the serving side | while set, a link's end forgets the snapshots it took for its peer without deleting them, as a crash does |
| `slot_hold_ms` | `cluster-wire.sh`, `H2_WIRE_SLOTHOLD` | a busy wait between a frontend's read of a remote element's slot and its look at the device, so the end of a link can be aimed between the two |
| `dmsg_abort_hold_ms` | `cluster-wire.sh`, `H2_WIRE_SILENCE=abort` | the next abort of a peer's or this host's HM2 transaction sleeps this long, once, after its state is marked and before its simulated reply is handled, so the call's own time-out writes into the window |
| `rcall_open_hold_ms` | `cluster-wire.sh`, `H2_WIRE_SILENCE=late` | the next request to a peer sleeps this long, once, between its test of the link and the making of its transaction, so the link's threads can go in between |
| `rcall_write_hold_ms` | the same run | the next request to have made a transaction sleeps this long, once, before it writes it, so the device carrying the link can be unmounted in between |
| `send_hold_ms` | `cluster-dmsg.sh` `H2_DMSG_HOLDS=1` | a link's writer sleeps this long before each frame, so an unmount's ten-second bound shuts the socket under one; the unmount must return 0 and not end on `SIGPIPE` as the socket is closed. The control writes without `RWF_NOSIGNAL` |
| `reread_hold_ms` | `cluster-wire.sh`, `H2_LEASE_HEALTHY=shared` | a PFS root read again sleeps this long between its XOP and the root's lock, while two readers list the root |
| `mapped_fail` | `cluster-wire.sh`, `H2_LEASE_HEALTHY=shared` | the first file of the next walk over a replica's mapped files answers the errno written, once |
| `remote_unclosed_max` | `cluster-wire.sh`, `H2_WIRE_UNCLOSED` | how many calls ended here and not by the peer may stand open before the link is ended, 4096 in every build and settable in this one |
| `lease_verified_skew` | `cluster-wire.sh`'s lease cells | a replica's VERIFIED sent with its term (1) or its cut (2) one past what its pass verified, so a run can show the holder credits neither |
| `rload_hold_ms` | `cluster-wire.sh`, `H2_LEASE=replica` | a block that came from a peer waits this many milliseconds before it is loaded, so that two versions of one block are held at once; the cell sets 200, and its lookups start 100 ms after they drop the caches, so that the holder's writes come between a read's block and a lookup's |
| `write_tid_next` | `cluster-three.sh`, `H2_THREE=missed`; `cluster-wire.sh`, `H2_LEASE_DEMOTE=small` | the next file block written goes out at this transaction id, so two holders write one block at one id with different bytes, or a holder writes one below the cut its successor was elected at; clears itself |
| `near_hold_ms` | `names.sh` | a search of the inode index sleeps this long, once, between finding the block it begins at and locking it, so a sync can fold that block into its parent |
| `noname_hold_ms` | `refused-writes.sh` | a refused create sleeps this long, once, with its inode made and its directory locked, so a sync meets an inode without a name |
| `syncq_hold_ms` | `commit-group.sh`, `range`, `append` and `fold` | a sync sleeps this long, once, between a file's writeback and the lock of its inode |
| `synclk_hold_ms` | `commit-group.sh`, `direct` | a sync sleeps this long, once, between the lock of a file's inode and the flush of its chains |
| `write_hold_ms` | the same step | a write sleeps this long, once, past the lock its timestamp takes and ahead of its folio |
| `direct_hold_ms` | the same step; `big-folio.sh` | while set, a block written straight from its file waits this many milliseconds before it goes to the device |
| `place_hold_ms` | `big-folio.sh`, `filled` | a random read sleeps this long, once, after its block was looked for and before its folio is in the cache |
| `iblock_hold_ms` | `commit-group.sh`, `share` | a seek sleeps this long, once, with its file's inode locked and that inode's device block in use |
| `wsize_hold_ms` | `commit-group.sh`, `range`, `under` and `fold`; `refused-writes.sh` | a block's writeback sleeps this long after its folio is marked clean and ahead of the chain that names its place |
| `writers_hold_ms` | `sync-writers.sh` | each helper of a sync sleeps this long with a file in its hands, once for every 32 files it takes |
| `ahead_hold_ms` | `sync-writers.sh` | one write that goes ahead of a commit is kept from the device this long, one at a time |
| `sync_sends` | `sync-writers.sh` | a counter, not a knob: how often a sync sent inodes to the disk ahead of its last step |
| `index_flushes` | `sync-writers.sh` | two counters, not knobs: how often several tasks flushed the index blocks of the volume, and of one directory |
| `lease_p3_hold_ms` | `cluster-wire.sh`, the `promote` cell's `long` arm | while set, an election's rollback sleeps this long after each round that acted |
| `lease_renew_hold_ms` | `cluster-wire.sh`'s lease cells | the replica's next renewal sleeps this long, once, ahead of its message, so the holder's bound can pass |
| `sync_interflush` | `cluster-sync.sh`, `H2_INTERFLUSH` | 1 or 2, spent once: a pass that kept chains runs the flush of a mounted PFS's sync between its scan and its own flush, where an unmount's sync once landed; 2 marks the kept chains ahead of it, which is the control |
| `sync_veto_hook` | `cluster-sync.sh`, `H2_VETO_HOOK` | 1 to 7, spent once: makes one of the conditions true for which a pass must not prune |
| `kdmsg_debug` | by hand, on every build | the level of the cluster link's messages in the kernel log |
| `data_rewrites` | `test-enospc.sh` | a counter, not a knob: the data blocks given a new place |
| `lease_ack_idle_off` | `cluster-wire.sh`'s lease cells | a holder's `fsync` does not credit an unchanged tree, the control of the idle compare |
| `rootsync_syncs`, `rootsync_restarts`, `rootsync_root_restarts`, `rootsync_root_max`, `rootsync_hold_ns`, `rootsync_hold_max_ns` | `sync-root-entry.sh` | counters, not knobs: syncs, stage 1 restarts, the restarts the root caused and the most in one sync, and the hold's total and longest time; the script writes 0 to each before a run |

`test-absence.sh` resolves a claim rather than a citation. Where a document
says a named function is not carried, it asks `src/` whether that function
is defined and fails when it is. It reads `doc/README*.md`,
`doc/ARCHITECTURE.md`, `doc/IO_MODEL.md`, `doc/DESIGN.md` and `README.md`,
and the source. The vocabulary is the origin table's:
carried means imported substantially unchanged, and a function this port
rewrote is rewritten, so a symbol that is present here has not been "not
carried" whatever else is true of it. Its first run found one, in
`hammer2_inode.c`, where `hammer2_igetv()` was called uncarried after this
port rewrote it on `iget5_locked()`. It reads only the claims that name a
symbol, which is a fraction of the class it belongs to, and it says so on
every run rather than leaving the rest to inherit its credibility.

It reads a second claim shape since 2026-09-04: `->method is not written`,
resolved against the operations tables by asking whether that member is
initialized at the start of a line under `src/`. That shape was added
because the first one could not see the defect that kept recurring. Three
documents described `->iterate_shared` as unwritten after it was, and the
README's opening paragraph said the port does not mount anything for four
days after it began mounting. Its first run found `->reconfigure`
described as unwritten while it is wired into `hammer2_fs_context_ops`
and deliberately returns `-EROFS`, which is a stronger statement than the
prose was making.

Only the arrow form is read, a bare method name not being distinguishable
from ordinary prose, and only the present tense. A claim written in the
past with the commit it was true at is a dated observation and cannot go
stale, which is why `doc/history/verification-record.md` records the readdir floor as "was
not written at `1f025fe`". The gate carries a `--selftest` driving six
directions, including that one, on a fixture tree rather than on this
repository's own prose.

`test-shim.sh` compiles `hammer2_os.h` and `hammer2_compat.h` against the
stubs in `test/stub`, in both positions of the `HAMMER2_INVARIANTS` knob,
plus a negative control: the header is broken on a copy and the compile
must fail. Without that control a gate whose healthy signature is silence
cannot be told from a gate that never opened the file.

## The gates run against the built tree

`make` was first run on 2026-09-02. It put thirteen objects and their
`.cmd` files beside the sources, and `test-provenance.sh` and
`test-inventory.sh` went red on the spot: the first asked for an origin row
for each of thirty files kbuild had just written, the second read `XXX` out
of the strings inside `hammer2.o` and asked the status table for a row.
Neither had a bug that could pass something wrong. Both enumerated `src/`
and had never seen anything there that was not source.

`test-checkpatch.sh` and `test-citations.sh` had the same shape without
having tripped. The one that bites latest is the `*.c` glob: kbuild writes
`hammer2.mod.c`, which no build has reached, because modpost stops first.

All four now exclude kbuild's output, and the patterns match `.gitignore`'s.
One suffix was missing from both lists until 2026-09-26: `.o.d`, kbuild's
dependency file. It went unnoticed because every build that reached this
tree had succeeded, and a successful build's `.o.d` files are covered by the
`*.cmd` entries beside them in the reader's eye but not in a matcher. A
`make` against the host's kernel, which the version `#error` stops before
the compile, still writes the `.d` for whichever object it reached, so a
failed build left `src/sys/fs/hammer2/.hammer2_io.o.d` behind and the next
`test-provenance.sh` run failed asking for a row for it. That had been
hand-deleted once as a stray, which treated the symptom. `.o.d` is in
`.gitignore` and in all four exclusion lists now, driven both ways: with the
real artifact present the gate passes, and a planted non-source file in
`src/` still fails it with exit 1.
The permanent guard is not a new gate but an ordering: the pre-push hook
builds the module before it runs any gate, so every gate runs against the
tree a developer actually has. Until 2026-09-03 this paragraph also said that step asserts
the undefined set is exactly the four named in `doc/README.status.md`.
Nothing asserted that. The step read `modinfo` and counted warnings, and a
fifth undefined reference would have been a failed link with no list, which
is a red run but not the one described here.

What it does assert is in `script/build-check.sh`, which is not a gate and
is named `build-check` rather than `test-` for that reason: the build fails,
or the build is not warning-clean, or the build reports success and there is
no `hammer2.ko`. It lives in a script because it has two callers now, the
kernel of record and the floor, and a check copied into a second caller can
rot in one copy while the other stays right. Its three failing directions
were driven on 2026-09-02 and 2026-09-03, by giving `hammer2_io.c` a call to
an undefined function, then an unused static, and by pointing it at a
directory holding no kernel, which is COULD-NOT-RUN and not a pass.

Its warning pattern requires `file:line:column`, because a bare `warning:`
also matches kbuild's banner about the runner's compiler differing from the
kernel's, which is a fact about the machine. That failed the step for two
runs while the build was clean. The pattern is therefore checked against a
line built to match before it is trusted on a log that should have none,
since no warnings and a pattern that stopped matching print the same number.

## One kernel, one tree

The floor and the kernel of record are the same release, 7.4, built on
the maintainer's machine, so the syntax gate and `build-check.sh` against
that tree, both run by the pre-push hook on every push, are the only
builds there are. The hook builds against the tree of the kernel the
guest booted, a `-tls` build today, and also against the plain 7.4
tree, first, when that is a different tree: a module built only on a
`-tls` tree called into the handshake upcall where the plain kernels,
built without it, cannot link it, and the push that carried it was
green. Hosted CI builds nothing: the runner has neither that
tree nor headers at the floor, and fetching and building a kernel there
only repeated what the push had done. From 2026-09-03 to 2026-09-05 a second CI job fetched a 6.15
tarball, built the kernel and linked the module against it, because the
floor was 6.15 and nothing had ever compiled there. It found two spellings
the floor lacked, then a type rename, then a codec `defconfig` leaves out,
then a config edit `olddefconfig` silently undid, then the `->write_begin`
signature, and the floor moved to 7.3 with the job deleted;
`README.porting.md` has the ruling. What that job taught survives it:
`build-check.sh` takes a `KDIR`, so a build against any tree is one
command, and a build that has never been run against the tree the
`#error` names is an assertion and not a constraint. The constraint is
measured from the other side too: `KDIR` pointed at a mainline 7.2
tree with `H2_KERNEL_REF=7.2` fails 44 of 46 checks, and the errors
under the `#error` are the two facilities the floor exists for;
`README.status.md` quotes them.

Between 2026-08-29 and 2026-09-03 this repository sent twenty-six failed
CI runs, counted by asking the API which step failed in each rather than
by remembering: twenty-one at a module build, three at the repository
gates, and two at the floor job's own assertion that its kernel tree
carries a symbol table. Two of the twenty-six were the gate's fault, a
bare `warning:` matching kbuild's compiler banner; every other one was a
real defect, in the tree or in the workflow being written at the time. So
the gates were right and the volume was a working habit rather than a
defect rate: CI was being used as a compiler, one push per question, and
each answer arrived as a failure notification to the maintainer.

`test-doc-prose.sh` runs vale over every tracked `.md` file with the
styles in `styles/`, which are house YAML rather than a downloaded package
so the gate needs no network and no `vale sync`. It arrived on 2026-08-29
with `doc/research/`, which had been governed in Saxum since 2026-08-25
and was moved here on the rule that a component owns its own development.

Two things about it were wrong until 2026-09-02 and are worth recording,
because both are the shape where a gate prints and still passes. Vale's own
exit status is nonzero for errors only, and every rule in `styles/Hammer2`
is a warning, so the gate printed twelve findings and exited 0 on every run
it ever made. It now counts the findings itself and fails on any of them;
the twelve, eleven British spellings and one wordy phrase, were fixed in
the same change. And CI never installed vale, so the gate reported
COULD-NOT-RUN on every push, which is the same defect the move was meant to
close, one layer out. A third was wrong until 2026-09-04: the population
was `find doc`, which is every document except the four a reader meets
first, so `README.md`, `CONTRIBUTING.md`, `CHANGELOG.md` and the pull
request template were ungoverned. That is the same defect the gate's own
header records about `doc/research/`, applied to the directory that
prompted it rather than to the tree. The README's opening paragraph said
this port does not mount anything for four days after it began mounting,
and when the population widened those four files held seven British
spellings. The population is now `git ls-files`, so a new document is
governed the day it is committed, and the three root files are asserted
by name rather than counted: a population that narrowed back to `doc/`
would still be non-empty and would still pass, which is how this gate
read past the README. CI now installs vale pinned by version and sha256,
for the reason checkpatch is pinned: a different checker reports a
different finding set on unchanged prose. The version of record is 3.18.0.

The gate asserts a non-empty population before it reads anything, so a
`doc/` that has moved fails rather than passing on an empty sweep, and it
carries no negative control of its own because the failing direction was
driven by hand: a one-line document containing a British spelling turns
the run red and its removal turns it green again.

`test-provenance.sh` reads `doc/provenance.csv` and asks three things:
that no file under `src/` lacks a row, that no row names a file that is
gone, and that every row claiming a byte-for-byte carry still IS one. A
fourth needs no clone: `doc/DESIGN.md` carries DragonFly's `DESIGN`
whole, and the gate reassembles its fenced `upstream` blocks and checks
the block count, the line count and the git blob against the pin in
`H2_DOC_CARRIES` (document, blob, lines, blocks; `--doc-carries` runs that
check alone), and that the document states the blob it pins. The block
count is what stops a fence pair planted inside a block from passing a
port sentence off as upstream's. A Markdown fence that opens a line,
behind a blockquote or list marker, and is tagged upstream other than
on the exact opener line (with a trailing space, in another case, behind
a container) fails, and so does a fence whose tag is not a plain word,
since a character reference in a tag renders as the word it encodes; a
fence with another plain tag or none is the port's, and the opener named
in the middle of a sentence is prose. Raw HTML is not read, so a `<pre>`
block given upstream's class is outside the check and is left to review.
Before its first block the document must name the gate once and carry,
with line breaks and tabs read as spaces, the sentence the pin builds:
"`script/test-provenance.sh` reassembles those <n> blocks and checks
their <n> lines against git blob `<hex>`". It is matched as text, so it
counts inside a comment or a code block too, and a non-breaking space in
it does not match. No prose is parsed, so what else the head says, beside
that sentence or after it, is left to review. A note moved between parts, its text unchanged, is
not seen, the notes not being the subject. The pin is the
authority: an edit that merges two parts and lowers the block count in
the same change passes, with the sentence moved to the new count, and is
a change to the gate's pin, read in review like any other change to a
gate.
Only the third asks a question this repository cannot answer alone, and it
is the reason the gate exists: an origin, commit and license claim is the
first thing an upstream reviewer checks and the last thing anyone can
reconstruct afterwards. So it is re-run with `cmp` against the origin
clone rather than read. Where a row claims a carry and no clone is on
the machine, nothing was verified that this tree could not verify about
itself, and the gate exits 2 rather than passing on a table that only
agrees with itself; a table with no such row asks nothing of a clone,
and the summary line counts 0 carries re-verified and 0 unverified. CI
clones the origin at the commit the CSV names so that check runs on
every push.
What it cannot do is in its own header: `derived` and `ours` rows have no
mechanical test, so they are counted in the summary rather than checked.

`test-syntax.sh` compiles `hammer2.h` and `hammer2_io.c` against the real
kernel headers **with two compilers**, clang and gcc, under a W=1-class
warning set. Two compilers because they disagree about what is worth
saying, and a single one is a single opinion: both independently reported
the `LIST_HEAD` and `RB_ROOT` redefinitions, which is what made those
credible rather than stylistic. A warning in a file under `src/` fails the
gate; one in a kernel header does not, since we do not own those and
cannot fix them. gcc is optional and the gate says so when it is absent.
Its header line names WHICH resolution it took - `KDIR`,
`/lib/modules/$(uname -r)/build`, or the nix-store fallback - because a
fallback that has never fired is indistinguishable from one that works.
That is not hypothetical here: `IO_MODEL.md` described the nix branch as
the source of the kernel of record while the `/lib/modules` path was
present on every run, so the document and the script agreed in wording and
disagreed in behavior, and nothing could notice. Point `KDIR` at a path that
does not exist to exercise the fallback: it then resolves nothing and returns
COULD-NOT-RUN naming itself.

It also refuses a kernel that is not the one of record: this tree compiles
against the latest Linux, the pin is `KERNEL_REF` in the script, and a
tree of any other version is COULD-NOT-RUN. `H2_KERNEL_REF` checks another
version deliberately, which is the only way that reads as a pass.
It carries two more controls: a wrong folio call that the
same headers must refuse, and the 64KB ceiling guard, which must fire when
the ceiling is shrunk. Set `KDIR` to test against a tree other than the
running kernel's.

`test-checkpatch.sh` is the odd one: it does not ask for silence, it asks
that the recorded deviation set has not grown. It identifies its checker by
`sha256` against the baseline's second line, and prints where every value
came from, because an ASSERTED version and a DERIVED one used to render
identically: pointed at the v6.15 checker with `CHECKPATCH_REF=v7.2`, it
reported a real style regression, the assertion having laundered a wrong
checker into a verdict about this code. A content mismatch is
COULD-NOT-RUN now whatever names the checker carries. It finds that checker
by the same search `test-syntax.sh` uses when neither `CHECKPATCH` nor
`KDIR` names one, so the unattended run reaches the tree of record wherever
the syntax gate does; before 2026-09-29 it stopped at the host tree and the
store and skipped `$HOME/kernels`, which is where this file says the trees
live, so on that machine the syntax gate passed and this one refused. See
[README.kernel-style.md](README.kernel-style.md) for why this tree is BSD
style on purpose and what that means for mainline. Both of its sorts are
`LC_ALL=C`, because the baseline is compared byte for byte and glibc
collation differs between machines; the first CI run failed with every
count identical and four lines in a different order.

None of the compile gates runs anything. `-fsyntax-only` compiles nothing
and links nothing, which is the honest limit of what can be checked before
a module builds.

The repository gates check the documentation against the tree rather than
the tree against a compiler. `test-inventory.sh` reads the three
hand-maintained lists that claim to cover `src/sys/fs/hammer2/`, reports a
file missing from any of them, and compares the origin table's line count
against the file it names. `test-citations.sh` reads the `file:line` citations that sit in a
`doc/` table row against the line each names, comparing against the source
rather than a stored baseline, and grades each pass by how specific its
anchor is, so a row anchored on a common token is reported as weak rather
than counted with the strong ones. That half checks table rows only, and prints
how many citation-shaped tokens it left alone: 33 on 2026-09-05, of which
31 are in `doc/research/` and name line numbers in DragonFly's own tree,
which this repository cannot resolve. That is why the exclusion exists,
and the count is printed rather than assumed so a prose citation into
`src/` cannot hide in it. The one that was such a citation that day,
line 1664 of `hammer2_inode.c` in `doc/README.status.md`, was read by hand and
landed on the size comparison the sentence described; the status
document has carried no such citation since `ff6a8e6`. This
paragraph's own example was the thirty-third.
The second half reads the prose citations of the port's source, of its
harnesses under `script/` and of its test programs under `test/` in every
tracked `.md` outside the dated records (`doc/history/`, `doc/research/`,
`doc/upstream/` and `CHANGELOG.md`): a bare `:N` as the last named
file's, every number of a list, and a path into another tree, a kernel's
or upstream's, left alone. It fails a cited line past the end of its file,
blank, a closing brace or the close of a comment, a path that is absolute or
holds a `..` component (which it refuses before opening rather than reading
a file the port does not hold; a path beginning with `/` is outside the names
it matches at all, so it is not read), a range ending past the
end, and a bare `.c` or `.h` name, or a `src/sys/` path, that resolves to
no file of the port (a bare `.sh` name is a harness only when `script/`
holds it, and a bare `.c` name is found under `test/` as well; a path
under `script/` or `test/` is read as one under `src/sys/` is), together with any bare `:N` after it. A file name ends
where a word does, so `head.cluster` names nothing. A section whose line
citations were read against one commit is wrapped in the lines
`<!-- citations at HASH -->` and `<!-- citations end -->` and checked
against that commit, as `doc/SYNC_DESIGN.md`'s findings are against
`4659c8b`. A region left open, a fenced block left open, an end with
none open and a line that resembles a marker without being one fail; a
marker in a fenced block, as CommonMark delimits one, opens nothing. Against the documents of `922ffe3` it fails 34 of
387, 32 of them in the two design notes. It checks placement and not meaning: a citation moved onto
other code, or into a comment, still passes. The audit of this half
found such citations in the cluster note after every placement failure
had been cleared, by reading each sentence against its lines; a sentence
whose backticked names appear nowhere in the lines it cites is where that
reading starts.
The same half reads each citation's age, citation by citation and member by member: each number of a list, each end of a range in its own role (a remap by a range's length turns its old end into its new start), and a line cited alone only as a line cited alone (a range collapsed to one of its ends cannot say which, and either guess fails some correct citation). A citation is dated by the commit that wrote it on its line. That is the line's `git blame -M`, followed back while the commit that rewrote the line had cited the same line of the same file on the old line it replaced. A bare `:N` belongs to the file last named above it, as the reader assigns it. One whose line, when written, cited another file, because its file changed around it, is not dated; it is named in a note, unread, until its own line is reworded, and then it dates from the latest commit at which the carry still finds this file cited, since the same test runs at every commit the carry reaches. The old line a new line replaced is the one sharing the largest share of its words outside code spans, the nearer on a tie, and the one in the same place of a hunk that keeps its length when no word is shared, as on a line made only of citations. Words and not numbers pair them, since a uniform renumbering gives every citation its neighbor's old number. So a citation carried through a rewording keeps its age, and remaps are such rewordings: `21e1011` remapped one citation of `hammer2_synchro.c` and carried a stale range of `hammer2_inode.c` on the same line. The cited line is then mapped through `git diff -U0` from that commit to the tree. A move fails with the line it went to, a deletion fails, a line rewritten anywhere but in its own place fails with the region now there, and a line rewritten in place prints a note to read the sentence again. A note never fails, and an edit of the citing line after the rewrite retires it; a failure takes no such edit as a reading. Only a carried citation can retire a note that way, so an incidental rewording of its line silences the note too, and a cited line replaced in its own place by unrelated code shows only as that note. The history reads ignore an external diff tool, textconv drivers, a binary attribute and a diff algorithm an attribute names (from the tree, from the reader's `core.attributesFile` or from `.git/info/attributes`), a configured diff algorithm, the indent heuristic configured off, and a configured `blame.ignoreRevsFile` (cleared by the flag, since an empty `-c` value leaves it in force on git 2.56.0; a configured file that is missing stops blame itself, which the gate reports as could not run), and each reports its exit status, so a failed read fails the gate and does not pass the citation unread. Placed at `8674d73`, before the remap commit, the check fails 21 cited lines: 15 in the cluster note and 6 in `doc/IO_MODEL.md`, on four table rows, three of which the first half reads only as unanchored. All 21 are remapped in the commit that adds the check. The `--selftest` builds a scratch history with a citation for each case, fails each git read in turn through a shim that keeps the output and returns 1, configures an external diff tool and an ignored-revisions file and reads the same counts, configures a missing one, and runs a clone whose blame answers nothing and a shallow one. Thirty-five placed mutations of the check each fail it (`p8-notes/rot-mutations.py`). Five misses are stated rather than closed. A citation a reflow moved onto the next line pairs with that line's own old text and dates from the reflow. A line reworded so far that it shares more words with a neighbor pairs with the neighbor. A range collapsed to one of its ends is not carried. A bare citation whose file changed above it and whose source then moved before its own line was reworded dates from the last commit before the rewording and passes that move. A number that was wrong when it was written passes, since the check sees only what moved after. A shallow clone runs no rot check and exits 2. The runs are kept as `p8-notes/rot-gate-*.out` in the data tree, each with its command, tree and exit status.

A third reading takes the rows that name a function beside a line
(`` `file:N` `symbol()` ``, with any further bare `:N` in the same cell),
the form a checker's candidate table takes: 19 rows citing 23 lines on
2026-11-12, all of them in `doc/history/verification-record.md`. The
cited line has to lie inside the named function, which is found as the
BSD layout puts it: its name at column 0, any indented lines of
arguments, an opening brace at column 0, and from there to the next
closing brace at column 0. So a prototype is not a definition, with its
type on the same line or with the name at column 0, and neither is a
macro invoked at column 0. A row inside a region
pinned by `<!-- citations at HASH -->` is read against that commit's
file and a row outside one against the tree, and a failing row of a
dated record prints its remedy, which is to pin the table to the commit
its run read. A looser pattern counts the rows of that shape, and the
gate fails when the reader took fewer, as it does for a range in the
first cell. The same loop checks the region markers of `doc/history/`,
which the prose half leaves out: a marker naming no hash, a hash that is
no commit, a region opened inside another, an end with none open and a
region left open at the end of the document each fail. Placed against
the record at `d9f4944` the reading fails 13 of the 23 lines
(`p7-notes/two-cell-at-183ee6e-r2.out`). Four misses are stated. A line
that drifted and is still inside its function passes. Where a file
defines one name twice, as under the two arms of a conditional, a line
inside either definition passes. A function whose closing brace is not
at column 0 is read on to the next one that is, so a line of the
function after it passes; a definition with its brace on the name's
line is not found, which fails a correct row. A fenced block is not
followed in a dated record, so a marker shown there as an example must
not start its line.

The dated records are held the other way round, since each says what was
read at a commit. A commit that changes a line of `doc/history/` in
nothing but a line citation fails, and so does a working tree that
does. A citation here is a number after `:`, or after a `.c` or `.h`
name closed by a backtick and a space, with its range or its list, so
a count or a date written in that place is read as one and a change to
it fails the same way. The
lines come from `git log -p -U0` of the directory over the commits after
the floor, and from `git diff` of the working tree. Both read past an
external diff tool, a textconv driver, a binary attribute and a diff
algorithm, whether configured or named by an attribute, and both pin
rename detection on with no rename limit, the indent heuristic on,
unmerged hunks, the `b/` prefix the reader takes a file's name from and
git's own length for the short hashes it prints, so a record renamed
and renumbered in one commit fails under any of those settings. A
setting not pinned is read as configured, a clean filter an attribute
names among them, which changes the working tree's text before `git
diff` reads it. A setting git cannot parse stops each command that
reads it with status 128 whatever is passed after it. The gate first
reads the script three ways, by `git show` at `HEAD`, by `git log -p` of
the last commit to change it and by `git diff` of the working tree
against `HEAD`, and a setting that stops any of them stops the gate
before it reads a citation, the first read to exit 128 being the one
named: `log.diffMerges=false` stops the show, `core.bigFileThreshold`
given no number the show of a packed object and both diffs, so it
stops the show on a tree whose newest copy of the script is packed and
the log on one where that copy is loose, `core.maxTreeDepth=0` stops
the log and `index.threads` given no number the diff. One that stops `git blame` alone (`blame.date` given
no format) stops the rot check. Each is reported as could not run. The
floor is the first commit to name the check's mark in the script, the commit the
check arrived in, and it is not read itself: what that commit did to the
record is stated by its entry there and held by no gate. A commit that
changes the mark's value becomes the floor, and that is the one way past
a renumbering already pushed, since putting the line back in a later
commit is a second change in digits alone and fails beside the first.
A working tree that changes the mark's value has no commit naming it,
so until that change is committed the check reads no commit and no
working tree: a renumbering already in the history since the floor goes
unread with the rest, nothing fails, and the summary says the check is
not committed yet. The selftest holds that on a clone whose history
holds a renumbering.
No gate fails a commit that moves the floor, and nothing in the tree
holds the floor where it is: the mark, the
selftest's copy of it, any record of the floor, the script itself,
`script/pre-push-check.sh` and the CI workflow are all text the commit
that moves it can change. The range read is printed on every run that
reaches the summary, and a floor that moved is seen there or not at all.
A guard outside the tree would hold it: the script as last published,
read from the upstream branch and run against the tree being pushed,
whose floor no new commit can move. It is not built, since it would run
on one machine and not in CI, a push without hooks passes it, and each
deliberate move of the floor fails it once and needs an override at the
push.
The remedy the failure prints, to put the line back, holds for a working
tree or for a commit that can still be amended. A
removed line and an added one of the same hunk are paired when they
differ in nothing else, after every line the hunk carries unchanged on
both sides has been paired with itself: git stops matching a line as
frequent as a blank one when enough changed lines surround it, and
without that step the history to `d9f4944` reads 173 lines in 35
commits (`p7-notes/record-renumber-no-identical-183ee6e-r2.out`). With
it the reading is 130 lines in 16 of the 538 commits that touch the
directory (`H2_RENUMBER_RANGE=d9f4944`, which reads the range it is
given and no working tree;
`p7-notes/record-renumber-gate-183ee6e-r2.out`). The verification
record's entry of 2026-11-12 says which of those were the record
renumbered to follow the tree and what was put back. Five misses are
stated here: a renumbering in a commit that also rewords its line,
one whose old and new lines git puts in different hunks, one made in a
merge, whose diff `git log` does not print (none of the 538 commits is
one), one made in a commit that moves the record out of `doc/history/`
or renames it with too little left alike for git to follow the rename,
and a line cited in any other form. Of the five, the selftest holds the
first (a line reworded with its number is expected not read); the
fourth's two shapes, a move out and a rename with little left alike,
are reproduced outside it (`p7-notes/record-rename-misses.sh`, output
`record-rename-misses.out`, beside a rename the reader follows); and
the second, third and fifth are held by nothing, since git decides
which hunks it prints and no tree has been built where a split hunk is
the reason a renumbering is missed. The commit that adds a file to `doc/history/`
has no removed line for its added ones to pair with, so nothing in it
is read: a new record has no old text to renumber. Its later commits
are read as any other record's, which the selftest holds with a record
added after the floor and renumbered in the commit after. A failed read of the history
fails the gate, a reader that prints no total fails it, a line of git's
output that is no diff line the reader knows fails it, as every line is
with git's color forced on, and a shallow clone reads no commit and says
so. The `--selftest` holds every run that reaches the summaries to the
two counts the exit status is made from, the rows' and the prose's: in
each half the failure lines printed have to equal the failures counted,
so a check that prints a failure and does not add it to its half's
counter fails there. It reaches each of the two exits that read both
counts with one of them zero, so a status that ignores either count
fails it, and a fixture edit that changes nothing stops the build of the
scratch history.
The `--selftest` passes two of 145 placed mutations (the generator
`p7-notes/citations-mutations.py`, run by
`p7-notes/citations-mutations.sh`, output
`p7-notes/r14fix/citations-mutations-20261115-2110.out`;
`citations-mutations.out` is the run before this change, two of 140). An
earlier run, `citations-mutations-name-handling.out`, was taken at a
gate no commit holds and passed one of the two, the removal of
`--no-ext-diff`. The removal of `--no-textconv` failed there on one line,
`a run left 5 temporary file(s) behind`, and on nothing about the flag:
the selftest's check that a run of the gate leaves no temporary file then
counted the shared `/tmp`, where the runner's other seven lanes, each
running a selftest of its own, were writing. The check now counts a
`TMPDIR` of its own, and the same mutation passes, for the reason given
below. The `git show` that run names at line 1864 is at line 1889 of the
gate as it now stands.
Fifty-nine are named, the entries of the generator's `MUTS`, each
turning off one decision of the function rows, the region markers, the
prose reader's placement, fence, name and region rules, the renumber
reader, the listing a name ending in a newline is dropped by, the guard
that compares the listing's records with its lines and the counts its
message prints, the `.md` filter applied after that guard, the one trap
that removes both files a run makes, a pinned row's read of the
revision it names, or an exit. The rest are made by line in the
script's body after the selftest, each class being the lines the
generator selects by text. The set is the one this generator selects: a set selected otherwise reaches
sites this one has none at, so the number counts what this one placed
and is no bound on what a mutation of the script can hide.
Of the eighty-six made by line, twenty-four remove a line adding to
`fail` or `prosefail`, twenty-eight remove a flag of a git read, fifteen
rename a failure the prose reader prints so that nothing reads it, six
remove a count of the rot check, three make a word-boundary test of a
file name false, nine remove a setting `G` pins, and one unreads the test
of the other half's list in `readname`. No gate derives these counts;
they are read from the generator's own name list, and a line added to the
script that the generator selects moves one of them without any check
noticing.
Two mutations the selftest passes, and each is explained by what git
does with the flag removed. The removal of `--no-ext-diff` from the
`git log -p` that reads the history of `doc/history/`
(`flag-no-ext-diff-removed-at-2372`) passes because that form runs no
external diff tool unless `--ext-diff` is given: with `diff.external` set
to a command that prints a marker, `git diff` prints it and prints none
with `--no-ext-diff`, while `git log -p` and `git show` print it only
with `--ext-diff`, on git 2.56.0
(`p7-notes/r14fix/ext-diff-probe-20261115.out`). The same flag removed
from the `git diff` of the working tree
(`flag-no-ext-diff-removed-at-2377`) fails it at 2 lines. The flag on
the `git log` stays, since it states the reading and costs nothing.
The removal of `--no-textconv` from the `git show` that reads one
revision of one file (`flag-no-textconv-removed-at-1889`) passes for
the same kind of reason: git applies no
textconv to that form unless `--textconv` is given, measured on git
2.56.0 with a driver that mangles every file's content (the blob prints
as it is stored, and prints mangled once `--textconv` is added;
`r14fix/textconv-probe-20261115.out`), and
git's own manual says textconv is enabled by default for `git diff` and
`git log` only. The flag stays for the same reason.
Both `safe()` tests ask it of two names, the path and the one git
blame's `previous` line gives. One of the four decisions is driven: the
first test's `previous` half, by the document whose history passes
through a name outside the plain set. Measured by making each decision
dead in turn, the other three leave the selftest green: the first test's
path half and both halves of the second. The other three decide on a
tree no committed fixture builds, and nothing in the selftest says so,
which is why the limit is written here. A guard is not removed for being
undriven, since that is how round 14 let a name reach a shell command. The selftest's own code is in none of them. Its
status is made by one function from the file its checks printed to and
the status they exited with: 0 only with no `FAIL` line and a verdict of
pass last, 2 only for a build that stopped with no `FAIL` line, and 1
otherwise. The selftest reads that function from a table of printed
files, a row for each way its tests can be told apart, and two rows
replace the three-way test inside it with one giving 0 and one giving
no status, so that the `FAIL` line read apart from it and the status
kept to 0, 1 or 2 are each held there too
(`p7-notes/r12fix/controls.out`: each test, read and status changed in a
copy fails the selftest). The one call that hands the function the
checks' real status is held outside the tree: that status differs from
0 only on a run whose checks fail, and a selftest that watched its own
failing run would have to run itself (`build-stops` and
`build-stops-call-given-0`, the same file's last two lines). The prose half's count of citations read is
held as well as its failures. An assertion of the selftest removed
passes it, as removing a test passes any suite run on code that is
right; a fixture is held instead by a change to its input or to the
code it reaches failing it, as the mark fixture's does
(`p7-notes/r10fix/controls.out`). Of the 145 placed mutations, one
hundred and forty-two fail it with exit 1, the one that leaves a fixture
edit changing nothing stops the build with the edit named and exit 2,
and the two it passes each remove a flag guarding a default git has:
`--no-textconv` from the `git show` of one revision of a file, which runs
no textconv driver without `--textconv`, and `--no-ext-diff` from the
`git log -p`, which runs no external diff tool without `--ext-diff`
(git 2.56.0).
Three exits are in no mutation because removing one changes no status:
with no document, no prose citation or no rot check, a later exit
returns the same 2 (`p7-notes/citations-equivalent-exits.py`, output
`citations-equivalent-exits.out`, its first three results; the other
three are controls, each failing). Four tests are in none for the same
reason, each one's mutation printing the same bytes: the line a fence
opened on is read only while the fence is open, and is set on that line
either way; a single number cited as a range end that the start test
skips is matched by the end test after it, and one cited as a range
start that the end test would skip is matched by the start test before
it; and the renumber reader's
`+++ b/` name differs from any `+++` name only on a deleted file, whose
lines pair with nothing (`marker-shown-in-fence-fails`,
`range-end-as-start` and `renumber-header-file-name` in
`p7-notes/r6fix/controls.out`, `pr-hasunit-start-as-end` in
`p7-notes/r7fix/controls.out`; each file's other entries are controls,
each failing).
`test-history.sh` checks that every changelog row's commit hash resolves
with a matching subject, and names any deliverable commit that has no row.
It also reads every 7-to-40-digit hex token in the tracked `.md` and
`doc/*.txt` files, less the two rewrite maps whose left columns are moved
hashes by design, 593 of them commits here on 2026-10-25, and fails on one
not on HEAD's history, since a replay that rewrites messages keeps every
tree and moves every hash: the verification record carried eight hashes of
the 2026-10-03 replay for three weeks, each resolving on the machine that
wrote it and nowhere else, with nothing reading them, and the checkpatch
baseline a ninth. A token that is no commit object here, a count, a
module's sha256 or another repository's head (DragonFly's and Kusumi's are
cited by hash), is left alone. That is the floor, and a fresh clone is its
common case: a clone holds only what HEAD reaches, so there a moved hash
reads as foreign and the check fires only where the old objects still are,
the machine that wrote them, which is where the record is edited. The
control rides the path the cited tokens take on every run: a commit of
HEAD's tree is written into a throwaway object directory and read beside
the repository's objects, its full id and a twelve-digit abbreviation are
written on a line beside a digit-only token, that line is read with the
documents by the one extraction, and its tokens go through the same
classification, membership test and report as theirs, whose output must
hold the control's FAIL line before that line is taken out and the rest
counted; HEAD's own hash must not read as off. A reader over every ref
would pass that control, since the control is on no ref, and a count
rewritten by hand would too, as would a filter keeping the sorted cited
set by position, before the membership test or inside it, which one
control's random id passes or fails in proportion to where it sorts:
that is the control's floor, and the report is asserted to hold one
FAIL per hash off the history, counted through the same membership
test, so a filter inside it shrinks both. Which
files the population holds is asserted rather than controlled: a `.md`,
a `doc/*.txt`, and what the listing holds and it leaves out must be the
two rewrite maps under `doc/history` by name, so the file set narrowed
in the listing's pathspec, inside the extraction or at its call is
outside what the control can see.
It reads one thing no other gate reads: the documents that state which
version the tree is on. A document naming an older one describes the state
before the milestone it sits above, and that had happened four times in two
days (0.2.116, `8d2495a`, 0.2.130, and the roadmap and status openings after
0.9.25), so the newest row's number is now checked against every sentence in
a state document that names one. `CHANGELOG.md` and `doc/history/` are
excluded as measurements of the version they were written at. The check
asserts it found at least one such sentence and carries a control that must
read `0.0.0` out of a planted sentence on every run, since a matcher that
never fires reports clean; both directions were driven on 2026-09-26 by
planting a stale sentence and by breaking the matcher.
`test-inventory.sh` also reads the `DEFER` ledger in
`doc/README.status.md` against `src/` in both directions: a marker with no
row, and a row whose marker the source no longer holds. The second is the
one nothing else would catch, since a deleted marker leaves a row reading
as outstanding work forever. The match is on the marker text verbatim, so
rewording a trigger in one place and not the other is a failure rather
than a drift. Both directions were driven on 2026-08-26 by making each
break in turn.

`test-inventory.sh` has a second population, `test/`, where every file
must either be named by a gate or be listed as staged below. It also
checks two DIFFERENT claims about the gates themselves: that no document
states a wrong COUNT of them, and that the three documents printing
runnable command lists NAME every one. Those are not the same check -
The agent instructions file, since untracked, said "eight" correctly on
2026-08-26 while listing seven, so
the count passed and the list a future reader would run was short by the
newest gate.
What none of them can check is whether a row's CLAIM is true; that takes a
person reading the artifact the row names.

It has a third population, added because the second could not see this
one: the RUNNER behind each runnable file under `test/`. Being named by a
document and being run are two properties, and the second population only
gates the first, which is how three exercisers in three milestones came to
have a reading published with nothing running the file that produced it:
the fallocate one at 0.9.37, the fiemap one at 0.9.39, and
`test/getdents-resume.c` at 0.9.40. Each was found by a hand sweep, so the
class kept recurring; the gate is that sweep. Every `.c` under `test/`
must appear in `script/*.sh` outside a comment, which is where a run, a
compile or a read of it lives. The two files compiled by Saxum through
`LINUX_HAMMER2` are named in the gate and skipped, because neither a
search of this tree nor the gate can see that consumer. The population is
asserted at eight or more, so a sweep that matched almost nothing cannot
report clean, and a planted `.c` with no runner fails it in both
directions.

`test-syntax.sh --selftest` and `test-checkpatch.sh --selftest` check the
two prints that separate a loosened run from a real one: the override
warning and the checker's `sha256` provenance. Both prints were added on
2026-08-26 to fix the class where output nobody reads is trusted, and
neither was read by anything, which is that same defect arriving inside its
own repair. The syntax selftest failed on its first run because the warning
WRAPS and the matcher read one line at a time - a rule about matching
wrapped prose not firing while writing a matcher for wrapped prose.
`test-doc-prose.sh --selftest` is the third, added 2026-10-10, and it
exists because `.vale.ini` had claimed since the corpus widened that "the
gate's selftest asserts a finding survives a fence above it" while the
gate had no selftest at all: a sentence describing a check nobody had
written. It plants a violation in plain prose and another after a fence,
and requires both, so a run that finds nothing is distinguishable from
rules that stopped firing. Probed against its own break: making the
planted prose clean makes the selftest fail, which is the direction that
matters. A vale `BlockIgnores` on blockquote lines was probed first, in
the shape it would be used, and measured to suppress neither the quoted
lines nor prose after them, so it was not adopted. Writing the
selftest also found the gate double-counting: vale's closing line for a
single finding reads "1 warning and 0 suggestions", which the finding
pattern matched too, so one finding was reported as two and the selftest's
own first reading was "2 finding(s)" for one planted violation. Both
counts now drop the summary line by its leading mark; one planted
violation reads one. Captured primary sources under
`doc/research/primary/` are excluded from the population by path: 246
findings when the RFC 8881 and MS-SMB2 captures arrived (since removed), all in the IETF's
and Microsoft's prose, which cannot be edited without falsifying the
evidence it is kept as. CI runs both, and derives which scripts have a `--selftest` rather than
naming them. They re-invoke their own gate with `bash`, never `sh`: the
first version used `sh "$0"`, which works on a machine whose `/bin/sh` is
bash and is a syntax error under dash, so it passed here and failed on the
runner. That is the class of defect a local run cannot reach, and it is
what CI is for.

The syntax selftest's unoverridden direction is exercised only where the
kernel of record is present. Elsewhere it prints a note saying it was not
exercised, rather than failing: on a hosted runner that tree is absent, and
failing there would turn an environment difference into a red gate.

The syntax selftest's third check is a designed guard replacing an
accidental one. The gate reads `VERSION`/`PATCHLEVEL` from a build tree's
own `Makefile`, so `linux-api-headers` cannot satisfy it - and that
immunity was luck of construction, not intent, until the check existed. A
guard nobody designed is a guard nobody maintains. The specimen is a
directory holding nothing but an `include/linux/version.h` claiming 7.2,
which must be COULD-NOT-RUN. Falsified with the plausible improvement a
later maintainer makes, a `version.h` fallback when the `Makefile` is
missing: the gate then accepts the fake and prints `7 check(s), 5 failed
against the kernel of record (7.2)`, charging five failures to this code
on behalf of a kernel that does not exist.

Every gate that uses a toolchain names the one it used, and every gate
that resolves a tree names how it resolved it. The reason is a shape worth
recognizing: where the DEFAULT invocation and a deliberate one answer
different questions, the unattended run and the careful run disagree and
only the careful one is ever right, while both print the same summary. It
was live on 2026-08-26 in the syntax gate, which needed `KDIR` typed to
reach the kernel of record, and in the style gate, which read the host's
build tree while the record's own `checkpatch.pl` sat in the store. It was
live in `test-shim.sh` too, though not in the direction that sentence
guessed. It said a reviewer reaching for clang would get a different
opinion; what happened on 2026-08-26 is that two versions of the same
compiler disagreed. GCC 13 on the runner accepted a `struct file` the
stub tree never declared and GCC 16 here warned about it, so `346dac6`
was green in CI and red on the workstation. The gate names its compiler
in its header line and does not require one, which is the right trade for
a gate whose whole point is needing nothing but `cc`: two opinions are
worth more than one pinned opinion, as long as a disagreement is read as
a finding rather than a flake. It is still true of the vectors
contract.

That sentence opened with a count instead of naming them, and
`script/test-inventory.sh` failed it: a number word immediately before
"gates" is compared against how many gates exist, so a PARTIAL count in
that shape is a finding. The gate was right, and naming them costs
nothing. The first attempt to document this failed the same check again,
because writing the offending phrase in an explanation is still writing
it - the check reads the file, not the intent.

On a hosted runner `test-syntax.sh` is the only gate that declines, because
the kernel of record is the latest release and `ubuntu-latest` ships
headers years behind it. That is recorded as a skip and never as a pass.
Everything else runs there, including the vectors contract's behavioral
half, which had been declining for want of an xxHash to link until
`libxxhash-dev` was added to the runner on 2026-08-26.

`test-posix.sh` parses the gates declaring `#!/bin/sh` with dash and
busybox ash. It exists because every gate here is normally run by bash, so
a bash-only construct in such a script runs forever and breaks the day
something honors the shebang - which happened on 2026-08-26, when both
selftests re-invoked their gate with `sh "$0"` and failed on a runner
whose `/bin/sh` is dash.

It MEASURES its own reach on every run and prints it as observed, rather
than asserting a table. A gate stating its own coverage is a claim nothing
checks, sitting in the one place a reader uses to decide whether a clean
run means anything. The first two versions of this gate carried such a
table, and both were wrong: one named a single construct, the next three,
where there are four. An under-claim is as false as an over-claim and is
re-checked less often.

What it asserts instead are two properties of a working checker, which hold
whatever the reach turns out to be: each shell must reject at least one
probe, or it is inert here and a clean result means nothing; and a plain
POSIX script must be accepted, or the instrument refuses everything and a
clean result is unreachable rather than earned. Falsified both ways -
making every probe inert, and making the plain script unparseable, each
fail naming which property broke. With no shell realized the gate exits 2.

Since 2026-09-05 it also reads the remote blocks the fleet scripts hand to
ssh, which are shell that no gate had ever parsed. Those blocks are passed
as one single-quoted string, so a single quote anywhere inside a block ENDS
that string: everything after it is expanded by the workstation instead of
the guest. A shell parse cannot see that, because the text left behind is
still valid shell, so the gate checks the property the quoting actually
rests on and counts the single quotes in each block, which must be zero. It
parses the blocks as well, and asserts the population, since a pattern that
stopped matching would check nothing and still print a clean count. The
check was written after an `awk '{print $3}'` added to `test-enospc.sh` aborted
a run on the workstation with `$3: unbound variable` before the guest was
reached, and it reads 2 against that block and 0 against the repaired one.

Observed on 2026-08-26: dash rejects process substitution, arrays, the
`function` keyword and here-strings; busybox ash rejects arrays and
here-strings; both accept `[[ ]]`, `declare`, `local`, `+=`, arithmetic,
ANSI-C quoting and brace expansion as ordinary words. So a clean run means
"no bash SYNTAX" and never "no bashisms". The hosted runner reproduced
those figures exactly, on a different distribution.

The shells are found in the nix store, not on PATH. An earlier version of
this section said no POSIX shell existed on the development machine, on
the strength of `command -v`, while both were already installed under
`/nix/store`. On a machine whose software lives in a store, PATH answers
for the current session and not for the machine.

## Run what CI runs, before pushing

CI was being used as a compiler: one push per question, each answer
arriving as a failure notification. Twenty-six such runs between
2026-08-29 and 2026-09-03, and two more on 2026-09-04 when the checkpatch
pin moved and the gate selftests were not run locally, which CI runs as a
step of its own.

`script/pre-push-check.sh` runs every `script/test-*.sh` but the two
that boot a guest (`test-enospc.sh` and `test-fixtures.sh`), then every
`--selftest` a `script/*.sh` carries, a fleet harness's included since
none needs a guest, enumerated by implementation rather than by name the
way CI enumerates them, and on a push it allows its last line says how
many selftests passed.
Install it:

    $ ln -sf ../../script/pre-push-check.sh .git/hooks/pre-push

It is not named `test-*.sh` and does not live among the gates as an equal:
the eighteen are run individually on purpose, and one exit status for
eighteen questions is the thing this repository does not want. `H2_SKIP_PREPUSH=1`
overrides it for a push that is deliberately ahead of a green tree.

It runs what CI runs, and CI's result still has to be read on the forge
after the push: three pushes on 2026-09-04 were red there on one
undefined symbol while every local gate was green, and each got its
changelog row. `gh run list` after a push is part of the push.

It fetches the checker the baseline records and caches it under
`$XDG_CACHE_HOME/linux_hammer2`, keyed by the sha256 the baseline names.
Without that the style gate finds whatever checker the machine has, cannot
attribute a moved deviation set to this code, and reports COULD-NOT-RUN,
which this check would report as a warning: a real style regression would
then pass a push. Both directions were driven before it was committed. On
a clean tree it exits 0; with one category count altered in the baseline
it names the moved line and exits 1.

## Where the images live

Every guest script reads and writes its disk images under
`H2_FIXTURE_DIR`, which defaults to `~/Projects/systems/linux_hammer2-data/fixtures`,
outside the repository and on the workstation's main drive. The
directory held 111 GiB of allocated blocks when it moved, and nearly all
of that is images a script rebuilds on its next run. The ones kept
deliberately are the fixtures whose manifests are committed under
`test/fixtures/`, among them `f5.img`, written by DragonFly, whose
manifest records what DragonFly itself reported and cannot be
regenerated here.
libvirt reads an image from any path the `libvirt-qemu` user can reach,
which here is granted on the home directory by an ACL, so the images do
not have to sit beside the guest's own disk. Until 2026-10-11 the default
was `/mnt/storage/hammer2-fixtures` on the backup drive, chosen without
a decision from the owner, and older entries in the verification record
name that path as it was.

## The variables no other section names

A script reads a setting as `${H2_NAME:-default}`, and the section on
each script names the ones that steer a run. The rest say where an
image goes, how large a volume is, which label it is formatted with and
which tool is run. They are listed here so that a name met in a script
has a page to be found on. The default is the value the variable has
when unset, and `$FIXDIR` stands for `H2_FIXTURE_DIR`.

| script | variable | default | what it sets |
|---|---|---|---|
| `ahead.sh`, `unnamed.sh` | `H2_SIZE` | `2G` | the size of the volume |
| `big-folio.sh` | `H2_FSX` | `~/Projects/forks/xfstests-dev/ltp/fsx` | the fsx binary |
| `big-folio.sh` | `H2_SEEDS` | `1 2 3 4 5 6` | the seeds fsx is run with |
| `bulkfree.sh` | `H2_BF_IMAGE` | `$FIXDIR/bulkfree.img` | the volume's image |
| `bulkfree.sh` | `H2_BF_ROOT` | `ROOT` | the label the volume is formatted with and mounted by, on both guests |
| `capabilities.sh` | `H2_CAPS_MODS` | unset | a directory with `loop.ko` and `overlay.ko` for the guest's kernel; unset leaves three answers void |
| `capabilities.sh` | `H2_CAPS_PRINT` | unset | prints the answers and judges none, for a table being rewritten |
| `ccms-lockdep.sh` | `H2_CCMS_LOCKTEST_SECS` | 60 | seconds between the module's load and the reading of lockdep's report, which is how long the two threads run |
| `cluster-sync.sh` | `H2_NBIG2` | `20000` | the files of phase 4's backlog, written with the slave unmounted |
| `cluster-sync.sh` | `H2_NBIG` | `20000` | the files phase 4 copies into one directory on the master, so that a pass is long enough to interrupt |
| `cluster-sync.sh` | `H2_STOP_DEPTH_MS` | 240000 | milliseconds of wall time the stop under `H2_STOP_DEPTH` waits for its copy depth |
| `cluster-three.sh` | `H2_GUEST_C`, `H2_GUEST_C_SSH` | `artix-s6-h2g`, `root@192.168.122.72` | the third guest; `H2_GUEST_A` and `H2_GUEST_B` default to `artix-s6-h2e` and `artix-s6-h2f` there, and `H2_RELAY_PORT` (4811) is the first of three consecutive ports |
| `cluster-three.sh` | `H2_GUEST_D`, `H2_GUEST_E`, `H2_GUEST_F`, `H2_GUEST_G`, `H2_GUEST_H` | unset | the guests past the third, read by `many` alone; each has an `_SSH` |
| `cluster-three.sh` | `H2_MEMBERS` | `5` | the masters of `many`, 3 to 8, each a guest named by `H2_GUEST_A` to `H2_GUEST_H` and their `_SSH`; the relays take a port for each pair, 28 of eight members |
| `cluster-three.sh` | `H2_THREE_CONTROL` | `0` | `1` runs the control built into `quorum` (an `fsync` that waits for no one) or `client` (the other two stay frozen); refused for the other cells |
| `cluster-three.sh` | `H2_THREE_KO` | unset | a prebuilt `HAMMER2_LOCKDEBUG` module loaded on all three guests in place of the build |
| `cluster-three.sh` | `H2_THREE` | `handover` | the cell: `handover`, `lost`, `minority`, `suspend`, `quorum`, `missed`, `vote`, `slave`, `member`, `leave`, `replace`, `form`, `midpass`, `prepare`, `persist`, `grant`, `client`, `stale`, `nobody`, `two` or `many`, each on fresh volumes and boots; the script's header says what each does |
| `cluster-wire.sh` | `H2_GUEST_A_SSH`, `H2_GUEST_B_SSH` | `root@192.168.122.16`, `root@192.168.122.64` | the ssh address of each guest, beside the libvirt names in `H2_GUEST_A` and `H2_GUEST_B` |
| `cluster-wire.sh` | `H2_LEASE_LONG` | `128` | the size in MiB of the file the `long` cell writes |
| `commit-group.sh` | `H2_ARM` | `steps load` | the arms run, of `steps`, `load` and `record` |
| `commit-group.sh` | `H2_DM_LOGWRITES` | none | the `dm-log-writes` module for the guest's kernel, without which the `record` arm is could-not-run |
| `commit-group.sh` | `H2_RECORD` | 150 | seconds of load in the `record` arm |
| `commit-group.sh` | `H2_ROOM` | 10 | how many of a new file's allocations are refused, one a step |
| `commit-group.sh` | `H2_ROUNDS` | 4 | power cuts in the `load` arm |
| `crash-matrix.sh` | `H2_CRASH_LABEL` | `CRASH` | the label the base volume is formatted with |
| `cut-flush.sh` | `H2_CUT_BASE` | `$FIXDIR/f5.img` | the image each run copies and hands to DragonFly to write; the script exits 2 without it |
| `cut-flush.sh` | `H2_CUT_LABEL` | `DFLY` | the label that image is mounted by |
| `cut-flush.sh`, `throughput.sh` | `H2_SHOW` | `hammer2` on the path, else the build under `~/Projects/reference/hammer2-utils-upstream` | the `hammer2` binary whose `show` reads the image |
| `dfly-enospc.sh` | `H2_WRITERS` | 4 | concurrent writers of the fill |
| `dfly-enospc.sh`, `test-enospc.sh` | `H2_ENOSPC_SIZE` | `2G` | the filled volume's size; in `test-enospc.sh` the six volumes of the shared reserve's arm stay at 2 GiB, since its margins are computed for that |
| `f4-roundtrip.sh` | `H2_F4_IMAGE` | `$FIXDIR/f4-roundtrip.img` | the volume's image |
| `f4-roundtrip.sh` | `H2_F4_LABEL` | `LINUX` | the label it is formatted with |
| `f4-roundtrip.sh` | `H2_F4_TERM` | `0` | 1 puts a cluster row carrying lease term 3 on the volume and reads it from the image after each turn; builds the module with `HAMMER2_LOCKDEBUG=1` |
| `fault-sweep.sh` | `H2_ARM` | `io disk mem kill` | the arms run: a failed disk request of the operation's own task, one of any task up to the end of the `syncfs`, a failed allocation, a killed program |
| `fault-sweep.sh` | `H2_OPS` | all seventeen | the operations run |
| `fault-sweep.sh` | `H2_ROUNDS` | 900 | the most faults tried in an operation, 250 at most in one that uses up a file a round (45 outside the `mem` arm); one with more to fail makes the run could-not-run |
| `fault-sweep.sh` | `H2_SWEEP_AHEAD` | 0 | 1 leaves the driver's metadata read-ahead on |
| `fault-sweep.sh` | `H2_SWEEP_IOPS` | 300 | requests a second of the disk in the `kill` arm |
| `fuzz-mount.sh` | `H2_FUZZ_LABEL` | `FUZZ` | the label the seed is mounted by |
| `fuzz-mount.sh` | `H2_FUZZ_LOG` | `fuzz-<seed>.log` under `H2_FUZZ_WORK` | the run's log |
| `fuzz-mount.sh` | `H2_FUZZ_SEED` | `$FIXDIR/fz-seed.img` | the image each mutation starts from; the script exits 2 without it |
| `fuzz-mount.sh` | `H2_FUZZ_WORK` | `/var/tmp/hammer2-fuzz` | the host directory holding the image being mutated and the guest's script |
| `h2-dangling.py` | `H2_DANGLING_NAMES` | empty | names, comma separated, whose entries are printed with their inode number and whether that inode is present |
| `inode-set-algo.sh` | `H2_FLIP` | `0` | 1 runs only the file whose compression is changed while it is written |
| `latency.sh` | `H2_LAT_IMAGE`, `H2_LAT_EXT4`, `H2_LAT_BTRFS` | `latency.img`, `latency-ext4.img` and `latency-btrfs.img` under `$FIXDIR` | the three images compared |
| `latency.sh` | `H2_LAT_OPS` | 2000 | operations in each pass |
| `latency.sh`, `nix-closure.sh`, `throughput.sh` | `H2_LAT_MODARGS`, `H2_NC_MODARGS`, `H2_TP_MODARGS` | empty | module parameters for the guest's `insmod`, as `H2_TREE_MODARGS` is for `million-tree.sh` |
| `million-tree.sh` | `H2_TREE_IMAGE` | `$FIXDIR/million-tree.img` | the volume's image |
| `million-tree.sh` | `H2_TREE_SIZE` | `8G` | its size |
| `nfsd-export.sh` | `H2_NFSD_LOG` | `$FIXDIR/nfsd-export.log` | where the guest's output is kept, since the capability row cites its decode counts |
| `nix-closure.sh` | `H2_MKEROFS` | `mkfs.erofs` on the path | the erofs builder; without one the erofs reference is skipped and the run says so |
| `nix-closure.sh` | `H2_NC_SIZE` | `48G` | the size of the HAMMER2 volume and of the ext4 reference |
| `pfs-create-race.sh` | `H2_SNAP_RACE` | `0` | 1 adds the snapshot arm |
| `pfs-domains.sh` | `H2_PFS_IMAGE` | `$FIXDIR/pfs-domains.img` | the volume's image |
| `pfs-domains.sh` | `H2_PFS_ROOT` | `ROOT` | the label the volume is formatted with |
| `rename-cut.sh` | `H2_CUT_FAULT` | `0` | `1` doubles one entry of the image's dump, which the reader must find |
| `rename-cut.sh` | `H2_ROUNDS` | `12` | power cuts in the run |
| `root-boot.sh` | `H2_QEMU` | `qemu-system-x86_64` | the emulator that boots the kernel on the image |
| `root-boot.sh` | `H2_ROOT_SIZE` | `4G` | the root volume's size |
| `smatch.sh` | `H2_SMATCH` | `~/Projects/reference/smatch/smatch` | the smatch binary; the script exits 2 without one |
| `storm.sh` | `H2_KO` | unset | a module built elsewhere to load instead of building one, a control's |
| `storm.sh` | `H2_STORM_BOUND` | each cycle at its ceiling, a fifth again, and ten minutes | seconds after which the run is called hung |
| `storm.sh` | `H2_STORM_FILES` | 8 | files in the set the writers and readers share |
| `storm.sh` | `H2_STORM_SIZE` | `8G` | the volume's size, from which a cycle's write budget is worked out |
| `sync-empty-base.sh` | `H2_CYCLES` | `4` | how often the slave is unmounted and mounted again |
| `sync-empty-base.sh` | `H2_N` | 4000 | files of 4 KiB written to the master |
| `sync-empty-base.sh` | `H2_VIRSH` | `virsh --connect qemu:///system` | the whole virsh command, where the other fleet scripts take the URI alone in `H2_LIBVIRT_URI` |
| `sync-root-entry.sh` | `H2_BOOT` | unset | the guest kernel's name, checked before the run, since two builds share one release string |
| `sync-root-entry.sh` | `H2_ROOT_FREE` | unset | written to `rootsync_free` when set; unset leaves the module's own value |
| `sync-root-entry.sh` | `H2_ROOT_GAP` | 5000 | microseconds between a churner's operations; 0, with the `link` kind and more rounds, keeps a frontend queued on the root's lock whenever the sync holds it |
| `sync-root-entry.sh` | `H2_ROOT_KINDS` | `create unlink rename link tree`, or `fsync create` under the `snapfsync` arm | the churners run |
| `sync-root-entry.sh` | `H2_ROOT_MODES` | `1 0` | the `rootsync_mode` values of the window arm, each on a volume of its own, three at most |
| `sync-root-entry.sh` | `H2_ROOT_MSPECS` | `1:8 1:0 0` | the measure arm's settings, each a mode or a mode and a `rootsync_free` |
| `sync-root-entry.sh` | `H2_ROOT_ROUNDS` | 20 | snapshots taken for each kind |
| `sync-writers.sh` | `H2_FILES` | 6000 | files unpacked in each step |
| `test-enospc.sh` | `H2_KO` | the module it builds | a prebuilt module run in its place, a control's; the kernel report names it |
| `test-provenance.sh` | `H2_PROVENANCE_CSV`, `H2_SRC_DIR` | `doc/provenance.csv`, `src` | the table and the tree the gate reads; its selftest points both at a fixture |
| `throughput.sh` | `H2_TP_IMAGE`, `H2_TP_EXT4`, `H2_TP_BTRFS` | `throughput.img`, `throughput-ext4.img` and `throughput-btrfs.img` under `$FIXDIR` | the three images written |
| `throughput.sh` | `H2_TP_RACE_ROUNDS` | 4000 | rounds of the mapped-write race run against the mounted volume: a shared mapping of one block faulted while writeback runs on the same file |
| `xfstests.sh` | `H2_DM_FLAKEY` | none | a `dm-flakey.ko` for the guest's kernel; without it the 65 tests that cut a volume off from its disk are not run |
| `xfstests.sh` | `H2_XFSTESTS_TESTS` | the command line | the tests to run, for a group such as `-g quick` |

Some names of the same shape are not settings. `H2_LAT_COPY`,
`H2_NC_COPY`, `H2_TP_COPY` and `H2_TREE_COPY` hold the path of the copy
a script makes of itself and runs from, so that an edit to the file
during a run cannot reach the shell reading it, and `H2_TREE_SRC`
carries the repository's root across that step. `H2_FD_TENTHS` and
`H2_NARROW` are handed by a script's host half to its guest half.
`H2_MOUNTS` and `H2_SEEK_NOTE` are constants a script defines for its
own use. `H2_GNUTLS` is a compile-time define: `cluster-dmsg.sh` builds
`test/h2attach.c` with it for the TLS peer. `H2_SUPER_MAGIC` is the
filesystem's magic number in the seek and fiemap exercisers.

No gate compares this table with the scripts. The line in
`doc/REPRODUCIBILITY.md` that prints a script's variables with their
defaults reads the script itself, and is the authority where the two
differ.

## What a harness leaves on a guest

A fleet script runs as root on a guest and keeps its module, probes,
scripts and outputs under the guest's `/tmp`. The scripts assume a guest
kept for these runs, with no other user at work on it; the one other
user a harness runs is its own, uid 65534.

What keeps another user's file out of root's way in that directory is
the kernel's doing and not the harness's. With `fs.protected_regular`
and `fs.protected_symlinks` set, an open that would create a file in a
sticky world-writable directory is refused when the file is there
already and belongs to someone else, and a link there is followed only
for its owner. A shell redirect and an `scp` are such opens, and those
are how the harnesses write; a rename replaces the name whoever owned
it. Three things are outside it:

- a `cp` onto a name that exists opens without creating, and writes
  into the other user's file, which stays theirs;
- a directory: `mkdir -p` accepts one that is already there, and the
  two settings read the sticky directory's own entries and nothing
  beneath them. `cluster-wire.sh` keeps the markers its dial is admitted
  by in one, `/tmp/h2keys`;
- a refused write whose status the script does not read, after which
  the name still holds the other user's file and the next command
  loads or runs it.

On a guest with other users the state would have to sit in a directory
only root can enter. The one secret a harness writes is already in one:
`cluster-wire.sh` keeps a TLS run's state under `/run/h2tls`, made fresh
for the run. The verification record has the two guests' reading under
"The pass's memory reading is taken inside the pass".

## Making a fixture to mount

There is a Linux-native HAMMER2 writer on this machine and there has been
since 2026-08-25: Kusumi's `makefs` port, packaged by the distribution and
built in the store. `doc/research/HAMMER2_TEST_FIXTURE_PLAN.md` names it
and every other writer in the fleet. Nothing in this repository has to be
written to produce media, and a claim that media is unavailable is a claim
about a search, not about the machine.

    makefs -t hammer2 -o Label=TEST,MountLabel=TEST <image> <tree>

Both options or it fails: `Label=` creates the PFS and `MountLabel=` picks
where the tree lands, and with only the first the tool creates the PFS and
then tries to mount the default `DATA`.

Two costs measured rather than assumed. The image is fully allocated and
not sparse, so it occupies its full size on the filesystem holding it, and
the default size is 8 GiB. `-s 1g` is refused, and the tool reports
`trying default image size 8.00GB`, which does not agree with the
toolchain document's statement that images size in 1 GiB chunks and the
packaged test takes one. Whichever is right, an 8 GiB write per fixture is
what this machine does today, so fixtures belong on real storage and want
caching rather than regenerating.

The mount names the PFS, and a mount without one asks for `DATA`:

    mount -t hammer2 -o ro /dev/loop0@TEST /mnt/h2

An image made by `makefs` is a Linux tool's output. The milestone's claim
is about media DragonFly wrote, which is the `dragonflybsd642` guest in the
fleet, and the two are different measurements.

## The two fixtures

`f1.img` holds five paths and its largest file is 16 bytes, which is under
`HAMMER2_EMBEDDED_BYTES` and so lives in the inode. It proves the
directory operations and nothing about the on-media read path, because
every file in it takes the embedded branch.

`f2.img` exists for that reason and is built on the boundaries the read
completion branches on: 511 bytes, 512, 4096, 65536 and 200000. The pairs
matter more than the sizes. 511 and 512 straddle the embedded limit, so
one reaches the inode and the next reaches a data block, and 200000 is the
only one where a folio can begin partway through a block, which is the
arithmetic upstream has no counterpart for.

    makefs -t hammer2 -o Label=TEST2,MountLabel=TEST2 f2.img tree2

Compare with `md5sum` against the tree the image was made from rather than
by reading the files, and read at an unaligned offset inside the largest
with `dd skip=`, which no whole-file compare exercises.

`f3.img` and `f4.img` are the same tree written with
`CompressionType=lz4` and `CompressionType=zlib`. That option is why the
compressed floors stopped being unmeasurable: they had been recorded as
needing a fixture that did not exist, when the fixture was one flag away.
Before writing either decoder, run the floors against these images. The
compressible file must fail with `EIO` and name its method in `dmesg`
while the incompressible one reads, which proves in one run both that the
floor refuses rather than corrupts and that the image holds what its name
claims. A decoder written first would have had neither guarantee.

`tree3` is chosen so that one file compresses and one cannot, since a
compressor that falls back on incompressible data writes a raw block
inside a compressed volume, and that mixed case is the one a single
compressible file would miss.

    makefs -t hammer2 -o Label=TEST3,MountLabel=TEST3,CompressionType=lz4 \
        f3.img tree3

Check these two with the page cache dropped as well as cold, and scan
kmemleak twice: both decompression paths allocate per folio and the ZLIB
one also allocates an inflate workspace, so a leak here is per read rather
than per mount.

## The fixture gate

`script/test-fixtures.sh` is every read-path measurement in this document
run without a person typing them. It builds the module, starts the guest
if it is not already running, attaches each image in `H2_FIXTURE_DIR`
whose manifest is committed under `test/fixtures/`, mounts it read-only by
the label the manifest names, and compares every file with `md5sum -c`.

The manifests are here and the images are not, because an image is 2 to 8
GiB and fully allocated while the manifest is the part that constitutes
the claim. `f5.manifest` holds the checksums DragonFly itself reported
before unmounting, which is the only form that measurement can be kept in:
regenerating them on Linux would compare this module against itself.

Each manifest also records the on-media block count for every file, which
`i_blocks` carries, and the gate compares those too. A `# link target
relpath` row records a symlink, which `md5sum` follows and so never reads;
the gate compares `readlink` against it. That is an assertion
about the fixture rather than about the code: a set of matching checksums
cannot tell you that an image still holds compressed blocks, so an image
regenerated without compression would pass every checksum while the
compressed path silently stopped being exercised. What the counts do not
distinguish is one compressor from another, `f3` at LZ4 and `f4` at ZLIB
reporting the same numbers because both compress below the smallest
allocation; the floors run before either decoder existed are what
established which image is which.

The counts corrected a claim in `README.status.md` on their first run.
`d512.bin` was described there as the first file on media, and it reports
zero blocks: `hammer2_inode.c` compares `size > HAMMER2_EMBEDDED_BYTES`,
so the bound is inclusive and 512 bytes is still embedded. Two fixture
files were testing the same branch while the document said they straddled
it.

It also exercises the ioctl surface on every image that verifies, through
`test/hammer2-ioctl-exercise.c`, which the gate compiles statically here
and runs on the guest twice: once as root and once under `setpriv
--reuid=65534`. The program includes the driver's own `hammer2_ioctl.h`
rather than copying the command numbers, so a renumbered command breaks
its build instead of passing against a stale constant, and it prints one
`label value` line per call which the gate compares literally. Ten
results per image, a hundred over the fixture set.

It covers the read-only subset and says so in the summary line. The
fixtures are attached read-only on purpose, so snapshot creation, PFS
create and delete, growfs and bulkfree cannot be reached from it and
stay hand-verified on a guest; "the ioctls are gated" would otherwise
stand for commands nothing here runs. One snapshot create does run, from
`cluster-sync.sh`'s tree run, through the program's `-s` mode: what the
module takes from a caller's snapshot flags, below. What it does cover is the version,
PFS and inode queries, the super-root scan, the volume list, and three
refusals: an unknown command under HAMMER2's own type letter, a command
belonging to another driver, and a zero-size command, which is reachable
only as root because the entry point checks the capability before the
size.

`test/hammer2-seek.c` is run by `test-enospc.sh`, not by the fixture
gate: it has to write the file whose holes it asks about, and the fixture
images are attached read-only because the fixture is the claim. It builds
a file whose shape it knows, one block of data, one block of hole, one
block of data and a truncate into a fourth, and asks where the data is at
twelve offsets after an `fsync()` and five before one. The five were added
after upstream disabled `FIOSEEKHOLE` for answering from a tree that lags
the file's buffers; they failed all five here, the whole unsynced file
reading as a hole, until the seek wrote the dirty range back first. Their
bounds are one-sided, since `lseek(2)` lets a hole be reported as data and
never the reverse. Eighteen more follow for P1 of the completion plan: one
byte either side of a block boundary and on it, synced and not, a file
shrunk into its first block and grown back, and a write through a shared
mapping with no `msync()`. Later cases added a file small enough to live in
the inode, compression, a concurrent writer and negative offsets, and at
1.0.85 a position check after every `SEEK_DATA` and `SEEK_HOLE` probe: the
position is set to a sentinel past every file first, must sit at the answer
after a success, with one `read()` there matching `pread()`, and must still
be the sentinel after `ENXIO`; a two-descriptor case follows, and a file
of 40 data blocks, a hole and one more, whose SEEK_HOLE answers drain and
refill the scan's 16-chain feed. A file written back with
`sync_file_range()` and not flushed, the state `0d0182bdb4`'s message
names beside the dirty one, is asked the unsynced file's five questions;
a walk skipping data chains a flush has not cleared fails all five. Four
more shapes are asked in that state, a block that does not compress, an
indirect block made in memory, a filled hole beside a punched block and a
page written into a hole, each with FIEMAP's coverage. On a
`HAMMER2_LOCKDEBUG` module the `seek_media_only` parameter, which skips
the data chains a flush has not cleared, is the run's own reading that
no flush came first: with it set the written-back file must have no data
and each shape must answer the layout its last flush left, a block
punched since reading as a hole. 144 checks in all on this port with
`HAMMER2_LOCKDEBUG` and 139 without; 124 on the host's `tmpfs`, which
skips compression and has neither FIEMAP nor the parameter, and 101 on
the guest's `tmpfs` and
`btrfs` before the 40-block file. On the module before the position was
set, 46 of 112 failed, every one a position check; on a module whose scan
stops after 16 chains, the two deep SEEK_HOLE answers and the concurrent
writer's case fail. A bound taken from HAMMER2's
64 KiB block failed on `tmpfs` and `btrfs`, which end data at their own
4 KiB as `lseek(2)` allows, and was corrected to the contract before the
first run on the port. SEEK_DATA and SEEK_HOLE are the
one read-path facility whose failure is a wrong answer rather than a
refusal: a filesystem registering no `->llseek` of its own is answered by
`generic_file_llseek()`, which treats the whole file as data, so
`SEEK_HOLE` reports end-of-file for a file whose middle is a hole and a
sparse file copied with `cp --sparse=always` or archived with `tar -S`
comes out dense and looks correct. The test asserts the hole is real on
media first, via the block count, because a file whose middle block was
written as zeroes is not sparse and the run would be measuring a
different file from the one it built. Against the module before this
work it failed six of twelve checks, `SEEK_HOLE` at 0 answering the
file's size where the hole ends one block in; `doc/history/verification-record.md`
has both runs.

That first version of the exerciser also passed two checks that were
wrong, on this port and on no other filesystem: `SEEK_HOLE` inside a hole
and at `i_size`, both of which `tmpfs` and `btrfs` answer differently.
The expectations came from this driver's behavior instead of from
`lseek(2)`, so the test agreed with the bug it was written to catch and
reported a clean run. Corrected, the same twelve checks pass on these
filesystems, which need no filesystem under test to run against and are
the control to reach for first: `cc -O2 -o /tmp/h2seek test/hammer2-seek.c
&& /tmp/h2seek /tmp/probe` (tmpfs) and the same against a path on btrfs.
The record has the detail.

Two defects came out of its first two runs, one in the driver and one in
the exerciser. An unrecognized command returned EOPNOTSUPP, which a BSD's
ioctl layer maps to ENOTTY and Linux does not, so userland read
"Operation not supported" where every other driver says "Inappropriate
ioctl for device"; the dispatch's default arm now returns ENOTTY and the
deliberate refusals above it stay EOPNOTSUPP. The exerciser then reported
zero volumes from a call that had succeeded, because `nvolumes` is the
caller's capacity going in and it had been zeroed. That second one is the
reason the gate checks the two counts for being non-zero rather than only
checking the status: a scan that copies nothing returns success.

`test/hammer2-dedup.c` runs on the same volume, by the same gate and on the
same terms. Deduplication is on by default, `hammer2_dedup_enable` being 1,
and the write path asks `hammer2_dedup_lookup()` before allocating every
data block, so a second copy of a block should point at the first one's
media. Nothing here had ever written a duplicate block: `throughput.sh` is
the only script that names dedup and it draws fresh data every pass so a
run cannot read as a dedup hit, and `README.md`'s opening paragraph names
block-level deduplication among the format's features. The exerciser is
black-box: it writes one file, reads `statfs`, writes a second file holding
the same bytes, and reads `statfs` again, so a shared block shows as a small
second cost against the first file's. It asserts the first file moved the
count before it interprets the second, since a duplicate that costs nothing
and a run that wrote nothing look the same in the difference alone. The
duplicate itself may cost no whole block, its inode and block table being
smaller than the 64 KiB the count is in, so that it was written is read from
the file.

That exerciser's control is a filesystem with no dedup, and there are two
on any machine that has them: on `tmpfs` the duplicate costs its full
allocation, and on `btrfs` 1032 blocks against the first file's 1024, so
both fail the third check. The control needs no guest and is the check that
says the test can detect the absence of the feature at all. It is run by
copying the unit out of `statfs` rather than assuming 64 KiB, because
`btrfs` reports 4 KiB and a test that only runs on this port cannot be
controlled by a filesystem that is not this port.

`test/hammer2-fallocate.c` runs on the same volume, by the same gate and on
the same terms, and it is the instrument for the operation the readiness
audit called the largest real gap. No BSD port carries a fallocate vop, so
before this the call fell through to the kernel's default and every caller
was told EOPNOTSUPP, which an installer and a package manager both meet.
The format makes the modes converge in a way worth stating: a write whose
block is all zeros is not stored, so a hole and a zeroed range are the same
thing on this media and PUNCH_HOLE cannot be told from ZERO_RANGE
afterwards. Preallocation as ext4 means it, blocks reserved and readable as
zeros, does not exist here, because the media never holds a zero block.

The exerciser therefore checks what is observable and true on any
filesystem rather than that a preallocation reserved media: a punched or
zeroed range reads back as zeros with the bytes outside it compared byte
for byte, a punch leaves a hole and never changes the size, KEEP_SIZE never
changes it either, and a plain allocate extends the file. The file is
written from a pseudo-random stream with no zero block in it, because a
file that was already zeros would read as a hole and a punch of it would
prove nothing, and its size is asserted to have moved before any punched
reading is believed.

Two things make it a control and not merely a check. Its punch range is one
whole block taken from `statvfs`, because the first version punched 16 KiB
from a fixed offset: on the 4 KiB-block reference that covers whole blocks,
and on this port's 64 KiB block it covers none, so nothing could be freed
and the exerciser reported a failure of a correct operation. And whether
the punch freed anything is asked of `SEEK_HOLE`, not of `st_blocks`, since
this port's block accounting moves at allocation and at the bulkfree pass
rather than at an elision. `btrfs` accepts every mode and runs all sixteen
checks, and `tmpfs` accepts `PUNCH_HOLE` while refusing `ZERO_RANGE`, so
the same binary on both shows what a refusal looks like against this port's
answer; a mode that is refused prints `falloc-skip` and is counted, and the
gate fails a run in which no check ran.

The exerciser also punches a range spanning SEVERAL whole blocks, on a file
of its own, and asserts that exactly the requested bytes read as zeros and
nothing outside them moved. That range is the shape a walk defect lives in:
the one-block punch above enters the page cache walk once, so it could not
see `hammer2_fallocate()` advancing by `PAGE_SIZE` over
`read_mapping_folio()`, which returns the folio containing the index, and
taking a 64 KiB folio sixteen times. The extra check is a correctness guard
for that range and not a discriminator for the walk, passing on the pre-fix
build as well, because a byte-compare cannot observe how many times a folio
was visited; the walk's own reading is the timing in
`doc/history/verification-record.md`.

`test/hammer2-fiemap.c` runs on the same volume, by the same gate and on
the same terms, and it exists because the two operations it covers had
their numbers published with nothing to reproduce them. `->fiemap` and
`->freeze_fs`/`->unfreeze_fs` landed together as 0.9.38 with eleven checks
and zero failures written into the changelog row and the readiness audit,
and no script in this repository ran the file that produced that count:
`test-inventory.sh` knows a file is NAMED and never that anything runs it,
which is the gap this wiring closes. FIEMAP is the read-path operation
whose failure is a wrong answer rather than a refusal, and in the same
direction as `SEEK_HOLE`: a filesystem carrying no `->fiemap` is answered
`EOPNOTSUPP` from `fs/ioctl.c` and `filefrag(8)` is told nothing, but a
stub returning one extent covering the whole file answers success and
describes a sparse file as dense. The exerciser opens the hole in the
middle of the file itself with a sparse seek, asserts against `st_blocks`
that the hole is real before asking, and compares the returned map against
the shape it built, so the first fake pass is caught by the gap check and
the second, a map whose physical addresses are all zero, by a check that
at least one extent carries an address. Five checks came with the map's
move onto the seek's scan: every extent's address is on a sector, which
the blockref's radix bits in the address word broke; a fourth block
written and not synced is a `FIEMAP_EXTENT_DELALLOC` extent, asked twice
so a map that wrote back to answer reads it as allocated the second time;
and on HAMMER2, files written under `hammer2 setcomp none` and `zlib:9`
report no `FIEMAP_EXTENT_ENCODED` and two, the zlib file first shown to
occupy fewer sectors. `btrfs` on the host passes the sector and both
DELALLOC checks, which makes it the reference for those three. Three more
followed an audit of that move: a 13-byte file, whose data lives in its
inode and for which the map had reported nothing, must map as one
`FIEMAP_EXTENT_DATA_INLINE` extent at 0, as `btrfs` reports an inline
extent; and a 1040-block file, each block its own bytes so none is a
duplicate, is mapped once from 0 to find a block at or above 1024 inside
an extent and not at its start, then mapped again from 1024 blocks below
that block, so the edge between two of the map's tree reads falls on it.
That second map must cover every block from its start with no two
neighbouring extents left unmerged and one extent spanning the edge,
which is the precondition that makes the merge check fail when the merge
across that edge is broken rather than pass on blocks that happen to lie
apart on the media. An edge fixed at block 1024 sat on a break the
allocator made there, and drove no merge.

Its control is the file rather than a reference filesystem, and the reason
is in the file: FIEMAP and the seek whences both describe this media's own
layout, so a control on `btrfs` would compare two different layouts rather
than check an answer. `tmpfs` is not the control either, because it
refuses FIEMAP outright, measured `EOPNOTSUPP`. The consumer that shows
the map is good for something is `filefrag -v`, which reads the same two
extents at the same blocks and reports the hole as a gap. The freeze half
of the same file measured the operation the first version of the
exerciser wrongly condemned: a write while frozen blocks and is released
by the thaw, so every blocking call in the test is in a child and every
thaw is reached by the parent that cannot block. A run in which FIEMAP or
FIFREEZE is refused prints `fiemap-skip` and runs fewer checks rather than
failing, so the gate pins the count at nineteen: a volume that refused
everything prints one check and zero failures, because the assertion that
the file is really sparse runs before the call is made. That is measured
rather than reasoned about, being the whole output against `tmpfs` on the
host, and it is why the count rather than the failure number carries the
verdict here. Any other count is a failure, in either direction.

`test-fixtures.sh` carries a negative control per image rather than only in
the selftest. After a manifest verifies, one hash in it is altered and the
same mount is compared again, which must fail. Without that, an empty sums
file, a silent `md5sum` and a mount that landed somewhere else all read as
a pass.

It leaves the machine as it found it: what it attached is detached, and
the guest is shut down only if the gate started it. It will not start one
unless `H2_FIXTURE_START=1` says so, because `script/pre-push-check.sh`
ran every gate on every push when this was written, and a gate that boots
a 4 GiB domain when it finds one stopped spends that on every push, on a machine whose memory
somebody else is using. `H2_FIXTURE_MODARGS` is handed to the guest's
`insmod`; `H2_FIXTURE_MODARGS=io_buf_only=1` reads every fixture
through the block buffer the DIO layer otherwise takes only when the
page cache cannot make a 64 KiB folio, so that path is read by the same
manifests as the page cache path rather than waited for.

Both fleet gates wait five minutes for a guest that does not answer ssh
before giving up on it, which is what a boot takes and also what a guest
that is up but wedged costs a caller who meant only to check the tree.
`H2_GUEST_WAIT` is the number of five-second rounds to wait, defaulting to
sixty, and it bounds the waiting rather than the check. The pre-push hook
runs neither fleet gate, so a push never waits on a guest, and a hand run
keeps the five minutes that distinguishes a boot from a hang. When a guest is
running and still silent at the end of the wait, the gate prints every
vCPU's instruction pointer, the disk requests over three seconds and
whether the guest agent answers, read from outside before the exit trap
shuts the guest down. All twelve vCPUs of `artix-s6-kde` were at one
address in module space with no disk requests on 2026-09-26, which is the
deadlock `doc/history/verification-record.md` describes, read from
outside the guest.

The push has a bound of its own for the same reason.
`script/pre-push-check.sh` runs every gate but the two that boot a guest,
in turn, and a gate that
outlives the window a remote keeps an idle connection open is worse than
one that fails, because the push dies with nothing sent and no gate
having returned a failure. `H2_PREPUSH_BUDGET` is the number of seconds
the whole hook may take, defaulting to 400. A gate past the budget is
reported COULD-NOT-RUN with the fact that it was not run, which is what
exit 2 already means, and a gate that outlives the seconds remaining is
killed and reported the same way. The gates needing only this
machine take about 77 seconds together, measured 2026-10-12, so a healthy
tree never reaches it, and `H2_PREPUSH_BUDGET=<seconds>` raises it for a run that
means to wait.

Exit 2 is COULD-NOT-RUN and is reported for a missing guest, a stopped one
without that variable, missing images, no `KDIR` and a guest that does not
answer ssh, because most machines have none of these and CI has none at
all. A gate that passed there would make the whole read path look covered
by CI when nothing ran.

The module has one build-time control of its own, never installed.
`make HAMMER2_FOLIO_CONTROL=1` produces a module whose mount-time
folio-size check asks for twice what the kernel offers, so it must
refuse every mount and name both numbers. Build, load on the guest,
run, read `dmesg`. A second control, `HAMMER2_RW_EXPERIMENT`, lifted
the read-write mount refusal for measurement from the first read-write
mount to the crash matrix, and retired with the refusal; the runs
`doc/history/verification-record.md` records under that name were made with it.

One of those is worth its own line. `KDIR` defaults to the host's own
build tree, so the first pre-push run of this gate built for the host and
reported the guest refusing to load it as a failure. `insmod` rejects a
module on vermagic, which is knowable before the attempt, so the gate now
compares the module's vermagic with the guest's release and reports
COULD-NOT-RUN naming both. A verdict reached against the wrong kernel is
an artifact of the setup and not a finding about the code.

    KDIR=~/Projects/systems/kernels/linux-7.4 H2_FIXTURE_START=1 \
        bash script/test-fixtures.sh

Measured on 2026-09-04: eleven images, 43 files, 34 stat rows, 5 statfs
rows, 2 symlinks, one corrupt file refused, one mount refused, 0 failures.
`f12` is `f1`'s tree written by DragonFly's kernel, for the listing in
`README.status.md`.
A `# stat mode nlink uid gid inode relpath` row and a `# statfs size used
free inodes-used` row carry what DragonFly's own `stat` and `df` reported,
and `f11` exists to hold hard links, a setuid bit, an owner and a 0750
directory. The ten the gate mounts are `f11`, `makefs`
output, `makefs` at LZ4 and at ZLIB, the boundary tree, media DragonFly
wrote at its LZ4 default, media DragonFly wrote after `hammer2 setcomp
zlib` on the mount root, a device carrying two PFSes of which the gate
mounts `ROOT`, and two copies of the LZ4 image altered on purpose: `f9`
with one data byte flipped, whose manifest carries `# corrupt
random128k.bin` and whose other files must still verify. Before the gate
reads the corrupt file, `hammer2-seekprobe corrupt` asks it SEEK_DATA and
SEEK_HOLE at every block, each answering that block and the size, and its
read must fail EIO. Each page of the file is then read alone with the
cache as those reads left it: a block must refuse on every page or on
none, and at least one block must refuse, since a read that fails at a
window's first folio could leave the block's other folios up to date.
The other is `f10`, with
one volume-header bit flipped, whose manifest is `# refuse` and no file
rows. `f8`, the installed DragonFly root, has no manifest here: it is
read by Saxum's walker as root and compared against two other readers,
recorded in `doc/history/verification-record.md`. Mounting both of `f7`'s PFSes at once is
a measurement recorded there too, since a manifest names one label.

The gate starts its guest only when no other domain is running, since
each holds 4 GiB and the host is shared with other sessions' benches;
`H2_FIXTURE_SHARE=1` overrides that. It attaches one image at a time,
always as `vdb`, and releases it before the next. It used to hold every image attached and the guest ran
out of virtio slots at the eighth, which the gate reported as an attach
failure of its own making. For `f6` the block counts in the
manifest are DragonFly's own `stat` output, so that image compares this
reader against the writer rather than against itself.

## Media DragonFly wrote

Everything above is `makefs` output, which is a Linux tool. For the
milestone's own claim the writer has to be DragonFly:

    virsh start dragonflybsd642
    virsh attach-disk dragonflybsd642 <image> vdb --targetbus virtio
    virsh reboot dragonflybsd642        # no virtio-blk hotplug there
    newfs_hammer2 -L DFLY /dev/vbd1
    mount -t hammer2 /dev/vbd1@DFLY /mnt/h2w

To ask whether a device callback reaches every PFS mounted on it, wrap
the device in a linear `dm` target on the Linux guest, mount two PFSes
from `/dev/mapper/<name>@<label>`, `dmsetup suspend` it, and `fsfreeze -u`
each mount: the thaw exits 0 on a frozen superblock and fails with
`EINVAL` on one the freeze never reached. `doc/history/verification-record.md` records the
result for `f7` with and without the per-mount claim.

Attach without `--mode readonly` on the DragonFly side: its HAMMER2 opens
the device for writing whatever the mount asks, and a read-only
attachment fails the mount with `EINVAL`.

For `f6` the same, with the disk attached to the shut-off domain under
`--config` so no reboot is needed, and `hammer2 setcomp zlib /mnt/h2w`
run before the first file is written, since the setting is inherited by
new inodes and does not rewrite existing ones. Root over ssh works with
the key; the unprivileged user's `doas` asks for a password.

Two things about that guest cost time. Its root shell is csh, where
`2>&1` is a syntax error rather than a redirect, so run anything with
redirection through `sh -c` or copy a script over. And it does not hotplug
virtio-blk, so a disk attached to the running domain needs a reboot to be
enumerated; `virsh reboot` keeps the same QEMU process, so a live
attachment survives it where a shutdown would lose it.

Take the checksums on DragonFly before unmounting. They are the ground
truth, and taking them afterwards on Linux would compare this module
against itself.

Run one guest at a time. Each holds 4 GiB, both together are most of what
this machine has spare, and the two halves of the test never overlap:
DragonFly writes, then is shut down, then Linux reads.

The Linux guests run plain mainline at the kernel of record, built on
the host from `~/Projects/systems/kernels/linux-7.4` and copied in. Earlier builds, from
7.3.0-rc1 on, stay installed beside it and the grub default chooses, so
a reading in `doc/history/verification-record.md` names the build it ran
on; one dated before 2026-09-26 was taken on 7.3.0-rc1. The
configuration is the tarball's default plus the
debug and instrument options the port's readings depend on:
`PROVE_LOCKING` with `DEBUG_RWSEMS`, `PROVE_RCU`, `DEBUG_KMEMLEAK`,
`BLK_DEV_IO_TRACE`, DWARF 5 debug information so `addr2line` resolves
module offsets, `PREEMPT` under `PREEMPT_DYNAMIC`, `LOCKDEP_CHAINS_BITS`
at 20 since the million-file runs filled the default table of 16 bits
at 172 s and switched the validator off, and `SQUASHFS` and `EROFS_FS`
as modules for the closure reference reads. A change to that
configuration changes the guest every reading after it is taken on, so
it is recorded here and the build number `uname -v` prints is recorded
beside the readings it first appears in.

A second build of the same source sits beside it in the guest, the
release build from `~/Projects/systems/kernels/linux-7.4-release`: the same
configuration with every debug option off, chosen at boot by the grub
default, which `setkernel-7.4.sh` on the guest rewrites. A third build,
from `~/Projects/systems/kernels/linux-7.4-kasan`, sits beside
them: the debug configuration plus `KASAN` inline with
`KASAN_VMALLOC`, `UBSAN` with the bounds, shift, bool and enum checks,
`DEBUG_ATOMIC_SLEEP`, `DEBUG_LIST`, `DEBUG_VM`, `DEBUG_OBJECTS` and the
fault injection framework with `FAILSLAB`, `FAIL_PAGE_ALLOC` and
`FAIL_MAKE_REQUEST` behind debugfs. The debug kernel's lockdep and
kmemleak see locks and leaks and nothing else; an out-of-bounds read
inside a folio, a use after free the allocator has not yet reused, a
sleep under a spinlock, or a shift past the type are this build's
reading and no other's, and it is where a fleet gate runs when the
question is memory rather than order. It answers a second question by
accident: it runs at about half the debug kernel's speed, so a window
two tasks have to land in together is wider, and its first fill found
a folio-lock against inode-lock cycle between a writer and the sync
loop that twenty-odd fills on the debug kernel had never hit and
lockdep cannot see, a folio lock being a page bit and not a class. A
gate that has passed on the debug kernel has not been run slow. The release build exists because a throughput number is a claim about the
port and a lockdep kernel charges the port for every lock it takes per
block: a profile of the 512 MiB read on the debug kernel put a third of
the reader's samples in lock bookkeeping, more in kmemleak's object
tracking and page zeroing on allocation, and 3% in the module, and the
same read on the release build ran four times faster. `throughput.sh`
prints the guest kernel and whether it carries `PROVE_LOCKING` beside
its numbers, and refuses to be read as a rate without that line. A
defect run stays on the debug kernel; a rate is taken on the release
one and says so. The release build has no function tracer, so the
`read_folio` count that gate prints reads as unavailable there.

Three TLS builds sit beside them, from `~/Projects/systems/kernels/linux-7.4-tls`,
`-release-tls` and `-kasan-tls`, each its plain twin's configuration plus
`TLS`, `CRYPTO_GCM`, `NVME_TCP` with `NET_HANDSHAKE`, and
`CRYPTO_CHACHA20POLY1305` and `CRYPTO_CCM`, the other
AEADs kTLS installs: `tlshd` offers every cipher its headers define
without asking the running kernel, so a build without one completed a
handshake on ChaCha20-Poly1305 and then failed to install it. They are
chosen at boot by `setkernel-7.4tls.sh` under the grub names
`h2debug-7.4tls`, `h2release-7.4tls` and `h2kasan-7.4tls`.

A reading taken between 2026-12-12 and 2026-12-21 names v7.3.8, the
stable release the six 7.3 trees moved to; `p8-notes/kernel-7.3.8/` in the
data tree holds that move's scripts and output.

The kernel of record moved to 7.4 on 2026-12-21, the day after its
release. Six trees sit beside the 7.3 ones, `~/Projects/systems/kernels/linux-7.4` and its
`-release`, `-kasan`, `-tls`, `-release-tls` and `-kasan-tls` siblings,
each a clone of mainline at the `v7.4` tag (tag object `bff023e2`,
signature verified against Linus Torvalds's key `ABAF 11C6 5A29 70B1 30AB
E3C4 79BE 3E43 0041 1886`) configured from its 7.3.8 twin by `make
olddefconfig`, which moved 90 to 92 lines in each and none of the debug,
KASAN, lockdep table, TLS or handshake options above. The guests boot them
as `h2debug-7.4`, `h2release-7.4`, `h2kasan-7.4` and the three `-7.4tls`
names, chosen by `setkernel-7.4.sh` and `setkernel-7.4tls.sh`, and wrappers
return both guests to `h2debug-7.4tls`. The 7.3 builds stay installed
under their names as the comparison and as the build a module refuses
below the floor. The data tree's `p8-notes/kernel-7.4/` holds the build
and install scripts, the configuration differences and their output.

The TLS arms of `cluster-dmsg.sh` (`H2_DMSG_TLS=1`) and `cluster-wire.sh`
(`H2_WIRE_TLS=1`) need `tlshd` on each guest, which no Artix package
ships. Both guests carry ktls-utils 1.5.0 (GPL-2.0, tarball sha256
`221631ac1c10578a9cd03c45ace5f73491688661486b90969634dcda6511ac69`,
kept in the data tree) built on the guest with `./autogen.sh`,
`./configure --prefix=/usr/local --sysconfdir=/etc`, `make` and `make
install` against gnutls 3.8.13, keyutils 1.6.3, glib2 2.88.3 and libnl
3.12.0, so `tlshd` is `/usr/local/sbin/tlshd` and pacman does not know
it. It runs as the s6 longrun `tlshd-srv` (`tlshd -s`, after `modprobe
nvme-keyring`) logging through `tlshd-log` to `/var/log/tlshd/current`,
and `tlshd-log` depends on `mount-filesystems`, or it opens its file on
the root subvolume's `/var/log` before the `@log` mount covers it, and
every line is hidden.
`/etc/tlshd/config` sets `[debug] loglevel=1`, without which `tlshd`
writes no completion line for a check to read. The service files and
the build's record are `p8-notes/tlshd-s6/` and
`p8-notes/n9-ktls-guests.md` in the data tree. Each harness checks
these on the guest and exits 2 on any missing: the handshake upcall
in `/proc/kallsyms`, a `tlshd` whose parent is `s6-supervise`, the
loglevel, the log file, `nvme-keyring` loading, `keyctl` and `tcpdump`
(`cluster-dmsg.sh` also wants `od`, `cc`, the TLS peer built against
the guest's GnuTLS, and the handshake tracepoint). Keys are made per run and go with it: the guest's keyrings
do not outlive a boot.

Read `stat -c %b` on the result as well as the checksum. `i_blocks` is the
on-media count, and one sector for a file kept in its inode, so it says which
branch of the read completion each file took, and a set of matching checksums proves nothing about which paths
ran.

## Writing to a fixture, and reading the write back on DragonFly

The write path is exercised on `f13.img`, a byte copy of `f5` made with
`cp` before every run, so the untouched `f5` is the baseline every
comparison is against:

    cp f5.img f13.img
    virsh attach-disk artix-s6-kde f13.img vdb --targetbus virtio --config
    virsh start artix-s6-kde

On the guest, mount without `ro`, write, `sync`, `umount`, remount `ro`
and read the file back; then power the guest off, detach the image, and
attach it to `dragonflybsd642` the same way. DragonFly's `cat` and
`stat`, then `fsck_hammer2 /dev/vbd1`, are the verdict, and the host's
`hammer2 show` from hammer2-utils over `f5.img` and `f13.img`, diffed,
says which chains the flush rewrote and with what transaction ids.
`doc/history/verification-record.md` records the first such run.

Three things about a write test that a read test never needed:

- **Capture the serial console before the write.** A carried `hpanic`
  is `panic()` here, and that guest sits in a panic with nothing written
  to its disk, so the message exists only if it left the machine. The
  guest's command line carries `console=ttyS0,115200`, and on the host

      script -q -f -c "virsh --connect qemu:///system console artix-s6-kde" \
          serial.log </dev/null

  records the line into `serial.log` until it is stopped. The first
  flush panicked, and without this the panic was an ssh connection
  reset and a guest that came back with an empty log. A panic and a
  hung-task report reach the line at the default console loglevel; the
  module's own `hprintf` lines are `KERN_INFO` and do not, so write 8
  to `/proc/sys/kernel/printk` first if the transcript is to carry
  them. Two runs recorded only the shutdown for want of that.
- **Detach the test from the ssh session.** Run it under `setsid` with
  its output on the guest's root disk, then read the file after; a
  guest that resets takes the session with it, and a session that ends
  kills a test still running.
- **A hung `sync` is not a hung guest.** The hung-task detector reports
  it at `kernel.hung_task_timeout_secs`, lowered to 20 for these runs,
  and names the lock and the holder, which is how the first deadlock
  was read. `virsh destroy` is then the only way out, and it costs a
  core like a shutdown does.

## Tracing what the flush writes, and in what order

The guest kernel carries `CONFIG_BLK_DEV_IO_TRACE` but no `blktrace`
binary, and tracefs is not mounted at boot, so the trace is taken with
the block tracepoints directly:

    mount -t tracefs nodev /sys/kernel/tracing
    T=/sys/kernel/tracing
    echo > $T/trace
    echo 1 > $T/events/block/block_rq_issue/enable
    echo 1 > $T/events/block/block_rq_complete/enable
    # ... the writes ...
    echo "written, syncing" > $T/trace_marker; sync; echo synced > $T/trace_marker
    echo 0 > $T/events/block/block_rq_issue/enable
    echo 0 > $T/events/block/block_rq_complete/enable
    dn=$(lsblk -nd -o MAJ:MIN /dev/vdb | tr -d ' ' | tr : ,)
    grep -E "$dn |tracing_mark" $T/trace

The tracepoints name a device by major and minor with a comma between,
`254,16`, not by its name, and a filter written for `vdb` matches
nothing: the first two runs of this reported no events and looked like
an empty write. Print the per-device counts alongside, so an empty
filter shows against the root disk's hundreds. `doc/README.status.md`
carries the trace for one write and `sync`, in which the volume header
at sector 0 is the last request and follows a completed flush.

## Mutated media against the mount path

`script/fuzz-mount.sh N SEED` is the corpus 0.5 asks for: `N` copies of a
seed image, each with a few bytes changed at recorded offsets, hot-plugged
read-only into the running guest one after another, mounted, listed and
read end to end under the shipped build. A mount may succeed or be
refused and a file may read or fail with `EIO`; what fails the run is a
`WARNING`, `BUG`, oops, hung task or lockdep report in the guest's log,
or a guest that stops answering. The corpus is the generator and the
seed number: every image's mutations are written to the log as
`offset:old>new`, so a finding reproduces from its seed and index and no
image is kept. Two controls run before the corpus, the seed itself which
must mount with every file readable, and the seed with one bit of its
volume header crc changed which must be refused; a run whose controls
fail is a run whose reader or whose refusal detection is broken, and
its counts mean nothing. The module is unloaded and loaded again after
every image and the log is counted after the unload, since a refused
mount reaches no unmount and the unload is where the module warns of an
object it left allocated. An `rmmod` or a reload that does not return
0 fails the image, and an image whose line is neither a mount nor a
refusal, a failed attach among them, makes the run COULD-NOT-RUN.

The seed is a small volume, because the mutator samples until it hits a
byte that is not zero and a 2 GiB fixture is almost entirely zero. The
mutator also redraws until the new byte differs from the old, because a
byte replaced by its own value is no mutation and one recorded mutation
in five was, over two seeds, before that check; `doc/README.status.md`
carries the figures and which generator each recorded seed reproduces
from. It is made on the host by hammer2-utils and populated through the write
path:

    truncate -s 64M ~/Projects/systems/linux_hammer2-data/fixtures/fz-seed.img
    newfs_hammer2 -L FUZZ ~/Projects/systems/linux_hammer2-data/fixtures/fz-seed.img
    # on the guest, with the module loaded and the image attached:
    # mount, create a few directories, files at several
    # sizes, a symlink and a hard link, sync, unmount

`H2_FUZZ_WRITE=1` is the write side of the same corpus: each image is
attached read-write, mounted read-write, read as above, and then
written into, a new file, 256 KiB of random data, a directory and one
unlink, followed by `sync` and `umount`, which is what reaches the
block-table, freemap and check-method sites a read never does. Since
`hpanic` marks the device in error and returns, a fault is its own
count in the verdict rather than a kernel report, the reload after every
image also clears the mark, which is module-wide, and an `umount` that
does not return 0 fails the image; a `BUG`, an oops or a hung task is
still a report. The seed control must take
every write. Read on 2026-09-07 at `ce59742`, seed 1, fifty images:
forty mounted and ten were refused, as the read side reads them;
thirty of the forty refused all four writes with `EIO` and dirtied
nothing, ten took all four and synced, none faulted, none reported,
none stuck. A mutation in the first 4 MiB lands in the freemap's
reserved zone, and a freemap leaf whose check no longer matches is
refused at the allocation rather than allocated over, which is the
refusal those thirty read.

The image is copied under `/var/tmp/hammer2-fuzz` for each mutation,
because libvirt takes ownership of a file it attaches and the next copy
over it in the fixtures directory is refused. The script builds the
module against `KDIR`, exits 2 without a guest, a seed or a kernel tree,
and starts the guest only under `H2_FIXTURE_START=1`, as the fixture
gate does.

## The round trip both ways, from the tree

`script/f4-roundtrip.sh` is F4 as a script: it formats a 2 GiB image on
the host with hammer2-utils' `newfs_hammer2`, builds the experimental
module, boots the Linux guest to write a tree and its manifest, boots
the DragonFly guest to check that manifest and write a tree of its own,
and boots the Linux guest again to check DragonFly's manifest and what
is left of its own. Every checksum is the writer's, so neither reader
is compared against itself. It exits 2 when either guest is running or
missing, or without the tools or a kernel tree, and shuts each
guest down when its turn is over. `H2_F4_TERM=1` puts a cluster row
carrying lease term 3 on the volume in the first turn, for a second PFS,
`ROOT`, made for it, and reads that row from the image after each turn:
DragonFly has to use the volume as any other and leave the record as it
found it. The exchanged tree is not in `ROOT`, whose row and term make it
a lease member that reads through a holder the volume does not have. `KDIR` names the kernel tree, and
`H2_NEWFS` and `H2_FSCK` name the tools when they are not on `PATH`.

`script/cut-flush.sh SECONDS` is the interrupted-flush fixture: DragonFly
writes small files to a copy of `f5` with a `sync` every two hundred,
the host destroys the domain after `SECONDS`, and the cut-off image is
copied. This port mounts one copy read-write, which runs the carried
`hammer2_recovery()`, reads every file, writes
one more and syncs; DragonFly mounts that result and then recovers the
other copy itself. The header's two tids are printed at each stage, so
a run that cut inside the window where `freemap_tid` lags is visible;
none has yet. So the script's fourth stage makes that state on purpose:
DragonFly's recovered copy has its header's `freemap_tid` lowered by
`H2_CUT_LAG` transactions, four by default, and the sector's two CRC32C
checksums recomputed, and both recoveries run on it; the run fails
unless this port's mount announces `freemap recovery` over those
transactions and both checkers are clean afterwards. The checksum
routine is checked against the stored values before the rewrite, so a
wrong header layout stops the stage rather than making a corrupt image
that would be refused for the wrong reason.

`script/recovery-refuse.sh` takes a module (`H2_KO`) and one guest. The guest
fills a 1 GiB volume, the host sets its header's `freemap_tid` to 0 as
`cut-flush.sh` lowers it, and copies are mounted: undamaged, with one
byte of an indirect block changed, and with one byte of the freemap leaf
changed. The undamaged copy's header names no freemap at all, as after a crash
ahead of its first flush, so every block it holds reads as free: it must
announce its recovery, take 128 MiB of new data, and still read back every
file written before. A module whose scan marks nothing, or marks the wrong
blocks, announces the recovery too and hands out theirs. A further copy names
the freemap of the commit before the last three small files, which were
written when the chunk the inodes share had room for them: 2,000 new small
files must not land on the three, and a module that leaves the map's offset
into that chunk alone fails there and nowhere else. The other two
must be refused, named in the log, equal to what they were, and readable
through a read-only mount that no remount turns writable. The control is a
module from before the check, which mounts both and commits a header over the
damaged tree.

The volume also carries a second PFS, mounted read-write after the first was
mounted read-only: it must run the same recovery and be refused by the same
damage, and what is written through it must take no block of the first's.

`script/refused-writes.sh` takes the same two and a debug module, since it
turns `fail_alloc_after`. Three parts, each with its control in the module from
before the change. `test/grow-race.c` grows 5000 small files by `truncate(2)`
and by `fallocate(2)`, alone and beside a writer, and counts those that read
back as zeros. Files with no check codes, and files written in emergency mode,
are rewritten with the bytes of another file and both are read from the media.
A copy that took no room is rewritten whole in emergency mode after a remount,
and the file it was copied from must read as before; the control, the module
before the change, leaves that file failing its check codes.
A file made with no check codes is then given the bytes of another with the
debug hold `check_hold_ms` open in its first block's write, and its setting is
changed to a check inside the hold; the file is written again after a remount
and the other file must still read. The control, a module that reads the
setting a second time after the hold, shares the block under a name that says
it has no check code, and the second write leaves the other file unreadable and
the volume failing `fsck_hammer2`.
A second copy is rewritten in emergency mode with every allocation refused
(`fail_alloc_after`), which is where the rewrite would fall back to writing in
place: its sync must fail and the file it was copied from must read as before.
The control, a module with the test for a shared block taken out at that
fallback alone, reports the sync done and leaves the other file failing its
check codes. The step before it reads the kernel's count of emergency mode's
enabling beside what its copy took, so a rewrite made with the mode off cannot
pass for one made with it on.
A file of two blocks is then stored into through a mapping, in its second
block, with the debug hold `blockdirty_hold_ms` open in
`hammer2_block_dirty()` after it has read the file's size, and the file is
truncated to a page inside the hold. Afterwards the page cache must hold no
folio of the second block, read by `mincore` over a mapping longer than the
file. The control, a module whose write fault does not take the invalidate
lock, leaves the fifteen its helper made after the cut.
A file of three blocks then has a sector of its second block overwritten on
the unmounted device, and is truncated to a size inside that block: the call
must fail, and `stat` must answer the old size at once and after a remount.
The control, the module before the change, answers the new size until the
remount.
One `ln -s` with a short target is then made in a directory at the level of
files that have just been read. A file of half a block or less is cached in
pages, so the target lands in a page folio: the link must be made with its
target, and the log must hold no lock order report. The control, a module whose
link write takes the helper's lock under the directory's, gets the report.
Then allocations are refused under each call that changes a size, a name or a
count, one call at a time and each allocation of it in turn: a call that failed
must have changed nothing, one that worked must have done what it does with
nothing refused, and what the call left in memory must be what a
remount finds. A file of 100 bytes grown to 5,100 is refused each of the first
six allocations of the growth and its sync, one a file: whatever the write and
the sync were told, the first 100 bytes must read back after a remount. The
control with the put-back taken out loses them at one of the six. Long
symbolic links made beside a loop of syncs must read whole, which is also
where lockdep reads the link's flush under its directory's lock. A
`pfs-delete` is refused room and asked again: the second must delete the PFS
and a remount must not bring it back. A delete of a name that is no PFS is
asked between the two; it must be refused, and the second must still delete.

`script/flush-disks.sh` takes the same two. A 1 GiB pair is filled past its
first disk, a file is written and fsynced 20 times, and `/sys/block/*/stat`
gives the writes and the flushes each disk completed. It answers
could-not-run where a disk reports no write cache or no commit wrote the
second disk, since neither would show a missing flush. A count cannot say when
a flush ran, so the block layer's trace is read as well: no header may be
issued while the second disk has completed a write since its last flush. One
control is a module from before the change, whose second disk counts none; the
other flushes that disk after the header, and fails the order alone.

`script/rename-cut.sh` takes the same two and `H2_ROUNDS` (12). It is the
workload that ended a Btrfs volume on 2026-12-24: a directory just made is
renamed into another parent and both parents are fsynced at once, by eight
writers beside a ninth that fills and removes files. What the host has read as
acknowledged when it destroys the guest is what is asked of the volume after.
`h2-dangling.py` reads the cut image, so a directory with two names or a link
count that differs from its names is found on the media, before a mount could
hide it. `H2_CUT_FAULT=1` gives the image's dump a second name for one
directory, which that reader must find. A writer that stops on an error fails
the run.

`script/crash-matrix.sh SECONDS` is the crash matrix, calibrated against
Kusumi's FreeBSD port on the `freebsd15` guest. An 8 GiB volume is made
on the host by `newfs_hammer2`, so all four volume header zones exist, and
a copy of it is attached to a writer, which mounts it read-write and
runs the same loop as the cut-flush fixture. After `SECONDS` one of five
things happens: the writing process is killed and the volume unmounted
(`kill`), the guest kernel is made to panic through `sysrq` here and
`debug.kdb.panic` there (`panic`), the host destroys the domain
(`power`), it destroys the domain and then zeroes the second half of
the newest valid header, which is a 64 KiB header write that reached
the media only in part (`torn`), or it waits until the guest reports a
task blocked in this port's flush path and then destroys the domain, so
the crash lands while a flush is outstanding rather than between two
(`sync`, P4's crash-during-sync criterion). The `sync` cell's detector
is one guest-side `ps` poll; a run whose poll never catches the task
carries `miss=yes` and is counted as COULD-NOT-RUN rather than as a
cell that ran, since it did not reach the condition it exists to
produce. The detector is a Linux-port instrument: this port's flush
path blocks the writing task, and FreeBSD's runs in kernel threads that
sit in D state whether or not a flush is outstanding, so its half of
the cell reports a miss by design. The cut-off image is judged three
ways: the host's `fsck_hammer2`, this port mounting one copy
read-write, reading every file, writing one more and syncing, and the
FreeBSD port doing the same to the other copy and
running its own `fsck_hammer2`; the host checks both results again.
The FreeBSD port writes every cell first, so its recovery of its own
crash is on record before this port is judged against it, and then
this port writes the same cells. `H2_CRASH_REPS` runs each cell, two
by default; the summary reports a cell green only when every run of it
produced the same verdicts, and names one that did not. The FreeBSD
guest is reached through the `freebsd` ssh alias as a wheel user with
passwordless `doas`, and needs the port built from
`freebsd-hammer2-upstream` and installed; `H2_CRASH_CELLS` and
`H2_CRASH_WRITERS` narrow a run. The mirror_tid of every valid header
is printed at the cut, so the torn cell shows which header it destroyed
and which one the recoveries fell back to.

Every script that drives a guest waits for it the same way: a guest
that answers ssh is used whatever the domain says, one listed running
that does not answer is waited on, bounded, because a booting guest
answers within the wait and one shutting down turns to shut off inside
it and is then started, and only one that stays listed running and
silent for the whole wait is given up on, reported as COULD-NOT-RUN
with the host's load average beside it. Reading the domain state
alone was wrong both ways in one day: a guest the fixture gate was
still shutting down read as usable and cost the fuzzer its whole wait,
and a guest a batch reset had just started read as shutting down and
cost the batch both its runs. A guest a script started is shut down
from an exit trap, not from its last line, since a COULD-NOT-RUN after
the start had left one running for the next script to refuse. The
long guest runs are bounded from the host with `timeout`, `H2_RUN_TIMEOUT`
seconds, each script's own default otherwise (300 s for a phase of
`cluster-wire.sh` to 14400 for `cluster-sync.sh`'s tree arm, and
`cluster-sync.sh`'s four times longer on a KASAN tree, whose default shape
ran past 600 s), because a guest whose task hangs keeps
sshd answering and the ssh open; the bound expiring is reported as the
guest hanging, which is a failure and not a skip.

A guest whose task has hung is read before it is reset, not after,
because the reset destroys the only report. ssh is often gone by then:
sshd's fork touches the wedged mount and hangs with it, as it did on
the million-file deadlock. The QEMU guest agent does not, and
`virsh qemu-agent-command` with `guest-exec` and `capture-output` runs a
shell in the guest and returns its output; `dmesg`, `w` and `t` into
`/proc/sysrq-trigger`, `ps` with `wchan`, and `/proc/lockdep_stats`
all came out of that guest in seconds while ssh had been silent for
minutes. `script/guest-dmesg.sh <domain>` is that capture, and
`million-tree.sh` runs it where its run timeout expires, before
destroying the guest, so the report a hang leaves is in the log whether
or not anyone was watching. Anything that touches the mount hangs the
probe too, so the script touches none. Two
samples of `virsh domstats --cpu-total --block` a few seconds apart
tell a hang from a slow guest first: no CPU time and no writes across
the gap is a hang, and the boot-under-load story is the wrong one.
The trace offsets resolve against the module the run built, which
carries debug lines, with `addr2line -i`. After `virsh destroy` the
fixture disk is still attached in the persistent configuration and
wants a `detach-disk --config` of its own.

`script/pfs-domains.sh` is the half of 0.8 that belongs to this side.
PFS roots are the port's storage domains, and the milestone checks them
by mounting each by label; which labels a consumer lays down and its
installer are the consumer's, and what a volume written here has to
satisfy is this:
the host formats a 2 GiB image with one root PFS, the Linux guest
creates three more through this port's own ioctl, `SYSTEM`, `STORE`
and `CACHE` by default, mounts each by label as a filesystem of its
own, writes a tree and a manifest in each and unmounts; DragonFly
mounts each by label, checks every manifest with its own `md5`, lists
the PFSes from a mounted one and runs its checker; the host's checker
runs after each side with its negative control. `H2_PFS_DOMAINS`
names the roots. Between the writes and the unmount the Linux guest
takes a snapshot of the first root, mounts the snapshot read-write by
its label, changes one file in it and adds another, and reads the
live root's file back unchanged; DragonFly then checks the snapshot's
manifest as it checks the others, and with the live root and the
snapshot mounted side by side reports the changed file reading apart
and the added file absent from the live root. `H2_PFS_SNAP` names the
snapshot. `H2_PFS_VOLUMES=2` formats the filesystem across two 1 GiB
images instead of one 2 GiB image, attaches both to each guest, mounts
by the colon-separated device pair on both sides, fills the first
root with `H2_PFS_FILL` MB, 1200 by default, so the writes cross into
the second volume, and reads the volume count from `volume-list` on
each side; the host's checker and its control run over the pair. f7
covered PFSes DragonFly made; this covers PFSes this port
made, which nothing had mounted on DragonFly before, and a snapshot
written into, which the capability declaration's snapshot rows stand on.

`script/million-tree.sh` is the first of 0.9's criteria that needs
only the fleet. The host formats an 8 GiB image; the Linux guest
writes `H2_TREE_FILES` files, a million by default, under
`H2_TREE_FANOUT` directories, each file holding its own path so the
tree is data as well as inodes, with the shell's builtins so the rate
is the driver's and not `fork`'s; then syncs, unmounts, remounts,
drops the page cache and counts, spot-checks two hundred files by
content, and prints the create rate, the sync and unmount times,
`MemAvailable` at each step, the module's slab, the cold walk time,
lockdep's state and the kernel warnings since the module loaded.
DragonFly mounts the same volume, counts it, spot-checks the same two
hundred files and runs its checker; the host's checker runs after each
side with its negative control. Every reading is a number, which is
what 0.9 asks of each of its rows, and the count on each side must be
the count written. `H2_TREE_MODARGS` passes module parameters to the
guest's `insmod`, which is how a control run loads with
`nofs_scope=0`, the shim's lock scope off; on a write refusal the
script keeps the reclaim and compaction counters, the buddy lists, the
largest slabs and the inode cache size from that moment, which is what
told the order-4 folio limit apart from the scope and the mask.
`H2_TREE_GUESTPRE` is a command the guest runs before `insmod`, for a
control that changes the guest rather than the module; the run records
the guest's memory size and whether kmemleak is on, read by a write to
its debugfs node that is refused once it is off. `H2_TREE_WRITERS`
is the number of shells writing at once, each taking the directories
congruent to its number, so 1 is the serial tree and more is 0.9's
parallel build; each reports its own count and its own first refusal.
`H2_TREE_PERF` names a perf binary on the host, as `latency.sh`'s
`H2_LAT_PERF` does: the guest's run is recorded from the module's load
to its unload under `perf record -a -g` on `CLOCK_MONOTONIC`, and the
data and the guest's kallsyms are kept under `H2_TREE_PERF_OUT`. A
`tree-phase` line gives the create, sync, unmount and walk in the
script's seconds, with one instant in both those and `/proc/uptime`'s,
which is the recording's clock on a guest that never suspends, for
`perf report --time`. It keeps one run's profile and so refuses
`H2_REPEAT` above 1, and a profiled run's times are not readings.
`H2_TREE_CHURN=1` adds three phases: a tenth of the tree deleted and
written again with `hammer2 snapshot` taken through it, the snapshot
mounted read-only after the remount, counted and spot-checked by
content on both sides, since what it caught is whatever the churn had
written and the reading is that every file in it holds its own path;
and the whole tree deleted, timed, with the blocks the volume gave
back, which is the store garbage collection reading. DragonFly then
expects the live tree empty and the snapshot at the count this side
found. Every walk on either side writes its errors to a file and fails
the run on any, since `rm -f` is silent on a name whose inode is not on
media and `find` only lowers its count for one. A run whose walk met
such a name keeps the image as `million-tree.img.failed`, as this side
left it, before DragonFly mounts it, or as DragonFly left it when only
DragonFly's walks met one; a run whose remount or snapshot walk
met it skips the delete, so the kept image holds the tree beside the
snapshot, and DragonFly's count of the deleted tree is not read. The
delete pass found the directory link-count defect on its
first run. `H2_REPEAT=n` runs the whole script n times and tallies
the outcomes as `test-enospc.sh` does, keeping each run's log under
`H2_LOGDIR`; a lock cycle is a race, so one clean run after a change
to the shim's locking is a run and the tally is the rate. The tally
refuses to report if it saw fewer outcomes than it ran.

`script/nix-closure.sh` is F6's harness, the first of 0.9's criteria:
a real Nix closure read at a measured cost beside the same read on
squashfs and erofs. The closure is one the host's store already holds,
named by its top-level path in `H2_CLOSURE`; the host writes its paths
into a squashfs image and, where `mkfs.erofs` is found, an erofs
image, each cached by the store hash since a closure never changes.
The Linux guest mounts both beside an empty HAMMER2 volume, copies
the closure in with `cp -a` so hard links, symlinks and modes travel
through the write path, syncs, unmounts and remounts, and takes three
cold readings on each filesystem with the page cache dropped between:
a metadata walk, a full read, and a hashed read that is also the
content check, every file's SHA-256 in path order compared between
the copy and its source, with the symlink targets and the hard-linked
file count compared the same way. DragonFly mounts the volume, counts
it and runs its checker; the host's checker runs after each side with
its negative control. Rates are printed and never judged; a run fails
on a count or hash that differs, a kernel warning, lockdep turning
itself off during the run (a lockdep report prints no `cut here`, so
the warning count alone passed one), a checker verdict or a missing
reading, and a guest whose run times out is read through
`guest-dmesg.sh` before it is reset. The guest's whole `dmesg` is saved
beside the log (`H2_CLOSURE_DMESG`), because the second warning of a
run is the one that says why lockdep went off, and `H2_NC_GUESTPRE`
runs a command on the guest before the module loads, for the control
that turns kmemleak off. The same `cp -a` goes into ext4 on a fifth
disk and ext4 is read cold with the others (`H2_NC_EXT4=0` skips
it); the two copy times side by side are the reading the XOP pool
decision turns on. `H2_NC_JOBS=n` deals the store paths round n
writers that copy at once, for the parallel-build row (a hard link
across two writers' shares arrives as two files, so that count is
reported under more than one writer and not judged), and
`H2_NC_GC=0` skips the collection that otherwise follows the reads:
every other store path removed while a reader walks the ones that
stay, what stays hashed against its source, and the count DragonFly
must then see. The guest kernel needs squashfs
and erofs as modules, which the debug guest's did not until F6 asked.

`script/latency.sh` takes the reading `throughput.sh` cannot: what one
operation costs, rather than what a large sequential stream averages.
Every performance number in this tree before it was sequential, which is
the half where a copy-on-write filesystem with 64 KiB blocks and a
checksum per block is expected to look good; the cost of a random small
read and of making one write durable is the other half, and nothing
measured it. The measurement is `test/hammer2-latency.c`, because
percentiles over per-operation timings cannot be taken honestly in shell.
Five passes: random 4 KiB reads of a file filled first (until 2026-11-28 it was read sparse, so the pass timed hole lookups), random reads of a whole block, random 4 KiB writes each followed by
`fsync`, `fsync` alone over a batch of eight writes, and small files
in one directory, each created with 4 KiB, then after a cache drop each
`stat()`ed cold, then each unlinked, ten times the operation count of
them up to 20000. The two write
forms are separate because a bare `pwrite` returns when the page cache
has the bytes, so its latency is the page cache's and would flatter
every filesystem equally, while a database or an installer pays the
commit. `O_DIRECT` is not used and cannot be: this port carries no
`->direct_IO`, so `open(O_DIRECT)` returns `EINVAL`.

The block reads are there because the 4 KiB pass asks the filesystem
for one folio, and a read of a block asks for a window, which the page
cache hands over as sixteen page folios on a first read and on every
`WILLNEED`. Two modes, each from dropped caches: `randread64k`, a `pread`
of the block, and `willneed64k`, a `posix_fadvise(POSIX_FADV_WILLNEED)`
of it and then the `pread`, timed as one, with the advisory call's own
time printed as `advise64k`: advice that waits for its read is a read,
and a caller advising a list of ranges then gets them one at a time.
The blocks read are eight
apart, so none lies in the window another read started. Every block
read is summed and compared with a sum taken when the file was filled,
outside the timed span, and a mismatch fails the run: a read that fills
a folio with the wrong bytes is no slower than one that fills it right,
so a timing alone would pass it.

It runs on HAMMER2 and on ext4 and btrfs in the same guest, because the
number is only interesting as a comparison. The failure it is built
around is a reading served from the page cache: that reports hundreds of
nanoseconds and would otherwise look like an excellent result, so the
file is sized above the guest's RAM, the driving side drops the caches
before the read pass, and the exerciser asserts its own median is above a
microsecond and prints the raw minimum beside every percentile. The host
runs the same binary on `tmpfs` first as the cache control, which must
report cache speed and fail that check, so the check is known to be live
before the guest's numbers are believed. `H2_LAT_MIB` may not be set
below 256, since a file smaller than a guest's cache cannot produce a
media reading whatever else is done.

`H2_LAT_PERF` names a perf binary on the host, and each pass then runs
under `perf record -a -g` on `CLOCK_MONOTONIC`; the data and the guest's
kallsyms, copied while the module is still loaded, are kept under
`H2_LAT_PERF_OUT`. The exerciser prints a `lat-phase` line on the same
clock as each pass begins, so `perf report --time` reads one pass. The
sampler runs on every CPU, so a profiled run's latencies are not a
latency reading. HAMMER2 returns nothing an unlink frees until a
bulkfree scan, so the volume is sized by `H2_REPEAT`.

`script/throughput.sh` takes the two readings that decide whether the
port adds `->readahead` and changes its writeback order, the services
DragonFly's buffer cache gives HAMMER2 through `cluster_readx()` and
`cluster_write()`. The Linux guest writes one random file, 512 MiB by
default (`H2_TP_MIB`), from memory to a HAMMER2 volume, to ext4 and
to btrfs on two more disks, btrfs being the checksummed copy-on-write
filesystem a fair comparison needs, times each write with `fsync` and
two reads at 1 MiB and 64 KiB requests after a remount and a dropped
cache, and checks the HAMMER2 copy by hash. Each file is read once
unmeasured first: the images are files on the host, and the first read
after a write goes to the host's disk while the next hits the host's
cache, a difference of ten times that was read as the driver's before
the priming read was added. Every timed read is therefore cold in the
guest and warm on the host. DragonFly then writes a file of the same
size to the same volume and reads both files cold the same way, which
is the reference for the read rate. The host reads both layouts from
the image with `hammer2 show`, which prints every data blockref in key
order with its media offset, and reports the count of steps that are
contiguous, forward or backward, DragonFly's file being the reference
the core's allocation comment was written against. A name longer than
the inode's inline field lives in a directory entry, so the parser
resolves the name to the inode number first. Throughput is printed and
never judged; the run fails on a hash mismatch, a kernel warning, a
checker verdict, a wrong block count or a missing reading. The parser
was checked against a fixture file whose five blocks the tool lists as
four contiguous steps, and its first two runs found the tool called
without its subcommand and the name looked up in the wrong block, each
reading zero blocks for both files and failing on the count.

`H2_TP_PERF` names a perf binary on the host, and the guest's run is
then recorded from the module's load to its unload under `perf record
-a -g` on `CLOCK_MONOTONIC`, with the data and the guest's kallsyms
kept under `H2_TP_PERF_OUT`. perf maps the modules it finds when it
starts, so a recording begun before the load prints every frame of the
module as an address. The
single-writer passes print a `tp-phase` line for each timed write,
`syncfs` and read from `/proc/uptime`, which is that clock on a guest
that never suspends, so `perf report --time` reads one pass of one
filesystem. A profiled run's rates are not rate readings.

When the DragonFly guest stops answering during its leg the run fails,
and before the guest is reset `script/guest-console.sh` keeps its
screen and every CPU's registers under the fixture directory, with a
copy of the volume as it stood. That guest has no agent and stops in
its debugger on a panic, so its own log ends at the line before and
says nothing of what stopped it.

`H2_TP_WRITERS=n` splits the same total between n writers running at
once, each on its own random source and its own file, and times the
admission, the `syncfs` and the write with `fsync` the same way, for
all three filesystems. It exists because the single-writer reading does
not reach what the write path costs when several writers dirty the
volume together: the flush is where a per-block wait is paid, and one
writer rarely makes the kernel wait. The file names change with the
writer count (`big.0` upward rather than one `big`), so the read phase,
the post-remount hash check, the DragonFly leg and the layout parser
all walk the list the run actually wrote, and each file is hashed
against its own source; a run fails on any file read back wrong. Every
writer's refusal is counted and printed, and the run fails if any
writer was refused, so a full volume cannot read as a fast one.

The same script carries the race trigger for the write path's one
invariant that no check code can see, a file folio the core is reading
must not be modified. `test/hammer2-mmap-exercise.c` takes a `race`
argument beside the two modes the fixture and full-volume gates
already use: it opens eight files, maps each shared and writable, and
stores through the mappings in a loop with no bound while the parent
drives writeback over the same ranges with
`sync_file_range(SYNC_FILE_RANGE_WRITE)`, which starts writeback and
does not wait for it. That is the writer that can reach a folio the
core holds, since `write(2)` cannot (it takes `i_rwsem` exclusively and
a second writer waits) and a write fault reaches the folio through
`->page_mkwrite`, which takes the folio lock and not `i_rwsem`. The
module counts what changed under the core: the write XOP hashes every
folio it reads with XXH64 immediately before and after and increments
the read-only parameter `folio_changed` on any difference. The script
runs the trigger before it reads the counter and treats a non-zero
count as a failure, with `unavailable` read as the instrument saying it
cannot answer rather than a pass, since the counter is on the debug
kernel's module. A module built with `HAMMER2_LOCKDEBUG` on a kernel
with lockdep also carries `order_check`, the count of inode chains
modified without their order; the script prints it with lockdep's own
`debug_locks`, fails on a count above 0, and fails where lockdep is off
at the end of the run, since the check answers "held" from then on and a
lockdep report prints no line the warning count matches.

All four judge their image by the host's `fsck_hammer2` exiting zero,
and each of those verdicts now carries its negative control beside it,
on the image it judged rather than in a selftest: the same checker is
run on a sparse copy with one volume header byte complemented, at an
offset inside the first CRC section and clear of the magic and the CRC,
and must fail naming the header CRC. A checker that accepts anything, a
wrong binary on the path or a copy that landed elsewhere all read as a
pass without it. The byte is complemented rather than set, for the
reason the fixture gate's manifest control flips rather than sets. The
matrix's torn cell is the same control in live form and keeps it. Three
pass strings were also found to match over an empty population, zero
files checked with zero mismatches and zero unreadable entries out of
zero, and the counts are now asserted with the verdicts.

## Space a remove does not free, until the scan runs

`script/bulkfree.sh` measures the one thing a store's garbage
collection depends on that no other run had exercised: on
HAMMER2 a remove frees nothing. The freemap is rebuilt by a scan,
`HAMMER2IOC_BULKFREE_SCAN`, which the port carried and answered and no
run had asked for, and the scan is two passes by design: the first
moves a block nothing references from allocated to staged, the next
frees what stayed staged, which is what lets a pass run beside
writers without a transaction. The Linux guest mounts a fresh 2G
volume, writes `H2_BF_MB` one-megabyte random files, removes them,
reads the free count after each step, runs `hammer2 bulkfree` twice
with a sync between and captures the pass statistics the kernel
prints for each, then writes the set a second time and removes it.
The remove leaving the count where it was is the run's own control:
if the count had moved at the remove, the scan would not be what is
measured. DragonFly mounts the result and runs one pass, which stages
the second set and should free nothing if this side's two passes
were complete; its checker and the host's run after each side with
the usual negative control. The first run asked for one pass, read
nothing freed, and watched DragonFly's pass free the set, which is
the second pass doing its job and the harness's misreading, so the
script says two passes where it says scan. `README.status.md` has
the readings.

## Listing a fixture, and what a clean run does not say

The fixture under `~/Projects/systems/linux_hammer2-data/fixtures/tree` is five paths: a
file, a symlink, a directory, a directory inside it and a file inside
that. It is deliberately deeper than one level, because the defect that
`->iterate_shared` found was invisible at the root: the mount root holds a
reference through `pmp->iroot` that a subdirectory does not, so an
unbalanced reference count only shows below it.

Attach the image as a disk rather than through a loop device. The Artix
guest's kernel is configured by `localmodconfig` against its own loaded
modules, which trims `CONFIG_BLK_DEV_LOOP`, and a virtio disk exercises
the 7.3 device-open shim as well:

    virsh attach-disk artix-s6-kde ~/Projects/systems/linux_hammer2-data/fixtures/f1.img vdb \
        --targetbus virtio
    mount -t hammer2 -o ro /dev/vdb@TEST /mnt/h2
    find /mnt/h2

The attachment is live and not persistent, which `virsh dumpxml
artix-s6-kde --inactive` reports by not naming the image at all. It
survives `virsh reset`, which is why a run of resets can pass without the
disk ever being in the domain's stored configuration, and it is gone after
a shutdown. Add `--persistent` to keep it, or expect to attach it again.

A `find` is the check worth running rather than one `ls`, since it walks
every directory and reaches each one through a lookup on its parent. At
`e76ad21` it returns all five paths and exits 0, `umount` and `rmmod` both
return 0, and kmemleak reports nothing after a scan.

Two results in that run were floors and not failures: reading a file
returned `EINVAL`, `->read_folio` not being written, and `readlink` on the
symlink returned `EINVAL`, `->get_link` not being written, so `ls -l` on
a directory holding a symlink exited 1 while listing correctly. Both are
written since. A symlink's target is file data on this filesystem, so
`->get_link` is `page_get_link()` over the same `->read_folio`, which is
how the DragonFly and NetBSD ports read it too, through
`hammer2_read_file()`. The fixture gate's `# link target relpath` rows
are the check, `f1` carrying the one symlink the fixtures hold.

A clean lockdep run on this meant nothing until 0.4.3: every chain lock
took its class from one `init_rwsem()` call site, so lockdep reported
recursion at the first mount and cleared `debug_locks`. Every lock now
carries a class and a nesting level, `doc/history/verification-record.md` records the
measurement, and the fixture gate reads `debug_locks` before its first
mount and after its last unmount and fails if it dropped.

## Build against mainline, test against the kernel that ships

The port claims to build against an unpatched Linux, and it runs on the
kernel the consuming distribution actually ships, which is built with its
own configuration and optimization. Those are two claims and the version
pin cannot separate them, since it compares `VERSION` and `PATCHLEVEL` and
a patched tree satisfies it exactly as mainline does. Run both and record
both lines:

    bash script/test-syntax.sh
    KDIR=<the shipping kernel's build tree> bash script/test-syntax.sh

The first takes the unpatched tree, preferring it over a patched one at the
same version, and searches `/lib/modules/$(uname -r)/build`, then anything
in `H2_KERNEL_TREES`, then `$HOME/Projects/systems/kernels/*`, then the store. The second
names the shipping kernel deliberately.

The shipping kernel is Saxum's own build, `7.3.0-rc1-saxum`, compiled from
CachyOS 7.3-rc1 with `-march=znver4` and BBR3. A stock distribution kernel
from a binary cache is not a substitute for it: it measures a configuration
nobody here runs. That kernel's `-dev` output is in the store and the
module builds against it:

    make KDIR=/nix/store/<hash>-linux-x86_64-unknown-linux-gnu-7.3-rc1-dev/lib/modules/7.3.0-rc1-saxum/build

It is built with clang 22 and thin LTO, so kbuild has to be told
`LLVM=1` or gcc rejects four of the kernel's own flags; the module
Makefile reads `CONFIG_CC_IS_CLANG` from the tree's config and adds it,
so the line above is enough. The result carries vermagic
`7.3.0-rc1-saxum` and loads on nothing else. No guest boots that kernel
yet; the Saxum server edition, which will, was not built when this was
written, so the fixture gate runs on `artix-s6-kde` at `7.3.0`,
the tree `KDIR` names. The store's `7.3.0-rc1-cachyos` figures are a superseded
measurement rather than a standing requirement.

Both the header line and the summary line carry the release string and
either `mainline` or `patched`, read from the tree's `EXTRAVERSION`:
anything left after stripping a leading `-rcN` was added by whoever built
the tree. A kernel built here with its own optimization carries a suffix
too and so classifies without being named.

The summary line is the one that gets quoted into a document, which is why
it carries the tree rather than the release series alone. A quotation that
named only the series was written into `README.status.md` describing a
mainline tree while the run behind it had used the store's patched one.

The same distinction applies to the module. `make KDIR=<tree>` writes the
tree's release into `vermagic`, and a module built against one kernel is
refused by another before any of its code runs, so the runtime test needs a
module built against the kernel it will be loaded on. The shipping kernel's
module directory is its release string, `7.3.0-rc1-saxum`, and installing
modules anywhere else leaves them where the running kernel does not search.

Building against that kernel inherits its flags through kbuild, including
`-march=znver4`, so the resulting module requires a Zen 4 host.

## Getting a kernel newer than the distribution ships

The kernel of record moves faster than any guest in the fleet, so testing
against it means installing a kernel rather than finding one. Two routes
are known to work and neither needs a kernel build.

Fedora carries the current stable series and the development series side by
side, and its kernel packages have shallow enough dependencies to install
across a release. Both of the kernels this port has been loaded on came
from there, into a guest that was running Fedora 44:

    # dnf --releasever=45 --enablerepo=updates-testing -y \
        install kernel-7.2.3-300.fc45 kernel-devel-7.2.3-300.fc45
    # dnf --repofrompath=raw,https://dl.fedoraproject.org/pub/fedora/linux/development/rawhide/Everything/x86_64/os/ \
        --repo=raw --nogpgcheck -y install kernel-<exact-nevr> kernel-devel-<exact-nevr>
    # grubby --set-default /boot/vmlinuz-<version> && reboot

Name the exact version. `dnf install kernel` against a repository that
already has some kernel installed reports `Nothing to do` and exits 0,
which reads as success and installs nothing. List first, with
`list --showduplicates`, and install what the listing names.

Installing across a release upgrades what the kernel package depends on.
The 7.2.3 install above pulled Fedora 45's glibc, gcc and openssl into a
Fedora 44 guest. That is fine for a disposable test guest and is worth
knowing before doing it to one that is not.

The second route is the `chaotic-cx/nyx` nix flake, which packages the
CachyOS kernels and had a cached 7.3-rc1 build on 2026-09-03. It is a
substitution rather than a build. The CachyOS pacman repository is a
different channel with its own cadence and had no 7.3 kernel on the same
day, so a reading of one says nothing about the other.

## Every COULD-NOT-RUN branch, driven

An error path nobody has driven is an untested branch wearing the costume
of a safety net: it reads as defensive prose rather than as code, so it is
the last thing anyone thinks to exercise. Every such branch was driven on
2026-08-26, in a scratch copy of the tree, by removing the input each one
names, except where its row gives another date and means. The count is deliberately not written here: it would be a second
claim about the same population as the table below, with nothing checking
it, and this file has already recorded one instance of a count and a list
disagreeing. Read the table.

| gate | branch | how it was driven |
|---|---|---|
| `test-citations.sh` | no `doc/*.md` | the directory moved aside |
| `test-citations.sh` | no `file:line` row in a table | by its own selftest, on a clone whose living document holds a prose citation and no table and whose dated records hold two function rows, reading exit 2, and exit 1 once one of those rows fails |
| `test-citations.sh` | no prose citation of the source in the living documents | by its own selftest, on a clone whose one row cites a file under `src/` with no extension, which the prose half leaves alone, reading exit 2 |
| `test-citations.sh` | the rot check dates no cited line | by its own selftest, a git shim whose full blame answers nothing with status 0, on a clone with no other failure, and one whose blame answers a line that dates nothing, on the clone with nothing wrong, each reading exit 2 |
| `test-citations.sh` | a shallow clone, no rot check | by its own selftest, on a clone of depth 1 of the scratch history |
| `test-citations.sh` | a configured `blame.ignoreRevsFile` that does not exist, no rot check | by its own selftest, on the scratch history's clean clone, reading exit 2 |
| `test-citations.sh` | a configuration on which `git show`, `git log -p` or `git diff` of the script exits 128, no citation read | by its own selftest, `log.diffMerges=false`, `core.maxTreeDepth=0` and `index.threads=zz-bogus` configured on the main scratch clone and `core.bigFileThreshold=zz-bogus` on the clean clone, whose objects are packed, each reading exit 2, the read it stopped named and no failure line |
| `test-citations.sh` | a configuration on which `git blame` exits 128, no rot check | by its own selftest, `blame.date=zz-bogus` configured on the scratch history's clean clone, reading exit 2 and no blame read as a failure |
| `test-provenance.sh` | no origin clone, so no carry re-verified | `H2_CLONE_DIR` pointed at a path that does not exist, with an `identical` row in the CSV |
| `test-provenance.sh` | no `git`, so the document carry's reassembly is not hashed (`UNVER`, exit 2 under `--doc-carries`) | `PATH` without `git`, 2026-11-12 |
| `test-history.sh` | not a repository | `.git` moved aside |
| `test-history.sh` | no changelog | the file moved aside |
| `test-history.sh` | no current-state document | every `.md` outside `CHANGELOG.md` and `doc/history/` moved aside |
| `test-history.sh` | a document names a version that is not the newest row's | `0.9.25` changed to `0.9.24` in `README.status.md` |
| `test-history.sh` | the state-sentence matcher stops matching | its pattern altered in a scratch copy of the gate, which the built-in control catches |
| `test-history.sh` | a document names a commit no branch at HEAD reaches | the eight hashes of the 2026-10-03 replay restored in `doc/history/verification-record.md`, read as 8 bad; the moved hash left in `doc/checkpatch-baseline.txt`, read as 1 bad |
| `test-history.sh` | the check stops counting or reads membership inverted | the control commit on every run; a scratch copy with the count's increment removed and one with the membership grep inverted each fail the control |
| `test-inventory.sh` | no `src/sys/fs/hammer2` | moved aside |
| `test-absence.sh` | the population is empty | `doc/` and `src/` moved aside |
| `test-absence.sh` | no claim matched, so the pattern has stopped | the phrase it matches renamed in a scratch copy of the gate |
| `test-absence.sh` | a claim naming a symbol that IS defined | `hammer2_chain_lookup()` and `hammer2_chain_scan()` appended to `README.porting.md`, the second wrapped across two lines |
| `test-absence.sh` | a claim naming a `->method` that IS wired | `--selftest`, on a fixture tree rather than on this repository |
| `test-absence.sh` | no `->method` claim matched, so that pattern has stopped | `--selftest` |
| `test-inventory.sh` | no `test/` | moved aside |
| `test-doc-prose.sh` | a finding in a root document | a British spelling appended to `README.md` |
| `test-doc-prose.sh` | the population narrowed back to `doc/` | the file list filtered in a scratch copy of the gate |
| `test-checkpatch.sh` | no baseline | moved aside |
| `test-checkpatch.sh` | no `checkpatch.pl` | `CHECKPATCH` at a path that does not exist |
| `test-checkpatch.sh` | no perl | a `PATH` assembled from store paths holding none |
| `test-vectors-contract.sh` | a vector file missing | moved aside |
| `test-shim.sh` | no compiler | `CC` naming one that does not exist |
| `test-syntax.sh` | no kernel build dir | `KDIR` at a path that does not exist |
| `test-posix.sh` | no shell realized | `H2_DASH` and `H2_BUSYBOX` at paths that do not exist |
| `test-doc-prose.sh` | no vale | a `PATH` holding none, driven 2026-09-02 |
| `test-fixtures.sh` | no image, no guest, no `KDIR` | each driven by pointing the variable at a path that does not exist |
| `test-fixtures.sh` | a manifest that does not match the media | one hash altered in `f5.manifest`, which failed the image and named it |
| `test-fixtures.sh` | the comparison itself cannot fail | `--selftest`, and a per-image control on every run |
| `test-fixtures.sh` | a module built for another kernel | the default `KDIR`, which is the host's, against a guest at the kernel of record, 7.3.0-rc1 when driven |
| `test-fixtures.sh` | a sanitizer report that turns lockdep off | its first run on the KASAN kernel, which failed on lockdep's state and printed nothing, since the report it looked for was lockdep's own; it now prints a KASAN or UBSAN report beside the two lockdep forms |
| `test-fixtures.sh` | a guest busy with another hammer2 user | a module held by a mounted volume, which the gate read as a module that did not load and refused a push beside a soak; the gate now reports could-not-run when the module is still listed, and the unchanged gate against the same guest still fails |
| `test-enospc.sh` | a lockdep shutdown that no captured banner attributes | nothing; the run counted every shutdown as the cycle it was written for, and now reports the banner and exits 2 when none names it |
| `test-enospc.sh` | a run against a guest still holding a wedged module | its own second run, which reported five failures about a filesystem that had never mounted; the setup steps now report themselves and exit 2 |
| `test-enospc.sh` | a guest listed running that never answered ssh | the host load average, twice, with nothing about the guest; the refusal now prints every vCPU's instruction pointer, the disk requests over three seconds and whether the guest agent answers, read from outside before the exit trap shuts the guest down |
| `root-boot.sh` | a boot that never mounted the volume | a second boot against a label the volume does not carry, which stops at the mount and does not reach PID 1 |
| `root-boot.sh` | a checksum comparison that cannot fail | its first run, where an unanchored `sed` made the two sides unequal by construction |
| `test-fixtures.sh` | an ioctl that answers with the wrong errno | the recorded results, which caught EOPNOTSUPP where Linux wants ENOTTY on the first run |
| `test-fixtures.sh` | a scan that returns success having read nothing | the PFS and volume counts, which must be non-zero, and which caught a zeroed capacity |
| `test-fixtures.sh` | more images than there are target names | 26 manifests with an image beside each, which reports the ceiling rather than attaching over the last |
| `test-fixtures.sh` | a seek on a corrupt file that loads the block it skips | the seek's scan asking `HAMMER2_LOOKUP_ALWAYS`, which failed SEEK_HOLE at 0 and both seeks at the altered block and failed `f9`, 2026-11-05 |
| `test-fixtures.sh` | a failed read that leaves the rest of its block up to date | a build that ends a failed block's sibling folios as if the read had filled them, which exited 1 on `f9` alone with "blocks 2 refused 0 partial 1" while the file's own read still failed EIO, 2026-11-28 |
| `test-fixtures.sh` | a seek probe that did not build | the probe's source path broken in a frozen copy, which failed `f9` by name, 2026-11-05 |

All exit 2 and name what was missing. Two defects fell out of driving
them: `test-shim.sh` was the only gate whose message omitted the
`COULD-NOT-RUN` prefix, so anything scanning output rather than status
would have missed it; and `test-posix.sh` had no way to reach its own
no-shell branch, because the store lookup finds a shell on any machine
that has one, which is why the override exists.

**An absent tool must decline, never pass.** A probe whose success is
cheap to satisfy trivially - an absent binary above all - reports a clean
run having examined nothing, and the summary looks identical either way.
Measured 2026-08-26 by naming a compiler that does not exist:
`test-shim.sh`, `test-syntax.sh` and `test-vectors-contract.sh` each exit
2 and name what was missing, and the vectors gate says which half it still
completed. `test-checkpatch.sh` exits 2 with `no perl` under a `PATH`
assembled from store paths for coreutils, sed, grep, diff, awk and bash,
which contains no perl.

That fourth one was first recorded as UNVERIFIED, on the grounds that
emptying `PATH` breaks the shell and perl cannot be hidden by directory
because it shares one with everything else the gate needs. Both facts are
true and the conclusion was wrong: a nix machine keeps each tool in its
own store path, so a `PATH` without perl is assembled rather than
subtracted. A record that something cannot be checked is a claim about
an instrument and decays like any other. The form that survives is
UNVERIFIED BY THIS ROUTE with the route named, so that the next reader
can see which route was asked and whether another exists.

Exit 2 from any gate here means the instrument could not run: no
compiler, no kernel headers, no `checkpatch.pl`, or a population that came
back empty. That is not a verdict on the code, and it should not be
recorded as a failure.

`test-vectors-contract.sh` belongs to neither group. It
asserts that this repository still keeps the promises the next section
describes: the `-DXXH_VECTORS_CONTROL` hook, the uppercase hex constants,
the `printf` that writes `Castagnoli ... MATCH`, and the `printf` that
opens a line with `XXH64` and carries `want`. Where an xxHash is
available to link against it also runs the vectors and requires exit 0,
then compiles with the control define and requires nonzero, because a
status only ever observed as 0 is not tested. That run is also where the
wording is read out of the program's own output rather than only out of
its source, since stdout is the surface the consumer reads: a `printf`
left in the file but reached under a condition that never holds passes
every source check and prints nothing. It carries a negative
control that runs every time: a lowercased copy of the file must fail the
comparison, since a case-sensitive check and a case-insensitive one look
identical while both are passing, and only the case-sensitive one catches
the defect that actually happened.

Every pattern in it is anchored on the code rather than on a token. These
files describe their own contract in comments, so a check for
`Castagnoli.*MATCH` matched the comment quoting it and stayed green after
the `printf` was deleted. That was found by running the control, not by
reading the gate.

## A full volume

`script/test-enospc.sh` fills a 2 GiB volume until the first write fails,
calls `sync(2)`, and reads `debug_locks` on both sides of each step. The
circular lock dependency it was written to reproduce is fixed, so is
the fault that left the module unremovable after a fill, and so is the
held lock freed during the fill that it captured whole once it kept its
log. It records what `fsync(2)` on the last written file and
`syncfs(2)` on the volume return after the fill, with the error text
kept, because an exit status of 1 from a missing path and one from a
failed sync read the same. It hashes every file as it writes it, off
the volume, drops the page cache after the sync and checks every file
from the media, printing the intact and damaged counts together so a
check that read nothing cannot pass as one that found nothing wrong;
that check is what found a fill losing nearly all of itself.
Before the fill, on the volume with room, it remounts read-only with
the folios of a shared mapping dirty: a file made and synced, written
through the mapping (`test/hammer2-mmap-exercise.c`, mode `nosync`) and
released with no `msync`, then `mount -o remount,ro`, and the completed
writes of the guest's device counted over 5 s with the flusher's expiry
and interval at one second, which must read 0; the same window read
first on a second file with no remount must see a write, or the zero
proves nothing.
`H2_ENOSPC_FILES=n` caps the fill short of full, which is the control:
a volume with room must read back everything it accepted, or the check
is what is broken. Free space is read after the sync, because the write
path refuses a fill while statfs still shows the space its dirty pages
will take; the free count is printed beside it, since statfs subtracts
the whole reserve and reads zero for anything under a twentieth of the
volume. Around that sync it reads the freemap's two allocation
counters, the bytes handed out for data and for everything else,
which the module exports as `alloc_data_bytes` and `alloc_meta_bytes`,
and after it prints the last refusals the write entry put in the
debug log, each with the free count and the dirty bytes it judged by,
the module's debug prints being on for the run; what the sync took
against what the count promised is read from those lines, beside the
count of data blocks given new media, the blocks filled around a
folio smaller than the block, the block folios the write entry could
not allocate, and the guest's free pages by order. The image
of a failed run is kept beside the next run's as `enospc.img.failed`,
since its freemap, read on the host with `hammer2 freemap`, is what a
loss is diagnosed from. After the fill it writes 128 KiB through a shared mapping of
a file sized while there was room, with `test/hammer2-mmap-exercise.c`
in its `existing` mode, and 128 KiB through `write(2)` into another
such file. Each write fault prints its verdict with the folio's size,
the dirty count it was judged on, the free count and the reserve, and
the run fails unless every verdict is the reserve's on those numbers,
the exerciser's exit is the last one's, and a store that completes
has admitted folios summing to its 128 KiB, since each folio is
judged once; a refusal at the fault is a `SIGBUS`, 135 from the
guest's shell. The fill ends in 64 KiB
pieces, which leaves less than the write's 128 KiB above the
threshold and can leave more than the single page a fault charges, and
the cheap dirty count leaves out fewer than `WB_STAT_BATCH` pages per CPU,
the mapping's own among them. The counter's error is
`2 * nr_wbs * nr_cpu_ids * WB_STAT_BATCH` pages and grows with the CPU
count, so on a machine with many CPUs it can exceed root's half reserve
on a small volume; the gate therefore judges near-threshold verdicts on
the exact sum, which walks every counter and is taken only near the
threshold, so an admission inside the error is overturned. Before the
exact sum, on the one-sided check, the mapping was admitted where
`write(2)` was refused on some runs: one of the 42 runs kept before the
check changed, at `05ea2e05`, 62260 bytes above root's threshold, and
without the sum a pinned burst on every CPU was admitted 527564 bytes
into root's half reserve in three rounds. The check now requires the
mapping's refusal wherever `write(2)`'s is, and its admission nowhere
the exact sum refuses one. The reserve refuses a user with twice
the free space it refuses root at, so `H2_ENOSPC_USER=1` runs the fill
and both probes as `nobody` under `setpriv`, `H2_ENOSPC_MODARGS` is
handed to the guest's `insmod` so `io_buf_only=1` puts the whole fill
through the DIO layer's block buffer and its bio writes, and, with
`H2_LOCKDEBUG=1`, `fail_alloc_after=N` has the freemap allocator refuse
every allocation past the Nth, which is how the paths behind an
allocation failure are run now that the reserve keeps a fill from
reaching one, `fail_alloc_count=M` bounds that to M refusals, after
which the knob clears itself, `fail_alloc_seen` is the allocator's running
count, which advances only while the knob is set and is written to begin a
count again, so that a harness refuses the k-th allocation of one call
alone, `fail_alloc_dev` is the `st_rdev` of the one device that counts and
refuses, 0 for all, and `limit_dirty_inodes` is the count of unwritten inodes at which a
call that changes something waits for the syncer, sized from memory at load
and lowered by `refused-writes.sh` to put that wait beside a refused sync;
that build prints every chain still allocated at the
unload, with its type, key, references, flags and parent; `debug_hpanic=1`
has the mount helper call `hpanic` so the fault path is exercised on
demand, and `debug_hpanic=2`, on the same debug build and writable
after loading under `/sys/module/hammer2/parameters/`, has `sync_fs`
call it on the second call after the knob is set, which is the first
`sync(2)` once the knob is set after an earlier sync, so what that
earlier sync wrote is on the media and what comes after the fault is
not: `script/hpanic-contain.sh` is that reading, twenty files synced,
the knob set, twenty more written, a hard stop, `fsck_hammer2` on the
host and the two counts at a remount, run once with the knob and once
with `H2_KNOB=0` as the control, and on 2026-09-07 it read 20 and 0
with the knob and 20 and 20 without; `debug_hpanic=3` fires once from
`hammer2_base_insert` on the next block-table insert, and the same
script with `H2_KNOB=3` is the acceptance reading for the returning
`hpanic`: the guest pauses after its first sync so the host can copy
the image, then the knob, one file, a `sync` that must fail with
`EIO`, a create that must be refused, the mount options, `umount` and
`rmmod`, the device hashed through `O_DIRECT` before and after, the
log counted for `BUG`, oops and `WARNING` after the unload, the one
warning being `hpanic`'s own and a second failing the run, as one
does in either hard-stop run on the boot after the stop, and the host
names each 64 KiB block that differs from its copy; `H2_ACCEPT_CONTROL=1
H2_KNOB=0` runs that sequence without the fault. On 2026-09-07 the
reading was `EIO`, refused, `ro`, 0, 0, identical, `fsck_hammer2`
clean and no block changed, against the control's 0, 0, `rw`, five
blocks changed; the two runs before it, which read the device
changed and the freemap leaf's check bad, are what found the block
device's own writeback and the header write, recorded in
`README.porting.md`; and every run reads both
thresholds after the sync with one 64 KiB write as the user and one
as root: the user is refused in either mode, root is accepted after a
user's fill and refused after its own, and a run where root reads the
same either way has one threshold where the driver claims two. The
readings sit after the sync because the refusal counts dirty pages,
and writeback between two writes moves that count by more than the
gap between the thresholds; after the sync the pages are allocated
blocks and what is free is under the fill's threshold plus one step.
They take fresh names: the first run reused the name the refused
user write had left behind, and the guest's `fs.protected_regular`
had the VFS refuse root that open, `EACCES` on a file another user
owns in a sticky world-writable directory, which read as the reserve
refusing root. Every run prints the source hash it was built from,
with a dirty mark.
`doc/history/verification-record.md` carries the account.

It became a gate after ten clean runs on the build that passes it,
across three shapes of the instrument, all in the account. It exits 2
without a guest, like `test-fixtures.sh`, so a push from a machine
without the fleet reports it as not run rather than as passed. Its
first run as a gate found that its readings named only the faults it
was written for, so the warning from the compaction daemon that the
file mapping did not implement folio migration sat in 39 of 62 kept
logs and every one read as clean. It now counts every `cut here` line
in the capture as a kernel warning, prints the first, and fails on
one; the selftest holds the pattern against the line the kernel
prints. Every WARN prints that line, whichever subsystem it is from,
so a warning the readings do not name is still counted. The count is
scoped to the capture after the module loaded, because the capture is
the ring from boot and the first run of the count found the guest
kernel warning for itself there, a DMA allocation in the USB host
controller during boot, untainted and before the module. When the
count is not zero the first warning's trace is kept in the log, which
the run that found that one had not done.

A debug build logs each PFS as it is freed and each one the teardown
syncs, unhashed with `%px` so the addresses can be compared against the
one an oops prints. That is what turned "a chain points at a freed PFS"
from a reading of the code into a matched address. It is behind
`HAMMER2_LOCKDEBUG`, so a normal build carries neither the print nor the
raw pointer.

Two readings around that fault were wrong in the same way and are worth
naming, because the shape recurs: they took the first match in the whole
log rather than the one belonging to the oops, so a healthy run reported
a faulting instruction and a faulting register out of a page-allocator
warning printed long before, and did it while reporting no oops at all.
They are scoped to the oops now.

The reproducer carries its own control now, which every gate in this
tree had and it did not. `sh script/test-enospc.sh --selftest` checks each
reading in three directions against a line the kernel really prints: the
pattern must match that line, must not fire on a healthy run's log, and
must appear in the half of the file the run actually uses. That last one
matters because the remote block is one quoted string and cannot share a
variable with the host half, so the patterns are copies and copies drift.
The check searches the file with its own block stripped out, since a
search whose pattern sits in its own command line finds itself: the first
version did exactly that and would have passed for ever. The control runs
at the start of every real run rather than when someone remembers it,
because a reading that has quietly stopped matching is the failure this
script has actually had, three times.

A batch also refuses to continue if the script changed underneath it.
Every iteration re-reads the file, so an edit made while a batch is
running silently changes the runs after it, and a half-written file gives
them a syntax error that the tally scores as a driver failure. Two runs
of a six-run batch were lost that way before the checksum existed.

The capture window used to close before the thing being measured. The
run streams `/dev/kmsg` from before the module loads, and it stopped that
stream immediately after the `sync(2)`, which is several steps before the
unmount: every message the unmount produced was therefore invisible, and
readings taken after it were reading a log that had already ended. The
first batch to ask what the module still held reported, on four runs
whose `rmmod` had succeeded, that `->kill_sb` never ran,
which cannot be true and is what exposed it. Reading the log never
required stopping it, so the capture now runs on until the unmount is
over, and it runs unbuffered, because `cat` block-buffers to a file and a
line printed during the unmount can sit in that buffer while a grep for
it reads as a line never printed. Which form ran is reported per run.

What the module still holds is now printed by the driver rather than
inferred. `hammer2_assert_clean()` reads the four allocation counters on
the unload path, which a module that will not unload never reaches, so
the one failure they would explain is the one they could not report.
`->kill_sb` prints them too, unconditionally: that function runs only
when the superblock is actually destroyed, so a failing run with no such
line says the superblock is pinned rather than that the counters were
clean. Printing only a nonzero count would have made those two cases
produce the same silence, which is what the first version of it did.

Both of those are intermittent, which makes a single run the wrong
instrument: it answers about itself and nothing else. `H2_REPEAT=n`
runs the whole thing n times and tallies pass, fail and could-not-run,
printing per run the readings that tell the two apart, so an intermittent
fault is a rate rather than an anecdote. Each iteration resets the guest
first, because a guest left wedged by one run costs the next one as well:
three runs were spent that way before this existed. The tally asserts it
counted as many outcomes as it ran, so a loop that lost one cannot report
a clean rate.

One reading it no longer takes on trust is the unmount. For several runs
the script judged the unmount by the exit status of the `umount` process,
which is killed on these runs by something outside the script, and read
that as an unmount that never finished. It asks whether the filesystem
went away instead, and on the runs where it has asked, the filesystem
went away every time.

Every other write measurement in this tree was taken on a volume with
room in it, which is why this went unfound through the whole write path,
the crash matrix and the round trip. A filesystem's behavior when it
runs out of space is its own surface.

Reading the report is the part the script had to be rebuilt for. It
streams `/dev/kmsg` to a file for the whole run and prints what it
derives from the log before it attempts the unmount, because the ring
wraps before a fill ends and a bad unmount is where the evidence is
lost. Five reproductions before that produced no readable report. The
capture is `doc/enospc-lockdep.txt`, which records a defect since fixed
and says so in its own first line, because a file holding a lockdep
report reads as current behavior to anyone who opens it.

Two things it now refuses to assume. Reports are counted by banner
occurrences rather than by lines matching `DEADLOCK` or `circular`,
which counted one report as three. And `debug_locks` reading 0 is not
taken for the cycle on its own, since an unlock imbalance, a held lock
freed and three lockdep resource ceilings read the same there: the run
reports which banner named the shutdown, and a shutdown it cannot
attribute is COULD-NOT-RUN rather than a confirmation.

The instrument the defect needed is in the tree rather than rebuilt each
time. `HAMMER2_LOCKDEBUG=1` on the make line compiles
`hammer2_dbg_held_chains()` live, which walks the calling task's held
locks, resolves each chain lock back to its chain and prints the type,
key, class, recursion depth and `lockcnt`. Unset, every call compiles
away and the module carries no symbol for it, which is checked by
building both ways. `H2_LOCKDEBUG=1 bash script/test-enospc.sh` builds with
it and summarizes what it printed.

Two designs it deliberately is not, both of which were built and both of
which read as evidence while carrying none: one recording the acquire on
every lock, which names where a chain was last locked rather than where
the live one came from, and one clearing that record on unlock, which
erases it for a counted lock that is still held. This one
reads `CONFIG_LOCKDEP`'s own held-lock records, so it cannot disagree
with the report it is being used to explain, and it prints nothing when
nothing is held: a quiet run is the absence of a finding rather than a
passing one.

Its own first two runs failed on the script rather than on the driver,
and the second is the interesting one. A guest left wedged by a previous
run of this same script cannot load the module, and every check after
that reported a failure describing a filesystem that had never been
mounted. The setup steps now report themselves and the run exits 2, so
the state this script leaves behind is told apart from the defect it
exists to find.

## The full volume on DragonFly

`script/dfly-enospc.sh` runs the same fill on the DragonFly guest, against
the tree the patches under `doc/upstream/` are written for, so a defect
this port finds in carried code can be shown on the code's own kernel
before it is filed. It needs a kernel built from DragonFly source with
two sysctls added to `hammer2_freemap.c`, `vfs.hammer2.fail_alloc_after`
and `vfs.hammer2.alloc_count`, which `doc/upstream/README-provenance.md`
describes; on the release kernel the allocator never refuses and the run
says so. The refusal is lifted after `H2_KNOB_LIFT` seconds, 120 by
default, because a refusal left in place on DragonFly wedges the syncer
on the buffers it cannot write and the fill never reaches the unmount.
The reading is the writers' last error, the file count before and after
a remount, the kernel messages the fill produced, and fsck; its two runs
so far are recorded in the provenance document beside the patch they
verified.

## The volume as a root filesystem, from the tree

`script/root-boot.sh` is the boot as a script. It formats a 4 GiB image
with `newfs_hammer2`, builds the module, and uses the guest to put a
static init on the volume and to run two checks the guest is needed for:
a binary copied onto the volume and executed from it, and a 128 KiB
file, two of this port's 64 KiB folios, written entirely through a
shared writable mapping and `msync`ed, then compared on media after
`drop_caches` and again after a fresh mount. It then boots
`qemu-system-x86_64` directly, with an initramfs holding the module and
that same init, which reads `root=` from the kernel command line,
mounts the volume, moves the mount over `/` and executes `/sbin/init`
from it. Six lines of the boot's own transcript are required, from the
module load to PID 1 writing and reading back and remounting read-only.

The control is a second boot against a label the volume does not carry,
which must fail at the mount and must not reach PID 1. It is placed
there because every claim the first boot makes rests on that mount, and
because the boot narrates itself: a check that grepped only for the last
line would pass against a kernel that mounted nothing.

Its first run failed on a defect in the script rather than in the
driver. `sed -n 's/^mapped sum //p'` also matches the `mapped sum after
remount` line, so the first checksum came back as two lines and could
never equal the second. Both patterns are anchored on the whole line
now. This is the shape rule 24 names: a matcher that reads more than it
means, in a comparison that can only fail.

It exits 2 without `qemu-system-x86_64`, `/dev/kvm`, `cpio`,
`newfs_hammer2`, a kernel image or the fixture directory, and it names
which. `KDIR` supplies the kernel image by default, so it wants the
kernel of record and not the host's headers; `H2_BZIMAGE` overrides.

What it does not show is a distribution. Nothing on the volume but the
init has ever run: no service manager, no package manager, no
shared-library loader.

## What was falsified, and when

A fixture is not shown to work by its own green run, and reading a fixture
you just wrote is the least reliable way to answer whether it tests
anything. So each of these was run against the defect it exists for rather
than merely run. This is a LIST OF WHAT WAS DONE, not a claim that
everything has been done: an "every check has been falsified" sentence is
a claim about a population that grows, so it would be false the moment a
check is added rather than eventually, and nothing would notice. A new
check comes with the run that showed it failing, added here.

| falsified on | check | how |
|---|---|---|
| 2026-08-26 | `xxh64: -DXXH_VECTORS_CONTROL hook present` | the `#ifdef` replaced with `#if 0`, comment left in place |
| 2026-08-26 | `xxh64: constants uppercase` | the constant lowercased |
| 2026-08-26 | `xxh64: HAMMER2 seed uppercase` | that constant lowercased separately, because sharing a code path with something falsified is not being falsified |
| 2026-08-26 | `crc32c: a printf writes 'Castagnoli' then 'MATCH'` | the `printf` reworded, comment left in place |
| 2026-08-26 | `xxh64: a printf opens with XXH64 and carries 'want'` | the prefix renamed to `XXHASH64` in the source |
| 2026-08-26 | the wording negative control | the `printf` line stripped from a copy, which must stop the pattern matching |
| 2026-08-26 | `the output opens lines with XXH64 and carries 'want'` | the `printf` guarded by `if (0)`, so the source check passes and stdout is empty. Falsified separately from the source check for that reason: under a rename the gate exits on the source failure and never reaches this one |
| 2026-08-26 | the vectors negative control | the shared `matches()` made case-insensitive |
| 2026-08-26 | `an overridden run says so in its summary` | the override warning deleted, and again partially |
| 2026-08-26 | `a UAPI-shaped tree claiming 7.2 is COULD-NOT-RUN` | a `version.h` fallback added, the improvement a later maintainer plausibly writes |
| 2026-08-26 | the checkpatch selftest | the `sha256` mismatch text deleted |
| 2026-08-26 | `posix`: each shell rejects a probe | every probe body replaced with `echo`, which reports the shell inert |
| 2026-08-26 | `posix`: a plain script is accepted | the plain script made unparseable, which reports a clean result unreachable |
| 2026-08-26 | `test-checkpatch.sh` declines without perl | run under a `PATH` assembled from store paths holding no perl |

**A DATE REPAIRS AGING AND NEVER FALSIFICATION**, and the two get treated
as one thing. A dated completeness claim still says something false the
moment the population grows: the date stays true while the sentence stops
being, so nothing about it looks stale. That is why this is a table of
what was done rather than a dated sentence about everything.

**No gate derives this table, and that is deliberate.** The population is
checks inside scripts. Counting invocations by grep is the
hand-maintained-list defect one level up wearing a regex, and running
every gate from inside another gate to read its printed count couples the
gates for a claim that is documentation rather than behavior. Written
here rather than settled in conversation, because a decision not to build
something is invisible to the next reader unless it is in the tree they
grep. The specification repository reached the same answer about its own
typed list for a better reason: extensionless documents have no extension
to enumerate on.

The syntax selftest's second direction, that an unoverridden run carries
no override warning, was left out of that table while it was vacuous: with no
kernel of record installed, an unoverridden run is COULD-NOT-RUN and carries
no warning either way. It stopped being vacuous on 2026-08-26, when such a
run began really compiling.

## Run from outside this tree, by a gate in another repository

A test file nothing runs reads exactly like a test file that passes, so
these two were written up on 2026-08-26 as staged and unrun. That was
wrong within the hour, and wrongly reassuring in the direction that costs
most: no gate HERE runs them, and Saxum's
`scripts/test-hammer2-checkalg.sh` compiles both, against the FreeBSD
port's vendored `xxhash` and its `icrc32.c`, reaching this tree through
`LINUX_HAMMER2`. The sweep that concluded "run by nothing" searched this
repository only, which is the whole of the mistake: a consumer one
directory over answers a question no local grep can.

**What that makes them.** Four things are an interface with a consumer that
cannot be seen from here: the exit status of each file, the wording of the
`Castagnoli ... MATCH` line, the `XXH64` prefix and `want` that the consumer
counts its vectors by, and the uppercase hex of the xxh64 constants. The
rewrite that fixed their logic lowercased one constant, Saxum's negative
control seds on that literal, and its gate spent an hour reporting
correctly that it was comparing nothing. `-DXXH_VECTORS_CONTROL` exists so
that control never has to depend on this file's text again.

No gate here reaches into another repository to check any of that, and
none should: the port stands on its own. The contract is written down
instead, in the table below and in each file's header, and
`script/test-inventory.sh` fails on any file under `test/` that neither a
gate names nor this table lists.

| file | run locally when | state on 2026-08-26 |
|---|---|---|
| `test/crc32c-vectors.c` | `iscsi_crc32()`, which arrives with the check algorithms in 0.2 | the exit status accepted either CRC-32C or CRC-32 IEEE, so the one question it exists to ask went unanswered while it reported success. Now it accepts Castagnoli only, and names IEEE when it sees it |
| `test/xxh64-vectors.c` | an `xxhash.h` in this tree, same import | two of three cases asserted nothing, and the seeded case used xxHash's golden-ratio prime where HAMMER2 seeds with `0x4d617474446c6c6e`. Four vectors now, all four measured against xxhsum 0.8.3 and libxxhash 0.8.3, and compiled and run green against the system xxHash on 2026-08-26 |
| `test/getdents-resume.c` | a directory can be listed, which it can, on a guest with a mount | that listing a directory resumes across calls. It reads with a 64-byte buffer, so the kernel stops in the middle of the directory again and again. [In full](README.harnesses.md). |

The first two are not wired into a gate HERE, because there is nothing in
this tree to link either against; Saxum links them against the BSD tree instead.
They get a local gate the day 0.2 imports the algorithms, and the
inventory gate is what remembers to ask. The third needs a booted guest
holding a mount, and it is wired into `test-fixtures.sh` on the first
manifest that verifies: it ran by hand until that gate existed, which is
how its row came to carry a reading from an invocation nothing recorded.
Until then, changing either file's output shape or exit status breaks a
gate in a repository this one does not reference.

### The one that drives a fix in `src/` without compiling `src/`

Saxum's `scripts/test-hammer2-reptrack.sh` compiles
`tests/storage/hammer2/reptrack_harness.c`, which is not a test file of
this tree and not a copy of one. It reimplements
`hammer2_chain_repparent()` and `hammer2_chain_repchange()` as two
threads with `hammer2_spin_ex` as an ownerless non-recursive mutex,
DragonFly's `spin_lock`, and it carries both controls: the stock protocol
must deadlock, the fixed protocol must complete, and both wrong means the
harness is wrong. It is the only instrument on this disk that reaches the
unreleased `reptrack->spin` found in `H1_READING_1_SPIN_AUDIT.md`, and it
is green on 2026-09-27, 2 checks 0 failed.

It does NOT reference `LINUX_HAMMER2`, unlike the three Saxum gates that
do, so a green run is evidence about the protocol and not about this
tree's file. The link to `src/sys/fs/hammer2/hammer2_chain.c` is that the
harness body and the carried function agree hunk for hunk, which is a
reading taken on a date and not a property anything enforces. It is
recorded here so the next sweep for what runs this tree's code does not
conclude "run by nothing" from a search of this repository alone, which
is the mistake this section already documents twice.

## The reference control every kernel-facing test declares

This is the readiness audit's item 5, and the reason it generalizes is
already in this repository's history: `test-seek.sh` shipped a check that
asserted the implementation rather than the contract, and the only thing
that caught it was running the same question against `tmpfs` and `btrfs`
on the same machine. A test written from the implementation passes
against the implementation. A test with a reference beside it cannot.

So every file under `test/` that asserts a kernel-facing contract declares
the reference it is checked against, or declares that it has none and why.
The declaration is a line in the table below, which `test-inventory.sh`
reads: a file under `test/` with no row is a finding, and so is a row
naming a file that does not exist. Nothing is inferred from the file's
text, because a lexical rule was tried and got this wrong in both
directions in one pass, calling `hammer2-dedup.c` pure when it measures a
kernel behavior and missing `hammer2-dedup.c` in the same breath.

| test file | reference control | what it asserts |
|---|---|---|
| `test/hammer2-seek.c` | `tmpfs` and `btrfs` on the same guest | `SEEK_DATA`/`SEEK_HOLE` answer the offsets the media holds, and before a sync the offsets the file holds. The control is what found the original defect: both references disagreed with the port. |
| `test/xfstests/hammer2.patch` | none, and it says why: it is an adapter, not a reading | what xfstests needs to know HAMMER2, applied by `script/xfstests.sh` to its scratch copy. [In full](README.harnesses.md). |
| `test/xfstests/hammer2.exclude` | a batch of nothing but expunged tests, which `check` reports with no `Ran:` line and no failure; the runner counts and names every test it expunges and reads a batch where nothing executed as COULD-NOT-RUN | the tests `script/xfstests.sh` leaves out, each with its reason. [In full](README.harnesses.md). |
| `test/hammer2-seekprobe.c` | none, and it says why: it is not a standalone reading; for `corrupt`, a clean file on the host, whose read must fail the verb | the helper of `script/seek-matrix.sh`, for files that have to outlive the program that made them. [In full](README.harnesses.md). |
| `test/hammer2-dedup.c` | `tmpfs` and `btrfs` on the same guest | a duplicate block is not charged twice. Both controls charge full price, which is what makes the reading specific to this port. |
| `test/hammer2-fallocate.c` | `tmpfs` and `btrfs` on the same guest | a punched or zeroed range reads as zeros, the bytes around it stay, and the punch leaves a hole. [In full](README.harnesses.md). |
| `test/hammer2-times.sh` | the module before the fix, which is the defect the probe was written for, and no other filesystem, since what it compares is this format's media against this port's VFS copy; and for the floor race a control that never fired reads 0 on either module, so the module before the fix runs first | every time `stat` shows is the time on the media, after a remount too. [In full](README.harnesses.md). |
| `test/hammer2-fiemap.c` | none, and it says why: the control is the file | `FIEMAP` describes a file whose shape the test made and knows. [In full](README.harnesses.md). |
| `test/hammer2-fh.c` | none, and it says why: the control is the handle it forges | a file handle opens the object it was taken from and no other; a forged one and one to a removed file are refused. [In full](README.harnesses.md). |
| `test/hammer2-caps.c` | `tmpfs` on the same guest, which takes thirteen of the calls a volume refuses | none of its own: it makes each call once and prints the answer, and `script/capabilities.sh` holds the table the answers are compared with. The shutdown ioctl goes to a HAMMER2 volume alone, since a filesystem that serves it is ended by it. |
| `test/hammer2-uring.c` | the driver of 1.0.193 on the same guest, whose sender sleeps for each read | reads sent together through `io_uring` are made side by side. |
| `test/hammer2-latency.c` | `ext4` and `btrfs` on the same guest | per-operation latency is a property of the port, not of the machine. |
| `test/hammer2-storm.c` | `tmpfs` on the host | every 4 KiB cell reads back whole and never older than what it has shown, under mixed writers and readers. [In full](README.harnesses.md). |
| `test/hammer2-mmap-exercise.c` | `tmpfs` on the same guest | a shared writable mapping reaches the media. |
| `test/hammer2-ioctl-exercise.c` | `tmpfs` on the same guest | the ioctls refuse what they should, and the refusals are the filesystem's and not the VFS's. |
| `test/hammer2-header.c` | none, and it says why | the on-disk header layout, which is a format fact with no other filesystem to compare against. DragonFly is the reference and it is the cross-side runs in the fleet. |
| `test/getdents-resume.c` | none, and it says why | `->iterate_shared` resumes across calls, which is a VFS contract and not a per-filesystem choice; `test-fixtures.sh` runs it on the first manifest that verifies, and asserts resumption and uniqueness itself, since the exerciser reports totals rather than checks; its `sweep` mode checks itself, the same entries at five buffer sizes, and the gate reads its exit and its `mismatches=0`. |
| `test/crc32c-vectors.c` | reference vectors, not a filesystem | the CRC-32C digest against the published vector. |
| `test/xxh64-vectors.c` | reference vectors, not a filesystem | xxHash64 against xxhsum's own output. |
| `test/hammer2-ccms-lock.c` | none, and it says why: the count is its own reference | the CCMS lock releases its spin lock as often as it takes it. [In full](README.harnesses.md). |
| `test/hammer2-ccms-concurrent.c` | none, and it says why: the invariant is its own reference | the lock transitions of `doc/CCMS_TRANSITIONS.md` hold with eight threads racing for them. [In full](README.harnesses.md). |
| `test/h2loop.c` | none, and it says why: the reference is the format | the cluster transport's simulator, run by `test-transport.sh` with no kernel in the loop. [In full](README.harnesses.md). |
| `test/h2attach.c` | DragonFly's `hammer2 service` is the reference for the handshake; the kernel's own log for the refusals | the daemon's end of the cluster transport against a mounted volume, for `cluster-dmsg.sh`. [In full](README.harnesses.md). |
| `test/h2service.c` | DragonFly's `hammer2 service` is the reference for what the daemon owns, the rows and the admission; the kernel's own log for the link | the cluster service daemon of `cluster-wire.sh`: it writes the member rows, dials and hands the link to the kernel. [In full](README.harnesses.md). |
| `test/h2ioctl-remote.c` | the format's own rule for `copyinfo[]` (`hammer2_disk.h`, copyids 0 and 255 reserved) and the module with upstream's bodies, which fails the cases that rule decides; for the device-in-error cases, the VFS writers' `EIO` on such a device and a module of `00d754de`'s source, which answers 0 to every writing ioctl there; for the lease cases, sections 2 and 12 of `doc/LEASE_PROTOCOL_DESIGN.md` and a module whose last-row test answers no | the cases of `script/ioctl-remote.sh`. [In full](README.harnesses.md). |
| `test/h2ioctl-race.c` | none outside the port: a row that agrees with itself is the rule of any structure copied under one lock, and the module that copies it outside is the control | none of its own: it counts and prints, and `script/ioctl-race.sh` holds what each count must be |
| `test/rootchurn.c` | upstream's flush, `rootsync_mode` 0 on the same module, which is the defect the arm aims at | none of its own: it changes a PFS root for `script/sync-root-entry.sh`. [In full](README.harnesses.md). |
| `test/grow-race.c` | the module of 1.0.181, on which `script/refused-writes.sh` finds files whose first bytes are gone | a file of 100 bytes grown by `truncate` or `fallocate`, with or without another thread writing it back, still holds its 100 bytes, and prints how many of the files do not |
| `test/save-log.c` | modules with one rule of the save log taken out, whose copies `save-log.sh` must fail; "`save-log.sh`" in [README.harnesses.md](README.harnesses.md) names the rules | every save that was answered before the cut is in its file after the next mount, or a later one is. |
| `test/commit-group.c` | the module whose commit takes the marked groups whatever state the volume is in, whose images `commit-group.sh` must fail | every change whose `fsync(2)` was answered before the cut is on the media after it. |
| `test/fault-sweep.c` | the modules before the fixes of the kill in a save and of the failed read, whose volumes `fault-sweep.sh` must fail | a file whose operation answered 0 is there whole and one whose operation answered an error is whole, absent or as it was; every 4 KiB block names its file, its place and its writing, so a block of another file is told from a lost one |
| `test/compress-save.c` | a copy of each file on `tmpfs`, written by the same calls, which `script/compress.sh` compares byte for byte after a remount | none of its own: it appends, rewrites and cuts files of text-like and random data by a seed, with `fsync(2)`, asynchronous writeback or neither after each write, and exits 1 on any call that fails. |
| `test/h2collide.c` | `tmpfs` on the host, where every name comes out as given | names that share one directory hash, made from the null space of its CRC, are created, looked up, listed, renamed and removed each as itself. |
| `test/fsync-errseq.c` | ext4 on the same dm target in the same run, checked before HAMMER2's column is read | none of its own: it makes the calls of `script/fsync-errseq.sh` and prints what each answered. [In full](README.harnesses.md). |
| `test/syntax-check.c` | the compiler is the reference | the carried headers define no name the kernel defines. |
| `test/contract/ctl-sparse-user.c` | `sparse` is the reference, and it must refuse this | the negative control for the syntax gate's sparse pass: a kernel pointer handed to `copy_to_user()` has to be refused, or that pass is blind to its own class. |
| `test/contract/ctl-sparse-error.c` | `sparse` is the reference, and it must refuse this | the second negative control for that pass: an error on a path outside `src/` has to be kept, since sparse reports none of its own checks after an error and a kernel header's would otherwise leave a file unread while it reads clean. |
| `test/rootfs/h2root-init.c` | the same file in both roles, which is the control | PID 1 runs off a HAMMER2 volume: it writes, syncs, reads back and powers off. The initramfs role and the on-volume role are the same binary, so a failure in either is not a difference between two builds. |

A row that says "none" is a decision recorded, not a gap: what remains
open is whether the decision is right, which the row states. What the
gate enforces is that the decision was made at all.

## What the real test will be

A volume created by DragonFly's `newfs_hammer2`, mounted here, compared
file by file; then the reverse. HAMMER2 writes an XXH64 digest into every
blockref and every implementation verifies it, so a subtly wrong port
produces volumes that read as corrupt on DragonFly rather than as buggy.
The cross-implementation round trip is the only test that catches that,
and no amount of self-consistency substitutes for it.

## The gates that will watch a running system

Every gate here reads a file that is not changing while it reads. The gates
0.3 and after do not: a build-and-load script watches a guest boot, and the
crash matrix watches a filesystem being cut off mid-write. Those gates can
fail in a way none of the current ones can, by sampling before the phase
they are about begins. A guest that has not yet loaded the module reads
clean for the same reason a healthy one does, and the sample carries no
timestamp saying which it was, so nothing in the output distinguishes them
afterwards.

It does not feel like guessing, because the activity is measuring, and it is
measuring, of the wrong phase. The reading that survives review is the one
that happened to be right anyway, which is invisible to anyone checking
answers rather than method.

So a gate that samples a running system carries a positive control: something
that MUST move during the phase under test, sampled in the same pass as the
measurement. A module load that has begun has a `dmesg` line; a write that
has begun has a growing device. An unchanging number with no such control is
unproven rather than reassuring, and a gate resting on one is asserting its
own conclusion.

This is the same requirement as the negative controls above, one axis over.
Those ask whether the instrument can fail at all. This asks whether it was
looking while there was anything to see.

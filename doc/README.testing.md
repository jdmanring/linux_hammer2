# Testing

There are two kinds of tests:

- **Gates** (`script/test-*.sh`) answer pass or fail. Most need only this
  repository and take seconds.
- **Fleet scripts** run the driver in virtual machines, here called guests.
  They mount volumes, cut the power, fail the disk, or measure speed.

| I want to ... | read |
|---|---|
| check a change before I send it | [Run the gates](#run-the-gates) |
| test the driver itself | [Run a script on a guest](#run-a-script-on-a-guest) |
| find the script for one part of the driver | [The scripts](#the-scripts) |
| know what a variable `H2_...` does | [Variables](#variables) |
| know how one script works, step by step | [README.harnesses.md](README.harnesses.md) |
| write a new test | [Write a test](#write-a-test) |
| set up a computer for all of this | [REPRODUCIBILITY.md](REPRODUCIBILITY.md) |

## The exit status

| status | meaning |
|---|---|
| 0 | passed |
| 1 | failed |
| 2 | could not run: a tool, a kernel tree or a guest is missing. This is neither a pass nor a failure |

## Run the gates

Each gate runs on its own:

    bash script/test-inventory.sh

All that need no guest, as they run before a push:

    sh script/pre-push-check.sh

At the end it says what failed and what could not run. To have git run it before
every push:

    ln -sf ../../script/pre-push-check.sh .git/hooks/pre-push

It stops after `H2_PREPUSH_BUDGET` seconds (400), because a remote may close a
connection that waits longer. `H2_SKIP_PREPUSH=1` skips it for one push.

Many scripts have a `--selftest`, which breaks something on purpose and checks
that the script notices. `pre-push-check.sh` runs those too.

GitHub runs the gates again after a push. It has no guest and no kernel tree, so
it does not build the module: `pre-push-check.sh` does that on your computer.

| gate | what it checks | what it needs |
|---|---|---|
| `test-inventory.sh` | that every list claiming to cover the tree does: `src/`, `test/` and the runner behind each test program, the `DEFER` ledger, the `XXX` table, the operator pages; and that each fleet script counting kernel reports or leaks reads them in the one form that cannot pass on nothing. [steps](README.harnesses.md#test-inventorysh) | sh, grep, git |
| `test-citations.sh` | every `file:line` in a document's table resolves and the symbol it names is there; a line cited in prose has not moved, gone or been rewritten since the citation was written. [steps](README.harnesses.md#test-citationssh) | sh, grep, awk, git with full history |
| `test-history.sh` | every changelog row's commit resolves with a matching subject, no two rows share a version, every commit hash a tracked document names is on HEAD's history, and every document stating the tree's current version names the newest row | git with full history |
| `test-provenance.sh` | every file under `src/` has an origin row, a carried file is re-checked with `cmp`, and `doc/DESIGN.md`'s upstream blocks reassemble to DragonFly's `DESIGN` blob | sh, git |
| `test-absence.sh` | every "X() is not carried" and "->method is not written" claim resolves against `src/` | sh, grep |
| `test-shim.sh` | the shim parses against `test/stub` in both knob positions, with a control that must fail | a C compiler |
| `test-transport.sh` | the cluster transport's loopback, `test/h2loop.c`: each knob (delay, loss, duplicate, reorder, disconnect) moves its own count and no other, reads zero when off, and a recorded trace replays. [steps](README.harnesses.md#test-transportsh) | a C compiler and a loopback TCP port |
| `test-ccms-lock.sh` | the CCMS thread lock against the shipped `hammer2_ccms.c`, eight functions extracted by name: every acquire of the CST's spin matched by a release, every transition in `doc/CCMS_TRANSITIONS.md` checked against its stated postcondition, the four refused calls refused, and the same functions raced by eight threads with mutual exclusion asserted throughout | a C compiler, pthreads |
| `test-syntax.sh` | the files it names compile under clang and gcc at the kernel of record, warnings are failures, every `.c` carrying a `HAMMER2_LOCKDEBUG` block compiled with it too and one that gains a block without a check failing, with a control; sparse over the files `hammer2-y` builds and again over those carrying `HAMMER2_LOCKDEBUG` with it defined, failing on an error from any path and on a nonzero exit, with three controls | that kernel's tree, clang and gcc |
| `test-checkpatch.sh` | the style deviation set against `doc/checkpatch-baseline.txt` | `checkpatch.pl` from the kernel of record: found by the same search `test-syntax.sh` uses, `KDIR` first, the baseline's checker by `sha256` winning wherever it sits; only `CHECKPATCH` overrides |
| `test-vectors-contract.sh` | the exit status, output wording and constant spelling of the two vector files a consumer compiles | a C compiler |
| `test-posix.sh` | the gates declaring `#!/bin/sh` parse under dash and busybox ash, or the one of them that is there | dash or busybox |
| `test-doc-prose.sh` | vale over every tracked `.md`; any finding is a failure | vale |
| `test-tools.sh` | every `script/*.py` with a `--selftest` passes it, with the number of them asserted. [steps](README.harnesses.md#test-toolssh) | python3 |
| `test-report.sh` | every kernel report under `doc/history/kernel-reports/` is a whole capture and is named by a document. [steps](README.harnesses.md#test-reportsh) | sh, grep |
| `test-reverts.sh` | a commit that takes back eight or more lines that the commit before it added to `src/` says why in its message. [steps](README.harnesses.md#test-revertssh) | sh, grep, git |
| `test-fixtures.sh` | every fixture mounted on a guest, every file compared to its manifest. [steps](README.harnesses.md#test-fixturessh) | a guest, the fixture images, `KDIR` matching the guest's kernel |
| `test-enospc.sh` | a volume filled as root and as a user: what it kept, what each writer was told, and what comes back once files are removed; then two PFSs sharing one volume's reserve. [steps](README.harnesses.md#test-enospcsh) | the same |

`test-syntax.sh` accepts only the kernel version that the driver is written for.
Set `KDIR` to its source tree. `H2_KERNEL_REF=<version>` checks another version
on purpose.

## Run a script on a guest

You need `virsh`, a guest that you can reach over `ssh` as root, and the build
tree of the kernel that this guest runs. **Use a guest made for tests only.**
The scripts work as root, crash the guest, and keep their files in its `/tmp`.

    export H2_GUEST=my-guest H2_GUEST_SSH=root@192.168.122.50
    export H2_FIXTURE_DIR=/path/to/a/folder/for/images
    export KDIR=/path/to/linux-7.4
    H2_FIXTURE_START=1 bash script/test-enospc.sh

This one builds the module, starts the guest if it is off, makes a new image,
runs, and shuts down a guest that it started. Set `H2_FIXTURE_DIR` always: the
default is a folder on the maintainer's computer. The images take many gigabytes.

Not every script works like that. Read the comment at its head first:

- **Many want a module that is built already.** This lists them:

      grep -l 'KO=${H2_KO:-}' script/*.sh

  Most of these need a debug build:

      make KDIR=$KDIR HAMMER2_LOCKDEBUG=1
      export H2_KO=$PWD/src/sys/fs/hammer2/hammer2.ko

- **Many start the guest themselves** and want it to be off. Others, such as
  `storm.sh`, need it running. A script that cannot use the guest as it finds it
  stops with status 2 and says why.

`cluster-wire.sh` needs two guests and `cluster-three.sh` three.
[REPRODUCIBILITY.md](REPRODUCIBILITY.md) has their variables, and those of the
DragonFly and FreeBSD guests that some scripts use.

### Which kernel the guest needs

The answer depends on what you look for:

| you look for | kernel options |
|---|---|
| a wrong lock order, or memory that is never freed | `PROVE_LOCKING`, `DEBUG_RWSEMS`, `PROVE_RCU`, `DEBUG_KMEMLEAK`, and `LOCKDEP_CHAINS_BITS=20` for very large trees |
| memory used after it was freed or past its end | the same with `KASAN` (inline), `KASAN_VMALLOC`, `UBSAN`, `DEBUG_ATOMIC_SLEEP`, `DEBUG_LIST`, `DEBUG_VM`, `DEBUG_OBJECTS`, and for injected faults `FAILSLAB`, `FAIL_PAGE_ALLOC` and `FAIL_MAKE_REQUEST` |
| speed | none of these: they make the driver several times slower |
| the encrypted link between computers | `TLS`, `NET_HANDSHAKE` (turned on by `NVME_TCP`), `CRYPTO_GCM`, `CRYPTO_CHACHA20POLY1305` and `CRYPTO_CCM`, with the program `tlshd` of ktls-utils running in the guest |

Give the kernel `BLK_DEV_IO_TRACE` and debug information too, so that a script
can trace the disk and an address can be turned into a line of source.
`nix-closure.sh` needs `SQUASHFS` and `EROFS_FS`.

A module loads only on the kernel that it was built for, so `KDIR` has to be the
tree of the guest's kernel.

### When a guest hangs

Read it before you reset it, because the reset destroys the report. `ssh` often
hangs with the volume. The guest agent does not:

    sh script/guest-dmesg.sh <guest>

To tell a hang from a slow guest, read this twice, some seconds apart:

    virsh domstats --cpu-total --block <guest>

No processor time and no writes in between means that it hangs. Touch nothing on
the mounted volume: that hangs too.

A guest that ends in a panic writes nothing to its disk. Give its kernel
`console=ttyS0,115200` and record the console from the host before the test.

### Make an image by hand

On Linux, with hammer2-utils:

    truncate -s 2G test.img
    newfs_hammer2 -L TEST test.img

On DragonFly, whose volumes are the real test of this driver:

    newfs_hammer2 -L TEST /dev/vbd1
    mount -t hammer2 /dev/vbd1@TEST /mnt

Take the checksums of the files on the system that wrote them, before the
unmount. Taken on Linux afterwards, they would compare this driver with itself.

DragonFly sees a new virtio disk only after a restart. Its root shell is `csh`,
so run a command with `2>&1` through `sh -c`.

## The scripts

*Steps* opens the
description of one script: what it does, how it judges, and the control that
shows that it can fail.

### Files and their contents

| script | what it tests |
|---|---|
| `storm.sh` | mapped, `fsync` and `fdatasync` writers against readers on one set of files, then a remount with every 4 KiB cell checked against its last write. [steps](README.harnesses.md#stormsh) |
| `big-folio.sh` | that a file cached in large folios reads and writes as one cached a block at a time. [steps](README.harnesses.md#big-foliosh) |
| `compress.sh` | that what the driver compresses reads back as written, by each way it compresses. [steps](README.harnesses.md#compresssh) |
| `refused-writes.sh` | writes that fail part way: a refused allocation, an unreadable block, a full volume or a raced truncation must leave each file as it was or as the answer says. [steps](README.harnesses.md#refused-writessh) |
| `names.sh` | names that share one directory hash, and many files created side by side in one directory. [steps](README.harnesses.md#namessh) |
| `inode-number.sh` | that a new file never gets the inode number of a file that exists. [steps](README.harnesses.md#inode-numbersh) |
| `inode-set-algo.sh` | that a file's check or compression setting is used by the blocks written after it, and that an unknown one is refused. [steps](README.harnesses.md#inode-set-algosh) |
| `seek-matrix.sh` | `SEEK_DATA` and `SEEK_HOLE` across a snapshot, a deduplicated copy and a hard stop, which a test inside one mounted volume cannot reach. [steps](README.harnesses.md#seek-matrixsh) |
| `capabilities.sh` | every operation a Linux program may ask of a filesystem, over a hundred, compared with the answers `doc/README.capabilities.md` gives. [steps](README.harnesses.md#capabilitiessh) |
| `xfstests.sh` | upstream xfstests on this driver, the tests named on its command line. The clone at `H2_XFSTESTS` is copied and never written to. [steps](README.harnesses.md#xfstestssh) |
| `growfs.sh` | two mounted volumes grown from 1 GiB to 9 GiB, written past the old size and mounted again. [steps](README.harnesses.md#growfssh) |
| `nfsd-export.sh` | a volume exported by a running `nfsd` and used through the export, the one path to the file-handle code that no system call takes. [steps](README.harnesses.md#nfsd-exportsh) |
| `root-boot.sh` | boots a kernel whose root filesystem is a HAMMER2 volume, with the mapping and exec checks that let it be one. [steps](README.harnesses.md#root-bootsh) |

### Crashes, failed disks and damaged media

| script | what it tests |
|---|---|
| `crash-matrix.sh` | runs the crash matrix, a killed writer, a panic, a power cut, a torn header and a power cut inside the port's own flush, against the FreeBSD port and this one. [steps](README.harnesses.md#crash-matrixsh) |
| `cut-flush.sh` | cuts DragonFly off mid-write and mounts the result here. [steps](README.harnesses.md#cut-flushsh) |
| `commit-group.sh` | what an `fsync(2)` that commits only a part of the tree leaves on the media. `steps` reads a copy of the image after one chosen `fsync`; `load` cuts the power under load; `record` replays every write to each volume header with `dm-log-writes`. [steps](README.harnesses.md#commit-groupsh) |
| `rename-cut.sh` | renames new directories, `fsync`s both parents and cuts the power: each directory must have one name, and the new one if it was acknowledged. [steps](README.harnesses.md#rename-cutsh) |
| `recovery-refuse.sh` | a volume whose recovery after a crash cannot finish: the mount for writing is refused, the media is left alone, and a read-only mount reads the files. [steps](README.harnesses.md#recovery-refusesh) |
| `nameless.sh` | files removed while open and then cut off by a power loss: the next bulkfree must find and free them. [steps](README.harnesses.md#namelesssh) |
| `ahead.sh` | that the space the allocator takes ahead of need is given back after a power cut, and that no saved file is lost by it. [steps](README.harnesses.md#aheadsh) |
| `unnamed.sh` | that a sync leaves out the blocks nothing names any more, and only those. [steps](README.harnesses.md#unnamedsh) |
| `flush-disks.sh` | a commit to a volume of two disks flushes the write cache of both, and the second one before the header is written. [steps](README.harnesses.md#flush-diskssh) |
| `fault-sweep.sh` | each of seventeen operations with its first disk request failed, then its second, until none is left; the same for the requests of the driver's own workers, for allocations, and for a kill a millisecond later each time. After every round all that was answered for must be there. [steps](README.harnesses.md#fault-sweepsh) |
| `fsync-errseq.sh` | what `fsync(2)` and `syncfs(2)` tell each open descriptor after the device failed once, with ext4 on the same device as the reference. [steps](README.harnesses.md#fsync-errseqsh) |
| `hpanic-contain.sh` | that a device in error gets no more writes: what was synced before stays, and nothing later reaches the media. [steps](README.harnesses.md#hpanic-containsh) |
| `sync-io-fault.sh` | one failed disk request during a synced write, by the kernel's own injector. [steps](README.harnesses.md#sync-io-faultsh) |
| `fuzz-mount.sh` | puts mutated images through the mount path and, with `H2_FUZZ_WRITE=1`, the write path. [steps](README.harnesses.md#fuzz-mountsh) |
| `header-refusals.sh` | makes each field the mount checks in a volume header wrong, one at a time, with its check codes right: every mount must be refused with the line for that field. [steps](README.harnesses.md#header-refusalssh) |
| `bulkfree-badmap.sh` | damages one byte of the freemap: `hammer2 bulkfree` and a write there must be told, and the volume must unmount. [steps](README.harnesses.md#bulkfree-badmapsh) |

### The same volume on DragonFly

| script | what it tests |
|---|---|
| `f4-roundtrip.sh` | writes a tree here and checks it on DragonFly, then the other way round; both systems also change each other's files. [steps](README.harnesses.md#f4-roundtripsh) |
| `pfs-domains.sh` | creates PFS roots here, mounts each by label on both sides, and has DragonFly check what was written in each. [steps](README.harnesses.md#pfs-domainssh) |
| `dfly-enospc.sh` | fills a volume to capacity on the DragonFly guest under an allocator that refuses on a count, the reproducer behind the staged unmount patch. [steps](README.harnesses.md#dfly-enospcsh) |

### Large trees, free space and speed

| script | what it tests |
|---|---|
| `million-tree.sh` | writes a million-file tree here and has both sides count it. [steps](README.harnesses.md#million-treesh) |
| `nix-closure.sh` | copies a real Nix closure in through the port and reads it cold beside squashfs and erofs. [steps](README.harnesses.md#nix-closuresh) |
| `bulkfree.sh` | writes a set, removes it, and runs the bulkfree scan that frees it. [steps](README.harnesses.md#bulkfreesh) |
| `throughput.sh` | times one large file against ext4 and reads its allocation order from the image beside DragonFly's. [steps](README.harnesses.md#throughputsh) |
| `latency.sh` | the time of one operation (random reads, a write with `fsync`, small files created, looked up cold and removed) on this port, ext4 and btrfs in the same guest. [steps](README.harnesses.md#latencysh) |

### PFSes, snapshots and ioctls

| script | what it tests |
|---|---|
| `pfs-create-race.sh` | an unmount aimed inside the create of a PFS that joins a cluster on the device being unmounted. [steps](README.harnesses.md#pfs-create-racesh) |
| `sync-root-entry.sh` | changes to a PFS root made between the two stages of a sync, with a snapshot taken there read for names without inodes. [steps](README.harnesses.md#sync-root-entrysh) |
| `ioctl-remote.sh` | the ioctls that write a volume's list of cluster members: 40 cases, among them every refusal the format asks for. [steps](README.harnesses.md#ioctl-remotesh) |
| `ioctl-race.sh` | the same ioctls beside each other, a remount and an unmount. [steps](README.harnesses.md#ioctl-racesh) |

### Copies on another disk or computer

| script | what it tests |
|---|---|
| `cluster-sync.sh` | the synchronization thread on two volumes of one machine: the first copy, later changes, replaced and deleted files, a crash in the middle of a pass, refused allocations, and the pruned pass with its audit. The two volumes are compared by `fsck_hammer2` at the end. [steps](README.harnesses.md#cluster-syncsh) |
| `cluster-quorum.sh` | a cluster of two MASTERs, where both must agree before a lookup is answered: agreement, disagreement, and one of them gone. [steps](README.harnesses.md#cluster-quorumsh) |
| `cluster-dmsg.sh` | the message core inside the kernel against `test/h2attach.c` playing the daemon: the handshake, the refusals, a silent peer, a broken frame. [steps](README.harnesses.md#cluster-dmsgsh) |
| `cluster-wire.sh` | two machines with a relay between them: the link, the remote read, the pass from another host, kernel TLS, and, under `H2_LEASE=<cell>`, every rule of the lease between two masters. [steps](README.harnesses.md#cluster-wiresh) |
| `cluster-three.sh` | the lease with three masters and more on as many machines: elections, a lost holder, a minority, members that leave, are replaced or come back. [steps](README.harnesses.md#cluster-threesh) |
| `sync-elem-delete.sh` | a cluster's SLAVE deleted by name while its synchronization thread is in a pass. [steps](README.harnesses.md#sync-elem-deletesh) |
| `sync-restart-rescan.sh` | that a key the pass kept on the slave is still known after the synchronization thread restarts. [steps](README.harnesses.md#sync-restart-rescansh) |
| `sync-alloc-fault.sh` | one refused allocation where a cluster's synchronization thread is created. [steps](README.harnesses.md#sync-alloc-faultsh) |
| `sync-empty-base.sh` | a cluster whose SLAVE is away while the MASTER's syncer flushes, which once wrote an empty block table. [steps](README.harnesses.md#sync-empty-basesh) |
| `bad-copy.sh` | a cluster of one MASTER and one SLAVE where only the SLAVE fails: every call must answer what the MASTER said. [steps](README.harnesses.md#bad-copysh) |
| `ccms-lockdep.sh` | the module built with `HAMMER2_CCMS_LOCKTEST=1`, whose two threads take the carried CCMS lock so that lockdep sees it. Nothing else calls that lock. [steps](README.harnesses.md#ccms-lockdepsh) |

### Checkers of the source, and helpers

| script | what it tests |
|---|---|
| `analyze.sh` | clang's static analyzer over the port's own files. Its output is a list of candidates to read, not a verdict. [steps](README.harnesses.md#analyzesh) |
| `smatch.sh` | smatch over the module, for what sparse and clang do not read, such as a pointer tested for NULL on one path and used on another. [steps](README.harnesses.md#smatchsh) |
| `cocci.sh` | the kernel's own Coccinelle patches over the module, one at a time. [steps](README.harnesses.md#coccish) |
| `make compile_commands.json` | writes the compile database a semantic index needs to read every file of the module. [steps](README.harnesses.md#make-compile_commandsjson) |
| `kmsg-stream.sh` | reads the guest's kernel log as a stream, for a script whose run writes more than the ring holds. Other scripts call it. [steps](README.harnesses.md#kmsg-streamsh) |
| `ring-flood.sh` | the control for scripts that count kernel reports in the guest's ring: it overruns the ring, and each script must then answer could-not-read. [steps](README.harnesses.md#ring-floodsh) |

## Variables

Every script reads its settings from variables `H2_...`. This prints those of
one script with their defaults:

    grep -o 'H2_[A-Z0-9_]*:-[^}]*' script/latency.sh | sort -u

This table has the ones that no description of a script explains. `$FIXDIR` is
`H2_FIXTURE_DIR`. A default that starts with `~/Projects` is a folder on the
maintainer's computer: set the variable to yours.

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
| `test-enospc.sh` | `H2_KO` | the module it builds | a prebuilt module run in its place, a control's; the kernel report names it |
| `test-provenance.sh` | `H2_PROVENANCE_CSV`, `H2_SRC_DIR` | `doc/provenance.csv`, `src` | the table and the tree the gate reads; its selftest points both at a fixture |
| `throughput.sh` | `H2_TP_IMAGE`, `H2_TP_EXT4`, `H2_TP_BTRFS` | `throughput.img`, `throughput-ext4.img` and `throughput-btrfs.img` under `$FIXDIR` | the three images written |
| `throughput.sh` | `H2_TP_RACE_ROUNDS` | 4000 | rounds of the mapped-write race run against the mounted volume: a shared mapping of one block faulted while writeback runs on the same file |
| `xfstests.sh` | `H2_DM_FLAKEY` | none | a `dm-flakey.ko` for the guest's kernel; without it the 65 tests that cut a volume off from its disk are not run |
| `xfstests.sh` | `H2_XFSTESTS_TESTS` | the command line | the tests to run, for a group such as `-g quick` |
| `test-posix.sh` | `H2_DASH`, `H2_BUSYBOX` | the ones on the computer | the two shells it parses the scripts with |
| `test-provenance.sh` | `H2_CLONE_DIR` | `~/Projects/reference` | where the clones of the origin trees are |
| `test-provenance.sh` | `H2_DOC_CARRIES` | the pin in the script | the document, blob, lines and blocks that the check of DragonFly's design text expects |

Leave these alone; a script sets them for itself: `H2_LAT_COPY`, `H2_NC_COPY`,
`H2_TP_COPY`, `H2_TREE_COPY`, `H2_TREE_SRC` and `H2_FD_TENTHS`.

## Parameters of a debug build

A module built with `HAMMER2_LOCKDEBUG=1` has parameters under
`/sys/module/hammer2/parameters/` that stop it at one point or make one step
fail. The scripts set them. These are the ones that no description of a script
explains; the comment above each in `hammer2_vfsops.c` says exactly what it does.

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
| `lease_p3_hold_ms` | `cluster-wire.sh`, the `promote` cell's `long` arm | while set, an election's rollback sleeps this long after each round that acted |
| `lease_renew_hold_ms` | `cluster-wire.sh`'s lease cells | the replica's next renewal sleeps this long, once, ahead of its message, so the holder's bound can pass |
| `sync_interflush` | `cluster-sync.sh`, `H2_INTERFLUSH` | 1 or 2, spent once: a pass that kept chains runs the flush of a mounted PFS's sync between its scan and its own flush, where an unmount's sync once landed; 2 marks the kept chains ahead of it, which is the control |
| `sync_veto_hook` | `cluster-sync.sh`, `H2_VETO_HOOK` | 1 to 7, spent once: makes one of the conditions true for which a pass must not prune |
| `kdmsg_debug` | by hand, on every build | the level of the cluster link's messages in the kernel log |
| `data_rewrites` | `test-enospc.sh` | a counter, not a knob: the data blocks given a new place |
| `lease_ack_idle_off` | `cluster-wire.sh`'s lease cells | a holder's `fsync` does not credit an unchanged tree, the control of the idle compare |
| `rootsync_syncs`, `rootsync_restarts`, `rootsync_root_restarts`, `rootsync_root_max`, `rootsync_hold_ns`, `rootsync_hold_max_ns` | `sync-root-entry.sh` | counters, not knobs: syncs, stage 1 restarts, the restarts the root caused and the most in one sync, and the hold's total and longest time; the script writes 0 to each before a run |

## Write a test

- **Show that it can fail.** Run it against the fault it looks for, for example a
  module without the fix, and name that run in the commit message.
- **Compare with something else.** Ask the same of `tmpfs`, ext4 or btrfs, or of
  DragonFly for the format. A test written from what the driver does agrees with
  its mistakes.
- **Check that something was tested.** A loop over no files finds no error.
- **Exit 2 when it cannot run**, and say what is missing.
- **Read the running system in the right moment.** Check in the same step that
  the work to be measured has begun.
- **Write it down.** A new script gets a row above and its steps in
  [README.harnesses.md](README.harnesses.md). If you change what a script
  measures, read both again.

### What each test program is compared with

Every C program under `test/` has a row here. `test-inventory.sh` checks that.

| test file | reference control | what it asserts |
|---|---|---|
| `test/hammer2-seek.c` | `tmpfs` and `btrfs` on the same guest | `SEEK_DATA`/`SEEK_HOLE` answer the offsets the media holds, and before a sync the offsets the file holds. The control is what found the original defect: both references disagreed with the port. [more](README.harnesses.md#testhammer2-seekc) |
| `test/xfstests/hammer2.patch` | none, and it says why: it is an adapter, not a reading | what xfstests needs to know HAMMER2, applied by `script/xfstests.sh` to its scratch copy. [more](README.harnesses.md#testxfstestshammer2patch) |
| `test/xfstests/hammer2.exclude` | a batch of nothing but expunged tests, which `check` reports with no `Ran:` line and no failure; the runner counts and names every test it expunges and reads a batch where nothing executed as COULD-NOT-RUN | the tests `script/xfstests.sh` leaves out, each with its reason. [more](README.harnesses.md#testxfstestshammer2exclude) |
| `test/hammer2-seekprobe.c` | none, and it says why: it is not a standalone reading; for `corrupt`, a clean file on the host, whose read must fail the verb | the helper of `script/seek-matrix.sh`, for files that have to outlive the program that made them. [more](README.harnesses.md#testhammer2-seekprobec) |
| `test/hammer2-dedup.c` | `tmpfs` and `btrfs` on the same guest | a duplicate block is not charged twice. Both controls charge full price, which is what makes the reading specific to this port. [more](README.harnesses.md#testhammer2-dedupc) |
| `test/hammer2-fallocate.c` | `tmpfs` and `btrfs` on the same guest | a punched or zeroed range reads as zeros, the bytes around it stay, and the punch leaves a hole. [more](README.harnesses.md#testhammer2-fallocatec) |
| `test/hammer2-times.sh` | the module before the fix, which is the defect the probe was written for, and no other filesystem, since what it compares is this format's media against this port's VFS copy; and for the floor race a control that never fired reads 0 on either module, so the module before the fix runs first | every time `stat` shows is the time on the media, after a remount too. [more](README.harnesses.md#testhammer2-timessh) |
| `test/hammer2-fiemap.c` | none, and it says why: the control is the file | `FIEMAP` describes a file whose shape the test made and knows. [more](README.harnesses.md#testhammer2-fiemapc) |
| `test/hammer2-fh.c` | none, and it says why: the control is the handle it forges | a file handle opens the object it was taken from and no other; a forged one and one to a removed file are refused. [more](README.harnesses.md#testhammer2-fhc) |
| `test/hammer2-caps.c` | `tmpfs` on the same guest, which takes thirteen of the calls a volume refuses | none of its own: it makes each call once and prints the answer, and `script/capabilities.sh` holds the table the answers are compared with. The shutdown ioctl goes to a HAMMER2 volume alone, since a filesystem that serves it is ended by it. |
| `test/hammer2-latency.c` | `ext4` and `btrfs` on the same guest | per-operation latency is a property of the port, not of the machine. |
| `test/hammer2-storm.c` | `tmpfs` on the host | every 4 KiB cell reads back whole and never older than what it has shown, under mixed writers and readers. [more](README.harnesses.md#testhammer2-stormc) |
| `test/hammer2-mmap-exercise.c` | `tmpfs` on the same guest | a shared writable mapping reaches the media. |
| `test/hammer2-ioctl-exercise.c` | `tmpfs` on the same guest | the ioctls refuse what they should, and the refusals are the filesystem's and not the VFS's. |
| `test/hammer2-header.c` | none, and it says why | the on-disk header layout, which is a format fact with no other filesystem to compare against. DragonFly is the reference and it is the cross-side runs in the fleet. |
| `test/getdents-resume.c` | none, and it says why | `->iterate_shared` resumes across calls, which is a VFS contract and not a per-filesystem choice; `test-fixtures.sh` runs it on the first manifest that verifies, and asserts resumption and uniqueness itself, since the exerciser reports totals rather than checks; its `sweep` mode checks itself, the same entries at five buffer sizes, and the gate reads its exit and its `mismatches=0`. [more](README.harnesses.md#testgetdents-resumec) |
| `test/crc32c-vectors.c` | reference vectors, not a filesystem | the CRC-32C digest against the published vector. |
| `test/xxh64-vectors.c` | reference vectors, not a filesystem | xxHash64 against xxhsum's own output. |
| `test/hammer2-ccms-lock.c` | none, and it says why: the count is its own reference | the CCMS lock releases its spin lock as often as it takes it. [more](README.harnesses.md#testhammer2-ccms-lockc) |
| `test/hammer2-ccms-concurrent.c` | none, and it says why: the invariant is its own reference | the lock transitions of `doc/CCMS_TRANSITIONS.md` hold with eight threads racing for them. [more](README.harnesses.md#testhammer2-ccms-concurrentc) |
| `test/h2loop.c` | none, and it says why: the reference is the format | the cluster transport's simulator, run by `test-transport.sh` with no kernel in the loop. [more](README.harnesses.md#testh2loopc) |
| `test/h2attach.c` | DragonFly's `hammer2 service` is the reference for the handshake; the kernel's own log for the refusals | the daemon's end of the cluster transport against a mounted volume, for `cluster-dmsg.sh`. [more](README.harnesses.md#testh2attachc) |
| `test/h2service.c` | DragonFly's `hammer2 service` is the reference for what the daemon owns, the rows and the admission; the kernel's own log for the link | the cluster service daemon of `cluster-wire.sh`: it writes the member rows, dials and hands the link to the kernel. [more](README.harnesses.md#testh2servicec) |
| `test/h2ioctl-remote.c` | the format's own rule for `copyinfo[]` (`hammer2_disk.h`, copyids 0 and 255 reserved) and the module with upstream's bodies, which fails the cases that rule decides; for the device-in-error cases, the VFS writers' `EIO` on such a device and a module of `00d754de`'s source, which answers 0 to every writing ioctl there; for the lease cases, sections 2 and 12 of `doc/LEASE_PROTOCOL_DESIGN.md` and a module whose last-row test answers no | the cases of `script/ioctl-remote.sh`. [more](README.harnesses.md#testh2ioctl-remotec) |
| `test/h2ioctl-race.c` | none outside the port: a row that agrees with itself is the rule of any structure copied under one lock, and the module that copies it outside is the control | none of its own: it counts and prints, and `script/ioctl-race.sh` holds what each count must be |
| `test/rootchurn.c` | upstream's flush, `rootsync_mode` 0 on the same module, which is the defect the arm aims at | none of its own: it changes a PFS root for `script/sync-root-entry.sh`. [more](README.harnesses.md#testrootchurnc) |
| `test/grow-race.c` | the module of 1.0.181, on which `script/refused-writes.sh` finds files whose first bytes are gone | a file of 100 bytes grown by `truncate` or `fallocate`, with or without another thread writing it back, still holds its 100 bytes, and prints how many of the files do not |
| `test/commit-group.c` | the module whose commit takes the marked groups whatever state the volume is in, whose images `commit-group.sh` must fail | every change whose `fsync(2)` was answered before the cut is on the media after it. |
| `test/fault-sweep.c` | the modules before the fixes of the kill in a save and of the failed read, whose volumes `fault-sweep.sh` must fail | a file whose operation answered 0 is there whole and one whose operation answered an error is whole, absent or as it was; every 4 KiB block names its file, its place and its writing, so a block of another file is told from a lost one |
| `test/compress-save.c` | a copy of each file on `tmpfs`, written by the same calls, which `script/compress.sh` compares byte for byte after a remount | none of its own: it appends, rewrites and cuts files of text-like and random data by a seed, with `fsync(2)`, asynchronous writeback or neither after each write, and exits 1 on any call that fails. |
| `test/h2collide.c` | `tmpfs` on the host, where every name comes out as given | names that share one directory hash, made from the null space of its CRC, are created, looked up, listed, renamed and removed each as itself. |
| `test/fsync-errseq.c` | ext4 on the same dm target in the same run, checked before HAMMER2's column is read | none of its own: it makes the calls of `script/fsync-errseq.sh` and prints what each answered. [more](README.harnesses.md#testfsync-errseqc) |
| `test/syntax-check.c` | the compiler is the reference | the carried headers define no name the kernel defines. |
| `test/contract/ctl-sparse-user.c` | `sparse` is the reference, and it must refuse this | the negative control for the syntax gate's sparse pass: a kernel pointer handed to `copy_to_user()` has to be refused, or that pass is blind to its own class. |
| `test/contract/ctl-sparse-error.c` | `sparse` is the reference, and it must refuse this | the second negative control for that pass: an error on a path outside `src/` has to be kept, since sparse reports none of its own checks after an error and a kernel header's would otherwise leave a file unread while it reads clean. |
| `test/rootfs/h2root-init.c` | the same file in both roles, which is the control | PID 1 runs off a HAMMER2 volume: it writes, syncs, reads back and powers off. The initramfs role and the on-volume role are the same binary, so a failure in either is not a difference between two builds. |

### Two files that another project uses

`test/crc32c-vectors.c` and `test/xxh64-vectors.c` are also compiled by a test
outside this repository. It reads their exit status, the words they print
(`Castagnoli ... MATCH`, `XXH64`, `want`) and the constants in capital letters.
`test-vectors-contract.sh` fails when one of these changes.

## Older notes

How each test came to be, what was wrong with it and what it found is in
[history/testing-notes.md](history/testing-notes.md), and, script by script, in
[history/harness-notes.md](history/harness-notes.md). What the runs measured is
in [history/verification-record.md](history/verification-record.md).

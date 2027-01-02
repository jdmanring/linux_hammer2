# How each script works

One section for each script and test program: what it does, what makes it fail,
and the control that shows it can fail. To choose a script or start one, read
[README.testing.md](README.testing.md) first.

| looking for | go to |
|---|---|
| files, names, seeks, compression | [Files and their contents](#files-and-their-contents) |
| power cuts, failed disks, damaged volumes | [Crashes, failed disks and damaged media](#crashes-failed-disks-and-damaged-media) |
| the same volume on DragonFly | [The same volume on DragonFly](#the-same-volume-on-dragonfly) |
| big trees, free space, speed | [Large trees, free space and speed](#large-trees-free-space-and-speed) |
| PFSes, snapshots, ioctls | [PFSes, snapshots and ioctls](#pfses-snapshots-and-ioctls) |
| copies between disks or computers, the lease | [Copies on another disk or computer](#copies-on-another-disk-or-computer) |
| the gates that need a description | [Gates](#gates) |
| static checkers and helpers | [Checkers of the source, and helpers](#checkers-of-the-source-and-helpers) |
| a program under `test/` | [Test programs](#test-programs) |

Words used in every section:

- **Control**: a run that must fail. Most controls are the driver with one rule
  taken out, loaded in place of the normal build. A test whose control passes
  tests nothing.
- **Could not run** (exit 2): the script did not reach the state it tests. It is
  neither a pass nor a failure.
- **`H2_KO`** names a driver built beforehand, for a script that takes one. Where
  a section says "debug build", that is `make HAMMER2_LOCKDEBUG=1`.
- **A hold**: a parameter ending in `_hold_ms` stops the debug build at one point
  for that many milliseconds, so that the script can act there.
- **Guest**: the virtual machine the driver runs in. **Host**: the computer the
  script is started on.

Unless a section says otherwise, a fleet script also fails on a warning, a BUG
or a lockdep report in the guest's kernel log, and runs `fsck_hammer2` on the
image afterwards.

The variables of a script are here, in the comment at its head, or in the table
[Variables](README.testing.md#variables). What was measured when a step was
added, and what a script found, is in
[history/harness-notes.md](history/harness-notes.md) under the same headings.

## Files and their contents

### `storm.sh`

Runs `test/hammer2-storm.c` on a new volume: writers through a mapping, writers
that call `fsync` or `fdatasync` after each write, a loop of `chmod`, and
readers, all on one set of files. After that it unmounts, drops the caches,
mounts again and checks every 4 KiB cell against the last write to it. Free
memory and slab are printed before and after, so that growth shows in a long
run.

A cycle ends after a set count of writes. Each takes a 64 KiB block, so a cycle
that ran by the clock would fill the volume. The count is half the volume at
`H2_STORM_PEROP` bytes a write; a cycle that used more than its budget fails.
`H2_STORM_SECS` ends a cycle early on a slow host, and `H2_STORM_CYCLES` sets
how many are run.

The output goes to `H2_STORM_LOG` as it arrives (`storm.log` in
`H2_FIXTURE_DIR`), with the guest's kernel log beside it as `storm.klog`.

### `big-folio.sh`

Whether a file cached in folios of several blocks reads and writes like one
cached a block at a time. It takes a debug build.

| step | what must hold |
|---|---|
| `big` | a 64 MiB file is cached in folios above 64 KiB, or the run is void, and its mapping has entries of 2 MiB |
| `part` | small writes are kept and do not send whole folios to the disk: under 24 MiB for a hundred of them, under 60 MiB with an `fsync(2)` each |
| `out` | while one block of a folio is on its way to the disk, a write to another block goes on and a write to that block waits |
| `random` | random reads and faults of a file that is not cached, one of them while the page cache is refused memory |
| `sparse` | the same for files of holes, compressed blocks and stored blocks, then a page written into each hole |
| `filled` | a page written while a read of the same block is held is not lost |
| `zlib` | eight files written, then read, at the same time in a directory set to zlib |
| `fsx` | xfstests' fsx beside a loop that syncs and drops the cache |
| `place` | a file without check codes sends only the 4 KiB pieces that changed |
| `first` | small files are cached a block to a folio, however they are first read |
| `newer` | blocks written again and not committed yet read as written again |
| `bad`, `lost` | a block overwritten on the media, or one the disk cannot read, fails alone |
| `node` | the device node and the file both show new bytes after a write that was held |
| `ring` | 32 cold reads sent to `io_uring` in one call, which must not sleep for each of them (`test/hammer2-uring.c`) |
| `laid` | a file written behind one that ends inside a 4 MiB segment has no block ahead of the one before it on the disk |
| `packed` | a cold stream of compressed blocks is as written, and the disk is asked for the next window before the last one ends |
| `ahead` | a mount reads as far ahead as its disk is set to, and 4 MiB at the least; random pages read through a mapping bring 4 MiB each once a few have missed |

### `compress.sh`

Whether what the driver compresses reads back as it was written. The files are
compared after a remount. The guest needs `lz4hc_compress` among its modules.

| step (`H2_ARM`) | what it does |
|---|---|
| `save` | logs that grow and are rewritten with an `fsync(2)` each time; enough blocks must have continued from their last save (`comp_joined`) |
| `bulk` | files rewritten by LZ4 and by zlib beside a loop of `sync -f` |
| `batch` | 64 MiB of programs written with one compressing task and with eight; both must be whole and take the same room within 2 MiB |
| `spare` | 1,200 programs left to the background sync and the same synced on request; only the first set may be compressed a second time, and it must take 4 percent less room |
| `store` | 200 shared libraries stored again by `script/hammer2-recompress.py` (`H2_RECOMPRESS` names another); bytes and times stay, the room falls by a quarter, and a file in use keeps its setting |

The controls: a kept result used without comparing its input, the result of the
neighboring block used, the second try made for a requested sync, and the
program without its lease or without putting the times back.

### `page-sums.sh`

Writes an 8 MiB file on a volume mounted with `-o pagesums` and reads it cold.

- One page of each of 100 blocks is read, by `read(2)` and through a mapping
  advised to be read at random. Each must be the file's, and the hundred must
  take less than 2 MiB from the disk. The same pages of a file written without
  the option must take 6 MiB or more, which shows that the count tells the two
  apart.
- Each of the sixteen pages of a block is damaged on the disk in turn, and every
  page of the block is read by itself. The damaged one must fail and the other
  fifteen must be right.
- A module without the sums (`H2_KO_OLD`) reads the file and writes a page into
  each of 64 blocks, which leaves the old sums beside a new check code. Every page
  must read as written. The same writes are made by this module without the
  option.
- `fsx` runs four seeds in calls of a page at most beside a loop that syncs and
  drops the cache.

The control is a module that takes any sum for right: it returned the 16 damaged
pages and failed that check alone.

### `small-blocks.sh`

Whether files whose blocks are cut into pieces (`-o smallblocks`) hold what was
written. It needs a debug build (`H2_KO`), a module without the option (`H2_KO_OLD`)
and an fsx binary (`H2_FSX`).
`H2_MORE=savelog,pagesums` mounts the volume with these options as well.

| step | what must hold |
|---|---|
| alone | one page changed in each of 400 blocks sends 8 MiB at most, where the whole blocks are 25 |
| rounds | 24 rounds of pages, a few bytes, runs, holes, a cut, a growth and stores through a mapping; after each, a `sync` and an empty cache the file is the copy in memory |
| snapshot | one taken among the rounds still has what the file had then |
| refused | a cut that fails at its end (`piece_fail`) makes `fsync(2)` fail and leaves the block as it was. With `savelog` the `fsync` has answered 0 from the log by then: the unmount says so in the kernel log, and the next mount has the new bytes |
| damaged | a piece damaged on the disk fails its read and nothing wrong is returned |
| whole | a file written anew takes one request a block again, and is right after two bulkfrees |
| off | with `nosmallblocks` nothing is cut, and what is in pieces is read |
| older | the module without the option refuses the volume |
| fsx | four seeds beside a loop that syncs and drops the cache |

Two modules are its controls, each built with one line changed. One that takes only
the first changed page of a block for changed fails nine checks. One that leaves a
failed cut as it is fails "the file has what fsync answered for after it" alone.

### `stale-memory.sh`

The first piece allocated in a 64 KiB block makes that block in memory without
reading it. Up to 1.0.193 the block was not cleared and was written whole, so
the volume's free space received what the memory had held before.

The script fills most of the guest's memory with a marker and frees it. It then
writes 3,000 files of a few bytes and 200 files of text that compresses, mounts
the volume again and compares every file. The host counts the marker in the
image. One is a failure.

The debug and the KASAN kernel clear memory as they hand it out, which hides the
fault, so the script refuses them (exit 2) and runs on a release kernel. Its
control is the module whose `hammer2_bmap_alloc()` calls `hammer2_io_newnz()`:
it left 9,359 markers where the cleared block leaves none.

### `refused-writes.sh`

Writes that fail part way. A call that failed must have changed nothing, a call
that worked must have done all of it, and what is in memory must be what the
next mount finds. It takes a debug build (`H2_KO`), since it refuses allocations
with `fail_alloc_after`.

| part | what it does |
|---|---|
| files that grow | 5,000 small files are grown by `truncate(2)` and `fallocate(2)`, alone and beside a writer (`test/grow-race.c`); none may read back as zeros |
| a file that leaves its inode | a file of 100 bytes grows to 5,100 with each of the first six allocations refused in turn; its first bytes must survive each |
| shared blocks | a file without check codes, and a file rewritten in emergency mode, whose blocks another file holds; the other file must not change, with room and with every allocation refused; an inode changed under `-o emerg` must keep its place on the disk |
| a changed check setting | the setting is changed inside the write of one block (`check_hold_ms`) |
| a truncation beside a store | the file is cut while a store through its mapping is held (`blockdirty_hold_ms`); no page past the new end may stay cached |
| a cut into an unreadable block | the call must fail and the size stay |
| names, links and counts | 21 kinds of create, link, rename, remove and truncate, each with its first twelve allocations refused in turn, alone and with all that follow; a `pfs-delete` that was refused must work when asked again |
| 300 long symbolic links | made beside a loop of syncs; each must read whole |
| a device that turns to errors | a program that saves to an open file must be told, not killed, and the `sync` and the unmount must end |
| a damaged index block | the sync must not write on it, and every file is there once its bytes are put back |
| 40 files moved, and the sync refused | after a power cut each file must have exactly one of its two names |
| every allocation of a sync refused | two bulkfree scans must be refused, and an unmount in that state must say in the log that it saved nothing |
| no memory for an inode | needs a kernel with fault injection; a failed create must leave no name |
| a create held with its directory locked | beside a `sync`, twelve times (`noname_hold_ms`); both must end |

Each part has as its control the driver from before the change it tests, or the
driver with that one rule removed.

### `names.sh`

Names that collide, and creates that run side by side. `H2_KO` names the module.

1. `test/h2collide.c` makes 60 names with one directory hash, at 48, 80 and 200
   letters, and creates, looks up, lists, renames and removes them.
2. Eight tasks make 40,000 files in one directory. The listing must be the names
   given, from memory and from the disk, and must hold 37,500 after 2,500 are
   removed.
3. Four tasks fill and empty a directory five times, while four more look up
   files that stay and files that never existed.
4. A lookup is held (`near_hold_ms`) while a sync empties and folds the index
   block it is about to lock. The file must be found.
5. 32 tasks write and `fsync(2)` in one directory. What each wrote last must be
   there after a remount.

Controls: a create that gives up at the first taken key fails step 1, and a
search that uses a deleted block stops the kernel in step 4.

### `inode-number.sh`

Whether a new file ever gets the number of a file that exists. A cluster of one
MASTER and one SLAVE is left with a change the SLAVE lacks, and both devices are
mounted by their `ROOT` for 20 s before the cluster is. The next number on both
devices must then be above every file's, 60 new files must be made, and the old
ones must read whole before and after another mount.

Two more arms set `inum_seed` to 0, which leaves the numbering as it was before
the fix. The files must be safe there too. No `fsync(2)` or `syncfs(2)` may
report an error for a create that was refused on its way to one that worked. The
script takes a debug build. The controls are the driver of 1.0.181 and four
builds with one part of the fix taken out.

### `inode-set-algo.sh`

Sets the check code or the compression of four files through
`test/hammer2-ioctl-exercise.c -a` and writes 256 KiB to each. Zlib at level 9
and SHA192 must be stored; compression method 9 and check algorithm 9 do not
exist and must be refused with `EINVAL`. The first three
files must read back equal after a remount, and a write and a `syncfs(2)` after
the fourth must work. A fifth file is written while its compression is changed
over and over, and must read back too. The control is a module without the
refusal, which stores both unknown values and then puts the device in error.

### `seek-matrix.sh`

`SEEK_DATA`, `SEEK_HOLE` and FIEMAP in the cases a test inside one mounted
volume cannot reach. Run plainly it has three: a snapshot taken while its source
is being written, a deduplicated copy whose saving is read from the free count,
and a hard stop of the guest while a synced file grows. The last must leave a
partial file, whose holes are then all read (`hammer2-seekprobe agree`).

Other modes replace those three:

| variable | what it does |
|---|---|
| `H2_SEEK_RACE=1` | truncates and writes back a file while a seek is held inside the driver, then compares the seek's two readers, a walk of the block tree and a scan, over a file of every shape; also damages an index block, which must answer `EIO` |
| `H2_SEEK_RACE_WANT=inside` or `after` | makes the order of the truncation and the seek a check |
| `H2_SEEK_TIME=1` | times seeks over sparse, dense, dirty and deep files and one that is a hole, `H2_SEEK_TIME_N` of each, `H2_REPEAT` times |
| `H2_SEEK_COLD=1` | times one `SEEK_HOLE` over a dense file with nothing cached on the guest or the host |
| `H2_SEEK_CONTEND=1` or `gap` | times small writes alone and beside a loop of seeks |
| `H2_SEEK_WINDOW=1` or `plain` | runs `test/hammer2-seek.c` on a mounted volume, with and without a debug build |

`H2_SEEK_DENSE_MB` sizes the dense file. `H2_SEEK_RULE_MS` and
`H2_SEEK_DEEP_RULE_US` fail a run whose median is above that many milliseconds
or microseconds. The timing modes belong on a release kernel
(`h2release-7.4tls`). `H2_REPEAT` is refused where the mode does not use it.

### `capabilities.sh`

Asks one mounted volume for each operation a Linux program may ask of a
filesystem, over a hundred, and compares the answers with the table in the script.
[README.capabilities.md](README.capabilities.md) is written from that table. An
answer that differs fails, and so does a name that appears on one side only.

`test/hammer2-caps.c` makes the calls: node types, limits, rename flags,
attributes and ACLs, times, `fallocate` modes, clone and copy, `RWF_` flags,
mappings, locks, and the ioctls other filesystems answer. The shell part adds
what needs a second mount: options, remounts, a loop device, overlayfs, a
freeze, and what an ordinary user may do. It also lists two directories the way
a 32-bit program does, one of them with 120 names whose hashes share their upper
half (`test/getdents-resume.c`).

The guest kernels have no loop device and no overlayfs. `H2_CAPS_MODS` names a
directory with `loop.ko` and `overlay.ko` built for them; without it those three
answers are void.

### `xfstests.sh`

Upstream xfstests on the guest, the tests named on the command line. The clone
at `H2_XFSTESTS` is never written to: a copy gets
[`test/xfstests/hammer2.patch`](#testxfstestshammer2patch).

Three things to know about its verdict:

- `check` prints "Passed all N tests" even when it skipped all of them. The
  script counts the tests that ran, and a batch where none did is could-not-run.
- Each test has its own time limit, `H2_XFSTESTS_TIMEOUT` (900 s). A test killed
  there failed.
- The tests in [`hammer2.exclude`](#testxfstestshammer2exclude) are left out,
  counted and named. `H2_XFSTESTS_EXCLUDE=none` runs them all.

The volumes are 3 GiB, or `H2_XFSTESTS_SIZE`. Removing a file frees nothing
until bulkfree runs, so generic/127 needs 24 GiB; below that it and every test
after it fail with `ENOSPC`. generic/127 also mixes the output of six programs
in one file, so the last line of each `.fsxlog` is printed, and those six lines
are the verdict.

`src/locktest`, used by generic/131, 571, 786 and 787, does not build with glibc
2.44 before upstream's `a952ecb`; the four tests then report it missing. The
`.out.bad` and `.full` files of a failed run are copied to
`xfstests-results-<date>` beside the images.

### `growfs.sh`

Grows two mounted volumes from 1 GiB to 9 GiB with `hammer2 growfs`, one of
format version 1 and one of version 2, writes 1.5 GiB past the old size, and
mounts them again. The new size must show in `df`, every write and sync must
work, and the files must match their hashes. Asked for the size it has, the grown
volume stays as it is; a smaller size and one past the disk are refused `EINVAL`.
Four changes are synced before the
last unmount, so that each header copy has been written: the new copies of a
grown volume are blank until then, and libhammer2 0.5.0 stops on a blank one.

Then a third volume is grown from 2 GiB with each request of the growth failed in
turn, by the kernel's fault injection (`CONFIG_FAIL_MAKE_REQUEST`; without it this
part is not run and says so). Where `growfs` answers 0, the next mount must show
the new size. Its control is a module that does not look at what the sync at the
end of `growfs` answers: it answers 0 for a size that was not saved.

Controls: a module that clears the header copies through the driver's own
buffers, which end at the old size, so that the first growth puts the device in
error, and one that adds the growth to `total_size` whatever the version, whose
version 1 volume does not mount again.

### `nfsd-export.sh`

A volume exported by a running `nfsd` and used through the export. This is the
only way to reach some of the file-handle code, which no system call calls. The
guest mounts its own export on 127.0.0.1, with `no_subtree_check` and with
`subtree_check`, each time with the server's cache empty, so that the handle has
to be decoded. It also tries a stale handle and a renamed file. The function
tracer counts the calls of the two decode functions and of `->fsync`, and each
must have been reached. The guest needs a kernel with `CONFIG_NFSD` and an NFS
client, named by `KDIR`.

### `root-boot.sh`

Boots a system from a HAMMER2 volume. It formats a 4 GiB image, puts a static
init on it, and starts `qemu-system-x86_64` with an initramfs that holds the
driver and mounts `root=`. Six lines of the boot's output are required, from the
module's load to process 1 writing, reading back and remounting read-only.
Before that, on the guest, it runs a program from the volume and writes a file
through a shared mapping.

The control is a second boot with a label the volume does not have. It must stop
at the mount and never reach process 1.

It needs `/dev/kvm`, `cpio`, `newfs_hammer2` and a kernel image, from `KDIR` or
`H2_BZIMAGE`. It does not show a distribution: no service manager, package
manager or shared library has run from the volume here.

## Crashes, failed disks and damaged media

### `crash-matrix.sh`

`crash-matrix.sh SECONDS` writes to a volume for that long and then stops the
writer in one of five ways. FreeBSD's port runs the same cells on the
`freebsd15` guest, so that this port is judged beside it.

| cell | how the writing ends |
|---|---|
| `kill` | the writing process is killed and the volume unmounted |
| `panic` | the guest kernel is made to panic |
| `power` | the host destroys the guest |
| `torn` | the host destroys the guest and zeroes half of the newest volume header |
| `sync` | the host destroys the guest while a task is inside this port's flush |

`fsck_hammer2` reads the image, then each port mounts a copy for writing, reads
every file, writes one more and syncs, and the results are checked again. The
transaction number (`mirror_tid`) of every valid header is printed, so that the
`torn` cell shows which header was lost. A `sync` cell that never catches a task
in the flush counts as could-not-run. On FreeBSD that cell always misses,
because its flush runs in kernel threads.

`H2_CRASH_REPS` (2) repeats each cell; `H2_CRASH_CELLS` and `H2_CRASH_WRITERS`
narrow a run. The FreeBSD guest is reached by the ssh alias `freebsd`, as a user
with passwordless `doas`, and needs the port installed.

### `cut-flush.sh`

`cut-flush.sh SECONDS` cuts off DragonFly instead. DragonFly writes small files
to a copy of `f5` with a `sync` every two hundred, and the host destroys it
after that many seconds. This port mounts one copy of the image, recovers it,
reads every file, writes one more and syncs. DragonFly then mounts that result
and recovers the other copy.

No cut has yet landed between the write of the freemap and the write of the
header, so a last stage makes that state: it lowers the header's `freemap_tid`
by `H2_CUT_LAG` transactions (4) and corrects the header's checksums. This
port's mount must announce the recovery, and both checkers must find the volume
clean.

### `commit-group.sh`

What an `fsync(2)` leaves on the media. An `fsync` here commits only the part of
the tree that the file depends on, so the script asks whether that part is
always complete. `H2_ARM` picks the arms, `H2_KO` a debug build.

- **`steps`** makes one chosen change, syncs one file, and reads a copy of the
  image as it stands at that moment. The table has examples, and the comment at
  the head of the script lists every step.
- **`load`** has tasks `fsync` eight kinds of change beside tasks that only
  create files (`test/commit-group.c`), destroys the guest at a moment that
  moves from round to round, and looks for everything that was acknowledged.
- **`record`**, not run by default, records every write with `dm-log-writes`,
  and `commit-replay.py` reads the volume as it stood after each header, on a
  disk that lost its whole cache at that moment.

| kind of step | examples |
|---|---|
| changes that share a directory or a file | two directory moves, the second of which alone would make a loop; a file moved out of a subdirectory of the directory synced |
| a file changed while it is being synced | overwritten, grown or cut between the writeback and the commit (`append`, `grown`, `waiter`) |
| a block still on its way to the disk | sent straight from the file, from a private copy, or in place for a file without check codes (`direct`, `copied`) |
| the same bytes twice | a file that shares its blocks with one written back and never saved (`twin`) |
| index blocks that change underneath | folded away or punched (`fold`, `punch`) |
| `killed` | 30 programs killed during a save on a slow disk; no read may be given up for it |
| `moved` | the disk fails for the length of one create, sixteen times; no later save may be refused |
| `header`, `stale` | no memory for the volume header at a commit, and at a mount |
| `line` | with the disk at 20 MB/s and 500 MiB written, at most 64 MiB may be under way |

`fsck_hammer2` and `h2-dangling.py` read every image. The controls are drivers
with one rule of the commit taken out, and each must fail the steps that rule is
for.

### `save-log.sh`

Six tasks of `test/save-log.c` change a file each and save every step on a volume
mounted with `-o savelog`. Most steps are one to three writes of any place and
length; the others cut the file, grow it, punch or zero a part, change its mode or
store through a mapping. A seventh task makes, renames and removes files, so that
commits come in between.

- While they run the host notes which step each task has been answered for, then
  copies the image in one instant. Each copy is mounted read-only, which must write
  nothing, then writable: each file must be as its acknowledged step left it, or as
  a later one did. So must it be at the mount after that, which takes the log off.
- In every other round a write of the log is left out now and then, or a commit
  fails ahead of its header (`fail_cache_flush`, a debug module). In the last round
  the volume has 1 GiB and another task fills it.
- With a block the disk cannot read under one of three saved files, the mount
  is read-only, and the next one, with the block back, has all three saves.
- More than half of the saves must have gone to the log, and some copies must have
  had records to put back.
- `script/save-log-edit.py` writes the first buffer of a log out again with one
  field changed and its check code made good. One that is not the volume's must be
  left alone. One that cannot be right must make the mount a read-only one with no
  file changed. Random ones must do the kernel no harm.
- All four copies of the volume header must have the new version when the mount with
  `savelog` returns, and the old one again after the mount with `nosavelog`.
- A module without the log (`H2_KO_OLD`) must refuse the volume, and mount it after
  a mount with `nosavelog`.

Its controls are modules with one rule taken out: a saved file that the next commit
does not count, its pages left out of that commit, a base that is always the same,
a save answered ahead of its write, a failed write taken for done, and a change no
record holds that is not noted.

### `sync-writers.sh`

Aims at the tasks that write a sync's files beside the kernel's own
(`hammer2_sync_writers()`). Files of 1 byte to 100 KiB are made on the host
with their sums and unpacked on the volume for each step; on a
`HAMMER2_LOCKDEBUG` module (`H2_KO`), `writers_hold_ms` holds each helper
with a file in its hands.

- `umount` right after the unpack, helpers held 2 s: the unmount takes that
  long, no inode is busy, and the next mount has every file.
- `syncfs(2)`, and the image copied on the host the moment it answers: the
  copy, mounted by a module loaded again, has every file. One write that
  went ahead of the commit is kept from the disk for 5 s meanwhile
  (`ahead_hold_ms`), and the volume header has to wait for it; three rounds.
  On a disk without seeks a large sync sends its inodes ahead as well. The
  test tells its guest that the disk has none, and `sync_sends` has to show
  that it happened. Ahead of the last of them a directory of 30,000 names
  loses half and has 3,000 renamed. The copy must have exactly the names that
  are left, and `index_flushes` has to show that several tasks flushed the
  index blocks of the volume and of that directory.
- Two `syncfs(2)` and a `sync(1)` at once, five times, so that one ends the
  helpers while another starts them.
- Saves, unpacked files and syncs side by side, 20 s, with a wait between two blocks
  that go ahead in one request (`ahead_gap_ms`). A save may hold the next block and
  wait for the one before it. `ahead_busy` has to show that it did, and all have to end.
- Two unpack beside three that sync, 20 s, without the hold; `fsck_hammer2`
  reads what is left, and must refuse the copy with a header byte changed.
  A file whose index block another task splits is flushed again under its new
  one, and the kernel log must not mention it.

A step that never logged its hold, or never sent an inode ahead, makes the
run COULD-NOT-RUN. There are three controls:

- `hammer2_sync_writers_end()` returns at once: the unmount leaves inodes busy.
- The volume step waits neither in `hammer2_direct_wait()` nor in
  `hammer2_dev_write_wait()`: the copy lacks files. One of its three rounds may
  pass, since the commit's pass over the dirty blocks waits for a held one that
  has changed again.
- `hammer2_dev_write_ahead()` waits for a block's lock with its request unsent:
  the saves never end.

### `rename-cut.sh`

Renames and a power cut. A directory that was just made is renamed into another
parent and both parents are synced, by eight writers beside a ninth that fills
and removes files. The host destroys the guest and asks of the volume everything
it had read as acknowledged. `h2-dangling.py` reads the cut image first, so that
a directory with two names is found before a mount could hide it. `H2_ROUNDS`
(12) sets the number of cuts.

A file that was being removed when the power went may leave its inode, with link
count 0 and no name. That is a line in the report and no failure, since the next
bulkfree frees it (`nameless.sh`).

`H2_CUT_FAULT=1` is the control: it gives one directory a second name in the
image's dump, which the reader must find.

### `recovery-refuse.sh`

A volume whose recovery after a crash cannot finish. The guest fills a 1 GiB
volume, and the host sets the header so that a recovery is due, as
`cut-flush.sh` does. Then copies are mounted:

| copy | what must happen |
|---|---|
| undamaged | the recovery is announced, 128 MiB of new data fits, and every old file still reads |
| undamaged, with the freemap of three files ago | 2,000 new small files must not land on those three |
| one byte of an index block changed | the mount for writing is refused, the media is unchanged, and a read-only mount reads the files |
| one byte of the freemap changed | the same |

A second PFS on the volume must go through the same recovery and be refused by
the same damage. The control is a module from before the check, which mounts both
damaged copies and writes a header over them. `H2_KO` names the module.

### `nameless.sh`

Files that were removed while a program had them open, and then a power cut.
Twenty files of 1 MiB and a directory in `ROOT`, and five files in a second PFS,
are removed while open and synced. After the cut the media must hold those 26
inodes without a name, or the run could not read.

Both PFSes are mounted again, three more files are removed while open, and
`ROOT` is asked for three bulkfrees. The 26 must be gone and their space free;
the three open files must still read, also after 200 MiB is written over the
freed space. The controls are the driver before the change, which leaves the 26,
and one without the two tests for an inode in memory, which takes the blocks of
the open files.

### `ahead.sh`

The allocator marks a whole 4 MiB segment as used when it takes the first block
from it, and hands out the rest from memory. This script asks whether that costs
more than space for a while. The power is cut with segments taken: every file
saved before must be whole, and a bulkfree must free the rest. After a clean
unmount, which gives segments back, the next bulkfree must find fewer than 200
blocks to free. Writing and removing one file six times must leave the free
count within 2 MiB, and 900 MiB of data and 3,000 small files written afterwards
must read as written. It takes a debug build.

### `unnamed.sh`

A sync should leave out blocks that nothing refers to any more, and only those.
Of 4,000 renamed files half are removed, and the sync must write at least
1,500 KiB less than a sync after the renames alone. Eight rounds then keep one
inode of four in a buffer, with bulkfrees between them, and 4,000 times four
files are made and three removed beside a process that syncs all the time. Every
file that was kept must read back after an unmount. It takes a debug build.

### `flush-disks.sh`

A volume of two disks must flush the write cache of both, and the second one
before the header is written. A 1 GiB pair is filled past its first disk and a
file is written and synced 20 times. The kernel's counters say whether both
disks were flushed. The block layer's trace says when: no header may be sent
while the second disk has completed a write since its last flush.

A disk that reports no write cache, or a run that never wrote the second disk,
is could-not-run. Controls: a module that never flushes the second disk, and one
that flushes it after the header.

### `fault-sweep.sh`

What is left of a volume after any one disk request of a change failed.
Eighteen operations (a file made, saved, linked, renamed, removed, rewritten,
grown, cut short or read, a directory made and removed, a mount, an unmount and
others) are each run with their first request failed, then the second, until none
is left. After each round a new file is saved, the volume is mounted again, and
everything that was answered for is read back.

| arm (`H2_ARM`) | what fails |
|---|---|
| `io` | each disk request of the operation's own task |
| `disk` | each request to the disk, whoever sends it, up to the end of the `syncfs` that follows |
| `mem` | each memory allocation of the operation |
| `work` | one allocation of the driver in whichever task asks, its own workers included, in a hundred places from the start of the operation to the end of the `syncfs`; the report names the tasks and functions that were refused. One operation more, `many`, makes 150 files, so that the sync takes helpers |
| `kill` | nothing: the program is killed after 1 ms, 2 ms and so on, on a slowed disk |

`fsck_hammer2` and `h2-dangling.py` read the image after each operation. The
controls are the drivers from before the two fixes the script was written for.

### `fsync-errseq.sh`

What `fsync(2)` and `syncfs(2)` tell each open file after the disk failed once.
ext4 on the same device is the reference: its answers are checked first, and a
run where they are not those of the kernel of record is could-not-run.

| arm | the failure | what must be answered |
|---|---|---|
| dm `error` | every request fails, no write is lost | as on ext4: the file whose write failed, and `syncfs`, are told once |
| the same, a changed mode alone | the read the flush needs fails, which belongs to no file | the `fsync` fails and the volume stays at its last commit, so later ones answer `EIO` too; it mounts again with every byte saved before |
| `seek` | the allocation of a second block fails | `read`, `SEEK_DATA`, `SEEK_HOLE`, `cp` and FIEMAP must all still show the block, which is only in memory |
| dm-flakey `error_writes` | writes fail and blocks are lost | the device is in error: later syncs, writes and creates answer `EIO`, on a second PFS of the volume too, while another volume goes on; after an unmount the volume mounts with its last commit |
| the header's block alone | its reads fail during a rewrite | the `fsync` answers 0 and the media holds what it answered for |

`H2_DM_FLAKEY` names a `dm-flakey.ko` for the guest's kernel; no guest kernel
here has one. `H2_KO` names the module. A module without the mark on the device
fails the fourth arm: it accepts the later write, and its next sync writes a
header that names lost blocks.

### `hpanic-contain.sh`

Puts the device in error on purpose, with the debug parameter `debug_hpanic`,
and reads what still reaches the media.

- Plainly run, twenty files are synced, the fault is made, twenty more are
  written and the guest is destroyed. The first twenty must be there and none of
  the others. With `H2_KNOB=0`, the control, all forty are.
- With `H2_KNOB=3` the fault is met inside a sync. That sync must fail with
  `EIO`, a create must be refused, the unmount and the unload must work, and no
  block of the device may change. `H2_KNOB=0 H2_ACCEPT_CONTROL=1` is the same
  without the fault.

### `sync-io-fault.sh`

One failed disk request during a synced write, by the kernel's own injector,
`fail_make_request`. The fault is limited to code of this driver, so that the
guest's root disk is not failed too. Both the device's `make-it-fail` flag and
the fault's attributes have to be set, or nothing is injected.

A run counts only if the number of injected faults is not zero and the trace
names a function of this driver. It fails four requests (`times=4`), since a
disk that fails everything is a different question.

### `fuzz-mount.sh`

`fuzz-mount.sh N SEED` takes `N` copies of a small image, changes a few bytes in
each, and mounts, lists and reads them one after another. A mount may work or be
refused, and a file may read or fail with `EIO`. What fails the run is a kernel
report, a hung task, a module that does not unload, or a guest that stops
answering. The log names every changed byte, so an image can be made again from
its seed and number.

Two controls run first: the seed itself must mount and read, and the seed with
one bit of its header's checksum changed must be refused.

`H2_FUZZ_WRITE=1` mounts each image for writing and writes to it: a new file,
256 KiB of random data, a directory and one removal, then a `sync` and an
unmount. A device put in error is counted separately there, and is not a kernel
report.

The seed image is small, because changed bytes should hit something other than
zeros. It is made like this:

    truncate -s 64M $H2_FIXTURE_DIR/fz-seed.img
    newfs_hammer2 -L FUZZ $H2_FIXTURE_DIR/fz-seed.img
    # on the guest, with the module loaded and the image attached:
    # mount, create a few directories, files at several
    # sizes, a symlink and a hard link, sync, unmount

The images are changed under `/var/tmp/hammer2-fuzz`, because libvirt takes
ownership of a file it attaches. The guest is started only under
`H2_FIXTURE_START=1`.

### `header-refusals.sh`

Each field that the mount checks in a volume header, made wrong one at a time. A
random change to a header is stopped by the check code first, so `fuzz-mount.sh`
never reaches these checks; here the check codes are made anew after each change.

There are five disks: a volume of format version 1, two of version 2, and one of
version 2 on two disks. For each of the 37 cases the guest writes the changed
header, mounts, and puts the header back. A case is met only if the mount failed
and the kernel printed the line that belongs to that field. The unchanged headers
go through the same steps at the start and at the end, and must mount: a header
the script got wrong would otherwise be refused each time, and every case would
look met. `--cases` prints the list and starts nothing.

Then the mounts that go on without what they were asked for: the save log and the
small blocks on a volume of version 1, of two disks or in a cluster, and a part of
a cluster that has to stay out of it or finds all eight places taken.

### `bulkfree-badmap.sh`

Fills 5 GB of an 8 GiB volume, so that its freemap has an index block, changes
one byte of that block and runs `hammer2 bulkfree`, or, with `H2_BADMAP=alloc`,
writes files there. The command or the write must be told, and the volume must
unmount. A run that never met the damaged block fails. `H2_KO` names the module.

## The same volume on DragonFly

### `f4-roundtrip.sh`

Formats a 2 GiB image, has the Linux guest write a tree and its checksums, has
DragonFly check them and write a tree of its own, and has Linux check that.
Neither side is compared with itself. The tree has a zlib file, a log saved line
by line and programs that LZ4 compressed twice. DragonFly also rewrites, extends
and cuts large files written here, which are then read here.

`H2_F4_OPTS=pagesums` mounts with that option here: DragonFly then reads and
changes blocks that carry a sum for each page. At the end a page of each of 100
blocks is read, which takes less than 2 MiB from the disk with the sums and more
than 6 MiB without.

`H2_F4_TERM=1` puts a cluster row with lease term 3 on the volume, which
DragonFly must leave as it found it. Both guests must be shut down when the
script starts. `H2_NEWFS` and `H2_FSCK` name the tools when they are not on
`PATH`.

### `pfs-domains.sh`

Creates three PFSes through this port's ioctl beside the one the volume has,
mounts each by its label, and writes a tree and checksums in each. DragonFly
mounts each by label, checks every file and lists the PFSes. A snapshot is taken
of the first, mounted for writing and changed; DragonFly must see the change in
the snapshot and not in the original.

`H2_PFS_DOMAINS` names the roots (`SYSTEM`, `STORE` and `CACHE`), `H2_PFS_SNAP`
the snapshot. `H2_PFS_VOLUMES=2` uses a filesystem across two images and fills
the first root with `H2_PFS_FILL` MB (1200), so that the writes reach the second.

### `dfly-enospc.sh`

The full-volume test on DragonFly itself, to show a defect of the shared code on
the system it comes from before it is reported there. It needs a DragonFly kernel
with two added sysctls, `vfs.hammer2.fail_alloc_after` and
`vfs.hammer2.alloc_count`, which
[upstream/README-provenance.md](upstream/README-provenance.md) describes; on a
release kernel it says that nothing was refused. The refusal is lifted after
`H2_KNOB_LIFT` seconds (120), because left in place it stops DragonFly's syncer
for good. It prints the writers' last error, the file count before and after a
remount, the kernel's messages and the result of fsck.

## Large trees, free space and speed

### `million-tree.sh`

Writes `H2_TREE_FILES` files (a million) under `H2_TREE_FANOUT` directories,
each holding its own path, then mounts the volume again and counts them. 200 are
checked by content. DragonFly mounts the same volume and does the same. The
count on each side must be the count written. The script prints the rate, the
times, free memory at each step and the module's slab.

| variable | what it does |
|---|---|
| `H2_TREE_WRITERS` | shells that write at once |
| `H2_TREE_CHURN=1` | adds: a tenth of the tree deleted and written again with a snapshot taken meanwhile, the snapshot counted on both sides, and the whole tree deleted |
| `H2_TREE_PERF` | a `perf` binary; the run is recorded and kept under `H2_TREE_PERF_OUT`. Its times are not readings, and `H2_REPEAT` is refused |
| `H2_REPEAT` | runs the script that many times and counts the outcomes; logs go to `H2_LOGDIR` |
| `H2_TREE_MODARGS`, `H2_TREE_GUESTPRE` | module parameters, and a command on the guest before the load. `nofs_scope=0` lets a memory allocation made under a lock of the driver call back into the filesystem: a control |

Any error a walk prints fails the run. If a name has no inode, the image is kept
as `million-tree.img.failed`.

### `nix-closure.sh`

Copies a real Nix closure, named by its store path in `H2_CLOSURE`, into a
HAMMER2 volume with `cp -a` and reads it cold beside the same closure in
squashfs, erofs and ext4. Three readings are taken of each: a walk of the
metadata, a full read, and a read that hashes every file. The hashes, symlink
targets and hard links must equal the source. DragonFly then counts the volume
and checks it. Speeds are printed and never judged.

| variable | what it does |
|---|---|
| `H2_NC_JOBS` | writers that copy at once |
| `H2_NC_GC=0` | skips the last part, in which every other store path is removed while a reader walks the rest |
| `H2_NC_EXT4=0` | skips ext4 |
| `H2_NC_GUESTPRE` | a command on the guest before the module is loaded |

The guest's kernel log is saved as `H2_CLOSURE_DMESG`. The guest needs squashfs
and erofs as modules.

### `bulkfree.sh`

Removing a file frees nothing in HAMMER2. A bulkfree scan does, in two passes:
the first marks a block that nothing refers to, the second frees it if it is
still unreferenced. The script writes `H2_BF_MB` files of 1 MiB, removes them,
runs `hammer2 bulkfree` twice and reads the free space after each step. The free
space must stay as it was at the removal (a quarter of the set is allowed for),
or the scan is not what is measured. DragonFly then runs one pass of its own,
which must find less than a quarter of the set left to free.

### `throughput.sh`

Writes one random file, 512 MiB or `H2_TP_MIB`, to HAMMER2, ext4 and btrfs, and
reads it back at requests of 1 MiB and 64 KiB after a remount. Each file is read
once before the timed reads, so a timed read is cold in the guest and cached on
the host. DragonFly writes and reads a file of the same size on the same volume.
The host reads the layout of both files from the image and counts how many
blocks follow each other. Speeds are printed and never judged; a wrong hash or
block count fails the run.

| variable | what it does |
|---|---|
| `H2_TP_WRITERS` | splits the total between that many writers, each with a file of its own |
| `H2_TP_PERF` | a `perf` binary; the recording is kept under `H2_TP_PERF_OUT`, and the rates of that run are not readings |

The script also runs `test/hammer2-mmap-exercise.c race`, which stores through
eight mappings while the files are written back. No block may change while the
driver is reading it: `folio_changed` counts that and must be 0.
With lockdep, `order_check` counts inodes changed outside their order and must
be 0 too. If DragonFly stops answering, its screen, registers and volume are
kept by `script/guest-console.sh` before it is reset.

### `latency.sh`

What one operation costs, on HAMMER2, ext4 and btrfs in the same guest, measured
by `test/hammer2-latency.c`:

- random reads of 4 KiB, and of a whole 64 KiB block with and without
  `POSIX_FADV_WILLNEED`;
- random writes of 4 KiB with an `fsync` each, and one `fsync` for eight;
- small files created, then looked up cold, then removed, in one directory.

A read answered from memory would look like a very good result. So the file is
larger than the guest's memory (`H2_LAT_MIB`, 256 at least), the caches are
dropped, and a median under a microsecond fails the run. The host runs the same
program on `tmpfs` first, which must fail that check. Every block read is
compared with a sum taken when it was written.

`H2_LAT_PERF` names a `perf` binary, with the recordings under
`H2_LAT_PERF_OUT`; the times of such a run are not readings.

## PFSes, snapshots and ioctls

### `pfs-create-race.sh`

An unmount aimed inside the create of a PFS that joins a cluster on the device
being unmounted. `pfsalloc_hold_ms` holds the create after it has walked the
list of PFSes, and the unmount must wait for it. Both PFSes on the other volume
must mount afterwards, and no kernel thread of the driver may be left after the
last unmount. A module without the lock reads freed memory there.

`H2_SNAP_RACE=1` adds the same question for a snapshot (`pfsalloc_walk_hold_ms`),
whose control needs the KASAN kernel to be seen. A run that never reached a hold
is could-not-run. It takes a debug build.

### `sync-root-entry.sh`

Changes to a PFS root made between the two stages of a sync. A name must never
be on the media without its inode. `rootsync_hold_ms` holds each sync for 200 ms
between the stages while `test/rootchurn.c` creates, removes, renames or links
in the root, and `script/h2-dangling.py` reads every snapshot taken there.

| arm (`H2_ROOT_ARM`) | what it does |
|---|---|
| the default | with `rootsync_mode` 1, the driver's own, and 2, which starts the sync again for the root as a cluster does, no snapshot may hold a name without an inode; with 0, DragonFly's way, every create round must fail, or the test missed the window |
| `measure` | times root changes beside a loop of `syncfs(2)`, and checks only that a sync restarts a limited number of times (`rootsync_free` + 1) |
| `snapfsync` | syncs the root while a snapshot copies it (`snapshot_hold_ms`) |

The `tree` kind moves two directories so that the moves are only valid in one
order; a sync that takes the second alone leaves a loop of directories that
no path reaches.
It takes a debug build.

### `ioctl-remote.sh`

The ioctls that write a volume's list of cluster members, `copyinfo[]`, through
`test/h2ioctl-remote.c`. Each part checks every answer:

1. **The rows**, 40 cases: numbers out of range and the two the format reserves,
   unknown types and flags, text without an end, a full table, and a read-only
   mount, where every change is refused.
2. **The lease term**, 34 cases, through the debug parameter `lease_grant`: a
   term never goes down or is granted twice, the last row of a member cannot be
   deleted, and a member mounts read-write only through an election.
3. **A device in error**, 32 cases, under dm-flakey (`H2_DM_FLAKEY`): a grant
   whose header write failed answers `EIO`, and so does every other ioctl that
   writes; after a repair the last committed term is what counts.
4. **A failed flush in the middle of a grant**: the grant answers `EIO`.

`H2_LEASE_CUT=1` runs only a power cut between the commit of a grant and its
answer. `H2_FLUSH_FAIL=1` runs only the failed cache flush, 31 checks on three
volumes. Each rule has a control with that rule taken out. Without a debug build
the run is could-not-run.

### `ioctl-race.sh`

The same ioctls beside each other for `H2_RACE_SECS` (60). Four programs
(`test/h2ioctl-race.c`) write, read and delete four shared rows, while their PFS
is remounted in a loop and unmounted every second, and a second PFS is mounted,
written and unmounted. A row is one number repeated in all its fields, so a row
read half-written disagrees with itself; none may. A loop that ran fewer than
ten times is could-not-run. The control copies a row before it takes the lock.

## Copies on another disk or computer

Read [CAPABILITIES_MATRIX.md](CAPABILITIES_MATRIX.md) for what the cluster can
do. The scripts here use a few words of their design notes: a *pass* is one run
of the thread that copies a MASTER to a SLAVE; its *source* and *target* are the
snapshots it takes on each side; a pass is *verified* when a last round found
nothing left to copy.

### `cluster-sync.sh`

The synchronization thread on two volumes of one guest. At the end the two
copies are compared entry for entry and block for block from their media, and
both volumes must be clean by `fsck_hammer2`.

| phase | what happens |
|---|---|
| 1 | a SLAVE alone: its thread runs passes and stops at an unmount and at `pfs-delete` |
| 2 | a SLAVE is made after its MASTER has files; the first pass copies them |
| 2c | files are replaced and removed on the MASTER alone while the SLAVE is away |
| 3 | files are changed, made, renamed and removed on the MASTER with the SLAVE present |
| 3c | the audit of a pruned pass, under `H2_AUDIT` |
| 4 | 20,000 files are written through the cluster, then 20,000 more with the SLAVE away, so that a pass is long enough to interrupt; the MASTER is changed inside that pass, which must copy the state its snapshot holds; then the SLAVE is unmounted in the middle |
| 5 | the SLAVE returns; the thread finds its target, copies the rest and deletes the target |
| 6 | under `H2_CRASH=1`: the guest's power is cut in the middle of a pass, both images are read, and the restarted guest must finish the copy |

Every run also checks that an idle MASTER costs only idle passes (not after the
changes `delete` and `rename` below), that no pass runs out of rounds, that no
snapshot of a pass is left over, and that kmemleak finds nothing. With
`H2_SYNC_SNAPSHOT=0` the checks of the snapshots are left out.

**Faults and stops**

| variable | what it does |
|---|---|
| `H2_FAULT=N`, `H2_FAULT2=N` | refuse N allocations in the first pass, or in the replacing and deleting of phase 2c |
| `H2_STOP_DEPTH`, `H2_STOP_ROUND=2` | where phase 4's stop lands: after that many copies, or in the second round |
| `H2_CRASH=1`, `H2_CRASH_DEPTH` | phase 6, and how many copies before the cut |
| `H2_COLLAPSE=1` or `2` | an index block is folded away while the pass inserts under it |
| `H2_LIVE_HOLD=1` | a create through the cluster while a pass holds the same directory on the SLAVE; both must end |
| `H2_SYNC_SRCDEL=1` | `pfs-delete` of the snapshot a pass is reading; it must be refused |
| `H2_SYNC_SEEKVOTE=1` | seeks and a small write through the cluster while the SLAVE holds an old block |
| `H2_SYNC_SNAPSHOT=0` | the control for the snapshots: the pass reads the live MASTER |

**A pass timed over a tree.** `H2_PASS_TREE=<n>` replaces the phases by a tree
of `n` small files and `H2_PASS_CHANGES` changes (3), each followed by one pass
whose time, scans and memory are printed.

| variable | what it does |
|---|---|
| `H2_PASS_SHAPE` | the change: `one` file, `few` (8 directories), `spread` (100 directories), `delete`, `rename`, `bulk` (4,000 files) or `frozen` |
| `H2_FROZEN_CHANGE` | under `frozen`, which of those changes is made while the threads are stopped, so that the pass is timed alone |
| `H2_NOFRONT=0` | the control for `frozen`: the SLAVE gets the write directly, and the pass must copy nothing |
| `H2_TREE_FANOUT`, `H2_TREE_WRITERS`, `H2_TREE_SECS` | directories (1000), shells that write the tree (4), and the limit of each wait (3600 s) |
| `H2_SYNC_WALKS` | the module's `sync_walks`; `alt` changes it from one change to the next |
| `H2_SYNC_NARROW=1` | the later rounds of a pass look only at the keys the round before acted on, and the script counts that none is missed |
| `H2_NARROW_ALTER=1` or `control` | its control: the SLAVE is damaged outside those keys, and the pass must not verify; under `control` the module lacks the rule |
| `H2_FORCE_RESCAN=1`, `H2_FAIL_STAMP=1` | a pass that has to compare every inode, and one whose last write fails |

**The pruned pass**, which skips parts of the tree that have not changed
([SYNC_DESIGN.md](SYNC_DESIGN.md)):

| variable | what it does |
|---|---|
| `H2_PRUNE=1` or `cycle` | turns pruning on, or takes turns between unpruned, pruned and the original pass over one tree |
| `H2_PRUNE_K` | every how many passes one is audited, that is, compared whole |
| `H2_AUDIT` | `clean`: the audit agrees. `alter`: the SLAVE is damaged where pruning skips, which the audit must find and repair. `raise`, `void`, `early`: changes the audit must not mistake for that damage. `space`: the room the kept target takes |
| `H2_AUDIT_CHURN=n` | with `space`, files rewritten before each pass |
| `H2_ALTER_HELD=1` | the damaged inode is one in use |
| `H2_VETO_HOOK=1` to `7` | one at a time, each condition under which a pass must not prune |
| `H2_HOOK_BULK` | files written first so that there is an index block to skip (4000) |

Most of these need `H2_LOCKDEBUG=1`, or an `H2_KO` built that way, and are
could-not-run without it. `H2_DEBUG` is the module's print mask, `H2_RESUME_SECS`
the limit of phase 5, and `H2_RUN_TIMEOUT` the limit of the run in seconds (600,
or 14,400 with `H2_PASS_TREE`; four times that on a KASAN kernel).

`--selftest` needs no guest and runs first in every run. It counts each log
pattern of the script over sample lines and compares each sample with a print in
the source (`H2_SRC` names another tree), so that a changed message is an error
and not a count of zero. The
report, the kernel log and a copy of the script are kept beside the images as
`cluster-run-<stamp>`.

### `cluster-quorum.sh`

Two MASTERs of one cluster on two volumes, where both must agree before a lookup
is answered. Files are written through the cluster, read back after a remount
and compared with sums made before; each volume is then read alone. The number
of support threads shows that the second volume is really used, since one MASTER
alone would pass every other check. `H2_QUORUM_CONTROL=1` changes a file after
its sum was taken and must fail.

| variable | what it does |
|---|---|
| `H2_QUORUM_SEEKVOTE=1` | builds the debug module and tests the harder cases below |
| `H2_QUORUM_CONTEND=n` | times a write beside a loop of seeks on a file of n MiB |
| `H2_QUORUM_RULE_MS=m`, `H2_QUORUM_SPLIT=1` | a limit for that time, and the same with one block the MASTERs disagree on |
| `H2_QUORUM_REFUSE=1` | refuses one MASTER an allocation where the other has room, for files that grow and files that are removed; its control is a module from before the change, named by `H2_KO` |
| `H2_QUORUM_IDLE=n` | keeps the cluster mounted n seconds more |

The cases under `H2_QUORUM_SEEKVOTE=1`:

- blocks written on one MASTER only: a read, a seek or a small write there
  answers `EIO`, and other blocks of the file go on working;
- a write held between the first MASTER and the second for 2 s
  (`xop_gap_ms`): a seek, FIEMAP, FIBMAP, a read, a write and a read-ahead of
  that block must each wait and then answer. With `xop_order_off` they must
  fail, which is the control;
- a stream of 256 MiB beside a loop of seeks and maps;
- a page that is written while the MASTERs hold different versions of its block.

A case whose window closed before the call reached it is could-not-run. Two
MASTERs agree by transaction number, so a block that one was refused is not
repaired by asking again; `H2_QUORUM_REFUSE` shows that limit and does not get
around it.

### `cluster-dmsg.sh`

The message layer inside the kernel, on one guest. `test/h2attach.c` hands one
end of a socket pair to a mount and plays the program at the other end. Every
reading is a count, and the number of PFSes announced is compared with what the
`hammer2` tool lists, so that a peer that never saw a frame cannot pass.

The plain run tests:

- the greeting: the kernel announces itself and one entry per PFS;
- a broken frame (a wrong magic, an impossible size, a wrong checksum): the link
  ends and the log says why;
- closing: a new link in place of an old one, a half-closed one, and an unmount
  while the peer says nothing;
- the remote read: listing a directory, looking up a name, reading and mapping a
  file, each compared with what the guest itself reads, and a peer that stops
  taking answers;
- what must be refused: a pipe, an unconnected socket, a command that would
  change the volume, a cluster that is not mounted, and every bad combination of
  TLS settings.

| variable | what it does |
|---|---|
| `H2_CRC_CONTROL=1` | the control: a module without the checksum test and without the limit on unanswered replies |
| `H2_DMSG_CLUSTERFD=1` | only the link given to a mount as `cluster_fd=`, with a peer that never answers |
| `H2_DMSG_TLS=1` | only the TLS link: right, wrong, revoked and unusable keys, several links at once, a handshake that never ends, each special TLS record, and that a link serves only the clusters its key is bound to |
| with `H2_DMSG_HOLDS=1` | only the races of a link that is being replaced, each made with a hold |
| with `H2_DMSG_LEASE=1` | only the lease commands, each with the answer or the refusal it must get |

It needs, on the guest:

- `hammer2`; and for `H2_DMSG_CLUSTERFD=1`, `socat` and `bash`;
- for `H2_DMSG_TLS=1`: `tlshd` run by `s6-supervise` with `[debug] loglevel` of
  1 or more, `nvme-keyring`, `tcpdump`, `keyctl`, and `cc` with the headers of
  GnuTLS, which the host needs too.

On a kernel without `NET_HANDSHAKE` the TLS refusals are read as `EOPNOTSUPP`.

### `cluster-wire.sh`

Two guests with a relay between them. A holds the MASTER and B the SLAVE of one
cluster, or, under `H2_LEASE`, both are MASTERs. The relay, `test/h2loop.c` on
the host, passes the frames on, can delay, drop, change or repeat them, and
writes down each thing it did. Both kernels' logs are read; one side alone never
decides.

The plain run mounts B's side with nothing of its own on the disk, so every file
it reads came from A. All files are compared by their sums, warm and after the
caches are dropped, then a directory of 300 names, seeks and FIEMAP.

One run tests one mode. These are the groups.

**The pass from another computer**

| variable | what it does |
|---|---|
| `H2_WIRE_PASS=1` | B's thread copies A. Five more files are written on A and must arrive. The two images must end equal, with no snapshot left over |
| `H2_WIRE_WALKS=0` | with it, the original pass instead of the shorter one |
| `H2_WIRE_MARK=0` | with it, for an A too old to say whether B was copied from it |
| `H2_WIRE_PRUNE=1` | the pruned pass over the link. `veto`: A does not allow it. `forged`: B asks wrongly and is refused. `oldmaster`, `oldslave`: one side is an older module (`H2_WIRE_KO_A`, `H2_WIRE_KO_B`), and nothing may be pruned |
| `H2_WIRE_STALE=1` | A changes a file after the pass; B, mounted read-only, must read A's new block and not its own old one |
| `H2_WIRE_LINKDEV=1` | the link belongs to another volume than the SLAVE, which then leaves with the link up |
| `H2_WIRE_JOIN=1` | a second MASTER is made on B and deleted again |

**A peer or a network that fails**

| variable | what it does |
|---|---|
| `H2_WIRE_CUT=disconnect` | the link is cut inside a pass; the next pass must go on from the same target. `control`: nobody dials again, and B must stay behind |
| `H2_WIRE_CUT=slave` or `master` | that guest's power is cut `H2_WIRE_CUT_DEPTH` copies into the pass (1000) |
| `H2_WIRE_CUT=loss`, `dup`, `reorder`, `trail`, `late` | one reply is dropped, doubled, sent late, sent after the end of its call, or sent in the next call; B must end the link and copy nothing wrong |
| `H2_WIRE_CUT=withdraw` | the peer takes back its MASTER while the link stays up |
| `H2_WIRE_CUT_AT=K` | the call at which a cut lands. Alone, with a very large K, it counts the calls of a pass |
| `H2_WIRE_SEQ=control`, `H2_WIRE_CLOSEWAIT=1` or `control` | controls for those: B without the check of the order, and with the end of a call held |
| `H2_WIRE_STALL=MS` | the answers are held longer than B waits |
| `H2_WIRE_SILENCE=1` | every frame disappears with the link still open; the keepalive must end it. `control`: a module without one. `abort`, `late`: a call in flight when the link ends |
| `H2_WIRE_UNCLOSED=1` | the peer never ends its calls; B must end the link at its limit. `late` and `control` stay under it |
| `H2_WIRE_END=aborted`, `noeof`, `lost`, `onefed` | wrong ways to end an answer, none of which may read as an empty directory |

**A peer that sends what it should not**

| variable | what it does |
|---|---|
| `H2_WIRE_REKEY=1`, `H2_WIRE_STRIP=1`, `H2_WIRE_DIRENT=1` | a block under a wrong key, without its data, or a name in place of an inode; B must refuse it and still read everything right |
| `H2_WIRE_REFUSE=1` | a refusal, which B must not take for "no such file" |
| `H2_WIRE_RETYPE=1` or `2` | a wrong kind of block inside a pass; the pass must not verify |
| `H2_WIRE_WINDOW=1` or `control` | A sends more than B asked for |
| `H2_WIRE_SNAPDEL=1` or `control` | a request to delete a snapshot that is not the link's |
| `H2_WIRE_SNAPROOT=1` | the root of another PFS in place of the snapshot |

**What the driver must refuse by itself**

| variable | what it does |
|---|---|
| `H2_WIRE_SRCGATE=1` or `control` | a mount of a pass's own snapshots |
| `H2_WIRE_ADMIT=1` or `control` | a dial by a peer without a key or a marker |
| `H2_WIRE_ROGATE=control`, `H2_WIRE_PASSREFUSE=control`, `H2_WIRE_SNAPROUTE=control` | modules without one refusal, which must then do the damage: a write beside a remote MASTER, a pass onto a read-only device, a remote snapshot taken locally |
| `H2_WIRE_CONNWAIT=1` or `control` | the peer's greeting arrives before B is ready for it |
| `H2_WIRE_DETACHWRITE=1` | with `H2_WIRE_SILENCE=1`: whether a write reaches B's own disk while A is gone |

**Memory that a closing link gives back**, each a race made with a hold and read
by KASAN: `H2_WIRE_SLOTHOLD=1` or `control`, `H2_WIRE_FREEHOLD=1`, and
`H2_WIRE_SNAPHOLD` with `redial`, `unmount`, `refuse`, `refusecut` or `newkey`,
in which a pass deletes its snapshot while the link is replaced or the volume
unmounted.

**TLS**

| variable | what it does |
|---|---|
| `H2_WIRE_TLS=1` | the link runs over kernel TLS with a key made for the run. Both kernels must count a TLS connection, and a capture of the port must hold TLS records and no readable frame |
| `H2_WIRE_RAW=1` | its control: no TLS, and the capture must show frames |
| `H2_WIRE_TLS_WRONG=1` | B has a wrong key; both sides must refuse |

The relay cannot read a TLS link, so the modes that change frames are refused
there.

**Other**: `H2_WIRE_SEEKTIME=1` times a seek over a 1 GiB file across the link.
`H2_REPEAT=n` runs a cut n times on freshly started guests. `H2_WIRE_KO_A` and
`H2_WIRE_KO_B` load a module built beforehand on that side, which is how most
controls are run. The images are read with `H2_HAMMER2` and `H2_FSCK`.

#### The cells of `H2_LEASE`

The lease makes one MASTER the only writer
([LEASE_PROTOCOL_DESIGN.md](LEASE_PROTOCOL_DESIGN.md)). `H2_LEASE=<cell>` needs
`H2_WIRE_TLS=1`. L is the member that is elected first, H the other. The
comment at the head of the script describes each cell in full, with its controls.

| cell | what it asks |
|---|---|
| **Elections** | |
| `elect`, `gap` | who is elected, at which term, and that both records are on the media |
| `down`, `nolink` | without the link nobody is elected |
| `gone` | the member is unmounted in the middle of its own election |
| `mount`, `restart` | a remount for writing elects; a member that comes back waits for the old term to end |
| `join`, `joinpre` | a third copy on the same computer may not join |
| `rodev` | a member whose device was opened read-only |
| `elcut` | the power is cut inside an election (`H2_LEASE_ELCUT` = `prepare`, `persist` or `grant`), or the link (`alone`) |
| **Copies and acknowledgments** | |
| `replica` | H reads L's files over the link, while L writes and deletes |
| `copy` | an `fsync` on L returns once H has the data on its disk, and not before |
| `idle`, `ackidle`, `quiet`, `rootattr` | an `fsync` or `syncfs` with nothing new, with a change to the root alone, or while H's pass is held. `idle` also reads that H takes a file from its own device between passes, and that a pass waits for such a read. `H2_LEASE_FROZEN` freezes the mounts, `H2_LEASE_SNAPIOC=1` takes a snapshot meanwhile |
| `syncfs` | `syncfs(2)` under load, with the link gone, on a frozen volume and at an unmount |
| `full` | H's disk is nearly full. `H2_LEASE_FULL` picks the case: `full`, `flushed`, `oldpeer`, `nolink`, `late`, `long` or `slowsnap` |
| `prune`, `pruneraise` | the pruned pass on H, and one held across an election (`H2_LEASE_PRUNE=default` leaves the module's settings; `whole`, for `pruneraise`, holds an unpruned pass before its level) |
| **The end of a term** | |
| `renew`, `lapse`, `wait` | L renews its term, loses it at its bound, and a voter keeps its promise (`H2_LEASE_LAPSE=grant`, `H2_LEASE_WAIT=open`) |
| `promote` | H is elected with a pass half done and must go back to its last verified state (`H2_LEASE_PROMOTE` = `long`, `frozen` or `level`) |
| `demote` | L comes back with files nobody acknowledged and must end as H's copy (`H2_LEASE_DEMOTE` = `remount`, `lost`, `cut`, `small` or `full`) |
| `healthy` | the term is handed over and back with nothing lost and no wait (`H2_LEASE_HEALTHY` = `behind`, `overtake` or `shared`) |
| `stale` | L writes on across the end of its term; H must not get those bytes |
| **Failures** | |
| `ackcut` | L's power is cut after an `fsync` returned; H must have the file |
| `clientcut` | L's power is cut while an `fsync` waits (`H2_LEASE_CLIENTCUT=held` is the control) |
| `mediaerr` | L's disk fails; its term ends, and H must not get what L's disk does not have |
| `outage` | H disappears; L stops at its bound and leads again once H is back (`H2_LEASE_OUTAGE=ackoff` is the control) |
| `relink` | the link is replaced while an `fsync` waits (`H2_LEASE_RELINK` = `late`, or `replay` and `flip` for a damaged TLS record) |

Four variables are controls inside the module: `H2_LEASE_ACKIDLE=1`,
`H2_LEASE_HINTOFF=1`, `H2_LEASE_LIVE=1` and `H2_LEASE_VSKEW=1` or `2`.
`H2_LEASE_KEEP` is the room left on H's disk in `full`, in MiB (128).

A run on a guest where lockdep is already off is could-not-run. A guest that
stops answering fails the run if its log holds the report of a fault, and is
could-not-read otherwise.

### `cluster-three.sh`

The lease with three MASTERs on three guests, `artix-s6-h2e`, `-h2f` and `-h2g`,
each pair with a link, a key and a relay of its own. `H2_THREE` picks the cell:

| cell | what happens |
|---|---|
| `handover` (default) | an election by three votes; the holder cut off from one member, then a silent member, a hand-over, and a member with a nearly full disk |
| `lost` | the holder loses its power; only the member with the last acknowledged file can be elected, and the old holder comes back as a copy |
| `minority` | the holder is cut off from both others and must stop, while they elect one and write |
| `suspend` | the holder's guest is suspended to memory while the others go on; on waking it must refuse its first read and write |
| `quorum` | both others lose their power, and one returns with an old image |
| `missed` | two holders wrote one block at the same transaction number with different bytes; the pass must compare contents, and take back a second file the lost holder wrote alone |
| `vote` | a candidate's request arrives late, and both voters know more than it does |
| `slave` | a third guest with a SLAVE follows each holder |
| `prepare`, `persist`, `grant` | the candidate loses its power at that step of its election |
| `client` | the holder loses its power while an `fsync` waits |
| `stale` | a file read over the link and never copied must be gone, and not found empty, once its holder is lost |
| `member` | a member leaves and returns by the steps of [USER_GUIDE.md](USER_GUIDE.md) |
| `leave` | a member turns itself into a volume of its own; one of the others is replaced by a blank one |
| `replace` | the holder's own copy is lost and made anew, blank; it must not make files disappear |
| `form` | a cluster made around a PFS that has files; a blank member must not win the first election |
| `midpass` | the holder is lost while both others are inside a pass |
| `nobody` | a term that nobody won is on one member |
| `two` | two clusters on the same three computers, with their holders apart and together |
| `many` | `H2_MEMBERS` MASTERs, 3 to 8: how many must answer, and which half of a split may go on |

The suspended guest needs `<suspend-to-mem enabled='yes'/>` in its libvirt
definition. `H2_THREE_KO` names a debug build for all guests, which is how a
control is run; `H2_THREE_CONTROL=1` runs the ones built into `quorum` and
`client`. The rule each control takes out is named at its cell in the script.

### `sync-elem-delete.sh`

Deletes a cluster's SLAVE by name while its thread is in a pass. The MASTER has
20,000 files (`H2_NFILES`), so the pass is long enough. The deletion stops the
thread, and the snapshot the pass was reading must not be left behind on the
MASTER. If the pass was not running, or had already ended, the run is
could-not-run. No debug build is needed; the control is the module before the
fix, which leaves the snapshot.

### `sync-restart-rescan.sh`

A pass may keep a block on the SLAVE because it cannot tell yet whether it is
newer. This script asks whether that is still known after the thread restarts.
The MASTER changes a file while the SLAVE is away, the module is loaded for one
pass and unloaded, and loaded again. The later pass must compare everything and
remove the block. Both volumes are read from their media, and the state the test
needs is checked there first. The controls are a module without the three fixes,
which reports "verified" and leaves the block, and one with two of them, which
never verifies.

### `bad-copy.sh`

A cluster of one MASTER and one SLAVE where only the SLAVE fails. Every call
must answer what the MASTER said, and the SLAVE must be repaired later. It takes
a debug build.

| part | what is wrong with the SLAVE |
|---|---|
| names | it still has 200 files the MASTER removed; `rmdir` must work |
| blocks | one byte of a file's data and one of an inode are damaged |
| a pass held | the directory it is copying is removed |
| no room | it is refused one allocation of a create or a rewrite, twelve times; then the same for the MASTER |
| an index block | damaged under a directory of 200 names |
| an old SLAVE | the MASTER was deleted and made again, so that its numbers mean other files |
| a lost MASTER | made again on another disk by the same steps, so that both sides use one transaction number for different bytes |

After the passes the two devices must hold the same inodes, names and blocks.
The controls are the modules from before each change.

### `sync-alloc-fault.sh`

One refused allocation where the SLAVE's thread is created. The thread may then
be missing, but the MASTER must go on working and a remount must start it. The
log line `cannot start thread` proves that the fault landed there.

The fault is aimed by the kernel's `failslab` at the address range of one
function. Four settings matter: `ignore-gfp-wait=N`, because the default skips
this allocation; `task-filter=Y`, so that only the program that starts the
thread is failed; the range taken from the built module's own symbol table; and a
large `times`, since a budget of one is used up by other allocations first.

### `sync-empty-base.sh`

A cluster whose SLAVE is unmounted for longer than a sync interval while the
MASTER stays mounted, several times (`H2_CYCLES`). The MASTER's syncer then has
to write the SLAVE's changes, which once wrote an empty block table. The run
must show no such line, no device in error and no crash, and the two copies must
be equal at the end.

`H2_SYNC_EXPECT=fault` turns the checks round, to show the fault on an old
module; the default is `fixed`.

### `ccms-lockdep.sh`

The module built with `HAMMER2_CCMS_LOCKTEST=1`, whose load starts two threads
that take the CCMS lock in every way. Nothing else in the driver calls that lock,
so this is the only way lockdep sees it. The run fails if the threads did no
rounds, the lock is still held, the unload does not end, or the kernel reports
anything. It is could-not-run on a guest where lockdep is already off. The
control releases a spinlock the thread does not hold.

## Gates

The other gates are described at [Run the gates](README.testing.md#run-the-gates)
and in the comment at the head of each.

### `test-inventory.sh`

Compares every list in this repository with what is really there:

- each file under `src/` with the origin table, the Makefile and the list of the
  syntax gate;
- each file under `test/` with the documents, and each runnable one with a
  script that runs it;
- each `DEFER` and `XXX` mark in the source with its table;
- each operator page with the index, and the number of gates wherever a page
  states it;
- tracked names: no symbolic links, and only letters, digits and `._/+-`.

It also reads how the fleet scripts count kernel reports. A script that counts
them must check that lockdep is still on. A script that scans for leaks must
clear kmemleak before the load, scan twice, and scan again after the unload. The
block that does the last part must be equal to the copy in this gate, byte for
byte. Damaged copies of one script are tried on every run, and each must fail
for its own reason. The gate reads text, so it finds a script that has drifted,
and not one written to deceive it.

### `test-citations.sh`

Every `file:line` in a document must point at the line it was written for.

- In a table, the line must exist and hold the named symbol; a row that names a
  function must point inside it.
- In running text, the line must not be blank or a closing brace, and must not
  have moved since the commit that wrote the citation. A line changed in its own
  place prints a note to read it again.
- A path that starts with `/` or holds `..` is refused.
- Files under `doc/history/` are a record: no commit may change only a line
  number there.

### `test-transport.sh`

The cluster's message transport without a kernel, `test/h2loop.c`. Each way to
harm a connection (delay, loss, a doubled or reordered frame, a half-closed or
broken connection, a reconnect) must move the one count that measures it, and
the same run without it must count zero. A frame with one changed bit must be
refused, and a recorded run must repeat from its first line. The relay's
`--raw 1` mode, used for TLS, must copy bytes unchanged both ways and refuse
every option that needs to read a frame.

### `test-tools.sh`

Runs the self-test of every `script/*.py` that has one. The tools:

| tool | what it does |
|---|---|
| `hammer2-core-diff.py`, `hammer2-provenance.py`, `hammer2-spin-audit.py` | compare this driver with the BSD sources |
| `h2-voldata.py` | reads the allocator's fields from a volume header on the media |
| `h2-leafcount.py` | checks the counts in every inode and index block of an image |
| `h2-dangling.py` | lists names without an inode, inodes without a name, and wrong link counts |

### `test-report.sh`

Every kernel report kept under `doc/history/kernel-reports/` must be complete
and must be named by a document. A report of an `hpanic` must also hold the line
that says the device is in error.

### `test-reverts.sh`

A commit that removes eight or more lines of `src/` that one of the last commits
added must say why, in its message or in a line of
[the verification record](history/verification-record.md) that names it. The
gate cannot tell a good reason from a bad one. `H2_REVERT_MIN`, `H2_REVERT_DEPTH` and
`H2_REVERT_WINDOW` set the number of lines, of commits read, and how far back a
line counts as recent.

### `test-fixtures.sh`

Mounts each kept image read-only on a guest and compares every file with its
checksum. The images are too large for this repository (2 to 8 GiB); the
checksums are in `test/fixtures/`. Those for media DragonFly wrote came from
DragonFly itself, so the driver is not compared with its own reading.

- The number of blocks of each file is compared too. An image made again without
  compression would match every checksum and test nothing.
- Two images are damaged on purpose. `f9` has one wrong byte in a file, which
  must fail with `EIO` while the others read. `f10` has one wrong bit in its
  header and must be refused.
- After each image one checksum is changed and the comparison must fail.
- `test/hammer2-ioctl-exercise.c` makes the ioctls that only read, as root and as
  an ordinary user, and three calls that must be refused.
- `test/getdents-resume.c` lists a directory in many small calls.

The script starts a guest only under `H2_FIXTURE_START=1`, and not beside another
guest unless `H2_FIXTURE_SHARE=1`. `H2_FIXTURE_MODARGS=io_buf_only=1` reads
everything through the block buffer, the path taken when the page cache cannot
get a 64 KiB folio.

`make HAMMER2_FOLIO_CONTROL=1` builds a module that must refuse every mount,
because it asks for folios twice as large as the kernel offers. It is run by
hand and never installed.

### `test-enospc.sh`

What happens when a volume is full. The script fills a 2 GiB volume until a
write fails, syncs, and then compares every file it wrote with a checksum taken
while writing. Then:

| part | what it asks |
|---|---|
| after the fill | whether `fsync(2)` and `syncfs(2)` return, and whether half the files can be removed while it is full |
| a store through a mapping | whether it is refused where `write(2)` is, and allowed where it is |
| root's share | whether root can still write a little when a user cannot |
| two PFSes and a cluster (`test/hammer2-reserve-share.sh`) | whether the reserve is counted once for the volume |
| one byte in many files | whether every byte the volume accepted is there after a remount |
| before the fill | whether a read-only remount leaves writes behind; and `hammer2-seek`, `hammer2-dedup`, `hammer2-fiemap` and `hammer2-fh` on a volume with room |

| variable | what it does |
|---|---|
| `H2_ENOSPC_USER=1` | fills as an ordinary user, who is refused earlier than root |
| `H2_ENOSPC_FILES=n` | stops before the volume is full: the control, where everything must read back |
| `H2_ENOSPC_MODARGS` | module parameters, for example `io_buf_only=1` |
| `H2_REPEAT=n` | runs it n times and counts the outcomes |

With `H2_LOCKDEBUG=1`, the driver's `fail_alloc_after` can refuse allocations;
[Parameters of a debug build](PARAMETERS_DEBUG.md)
describes it and its relatives. The image of a failed run is kept as
`enospc.img.failed`.

## Checkers of the source, and helpers

### `analyze.sh`

Clang's static analyzer over the seven files of the driver that were written for
Linux. Its output is a list of places to read, not a verdict, so it is no gate.
A planted fault must be reported first; a file that does not compile makes the
run could-not-run.

### `smatch.sh`

Smatch, run as the kernel runs it. It finds a pointer that is tested on one path
and used on another, which sparse and clang do not. A planted double free must
be reported first. It is no gate for the same reason as `analyze.sh`.

### `cocci.sh`

The kernel's own Coccinelle patches over the module, one at a time, since
`coccicheck` ends at the first patch that cannot run. Before a result counts:

- a planted fault must be reported;
- a patch that breaks off in the middle must be seen as such, because `spatch`
  then still reports success;
- each patch must really have been run;
- `spatch` must have parsed every file, and the script prints what it could not
  parse.

73 of the kernel's 76 patches need `coccilib`, which the `coccinelle-bin` package
does not install; `COCCINELLE_HOME` names an unpacked release. Two patches need
an `ocamlopt` that matches `spatch` and are listed as not run without one.

### `make compile_commands.json`

Writes the list of compile commands that clangd and similar tools read, with the
kernel's own script, from what a build leaves behind. Make it again after adding
a source file: a file that is missing there has no callers in such a tool, which
looks like an answer. The check before a push makes it from a debug build, since
the debug parameters are invisible in a plain one.

### `kmsg-stream.sh`

Reads the guest's kernel log as a stream, for scripts whose run writes more than
the kernel's buffer holds. Other scripts call it.

| option | what it does |
|---|---|
| `--start` | writes a marker and prints every record after it, with a line of its own wherever records were lost |
| `--read` | writes a marker and prints the log once the marker has arrived, so that a count cannot miss the last lines |
| `--end` | prints `stream whole` only if nothing was lost |
| `--stop` | ends every reader |
| `--selftest` | compares its output with `dmesg` and tests the wait |

A script that uses it must refuse to count from a stream that is not whole;
`test-inventory.sh` checks that they do.

### `ring-flood.sh`

The control for scripts that count kernel reports. It plants a false report in
the guest's log and runs one such script:

| arm | what must happen |
|---|---|
| `plant` | the script fails on the report |
| `flood` | the log is overrun, the report is gone, and the script must answer could-not-run |
| `mutant` | a copy of the script without that rule passes, which shows why the rule is there |
| `lag` | for `kmsg-stream.sh`: a line that is still on its way is missed by a plain count and found through `--read` |

`H2_RING_PLANT` names another text to plant, such as `Oops:`.

## Test programs

[What each test program is compared
with](README.testing.md#what-each-test-program-is-compared-with) lists the
reference for each. A program with a section here needs more than that.

### `test/hammer2-seek.c`

`SEEK_DATA` and `SEEK_HOLE` on files whose shape the program knows, because it
made them. A wrong answer here is silent: a copy of a sparse file comes out
wrong or full size. The files: holes on both sides of a block boundary, a file
cut and grown again, one written through a mapping, one small enough to live in
its inode, a compressed one, one with 40 blocks, and each of them before and
after it reaches the disk. The file position is checked after every call, and a
second program writes meanwhile.

On a debug build `seek_media_only` hides what is only in memory, which proves
that the answers before a sync did not come from the disk. The program runs on
`tmpfs`, `btrfs` and `ext4` too. `test-enospc.sh` and
`H2_SEEK_WINDOW` of `seek-matrix.sh` run it.

### `test/hammer2-dedup.c`

Writes a file, reads the free space, writes a second file with the same bytes
and reads it again. The second must cost no whole block. The first must have
cost something, or nothing was measured. `tmpfs` and `btrfs` share nothing by
themselves, so the program must fail there, which is its control.

### `test/getdents-resume.c`

Lists a directory with a buffer so small that every call stops in the middle.
`ls` never does that with a small directory. No name may appear twice or be
missing, and more than one call must have been made.

| mode | what it does |
|---|---|
| `sweep` | lists with five buffer sizes, which must all give the same names |
| `compat` | the same through the calls of a 32-bit program, whose positions must fit in 31 bits |
| `names` | makes 120 files whose hashes share their upper half |
| `seek` | goes back to a position, as `seekdir(3)` does |

### `test/xfstests/hammer2.patch`

What xfstests needs to know about HAMMER2, as a patch against upstream
`3e1ee80`: how to format, how to make a volume of a given size (1 GiB at least),
and that a volume compresses by default. `script/xfstests.sh` applies it to a
copy.

### `test/xfstests/hammer2.exclude`

The tests that are left out, each with its reason. There are two kinds: what the
format cannot store, such as space reserved ahead or a time before 1970, and what
this driver does the way DragonFly does it, such as refusing a second mount of a
mounted PFS. A fault of this driver is never listed here: it fails until it is
fixed.

### `test/hammer2-seekprobe.c`

The helper of `seek-matrix.sh`, `cluster-quorum.sh` and `test-fixtures.sh`, for
files that must outlive the program.

| command | what it does |
|---|---|
| `make`, `dedup`, `layout` | make a file: the seek shape, `n` blocks that do not compress, or the long shape for `dump` |
| `check`, `agree`, `dump`, `hole` | ask: five questions with known answers, every hole read, all answers printed, one answer printed |
| `race`, `wbrace` | truncate or write back a file while a seek is held |
| `time`, `cold` | time seeks, or one on a file that is not cached |
| `contend`, `contendgap` | time writes beside a loop of seeks |
| `refuse`, `corrupt` | a file with a damaged index or data block, which must answer `EIO` |
| `punchhole` | punches a block without a sync |

### `test/hammer2-fallocate.c`

A punched or zeroed range must read as zeros and the bytes around it must stay.
It takes the block size from the filesystem, so it runs elsewhere too. A last
case extends a file with `fallocate(2)` while another program writes at its end:
no write may be lost, and enough of the calls must have overlapped.

### `test/hammer2-times.sh`

Every time that `stat` shows must be the same after a remount, for files that
were created, written, renamed, linked and changed in fourteen ways, and no
ctime may be before its mtime. It loads the module itself and is run by hand on
a guest with a spare disk.

### `test/hammer2-fiemap.c`

FIEMAP for a file whose shape the program made: its hole must be a gap and its
blocks must have addresses. It also freezes and thaws the volume, with each call
that can block in a process of its own, so that the thaw is always reached.
`tmpfs` refuses FIEMAP and is no reference. `test-enospc.sh` runs it.

### `test/hammer2-fh.c`

A file handle must open the file it was taken from. Two files with different
contents must open as themselves, and a handle with one changed bit in its inode
number must be refused.

It does not reach the refusal in the parent's lookup, because the files it just
made are still cached; `nfsd-export.sh` tests that. On a kernel with `failslab`
it also asks for a handle with no memory, which must answer `ENOMEM`; on others
that line reads `skip`. `test-enospc.sh` runs it.

### `test/hammer2-storm.c`

The load of `storm.sh`. Each 4 KiB cell carries its file, its place, a number
and a checksum, so a cell that is torn, misplaced or old is recognized. Readers
and writers share a lock for each cell, because no filesystem promises that a
4 KiB write is seen whole. It tests that data is right and durable under load,
not that writes are atomic. Its `--selftest` damages cells and requires each to
be refused.

### `test/hammer2-ccms-lock.c`

Compiles the shipped `hammer2_ccms.c` outside the kernel and counts how often a
lock releases its spinlock: exactly as often as it took it. It exists because
DragonFly's error path ends in a panic and this driver's returns, which once
released the lock twice. `script/test-ccms-lock.sh` runs it.

### `test/hammer2-ccms-concurrent.c`

Eight threads race for the same lock, 20,000 rounds each, by the rules in
[CCMS_TRANSITIONS.md](CCMS_TRANSITIONS.md): nobody is inside while another holds
it alone, and it ends free. A hang ends after 60 s and is reported. The number
of sleeps that ended by timeout is printed and should be 0. It cannot speak for
lockdep. `script/test-ccms-lock.sh` runs it.

### `test/h2loop.c`

The cluster transport without a kernel, for `test-transport.sh`, and the relay
between two guests for `cluster-wire.sh`. Frames are DragonFly's `dmsg_hdr` with
its checksum. `--raw 1` copies bytes it cannot read, for a TLS link.

### `test/h2attach.c`

The other end of a cluster link, for `cluster-dmsg.sh`. It hands a socket to a
mounted volume through `HAMMER2IOC_RECLUSTER`, answers the greeting as DragonFly's
`libdmsg` does, does one thing and prints what it counted. After any frame the
kernel may refuse it sends a harmless request, since only the next answer shows
whether the link is still there.

| commands | what they do |
|---|---|
| `proto2`, `badcrc`, `auxbad`, `auxok`, `badcrc1`, `hm2proto1`, `hm2proto2` | good and bad frames under each version of the protocol |
| `spanlist`, `span2on1`, `hold` | announce PFSes, or keep the link open and say nothing |
| `hm2root`, `hm2readdir`, `hm2nresolve`, `hm2read`, `hm2scanall`, `hm2lookup`, `hm2bmap`, `hm2scanlhc` | one remote read each |
| `hm2refuse`, `hm2snap`, `hm2lease` | requests that must be refused, snapshots, and the lease commands |
| `tlsrefuse`, `tlslink`, `tlsclient`, `tlsaccept`, `tlspeer`, `hsstub` | the TLS link: bad settings, both ends in the kernel, one end, or a peer with GnuTLS (built with `-DH2_GNUTLS`), and a stand-in for `tlshd` |

### `test/h2service.c`

The program that connects two guests for `cluster-wire.sh`. It writes a volume's
rows through the ioctls, opens the TCP connection and hands it to the kernel. It
refuses to dial a peer that has neither `<label>.none` nor `<label>.pub` in its
key directory; for a TLS link only `.pub` counts, and each key is bound to the
cluster of the dialed row.

### `test/h2ioctl-remote.c`

Makes the requests of `ioctl-remote.sh` and prints each answer. The script holds
what each must be.

### `test/rootchurn.c`

Edits a PFS root in a loop, or calls `syncfs(2)` in one, for
`sync-root-entry.sh`. It fails on any error and on a run that did nothing, so
that a stopped program is not taken for a quiet moment.

### `test/fsync-errseq.c`

Makes the calls of `fsync-errseq.sh` and prints each result. A rewrite uses the
capital of the file's letter, so the bytes on the media say which write they
are. Exit 2 means that the files could not be set up.

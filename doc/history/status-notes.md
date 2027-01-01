# Notes from the status page, to 2026-12-31

Parts of `doc/README.status.md` that told how something was counted, checked or
decided. Kept as they were written; nothing here says what holds today, and some
of it was already out of date when it was moved. See
[README.status.md](../README.status.md) for the driver of today.

## Earlier readings of the upstream heads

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
`KDIR=linux-7.4`, with its release, KASAN and kernel TLS trees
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
`$HOME/kernels/*` then the store, and prefers the checker whose `sha256`
matches the baseline's, then one whose own tree reports the baseline's
version. Either can report an unchanged set. Only the first can charge a
moved set to the code: a version-matched checker with a different hash
exits 2 on a diff, because its counts are not the baseline's counts. So the
run after a carried file lands needs the baseline's checker reachable,
which on a machine holding the trees of record under `$HOME/kernels` it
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

## What was not here in August 2026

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

## Logging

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

## The table of `XXX` marks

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

## How the marks were counted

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

## A marker that is gone

Lifted 2026-09-07: `DEFER(every hpanic site has an error its caller
propagates)`, at `hpanic` in `hammer2_os.h`. Its trigger was the
reading `README.porting.md` names, a fault fired from
`hammer2_base_insert` with the writer told `EIO`, the mount read-only,
`umount` and `rmmod` returning and the device byte-identical to the
last good sync, and `script/hpanic-contain.sh` with `H2_KNOB=3` read
it that day against its control.

## Where a file's data is, the row until 2026-12-31

| where a file's data is, and what it occupies | `SEEK_DATA` and `SEEK_HOLE` answer the whences of `lseek(2)` and `->bmap` is registered, so a sparse file copies and archives as one, including a file asked about before it has been written back, which the blockref tree alone reported as all hole and which the seek now reads from the page cache's dirty and writeback tags rather than writing back; a successful seek leaves the file position at its answer and a failed one leaves it where it was, and the size, the tags and the tree are read under `i_rwsem` shared for the whole seek, the tree on a cluster of local elements by a walk of each voting element's blockref arrays that makes no chain for a block on the media, several MASTERs answering only when their walks agree; a seek or a map through a remote element asks its server for block positions without their data, which a server older than that request still ships; `st_blocks` is recomputed on every stat, so a file that grew in the mount reports what it holds, on a regular file and a symlink alike, and a file's blocks written and not yet written back count from the page cache's dirty and writeback tags, where they read 0 until the flush, at the cost of a walk of those tags on each stat of a file that has them (1.0.98); `->fiemap` answers FIEMAP from the same tree read, under `i_rwsem` shared for the whole call, with block addresses, compressed blocks `ENCODED`, unwritten ones `DELALLOC` and a file whose data lives in its inode one `DATA_INLINE` extent, so `filefrag -v` reads this port's layout and reports the hole as a gap | `test-enospc.sh`, `test/hammer2-fiemap.c` |

## Why the search for holes has four conditions

The row of the table until 2026-12-31.

| where | marker, verbatim | what is deferred |
|---|---|---|
| `hammer2_vnops.c`, above `hammer2_seek_scanall()` | `DEFER(H2_WIRE_SEEKTIME's 1 GiB SEEK_HOLE above 2.5 s on h2debug-7.4tls, a PFS with a remote element mounted read-write, cluster-quorum.sh's two-master 16 GiB SEEK_HOLE above 50 ms on h2release-7.4tls with or without H2_QUORUM_SPLIT, or a third MASTER in cluster-quorum.sh)` | a PFS with a remote element reads the tree through `hammer2_xop_scanall()`, which feeds a chain per block and runs to the end of its range before the first collect, so it reads a chunk of key space at a time, growing to 1 GiB across holes and to 1024 blocks across data; so does a range on which several local voting elements disagree. A cluster of local elements walks the blockref arrays instead (`hammer2_xop_seek()`), each MASTER into its own request, the frontend taking the answer only when every walk agrees block for block at one `modify_tid` (`hammer2_seek_vote()`). The remote element has no blockref array here, so the scan stays its own until a seek request the cluster transport carries lets it walk. Until N10.6 the trigger was a remote dense seek of 1 GiB above 1 s, written before any reading; `cluster-wire.sh` under `H2_WIRE_SEEKTIME=1` then read SEEK_HOLE at 0 across a 1 GiB file through the remote element at 1.217 s median of three (`n10-6-seq2.log:1195`, `h2debug-7.3tls`), about 19.5 s at 16 GiB if the scan stays linear, an extrapolation: a 16 GiB run would read the file over the wire twice more for its digests. A PFS with a remote element refuses a read-write mount (`hammer2_get_tree()`, `hammer2_vfsops.c:2955`) and remount (`hammer2_reconfigure()`, `hammer2_vfsops.c:4477`), and a lease member's election detaches every remote element before the PFS turns read-write (`hammer2_lease_elect()`, `hammer2_remote.c:6447`), so no writer waits there; the 2.5 s clause catches the remote scan growing beyond twice its one reading. Two local MASTERs took the scan until the vote, and a writer beside their SEEK_HOLE loop waited 27.87 ms at 512 MiB, 228.39 ms at 4 GiB and 914.05 ms at 16 GiB (`n10-6-seq8.log`, `h2release-7.3tls`). On two MASTERs the quorum is both, so the first block their walks differ on is held by one alone or by the two at two tids, which the collect fails (decision C of `doc/CLUSTER_PROTOCOL_DESIGN.md`), and a call that falls back ends there with EIO: SEEK_HOLE and the map inside the batch that disagreed, SEEK_DATA after crossing the holes before the block, a lookup per chunk and no chain; a hole the scan reaches first is the answer. The 50 ms clause is the rule the walk is held to, read on agreeing masters and with one block split (`H2_QUORUM_SPLIT`, which needs `H2_QUORUM_SEEKVOTE`'s `HAMMER2_LOCKDEBUG` module, so the split reading is that build's), and it fires if either reading passes it. A writer beside the two-master loop waited 68.85 and 74.13 ms beside SEEK_HOLE medians of 34.36 and 35.53 ms (`n10-6-seq11.log:1435-1436`, `n10-6-seq12.log:1438-1439`), about twice the seek's median, and so did the writer beside the split at 1.0.92, 65.65 ms beside 32.84 ms (`n10-6-seq14.log:1239-1241`), whose seeks each read the tree once (51 fallbacks, 10 + 41, `:1242`), which refuted the account that a seek beside the writer reading the tree twice was the cause; the cause is not attributed. Across the nine 16 GiB writer readings the ratio was 1.68 to 2.09 (`n10-6-seq9.log:1726-1727`, `n10-6-seq11.log:1435-1436`, `:1512-1515`, `n10-6-seq12.log:1438-1439`, `:1515-1518`, `n10-6-seq14.log:1237-1241`, `n10-6-seq15.log:1246-1250`), the least beside a split's 41.45 ms median; `cluster-quorum.sh` holds the writer's median to three times the rule under `H2_QUORUM_RULE_MS`, a check of its own, so no clause here names the writer. On three MASTERs a block a quorum holds at one tid is data and one a quorum lacks is a hole while the slots differ, so the scan runs on key by key and a run only a minority hold costs it a chain per block; `cluster-quorum.sh` builds two, so nothing reads that case, and the last clause names the run that would |

What each script and test program does, in full
===============================================

The reference behind the tables of [README.testing.md](README.testing.md).
Those say what each script is for; this page says how it does it: its steps,
the count each step is judged by, the control that shows the check can fail,
and the conditions under which a run answers could-not-run. Open it at the
heading of the script you are changing or whose output you are reading. A
variable is explained here, in the comment at the head of the script, or in
the table [Variables](README.testing.md#variables) of README.testing.md.

A name such as `H2_LEASE=<cell>` is an environment variable of the script. A
name ending in `_hold_ms` is a parameter of the module's debug build that
stops the driver at one point for that long, so that the script can act there.

## `test-inventory.sh`

- that no tracked file is a symbolic link, which every gate reading the tree
  through the working tree would follow out of it, read from `git ls-files
  -s` with its status;
- that every tracked name is made of `[A-Za-z0-9._/+-]` with no path
  component beginning with `-`, read from `git ls-files -z` record by record
  with the listing's status, or from the files on disk where there is no
  `.git`, since a reader taking a listing a line at a time or a name as a
  word misreads the rest, with a control on every run that offers each
  printable ASCII byte as a name and compares what the check refuses with a
  second spelling of the rule;
- the lists that claim to cover `src/`, every file under `test/`, the runner
  behind each runnable file under `test/`, the `DEFER` ledger and the `XXX`
  table, that each operator document exists and README.md indexes it, that a
  sentence of README.md, CONTRIBUTING.md or `doc/*.md` saying without a
  condition that the cluster link uses kernel TLS has the record's
  `H2_WIRE_PASS=1 H2_WIRE_TLS=1` reading beside a `wire-run-` id (the sweep
  reads at least ten documents on every tree, since its first key, a
  handshake call in `src/`, held from 1.0.74 on and turned it off), and that
  every harness counting the guest's kernel reports reads `debug_locks`,
  since a guest whose lockdep an earlier report turned off passes a count of
  zero, and that every harness scanning kmemleak clears it before the load
  and scans again after the unload, since an uncleared list carries an
  earlier run's leaks under whatever names the new module's addresses give
  them and a scan before `rmmod` cannot see what the unload fails to free,
  and that every such reading scans twice, since a scan greys an object
  whose checksum changed since the last one and a new object's starts at
  `~0`, so one scan reports no new leak (the kernel's own `samples/kmemleak`
  module read 0 after one scan and 1 after two; two scans suffice because
  both guest kernels build without `CONFIG_DEBUG_KMEMLEAK_VERBOSE`, which
  asks for a third), the clear before each load following two scans on the
  same line;
- and that the scan after the unload counts only frames in the range
  `/proc/modules` gave before `rmmod`, read within twelve lines before it,
  its end within six and printed within three, since a frame left raw by any
  unloaded module looks the same.

- That range is the module's core text base and its total size, so it can
  reach into space another unloaded module's text held and leaves out init
  text, freed after the load;
- a base printed as zero (`kptr_restrict`) or a size that carries past the
  low half reads as unread, and the end is added on the low half alone,
  since a base above `INT64_MAX` is past some shells' arithmetic.

The scans after the unload wait 6 s, kmemleak's minimum age being 5 s.

Past the unload the whole block is compared byte for byte against the
canonical copy in the gate, modulo leading indent and the `timeout 120 `
some unloads carry, so any edit inside it fails, including ones that keep
every matched substring (an end added on the wrong half, a filter with `&&
0` appended, a count that assigns before reading, a guard given `true` or
moved below the range it guards).

- The text of one block says nothing about what surrounds it, so the file
  around it is read too, the forms, the loads and the order of each clear
  and its load read on lines that are not comments, and the file's name, the
  block, the unload and the producer counts on every line, comments among
  them: one `mrange=` line, since a second is a decoy the comparison reads
  instead of the real one;
- one unload that reports, every other unload on a line, `rmmod` or
  `modprobe` followed in the same simple command by the name, after any
  flags or their arguments, quoted, with its suffix or by any path, matched
  by `rmmod hammer2 2>/dev/null` followed by `;` or the line's end, the
  cleanup before a load that every harness carries, since a second reporting
  unload before the block followed by a reload clears the first unload's
  leaks unread;
- every line naming the kmemleak file, `/kmemleak` as a whole word, one of
  the seven forms the six harnesses share, compared byte for byte once its
  indent and a trailing comment are stripped, so a scan or a clear
  respelled, requoted or prefixed on its own line fails, and so does one on
  a comment line, which a quote or a heredoc left open above it runs, as
  does a load of the module on a comment line;
- the clear the line before every load and every clear the line before the
  load, which is `insmod /tmp/hammer2.ko`, its arguments each a `name=value`
  with no shell operator, brace, quote, backtick or backslash in the value,
  and the guard the harnesses carry, `|| { echo "insmod failed"; exit 1; }`
  or `insmod-failed` and `exit 0`, so a second load while the module is
  loaded ends the shell that runs it, the guest script or a substitution,
  pipeline element or subshell inside it, whose output then carries the
  marker to the `.out` or, discarded, does not, since a clear between the
  load and the reading greys every leak older than kmemleak's minimum age
  for both readings;
- the clear's own marker, `kmemleak-cleared`, named nowhere else but as the
  host's read, which counts it by occurrence;
- the guarded load lines counted, one, and two in `cluster-sync.sh` (GUEST
  and GUESTB), whose crash run boots the guest twice, so a second clear and
  load whose marker never reaches the `.out`, inside a group, a function, an
  `exec` or a pipe that redirects or filters their output, is read by the
  load line it adds;
- the reading before the unload once, its `if` form on the line after a
  `sleep 6` and its count line after that, both above the reporting unload;
- a load spelled other than the guarded load wherever the word appears
  outside a comment line, the file's name and the word `insmod` read on the
  line whole and the form or the load compared on the line with its trailing
  comment stripped, so a quoted ` # ` before a clear or a load hides
  nothing;
- and `kmemleak-unl` outside the block matched by a `val` read of it on the
  same line below the harness's `val()` definition, where the host side is,
  since a producer sharing its line with a read is still a producer.

The gate reads text and catches drift, and what passes it is named by class,
each a mutation measured to pass.

- Three classes are met at run time: a second producer of the marker or
  either reading that does not spell the string in one token, since every
  harness's host side requires one `kmemleak-cleared` per load of the module
  the harness's own text performs, counted by occurrence (two in
  `cluster-sync.sh` under `H2_CRASH=1`), one `kmemleak` line, one
  `kmemleak-unloaded` line and one `kmemleak-unloaded-range` line in the
  run's own `.out`, so a second fails the run however it is spelled, and a
  clear with a load or an unload around it is such a producer when its
  marker reaches the `.out` beside the first's, on its own line, glued to a
  line printed without its newline or beside another on one line, and is
  read by the load line it adds when it does not;
- `cluster-sync.sh`'s two load lines both in one of its two guest scripts,
  which the count per file admits and one of its two runs fails, the marker
  count no longer matching that run's boots;
- and the block kept from running with nothing forged or with one of its two
  lines forged, and the reading before the unload kept from running with
  nothing forged, since the host counts both lines and an empty reading
  before the unload fails the run.

- The rest are the floor, a harness written against the gate: the block kept
  from running with both its lines forged the same way, and the reading
  before the unload kept from running with its one line forged, which the
  counts cannot tell from the block or the reading;
- that reading moved above the work, before or after the load, which file
  order cannot place (`cluster-sync.sh` reads it in a function) and whose
  leaks the range reading after the unload still counts, without their
  names;
- the reading rewritten in transit, by a filter on the guest's output or an
  edit of the `.out`, which leaves one line;
- the guest half run again by the harness with one run's output kept, the
  last's, whose second clear greys the first run's leaks before its reading,
  or the first's, the second run's reading discarded, neither of which the
  marker on `/dev/kmsg` below would read, the kept kernel log being one
  run's;
- a load the run performs from a file the rule does not read, a helper
  naming no kmemleak path, before the clear, which greys its leaks, or after
  the reading, which never sees them, and which runs no clear for that
  marker to count;
- the harness's one clear and load reused from a function or a loop the
  script runs twice, one of the two times with its output redirected or
  filtered, which adds no load line and keeps the marker count at one, the
  edit a quiet reload helper logging to a file is, deferred in the gate's
  comment to the marker written to `/dev/kmsg` with its trigger;
- a command, module or file name reaching its command other than as the next
  word in one token (a pipe, a list, a variable, `eval`, `cd` or `env -C`
  into the directory, a name split by quotes or built at run time);
- a form kept from running by the line before it (a continuation, an open
  quote, a heredoc), since the rule reads one line at a time;
- a command the block calls shadowed by a function, an alias or a `PATH`
  entry;
- and the host's own check rewritten;
- and a fourth class changes nothing the shell does, a trailing comment on a
  form line or a write to a path beside the file that does not exist.

- The controls are copies of one harness with a line added after its end or
  above its block, changed, moved or dropped, each going through the rule on
  every run and failing it for the reason it carries, the set of them
  measured against every weakening of the rule tried, every weakening that
  admits a set of the mutation matrix read by at least one control and the
  weakenings no control reads named in the gate's comment with what each
  admits, the controls' number asserted;
- a weakening none of them reads that admits a set is what the list grows
  by, and the comment names the three parts with none.

A harness is admitted to this check by naming the kmemleak file by its path
at all, the two scripts that name it without scanning being excluded by name
and their number asserted, and the six admitted asserted too, so a harness
that stops naming the path is read rather than dropped.

The count is a floor and not a census: kmemleak reports an object only when
its scan finds no reference to it, so a leaked object whose address survives
anywhere the scan reads, a stack or a cache among them, is not reported and
a leak can read 0

## `test-citations.sh`

- every `file:line` in a table of `doc/*.md` or `doc/history/*.md` resolves,
  and the named symbol is on the line;
- every prose citation of the port's source, harnesses and test programs in
  a living document names a file of the port and a line of it that is not
  blank, a closing brace or a comment close, and its cited line has not
  moved, been deleted or been rewritten into a region whose shape changed
  since the commit that wrote it, by the dating its paragraph below states,
  a line rewritten in its own place printing a note to re-read rather than
  failing;
- a row whose path is absolute or holds a `..` component is refused, in both
  row shapes, since a document is as untrusted as the tree it cites, and a
  prose citation whose path holds a `..` component is refused the same way,
  while one beginning with `/` names no file of the port and is not read;
- a row naming a function beside its line has that line inside the function,
  in the tree or at the commit its region pins;
- no commit after the one that added the check, and no working tree, changes
  a line of `doc/history/` in a line citation alone;
- and a document whose name holds a character outside `A-Za-z0-9_./-`, a
  space or a tab among them, is refused whole and counted once, by the half
  whose list it is on, where both lists are one listing as git spells it so
  a name has one spelling and not read as the names its words or fragments
  spell, and a name holding a newline, which such a list cannot carry, stops
  the run as one that cannot report rather than being read as its fragments,
  whether the newline ends the name or sits inside it: the listing is taken
  under `*.md*` rather than `*.md`, since a pathspec asks a name to end with
  what it names and `*.md` drops a name ending in a newline before any count
  sees it, which left such a document read by neither half and reported by
  neither

## `test-transport.sh`

- the cluster transport's deterministic loopback, `test/h2loop.c`: over a
  real `AF_UNIX` stream socketpair with `kern_dmsg.c`'s framing, each knob
  moves the one count that measures it (delay, loss, duplication,
  reordering, half-close, disconnect, reconnect) beside a control with the
  knob off that must read zero, one flipped CRC bit is one rejection, and a
  trace replays from its first line while an edited one must not;
- and the relay's `--raw 1`, over bash's `/dev/tcp` on the loopback: bytes
  that are no frame cross byte for byte both ways, one end's close reaches
  the other as EOF, the pair's summary counts the bytes and the dmsg magic
  each way (one magic split across two writes), the frame relay as the
  control refusing the same bytes and delivering none, `--delay-max` there
  holding each read and passing none before an earlier one, `--raw-fault`
  repeating or altering one TLS record at a signal and nothing before it,
  each of nineteen knobs that need a frame, or name no fault, refused beside
  `--raw 1` by the usage text before the relay binds, and
  `cluster-wire.sh`'s own vector, every knob at its default, accepted

## `test-tools.sh`

Every `script/*.py` that carries a `--selftest` passes it under `python3
-I`, with the population asserted non-empty.

Six: `hammer2-core-diff.py`, `hammer2-provenance.py`,
`hammer2-spin-audit.py`, `h2-voldata.py`, which reads the allocator fields
out of a volume header on media rather than from the mounted filesystem, so
it answers what the last writer left on the volume and survives an unmount,
and `h2-leafcount.py`, which runs a quiet `hammer2 show` of each image it is
given and checks every inode and indirect blockref's `leaf_count` against
its children, and for each indirect block over file data whether a count
that says the range is full agrees with the leaves, and `h2-dangling.py`,
which reads a verbose `show` through it and lists, per PFS, the directory
entries whose inode is not on media, the inodes no entry names, and the
inodes named other than their link count says (a directory once, anything
else once per link)

## `test-report.sh`

Every committed kernel report under `doc/history/kernel-reports/` is a whole
capture: one holding an `hpanic` message must also carry the `device in
error, see the message above` line `hpanic` prints with it, and every report
must be named by a document, since a report nothing cites is a file a reader
cannot place. Reports COULD-NOT-RUN on an empty population rather than
passing.

Its four-direction selftest runs before the `chdir` into the tree, since a
control that only fires once the gate has found the tree proves nothing
about a gate that never got there

## `test-reverts.sh`

A commit that takes back recent work carries its reason. A commit is flagged
when it removes eight or more non-comment lines from `src/` that an ancestor
within `H2_REVERT_WINDOW` commits added, and its message carries no reason
token.

The rule is measured against ancestors and not only the immediate parent,
because the reverts of 2026-10-13 remove lines their parents never touched:
the change was edited several times between being written and being taken
back.

The immediate-parent rule was tried first and found 6 of 200 commits;
matching any addition in the previous sixty commits found 55 of 265, nearly
a quarter, almost all ordinary edits, so the window and the threshold are
set where the signal is. It reads the message body and not the subject,
since the reason may live in the ledger row or the source note instead.

The reason vocabulary is the weak half and is stated as such: it can be
satisfied by prose that explains nothing, and a message that does says
nothing is a defect this gate cannot see.

Read 300 commits back it reports one miss a reader should read as a false
positive of the vocabulary rather than a defect of the commit: `b3c3c37`
(2026-09-04) removes `hammer2_mtx_sh(&chain->lock)` calls and states the
reason in its subject, which the vocabulary does not name, so the coverage
over this history is 11 of 12 and the default depth is 60 for that reason.
`hammer2_mtx_sh(&chain->lock)` calls without re-adding them.

Asserts its population as commits READ rather than take-backs found, so a
window containing none reports clean only after the walk ran, and carries a
control that a message with no reason must fail the vocabulary and one with
a reason must pass. `H2_REVERT_MIN`, `H2_REVERT_DEPTH`, `H2_REVERT_WINDOW`
override the threshold, the depth and the window

## `test-fixtures.sh`

`script/test-fixtures.sh` mounts kept images and compares every file on them
with its checksum. It builds the module, starts the guest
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

module takes from a caller's snapshot flags, below. What it does cover is the version,
PFS and inode queries, the super-root scan, the volume list, and three
refusals: an unknown command under HAMMER2's own type letter, a command
belonging to another driver, and a zero-size command, which is reachable
only as root because the entry point checks the capability before the
size.

`test-fixtures.sh` carries a negative control per image rather than only in
the selftest. After a manifest verifies, one hash in it is altered and the
same mount is compared again, which must fail. Without that, an empty sums
file, a silent `md5sum` and a mount that landed somewhere else all read as
a pass.

It leaves the machine as it found it: what it attached is detached, and
the guest is shut down only if the gate started it. It will not start one
unless `H2_FIXTURE_START=1` says so, since a guest takes 4 GiB of memory. `H2_FIXTURE_MODARGS` is handed to the guest's
`insmod`; `H2_FIXTURE_MODARGS=io_buf_only=1` reads every fixture
through the block buffer the DIO layer otherwise takes only when the
page cache cannot make a 64 KiB folio, so that path is read by the same
manifests as the page cache path rather than waited for.

The module has one build-time control of its own, never installed.
`make HAMMER2_FOLIO_CONTROL=1` produces a module whose mount-time
folio-size check asks for twice what the kernel offers, so it must
refuse every mount and name both numbers. Build, load on the guest,
run, read `dmesg`. A second control, `HAMMER2_RW_EXPERIMENT`, lifted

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

The gate starts its guest only when no other domain is running, since
each holds 4 GiB and the host is shared with other sessions' benches;
`H2_FIXTURE_SHARE=1` overrides that. It attaches one image at a time,
always as `vdb`, and releases it before the next.

## `test-enospc.sh`

- a volume filled as root or as a user, what it kept and what each writer
  was told, half its files then removed while it is full and the rest read
  back;
- then, on three fresh volumes through `test/hammer2-reserve-share.sh`, two
  PFS on one volume and a cluster mastered on two, the second of two writes
  crossing root's margin refused and both files read back from the media, a
  reading where writeback ran before the second write refused as
  COULD-NOT-RUN;
- and on three more, one byte put into each of 16,000 files of 20 KiB near
  the reserve, by `write` into a page a read cached and by a store through a
  shared mapping with one page of the file cached, which first zeroes the
  file past its third page so that the block is written at another physical
  size than it had, and one written past the end of each of 8,000 cached
  files of 60 KiB (`test/hammer2-mmap-exercise.c`, mode `each`), every byte
  the volume accepted read back from the media after a remount and every
  other byte of the files hashed before and after, a run that refused none
  COULD-NOT-RUN;
- and last, on the volume the third of these left, one byte in each of 44
  cached files of 1 MiB with writeback held off and then a file written
  until the volume refuses it, which may leave at most 8 MiB free above
  root's margin, since a refusal judged by the page cache's count of whole
  dirty folios answers that the volume is full with tens of MiB free

### The fill, and the faults it can make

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

## `refused-writes.sh`

Grows small files beside a writer, shares blocks with files that have no
check codes and in emergency mode, rewrites in emergency mode a file whose
blocks another holds, with room and with every allocation refused, truncates
a file beside a store through its mapping (`blockdirty_hold_ms`) and into a
block that cannot be read, writes a symbolic link's target into a page
folio, changes a file's check setting inside one block's write
(`check_hold_ms`), and refuses allocations one at a time under each call
that changes a name, a size or a count.

- A file of 100 bytes grown past its inode is refused the first to the sixth
  allocation of the growth and its sync in turn and must keep its first
  bytes at each;
- 300 long symbolic links are made beside a loop of syncs and must read
  whole;
- a `pfs-delete` refused room is asked again and must delete the PFS;
- a file is grown twice past a block that cannot be read and must keep its
  size;
- a program saves to an open file after its device has turned to errors, and
  to one whose index block fails its check code, and must be told rather
  than killed;
- a file is made whose inode shares its device block with others while that
  block cannot be read, and must be refused with `EIO`, the program not
  killed;
- an index block is in memory for the changes below it while its bytes have
  left the page cache, and the disk then answers an error for it, or other
  bytes, or errors for everything: the `sync` and the unmount must end, and
  the damaged block must not be written on, so that every file is there once
  its bytes are put back;
- 40 files are moved into a directory whose index block the disk then does not
  read: the `sync` must answer `EIO` and stop the volume, and after a mount
  with the block whole each file must be under one of its two names. A removed
  file with such a block must not stop the volume;
- the same files are moved with the first to the thirteenth allocation of the
  `sync` refused and the power cut after it: the `sync` must answer an error
  and each file be under one name, a snapshot must be refused, and a second
  `sync` must save them all;
- the same with two directories 6000 inodes apart and seven refusals in a row
  close to the end of the sync, where the index blocks go into the PFS root;
- a file's blocks are written with every allocation of a sync refused: two
  bulkfree scans must be refused, and the file must read back after as much
  again has been written. An unmount in that state must say in the log that
  it saved nothing;
- on a kernel with fault injection a directory, a file and a link are made
  with no memory for the inode, and must leave no name.

Last, a create that is refused its name, or a link its target, is held with
the directory locked (`noname_hold_ms`) while a `sync` starts, twelve times,
and both must end

### Its first parts, with their controls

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

## `fuzz-mount.sh`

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

    truncate -s 64M $H2_FIXTURE_DIR/fz-seed.img
    newfs_hammer2 -L FUZZ $H2_FIXTURE_DIR/fz-seed.img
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

## `f4-roundtrip.sh`

`script/f4-roundtrip.sh` formats a 2 GiB image on
the host with hammer2-utils' `newfs_hammer2`, builds the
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

The tree written here has a file under zlib, a log saved line by line and a set
of programs whose blocks LZ4 tried a second time. DragonFly also rewrites blocks
and parts of blocks of a large file written here, extends it past a hole and
cuts a second one inside a block; both are read here afterwards.

## `cut-flush.sh`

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

## `recovery-refuse.sh`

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

## `flush-disks.sh`

`script/flush-disks.sh` takes the same two. A 1 GiB pair is filled past its
first disk, a file is written and fsynced 20 times, and `/sys/block/*/stat`
gives the writes and the flushes each disk completed. It answers
could-not-run where a disk reports no write cache or no commit wrote the
second disk, since neither would show a missing flush. A count cannot say when
a flush ran, so the block layer's trace is read as well: no header may be
issued while the second disk has completed a write since its last flush. One
control is a module from before the change, whose second disk counts none; the
other flushes that disk after the header, and fails the order alone.

## `rename-cut.sh`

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

## `crash-matrix.sh`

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

## `pfs-domains.sh`

`script/pfs-domains.sh` mounts each PFS of a volume by its label, on both
systems. The host formats a 2 GiB image with one root PFS, the Linux guest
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

## `million-tree.sh`

`script/million-tree.sh` counts a very large tree on both
systems. The host formats an 8 GiB image; the Linux guest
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
side with its negative control. Every reading is a number, and the count on each side must be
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

## `nix-closure.sh`

`script/nix-closure.sh` has a real Nix closure read at a measured cost beside the same read on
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
and erofs as modules.

## `latency.sh`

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

## `throughput.sh`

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

## `bulkfree.sh`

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

## `root-boot.sh`

`script/root-boot.sh` boots a system from a HAMMER2 volume. It formats a 4 GiB image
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

It exits 2 without `qemu-system-x86_64`, `/dev/kvm`, `cpio`,
`newfs_hammer2`, a kernel image or the fixture directory, and it names
which. `KDIR` supplies the kernel image by default, so it wants the
kernel of record and not the host's headers; `H2_BZIMAGE` overrides.

What it does not show is a distribution. Nothing on the volume but the
init has ever run: no service manager, no package manager, no
shared-library loader.

## `dfly-enospc.sh`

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

## `bulkfree-badmap.sh`

Fills 5 GB of an 8 GiB volume so that its freemap has a node block, changes one
byte of that block and runs `hammer2 bulkfree` over it, or with
`H2_BADMAP=alloc` writes files there. The pass must end, the write must be told,
and the volume must unmount. A run that never met the failed lookup fails. It
takes a module (`H2_KO`).

## `storm.sh`

Mixed load from `test/hammer2-storm.c`, mapped, `fsync` and `fdatasync`
writers and a `chmod` loop against readers, on a fresh volume, then an
unmount, a cache drop and a remount with every cell checked against its last
write and one store through a shared mapping with no msync read back,
`fsck_hammer2` on the image, and memory available and unreclaimable slab
printed before and after so a long run reports growth as a number.

A cycle is bounded by the volume and not by the clock: a 4 KiB cell write
costs a 64 KiB block and its share of the indirect blocks beside it, so a
cycle that runs for `H2_STORM_SECS` fills any volume and dies on the
allocator's reserve check, which is what a first version did.

A second version gave each cycle the seconds half the volume bought at a
rate sampled in the run's first 5 s, and the rate of this load moved between
4 and 108 MB/s on a host doing other work, so two of three 16-cycle runs of
2026-12-04 filled the volume in their second cycle.

- A cycle now ends at a count of cell writes, half the volume at
  `H2_STORM_PEROP` bytes a write, which the exerciser stops at;
- the cost of a write is the format's and does not move with the rate (60.4
  to 65.9 KB over 45 cycles of five runs that day, charged at 81,920).

`H2_STORM_SECS` is the ceiling that ends a cycle first on a slow host. Each
cycle prints what it spent, read from the module's `alloc_data_bytes` and
`alloc_meta_bytes`, and a cycle that spent over its budget fails the run, so
a cost that has grown past the charge is a failure here and not a full
volume.

The exerciser's `--selftest` runs with a count and a 60 s clock and requires
the count to have ended it; with the count ignored it fails after 60 s.
`H2_STORM_CYCLES` sets the count, so a soak is many bounded cycles rather
than one long one, each checked and reclaimed on its own.

The guest's output is written to `H2_STORM_LOG`
(`~/Projects/systems/linux_hammer2-data/fixtures/storm.log`) as it arrives
rather than captured into a variable printed when ssh returns, so a soak
reports progress while it runs and a dropped connection does not take the
run's output with it. The guest's kernel ring is kept beside it as
`storm.klog`, since the run prints counts of the reports in it and the text
went with the guest

## `nfsd-export.sh`

A HAMMER2 volume exported by a running `nfsd` and used through the export,
which is the one path `test/hammer2-fh.c` cannot reach: the syscalls drive
the same table but not nfsd's acceptance callback, and `fh_to_parent` runs
only from a subtree-checked export's decode.

The guest serves a mount to itself on 127.0.0.1 and works through the client
mount under `no_subtree_check` and `subtree_check`, each from a cold server
cache so the handle is decoded rather than found in memory, with a stale
handle and a renamed file.

The decode members are counted by the function tracer, and so is `->fsync`,
which both exports, being `sync`, reach through nfsd's commit and must reach
at least once. Needs a kernel with `CONFIG_NFSD` and an NFS client, so
`KDIR` names a tree built with both and the guest boots it; the pinned trees
are untouched.

- 12 checks 0 failed on 2026-10-08, the first run of the script whose deep
  file is never read by name, so the cold-cache check is a decode and not a
  warm hit;
- `fh_to_dentry` 54 and 51 by the function tracer, `fh_to_parent` twice on
  the subtree-checked one, `fsck_hammer2` clean, kernel log clean, and the
  run's output is kept beside its image in `nfsd-export.log`

## `nameless.sh`

What a power cut leaves of files removed while they were open.

- Twenty files of 1 MiB and a directory in `ROOT` and five files in a second
  PFS are removed with a descriptor on each file, synced, and the guest's
  power is cut;
- the media must then hold the 26 inodes with no name (`h2-dangling.py`), or
  the run is COULD-NOT-READ.

Both PFSs are mounted again, three more files are removed while open and
synced, and three bulkfrees are asked of `ROOT`. The 26 must be gone from
both PFSs and their space free, the three open files must read as written
also after 200 MiB is written over the freed space, the files with names
must be there, and `fsck_hammer2` and the kernel log must be clean.

`H2_KO` names a `HAMMER2_LOCKDEBUG=1` module. The controls are the module
before the change, which leaves the 26, and one without the two tests for an
inode in memory, which takes the open files' blocks

## `ahead.sh`

Whether the segments the allocator takes ahead cost more than space. The
first block of a type taken from a 4 MiB segment marks the whole segment
allocated, and the rest is handed out of memory. The guest's power is cut
with segments taken, and every file saved before it must be whole.

A bulkfree must then free what the cut left; after an unmount, which gives
the segments back, the next one must find fewer than 200 blocks to stage.
Six rounds of a 6 MiB file written and removed must leave the free count
where the first did, and 900 MiB of data and 3,000 small files written after
that must all read as written. `H2_KO` names a `HAMMER2_LOCKDEBUG=1` module

## `big-folio.sh`

Whether a file cached in folios of several blocks reads and writes as one
cached a block at a time.

- Its steps: `big`, a 64 MiB file written and read cold must be in folios
  above 64 KiB, or the run is void, and a mapping of it must have entries of
  2 MiB;
- `part`, small writes and stores must be kept and must not send whole
  folios (under 24 MiB for each hundred, and under 60 MiB for a hundred with
  an `fsync(2)` each);
- `out`, with one block held on its way to the disk (`direct_hold_ms`), a
  write into another block of its folio goes on and one into the block
  itself waits, while a block sent from a copy is open to its writer at once
  and, dropped from the cache and read back, waits for the copy and reads as
  written;
- `random`, random reads and faults of a cold file, one of them with the
  page cache refused memory where the kernel can do that;
- `sparse`, the same of a file whose blocks are holes, compressed or stored
  whole, with a page then written into each hole;
- `filled`, a page written while a random read of it is held short of its
  place in the cache (`place_hold_ms`), in a hole and in a block;
- `zlib`, eight files written at once and read cold at once in a directory
  set to zlib, whose working memory is kept from block to block;
- `fsx`, xfstests' fsx beside a loop that syncs and drops the cache;
- `place`, a file without check codes sends the 4 KiB pieces that changed
  and not whole blocks;
- `first`, small files read whole, spliced into a pipe, read by their first
  page and through a mapping are cached a block to a folio;
- `newer`, blocks written again and not yet committed read as written again;
- `bad`, one block overwritten on the media fails alone;
- `lost`, so does one the disk cannot read (an `error` target of
  device-mapper), whose neighbors were asked for in the same request;
- `node`, with a write held on its way, its place is read from the device
  node, and the node and the file must both show the new bytes after it.

`H2_KO` names a `HAMMER2_LOCKDEBUG=1` module

## `compress.sh`

Whether what the driver compresses reads back as it was written, by each way
it has.

- Its steps (`H2_ARM`): `save`, logs that grow and are rewritten under
  `fsync(2)` with three seeds of `test/compress-save.c`, of whose blocks at
  least 1,500 must have gone on from their last save (`comp_joined`), and
  400 saves of a log that stays under 64 KiB, of which at least 250 must
  have;
- `bulk`, files rewritten by LZ4 and by zlib beside a loop of `sync -f`;
- `batch`, 64 MiB of programs written with one compressing task and with
  eight, whole both times and within 2 MiB of room;
- `spare`, 1,200 programs left to the syncer against the same synced by
  request: only the first may be compressed again (`comp_again`), and it
  must take 4 percent less room, left out where the module was built without
  `CONFIG_LZ4HC_COMPRESS`;
- `store`, 200 shared libraries stored again by
  `script/hammer2-recompress.py` (`H2_RECOMPRESS` names another), whose
  bytes and times must stay and whose room must fall by a quarter, with one
  file held open and one opened in the middle, which must keep their
  setting.

Then `fsck_hammer2`, the unmount, the unload and the kernel's log. The set
left alone is kept from the background writer, whose blocks are not tried
again since a program may wait for it, and the run prints which writeback
took it. Files are compared after a remount. The guest needs
`lz4hc_compress` among its modules.

Controls: a kept form taken without the comparison, a ready form of the
block beside it, the second try made for a sync by request, and the program
without its lease and without putting the times back

## `unnamed.sh`

Whether a sync leaves out the blocks nothing names, and only those. Of 4,000
renamed files half are removed, whole buffers at a time, and the sync must
write at least 1,500 KiB less than one after the same renames alone.

Eight rounds then keep one inode of four in a buffer, with bulkfrees between
them so that places are taken again, and 4,000 times four files are made and
three removed beside a process that syncs without a pause: every file kept
must read back after an unmount. `H2_KO` names a `HAMMER2_LOCKDEBUG=1`
module

## `sync-elem-delete.sh`

Deletes a cluster's SLAVE element by name while its synchronization thread
is in a pass. A MASTER `CL` with 20000 files (`H2_NFILES`) on one volume,
unmounted, and a SLAVE `CL` created on a second, which starts the thread;
once the pass's source snapshot is listed on the master, `pfs-delete CL`
runs from the second volume's `ROOT` mount.

The delete holds `hammer2_mntlk` while it stops the thread, so the pass's
own delete of its snapshot is refused (error 11) and recorded for a later
pass or the unmount's cleanup, neither of which comes for a deleted element.
The premise is the pass's interrupted line, that refusal, and no verdict
before the delete, or the run is COULD-NOT-RUN.

The subject: no `CL.h2sync-src` listed on the master once the delete
returns, and the cleanup's line for it at error 0. A plain module (`H2_KO`),
no knob; the module before the delete ran the cleanup lists the snapshot and
prints no cleanup line.

After the last unmount and the unload it reads no `h2` thread, `rmmod` 0,
and no WARNING, BUG, KASAN, Oops, lockdep, cut-here or left line behind the
ring marker

## `bad-copy.sh`

A cluster of one MASTER and one SLAVE on two volumes, where only the SLAVE
has trouble: the call must answer what the master said. The SLAVE is kept
from the unlinks of a directory's 200 entries (`sync_slave_nofront`) with
its thread held (`sync_freeze`), and `rmdir` of the directory the master
then has empty must return 0 and leave the master's image with no inode
without a name (`h2-dangling.py`).

With everything unmounted, one byte is changed on the SLAVE's device in a
file's data block and one in the inode of a small file, and both files must
read back whole through the cluster, each read meeting the SLAVE's failed
check in the kernel log, or the byte was changed where nothing reads it. A
third file, untouched, must read back with no failed check.

Last, with `sync_snapshot` at 0, a live pass is held between its scan of a
directory and its stamp (`sync_stamp_hold_ms`, for the inode
`sync_live_defer_inum` names), the directory is removed and the removal
synced inside the hold, and a `sync` after the pass must end.

- In twelve rounds one allocation of a create, a rewrite and their sync is
  refused on the SLAVE's device (`fail_alloc_dev`), where no call may fail
  for it, the thread's passes run, and in twelve more it is refused on the
  MASTER's;
- after the passes the two devices must hold the same inodes, names and
  blocks.

- Neither pass owed to such a change may read verified over a block it kept
  on the slave for being newer;
- the kernel log is read for it, since the live pass that stamps an idle
  cluster repairs the block later and a lease replica runs none.

With the unmounted SLAVE's index block of a 200-name directory changed as
above, a name made in the directory must not stop the kernel in the copy's
thread. Last, a second cluster's MASTER is deleted and made anew under the
same cluster id with the SLAVE's device away. Its files then have the inode
numbers of the SLAVE's directories and of a file of blocks.

Small ones are read while the SLAVE's thread is held, which brings the old
index block into memory, and grow after its pass; the two devices must then
hold the same.

- A third cluster's MASTER is lost with its disk and made anew on another by
  the same calls, so that both give one id to other bytes, which is read
  from the two media first;
- a file is made on the cluster with the SLAVE's thread held, and 400 names,
  one every 40 ms from inside the pass's hold between its snapshot and its
  scan to past its end, with a new block of an old file and a removal inside
  it;
- one pass must then compare by content and leave none of the lost MASTER's
  blocks, and after a new mount none may.

`H2_KO` names a `HAMMER2_LOCKDEBUG=1` module. The controls are the modules
before each of the changes

## `inode-number.sh`

Whether a new file is ever given the number of a file that is there. A
cluster of one MASTER and one SLAVE on two volumes is unmounted with a
change the SLAVE lacks (`sync_slave_nofront`), both devices are mounted by
`ROOT` for 20 s, in which a pass runs, and then the cluster is mounted.

The next number on both devices must stay above every file's, 60 new files
must be made and the old ones read whole, before and after another mount,
and the root must keep a mode set on the master alone.

Two more arms set `inum_seed` to 0, which leaves the number to the cluster's
mount as before and so the 0 on the media, once with the old files read
ahead of the creates and once without: the same must hold there but for the
number.

Each arm then saves, and neither `fsync(2)` of an old file nor `syncfs(2)`
may report an error: a create refused on the way to one that succeeds must
leave nothing for the sync. `H2_KO` names a `HAMMER2_LOCKDEBUG=1` module.

The controls are 1.0.181's module, which runs the first arm alone and with
`HAMMER2_INVARIANTS=1` stops on an assertion at its first create, and four
broken builds: without the test for a file in memory, without the second
draw, with the first element's settings kept, and with the new inode queued
ahead of its operation

## `names.sh`

One volume and one directory at a time, for a create that takes a key before
it looks for a free one and for creates that run side by side.
`test/h2collide.c` makes 60 names that share one directory hash, at 48, 80
and 200 letters, and creates, looks up, lists, renames and removes them.

Eight tasks then make 40,000 files in one directory, whose listing must be
the names given, from memory and again from the disk, and 37,500 after 2,500
are removed. Four tasks fill a directory with 20,000 files and empty it,
five times over with the caches dropped, while four more look for 41 files
that stay there and for 41 that were never made.

A lookup is held (`near_hold_ms`) between finding the block of the inode
index it begins at and locking it, while a sync empties and folds that
block; the file must be found. Last, 32 tasks write and `fsync(2)` in one
directory at once, and what each wrote last must be there after a remount.

Two controls: a module whose create gives up on the first key that is taken
fails the first step, and one whose search takes a block already deleted
stops the kernel in the held lookup. `H2_KO` names the module

## `commit-group.sh`

What an `fsync(2)` that commits a part of the tree leaves on the media.

- The `steps` arm makes changes that share no inode, fsyncs one of them and
  reads a copy of the image taken as it stands: two directory moves of which
  the second alone is a loop, a file moved out of a subdirectory of the
  directory fsynced, a new file's `fsync(2)` refused at each of its first
  ten allocations and asked again, files removed in emergency mode with the
  mode on and turned off again, a file removed while it is open and closed
  after the `fsync(2)` of a new one beside it, a file cut to two blocks
  whose index block a commit folds away between the writes of the two, two
  blocks punched out of a file with a writeback of the device between them,
  a file overwritten, then one grown, between the sync's writeback of it and
  the lock of its inode, the first followed by an `msync(2)` of a block the
  flusher has written, a file that grows on beside a sync that is held, a
  file cut to nothing, written anew and longer and renamed beside the
  `fsync(2)` of another, and a block overwritten while the flusher, which
  has marked it clean, is held ahead of naming its new place;
- and a whole block on its way from the file straight to the device, held
  there while an `fsync(2)` of the file names its place, so that a header
  written ahead of the block leaves a copy whose file does not read;
- the same for 4 KiB of a file without check codes, written where they lie,
  and for a block already on its way from a private copy when the `fsync(2)`
  comes;
- twenty new files made while a seek holds an inode of the device block
  their inodes go to, of which the last is fsynced and the copy must hold
  every inode its header names;
- and a file with the same bytes, so the same blocks, as one written back
  and never saved, which the copy must have whole (`twin`).

The four before that one mount the copy and read the file. Two steps run
last.

- In `killed` 30 programs are killed in a save on a disk of 20 reads a
  second, with the caches emptied all the time and the read-ahead of
  metadata off, and no read may be given up for it, nor the save after it
  refused;
- its control is a module whose reads end with their waiter, which must fail
  that step alone.

- In `moved` the disk fails for the length of one create in each of sixteen
  rounds, in half of which the freemap's leaf is moved to a place that
  cannot be read;
- the disk back, no save may be refused and every file must read as written.

A module that leaves the leaf at the new place does not end that step. The
`load` arm has tasks fsync eight kinds of change beside tasks that only
create (`test/commit-group.c`), destroys the guest at a moment that moves
from round to round, and looks for everything that was acknowledged.
`fsck_hammer2` and `h2-dangling.py` read every image.

On a kernel that can refuse pages, step `header` refuses a commit the memory
for the volume header and asks that four saves answer 0, and step `stale`
puts both headers back as an `fsync` left them, as a power cut would, and
refuses it to a mount, which may fail and must not go on from the older one.

Step `line` holds the disk at 20 MB/s, writes 500 MiB and asks that no more
than 64 MiB is under way.

- The controls are a module whose commit takes the marked groups whatever
  state the volume is in, one whose sync takes back a file that has grown
  since its writeback, which must fail the `append` step alone, one whose
  `fsync(2)` leaves the file off the queue, which must fail the `range` step
  alone, one whose commit leaves what a file has grown by to the flusher,
  which must fail `append` and `grown`, and one that stops the writer of a
  growing file for the length of a sync, which must fail the `waiter` step
  alone;
- one without the limit on what is under way, which must fail `line` alone;
- and one whose commit does not wait for the blocks sent from their files,
  which must fail the `direct` and `copied` steps;
- one that takes a kept index block without asking whether it left the tree,
  which must hang the `fold` step;
- one that changes a block already modified without marking it dirty, which
  must fail the `punch` step;
- one whose commit takes a block along at the flush of the chain that stored
  it and not where a table names it, which must fail `twin` alone;
- one that does neither, which must fail `twin` and `append`;
- and one that leaves an inode's block behind at the inode's flush, which
  must fail the steps that make or change a file.

`H2_KO` names the module, built with `HAMMER2_LOCKDEBUG=1` for the refused
allocations. The `record` arm, not run by default, puts the same load with
eight tasks a kind of change on `dm-log-writes`, and `commit-replay.py`
reads the volume as it stood after each volume header on a disk that lost
its whole cache just then

## `fault-sweep.sh`

What is left of a volume after any one of a change's disk requests failed.

- Seventeen operations (a file made, saved, linked, renamed, removed,
  rewritten, grown, cut short, read, a directory made and removed, a mount,
  an unmount and others) each run cold with request 1 failed, then request
  2, until none is left to fail;
- after each round a new file is saved, the volume is mounted again, and
  every block that was answered for is read back as its own file's.

The `disk` arm fails the n-th request to the disk whoever sends it, so those
of the flusher and of the read-ahead too, and counts on through the `syncfs`
after the operation. The `mem` arm fails each allocation of the operation, and the `kill` arm
kills the program after 1 ms, 2 ms and on, on a slowed disk. `fsck_hammer2`
and `h2-dangling.py` read the image after each operation. Its controls are
the modules before the two fixes it was written after

## `sync-restart-rescan.sh`

Restarts a cluster's synchronization thread after a pass that kept a slave
key, and reads whether the key outlives the restart. A MASTER `CL` with a
file of four 64 KiB blocks on one volume and a SLAVE `CL` on a second,
waited to a verified pass; with the slave unmounted, the file's second block
is punched and its fourth rewritten on the master.

- The module is then loaded for one pass and unloaded, so the pass keeps the
  punched block (its snapshot cut is 0 after a thread start) and the flush
  raises the file's inode to the master's tid over it;
- the premise, read from both volumes' media, is that inode tid equal on
  both while only the slave holds the block, or the run is COULD-NOT-RUN.

The module is loaded again and run until a pass verifies, with neither `CL`
mounted, so the PFS's transaction id is seeded by the elements' attach
alone.

- The subject: that load's first pass finds the target snapshot kept and
  starts as rescan-all, a pass that kept the block ends `newer` and not
  verified, and the slave's `CL` no longer holds the block;
- the media reader names each copy of the file by its PFS, so the target
  snapshot's copy is printed and not counted.

A plain module (`H2_KO`), no knob. A module without the three fixes verifies
with nothing compared and leaves the block; one with the two verdict fixes
and no seed keeps the block on every pass, its cut below every key, and
verified none of 43 passes in the phase's wait.

After the last unmount and the unload it reads no `h2` thread, `rmmod` 0,
and no WARNING, BUG, KASAN, Oops, lockdep, cut-here or left line behind the
ring marker

## `pfs-create-race.sh`

Aims an unmount inside a PFS create that is joining a cluster mastered only
on the device being unmounted. On a `HAMMER2_LOCKDEBUG` module (`H2_KO`),
`pfsalloc_hold_ms` holds `hammer2_pfsalloc()` after its walk of the PFS
list, and the unmount must wait for the create: the create has exited when
the unmount returns, the unmount took most of the hold, and both PFS roots
on the volume left behind mount afterwards.

That reading is taken in userland, so a control guest that faults after it
is a failure and not a lost ring. The race runs first, on volumes no cluster
spans yet: after an arm that leaves a PFS mastered on both volumes, the
unmount's sync waits out the held create even without the lock, and the
control passes.

A module without the create's `hammer2_mntlk` (`6e393b0a`) reads the freed
PFS when the hold ends. The snapshot-registration arm uses the same two
volumes and a `HAMMER2_LOCKDEBUG` module's `pfsalloc_walk_hold_ms`: it takes
a `NOSYNC` snapshot of `ROOT` on vdb while an unmount of the vdc PFS that
the walk will free starts at the hold.

The control reads freed memory in `hammer2_pfsalloc()` on KASAN; the fix
releases the snapshot's transaction and `bulklk` before taking
`hammer2_mntlk`, so the unmount waits for the registration, the snapshot
returns 0 and its root mounts. A run that never reaches the hold is
COULD-NOT-RUN.

Every run also counts the `h2` kernel threads left once the last hammer2
volume is unmounted, which must be 0, and fails when the guest has to be
destroyed rather than shutting down: the race arm's unmount leaves a cluster
slot empty, the plain arm's remount rejoins the cluster past it, and a
module that starts a synchronization thread for the empty slot frees the PFS
under it, so the thread faults at its next poll, or panics in freed text
once `rmmod` has run

## `capabilities.sh`

Asks one mounted volume for each operation a Linux program may ask of a
filesystem and compares the answers with the table in the script, which is
what `doc/README.capabilities.md`'s page of served and refused calls is
written from.

`test/hammer2-caps.c` makes the calls, about eighty of them: node types,
name and link limits, the rename flags, attributes and ACLs, timestamps, the
`fallocate` modes, clone and copy, the `RWF_` flags, mappings, locks, and
the ioctls other filesystems answer.

The shell half adds what takes a second mount: options, remounts, one PFS
mounted twice, a loop device, overlayfs over and under a volume, a freeze,
and what an ordinary user may issue.

It lists two directories as a 32-bit program does, one of them of 120 names
whose hashes share their upper half; the control there is a module that
forgets where a call stopped, whose listing of that directory does not end.
In that directory it also seeks back to the first name two calls returned,
as `seekdir(3)` does, and every name after it must be listed again
(`test/getdents-resume.c seek`).

An answer that differs from the table fails, and so does a name found on one
side only. The guest kernels carry neither a loop device nor overlayfs, so
`H2_CAPS_MODS` names a directory holding `loop.ko` and `overlay.ko` built
for them; without it those three answers are void

## `inode-set-algo.sh`

Sets four files' check or compression algorithm through
`test/hammer2-ioctl-exercise.c -a` on one writable volume and writes 256 KiB
to each: zlib at level 9 and SHA192 must be stored, compression method 9 and
check algorithm 9 must be refused with `EINVAL`, every write and sync must
return 0, a file written after the last must be written and synced, the
first three must read back equal after an unmount and a mount, and the log
must hold no `unknown compression method` or `bad check type` line.

The control is a module without the refusal (`H2_KO`), which stores both:
the unknown method is printed and the block written uncompressed, and the
unknown check algorithm reaches `hpanic()` in `hammer2_chain_setcheck()`,
which puts the module's devices in error, so the write after it fails

## `growfs.sh`

Grows two mounted 1 GiB volumes to their 9 GiB disks, past all three spare
header copies, with `hammer2 growfs`, one of format version 1 and one of
version 2, writes 1.5 GiB past the old size on each, and unmounts and mounts
them: the size `df` reads must move, every write and sync must return 0,
each volume must mount again with its files equal to their hashes,
`fsck_hammer2` must accept both images, and the log must hold no report.

Four changes are synced before the last unmount so that each header copy has
been written: a grown volume's new copies are blank until then, which
libhammer2 0.5.0's readers assert against.

Two controls (`H2_KO`): a module that clears the header copies through the
DIO layer, whose first growth puts the module's devices in error, and one
that adds the growth to `total_size` whatever the version, whose version 1
volume does not mount again

## `ioctl-remote.sh`

- drives `HAMMER2IOC_REMOTE_SCAN`, `_ADD`, `_DEL` and `_REP` through
  `test/h2ioctl-remote.c` on one volume with no `copyinfo[]` rows,
  read-write and then remounted read-only, and checks the value of each of
  40 cases: copyids out of range and the two the format reserves, 0 and 255,
  refused with `EINVAL` on ADD and DEL;
- an unknown type or flag refused;
- a label and path with no terminator stored terminated;
- a row's lease bytes sent by userland stored as zero for a cluster with no
  row, and kept zero by an add over that row;
- ADD's pick filling rows 1 to 254 and then `ENOSPC`, with row 255 left
  empty;
- DEL of an unknown path and of an empty row `ENOENT`;
- a command of the right number and the wrong size `ENOTTY`, an unmapped
  buffer `EFAULT`;
- ADD, DEL and REP `EROFS` on the read-only mount, which must still list the
  252 rows the read-write run left.

- The volume is then mounted read-write again for the lease grant
  (`doc/LEASE_PROTOCOL_DESIGN.md`, section 2), reached through the debug
  build's `lease_grant` parameter, so a module built without
  `HAMMER2_LOCKDEBUG` is could-not-run, and 34 cases are read: a grant with
  no row naming PFS ROOT's cluster `ENOENT`;
- row "lease" added, term 3 granted, and 3 or 2 again `EALREADY`;
- `REMOTE_DEL` of the cluster's last row and `REMOTE_ADD` of another cluster
  over it `EBUSY`, the row left at term 3 and its cluster;
- a second row of the cluster taking term 3, and its delete, not the last,
  taken;
- an enabled MASTER row for the cluster of a PFS written with no lease
  `EBUSY`;
- the PFS whose one row is disabled refused a read-write mount, since it is
  a member still;
- the last MASTER row neither turned into a SLAVE's nor deleted beside one,
  `EBUSY`;
- that row turned into no master's, after which its delete and a MASTER row
  are refused `EBUSY` and the PFS mounts read-write, elected alone at term
  4;
- a grant on the volume mounted read-only `EROFS`;
- and the volume header on the media carrying row "lease" at that term 4.

- A second volume under a dm-flakey table (`H2_DM_FLAKEY`) is then put in
  error by a failed fsync, and 32 more cases are read: its row "pre" names
  ROOT's cluster and term 2 is granted while the device is healthy;
- with the table swapped to one failing the volume header's block alone
  (dm's `error` target over the first 64 KiB, which is sent no cache flush,
  the rest linear), and nothing dirty, term 3 is granted, the header write
  fails and the grant answers `EIO` with the device not yet marked and no
  cache flush failed, which leaves the PFS's error sequence the only check
  that saw it (under `error_writes` the empty flush bio fails first and
  marks the device);
- the table then goes to `error_writes` for the fsync;
- on the device in error, before any syncfs turns the mount read-only, a
  grant of term 4 answers `EIO` before it writes, so the row's term in
  memory stays 3, and REMOTE_ADD, _DEL and _REP, PFS create, PFS delete,
  snapshot, inode set, bulkfree and growfs each answer `EIO` on a request a
  healthy device takes;
- after a heal and a remount in the same module load the row and PFS made
  before the failure are present and the two asked for after it absent, the
  row at term 2, the last committed, and term 3, never answered, is refused
  `EAGAIN` at once by the promise the remount's setup anchored on term 2
  (the lease note's section 8, `W`), with one refusal line naming the setup,
  and granted after the milliseconds that line names;
- a grant of 65540, 65,537 above it, answers `ERANGE` with one refusal line
  (section 3's bound), and 65539, the most one grant may move it, is
  granted.

- Last, the debug build's `fail_cache_flush` at site 3 fails the grant's
  chain flush in the volume step, as a parent modify out of space would, so
  the header is skipped and nothing marks the device, and term 65540 granted
  must answer `EIO`, the volume step's flush error printed as the premise;
- the unmount commits 65540, the media's term at the end.

`H2_LEASE_CUT=1` runs only the power-cut cell of the lease note's section
13: the grant of term 3 held by `lease_persist_hold_ms` between its commit
and its answer, the guest destroyed inside the hold, and the media read on
the host carrying term 3 with no answer given.

- `H2_FLUSH_FAIL=1` runs only the failed cache flush, through the debug
  build's `fail_cache_flush`, on three fresh volumes, 31 checks: a grant
  whose own sync loses the flush before the header answers `EIO`, the device
  marked, a write refused, and the media at term 0;
- on two volumes with PFS PREPFS mounted beside ROOT and row "lease" added
  unsynced, PREPFS's sync losing the flush after the header and then the one
  before it marks the device and makes ROOT's own sync answer `EIO`, the
  first leaving the row on the media and the second no row;
- the control, a module of `cbc24abf`'s source, fails 8 of the 31: no mark,
  the write admitted, ROOT's syncs 0, term 3 and the row on the media.

A run whose fsync did not fail or whose mount had gone read-only is
could-not-run. Then `fsck_hammer2` reads both images and the log must hold
no kernel report.

- The controls are a module with upstream's bodies (`H2_KO`), which stores
  rows at 0 and 255, rewrites an empty row and answers 0 to REP on a
  read-only device, a module of `00d754de`'s source, which answers 0 to all
  nine writers on the device in error, and a module of `2c792bb2`'s source,
  which stores userland's term and cut;
- for the grant, modules of its own source with the last-row test answering
  no (its `EBUSY`s read 0, the row deleted), with a disabled row counted as
  no member's (the read-write mount succeeds), without the refusal of a row
  that makes a member of a writer, with a MASTER row taken from a member
  that left, with the error sequence unread (the failed grant answers 0),
  without the refusal on a device in error (the row's term in memory reads
  4), without the read-only refusal, and with the persist hold before the
  commit (the cut leaves term 0);
- with the volume step's failure count unread (the grant over the failed
  chain flush answers 0);
- for the bound, a module of `2791eb1b`'s source, which grants 65540

## `ioctl-race.sh`

What the `copyinfo[]` ioctls do beside each other, a remount, an unmount and
a sibling PFS, on one volume of two PFSes for `H2_RACE_SECS` (60): four of
`test/h2ioctl-race.c` each open the first PFS, write one of four shared
rows, read all four, delete one and close, while that PFS is remounted
read-only and read-write in a loop, unmounted lazily every second and
mounted again, so its teardown runs in whichever racer closes last, and the
second PFS is mounted, written and unmounted.

A row is one number repeated through its cluster id, label and path, so a
row read or written outside the volume data lock disagrees with itself.

- Nine checks: at least 1,000 adds and 1,000 rows read;
- none torn;
- every answer 0, `EROFS` or a delete's `ENOENT`;
- the shared rows deleted and row 20 added once the loops end;
- the volume synced, unmounted and the module unloaded;
- row 20 alone and whole at the next mount and in the image as the host
  reads it;
- `fsck_hammer2`;
- no kernel report and lockdep still on.

A loop that went round fewer than ten times is could-not-run. No ioctl
answers `EROFS` here: a remount to read-only leaves the device open
read-write, and the row ioctls ask the device. Its control is a module whose
`REMOTE_SCAN` copies the row ahead of the lock, in two halves 20 us apart,
which fails the torn check alone. `H2_KO` names the module

## `fsync-errseq.sh`

What `fsync(2)` and `syncfs(2)` tell each descriptor when the device fails
for one `fsync`, and what the media holds afterwards, with ext4 on the same
dm target as the reference: its column is checked first, and a run where
ext4 does not read as the kernel of record's ext4 is COULD-NOT-RUN.

Six arms, each on a fresh volume but the last, which takes the volume of the
one before it: two targets, dm's `error` (every bio fails, which is what
xfstests' `dmerror` helpers load) and dm-flakey `error_writes` (writes fail,
reads pass), by two sequences of `test/fsync-errseq.c`, xfstests
generic/484's and one with descriptors opened before the failure, the second
run twice under `error`, and a third sequence, `seek`, under `error` alone.

Under `error` no write of the first two is lost, and the rewrite's bytes
decide which of the module's writes fails first, which the script reads from
the log.

Changing a file's mode allocates no data block, and the failing `fsync`
fails on a read its flush needs for the inode, the freemap's, which each
`error` sequence makes sure of by a bulkfree and a freemap out of the cache
ahead of the failure, since an allocator holding space it took ahead writes
without that read and meets the `error_writes` case (ext4 rewrites the bytes
already there, as the xfstests case does; after a bulkfree HAMMER2 would
allocate a block for those too): it must answer `EIO`, the first `syncfs` on
a descriptor opened afterwards must answer `EIO` and the next 0, and since
that failure names no file a descriptor older than it is told once by
`fsync` whichever file it names, where ext4, whose failure was a page of one
file, answers 0.

Rewriting other bytes fails the data block's allocation in the file's own
writeback, and that arm must read as ext4 does: the file's descriptor and
`syncfs`, and no other file's.

- `seek` writes a second block to a file whose first is on the media and
  fails its allocation, so the bytes are in the page cache and in no tree:
  `read(2)` still returns them, and SEEK_DATA, SEEK_HOLE, a copy made by the
  two, `cp(1)` and FIEMAP must all have the block;
- a module that reads the tags and the tree alone fails those five.

Under `error_writes` the commit loses blocks and the device goes in error:
every later `fsync` answers `EIO`, a write is refused, a second PFS on the
failed volume refuses a write over its own file that asks for no `fsync` and
refuses a create, with no block read back for it from the device mapping the
failure emptied (a module whose PFS waits for a sync of its own takes the
write and fails the create in the allocator, on a freemap block's check
code), a second HAMMER2 volume mounted beside it goes on writing, and after
an unmount the volume mounts again in the same module load, reads the bytes
of its last commit and takes a write.

A module without the mark fails that arm on the later write, which it takes,
and after the remount on the file, which does not read: its next sync wrote
a volume header naming blocks the failed writeback lost.

Last, the reads of the volume header's block alone fail while a file is
written over with an `fsync`, and every write after it is dropped: the
`fsync` must answer 0 and the media hold what it answered for (a module that
reads the block before it writes it whole answers `EIO` and leaves the old
bytes).

A run whose guest block ended before its last line (its timeout, a lost ssh,
a dead guest) or whose table swap failed is COULD-NOT-RUN, except that a
guest still answering with a BUG, an oops or a hung task in its log is a
failed run. `H2_KO` names the module and `H2_DM_FLAKEY` a `dm-flakey.ko` for
the guest's kernel, which no guest kernel here builds

## `sync-root-entry.sh`

Aims frontend edits of a PFS root at the window between stage 1 of
`hammer2_vfs_sync_pmp()` and the root's own flush, and reads every snapshot
taken there with `script/h2-dangling.py`. On a `HAMMER2_LOCKDEBUG` module
(`H2_KO`), `rootsync_hold_ms` holds each sync for 200 ms before stage 2,
while `test/rootchurn.c` creates, unlinks, renames or links in the root, one
volume per `rootsync_mode`.

- The kind `tree` has no churner: inside a 1000 ms hold of the snapshot's
  last sync, `tN/W/Z` moves to `qN/Z` and then `tN` from the root to
  `qN/Z/Y/tN`, two moves that share no directory and are valid only in that
  order;
- a sync that takes the second alone leaves five inodes no path reaches, and
  a run with fewer than three rounds in four aimed could not judge.

- Mode 1, the bounded restart, must leave 0 snapshots with an entry ahead of
  its inode, a name gone whose inode is kept or a link count its names
  disagree with, and no sync restarting for the root more than
  `rootsync_free` + 1 times;
- mode 0, upstream's flush, is the control and must fail every create round,
  or the arm is not aimed and the run could not judge.

`H2_ROOT_ARM=measure` puts root `mkdir` and rename loops beside a
back-to-back `syncfs(2)` loop for 20 s per spec and prints the operations,
the longest sync and the restart counters, judging only the bound.

`H2_ROOT_ARM=snapfsync` reads the slot a snapshot copies,
`pfs_iroot_blocksets`, which any flush of the root rewrites:
`snapshot_hold_ms` holds each snapshot for 200 ms after its flush
transaction opens and before it locks the root, and once each round's hold
is in the log the churner runs for that round, making a directory in the
root and then `fsync(2)`ing the root (kind `fsync`) or making directories
alone (kind `create`).

- Every snapshot must keep its root's entries with their inodes;
- a round is aimed when its hold was logged and its `fsync` waited on the
  snapshot's flush transaction, a run that is not aimed in every round could
  not judge, and the module before the slot's fix, which fails the `fsync`
  kind, is its control.

Last, without the hold, a snapshot after one more root `fsync` must list the
live root's names and keep their inodes

## `cluster-sync.sh`

Runs the cluster's synchronization thread on two volumes and reads P7's five
local criteria as counts. Phase 1: a lone SLAVE's thread passing and
stopping on unmount and `pfs-delete`.

- Phase 2: a SLAVE created after its MASTER's files, the thread's first pass
  copying them (`initial_convergence`), compared by `fsck_hammer2` and by a
  fingerprint of both PFSes' media at the end;
- `H2_FAULT=N` refuses N allocations inside that first pass, armed in a hold
  the debug build takes between the pass's snapshot and its first round
  (`sync_scan_hold_ms`) so that they fall in the scan and not in the
  snapshot ahead of it, which must fail copies and leave no pass error, and
  the end-of-run fingerprint says whether a later pass copied them.

- Phase 2c: the REPLACE and DESTROY arms, which no first pass takes, driven
  by bringing the cluster down, changing the master alone and returning the
  slave's device, whose element joining the unmounted cluster starts the
  thread;
- `H2_FAULT2=N` lands refusals in those arms the same way, and a snapshot
  whose own delete was among the refused must be deleted from the media by a
  later pass;
- on a snapshot pass the rewritten files' kept tails put their inodes on the
  rescan set, read as a count between 1 and 64 (printed and not judged under
  `H2_FAULT2`, where a refused replace keeps no tail).

Phase 3: the master changed with the slave's copy in place
(`incremental_convergence`), and a 20000-file directory written through the
frontend, which writes both elements, so the thread's passes over it copy
nothing and the destroy arm's sweep is read under a write.

- Phase 4b: a backlog the thread must copy, 20000 files and a marked set
  written with both mounts down and the master alone, then the slave's
  device returned to the unmounted cluster;
- with the cluster mounted the slave's device keeps a mount count from it,
  so an unmount of the slave's ROOT alone leaves the element in the cluster
  and the frontend writes any "backlog" to it, which is what every run
  before 2026-10-18 measured as an interrupted copy (70 inserts over a whole
  run).

The source and target snapshots are read as listed PFSes on their devices
while the pass runs (`snapshot_source`; `H2_SYNC_SNAPSHOT=0` is the negative
control and must list none).

- Phase 3b: the cluster mounted on top of the running pass and the master
  mutated inside it, ten marked files deleted and ten written, the media
  flushed twice;
- the frontend's writes cannot land in a directory the slave does not yet
  hold, so after the interruption the slave's media must hold the marked set
  as the snapshot had it, the ten deleted files present and the ten written
  absent, where the live pass (`H2_SYNC_SNAPSHOT=0`) writes the master's
  state as it found it;
- a key the frontend deleted that the snapshot still holds is read as
  `reinserts`, 0 wanted.

Phase 4c: the stop, `H2_STOP_DEPTH` updates past the mutation, is the
slave's device unmounted after the cluster, a teardown that freezes the
thread between deferrals: didbreak, the thread count falling to zero, the
source snapshot deleted by the teardown and the target surviving on the
slave's media are read (`interrupted_resume`).

The stop counts as landing only on the kernel's own "interrupted" line,
which names the round it met: the host's reading at the stop cannot see a
pass that ends before the teardown reaches it. The live pass
(`H2_SYNC_SNAPSHOT=0`) prints no such line, so its landing is the host's
reading, and a stop that missed it fails on the didbreak count, read from
the phase's own start.

`H2_STOP_ROUND=2` issues the stop once the first round has ended, on its
verify line, in place of the depth, so it lands in the second round. That
round copies only what the first failed to verify; after a first round that
verified clean it still compares the whole set but defers nothing, so it
never reads the stop and the pass ends verified under the teardown.

Whether the first round fails is inferred to be timing, since one KASAN
module read it both ways; `H2_COLLAPSE=1` makes the round its scan ends in
fail.

- Phase 5: the device returns, the thread finds the target by name, copies
  the rest and deletes the target once its pass verifies;
- the settle is the update count quiet for ten seconds after two passes with
  no pass left open, idle passes counted, within `H2_RESUME_SECS` (900), and
  the scrap count sums the rate-limited print's suppressed callbacks, since
  one run printed 21 lines for 22221 chains.

- Phase 6, under `H2_CRASH=1`: the same backlog, the guest's power cut from
  the host `H2_CRASH_DEPTH` updates into the copy, both media read by
  `fsck_hammer2` as the cut left them, the guest restarted and its second
  half run, which must delete the source snapshot the cut left and find the
  target by name, each read from its image while the guest is down, the
  master's own PFS root read beside the source's name as the control a zero
  needs;
- the restarted pass compares every inode, and its root scan, capped by the
  backlog, must resume each capped segment, as many segments begun past key
  0 as caps short of the end, where the module before it began each again
  from key 0;
- the thread's sync after a taken target writes both headers and waits for
  them when it succeeds, and a kept target leaves the source's name to the
  next sync of a PFS mounted from the master's device, so the guest prints
  the cut pass's own target line, `none` when the pass ran on a target an
  earlier pass left valid and so took no sync, with its last pass lines
  before the cut, and the source's name is wanted after a taken target and,
  after a kept one or none, deleted exactly when it was there;
- then converge (`crash_recovery`);
- the disks are attached persistently for it.

Every run reads: a verified snapshot pass, no pass out of verify rounds (a
pass behind a frontend write ends `newer`), an idle master costing idle
passes and no snapshot in the window after the resume settles, which opens
once two idle lines follow the last idle stamp, at most sixty seconds, and
prints the seconds it waited, the two root tids equal once idle, kmemleak
scanned before unload, no kernel warning, both volumes `fsck_hammer2` clean,
the fingerprints equal and no `.h2sync-*` root left on either device.

`H2_DEBUG` is the module's mask, `0x8000` by default; `0x8001` adds the
per-chain prints.

- `H2_PASS_TREE=<n>` replaces the phases with one reading for the cluster
  protocol note's candidate 5: a tree of `n` files of 605 to 609 bytes, past
  the 512 an inode embeds so each has a data block the fingerprint compares,
  written through the cluster in `H2_TREE_FANOUT` directories (1000) by
  `H2_TREE_WRITERS` shells (4) on 8 GiB images, then `H2_PASS_CHANGES` times
  (3) one file rewritten at the same length on the master alone and the
  slave returned, and the thread's next snapshot pass read from its `begin`,
  `pass`, verdict and `end` lines as milliseconds against the 5120 ms
  cadence (`end` follows the snapshot's delete, and on a verified pass the
  target's, and prints whether or not the lock admits the delete), printed
  as `read` lines and not checked, beside the largest root scan's iteration
  count;
- it checks the tree's file count, the thread idle before the change, the
  slave element gone while the master is written and each pass verified,
  then the common readings, and refuses with COULD-NOT-RUN without the
  snapshot pass, without bit `0x8000`, or with an `n` that `H2_TREE_FANOUT`
  does not divide, or, for any shape but `bulk`, with no more files a
  directory than `H2_PASS_CHANGES` or no more directories than one past it,
  since each change rewrites a file the tree must already hold.

Each change samples the guest's `MemAvailable` and `Slab` five times a
second from just before the slave's remount until the pass's `end` line or
`H2_TREE_SECS`, a window several times the pass, and writes each sample to
the kernel log as an `h2mem:` line, so a sample is inside the pass when its
line lies between the pass's `syncsnap: begin` and `end` lines and no clock
is compared with another.

- The report keeps one `raw change N memory kB:` line per change with the
  baseline taken as sampling starts, the samples inside the pass beside the
  count taken, and the lowest `MemAvailable` beside the highest `Slab` of
  those inside;
- a pass with none inside reads void.

The samples had been one a second with the minimum and maximum taken over
the window, 6 to 8 s around passes of 0.8 and 2.4 s at 100,000 files. A run
that finishes also keeps the samples beside the images as
`cluster-run-*.mem`, a `change N baseline` header and each change's `h2mem:`
lines with their stamps.

`--selftest` drives the bracket over five logs: samples on both sides of a
pass and none in it, extremes outside the pass, a begin no end closes, an
end with no begin, and a pass that never ends.

- Two arms of the tree run need `H2_LOCKDEBUG=1`'s knobs and refuse with
  COULD-NOT-RUN without them: `H2_FORCE_RESCAN=1` starts the first change's
  pass as if the rescan set had overflowed, so it compares every inode, and
  checks that it verifies and replaces its root rescan as any snapshot pass
  does, printing the root scans of its first round;
- `H2_FAIL_STAMP=1` fails the PFS root's stamp in the second change's round
  that acted on nothing, and checks that the pass reads `unverified`, which
  the out-of-rounds count then leaves out.

- `H2_COLLAPSE=1` or `2`, with the same knob build and in the default shape
  rather than the tree run, whose cluster mount writes both elements so its
  passes insert nothing, collapses the indirect parent of one insert of
  phase 4's backlog copy into its own parent while the insert has it
  unlocked, after or before the insert, as the flusher can, and checks one
  collapse, the scan ending on its deleted parent with a line of its own,
  and the round it ended in reading a failure, so it does not verify;
- with no knob the run prints how many times the scan found its parent
  deleted.

`H2_SYNC_WALKS` sets the module's `sync_walks` (1 by default, 0 the carried
root rescan after the deferral drain; `alt` sets 1 for the tree run's odd
changes and 0 for its even ones, so both read one tree in one boot), and
`H2_PASS_SHAPE` picks the tree run's change: one file (`one`, the default),
one file in each of 8 directories (`few`), one file in each of 100
directories (`spread`), one file removed (`delete`) or moved to the next
directory (`rename`), or 4000 files (`bulk`), more than the 1001 deferrals
that stop a root scan in each of the three verify rounds.

- `frozen`, with `H2_LOCKDEBUG=1` or an `H2_KO` built with it, is lever 2's
  pruned-pass shape (`doc/SYNC_DESIGN.md`, the amendment's item 5): one file
  is rewritten with its own bytes until a pass reads eligible and verifies,
  then each change freezes every sync thread through `sync_freeze`, writes
  one file through the cluster with `sync_slave_nofront` keeping the
  frontend off the slave, unmounts the cluster PFS with both device mounts
  kept up, and times the pass after the unfreeze;
- it checks every thread frozen to the unfreeze with no pass begun, and the
  timed pass eligible with round 1 acting on at least one key.

- `H2_NOFRONT=0` is its control, the frontend writing the slave, and checks
  that the timed pass copies nothing;
- its passes end in round 1, so the checks that a pass replaces its root
  rescan are read and not judged under it;
- a run where no generation stood before the freeze is could-not-run.

`H2_FROZEN_CHANGE` names the frozen shape's change as `H2_PASS_SHAPE` names
the others', `one` by default.

`H2_PRUNE=1` loads the module with `sync_prune=1`, lever 2's skip
(`doc/SYNC_DESIGN.md`, the amendment's items 7 and 8): in the frozen shape
each timed pass must print one `syncsnap: pruning` line, feed range records
that the slave skips for `one`, `few`, `delete` and `rename`, and keep its
largest root scan under a tenth of the tree for `one`, `delete` and
`rename`, and without `H2_PRUNE=1` it must print and feed none.

`H2_PRUNE=cycle`, in the frozen tree run only, sets `sync_prune` once and
then gives each change an arm before the thaw, both parameters being read at
each pass start: changes 1, 4, ... unpruned with the narrowed root walk, 2,
5, ... pruned, 3, 6, ...

carried (`sync_walks` 0), so the three are timed over one tree in one boot;
each change checks its arm was set and is judged as its arm, and the
run-wide pruned count is read, not checked.

Every run, whatever its shape, reads the `syncsnap: ranges` line each pass
prints: no live or idle-stamp pass may feed a range record, and with
`H2_PRUNE=1` and the snapshot pass the pruning lines must equal the eligible
passes, where otherwise no pass may prune or feed one.

- The parameter is passed only under `H2_PRUNE=1`, since it is declared
  unsafe and any set taints the kernel, and a run checks for one taint line
  after its first load under it and none without;
- such a run turns pruning off for the wait before the backlog (an eligible
  pass begun while the harness holds the parameter at 0, between its two
  kernel log markers, is not counted against every eligible pass pruning),
  so the verification the backlog begins after is whole and deletes the
  target, and back on once both mounts are down, since a target a pruned
  verification kept makes the restarted thread compare every inode and voids
  the marked set.

- `H2_PRUNE_K` writes `sync_prune_k` after the load, and with it
  `H2_AUDIT=clean|alter|raise|void|early|space` runs phase 3c, lever 2's
  audit (N8d), on the default shape with the frontend kept off the slave:
  one file is written a pass until a pass prints its audit's verdict and one
  more pass ends;
- `clean` reads a clean audit after K - 1 pruned verifications kept the
  target and the target listed 0 once the audited pass ends, `alter` arms
  `sync_prune_alter`, so the next pruned verification destroys a slave inode
  the frontend does not hold in memory, inside the first range record over
  inodes its root scan skipped, and reads the missed-prune line,
  `sync_prune_missed` set, a pass after it printing pruning off and the
  inode on the slave's media again, `raise` arms `sync_prune_alter_raise`
  with it, so that inode is modified at a fresh tid in place of destroyed
  and written by the pass's flush, and reads the first audit after it clean
  with a key kept newer and nothing disabled, then turns pruning off for one
  pass and writes a file at once, before the idle stamp's live pass can copy
  the master's inode over the raised one, which that pass must keep the
  raised inode newer beside, copy in round 1, and verify in a later round,
  with no pass after the raise or the destroy eligible to prune, or in
  `clean` no pruned verification in the phase, read as could not run, `void`
  creates a file through the cluster PFS inside the audit's hold
  (`sync_audit_hold_ms`) with the frontend let onto the slave and reads the
  audit void and nothing disabled, `early` arms the alter and, once it has
  destroyed, `sync_audit_early_ms`, a hold the next audited pass takes after
  its snapshot and before its first pruned round;
- inside it the phase's first file is unlinked through the cluster PFS with
  the frontend let onto the slave, and the audit of the alter's destroy
  reads void and nothing disabled (a create there is a key the slave keeps
  above the cut, which no pruned round clears; an entry deleted deep in a
  directory changes the directory, which a pruned round compares; a clean or
  missing verdict in the unlink's pass is could not run), and `space` reads,
  once K - 1 pruned verifications have kept the target, the bytes of the
  blocks the target references and CL does not, beside the volume's
  allocator size, and `H2_AUDIT_CHURN=n` gives each of its passes a load
  that rewrites n files, removes the n/10 oldest and creates n/10 (step
  7b.2), with the n files written before the frontend leaves the slave as
  its premise;
- an alter whose destroy found no inode, a void whose create or an early
  whose unlink fell outside its hold, and an early whose alter destroyed
  nothing, are could-not-run, and the controls are modules with the audit
  removed (`clean`, `alter`), with a key kept newer counted as a difference
  (`raise`), with the window test removed (`void`) and with the window
  opened at each pruned round (`early`).

- `H2_ALTER_HELD=1` with `alter` sets `sync_prune_alter_held`, so the inode
  destroyed is one the frontend holds in memory, whose element then names
  the deleted chain;
- every snapshot pass after it must still verify, which the check that no
  pass ran out of verify rounds reads, and its control is a module whose
  snapshot deferral does not repoint that element.

- `H2_LIVE_HOLD=1` (debug knobs `sync_live_defer_inum` and
  `sync_live_defer_hold_ms`) has the idle stamp's live pass replace `set/`
  and hold its slave chain locked 20 s before the deferral, and starts a
  create in `set/` through the cluster PFS inside the hold, whose XOP then
  waits for that chain while it holds `set/`'s inode lock;
- the checks read the create completing once the hold ends, the pass leaving
  the held inode for its next pass, and a later live pass stamping the
  slave's root equal to the master's, and its control, a module whose
  `hammer2_inode_get()` waits for the held lock, hangs.

Since N8d a pruned verification keeps the target, so the slave's snapshots
after the resume's settle and at the end are read against what the last
verification left, from the kernel log: none, or a target a pruned
verification kept. A module without `sync_prune` runs only without
`H2_PRUNE=1`, and its counts are printed and not judged.

Under `H2_PRUNE=1` on the default shape with a module built with
`H2_LOCKDEBUG=1` (`H2_HOOK_BULK`, 4000 files unless set, 0 to skip), phase
3b runs with or without a hook.

- It keeps the frontend off the slave through `sync_slave_nofront`, since
  the slave's element is joined and the frontend would otherwise write the
  phase's files to it, so that only the pass copies them;
- it first writes the files into `hookbulk/` so the PFS root's index holds
  indirect blocks below the generation, waits for a pass begun after them to
  read eligible and verify, then for an idle line reading the two roots
  equal, so that the idle stamp does not run inside a hook's hold, then,
  after the pass following the hooked one, syncs both devices and reads each
  one's copy of `CL` with `hammer2 -v show`.

- The slave must hold the bulk's entries, `vh0` and its data blocks, and
  under hooks 1 and 2 the held writer's `w0`, as the master's media does;
- a master without them, no idle line reading the roots equal within 60 s,
  or no range record fed in the two passes after the hook, is could-not-run,
  since the default shape's index otherwise holds no indirect block to skip.

Its control is a module whose flush leaves an indirect parent's `mirror_tid`
as it was, the dependency `hammer2_flush.c`'s `XXX` at the parent's modify
names, which must fail that check.

Every tree run also snapshots its cluster PFS, its root at mode 0700,
through `test/hammer2-ioctl-exercise.c -s` with the sync thread's `PMPSYNC`
bit set in the request's flags, and checks that the snapshot's root reads
the new PFS's 0755: under that bit the module copies the source root's
fields, so 0700 is the module taking a flag the ioctl's caller must not set.
A module from before the mask reads 0700.

Each change prints its root scans from key 0, its resumed segments and its
stamps taken alone, with each scan's iterations, and checks that a pass
under 0 takes neither a stamp alone nor a resumed segment and one under 1
takes one or the other, unless the change was asked to compare every inode.

- `H2_SYNC_NARROW=1`, with the tree run and a module built with
  `H2_LOCKDEBUG=1` (or an `H2_KO` built so), sets `sync_assert_cn` before
  the changes, since the cluster PFS stays unmounted for every timed pass
  and nothing but the thread writes the slave between its rounds, so a pass
  under `sync_walks` 1 may narrow its verify rounds to the root keys the
  round before acted on (`doc/SYNC_DESIGN.md`, 1b);
- each change then counts its narrowed rounds, its narrowed scans, which run
  from a key to that key and are counted apart from resumed segments, the
  reason a round stayed carried, and any pass ending `detached`, and checks
  that the scans from key 0 are the rounds less the narrowed ones, that the
  narrowed scans equal the keys the narrowed rounds name, so no named key
  goes uncompared, that a change of one file or of eight narrows every round
  after the first, and that `spread` keeps the carried round for the key
  set's size and `bulk` for the deferral cap that stops its first round.

- `H2_NARROW_ALTER=1`, with `H2_SYNC_NARROW=1` and the `one` shape, is that
  narrowing's negative control: the debug build's `sync_narrow_alter` makes
  change 1's narrowed round do what a slot detach and a write through the
  gates it opens would do, raising the PFS's detach count and destroying one
  slave inode outside the round's keys, and the pass must end `detached`
  with the slave one inode short of the master right after it, counted
  inside `CL`'s block of `hammer2 -v show` by the `mode` line an inode
  prints;
- `H2_NARROW_ALTER=control` runs the same against an `H2_KO` built without
  the verdict's reading of the count, and the pass must verify that short
  slave;
- under either the next change's pass puts the inode back and the
  fingerprints at the end compare equal.

- Under `delete` and `rename` the slave's device returns as a new thread
  whose cut is 0, so the keys the snapshot lacks are kept as newer and each
  change's pass is checked to read `newer` rather than `verified`;
- the idle window is read there and not checked.

The tree run also counts the `kept absent` lines and the source keys those
passed over, read two ways and checked at 0 when the arm ran: a later line
naming another focus while its local key still sorts below the previous one,
within one inode's scan, and a sweep destroy whose source last key sorts at
or above the destroyed key.

The volume totals compared are `fsck_hammer2 -b`'s, the best zone alone,
since an older header can still hold a pass's snapshot when nothing is
written after the last pass, read from its last running total with `COLUMNS`
set wide and stdin off any terminal, since fsck cuts that line to the width
of a terminal on its stdout, stderr or stdin, else to `COLUMNS`, else to 80,
and at 80 a million-file tree's totals lost their end, and a cut total fails
rather than falling back to an earlier one, and a kernel tree whose
`.config` says `# CONFIG_DEBUG_KMEMLEAK is not set` makes a refused scan a
note rather than a failure, where an unreadable `.config` is COULD-NOT-RUN.

Its run bound is 14400 s and `H2_TREE_SECS` (3600) bounds each wait inside
it. `H2_KO=<path>` loads a module built elsewhere.

`--selftest` needs no guest and every run invokes it first, its last line
copied into the report: each print a reading counts is a sample line copied
from a kept klog (four built from their formats, which no run has printed),
a sample of the module's must match a whole format string of a `kprintf` or
`hprintf` under `src/sys/fs/hammer2` outside a comment or an `#if 0` block,
each conversion read as the text it prints, so a word after a conversion is
checked as well as one before it (`H2_SRC` names another tree; a real run
ignores it), the scrap count's suppressed-callback lines, keyed on its
function's name, check the print is inside that function, each pattern is
counted over every sample against a count written for it, so a pattern that
also takes in another sampled print fails (a print no sample holds is not
seen), every `klog`, `grep`, awk pattern and `sed` range in the file, quoted
or not, is either counted or listed as reading something other than the
kernel log, and the memory line's void branch and the kept-absent reading
are driven with literal values.

Its first run found that `syncsnap: newer` would count `newer inode` lines
as verdicts. The guest half refuses with COULD-NOT-RUN when the guest still
has the module loaded or a volume mounted.

Every run keeps its own report and the guest's kernel log beside the images
as `cluster-run-<stamp>.log` and `.klog` under one stamp, with the harness
it ran as `.sh` and a `raw build` line naming `HEAD`, whether `src/`
differed from it, the module's own digest when `H2_KO` supplies it and the
harness's digest, since the reports of twenty-five runs written to `/tmp` by
the launcher were lost to a host reboot while every klog the script had kept
survived.

The readings behind the fixes this harness found are in
`doc/history/verification-record.md`, dated, and this row does not restate
them.

`H2_SYNC_SEEKVOTE=1`, with `H2_LOCKDEBUG=1`, writes a file of eight blocks
through phase 2's cluster, rewrites block 3 on the MASTER alone
(`write_except`), reads that block's tid on each volume's media with
`hammer2 -v show`, which must differ, runs `xfs_io`'s seeks and map through
the cluster once as the module answers and once with `seek_scanall` set, and
reads the slave's tid again: the slave must still be stale after the seek,
the walk must have answered with no fallback (`seek_walked`,
`seek_fellback`), and the two outputs must be equal.

- It then drops the caches, reads block 3 cold and rewrites 4 KiB of it, and
  checks the stale-slave case (S1, `doc/README.porting.md`, "A key the
  masters disagree on"): after the write's sync both volumes must hold block
  3 at one tid with one data check, the block read back cold must equal the
  splice built on the guest from the cold read, the debug build's
  `xop_fills` must have moved, and after the sync thread's pass count moves
  (a bound of 120 s) both volumes must read the same again;
- a slave current before the write makes the run COULD-NOT-RUN;
- the file is removed after, so the later counts are unchanged.

- `H2_SYNC_SRCDEL=1` runs `pfs-delete CL.h2sync-src` on the master's device
  where the run lists the pass's source snapshot mid-pass: the delete must
  be made inside the pass, refused, and the snapshot still listed after it;
- the control is a module from before the pass held its source, whose delete
  succeeds and frees the PFS the pass is reading.

With the snapshot pass on, a pass must also print lever 2's `syncsnap:
prune` line, what its cut read and whether it could have pruned; the count
of eligible passes is printed and nothing acts on it yet.

- `H2_VETO_HOOK=n`, 1 to 7, with `H2_LOCKDEBUG=1` or an `H2_KO` built with
  it, arms one of lever 2's leg controls after phase 3, once a generation
  stands: a create held before its inode's modify must read eligible;
- the queue, count, latch and slot hooks must read unpruned with their leg's
  bit, the latch on every capture from the hook's flush to the run's end;
- the source slot attached again must read `last 0`;
- a create held after its modify is printed and not judged, with how long
  after the hold the waiting pass pruned.

A run with no generation before the hook, no capture inside the first
writer's hold, or no pass begun inside the second's, could not run. Hook 6's
one stale copy is its own check's and is not counted against the run's.

Each judged hook's control is a build with that leg, or the guard, removed |
the guest fleet with `hammer2` on the guest, `newfs_hammer2` and
`fsck_hammer2` here, a kernel tree at `KDIR` matching the guest's kernel,
and `H2_RUN_TIMEOUT` of at least 3000 s for the real copy

## `cluster-quorum.sh`

Two MASTERs of one cluster id on two volumes, which is the configuration
`hammer2_cluster_check()` decides for: with one master it agrees with the
only chain, and with two the quorum is `pfs_nmasters / 2 + 1`, so both must
agree before a lookup is answered.

A set made off the volume and summed first is written through the cluster's
own mount, read back after an unmount and a cache drop, and compared sum for
sum with what was written, and each volume's media is fingerprinted and
`fsck`'d separately.

Until 0.9.67 the read-back was a count of the sums and the read came from
the page cache the write left, so a file reading back wrong would have
passed; `H2_QUORUM_CONTROL=1` changes one file after its sum is taken and
must fail that check.

After the read-back the seek probe's shape is written through the cluster's
mount and read after a remount with the caches dropped: `seekprobe check`
must pass its six questions and FIEMAP must map the shape's two data blocks,
which both MASTERs answer by their own walks, the frontend taking the answer
only where the walks agree (`hammer2_seek_vote()`).

- `H2_QUORUM_SEEKVOTE=1` builds the module with `HAMMER2_LOCKDEBUG` and
  checks that vote: a file across the walk's 1024-block batch, the probe's
  shape and a file held in its inode are each dumped by the walk and with
  `seek_scanall` set and compared, with `seek_walked` and `seek_fellback`
  read around each (the file in its inode answers from the inode before
  either reader, so neither moves);
- `seek_depth_max=0`, failing both walks, and `seek_fail_elm=1`, failing the
  second master's alone, must each be the call's `EIO` with no fallback;
- then a file whose block 10 is written on the first master only, block 12
  on the second only and block 2 rewritten on the first, read from each
  volume's media with `hammer2 -v show`, must fall back and answer as the
  scan, both readers' FIEMAP failing with errno 5 at block 2, only a call
  whose range holds a disagreement falling back, `SEEK_HOLE` from 0 and
  `SEEK_DATA` from block 8 each failing EIO and `SEEK_HOLE` from block 16
  answering the file's end, each of blocks 2, 10 and 12 failing its read
  with EIO while block 0 of the same file reads whole, a 4 KiB write into
  block 2 failing EIO with both volumes' block 2 at their tids from before
  it, and `seek_agree_break` 1 (the tid left out of the comparison) and 2
  (the first walk trusted unread) must each make the walk differ from the
  scan.

- `H2_QUORUM_CONTEND=n` prints `seekprobe contend` and the two-master dense
  `SEEK_HOLE` median on a file of n MiB through the quorum, the images sized
  for it, a rate read on `h2release-7.4tls`;
- `H2_QUORUM_RULE_MS=m` fails the run when that median passes m ms or the
  writer's median beside the loop passes 3m ms, and `H2_QUORUM_SPLIT=1`,
  with `H2_QUORUM_SEEKVOTE=1`, makes `seekprobe fill`'s file of n MiB,
  writes one block past it on both masters and again on the first alone, and
  times the writer beside a `SEEK_HOLE` loop once more (`seekprobe
  contendeio`), whose seeks must fall back and fail EIO at that block, which
  the masters disagree on, its median within the rule and the writer's
  within three times it when one is set.

- Under `H2_QUORUM_SEEKVOTE=1` the run also checks the order (`xop_sem`,
  `doc/README.porting.md`): it holds a block's strategy write between the
  first master and the second for 2 s (`xop_gap_desc=strategy_write`,
  `xop_gap_ms`) and makes a SEEK_HOLE and a FIEMAP 500 ms into it
  (`seekprobe wbrace <path> hole|map 500`, Q1), each of which must answer
  with its own `xop_reruns` delta of at least 1 and its milliseconds from
  the writeback's start at least the gap less the delay;
- then, each in a window of its own, a `dd` of an uncached page of a block
  whose writeback is one page folio, `filefrag -B` (FIBMAP), a 4 KiB
  `pwrite` into an uncached page of it and a `WILLNEED` of its fourteen
  uncached pages past the written one (Q2), which must answer by the same
  two readings, the page read equal to the one written before and the block
  read back cold equal to the splice of the writes;
- the `WILLNEED` is a forced window of page folios, read as one folio and
  thirteen siblings by one strategy read, so its rerun is that read's.

- The call does not wait for its read, so the file's uptodate pages by
  `mincore(2)` are counted twice: 1 when the call returns inside the held
  window, the written page alone, and 15 once the sync has returned, the
  written page and the fourteen, which then compare equal to those written;
- with `xop_order_off` set the read and the write must fail EIO, FIBMAP,
  which `->bmap` gives no error to carry, must report the block unmapped (0
  extents where the order gives 1), and the `WILLNEED`, which reports
  nothing either, must leave the uptodate pages at 1 after the sync as well,
  the controls that show each call met the window.

- Each Q2 line prints `sync-ms`, the milliseconds to the held writeback's
  sync exiting, which a held window takes past the gap;
- an order-off arm whose sync exited before the gap ended had no window to
  meet and makes the run COULD-NOT-RUN rather than a reading, printed as a
  `cnr` line as every COULD-NOT-RUN reason found among the checks is, while
  the order-on arm is checked whatever the sync took, since a broken order
  can itself end the writeback early;
- a line without `sync-ms` is checked as before.

- Q3 writes 256 MiB into a 1 GiB file and syncs it in the background beside
  a SEEK_HOLE and FIEMAP loop (`fiemap -e`, since xfs_io's default
  `FIEMAP_FLAG_SYNC` writes the file back before mapping and drained the
  stream), each call EIO, an answer of the hole at 256 MiB with a map, or
  bad: with no gap the loop must answer every call of at least ten, which is
  a reading rather than a check when no call reran and none failed;
- with a 5 ms gap it must answer every call, an EIO or a bad call failing
  whether or not a rerun ran, and with the gap and `xop_order_off` it must
  fail at least one call with EIO;
- either of those two exercising nothing makes the run COULD-NOT-RUN.

The writeback's milliseconds are printed alone and beside the loop for both
gaps. `order_check` must read 0 where the kernel has lockdep, with
`order_check_off`, the same count taken while any ordered XOP runs with its
order withdrawn, at least 1 as its control, no task may be reported hung
where the detector is on, and lockdep must still be on at the end.

- S2 then splits two blocks of a file read cold into page-sized folios by
  rewriting them on the first master alone (`write_except`), so the page
  cache holds the writer's bytes and the second master an older tid, and an
  fsync then reports the error the excepted element's writes left on the
  mapping, printed as `drain`, so that no later open is handed it;
- a 4 KiB write into the first with every page cached must leave both
  volumes one tid and one data check, read back cold equal to the page
  cache's view, with `xop_fills` moved and `xop_fill_reads` still, and a 4
  KiB write into the second with its clean pages dropped must fail `fsync`
  with EIO, move `xop_fill_reads`, print the failed fill's line naming the
  file's inode and block 2, and leave both masters' tids for the block
  unchanged;
- a split that left no two tids is COULD-NOT-RUN, and a module without the
  fill has neither counter, which reads absent.

A file whose only block is block 2 is then sought for a hole from 0 through
the forced scan with `scan_fail_elm` ending the second master's scan on EIO,
which must fail EIO rather than answer the hole, and with the knob unset,
its control, must answer 0.

The fake pass it guards is a second volume silently unseen, which would
leave an ordinary single-master mount passing every other check: the
support-thread count distinguishes them, since `hammer2_vfsops.c` skips that
thread for a MASTER element only when `pfs_nmasters` is 1.

- The guest's kernel log is kept as `quorum-run-<stamp>.klog` in the
  fixtures directory, and each run prints, unchecked, the module's commit
  and `KDIR`, the guest's kernel, whether the log kept the run's start
  marker, and each thread's pass counts under debug 0x8000 (`noquorum`,
  `idle`, `idlestamp`);
- `H2_QUORUM_IDLE=n` holds the cluster mounted n seconds after the read-back
  so the threads run more passes `H2_QUORUM_REFUSE=1`, with `H2_KO` naming a
  debug module, refuses one master an allocation where the other has room.

- Six files of 100 bytes are grown past their inodes with the first to the
  sixth allocation refused;
- each master is then mounted alone and read-only and must hold every file's
  first 100 bytes whatever the growth was told;
- a growth refused at the write is written anew and must read whole through
  both;
- and twelve files are removed with one allocation of each removal's sync
  refused in turn.

- Each has a directory to itself, made 110 inodes ahead of it, so that the
  delete has to allocate and its two allocations, one a master, are the
  sync's third and fourth;
- the run is void unless both were refused, and the files must be gone from
  both masters with no kernel report.

The control with the answer for a chain already deleted taken out stops at
the retry. Two masters agree by transaction id, so a refused block is not
healed by asking again, and the arm reads that limit and does not test
around it

## `cluster-dmsg.sh`

The cluster message core with the kernel in the loop: one volume on the
guest with two PFSs, and `test/h2attach.c` handing one end of an `AF_UNIX`
socketpair to the mount through `HAMMER2IOC_RECLUSTER` and playing the
daemon, one scripted action per run.

- The work queue's five P6 exit criteria are each a number the guest prints:
  the kernel initiates `LNK_CONN` on attach and its `LNK_SPAN` count equals
  the PFS count the `hammer2` utility reads on the same mount, with
  `DBG_SHELL` answered `DMSG_ERR_NOSUPP`;
- a bad magic, a zero header size and an aux over 1 MiB each end the
  connection, the daemon reading EOF and the log naming the reason;
- the daemon's `DELETE` of the kernel's `CONN` and of one `SPAN` are each
  answered and the same `DELETE` sent again is not;
- a second attach while connected brings a new `CONN` on the new pair, EOF
  on the old, and no thread pair left behind;
- a half-close and a hard close each leave no thread, and an unmount under a
  daemon holding its end open and silent completes because the kernel's
  uninit path shuts its own socket after ten retries, read as the unmount
  time and the log's shutdown line, beside a control where the daemon closes
  first and the unmount is fast with the line absent, and kmemleak is
  scanned before the module unloads, as `cluster-sync.sh` does.

The port's own decision is read too: a pipe end and an unconnected stream
socket handed to `RECLUSTER` are each refused `EINVAL`.

- So are the TLS intake's refusals, which need no handshake agent since each
  is made before anything is submitted: PSK on an `AF_UNIX` pair, an unknown
  mode, six key serials, a client with none, a server with no keyring, an
  unknown role and a key serial of 0 each `EINVAL`, a TCP socket already
  carrying the `tls` ULP `EBUSY`, and no TLS with `cluster_tls_required` set
  `EINVAL`, the parameter read back as 0 after, with each of the nine log
  lines counted once, and then a plaintext intake whose `nkeys` is 1000 with
  every byte after it positive is admitted, since the key checks are PSK's
  and a plaintext request's key fields are not read;
- on a kernel without `NET_HANDSHAKE`, read from its symbols, the seven PSK
  intakes are refused `EOPNOTSUPP` instead.

The fake pass it guards is a daemon that never sees a frame, so every
reading is a count and the span count is compared with another program's.

- Stage 1 of the cluster protocol note is read by the same run: the daemon's
  own `LNK_CONN` announcing `DMSG_SPAN_PROTO_2` is answered and the next
  frame served;
- a flipped header CRC and a flipped aux CRC each end the connection with
  the log naming it and the `DBG_SHELL` sent after each unanswered, while
  the same header frame on a `PROTO_1` connection is consumed and the
  `DBG_SHELL` after it answered, as upstream's core checks no CRC, and an
  aux with its CRC right is served;
- a one-off frame in the HM2 space ends a `PROTO_1` connection and is
  ignored on a `PROTO_2` one;
- three `PROTO_2` spans from the daemon are each answered and left open and
  the kernel's span table, printed under the debug flag, lists the three by
  type and label and then none, while a `PROTO_2` span on a `PROTO_1`
  connection is closed and never listed;
- the hold action opens three such spans before holding, so the unmount
  under it empties the table by the teardown's own `DELETE`s, the sweep
  after them finding nothing.

- Stage 2a of the same note, the HM2 XOP API's read side, is read by the
  same run against a tree written on the volume first, forty small files and
  one of three blocks of random bytes, every reply beside the guest's own
  reading of the volume and never beside the kernel alone: the kernel's own
  `LNK_CONN` and spans announce `PROTO_2` and an `ipcluster` of the PFS root
  returns the inode whose `pfs_fsid` is the span's;
- a `readdir` of the directory lists the forty entries whose inode numbers
  and names are `stat`'s, arriving in windows of sixteen with a continuation
  after each, while the same request with no continuation sent stops at
  sixteen and the server closes it at its bound with `ETIMEDOUT`;
- `scanlhc` on one entry's hash returns that entry;
- `nresolve` returns the inode `stat` names at its size and a name that does
  not exist as no chain and no refusal;
- three `strategy_read`s return the file's blocks uncompressed and whole,
  the digest of their concatenation `sha256sum`'s of the file;
- `scanall` under the file returns its three data chains in key order,
  `lookup` of the second block's key and `bmap` of logical block one return
  the chain at the same data offset, and `hammer2 -v show` on the unmounted
  media reads that block at that offset;
- a modifying command and a cluster the device has no mounted PFS of are
  refused `DMSG_ERR_NOSUPP`, the served root having first been given the
  enabled `copyinfo` row the server has required since stage 5.5, its
  addition a check of its own, an inode that does not exist is served as an
  error with no chain, and the connection outlives all three;
- the log names every served request and both refusals, and no action leaves
  a thread.

Under `H2_CRC_CONTROL=1` the module is built with `HAMMER2_NOCRC` and
`HAMMER2_NOWINDOW`: both bad frames must be consumed and the frame after
each served, which is what proves the check is what ends them, and the
readdir with no continuation must deliver all forty entries, which is what
proves the window is what stops it.

- Under `H2_DMSG_CLUSTERFD=1` it runs only the mount intake, `cluster_fd=`,
  which no other harness drives: a TCP connection to a silent `socat`
  listener on the guest's loopback is handed to the mount as descriptor 3,
  and the checks are that the mount returns, that the descriptor is
  accepted, that lockdep (required on in this mode, since a kernel without
  it reads no report) reports no recursive locking, that the link's two
  message threads then run, which only the reconnect tail starts, and that
  the unmount completes with none left;
- each task inside `hammer2_cluster_reconnect()` or the link's work item,
  `hammer2_link_work()`, is printed with its state and whole stack.

A mount still in the kernel after 30 seconds (two minutes on a KASAN tree)
stops the run with the guest left as it is but for its stopped listener, to
be read live and reset by hand, and the stop line calls it the recursion
only when a task sits in either and lockdep reported one.

- Under `H2_DMSG_TLS=1` it runs only the TLS link, with a second volume
  attached as `vdc` and keys made on the guest in the keyrings `hammer2-tls`
  and `hammer2-tls-wrong`, each read back from a fresh session as `tlshd`
  reads them, the revoked one refused: `tlslink` hands a server end into
  `vdb`'s mount and a client end into `vdc`'s over TCP loopback, and both
  are handed to the message threads with `tlshd` logging two completions,
  `/proc/net/tls_stat` reading kTLS on both sockets, each end receiving one
  span over `PROTO_2`, the other volume's root, since both keys are bound to
  the two roots' cluster ids and a TLS link carries no span of a cluster its
  key does not prove (stage 5.5), with none refused, the link up after five
  keepalive intervals, and a capture of the port holding TLS records and no
  frame magic in its packets' bytes;
- a wrong PSK under the admitted identity refuses both ends as a failed
  handshake while the first link carries on;
- a client key held only in `.nvme` completes in `tlshd` and is refused by
  the server for the serial it reports;
- the same pair in plaintext is the capture's control, the magic present;
- a revoked client key is refused once with nothing handed;
- a link by a second key stands beside the first, a redial by that key
  replaces its own link alone by the ids of its threads, two dials handed in
  while `tlshd` is stopped both link once it goes on, and a plaintext link
  beside the three keyed ones ends none of them, each read from the link
  threads both mounts hold, where a module with one connection per device
  keeps four threads throughout;
- eight intakes no agent serves leave seven waiting and the eighth refused
  `EBUSY`, each of the seven lasting its own bound though they began half a
  second apart;
- with `tlshd` stopped an intake is refused `ESRCH`, not submitted;
- and under `h2attach`'s stub agent, which joins the handshake family's
  `tlshd` group and accepts or ignores the request, a request times out at
  `cluster_tls_timeout_ms`, and an unmount under a pending and under an
  accepted request returns and cancels it once, read from the
  `handshake_cancel` tracepoint.

The reader on a TLS link is read with the kernel as the client on `vdb` and
`h2attach`'s `tlspeer`, built on the guest with `-DH2_GNUTLS`, as the TLS
server: after the handshake and a served `DBG_SHELL`, the peer sends no
record, a NewSessionTicket, a KeyUpdate, a fatal alert, or `user_canceled`
then `close_notify`, and the run reads the link serving a second `DBG_SHELL`
after the first two, ending within 2 s after the other three, kTLS's
`TlsRxRekeyReceived` moving for the KeyUpdate, and each record's line
counted over the whole log.

- Stage 5.5's one-guest controls follow, the committed side of each, on a
  `vdb` made with `ROOT,CL.h2sync-peer,CL.h2sync-src` (newfs takes three
  labels, and both ioctls refuse the two suffixes) and a CL made on the
  guest, none of which any key binds: a key revoked after one completed
  handshake fails the next handshake while the first link carries on;
- `tlspeer --spans 1`, its key bound to `vdb`'s root, reads the `VOLCONF`
  rows the kernel sends by cluster id, the bound root's once and none of an
  unbound row or of one added and deleted during its `--linger-ms`, and
  announces a MASTER span for the bound id over a SLAVE row, which is
  monitored and fetches nothing, and one for an id no key binds, which is
  refused with its line, its transaction closed while the bound span's stays
  open, and never listed (that id is given a MASTER row, so registration's
  own binding test, which cannot be reached while the span's stands, is the
  next to decide in a build without it, and reads no line here);
- over plaintext, `hm2root` is refused a mounted PFS with no `copyinfo` row
  and served once one is added;
- `tlspeer --clid`, its intake bound to an id that is not the root's, is
  refused an HM2 request for the root, mounted and rowed, with the request
  bind's line;
- `h2attach`'s `hm2snap` takes two snapshots of the root on one link, each
  read on the media as `ROOT.h2sync-peer` of subtype snapshot, and the link
  holds one after the peer closes, which the teardown at the next attach
  deletes, error 0;
- SNAPDEL by the snapshot's own cluster id deletes it;
- a SNAPSHOT naming the link's own snapshot (`--snapself`), which its entry
  serves though it is not mounted, is refused by the snapshot's mount test
  with its line, and the SNAPDEL of the first leaves neither that name nor a
  doubly suffixed one;
- a mounted SLAVE element with a row, an unmounted `CL.h2sync-src` named by
  its cluster id, CL with a MASTER `CL.h2sync-peer` of subtype none, and a
  source labeled 128 bytes are each refused, the unmounted source and the
  MASTER `CL.h2sync-peer` kept and no snapshot left by the other two;
- SNAPDEL naming CL, or an unmounted snapshot made by `hammer2 snapshot`,
  deletes nothing;
- CL, its row kept, is served by `hm2root` while mounted and refused with
  its line once unmounted, the one arm where the mount alone decides, since
  the bound set and the row admit it;
- `pfs-create` and the snapshot ioctl refuse both reserved suffixes;
- a mount naming `cluster_tls_clid` before any `cluster_tls_key`, one with
  an eleventh `cluster_tls_clid` and one whose `cluster_tls_clid` is not a
  uuid are each refused with their reason;
- and a read-only mount of `CL.h2sync-peer` and of `CL.h2sync-src` is each
  refused by the source gate with its line.

Last, the selection of a link's cluster ids by the key it proved, read with
two keys: a server admitting K1 bound to CL and K6 bound to both ROOTs,
whose client proves K6 and then K1 (`tlslink` with `--admit2`, `--sbind` and
`--cbind`), sends vdc only the proved key's PFSs.

The spans are counted by label over both ends' `+RXSPAN` lines, since the
cluster id comes from a second `kprintf` a concurrent print can split from
its line: proving K6 reads a ROOT each way and no CL, proving K1 vdc's CL
and vdb refusing vdc's ROOT.

- Then the mount path: a shell opens a connection to `h2attach tlsaccept` on
  vdc and hands it to a mount of vdb as `cluster_fd=`, with the same keys
  and bindings as options, and the client proving K6 reads a ROOT each way
  and no CL, proving K1 vdc's CL and vdb refusing vdc's ROOT;
- the check that the mount and the accept return 0 passes with no link,
  since the mount returns 0 whether its intake is admitted or refused and
  `tlsaccept`'s `RECLUSTER` returns once its intake is queued, so the span
  check is the reading.

Then, both links ended and both volumes mounted again with none, a SLAVE of
CL made on `vdc` starts the local pass, which keeps `vdb`'s newfs
`CL.h2sync-src`, no snapshot, and stops at `EEXIST` with both lines, within
30 s.

- `H2_DMSG_HOLDS=1` with `H2_DMSG_TLS=1` builds the module with
  `HAMMER2_LOCKDEBUG` and runs only stage 5.5's hold arms, the rest of the
  TLS mode skipped: under `link_hold_ms` an old plaintext connection, opened
  `PROTO_1` and again opened `PROTO_2`, announces `PROTO_2` and asks for a
  SNAPSHOT inside the hold, which the quiesced server refuses at admission
  with `LOSTLINK`, no snapshot made;
- a `tlspeer` whose record binds the root reads no `VOLCONF` of a row added
  for another cluster id while a second intake bound to that id is held, and
  the second link reads that row once and has its bound span admitted;
- under `volconf_hold_ms`, sized from an idle link's intake-to-handed gap
  plus `cluster_tls_timeout_ms`, a reconnect arriving inside the hold is
  handed only after the hold's end and nothing is queued on a dying circuit;
- and a remounted device's first link, held after its quiesce, refuses none
  of its bound spans and receives both, counted from the arm's own start;
- and last, under `send_hold_ms`, the two unmounts return 0 though the first
  one's bound shut the socket under a frame.

The default mode's `tlsrefuse` adds a TLS intake binding no cluster id, a
server listing one key serial twice, a server admitting a second serial
bound to no cluster id, an intake with one binding past ten, and one binding
a key slot it lacks beside one that binds its key, each `EINVAL` with its
own line, so fourteen log lines are counted once each, and on a kernel
without `NET_HANDSHAKE` twelve PSK intakes are refused `EOPNOTSUPP`.

Where the guest refuses a key in `.nvme`, that arm is skipped and the run
exits 2 if no other check failed, 1 if one did. `H2_DMSG_LEASE=1` with
`H2_DMSG_TLS=1` builds the module with `HAMMER2_LOCKDEBUG` and runs only the
lease commands of the lease note (`doc/LEASE_PROTOCOL_DESIGN.md`, sections 3
and 12), the rest of the TLS mode skipped, against a PFS `LC` on `vdb` with
a MASTER row.

The other rows the run writes naming `ROOT`'s own cluster are typed SLAVE
(`--type slave`), since a MASTER row would make `ROOT` a lease member, whose
read-write mount runs an election nothing on one guest answers.

- `h2attach`'s `hm2lease` announces a span of `LC` and asks over a plaintext
  pair, each answer read with the record the reply carries and the count of
  each refusal's line: with `lease_plaintext` 0 the request is refused for a
  link that bound no cluster by its key;
- with it 1, LEASEREC answers term 0, LEASETERM grants term 1 and answers
  the same term again STALE, a term more than 65536 above the record RANGE
  with the grant's line and one above `0xFFFFFFFF` RANGE without it, a
  request carrying a record at `0xFFFFFFFF` raises the receiver's promise by
  65536 and no further, and LEASETERM 65538 from an asker whose record
  already holds 65538 is granted, since the grant is decided before the
  raise;
- a SLAVE span, no span, no record, a record naming another cluster and the
  MASTER row made a SLAVE row are each refused with their own line, and the
  row restored is served again.

- Then `vdc`'s `LC`, joined to the cluster before the MASTER row since a
  lease member admits no second local element, asks through the debug
  parameter `lease_ask`: over a PSK link binding the cluster LEASEREC and
  LEASETERM are answered and a term above `0xFFFFFFFF` is RANGE;
- over a plaintext link the request is refused with the key line while
  `lease_plaintext` is 0 and answered once it is 1;
- and the row's term is read on the unmounted `vdb` by
  `script/h2-voldata.py`.

Its controls are three modules of the same source with one change each:
without the key and span tests the four refused arms are answered, with the
raise ahead of the grant the asker whose record holds the term is answered
STALE, and with the raise unbounded the promise reaches `0xFFFFFFFF` and
every later arm and the media read it.

- Expected readings were written before the first run, in the data tree's
  `p7-notes/n9-2-expected.md`, for arms 10 to 14 in
  `p7-notes/n9-3-expected.md`, and for stage 5.5's controls in
  `p7-notes/n9-5-controls-expected.md`, `p7-notes/n9-5-holds-expected.md`,
  `p7-notes/n9-5-keysel-expected.md` and `p7-notes/n9-6-drive-expected.md`,
  and for the lease arms in `p8-notes/lease3/lease4-expected.md` | the guest
  fleet with `hammer2` on the guest, `newfs_hammer2` here, and a kernel tree
  at `KDIR` matching the guest's kernel;
- `socat` and `bash` on the guest for `H2_DMSG_CLUSTERFD=1`;
- for `H2_DMSG_TLS=1`, `tlshd` running as a child of `s6-supervise` with
  `[debug] loglevel` of 1 or more, `nvme-keyring`, `tcpdump`, `keyctl`, `cc`
  with GnuTLS's headers, and the `handshake` tracepoints on the guest, and
  GnuTLS's headers here

## `cluster-wire.sh`

Two kernels on the wire, stage 2b of the cluster protocol note:
`artix-s6-kde` and its clone `artix-s6-h2b`, MASTER `CL` on the first and
SLAVE `CL` with the same cluster id on the second, each volume's `ROOT`
mounted on its own guest, `test/h2service.c` on each guest writing one
`copyinfo[]` row through `HAMMER2IOC_REMOTE_ADD` (A's typed SLAVE outside
`H2_LEASE`, since a MASTER row would make A's `CL` a lease member, whose
read-write mount runs the election) and dialing the host's `test/h2loop.c`
in its relay mode, which pairs the two TCP connections, relays frames under
its seeded knobs and keeps a trace of every decision.

- The link is read by counts on both sides, never by one: each kernel's log
  names the peer's `PROTO_2` announcement once;
- each span table holds one span per PFS the peer's own `hammer2 pfs-list`
  counts, the `CL` span among them by the shared cluster id and the peer's
  type, which only the peer knows;
- the connection outlives the `VOLCONF` frames each kernel sends;
- the slave side's unmount sends one `DELETE` per span and the master side's
  table empties by them;
- both modules unload with no message thread, no kernel warning and kmemleak
  clean.

- The remote element's read side is read on the same pair: the master side
  fills its `CL` with five files, two of them direct-data files and one
  whose name a dirent cannot embed, and a directory of 300 empty files, more
  than one readdir XOP takes, so a listing on the slave crosses the peer's
  stopping key;
- the slave side writes its `copyinfo[]` row and then mounts its `ROOT`
  again read-only before the dial, so its device is opened read-only, its
  synchronization pass refuses to run and copies nothing, which the run
  reads from the refusal line and from the slave's own media, and every read
  on its `CL` is the remote element's alone (with `ROOT` read-write the pass
  copied the master's tree into the slave, and the slave's own element
  answered beside the remote one);
- the slave's `CL` alone is mounted read-only before the dial and must fail,
  having no master to answer its root, so whatever it reads after came over
  the wire;
- after the dial the slave's kernel registers the master's root at cluster
  index 1 with one master counted, the slave mounts its `CL` read-only and
  lists every file with each sha256 equal to the master's own, again after
  dropping its caches, the 300-entry directory listed whole, and `filefrag`
  of the 512 KiB file returning its extents each marked `unknown_loc`, which
  runs fiemap's `scanall` over the wire and reads that a block only the peer
  holds claims no address on B;
- `SEEK_HOLE` and `SEEK_DATA` on a 1 MiB file holding data at 0 and at 512
  KiB answering 65536, 524288, 589824 and `ENXIO` through the element;
- and every `scanall` the master's log shows served for the sparse file, at
  least four, and for the 512 KiB file, at least one, asked `NODATA` and
  shipped `bytes=0`, counted by inode whatever it asked, so a seek or a map
  that stopped asking fails as a server shipping data does;
- a read-write remount of the mounted `CL` is refused, and so is a
  read-write mount of it once it is unmounted with the element still
  registered, each by the module's own log line, since a write on the
  read-only mount is the VFS's refusal and never reaches the module;
- no feed is refused as a proxy and no protocol error ends the link;
- with `H2_WIRE_REKEY=1` the relay moves the key of the first data block fed
  with its data one block up and signs the frame again, so it passes both
  CRCs;
- that block is the `bmap` of the 512 KiB file's first block, FIBMAP
  (`filefrag -B`) being the run's first read of a data block with its data
  aboard, since the seek's and fiemap's feeds carry none, and the run must
  read that one feed refused as a proxy and every digest still equal to the
  master's, warm and cold, the negative control on the slave's check of what
  a feed can answer, which a check refusing nothing fails with no feed
  refused and no `bmap` ended `ENOTCONN`;
- `H2_WIRE_STRIP=1` drops that same feed's data instead, zeroing its bytes,
  the shape only a `NODATA` scan may be answered with, and the run must read
  one strip line, that feed refused as a proxy, its `bmap` ended `ENOTCONN`
  and every digest equal, the control on the client taking a dataless data
  chain from any other call;
- under `H2_WIRE_DIRENT=1` the relay turns the inode answering the first
  `nresolve`, the slave's stat of `small.txt`, into a directory entry with
  no bytes, and the run must read that stat failing, that one feed refused
  as a proxy and no other, and every digest still equal, the control on what
  a lookup takes, which a check taking any entry fails by faulting the
  slave;
- under `H2_WIRE_REFUSE=1` the relay answers that first `nresolve` with the
  refusal a server sends when it cannot take a request, `LNK_ERROR` with
  `DMSG_ERR_NOSUPP`, and drops the real answer, and the run must read the
  stat failing not connected, neither absent nor unsupported, and the
  slave's `nresolve` ending `ENOTCONN`, the control on what the slave counts
  as a master's answer, which a slave reading the refusal as an answer fails
  by returning it as the lookup's result, "Operation not supported" with
  this one master;
- under `H2_WIRE_STALL=MS` the slave's bound is set to 2000 ms and the relay
  holds every frame due to the slave from the first `readdir` answer for
  that many milliseconds, in order, and the run must read the listing
  failing not connected, the slave's `readdir` ending `ETIMEDOUT` no sooner
  than the bound, which a peer's own `ETIMEDOUT` sent at once would not, and
  every digest after the stall equal, the control on the slave's bound;
- under `H2_WIRE_END=aborted` or `H2_WIRE_END=noeof` the slave lists an
  empty directory of the master's before any other listing and the relay
  rewrites the closing frames of the two `getdents` calls that listing
  makes, since the first has emitted `.` and `..` and the kernel returns
  those rather than its error, setting their error to `ABORTED`, what a
  server ends a request with while its unmount drains it, or clearing their
  error and EOF flag, a close with no end fed, and the run must read the
  listing failing not connected and the slave's `readdir` ending `ENOTCONN`,
  the control on how the slave reads a reply's end, which a slave taking
  either as an answer fails, `aborted` with `ABORTED`'s own `EINTR` and
  `noeof` with the element left counted in progress, `EINPROGRESS`;
- under `H2_WIRE_END=lost` the relay sets the first closing frame's byte
  count instead, a closing feed carrying a chain, which the slave refuses
  one level up by ending the link, so the run must read one rewrite in the
  trace, the listing failing not connected, at least one `readdir` ending
  `ENOTCONN` with the first carrying the lost path's `EIO` and none ending
  otherwise, since the second call prints its line only if it starts before
  the teardown reaches the element, the log naming what the peer sent, and
  the slave listing nothing afterwards, its later `find` not connected, the
  file and digest checks of the plain run standing down since nothing is
  read after the link ends;
- under `H2_WIRE_END=onefed` the relay rewrites as `noeof` does, but the
  listing is of the 300-entry directory through `getdents64` with a 32-byte
  buffer, room for one 24-byte entry, so every `readdir` asks for one entry
  and each rewritten close follows one fed chain, and the run must read the
  element's own log line ending both such calls `ENOTCONN`, the listing
  completing over 302 entries with the dots and the directory listed whole
  after, since each call has emitted its one entry before the end is judged
  and the kernel returns the entries written rather than the error, the
  control on the rule that takes a clean close with no end as an answer only
  from a one-chain descriptor, which the rule it replaced, keyed on the
  count, fails by taking the chain as the answer with no end fed;
- the rekey and dirent controls also read the refused call ending
  `ENOTCONN`;
- under `H2_WIRE_PASS=1` the slave's `ROOT` is mounted again read-write
  before the dial, so the slave's device is writable and its synchronization
  pass runs through the remote element, the pass of `cluster-sync.sh` with
  its source on another host, reading a snapshot the master takes on its own
  device at the slave's request and serves over the link (the `SNAPSHOT` and
  `SNAPDEL` commands of the protocol note), with the slave's module printing
  the pass's own lines;
- the run waits on the slave's media for the 300 entries of the master's
  directory, bounded, then for the snapshot's deletion, which is the pass's
  end, and must read no refusal line and no pass error, the snapshot taken,
  the pass verified against it and the snapshot deleted with no error on
  either kernel (a master that refuses the snapshot prints its own line, and
  a live pass, the fake pass, has no snapshot line and no verdict);
- then five files are written on the master's mounted `CL` and the run must
  read them on the slave's media by a later pass, verified and its snapshot
  deleted, and the master then passed idle, no snapshot taken over the
  twelve seconds after with idle passes counted, which the remote element's
  blockset refreshed from the master's root at each pass's first read is
  what allows;
- at the end neither image may hold a snapshot of the pass, the source by
  name on the master's and the target on the slave's, and the master must
  have deleted nothing a lost link left;
- the digests read after include the five;
- the two images equal entry for entry and data block for data block by
  `hammer2 -v show` on the host with both guests down, inode check codes
  left out as `cluster-sync.sh` leaves them, the fingerprints kept beside
  the images, both volumes clean by `fsck_hammer2`, and `filefrag` of the
  512 KiB file reporting its extent with no `unknown_loc`, the address being
  the slave's own block, the local chain the check matched to the remote
  focus, which is what the plain run's `unknown_loc` reading becomes once
  the pass has written the block;
- the host needs `hammer2` and `fsck_hammer2` (`H2_HAMMER2`, `H2_FSCK`) or
  the mode is COULD-NOT-RUN;
- under `H2_WIRE_SILENCE=1` the slave's bound is set to 2000 ms after every
  read above and the slave looks up a name the master lacks, whose answer
  arms the relay's silence, every frame both ways dropped from that answer's
  closing frame on with the sockets left open, so no request is in flight
  when the frames stop and only the keepalive can see it, and the run must
  read one arming line and dropped frames in the trace, the slave's kernel
  ending the link once by its own line with the peer silent for no less than
  the bound, the element detached by the span's deletion before any request,
  and the slave's next listing failing not connected under the bound with no
  request timed out;
- under `H2_WIRE_SILENCE=abort` the slave has one lookup outstanding when
  the relay hangs the pair up, `dmsg_abort_hold_ms` holds the abort of that
  call for 8 s, and the call's 5 s bound ends it inside the hold, so the
  thread that closes the call writes to a state another thread is aborting:
  the run must read the hold's lines, the lookup returning, the element's
  own line for the end of the call and an unmount that returns;
- the control is the module without the change to `kdmsg_state_cleanuptx()`,
  loaded as `H2_WIRE_KO_B`, whose element thread takes its own call's mutex
  twice, so the element's line never prints and the unmount does not return;
- under `H2_WIRE_SILENCE=late H2_WIRE_LINKDEV=1` one lookup in a
  subdirectory is held between its test of the link and the making of its
  transaction (`rcall_open_hold_ms`) while the relay hangs the pair up and
  both of the slave's link threads go, the lookup must fail not connected
  with no transaction made, and the device that carried the link is
  unmounted;
- the control, the module whose helper does not test for the ended writer,
  makes the transaction and is held again before writing it
  (`rcall_write_hold_ms`) while that unmount runs;
- under `H2_WIRE_UNCLOSED=1` the relay drops the closing frame of every
  answer to a lookup of a name beginning `unclosed.`, the slave's limit on
  calls it has ended and the peer has not is 64 (`remote_unclosed_max`), and
  eighty such lookups, sent one at a time since they share a directory, each
  ended at its 2000 ms bound, must end the link by the kernel's own line;
- `late` sets the limit to 100 and delivers each close 3000 ms late to two
  such eighties, which must leave the link serving;
- `control` leaves the default of 4096, under which eighty calls stand open,
  end nothing and are closed by the unmount;
- under `H2_WIRE_SILENCE=control` the module is built with
  `HAMMER2_NOKEEPALIVE`, which arms no keepalive, and the run must read the
  opposite, no line on either kernel, the listing failing no sooner than the
  bound with its request ending `ETIMEDOUT` in the element's own line, and
  the element still registered at the slave's unmount and detached by the
  connection's end, the control on the keepalive;
- under `H2_WIRE_DETACHWRITE=1`, which rides `H2_WIRE_SILENCE=1`, the slave
  then reads whether a write reaches its own element while the master's slot
  is detached, the first open question of `doc/SYNC_DESIGN.md` for lever 1b:
  its `CL` is remounted read-write, its root chmodded, which needs no
  lookup, before and after emergency mode, and a name created, which does,
  with `CL`'s root mode read from its own media before and after each;
- the checks state what the code predicts, the chmod on the slave's media
  and the create failing at its lookup, so a failure there is the other
  answer and not a defect;
- the caller reads not connected under both, a timed-out element being no
  answer, so the time and the element's end tell them apart;
- the stall control holds the HM2 frames and passes the link's own, so what
  it reads stays the request's bound on a live link, since a stall of
  everything for 5000 ms under a 2000 ms bound would end the link by the
  keepalive first;
- the same fallback is why the plain run's `fiemap` check reads
  `unknown_loc`, which only FIEMAP reports, and not `filefrag`'s status
  alone;
- the device unmount detaches the element once by the connection's end, and
  under `lost` the link's end detaches it once by the peer's span deletion
  before the unmount, each run reading the path it expects;
- under `H2_WIRE_SLOTHOLD=1` B's module is built with `HAMMER2_LOCKDEBUG`
  and, after every read, B's `CL` is mounted afresh so that only its root
  holds a proxy on the connection's device, `fsync`s of its root directory
  are each held 1500 ms inside `hammer2_pfs_in_error()`'s read of the remote
  element's slot, and B dials again, which ends the first link under them:
  the device's freed line must fall between one hold's two lines, without
  which the arm drove nothing, and every `fsync` must return 0 with no
  report, while `=control` builds B with `HAMMER2_NOSLOTGRACE`, which frees
  the device at once, and must read a KASAN report in `hammer2_vop_fsync`,
  COULD-NOT-RUN on a kernel without KASAN;
- under `H2_WIRE_SNAPHOLD=redial` and `=unmount` the pass runs first, then
  B's `CL` is unmounted so that no inode of it holds a proxy,
  `snapdel_hold_ms` is set on B's `HAMMER2_LOCKDEBUG` module and A writes a
  third set: the pass that copies it waits 4000 ms before it deletes its
  snapshot and again inside the delete once the snapshot's PFS is freed, and
  inside the first wait B either dials again, which ends the link before the
  pass's own delete, or unmounts its device, so that the pass's delete is
  refused the lock and the unmount deletes the snapshot after it has ended
  the link;
- the link's end must fall inside the first wait and the delete must reach
  its second, without which the arm drove nothing, and the connection's
  device must be freed after the second wait and within a second of its end,
  with no report, a later free meaning something else held it;
- the control is a module whose delete takes no reference of its own, handed
  in as `H2_WIRE_KO_B`, which frees the device inside the second wait;
- under `=refuse` a second volume is attached to B and its `ROOT` mounted
  inside the first wait with `pfsalloc_hold_ms` set, which holds
  `hammer2_mntlk` past the wait's end, so the pass's delete is refused the
  lock by a holder that is no unmount and nothing is about to delete the
  snapshot for it, and A then writes a fourth set: the mount's hold, the
  refused delete and a later pass's snapshot must each be in B's log,
  without which the arm drove nothing, and that later pass must print its
  delete of the left snapshot, B must free one connection device at the
  link's end and its last unmount must leave no count, with no report;
- that arm's control is the module of the commit before the pass looked for
  a left snapshot, which keeps the snapshot's PFS, its chains and the
  connection's device, prints the counts left at B's last unmount and warns;
- under `=refusecut` the same refusal is followed by no fourth set: the
  relay hangs the pair up and nothing dials again, B must read its element
  detached once, by the deletion of the spans the link's end simulates, and
  three passes that find no source, and one of them must delete the left
  snapshot before B's unmount, which then deletes none;
- the connection device keeps the link's reference until a second dial or
  the teardown ends the link, so it must be freed at B's unmount, once and
  not before, with no count left;
- the control is the module of the commit before the step moved above the
  pass's test for a source, which leaves the snapshot to the unmount's
  cleanup;
- under `=newkey`, which rides `H2_WIRE_TLS=1`, both sides dial again by a
  second key through a second relay while the pass waits: B must count one
  master and read every file through the new link though its old one is kept
  from letting its slot go (`detach_late`), and A's next snapshot, taken as
  `CL.h2sync-peer1`, must delete the `CL.h2sync-peer` its old link is made
  to keep (`snaps_leave`);
- the controls are a module that registers beside the stale slot, which
  counts two masters, on B, and one that looks only for its own connection's
  name, which leaves the snapshot on the media, on A;
- under `H2_WIRE_FREEHOLD=1` `cdevfree_hold_ms` is set on B's
  `HAMMER2_LOCKDEBUG` module before its unmounts, so the connection device's
  queued free sleeps 15 s before it releases the device's DIOs: the hold
  must have begun when B's last unmount prints its counts, without which the
  arm drove nothing, and that unmount must come after the hold's end with
  every count zero, no count left and no report, the control being the
  module of the commit before the unmount waited, which prints the DIOs as
  left and warns;
- under `H2_WIRE_JOIN=1` B's CL is unmounted after the pass's reads and B
  creates `CLM`, a MASTER of A's cluster id, on a volume of its own, the
  create under B's own rows being refused first since they carry the level
  its passes wrote, and `CLM` joins the slave and A's registered master:
  `CLM`'s own thread is the premise, since a MASTER gets one only where two
  masters are counted, and the reading, after that thread's second pass, is
  one `h2nod-CL` thread, the slave's, and no pass refused on clindex 1, the
  remote master's slot, after which deleting `CLM` must stop its thread and
  `vdc`'s unmount must leave A's master registered, read by the one detach
  of the run and by the read-write mount that is refused after it (the
  control a module whose teardown detaches it with any local element), the
  control of the threads being a module with `hammer2_pfsalloc()`'s skip of
  a connection's slot taken out, which runs a second `h2nod-CL` thread and
  refuses clindex 1;
- under
  `H2_LEASE=copy|elect|down|full|gap|gone|idle|join|joinpre|mount|nolink|prune|renew|restart|replica|rodev|syncfs`,
  which rides `H2_WIRE_TLS=1` since the lease commands are served only on a
  link whose key binds the cluster, B's CL is a MASTER of A's cluster id,
  both are mounted read-only before the dial (a PFS mounted read-write is
  not registered as a remote element) with `sync_snapshot=0` so no verified
  pass writes a cut into the rows the compare reads, and the members are
  named H and L by raw `pfs_fsid`, the conversion from the utility's string
  checked against the cluster id the rows on each image hold: `elect` runs
  H, L, H, L through the debug build's `lease_elect` and reads H answered
  that another member leads, L elected at term 1 with H's grant and, inside
  `W` of it, at term 3 after one wait, and both records on the media;
- `down` hangs the pair up and reads three elections on B refused by rule 1,
  its record unchanged;
- `gap` raises H to K + 1 by two `lease_grant` steps and reads L elected at
  K + 2 in one round;
- `gone` holds L's election after its gather through `lease_elect_hold_ms`,
  unmounts L's CL in the hold, and reads the election ending `ENOENT`, the
  CL mounting again under a 30 s bound and L then elected at term 1;
- each control is a module built without the rule its cell reads (the
  tie-break reversed, the majority test removed, rule 3 on the election's
  replies removed, and for `gone` the election before its fix, which
  returned holding `hammer2_mntlk`), handed to both sides;
- `mount` remounts L's CL read-write and reads it elected at term 1 with H's
  element detached, a file written and fsynced as holder and H's remount
  refused `EROFS`, `nolink` reads B's remount refused `ENOTCONN` with the
  link hung up, and `restart` reads L elected, unmounted, H refused
  `ENOTCONN` because an unmounted PFS answers no lease request, and L's
  fresh read-write mount elected at term 3 after one wait, with controls
  removing the mount's election, the detach, the holder's quorum of one and
  the errno split;
- both `CL`s, mounted read-only before the dial, become replicas when the
  dial adds their rows, and `replica` reads L elected by its remount writing
  two files, H reading the first through L's element alone with L's digest,
  and, the link hung up, H's read of the second answering `ENOTCONN`, while
  `rodev` adds B's row and unmounts its `ROOT` before the dial, so B's `CL`
  mounted read-only is its device's first mount and a member's: a grant of
  term 1 there commits through the replica's own element, a change to the
  mount's root is refused `EROFS`, and the media carry the term, with
  controls removing the replica's skip, the check's pass over a skipped
  element, the replica flag's recompute at a row's add, the election's clear
  of it, the device's upgrade and the PFS sync's exemption;
- `join` and `joinpre` attach a third disk carrying a MASTER of `CL`, made
  on B before B's own `CL` and copied for A, and open it on L: `join` elects
  L by its remount, then reads the join refused with its line, `pfs-create`
  of the cluster id refused `EBUSY`, a second election, by a read-only
  remount and a read-write one, elected at term 3 after one wait on one
  local master, the holder writing and its own slot's one sync thread
  skipping its passes, while `joinpre` opens it before the dial, so its
  master joins before the rows, and reads L registering its peer at clindex
  2 among three masters and its remount refused `EBUSY` for more than one
  local master, with controls removing the join's refusal, the create's, and
  the election's count, alone and with the holder's skip of its own slot's
  pass;
- every lease cell then reads, on both guests, one `h2nod-CL` thread per
  `CL` (two on L in `joinpre`) and a skip line from a `CL` read-write, the
  holder, with controls removing the mount's start of that thread (`rodev`),
  the row's (`replica`) and route 3's skip (`mount`);
- `copy` turns the replica's snapshot pass on before L, elected, writes two
  files (after them until row 7's third part), waits for a verified pass and
  reads both names on the replica's own device, then with the link hung up
  reads L's third write left off it, the replica's passes finding no source,
  and its rows carrying its verified cut, with a control electing the
  replica's source by the collect over the other slot (`norepsrc`), and,
  since row 7's first part, both files on H's device right after the
  verified pass and before ROOT's sync, with the replica's commit line at
  error 0, which the module before that part fails, and since its second
  part that commit's `VERIFIED` credited by L at the tickets of the snapshot
  H verified, two or more for L's two `fsync`s, with every lease cell
  reading that no `VERIFIED` a member received went uncounted;
- its controls are `H2_LEASE_VSKEW=1` and `2`, which send H's term or cut
  one past what it verified, and the source with the send taken out
  (`ko-c.sh` in the data tree), which sends none;
- since the third part each of L's two `fsync`s returns 0 once credited, the
  third write's answers `ETIMEDOUT` with the link hung up at a
  `lease_ack_ms` of 3 s, inside L's own bound, which a hung link ends in the
  down state since row 8, its file on L's own device, and an `fsync` waiting
  when L's remount to read-only ends the term answers `EIO` before the
  bound, whose control is the source with the remount's wake taken out;
- since the hint, H's thread is signaled by L's two `fsync`s (two `lease:
  hint from` lines on H) and at most the two sent after the cut go unsent,
  whose control, `H2_LEASE_HINTOFF=1`, sets the debug build's
  `lease_hint_off` on L, so no hint is sent and the two `fsync`s wait for
  H's 5 s poll;
- `mount`, `restart`, `replica` and `join` set the debug build's
  `lease_ack_off` on L, since their subject is not the acknowledgment;
- `idle` turns the replica's snapshot pass on before L, elected, writes one
  file, waits for a verified pass, and then with L quiet and the link up
  reads three of H's idle polls: each idle stamp they announce must be
  refused, printing that the lease replica ran no live pass, the lease
  note's I2;
- its control, `H2_LEASE_LIVE=1`, sets the debug build's `sync_lease_live`
  before the window, and the polls run the live pass again;
- then an `fsync` of the unchanged file on L must return 0 at once, the
  replica holding that tree, whose control, `H2_LEASE_ACKIDLE=1`, skips that
  compare so the `fsync` waits out the bound;
- `ackidle` holds the replica's next verified pass 15 s before its level
  (`sync_level_hold_ms`), fsyncs a new file on L (T1) and, once that pass is
  held, the unchanged file again (T2), which must sleep in the
  acknowledgment wait, see the one credit after it land for T1's lower
  ticket, and return 0 by the idle compare read again after that credit well
  inside L's 30 s bound, whose controls are `H2_LEASE_ACKIDLE=1` and a
  module without the re-read handed in as `H2_WIRE_KO_A` and `H2_WIRE_KO_B`,
  each failing that check alone;
- under `H2_LEASE_FROZEN=1` it then writes a file on L, freezes both of L's
  mounts and hashes L's device before and after 15 s of H's polls, which
  must not change it, with at least one refusal line from the module for a
  frozen device, a snapshot ioctl on L's thawed `ROOT` refused busy at once
  while `CL` stays frozen on that device, and a verified pass on H after the
  thaw;
- `H2_LEASE_FROZEN=replica` freezes H's two mounts instead, so the refusal
  is the replica's own pass and the ioctl reads a read-only mount's freeze;
- `H2_LEASE_FROZEN=ctl` freezes H's sync threads across L's freeze, so no
  pass runs in the window;
- the control for both arms is the module from before the device gate,
  handed in as `H2_WIRE_KO_A` and `H2_WIRE_KO_B`, which fails the device,
  refusal and ioctl checks;
- `H2_LEASE_SNAPIOC=1` runs a snapshot ioctl on L's `ROOT` with nothing
  frozen, after L's remount and the server's snapshot for H's polls, which
  must return 0 with its snapshot listed and leave no kernel report, where
  1.0.151's module, handed in the same way, reads lockdep's cycle through
  `bulklk`, `s_umount` and `hammer2_mntlk`;
- `syncfs` has L's `syncfs(2)` return 0 within the bound beside four `fsync`
  writers with its file on H's device, answer `ETIMEDOUT` at a 3 s
  acknowledgment bound once the link is hung up, inside L's own, return 0 at
  once on a frozen `CL`, and let an unmount with a file to write finish
  without waiting, and its controls are modules with the wait, the
  active-superblock test and the frozen test each removed, each failing its
  own check, where a module whose read-only remount syncs through
  `sync_filesystem()` again fails the `copy` cell's term-ending remount;
- `full` (F1, the lease note's section 5) fills H's `ROOT` until H's device
  has `H2_LEASE_KEEP` MiB (128) above its reserve, has L's `fsync` of 1 MiB
  credited with H's figure, and runs one arm of `H2_LEASE_FULL`: `full` has
  L's 512 MiB write refused `ENOSPC` within H's room above half its reserve
  and its `fsync` return 0, `flushed` freezes H's threads and has a
  committed write charged against that room with no new `VERIFIED`, the
  second as large refused partway, `oldpeer` sends H's `VERIFIED` with no
  figure and admits all 512 MiB, `nolink` hangs the pair up after the credit
  and admits 256 MiB, more than H's room above half its reserve, inside L's
  bound, and `late` fills H after the credit, so 256 MiB is admitted on the
  older figure, its `fsync` answers `ETIMEDOUT`, H's pass verifies nothing
  and keeps its target, and both images check clean, `long` has L write 128
  MiB over a slowed link, longer to serve than one request may take, and its
  `fsync` answered 0 by a pass that asked in pieces, and `slowsnap` holds
  each snapshot L takes past the request's bound, so that a late one must
  answer H's next request and the `fsync` return 0;
- its controls are a module whose scan asks for the whole file and one that
  discards a late snapshot, for those two, the module before F1 for `full`,
  a module judging by H's absolute figure for `flushed` and one keeping the
  figure with the link dead for `nolink`, one whose write promoted near the
  reserve waits for a replica round again for `flushed`, where the write
  itself answers `ETIMEDOUT`, and one clearing a freed PFS from its root
  chain alone for `late`, where the unmount's next sync faults on a chain
  below that root still naming the PFS, each failing its arm's own check;
- `renew` (the renewal, section 8, row 8c's part a) has L elected by its
  remount, holds the link 30 s while H renews, and checks that L anchors at
  least ten of H's renewals as a member's, each within 3.75 s of the last,
  that H records as many serving answers on the link it granted on, and that
  renewals counted before the relay's hang-up are followed by none on either
  side;
- its controls are the module before the renewal on either side, which fails
  the anchor, count and hang-up checks with no renewal line, and the bound's
  check as well when the old module holds the term, and one without the
  holder's anchor write, which fails the anchor check alone;
- `renew` also reads the holder's bound once the link is hung up, one lapse
  line from its work 10 to 11 s after its newest anchor and no refusal on
  either side;
- `lapse` holds H's next renewal 13 s on a live link and reads L's one lapse
  line, its refusal of the held renewal and of each after it with no anchor
  moved, and H's record of the refusal, and with `H2_LEASE_LAPSE=grant`
  holds it 30 s from before L's election, so the grant's anchor is L's only
  one;
- its controls are a module whose bound has no work item, which fails the
  bound's check alone, the lapse found by the serve, one without the serve's
  test of the bound besides, which fails the bound's check and both refusal
  checks, and, in the grant mode, one that sets no anchor at the grant,
  which fails the grant's check and both refusal checks;
- after the renewal phases `lapse` reads L past its bound (row 8 of the
  lease note): one down line, a create, an open of the directory and a
  `syncfs` refused `EIO`, a `stat` that still answers, and from a process
  that opened the directory and mapped a file before the bound a
  `getdents64` refused `EIO`, a read of the untouched mapping killed by
  `SIGBUS` and a remount to read-only refused `EROFS`, the mount still
  read-write in `/proc/mounts`, whose control is a module that never enters
  the shutdown state, failing that check alone;
- `promote` (row 8's second increment) has L, elected, write a file that H's
  verified pass copies, then holds H's next pass 30 s after its first round
  (`sync_round_hold_ms`), which copies L's second file, unacknowledged at
  L's 1 s bound;
- L ends its term as the lease note's section 7 has it, the pair hung up,
  its device closed and opened again with `CL` read-only and both sides
  dialing again (before row 8's third increment a remount in place
  registered no element, so L would have renewed nothing; `demote` reads the
  registration retry that answers it), and answers each lease command with a
  zero record (`lease_rec_lost`, a replaced device, the one shape in which a
  replica leads with two masters), and H's remount, after the registration,
  to read-write must be elected at term 2, ask for the rollback once, end
  the held pass at its round, verify the rollback and leave no target, raise
  its transaction id once past the cut it last verified at and its root,
  then serve L's first file and not its second and create a file, an inode
  number its passes did not copy, its rows at term 2 held with that cut;
- `H2_LEASE_PROMOTE=long` holds the rollback 12 s, longer than L, and reads
  L's renewals during it and no down line;
- `H2_LEASE_PROMOTE=frozen` freezes H's `ROOT`, a sibling on `CL`'s device,
  before the remount, which must win term 2 and fail with `EBUSY` on the
  thread's refusal, the target kept, nothing raised, H read-only, its rows
  at term 2 with data term 1, not held, and the same cut, H's sync threads
  frozen before the thaw so no pass moves them;
- `H2_LEASE_PROMOTE=level` holds H's pass that copied the second file 30 s
  after it verified and deleted its target and before its level
  (`sync_level_hold_ms`), so H's election finds no target, asks no rollback
  and takes term 2 held inside the hold, and the held pass's level must be
  refused `ESTALE`, H serving both files and its rows at term 2 held at the
  cut recorded before the election;
- its control is a module whose level has no holder test, which must fail
  the raise's cut, the level's and the rows' checks;
- the default arm's controls are a module whose rollback answers at once,
  which must fail the rollback's check and the second file's, and one whose
  verified pass leaves the inode allocator where the mount set it, whose
  create must fail `EEXIST`;
- `demote` (row 8's third increment, rule 2) runs `promote`'s short arm to
  H's held pass, which copies L's second file, then has L write 100 files
  and a third file no pass copies and end its term by unmounting `CL` and
  mounting it read-only with `ROOT` and the link left up, so L's `CL` gets
  H's element only from the mount's registration retry, which must ask once
  and register once;
- H's remount to read-write is elected at term 2 with L answering a lost
  record, rolls its element back and writes a file of its own and its own
  third file;
- L, a replica whose record says held at data term 1, must print its
  demotion naming H's term, data term and cut, verify, and leave its `CL`
  equal to H's entry for entry and block for block on the media (read by
  `hammer2 -v show` on each image, since L's own mount reads H's element),
  the 100 files and the second file gone, the third file H's, L's rows at
  data term 2 and not held, H's at term 2 held at its cut;
- `H2_LEASE_DEMOTE=remount` ends L's term by a remount to read-only in
  place, and `H2_LEASE_DEMOTE=lost` sets H's `lease_rec_lost` before its
  election, so H answers L's ask with no record and L must refuse its pass
  and keep data term 1 held;
- `H2_LEASE_DEMOTE=cut` holds L's demotion pass after its first round and
  cuts L's power there, and L, booted and dialed again, must demote again at
  the same cut and end the same;
- `replica` also has L append to and sync eight files of the root for
  fifteen seconds while H, dropping its caches each round, reads the root
  and those files through L, and no read may fail, then L deletes a file and
  syncs nothing, and H must list its directory;
- then two readers of a file on H beside two lookups of its other name, all
  cold, while L writes it over in place, each block held `rload_hold_ms`
  before its load, and none may meet an error or a refused block, no block
  is asked of L a second time;
- its controls are a module that sends a changed block with the check code
  of its last flush, which the listing alone fails, one that keeps one
  handle for every version of a block, which those readers fail, and one
  that lets a block go while it waits for the inode's lock;
- `H2_LEASE_DEMOTE=small` has H, which read one of L's unverified files
  through the link before the term moved, find it gone once elected, then
  make files that take the inode numbers of files L lost: L must read each
  as H wrote it, a block L wrote after its last pass at an id below H's cut
  (`write_tid_next`) must be gone from both, and of the file handles it kept
  (`test/hammer2-fh.c -s` and `-o`), alone and with their directory's, only
  the surviving file's may open, and with the link ended one of a file L no
  longer has in memory is answered "try again" and not `ESTALE`;
- its controls are a module that does not compare birth times when it meets
  a number in memory, one that does not compare a handle's, one that keeps
  the pages of the term it lost, and one whose export answers `ESTALE` for a
  peer that is gone;
- `H2_LEASE_DEMOTE=full` leaves L's device 32 MiB above its reserve and has
  H write 256 MiB before the pass, so that no pass may verify or record a
  level until `ROOT`'s filler is removed and freed by two bulkfree scans;
- its controls are a module with rule 2 removed, which fails the demotion's
  and the media's checks, and one with the registration retry removed, which
  registers no element for L and fails from the retry's check on;
- `elcut` (row 9) elects L at term 1, verifies a file on H and ends L's term
  by a read-only remount, then sets L's `fail_lease_at` to
  `H2_LEASE_ELCUT=prepare|persist|grant` and remounts L read-write, so L's
  election holds at that phase;
- the harness cuts L's power, reads both images and `fsck_hammer2` on the
  host, refuses H's read-write remount with L down (fewer than a majority's
  records), boots L with its TLS key and dials, and L's read-write remount
  must be elected past every term the cut left on the media, with H's record
  not held;
- `H2_LEASE_ELCUT=alone` is the majority test's arm: L's election held after
  its gather (`lease_elect_hold_ms`) while the relay hangs the pair up, so
  its own grant is the only one and the remount must be refused "no majority
  granted the term" with term 2 persisted on L alone and its data term still
  1, and the module without that test, elected at one vote, is its control;
- `ackcut` (row 10, section 13's "A dies after commit acknowledgment")
  elects L at term 1, verifies a file on H, then has L write a second under
  a 10 s bound with an `fsync` that returns once H's `VERIFIED` is credited;
- H's own device is read at that return, L's guest is destroyed with no
  remount between, H's device is read again with L down, and both must name
  the file;
- H's read-write remount is then refused for want of a majority's records,
  and L, booted with its TLS key, must be elected at term 2 with both
  devices naming the file;
- its control is the module whose replica does not commit at its verdict,
  whose `fsync` still returns 0 while H's device names the file at neither
  reading;
- `mediaerr` (row 10, section 14's "local media failure") has L's `syncfs`
  of 100 files meet a failed cache flush (`fail_cache_flush` 1), so L's
  device is in error and never names them;
- L's next read must answer `EIO` with its term stopped by one line and H's
  renewals refused on the live link, and H's own device, read after its next
  pass or 120 s without one, must not name the files;
- L is then destroyed, booted and elected at term 2 as `ackcut`'s is, writes
  the same names with other bytes, and the two images must hold one tree;
- its controls are the module that serves a source's snapshot whatever its
  device committed, which puts the files on H's device, and the one whose
  device mark stops no term;
- `clientcut` (row 10, section 13's "client disappears during a
  transaction") freezes H's sync threads, has L write one file with an
  `fsync` that waits for H and one with none, and destroys L's guest before
  the `fsync` returns;
- L, booted and elected at term 2 as `ackcut`'s is, and H, its threads
  thawed, must end with images that hold one tree, the one L's cut image
  held;
- its control is `H2_LEASE_CLIENTCUT=held`, which leaves the threads frozen
  and the images different;
- `relink` (row 10, section 13's "transport reconnect during
  synchronization") has L elected with a bound of 30 s, holds H's pass after
  the round that copied a file L's `fsync` waits on, hangs the pair up
  inside the hold and dials both ends again over TLS;
- the held pass must end unverified, the next one find its target standing
  and verify, and L's `fsync` return 0 in term 1;
- its control is `H2_LEASE_RELINK=late`, the bound at 10 s and the dial 15 s
  after the hang-up, whose term lapses under the `fsync`;
- `H2_LEASE_RELINK=replay` and `=flip` end that link by one TLS record the
  relay repeats or alters, which the end that reads it must count as a
  record it could not decrypt;
- `rootattr` (section 6's idle compare) freezes H's sync threads, changes
  the mode of CL's own root on L and calls `syncfs`, which must time out at
  a 3 s bound and not answer 0, since H's device still names the old mode,
  and with the threads thawed a second change must be on H's device when its
  `syncfs` returns;
- its control is a module whose compare reads the root's blockset alone;
- `quiet` (section 6's hint) has L write a file with no `fsync`, waits for
  L's 30 s sync and H's pass to carry it, and calls `syncfs` with nothing to
  write, then unmounts CL on L, mounts it read-write again and calls it once
  more;
- both must return 0, and on its control, a module whose hinted pass takes
  the idle test, both time out;
- `healthy` (row 10, section 13's healthy cell with two masters) has L,
  elected at term 1, write 100 files with an `fsync` each and a `syncfs`,
  and remounts it read-only, which must release its term at the cut H
  verified;
- H must be elected at term 2 with no promise waited for, L's demotion pass
  must act on nothing below the root, and H writes 100 files in its turn and
  hands the term back the same way, so L's image ends with a released
  record;
- `H2_LEASE_HEALTHY=behind` freezes H's threads and has L write once more
  with no sync, and L's remount must then end the term held and H's election
  be refused `EROFS`;
- `H2_LEASE_HEALTHY=overtake` elects L again after its release and stops it
  with term 2 its own and H not asked yet (`fail_lease_at`), sends L's
  question and has H try an election of its own inside that stop, refused
  since L leads, and reads H's record at term 1 after each and L's election
  at term 2 with two votes, its control a module that raises H to the full
  term;
- `H2_LEASE_HEALTHY=shared` has L read and hold open files that H, once it
  holds the term, appends to, truncates, rewrites, renames and deletes, one
  of them mapped, and reads that mapping alone, ahead of any call that names
  the file, after a walk over the mapped files whose first read is made to
  fail (`mapped_fail`), which must reach the second all the same;
- L must read them as H left them while a replica, take the term again and
  append at H's length, and H read the same in its turn, with the deleted
  file's descriptor `ESTALE` and a name L had open before its row made it a
  member read as the file H put there, while two readers list H's root over
  and over and are never refused as it takes the term, H held 12 s between
  reading its root again and that root's lock;
- its controls are a module whose pass leaves the names and pages in memory,
  one that leaves the names in use at a row's add without their flag, one
  that detaches the source before the election's commit, and one whose
  reread of the root keeps its XOP's place while it waits for the lock,
  which does not return;
- the others are a module that never releases, one whose voter keeps its
  promise to a released holder, and one that releases without comparing the
  trees, which fails `behind`;
- `outage` (row 10, section 13's "all but one master disappear") has L write
  files with an `fsync` each while H's guest is destroyed, reads every file
  answered 0 on H's cut image and the first failure `EIO` at L's bound,
  refuses H alone a read-write remount, and has L elected again by its level
  with the unacknowledged file kept and carried to H,
  `H2_LEASE_OUTAGE=ackoff`, whose `fsync`s wait for nobody, being the
  control;
- `stale` (row 10, C5) has a process on L write an open file across the
  hang-up and the bound, waits for the 30 s sync to put its last size on L's
  device after the term is down, elects H, and reads L's demotion pass leave
  the file as H has it, its control the module without rule 2;
- `wait` (part c of the lease's time) runs `renew`'s 30 s, then L's remount
  read-only, which ends its term, and read-write: H refuses term 2 once,
  promised by its newest renewal, and its serve that grants term 3 begins at
  least `W` after that renewal on H's own clock, while L's remount waits
  once and is elected at term 3;
- `H2_LEASE_WAIT=open` hangs the pair up after L's read-only remount, closes
  and opens H's device and redials, so the refusal names H's device's setup
  and the grant comes at least `W` after the setup's line;
- its controls are a module whose `W` is 0, which fails the remount's, the
  refusal's, the grant's age and the media's checks, and in the open arm one
  whose setup records no term, which fails those and the setup's term;
- `elect`, `restart` and `join` ask for a second term inside `W` of H's
  grant or renewal, so each waits once and takes term 3;
- `prune` (N8d) elects L by its remount and writes one file, which H's
  unpruned pass verifies, commits and has credited, then sets `sync_prune`
  on H with `sync_prune_k` 48 and `sync_walks` 0, has L write 100 small
  files, whose pass on H then verifies unnarrowed and so adopts a generation
  (a replica's source is remote, so with `sync_walks` 1 a round after one
  that acted on 64 keys or fewer is narrowed, and a narrowed verification
  adopts none: the 100-file pass acted on 302 keys, then 1, then verified
  narrowed), sets L's bound at 10 s, and H's pruned pass must be credited
  (step 7b): it commits L's second write to H's device and acknowledges it,
  keeping no target, L's `fsync` returns 0 inside the bound, and the level
  cut H recorded precedes the first credited line;
- then L's remount to read-only and back elects it at term 3, H's first
  verified pass in that term must be unpruned and credited, and the pass
  after it pruned and credited again, a run in which no pass on H prunes
  being could-not-run, with controls whose replica credits nothing after a
  pruned verification, keeps its target, or prunes in a new term;
- `pruneraise` (step 7b) runs `prune`'s first half, then holds H's next
  pruned pass 60 s before its verdict (`sync_verdict_hold_ms`) while L's
  remount elects it at term 3, a run in which the hold ended before that
  election returned being could-not-run: the held pass must record no level
  (`ESTALE`), acknowledge nothing and keep its target, and H's next verified
  pass, the new term's first, be unpruned and credited, with a control whose
  level record ignores the term, which fails the first check alone;
- `H2_LEASE_PRUNE=default` runs either cell with H's `sync_prune` and
  `sync_walks` as loaded, 0 and 1, and `prune` then also checks that H
  prunes, a lease replica pruning whatever `sync_prune` reads (step 7b),
  with a control on a module from before that, where H never prunes;
- and a guest that stops answering ends any run of this script at exit 1
  when the log copied from it holds a fault's report, where it was
  could-not-read before and still is when no such report was copied;
- under `H2_WIRE_LINKDEV=1` the slave's row and dial go through a second
  volume attached as `vdc`, its `ROOT` mounted beside the slave's own, so
  the link is that volume's and the element's local device is `vdb`, the one
  shape in which the slave's own device leaves with the link up, since the
  unmount helper ends a device's connection before it scans the PFSes: A's
  span table is counted against `vdc`'s `pfs-list` and holds no SLAVE `CL`,
  its zero counted by the `+RXSPAN` line's label, which upstream's print
  puts in its first call where no concurrent print can split it from the
  line (the cluster id and type, in later calls, are read only where 1 is
  expected, which a split can only fail), and the unmount of the slave's
  `ROOT` and `CL` must detach the element once, by the unmount's own detach
  in `hammer2_pfsfree_scan()`, with the link's two message threads still
  running, before `vdc`'s unmount ends the link;
- under `H2_WIRE_SEEKTIME=1` the master side writes a 1 GiB file with every
  block written and the slave side asks SEEK_HOLE at 0 on it three times
  through the remote element, each answer checked against the size and the
  median printed, the reading `hammer2_seek_scanall()`'s `DEFER` was written
  against;
- under `H2_WIRE_STALE=1`, which runs the pass as `H2_WIRE_PASS=1` does,
  after the pass the slave's `ROOT` and `CL` unmount, ending the link and
  detaching the element once by the connection's end, its `ROOT` mounts
  again read-only, the master's message threads must reach 0 under a bound
  before both sides dial again by their rows, and the slave must register
  the master's root a second time before it mounts its `CL` read-only;
- the master then rewrites the first 64 KiB of the 512 KiB file in place and
  the slave's pass must refuse its read-only device, so what the slave holds
  is the stale local element: the two images must differ by exactly two
  fingerprint lines, both data, at one inode and key, `fiemap` of that file
  on the slave must report at least two extents with exactly one
  `unknown_loc`, at logical 0, `fiemap` of a file the master left alone must
  report none, and the slave's digests must equal the master's with the
  rewritten file's new sum, which must differ from its old one;
- a pass that ran leaves no `unknown_loc`, a match on nothing marks the
  untouched file unknown too, and a rewrite that never landed fails the
  digest and the diff, which are the fake passes the mode guards;
- under `H2_WIRE_RETYPE=1`, which runs the pass as `H2_WIRE_PASS=1` does,
  the relay's `--retype-scan 1` records the msgid of a `scanall` request
  from the slave and turns the first directory entry the master feeds in
  answer into a data block, type 4 to type 3, and signs the frame again, so
  the CRCs pass and only the slave's shape check can refuse it: the trace
  must hold one `retype` line, the slave's log one feed refused as not a
  proxy, from `scanall`, at least one scan ended `ENOTCONN` and no protocol
  error ending the link, the first pass must end unverified once with one
  error, and the five files written after it must still reach the slave's
  media, both images equal by fingerprint and clean by `fsck_hammer2`;
- a refusal the relay never caused, a pass that verified over the retyped
  entry, and a slave the later pass left behind each fail one of those;
- under `H2_WIRE_PRUNE=1`, which runs the pass as `H2_WIRE_PASS=1` does, A's
  fill gains a 5000-file bulk and the slave's `sync_prune` is set before any
  pass, with `sync_prune_k` 1 where the module has it, so every pass that
  prunes to its verdict is audited and verifies whole: the first pass is
  unpruned with no generation, the slave waits for its idle stamp before the
  more set is written, and the more pass must prune below the candidate the
  master sent, the master feeding range records and the slave skipping every
  one, with at least one audit clean and none void, unread or missed;
- `veto` arms the master's queue leg so the slave reads the remote veto,
  `forged` (a slave module asking above the generation it holds) must be
  refused and scanned whole, `oldmaster` and `oldslave` pair a module from
  before the candidate with this one and must not prune, and
  `H2_WIRE_RETYPE=2` turns the first range record into a data block, which
  the slave refuses, ending that call and not the link;
- under `H2_WIRE_CUT=disconnect` with `H2_WIRE_CUT_AT=K` the relay's
  `--cut-on-scan K` arms on the master's first reply to the slave's
  `SNAPSHOT`, numbers the slave's `scanall` calls from 0, holds each feed of
  a call from the Kth on one frame behind, and at the close of the first
  such call with 2 to 15 feeds discards the held feed and the close and ends
  both connections, a call that reaches 16 feeds or closes with fewer than 2
  being released and passed over, since the slave asks for more only on
  taking the sixteenth and a lone feed is the frame carrying the reply's
  CREATE: the slave dials with its `ROOT` read-only, so its pass refuses
  until the link's readings are taken, and the run then remounts it
  read-write, at least one refusal and no snapshot read before that remount,
  since the pass's first scan otherwise begins 2.5 to 4 s after the element
  registers and the cut raced the readings and the mount of `CL`;
- the trace must hold one `cut` line at call K or later and one
  `disconnect`, with calls traced after it, which under `disconnect` are the
  resumed pass's on the pair the dials make again and bound nothing in the
  cut pass, the slave's log the pass's snapshot read before the cut with no
  verdict between them, the element detached once by `span deleted`, a
  `scanall` ended `ENOTCONN`, the pass unverified once with its target taken
  and not deleted, at least one `noquorum` pass in a gap of at least 6 s,
  and no `HM2` line on either side;
- the master then dials first and deletes the link's snapshot at that dial
  and not before, the slave dials and registers the master's root a second
  time, the first pass after the dial must verify on the target the cut pass
  took, taking none, and five more files must reach the slave, both images
  equal by fingerprint, clean by `fsck_hammer2` and holding no snapshot of
  the pass;
- `H2_WIRE_CUT=control` is the same cut with both dials withheld, and the
  slave must stay short of the master by its file entries with its target
  still on its media, the master deleting the link's snapshot only at its
  unmount;
- K comes from a run with the cut armed past every call,
  `H2_WIRE_CUT_AT=1000000` alone, which runs `H2_WIRE_PASS=1`'s pass and
  traces each call's feed count, as the midpoint of the first pass's calls,
  and the bound above the cut is that run's count of the first pass's calls
  beside the cut's call and the control's slave short of the master;
- and the slave's lockdep lists its proxies in a class family of their own
  at their levels on the peer, an inode at 1 or 2, a dirent at 2 or 3 and
  data at 3, any other level or a kernel without lockdep failing the check,
  since a proxy left at the roots' level read as the super-root taken under
  a file and closed a false cycle with the mount's order.

- `H2_WIRE_CUT=slave` and `=master` cut a guest's power inside the pass
  instead, P7's `crash_recovery` on two hosts: the master's `CL` takes 5000
  more files in a directory `bulk`, and once the slave has printed
  `H2_WIRE_CUT_DEPTH` (default 1000, 1 to 4999) `update inode` lines after
  the pass's snapshot read, with no verdict at the arm or the cut, the host
  destroys the slave's guest or the master's;
- the cut image is read on the host while the guest is down, `fsck_hammer2`
  clean, a slave's holding the target the pass took;
- the survivor's keepalive must end the link, the master after a slave cut
  detaching nothing and keeping the link's snapshot, the slave after a
  master cut detaching by the span's deletion, its pass unverified once and
  every request after the link's end refused in under 400 ms;
- the relay is started again on the same port with a second trace, the cut
  guest boots, loads the module on what the cut left, and is read with its
  `copyinfo[]` row, the master with `hammer2_debug` 0x8000 read back,
  deleting a stale source once per copy the cut image held and printing no
  link's deletion, since its module has no link;
- both dial, the master first, a slave cut's recreated thread keeping its
  target and taking none, the master deleting the link's snapshot at its
  redial;
- the first pass after the dial must verify, or read `newer` and the next
  pass verify, every key kept by tid printed under 0x8000 and counted;
- then five files written on the master must reach the slave, and both
  images be clean, equal by fingerprint over 5310 file entries, with every
  digest equal warm and cold and no snapshot of the pass left.

`H2_WIRE_CUT=loss`, `dup`, `reorder`, `trail` and `late` fault the reply
path at the same call the disconnect cuts, the last feed of the first
`scanall` call from the Kth with 2 to 15 feeds: `loss` drops it, `dup` sends
it twice, `reorder` sends it after the call's close, `trail` sends it, the
close and a copy of it in one write, and `late` sends both as they came and
delivers a copy of the feed as the first frame of the slave's next `scanall`
call, its msgid rewritten to that call's and the frame signed again, the
trace naming whether the copy's key falls in that call's range.

- The slave must end the link at the fault with the one line its check
  prints, `closed a reply short` for `loss` and `reorder`, `out of sequence`
  for `dup`, `another call's feed` for `late`, and `after its reply closed`
  or nothing for `trail`, whose copy may land after the call's state is
  gone;
- the harness waits 10 s for the slave's own end, 60 s under `late`, and
  failing it has the relay hang the pair up;
- then the common lines of the disconnect hold and both dial, except that
  under `trail`, whose copy can end the link between calls with none in
  flight, the pass's own `ENOTCONN` stands for a call's, and a copy that
  does nothing leaves the pass running through the wait, where a pass that
  verifies deletes the master's source itself, so the link's deletion at the
  master's dial and the resumed verdict are then predicted absent.

The placement is read from the slave's own `HM2` line, or with none from the
relay's gap to the next call, since a host-side mark lands after the verify
rescans.

- `H2_WIRE_SEQ=control` builds the slave with `HAMMER2_NOCLIENTSEQ`, which
  compiles out the tag, index and closing-count checks, under `loss`, `dup`
  or `late`: the fault must be taken with the link left up to the slave's
  unmount and nothing dialing, `loss` and `late` with no `HM2` line and
  `dup` with one refusal as not a proxy, and the fingerprint lines only on
  the master and only on the slave are printed, since a taken fault leaves
  the slave unequal under a verified pass;
- `late`'s count is predicted from the copy's key, its range and the new
  call's first key or feed count, and a run whose copy reached no call is
  void.

- `H2_REPEAT=n` runs a cell n times on guests destroyed and booted for each
  run, since KASAN reports once per boot, and tallies `trail`'s outcomes;
- under `trail` with `H2_WIRE_CLOSEWAIT=1` the slave's module is built with
  `HAMMER2_CLOSEWAIT`, which holds its writer 20 ms before each of its HM2
  `DELETE`s, so the copy is read while kern_dmsg still holds its state and
  the outcome must be the closed-call line, with the hold's own line read so
  a module built without the hold fails, and under
  `H2_WIRE_CLOSEWAIT=control` the slave loads `H2_WIRE_KO_B`, built with the
  hold and with `hammer2_rcall_reply()`'s closed-call test removed, and the
  copy must fault the slave in that function, the slave then forced down
  unread and the run's status that check's alone;
- `H2_WIRE_CUT=withdraw` has the relay pass the cut call's feed and close
  and then send the slave a `LNK_SPAN` `DELETE` for the master's `CL` span
  with the link left up, which no kernel sends and a daemon relaying spans
  does when a span's source goes, dropping the slave's answer, and the slave
  must detach the element by the span's deletion, read on the slave before
  the relay hangs the pair up with no line ending the link and its pings
  answered after the withdrawal, then read as `trail`'s silent copy is, the
  gap's passes finding no quorum;
- a run whose boot already holds a KASAN report cannot run.

- The remaining modes are the negative controls of stage 2's own mechanisms,
  one per run: under `H2_WIRE_WINDOW=1` the master's module is built with
  `HAMMER2_NOWINDOW`, whose server sends a readdir's chains with no
  continuation, and the slave's first listing of the 300-entry directory
  must end the link at the seventeenth feed by its own line, the readdir
  ending `ENOTCONN`, while under `H2_WIRE_WINDOW=control` the slave's module
  is built with `HAMMER2_NOCLIENTWINDOW` as well and must take those feeds,
  say so once and list the directory whole;
- under `H2_WIRE_ROGATE=control` the slave's module is built with
  `HAMMER2_NOROGATE`, its `CL` remounts read-write beside the remote master
  and a `chmod` of `small.txt` must land on the slave's inode on its own
  media and not on the master's, a `chmod` because a create is refused
  `ENOSPC` first, the reserve check counting the masters' free space and the
  connection device reporting none;
- under `H2_WIRE_PASSREFUSE=control` the slave's module is built with
  `HAMMER2_NOPASSREFUSE` and loaded with `sync_snapshot=0`, and the live
  pass must write the master's files onto the slave's device opened
  read-only with no refusal line, the slave's image then holding the
  master's file entries by fingerprint;
- under `H2_WIRE_SNAPROUTE=control` the slave's module is built with
  `HAMMER2_NOSNAPROUTE` under the pass, the pass's snapshot of the remote
  master falls through to the local snapshot and must be refused
  `EOPNOTSUPP` before its body on every attempt with the slave copying
  nothing, the body having faulted under KASAN before that refusal existed;
- under `H2_WIRE_SNAPDEL=1` the master holds `ZZ.decoy-snap`, an unmounted
  snapshot `hammer2 snapshot` made that the link never took, and the relay
  names it in the first `SNAPDEL`;
- since stage 5.5 the master reads no name in a `SNAPDEL`, so it must delete
  the link's own snapshot, found by cluster id, print no not-ours line and
  keep the decoy on its image, while `H2_WIRE_SNAPDEL=control` takes a
  scratch module in `H2_WIRE_KO_A` whose `SNAPDEL` deletes by the peer's
  name, which must delete the decoy, and is COULD-NOT-RUN without one;
- under `H2_WIRE_SNAPROOT=1` the relay (`--rename-snaproot`) gives the root
  the master first feeds in answer to a `SNAPSHOT` the filename
  `ZZ.h2sync-peer` for `CL.h2sync-peer`, the same length, with the block's
  check set to none so that check cannot refuse it first, and the slave must
  refuse that root by its name with its line, its snapshot failing `EINVAL`,
  and verify on a later pass;
- under `H2_WIRE_SRCGATE=1` the master's image is made with `ZZ.h2sync-src`
  and `ZZ.h2sync-peer` beside `ROOT` by `newfs_hammer2`, since `pfs-create`
  refuses both suffixes, and before any link the master asks for each with
  `mount -w` and then read-only: all four must be refused with the master's
  line each, read from `/proc/mounts`, and the master's image must name both
  PFSs and hold no file written there, while under `H2_WIRE_SRCGATE=control`
  the master's module is built with `HAMMER2_NOSRCGATE` and each PFS must
  mount both ways and hold the file written there;
- under `H2_WIRE_ADMIT=1` the slave's `.none` marker is removed before its
  dial and `h2service` must refuse the row, the dial made with the marker
  back then proceeding as a plain run, while under `H2_WIRE_ADMIT=control`
  `h2service` is built with `H2SERVICE_NOADMIT` and must dial with no marker
  and no key, the slave then registering the master;
- under `H2_WIRE_CONNWAIT=1` the slave's module is built with
  `HAMMER2_CONNWAIT`, which holds its reconnect a second after its reader
  starts so the master's `LNK_CONN`, queued at the relay since the master
  dialed, is read in the hold, and the slave must still read `PROTO_2`, the
  master read the slave's, and the run pass as a plain one, the slave's
  first HM2 frame having reached the master ahead of the slave's own
  `LNK_CONN` and ended the link until the element's work items waited for
  it, while under `H2_WIRE_CONNWAIT=control` `HAMMER2_NOCONNFIX` installs
  the callback where upstream does, after the hold, and the slave must
  answer the `LNK_CONN` with no callback, never read `PROTO_2`, close the
  master's spans and register nothing;
- each reads the slave's hold line, so a module built without the hold
  passes neither.

A control reading an image needs `hammer2` and `fsck_hammer2` on the host as
the pass does.

A guest whose lockdep an earlier report turned off is refused as
COULD-NOT-RUN, since a run on that boot reads no report with nothing
checking, and a lockdep table that fills during the run fails the warning
check for the same reason, as does a kernel log stream that no longer
carries a line written after the unload, which is when the warnings are
counted.

The run's header and its kept `.out` name the source revision and the
module's sha256, and the `.out` names the `hammer2` utility each guest read
its media with.

Each guest's kernel log is streamed to a file from the module's load, since
a pass over the wire prints faster than the ring holds, and a lockdep table
that fills is counted apart from the kernel warnings and named beside them,
being the guest kernel's size and not a report on the subject.

- Under `H2_WIRE_PASS=1` B's log must say that it was not copied from this
  master until a pass has verified and never after, or never at all with
  `H2_WIRE_MARK=0`, for a master whose build sends no mark;
- and each of B's snapshot passes is read from its begin line to its end
  line in B's kernel log as `cluster-sync.sh`'s tree arm reads a change: the
  run fails on a log with no bracketed pass, on a narrowed round that scans
  fewer keys than it names, on a verified pass whose scans from key 0 are
  not its rounds less the narrowed ones, on a pass ending detached with the
  link left up, and, in full and cut runs, on a `more` pass (the last
  verified pass that acted) whose second round is not narrowed;
- with the relay tracing calls, the scanall calls and the chains they fed
  are printed per pass, from a snapshot line to B's `SNAPDEL` of it, so the
  idle stamp passes after a verdict, whose number varies with timing, fall
  outside.

- Every pass arm but the cut and snapshot-route ones also reads the
  replica's level, the lease note's 3.2.2: as many `syncsnap: level` lines
  in B's log as verified passes, the last with error 0, and on the media,
  through `script/h2-voldata.py`, B's rows for the cluster carrying that
  line's cut and A's carrying none;
- its controls are a module without the record, which prints no level line,
  and under `H2_WIRE_RETYPE=1` a module that writes the level whatever the
  pass's verdict, handed in as `H2_WIRE_KO_B`, which prints one line more
  than there are verified passes.

`H2_WIRE_WALKS=0` beside `H2_WIRE_PASS=1` sets B's `sync_walks` to 0, the
carried pass the levers are read against, and the run then fails on any
stamp alone, resumed scan or narrowed round in place of the two lever
checks.

Every run reads both legs of the link from the relay's trace, each side's
`LNK_PING` to the other's reply on the same msgid in the microsecond `us=`
field the relay appends to its `deliver` lines, sums the two medians as the
round trip, and fails on either median under ten microseconds.

Each side's module is read with `nm -u` against the tree's `CONFIG_KASAN`,
so a sanitizer run whose module has no `__asan` import fails, and
`H2_WIRE_KO_A` or `H2_WIRE_KO_B` loads a prebuilt module on that side, named
by sha256 in the header as given. The relay's trace is a record of what it
did and not a replay, since two live kernels do not send the same frames
twice.

The fake pass it guards is a relay that pairs nothing, which leaves both
tables empty and fails the span count, and for the read side a slave that
answers its own reads, which the refused lone mount rules out.

`H2_WIRE_TLS=1` runs the link over kernel TLS with a pre-shared key through
`h2loop --raw 1`, which copies bytes it cannot read: one identity and one
32-byte payload made on the host per run reach each guest's keyring over
ssh's stdin and no file, A dials as the server admitting its own key's
serial and B as the client, each guest's TLS dial is first refused with only
a `.none` marker present, and the run then requires on each guest the link
handed to the message threads after a handshake its `tlshd` completed,
`TlsCurrTxSw` and `TlsCurrRxSw` at 1, and a capture of its end of the
relay's port holding TLS application records and no dmsg header in its
packets' bytes (read through `tcpdump -x`, since each packet's record header
in the file holds its capture time, and a packet taken at .018482 s writes
the header's four bytes there), with the relay's own count of headers in the
bytes it copied 0 both ways.

- `H2_WIRE_RAW=1` is its control, a plaintext link through the same raw
  relay, whose captures and count must hold the header;
- `H2_WIRE_TLS_WRONG=1` gives B the same identity with another payload, and
  each side must refuse the link with its line, hand nothing in and register
  no element.

Under the raw relay the frame controls and `H2_WIRE_CUT_AT` are refused
before the build, the keepalive's round trip, read from frame stamps, is not
read, and `H2_WIRE_PASS=1` runs as on the frame relay. The refusal the TLS
checks count is the intake's own `cluster link refused:` line, so a refused
span or snapshot during the pass is not read as a refused link.

A power cut is refused beside the raw relay, and the guest's restart would
dial in plaintext, a `DEFER` in the script. | both guests, a kernel tree at
`KDIR` matching the kernel both run, `newfs_hammer2` here and `hammer2` on
the guests; under `H2_WIRE_TLS=1` a `-tls` kernel on both, `tlshd`
supervised by s6 with `[debug] loglevel` 1 or more, `nvme-keyring`, `keyctl`
and `tcpdump`

## `cluster-three.sh`

The lease over three masters on three guests, `artix-s6-h2e`, `-h2f` and
`-h2g`, a link and a pre-shared key per pair, each link through a relay of
its own on the host. The guest side is `cluster-wire.sh`'s scripts, read out
of that file.

- One run elects the first holder by three votes;
- cuts it from the member at the higher cut and reads that member's gather
  refused twice with no term moved, while the holder, renewed by one member
  of two, keeps its term and answers its `fsync`s;
- stops the other member's link under writes, which wait for one
  acknowledgment;
- hands the term over by remounting, and reads the third member drop a
  source that holds nothing and find the new one;
- compares the three `CL`s entry for entry;
- and fills the third member to 64 MiB above its reserve, under which a 256
  MiB file is still taken.

`H2_THREE_KO` names a prebuilt `HAMMER2_LOCKDEBUG` module for all three
guests, which is how a control runs.

Five controls each take one rule out and must fail its check: the gather
without the would-grant question (the refused election moves the term), any
member taken as the source (a pass reads a member that holds nothing), every
member's acknowledgment waited for (the `fsync` under a silent member), the
lowest free figure of all instead of the majority's (the 256 MiB file), and
the snapshot reply without the term its source held
(`three-handover-nohterm`, which with `three-lost-nolevel` below is never
dropped).

`H2_THREE` picks another cell. `lost`: the holder loses power with writes
one member holds and then with one no member does; the member without them
is refused and the other elected; the old holder rejoins, and its source
loses power in the middle of its repair.

`minority`: the holder is cut from both others, answers `EIO` at its bound
and is refused a term, while they elect and write; its unacknowledged write
is gone once it is back. `suspend`: the holder's guest is suspended to
memory while the others elect and write, and its first read and create on
waking must answer `EIO`; the guest's libvirt definition needs
`<suspend-to-mem enabled='yes'/>`.

`quorum`: both others lose power, the holder's `fsync`s stop being answered,
and one returns on an image taken before the writes, votes, and is
overwritten.

`missed`: the holder writes a block no member copies, the next holder writes
the same block at the same transaction id with other bytes, and the first
comes back a term after that one gave way: its demotion pass compares
contents, since the ids are equal.

`vote`: a candidate is held between its gather and its request while the old
holder is elected again and has an `fsync` acknowledged by the third member;
both refuse the request, whose record is older than theirs. `slave`: the
third guest holds a SLAVE, which copies each holder through a handover, lets
go of one whose term lapsed while its own link to it stayed up, and finds
the next.

- `prepare`, `persist` and `grant`: the holder lets its term go, asks for
  the next and loses power at that phase of its own election
  (`fail_lease_at`);
- the other two elect one of themselves, whose first `fsync` must return 0,
  and the candidate, booted, is refused and copies them;
- no member's log may hold a sync of its own element that failed for want of
  a source.

`client`: the holder loses power while an `fsync` waits, both others frozen;
booted, it leads by its record and both take the file. `stale`: a member
reads such a file through the link and keeps it open, the holder's power is
cut, and the member, elected without ever having copied it, must answer
`ENOENT` by its name and `ESTALE` by the descriptor.

`member`: a member leaves and comes back in the order `doc/USER_GUIDE.md`
gives.

- The holder deletes its row with the link up, which changes nothing in the
  term;
- it unmounts with both peers silent;
- no term is granted while the other two count differently, and one is once
  both rows are gone;
- the last row's delete answers `EBUSY`;
- a member with another `remote_timeout_ms` grants no term;
- it returns with a row on every device and is elected.

Two rows more on its own device then raise what its term rests on, so an
`fsync` one member holds is not answered and one that two hold is, and a
snapshot of its tree, a cluster id of its own, is mounted read-write with no
term asked for. `leave`: a member held inside the pass that copies the
holder's last file turns its rows into no master's.

- It reads its own copy, is elected alone, rolls the unfinished pass back,
  writes and waits for nobody, and is refused a MASTER row;
- the two that stay hand the lease over and take no vote and no byte from
  it, and the one that holds it is refused the same step while it writes.

One of those two is then replaced: its PFS and row are made anew, blank,
under the row the other keeps for it, and it gives its vote and copies the
holder, mounted before its row and over the link that stood, a new dial
coming last, and 12 s after it the holder still writes with that member
alone.

The PFS of the member that left is then deleted, a blank one refused until
the old rows are deleted too, and as a new member it copies the holder. It
leaves once more with its cluster unmounted, mounts and reads its own copy,
and is replaced by a blank member in the same term, which must outlive 25 s
of the third member's silence.

`replace`: one member leaves, and of the two that stay it is the holder
whose cluster is deleted and made anew, blank, and dialed.

The other, a replica that has every acknowledged file, stays read-only for
20 s beside it whose own pass is held so that it has nothing to give, and
must take it for no source, so that a read answers `ENOTCONN` and never that
a file is absent, is elected by its vote and gives it the files.

`midpass`: the holder loses power with both others held inside the pass that
copies its last file, and the one elected rolls its tree back to the last
verified one before it serves a read. `two`: a second cluster `CM` of the
same three hosts, each link's key bound to both cluster ids.

- One host holds both and writes both at once for 30 s, three times the
  bound;
- `CM` is then handed to the host whose copy of it has the lower cut, which
  the member that let go must say is level, and each of the two writes its
  own for 30 s, a replica of the other's;
- then the link between the two is stopped and each writes 30 s more,
  answered by the third member.

Every `fsync` must return 0, none in 5 s or more, no term may lapse, the
third member must ask the new holder of `CM` for its tree under 1.5 s after
it lets the old one go, and both trees are compared over the three images.

While both write, the sync threads of both are frozen and thawed together,
and each first pass is held 3 s at its request for the other's snapshot
(`snapreq_hold_ms`), so the two ask at once in every run; left alone their
passes take turns.

- It has four controls: a pass that keeps the mount lock while it asks,
  under which both requests wait out their 10 s bound;
- a link that renews the first cluster it finds alone, under which the
  holder of both loses one;
- a sync thread that tries the mount lock once, under which an `fsync` waits
  out a poll;
- and a release that calls no member level, under which `CM` cannot be
  handed over.

`many`: `H2_MEMBERS` masters, 3 to 8, every one linked to every other. Of n
a holder needs n / 2 others, so from four up it needs two or more, which no
cell of three can read.

- With the sync threads of all but one fewer than it needs frozen, its
  `fsync` must stay pending, and return 0 when one more runs;
- with the links between two halves stopped, the holder on the smaller side
  answers `EIO` at its bound and the larger side elects, and of an even
  count neither half may;
- as many guests as a majority can spare lose their power at once and the
  `fsync`s are still answered;
- one member more, and they answer `EIO` until it is back.

It has two controls: a tree acknowledged by one member whatever a majority
takes, and a bound kept by one member's renewal.

- Their controls: no compare of records in the election (`lost`, as
  `three-lost-nolevel`, and `quorum`), no first pass in a term (`lost`), an
  election that needs no majority (`minority`), the lease timed in
  `jiffies`, which stop in a suspend (`suspend`), an equal transaction id
  trusted (`missed`), a vote given whatever the voter's own record says
  (`vote`), a vote given to a candidate that counts another number of
  members, rows added in a term that raise nothing, and a vote given
  whatever the candidate's bound (`member`, each), a member that left still
  answering its peers, a holder that may leave as it writes, a silent member
  that keeps its place in the term, and a leave that moves nothing of an
  unmounted cluster (`leave`, each), a replica of two that reads from a
  member its own record leads, and one that copies such a member as well
  (`replace`, each), an election that rolls nothing back (`midpass`),
  `H2_THREE_CONTROL` for `quorum`, a SLAVE that never asks its idle source,
  a member that answers no SLAVE, a candidate that records itself holder
  before it asks (`persist`), `H2_THREE_CONTROL` again for `client` (the
  others stay frozen), and a promotion that reads nothing again (`stale`)
  `H2_THREE=nobody` leaves one member with rows that name a term nobody won,
  above a holder that never lapsed, and reads that it follows that holder
  again, copies what it missed and is elected later;
- it sets the bound to 30 s on all three so that the moment between two
  promises can be hit.

## `ccms-lockdep.sh`

Builds the module with `HAMMER2_CCMS_LOCKTEST=1`, whose load starts two
kernel threads taking the carried CCMS lock shared, exclusive, upgraded,
downgraded and nonblock, runs them on the guest and reads what lockdep says.
Nothing else in the module calls the lock, so this is the only way lockdep
sees its class; it is P3's lockdep criterion.

- Could-not-run when `debug_locks` is already 0 on the guest, since a
  lockdep that a taint has turned off reports nothing on anything;
- a failure when the threads ran no rounds, the lock is left held, the run
  itself turns `debug_locks` off, or lockdep, KASAN or a BUG line reports.

- The report is read before the unload, because a lock the run breaks wedges
  its threads in uninterruptible sleep and `rmmod` then waits in
  `kthread_stop()` where `timeout(1)` cannot reach it;
- the first control run never got past the unload, so the unload now runs in
  the background and is its own check.

Once it has returned, the log is read again, since the unload is where the
module warns of an object left allocated, and a report there or
`debug_locks` 0 fails the run.

- Readings 2026-10-11: clean on `h2debug-rc5` for 142,228,187 rounds and on
  `h2kasan-rc5` for 77,188,417 rounds, 120 s each, the KASAN module carrying
  18 `__asan` imports;
- the control, one `hammer2_spin_unex()` of a spin the thread does not hold,
  the defect 1.0.6 fixed, read 3 lockdep reports including `bad unlock
  balance detected`, `debug_locks` 0 after, the threads wedged and the
  unload refused, failing five of seven checks

## `analyze.sh`

- clang's static analyzer over the port's own seven files with the syntax
  gate's kernel flag set, a path-sensitive reading no compiler or sparse
  pass takes;
- a host instrument, not a gate, since the carried core carries upstream's
  dead stores and the reading is a candidate list to triage against the
  origin tree.

A planted null dereference must be reported first, a file it cannot read
stops the run, and a file that does not compile is COULD-NOT-RUN with its
errors printed rather than counted as candidates; either exits 2

## `smatch.sh`

Smatch through kbuild's checker hook, `make C=2 CHECK="smatch
--project=kernel"`, which is how the kernel's `smatch_scripts/kchecker` runs
it. It reads a pointer tested for NULL and then dereferenced on another
path, which sparse and clang's analyzer do not. A scratch module with a
planted double free has to be reported first, since without that a zero
would show only that smatch printed nothing.

It is a host instrument, not a gate: every candidate of the first run, 13
over 17 files, sits on text DragonFly carries, and the triage is in the
verification record

## `cocci.sh`

The kernel's Coccinelle semantic patches, `make coccicheck MODE=report`,
over the module one patch at a time, since `coccicheck` ends its own sweep
at the first patch that cannot run.

- Four things are read before any result, since each was found able to make
  a short reading look whole: a planted NULL check before `kfree()` must be
  reported through the same `make` target;
- a planted rule that raises on one file must be read as raised, because
  `spatch` exits 0 when it raises on a file and drops that file's reports,
  writing only an `EXN` line to its debug file, which is then read after
  every patch;
- each patch's run counts only when `coccicheck` wrote the `spatch` command
  into that run's own debug file, since `coccicheck` exits 0 having run
  nothing when the file exists;
- and `spatch --parse-c`, given every source and header by name, must read
  all of them and reports how much of each it parsed, naming every construct
  it could not, since a function it cannot parse is matched by no patch and
  reads as clean.

The core's structures parse only once `spatch` is told what the vendored
queue macros expand to, so the script hands it those member forms as a macro
file. A patch not run for a reason other than a missing OCaml compiler or
`coccicheck`'s own version skip fails the run, as does a raise.

73 of the kernel's 76 patches report through python rules that import
`coccilib`, which the `coccinelle-bin` package does not install, so
`COCCINELLE_HOME` names an unpacked release and the script exits 2 when
`spatch` cannot import it. Two patches with OCaml rules need an `ocamlopt`
matching `spatch`'s own build and are listed as not run without one. A host
instrument for `analyze.sh`'s reason, and the triage is in the verification
record

## `xfstests.sh`

Upstream xfstests against this port on the guest, the tests named on its
command line. The clone at `H2_XFSTESTS` is never written to: a copy gets
`test/xfstests/hammer2.patch`, which adds `common/hammer2` and the two arms
in `common/config` and `common/rc` that make `newfs_hammer2` the format
step. A bare device mounts the `DATA` PFS `newfs_hammer2` makes by default,
so the rest of the device contract holds unchanged.

The two volumes are found on the guest by virtio serial, not by device name,
because libvirt's target names and the guest's enumeration drift apart
across attach cycles. Each run prints the clone's commit.

`src/locktest`, which generic/131, 571, 786 and 787 run, needs upstream's
`a952ecb` against a C library whose `fcntl.h` defines `F_GETDELEG` without
`struct delegation`, as glibc 2.44 does; on the clone at `3e1ee80` it does
not build and those four report it missing. Its first test, generic/001,
found the small-file `SEEK_HOLE` defect, generic/436 and generic/013 found
two `fallocate` defects, and generic/448 found a negative offset answered
EINVAL.

Three things it counts rather than trusts. `check` prints "Passed all N
tests" with every one of the N skipped, so the verdict is the tests
executed, and a batch where none executed is COULD-NOT-RUN; the first
concurrency batch read "Passed all 7" with all seven skipped.

Each test runs under its own bound, `H2_XFSTESTS_TIMEOUT` (900 s), and one
killed there is a failure, since generic/274 ran an hour filling with zeros
this format never stores. And the guest side outlives a killed ssh, so a
`check` left by an earlier run is stopped before the next starts.

The tests this format cannot pass and the refusals it shares with DragonFly
are handed to `check` as `-E` from `test/xfstests/hammer2.exclude`, copied
to the guest: every test expunged is counted and named in the summary, a
batch where every test named is expunged is COULD-NOT-RUN rather than a
pass, and `H2_XFSTESTS_EXCLUDE=none` runs them all.

- The volumes are 3 GiB unless `H2_XFSTESTS_SIZE` says otherwise;
- a remove frees nothing until two bulkfree passes run and no test runs
  them, so generic/127's six 100000-operation fsx runs need 24 GiB, and
  below that it and every test after it on the same volume fail ENOSPC.

generic/127 gathers its six concurrent fsx verdicts through one shared
output file, so after the tests each `<file>.fsxlog` on the test volume,
mounted again read-only where `check` has unmounted it, has its last line
printed, with the remount's exit status and "fsxlog none" when no log is
there: a short A-OK count with six logs ending A-OK is the test's output,
not the filesystem's.

A failed run's `.out.bad` and `.full` are copied off to
`xfstests-results-<date>` beside the images, since the next run's setup
removes them, whether the run failed on a test, a test killed at its bound
or an unclean kernel log

## `seek-matrix.sh`

The three SEEK_DATA/SEEK_HOLE cases a file on a mounted volume cannot reach,
each on a scratch volume the script makes, attaches and `fsck`s: a snapshot
taken while the source is dirty, a dedup measured from the free count rather
than asserted, and a hard stop (`virsh destroy`) mid-extension of a synced
file.

- That last case is the one the seek fix exists for, so the file is made to
  survive as a partial and `test/hammer2-seekprobe.c agree` reads every
  range the walk calls a hole;
- the earlier form wrote a file that recovery dropped entirely, so the
  branch never ran and the case passed on the absence of the thing it tests.

Measured 2026-10-06: 31 checks, 0 failures, the second dedup file costing 1
block against the first's 16, `fsck_hammer2` clean. Five modes replace the
three cases and stop no guest.

- `H2_SEEK_RACE=1` builds with `HAMMER2_LOCKDEBUG=1`, sets
  `seek_hold_ms=300` so a `SEEK_HOLE` waits after it reads `i_size`, and
  truncates the file 50 ms in (`seekprobe race`);
- the line says whether the truncate returned inside the seek or after it,
  and one that began after the seek had returned reads `late` and fails, and
  the check is that the hold ran (its `hammer2: seek held` line, and every
  seek taking 250 ms or more), since a module without the flag holds nothing
  and would read as a lock.

`H2_SEEK_RACE_WANT=inside` or `after` makes the ordering a check. The hold
sits after the `i_size` read and before the page cache tag read and the
scan, so `after` shows the lock spans the hold, and the scan is inside it by
the code's scope.

The race mode then aims a writeback inside a held seek (`seekprobe wbrace`,
a hole shape, a data shape and a map shape, `H2_REPEAT` times each):
`seek_tag_hold_ms=300` holds the seek, or for the map shape FIEMAP, between
its tag read and its tree read, a child's `sync_file_range()` 50 ms in moves
an unsynced block from a dirty folio into the tree inside the hold, and the
answer must still call that block data, for the map an extent of either kind
covering it.

The hold's `hammer2: seek tag held` line must print and a writeback that
returned after the seek fails, since it tested nothing.

- Then the walk is compared with the scan it replaced on one file:
  `seekprobe layout` makes and syncs 1040 data blocks, which cross the map's
  tree-read edge at block 1024, a hole, a block, a hole, eight blocks and a
  tail hole to half a block past 1100, and `seekprobe dump` prints
  `SEEK_DATA` and `SEEK_HOLE` from every block and half block and every
  FIEMAP extent, once as the module answers and once with the debug
  parameter `seek_scanall` set, which sends every seek and map to
  `hammer2_xop_scanall()`;
- the two dumps must be byte-identical, at least 2205 lines with three
  extents, and `hammer2: seek scanall forced` must have printed, or the
  second dump compared the walk with itself.

The debug parameter `seek_walked` counts the tree reads the walk answers,
and it must move across the first dump and stay still across the forced one,
since the forced-scan line says only that the second dump was the scan's.
Then `seek_depth_max=0` makes the walk refuse its first indirect block, and
`seekprobe refuse` requires `SEEK_DATA` and `SEEK_HOLE` at 0 and FIEMAP to
fail `EIO`.

Then the leaf skip, a hole seek with one voting element stepping over an
indirect block whose `leaf_count` fills its range: after a remount, so
nothing of the file is in memory, the layout file is dumped as the module
answers and with the debug parameter `seek_leaf` at 0, and the two dumps
must equal each other and the forced scan's, the debug parameter
`seek_leaf_skipped` moving across the first and still across the second.

- A dense 1 GiB file is then made, remounted and asked `SEEK_HOLE` at 0
  (`seekprobe hole`), and it must answer its size after stepping over 1
  block, the one that stands above the 128 holding its leaves;
- more than 1 means no such block stands there and the control after it
  could not fail, so it fails the run.

The control punches one block at 20 MiB and does not flush (`seekprobe
punchhole`), which leaves that upper block's count at full: with
`seek_leaf=2`, which believes the count on a dirty tree, the seek must
answer the file's end, and with the module's own rule the hole at 20 MiB.
After a sync the seek must answer the hole after stepping over 2 blocks.

The race mode's scratch volume is 3 GiB for that file. Last, after the fsck,
a 4 MiB file's first indirect block is found by the file's inode number in
`hammer2 show`, the guest complements one byte of it 64 bytes in on the
device and reads the byte back, a fresh load of the module mounts the volume
read-only, and `refuse` must pass and the read fail `EIO`.

That is the path of a block failing its check, which the core maps to `EDOM`
and the VFS boundary to `EIO`.

- `H2_SEEK_TIME=1` times sparse, dense, dirty, hole and deep seeks
  (`seekprobe time`; hole is a file of the dense size with only its first
  and last blocks written, sought from inside the hole; deep is `SEEK_DATA`
  at a block in the dense file's last sixteenth, so the walk starts above
  every indirect block it would pass), `H2_SEEK_TIME_N` seeks (100 by
  default) `H2_REPEAT` times each (5 by default), and prints the raw lines
  and the medians;
- `H2_SEEK_DENSE_MB` sizes the dense file for this mode and the contention
  one (64 MiB by default) and the scratch volume to twice it, refused
  without either mode;
- the dense kind alternates `SEEK_DATA` and `SEEK_HOLE`, whose costs differ
  by orders of magnitude, so the probe prints a median for each
  (`dense-data`, `dense-hole`) beside the combined one, which is the fastest
  `SEEK_HOLE` and no reading;
- every offset in its sequence lies in the first 16 MiB.

- `H2_SEEK_RULE_MS` fails the run when the `dense-hole` median of medians
  passes that many milliseconds, so a control that sends the seek back to
  the scan fails by its status rather than by a reading compared by hand;
- `H2_SEEK_DEEP_RULE_US` does the same for the `deep` median in
  microseconds, which a walk seeded at each parent's first blockref fails
  where the dense rule does not.

- `H2_SEEK_COLD=1` times one `SEEK_HOLE` at 0 across a dense file of
  `H2_SEEK_DENSE_MB` with nothing in memory, `H2_REPEAT` times (5 by
  default): before each, the guest unmounts and drops its caches, the image
  is detached, the host fsyncs it, drops its pages with
  `POSIX_FADV_DONTNEED` and counts with `mincore(2)` the pages still
  resident, which must be `H2_SEEK_DENSE_MB / 16` or fewer, an eighth of the
  walk's leaf indirect blocks (1024 at 16 GiB), and the image is attached
  again before the guest mounts;
- the count before the first drop, with 64 MiB of the image just read, must
  be 16384 pages or more, so the counter is seen to count, and the guest's
  `/sys/block/vdb/stat` must show each seek reading at least 32 sectors, one
  indirect block, or the seek was warm;
- the bound was the file's leaf indirect blocks, `H2_SEEK_DENSE_MB * 4`
  sectors, until the leaf skip stepped over a dense file's, and that figure
  is printed beside the readings.

- The count is taken detached because libvirt gives an attached image to its
  own user, and for a file the caller neither owns nor can write
  `mincore(2)` reports every page resident and `cachestat(2)`, which
  `fincore` uses, refuses;
- the first cold run read its counts with `fincore` that way and printed
  nothing;
- `H2_SEEK_RULE_MS` applies to its median.

- `H2_SEEK_CONTEND=1` times `H2_SEEK_TIME_N` one-block writes to a 64 MiB
  file alone and beside a `SEEK_HOLE` loop (`seekprobe contend`),
  `H2_REPEAT` times (3 by default), and fails a run whose seek loop had not
  begun before the first write, since the loop runs until the last write
  returns;
- it counts seeks begun, as one seek of seconds can outlast every write.

`H2_SEEK_CONTEND=gap` puts a hole of the same size before the data and loops
`SEEK_DATA` at 0 instead (`seekprobe contendgap`), so each seek crosses the
hole into the data while the writes wait. The time, cold and contention
modes are rates, so they run on `h2release-7.4tls`, where the modes read
`debug_locks none`.

- `H2_SEEK_WINDOW=1` runs `test/hammer2-seek.c`, the exerciser
  `test-enospc.sh` runs, on one mounted volume and on any kernel, since that
  gate refuses a kernel without lockdep: the module is built with
  `HAMMER2_LOCKDEBUG=1`, so the media-only readings run and the exerciser's
  note that no such module answers fails the run;
- `H2_SEEK_WINDOW=plain` builds without it and requires that note.

The exerciser must print a nonzero check count and no failure, and the
summary line names the mode `window 1` or `window plain`. `H2_KO` loads a
module built elsewhere. `H2_REPEAT` without the race, time, cold or
contention mode is refused, and so is it with the window mode, as are
`H2_SEEK_RACE_WANT` without the race mode and `H2_SEEK_TIME_N` without the
time or contention mode.

The provenance line counts a dirty `src/`, `script/` and `test/` and prints
the hashes of the script and the probe source

## `make compile_commands.json`

The kernel of record's own `gen_compile_commands.py` over the `.cmd` files a
build leaves, so a semantic index reads every file in the module. The
pre-push check generates it from a `HAMMER2_LOCKDEBUG` build, a superset of
the plain one, since from the plain build the index cannot see the debug
knobs and holds and a knob's caller reads as none.

Not a gate and not checkable by one: the database is untracked, and a source
file absent from it returns no callers for a symbol rather than an error,
which reads as a negative result. `hammer2_synchro.c` was outside it for a
day and a caller search over `hammer2_xop_start_except()` returned one of
its four callers

## `sync-alloc-fault.sh`

One slab allocation failure aimed at `hammer2_thr_create` during a SLAVE's
`pfs-create`, which is P4's allocation-faults criterion: the thread create
can fail here where DragonFly's cannot, and the reading says what the
cluster does next.

Nine runs aimed at the mount first, and the control they lacked showed why
that cannot work: mounting a SLAVE label fails with root-inode EIO with no
fault at all, so every mount-aimed run measured a pre-existing failure.

Four things make the run able to fail where it aims: `ignore-gfp-wait=N`
(the default skips the `GFP_KERNEL` allocation the create makes),
`task-filter` on the utility process, `require-start`/`end` bound to the
function's own bytes from the built module's symbol table (a kallsyms range
covers 200 KiB and fired in the superblock read), and a large `times` budget
(a budget of one is consumed in silence by nested infrastructure
allocations, so the thread is created undisturbed).

The landing proof is the module's own `cannot start thread` line, which
prints only from the failure arm. Measured 2026-10-11: 10 checks, 0
failures, 3 faults injected with the trace through `should_failslab`, the
SLAVE existing with no thread, the BASE master still round-tripping a write,
and a remount healing the thread, `kmemleak` clean

## `sync-io-fault.sh`

A block I/O failure aimed at the port's own text during a synced write,
which is P4's I/O-faults criterion and the one this tree had no instrument
for.

The fault is `fail_make_request`, the kernel's own injector at the bio
layer, because the two usual tools are not built on this guest
(`CONFIG_DM_FLAKEY` and `CONFIG_DM_DUST` are unset, measured) and it catches
both paths a copy takes to media: `hammer2_io_buf_io()`'s
`submit_bio_wait()` and the device's dirty pages written back by
`sync_blockdev()`.

Two conditions are required and setting one injects nothing:
`should_fail_request()` is the per-device `BD_MAKE_IT_FAIL` flag AND the
fault attributes, so `/sys/block/vdb/make-it-fail` is set as well.

`require-start`/`end` bind the fault to the module's `.text` so the guest's
own root filesystem is not failed with it, the injected count is read back
and required nonzero, and the trace must name a hammer2 frame: the count
says a bio failed, only the trace says it failed in the port.

The fake pass is stated before the run -- a green run with zero injected, or
a trace naming no hammer2 frame, measured nothing. `times=4`, not a flood:
one failed write is the question and a device failing every bio measures a
dead device instead

## `sync-empty-base.sh`

Reproduces the empty-base flush from the call trace that carries it rather
than from the path it was first attributed to: a cluster whose MASTER mount
stays up for the whole run while the SLAVE's volume is unmounted and left
unmounted past a full `HAMMER2_SYNC_INTERVAL`, four times, so the master's
own syncer is what flushes the slave's chains.

The earlier attempts read clean because they remounted the slave at once;
`cluster-sync.sh`'s phase 4 has the same topology and read 0 modified chains
at every one of its unmounts. Here the window opens and the fault does not
follow: 7798 modified chains at the unmount against the failing log's 2510
and 2602, the master's mount up throughout, and 0 `from empty base`.

What it wedges on instead is a different defect on the current module, and
three runs have now measured it rather than attributed it: lockdep reports
the sync thread taking one indirect core lock twice, the thread then inserts
a key that overlaps what its base already holds, `hpanic` marks the device
in error, the flush faults, and 157 s later the unmount dies in
`hammer2_chain_drop` in `hammer2_chain_lastdrop()` at what was then line 768
of `hammer2_chain.c`, the `RB_REMOVE()` unlink, with `umount` out and
interrupts disabled, leaving the guest loaded and unmounted.

`CR2` and `RSP` in that fault land in different vmalloc regions, so the
operand is a pointer into freed vmalloc memory and not a deep stack.

- A repair that clears `chain->pmp` at the two drop sites that did not
  (`pfsdealloc`, and `pfsfree` walking the inode hash) was run and did NOT
  stop it, since `RB_REMOVE` never reads `pmp`;
- those changes are kept as sound on their own merits and are not this
  crash's fix.

The reading the run now takes is a `print_backtrace()` at the
`hammer2_chain_insert` collision, and an entry print in
`hammer2_chain_indirect_maintenance()`.

Those named the producer where two readings of `create_indirect`'s own radix
prints had cleared it: `hammer2_chain_create_indirect()` builds a new
indirect block and inserts it into its parent at
`hammer2_chain_create_indirect()` `hammer2_chain.c:4895` without checking
the block fits the parent's keyspace, and the block's radix is sized to hold
its own contents with no view of the parent.

The guard added there refuses such a block, tests the range and the keybits
because neither implies the other, and skips a keybits-0 parent, which is a
directory inode holding children of its own radix rather than a range.

The run under it goes 1279 s where the unguarded build died at 152, with 0
collisions, 0 `kernel BUG`, 0 device-in-error and three healthy mounts, and
it no longer reaches the crash.

It also carries the convergence reading P4 asks for and the script did not
have: fsck_hammer2 on each image and the cluster PFS fingerprint from
`hammer2 -v show` compared entry for entry and block for block, which is
`cluster-sync.sh`'s instrument copied whole so the two agree on what
convergence means, with the population asserted first so two empty
fingerprints cannot read as agreement.

The checks are ordered so a run that never reached the state is separable:
`unmount left` is read first, and a zero there means nothing below it tested
anything. The `HAMMER2_INVARIANTS` knob is forwarded and the build read
back, since a run without it reached the fault and silently showed nothing.

Three of its checks read the ORIGINAL fault's signature and were written to
require it, so once the fault is fixed the same readings are the result
wanted and the same script reports them as failures: it printed `5 failed`
for a tree that neither crashed nor hung.

`H2_SYNC_EXPECT` now says which way each of the three counts, `fixed` by
default and `fault` to reproduce the original reading, the shape
`test-enospc.sh` uses with `H2_ENOSPC_FILES`.

The convergence line names the smaller fingerprint as its denominator and
says that the count it prints is the whole `diff` delta, since 8,000 lines
differed on 2026-10-13 for an absence of 4,000 | The convergence line's two
counts were both wrong and were corrected on 2026-10-13.

- It read `FILE$` over the whole fingerprint, a pattern the dirent lines
  also match because each ends in the entry's type, so it reported 4,800
  file entries on a volume holding 400 file inodes and the population
  assertion that exists to stop an empty comparison reading as agreement
  passed on a tree 90 percent absent;
- it counts inode lines now and prints the per-type counts on both sides.

It also took its two sides from the filenames, and those are swapped:
`repro-master.img` holds CL as pfs_type 3 (SLAVE) and `repro-slave.img` as 6
(MASTER), which the pfs-create default and the `-u` only the vdc volume gets
both predict, so the 4,000 absent inodes were attributed to the volume that
held them.

The check reads each image's role off its own media and compares MASTER
against SLAVE whichever file each lives in, naming the swap when it finds
one. The comparison's status is captured before the counts run, since those
are commands too and had been overwriting the status the check reports,
which made the convergence check pass on any pair.

Under the corrected reading the 2026-10-13 images report inode 401/4401,
data 400/4400, dirent 4401/4401: every directory entry arrived and the inode
and data trees did not. Two further checks were corrected on 2026-10-13 and
the run reports 18 checks 0 failed.

- The window check required an unmount to leave modified chains, which is
  the fault condition, and had been left out of `H2_SYNC_EXPECT` when the
  other three readings of that kind were moved into it, so a converged run
  failed it;
- it is judged by the same switch now and still prints the unmount-reading
  count.

- The `create_indirect:` diagnostic was ungated and its test is wider than
  the refusal it describes, every ordinary create from a parent with a
  nonzero radix satisfying the second clause, 92233 lines in one run against
  440 refusals, which is a console flood on the guest's ttyS0 and was the
  one warning a converged run still reported;
- it is gated on the debug bit the other sync prints use.

With the split bound in place the run reports the slave converged to its
master, inode 4801/4801, data 4800/4800, dirent 4801/4801, 0 lines differ of
14402, with the device tie, the set count, the mount count and the module
unload all passing too.

## `kmsg-stream.sh`

- the reader for a fleet script that counts from a stream of `/dev/kmsg`
  rather than the ring, which a run outgrows many times over: `--start`
  writes a start marker no earlier run's can match and prints the raw
  records from it in the layout `dmesg` prints by default, with a line in
  the stream for a skipped sequence number or a reader that ended, since
  `dmesg -w` resumes past lost records without a word;
- `--end` writes an end marker and prints `stream whole` only when it
  arrives and no such line was printed, and `--stop` ends every reader.

The reader writes the klog behind the kernel, so a count read from the klog
at once misses what is on the way: a baseline read that way reads low and
the delta after an act reads high. `--read` writes a marker and prints the
klog once the marker is in it; a wait that runs out after 30 s leaves a lag
file beside the klog that `--end` refuses.

- `cluster-sync.sh`, `cluster-wire.sh`, `cluster-dmsg.sh`,
  `sync-empty-base.sh` and `test-enospc.sh` stream through it, read their
  klogs only through `--read`, and refuse with exit 2 on a stream that is
  not whole, which `test-inventory.sh` holds every streaming harness to;
- it finds a klog's names from the `--start` redirect and refuses any other
  use of them but a write, an assignment, a test and a copy off the guest.

`--selftest` renders a fixture and, where the host's `dmesg` reads a kmsg
file, compares the expected layout with what util-linux prints for the same
records, and drives `--read`'s wait with a file for the device and a
stand-in reader

## `ring-flood.sh`

The control for the start marker every fleet script that counts kernel
reports from the guest's ring writes after each clear, or at its start where
it clears none, and reads back before each count, where a marker that is
gone is exit 2: it installs a file on the guest that the next check runs
once, which plants a `BUG: KASAN:` line, or the text `H2_RING_PLANT` names,
ending in `h2ring planted`, and in the `flood` arm writes past the 8 MiB
ring.

A plant of an `Oops:` line is the control for a counter that sees no general
protection fault, which prints neither `BUG:` nor a cut-here line. `plant`
must fail on the plant, `flood` must exit 2 with the plant gone from the
ring, and `mutant`, a copy of the script without its refusal, must pass over
it, which is the run the marker exists to stop.

`test-inventory.sh` holds every ring reader to the marker's literal text, so
the control on one script is a reading of the text all of them carry.

A script that streams through `kmsg-stream.sh` is controlled through
`/var/lib/h2stream-flood`, which `--end` runs: in `flood` the file stops
every reader of `/dev/kmsg` before the plant and the flood, and `mutant`
ships a reader that opens `/dev/kmsg` again where it stopped, as `dmesg -w`
resumes, and prints no gap.

The `lag` arm runs no fleet script: with the reader stopped, a line written
then must be missing from a count read at once and present in one through
`--read`, which a copy of the reader without the wait must miss, and a
reader stopped past the 30 s must leave the lag file, which `--end` refuses

## `test/hammer2-seek.c`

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

## `test/hammer2-dedup.c`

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

## `test/getdents-resume.c`

`->iterate_shared` resumes across calls, which one `ls` cannot exercise: a
32 KiB buffer takes a small directory in a single call, so the branch that
stops mid-directory never runs. It reads with a 64-byte buffer, one or two
entries at a time, and fails on a runaway rather than hanging.

Against the five-path fixture on 2026-09-04: the root gives 5 entries over 3
calls and the subdirectory 3 over 2, each name exactly once.

- Run by `test-fixtures.sh` on the first manifest that verifies;
- the count is not the exerciser's, which prints its names and its two
  totals and has no check protocol, so the gate asserts the two properties
  itself: the calls exceeded one, so the mid-directory stop was reached at
  all, and no name repeated, which is the signature of a read restarting
  from offset zero instead of resuming.

Its `sweep` mode, run by the same gate since 1.0.38, reads the directory at
five buffer sizes from 128 bytes to 32 KiB and requires every pass to return
the first pass's count and order-independent name hash, since the driver
sizes each read from the caller's buffer and so has a chunk boundary at a
different entry for every size.

Its `compat` mode, run by `capabilities.sh`, makes the sweep through the
32-bit system call entry and also requires every position to fit 31 bits;
`names` makes the 120 files of one upper half it is run over

## `test/xfstests/hammer2.patch`

The HAMMER2 arms xfstests needs, as a patch against upstream `3e1ee80`,
applied by `script/xfstests.sh` to a scratch copy: the format step,
`_try_scratch_mkfs_sized` through `newfs_hammer2 -s` with the size in MiB
and a request below its 1 GiB floor reported as not runnable, and
`_require_no_compress`, because the volume compresses by default and stores
no all-zero block, which is the btrfs reason the seven tests that ask it
give.

Kept here rather than in the clone because the port owns its use of the
suite and the clone stays upstream's to update.

## `test/xfstests/hammer2.exclude`

The tests `script/xfstests.sh` hands to `check` as `-E`, each with its
reason, and of two kinds only: what this format cannot store (a preallocated
range is a hole, since a block of zeros is not written; dedup shares equal
blocks; a time before 1970 has no encoding) and what this port does as
DragonFly does it (a second mount of a mounted PFS refused; the modification
time reported as the access time, which `HAMMER2_ATIME` changes).

A defect of the port's is never listed, so it fails until it is fixed, and
an open decision fails visibly until it is decided.
`H2_XFSTESTS_EXCLUDE=none` runs them all, which is how a disposition is
rechecked.

## `test/hammer2-seekprobe.c`

The helper `script/seek-matrix.sh` needs for its three cases, which the
file-based exerciser cannot reach: the file has to outlive the process that
made it, across a snapshot, a hard stop and a dedup;
`script/test-fixtures.sh` runs its `corrupt` verb on a fixture's corrupt
file.

`make <path> [rand]` builds the seek shape without syncing, `dedup <path>
<n>` builds `n` blocks of an incompressible sequence that continues across
the blocks (so a file does not deduplicate against itself, which would read
as sharing between two files that was never measured), `check <path>` asks
the five range questions and reads the third block back, and `agree <path>`
walks `SEEK_HOLE`/`SEEK_DATA` and reads every range the walk calls a hole,
which is the only claim a file recovered from a hard stop supports.

- `race <path>` truncates a four-block file to half a block 50 ms into a
  `SEEK_HOLE` at 0 and prints the answer, both return times, when the
  truncate began and whether it returned inside the seek, after it, or began
  too late to read either;
- `wbrace <path> data|hole` writes one block back with `sync_file_range()`
  50 ms into a `SEEK_DATA` or `SEEK_HOLE` at 0 that a debug module holds
  between its tag read and its tree read, and fails unless the answer still
  calls that block data;
- `layout <path>` makes that file and `dump <path>` prints both seeks from
  every half block and the FIEMAP extents, one line each;
- `time <path> sparse|dense|dirty|hole|deep <n> [MiB]` times `n` seeks on a
  file made once and read once beforehand, checks every answer, and prints
  each seek's nanoseconds and the median, for dense one per whence as well;
- `cold <path> <MiB>` makes the dense file and `cold <path>` times one
  `SEEK_HOLE` at 0 on it, for a caller that has just mounted it cold;
- `refuse <path>` asks `SEEK_DATA` and `SEEK_HOLE` at 0 and FIEMAP and
  requires each to fail `EIO`, so an answer or `EDOM` fails it;
- `contend <path> <n> [MiB]` times `n` one-block writes alone and then
  beside a child looping `SEEK_HOLE` at 0, printing each phase's median and
  worst and the seeks begun while the writes ran, and `contendgap` does the
  same beside `SEEK_DATA` at 0 across a hole the size of the data before it,
  its writes in the data's upper half;
- `hole <path>` prints one `SEEK_HOLE` at 0 and the file's size and judges
  neither, and `punchhole <path> <MiB>` punches one block there first and
  does not sync, so no flush falls between the punch and the question;
- `corrupt <path>` asks `SEEK_DATA` and `SEEK_HOLE` at every block of a file
  whose data block fails its check, each answering that block and the size,
  then reads the file, which must fail `EIO`.

## `test/hammer2-fallocate.c`

A punched or zeroed range reads back as zeros with the bytes outside it
intact, and the punch leaves a hole. Its ranges come from the filesystem's
own block size, so the same binary is a real check on a 4 KiB control and on
this port's 64 KiB block.

It also punches a range spanning several whole blocks and asserts the
boundary, which is the range a walk that visits each folio more than once
lives in. Measured 2026-10-02, after that check was added: 16 checks and 0
failures on this port and 14 with 1 refusal on `tmpfs`, which accepts
`PUNCH_HOLE` and refuses `ZERO_RANGE`.

The 2026-09-28 reading was 12 on this port and on `btrfs`, 10 and 1 on
`tmpfs`. `btrfs` is not re-measured here: the guest has no loop device, and
a run pointed at an unmounted directory reads the guest's own root
filesystem and reports a clean control beside this port's answer.

A last case races an extending allocate against a writer extending the file
one 512-byte write per 4 KiB step, since `vfs_fallocate()` takes no inode
lock and a filesystem that does not take `i_rwsem` itself sets the size to
the end of its range over a write that passed it: every step must read back
its own byte, and the allocates that overlapped the writer are counted and
must reach a quarter of the steps, so a run that never raced cannot pass.

- Measured 2026-10-17 on `h2debug-rc5`: on the module without the lock it
  lost 1001, 765 and 575 of 2048 writes in three runs, with the size still
  right because later writes re-extend the file;
- with the lock, 2048 of 2048 kept in three runs over 8,986 to 10,713
  overlapping allocates, and 23 checks and 0 failures;
- `tmpfs` on the same guest kept all 2048 over 154,897.

## `test/hammer2-times.sh`

- every time `stat` shows on a HAMMER2 mount is the time a remount reads
  back, mtime and ctime at nanosecond resolution, for fourteen objects each
  stamped by a different operation: create, a write, `chmod`, `truncate(2)`
  by path, `ftruncate(2)`, a link, an unlink, a rename into a new directory,
  a write through a mapping, `mkfifo` and a write into the fifo, and
  `mknod`, with both directories;
- no object's ctime is earlier than its mtime;
- and two thousand rounds of a tmpfs stat and append, which raise the
  kernel's multigrain floor, then a write on the volume and a rename,
  counting the renamed files whose ctime is behind their mtime, which is the
  kernel's clock and the module's disagreeing.

Run by hand on the guest with a module and a scratch device, since it loads
and unloads the module itself.

- Measured 2026-10-17 on `h2debug-rc5`: 10 of 13 moved on the module at
  `e893302`, with the fifo and the device node reading ctime before mtime,
  and 0 of 13 in three runs at `ab92001`;
- with the mapping, the fifo write and the floor race added, 2 of 14 moved
  on `ab92001` and 1993 of 2000 read ctime before mtime, and after the
  second timestamp change 0 of 14 and 0 of 2000 in three runs, kernel log
  clean

## `test/hammer2-fiemap.c`

FIEMAP describes this filesystem's own layout, so a reference filesystem
would compare two layouts rather than check an answer. The file's shape is
built by the test and known before the call, and the map is compared against
it: a hole opened at block 1 must come back as a gap, and the written blocks
at blocks 0 and 2 must come back as data with a nonzero physical address.

`tmpfs` is not the control because it refuses FIEMAP outright (measured
2026-09-29: `EOPNOTSUPP`). The consumer that proves the map useful is
`filefrag -v`, which reads the same two extents at the same blocks.

The same file also covers `->freeze_fs`/`->unfreeze_fs` on the same terms,
with every blocking call in a child so the thaw is always reached, which is
the structure the first version of the test lacked when it deadlocked itself
and got the vop wrongly withdrawn.

It is run by `test-enospc.sh` on the volume with room, before the fill,
because it writes the file whose hole it asks about; every write it makes is
unlinked before the fill measures what it did.

## `test/hammer2-fh.c`

A file handle names the object it was taken from. A reference filesystem
would compare its own handle format, not this port's answer, and the
operation has no wrong-answer-that-looks-right mode the way the seeks do: a
decoder either finds the inode the handle names or refuses.

So the force is applied inside the file, by the checks that make a wrong
object detectable: two files with different contents whose handles must open
two different inodes, and a handle with a bit flipped in its inode number
that must be REFUSED rather than resolved to a neighbor. A decoder that
ignored the inode number would pass "the handle reopens the file" and fail
these.

**What it does not cover, and a reader would otherwise assume it did:** the
refusal path and `->fh_to_parent`. The handles here are connectable, so
`handle_to_path()` sets `HANDLE_CHECK_SUBTREE` (fs/fhandle.c) and
`vfs_dentry_acceptable` walks up from the decoded dentry, accepting only
inside the mount directory the handle was opened by.

- The decode goes through `d_obtain_alias`, which returns a cached dentry
  for the inode when one exists (fs/dcache.c);
- the gate never drops the cache and creates each file just before encoding
  it, so the decode gets the create's connected dentry back and the walk
  accepts it at once.

On a cold cache the dentry would be disconnected, the walk would reject it,
no alias would exist, and `exportfs_decode_fh_raw()` would fall to
`->fh_to_parent` (fs/exportfs/expfs.c), which is what a subtree-checked nfsd
export builds and `script/nfsd-export.sh` measures;
`doc/README.capabilities.md` names the same gap.

It is run by `test-enospc.sh` on the volume with room, before the fill,
because it writes, unlinks and renames its own files; it makes one directory
and removes it, so the fill measures what it did.

One more reading stands outside the count, since it needs a kernel built
with failslab, which the KASAN guest kernel is: after the counted checks the
cache is dropped and the VFS's inode cache is made to fail one allocation
for this task, and the decode must answer `ENOMEM`.

A module that returns the errno to exportfs as a pointer faults inside the
call, so the gate reads a missing line as the failure; on a kernel without
failslab the line reads skip and the gate prints a note, which is not a
pass.

## `test/hammer2-storm.c`

Under mapped writers, write-then-fsync writers, fdatasync batchers, readers
and a `chmod` loop at once, every 4 KiB cell reads back whole, in place,
never behind a sequence it has shown, and after a remount at the last write
it received. Each cell carries its file, its place, its sequence and a crc.

Readers and writers share a per-cell lock, because no filesystem makes a 4
KiB write atomic against a concurrent one and the first version, without it,
failed on `tmpfs` with 43 torn cells; so what it checks is coherence and
durability under load, not atomicity.

Its controls: `--selftest` corrupts a payload, misplaces a cell and plants
garbage and requires each refused; a build that drops one write in fifty
failed with 9 lost writes on `tmpfs`; and a byte changed in a file failed
`--verify`. A role that completes no operation fails the run. Run by
`script/storm.sh`.

## `test/hammer2-ccms-lock.c`

The CCMS thread lock releases the CST's spin exactly as many times as it
acquires it. Nothing kernel-facing is asserted, so no reference filesystem
applies: the file compiles the shipped `hammer2_ccms.c` against a stand-in
for the eight names it needs and counts the releases, and the control is the
good-state path, which must read two acquires and two releases.

A probe that asserted only "the function returned" would pass on the unfixed
file, because `hpanic()` returns either way; the count is what separates the
two, and it is the whole test. The defect it exists for is a carry error
rather than a kernel behavior: upstream's bad-state arm ends in `panic()`,
which never returns, and this port's `hpanic()` does, so the fall-through
released the spin twice.

Run by `script/test-ccms-lock.sh`, which extracts the four functions from
the shipped source by name and reports COULD-NOT-RUN if one is renamed or
deleted rather than passing on an extraction that came back empty.

## `test/hammer2-ccms-concurrent.c`

The transitions in `doc/CCMS_TRANSITIONS.md` hold when eight threads race
for them, 20,000 rounds each: no thread is inside a section while another
holds the lock exclusively, the lock ends unlocked with no upgrade pending,
and a shared holder upgrades and downgrades while the others take shared and
exclusive around it.

The spin is a pthread mutex, the sleep drops it on a condition wait bounded
the way the carried `hz` timeout bounds the kernel's, and the wakeup
broadcasts.

- Its controls were run against the shipped source broken two ways: an
  exclusive acquire that does not wait out shared holders stranded seven
  waiters, and a shared acquire that ignores a writer let ten readers into
  an exclusive section before stranding eight;
- the joins are bounded at 60 s so a hang reports itself with the violations
  counted up to it.

A run whose sleepers were all freed by the timeout rather than the wakeup
would pass the exclusion checks, so the count of timed-out sleeps is
printed, and it reads 0. Cannot speak to lockdep, which needs the kernel.
Run by `script/test-ccms-lock.sh`.

## `test/h2loop.c`

- the simulator for the cluster transport, run by `test-transport.sh` on the
  host with no kernel in the loop: a frame is DragonFly's `dmsg_hdr` with
  its CRC-32C convention, so a reference filesystem has nothing to answer;
- the controls are the knob-off runs and the edited trace in the gate.

Its relay's `--raw 1` copies bytes for a link it cannot read, kernel TLS
between two guests; the gate's control for it is the frame relay given the
same bytes.

## `test/h2attach.c`

The daemon's end of the cluster transport against a mounted HAMMER2, run by
`cluster-dmsg.sh` on the guest: it hands a socketpair's end in through
`HAMMER2IOC_RECLUSTER`, answers the kernel's `LNK_CONN` and `LNK_SPAN`s as
`libdmsg` does with `REVTRANS` set on a reply to the kernel's transaction,
and performs one scripted action, printing every count it took.

Since stage 1 of the cluster protocol note it computes both CRCs on every
frame it sends, as `libdmsg` does and as `test/h2loop.c` carries the
CRC-32C, and plays a `PROTO_2` peer: `proto2` announces the protocol in a
`LNK_CONN` of its own, `badcrc` flips a header CRC after it and `auxbad` an
aux CRC, `auxok` sends an aux with its CRC right, `badcrc1` sends the bad
header frame on a `PROTO_1` connection, `hm2proto1` and `hm2proto2` send a
one-off frame in the HM2 space on each kind of connection, `spanlist` sends
three `PROTO_2` spans, `span2on1` one on a `PROTO_1` connection, and `hold`
opens three before holding.

After any frame the kernel may refuse it sends a `DBG_SHELL` and reads
whether the result comes, since no EOF yet and consumed read the same until
the next frame is answered.

Since stage 2a it is the HM2 XOP API's client as well: after announcing
`PROTO_2` it picks the kernel's span by label (`--pfs`, the name
`hammer2_update_spans()` puts in `peer_label`) and sends one request per
action with `DMSGF_CREATE`, the cluster id, an inode number (`--inum`, from
`stat` on the guest) and the XOP's keys, reads every reply frame on the
transaction until its `DELETE`, decoding the fed blockrefs and their data by
type, sends a continuation after each sixteen feeds unless `--nocont 1`, and
closes its own direction after: `hm2root` (`ipcluster`), `hm2readdir`,
`hm2nresolve --name`, `hm2read --count --out` (one `strategy_read` per
block, the data written to a file for `sha256sum`), `hm2scanall`, `hm2lookup
--key`, `hm2bmap --key`, `hm2scanlhc --key` (the dirent's key, masked to its
hash), and `hm2refuse`, which sends a modifying command, a request for an
unknown cluster and one for an unknown inode and then a `DBG_SHELL`.

A served request closes with a feed frame carrying the final error and a
refused one with `LNK_ERROR`, which it reports as `refused`.

- For the TLS link it has five more actions: `tlsrefuse` drives each refusal
  of the intake once, each on its own socket;
- `tlslink` makes a TCP loopback pair and hands one end to `--attach` as a
  server (`--keyring`, `--admit`) and the other to `--attach2` as a client
  (`--key`), or both in plaintext with `--tls none`;
- `tlsclient` hands one client end in and holds the other until EOF;
- and `hsstub` is a stand-in handshake agent on raw generic netlink, joining
  the `handshake` family's `tlshd` group and, with `--accept 1`, accepting
  each request and holding its descriptor without answering;
- `tlspeer`, compiled only with `-DH2_GNUTLS`, hands a client end in with
  `--key` and plays the TLS server on the other with GnuTLS and the same
  key, read by serial, then carries its frames through GnuTLS's record layer
  and sends the one record `--send` names.

## `test/h2service.c`

- the cluster service daemon for the harness, run by `cluster-wire.sh` on
  each guest: it reads and writes the volume's `copyinfo[]` rows through the
  six remote ioctls, refuses a dial for a peer with neither `<label>.none`
  nor `<label>.pub` in its key directory, as `libdmsg` refuses an unknown
  host, and hands a connected TCP socket to the kernel through
  `HAMMER2IOC_RECLUSTER`, which the kernel's threads then read and write as
  they do an `AF_UNIX` end;
- the control is the marker file absent, which must refuse the dial.

- With `--tls-role`, `--tls-keyring` and `--tls-key` it fills the intake's
  TLS inputs, key serials only, as `test/h2attach.c`'s `recluster_key()`
  does, binds each key to the dialed row's cluster id, the one cluster the
  link is for, since a TLS link carries only bound cluster ids and the
  kernel refuses an intake that binds none (stage 5.5), and admits the row
  by `<label>.pub` alone, so a row marked only `.none` is refused before the
  ioctl;
- a serial given without a role, a sixth key or an unknown role is refused
  as usage before the mount is opened.

## `test/h2ioctl-remote.c`

None of its own: it makes `script/ioctl-remote.sh`'s requests and prints
each one's errno or count; the script holds what each must be

## `test/rootchurn.c`

None of its own: it edits a PFS root, with or without an `fsync(2)` of the
root after each edit, or calls `syncfs(2)` back to back, for
`script/sync-root-entry.sh`, and exits 1 on any error or on a run that did
nothing, so a churner that stopped is not read as a quiet window.

What is asserted is the script's media reading, and mode 0 failing every
create round is what shows the reading can see the defect.

## `test/fsync-errseq.c`

None of its own: it makes the calls of `script/fsync-errseq.sh`'s two
sequences and prints each one's return and errno name, filling each file
with the first letter of its name and a rewrite with that letter again, with
its capital or with a new mode alone, as the script asks, the capital so the
bytes on the media afterwards say which write they are.

Exit 2 means a sequence could not be set up.

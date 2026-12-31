Kernel style, and the path to mainline
======================================

The kernel's own `LICENSES/preferred/` lists `BSD-3-Clause`, so this
tree's license is no barrier to inclusion; it sits in the same category as
MIT. The module carries `MODULE_LICENSE("Dual BSD/GPL")`, in
`hammer2_vfsops.c` since 2026-08-26, which keeps `EXPORT_SYMBOL_GPL`
symbols reachable. Measured
against a 7.2 tree, every page cache symbol the DIO layer calls today is a
plain `EXPORT_SYMBOL`, but the kernel-wide ratio is 18,117 GPL-only to
12,853 plain, so the VFS layer will very likely need one.

Style is the real gap, and it is deliberate. This tree is BSD style
because it carries DragonFly code and tracks Kusumi's three BSD ports:
`return (x);`, typedef'd lock types, prototype lists without argument
names. Converting it now would produce a large diff against the trees this
port is meant to stay readable beside, and would buy nothing until an
actual submission, which converts everything in one mechanical pass
anyway.

So the gate is not silence. `script/test-checkpatch.sh` records the
deviation set in `doc/checkpatch-baseline.txt` and fails when it grows or
a new category appears. The barrier to mainline is unbounded style debt,
not the presence of BSD idioms, and a bounded set can be converted by a
script on the day it matters.

## The recorded deviations, and which are convertible

On 2026-10-13 the counts moved by three quoted strings and one
`return`, both from the split bound added to `hammer2_chain_create_indirect()`
and from the `create_indirect:` diagnostic it sits beside. `quoted string split
across lines` 50 to 53 and `return is not a function` 273 to 274. Both are the
tree's deliberate BSD style in a carried file and not convertible: the file
carries 105 parenthesized `return`s, and the three strings are one `kprintf`
format continued on a second line, which is how every other multi-line print in
the port is written. Every other line of the baseline is byte-identical.

On 2026-10-16 `quoted string split across lines` moved 53 to 54 when the
setflush walk's stop diagnostic landed in `hammer2_synchro.c`, then 54 to 53
when the diagnostic was removed with the unsupported gate-mechanism comment.
The latter row is not a style conversion; that comment was retracted because
the gate reads ONFLUSH immediately after the walk sets it. The evidence is in
`doc/history/verification-record.md`.

Later the same day `return is not a function` moved 274 to 277 with the
failed-copy record in `hammer2_synchro.c` and `hammer2_freemap.c`. Two are
new lines, the destroy helper's `return (derror ? derror : error);` and the
scan's `return (HAMMER2_ERROR_EIO);` for an inode handed to it with no
element chain, written in the file's style beside its other parenthesized
returns. The third is
not a new return at all: `hammer2_freemap_alloc()`'s existing
`return (HAMMER2_ERROR_ENOSPC);` moved from a braceless `if` body into a
braced one when the refusal gained its count, and checkpatch counts the
same statement differently there. None is convertible on its own.


Counts below are what `checkpatch.pl` from linux **v7.4** reports, which is
the version `doc/checkpatch-baseline.txt` names in its first line and the
version CI fetches. Its second line records that checker's `sha256`, which
is the identity the file answers for itself: a version read off the tree a
checker was cut from does not survive the checker being copied out of that
tree, and the pinned copy always lives outside one. `checkpatch.pl`'s own
`my $V` is no help, reading `0.32` in v6.15, v7.2 and a 7.1 distribution
copy alike. A different copy of checkpatch moves these numbers on
unchanged code, so the version travels with them.

The pin was v6.15 until 2026-08-26, chosen to match the module's kernel
floor. That was the wrong thing to match: the tree compiles against the
latest release and the checker should be that release's, so the pin
follows the kernel of record and not the floor. Re-pinning moved exactly
one category, `Argument 'X' is not used in function-like macro`, from 18
to 15, and the total from 586 to 583; every other line was byte-identical.
The totals moved again on 2026-08-26 when 0.2's carried files landed: 583
to 649 over roughly 4,300 added lines of DragonFly code, then 649 to 745
when `hammer2_chain.c` added 4,929 more. That is the deviation density of
the carried core rather than of anything this port wrote: 66 hits over the
first 4,300 lines and 96 over the next 4,929, so roughly one hit per 55
lines of carried DragonFly either way. Four categories are new with
`hammer2_chain.c` and each is one or two hits: a repeated word, a brace
around a single statement, a static initialized to 0, and an `else` after
a `return`. None is a new KIND of debt -- they are the same BSD idioms the
open rows already describe, appearing for the first time because this is
the first carried file long enough to contain them.

745 to 760 on 2026-08-26 when `hammer2_flush.c` closed the carried set,
1,315 lines for 15 hits, one per 88 lines and the sparsest of the three.
Fourteen of the fifteen fall in categories already open. The fifteenth is
`Consider removing the code enclosed by this #if 0 and its #endif`, which
is upstream's `#if 0` around the disabled assert in
`hammer2_trans_assert_strategy`, carried from the FreeBSD tree; deleting it would be an edit to a carried file to
satisfy a checker, which is the trade this port does not make. The new
baseline was produced by the checker the old one records, fetched and
verified by `sha256` against that first line rather than by the copy on
any workstation, because a differently-sourced checker moves these
numbers on unchanged code and that is the whole reason the hash is there.

760 to 764 when `hammer2_cluster.c` was carried: 188 lines for 4 hits, one
per 47 and the densest batch so far, which is what a short file of small
functions looks like once the SPDX pair is counted per file rather than
per line. Two of the four are exactly that pair, and the other two are
`return (x);`. No new category.

764 to 782 when `hammer2_subr.c` was carried: 452 lines for 18 hits, one
per 25 and denser again, for the same reason plus nine `return (x);` in a
file built from five small switch statements. Two categories are new and
both are upstream's own lines rather than this port's: `Prefer 'unsigned
int' to bare use of 'unsigned'` in `hammer2_timespec_to_time`, and
`Statements terminations use 1 semicolon` in the iostat printer. A third,
`Block comments use a trailing */ on a separate line`, appeared with three
hits in the port's own `XXX` blocks and was fixed rather than baselined:
a checker complaint about a comment this port wrote is not a carried idiom
and has no claim on the exception the BSD style gets here.

782 to 856 when `hammer2_ondisk.c` landed: 860 lines for 74 hits, one per
11 and by far the densest, which is what happens when a file is added
whose carried half is dense in `return (x);` and whose rewritten half was
written in the same BSD style deliberately. Thirty-one of the seventy-four
are `return (x);` and twenty-six are the errno sign, both of them the two
largest standing rows. One category is new, `return of an errno should
typically be negative (ie: return -EACCES)`, and it is the errno row
again rather than a new kind of finding: `hammer2_access_devvp()` is the
first place in the tree to return `EACCES`. Nothing here was fixed rather
than baselined. The eight new `spaces at the start of a line` hits were
checked line by line and are all BSD continuation indent on a function's
second parameter line, which is upstream's convention and the one this
port matches on purpose.

856 to 882 when `hammer2_inode.c` landed: 1,482 lines for 26 hits, one per
57 and the sparsest since `hammer2_flush.c`, which is what a carried file
looks like when the OS-touching functions were left out rather than
rewritten. Twelve are `return (x);`, seven are the BSD continuation
indent, four are the errno sign, two are the SPDX pair every carried file
adds, and the twenty-sixth is one `__inline`. No category is new. One hit was fixed rather than baselined,
the same one as at 782: a trailing `*/` on a comment this port wrote,
which the BSD-style exception does not cover.

882 to 891 when `hammer2_vfsops.c` landed: 411 lines for 9 hits. The
ratio is not comparable with the rows above it: most of the nine are the
fixed cost of a file's head, and this file is a third written. All nine
are the SPDX pair and the BSD idioms a new carried file always adds: the
SPDX pair, three unnamed prototype arguments, two start-of-line spaces,
and two assignments in an `if` condition, both of the last inside
`hammer2_pfsalloc()` as upstream wrote it. No category is new and nothing
was fixed rather than baselined.

1,429 to 1,444 when `hammer2_remote.c` landed, the HM2 XOP API server of
the cluster protocol note, 582 lines of this port's own for fifteen hits,
with five prototypes added to `hammer2.h`: seven `return (x);`, two BSD
continuation indents, each on a function's second parameter line, and
the six unnamed prototype arguments, one of them the quiesce's `int`,
that every function this tree declares in `hammer2.h` has. No category is new. Two hits were fixed rather than
baselined: the checker's `kzalloc_obj()` over `kzalloc(sizeof(*p))`, which
the kernel of record has and the port's other files already use.

1,444 to 1,469 when the six remote ioctls were carried from DragonFly
into `hammer2_ioctl.c` for stage 2b of the cluster protocol note, with
`hammer2_ioc_remote_t` declared in `hammer2_ioctl.h` as upstream
declares it: one typedef, one unnamed prototype argument, seven
`return (x);`, and sixteen positive errnos (thirteen `EINVAL`, one
`EOPNOTSUPP`, two `EROFS`), every one the tree's recorded convention
arriving in carried bodies. No category is new and nothing was fixed
rather than baselined.

1,469 to 1,549 when the remote element's client side landed in
`hammer2_remote.c` for stage 2b, with its marked lines in carried files:
thirty-five `return (x);`, sixteen unnamed prototype arguments in
`hammer2.h`, `hammer2_os.h` and the file's own static prototypes,
nineteen continuation indents, and ten positive errnos, among them the
first `ENOTCONN`, the code decision C of the note gives an unreachable
quorum. Five of the prototype and indent hits came with the lockdep
class a proxy chain is given, after a debug-kernel run read a false
cycle through the class it had before. No category is
new. Two hits were fixed rather than baselined: `kvzalloc_obj()` over
`kvzalloc(sizeof(*p))`, and an allocation assigned inside an `if`
condition, now `kvmemdup()`.

1,549 to 1,550 when the client's range check took the scanned inode
and the lookup flags in place of an inode number, so that a `scanall`
feed is judged by what the inode holds: its prototype's arguments run
to a second continuation line, one more `no spaces at the start of a
line` in the tree's BSD indent. No category is new.

1,550 to 1,555 when the remote element's end became an allowlist in
`hammer2_remote_end()` and a fed chain's error was limited to the media
errors a chain carries, at `ed0e6c0`: four `return (x);` and one
prototype argument on a continuation line, one more `no spaces at the
start of a line`, in the port's own file. No category is new. The move was recorded five days after the
commit that made it, because the gate exits 2 on a machine without a
checker and the host sweep leaves it out, so only the hook that runs
before a push, which points it at the kernel tree's copy, read the
count; a source commit that adds a return in the tree's style moves
this row and the baseline moves with it in the same commit.

1,555 to 1,585 when the master-side snapshot command landed: the two
HM2 commands past the descriptors in `sys/dmsg.h`, the client calls
that send them declared in `hammer2.h`, and the routing in
`hammer2_ioctl.c` and `hammer2_synchro.c`. Eleven more `function
definition argument` and five more `no spaces at the start of a line`
are the new prototypes and their continuation lines; twelve more
`return (x);` are in the port's own files; one `-EINVAL` and one `-ENOTCONN`
are `hammer2_remote_snapshot_take()` refusing an empty or over-long
name and an element whose device is not a connection, in the module's
positive errno convention. No category is new.

1,585 to 1,587 with the snapshot's refusal on a connection device and
the prototype of `hammer2_remote_connected()`, unnamed in BSD style. One
more `-EOPNOTSUPP`, `hammer2_pfs_snapshot()` returning before its body
for any snapshot of a connection device the pass did not route. The
routing's negative control reached that body, which takes locks such a
device never initialized, and the KASAN kernel read a general protection
fault in `hammer2_inode_create_pfs()`; it is positive by the module's
convention. No category is new.

1,587 to 1,592 with the power cut's diagnostics and the larger-folio
read. Four more `quoted string split across lines` are print formats
split as the files' other prints are: the two `H2 READ` lines in
`hammer2_read_folio()` and the `syncsnap: kept absent` and `kept newer`
lines in `hammer2_sync_slaves()`. One more `return (x);` is in
`hammer2_io.c`, from reading a block inside a larger device folio at its
own offset. No category is new.

1,592 to 1,593 with the reply path's sequence checks. One more `return
(x);` is in `hammer2_rcall_reply()`, refusing a frame that arrives after
its reply closed. No category is new.

1,593 to 1,594 with the reads of a failed lookup. One more `return
(x);` is in `hammer2_recovery_scan()`, returning the error of an inode
whose read left no data. No category is new.

1,594 to 1,595 with the snapshot's and the path check's reads. One more
`return (x);` is in `hammer2_checkpath()`, returning the errno of a
directory whose read left no data. No category is new.

1,595 to 1,594 with the second review of those reads. The path check's
return left with its test, which a read showed could never run, since
the loop refs the target directory before reaching it; the dirent
test's `return (0);` became `return (chain->error != 0);`, which
checkpatch does not count; and one more `return (x);` is in
`hammer2_ioctl_pfs_create()`, refusing a name whose lookup failed other
than by ENOENT. No category is new.

1,594 to 1,596 with the guard on the synchronization scan's parent. Two
more `return (x);`, both in `hammer2_sync_destroy()`, refusing a parent
the flusher's collapse deleted while the helper had it released. No
category is new.

1,596 to 1,598 with 1a of the synchronization note's walks section. One
more `return (x);` and one more BSD continuation indent, both in
`hammer2_sync_key_after()`, the first key above a chain's range, which a
root scan the deferral cap stopped resumes from. No category is new.

1,598 to 1,600 with 1b of the same section. Two more BSD continuation
indents, on the second parameter lines of `hammer2_sync_narrow_ok()`,
which decides whether a verify round compares again only the root keys
the round before it acted on, and of `hammer2_sync_narrow_alter_key()`,
the debug build's control for it. Their returns and
`hammer2_sync_narrow_cn()`'s are not among checkpatch's `return (x);`
hits, read by line number. No category is new.

1,600 to 1,602 with the refusal of any mount of a pass's source
snapshot. One more `return (x);`, in `hammer2_remote_is_source()`
(`hammer2_remote.c:7224`), the same form checkpatch reads at
`hammer2_remote_has_slot()`'s beside it, and one more unnamed prototype
argument, its declaration in `hammer2.h`. No category is new.

1,602 to 1,606 with the cluster link's attempt and work item, which
`hammer2_cluster_reconnect()` now hooks and queues. Three more
`return (x);`, in `hammer2_link_claim()` and in the intake's refusal and
success; one more `ENOMEM` in the errno row, the intake's refusal when
the attempt cannot be allocated, which `RECLUSTER` returns to the caller
and the mount prints; and one more unnamed prototype argument,
`hammer2_link_devinit()`'s declaration in `hammer2.h`. And one hit
fewer: `braces {} are not necessary for any arm of this statement`
moved from 1 to 0, at the mount's `cluster_fd=` intake, whose arm now
holds the intake's error and its print. No category is new.

1,606 to 1,614 with the link's PSK handshake. Three more `return (x);`
in `hammer2_iocom.c`: `hammer2_link_check()`'s, and the intake's
plaintext success and failed submit beside the PSK success that held
the old one. Four more second lines indented by spaces, the KNF
continuation: `cluster_tls_timeout_ms` and `cluster_tls_required`'s
`module_param_named()` in `hammer2_vfsops.c`, and
`hammer2_cluster_reconnect()`'s definition and declaration. One more
unnamed prototype argument, that declaration's TLS inputs. One more
`EOPNOTSUPP` in the errno row, `hammer2_link_submit()`'s on a kernel
without `NET_HANDSHAKE`, which the intake's check refuses first, and one
`ENOMEM` fewer, since the intake now assigns its allocation failure to
the error it drops the file on. An assignment inside the check's `if`
chain and a log string split across lines were fixed rather than
baselined. No category is new.

1,614 to 1,615 with DragonFly's `7a91466016` carried into `kern_dmsg.c`.
Its two `kdmsg_msg_alloc()` wrappers are two more `return (x);`, upstream's
own text, and the same upstream commit removed one of the two lines of
trailing whitespace the 2026-10-16 carry baselined, the one after
`kdio_printf()`'s first argument in `kdmsg_state_abort()`. No category
is new.

The moves from 1,615 to 1,625 were baselined without an entry here.

1,625 to 1,626 with the descriptor swap's hook of stage 5.5. One more
`function definition argument` is the hook's member in `struct
kdmsg_iocom`, unnamed as its neighbor `exit_func` is. No category is
new.

1,626 to 1,630 with the link's record of stage 5.5. Two more `function
definition argument` are the prototype of `hammer2_link_binds()` in
`hammer2.h`, one more `no spaces at the start of a line` is the
continuation of its refusal print in `hammer2_span_add()`, and one more
`return (x);` is its own. No category is new.

1,630 to 1,631 with the server's row check of stage 5.5: one more
`return (x);`, `hammer2_remote_snap_taken()`'s. No category is new.

1,631 to 1,638 with the server's naming of a peer's snapshot. One more
`function definition argument` is the prototype of
`hammer2_remote_reserved_name()`, two more `return (x);` are its own and
`hammer2_remote_suffixed()`'s, and four more positive errnos are the
recorded convention at new call sites: `EEXIST` from the stale delete
that keeps a PFS which is not a snapshot, and `EINVAL` from the
`pfs-create` and snapshot ioctls refusing the pass's names and from the
client's refusal of a slot with no name. No category is new.

1,638 to 1,640 with the review of stage 5.5's code: two more `return
(x);`, both `hammer2_span_add()`'s, which now says whether it admitted
the span so that its caller closes a refused one. No category is new.

1,640 to 1,641 with SEEK_DATA and SEEK_HOLE setting the file position:
one more `return (x);`, `hammer2_llseek()` returning `vfs_setpos()` now
that the scan is `hammer2_seek_data_hole()`. No category is new.

1,641 to 1,642 with SEEK_HOLE answered by one scan: one more `return (x);`
in `hammer2_seek_data_hole()`'s tail, which replaced the loop that
started a scan per block. No category is new.

1,642 to 1,651 with FIEMAP rebuilt on the seek's chunked scan: four
`return (x);` and five continuation-line indents in the four helpers it
added, `hammer2_fiemap_scan()`, `_add()`, `_flush()` and `_delalloc()`.
The same work and the page-cache answer before it had moved `Possible
repeated word` 3 to 7, two comments each saying "from from to to" with
the arguments' names as words; those comments were rewritten as
`[from, to]` rather than baselined, and the row is 3 again. The gate
failed on both moves from the commit that made each until this one,
none of them pushed. No category is new.

1,651 to 1,650 with FIEMAP's tags read before the tree: the DELALLOC
helper went and the helper that reads the tags came, one
continuation-line indent fewer between them. No category is new.

1,650 to 1,654 with one helper behind every debug-build hold,
`hammer2_debug_hold()`: its prototype in `hammer2.h` leaves its two
arguments unnamed, and `HAMMER2_DEBUG_HOLD()` outside a debug build is
`((void)0)` with both arguments unused, since the parameter it names
exists only in a debug build. That is the form of XFS's
`XFS_ERRORTAG_DELAY()` outside `DEBUG`, `fs/xfs/xfs_error.h`. No category
is new.

1,654 to 1,655 with SEEK_DATA, SEEK_HOLE and FIEMAP on a walk of the
blockref arrays, `hammer2_xop_seek()`: its typedef, `hammer2_xop_seek_t`,
and the three unnamed arguments of its prototype are the form of every
carried XOP beside it, and the helpers of the chunked scan it replaced,
`hammer2_bmap_next_key()`, `hammer2_fiemap_scan()` and
`hammer2_seek_yield()`, took two continuation-line indents and one
`return (x);` with them. No category is new.

1,655 to 1,656 with `hammer2_seek_walks()`, the walk's guard, which the
debug build's `seek_scanall` parameter turns off so a test can compare
the walk with the scan on one file: one more `return (x);`. No category is
new.

1,656 to 1,659 with the first audit round's fixes to the seek: the walk's
depth argument, `hammer2_xops.c:2070`, is a continuation-line indent; the
debug build's `seek_walked` count gives `hammer2_seek_walks()` a second
`return (x);`; and the chunked scan's fatal-signal check returns a positive
`EINTR` at `hammer2_vnops.c:3111`, which is the module's errno convention
and is negated at the VFS boundary like every other. No category is new.

1,659 to 1,661 with the seek's vote on several MASTERs
(`hammer2_seek_vote()`): `HAMMER2_SEEK_COUNT()`, the debug build's walk
and fallback counts, is `((void)0)` without `HAMMER2_LOCKDEBUG`, its
argument unused, the form of the hold helper's macro, and the vote's
frontend functions net one more `return (x);`. No category is new.

1,661 to 1,662 with the space check judging a refusal again on the exact
dirty sum (`hammer2_enospace_dirty()`), which nets one more `return (x);`.
No category is new.

1,662 unchanged when the masters' disagreement became EIO, with one hit
moved between rows of a category the list already holds:
`hammer2_error_to_errno()` returns a positive `EIO` for
`HAMMER2_ERROR_EDEADLK` where it returned a positive `EDEADLK`, so the
`-EDEADLK` row goes and the `-EIO` row reads 16 (decision C of
`doc/CLUSTER_PROTOCOL_DESIGN.md`; `doc/README.porting.md`, "A key the
masters disagree on").

1,662 to 1,667 when a write in flight was told from a disagreement: the
prototypes of `hammer2_write_sample()` and `hammer2_write_wait()` in
`hammer2.h` add four unnamed arguments, the port's prototype style, and
the two functions net one more `return (x);`. Each memory barrier they
and `hammer2_writepages()` add carries its comment, which checkpatch
asks for. No category is new.

1,667 to 1,663 when the order replaced that count (`doc/README.porting.md`,
"A key the masters disagree on"): the two prototypes go with their four
unnamed arguments and one comes in with one, `hammer2_xop_order_init()`;
the two functions go with two `return (x);`; and the declaration of the
debug build's `xop_gap_desc` string parameter adds one continuation
indent. No category is new.

1,663 to 1,668 when the lookups began to rerun by their target
(`doc/README.porting.md`, the same section): the three prototypes added to
`hammer2.h`, `hammer2_xop_order_release()`, `hammer2_xop_rerun_begin()` and
`hammer2_xop_rerun_end()`, carry four unnamed arguments between them, and
`hammer2_xop_rerun_begin()` returns `(ip)`. No category is new.

1,668 to 1,667 when the rerun took a NOFS scope on a hit: the `if` above
`hammer2_xop_rerun_begin()`'s `return (ip);` gained braces, and checkpatch
no longer reports that line, which did not change; the count was read by
running the checker on the file before and after. No category is new.

1,667 to 1,677 when a block smaller than its folio came to be filled once
for every element (`doc/README.porting.md`, "A key the masters disagree
on"): the prototypes of the fill and of the write XOP's block, less those
of the per-element assembly they replace, add six unnamed arguments net
and three continuation indents net on second parameter lines, and the
release form of the debug build's fill counter, `HAMMER2_FILL_COUNT(v)`,
expands to `((void)0)` and leaves its argument unused, since the counter
exists only in the debug build. No category is new.

1,677 to 1,677, one hit each way, when the pass-end flush moved its
re-flag inside its own transaction: the debug build's
`hammer2_sync_interflush_run()` adds the BSD continuation indent on its
second parameter line, and `hammer2_sync_flush()`'s closing `return
(error);`, unchanged, stops being reported once the done-list census's
`if` block sits above it where `hammer2_trans_done()` sat; both read by
running the recorded checker on the file at HEAD and in the tree. No
category is new and nothing was fixed rather than baselined.

1,677 to 1,678 when `fsync` came to commit the PFS
(`doc/README.porting.md`, "fsync commits the PFS"): the commit concurrent
callers share, `hammer2_fsync_commit()`, returns `return (error);`. No
category is new and nothing was fixed rather than baselined.

1,678 to 1,679 when the freeze protection in `fsync` came to cover
upstream's inode flush as well as the commit: `hammer2_vop_fsync()`'s
closing `return (error1);`, unflagged while a closing brace sat above it,
is flagged once `sb_end_intwrite()` does, which running the recorded
checker on both versions of the file shows. No category is new and
nothing was fixed rather than baselined.

1,679 to 1,680 when the volume flush came to push dios held in the
port's own buffer: the prototype of `hammer2_io_push_bufs()` in
`hammer2.h` leaves its argument unnamed, as every prototype in that file
does by the BSD style the tree keeps. No category is new.

1,680 to 1,681 when the mapped write's fault came to print each verdict
with the dirty count it was judged on: `hammer2_enospace_dirty()` takes
that count's pointer on a second parameter line, with the BSD
continuation indent the file's other wrapped definitions carry, which
running the recorded checker on both versions of the file shows. No
category is new.

1,681 to 1,682 when the reserve check came to judge a close admission
again on the exact sum: `hammer2_bdi_dirty_bytes()` returns a cheap
read's error bound through a pointer on a second parameter line, with the
same BSD continuation indent. No category is new.

1,682 to 1,684 when the reserve check came to count a cluster's dirty
pages on every device it masters: `hammer2_pfs_dirty_bytes()` wraps its
parameters with the BSD continuation indent and returns `return (best);`,
as the file's other functions do. No category is new.

1,684 to 1,682 when the PFS create ioctl came to hold `hammer2_mntlk`
across its lookup and its transaction: its two `return (EINVAL);` and its
`return (EEXIST);` became assignments followed by `goto unlock;`, three
rows fewer, and the label returns `return (error);`, one row more. The
errnos stay positive inside the module, by the core's convention. No
category is new.

1,682 to 1,684 when the debug build came to count what stage 2 of a PFS
sync does about the root: two of its `module_param_named()` calls wrap
onto a second line with the BSD continuation indent, as the file's other
wrapped parameters do. No category is new.

1,684 to 1,685 when a readahead window's block came to be read by one
strategy read: the helper that copies one folio's share of the block
takes its arguments over two lines, the second with the BSD continuation
indent. No category is new.

1,685 to 1,686 when `->fadvise` came to count a `WILLNEED` on its inode:
`hammer2_fadvise()` hands every other advice to `generic_fadvise()` in
one more `return (x);`. No category is new.

1,686 to 1,694 when a failed device write came to stop its volume and
`fsync` to read the PFS's own error sequence: two prototypes in
`hammer2.h` with unnamed arguments, five between them, the two
`__inline` helpers that say whether a device or a PFS is in error,
written as the header's other inline helpers are, and one more
`return (x);`. No category is new.

1,694 to 1,695 when `hammer2_pfs_in_error()` came to read its devices
inside an RCU read section: it returns from one place, after the
unlock, and that `return (r);` is counted where the two constant
returns it replaced were not. No category is new.

1,695 to 1,700 when the frontend's other looks at a slot's device went
through `hammer2_pfs_bdev()`: its prototype and the debug hold's in
`hammer2.h`, each with one unnamed argument counted, the hold's macro,
whose two arguments go unused where the debug build is off, as
`HAMMER2_DEBUG_HOLD()`'s do, and one more `return (x);`. No category is
new.

1,700 to 1,702 with `hammer2_pfs_slot_is_conn()` in `hammer2.h`, which
the synchronization pass and `hammer2_remote_has_slot()` ask a slot
through: one more `__inline` and one more `return (x);`, the form of
`hammer2_pfs_in_error()` above it. `hammer2_remote_has_slot()` went
back to two constant returns and its file's count did not move. No
category is new.

1,702 to 1,704 when `hammer2_sync_pass_snap()` came to delete a
snapshot an earlier pass's delete had left: the line it prints is one
more string split across two lines, as the pass's other lines are, and
the pass put off while the lock is held is one more `return (x);`. The
lookup by cluster id replaced the lookup by name return for return. No
category is new.

1,704 to 1,707 with `hammer2_chain_setmodified()`, which sets a chain's
`MODIFIED` flag and leaves the chain counted once for the flag's two
setters: its prototype in `hammer2.h` is one more unnamed argument and
its first and last returns two more `return (x);`, the one inside its
loop not being counted by the checker. No category is new.

1,707 to 1,709 with lever 2's capture: the seventh argument of
`hammer2_pfs_snapshot()` is unnamed in its `hammer2.h` prototype, as
that header's prototypes are, and the helper that reads the source
PFS's two queues returns `return (x);`. No category is new.

1,709 to 1,714 with lever 2's leg controls, which the debug build alone
compiles: the prototypes of the two helpers that spend and hold on
`sync_veto_hook` are four more unnamed arguments, and the first helper's
returns one more `return (x);`. No category is new.

1,714 to 1,717 with lever 2's pruned-pass shape, which the debug build
alone compiles: `hammer2_sync_setflush()` gains a `hammer2.h`
prototype with its argument unnamed, and the `sync_freeze` parameter's
set and get handlers each return `return (x);`. No category is new.

1,717 to 1,743 with lever 2's skip: the pruning lookup and next are
declared in `hammer2.h` with their seven arguments unnamed (fourteen
rows), those two prototypes and the four definitions in
`hammer2_chain.c` continue their argument lists on lines indented by
four spaces (ten), and the `syncsnap: ranges` line and the line for a
range a slave chain overlaps each split their format across two lines
(two). No category is new.

1,743 to 1,747 with lever 2 over the wire: the candidate's
out-parameter is added to `hammer2_remote_snapshot_take()`'s prototype
in `hammer2.h` unnamed (one row), and to that function's and
`hammer2_remote_snapshot()`'s definitions on a new line indented by
four spaces (two); `hammer2_remote_prune_tid()` returns with
`return (x);` (one). No category is new.

1,747 to 1,749 with the inode-set ioctl's refusal of an unknown check
algorithm or compression method: two `return (EINVAL);`, the errno
positive inside the module as everywhere else in it. No category is new.

1,749 to 1,750 with `REMOTE_REP`'s refusal on a read-only device: one
`return (EROFS);`, as `REMOTE_ADD` and `_DEL` already answer. No category
is new.

1,750 to 1,760 with the writing ioctls' refusal of a device in error: ten
`return (EIO);`, one beside each read-only refusal. No category is new.

1,760 to 1,773 with the lease record's two functions in
`hammer2_remote.c`, their prototypes in `hammer2.h` and the level's
debug print in `hammer2_synchro.c`, all in the tree's BSD style:
unnamed prototype arguments, continuation lines indented by spaces,
a split format string and `return (x);`. No category is new.

1,773 to 1,782 with the lease grant in `hammer2_remote.c`, its
prototype in `hammer2.h` and its debug-build parameter in
`hammer2_vfsops.c`: two unnamed prototype arguments, one continuation
line indented by spaces, two `return (x);`, and two `EIO`, an `ENOENT`
and an `EROFS` returned positive inside the module. No category is new.

1,782 to 1,787 with the debug build's `fail_cache_flush` in
`hammer2_vfsops.c` and `hammer2_dev_flush_failed()`, which marks the
device on a failed cache flush, with their prototypes in `hammer2.h`:
three unnamed prototype arguments, one `return (x);`, and one `EIO`
returned positive inside the module. No category is new.

1,787 to 1,789 with the lease grant's bound on how far one grant may move
a term, in `hammer2_remote.c`: one `return (x);` and one `ERANGE`
returned positive inside the module, the first `ERANGE` the
positive-errno category counts.

1,789 to 1,813 with the lease commands, LEASEREC and LEASETERM, in
`hammer2_remote.c`, and `hammer2_link_binds_key()` in
`hammer2_iocom.c`: twelve unnamed arguments in the new prototypes in
`hammer2.h`, seven continuation lines indented by spaces, and five
`return (x);`. No category is new.

1,813 to 1,824 with the election, `hammer2_lease_elect()` in
`hammer2_remote.c`, and the lookup of its PFS by ticket after each ask:
one unnamed argument in its prototype in `hammer2.h`, three continuation
lines indented by spaces, five `return (x);`, and one `EBUSY` and one
`ENOENT` returned positive inside the module. No category is new.

1,824 to 1,826 with the read-write mount that asks for the term: in
`hammer2.h` three unnamed arguments are new, in the prototypes of
`hammer2_lease_member()` and `hammer2_remote_detach_why()`, and one is
gone, since `hammer2_lease_elect()`'s prototype with its new flags
argument no longer draws the warning. No category is new.

1,826 to 1,825 with the replica's mount: `hammer2_lease_member()`'s
prototype in `hammer2.h` gains an unnamed argument, and two
`return (error);`, unchanged, at the ends of `REMOTE_ADD` and
`REMOTE_DEL` in `hammer2_ioctl.c` no longer draw the warning now that a
block precedes each. No category is new.

1,825 to 1,826 with the local join: `hammer2_pfsalloc()`'s refusal of a
member's second element returns with one `return (pmp);`, while the
election's refusal of two local masters and pfs-create's of a member's
cluster id leave by their functions' own exits. No category is new.

1,826 to 1,828 with the member's own thread: `hammer2_lease_thr_start()`'s
prototype in `hammer2.h` draws an unnamed argument, and the member test's
slot, factored out as `hammer2_lease_slot()`, returns it with one
`return (i);`. No category is new.

1,828 to 1,829 with the replica's refused live pass:
`hammer2_sync_pass_live()` returns with one `return (0);` on a lease
replica, and its other return and the four call sites it replaces draw
what they drew before. No category is new.

1,829 to 1,830 with the replica's commit: `hammer2_fsync_commit()`'s
prototype, moved to `hammer2.h` for the sync thread, draws an unnamed
argument. No category is new.

1,830 to 1,839 with the replica's `VERIFIED`: `hammer2_lease_verified()`'s
prototype draws three unnamed arguments, the credit's and the sender's
continuation lines two, their returns three `return (x);`, and the
credit's refusal one `return (EALREADY);`. That last is the recorded
errno convention under an errno the message had not named before, and
the site runs: the `H2_LEASE_VSKEW` control drives it.

1,839 to 1,844 with the holder's `fsync` wait: `hammer2_lease_ack_wait()`'s
prototype draws two unnamed arguments and `hammer2_fsync_commit()`'s
new ticket argument one, and two of the wait's returns are
`return (x);`, the tree's BSD style in code this port wrote.

1,844 to 1,850 with the device gate for a frozen PFS: the prototypes of
`hammer2_pfs_wbegin()` and `hammer2_pfs_wend()` draw three unnamed
arguments, `hammer2_ioctl_wbegin()`'s continuation line one, the gate's
returns one `return (x);` and two `return (EBUSY);`, the
recorded errno convention, each driven by the frozen cell (the ioctl
refused busy). The sync thread's pass, put in braces under the gate,
takes one hit out of `braces {} are not necessary`. No category is new.

1,850 to 1,852 with the holder's `syncfs` wait: `hammer2_sync_fs()`
splits into a body and a caller that waits, and
`hammer2_sync_filesystem()` copies `sync_filesystem()` for the module's
own syncs; their returns add two `return (x);`, the tree's BSD style in
code this port wrote. No category is new.

1,852 to 1,858 with the holder's reserve reading its replica's room
(F1): the new `hammer2_lease_enospace()` and the `key_end` argument of
`hammer2_lease_ask()` add four unnamed prototype arguments, and the
credit's longer signature and the helper's add two continuation lines
indented four spaces, KNF as the rest of the port's definitions. No
category is new.

1,858 to 1,861 with a promoted write's commit run without a lease
holder's wait: `hammer2_fsync_file()` takes the vop's body, its
prototype and the write path's call add two continuation lines, and
the vop left to wait on the ticket one `return (x);`. No category is
new.

1,861 to 1,871 with the lease renewal (row 8c, part a): the
declarations of `hammer2_lease_holder_set()` and
`hammer2_lease_renew_serve()` add five unnamed prototype arguments, the
new functions four `return (x);`, and the reply record's static
assertion one continuation line indented four spaces, KNF as the rest of
the port's definitions. No category is new.

1,871 to 1,874 with the lease holder's bound (row 8c, part b): the age
a lapse line prints and the refusal arm of the replica's renewal callback
add two `return (x);`, and the debug build's `lease_renew_hold_ms` one
continuation line indented four spaces, as the lease parameters declared
beside it. No category is new.

1,874 to 1,882 with the voter's wait (row 8c, part c): two new
definitions' continuation lines indented four spaces, three `return (x);`
in the wait, the promise's test and the holder's refusal, two `EAGAIN`
and one `EINTR` returned positive by the module's errno convention, which
the VFS boundary negates. No category is new.

1,882 to 1,883 with lever 2's audit (N8d): the debug build's
`hammer2_sync_prune_alter_key()`, whose argument continuation is indented
four spaces as `hammer2_sync_narrow_alter_key()`'s beside it. No category
is new.

1,883 to 1,894 with the snapshot deferral's repoint: four unnamed
prototype arguments (`hammer2_inode_repoint_deleted()`'s declaration in
`hammer2.h`, the tree's style), two continuation lines indented four
spaces, two quoted strings split (the deferral's mismatch and repoint
lines), one `return (x);`, and an `EAGAIN` and an `ENOENT` returned
positive by the module's errno convention. No category is new.

1,894 to 1,898 with the live deferral's try of a held inode: one
`return (x);` (`hammer2_inode_get()`'s `NULL` for a caller naming its
element), two quoted strings split (the deferral's held line), and one
macro argument unused (a non-debug stub of the hold's knob, the tree's
pattern for compiled-out debug calls). No category is new.

1,898 to 1,901 with step 7b's term check at the level record: one
unnamed argument in `hammer2_lease_record_level()`'s prototype
(`hammer2.h`, the tree's style), one `return (ESTALE);`, and that
`ESTALE` returned positive by the module's errno convention, the class's
first `ESTALE` row. No category is new.

1,901 to 1,902 when the snapshot pass's lease row moved to an
out-of-line helper to keep it off the pass's KASAN frame: one
continuation line, the helper's prototype wrapped at four columns as
the tree wraps every other. No category is new.

1,902 to 1,913 with the lease holder's shutdown state (row 8,
increment 1): one unnamed argument in `hammer2_lease_down()`'s
prototype and one `__inline` on `hammer2_pfs_refuses()` beside the
`hammer2_pfs_in_error()` it wraps (`hammer2.h`, the tree's style), seven
`return (x);` (two in the fault wrappers), one continuation-line indent, and the `ENOMEM`
`hammer2_lease_holder_set()` now returns positive by the module's errno
convention. No category is new.

1,913 to 1,915 with the readlink refusal on the same row: one
`return (x);` and one continuation-line indent in `hammer2_get_link()`'s
parameter list, the tree's style. No category is new.

1,915 to 1,937 with the promotion's rollback (row 8, increment 2):
seven unnamed arguments in the prototypes of
`hammer2_pfs_raise_tid_cut()` and `hammer2_lease_p3_answer()`
(`hammer2.h`, the tree's style), nine `return (x);`, four
continuation-line indents, and an `EBUSY` and an `ENOENT` the rollback
returns positive by the module's errno convention. Four memory barriers
without a comment and an assignment inside an `if` were fixed at their
lines rather than baselined. No category is new.

1,937 to 1,938 when the lease commit came to read its own device: the
device's lookup answers `ENOENT` positive by the module's errno
convention when the PFS has no local device. No category is new.

1,938 to 1,953 with rule 2's demotion and the registration retry. Four
more `return (x);`, two in `hammer2_lease_source_rec()` and two in the
demotion's arms of `hammer2_sync_pass_snap()`; two more continuation
lines net (three added, in `hammer2_lease_source_rec()`, its prototype
and `hammer2_sync_lease_rec()`, and one gone); eight unnamed prototype
arguments, in the two new declarations in `hammer2.h`; and one
`ENOTCONN` answered positive by the module's errno convention, for a
source slot with no connection device. No category is new.

1,953 to 1,956 with the election's `fail_lease_at`. Two unused macro
arguments, `phase` and `want`, in the empty `HAMMER2_LEASE_FAIL_AT()`
that a build without `HAMMER2_LOCKDEBUG` gets, as the other debug-only
macros there have, and one continuation line, the parameter's
declaration in `hammer2_vfsops.c`. No category is new.

1,956 to 1,957 when a lease holder's `fsync` came to read its idle
compare again after each credit. One more `return (x);`, in
`hammer2_lease_acked_root()`, the tree's BSD style. No category is new.

1,957 to 1,962 when a source's snapshot came to be refused unless its
device committed. Three unnamed prototype arguments, in the declarations
of `hammer2_vfs_sync_dev()` and `hammer2_lease_dev_error()`, and two more
`return (x);` net, the tree's BSD style. No category is new.

1,962 to 1,965 when a lease holder's idle test came to read its root's own
fields. Two unnamed prototype arguments and one continuation indent, in
the declaration of `hammer2_sync_root_meta_differs()`, which the holder
now shares with the replica's pass. No category is new.

1,965 to 1,966 when a lease holder's clean remount read-only came to
release its term: the unnamed argument of `hammer2_lease_release()`'s
prototype. No category is new.

1,966 to 1,970 when a device came to hold one connection per other
member: the `hammer2_peer_t` typedef beside the core's own, an unnamed
prototype argument and two BSD-style returns. No category is new.

1,970 to 2,004 when the lease came to hold over N members: thirteen
continuation indents, eleven `return (x);` and three unnamed prototype
arguments, the tree's BSD style, one assignment in a condition, and six
errnos net answered positive by the module's convention, `ENOENT`,
`EALREADY`, `EEXIST`, `EIO`, `ENOMEM`, `ENOSPC` and `EROFS` one more each
and `EBUSY` one fewer. No category is new.

2,004 to 2,011 when a SLAVE beside a lease came to follow its holder:
two unnamed prototype arguments, three continuation indents and two
BSD-style returns. No category is new.

2,011 to 2,016 when a voter came to compare its own record and a pass to
compare content after a missed term: the two unused arguments of a debug
macro's empty form, one assignment in a condition in the function behind
it, and one continuation line counted twice for its spaces. No category is
new.

2,016 to 2,017 when the lease came to read the boot clock: the one
BSD-style return of `hammer2_lease_now()`. No category is new.

2,017 to 2,018 with the hold on a transaction's abort: the debug build's
`dmsg_abort_hold_ms`, one continuation line indented four spaces, as the
parameters declared beside it. No category is new.

2,018 to 2,019 when a removal came to have its own test of the reserve: the
one BSD-style return of `hammer2_remove_refused()`. No category is new.

2,019 to 2,020 with the pass's test for room behind its idle test, where it
gives a device back before its BSD-style return. No category is new.

2,020 to 2,022 when growfs came to clear a header copy through the device's
page cache: one `return (EIO)` for a folio smaller than a copy, which is a hit
in two rows. No category is new.

2,022 to 2,025 with a request's test of its link and its transaction made under
one hold: the return of `kdmsg_msg_alloc_open()`, and one indented continuation
line for each of the two debug holds that aim a run at it. No category is new.

2,025 to 2,078 with what a member reads again after another host wrote, the
members that join, leave and are replaced, and the files that came before a
term: eighteen unnamed prototype arguments, twenty-six BSD-style returns,
seven continuation lines counted for their spaces, and an `EBUSY` and an
`ESTALE` in the module's own sign. No category is new. A `kzalloc()` with
`sizeof` was a new one, and is the `kzalloc_obj()` the rest of the tree uses.

2,078 to 2,087 with a renewal for each lease cluster of a link and what two
clusters on one host asked for: four more BSD-style returns, and five
indented continuation lines of prototypes. No category is new.

2,087 to 2,096 with the snapshot request made without the mount lock: BSD-style
returns and indented continuation lines of the new function. No category is
new.

2,096 to 2,105 with a lease member's step back to its holder, the reread of
mapped files and the shutdown outside the link's locks: four BSD-style
returns, two `EAGAIN` in the module's own sign, two indented continuation
lines and an unnamed prototype argument. No category is new.

2,105 to 2,106 with what the review of those three found: one BSD-style
return. No category is new.

2,106 to 2,107 with a recovery that fails refusing the mount: one `EIO` in the
module's own sign. No category is new.

2,107 to 2,111 with the changes a full volume refuses and the 32-bit listing:
two BSD-style returns and two parameter lines indented by four spaces. No
category is new.

2,111 to 2,122 with what the review of those changes found: four prototype
arguments without a name, four parameter lines indented by four spaces and
four BSD-style returns, and one positive errno return fewer, the delete by a
name no list has ending in one return. No category is new.

2,122 to 2,123 with a block's write reading its file's check setting once: the
argument that carries the reading puts `hammer2_assign_physical()`'s prototype
on a third line, indented by four spaces as its second. No category is new.

2,123 to 2,124 with emergency mode leaving shared blocks alone: the test it
asks, `hammer2_chain_twin()`, is `static __inline` as the carried file's other
helpers are. No category is new.

2,124 to 2,126 with a truncation cutting the page cache under the invalidate
lock: two continuation lines indented by four spaces, the second line of
`hammer2_block_dirty()`'s definition and of the debug hold's
`module_param_named()`. No category is new.

2,126 to 2,128 with a data block resized in one allocation: two more
`return (x);`, the tree's BSD style. No category is new.

2,128 to 2,130 with the callers that read an inode's chain testing its error:
one more `return (x);` and one more assignment inside an `if`, the core's own
form. No category is new.
2,130 to 2,133 with the next inode number read as an element joins: two
unnamed prototype arguments and one parenthesized `return`.
2,133 to 2,135 with a lease member known by its link's key: two more
`return (x);`. No category is new.

2,135 to 2,137 with a bulkfree removing the files a crash left with no name:
one typedef more, for the list the scan hands to the ioctl, and one prototype
argument.

2,137 to 2,138 with the volume header's block taken unread: the
parenthesized `return` of `hammer2_volhdr_folio()`.

2,138 to 2,311 with the speed series. In code the series wrote, the tree's own
BSD style: 68 prototype arguments without a name, 36 parenthesized `return`s,
51 lines continued with four spaces, one `EIO` and one `ENOMEM` returned
positive, one typedef and one `static __inline`. Two are the checker's reading
of a macro: the kernel's `DEFINE_READAHEAD()` in `hammer2_io.c`, a declaration
it takes for a statement, and `HAMMER2_XXH_ROUND()` in `hammer2_xxhash.h`,
whose value is an `asm` statement and can take no parentheses. A macro of `hammer2_rb.h` written as that file's others are adds one
line continuation and one space ahead of a tab. Four categories are new, two
hits each, and trailing statements gain two, all ten from one place:
`hammer2_spin_ex()` and `hammer2_spin_unex()` choose the plain or the shared
spin lock by the type of their argument with `_Generic`, whose `default:` the
checker reads as a `switch` label and whose `*:` as an operator.

2,311 to 2,370 with the second half of that series: 35 prototype arguments
without a name, 13 parenthesized `return`s and nine lines continued with four
spaces. The `switch` in `hammer2_chain_create_indirect()` stands behind an
`else`, so that the carried text below it keeps its indentation. One macro of
`hammer2_xxhash.h` takes an argument it does not use.

2,370 to 2,371 with the copy that knows its master: `hammer2_sync_root_btime()`
returns a parenthesized value, as this tree writes it.

2,371 to 2,404 with the second speed series: fourteen prototype arguments
without a name, thirteen lines continued with four spaces and two parenthesized
`return`s. Four are macros of the vector code: three take an argument they do
not use, and `HAMMER2_XXH_SUM()` is `asm` text, which can take no parentheses.

2,404 to 2,412 with the writes of a file changed in pieces and the first windows
of whole blocks: one prototype argument without a name, three lines continued
with four spaces and four parenthesized `return`s.

2,412 to 2,416 with a commit's one wait: three prototype arguments without a
name and one parenthesized `return`.

2,416 to 2,422 with the shorter sync of many files: one prototype argument
without a name, four lines continued with four spaces and one parenthesized
`return`.

2,422 to 2,429 with a seek walked in the calling thread and a window's entries
taken in a row: three prototype arguments without a name, one line that begins
with spaces and three parenthesized `return`s.

2,429 to 2,437 with the fourth series: four prototype arguments without a
name, two lines that begin with spaces and two parenthesized `return`s.

2,437 to 2,460 with the compression series: eight prototype arguments without
a name, seven lines that begin with spaces, three parenthesized `return`s,
four arguments of macros that stand in for a function a build leaves out, and
one macro that holds a list of assembler operands.

2,460 to 2,471 with the sixth series: seven prototype arguments without a name,
four `__inline` helpers in the header beside the ones already there and one line
that begins with spaces, less one positive `ENOMEM`.

2,471 to 2,489 with the save beside a busy disk: nine prototype arguments
without a name, one `__inline` helper in the header beside the ones already
there, three lines that begin with spaces and five parenthesized `return`s.

Two unnamed prototype arguments with `hammer2_dev_unread()`, which stops a
volume whose waiting change cannot be put into the tree. No category is new.

The count reached 894 first, with twelve hits including one `return of an
errno should typically be negative`. That hit was read as the recorded
errno convention arriving at a new call site, which is a claim that the
site runs, and it did not: `hammer2_ipdep_init()` checked `hmalloc()` for
NULL under `M_WAITOK`, which `malloc(9)` cannot return, so the branch and
its `ENOMEM` were unreachable. Restoring the `M_WAITOK` contract in the
shim removed the branch, the category and two `return (x);` with it. A
new checkpatch category is worth reading as a question about the code
before it is written down as a property of it.

891 to 898 when `hammer2_igetv()` was written against `iget5_locked()`:
four `return (x);`, one start-of-line space, one `EINVAL` and one
`ENOMEM`. No category is new and nothing was fixed rather than
baselined.

898 to 902 when `hammer2_vfsops.c` gained the module entry, the globals
and the tunables: 267 lines for 4 hits, all four `return (x);`. No
category is new and nothing was fixed rather than baselined. The absence
worth naming is the errno row, which did not move: the Linux half of this
file returns to the VFS, so its errnos are negative already and
`checkpatch.pl` has nothing to say about them. The row that keeps growing
is the carried core's convention meeting the boundary, not a habit of this
port's own code.

The `ENOMEM` row is worth reading against the paragraph above it, which
records the same row arriving and being removed hours earlier. There it
was unreachable, a NULL check under an `M_WAITOK` allocation that cannot
return NULL. Here it is reachable: `iget5_locked()` returns NULL when it
cannot allocate, and the caller has to say so. Same category, opposite
verdict, and what separates them is whether the failure can occur rather
than whether the code handles it.

One more row is a deliberate port decision rather than a carried idiom:
`Avoid logging continuation uses where feasible`, at one hit, is
`pr_cont` in `hammer2_os.h`. checkpatch is right that new code should not
use it. The core builds one log line out of several calls, which is what
a BSD kernel `printf` does and what `pr_info` cannot do, so the choice is
between a continuation and splitting every such line in two while
dropping the second half's prefix. It carries a `DEFER` naming its
upgrade: build the line in a buffer and emit it once, which is a core
edit and waits for a reason.
It is also the signature a 7.1 distribution `checkpatch.pl` produced against
the old baseline, which the gate reported as a version mismatch rather than a
style regression.

902 to 906 when the teardown path was carried: 221 lines for 4 hits,
and all four are upstream's own text rather than this port's. One is a
`typedef` upstream wrote, `hammer2_mntlist_t`. One is a repeated word,
`to to` in `hammer2_unmount_helper()`'s comment, which is upstream's
typo and stays because editing a carried comment to satisfy a checker is
the trade this port does not make. A one-line `grep` for `to to` does
not find it, because the two words sit either side of a line break;
the checker's own report is what locates it. The other two are the BSD
start-of-line indent and a
split quoted string.

906 to 911 when the device half of the mount path landed: 476 lines
for 5 hits, one per 95 and the sparsest batch yet, which is what a
carried function looks like when the parts this port rewrote are comment.
Three are a quoted string split across lines, one is the BSD
continuation indent on the file's first forward declaration, and the
fifth is a repeated word, `inode` in upstream's note about the two
directions of locking. That is the second repeated word in two commits
and it has the same shape as the first: the two words sit either side of
a line break in a comment upstream wrote, so no one-line `grep` reaches
it and no edit to it would be this port's to make. No category is new
and nothing was fixed rather than baselined.

911 to 913 when `hammer2_strategy.c` landed and the module first linked:
131 lines for 2 hits, both on one line. `hammer2_vfs_sync_pmp()`'s floor
returns `EOPNOTSUPP`, which draws the BSD `return (x);` finding and the
positive-errno finding at once. Both are the port conventions this file
records rather than defects, and the new file drew nothing else: it is
this port's, so it was written to the house style from the start, and the
only carried thing in it is a nine-line loop.

913 to 919 when upstream's `hammer2_recovery()`,
`hammer2_recovery_scan()` and `hammer2_fixup_pfses()` were carried into
`hammer2_vfsops.c`: 250 lines for a net 6 hits. Four are `return (x);`,
two are the four-space continuation lines BSD style uses for a wrapped
prototype and a wrapped argument list, and one is the `break` after a
`return` in the recovery scan's type switch, which upstream writes and
which a carry keeps. One went the other way, a split quoted string
removed with the placeholder the carry replaced. Every category is one
this file already records, and nothing in a carried function was
reformatted to lower a count.

919 to 920 when `hammer2_os.h` gained a second version guard, for
`inode_state_read_once()`. The category is `LINUX_VERSION_CODE should be
avoided, code should be for the version to which it is merged`, which the
floor check already draws, and it is the same answer: a port carried
across a range of releases cannot be code for one version, and the guard
is what keeps the range honest. On submission, where the tree is code for
the version it is merged to, both go.

920 to 922 when `hammer2_vnops.c` arrived. Two hits, `return is not a
function, parentheses are not required` and `please, no spaces at the
start of a line`, both categories this file already records as the BSD
style the whole tree converts in one pass or not at all. A new file
written in that style adds to these counts by existing, which is the
expected direction and the reason the baseline is a set rather than a
ceiling.

The checker moved from v7.2 to v7.3-rc1 with the kernel of record, and the
deviation set did not move with it: 924 hits before and after, no category
gained or lost a single finding. The two checkers differ in size and hash,
so the baseline had to be regenerated to record which one produced it, but
nothing about this tree reads differently to the newer one. The move from
v7.3-rc1 to v7.3-rc4 on 2026-09-26 moved less than that: the two tags
carry the same `checkpatch.pl` byte for byte, the same `sha256`, so only
the baseline's name line changed and the count stayed at 1142. The move
from v7.3-rc4 to v7.3-rc5 on 2026-09-29 was the same kind again: those two
tags carry the same checker as each other, so once more only the baseline's
name line changed and the count stayed at 1145, where the milestones below
had left it.

The move from v7.3 to v7.4 with the kernel of record on 2026-12-21 changed
the checker, a different file with its own `sha256`, and not what it reads
in this tree: run over the same tree, the v7.3 and v7.4 checkers report the
same 63 rows and 1,957 hits, so the baseline's two header lines changed and
nothing under them.

1118 to 1120 when the debug build gained its list of every chain and
the print of what is left at the unload: one BSD continuation indent on
the list head's initializer and one quoted string split across lines,
a print of seven fields that does not fit one. No category is new.

1137 to 1140 when readahead workers landed: one unnamed argument, the
`->readahead` prototype in the tree's BSD style, and two quoted strings
split across lines, the warning the last drop prints when it has spun
a second on a stranded lock, whose text does not fit one. The work
item's allocation took `kmalloc_obj()` when the checker asked, since
that is a line this port wrote. No category is new.

1143 to 1145 when `->fiemap` and `->freeze_fs` landed: two `return is not
a function`, the tree's BSD style on the two refusals `hammer2_fiemap()`
has, one for a real bmap error and one for a filled extent array. No
category is new, and nothing was fixed rather than baselined: FIEMAP is
this port's own, since no BSD port carries the vop, and the freeze vops
are marked `XXX` for the same reason.

1142 to 1143 when `->fallocate` landed: one `return is not a function`,
the tree's BSD style on the one `return (x);` in the mode switch's
refusal of `FALLOC_FL_COLLAPSE_RANGE`. No category is new, and nothing
was fixed rather than baselined: the operation is this port's own, since
no BSD port carries a fallocate vop, and its Linux-only lines are marked
`XXX` where they decide something the format did not.

1145 to 1160 when the file-handle surface landed: eleven `return is not a
function`, the tree's BSD style on the new file's `return (x);`, and four
`no spaces at the start of a line`, the same BSD continuation indent used
for the multi-line prototypes and calls. No category is new, and nothing
was fixed rather than baselined: `hammer2_export.c` is this port's own,
the Linux `export_operations` surface, which no BSD tree has in this
shape, and it is written in the style the whole tree is.

1135 to 1137 when writeback learned to write a split block once: one
`return is not a function`, the tree's BSD style on the refusal's one
`return (2);`, and one `no spaces at the start of a line`, the tree's
BSD continuation of the gather function's prototype. No category is
new.

1120 to 1135 when `hpanic` returned and every site got a way out:
fourteen of the fifteen hits are `return is not a function`, the tree's
BSD style on a new `return (x);`, and one is the unnamed argument of
the second definition of the macro, the one that returns. No category
is new.

1120 to 1118 when the chain and inode locks became the shim's own
primitive: the two `return (x);` of the rw_semaphore layout check went
with the check. Three hits were fixed rather than baselined, a memory
barrier and a `waitqueue_active()` each wanting its comment on the
line, and a single-statement macro in a `do {} while (0)`; and the
no-lockdep forms of the annotation macros were written to use their
arguments, so the `Argument 'X' is not used` count did not grow by
the nine they would have added. No category is new.

941 to 959 when LZ4 and ZLIB decompression landed: 18 hits over about 170
new lines. Eight are `return is not a function`, eight are the errno sign
and two are BSD continuation indent, and no category is new. The errno
hits are the recorded port decision rather than a finding, these two
functions being written to fail rather than to zero-fill, so they have
more return paths than most.

940 to 941 when `->statfs` landed: one hit, `return is not a function`,
which is the tree's deliberate BSD style and the largest category in the
baseline already.

925 to 940 when the read path landed across `hammer2_strategy.c`,
`hammer2_vnops.c` and `hammer2_inode.c`: 15 hits over about 200 new lines,
one per 13 and the densest batch so far, which is what a file of small
functions written in the tree's own style looks like when none of it is
carried. Seven are `return is not a function`, four are the errno sign,
two are unnamed prototype arguments and two are BSD continuation indent.
No category is new. The four errno hits are the recorded port decision
rather than a finding: errnos are positive inside the module by the core's
convention and the VFS boundary negates, so `hammer2_read_folio()` returns
`-error` while the completion beneath it returns `EIO`.

924 to 925 when `hammer2_mtx_upgrade_try()` in `hammer2_os.h` became a
real shared to exclusive transition rather than a predicate that could
never succeed. One hit, `return is not a function, parentheses are not
required`, which is the tree's deliberate BSD style and the largest
category in the baseline already.

922 to 924 when `hammer2_ondisk.c` gained the guard that chooses between
`bdev_file_open_by_path()` with the kernel's `fs_holder_ops` and the
`fs_bdev_file_open_by_path()` that replaced it. Two hits, both
`LINUX_VERSION_CODE should be avoided, code should be for the version to
which it is merged`, which is the same category and the same answer as
the two moves above: the guard is what lets one tree build across the
range it claims, and it goes on submission with the rest of them.

Three prototype-argument hits and one `return (x);` arrived with
`hammer2_register_sb()` and `hammer2_unregister_sb()` in
`hammer2_ondisk.c` and their declarations in `hammer2.h`, the code that
gives each mounted PFS its own claim on the device. They are the two
mechanical BSD-style rows below, written in the tree's own style so the
file stays one dialect, and they convert with the rest. One more
`LINUX_VERSION_CODE` hit came with them, the guard that makes the
registration a no-op below 7.3, and it has the same answer as the four
before it. The mount-time folio-size check in `hammer2_open_devvp()`
added one positive `EOPNOTSUPP`, which is the errno row's disposition,
and one `return (x);`. `hammer2_vfs_errno()` and its four call sites
added three more `return (x);`. The lockdep work added three prototype
arguments without names and one continuation line indented with spaces,
the BSD second-line indent the rest of the tree uses, and one more
`return (x);` in the class index helper. The carried sync brought one
`while ((depend = depend_next) != NULL)`, upstream's own loop, and took
away one positive `EOPNOTSUPP` with the floor it replaced. The carried
write side of `hammer2_strategy.c`, seven hundred lines of upstream,
brought nineteen continuation indents, one split string, one
`return (x);` and one comma operator, `dtmp = ..., mask = ...;` in
`hammer2_dedup_lookup()`, which is legal C that upstream wrote and stays
as carried. The folio-order assert in `hammer2_io.c` added one split
string and one continuation indent, in the shape of the assert beside it.
The buffered write path in `hammer2_vnops.c` and the recursive exclusive
lock in `hammer2_os.h` added five continuation indents and five
`return (x);` between them, all in the two mechanical rows below. The
guard that gives `->write_begin` and `->write_end` their first argument's
type, a `struct file` until v6.16 and a `const struct kiocb` from v6.17,
added one more `LINUX_VERSION_CODE` hit, the sixth, and two typedefs,
one per branch. The floor then moved to 7.3, the kernel of record, and
every version guard went with it: five `LINUX_VERSION_CODE` hits and
those two typedefs left the baseline, and the one hit that remains is
the `#error` that states the floor. `->setattr` and `->fsync`, with
the truncate and extend beneath them, added three continuation indents
and three `return (x);`; the create path, seven of each and three
unnamed prototype arguments; rename and link, three and one, and the detached-chain annotation
one unnamed argument.

The ioctl surface carried `hammer2_ioctl.c` in from the FreeBSD port,
eleven hundred lines of it, and moved the set by sixty-one hits. Two are
the SPDX pair every carried file adds. Twenty-three are `return (x);`,
one is a continuation line indented with spaces and one a split string,
all three the mechanical BSD rows below. The remaining thirty-four are
the errno sign, nineteen of them `EINVAL`, and they are the recorded port
decision rather than a finding: this file is the core's own dispatch, so
its errnos are positive and the boundary in `hammer2_vnops.c` negates
them. Two errno spellings are new to the baseline, `EBUSY` and `EROFS`,
which is the same row reaching call sites the port had not had before.
No other category is new and nothing was fixed rather than baselined.

Rate limiting `hprintf` moved it by one, a quoted string split across
lines, which is the mechanical BSD row below reaching one more site: the
replacement printk is longer than the one it replaces and the macro
cannot stay inside eighty columns on one line. The lock-debug facility
added beside it moved nothing. Its no-op form was written `(0)` first,
which produced seventeen hits of an unused function-like macro argument,
and it discards the argument explicitly instead, so the deviation is not
recorded and the code says what it does with it. A category that appears
because of how a macro is spelled is worth spelling differently rather
than baselining.

The free-space reserve check carried from the FreeBSD port on
2026-09-06 moved the `return is not a function` row by one, 213 to
214: its four returns are carried in the BSD style the rest of the
core uses, and a carried function is not restyled on its own.

The write-fault check on the full volume moved the same row by two,
214 to 216, on the same day: the fault handler and the mmap wrapper
around `generic_file_mmap_prepare()` return in the style of the file
they sit in, which is the tree's.

The dirty-chain throttle carried from upstream on 2026-09-06 moved the
`function definition argument` row by four, 408 to 412: its three
prototypes and the syncer's are spelled as `hammer2.h` spells every
prototype, unnamed, and a carried declaration is not restyled on its
own.

The guard naming a chain dropped by the task holding its lock moved the
same row by one again, for the same reason: the message names a chain
type and a key and does not fit on one line. Nothing else moved with
it, and the unmount report of the four allocation counters moved it once
more, for the same reason and with the same result.

The write path assembling a block around a folio smaller than it moved
three rows and the total by one, 1,111 to 1,110: the two decompressors
and the block decoder they now share put four BSD continuation lines
where there were two, and the decompressors returning a length rather
than filling a folio took three errno-sign returns away, two `EIO` and
one `ENOMEM`. Nothing was fixed rather than baselined and no category
is new.

The lockdep class registry that put the nesting level in the class
moved three rows by one: its lookup and the two helpers around it have
BSD continuations and unnamed prototype arguments, and return in the
style of the file, `hammer2_vfsops.c`. `kzalloc_obj()` is used where
checkpatch asks for it, and the two barriers around the registered key
carry the comment the checker wants on a barrier.

The scan bookkeeping carried from DragonFly's `tree.h` into
`hammer2_rb.h` moved the `__inline` row by one, 13 to 14: the helper
that takes a finished scan off the head is spelled as the two
`__inline` functions beside it are, and the header is carried.

The block buffer the DIO layer holds when the page cache cannot give
it a folio moved the total to 1,115: five returns in the style of the
file, four `return (x);` and one errno sign, in the two functions that
read and write the buffer through a bio and the two early returns the
`io_buf_only` parameter takes.

One new category is baselined rather than spelled away, which the rule
above otherwise argues against: two uses of `%px`, the unhashed pointer.
`%p` hashes, and the whole point of the two prints carrying it is to be
compared against the addresses an oops reports, which are raw; hashing
them would leave the reading unable to answer the question it exists for,
and it did answer it, matching a faulting address to the PFS freed two
lines earlier. Both sit behind `HAMMER2_LOCKDEBUG`, so a normal build
carries neither the print nor the pointer, and checkpatch cannot see
that. The category leaves the baseline with the knob.

The two prototypes the same facility adds moved the unnamed-argument row
by two and the parenthesized-return row by one, both of which are the
BSD style this tree keeps deliberately, reaching two more declarations.

The remount path moved it by three, all `return (x);`, and swapped one
errno row for another: `hammer2_access_devvp()` refused with `EACCES`,
which asked whether the mount's own file was opened for writing, and
refuses with `EROFS`, which asks whether the device is write-protected.
That row is the recorded errno convention, not a finding.

`hammer2_synchro.c` moved the total from 1,212 to 1,238, measured with the
checker whose sha256 the baseline records. Twenty of the 26 are that file
alone, DragonFly's text in a file no BSD port carries and none restyled:
four `#if 0` blocks, three assignments in a condition, three
single-statement braces, the three conditional indents of upstream's
unindented `if` bodies, two typedefs, two missing spaces before a
parenthesis, a split string, a space before a tab and the one missing SPDX
line every carried file brings. The other six are the change around it:
two more braces in the DragonFly lines restored in `hammer2_vfsops.c` and
`hammer2_admin.c`, the new prototype's unnamed argument, one continuation
indent and one `return (x);`, and the errno rows, all in the recorded
convention: `EINPROGRESS` and `ETIMEDOUT` gained the mappings upstream
has, and `pfs-create` lost one `EOPNOTSUPP` with the MASTER-only refusal,
a net of one. The type and subtype checks `pfs-create` gained after a
security review moved the `EINVAL` row by two more, to 1,240. Two
rows the first count showed were the shim's own and were fixed rather
than recorded: the channel parameters were `const volatile`, DragonFly's
spelling, where `READ_ONCE` already makes the one read that needs it, and
`wakeup()`'s barrier now says what it pairs with.

The fallocate fixes xfstests' generic/075 found moved the total to
1,239, one `return (x);` fewer: `FALLOC_FL_UNSHARE_RANGE` returned 0
before the size extend and now falls through to it. Nothing was added.

The table below is the dispositions, not the counts. It used to carry a
count column, and every row of it was stale within a commit or two: the
SPDX pair read 14 and 14 against a baseline of 15 and 15, the errno row
read 48 across 13 errnos against 50 across 14, and `return (x);` read 132
against 140. Nothing gated those numbers, because
`doc/checkpatch-baseline.txt` already holds them and
`script/test-checkpatch.sh` already fails when they move. A second copy of
a gated number is not a summary, it is a claim that goes wrong quietly, so
the counts are gone from here and the baseline is the only place that
carries them.

1,239 to 1,260 when `hammer2_ccms.c` and `hammer2_ccms.h` were carried,
323 and 177 lines: 21 hits, one per 24, which is the density a short file
of small functions has once the SPDX pair is counted per file. Fourteen
are the mechanical rows below, ten `return (x);`, two continuation
indents, one `braces {} are not necessary` and one `do not add new
typedefs`. Three are the errno sign, all `EBUSY` from
`ccms_thread_lock_nonblock()`'s refusals, which is the recorded port
decision and not a finding. The remaining four are the SPDX pair and the
new category below.

One category is new, `Prefer using 'X' to using 'X', this function's
name, in a string`, four hits. Each is an `hpanic()` message naming the
function it sits in, which is upstream's text carried verbatim, and the
checker's advice is to drop the name from the string. It stays: the
message is what a reader sees in the log when the state machine is
handed a state it does not implement, and the function name is the
useful half of it. Nothing was fixed rather than baselined, and the
counts are in `doc/checkpatch-baseline.txt` rather than here.

Two hits were fixed rather than baselined, and they are the reason the
carry was parked. `ccms_thread_lock()` and
`ccms_thread_lock_nonblock()` each released the CST's spin, called
`panic()`, and fell through to the release after the `if`/`else` chain.
Upstream's `panic()` never returns, so that was correct there; the
port's `hpanic()` does return, so the spin was released twice. Both arms
now return, which is the shape every other carried `hpanic` site has.
`README.porting.md` has the reasoning.

1,261 to 1,264 on 2026-10-12, all three in `quoted string split across
lines`: prints added to `hammer2_chain.c` at the lastdrop rbtree unlink,
`hammer2_synchro.c` at `sync_insert()` and `hammer2_vfsops.c` in the
held-chain dump, each a long format string split across two lines like
the other 42 rows in that category. The gate recorded 42 through these
three additions, so it was failing with rc=1 and the failure went
unread: the baseline moved in the same commit that added the prints. The
choice between splitting and joining is settled by the tree rather than
by the checker, which demotes line length: 41 prints here split and one
runs to 102 columns, so joining would have made three 130-column lines
against a tree that does not write them.

1,266 to 1,268 on 2026-10-12, two `return is not a function` from the
`return (NULL)` at each of the two new guard sites, one in
`hammer2_inode.c` and one in `hammer2_synchro.c`, which is the BSD style
the carried files already write: the row read 271 before this commit and
272 after, so these are its next two members and not a new class of
deviation, and one `quoted string split across lines` from the print in
`hammer2_inode_chain_and_parent()`. Read one row at a time against HEAD
rather than by the total, because the same commit also produced a hit
LEAVING the set: `braces {} are not necessary for a single statement
block` went 7 to 6, since a second statement added inside a braced
single-statement body makes checkpatch name the brace rather than the
statement. A row that falls when a line is added reads as an improvement
in the total and is the one to check by hand.

1,260 to 1,261 when the CCMS lockdep exercise was added to
`hammer2_ccms.c` behind `HAMMER2_CCMS_LOCKTEST`: one `return (x);` in
`ccms_locktest_start()`, the BSD style the rest of the file uses. The
checker reads the source whatever the flag, so the exercise counts
though a default build compiles none of it. A first version declared the
exercise's two functions `extern` in the `.c` file, which the checker
flags as `externs should be avoided in .c files`; they moved to
`hammer2_ccms.h` behind the same flag rather than being baselined.

| category | disposition |
|---|---|
| do not add new typedefs | required by the carried core; converts with the core |
| function definition argument 'X' should also have an identifier name | BSD prototype style; mechanical |
| return is not a function, parentheses not required | BSD style; mechanical |
| return of an errno should be negative | **not a style issue.** Errnos are positive inside the module by the core's convention; the VFS boundary negates. See doc/README.porting.md. The Linux half of a file returns to the VFS and is negative already, so this row counts the carried core only |
| plain inline preferred over `__inline` | `hammer2.h`, `hammer2_admin.c`, `hammer2_io.c`, `hammer2_chain.c`, `hammer2_inode.c` and `hammer2_rb.h`, recounted per file on 2026-08-26. The disposition here used to read "in vendored `sys/tree.h` and `sys/queue.h`", which no run supports: the gate's file list is `src/sys/fs/hammer2/*.c` and `*.h` and has never scanned `src/sys/sys/` at all. Carried style; converts with the core |
| please, no spaces at the start of a line | continuation alignment, in carried macros and in the BSD second-parameter-line indent every prototype and definition here uses |
| misplaced or missing SPDX tag in line 1 | every file carried byte-for-byte from Kusumi's ports keeps his header shape, which puts the tag after the copyright block; the files this port wrote have it on line 1. One of each per carried file, so the pair tracks the number of carried files |
| Prefer using 'X' to using 'X', this function's name, in a string | `hpanic()` messages that name the function they sit in, carried verbatim from upstream. The name is the useful half of the message, so it stays; see the `hammer2_ccms.c` entry above |
| everything else | carried code |

1280 to 1372 when the message core was carried: `kern_dmsg.c`,
`hammer2_iocom.c` and `hammer2_msgops.c`, 2655 lines for 92 hits, one
per 28, together with the `LNK_VOLCONF` section carried back into
`hammer2_disk.h` and the intake in `hammer2_ioctl.c` and `hammer2_vfsops.c`.
The large rows grow as a carried file always grows them: `return (x);`,
the unnamed prototype arguments, the typedefs, the SPDX pair, the BSD
continuation indent, the split quoted strings. Six categories are new and
each was attributed to a line before it was baselined, all six being
upstream's own text in files this port keeps readable as upstream's:
`kd_printf` and `kdio_printf` are macros that open with `if` and put the
statement on the same line, which is two `Macros starting with if` and
two `trailing statements`; `KDMSG_DEBUG_ARGS` is a parameter-list macro
preceded by a space, which is the `space prohibited before ','`; two
lines carry trailing whitespace; one conditional sits at sixteen columns;
and the braces on both arms of the `cluster_fd` intake are the ones
upstream's `hammer2_vfsops.c` has around the same two statements. Nothing
was fixed rather than baselined: every one of the six is a carried line,
and the port's own additions in this step, the shim's `holdfp()`,
`lockmgr()` and `lksleep()`, the ioctl case and the option parser, added
no category of their own.

1372 to 1373 with the device sync: the prototype of
`hammer2_vfs_sync_devs()` in `hammer2.h` takes its argument unnamed as
every prototype in that header does, so the unnamed-argument row grows by
one and nothing else moves.

1373 to 1375 when `->fallocate` came to take `i_rwsem`, which
`vfs_fallocate()` does not take for it: the body became
`hammer2_fallocate_locked()`, whose signature no longer fits one line and
wraps with the BSD continuation indent, and the wrapper that takes the
lock returns `return (error);`. Both are the style of every other function
in `hammer2_vnops.c`, so they are baselined rather than written in a
second style beside it, and no category is new.

1375 to 1377 the same day, when `->update_time` arrived: its signature
wraps with the same continuation indent and its returns are `return (x);`
like every other return in the file, one line in each row. The write tail
it retires had neither, so nothing left the set.

1377 to 1395 on 2026-10-18, when the snapshot and delete ioctl bodies
became helpers the synchronization thread can call: their two prototypes
in `hammer2.h`, nine arguments between them, take those arguments unnamed
as every prototype in that header does and wrap with the continuation
indent; the two wrappers return their helper's result as `return (x);`
and the delete helper's try-lock refusal is a third such return; and the
helpers' four refusals, an unmounted PFS, an element with no device, an
element with no chain and a lock that would have waited, return positive
errnos as the module does throughout. No category is new.

1395 to 1396 later the same day, two rows new to the list and one hit
fewer on an old one: DragonFly's quorum codes `HAMMER2_ERROR_EDEADLK`
and `HAMMER2_ERROR_ESRCH`, which the FreeBSD port had dropped with the
cluster code it did not carry, return positive from
`hammer2_error_to_errno()` as every errno in that function does. They
were restored for the listing that stopped at a slave-only key;
`hammer2_xop_collect()` skips an `ESRCH` or `EDEADLK` key as upstream's
does, and reads either at the end of the scan as the `ENOENT` that ends
it. Its one `return (error);` moved below those two skips, where the
checker no longer counts it under "return is not a function" (290 to
289); the return is the file's style and is unchanged.

1396 to 1410 later the same day, with the synchronization thread's
snapshot pass in `hammer2_synchro.c`: the election of the source element
assigns the collect's focus inside its `if`, which is the shape of the
gate at the top of `hammer2_sync_slaves()` upstream wrote; the helper
that finds the slave's chain by inode number and the pass driver wrap
their signatures with the continuation indent; the helper's refusal of a
replaced inode is one print format split across lines as the file's
other prints are; and the eight returns of the helper and the snapshot
pass are `return (x);` like every return in the file; and the prototype
of the unmount's snapshot cleanup, `hammer2_sync_snap_cleanup()`, leaves
its one argument unnamed as every prototype in `hammer2.h` does. No
category is new. The count stood at 1413 for a few hours of the same day with a
source cursor typedef and five more returns; the first guest run showed
the cursor's walk left its parent pointer on an indirect block, and the
snapshot pass now reads its source through the carried XOPs over an
inode of the snapshot PFS instead, which is where the typedef and the
returns went.

1410 to 1420 later the same day, with the snapshot pass's idle test,
verify rounds and target snapshot in `hammer2_synchro.c` and the copy
of a PFS root's fields it shares with `hammer2_pfs_snapshot()`. The
copy's prototype in `hammer2.h` leaves its two arguments unnamed as
every prototype there does; the copy, its compare, the unmount
cleanup's per-name helper and that prototype wrap their signatures with
the continuation indent; three prints of the idle test and the verify
rounds are one format split across lines as the file's other prints
are; and the returns of the compare and the cleanup's helper net one
more `return (x);`. No category is new.

1420 to 1421 later the same day: the verify rounds gained a third
verdict, `newer`, for a pass that kept a key the frontend wrote to the
slave after the snapshot was taken, and its print is one more format
split across lines.

1421 to 1426 later the same day: `hammer2_pfs_find_byname()`, the
by-name lookup the delete helper carried inline, now also what the
synchronization thread asks before taking a target snapshot, since the
snapshot's create cannot return `EEXIST`. Its prototype in `hammer2.h`
leaves its three arguments unnamed and its two returns are
`return (x);`, the file's style on both counts. No category is new.

1426 to 1427 later the same day: the snapshot pass's `reinsert` probe,
which prints a key the frontend deleted after the snapshot was taken
when the insert arm puts it back, is one more print format split across
lines.

1427 to 1429 later the same day, with the pass-end flush's re-flag of
the paths a mounted PFS's sync clears above the thread's copies: the
helper that moves a finished deferral to the done list wraps its
signature with the continuation indent, and the `interrupted` verdict
of the verify rounds is one more print format split across lines.

## What this gate does not see

`checkpatch.pl` demotes AVOID_BUG, "do not crash the kernel", from WARNING
to CHECK when it is run with `--file`, which is the mode this gate runs
(`$msg_level = \&CHK if ($file);`, read at v6.15 line 4810 and again at v7.2 line 4915). CHECK messages need `--strict`, which
the gate does not pass, so the eight `BUG_ON` and four `panic()` sites in
`src/` produce no hits and the baseline has no row for them. That is a
blind spot in the instrument and not a clean result: the reviewer who
raises it will be reading the source, not the baseline. The decision
itself is recorded in `doc/README.porting.md`; new OS-half code uses
`WARN_ONCE` plus recovery, which is what the demoted message asks for.

kbuild's warning levels were read on 2026-09-07 at `ac8690a` against
the kernel of record's tree: `W=1` built the module with no warning,
and `W=2` prints three, none in this tree's code: `-Wshadow` on
`cc_mask` in the kernel's own `text-patching.h` and on `__ret` inside
`wait_event_interruptible_timeout()`, which the kernel marks as an
explicit shadow, and `-Wmaybe-uninitialized` on `child` in
`RB_INSERT_COLOR` of the vendored FreeBSD `tree.h`, which sets `child`
on every path that reads it. sparse 0.6.5 over the same build reported
one line, the ioctl's copy-out of the volume list to a user pointer
carried in a header the four trees share, and the port's own line
names the address space now; the second run reports nothing. The
syntax gate runs that pass when sparse is present, over the files
`hammer2-y` builds, with kbuild's flags including `-O2`; until N10.6 it
named 19 of the 22 and kept only lines on a `src/` path, so neither the
cluster transport's three files nor an error raised inside a kernel
header could fail it. It also fails on a nonzero exit from sparse, which
is how sparse reports a file it could not read, often with no `error:`
line, and reads the files carrying `HAMMER2_LOCKDEBUG` again with it
defined. Without `-O2` the kernel's `string.h`
takes the out-of-line `memset()` and sparse sizes the bulkfree scan's
6 MiB heap bitmap clear against its stack heuristic, a finding the
kbuild pass never shows.

Read again on 2026-10-16 at `9139309`: `W=1` printed
`-Wmissing-format-attribute` once per inclusion of `hammer2_os.h`, on
`lwkt_create()`'s format string, a flag the syntax gate's W=1 subset
did not carry, so the gate had been green across it since the shim was
written. The shim declares `__printf(7, 8)` and the gate carries the
flag, which was shown to fail with the attribute removed. `W=1` is
clean again under both compilers. `W=2` now prints four: the three
above and `-Wunused-macros` on `kd_printf` in the carried `kern_dmsg.c`,
whose two uses sit under `#if KDMSG_DEBUG` as DragonFly wrote them, so
the macro is defined and unused in every build that does not set it.
sparse over the same build reports nothing.

Read again on 2026-11-05 at `03e6855`, for N10.6: `make C=2` with sparse
v0.6.5-rc1 checked all 22 files and printed nothing, and a kernel pointer
handed to `copy_to_user()` at the end of `hammer2_vnops.c`, after every
include, was reported there, so that silence is sparse reading the files
and not an error upstream of them (`~/Projects/systems/linux_hammer2-data/p7-notes/n10-6-sparse-c2.log`).
smatch is another matter. Its own sparse layer fails the `container_of()`
assertion at `include/net/neighbour.h:317` twice in every file, at
smatch's `master` (`5189e3fb`) and at its `devel` (`979575b8`) alike, and
reports none of its address-space or context checks after it
(`~/Projects/systems/linux_hammer2-data/p7-notes/n10-6-smatch-master.log`); those checks are read through the
kernel's sparse above, and smatch is read for its own.

The one that will not convert is the errno sign, and it is the one to
raise first with any reviewer: making errnos negative inside the module
means editing the carried core in hundreds of places, which is the
opposite of what every port of this filesystem has chosen to do.

# The Linux I/O model

What the DIO layer does on Linux, which assumptions are the on-disk format
and which are this port's choice, and what mainline offers instead.
Nothing here is designed: it is a
reading of the current tree and of the kernel headers the gate compiles
against, with the version of record stated so it can be re-measured.

Kernel of record: 7.4, pinned as `KERNEL_REF` in `script/test-syntax.sh`,
which refuses any other tree rather than reporting a pass against it. The
kernel expressions quoted below were read at 7.1.9 on 2026-08-26 and are
cited by expression rather than by line for that reason: the expressions do
not move between those versions and the line numbers do.

## The object

One `hammer2_io` wraps one 64 KiB physical buffer. On the BSD ports that
buffer is a `struct buf`; here it is a `struct folio` in the block device's
page cache, held by reference for the life of `DIO_GOOD`.

    struct hammer2_io {
        struct file   *bdev_file;   /* was struct vnode *devvp */
        struct folio  *folio;       /* was struct buf *bp      */
        char          *buf;         /* the block when the page cache had no folio for it */
        uint64_t       refs;        /* DIO_ flags in the top bits */
        ...
    };

Ownership splits cleanly and that is the point of the design: the page cache
owns the memory, the writeback and the reclaim; this file owns a reference,
a dirty bit and a flush. `refs` is 64 bits so the `DIO_` flag values are
DragonFly's rather than FreeBSD's 32-bit ones.

Lifetime, in the order it happens:

1. `hammer2_io_getblk()` finds or creates the `hammer2_io` in the per-device
   hash, under `hammer2_io_hash.spin`.
2. On first real use the folio is looked up at
   `(pbase - dbase) >> PAGE_SHIFT` in `bdev_file->f_mapping` and referenced.
   `DIO_GOOD` is then set and `dio->folio` is stable.
3. The core reaches the bytes through `hammer2_io_data()`, which returns
   `folio_address()` plus the block's offset in its folio plus the
   offset the core asked for.
4. The last drop with `DIO_DIRTY` marks the folio dirty; with `DIO_FLUSH` it
   kicks writeback. Every earlier drop of a dirty dio marks the folio
   dirty too, if writeback has cleaned it meanwhile. DragonFly's dio
   holds its buffer locked until the last drop, so nothing writes the
   buffer while a chain may change it; nothing holds a folio that way,
   and a block modified after a writeback cleaned it would otherwise
   wait for the last holder. The volume flush's writeback before the
   header then skipped it while the header named it, and a power cut
   there left a super-root failing its check (`hammer2_io_putblk()`,
   the reading in the verification record). A dio held in the port's
   own buffer, below, is not offered back at an earlier drop, since that
   costs a copy of the whole block and can cost a synchronous write;
   the volume flush pushes every such dio still referenced and dirty
   before its writeback instead (`hammer2_io_push_bufs()`), and skips
   the walk when no dio holds a buffer.

When step 2's grab returns `ENOMEM`, memory holding no free run of
sixteen pages and the mapping refusing any smaller order, the dio takes
the block in a buffer of its own instead: `vmalloc`, which wants pages
and not a run of them, read through a bio of the block's pages, and
`hammer2_io_data()` returns that buffer plus the offset. The page cache
holds no folio for the block while the dio does, since the grab looked
before it allocated and one dio covers one block, so the media is the
truth for the read. On a dirty last drop the block is offered back to
the page cache first, copied into a folio and dirtied as step 4 would
have; only when the cache still cannot hold it is it written with a
bio, and the range is invalidated afterwards, since a folio read ahead
into the cache in the meantime would be stale. This is the one thing a
BSD buffer cache has that a page cache with a minimum order does not,
memory of its own, and the module parameter `io_buf_only=1` puts every
block through it so the fixture and full-volume gates read the path
rather than wait for it.

The mapping's order is a minimum, not a size. `set_blocksize()` sets
the block device mapping's folio orders from the block's up to
`MAX_PAGECACHE_ORDER` (`mapping_set_folio_min_order()`), and read-ahead
builds folios past the minimum, so a 64 KiB block can sit anywhere
inside a larger, naturally aligned folio. Every byte the dio hands out
or writes is therefore placed by `offset_in_folio()` of the block's
device offset, never at the folio's start. The port took the folio's
start as the block's until a remount refilled the cache by read-ahead
and the core read another block's bytes under this one's check code;
the read-only parameter `io_large_folios` counts dios that found their
block inside a larger folio, so a run can say whether it reached the
case at all. Two consequences follow for a larger folio: a grab that
returns one not uptodate holds other blocks a failed read never filled,
so it is refused with `EIO` rather than marked uptodate, and the dirty
offer back to the page cache declines one not uptodate, taking the bio
path instead.

## A file folio the core is handed

The block device's folio is not the only one the core reads. The write
and read halves of the strategy XOP are handed a folio of the *file's*
mapping, and a whole-block one is read in place rather than copied, so
the core holds the file's own memory across its hashing, its
compression and its copy into the device buffer. One rule follows from
that, and it applies to every path that reaches a file folio:

**A file folio the core is reading must not be modified.** The core's
check code is computed over the bytes it read and copied to the media
together, so a folio changed between those two reads carries a check
code computed over a mix, and the block writes out and verifies as data
nobody wrote. The dedup probe is the sharper case: it compares the
folio against a candidate block with `bcmp()` and points the file at
that block on a match, so a folio changing under the compare can match
a block it does not equal, and the file then reads another block's
content. Neither is visible to any check.

The guard is the mapping's `AS_STABLE_WRITES` flag, which a regular
file sets in `hammer2_igetv()`. `folio_wait_stable()` waits on a folio's
writeback only when that flag is set, and every write path reaches it.
A write into a cached folio goes through `hammer2_folio_wait()`, which
waits where a block of the write's own range is out and lets a write into
another block of a big folio go on. A write of a small file goes through
`write_begin_get_folio()`, whose `FGP_WRITEBEGIN` carries `FGP_STABLE`,
and the write fault tails into `filemap_page_mkwrite()`.
The order the kernel itself uses is the folio lock and then the wait,
which is what `hammer2_zero_tail()` now does too.

That last one is the case worth remembering, because it is the way a
writer reaches a folio without going through either write path.
`hammer2_zero_tail()` runs on a size change, before `ip->lock`, and it
read its folio with `read_mapping_folio()`, which lands in
`do_read_cache_folio()` and passes no `FGP_STABLE`: it took the folio
lock and zeroed without waiting, on a folio the core could be reading.
It waits now. Any new path that gets a file folio and writes to it owes
the same wait, and the flag alone does not supply it.

### A folio of several blocks

A regular file is cached in folios of up to 2 MiB, 32 blocks
(`HAMMER2_FOLIORADIX_MAX`), and the core still works on one block at a
time, so a big folio keeps one 64-bit word in `folio->private`. The high
half is a map of the blocks a write has dirtied. The map holds a
reference on the folio, and a dirty folio without one is dirty whole. The
low half says which blocks are out: a bit for each block being written,
all set before the first is sent, or a count while the folio is being
read. The end of a write clears its bit, and the last one ends the
writeback.

`hammer2_page_mkwrite()` breaks a big folio before a store reaches it and
has the file cached a block to a folio from then on, since a store marks
its folio dirty whole. A small write into a clean big folio of a file with
other dirty data has the folio cut as well (`hammer2_folio_cut()`); a lone
small write leaves it whole and marks its block in the map.

A folio of one block has the same word, with a bit for each 4 KiB
(`hammer2_folio_unit()`). It is read where the block is written over its old
place, which is a file without check codes and no snapshot newer than the
block: what goes to the disk then is one request from the first changed 4 KiB
to the last. Every other block gets a new place and is written whole.

Writeback gathers whole blocks, up to eight, out of folios of one block or of
several, and makes their check codes side by side, and their compressed forms,
before any is sent (`hammer2_write_batch()`). They are
under writeback from the time they are gathered, so none changes under its
sum.

A block sent straight from its folio keeps that folio closed to writers
until the device answers. That suits a file written whole or appended to,
and a writeback somebody waits for. It does not suit a file changed in small
pieces, whose writer comes back to the block it has just changed. For thirty
seconds after such a change (`hammer2_inode_pieces()`) a background writeback
copies the block into memory of its own, taking its check code in the same
pass, and sends the copy: the folio opens at once, and the device mapping is
left without a second image of the block for reclaim to find. The volume
header waits for a copy as for any straight write (`hammer2_direct_wait()`).
At most 256 copies are out for a device. Past that, or where memory gives
none, the block goes through the device mapping.

A folio may leave the cache while its copy is still on the way. A read that
goes straight to the device then can find the place's old bytes. Their check
code does not match, and the read is made again through the device mapping,
which waits for the write.

### Why the flag is enough for a mapped writer

The wait is only worth anything if a writer cannot reach the folio some
other way, so the path a mapped write takes is worth following. The
write XOP does not take the folio lock: its exclusion is the chain lock.
The folio's writeback ends in `hammer2_folio_write_done()`, called for each
block at the XOP's close, or when the device has the block where it was
written straight from the folio, and the last block ends it. The folio is
under writeback for the whole of the core's read. `hammer2_writepages()` is
what puts it there, calling `folio_start_writeback()` before the XOP
starts.

A folio under writeback has had its dirty bit cleared and its page table
entries write-protected. `writeback_iter()` reaches
`folio_prepare_writeback()` and then `folio_clear_dirty_for_io()`, which
calls `folio_mkclean()`, and that is where the entries are cleared, all
of it under the folio lock. So a mapped writer's next store to that byte
takes a write fault, and a write fault returns through `->page_mkwrite`,
which for a file is `filemap_page_mkwrite()`: it takes the folio lock,
marks the folio dirty and then waits on `folio_wait_stable()`. With the
mapping flagged, that wait lands on the writeback the XOP is holding
open, so the store cannot land until the core has finished reading. The
kernel's own comment at the `folio_mkclean()` call states the
arrangement: faults hold the page lock while they dirty the folio, and
writeback arrives with the folio locked, so the two exclude each other.

What would silently undo this is any change that stops a folio being
under writeback for the core's read: dropping the
`folio_start_writeback()` in `hammer2_writepages()`, or ending writeback
before the XOP closes. `folio_mkclean()` would then clear no entry, no
fault would occur, and a store would go straight into the folio the core
was given. Nothing in the check code sees that, which is what the
`folio_changed` count on the debug kernel exists to catch.

### The io hash lock, and the mechanism it replaced

A reader comparing this port against the tree it came from will find the io
lock structurally different, and this section exists so the difference is not
read as a bug. DragonFly locks nothing in the io layer: a dio carries an
`INPROG` flag inside its `refs` word and the last drop sets it while it
disposes of the buffer. A lookup that arrives mid-disposal sleeps on the dio
and retries. The hash bucket carries a spinlock taken shared for a lookup and
exclusive for an insert or a cleanup.

That lockless state machine is DragonFly's alone. The FreeBSD port
replaced it with a per-dio mutex and a single `iohash_lock` for the
whole device, and **this port carries the FreeBSD arrangement, not
DragonFly's**: `hammer2_io.c`'s own header says so, the same
`iohash_lock` appears 17 times in the FreeBSD file against one vestigial
spin initializer, and neither tree has `INPROG`. So the coarse lock is
inherited from a port the project already treats as a precedent, and it
is the FreeBSD port's shape that would have to change first.

The three trees read together for this, on 2026-10-01, say more than the
paragraph above did. DragonFly's `hammer2_io_hash_lookup()` takes
`hammer2_spin_sh(&hash->spin)` for the bucket, scans the bucket's list and
releases it, and the dio is reserved by an `INPROG` bit in its `refs` word
rather than by a held lock, so nothing device-wide is held across the I/O.
FreeBSD's function is the same code with the two bucket-spin lines
**commented out** (`//hammer2_spin_sh`, `//hammer2_spin_unsh`), the lookup
running under `iohash_lock` instead. This port's is FreeBSD's byte for byte
but for the two dead comment lines, which were dropped.

That is worth stating because it is stronger than "the coarse lock is
inherited": FreeBSD did not lack DragonFly's per-bucket lock: it had
it, disabled it, and left the line there. A port that follows a precedent
should know the precedent chose, not that it never had the choice.

Both arrangements serialize the same structures correctly. The Linux
one adds a lock the original does not have, and the price of that is the
acquisitions that wait: `hammer2_iohash_waits` counts them beside the
total, and on the four-writer run that motivated it the reading was
45736 of 1776264, or 2.6 percent, with every file hashing back to its
source and nothing refused.

What would justify departing from the inherited arrangement is a number
that shows the waits costing something, and 2.6 percent on a workload
that is already the port's reference figure for the write path is not
that. The counter stays as the reading that would decide it, which is
cheaper than a change to code three ports share.

## The one assumption that shapes everything

`hammer2_io_data()` hands the core a pointer it keeps across sleeps. That
single fact is why the buffer must be one contiguous, permanently mapped
allocation, and it is upstream of every other decision below. Two static
asserts guard it:

    static_assert(HAMMER2_PBUFSIZE <= BLK_MAX_BLOCK_SIZE, ...);
    static_assert(!IS_ENABLED(CONFIG_HIGHMEM), ...);

The second is why `folio_address()` is correct rather than
`kmap_local_folio()`, and it is true on every 64-bit target.

## Inventory: format versus bootstrap

The question is which 64 KiB and THP assumptions are permanent and
which are bootstrap. An earlier review put the count at two sites. It is not two, and the split does not fall where a grep for
`TRANSPARENT_HUGEPAGE` suggests: most of the 64 KiB in this tree is the
on-disk format and has nothing to do with folios.

Permanent, being DragonFly's on-disk format. Changing any of these
changes the filesystem, not the port.

| site | what |
|---|---|
| `hammer2_disk.h:118` | `HAMMER2_ALLOC_MAX` 65536 |
| `hammer2_disk.h:135` | `HAMMER2_PBUFSIZE` 65536 |
| `hammer2_disk.h:1280` | `HAMMER2_VOLUME_BYTES` 65536 |
| `hammer2_disk.h:1289` | `HAMMER2_VOLUME_ICRCVH_SIZE` 65536 - 4 |
| `hammer2_disk.h:454` | maximum radix 16, which is 64 KiB |
| `hammer2_disk.h:236,254` | freemap leaf and node geometry in the 64 KiB slot |
| `hammer2.h:737` | `HAMMER2_DEDUP_HEUR_SIZE`, a multiple of it |

Bootstrap, being this port's page-cache strategy, and a different
strategy would meet the same format.

| site | what |
|---|---|
| `hammer2_io.c:43-45` | one folio per `hammer2_io`, via a 64 KiB block size |
| `hammer2_io.c:86` | the `BLK_MAX_BLOCK_SIZE` static assert |
| `hammer2_io.c:100-109` | `hammer2_io_index()` assuming the mapping's minimum folio order |
| `hammer2_io.c:155` | `hammer2_io_folio_check()`, which fails the I/O when a folio is shorter than the physical buffer |
| `hammer2_os.h:75-87` | the version floor, 7.4, the kernel of record |
| `test/contract/ctl-shrink-ceiling.h` | the control that shrinks the ceiling |

`HAMMER2_LIMIT_DIRTY_INODES` in `hammer2.h` is neither: it bounds a count
of inodes, the ceiling `hammer2_init_limits()` puts on
`hammer2_limit_dirty_inodes`. It is 262144 here and 65536 upstream, a number
it merely shared with the buffer size.

Citations into the kernel's own headers are by expression throughout this
document, never by line. They cannot be checked by
`script/test-citations.sh`, which reads this tree only, so a line number
in one is precision no instrument backs, and a sibling repository's
`blkdev.h` citation carried a line matching neither the tag it named nor the
one before it. Read against the 7.1.9 headers on 2026-08-26, every kernel
expression named here resolves. At 7.3 the lines differ and the
expressions do not. At 7.4 every kernel name quoted here is still
defined; the expressions around them were not read again.

## Why the bootstrap choice needs THP

`BLK_MAX_BLOCK_SIZE` is `SZ_64K` inside `#ifdef CONFIG_TRANSPARENT_HUGEPAGE`
and `PAGE_SIZE` otherwise, in `include/linux/blkdev.h`. Cited by the
expression and not by a line: this is the one citation in these documents
that points outside the tree, so `script/test-citations.sh` cannot check
it and a number here would be precision no instrument backs. It read lines
286 and 288 in the 7.1.9 headers on 2026-08-26, while a sibling repository's
citation of line 287 at v7.2 matched no tag at all. The substance is
byte-identical wherever it sits.
With 4 KiB pages and no THP the
ceiling is 4 KiB, `set_blocksize` refuses 64 KiB, and the mount fails EINVAL
saying nothing about why. That is what the build-time assert exists to move
forward.

So THP is a hard requirement of the CURRENT design and not of HAMMER2.

## The survey: what mainline offers

The narrowest design compatible with mainline, read at the kernel of
record:

`mapping_max_folio_size_supported()` in `include/linux/pagemap.h` returns
`1U << (PAGE_SHIFT + MAX_PAGECACHE_ORDER)` under THP and `PAGE_SIZE`
otherwise. Its own comment says the filesystem should call it at mount time
when it has a folio-size requirement, which is exactly our case.

Two ceilings exist and they are not the same number, which is the part worth
knowing before writing the mount path:

- `BLK_MAX_BLOCK_SIZE` is 64 KiB, and its comment says so deliberately:
  "We should strive for 1 << (PAGE_SHIFT + MAX_PAGECACHE_ORDER) however we
  constrain this to what we can validate and test." A policy cap.
- `mapping_max_folio_size_supported()` is the capability, and under THP with
  4 KiB pages it is larger than 64 KiB.

Every folio of a file mapping and of the device mapping is a whole
logical block, an order-4 allocation, which the allocator calls costly
and abandons after one round of reclaim and compaction unless
`__GFP_RETRY_MAYFAIL` is set. Measured 2026-09-06 on a guest with 4 GiB:
a tree of small files filled memory with clean cache fragmented below
64 KiB, and the write path's folio grab returned `ENOMEM` at 598360 and
at 730951 files with three gigabytes available, reported by the kernel
as a page allocation failure of order 4. Both mappings now carry the
retry flag, the file mapping's in its mask and the device mapping's on
each grab since that mask is the block layer's; the flag keeps the
allocator reclaiming and compacting and still fails rather than
invoking the OOM killer. The same tree on the same guest with kmemleak
disabled reached a million files with no refusal, the module unchanged,
so at that scale the fragmentation was the debug guest's.

A real Nix closure, 11.8 GB in 205871 files copied in with `cp -a`, is past
that scale, and there the attribution does not hold: with kmemleak off the
guest refused two order-4 grabs in the copy's third minute, as it had with
kmemleak on. The allocator's own report at the refusal says why. The Normal
zone was at its low watermark, with 65 MB free and nothing in it at 64 KiB or
above in any migrate type. Three gigabytes of file cache were on the inactive
list, 250 MB of it dirty and under a megabyte of it in writeback. Compaction
failed four stalls in ten over a run. That is a 4 GiB guest holding a 12 GB
write stream beside its source's read stream. The kernel's own large-block
filesystems meet the same refusal: xfs with a 64 KiB block pins the same
minimum order on its mapping. `__filemap_get_folio()` steps the order down only
as far as that minimum, and at the minimum a costly order without
`__GFP_RETRY_MAYFAIL` leaves the slow path after one reclaim and compaction
pass.

The port keeps the retry bit, so it tries longer than xfs would before the same
answer. Whether the answer stands is 0.9's low-memory row. Lowering the dirty
limit to 128 MB so writeback ran ahead of the grab changed nothing. Giving the
guest 8 GiB and changing nothing else took the copy through in 82 s, with no
refusal once and with one refusal the next time. So the limit is the guest's
memory against the folio and not the port's writeback, and it is a rate that
falls with memory rather than a line.

The retry flag is on the driver's own grabs. Another program that reads
the block device of a mounted volume through the page cache gets folios
of the same size without it, and can be answered `ENOMEM` on a machine
short of whole 64 KiB pieces, with the volume unharmed: `cat /dev/vdc`
beside `fsstress` in generic/076, once on the KASAN kernel.

The refusal is gone from the write path since 2026-09-07. The read side always
took a folio smaller than the block: `hammer2_xop_strategy_read()` copies from
an offset inside the chain's block, since a file folio was one page before the
order was pinned. The write side now does too. The file mapping's minimum folio
order is a page and its maximum the block, so `__filemap_get_folio()` steps
down from the block only when the block allocation fails.
`hammer2_write_begin()` asks for the block at the block's own index, because
the page cache also sizes a new folio by the alignment of the index it is asked
at. A write inside a block, asked at its own page, would get a page with memory
to spare.

Handed a folio smaller than the block, `hammer2_writepages()` gathers the
block's other dirty folios under writeback beside it, takes the file's order
for write, and fills a block-sized buffer once (`hammer2_strategy_fill()`).
Every page slot below the end of the file comes from an uptodate folio in the
cache. Where one has none, the block is first read through the quorum and
decoded by the decoder the read side uses, a hole as zeros. Past the end of the
file is zeros. Every element of the write XOP then writes that buffer
(`xop->block`), as upstream's elements all write the frontend's one buffer, so
two elements cannot write two contents under one tid.

The order is held from before the fill to after the write XOP, so no ordered
XOP on the file runs between them. `pr_debug` names each filled block and
whether the quorum was read, so the count is read with the module's
`dyndbg=+p` parameter, and the debug build counts fills and fill reads in
`xop_fills` and `xop_fill_reads`.

The fill happens only where it is needed. A folio that is the whole block,
which is every folio a write on a volume with room produces, is handed to the
core as `folio_address()` and no scratch buffer is allocated for it. The copy
into one was one of the two full copies a block was making, and the core only
reads the buffer (compressor, check code, dedup probe and the copy into the
device buffer all take it as a source). That puts the folio's bytes in the
core's hands while the folio is under writeback and unlocked, so a regular
file's mapping is marked `mapping_set_stable_writes()` and a second writer
waits for the writeback to end before dirtying it again, which is what btrfs
does for an inode carrying a data checksum. Both write paths reach that wait,
as the section on the file folio above says. The fill's buffer, when the
smaller folio does need one, is allocated by the writeback that needs it rather
than for every write XOP, and freed once its XOP is retired.

What the smaller folio costs was read 2026-09-07 from the full-volume gate,
once the freemap counted what it handed out. The page cache asks for any order
above a mapping's minimum with `__GFP_NORETRY`, so the mapping's retry flag
never reached the block-sized request. Under the fragmentation a 2 GiB fill
leaves in a 4 GiB guest the write took pages, one folio of 4 KiB after another,
for whole blocks of some files. Each page's writeback wrote the whole block,
and each after the first took fresh media, since the core registers a data
block for dedup as its bytes go out and will not overwrite a registered block:
sixteen blocks of media for one block of data, the earlier fifteen garbage
until bulkfree.

The reserve counts dirty bytes, so none of it was counted. The one fill in
thirty-three that lost four files was a final sync with enough such blocks to
eat the root slack. On eight instrumented fills the sync allocated 15 to 360
data blocks it had not counted, one for every rewritten block the debug log
named, all at offsets written back a page at a time while the file grew.
Overwriting the block in place is not open to the port, since another chain can
have deduplicated to it in the meantime.

`hammer2_write_begin()` now allocates the block folio itself with the mapping's
mask, which retries reclaim and compaction before it fails, and asks the page
cache only after that or when a folio already sits in the block. The request
carries `__GFP_NOWARN` as the page cache's own does: the closure run after the
change failed it once in two hundred thousand files and the kernel printed the
allocation failure, which the closure counts as a warning; the fallback held
and the copy read back whole. Read on two fills with that alone: the retrying
request still failed 22 and 37 times a fill, in the last seconds, and each
failure still cost fifteen blocks, 465 and 504 rewritten blocks against a slack
of 766. So `hammer2_writepages()` gathers a split block's other dirty folios
under writeback beside the first, and a block goes out once however it was
split. Until 1.0.96 the write XOP laid them all into the one block write. Since
then `hammer2_writepages()` fills the block's buffer from them itself before
the XOP (`hammer2_strategy_fill()`, above). A sibling locked or already under
writeback at the gather is left to its own XOP and costs what it did before.

The write path was then the one place that made block folios, and the
reserve still counted a page for a block wherever a write landed in a
folio it had not made: one a read left, or a read fault. Read
2026-12-25 on a volume near its reserve, 13,568 one-byte rewrites of
files that had just been read and 16,000 mapped stores were accepted
and none kept. A folio smaller than its block that goes from clean to
dirty now makes the rest of the block's folios dirty
(`hammer2_block_dirty()`), so the dirty bytes are the block's whatever
the cache held. A symbolic link's target is left out: it is a page at
the most, which is its whole block, and its write runs under the
directory's inode lock. A write fault runs it under the mapping's invalidate
lock, shared, and a truncation cuts the page cache under that lock, so
the helper never works from a size the file has left; the porting note
has the order of the locks.

The helper's price is paid once for a block, by the first small write
or store into a block the cache holds in part. Read 2026-12-25 on the
release kernel, 1,024 blocks each with one page cached and five rounds:
a 4 KiB write took a median of 27 to 31 us where it took 2 before the
helper, a mapped store 26 to 29 against 1 to 2, and both took 2 with
the block cached whole. The 1,024 writes and their `fsync` together
took 111 to 129 ms against 77 to 88. The folios the block lacks are
read as one readahead window; read one at a time the same write took 54
to 66 us and the whole 154 to 184 ms.

A block rewritten at another physical size is allocated once, and its old
copy is not read. Read 2026-12-26 on the release kernel, a 64 MiB file
rewritten in 64 KiB `pwrite()`s with one `fsync`, three rounds: blocks
that then compressed to half took 32 MiB of media and read under 1 MiB,
where the two allocations before took 96 and read 151 to 153; blocks that
went back to full size took 64 against 96. Blocks that keep their size
took 64 MiB in both.

Measured 2026-09-07 with `script/nix-closure.sh` on the 4 GiB guest with
kmemleak off and four writers, the configuration that refused writes before.
The closure went in at 66 s to ext4's 70 beside it, 1427 blocks were assembled
around a smaller folio, and no write was refused. The copy's hash list matched
its source's and the squashfs, erofs and ext4 copies' on every one of 205871
files. The page allocation failure moved rather than vanished: three order-4
grabs failed in `hammer2_bread()`, on the device mapping, whose minimum order
is still the block because a device block is read and written whole through
`hammer2_io_data()`'s pointer. One failed at 251 s in the hashed read of the
whole copy, whose list still matched; two failed in the collection's reader at
485 and 495 s, and 24 files of the 103669 that stayed went unread and uncounted
on this side while DragonFly counted all
103693. The device mapping has no smaller folio to step down to, so its
answer is the block buffer described under the object above, which is what
every BSD port has in its buffer cache.

Measured 2026-09-07 with the buffer in, the same guest and writers: the closure
went in at 63 s to ext4's 74, 1157 blocks were assembled on the file side, and
on the device side 179 blocks were held in buffers of the dio's own, 178 read
and one new, counted from the debug print. Every one of 205871 files hashed as
its source on all four filesystems, the collection's reader exited 0, its
103693 survivors hashed as their source, and DragonFly counted the same 103693.
The run's one finding was the allocator's own report at four of the failed
grabs, printed before the buffer took over and rate limited from the 179. The
grab now carries `__GFP_NOWARN` against it, as the page cache's own step-down
loop does for the orders it falls through. Before the buffer the same run lost
24 files to `EIO` in the collection's reader. The run after that, on the
committed build with the warning silenced, ended with the harness's exit 0: 285
buffers, 1579 assembled blocks, no kernel warning, the copy in at 74 s to
ext4's 84 under a host load near twenty.

Measured 2026-09-07 on the same guest at 2 GiB, 1.8 GB of memory to the kernel
and 1.3 GB available at the start, the same closure and four writers. The copy
went in at 65 s to ext4's 77. 1727 blocks were assembled on the file side and
144 held in buffers on the device side, and no write was refused. Every one of
205871 files hashed as its source on all four filesystems, and the collection's
103693 survivors hashed as theirs. The run ended with no kernel warning and the
harness's exit 0. The cold read of the copy took 16 s and the hash 47, to
squashfs's 11 and 48, erofs's 7 and 29 and ext4's 11 and
41. Half the memory doubled neither count: the twelve gigabyte stream runs
    through a page cache that reclaims in blocks, and what the fallbacks answer
    is fragmentation, which the smaller guest has more of only at the margin.
    The one thing the run could not read is lockdep, which was off at the end
    for a cause the guest's ring buffer no longer held, the debug prints that
    count the fallbacks having filled it. The run without them, at 4 GiB with
    the lockdep classes and the scan bookkeeping in, kept lockdep on from the
    first mount to the unload and refused nothing. It went in at 97 s to ext4's
    113, and read back hashed at 96 s to squashfs's 71, erofs's 39 and ext4's
    42. The earlier read timings were taken with lockdep already off.

The device mapping carries no read-ahead of its own: a folio absent
from it is one synchronous read of one block, which held a sequential
read of a large file to 353 MiB/s on a guest where btrfs read at 507.
On a miss `hammer2_bread()` now asks the kernel's read-ahead for the
pages the request itself needs, which is what `page_cache_sync_ra()`'s
count means: it reads that many for a standalone small random read and
lets `ra->size`, bounded by `ra_pages`, ramp the window on a stream.
The BSD cluster hint is a switch here rather than a distance, since a
value below 1 turns the read-ahead off and a value above it changes
nothing. With a `file_ra_state` per device the read runs at 602 to 683
MiB/s on the same guest, DragonFly's own rate for the same files. Asking
for the hint's worth of pages instead, 64 where the block's own request
is 16, made one random 4 KiB read take 256 KiB from the device: 73 KiB
after the correction against 256 before, and a median latency of 27.7 to
28.5 us against 41.9 to 45.0. `doc/history/verification-record.md` has the table.

A block of file data found in the mapping under the kernel's read-ahead mark
asks for the next window (`page_cache_async_ra()`), as a file's own read does.
The folios of that window stay one block large: the kernel's rule makes them
larger with each call, and a changed block writes back the whole of its folio.
Without that the disk stood still at the end of each window. Index blocks and
inodes ask on a miss alone: with the mark a cold listing read 79 % more and took
as long.

The wait for that read is not ended by a signal. The kernel's own helper,
`mapping_read_folio_gfp()`, gives a killed caller `EINTR` while the read
goes on, and a flush runs in its caller: it took the block for one the
media had lost, and the volume went into error. `hammer2_bread()` waits
for the read instead, as `bread(9)` does.

The file mapping has `->readahead` as well: each block of the window, 4 MiB
by the device's bdi as in btrfs, goes to an unbound workqueue of at most one
worker per CPU, and `hammer2_read_block()` runs there, so the checksum and
the copy of one block no longer wait for the block before it. A window of
one block or less is read in the task that asked for it where that task is a
read or a fault, which waits on it either way. Advice is not waited for:
`->fadvise` counts a `WILLNEED` on the inode while it runs, which
`posix_fadvise()`, `readahead()` and `madvise()` all reach through
`vfs_fadvise()`, and a window made under the count goes to a worker whatever
its size, so a caller advising a list of ranges has them read side by side.

The page cache hands a block over as sixteen page folios wherever it
allocates at the mapping's minimum order, which is every forced window, a
`WILLNEED` among them. The BSD ports run one strategy read per logical
buffer, which is the block, and so does this path: the read made for a
block's first folio in the window fills the block's other folios from the
same decoded chain, and a hole zeroes them. A folio that read does not
cover, or any folio of a read that failed, is read by itself.

Two carried behaviors had to move for that. The XOP start gated every XOP on
the inode dependency, one per inode at a time, which the synchronous ports
do and DragonFly does only for non-strategy XOPs of an inode with several
elements; strategy XOPs were exempted here first, and the queue has since
gone for every XOP. And `hammer2_chain_get()` read and verified a block
before inserting its chain under the parent, whose generation every
sibling's insert advances, so with workers filling one parent a lost insert
had verified a block for nothing, seven times per block when counted; the
chain is locked without its data for the insert and resolved after.

On the release kernel the read went from 2.8 to 5.3 GiB/s.

A window finds its blocks in the index block. One walk of the file's tree
(`hammer2_ra_lookup()`) copies the entry of each block that no chain in
memory speaks for (`hammer2_chain_peek()`), and makes chains for the others.
Where the entries of the next blocks follow in the table with no chain in
memory among them, the walk takes them from there one after another, under the
lock of the index block it holds. Blocks that lie side by side on the media go
in one request, and up to sixteen blocks, a mebibyte, go to one worker, which
checks them eight at a time. A block with no entry is a hole and is zeroed
there.

### Where a writeback looks for its next block

Every block that is written has to be found in the file's tree first, and the
blocks of one writeback come in the order of the file. `hammer2_writepages()`
keeps the index block the last one was found in, with a reference and without its
lock (`struct hammer2_wcursor`), and the search for the next begins there
(`hammer2_cursor_seek()`). Under its lock the index block is asked again
whether it is still in the tree, since a commit beside the writeback may have
folded it into the file; if it is not, or the next block is out of its range,
the search begins at the file as before. A file of several elements keeps
nothing: each has a tree of its own.

### The first window

The kernel makes the first window of a stream, of a fault, and of a random
read of a block or more from single pages. A block that is cached in sixteen
pieces has its check code summed in sixteen pieces, at 21,700 instructions
against 8,700 for one, and a file of a few hundred kilobytes is read by its
first window alone. `hammer2_read_window()` and `hammer2_fault_window()`
put those windows there themselves, for `splice(2)` and `sendfile(2)` as
for `read(2)`: whole blocks, one folio to each, smaller
ones at the end of the file. They leave the readahead state and the mark as
the kernel would, and the windows after are the kernel's. Both only save it
the choice: where memory gives no folio of that size the kernel's own window
of pages follows.

A fault's window is the one `filemap_fault()` would read. The fault's lock is
let go for it, and the fault is answered with a retry, once. Advice for random
access, huge page mappings and a mapping that keeps missing stay with the
kernel.

### A cold read at a random place

A read of a page or a few reads the whole block, since the media keeps one
check code for the block. `hammer2_read_random()` puts one folio for the
block in the file's cache and reads into it, so the next read of the block
finds it, and the kernel makes no window. The block is looked for before the
folio is in the cache, and no lock is held between the two. Whoever gives
the block another place on the media, or takes it away, comes to the file's
folio first once there is one, so only what happened before that has to be
found out. The PFS counts every data block that is made, moved or deleted
(`data_gen`), and `hammer2_ra_place()` compares the count with the one read
ahead of the search. Where it moved, the block is looked for again. A block
whose chain is in memory is read through its chain, whose lock says the same.

The file's index blocks stay in memory after the read that needed them
(`hammer2_chain_keepable()`), as a directory's do, on a list the kernel's
memory pressure takes from. A removed file's go with its inode.

For `set_blocksize` the policy cap is the binding one, so the existing
static assert names the right constant. The runtime refusal that section 6
asks for is written, in `hammer2_ondisk.c` where the device is opened: it
asks `mapping_max_folio_size_supported()` before `set_blocksize()` and
refuses by name with both numbers, and `HAMMER2_FOLIO_CONTROL` is its
negative control, asking for twice what the kernel offers so that a
module built with it refuses every mount through that branch.

`hammer2_open_devvp()` calls `set_blocksize(bdev_file, HAMMER2_PBUFSIZE)` on
each device as it opens it, and fails the open on a non-zero return.
`sb_set_blocksize()` is the call an ordinary Linux filesystem makes here,
and it is the wrong one for HAMMER2: it acts on `sb->s_bdev_file`, and a
HAMMER2 filesystem spans up to `HAMMER2_MAX_VOLUMES` devices. This paragraph
said "of which only the root volume is ever `sb->s_bdev`" until 2026-08-26,
when the mount design settled on an anonymous super following btrfs, so no
volume is ever `sb->s_bdev` and the field stays NULL. That strengthens the
conclusion rather than changing it, and it removes the other half of the
same trap: `get_tree_bdev()` is out for the same reason, because what it
runs is `setup_bdev_super()`, which opens one device itself and ends in
`sb_set_blocksize(sb, block_size(bdev))` -- the device's block size, not
`HAMMER2_PBUFSIZE`. The mount path owed `sb->s_blocksize` itself, with
nothing underneath to infer it from, and `hammer2_get_tree()` now sets it
and `sb->s_blocksize_bits` to `HAMMER2_PBUFSIZE` and `HAMMER2_PBUFRADIX`;
this paragraph said "still owes" until 2026-11-12. See the opening comment
of `hammer2_vfsops.c`.

`mapping_set_folio_min_order()` and `mapping_set_folio_order_range()`
(both `static inline` in `include/linux/pagemap.h`) are how a filesystem
states the requirement rather than inferring it.

They are also why the refusal above has to be explicit, which is worth
reading before assuming the open path already covers it. As of the device
half of `->get_tree` landing on 2026-08-26, `hammer2_open_devvp()` calls
`set_blocksize()` for real, and that call reaches
`mapping_set_folio_min_order()` on its own. It cannot report the
condition. Read at the kernel of record: `set_blocksize()` validates
through `bdev_validate_blocksize()`, which checks `blk_validate_block_size()`
and the device's logical block size and nothing about folios. With
`CONFIG_TRANSPARENT_HUGEPAGE` off, `BLK_MAX_BLOCK_SIZE` is `PAGE_SIZE`
(`include/linux/blkdev.h`), so that check returns `-EINVAL` for a 64 KiB
block on a 4 KiB page and says nothing about why; the assertion in
`hammer2_io.c` stops the build before a module can meet it. With it on,
the limit is 64 KiB, the check passes, and
`mapping_set_folio_order_range()` clamps `min` down to
`MAX_PAGECACHE_ORDER` in silence and leaves `set_blocksize()` returning
0. So a kernel that cannot give this filesystem the folio it needs
produces a bare `EINVAL` in the one case and a successful open in the
other, and neither names the folio, which is the shape a refusal has to
be written against. This paragraph said until 2026-11-12 that both cases
returned 0, which the kernel of record's `BLK_MAX_BLOCK_SIZE` contradicts
for the first.

Two guards already stand between that and a wrong read, which is why the
refusal is a diagnosis improvement and not an open hole: the
`static_assert` on `HAMMER2_PBUFSIZE <= BLK_MAX_BLOCK_SIZE` in
`hammer2_io.c` fails the build outright without THP, and
`hammer2_io_folio_check()` re-checks at every read. The clamp case needs
`MAX_PAGECACHE_ORDER` below `get_order(65536)`, which no configuration
this module can currently build on reaches. It is the third exit
criterion of the milestone 0.3 (`doc/history/roadmap-met.md`), the named refusal, rather than a
`DEFER`, because what makes it reachable is a kernel change and not
anything in this tree.

### The narrower design, and its cost

Decoupling is possible and is not free. The 64 KiB buffer is the format; one
folio is not. A port that set the block size to `PAGE_SIZE` and assembled
each buffer from sixteen folios would run without THP. It would then owe
`hammer2_io_data()` a contiguous mapping, and the options are all worse than
the current one:

- `vmap()` per dio: contiguous and permanently mapped, but it costs vmalloc
  address space and a TLB shootdown per teardown, on the hottest path there
  is.
- A bounce buffer: doubles the memory and makes writeback this file's
  problem again, which is the whole thing the folio design gave away.
- Change the core to scatter-gather: correct, and it is a change to shared
  DragonFly code that Kusumi's other ports would have to carry.

None is licensed by anything measured yet, and one caution stands:
mainline has not moved off the THP gate at the kernel of
record, so nothing here is urgent. Recorded so the next person does not
re-derive it, and so that if THP ever stops being available the cost is
already priced.

## What a reviewer asks first

Fifteen points an adversarial review of a page-cache block layer goes through,
each with where it is answered and what runs it. A row that says "open" has no
run.

| point | answered by | run by |
|---|---|---|
| how long a folio's reference lives against the io hash | "The object", steps 1 to 4: the dio holds one reference from its first use to its last drop, and only a dio nobody holds leaves the hash (`hammer2_io_hash_cleanup()`) | every fleet script on the KASAN kernel; `hammer2_assert_clean()` warns at unmount of a dio left |
| the last drop of a dirty block | step 4, and the drops before it, which mark the folio again | `commit-group.sh`, step `share` |
| the order in which writes complete | nothing follows a block to the media early: the volume step sends the buffers whose blocks something names, leaves the others to the flusher ("What of the device's page cache a commit sends" in `doc/README.porting.md`), waits for the straight writes (`hammer2_direct_wait()`), flushes the device's cache and only then ends the header | `commit-group.sh` with `H2_ARM=record`, which checks the volume as it stood at each header, and step `twin` |
| folio locks | writeback runs ahead of the inode's lock, since a writer takes the two the other way round (`hammer2_sync_queue()`). lockdep does not see a folio's lock | `storm.sh` and `test-enospc.sh`, where a cycle hangs |
| read-ahead racing a write | a cached folio wins, and where a block lay before its folio was in the cache is looked at again after (`hammer2_ra_place()`) | `big-folio.sh`, step `filled` |
| invalidation and reclaim | a truncation cuts the cache under the mapping's invalidate lock, which reads and the write fault take shared; a folio in use by a dio is referenced and cannot go | `refused-writes.sh`, the truncation beside a mapped store |
| a device that fails or goes | the first lost write marks the device, and no header follows it | `fsync-errseq.sh`, `sync-io-fault.sh`, `hpanic-contain.sh`. A disk pulled under load is open (P12 in `doc/README.roadmap.md`) |
| direct beside buffered I/O | a file opened with `O_DIRECT` is refused with `EINVAL`, so the two do not meet in a file | `capabilities.sh` |
| memory maps | "Why the flag is enough for a mapped writer" | `storm.sh`; `folio_changed` in `throughput.sh`, on the debug kernel |
| parts of a block | the dio and a folio of several blocks each keep a map of the 4 KiB parts changed, and only those are written | `commit-group.sh`, `big-folio.sh` |
| little memory | step 2's buffer of its own; a write that finds no memory for its private copy goes through the block's own buffer | `io_buf_only=1` under `test-fixtures.sh` and `test-enospc.sh` |
| `fsync` | "What a save guarantees" in `doc/USER_GUIDE.md` | `commit-group.sh`, `fsync-errseq.sh`, xfstests over `dm-flakey` |
| blocks published at the same time | a commit waits for the generation of writes begun ahead of it and for none begun later | `commit-group.sh`, its load of many savers |
| a data pointer held across a sleep | `chain->data` points into the dio, whose reference is let go by the last unlock of the chain and no sooner (`hammer2_chain_unlock()`), so a sleep under a chain's lock keeps both | the KASAN kernel |
| large folios as their interfaces change | "The object", its last part: the block's place comes from `offset_in_folio()` and never from the folio's start | `io_large_folios` says whether a run met one |

## What would change this document

A kernel where `BLK_MAX_BLOCK_SIZE` is no longer gated on
`CONFIG_TRANSPARENT_HUGEPAGE`, or a `hammer2_io_data()` contract that no
longer holds a pointer across sleeps. Re-read `blkdev.h` around the
`BLK_MAX_BLOCK_SIZE` definition before trusting the survey above.

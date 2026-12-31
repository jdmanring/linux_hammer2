# Performance

How fast the module is, beside ext4 where both were read, and where each figure
comes from. Every figure is a reading on the maintainer's virtual machines and
not a benchmark. It moves with the kernel build, the machine and what else runs
on it.

## At a glance

This table counts work, not time: the instructions that the processor of the whole
machine carried out for one operation, in thousands. Fewer is better. Times are in
the sections after it. This is the fairest comparison there is today,
since it does not depend on the disk or on other programs. HAMMER2 checks
and compresses the data of files; ext4 does neither.

| operation, in thousands of instructions | HAMMER2 | ext4 | the version before | HAMMER2 at |
|---|---|---|---|---|
| create a file of 4 KiB | 43 | 100 | 162 (1.0.182) | 1.0.185 |
| remove it | 27 | 45 | 77 (1.0.182) | 1.0.185 |
| `stat` a file that is not in memory | 24 | 22 | 106 (1.0.182) | 1.0.185 |
| open and read a small file that is not in memory | 41 | 52 | 126 (1.0.182) | 1.0.185 |
| read a file of 256 KiB that is not in memory | 126 | 253 | 489 (1.0.187) | 1.0.188 |
| the same through a mapping | 147 | 327 | 564 (1.0.187) | 1.0.188 |
| the same with `sendfile` | 132 | 257 | 495 (1.0.187) | 1.0.188 |
| read 1 MiB of a big file in order, not in memory | 157 | 40 | 153 (1.0.188) | 1.0.189 |
| read 64 KiB of it at random | 43 | 72 | 130 (1.0.187) | 1.0.188 |
| read 4 KiB of it at random | 33 | 19 | 63 (1.0.186) | 1.0.187 |
| the same by 32 threads | 21 | 11 | 35 (1.0.186) | 1.0.187 |
| write 1 MiB in order | 379 | 562 | 419 (1.0.188) | 1.0.189 |
| the same by four threads | 377 | 585 | 434 (1.0.188) | 1.0.189 |
| write over 1 MiB | 368 | 572 | 437 (1.0.188) | 1.0.189 |
| write 1 MiB whose blocks repeat | 397 | 588 | 423 (1.0.188) | 1.0.189 |
| write 1 MiB that the volume holds already | 418 | 581 | 1,695 (1.0.186) | 1.0.187 |
| change 4 KiB at random | 10.2 | 17.4 | 11.7 (1.0.187) | 1.0.188 |
| save 4 KiB with `fsync` | 198 | 88 | 212 (1.0.187) | 1.0.188 |
| the same after a pass over 20,000 small files | 209 | 93 | 375 (1.0.187) | 1.0.188 |
| add 4 KiB to a log of less than 64 KiB and save it | 227 | 157 | 400 (1.0.190) | 1.0.191 |
| the same with a longer log | 289 | 272 | 304 (1.0.190) | 1.0.191 |
| `sync` after 20,000 new files | 794,000 | 593,000 | 899,000 (1.0.187) | 1.0.188 |
| `sync` after 20,000 small changes | 153,000 | 26,000 | 178,000 (1.0.185) | 1.0.189 |
| `sync` after 50,000 changes at random | 204,000 | 15,000 | 403,000 (1.0.187) | 1.0.188 |

One thread unless the row says otherwise, on the release kernel
`h2release-7.4tls`, 2026-12-28 and 2026-12-29: medians of seven rounds, five for the
last row and three for the log. The record's entries are "Where the time of an operation goes, and a
drop that lost a save", "A block read, checked and written with less work", "Files
of a few hundred kilobytes, scattered changes and the syncs after them", "Where a
writeback looks, and a replica asked at the start of a save" and "A save that waits
for its own file, and a `sync` that ends".

In short: writing, and reading files up to some hundred kilobytes, takes less work
than on ext4. Reading a big file, small random reads, saves and a `sync` after
many small changes take more.

The machine was busy during those rounds, so no times were taken from them. A
comparison in time with ext4, XFS and Btrfs is owed before version 1.1.

## Saves and syncs while other programs write

On a virtual disk held to 100 MB/s, version 1.0.192, 2026-12-30, three rounds
("A save beside programs that fill a slow disk" in the record):

| the other programs | | HAMMER2 | ext4 |
|---|---|---|---|
| write one big file and 200,000 small ones | the slowest save | 1.16 to 1.29 s | 3.6 to 6.9 s |
| | a median save | 41 ms | 7 to 8 ms |
| | the small files take | 13.7 to 14.1 s | 19.5 to 21.9 s |
| | the big file's rate | 67 to 68 MB/s | 74 to 81 MB/s |
| four of them make files of 4 KiB | the slowest save | 1.30 to 1.51 s | 0.11 to 0.16 s |
| | files a second, with the `sync` | 15,330 | 17,630 |
| | the longest wait of a file | 1.67 to 1.71 s | 0.15 to 0.17 s |

## How long a `sync` takes

Seconds for each of three `syncfs` calls in turn while programs write, version 1.0.191, one run a row; the
longest single write of the programs is in brackets ("A save that waits for its own file, and a
`sync` that ends"):

| disk and programs | HAMMER2 | ext4 |
|---|---|---|
| 100 MB/s, one writes over a file | 7.0, 8.1, 8.1 s (0.1) | 7.9, 6.4, 6.6 s (6.5) |
| 100 MB/s, one makes a file longer | 7.0, 7.4, 7.5 s (0.1) | 5.7, 5.6, 5.9 s (5.9) |
| 100 MB/s, eight | 8.3, 12.0, 12.1 s (0.7) | 7.1, 6.9, 6.9 s (6.9) |
| 20 MB/s, one writes over a file | 43.7, 39.3, 45.6 s (0.4) | 59.5, 30.9, 30.2 s (30.2) |
| 20 MB/s, eight | 68.7, 70.6, 30.3 s (1.4) | 72.3, 51.8, 41.4 s (31.0) |

HAMMER2 lets the programs go on writing during a `sync`, and ext4 stops them.

## Older times and other readings

"The record" is
[history/verification-record.md](history/verification-record.md); the entry named
in the last column has the run and its caveats.

| what | reading | kernel | where it is recorded |
|---|---|---|---|
| one large file, sequential | 512 MiB written with `fsync` at 731 to 753 MiB/s in five of six runs; read back at 5689 to 6400 MiB/s with every block checked, 5.1 to 6.5 times what DragonFly read in the same run. ext4 and btrfs moved tenfold from run to run there, with the host's cache, so they are no comparison | `h2release-7.3tls`, 2026-11-12; the first reading `7.3.0-rc1-release` | the record, "The write rate re-read" and "One large file, and what the BSD buffer cache gave for free" |
| one large file, the image in memory | 512 MiB written with `fsync` at 1280, 2226 and 2327 MiB/s in three passes, where the module before read 551, 1707 and 1829 and ext4 2133 to 2438; `syncfs` of the file 0.36 to 0.37 s | `h2release-7.3tls`, 2026-12-04, the modules of `a7d9d237` and `cd66a3cd`; the `syncfs` pair 2026-12-03, `d9ec156f` and `a7d9d237` | the record, "Where a large write, its flush and a million-file tree spend their time" (`throughput.sh`) |
| the time of one operation, medians | a random read of 4 KiB 43 us, ext4 23 and btrfs 29 (95 of 100 within 65, 29 and 42); a write and its `fsync` 2384 us, ext4 2248 and btrfs 2454; eight writes and one `fsync` 3366 us, ext4 2839 and btrfs 2876 | `h2release-7.3tls`, 2026-11-28, the module of `a91e8046` | the record, "The random read pass read holes" (`latency.sh`) |
| a small file written and `fsync`ed on a lease holder, answered once the other master has verified and committed it | time from one answer to the next, one file after another: median 38.7 ms with one guest as the holder (p95 332, slowest 612) and 23.9 ms with the other (p95 32.5, slowest 74), each over about 100 files; a mount without a lease answers the same write in 2.4 ms, the row above | two guests on one host over TLS through the harness's relay, `h2release-7.4tls`, 2026-12-22, one run beside three other pairs of guests | `cluster-wire.sh` with `H2_LEASE=healthy` |
| a whole 64 KiB block read cold, and advice to read one | a random read of 64 KiB 51 to 56 us, ext4 36 to 38 and btrfs 46 to 48; `WILLNEED` of the block and then its read 54 to 55 us, 36 to 37 and 46 to 48; the call by itself 10 us, 12 to 13 and 15 | `h2release-7.3tls`, 2026-11-28, three repeats, the module of `f0eae524` | the record, "A readahead window read each block once a page, and advice waited for its read" (`latency.sh`) |
| small files in one directory, 20,000 created with 4 KiB each, stat()ed cold and unlinked | create 22 to 31 us, ext4 19 and btrfs 17; `stat` of one not in memory 13 us, 5 and 4; remove 6 us, 8 and 16; the slowest create 15.8 to 17.3 ms in three repeats of five | `h2release-7.3tls`, 2026-11-28, five repeats, the module of `ae15c609` | the record, "Where small-file create, cold stat and unlink spend their time" (`latency.sh`) |
| a Nix closure copied in by one writer and read cold, 531 store paths, 35,701 files, 3.48 GB | `cp -a` in 17 s and a sync of 1 s, ext4 10 and 6; a walk of 52,364 entries under 1 s; a full read 1 s, ext4 1, squashfs 1 and erofs 2; a hashed read of every file 5 s, ext4 3, squashfs 7 and erofs 5; every hash the source's | `h2release-7.3tls`, 2026-12-03, one run, the `src/` of `dc6df035` | the record, "What a mask of checked blocks would save a cold lookup, and the closure on the release build" (`nix-closure.sh`) |
| a million files, one writer | written in 52 s with `perf record` sampling every CPU, where the same run took 436 s while the harness forked a shell for each file; counted cold after a remount in 2 s, and by DragonFly in 13 and 17 s | `h2release-7.3tls`, 2026-12-03, one run each, the `src/` of `dc6df035` | the record, "Where a large write, its flush and a million-file tree spend their time" (`million-tree.sh`) |
| a million files | written by four writers in 248 s and counted on both sides | debug build, kmemleak off, September 2026 | the record, "A million files, and where the writer stopped" |
| mixed mapped, fsync and fdatasync writers against readers | 800 cycles, 0 failures, 2 h 39 min on the debug build and 6 h 14 min on the KASAN build | `h2debug-rc5`, `h2kasan-rc5` | the record, "The 800-cycle soak" and "The 800-cycle KASAN soak" |
| a snapshot pass for one changed file, 1,000,000 files | 32.7 to 33.0 s carried (1.0.60); 12.7 s with lever 1 (1.0.71); 11.3 s on the TLS-capable build (1.0.72) | release build of 7.3, then `h2release-7.3tls` | `CHANGELOG.md` rows 1.0.60, 1.0.71, 1.0.72 |
| the same at 100,000 files | 2.5 to 3.8 s carried; 0.90 to 0.95 s with lever 1; 0.82 to 0.83 s on the TLS-capable build | as above | as above |
| the same with lever 2, which skips what did not change | at 1,000,000 files a pruned pass 11 and 13 ms, one that prunes nothing 24.3 and 23.6 s in two rounds, 11.9 to 12.1 s in one; at 100,000 files 11 ms, 1.70 and 1.67 s, and 0.84 to 0.85 s | `h2release-7.3tls` at 7.3.8, 2026-12-17, the module of `23b2cd7e` with `HAMMER2_LOCKDEBUG` | the record, "Lever 2's rates on the release build, and the audit's interval" |
| `SEEK_HOLE` and `SEEK_DATA` on a 16 GiB file of data, medians | `SEEK_HOLE` 7.70 us, and 0.195 ms with nothing in memory; `SEEK_DATA` in the last sixteenth of the file 7.73 us; a write of 64 KiB beside a loop of `SEEK_HOLE` 15.6 to 18.6 us, 4.4 ms at worst. Before index blocks that say they are full were stepped over, `SEEK_HOLE` took 14 to 16 ms, and with a scan of every block 238 to 272 ms | `h2release-7.3tls`, 2026-12-05, the module of `203ce78f`; the older figures 2026-11-04 and 2026-11-05 | the record, "SEEK_DATA, SEEK_HOLE and FIEMAP walk the blockref arrays" and "A hole seek steps over an indirect block whose count says full" |
| `SEEK_HOLE` on a 16 GiB file of data through two local MASTERs, medians | `SEEK_HOLE` 33.53 ms, the sum of two walks; a write of 64 KiB beside a loop of them 5.88, 15.38 and 66.27 ms at 512 MiB, 4 GiB and 16 GiB, and about 6 us alone | `h2release-7.3tls`, 2026-11-05, the module of `b8021d9`; the scan's figures at `3169264` | the record, "Two MASTERs walk the seek and the map, and agree or fall back to the scan" |
| a 64 MiB file rewritten in 64 KiB blocks and synced, each block compressing to another size than it had | whole blocks to half: 66, 75 and 79 ms with 32,896 KiB of the volume taken, where the module before took 246, 285 and 324 ms and 98,432 KiB; back to whole: 74, 87 and 120 ms and 65,664 KiB, where it took 137, 139 and 186 ms and 98,432 KiB. Three rounds a module, on a disk shared with other guests | `h2release-7.4tls` | the record, "A block written at another size took its media twice" |
| the first small write into a block of which one page is in memory, now that the whole block is then marked as changed, medians | a 4 KiB write 27 to 31 us, 2 us before the change; a store through a mapping 26 to 29 us, 1 to 2 before; 2 to 3 us when the block is in memory whole. A thousand such writes and their `fsync` 111 to 129 ms, 77 to 88 before | `h2release-7.4tls` | the record, "A crash, a second disk and a refused block each lost files" |
| compression side by side, and saves while it runs | 128 MiB of programs by zlib in 1,155 ms with eight tasks and 4,050 to 4,300 with one, 256 MiB by LZ4 in 135 and 217; the slowest of some 10,000 saves beside the driver's 30-second round 12 to 17 ms, 31 to 59 before; 1,200 programs stored by that round take 59,617 KiB, 66,400 before | `h2release-7.4tls`, 2026-12-28, medians of five rounds for the counts, six to nine for the times | the record, "Compression that goes on, tries again and runs side by side" |

A snapshot pass is one run of the thread that copies a master to a slave
([SYNC_DESIGN.md](SYNC_DESIGN.md)). The thread looks for work every 5.12 s.
"Carried" is DragonFly's way, before the two levers
([GLOSSARY.md](GLOSSARY.md)) shortened it.

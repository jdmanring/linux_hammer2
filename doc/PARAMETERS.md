# Module parameters

Every setting of the module: its default, whether it can be changed, and what
changing it does. The driver has no configuration file. What belongs to one mount
is a mount option ([README.capabilities.md](README.capabilities.md#mounting)), and
what belongs to one file or directory is set with the `hammer2` command
([USER_GUIDE.md](USER_GUIDE.md)).

**The defaults are right for ordinary use.** Change one to measure something, to
save memory, or because this page or the user guide says so.

## Read and change one

A parameter has one value for all volumes on the machine.

| to | run |
|---|---|
| list all | `ls /sys/module/hammer2/parameters` |
| read one | `cat /sys/module/hammer2/parameters/dedup_enable` |
| change one now, until the module is unloaded | `echo 0 \| sudo tee /sys/module/hammer2/parameters/dedup_enable` |
| change one for good | put `options hammer2 dedup_enable=0` in `/etc/modprobe.d/hammer2.conf`, and load the module again |

A value "at load" can be given only the second way or to `insmod`, as
`insmod hammer2.ko nofs_scope=0`. A counter is read and not set.

## The ordinary build

### Writing and space

| parameter | default | changed | what it does |
|---|---|---|---|
| `dedup_enable` | 1 | any time | 0 stops the driver from looking for a block that is on the volume already. Equal data then takes its full space |
| `always_compress` | 0 | any time | 1 tries to compress every block of a file with compression set. 0 soon stops trying on a file whose blocks do not get smaller |
| `comp_tasks` | 8 | any time | how many tasks compress the blocks of one file side by side. 1 leaves it to the task that writes |
| `sync_threads` | 4 | any time | how many tasks write the inodes of one PFS in a `sync`. At most 16 and the number of processors. A PFS with several copies always uses one |
| `bulkfree_tps` | 0 | any time | how many blocks of the index `hammer2 bulkfree` looks at in a second. 0 is no limit. DragonFly's default is 5000; set it if a bulkfree disturbs other programs |
| `limit_scan_depth` | 0 | any time | below which level a bulkfree puts parts of the tree off until later, once a quarter of `limit_saved_chains` wait. Below level 16 it always does |
| `limit_saved_chains` | from memory | any time | how many parts may wait in a bulkfree before it holds back. Computed when the module loads, over a value given there |

### Reading and memory

| parameter | default | changed | what it does |
|---|---|---|---|
| `cluster_data_read` | 4 | any time | 0 turns off reading ahead for blocks of file data that go through the device's cache. Every value from 1 up does the same |
| `cluster_meta_read` | 1 | any time | the same for blocks of the index |
| `folio_radix` | 21 | any time, for files opened new | the largest piece in which a file is held in memory, as a power of two: 16 is 64 KiB, 21 is 2 MiB |
| `dio_limit` | from memory | any time | how many blocks nobody uses the driver keeps ready for each device. The default is one for each 64 pages of memory, at most 100,000. A value under 256 counts as 256 |
| `io_buf_only` | 0 | at load | 1 reads and writes every block of the device through the driver's own memory and not the page cache. Slower; it is there for tests ([IO_MODEL.md](IO_MODEL.md)) |
| `nofs_scope` | 1 | at load | 0 lets the kernel come back into a file system for memory while the driver holds a lock. **The machine can hang.** It is there to measure what the protection costs |

### Copies and clusters

| parameter | default | changed | what it does |
|---|---|---|---|
| `remote_timeout_ms` | 10000 | any time | how long a request waits for another computer, in milliseconds. It is also the length of a lease, so **every member of a lease cluster needs the same value**, since a member gives its vote to none that has another. Set it for good and not only now |
| `lease_ack_ms` | 30000 | any time | how long the writer's `fsync` waits until enough members have the data, before it answers `ETIMEDOUT` |
| `lease_p3_ms` | 60000 | any time | how long a member that is to become the writer may take to bring its volume back to the last agreed state, before the mount answers `EBUSY`. Raise it for a volume of many million files |
| `cluster_tls_required` | 0 | any time | 1 refuses a link to another computer without TLS |
| `cluster_tls_timeout_ms` | 10000 | at load | how long the start of a TLS link may take |
| `sync_snapshot` | 1 | any time | 0 copies from the master as it changes, and not from a snapshot of it. The older way, kept for comparison ([SYNC_DESIGN.md](SYNC_DESIGN.md)) |
| `sync_walks` | 1 | any time | 0 goes over the whole PFS root once more after each pass. Slower, kept for comparison |
| `sync_prune` | 0 | any time | 1 skips the parts of the tree that did not change since the last pass. Faster, but a slave that was changed by itself can stay wrong for `sync_prune_k` passes. Setting it marks the kernel as tainted. A member of a lease does it always, since nobody else can write there |
| `sync_prune_k` | 12 | any time | after how many such passes one looks at everything |
| `sync_prune_missed` | 0 | any time | the driver sets it to 1 when that full look finds something that was skipped, and skips nothing more. Write 0 after you have found the reason |

### Messages and counters

| parameter | default | changed | what it does |
|---|---|---|---|
| `debug` | 0 | any time | more lines in the kernel log, as a sum of bits: `0x0100` the link to another computer, `0x0400` each frame on it, `0x4000` index blocks that go into their parent, `0x8000` passes and snapshots. Can be many lines |
| `kdmsg_debug` | 1 | any time | how much the message layer of that link writes to the kernel log. 0 is silent |
| `alloc_data_bytes`, `alloc_meta_bytes` | counters | | bytes given out since the load, for file data and for all else |
| `data_rewrites` | counter | | blocks of file data that got a new place |
| `comp_again` | counter | | blocks that a second try at compression made smaller |
| `comp_joined` | counter | | blocks whose compression went on from the save before |
| `io_large_folios` | counter | | how often the device's cache held a piece larger than one block |

`cluster_meta_read`, `cluster_data_read`, `dedup_enable`, `always_compress`,
`dio_limit`, `bulkfree_tps`, `limit_scan_depth`, `limit_saved_chains` and `debug`
come from DragonFly or its FreeBSD port, where they are `sysctl` variables named
`vfs.hammer2.*`. The rest are this port's own.

## Parameters of a debug build

A module built with `HAMMER2_LOCKDEBUG=1` has these as well. **Never set one on a
volume whose data you need**: they stop the driver at one point or make one step
fail, so that a test can reach a rare moment. The scripts under `script/` set them.

- `..._hold_ms` is a wait in milliseconds. 0 waits nowhere. "Once" means that the
  parameter sets itself back to 0 when it is used; the others wait every time.
- "The control" is a setting that takes a protection out, so that the test can show
  that it notices.
- Each is described in full above its line in `src/sys/fs/hammer2/`.

### Mounting, unmounting and panics

| parameter | default | what it does | script |
|---|---|---|---|
| `debug_hpanic` | 0 | 1 stops the next mount as a panic of the driver would, 2 the second sync after it is set, 3 the next insert into an index block. The kernel goes on, and the volume writes nothing more | `hpanic-contain.sh` |
| `pfsalloc_hold_ms` | 0 | waits after the search of the list of PFSes and before the PFS is made or joined, so an unmount can come between | `pfs-create-race.sh`, `cluster-wire.sh` |
| `pfsalloc_walk_hold_ms` | 0 | waits inside that search, between two entries, so an unmount can free the entry just read | `pfs-create-race.sh` |
| `snapshot_hold_ms` | 0 | waits in a snapshot after its transaction opens and before the root is locked, so an `fsync` of the root directory can flush it there | `sync-root-entry.sh`, `cluster-wire.sh` |
| `inum_seed` | 1 | 0 leaves the next inode number to the mount, as DragonFly does. The control | `inode-number.sh` |
| `order_check` | 0 | counter: changes of an inode made without its order. It must stay 0 | `cluster-quorum.sh`, `throughput.sh` |
| `order_check_off` | 0 | counter: the same while `xop_order_off` is set. If it stays 0 then, the check sees nothing | `cluster-quorum.sh` |

### Failures made on purpose

| parameter | default | what it does | script |
|---|---|---|---|
| `fail_alloc_after` | 0 | refuses every allocation of space past this many, as a full volume does. 0 refuses none | `refused-writes.sh`, `commit-group.sh`, `bad-copy.sh`, `dfly-enospc.sh` and the cluster scripts |
| `fail_alloc_count` | 0 | how many refusals `fail_alloc_after` makes before it sets itself to 0. 0 is no end | the same |
| `fail_alloc_dev` | 0 | the device number (`st_rdev`) of the one disk that counts and refuses. 0 is every disk | `bad-copy.sh` |
| `fail_alloc_seen` | 0 | counter of the allocations seen. Write 0 to begin again | the same as `fail_alloc_after` |
| `fail_cache_flush` | 0 | the next cache flush before the volume header (1) or after it (2) answers `EIO`; 3 fails the flush of the chains instead. Works once | `cluster-wire.sh`, `ioctl-remote.sh` |
| `limit_dirty_inodes` | from memory | how many inodes may wait to be written before a call that changes something waits too | `refused-writes.sh` |

### Reading and seeking

| parameter | default | what it does | script |
|---|---|---|---|
| `seek_scanall` | 0 | 1 answers every seek and map by the scan of all copies in place of the walk, to compare the two | `seek-matrix.sh`, `cluster-quorum.sh`, `cluster-sync.sh` |
| `seek_walked` | 0 | counter: reads of the tree that the walk answered | the same |
| `seek_fellback` | 0 | counter: reads that went from the walk to the scan | `cluster-quorum.sh`, `cluster-sync.sh` |
| `seek_agree_break` | 0 | 1 or 2 breaks the comparison of the copies' answers. The control | `cluster-quorum.sh` |
| `seek_fail_elm` | -1 | the number of the copy whose walk fails. -1 is none | `cluster-quorum.sh` |
| `scan_fail_elm` | -1 | the number of the copy whose scan of a file ends with `EIO` before its first block. -1 is none | `cluster-quorum.sh` |
| `seek_depth_max` | 16 | how deep the walk goes before it refuses the tree. Lower it to reach the limit with a sound file | `seek-matrix.sh`, `cluster-quorum.sh` |
| `seek_media_only` | 0 | 1 makes the walk skip blocks that wait to be written, so it answers from what the last commit left. The control | `seek-matrix.sh` |
| `seek_leaf` | 1 | how a search for a hole treats an index block that is counted as full: 1 steps over it when that is safe, 0 never does, 2 trusts the count always, which is the control | `seek-matrix.sh` |
| `seek_leaf_skipped` | 0 | counter: index blocks stepped over | `seek-matrix.sh` |
| `seek_hold_ms` | 0 | waits in a seek after the file's size is read, so a truncate can come between | `seek-matrix.sh` |
| `seek_tag_hold_ms` | 0 | waits between the look at the page cache and the look at the tree, so a write to the disk can end there | `seek-matrix.sh` |
| `near_hold_ms` | 0 | a search of the inode index sleeps this long, once, between finding the block it begins at and locking it, so a sync can fold that block into its parent | `names.sh` |
| `place_hold_ms` | 0 | a random read sleeps this long, once, after its block was looked for and before its folio is in the cache | `big-folio.sh`, `filled` |
| `iblock_hold_ms` | 0 | a seek sleeps this long, once, with its file's inode locked and that inode's device block in use | `commit-group.sh`, `share` |

### Writing

| parameter | default | what it does | script |
|---|---|---|---|
| `write_except` | -1 | writes each block on every copy but the one of this number, so two masters hold different data. -1 is none | `cluster-quorum.sh`, `cluster-sync.sh` |
| `check_hold_ms` | 0 | waits before a block asks whether it may share its place on the disk, so the file's check method can change there | `refused-writes.sh` |
| `blockdirty_hold_ms` | 0 | waits between the look at the file's size and the change of its page, so a truncate can come between | `refused-writes.sh` |
| `folio_changed` | 0 | counter: pages that changed while they were written. Only in a build with `HAMMER2_FOLIO_SAMPLE` | `throughput.sh` |
| `xop_fills` | 0 | counter: blocks completed because a write covered only a part | `cluster-quorum.sh`, `cluster-sync.sh` |
| `xop_fill_reads` | 0 | counter: those that had to be read from the disk for it | `cluster-quorum.sh` |
| `write_tid_next` | 0 | the next file block written goes out at this transaction id, so two holders write one block at one id with different bytes, or a holder writes one below the cut its successor was elected at; clears itself | `cluster-three.sh`, `H2_THREE=missed`; `cluster-wire.sh`, `H2_LEASE_DEMOTE=small` |
| `noname_hold_ms` | 0 | a refused create sleeps this long with its inode made and its directory locked, so a sync meets an inode without a name | `refused-writes.sh` |
| `syncq_hold_ms` | 0 | a sync sleeps this long, once, between a file's writeback and the lock of its inode | `commit-group.sh`, `range`, `append` and `fold` |
| `synclk_hold_ms` | 0 | a sync sleeps this long, once, between the lock of a file's inode and the flush of its chains | `commit-group.sh`, `direct` |
| `write_hold_ms` | 0 | a write sleeps this long, once, past the lock its timestamp takes and ahead of its folio | `commit-group.sh`, `direct` |
| `direct_hold_ms` | 0 | while set, a block written straight from its file waits this many milliseconds before it goes to the device | `commit-group.sh`, `direct`; `big-folio.sh` |
| `wsize_hold_ms` | 0 | a block's writeback sleeps this long after its folio is marked clean and ahead of the chain that names its place | `commit-group.sh`, `range`, `under` and `fold`; `refused-writes.sh` |

### The order of changes on one inode

| parameter | default | what it does | script |
|---|---|---|---|
| `xop_order_off` | 0 | 1 takes no order, so an operation that runs again has no protection. The control | `cluster-quorum.sh` |
| `xop_gap_ms` | 0 | how long the operation named in `xop_gap_desc` waits between one copy and the next, with the order held. A change is then on one master and not on the other | `cluster-quorum.sh` |
| `xop_gap_desc` | empty | the operation that waits, by the name of its descriptor, such as `strategy_write` or `inode_chain_sync`. Empty is none | `cluster-quorum.sh` |
| `xop_reruns` | 0 | counter: operations that ran again because the copies disagreed the first time | `cluster-quorum.sh` |

### The copying thread

| parameter | default | what it does | script |
|---|---|---|---|
| `sync_freeze` | 0 | 1 stops every copying thread and returns when all have stopped, 0 lets them go on. Reading it gives the number stopped | `cluster-sync.sh`, `bad-copy.sh`, `inode-number.sh` and the cluster scripts |
| `sync_slave_nofront` | 0 | 1 keeps the changes of programs off every slave, so only the copying thread writes there | `cluster-sync.sh`, `bad-copy.sh`, `inode-number.sh` |
| `sync_assert_cn` | 0 | 1 promises that nobody else writes the slave, so the shorter second check runs on one machine. Set it only while the PFS is not mounted | `cluster-sync.sh` |
| `sync_narrow_alter` | 0 | before the next so many short checks, one inode of the slave outside the checked ones is destroyed. The control | `cluster-sync.sh` |
| `sync_prune_alter` | 0 | after the next so many shortened passes, one inode that they skipped is destroyed on the slave, which only a full pass sees | `cluster-sync.sh` |
| `sync_prune_alter_raise` | 0 | 1 makes `sync_prune_alter` change the inode to a newer one in place of destroying it | `cluster-sync.sh` |
| `sync_prune_alter_held` | 0 | 1 makes `sync_prune_alter` take an inode that a program has in memory | `cluster-sync.sh` |
| `sync_audit_hold_ms` | 0 | waits before the full check that follows a shortened pass | `cluster-sync.sh` |
| `sync_audit_early_ms` | 0 | a pass that owes a full check waits after its snapshot and before its first round | `cluster-sync.sh` |
| `sync_scan_hold_ms` | 0 | waits between a pass's snapshot and its first round, so a failure can be set for the scan alone | `cluster-sync.sh`, `bad-copy.sh` |
| `sync_round_hold_ms` | 0 | waits after a round that changed something and before the next | `cluster-wire.sh`, `cluster-three.sh` |
| `sync_level_hold_ms` | 0 | waits in a verified pass between the delete of its snapshot and the record of its state, so an election can come between | `cluster-wire.sh` |
| `sync_verdict_hold_ms` | 0 | a lease member's shortened pass waits before it records that it verified | `cluster-wire.sh` |
| `sync_live_defer_inum` | 0 | the number of the inode that the next two parameters mean | `cluster-sync.sh`, `bad-copy.sh` |
| `sync_live_defer_hold_ms` | 0 | a pass without a snapshot that meets that inode holds its block this long. Works once | `cluster-sync.sh` |
| `sync_stamp_hold_ms` | 0 | a pass that has read that inode waits before it marks it as copied, so it can be removed there. Works once | `bad-copy.sh` |
| `sync_lease_live` | 0 | 1 lets a lease member copy without a snapshot, which it refuses otherwise. The control | `cluster-wire.sh` |
| `rootsync_mode` | 1 | 0 writes the PFS root in a sync as DragonFly does, though it changed meanwhile. The control | `sync-root-entry.sh` |
| `rootsync_free` | 8 | how often a sync starts again for a root that changed before it holds the root until it is written | `sync-root-entry.sh` |
| `rootsync_hold_ms` | 0 | a sync waits before it locks the root for its second stage | `sync-root-entry.sh` |
| `sync_force_rescan` | 0 | the next that many passes start as if the rescan set had overflowed, so the pass that compares every inode runs on demand | `cluster-sync.sh`, `H2_FORCE_RESCAN=1` |
| `sync_fail_stamp` | 0 | the next that many PFS-root stamps of a round that acted on nothing report `EIO`, as a failed stamp would | `cluster-sync.sh`, `H2_FAIL_STAMP=1` |
| `sync_collapse_parent` | 0 | collapses the synchronization insert's indirect parent into its own at the insert's second or first release of it, as the flusher can, and clears itself | `cluster-sync.sh`, `H2_COLLAPSE=1` or `2`, written late under `H2_COLLAPSE_LATE=1` |
| `sync_interflush` | 0 | 1 or 2, spent once: a pass that kept chains runs the flush of a mounted PFS's sync between its scan and its own flush, where an unmount's sync once landed; 2 marks the kept chains ahead of it, which is the control | `cluster-sync.sh`, `H2_INTERFLUSH` |
| `sync_veto_hook` | 0 | 1 to 7, spent once: makes one of the conditions true for which a pass must not prune | `cluster-sync.sh`, `H2_VETO_HOOK` |
| `rootsync_syncs`, `rootsync_restarts`, `rootsync_root_restarts`, `rootsync_root_max`, `rootsync_hold_ns`, `rootsync_hold_max_ns` | 0 | counters, not knobs: syncs, stage 1 restarts, the restarts the root caused and the most in one sync, and the hold's total and longest time; the script writes 0 to each before a run | `sync-root-entry.sh` |

### The link to another computer

| parameter | default | what it does | script |
|---|---|---|---|
| `link_hold_ms` | 0 | waits when a link is replaced, after the old one is quiet | `cluster-dmsg.sh` |
| `volconf_hold_ms` | 0 | waits between the making of a message about the volume's settings and its sending | `cluster-dmsg.sh` |
| `cdevfree_hold_ms` | 0 | waits before a link's device is freed, so an unmount reads the counts first | `cluster-wire.sh` |
| `snapreq_hold_ms` | 0 | waits before a pass asks another computer for a snapshot, so two can ask each other at once | `cluster-three.sh` |
| `snapdel_hold_ms` | 0 | waits before a pass deletes the snapshot it read from, and once more after that snapshot's PFS is freed | `cluster-wire.sh` |
| `detach_late` | 0 | while set, a link's work item leaves a remote slot whose span has gone, as a busy `hammer2_mntlk` does, so the next registration meets the slot | `cluster-wire.sh`, `H2_WIRE_SNAPHOLD=newkey` |
| `snaps_leave` | 0 | while set, a link's end forgets the snapshots it took for its peer without deleting them, as a crash does | `cluster-wire.sh`, `H2_WIRE_SNAPHOLD=newkey`, on the serving side |
| `slot_hold_ms` | 0 | a busy wait between a frontend's read of a remote element's slot and its look at the device, so the end of a link can be aimed between the two | `cluster-wire.sh`, `H2_WIRE_SLOTHOLD` |
| `dmsg_abort_hold_ms` | 0 | the next abort of a peer's or this host's HM2 transaction sleeps this long, once, after its state is marked and before its simulated reply is handled, so the call's own time-out writes into the window | `cluster-wire.sh`, `H2_WIRE_SILENCE=abort` |
| `rcall_open_hold_ms` | 0 | the next request to a peer sleeps this long, once, between its test of the link and the making of its transaction, so the link's threads can go in between | `cluster-wire.sh`, `H2_WIRE_SILENCE=late` |
| `rcall_write_hold_ms` | 0 | the next request to have made a transaction sleeps this long, once, before it writes it, so the device carrying the link can be unmounted in between | `cluster-wire.sh`, `H2_WIRE_SILENCE=late` |
| `send_hold_ms` | 0 | a link's writer sleeps this long before each frame, so an unmount's ten-second bound shuts the socket under one; the unmount must return 0 and not end on `SIGPIPE` as the socket is closed. The control writes without `RWF_NOSIGNAL` | `cluster-dmsg.sh` `H2_DMSG_HOLDS=1` |
| `reread_hold_ms` | 0 | a PFS root read again sleeps this long between its XOP and the root's lock, while two readers list the root | `cluster-wire.sh`, `H2_LEASE_HEALTHY=shared` |
| `mapped_fail` | 0 | the first file of the next walk over a replica's mapped files answers the errno written, once | `cluster-wire.sh`, `H2_LEASE_HEALTHY=shared` |
| `remote_unclosed_max` | 4096 | how many calls ended here and not by the peer may stand open before the link is ended, 4096 in every build and settable in this one | `cluster-wire.sh`, `H2_WIRE_UNCLOSED` |
| `rload_hold_ms` | 0 | a block that came from a peer waits this many milliseconds before it is loaded, so that two versions of one block are held at once; the cell sets 200, and its lookups start 100 ms after they drop the caches, so that the holder's writes come between a read's block and a lookup's | `cluster-wire.sh`, `H2_LEASE=replica` |

### The lease

| parameter | default | what it does | script |
|---|---|---|---|
| `lease_grant` | write only | write `LABEL TERM` to grant that term for the mounted PFS. The result is in the kernel log | `cluster-wire.sh`, `ioctl-remote.sh`, `f4-roundtrip.sh` |
| `lease_ask` | write only | write `LABEL rec` or `LABEL term N` to send that command over the link. The answer is in the kernel log | `cluster-wire.sh`, `cluster-dmsg.sh` |
| `lease_elect` | write only | write `LABEL` to run an election. The write fails with `EAGAIN` if this member did not win | `cluster-wire.sh` |
| `lease_plaintext` | 0 | 1 answers lease commands on a link without TLS, which are refused otherwise | `cluster-dmsg.sh` |
| `lease_ack_off` | 0 | 1 makes the writer's `fsync` return without an answer from another member | `cluster-wire.sh` |
| `lease_hint_off` | 0 | 1 makes `fsync` wake no other member, so one copies at its next look, up to 5 s later. The control | `cluster-wire.sh` |
| `lease_rec_lost` | 0 | 1 answers every lease command with an empty record, as a member with a new disk does | `cluster-wire.sh` |
| `lease_elect_hold_ms` | 0 | waits in an election after the records are read, so an unmount can come between | `cluster-wire.sh`, `cluster-three.sh` |
| `lease_persist_hold_ms` | 0 | waits after a granted term is on the disk and before the answer, so the power can be cut there | `ioctl-remote.sh` |
| `fail_lease_at` | empty | `prepare`, `persist` or `grant` stops the next election for 120 s at that point, so the power can be cut there. Works once | `cluster-wire.sh`, `cluster-three.sh`, `ioctl-remote.sh` |
| `lease_verified_skew` | 0 | a replica's VERIFIED sent with its term (1) or its cut (2) one past what its pass verified, so a run can show the holder credits neither; 3 sends it as an older version does | `cluster-wire.sh`'s lease cells |
| `lease_p3_hold_ms` | 0 | while set, an election's rollback sleeps this long after each round that acted | `cluster-wire.sh`, the `promote` cell's `long` arm |
| `lease_renew_hold_ms` | 0 | the replica's next renewal sleeps this long, once, ahead of its message, so the holder's bound can pass | `cluster-wire.sh`'s lease cells |
| `lease_ack_idle_off` | 0 | a holder's `fsync` does not credit an unchanged tree, the control of the idle compare | `cluster-wire.sh`'s lease cells |

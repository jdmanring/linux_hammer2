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

To find the code behind one, search for its name:
`grep -rn 'module_param.*(dedup_enable' src/` prints the file and the variable that
holds it, and a search for that variable shows every place that reads it.

A value "at load" can be given only the second way or to `insmod`, as
`insmod hammer2.ko nofs_scope=0`. A counter is read and not set.

## The ordinary build

### Writing and space

| parameter | default | changed | what it does |
|---|---|---|---|
| `dedup_enable` | 1 | any time | 0 stops the driver from looking for a block that is on the volume already. Equal data then takes its full space |
| `always_compress` | 0 | any time | 1 tries to compress every block of a file with compression set. 0 soon stops trying on a file whose blocks do not get smaller |
| `comp_tasks` | 8 | any time | how many tasks compress the blocks of one file side by side. 1 leaves it to the task that writes |
| `sync_threads` | 4 | any time | how many tasks write the inodes of one PFS in a commit, and twice as many while a program waits in `sync(2)` or `syncfs(2)`. The same number less one writes the files' data ahead of them. At most 16 and the number of processors. A PFS with several copies always uses one |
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
| `savelog_count` | counters | | saves that went to the save log, and records that a mount put back after a power cut |
| `io_large_folios` | counter | | how often the device's cache held a piece larger than one block |

`cluster_meta_read`, `cluster_data_read`, `dedup_enable`, `always_compress`,
`dio_limit`, `bulkfree_tps`, `limit_scan_depth`, `limit_saved_chains` and `debug`
come from DragonFly or its FreeBSD port, where they are `sysctl` variables named
`vfs.hammer2.*`. The rest are this port's own.

## A name that is not on this page

It belongs to a debug build, exists only for the tests, and is not in the module you
normally build: [PARAMETERS_DEBUG.md](PARAMETERS_DEBUG.md).

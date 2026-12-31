# Packaging Notes

What a packager needs to know about the module. Nothing here is packaged
by this repository; `make install` and `make uninstall` (README.md,
"Start") are the supported installation.

## Kernel

The module builds against the kernel of record, 7.4, and refuses an
older one at compile time (`hammer2_os.h`). 1.0.168 is the last version
that builds against 7.3, and it takes no fixes (`RELEASE_POLICY.md`), so
a package for a 7.3 kernel pins 1.0.168. It imports `crc32c`, `xxh64`,
SHA-256, LZ4 and zlib from the kernel's libraries (`nm -u hammer2.ko`),
so the kernel needs `CONFIG_CRC32`, `CONFIG_XXHASH`,
`CONFIG_CRYPTO_LIB_SHA256`, `CONFIG_LZ4_COMPRESS`,
`CONFIG_LZ4_DECOMPRESS`, `CONFIG_ZLIB_DEFLATE` and `CONFIG_ZLIB_INFLATE`.
`CONFIG_LZ4HC_COMPRESS` is optional: with it the module needs
`lz4hc_compress`, which most kernels build as a module, and compresses some
blocks a second time (`README.porting.md`, "When a block is compressed
again"); without it the build leaves that out.
It also needs `CONFIG_TRANSPARENT_HUGEPAGE`, without which the block
layer caps the block size below the format's 64 KiB and the build
stops at an assertion (`hammer2_io.c`), `CONFIG_NET` for the cluster
link's socket calls, and `CONFIG_HIGHMEM` off, which `hammer2_io.c`
also asserts. A 32-bit kernel is not on the roadmap; no assertion names
one, and none has been built. The kernels this port is tested on are
64-bit and configured this way; on a kernel that builds the libraries as modules,
`modprobe hammer2` loads them first, and `insmod` does not.

The link's TLS options need more. `CONFIG_NET_HANDSHAKE` has no prompt
of its own in 7.4, as in 7.3: the kernel turns it on only with `SUNRPC`, `NVME_TCP`
or `NVME_TARGET_TCP`, and without it the module builds, loads and
refuses `cluster_tls=psk` with `EOPNOTSUPP` (`hammer2_iocom.c`). The
kernels the TLS link is tested on also carry `CONFIG_TLS` and the AEADs
kernel TLS installs, `CRYPTO_GCM`, `CRYPTO_CHACHA20POLY1305` and
`CRYPTO_CCM`; a build without ChaCha20-Poly1305 completed a handshake
on it and then failed to install it (`doc/README.testing.md`).

## A kernel that takes only signed modules

A kernel started under Secure Boot, or one that is set to load signed modules
only, refuses the module that `make` builds: `modprobe` says `Key was rejected by
service`, or `Operation not permitted`. Sign `hammer2.ko` with a key that kernel
trusts, as your distribution describes for modules you build yourself, often with
`mokutil`, or turn Secure Boot off. `make install` signs nothing, and signing has
not been tested here.

## Userland

Formatting, PFS management, snapshots and checking come from
[hammer2-utils](https://github.com/kusumi/hammer2-utils): `newfs_hammer2`,
`hammer2` and `fsck_hammer2`. No `mount.hammer2` helper is needed: the
source is `<device>@LABEL`, or `<dev1>:<dev2>@LABEL` for a filesystem across
volumes, and the module's own options are `emerg`, `cluster_fd=` and the
link's TLS inputs `cluster_tls=psk`, `cluster_tls_role`,
`cluster_tls_keyring`, `cluster_tls_key` and `cluster_tls_clid`, which binds
a cluster id to the key before it (up to ten). A TLS link also needs `tlshd`
from ktls-utils running on each host; 1.5.0 is the version tested. Three
module parameters bear on the link. `remote_timeout_ms` (10000, writable)
bounds a request's wait for the peer and is a lease's length. Every member
of a lease cluster runs one value: a member with another grants no term, so
set it in `/etc/modprobe.d` and not in `/sys` alone.
`cluster_tls_timeout_ms` (10000, fixed at load) bounds a handshake.
`cluster_tls_required` (0) refuses an intake that asks for no TLS when set
to 1. A fourth, `lease_ack_ms` (30000, writable), bounds a lease holder's
`fsync` waiting for a replica to hold its commit; the ask that wakes the
replica's pass is inside that bound. A fifth, `lease_p3_ms` (60000,
writable), bounds the rollback a replica runs before it takes a term at its
remount.

## Module parameters

A loaded module's parameters are under
`/sys/module/hammer2/parameters/`, and `modprobe` and `insmod` take them
as `name=value`. A parameter is one value for every mount on the
machine. The link's and the lease's are in "Userland" above. The
synchronization pass's, `sync_snapshot` and `sync_prune_k` among them,
are in `doc/SYNC_DESIGN.md`, the I/O layer's `io_buf_only` and
`io_large_folios` in `doc/IO_MODEL.md`, and the read-only counters
in `doc/PORT_DIFFERENCES.md` and the scripts that read them.

The first table has the carried ones. All but `debug` are tunables the FreeBSD
port exports under its `vfs.hammer2` sysctl tree, and DragonFly exports
the same ones but `limit_scan_depth`; `debug` is DragonFly's. Each
keeps its name less the prefix and its default there, and is writable
while a volume is mounted. The comment above their declarations in
`hammer2_vfsops.c` says why the read-only half of that tree, the
allocation counters, is not exported this way.

| parameter | default | what reads it |
|---|---|---|
| `cluster_meta_read`, `cluster_data_read` | 1, 4 | `hammer2_io_readahead()`, as the read-ahead hint for a metadata block and for a data block; a value below 1 turns read-ahead off for that kind of block |
| `dedup_enable` | 1 | `hammer2_dedup_record()` and `hammer2_dedup_lookup()`; 0 stops the write path from looking for an identical block |
| `always_compress` | 0 | `hammer2_compress_and_write()`; nonzero tries to compress every block of a file with compression set, past the heuristic that skips most attempts on a file whose blocks have not been shrinking |
| `dio_limit` | 256 | `hammer2_io_putblk()`, as the count of free buffers a device keeps cached before it cleans them out; read as no less than 256 and no more than 1048576 |
| `bulkfree_tps` | 5000 | `h2_bulkfree_callback()`, as the chains a bulkfree scan visits in a second before it sleeps the rest of that second |
| `limit_scan_depth` | 0 | `hammer2_bulkfree_scan()`, as the depth past which the scan defers a subtree once its list of deferred chains is a quarter of `limit_saved_chains` |
| `limit_saved_chains` | set at load | `hammer2_bulkfree_scan()`, as the length of that list at which the scan logs that it is backing off; `hammer2_init_limits()` sets it from the machine's memory when the module loads, over a value given on the command line |
| `debug` | 0 | the core's debug prints, as a bit mask |

These are this port's own:

| parameter | default | what reads it |
|---|---|---|
| `folio_radix` | 21 | `hammer2_igetv()`, as the largest folio a regular file is cached in, a power of two between 16 (one block of 64 KiB) and 21 (2 MiB); read when the file's inode is brought into memory |
| `sync_threads` | 4 | `hammer2_sync_queue_all()`, as the threads one PFS's sync writes its inodes with, the caller among them; at most 16 and the machine's CPUs, and a PFS of several elements keeps to one |
| `comp_tasks` | 8 | `hammer2_compress_ahead()`, as the tasks that compress the blocks of one writeback side by side, the caller among them; 1 leaves it to the caller |
| `comp_again`, `comp_joined` | read only | counts since the module was loaded: blocks stored smaller by the second try, and blocks whose compression went on from their last save |

A build with a test flag (`doc/ARCHITECTURE.md`, "Build knobs") adds
the fault and probe parameters the fleet scripts of
`doc/README.testing.md` set and read, and they are not listed here. For the
list of your own build, run `ls /sys/module/hammer2/parameters` with the module
loaded.

## Root on HAMMER2

`script/root-boot.sh` boots a kernel whose root filesystem is a HAMMER2
volume: an initramfs holding the module and an init that reads `root=`
from the kernel command line (`root=/dev/vda@LABEL rootfstype=hammer2`),
mounts the volume, moves the mount over `/` and executes `/sbin/init`
from it. Its control boots against a label not on the volume and must
fail at the mount. No distribution initramfs generator (mkinitcpio,
dracut) has been configured or read here.

## Not provided

No DKMS configuration, udev rules or distribution package is shipped or
tested.

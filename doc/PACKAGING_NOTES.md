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

[PARAMETERS.md](PARAMETERS.md) lists every one with its default and what changing it
does. A package needs to set none. The two that a cluster's administrator sets for
good go into `/etc/modprobe.d`: `remote_timeout_ms`, the same on every member, and
`cluster_tls_required`.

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

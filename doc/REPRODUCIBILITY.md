# Reproducing the Verification

How to go from a clone to the gates, and from the gates to the fleet
runs. `doc/README.testing.md` is the authority: every gate and fleet
script, what each proves, and the guest kernels' configuration.

## 1. The host

- A kernel build tree of the kernel of record, 7.4, the version
  `script/test-syntax.sh` pins as `KERNEL_REF`, configured with the
  options `doc/PACKAGING_NOTES.md` lists.
- `make`, `gcc`, `clang`, `git`, `bash`, `dash`, `busybox`, `vale`,
  `python3`, `sparse`, the xxHash library with its headers, `perl` (for
  `test-checkpatch.sh`), and for the fleet
  `qemu`, `libvirt` (`virsh`) and `ssh`.
- For `test-provenance.sh`, a clone of DragonFly BSD in the folder that
  `H2_CLONE_DIR` names. It compares the design document here with the original,
  and says COULD-NOT-RUN without one.
- [hammer2-utils](https://github.com/kusumi/hammer2-utils) built, for
  `newfs_hammer2`, `hammer2` and `fsck_hammer2`.

```sh
git clone https://github.com/jdmanring/linux_hammer2.git
cd linux_hammer2
make KDIR=/path/to/linux-7.4
```

## 2. The gates

One script per gate, each run on its own; there is no aggregate
runner. Most need only this machine and the prerequisites above:
`test-syntax.sh` needs the 7.4 tree and both compilers,
`test-checkpatch.sh` the checker its baseline names, and each reports
COULD-NOT-RUN (exit 2) without them. Two need a guest:

```sh
for g in script/test-*.sh; do bash "$g"; echo "$g exit $?"; done
```

Exit 0 passes, 1 fails, and 2 means the instrument could not run, which
is neither. `script/pre-push-check.sh` runs what a push needs without a
guest: the module build (`script/build-check.sh`, against the plain tree
of record and against `KDIR` when the two differ), every gate but the
two fleet gates, a remake of `compile_commands.json`, and the selftest
of every script under `script/` that has one, fleet harnesses included.
It fetches `checkpatch.pl` at the baseline's kernel version when no cached
copy matches the baseline's hash.

## 3. The guests

The fleet gates (`test-fixtures.sh`, `test-enospc.sh`) and the fleet
scripts (`cluster-sync.sh`, `cluster-wire.sh` and the rest the testing
document lists) drive libvirt guests over ssh as root:

- `H2_GUEST` names the libvirt domain and `H2_GUEST_SSH` its ssh target
  (`cluster-wire.sh` takes `H2_GUEST_A`, `H2_GUEST_B` and their `_SSH`
  variables for its two guests). `H2_LIBVIRT_URI` is the connection
  `virsh` is given, `qemu:///system` unless set.
- `cluster-wire.sh` runs its relay, `test/h2loop.c`, on the host:
  `H2_HOST_ADDR` (192.168.122.1) is the address the guests dial and
  `H2_RELAY_PORT` (4800) the port it listens on. `H2_WIRE_SEED` (11)
  seeds the relay's choices, so a run repeats, and `H2_WIRE_DELAY`,
  `H2_WIRE_LOSS` and `H2_WIRE_DUP`, unset by default, are handed to
  the relay as its `--delay-max`, `--loss` and `--dup`.
- `H2_FIXTURE_START=1` lets a gate start a guest that is off;
  `H2_FIXTURE_DIR` is where images and kept reports go.
- `KDIR` must be the tree of the kernel that the guest booted. Some scripts
  build the module against it and copy it in; many take a built module in
  `H2_KO`. `doc/README.testing.md` says how to tell. `dfly-enospc.sh` runs on the
  DragonFly guest alone and needs no module.
- The maintainer's Linux guests are Artix Linux with 4 GiB and 12 vCPUs
  each, booting debug (lockdep, kmemleak), KASAN and release builds of
  7.4, each also built with kernel TLS; `doc/README.testing.md` records
  each build's configuration.
- Several fleet scripts also drive a DragonFly 6.4.2 guest, named by
  `H2_DFLY_GUEST` and `H2_DFLY_SSH` (`f4-roundtrip.sh`, `pfs-domains.sh`,
  `bulkfree.sh`, `cut-flush.sh`, `dfly-enospc.sh`, `million-tree.sh`,
  `nix-closure.sh`, `throughput.sh`), and `crash-matrix.sh` runs against
  the FreeBSD port on a guest named by `H2_FBSD_GUEST` and `H2_FBSD_SSH`;
  the guests table in `doc/history/roadmap-met.md` lists what each milestone
  needs.
- A script takes more `H2_*` variables than this page names: where its
  images go, how large they are, the labels it formats with.
  `doc/README.testing.md` lists them under "Variables". Nearly all are read as `${H2_NAME:-default}`, so
  one line prints a script's variables with the value each has when
  unset:

```sh
grep -o 'H2_[A-Z0-9_]*:-[^}]*' script/latency.sh | sort -u
```

The two fleet gates, each starting its guest if it is off:

```sh
H2_FIXTURE_START=1 KDIR=/path/to/linux-7.4 bash script/test-fixtures.sh
H2_FIXTURE_START=1 KDIR=/path/to/linux-7.4 bash script/test-enospc.sh
```

A green run reads its own report, kept under `H2_FIXTURE_DIR`, since a
gate prints little on success.

# Linux HAMMER2

A Linux kernel module that reads and writes HAMMER2, the file system of the
DragonFly BSD operating system.

[![Source checks](https://github.com/jdmanring/linux_hammer2/actions/workflows/ci.yml/badge.svg)](https://github.com/jdmanring/linux_hammer2/actions/workflows/ci.yml)
[![License: BSD-3-Clause](https://img.shields.io/badge/license-BSD--3--Clause-blue.svg)](COPYRIGHT)
[![Linux 7.4 or newer](https://img.shields.io/badge/linux-7.4%2B-informational.svg)](#requirements)

- **Snapshots.** Keep a copy of all your files as they are now. It takes a
  moment, and you can mount the copy and change it.
- **Checksums.** Every block has one unless you turn them off, so a damaged
  block gives an error instead of wrong data.
- **Compression and deduplication.** Files can be compressed. A block that
  matches one written lately is not stored again.
- **One disk, two systems.** DragonFly BSD reads what Linux wrote, and Linux
  reads what DragonFly BSD wrote.

## State

All of this works in our tests, but those ran only in virtual
machines. Do not keep your only copy of a file on it. There is no package yet,
so you build it yourself.

The last number of the version goes up with every finished
change, and 1.0 does not mean that it has years of use behind it. Use the newest state of `main`, as the steps
below do: the version is in the top row of [CHANGELOG.md](CHANGELOG.md), and tags
are rare and old.

This is an independent project, not part of DragonFly BSD.

Next is version 1.1: several computers each keep a copy of a volume,
and one of them writes. [The roadmap](doc/README.roadmap.md#at-a-glance) says what is left.

## Where to go

| You want to | Go to |
|---|---|
| try it | [Start](#start) |
| know whether it fits | [When to use it](#when-to-use-it) |
| solve a problem | [If it fails](#if-it-fails) |
| read how HAMMER2 is designed | [The design](doc/DESIGN.md), by Matthew Dillon, with notes on this module |
| find any other page | [All documents](doc/README.md) |
| have an AI assistant set it up | [AGENTS.md](AGENTS.md) |
| change the code | [CONTRIBUTING.md](CONTRIBUTING.md) |

## When to use it

Use it when you:

- want to try HAMMER2 on Linux and have a backup of every file you put on it,
- have a disk or an image from DragonFly BSD and want to work with it on Linux,
- work on HAMMER2 yourself and want to compare ports.

Do not use it when you:

- need a file system for files you cannot afford to lose. ext4, XFS and Btrfs
  come with Linux and have many users.
- only want to copy files off a HAMMER2 volume.
  [hammer2-fuse](https://github.com/kusumi/hammer2-fuse) reads one without a
  kernel module.
- run a kernel older than 7.4. The module does not build on one.
- need access control lists, extended attributes, quotas or `O_DIRECT`. The
  module has none of them today; [the roadmap](doc/README.roadmap.md) says which
  are planned.

[doc/WHAT_WORKS.md](doc/WHAT_WORKS.md) has the full list of what works, what
works with a caution and what is missing. [CHANGELOG.md](CHANGELOG.md) lists every
version, newest first, and for nearly all of them the test behind it.

## Requirements

- **Linux 7.4 or newer**, 64-bit x86. `uname -r` shows yours. The tests run on
  7.4.
- **The headers of that kernel, a C compiler and `make`.** The headers are
  there when `ls /lib/modules/$(uname -r)/build` lists files.
- **[hammer2-utils](https://github.com/kusumi/hammer2-utils)**, which makes and
  manages HAMMER2 volumes. It needs Rust 1.96 or newer. Step 1 installs it.
- **`sudo`**, since loading a module and mounting need root.

Distribution kernels have the options the module needs. For a kernel of your
own, [doc/PACKAGING_NOTES.md](doc/PACKAGING_NOTES.md) lists them.

## Start

These steps make a volume inside an ordinary file, so no disk of yours is
touched.

1. Build and install the tools. The second line copies them to where `sudo`
   finds them:

   ```sh
   git clone https://github.com/kusumi/hammer2-utils && make -C hammer2-utils install
   sudo install ~/.cargo/bin/*hammer2* /usr/local/bin/
   ```

   The first line ends with `Installed package` and the names of four tools. A
   warning about `PATH` may follow; the second line, which prints nothing, takes
   care of that.

2. Build and install the module:

   ```sh
   git clone https://github.com/jdmanring/linux_hammer2
   cd linux_hammer2
   make && make install
   ```

   The last line you see is `install success`. `make install` asks for your
   password, because it runs `sudo`.

3. Load it:

   ```sh
   sudo modprobe hammer2 && grep hammer2 /proc/filesystems
   ```

   You see a line that ends in `hammer2`.

4. Make a volume of 8 GiB in the file `scratch.img`:

   ```sh
   truncate -s 8G scratch.img && newfs_hammer2 -L TEST scratch.img
   ```

   You see a description of the new volume, with the label `TEST`.

5. Mount it:

   ```sh
   dev=$(sudo losetup -f --show scratch.img) && sudo mount -t hammer2 "$dev@TEST" /mnt && findmnt /mnt
   ```

   You see one line with `/mnt` and `hammer2`. `@TEST` is the label from step
   4. Without it the mount fails.

6. Make a snapshot, and list what the volume holds:

   ```sh
   sudo hammer2 -s /mnt snapshot /mnt before-upgrade && sudo hammer2 -s /mnt pfs-list
   ```

   You see `TEST` and `before-upgrade` in the list. `-s /mnt` must come
   before the subcommand. [The user guide](doc/USER_GUIDE.md#snapshots) mounts
   a snapshot and deletes it.

To undo all of this, in the folder that holds `scratch.img`:

```sh
sudo umount /mnt
sudo losetup -d $(sudo losetup -n -O NAME -j scratch.img)
sudo rmmod hammer2
rm scratch.img
```

`make uninstall` in `linux_hammer2` removes the installed module.

[doc/USER_GUIDE.md](doc/USER_GUIDE.md) covers the rest: compression,
copies on a second disk or another computer, a full volume, and what to do after
a crash.

## If it fails

| you see | why | what to do |
|---|---|---|
| `HAMMER2 requires Linux 7.4 or newer` | the build found an older kernel | boot a 7.4 kernel. No version for older kernels gets fixes |
| `/lib/modules/.../build: No such file or directory` | the headers of the running kernel are missing | install your distribution's header package for that kernel |
| `Module hammer2 not found in directory` | the module is not installed for the running kernel, which also happens after a kernel update | run `make clean && make && make install` |
| `Key was rejected by service` | this kernel loads signed modules only, as under Secure Boot | sign the module or turn Secure Boot off: [doc/PACKAGING_NOTES.md](doc/PACKAGING_NOTES.md#a-kernel-that-takes-only-signed-modules) |
| `unknown filesystem type 'hammer2'` | the module is not loaded | `sudo modprobe hammer2` |
| `fsconfig() failed: No such file or directory` | the label is missing after the device | add it: `/dev/loop0@TEST` |
| `special device ... does not exist` | no volume has that label, or an image file was named in place of its loop device | `sudo dmesg` names which; use the device `losetup` printed |
| `already mounted on` | each label can be mounted once | use the first mount, or mount a snapshot by its own label |
| `Module hammer2 is in use` | a volume is still mounted | `sudo umount /mnt` first |
| `HAMMER2 VFS not loaded, cannot get version info` | not a failure. `newfs_hammer2` looks for a setting that only the BSD systems have, and goes on without it | nothing: the volume is made |
| `sudo: hammer2: command not found` | the tools are in `~/.cargo/bin`, where `sudo` does not look | the second command of step 1 |
| `hammer2 pfs-list` prints nothing | the tool was not told which volume | `sudo hammer2 -s /mnt pfs-list` |

The kernel log has a line for most refusals: `sudo dmesg | grep -i hammer2`.
[doc/KERNEL_MESSAGES.md](doc/KERNEL_MESSAGES.md) says what each line means and
what to do.

Something else? [Report it](https://github.com/jdmanring/linux_hammer2/issues)
with the output of `uname -r`, `git log -1 --format=%h` and the kernel log. If
you can share the image, say so.

## Documents

[doc/README.md](doc/README.md) lists them all by question. To begin with:

| Question | Document |
|---|---|
| How do I use it? | [doc/USER_GUIDE.md](doc/USER_GUIDE.md) |
| What works, and what does not? | [doc/WHAT_WORKS.md](doc/WHAT_WORKS.md) |
| How fast is it? | [doc/PERFORMANCE.md](doc/PERFORMANCE.md) |
| How does it compare with Btrfs, OpenZFS and others? | [doc/COMPARISON.md](doc/COMPARISON.md) |
| What comes next? | [doc/README.roadmap.md](doc/README.roadmap.md) |

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) has the rules and the commands for the
tests. The most useful thing you can send is the kernel log of the steps above
from real hardware, since every run so far was on the maintainer's virtual
machines. If you know HAMMER2 from DragonFly BSD or another port, tell us where
a decision in [doc/README.porting.md](doc/README.porting.md) is wrong.

## Security

Please report security problems privately. [SECURITY.md](SECURITY.md) says how.

## Credit

**Matthew Dillon** designed and wrote HAMMER2 for DragonFly BSD. The disk
format and the core algorithms are his, and the files that carry them out here
come from his code.

**Tomohiro Kusumi** ported it to
[FreeBSD](https://github.com/kusumi/freebsd_hammer2),
[NetBSD](https://github.com/kusumi/netbsd_hammer2) and
[OpenBSD](https://github.com/kusumi/openbsd_hammer2), and wrote the Linux tools
for it. Most of the core reached this project through his FreeBSD port, and its
layout follows his three.

The Linux side was written for this project: mounting, reading and writing
files, caching, disk access, and the cluster link between two computers. The
core has been changed here too, and
[doc/PORT_DIFFERENCES.md](doc/PORT_DIFFERENCES.md) lists the changes file by
file. If you find a fault, report it here first: it may be ours and not theirs.

## License

[BSD-3-Clause](COPYRIGHT). You may use, change and sell it, also inside a
product of your own, as long as you keep the copyright notice, the conditions and
the disclaimer.

The module tells the kernel "Dual BSD/GPL", because
it uses kernel functions that are open only to GPL-compatible modules. One
file, `test/xfstests/hammer2.patch`, is GPL-2.0, because it belongs to another
test suite. It is not part of the module.

Linux HAMMER2 is made with the assistance of AI tools. The maintainer directs
the work and makes the decisions.

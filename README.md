# Linux HAMMER2

A Linux kernel module that reads and writes HAMMER2, the file system of the
DragonFly BSD operating system. A file system is the part of an operating
system that keeps files on a disk.

[![CI](https://github.com/jdmanring/linux_hammer2/actions/workflows/ci.yml/badge.svg)](https://github.com/jdmanring/linux_hammer2/actions/workflows/ci.yml)
[![License: BSD-3-Clause](https://img.shields.io/badge/license-BSD--3--Clause-blue.svg)](COPYRIGHT)
[![Linux 7.4 or newer](https://img.shields.io/badge/linux-7.4%2B-informational.svg)](#requirements)

- **Snapshots.** A named copy of the whole file tree, made at once, that you
  can mount and change.
- **Damage is noticed.** Every block has a check code. A damaged block gives
  an error, not wrong data.
- **Less space.** Files can be compressed, and equal blocks are stored once.
- **The same disk on both systems.** DragonFly BSD reads what Linux wrote,
  and the other way round.

**State:** everything above works. The module has only run on test disks in
virtual machines, so do not keep the only copy of a file on it. No package
exists yet: you build it yourself. Version 1.1, with several writers in a
cluster, is not released; [the roadmap](doc/README.roadmap.md#at-a-glance) says
what it still needs.

| You want to | Go to |
|---|---|
| try it | [Start](#start) |
| know whether it fits | [When to use it](#when-to-use-it) |
| repair a problem | [If it fails](#if-it-fails) |
| let an AI assistant do it | [AGENTS.md](AGENTS.md) |
| change the code | [CONTRIBUTING.md](CONTRIBUTING.md) |

## When to use it

Use it when you:

- want to test HAMMER2 on Linux and can restore every file from elsewhere,
- have a disk or an image from DragonFly BSD and want to work with it on Linux,
- work on HAMMER2 and want a port to compare with.

Do not use it when you:

- need a file system for files you cannot lose. ext4, XFS and Btrfs come with
  every Linux kernel and have many users.
- only want to look into a HAMMER2 volume.
  [hammer2-fuse](https://github.com/kusumi/hammer2-fuse) reads one without a
  kernel module.
- run a kernel older than 7.4. The build stops there.
- need access control lists, extended attributes, quotas or `O_DIRECT`. The
  module has none of them today; [the roadmap](doc/README.roadmap.md) says which
  are planned.

[doc/WHAT_WORKS.md](doc/WHAT_WORKS.md) has the full list of what works, what
works with a caution and what is missing. The newest row of
[CHANGELOG.md](CHANGELOG.md) is the version you have, with the tests behind it.

## Requirements

- **Linux 7.4 or newer**, 64-bit x86. `uname -r` shows yours. The tests run on
  7.4.
- **The headers of that kernel, a C compiler and `make`.** The headers are
  there when `ls /lib/modules/$(uname -r)/build` lists files.
- **[hammer2-utils](https://github.com/kusumi/hammer2-utils)**, which makes and
  manages HAMMER2 volumes. It needs Rust 1.96 or newer to build.
- **`sudo`**, since loading a module and mounting need root.

Distribution kernels have the options the module needs. For a kernel of your
own, [doc/PACKAGING_NOTES.md](doc/PACKAGING_NOTES.md) lists them.

## Start

These steps make a volume inside an ordinary file, so no disk of yours is
touched.

1. Build and install the module:

   ```sh
   git clone https://github.com/jdmanring/linux_hammer2
   cd linux_hammer2
   make && make install
   ```

   The last line you see is `install success`. `make install` asks for your
   password, because it runs `sudo`.

2. Load it:

   ```sh
   sudo modprobe hammer2 && grep hammer2 /proc/filesystems
   ```

   You see a line that ends in `hammer2`.

3. Make a volume of 8 GiB in the file `scratch.img`:

   ```sh
   truncate -s 8G scratch.img && newfs_hammer2 -L TEST scratch.img
   ```

   You see a description of the new volume, with the label `TEST`.

4. Mount it:

   ```sh
   dev=$(sudo losetup -f --show scratch.img) && sudo mount -t hammer2 "$dev@TEST" /mnt && findmnt /mnt
   ```

   You see one line with `/mnt` and `hammer2`. `@TEST` is the label from step
   3 and has to be there.

5. Make a snapshot, and list what the volume holds:

   ```sh
   sudo hammer2 -s /mnt snapshot /mnt before-upgrade && sudo hammer2 -s /mnt pfs-list
   ```

   You see `TEST` and `before-upgrade` in the list. `-s /mnt` has to stand
   before the subcommand. [The user guide](doc/USER_GUIDE.md#snapshots) mounts
   a snapshot and deletes it.

To take it away again: `sudo umount /mnt && sudo losetup -d "$dev"`, then
`sudo rmmod hammer2`, then delete `scratch.img`. `make uninstall` removes the
installed module.

[doc/USER_GUIDE.md](doc/USER_GUIDE.md) goes on from here: compression, more
than one disk, copies on a second disk, a full volume.

## If it fails

| you see | why | what to do |
|---|---|---|
| `HAMMER2 requires Linux 7.4 or newer` | the build found an older kernel | start a 7.4 kernel, or use version 1.0.168 on 7.3 |
| `/lib/modules/.../build: No such file or directory` | the headers of the running kernel are missing | install your distribution's header package for that kernel |
| `Module hammer2 not found in directory` | the module is not installed for the running kernel, which also happens after a kernel update | run `make clean && make && make install` |
| `unknown filesystem type 'hammer2'` | the module is not loaded | `sudo modprobe hammer2` |
| `fsconfig() failed: No such file or directory` | the label is missing after the device | add it: `/dev/loop0@TEST` |
| `special device ... does not exist` | no volume has that label, or an image file was named in place of its loop device | `sudo dmesg` names which; use the device `losetup` printed |
| `already mounted on` | each label can be mounted once | use the first mount, or mount a snapshot by its own label |
| `Module hammer2 is in use` | a volume is still mounted | `sudo umount /mnt` first |
| `HAMMER2 VFS not loaded, cannot get version info` | `newfs_hammer2` asks in a way that Linux does not answer | nothing: the volume is made all the same |
| `hammer2 pfs-list` prints nothing | the tool was not told which volume | `sudo hammer2 -s /mnt pfs-list` |

The kernel log has a line for each refusal: `sudo dmesg | grep -i hammer2`.
[doc/KERNEL_MESSAGES.md](doc/KERNEL_MESSAGES.md) says what each line means and
what to do.

Something else? [Report it](https://github.com/jdmanring/linux_hammer2/issues)
with the output of `uname -r`, `git log -1 --format=%h` and the kernel log. If
you can share the image, say so.

## Documents

[doc/README.md](doc/README.md) lists them all by question. Three to begin with:

| Question | Document |
|---|---|
| How do I use it? | [doc/USER_GUIDE.md](doc/USER_GUIDE.md) |
| What can it do, and where does each feature stop? | [doc/CAPABILITIES_MATRIX.md](doc/CAPABILITIES_MATRIX.md) |
| What comes next? | [doc/README.roadmap.md](doc/README.roadmap.md) |

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) has the rules and the commands for the
tests. The most useful thing you can send is the kernel log of the steps above
from a computer of yours, since every run so far was on the maintainer's
virtual machines. If you have ported this file system before, tell us where a
decision in [doc/README.porting.md](doc/README.porting.md) is wrong.

## Security

Report a security problem in private: [SECURITY.md](SECURITY.md) says how.

## Credit

**Matthew Dillon** designed and wrote HAMMER2 for DragonFly BSD. The format,
the algorithms and most of the code here are his.

**Tomohiro Kusumi** ported it to
[FreeBSD](https://github.com/kusumi/freebsd_hammer2),
[NetBSD](https://github.com/kusumi/netbsd_hammer2) and
[OpenBSD](https://github.com/kusumi/openbsd_hammer2), and wrote the Linux tools
for it. This port follows the method and the layout of those three.

The work done here is the part that fits HAMMER2 to Linux, and its tests.

## License

[BSD-3-Clause](COPYRIGHT). You may use it in a product that you sell, if you
keep the copyright notice. One file, `test/xfstests/hammer2.patch`, is
GPL-2.0, because it belongs to another test suite. It is not part of the
module.

Linux HAMMER2 is made with the assistance of AI tools. The maintainer reviews
the work and makes the decisions.

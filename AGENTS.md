# For an AI agent that helps somebody use this module

Linux HAMMER2 is a kernel module. It reads and writes HAMMER2, the file system
of DragonFly BSD, on Linux 7.4 or newer.

## Tell the user first

- The module has only run on test disks in virtual machines. Do not use it for
  files that exist nowhere else.
- There is no package. It is built from source, and loading it needs root.
- It does not fit a kernel older than 7.4, a file system for the only copy of
  something, or a program that needs `O_DIRECT`, access control lists, extended
  attributes or quotas. ext4, XFS and Btrfs do that.
- The version is in the top row of [CHANGELOG.md](CHANGELOG.md), and the newest
  state of `main` is the one to use. Tags are rare: the newest one is old.
- To look into a HAMMER2 volume without a kernel module, use
  [hammer2-fuse](https://github.com/kusumi/hammer2-fuse).

## Check the machine

Each command is complete. None of them changes anything.

```sh
uname -r
ls /lib/modules/$(uname -r)/build/Makefile
command -v newfs_hammer2 hammer2 make cc
```

The first has to print 7.4 or more. The second has to print the path again; an
error means that the headers of the running kernel are missing, and the
package manager of the system has them. The third prints one path for each
program that it finds, four in all.

`newfs_hammer2` and `hammer2` come from
[hammer2-utils](https://github.com/kusumi/hammer2-utils). It needs Rust 1.96 or
newer. The last line puts the programs where `sudo` finds them:

```sh
git clone https://github.com/kusumi/hammer2-utils
make -C hammer2-utils install
sudo install ~/.cargo/bin/*hammer2* /usr/local/bin/
```

## Steps

Run them in the folder of this repository. They use an ordinary file, never a
disk of the user.

```sh
make
make install
sudo modprobe hammer2
truncate -s 8G scratch.img
newfs_hammer2 -L TEST scratch.img
sudo losetup -f --show scratch.img
```

The last command prints a device such as `/dev/loop0`. Put what it printed in
place of `/dev/loop0` here:

```sh
sudo mount -t hammer2 /dev/loop0@TEST /mnt
findmnt /mnt
```

`findmnt` prints a line with `hammer2`. To undo it all:

```sh
sudo umount /mnt
sudo losetup -d /dev/loop0
sudo rmmod hammer2
rm scratch.img
```

## If it fails

Run `sudo dmesg | grep -i hammer2 | tail -n 20` first. The module writes a line
for most refusals.

| you see | why | what to do |
|---|---|---|
| `HAMMER2 requires Linux 7.4 or newer` | the build found an older kernel | boot a 7.4 kernel. No version for older kernels gets fixes |
| `/lib/modules/.../build: No such file or directory` | the headers of the running kernel are missing | install your distribution's header package for that kernel |
| `Module hammer2 not found in directory` | the module is not installed for the running kernel, which also happens after a kernel update | run `make clean && make && make install` |
| `Unknown symbol in module` | the module was loaded by `insmod`, which does not load the kernel modules it needs | `sudo modprobe hammer2` |
| `Key was rejected by service` | this kernel loads signed modules only, as under Secure Boot | sign the module or turn Secure Boot off: [doc/PACKAGING_NOTES.md](doc/PACKAGING_NOTES.md#a-kernel-that-takes-only-signed-modules) |
| `unknown filesystem type 'hammer2'` | the module is not loaded | `sudo modprobe hammer2` |
| `fsconfig() failed: No such file or directory` | the label is missing after the device | add it: `/dev/loop0@TEST` |
| `special device ... does not exist` | no volume has that label, or an image file was named in place of its loop device | `sudo dmesg` names which; use the device `losetup` printed |
| `already mounted on` | each label can be mounted once | use the first mount, or mount a snapshot by its own label |
| `Module hammer2 is in use` | a volume is still mounted | `sudo umount /mnt` first |
| `HAMMER2 VFS not loaded, cannot get version info` | `newfs_hammer2` looks for a setting that only the BSD systems have | nothing, the volume is made correctly |
| `hammer2 pfs-list` prints nothing | the tool was not told which volume | `sudo hammer2 -s /mnt pfs-list` |

## Do not

- Do not run `newfs_hammer2` on a disk or partition unless the user named it
  for that and knows that everything on it is lost.
- Do not write `/dev/loop0` when `losetup` printed another name.
- Do not leave out `@TEST`, or `-s /mnt` after `hammer2`.
- Do not tell the user to repair a volume with `fsck_hammer2`. It finds damage and
  repairs nothing.
- Do not call something working because a document names it.
  [doc/CAPABILITIES_MATRIX.md](doc/CAPABILITIES_MATRIX.md) has one line for
  each feature with its limit.
- Do not open an issue or a pull request unless the user asks for it. A
  security problem never goes into an issue: [SECURITY.md](SECURITY.md) says
  where it goes.

## Find the answer

Search the long pages for a word of the question and do not load them whole:
`CHANGELOG.md` has over 600 KB, the three design notes of the cluster
(`doc/*_PROTOCOL_DESIGN.md`, `doc/SYNC_DESIGN.md`) over 100 KB each.
`grep -n '^#' doc/USER_GUIDE.md` lists the sections of a page with their lines.

| question | where |
|---|---|
| how is something done: snapshots, compression, a full volume, copies | [doc/USER_GUIDE.md](doc/USER_GUIDE.md) |
| how is a third computer added to a cluster | [Adding a third host](doc/USER_GUIDE.md#adding-a-third-host) |
| how is one of three computers taken out | [Removing one of three hosts](doc/USER_GUIDE.md#removing-one-of-three-hosts) |
| one computer of a cluster is gone for good | [Replacing a lost host](doc/USER_GUIDE.md#replacing-a-lost-host) |
| how is a volume mounted at every start | [In /etc/fstab](doc/USER_GUIDE.md#in-etcfstab) |
| does feature X work, and where does it stop | [doc/CAPABILITIES_MATRIX.md](doc/CAPABILITIES_MATRIX.md) |
| how fast is it, and under which conditions was that read | [doc/PERFORMANCE.md](doc/PERFORMANCE.md) |
| how does it compare with Btrfs, OpenZFS, bcachefs or a cluster file system | [doc/COMPARISON.md](doc/COMPARISON.md) |
| which settings exist, their defaults, and what each does | [doc/PARAMETERS.md](doc/PARAMETERS.md) |
| which options the kernel needs | [doc/WHAT_WORKS.md](doc/WHAT_WORKS.md#what-the-kernel-must-have) |
| what does `fsync` guarantee, and what does each error mean | [What a save guarantees](doc/USER_GUIDE.md#what-a-save-guarantees) |
| a disk answered a write with an error: what now | [When the disk loses a write](doc/USER_GUIDE.md#when-the-disk-loses-a-write) |
| which faults are open today | [Known and not fixed](doc/STATUS_SNAPSHOT.md#known-and-not-fixed) |
| what are the limits, and which faults had older versions | [doc/STATUS_SNAPSHOT.md](doc/STATUS_SNAPSHOT.md) |
| what does a line of the kernel log mean | [doc/KERNEL_MESSAGES.md](doc/KERNEL_MESSAGES.md): search it for a few words of the line |
| what does a word mean: PFS, chain, freemap, lease, gate | [doc/GLOSSARY.md](doc/GLOSSARY.md) |
| how are files that exist already compressed | [Compression and deduplication](doc/USER_GUIDE.md#compression-and-deduplication) |
| what may a cluster peer do | [doc/SECURITY_MODEL.md](doc/SECURITY_MODEL.md) |
| what is planned, and what does 1.1 still need | [doc/README.roadmap.md](doc/README.roadmap.md#what-11-still-needs) |
| everything else | [doc/README.md](doc/README.md), a table of questions |

## Change the code

[CONTRIBUTING.md](CONTRIBUTING.md) has the rules and the commands for the
tests. Two things surprise most people. The files that came from DragonFly
stay as DragonFly wrote them, so a change for Linux goes into `hammer2_os.h`
or `hammer2_compat.h` where it can. A test that ends with status 2 could not
run, which is neither a pass nor a failure.

| looking for | where |
|---|---|
| the file and function where something starts, `fsync` or a mount for example | [Where a first reading starts](doc/ARCHITECTURE.md#where-a-first-reading-starts) |
| what else has to change with a change of the code | [What a change has to touch](CONTRIBUTING.md#what-a-change-has-to-touch) |
| in which order locks are taken | [The order](doc/ARCHITECTURE.md#the-order) |
| what this port changed in a file from DragonFly | [doc/PORT_DIFFERENCES.md](doc/PORT_DIFFERENCES.md), one heading for each file it covers; `grep -n XXX` for the others |
| what a script under `script/` does, step by step | [doc/README.testing.md](doc/README.testing.md), one row for each test, with a link to its steps where they are written down; else the comment at the head of the script |
| what a variable `H2_...` sets | the script's own comment, or [this table](doc/README.testing.md#variables) |
| why a design was not taken | [doc/README.porting.md](doc/README.porting.md), and for the cluster [doc/history/cluster-note-reviews.md](doc/history/cluster-note-reviews.md) |

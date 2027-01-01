# User Guide

How to make a volume, mount it, take snapshots, compress files and keep copies
on another disk or computer. The programs `newfs_hammer2`, `hammer2` and
`fsck_hammer2` come from
[hammer2-utils](https://github.com/kusumi/hammer2-utils). Try this on a disk you
can erase, and keep a backup of every file you put on a volume.

This page describes the newest version. If you have a volume that an older one
wrote, read [the last section](#volumes-written-by-an-older-version) too.

[GLOSSARY.md](GLOSSARY.md) explains the words. For a line of the kernel log,
search [KERNEL_MESSAGES.md](KERNEL_MESSAGES.md): it says what each one means
and what to do.

## Build, load, format, mount

The module builds on Linux 7.4 or newer and refuses an older kernel at
compile time.

The tools come first. They need Rust 1.96 or newer, and the last line puts them
where `sudo` finds them:

```sh
git clone https://github.com/kusumi/hammer2-utils
make -C hammer2-utils install
sudo install ~/.cargo/bin/*hammer2* /usr/local/bin/
```

Then, in the folder of this repository:

```sh
make && make install
sudo modprobe hammer2
truncate -s 8G scratch.img
newfs_hammer2 -L TEST scratch.img
dev=$(sudo losetup -f --show scratch.img)
sudo mount -t hammer2 "$dev@TEST" /mnt
```

`newfs_hammer2` may print `HAMMER2 VFS not loaded, cannot get version info`. The
volume is made all the same.

`dev` holds the loop device that `losetup` chose, `/dev/loop0` for example. The
commands below use it, so keep the same shell. For a disk, use its name in
place of `$dev` and leave `losetup` out.

What is mounted is a PFS, one file tree of the volume, and the part after `@` is
its label. Always give the label. A mount without one asks for a PFS named
`DATA`, which a volume made with `-L` does not have.

`-o ro` mounts for reading alone, and `mount -o remount,rw` turns that into
read-write. A volume made by DragonFly mounts the same way.

### In `/etc/fstab`

Give the disk a name of its own outside `/dev`, and use that name in the line. Take
the disk's path from `/dev/disk/by-id/`, since `/dev/sdb` can be another disk after
a restart:

```sh
sudo mkdir -p /etc/hammer2 /srv/data
sudo ln -s /dev/disk/by-id/YOUR-DISK /etc/hammer2/data
```

Then add this line to `/etc/fstab`, with your label in place of `TEST`:

    /etc/hammer2/data@TEST  /srv/data  hammer2  defaults,nofail,x-systemd.requires=/dev/disk/by-id/YOUR-DISK  0  0

`sudo mount -a` mounts it and loads the module, if `make install` has installed it
for the running kernel.

- **Do not write `/dev/...@TEST` in the line on a system with systemd.** systemd
  takes any path under `/dev` for a disk and waits 90 seconds for one of that name,
  which never comes. The volume is then not mounted, though `mount -a` by hand works.
- `x-systemd.requires=` makes systemd wait for the real disk, so here the path under
  `/dev` is right, without the label. Other systems ignore it.
- With `nofail` a missing disk does not stop the start of the computer: systemd looks
  for it for 90 seconds beside everything else, and gives up. Without it
  systemd stops in its emergency mode, and `mount -a` fails.
- The last column is 0 because the volume is not checked at start.
- `LABEL=` and `UUID=` do not work in the first column, because `blkid` does not know
  the format. `findmnt --verify` warns of an unreachable source, since a name with
  a label is not a file. That stops nothing.

The line was tested with systemd 257 on Debian 13, with the disk there and missing, and
with `mount -a` on a system without systemd.

## The `hammer2` utility

Give `-s <mount>` before a subcommand that acts on a mounted
filesystem, as `pfs-list`, `pfs-create`, `pfs-delete`, `snapshot` and
`bulkfree` do. It is optional on the BSDs and needed here, because the
utility otherwise looks the mount up through a library whose Linux
build reports no mounted filesystems. `setcomp` opens the path it is
given and needs none.

```sh
sudo hammer2 -s /mnt pfs-list
sudo hammer2 -s /mnt pfs-create WORK
sudo mkdir -p /mnt/work
sudo mount -t hammer2 "$dev@WORK" /mnt/work
```

## Options for small reads and writes

HAMMER2 stores a file in blocks of 64 KiB, each with a check code over the whole
of it. Three mount options are for programs that work in smaller pieces, such as
databases, mail stores and virtual disks. All three are off, and a volume mounted
without them stays as DragonFly has it.

| option | what gets faster | what it costs |
|---|---|---|
| `pagesums` | a read of one page that is not in memory | writing large files takes 3 to 15 % longer |
| `savelog` | an `fsync` of a file that was saved before | while it is on, DragonFly and older drivers refuse the volume. `nosavelog` takes it off again |
| `smallblocks` | a `sync` or `fsync` after small changes in large files | DragonFly and older drivers refuse the volume **for good** |

Give them on the first mount of the volume. `savelog` and `smallblocks` are for a
volume of one disk that is in no cluster, and not for one made in the first format
version (`newfs_hammer2 -V 1`). What each does, and with which numbers:
[README.capabilities.md](README.capabilities.md).

## Snapshots

```sh
sudo hammer2 -s /mnt snapshot /mnt before-upgrade
sudo mkdir -p /mnt/snap
sudo mount -t hammer2 "$dev@before-upgrade" /mnt/snap
```

The snapshot is mounted at `/mnt/snap` now, and can be read and changed. To
delete it, unmount it first:

```sh
sudo umount /mnt/snap
sudo hammer2 -s /mnt pfs-delete before-upgrade
```

The snapshot holds everything written before the command, what a program stored
through a mapped file included, and nothing written after it. The snapshot
does not wait for a program that is in the middle of changing several files:
stop such a program, or have it pause, while the command runs.

A snapshot is a PFS of its own and mounts by its label. Deleting one
returns its space only after the bulkfree scan has run twice:

```sh
sudo hammer2 -s /mnt bulkfree /mnt
```

## A full volume

A twentieth of the volume is kept back. An ordinary user's writes are
refused `ENOSPC` ("No space left on device") when only that is left, and root's
when half of it is. `df` leaves it out of what it calls available. Data that is
still in memory counts as used already, and `df` does not show it.
Files can still be removed then, by anybody who may remove them, until a
quarter of it is left. Removing a file frees nothing by itself: run the
bulkfree scan twice, as after a snapshot's removal. If even removals are
refused, `hammer2 emergency-mode-enable /mnt` lets them through until
`hammer2 emergency-mode-disable /mnt`. In that mode blocks are written over in
place, so a power loss can damage the volume. Use it for the removals and
nothing else. A file's data still goes to new blocks there, unless the file has
no check codes, so a write to a file can be refused while removals go on.

A `pfs-delete`, of a snapshot too, that is refused for room can be asked again
once there is room.

When an `fsync` answers `ENOSPC`, something already accepted had no room: a
file's blocks, its name, or a directory above it. Every later `fsync` on that
filesystem answers `ENOSPC` as well, for a file that was itself written too,
until room is made and a sync completes. The commit an `fsync` asks for takes
in the directories above the file, and the driver does not know which file
needs what was left out. Until such a sync completes nothing newer than the
last good one is on the disk, a power cut takes all of it back to there, and a
snapshot or a bulkfree scan is refused `ENOSPC`. If the scan stays refused with
emergency mode on, unmount and mount again: what was not saved is lost, and
the scan runs. An unmount cannot answer an error; the kernel log then says
`no room for the last changes`.

Two MASTERs of one cluster on two volumes of one host are both written by
every write. If one of them has no room for a block and the other takes it,
the write fails and each volume keeps the bytes it had, but the two then
disagree, and the file reads as an I/O error through the mount until it is
written again whole. Appending to it does not do that, since an append reads
the file first. Keep the volumes of such a pair the same size.

A copy kept by the cluster code, a SLAVE or the second master, stops being
brought up to date when its own device is that full, and the kernel log says
so (`sync: clindex 0 has ... MiB free of a reserve of ...`). Files removed from
the original are not removed from the copy while it stands still, so make the
room on the copy's own device: run the bulkfree scan twice there, and remove
what other filesystems on it can spare. It then catches up by itself.

## Compression and deduplication

Compression is set per directory and applies to what is written below
it afterwards; there is no mount option for it.

```sh
sudo mkdir -p /mnt/logs
sudo hammer2 setcomp lz4 /mnt/logs
```

The methods are `lz4`, `zlib`, `autozero`, which stores blocks of zeros as
nothing and leaves the rest as it is, and `none`.

`lz4` is the fast one and the default. `zlib` takes less room and more
processor time: worked out for 1,500 programs and libraries, `zlib` stores
them in 52 % of their size and `lz4` in 70 %. A file saved with `sync`, `fsync` or `O_SYNC` is
compressed once, quickly. A file the driver writes out by itself, every 30
seconds, gets a second and harder try with `lz4` where that saves room. Either
way DragonFly reads the result.

What is stored already stays as it is. For files that are read rarely and
changed never, `script/hammer2-recompress.py` writes a file over itself by
another method. In the folder of this repository, with `/mnt/archive` for the
folder that holds the files:

```sh
sudo find /mnt/archive -type f -exec script/hammer2-recompress.py zlib:6 {} +
```

On 300 shared libraries zlib took 66 percent of LZ4's room, on 1,199 source
files 63 percent. The price is paid by whoever reads: a cold read of programs
stored by zlib took almost ten times the processor work of the same read under
LZ4. The bytes and the modification times stay. A file somebody has open is
passed over, a running program among them, and one that is opened meanwhile
keeps its old setting, with what was done of it stored the new way. If the
program itself is killed, the file keeps its bytes but may be left with the new
setting; `hammer2 setcomp` puts the old one back. The old
blocks come back at the next bulkfree, and not before a snapshot that holds
them is gone. It needs Python 3 and the `hammer2` command.

Deduplication is on by default: the write path looks for an identical
block before it allocates a new one. The module parameter
`dedup_enable=0` turns it off for every mount
([PARAMETERS.md](PARAMETERS.md)). So two copies of a file on
one volume can be one block on the disk, and a second copy kept there does not
protect against a bad sector. Keep it on another disk.

A file whose check codes are turned off (`hammer2 setcheck none`) is
rewritten where it lies, in the 4 KiB pieces that changed, so a power cut
in the middle of a write can leave some pieces new and some old, and
nothing on the media tells. It neither takes nor offers a shared block.

## Replication between two local volumes

A second PFS created with the first's cluster id joins its cluster, and
the synchronization thread keeps a SLAVE equal to its MASTER. This is
the sequence `script/cluster-sync.sh` runs, as root, with the master on `vdb`
and the slave on `vdc`, each formatted with `newfs_hammer2 -L ROOT`:

```sh
mkdir -p /mnt/m /mnt/cl /mnt/s
mount -t hammer2 /dev/vdb@ROOT /mnt/m
hammer2 -s /mnt/m pfs-create CL
clid=$(hammer2 -s /mnt/m pfs-clid CL)
mount -t hammer2 /dev/vdb@CL /mnt/cl
mount -t hammer2 /dev/vdc@ROOT /mnt/s
hammer2 -s /mnt/s -t SLAVE -u "$clid" pfs-create CL
```

Writes go through `/mnt/cl`. Each pass reads a snapshot of the master
named `<pfs>.h2sync-src`, which refuses any mount, and keeps the slave's
last verified copy as `<pfs>.h2sync-tgt` until a pass verifies again.
The pass holds its snapshot from taking it to deleting it at its end,
and a `pfs-delete` of the snapshot in that time fails with `EBUSY`. If the pass's own delete finds the mount lock busy,
the snapshot is deleted by whichever comes first: the next pass, a
`pfs-delete` of the slave element, or the last unmount of either
volume. On a local master, a snapshot left by a crash is deleted by
the next pass.
A master changed while the slave is mounted reaches the slave's media
at the slave's unmount.

A master made anew under a lost one's cluster id is another master. On another
disk, or on the same one after a new format, its files and the lost one's can
carry the same stamps. A slave knows its master and compares by content once
when it meets another, with the line `was not copied from this master` in the
kernel log.

A slave's trouble is not the master's answer. A block of the slave that
fails its check code, or a change the slave refuses, leaves the call with
what the master said.
The kernel log names a slave's bad block when a read meets it, ten lines
in five seconds at most. A pass compares transaction ids and does not
read a block whose id has not moved, so it does not repair one: delete
the slave with `pfs-delete` and create it again.

A change that the master or the slave refused alone, for want of space or
for a bad block, is put right on the slave by its next two passes, which
compare every inode; the kernel log says "a change reached one of master
and slave alone". A crash or an unmount before the second loses the
reminder, and the slave can then differ from the master while its passes
report it verified. If either volume was full or failing when the machine
went down, create the slave again.

## A cluster across hosts

A PFS can have members on several computers, joined by links that are encrypted
with a shared key (kTLS). There is no finished program for this yet: the steps
below use two that were written for the tests.
[STATUS_SNAPSHOT.md](STATUS_SNAPSHOT.md) says what is missing. A PFS with a
master on another host and no lease mounts read-only.

Up to eight masters on different hosts can share one writer under the lease
([LEASE_PROTOCOL.md](LEASE_PROTOCOL.md)), with a link and a key
between every two. Two to five and eight have been tested. The mount flag picks
the role. A member mounted read-write asks the others
for the term: granted by a majority, itself counted, it is the term's
holder and the only writer; refused, the mount fails `EROFS`, and
unanswered, `ENOTCONN`. A member that asks again right after its own
last term waits about 10 s in the mount first, and fails `EAGAIN` only
if it is still refused then. A
member mounted read-only is a replica: its pass copies the holder's
writes to its own device, and its reads are answered by the holder and
fail `ENOTCONN` when the holder cannot be reached. Of two members mounted
read-only, one that has writes the other lacks answers `ENOTCONN` too,
until one of them is mounted read-write. Of two masters
neither takes a term without the other's grant, so with one host lost
nothing is written until it returns. Three are the fewest that go on
writing with one cut off.

The rest of this section says it for two masters. With more, "the other
master" is as many others as make a majority with the holder: one of two
others with three masters.

### Setting up a cluster

Write a cluster's first rows before its PFS is mounted. One mounted
read-write refuses the row that would make it a member, `EBUSY`, since it
writes under no term; one mounted read-only takes it.

To make a cluster around a PFS that has files, write that host's rows
while the others are blank, and make that host the first writer. The
kernel records that the files came from no other member: the blank ones
are refused the first term, `EROFS`, and copy the tree once its host is
elected. Bring files on one host alone. Two hosts that each have some
elect neither and copy nothing: delete the PFS of one and its rows, and
make it again, blank.

Every member runs one version of the driver: unmount the cluster on all
of them, load the new module on all of them, then mount. A pair upgraded
one host at a time loses its writer ten seconds after the new module's
host takes the term. Every member also runs one `remote_timeout_ms`: a
member with another value grants no term. Change it with the cluster
unmounted on every host, since a term keeps the value it was won with,
and write it in `/etc/modprobe.d` on every host. Set in `/sys` alone it
is lost at the next boot, and that host then grants no term.

### Connecting two hosts, step by step

For a trial on scratch disks. It ends with a file written on host A and read
on host B. What you need:

- the module loaded on both hosts, and `/dev/vdb` as an empty scratch disk on
  each. The first step erases it;
- on both hosts the `hammer2` programs, `keyctl` from keyutils, and `tlshd`
  from ktls-utils running, since a lease needs a link with a key.
  [PACKAGING_NOTES.md](PACKAGING_NOTES.md) says what the kernel needs;
- one small program of this repository, `h2service`. It writes the rows and
  opens the link: on one host it waits for the call, on the other it calls. It
  was written for the tests, and there is no finished tool yet.

Run everything as root. Each step names the host it runs on, and one shell on
each host is used from beginning to end. `192.0.2.1` stands for the address of
host A, and port 7000 has to be open there.

1. Build the program in this repository, and copy it to `/root` on both hosts:

   ```sh
   # in the repository
   cc -static -O2 -Isrc/sys/fs/hammer2 -o h2service test/h2service.c
   ```

2. Make a volume on each host. This erases the disk:

   ```sh
   # host A and host B
   newfs_hammer2 -L ROOT /dev/vdb
   mkdir -p /mnt/root /mnt/cl /root/peers
   mount -t hammer2 /dev/vdb@ROOT /mnt/root
   ```

3. Make the PFS that will be shared, on host A. Give it its first file, so that
   host A is the first writer. The last command prints the cluster id:

   ```sh
   # host A
   hammer2 -s /mnt/root pfs-create CL
   mount -t hammer2 /dev/vdb@CL /mnt/cl
   echo first > /mnt/cl/first
   umount /mnt/cl
   id=$(hammer2 -s /mnt/root pfs-clid CL)
   echo "$id"
   ```

4. Make the member on host B, empty, with the id that host A printed:

   ```sh
   # host B
   id=THE-ID-FROM-HOST-A
   hammer2 -s /mnt/root -t MASTER -u "$id" pfs-create CL
   ```

5. Make the key on host A, and copy the file to the same place on host B over
   a safe way, `scp` for example:

   ```sh
   # host A
   umask 077
   od -An -N32 -tx1 /dev/urandom | tr -d ' \n' > /root/h2.key
   ```

6. Load the key on both hosts:

   ```sh
   # host A and host B
   modprobe nvme-keyring
   ring=$(keyctl newring hammer2-tls @u)
   keyctl setperm $ring 0x3f1b0000
   key=$(keyctl padd psk h2-pair $ring < /root/h2.key)
   keyctl setperm $key 0x3f0b0000
   ```

7. Write the row that names the other host. Both rows carry the address of the
   host that waits for the call, host A here. The empty file `peer.pub` admits
   the peer of that label:

   ```sh
   # host A and host B
   touch /root/peers/peer.pub
   /root/h2service add /mnt/root --clid "$id" --label peer --path span:192.0.2.1:7000
   sync -f /mnt/root
   ```

8. Mount the shared PFS read-only on both hosts, which makes both of them
   replicas:

   ```sh
   # host A and host B
   mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl
   ```

9. Let host A wait for the call, and call from host B:

   ```sh
   # host A
   setsid /root/h2service answer /mnt/root --keys /root/peers --tls-role server --tls-keyring $ring --tls-key $key > /root/answer.log 2>&1 < /dev/null &
   ```

   ```sh
   # host B
   /root/h2service dial /mnt/root --keys /root/peers --tls-role client --tls-key $key
   until dmesg | grep 'remote element CL registered'; do sleep 1; done
   ```

   The last command waits until host B has found host A, a second or two. The
   next step fails with `Transport endpoint is not connected` before that. If
   the line does not come within a minute, look for `cluster link refused` in
   both logs.

10. Make host A the writer, and write:

    ```sh
    # host A
    mount -o remount,rw /mnt/cl
    echo hello > /mnt/cl/hello
    sync -f /mnt/cl
    ```

    `sync` returns when host B has the file.

11. Read it on host B:

    ```sh
    # host B
    cat /mnt/cl/first /mnt/cl/hello
    ```

    It prints `first` and `hello`.

12. End the trial:

    ```sh
    # host A and host B
    umount /mnt/cl
    umount /mnt/root
    ```

### Adding a third host

With three masters the cluster goes on when any one of them is lost. These steps
add host C to the running pair of the first setup, after its step 11. Host A stays
the writer and nothing is unmounted. Every two hosts have their own key, row and
link:

| link | who waits for the call | port |
|---|---|---|
| A with B, from the first setup | host A | 7000 |
| A with C, new | host A | 7001 |
| B with C, new | host B | 7002 |

`192.0.2.1` stands for the address of host A, as before,
and `192.0.2.2` for that of host B.

1. Load the module on host C, and copy `h2service` to its `/root`. On host A and host
   B, set the two names that the next steps use, in case this is a new shell, and
   print the cluster id:

   ```sh
   # host A and host B
   id=$(hammer2 -s /mnt/root pfs-clid CL)
   ring=$(keyctl search @u keyring hammer2-tls)
   echo "$id"
   ```

2. Make the volume on host C, which erases the disk, and the member, empty and
   with that id:

   ```sh
   # host C
   newfs_hammer2 -L ROOT /dev/vdb
   mkdir -p /mnt/root /mnt/cl /root/peers
   mount -t hammer2 /dev/vdb@ROOT /mnt/root
   id=THE-ID-FROM-HOST-A
   hammer2 -s /mnt/root -t MASTER -u "$id" pfs-create CL
   ```

3. Make two keys on host C. Copy `ac.key` to `/root` on host A and `bc.key` to
   `/root` on host B:

   ```sh
   # host C
   umask 077
   od -An -N32 -tx1 /dev/urandom | tr -d ' \n' > /root/ac.key
   od -An -N32 -tx1 /dev/urandom | tr -d ' \n' > /root/bc.key
   ```

4. Load them:

   ```sh
   # host A
   keyc=$(keyctl padd psk h2-ac $ring < /root/ac.key)
   keyctl setperm $keyc 0x3f0b0000
   ```

   ```sh
   # host B
   keyc=$(keyctl padd psk h2-bc $ring < /root/bc.key)
   keyctl setperm $keyc 0x3f0b0000
   ```

   ```sh
   # host C
   modprobe nvme-keyring
   ring=$(keyctl newring hammer2-tls @u)
   keyctl setperm $ring 0x3f1b0000
   keya=$(keyctl padd psk h2-ac $ring < /root/ac.key)
   keyb=$(keyctl padd psk h2-bc $ring < /root/bc.key)
   keyctl setperm $keya 0x3f0b0000
   keyctl setperm $keyb 0x3f0b0000
   ```

5. Write the rows, the writer's host first. `h2service add` prints the number of
   the new row, and the commands keep it for the call:

   ```sh
   # host A
   touch /root/peers/c.pub
   rowc=$(/root/h2service add /mnt/root --clid "$id" --label c --path span:192.0.2.1:7001 | sed 's/.*copyid=//')
   sync -f /mnt/root
   ```

   ```sh
   # host B
   touch /root/peers/c.pub
   rowc=$(/root/h2service add /mnt/root --clid "$id" --label c --path span:192.0.2.2:7002 | sed 's/.*copyid=//')
   sync -f /mnt/root
   ```

   ```sh
   # host C
   touch /root/peers/a.pub /root/peers/b.pub
   rowa=$(/root/h2service add /mnt/root --clid "$id" --label a --path span:192.0.2.1:7001 | sed 's/.*copyid=//')
   rowb=$(/root/h2service add /mnt/root --clid "$id" --label b --path span:192.0.2.2:7002 | sed 's/.*copyid=//')
   sync -f /mnt/root
   mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl
   ```

6. Let host A and host B wait for the call, and call both from host C:

   ```sh
   # host A and host B
   setsid /root/h2service answer /mnt/root --keys /root/peers --copyid $rowc --tls-role server --tls-keyring $ring --tls-key $keyc > /root/answer-c.log 2>&1 < /dev/null &
   ```

   ```sh
   # host C
   /root/h2service dial /mnt/root --keys /root/peers --copyid $rowa --tls-role client --tls-key $keya
   /root/h2service dial /mnt/root --keys /root/peers --copyid $rowb --tls-role client --tls-key $keyb
   until dmesg | grep 'holds the tree of term'; do sleep 1; done
   ```

   The last command waits until host C has every file. That takes as long as
   copying them does. Until then host C is no safety for the others.

7. Write on host A and read on host C:

   ```sh
   # host A
   echo three > /mnt/cl/three
   sync -f /mnt/cl
   ```

   ```sh
   # host C
   cat /mnt/cl/first /mnt/cl/hello /mnt/cl/three
   ```

   It prints `first`, `hello` and `three`. `sync` returns when one of the two
   others has the file, so host C can be a moment behind.

### Connecting two hosts again after a restart

A link does not come back by itself, and the kernel forgets the key at a
restart. The volume, the rows and the file `peer.pub` stay. These steps are for
host B restarted, and host A the writer until then. Without its peer host A
cannot save: ten seconds after the link is gone it loses its turn as the writer,
and `/mnt/cl` answers `EIO` there until it is mounted again.

1. End what is left of the old link on host A:

   ```sh
   # host A
   umount /mnt/cl
   ```

2. Load the key on host B, and mount:

   ```sh
   # host B
   modprobe nvme-keyring
   ring=$(keyctl newring hammer2-tls @u)
   keyctl setperm $ring 0x3f1b0000
   key=$(keyctl padd psk h2-pair $ring < /root/h2.key)
   keyctl setperm $key 0x3f0b0000
   mount -t hammer2 /dev/vdb@ROOT /mnt/root
   mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl
   ```

3. Mount on host A, and let it wait for the call. `$ring` and `$key` are from
   step 6 of the first time; `keyctl show @u` prints both numbers:

   ```sh
   # host A
   mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl
   setsid /root/h2service answer /mnt/root --keys /root/peers --tls-role server --tls-keyring $ring --tls-key $key > /root/answer.log 2>&1 < /dev/null &
   ```

4. Call from host B, and wait for the link:

   ```sh
   # host B
   /root/h2service dial /mnt/root --keys /root/peers --tls-role client --tls-key $key
   until dmesg | grep 'remote element CL registered'; do sleep 1; done
   ```

5. Make host A the writer again:

   ```sh
   # host A
   mount -o remount,rw /mnt/cl
   echo again > /mnt/cl/again
   sync -f /mnt/cl
   ```

If host A was the one that restarted, unmount `/mnt/cl` on host B and mount it
read-only again. Do step 2 on host A, where it does the mounts of step 3 as
well, and go on with the last command of step 3. The log of host B still has the line of the
earlier link, so the wait in step 4 ends at once: give the link a few seconds
before step 5.

### Replacing a lost host

One of two hosts is gone for good, or its disk is, and a new computer takes its place.
The host that stays has the files, and the new one starts empty and gets a copy. The
steps are the same in both cases, and each names the host it runs on. This differs:

| | host A was lost, the writer | host B was lost, the replica |
|---|---|---|
| the host that stays | B | A |
| what can be gone | what A wrote after its last `fsync` or `sync` | nothing |
| address of the new host | the one A had | any; the rows do not name it |
| who waits for the call | the new host | A, as before |

Names, folders and addresses are those of
[Connecting two hosts, step by step](#connecting-two-hosts-step-by-step). Until step 8 nothing can be written, and
reading on the host that stays can fail with `Transport endpoint is not connected`.

1. End the old link, mount the shared PFS read-only, and print the cluster id. Leave
   this host's row as it is:

   ```sh
   # the host that stays
   umount /mnt/cl
   mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl
   id=$(hammer2 -s /mnt/root pfs-clid CL)
   echo "$id"
   ```

2. Make a new key, so that the old computer is not let in again, and copy the file to
   `/root` on the new host:

   ```sh
   # the host that stays
   umask 077
   od -An -N32 -tx1 /dev/urandom | tr -d ' \n' > /root/h2.key
   ```

3. Load the module on the new host, and copy `h2service` to its `/root`. Then make
   its volume, which erases the disk, and the member, empty and with the id that
   step 1 printed:

   ```sh
   # the new host
   newfs_hammer2 -L ROOT /dev/vdb
   mkdir -p /mnt/root /mnt/cl /root/peers
   mount -t hammer2 /dev/vdb@ROOT /mnt/root
   id=THE-ID-FROM-STEP-1
   hammer2 -s /mnt/root -t MASTER -u "$id" pfs-create CL
   ```

4. Load the new key on both hosts. On the host that stays, the new ring takes the
   place of the old one, and the old key goes with it:

   ```sh
   # both hosts
   modprobe nvme-keyring
   ring=$(keyctl newring hammer2-tls @u)
   keyctl setperm $ring 0x3f1b0000
   key=$(keyctl padd psk h2-pair $ring < /root/h2.key)
   keyctl setperm $key 0x3f0b0000
   ```

5. Write the new host's row, and mount its member read-only. The address in the row is
   host A's in both cases:

   ```sh
   # the new host
   touch /root/peers/peer.pub
   /root/h2service add /mnt/root --clid "$id" --label peer --path span:192.0.2.1:7000
   sync -f /mnt/root
   mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl
   ```

6. Let host A, or the new computer in its place, wait for the call:

   ```sh
   # host A of the first setup, or the new computer in its place
   setsid /root/h2service answer /mnt/root --keys /root/peers --tls-role server --tls-keyring $ring --tls-key $key > /root/answer.log 2>&1 < /dev/null &
   ```

7. Call from the other one, and wait for the link on the new host:

   ```sh
   # host B of the first setup, or the new computer in its place
   /root/h2service dial /mnt/root --keys /root/peers --tls-role client --tls-key $key
   ```

   ```sh
   # the new host
   until dmesg | grep 'remote element CL registered'; do sleep 1; done
   ```

   `cluster link refused: the handshake failed (status ...` in the kernel log says,
   most likely, that the keys of the two hosts differ: repeat steps 2, 4, 6 and 7.

8. Make the host that stays the writer, and write:

   ```sh
   # the host that stays
   mount -o remount,rw /mnt/cl
   echo after > /mnt/cl/after
   sync -f /mnt/cl
   ```

   `sync` returns when the new host has the whole tree, so with much data it takes
   long. After thirty seconds it can answer `Connection timed out`; the copy goes
   on, and you run it again.

9. Read the old files and the new one on the new host:

   ```sh
   # the new host
   cat /mnt/cl/first /mnt/cl/hello /mnt/cl/after
   ```

   It prints `first`, `hello` and `after`.

### Removing one of three hosts

These steps take host C out of the cluster of [Adding a third host](#adding-a-third-host).
Host A stays the writer and nothing on it is unmounted. Afterwards two hosts are left,
and the loss of either one stops the writing. Host C must be running; for one that is
dead, the rules are [below](#adding-removing-and-replacing-a-member). Do not remove the
host that writes: [move the writer](#moving-the-writer) first.

1. End the links of host C. Unmounting the volume ends them, and mounting it again
   does not start them:

   ```sh
   # host C
   umount /mnt/cl
   umount /mnt/root
   mount -t hammer2 /dev/vdb@ROOT /mnt/root
   ```

2. Write a new file on host A. That `sync` returns shows that host B has everything:

   ```sh
   # host A
   echo without-c > /mnt/cl/without-c
   sync -f /mnt/cl
   ```

3. Take the vote of host C away for good. `h2service scan` lists its rows. Both are
   written again under their old number and label, with the type `none`. Without this
   step host C still counts itself as one of three. It then lists its files, but reading
   or writing one fails with `Transport endpoint is not connected`:

   ```sh
   # host C
   /root/h2service scan /mnt/root
   id=$(hammer2 -s /mnt/root pfs-clid CL)
   rowa=$(/root/h2service scan /mnt/root | sed -n 's/^.*copyid=\([0-9]*\) .*label=a .*/\1/p')
   rowb=$(/root/h2service scan /mnt/root | sed -n 's/^.*copyid=\([0-9]*\) .*label=b .*/\1/p')
   /root/h2service add /mnt/root --copyid $rowa --type none --clid "$id" --label a --path span:192.0.2.1:7001
   /root/h2service add /mnt/root --copyid $rowb --type none --clid "$id" --label b --path span:192.0.2.2:7002
   sync -f /mnt/root
   ```

4. On each host that stays, delete the row of host C and take back its key, so that it
   is not let in again:

   ```sh
   # host A and host B
   rowc=$(/root/h2service scan /mnt/root | sed -n 's/^.*copyid=\([0-9]*\) .*label=c .*/\1/p')
   /root/h2service del /mnt/root --copyid $rowc
   sync -f /mnt/root
   rm /root/peers/c.pub
   ring=$(keyctl search @u keyring hammer2-tls)
   ```

   ```sh
   # host A
   keyctl unlink $(keyctl search $ring psk h2-ac) $ring
   ```

   ```sh
   # host B
   keyctl unlink $(keyctl search $ring psk h2-bc) $ring
   ```

5. Write on host A and read on host B, to see that the two go on:

   ```sh
   # host A
   echo two > /mnt/cl/two
   sync -f /mnt/cl
   ```

   ```sh
   # host B
   cat /mnt/cl/first /mnt/cl/without-c /mnt/cl/two
   ```

   It prints `first`, `without-c` and `two`.

Host C keeps the files it had when it left. `mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl`
reads them, and [After a member has left](#after-a-member-has-left) says what else it can do.

### Adding, removing and replacing a member

Three cases have their commands above: [Adding a third host](#adding-a-third-host),
[Removing one of three hosts](#removing-one-of-three-hosts) and
[Replacing a lost host](#replacing-a-lost-host) of two. This section has the
rules for every case, and the reasons.

Change the members one at a time, and finish one change before the next.
The writer keeps its cluster mounted unless a step says otherwise.

**To add one:**

1. Write the rows on every device, the writer's host first and the new
   member's included.
2. Dial the new member's links.
3. Wait for the new member's kernel log to say `holds the tree of term N
   whole`. An `fsync` on the writer that returns 0 does not show it, since
   another member may have answered.

**To take one out of three or more:**

1. End its links: on its own host unmount every PFS of that volume and
   mount it again without dialing. Deleting a row or revoking a key ends no
   link that is up.
2. Write a new file on the writer and see its `fsync` return 0. An `fsync`
   with nothing new to commit is no test: the member's own earlier answer
   can satisfy it.
3. On its own host turn its rows into no master's, which takes its vote
   away for good:

   ```sh
   h2service add MNT --copyid N --type none --clid UUID --label L --path span:HOST:PORT
   ```

4. Delete its rows on the hosts that stay, and revoke its keys there: remove
   the file `LABEL.pub` from the folder given with `--keys`, and take its key
   out of the kernel with `keyctl unlink KEY RING`.

**To take out a host that is dead,** one of three or more. Nothing runs on
that host, and its links have ended by themselves:

1. Write a new file on the writer and see its `fsync` return 0.
2. On the hosts that stay, delete the dead host's rows and revoke its keys. When it
   is host C, the commands are those of step 4 of
   [Removing one of three hosts](#removing-one-of-three-hosts).
3. Should the host ever start again, do not dial from it. Delete its PFS and
   its rows first.

**To replace one of three or more,** take the old one out, wait a minute,
and then add the new one. A save that was waiting has ended by then, and
cannot count the old host and the new one as two.

**To replace one of two,** whichever was the writer, leave the row the
other host has for it alone. The one that stays holds every acknowledged
write, and no majority forms without it.

[Replacing a lost host](#replacing-a-lost-host) has the commands. If the old host
still runs, unmount its volume first: while its link is up it can answer for the new
one.

The kernel counts members and cannot tell one from another. With an old
member's keys still good, or a blank member added before the others had
caught up, a majority can form that lacks an acknowledged write. While two
devices disagree on the number of members no election between them is won.
Disabling a row stops service to that member and does not take it out.

### After a member has left

A member that has left keeps its files. Mounted read-only it reads its own
copy; mounted read-write it is a filesystem of its own, which waits for
nobody, and a pass it had not finished is undone first. The writer cannot
leave as it writes: the step answers `EBUSY` until its cluster is mounted
read-only. A member that left cannot rejoin. While the cluster still
holds the tree, delete the PFS on that host, then its rows, and add a
blank one as a new member. Never do that on a host that has the last
copy.

When the others are lost for good, the last host keeps the cluster and
takes new members. Delete the rows of the lost
members on it, all but one, revoke their keys, and replace the one left
as one of two. Then add the rest as new members. Of three or more members
the last may lack a write that the lost ones acknowledged between them,
and goes on without it.

The last host can also leave, and go on alone. Be sure that the others
are lost: two hosts that both leave go on with two different copies. To
give it members later, take a snapshot of its PFS, which is a cluster of
its own, and make the new cluster around that.

Do not put a member's disk back from an older image, a virtual machine's
snapshot included, and let it join as it is. It votes on what it has
forgotten and can elect a member that lacks an acknowledged write. If the
image was taken while that host was the last writer, it can be elected itself,
and its older files then replace the newer ones on every other host. After
rolling a disk back, and before its links are dialed, delete that host's
PFS and rows and add it as a blank member.

### A save, and the writer's term

An `fsync` on the holder returns once the other master's pass holds the
write. It answers `ETIMEDOUT` after `lease_ack_ms` (30 s by default)
when no pass has verified the write by then while the other master
still answers; the write is on the holder's device and a later pass
copies it. An `fsync` whose commit changes nothing past what the other
master's last verified pass holds returns once that pass is
acknowledged. The other master renews the holder's term every quarter of
`remote_timeout_ms` (10 s by default). When no renewal has arrived for
`remote_timeout_ms`, the other master down or the link cut, the term is
lost: a waiting `fsync` wakes to `EIO`, and every read
and write of the PFS answers `EIO` until it is unmounted, `stat` still
answering. A write the holder's own device fails ends the term the same
way and at once; the other master keeps the last state the
holder committed, and takes no term until the holder is mounted again.

A holder that is suspended loses its term the same way: the lease counts
the time asleep, so it wakes to `EIO` if it slept past the bound. A
virtual machine paused or restored by its host cannot tell. Among three
or more masters such a holder can answer reads with old data for up to
the rest of its ten seconds after it resumes, beside a holder elected
meanwhile. Its `fsync` still waits for a majority. Unmount before pausing
a machine that holds a lease.

### Moving the writer

To move the writer to the other master, with both mounted:

```sh
# on the writer's host, once the applications are stopped
sudo sync -f /mnt && sudo mount -o remount,ro /mnt
# on the other host
sudo mount -o remount,rw /mnt
```

The remount to read-only hands the term over where the other master holds
everything written, which the `sync -f` waited for; the kernel log then
says `released`, and the other master is elected at once. If something
wrote between the two commands the log says `ended held`, and the other
master's remount fails `EROFS`: remount the first read-write and take the
steps again. Use a remount and not an unmount, since an unmounted member
cannot grant the next term. With three masters either of the other two can
take it, if it has everything written. `sync -f` waits for one of them
alone, so where the chosen host answers `EROFS`, the other has the later
copy: remount the first read-write, run `sync -f` once more and take the
steps again, or move the writer to the other.

The roles change by mounting. A replica remounted read-write asks for
the next term and, elected with a pass unfinished on its device, first
rolls its element back to the last pass it verified; the
remount fails `EBUSY` if that rollback does not verify within
`lease_p3_ms` (60 s by default). A former holder
mounted read-only becomes a replica, and its first pass replaces what
it wrote past the new holder's starting point with the new holder's
tree. A write the old holder took that no pass on the other
master had verified is therefore discarded when the term changes
hands.

So a replica's read can be older than the writer's last write, and it can
show a write that a later change of term discards. Only an `fsync` that
returned 0 says that a write stays.

Since 1.0.194 a replica reads from its own disk what its last pass brought,
at the speed of that disk. Only while a pass runs, and for a block its own
disk cannot read, does it ask the writer over the link. With the link down a
read that is not answered from memory still fails with `ENOTCONN`.

### When the writer's computer is gone

With three or more masters, wait ten seconds and mount one of the others
read-write: `sudo mount -o remount,rw /mnt`. If it answers `EROFS`, another one
has newer files, so run it there. What an `fsync` had saved is kept. A write that
no `fsync` covered is there only if the new writer had copied it.

With two masters the other one cannot take over, because one of two is no
majority. It stays read-only and its reads fail `ENOTCONN` until the first
computer is back. If that one is lost for good, put a new one in its place:
[Replacing a lost host](#replacing-a-lost-host).
The one that stays holds everything an `fsync` had saved.

### Files left open while the writer changes

What a member holds in memory follows the term. A replica
asks again for a name, a file's attributes and its pages once a pass has
brought something new, and a member remounted read-write reads every file
in use again before the remount returns. Three things follow for a
program that keeps a file open across a handover:

- a file the old holder had and the new one never received is gone, and
  a descriptor on it answers `ESTALE`;
- a mapping shows the new contents by itself once the member's
  synchronization thread has read the file again, which it does for every
  mapped file as its pass ends, or sooner, after a call that names the file
  or reads it through a descriptor;
- on a replica whose link is down, a file read before may answer
  `ENOTCONN`, where the old copy would have been served from memory. The
  mount itself stays reachable, so `umount`, `df` and the remount that
  takes the term work.

### Which calls wait for another member

`syncfs` and `sync(2)` wait the same way as `fsync`; an unmount and a freeze do
not. The holder refuses a write `ENOSPC` once the other master's device, as its
last acknowledgment reported it, has no room for it; with the link down
it judges by its own space, and `df` on the holder shows its own device
either way. A write near the reserve does not wait for the other
master: `ETIMEDOUT` comes only from a call that asks for durability
(`fsync`, `fdatasync`, `msync`, `syncfs`, an `O_SYNC` or `O_DSYNC`
write). Each such `fsync` wakes the
other master's pass, so on a healthy link it costs one pass of the
changed files and one round trip.

## After a crash or a disk fault

After a crash or a power cut, mount the volume as usual. No check and no repair
comes first. The volume goes on from its last save, so files are as they were
then: what an `fsync` or a `sync` saved is there, and other changes of about the
last 30 s can be gone. ["What a save guarantees"](#what-a-save-guarantees) has
this in detail.

### Space a crash leaves behind

A file removed while a program still has it open keeps its blocks until the
program closes it. If the power fails in between, or in the moment after an
ordinary remove, the file is on the volume with no name, and its blocks count
as in use. A bulkfree finds such files and removes them:

```sh
sudo hammer2 bulkfree /mnt
```

The kernel log says how many it removed, and two more runs give their space
back. It takes them from every filesystem of the volume that is mounted for
writing. One of a cluster with a member on another host is cleaned by a
bulkfree asked of that filesystem itself. Files that are open are left alone.

### When a volume mounts read-only and not read-write

After a crash the first writable mount brings the map of free space up to date.
If it cannot, because a block of the volume does not read or fails its
checksum, the mount is refused and the kernel log says "the freemap could not
be brought up to date after an interrupted write". Nothing has been written.
Mount it with `-o ro`, copy the files off, and look at the disk; `fsck_hammer2`
names the blocks that fail. A read-only mount stays read-only: a remount to
read-write is refused as well. The same step runs, and can refuse, when a
second filesystem on the volume is the first to be mounted for writing.

### When the disk loses a write

This is about the line `a write failed`. The line `device in error, see the
message above` is another case, a fault of the module, and
[KERNEL_MESSAGES.md](KERNEL_MESSAGES.md#a-disk-fault-or-a-damaged-block) says what to do.

A write the disk answers with an error stops the volume. The kernel log says
"a write failed", nothing more is saved, and every `fsync` answers `EIO`, one
on a file opened afterwards too; the first `syncfs` or `sync -f` makes the
mount read-only. What the last save that returned 0 covered is on the disk.
Unmount, look at the disk, and mount again: the volume goes on from that save.
Only that volume stops.

A damaged or unreadable block stops the volume the same way when
a change that waits to be saved goes into it. The log then says "a block that a
change goes into cannot be read". Reading such a block stops nothing: the
program that asks gets an error.

Until that mount, a file or a directory changed since the save may answer `EIO`,
its newest blocks being the ones the disk refused.

## What a save guarantees

What is still there after a loss, by what the program was told. Two and
three count the masters of a lease; a SLAVE counts for nothing here, and
neither does a local replica (above), whose writer waits for its own
device alone.

| the program was told | one host, no lease | two masters | three masters |
|---|---|---|---|
| `fsync`, `fdatasync`, `msync(MS_SYNC)`, `syncfs`, or a write under `O_SYNC` or `O_DSYNC`, returned 0 | on that host's device: a crash or a power cut keeps it, the loss of the disk does not | on both devices: the loss of either host keeps it, disk included | on two of the three devices, the writer's among them: the loss of any one host keeps it, disk included |
| `ETIMEDOUT` | not returned | on the writer's device, the other's not known: a later `fsync` that returns 0 covers it, the loss of the writer before that may lose it | the same, until one of the two others has it |
| `EIO` | not known to be saved: read the kernel log | the term or the device was lost: the write may be discarded when the other master takes over | the same |
| `ENOSPC` from one of the first row's calls | the commit found no room for something, which may be another file's, and wrote nothing: nothing since the last such call that returned 0 is known to be saved, so make room and call again | the same | the same |
| a plain write, `rename` or `close` returned 0 and nothing was synced | in memory: a crash may lose about the last 30 s | the same, and a writer that is replaced after its loss keeps what the other had copied and no more | the same |
| `umount` returned | on that host's device | on the writer's device; the other has what its last pass copied, so run `sync -f` first | the same |

On one host without a lease, an `fsync` of a file saves the file, its name, and
what was changed together with them, such as the other files made in its
directory since the last save. A change to an unrelated file waits for its own
`fsync`, for `sync`, or for the 30 s commit, and so does what a program
rewrote inside another file without making it longer; ext4 and XFS also save the names
changed elsewhere before it. An `fsync` of a directory saves every name made,
moved or removed before it on that filesystem. A program that renames a
directory and needs the new name after a crash syncs the parent directory: an
`fsync` of an old file inside it may leave the old name.

A program that writes a file faster than the disk takes it is slowed while
`sync` or the 30 s commit runs, to about an eighth of the disk's speed, so that
`sync` ends and other programs' saves wait less. Several such programs on a slow
disk are slowed less than that. A program that writes over data still on its way to
the disk waits for that write: 1.4 s at the longest with eight programs on a disk
of 20 MB/s, 0.7 s at 100 MB/s.

For 30 seconds after an `fsync` on a volume, programs that write new data there
leave no more than about a second of the disk's work unwritten, so that the next
`fsync` does not wait for them. A single write can wait for a second or two at
that limit. Changes inside a file, and a volume where no program calls `fsync`,
are not held.

A device that acknowledges a cache flush it did not perform breaks every
row. So does a device put back from an older image (above). The rows are
read by power cuts and removed hosts: `script/cut-flush.sh` and the
flakey-device tests of `script/xfstests.sh` on one host,
`script/cluster-wire.sh` with two masters and `script/cluster-three.sh`
with three to five and with eight.

### Several filesystems, several writers

A lease gives one PFS one writer. The same hosts can hold several
clusters, each a PFS of its own with its own rows, term and writer, so
two hosts can both write at the same time, each its own filesystem, and
each is the other's replica. One link carries them all when its key is
bound to every one's cluster id (`cluster_tls_clid`, given once for each,
ten at most).

## Export

A mounted PFS can be exported by `nfsd` as any filesystem is, under
either `subtree_check` or `no_subtree_check`, and supports
`name_to_handle_at(2)` and `open_by_handle_at(2)`. A handle names its
file by number and by birth time, so one kept from a lost file, or from
before the volume was formatted again, answers `ESTALE` and never another
file. The mount's root directory is the exception: its handle is accepted
on whatever volume is mounted there.

## Checking a volume

```sh
sudo umount -R /mnt
fsck_hammer2 scratch.img
echo $?
```

The last line is 0 when the volume is sound. It is 1 when a block is damaged, and
a line with `Bad` and the name of the check, `HAMMER2_CHECK_XXHASH64` for
example, stands above it for each such block. `fsck_hammer2` repairs nothing.

`umount -R` takes the other PFSs mounted below `/mnt` with it. `fsck_hammer2`
works on an unmounted volume only; nothing scrubs a mounted volume yet.

## Volumes written by an older version

Every version reads the volumes of the ones before it, and nothing has to be
converted. These faults of older versions can have left something behind. Look
for the versions you have used; each fault is gone in the version named and
every later one.

| before | what could happen | what to do now |
|---|---|---|
| 1.0.182 | a file without check codes (`setcheck none`) can share a block with another file, and a write to it changes both | copy such a file and remove the original before you write to it |
| 1.0.182 | a cluster of two local volumes could lose files if both volumes were mounted some seconds before the cluster: new files failed with `EEXIST`, and an old file was gone though its name is listed. `fsck_hammer2` does not find this | if creates failed that way, compare the cluster with a backup |
| 1.0.182 | after a crash, blocks of old files could be marked as free | [the bulkfree below](#after-a-crash-under-a-version-before-10182) |
| 1.0.182 | a writer that gave up its turn and took it back without an unmount could write over what the other master had saved | compare the files changed at that time with a backup |
| 1.0.182 | a cluster across hosts has no record of whose files came first | at the first start the host with the lower `pfs_fsid` is the writer |
| 1.0.186 | a slave kept old blocks after its master had been made again, and was still called verified | delete the slave's PFS and make it again |
| 1.0.187 | after a disk fault, a directory listed as empty though it was on the disk | unmount and mount again; do not run a mirror that deletes files from such a mount |
| 1.0.193 | a save on a full volume, or on one with a damaged block, left out what it could not write. After a power cut a file that had just been moved could be in neither directory, or in both | nothing if `fsync` returned 0 afterwards; else look for the files moved last |
| 1.0.194 | the free space of the volume could hold pieces of what the computer's memory held before, other programs' files among them. No file shows it, a reader of the disk or of an image of it does | before the disk or an image goes to someone else, copy the files to a new volume on an empty disk and give that |

After the upgrade to 1.0.186 or later each slave compares itself with its master
once, which takes longer than an ordinary pass. All hosts of a cluster have to
run the same version. NFS handles from before 1.0.182 are still accepted.

### After a crash under a version before 1.0.182

The map of free space can be older than the files, and the first writable mount
then brings it up to date. Every version before 1.0.182, and DragonFly itself,
marked the wrong blocks when it did. Blocks of old files could be left as free,
and a later write could land on them.

An ordinary power cut is not known to cause that: a commit writes the map ahead
of the header that names it, and in the volumes kept from power cuts here the
map was whole. A mount that brings the map up to date writes `freemap recovery`
and two numbers to the kernel log; one that had nothing to do writes no such
line. If a volume was ever mounted with that line, or the log is gone, run this
once with the newest version, before anything large is written:

```sh
sudo hammer2 bulkfree /mnt
```

It reads the whole volume and marks what is in use. On a test volume it saved
every file, where writing without it lost some. It cannot bring back a file
already overwritten; a file that no longer reads, or that `fsck_hammer2` names,
has to come from a backup.

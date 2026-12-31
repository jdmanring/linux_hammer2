# User Guide

How to format, mount, snapshot, compress and replicate with this port.
The commands below follow the README and the scripts under `script/`;
the userland is [hammer2-utils](https://github.com/kusumi/hammer2-utils)
(`newfs_hammer2`, `hammer2`, `fsck_hammer2`). Use scratch media: the
port is not yet recommended for data you cannot restore.

[GLOSSARY.md](GLOSSARY.md) explains the words. For a line of the kernel log,
search [KERNEL_MESSAGES.md](KERNEL_MESSAGES.md): it says what each one means
and what to do.

## Build, load, format, mount

The module builds on Linux 7.4 or newer and refuses an older kernel at
compile time; 1.0.168 is the last version that builds on 7.3.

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
refused `ENOSPC` when only that is left, and root's when half of it is.
Files can still be removed then, by anybody who may remove them, until a
quarter of it is left. Removing a file frees nothing by itself: run the
bulkfree scan twice, as after a snapshot's removal. If even removals are
refused, `hammer2 emergency-mode-enable /mnt` lets them through until
`hammer2 emergency-mode-disable /mnt`. In that mode blocks are written over in
place, so a power loss can damage the volume. Use it for the removals and
nothing else. A file's data still goes to new blocks there, unless the file has
no check codes, so a write to a file can be refused while removals go on.

A `pfs-delete`, of a snapshot too, that is refused for room can be asked again
once there is room. Before 1.0.182 the second try answered that there was no
such PFS, and the PFS came back at the next mount with its blocks still held.

When an `fsync` answers `ENOSPC`, something already accepted had no room: a
file's blocks, its name, or a directory above it. Every later `fsync` on that
filesystem answers `ENOSPC` as well, for a file that was itself written too,
until room is made and a sync completes. The commit an `fsync` asks for takes
in the directories above the file, and the driver does not know which file
needs what was left out. Until such a sync completes nothing newer than the
last good one is on the disk, a power cut takes all of it back to there, and a
snapshot or a bulkfree scan is refused `ENOSPC`. If the scan stays refused with
emergency mode on, unmount and mount again: what was not saved is lost, and
the scan runs. Up to 1.0.192 the scan ran in that state, and two of them could
free the blocks of a file written since the last good sync. An unmount cannot
answer an error; the kernel log then says `no room for the last changes`.
Up to 1.0.192 the rest was written without what had no room, and a power cut
then could leave a file that had just been moved in neither directory, or in
both.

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
(`doc/PACKAGING_NOTES.md`, "Module parameters"). So two copies of a file on
one volume can be one block on the disk, and a second copy kept there does not
protect against a bad sector. Keep it on another disk.

A file whose check codes are turned off (`hammer2 setcheck none`) is
rewritten where it lies, in the 4 KiB pieces that changed, so a power cut
in the middle of a write can leave some pieces new and some old, and
nothing on the media tells. Since 1.0.182 it neither takes nor offers a
shared block. One written under an earlier version may still share one, and
a write to it then goes over the other file's bytes too: copy such a file
and remove the original before writing to it again.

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
and a `pfs-delete` of the snapshot in that time fails with `EBUSY`
(since 1.0.119). If the pass's own delete finds the mount lock busy,
the snapshot is deleted by whichever comes first: the next pass, a
`pfs-delete` of the slave element, or the last unmount of either
volume. On a local master, a snapshot left by a crash is deleted by
the next pass.
A master changed while the slave is mounted reaches the slave's media
at the slave's unmount.

A master made anew under a lost one's cluster id is another master. On another
disk, or on the same one after a new format, its files and the lost one's can
carry the same stamps. Since 1.0.186 a slave knows its master and compares by
content once when it meets another, with the line `was not copied from this
master` in the kernel log; before, it kept the old block and was still called
verified. Delete the slave's PFS and make it again if an older version has
mounted it beside the new master, or if the master is on another host that runs
an older version. After the upgrade each slave makes one such comparison, which
reads the metadata of both sides, and a second pass over every file. A master
made anew on the same volume could stop the slave's device before 1.0.184, and
later writes to the cluster failed with `EIO`.

A slave's trouble is not the master's answer. A block of the slave that
fails its check code, or a change the slave refuses, leaves the call with
what the master said (since 1.0.182; before, the read failed with `EIO`,
and an `rmdir` the master had carried out could fail with `ENOTEMPTY`).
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

Before 1.0.182 a cluster of two volumes could lose files when both volumes
were mounted, by `ROOT` or another label, for some seconds before the cluster
was, with a change the slave did not have yet. New files then failed with
`EEXIST`, and an old file that had been read since the mount was gone after
the next one, its name still listed. `fsck_hammer2` reports nothing for it.
1.0.182 writes such a volume safely but cannot bring back a file already lost;
if creates failed that way, compare the cluster with a backup. In the same
wait the slave's older mode or owner of the top directory could replace the
master's.

Before 1.0.182 a directory removed at the moment a pass finished copying
it could stop the synchronization thread, and with it every `sync` and
unmount of that cluster until the host was restarted.

## A cluster across hosts

Replication from a master on another host exists, its pass read over a
plaintext link and, since 1.0.80, over kTLS with a pre-shared key, and
is driven today by the test harness (`script/cluster-wire.sh`);
`doc/STATUS_SNAPSHOT.md` says where it stops. A PFS with a master on
another host and no lease mounts read-only.

Masters on different hosts can share one writer under the lease
(`doc/LEASE_PROTOCOL_DESIGN.md`), up to eight since 1.0.175, with a link
and a key between every two; two to five and eight are what the runs read. The
mount flag picks the role. A member mounted read-write asks the others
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
make it again, blank. A cluster made before 1.0.182 has no such record,
and there the first term went by the lower `pfs_fsid`.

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
- two small programs of this repository. `h2service` writes the rows and
  opens the link. It only calls out and never answers a call, so a relay,
  `h2loop`, stands between the hosts. It can run on one of them. Both programs
  were written for the tests, and there is no finished tool yet.

Run everything as root. Each step names the host it runs on, and one shell on
each host is used from beginning to end. `192.0.2.1` stands for the address of
host A, and port 7000 has to be open there.

1. Build the two programs in this repository, and copy both to `/root` on both
   hosts:

   ```sh
   # in the repository
   cc -static -O2 -Isrc/sys/fs/hammer2 -o h2service test/h2service.c
   cc -static -O2 -o h2loop test/h2loop.c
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

7. Write the row that names the other host. Both rows carry the relay's
   address, which is host A's here. The empty file `peer.pub` admits the peer
   of that label:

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

9. Start the relay, and call from host A, then from host B within ten
   seconds:

   ```sh
   # host A
   setsid /root/h2loop --relay 7000 --raw 1 > /root/h2loop.log 2>&1 &
   sleep 1
   /root/h2service dial /mnt/root --keys /root/peers --tls-role server --tls-keyring $ring --tls-key $key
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

    ```sh
    # host A
    pkill h2loop
    ```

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
   pkill h2loop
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

3. Mount on host A, start the relay and call. `$ring` and `$key` are from
   step 6 of the first time; `keyctl show @u` prints both numbers:

   ```sh
   # host A
   mount -t hammer2 -o ro /dev/vdb@CL /mnt/cl
   setsid /root/h2loop --relay 7000 --raw 1 > /root/h2loop.log 2>&1 &
   sleep 1
   /root/h2service dial /mnt/root --keys /root/peers --tls-role server --tls-keyring $ring --tls-key $key
   ```

4. Call from host B within ten seconds, and wait for the link:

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
well, and go on with the relay. The log of host B still has the line of the
earlier link, so the wait in step 4 ends at once: give the link a few seconds
before step 5.

### Adding, removing and replacing a member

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
2. On the hosts that stay, delete the dead host's rows and revoke its keys, as
   in step 4 above.
3. Should the host ever start again, do not dial from it. Delete its PFS and
   its rows first.

**To replace one of three or more,** take the old one out, wait a minute,
and then add the new one. A save that was waiting has ended by then, and
cannot count the old host and the new one as two.

**To replace one of two,** whichever was the writer, leave the row the
other host has for it alone. The one that stays holds every acknowledged
write, and no majority forms without it.

1. Unmount the old host's volume if it still runs. While its link is up it
   can answer for the new one.
2. On the host that stays, unmount the cluster and mount it read-only.
   Revoke the old host's key there and install the new one's.
3. Give the new host a blank PFS of the cluster and its own row, and dial.
4. Mount the staying host's cluster read-write again, which the new
   member's vote allows.
5. Wait for the new member's log to say that it holds the tree.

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
lost: a waiting `fsync` wakes to `EIO`, and since 1.0.164 every read
and write of the PFS answers `EIO` until it is unmounted, `stat` still
answering. A write the holder's own device fails ends the term the same
way and at once (1.0.171); the other master keeps the last state the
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
rolls its element back to the last pass it verified (1.0.165); the
remount fails `EBUSY` if that rollback does not verify within
`lease_p3_ms` (60 s by default). A former holder
mounted read-only becomes a replica, and its first pass replaces what
it wrote past the new holder's starting point with the new holder's
tree (1.0.166). A write the old holder took that no pass on the other
master had verified is therefore discarded when the term changes
hands.

So a replica's read can be older than the writer's last write, and it can
show a write that a later change of term discards. Only an `fsync` that
returned 0 says that a write stays.

### Files left open while the writer changes

What a member holds in memory follows the term since 1.0.182. A replica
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

Up to 1.0.181 none of this was asked for again. A holder that gave the
term up by a remount and took it back without an unmount between could
append to a file at the length it had before the other master wrote, over
bytes that master had acknowledged. On those versions unmount and mount
again to change roles.

### Which calls wait for another member

`syncfs` and `sync(2)` wait the
same way as `fsync` since 1.0.153; an unmount and a freeze do not. Since 1.0.154 the
holder refuses a write `ENOSPC` once the other master's device, as its
last acknowledgment reported it, has no room for it; with the link down
it judges by its own space, and `df` on the holder shows its own device
either way. A write near the reserve does not wait for the other
master: `ETIMEDOUT` comes only from a call that asks for durability
(`fsync`, `fdatasync`, `msync`, `syncfs`, an `O_SYNC` or `O_DSYNC`
write). Each such `fsync` wakes the
other master's pass, so on a healthy link it costs one pass of the
changed files and one round trip.

## After a crash or a disk fault

### A volume that came through a crash before 1.0.182

The map of free space can be older than the files, and the first writable mount
then brings it up to date. Every version before 1.0.182, and DragonFly itself,
marked the wrong blocks when it did. Blocks of old files could be left as free,
and a later write could land on them.

An ordinary power cut is not known to cause that: a commit writes the map ahead
of the header that names it, and in the volumes kept from power cuts here the
map was whole. A mount that brings the map up to date writes `freemap recovery`
and two numbers to the kernel log; one that had nothing to do writes no such
line. If a volume was ever mounted with that line, or the log is gone, run this once under 1.0.182 or later, before
anything large is written:

```sh
sudo hammer2 bulkfree /mnt
```

It reads the whole volume and marks what is in use. On a test volume it saved
every file, where writing without it lost some. It cannot bring back a file
already overwritten; a file that no longer reads, or that `fsck_hammer2` names,
has to come from a backup.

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

A damaged or unreadable block stops the volume the same way since 1.0.193, when
a change that waits to be saved goes into it. The log then says "a block that a
change goes into cannot be read". Reading such a block stops nothing: the
program that asks gets an error. Up to 1.0.192 the save left that one file or
directory out, answered `EIO`, and saved the rest, so files just moved into the
directory could be in neither place after the next mount.

Until that mount, a file or a directory changed since the save may answer `EIO`,
its newest blocks being the ones the disk refused. Up to 1.0.186 such a
directory listed as empty with no error, and a file in it was "No such file",
though all of it was on the disk. A backup or a mirror that deletes what its
source no longer shows must not run from a stopped volume of those versions.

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
ten at most). Up to 1.0.181 a link renewed one cluster alone, and a host
that wrote two lost one of them after `remote_timeout_ms`: on those
versions give each cluster a link of its own. A save could also take 5 to
20 s there while another host copied both, and a link of its own does not
change that.

## Export

A mounted PFS can be exported by `nfsd` as any filesystem is, under
either `subtree_check` or `no_subtree_check`, and supports
`name_to_handle_at(2)` and `open_by_handle_at(2)`. A handle names its
file by number and by birth time, so one kept from a lost file, or from
before the volume was formatted again, answers `ESTALE` and never another
file. The mount's root directory is the exception: its handle is accepted
on whatever volume is mounted there. Handles made before 1.0.182 carry the number alone and are still
accepted.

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

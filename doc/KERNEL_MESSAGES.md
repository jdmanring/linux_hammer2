# Kernel messages

What the module writes to the kernel log, what each line means and what to do.
For anybody who runs the module. To find a line, search this page for a few of
its words, without the numbers and names in it.

## Reading a line

```sh
sudo dmesg | grep -iE 'hammer2|syncsnap|lease:'
```

A line has one of three forms:

- `hammer2: hammer2_recovery: freemap recovery ...`: the module, the function
  that wrote the line, the text. A build with `HAMMER2_INVARIANTS=1` adds
  the program and its process number after the function's name.
- `hammer2: vda: a write failed ...`: the module and the text, with the device
  where there is one.
- `HAMMER2: ...`, `syncsnap: ...` or `lease: ...`: the cluster code.

In the tables `...` stands for a name or a number. The log is limited: the
kernel drops lines when many come at once, so a missing line does not prove
that something did not happen. The first line of a group is the one to act on.

One to three digits after `error` or at the end of a line are an
errno: 2 no such file, 5 I/O error, 12 out of memory, 13 permission denied, 16 busy,
22 invalid, 28 no space, 30 read-only, 107 not connected, 110 timed out. Eight hexadecimal digits after
`error` are the module's own code. Two or more can be set, and then the
digits are added:

| code | meaning |
|---|---|
| `00000001` | the device answered with an I/O error |
| `00000002` | a block does not match its check code: it is damaged |
| `00000010` | a block pointer that is not valid |
| `00000020` | no space |
| `00000040` | not found |
| `00000100` | try again |
| `00001000` | stopped, by a signal for example |
| `00004000` | invalid |
| `00008000` | exists already |
| `00010000` | the masters of a cluster disagree |
| `00020000` | too few masters have the item |
| `00040000` | timed out |
| `00080000` | too few masters can be reached |

The rare ones are in `src/sys/fs/hammer2/hammer2.h`, at `HAMMER2_ERROR_EIO`.

`fsck_hammer2`, which several rows name, finds damaged blocks and names them. It
repairs nothing, and nothing else does: a damaged file comes back from a backup
or a snapshot. [How to run it](USER_GUIDE.md#checking-a-volume).

## Lines that need nothing

| line | meaning |
|---|---|
| `after unmount: ... inode, ... chain, ... modified, ... dio still allocated` | printed at every unmount. It counts what the module still holds in memory for all volumes. With no other HAMMER2 volume mounted the four numbers are 0; if they are not, [report it](https://github.com/jdmanring/linux_hammer2/issues) |
| `... PFS mounts still exist` | another PFS of this volume is still mounted, so the device stays open |
| `lost child1` to `lost child4` | a save met a block that another program was moving, and went on from its new place |
| `scanning ...`, `bulkfree buffer ...MB`, `during bulkfree, saved chains exceeded ...` | a bulkfree scan reports how it goes |
| `growfs partition-auto to ...`, `growfs - expand by ...` | the volume is being made larger |
| `peer speaks DMSG_SPAN_PROTO_2`, `INITIATE SPANs`, `H2 SPAN ...`, `CONN WAS TERMINATED` | a link to another host starts, runs or ends |

## The mount is refused

`mount` itself prints little. The line in the kernel log says why.

| line | meaning | what to do |
|---|---|---|
| `PFS label "..." not found` | the volume has no PFS of that name | check the name after `@`. Mount another label of the volume, `@DATA` or `@ROOT` for example, and list them with `hammer2 -s <mount> pfs-list` |
| `PFS already mounted!` | this label is mounted already | use that mount, or mount a snapshot by its own label |
| `failed to open ... 16` | another program or mount holds the device | find it with `lsblk` or `fuser`, and end it |
| `failed to open ... 2` | there is no such device | check the path; an image file needs a loop device first |
| `failed to open ... 30`, `failed to open ... 13` | the device does not allow writing | mount with `-o ro` |
| `bad magic` | no HAMMER2 volume header at this place | the wrong device, or a partition in place of the disk. A volume has up to four copies of the header, `#0` to `#3`, and one good copy is enough |
| `volume header crc mismatch` | this copy of the header is damaged | nothing if the mount succeeds: another copy was used. Otherwise see the next row |
| `has no valid volume headers` | no copy of the header can be used | check that it is the right device. If it is, restore from a backup |
| `reverse-endian filesystem detected` | the volume was written with the other byte order | it cannot be mounted here |
| `volume header requires ... devices, ... specified` | the volume lies on several devices | name all of them: `/dev/a:/dev/b@LABEL` |
| `size ... exceeds device size` | the device is smaller than the volume on it | the image or partition was cut short; use the whole one |
| `invalid sector size` | the device's sectors do not fit HAMMER2's blocks | use another device |
| `this kernel caches at most ... bytes in one folio` | the kernel cannot hold a block of 64 KiB in one piece | use a kernel with `CONFIG_TRANSPARENT_HUGEPAGE` |
| `the freemap could not be brought up to date after an interrupted write` | after a crash a block could not be read or is damaged. Nothing was written | mount with `-o ro` and copy the files off. [The user guide](USER_GUIDE.md#when-a-volume-mounts-read-only-and-not-read-write) goes on from there |
| `invalid super-root`, `chain error ... reading super-root`, `failed to acquire PFS structure` | a block that the mount needs is damaged or cannot be read | check the volume with `fsck_hammer2` |
| `PFS label "..." error ...` | the PFS is there, and a block of it is damaged or cannot be read. The digits are explained above | check the volume with `fsck_hammer2` |
| `failed to resolve ... 2`, `ignore incomplete path ...` | the device's name is wrong | give the whole name, `/dev/sdb1@DATA` for example |
| `failed to claim ... 16` | another program took the device while the mount ran | the same as for `failed to open ... 16` |
| `...: I/O error`, `failed to read ...'s volume header` | the disk could not read a copy of the volume header | nothing if the mount succeeds, and look at the disk; otherwise restore from a backup |
| `mount refused: a synchronization source` | the label is a snapshot that the cluster code is reading | mount the PFS it was taken from |
| `read-write mount refused: a remote element is registered` | the PFS has a master on another host and no lease | mount with `-o ro` |
| `read-write mount refused: lease ...` | the other masters did not give this one the right to write | [A cluster across hosts](USER_GUIDE.md#a-cluster-across-hosts) |

## A disk fault or a damaged block

| line | meaning | what to do |
|---|---|---|
| `a write failed (...), nothing more is committed to this volume` | the disk refused a write. The volume has stopped: saves answer `EIO` | [When the disk loses a write](USER_GUIDE.md#when-the-disk-loses-a-write) |
| `the cache flush ... the volume header failed` | the disk refused to empty its cache. The volume has stopped | the same |
| `device in error, block ... dropped unwritten` | follows one of the lines above that stop the volume, or a fault of the module: what was in memory is not written | the same |
| `a block that a change goes into cannot be read (...), nothing more is committed to this volume` | a directory, a file or an index had a change waiting, and its block on the disk is damaged or does not read. The volume has stopped at its last save, so that no half of a change is saved without the other | the same. `fsck_hammer2` names the block; a file it belongs to can be removed after the next mount |
| `chain error during flush`, `child error ... during flush lock`, `parent error ... during flush lock` | a save met a block that could not be read or is damaged. `fsync` and `sync` answer an error | act on the line before it, which names the block |
| `fsync_error ... flush_error ... device "..."` | a save failed. One of the two codes is not 0 | act on the first line of the group |
| `chains left over after final sync ...`, `scrapping unflushed ...` | an unmount could not save everything, after one of the lines above | the same. What was not saved is lost |
| `blockref I/O error ... at ...` | the disk could not read a block | check the disk. The program that asked got an error |
| `failed: chain ... meth ... mir ... mod ...` | a block does not match its check code. It is damaged, and the program that asked got an error, not wrong data | run `fsck_hammer2` on the unmounted volume, and restore the file from a backup |
| `gave up` | a thousand damaged blocks were reported, and no more will be | the same |
| `freemap recovery ...` | the map of free space was older than the files, and this mount brought it up to date | nothing, if no error follows. For a volume that an older version mounted, see [the user guide](USER_GUIDE.md#after-a-crash-under-a-version-before-10182) |
| `device in error, see the message above` | the module met a state that must not be. It has stopped every HAMMER2 volume of this machine, so that nothing wrong is written | save the log, then restart the machine: until the module is loaded anew, no volume writes. [Report it](https://github.com/jdmanring/linux_hammer2/issues) with the lines before it |
| `unable to fsync inode ...`, `vnode flush failed ...`, `error ... at lbase ...` | a file's data or attributes could not be written yet | look for a disk fault or a full volume near it. After `ENOSPC`, make room and save again |
| `WARNING: ... at ... hammer2_...` with a list of functions below it | the module found a state that should not be, and gave the program an error or took a slower way | save the whole log and [report it](https://github.com/jdmanring/linux_hammer2/issues) |
| `INFO: task ... blocked for more than ... seconds` | a program has waited that long. An `umount` first writes everything that is in memory, which takes a while on a slow disk | run `cat /proc/diskstats` twice. If the disk's numbers move, wait. If they stand still, save the log and report it |
| `"..." is lost, error ...` | a rename failed part way, and the name could not be put back | look for the disk fault before it, and run `fsck_hammer2` |

## Space

| line | meaning | what to do |
|---|---|---|
| `no block of radix ... for type ..., ... bytes counted free` | no free block of that size was found | the volume is full or nearly. [A full volume](USER_GUIDE.md#a-full-volume) |
| `no room for the last changes, some of them may be gone` | an unmount found no room for something. It tries once more at its end, without a word if that works | look for the files changed last. Remove others or grow the volume, and make again what is missing |
| `saves in the log could not be put into their files, nothing more is committed to this volume until it is mounted anew` | with `savelog`: an `fsync` had answered 0 from the log, and its file could not be written since. Nothing more is committed, so that the log keeps those bytes; other PFSs of the volume answer `EIO` | unmount all of the volume's PFSs and mount again with some room free; [the save log](#the-save-log) has the lines that follow |
| `bulkfree forced to use live topology due to ENOSPC` | upstream's; this driver refuses the scan `ENOSPC` and never prints it | nothing |
| `bulkfree pass statistics (...% storage processed)` | a bulkfree ended. `transition->staged` counts blocks marked in the first pass, `transition->free` those given back | run it twice to get space back |
| `bulkfree was aborted`, `pending signal ...` | the scan was interrupted | run it again |
| `encountered CRC errors`, `encountered errors ... while scanning ...` | the scan met damaged blocks in the PFS it names | run `fsck_hammer2` on the unmounted volume |
| `bulkfree removed ... files a crash left with no name` | files that were being removed at a crash are gone now | two more runs give their space back |
| `Emergency mode enabled` | blocks may be written over in place: a power loss can damage the volume | remove what has to go, then `hammer2 emergency-mode-disable <mount>` |
| `snapshot ... not taken, error ...`, `snapshot ... created but not written, error ...` | the snapshot failed; `00000020` is a full volume | make room, or look for the disk fault before it. Delete the snapshot if `pfs-list` shows it, and take it again |
| `growfs - size did not change` | the volume fills its device already | enlarge the device first |
| `growfs failure, would shrink` | a volume cannot be made smaller | make a new one and copy the files |
| `growfs currently unsupported with multiple volumes` | only a volume on one device can grow | |

## The save log

[What it is](README.capabilities.md#the-save-log).

| line | meaning | what to do |
|---|---|---|
| `save log: ... save(s) of an earlier mount are in their files` | the last mount ended in a power cut or a crash, and what it had saved was put back | nothing |
| `save log: saves are waiting for a writable mount` | the same, on a read-only mount: the files are as the last commit left them | mount it writable once |
| `save log: write failed ..., saves commit` | the disk refused a write of the log; the saves in it were made by a commit | look for the disk's own errors |
| `save log: not for this volume` | the volume has more than one device, is of format version 1, is a member of a cluster, or its sectors are larger than 4 KiB | mount without `savelog` |
| `save log: stays on, ... has saves waiting in it` | `nosavelog` came while records of the PFS named are still to be put back | mount that PFS, unmount, and ask again |
| `save log: record ... is not one this driver wrote`, `save log: inode ... of a record: error ...`, `save log: not replayed, error ...` | the records could not be put back. The mount is read-only at the last commit and the records stay | copy what you need; then mount with a driver that can read them, or report it |
| `save log: not replayed into files half done, unmount and mount again` | a remount to writable after the line above | unmount, then mount |
| `save log: inode ... lost a page, error ...` | a page of a saved file could not be written. The record still has its bytes, so nothing more is committed | unmount and mount again; the bytes come from the record |

## Small blocks

| line | meaning | what to do |
|---|---|---|
| `small blocks: not for a volume of version 1, of several devices or with a part in a cluster` | the option was asked for on a volume that cannot have it. The mount goes on without it | mount without `smallblocks` |
| `... is on a volume with small blocks, or its cluster is: left unattached` | a PFS was to join a cluster, and a volume with small blocks takes no part in one | keep the cluster's PFSs on volumes without the option |

## A cluster

`clindex` is the number of a member's place in the cluster, counted from 0.

| line | meaning | what to do |
|---|---|---|
| `sync: clindex ... has ... MiB free of a reserve of ...` | the device that holds a copy is nearly full, and the copy stands still | make room on that device: [A full volume](USER_GUIDE.md#a-full-volume) |
| `sync pass refused ...: device opened read-only` | the copy's volume is mounted read-only | mount one of its labels read-write |
| `sync pass refused ...: a device of the PFS is frozen` | `fsfreeze` holds a volume of the cluster | nothing: the pass runs after the thaw |
| `sync pass skipped ...: lease holder` | this member is the writer, so it copies from nobody | nothing |
| `a change reached one of master and slave alone` | one of the two refused a change | nothing: the next two passes compare everything |
| `was not copied from this master` | the copy meets another master and compares by content, once | nothing |
| `... is on a device mounted read-only and its cluster is mounted read-write` | the member was left out | unmount the cluster, mount that device read-write, and mount the cluster again |
| `remote ... monitored: no enabled MASTER copyinfo row for its cluster` | a peer connected that this volume has no row for | add its row with `h2service add` |
| `remote ... monitored: the link did not prove its cluster` | the key of the link is not bound to that cluster | install the peer's key for this cluster |
| `remote ... monitored: its PFS is mounted read-write` | a PFS that is written here without a lease takes no member from another host | mount it read-only first |
| `a MASTER row for a cluster written here with no lease refused` | the same, met when the row is added | the same |
| `remote ... monitored: no local element of its cluster` | a peer connected, and this volume has no PFS of that cluster | create the PFS with the cluster's id: [Connecting two hosts](USER_GUIDE.md#connecting-two-hosts-step-by-step) |
| `remote ... monitored: cluster full` | a cluster has room for eight members | take one out first |
| `remote element ... registered at clindex ...` | the link to another member works | nothing |
| `remote element ... at clindex ... detached` | another member is gone, for the reason after the colon | see whether its host is up, and call again |
| `no quorum possible` | too few masters answered for the operation | see which member is gone |
| `cluster link refused: the handshake failed (status ...` | the keys of the two hosts differ, most likely, or one of them took more than ten seconds over its side. The status does not tell which: both give `-110` on one host and `-13` on the other | load the same key file on both hosts, and give `h2service answer` and `h2service dial` once more |
| `cluster link refused: ...` | the link was not taken, for the reason after the colon | with `TLS`, compare the keys of the two hosts and see that `tlshd` runs on both |
| `cluster descriptor ... refused` | the number given with `cluster_fd=` is not a connected stream socket | give the descriptor of a connected TCP socket, or call with `h2service` |
| `HM2 peer silent for ... ms, ending the link` | the other host stopped answering | check the host and the network. The link has to be dialed again |
| `its remote_timeout_ms is ... and this member's ...` | the parameter differs between the hosts, so no writer is elected | set one value on all of them, with the cluster unmounted |
| `it counts ... members and this device's rows ...` | the rows differ between the hosts, so no writer is elected | write the same rows on every host |
| `lease elect ...: ..., error 0, term ...` | this member may write | nothing |
| `lease elect ...: a promise holds, waiting ... ms` | another writer's term may still run | wait |
| `lease term ... refused: promised by ...` | the same, seen by the member that was asked | wait, and mount again |
| `lease term ... released at ...` | the writer handed over, and another member can take it | nothing |
| `lease term ... ended held` | the writer left before another member had everything | [Moving the writer](USER_GUIDE.md#moving-the-writer) |
| `lease term ... down: its bound passed` | the writer lost the other members. Reads and writes answer `EIO` | unmount the PFS, repair the link, mount again |
| `lease term ... stopped: its device is in error` | the writer's disk failed a write | [When the disk loses a write](USER_GUIDE.md#when-the-disk-loses-a-write) |
| `lease fsync ticket ... not acknowledged in ... ms` | a save is on the writer's disk and not known to be on another. The program got `ETIMEDOUT` | see why the other member's pass does not end. A later save that returns 0 covers it |
| `holds the tree of term ... whole` | a new member has everything | the next change to the members can begin |
| `has files from before its cluster's first term, no pass replaces them` | this member brought files of its own, so nothing is copied over them | [Setting up a cluster](USER_GUIDE.md#setting-up-a-cluster) |
| `held at data term ..., no later holder answered` | this member was the last writer and has met no later one | connect the members, or mount this one read-write |

## A line that is not here

The source has it. In the repository, search for a part of the text that holds
no number and no name:

```sh
grep -rn 'part of the text' src/sys/fs/hammer2/
```

The comment above the line that prints it says what the driver does there. If
the text stands in a call of `hpanic`, the row `device in error` above applies.

# Words these documents use

One entry for each word that has a special meaning here. The words of the disk
come first, then those of a cluster, of the source and of the tests.

## The volume

| word | meaning |
|---|---|
| block reference, `blockref`, `bref` | 128 bytes that name one block: its place, its size, its check code and the transaction that last changed it |
| bulkfree | the scan that finds blocks nothing refers to and gives them back. Removing a file frees nothing by itself. A block is marked in one scan and free after the next, so it is run twice |
| check code | a sum over a block, kept in the block reference that names it, XXH64 by default. A read that does not match gives an error |
| commit | everything changed up to one moment goes to the disk, and the volume header last. After a crash the volume goes on from its last commit |
| copy-on-write | a changed block is written to a new place, and the old one stays until a bulkfree finds that nothing uses it |
| dedup | a block equal to one that is on the volume already is not written again; both files refer to one block |
| emergency mode | blocks may be changed in place. For making room on a volume too full to remove a file. A power loss in this mode can damage the volume |
| `fsck_hammer2` | the program that reads an unmounted volume and names its damaged blocks. It repairs nothing |
| freemap | the map on the disk of which blocks are free |
| growfs | `hammer2 growfs`: makes a mounted volume as large as the device it lies on |
| indirect block | a block that holds block references, where a file or directory has more than its inode can hold |
| inode | the 1 KiB block that describes one file or directory. It holds the data itself when that is no more than 512 bytes |
| label | the name of a PFS, the part after `@` in `/dev/sda1@LABEL` |
| PFS | "pseudo file system": one file tree of a volume, with a name of its own. A volume can hold many, they share its free space, and each is mounted by its label. Every snapshot is one |
| save | what this documentation calls `fsync`, `fdatasync`, `syncfs` or a write under `O_SYNC`: the program waits until its data is safe |
| snapshot | a new PFS that starts with the files another has at that moment. It can be mounted and written |
| super-root | the hidden directory that holds every PFS of a volume |
| volume | what `newfs_hammer2` makes: one HAMMER2 file system on a disk, a partition or an image file, or on several together |
| volume header | the 64 KiB block every search of a volume starts at. Up to four copies are kept, 2 GiB apart, and a mount takes the newest that is sound |

## A cluster

| word | meaning |
|---|---|
| cluster | several PFSs, on one host or more, that hold the same files. They carry one cluster id |
| cluster id, `clid`, `pfs_clid` | the number that says which PFSs belong together |
| copyinfo row | an entry in the volume header that names another member and where it is reached. `h2service add` writes one |
| cut | the point up to which a member's copy is known to be whole |
| element | one member's PFS as the driver sees it, each at its own index (`clindex`) |
| `h2service` | the small program of this repository, `test/h2service.c`, that writes copyinfo rows and opens a link |
| holder | the one master that may write now |
| lease | the right to write, given for a short time and renewed. It is what keeps two hosts from writing at once |
| link | the connection between two hosts of a cluster |
| MASTER | a member whose answer counts. A cluster needs more than half of them to agree |
| pass, synchronization pass | one run of the thread that copies what changed from a master to another member |
| quorum | more than half of the masters |
| replica | a master that is mounted read-only under a lease, and copies the holder |
| SLAVE | a member that is a copy and has no vote |
| term | the time one holder writes, with a number that only rises |

## The source

| word | meaning |
|---|---|
| `/* Linux */` | marks a line that this port changed in a file from DragonFly |
| carried | taken over from DragonFly or a BSD port and kept as it was, with every change marked |
| chain, `hammer2_chain_t` | a block reference in memory, with its parent, its children and its block once that is read |
| `DEFER(...)` | marks something left out on purpose. The brackets say what has to happen before it is built, and `doc/README.status.md` has the list |
| DIO, `hammer2_io_t` | the layer that reads and writes the device in buffers of 64 KiB |
| flush | the walk that writes changed blocks from the bottom of the tree to its top. A commit is a flush that ends with the volume header |
| handoff | the unpublished plan the cluster work was begun from. Where a design note quotes its rules or sections, the quoted text is all that a reader needs |
| hpanic | the core's answer to a state that must not be. DragonFly stops the machine; this port stops its volumes and goes on |
| lever 1, lever 2 | two ways to shorten a synchronization pass, in `doc/SYNC_DESIGN.md` |
| P1, P2 and so on | the steps of the completion plan in `doc/README.roadmap.md` |
| shim | `hammer2_os.h` and `hammer2_compat.h`, which give the DragonFly code what it expects by means of Linux |
| syncer | the background work that commits a mounted PFS about every 30 seconds |
| transaction id, `tid` | a number that rises with every change. `modify_tid` says when a block was changed, `mirror_tid` when it was written, and `update_tid` is the field a cluster compares |
| upstream | DragonFly's HAMMER2, and Tomohiro Kusumi's ports to FreeBSD, NetBSD and OpenBSD |
| `XXX` | marks a change in a file from DragonFly that is a compromise, as it does in the BSD ports. Not an open task |
| XOP | one file operation, a lookup or a write for example, sent to every element of a cluster and its answers collected. A PFS that is in no cluster has one element |

## The tests

| word | meaning |
|---|---|
| control, negative control | the same test on a module or an input that is broken on purpose. It has to fail, or the test proves nothing |
| COULD-NOT-RUN | exit status 2: the test lacked something it needs. Neither a pass nor a failure |
| fixture | an image made once, with a list of what is in it |
| fleet script | a test that needs the virtual machines |
| gate | a script named `script/test-*.sh`. All of them have to pass before a push |
| guest | a virtual machine that runs the module |
| KASAN | a kernel build that reports wrong use of memory |
| kernel of record | the one kernel version the module is built and tested against, 7.4 now |
| lockdep | the kernel's check that locks are always taken in one order. The debug kernel has it |
| record, verification record | `doc/history/verification-record.md`, every run with what it read |

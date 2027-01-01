# Capabilities at a Glance

How to use each feature and where it stops. `doc/README.capabilities.md`
is the authority, one row per capability with the reading behind it;
this page is the operator's summary of it. The commands follow the
README and the scripts under `script/`; a row whose command neither runs
says so.

| Feature | State | How | Limit |
|---|---|---|---|
| Format a volume | supported | `newfs_hammer2 -L LABEL <device or image>` (hammer2-utils) | a filesystem across two volumes is one `newfs_hammer2 -L LABEL <dev1> <dev2>`; see the next row |
| Mount a PFS | supported | `mount -t hammer2 <device>@LABEL <dir>`; `-o ro` and `-o remount,rw` work as usual | one PFS mounts once, so use a bind mount for a second place; a source with no label asks for `DATA`, which `newfs_hammer2 -L` does not create; the module's own options are in `doc/README.capabilities.md`, "Mounting" |
| More than one volume | supported | the device list `/dev/a:/dev/b@LABEL` | read by `script/pfs-domains.sh` with `H2_PFS_VOLUMES=2`, with DragonFly mounting the same pair; adding a volume to a mounted filesystem has not been run |
| Snapshots | supported | `hammer2 -s <mnt> snapshot <mnt> <name>`; each is a PFS of its own, mounted by its label | space comes back only after the bulkfree scan, `hammer2 -s <mnt> bulkfree <mnt>`, runs twice (`script/bulkfree.sh`) |
| Deduplication | on by default | the write path asks before every data block is allocated | |
| Compression | supported | per directory, `hammer2 setcomp lz4 <dir>` (or `zlib`, `autozero`, `none`) | no mount option; LZ4 and ZLIB read and written both ways with DragonFly; `setcomp zlib` written here and read there is `script/f4-roundtrip.sh`'s; files already there are stored again by `script/hammer2-recompress.py` |
| Small cold reads | option | `mount -o pagesums` on the volume's first mount keeps a sum for each 4 KiB of the blocks written meanwhile | a cold read of one page then reads 4 KiB and not 64; writing big files takes 3 to 15 % longer. Read by `script/page-sums.sh` |
| Small saves | option | `mount -o savelog` on the volume's first mount; `nosavelog` takes it off again | an `fsync` of a file saved before is one write in place of a commit. While it is on, DragonFly and drivers before 1.0.194 refuse the volume. One device alone, no cluster. Read by `script/save-log.sh` |
| Small changes in large files | option | `mount -o smallblocks` on the volume's first mount; `nosmallblocks` stops it, and **the volume cannot be taken back** | a changed 4 KiB page is written alone, not its 64 KiB block. DragonFly and drivers before 1.0.194 refuse the volume for good. One device alone, no cluster. Read by `script/small-blocks.sh` |
| Local replication | limited | a second PFS created with the first's cluster id, `hammer2 -s <mnt> -t SLAVE -u <clid> pfs-create <name>`, both volumes mounted | the copy is in the slave's volume header at the next sync of a PFS mounted from its device, 30 s at most while one is; a pass cut off leaves a mixture that the next pass finishes; the copy does not mount without its master; a member of the lease takes no second local element (`EBUSY`) |
| Replication from another host | limited | the remote element of `doc/CLUSTER_PROTOCOL_DESIGN.md`, driven by the test harness (`test/h2service.c`, `script/cluster-wire.sh`), in the clear or over kernel TLS with a pre-shared key | no daemon is shipped; the copy mounts read-only and is read through the master's host |
| One writer among several hosts | limited, a development surface until 1.1.0 | up to eight masters under the lease (`doc/LEASE_PROTOCOL_DESIGN.md`): the one mounted read-write writes, the others are its replicas, and two remounts change them over | with two, either host lost stops reads and writes until it returns; with more, the writer works on while a majority of the masters is up, itself counted; a writer that lost its term is unmounted before it rejoins; two to five and eight have been run; `doc/STATUS_SNAPSHOT.md` has what each member answers |
| NFS export | supported | `exportfs` of a mounted PFS | read by `script/nfsd-export.sh` under both subtree modes |
| `fallocate` | supported | `fallocate(1)`, including punch and zero range | no collapse or insert range (`EOPNOTSUPP`); an allocated range reserves no space and reads back as a hole, since the format stores no zero block |
| `O_DIRECT` | not served | | P22 in `doc/README.roadmap.md` |
| Stored atime | build option | `make HAMMER2_ATIME=1` | by default the access time moves in memory alone and reads as the modification time after a remount, as DragonFly reports it |
| Grow a volume | supported | `hammer2 growfs <mnt>` | mounted, one device, to the size of its partition (`doc/README.capabilities.md`, "Growing a volume") |
| A full volume | supported | a twentieth is kept back from users and half of that from root; removes go on until a quarter of it is left; free space with a remove and two `bulkfree` passes | `doc/USER_GUIDE.md`, "A full volume" |
| Extended attributes, ACLs, `chattr` flags | not in the format | | a tree copied onto a volume loses them, and `setcap` fails |
| Reflink, `O_TMPFILE`, swap files, idmapped mounts, `fstrim`, quotas | not served | | the errors are in `doc/README.capabilities.md`, "What a program may ask" |

# Capabilities at a Glance

How to use each feature and where it stops. `doc/README.capabilities.md`
is the authority, one row per capability with the reading behind it;
this page is the operator's summary of it. The commands follow the
README and the scripts under `script/`; a row whose command neither runs
says so.

| Feature | State | How | Limit |
|---|---|---|---|
| Format a volume | supported | `newfs_hammer2 -L LABEL <device or image>` (hammer2-utils) | a filesystem across two volumes is one `newfs_hammer2 -L LABEL <dev1> <dev2>`; see the next row |
| Mount a PFS | supported | `mount -t hammer2 <device>@LABEL <dir>`; a mount naming no PFS asks for `DATA`, which `newfs_hammer2` creates only when given no `-L` | the module's own mount options are `emerg`, `cluster_fd=` and the link's TLS inputs `cluster_tls=psk`, `cluster_tls_role`, `cluster_tls_keyring`, `cluster_tls_key` and `cluster_tls_clid`, which binds a cluster id to the key before it, read only with `cluster_fd=`; `-o ro` and `-o remount,rw` work as usual |
| More than one volume | supported | the device list `/dev/a:/dev/b@LABEL` | read by `script/pfs-domains.sh` with `H2_PFS_VOLUMES=2`, with DragonFly mounting the same pair; adding a volume to a mounted filesystem has not been run |
| Snapshots | supported | `hammer2 -s <mnt> snapshot <mnt> <name>`; each is a PFS of its own, mounted by its label | space comes back only after the bulkfree scan, `hammer2 -s <mnt> bulkfree <mnt>`, runs twice (`script/bulkfree.sh`) |
| Deduplication | on by default | the write path asks before every data block is allocated | |
| Compression | supported | per directory, `hammer2 setcomp lz4 <dir>` (or `zlib`, `autozero`, `none`) | no mount option; LZ4 and ZLIB read and written both ways with DragonFly; `setcomp` is run here only by `test/hammer2-seek.c` and `test/hammer2-fiemap.c`, with `none` and `zlib:9` |
| Local replication | limited | a second PFS created with the first's cluster id, `hammer2 -s <mnt> -t SLAVE -u <clid> pfs-create <name>`, both volumes mounted | a master that changes while the slave is mounted reaches the slave's media at its unmount; a stop forced into the pass's second round once it has copied the files it marked leaves their snapshot state on the slave's media; a teardown that scrapped thousands of copied inodes in two runs of ten, the pass-end flush skipping them after a mounted PFS's sync took the flush transaction first, is fixed since 1.0.98, and a pass whose flush leaves a kept chain modified fails rather than verifying; a write of less than a block reaches every element as one block since 1.0.96; since 1.0.143 a PFS that is a lease member, its cluster carrying an enabled MASTER row, takes no second local element: the create is refused `EBUSY` and a device opened with one leaves it unattached with a kernel log line |
| Replication from another host | limited | the remote element of `doc/CLUSTER_PROTOCOL_DESIGN.md`, driven by the test harness (`test/h2service.c`, `script/cluster-wire.sh`) | the pass read over a plaintext link and, since 1.0.80, over kTLS with a pre-shared key; no shipped daemon; a PFS whose cluster has a remote master and no lease mounts read-only; with two masters under P8's lease (`doc/LEASE_PROTOCOL_DESIGN.md`) a member mounted read-write runs the election since 1.0.141 and writes alone as the term's holder, and a member mounted read-only is a replica whose pass copies the holder's writes to its own element since 1.0.145 and commits its own device when that pass verifies since 1.0.147; since 1.0.149 the holder's `fsync` returns once a replica holds its commit and answers `ETIMEDOUT` after `lease_ack_ms` (30 s) while the other master is down, since 1.0.150 waking the replica's pass rather than its poll, and `syncfs` does not wait yet; three masters are not built |
| NFS export | supported | `exportfs` of a mounted PFS | read by `script/nfsd-export.sh` under both subtree modes |
| `fallocate` | supported | `fallocate(1)`, including punch and zero range | no collapse or insert range (`EOPNOTSUPP`); an allocated range reserves no space and reads back as a hole, since the format stores no zero block |
| `O_DIRECT` | not served | | by decision, `doc/README.roadmap.md`, "Not on the roadmap" |
| Stored atime | build option | `make HAMMER2_ATIME=1` | the default reports mtime as atime, as DragonFly does |

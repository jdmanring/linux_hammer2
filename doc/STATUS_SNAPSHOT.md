# Status Snapshot

One page on where the port stands. `doc/README.status.md` is the
authority on what exists and what has been verified, and
`CHANGELOG.md`'s newest row names the version and the commit it pins;
where this page and either of them disagree, they are right and this
page is the defect.

## What is built

- **The core** is DragonFly's HAMMER2, carried from DragonFly, most of it
  through the FreeBSD port, and kept readable as DragonFly's. A line this
  port changed in a carried file is marked `/* Linux */`, and `XXX` where
  it is a compromise rather than a translation; `doc/README.status.md`'s
  `XXX` table counts the latter per file.
- **The shim** is two files, `hammer2_os.h` for the primitives (locks,
  allocation, print) and `hammer2_compat.h` for what looks like a
  DragonFly kernel facility, in the BSD ports' split.
- **The VFS half** is the port's own: the mount API (`->init_fs_context`,
  `->parse_param`, `->get_tree`, with `sget_fc()`), file operations,
  address-space operations, `fiemap`, `fsfreeze`,
  `SEEK_DATA`/`SEEK_HOLE`, `fallocate`, and NFS export
  (`hammer2_export.c`).
- **Clustering**: the local synchronization thread (`hammer2_synchro.c`),
  the message core (`kern_dmsg.c`), and a remote element over the wire
  (`hammer2_remote.c`) through which a slave on one host copies a master on
  another. Two MASTERs of one cluster id on two local volumes are read
  through DragonFly's quorum check: a block the masters disagree on fails
  its read, seek and map with EIO rather than reading as a hole or as one
  master's copy. A write that one of the two refuses for room and the other
  takes leaves such a block: each volume keeps the bytes it had, and the
  file reads again once it is written whole (`doc/USER_GUIDE.md`, "A full
  volume"). A read, seek or map that meets a change on one master and not
  yet the next waits for it under the inode's order and answers (1.0.94). A
  lookup by name that meets one reruns under the target's order (1.0.95). An
  unlink holds its target's order across its collect, so a chain sync
  between its elements cannot leave the inode linked with no name.

## How it is verified

The gates are `script/test-*.sh`, listed with what each proves in
`doc/README.testing.md`, and the fleet scripts there that need guest
VMs. Every write operation, from a byte written to a directory renamed,
has been read back by DragonFly and the other way round
(`script/f4-roundtrip.sh`); the cluster's writes have not.
`doc/history/verification-record.md` holds the readings. Since 1.0.169
the module builds on Linux 7.4 or newer and every reading is taken on
7.4 kernels; 1.0.168 is the last version that builds on 7.3.

## Known and not fixed

No open fault is known that damages a volume or gives a program wrong data. These
are open at 1.0.194:

- **About 240 error paths have never run in a test.** Each handles a request to the
  disk or an allocation that fails at one place in the driver, and a fault may
  hide in one.
- **`lost child` lines in the kernel log.** Harmless: a save followed a block that
  another program moved. The words sound worse than they are.
- **Some operations are slower than on other file systems**, a `sync` after many
  small changes most of all ([PERFORMANCE.md](PERFORMANCE.md)).

The two sections after this one have the limits, which are by design or wait for a
step of the roadmap. The last section has the faults that are fixed.

## Limits on one machine

- **A device that fails a write**: the volume commits nothing after the
  failed write, tells its writers `EIO`, and mounts again from its last
  commit, so what was written after that commit is lost
  (`doc/SECURITY_MODEL.md`).

  **Older versions.** Before 1.0.116 the sync after one failed writeback
  committed a volume header naming the blocks the device never took, and the
  volume did not mount again; no run here has tried to recover a volume an
  older module left that way. A failed cache flush puts the device in error
  the same way since 1.0.137, and one ahead of the volume header holds the
  header back, where upstream writes it. Since 1.0.171 a synchronization
  pass refuses a source whose device did not commit, and a lease holder's
  term ends with its device; before it a replica could copy and commit what
  its holder's media never held.
- **A metadata block that is damaged or does not read** stops the volume the
  same way since 1.0.193, once a change that waits to be saved goes into it.
  What was written since the last commit is lost, other files' too. A block
  that is only read stops nothing.
- **`O_DIRECT`**: not served yet (P22, `doc/README.roadmap.md`).
- **Growing a volume**: one device only; a filesystem over several is
  refused, `EOPNOTSUPP` (`doc/README.capabilities.md`, "Growing a volume").
- **Extended attributes, ACLs**: the format defines no place for them,
  and file capabilities go with them (P23, `doc/README.roadmap.md`). `script/capabilities.sh` reads what each
  call answers.
- **File flags**: DragonFly's `chflags` sets them in the inode, and this
  port keeps them without acting on them, so a file marked immutable
  there can be written and removed here.
- **Swap files**: not supported; the port has no `->swap_activate`.
- **More than one volume in one filesystem**: a filesystem formatted
  across two images mounts here by the device pair (`/dev/a:/dev/b@LABEL`)
  and DragonFly checks it (`script/pfs-domains.sh` with
  `H2_PFS_VOLUMES=2`); adding a volume to a mounted filesystem has not
  been run on either side.
- **Media**: every write so far has been to a scratch image on a guest;
  nothing is packaged.
- **Who has run it, and on what**: every reading is this project's own, on
  virtual machines of one host. A power cut there is a virtual machine
  killed or a device-mapper target dropping writes. No run has cut power
  to a physical disk or controller, and nobody outside the project has
  repeated a reading; `doc/REPRODUCIBILITY.md` says how to.

## A cluster across machines

- **Cluster link**: a PSK handshake can be asked for at the intake.

  On one guest, a link between two volumes over TCP loopback completes it
  with `tlshd` and runs over kTLS, and a wrong or unadmitted key is refused,
  read on both guest kernels. Between two guests, `test/h2service.c`'s dial
  asks for it too, and `cluster-wire.sh H2_WIRE_TLS=1` runs the default
  shape through a relay that copies bytes, with no frame in the clear, read
  on both `-tls` builds at 1.0.80, as was the synchronization pass over that
  link. A TLS record that is not data is read by its type: a session ticket
  is dropped and the link serves on, and a KeyUpdate or an alert ends the
  link with a named line, read against a GnuTLS peer on both guest kernels.

  **What is served.** The serving side serves a mounted PFS only while the
  device holds an enabled `copyinfo` row for its cluster id, and an unmounted
  one only as a snapshot the same link took. A peer's snapshot is named by the
  server, one per source per link, and a stale one is deleted only if it is
  itself a snapshot. Neither command, nor any lease command, writes a device
  any mount of which is frozen. The three lease commands write a term into the
  cluster's rows, served only over a link that bound the cluster by its key to
  a MASTER span with an enabled MASTER row.

  **Keys.** A TLS key is bound to cluster ids at the intake, and the link
  refuses spans, registrations and requests outside that set.

  **A key that is revoked.** A revoked key is refused at its next handshake,
  but a link already up stays up until the volume is unmounted; removing or
  disabling the cluster's row stops that cluster's service on every link at
  the next request, at the cost of every peer of that cluster. An intake
  that fails leaves the old link and its binding running.

  **Without TLS.** On a plaintext link the kernel verifies no peer identity,
  so whoever the userland service connects is admitted to every cluster the
  device has a row for and is sent every configured peer row as `VOLCONF`,
  dial paths included; the test harness's `h2service` chooses peers by a
  marker file.

  Each request a peer sends holds the host's global mount lock until it is
  answered. Run a plaintext cluster only on a network you control
  (`doc/SECURITY_MODEL.md` has the rest).

  **Not built:** x509 certificates, a per-connection verifier
  against a frame replayed onto another connection, and a rekey, so a
  KeyUpdate ends a TLS link. A peer that never closes the requests a client
  gave up on loses its link past 4,096 of them.

  A remote element's slot gets no synchronization thread since 1.0.121;
  before it, a local MASTER joining a cluster with a registered remote
  master started one there. P7 is closed at 1.0.84, its closure mapping the
  pass's reading over TLS and the five criteria to their runs.
- **Writes through a cluster with a remote master**: refused without a
  lease, where such a PFS mounts read-only.

  **Who may write.** A member of P8's lease mounted read-write runs the
  election since 1.0.141 and, elected, detaches every remote element before
  it writes, so it writes alone as the term's holder; a refused election
  fails the mount with `EROFS` or `ENOTCONN`.

  **A replica.** A member mounted read-only is a replica since 1.0.142: its
  reads reach the holder's element alone and answer `ENOTCONN` with no
  holder reachable, and its device opens read-write for its own term and
  pass while the mount stays read-only. Since 1.0.143 a member admits no
  second local element: a device opened with another element of its cluster
  leaves that element unattached with a kernel log line, `pfs-create` of its
  cluster id answers `EBUSY`, and a member already holding two local masters
  is refused the election `EBUSY`, so its read-write mount fails. Since
  1.0.144 each member's own slot runs its sync thread, the holder's skipping
  every pass. Since 1.0.145 a replica's snapshot pass takes the holder's
  element as its source and copies the holder's writes to its own element;
  with the link down it finds no source and copies nothing. Since 1.0.146 a
  replica runs no live pass, its idle stamp and `sync_snapshot=0` included,
  since its source writes throughout the holder's term.

  **The acknowledgment.** Since 1.0.147 a replica commits its own device
  when its pass verifies, so the copy reaches its volume header without
  waiting for a later sync. Since 1.0.149 it then acknowledges the cut to
  the holder, and the holder's `fsync` returns only once a replica holds its
  commit: with two masters, an `fsync` on the holder answers `ETIMEDOUT`
  after `lease_ack_ms` (30 s) when no pass on the other master has verified
  it by then, its write on the holder's device alone. Since 1.0.164 that is
  the answer only while the other master still renews the term; with that
  master down or unreachable the term ends first, as below. Since 1.0.150
  the holder's `fsync` wakes the replica's pass rather than waiting for its
  5 s poll (76 and 137 ms on the debug build, against 1.7 to 4.9 s before).
  Since 1.0.153 `syncfs` on the holder waits for the same round, and so does
  `sync(2)`'s second call; an unmount and a freeze do not, nor do the
  module's own syncs.

  **A full replica.** Since 1.0.154 the holder refuses a write `ENOSPC` once
  the replica's device, as its last acknowledgment reported it, has no room
  for it, and judges by its own space while the link is down; `df` on the
  holder still shows its own device. A write near the reserve commits
  without waiting for the replica, so `ETIMEDOUT` comes only from a call
  that asks for durability (`fsync`, `fdatasync`, `msync`, `syncfs`, an
  `O_SYNC` or `O_DSYNC` write), and an unmount no longer faults when a PFS's
  last sync on that device failed for want of space.

  **The renewal and the bound.** Since 1.0.155 a replica renews the holder's
  term on its own ping every quarter of `remote_timeout_ms`, and the holder
  answers with its term and notes when each renewal arrived. Since 1.0.156
  the holder refuses every renewal once `remote_timeout_ms` (10 s) has
  passed since the newest, the term's grant counting as the first. Since
  1.0.157 a member that renewed or granted a term grants no later term for a
  little over that bound (10.012 s by default), nor for that long after its
  device is opened on media that name a term.

  **Handing the term over.** A holder that unmounts or remounts read-only
  and mounts read-write again at once therefore waits about 10 s in the
  mount before it is elected, and gets `EAGAIN` if a member still refuses
  after the wait.

  **Skipping what has not changed.** Since 1.0.161 a replica's pruned
  verification, one that compared only the subtrees changed since its last
  verified one, is credited and acknowledged as an unpruned one is, and
  since 1.0.163 a replica prunes whatever `sync_prune` reads; the first
  verified pass of each term runs unpruned. On the debug build the holder's
  `fsync` acknowledged by a pruned pass returned in 93 and 94 ms.

  **A holder past its bound.** Since 1.0.164 a holder past its bound refuses
  every read and write of the PFS with `EIO`, its `syncfs` too, and a
  remount to read-only with `EROFS`, until the unmount; `stat` still
  answers. The bound is `remote_timeout_ms` after the newest renewal, and a
  replica renews every quarter of it, so the other master down, or the link
  cut, ends the holder's term between three quarters of `remote_timeout_ms`
  and all of it later: an `fsync` waiting then wakes to `EIO`, and the PFS
  reads and writes nothing until it is unmounted.

  **How many members.** With two masters neither takes a term without the
  other's grant, so a lost host stops writes until it returns. Since 1.0.175
  the lease counts majorities of up to eight masters: with three, one of
  them cut off or silent stops neither the term's renewal nor an `fsync`, a
  member that a majority would refuse is refused before any term moves, and
  a replica copies only from a member that says it holds the term. Two to
  five and eight masters are what the runs read, with as many hosts powered
  off at once as a majority can lose; six and seven are read in a model
  alone.

  **A change of the writer.** Since 1.0.165 a replica elected by its remount
  first rolls its element back to the cut it last verified at, undoing what
  a pass it did not finish copied. The remount fails `EBUSY` when that
  rollback does not verify inside 60 s. A replica's verified pass from
  another host raises its inode allocator past the inodes it copied, so the
  promoted holder's first create takes a number no copied inode holds.

  Since 1.0.166 a former holder mounted or remounted read-only is a replica
  of the new holder, and registers with it again. An element whose record
  still says it held a term runs no pass until the new holder's record has
  answered. Its first pass then replaces whatever it wrote past the new
  holder's cut with the new holder's tree.

  **A save that changed nothing.** Since 1.0.168 an `fsync` whose commit
  changed nothing past a ticket still being acknowledged returns when that
  ticket's credit lands, where before it slept to `lease_ack_ms` and
  answered `ETIMEDOUT`. Since 1.0.172 a change of the PFS root's own mode,
  owner or times waits for the replica as any other does, and a `syncfs`
  with nothing to write is answered for a tree the holder's 30 s sync
  committed.

  **A clean handover.** Since 1.0.173 a clean remount read-only hands the
  term over at once where the replica's last credited pass holds the
  holder's tree, and the other member is refused `EROFS` where it does not.

  **Three members and more.** Since 1.0.174 a device holds one connection
  for each other member, seven at most, named by the key its link proved.
  Since 1.0.182 a member asks again for the names, attributes and pages it
  keeps in memory whenever a pass or a term has changed the tree. Before, a
  term handed over and back could leave the holder writing at an old length
  over the other's bytes. A file handle names a file and not only its
  number.

  **Known limits.** A file that takes longer to copy than one request may
  take is copied in pieces, and a snapshot that came too late answers the
  next request; before, either left every `fsync` on the holder at
  `ETIMEDOUT`. A replica's `stat` of a directory the holder is writing in no
  longer answers `EIO`.

  Since 1.0.191 a member raises its term to one short of a term it only read
  of and nobody has won, where before a question of the candidate's own that
  overtook its request made the other member refuse it, and the remount
  failed with `EROFS`.

## Faults of earlier versions, all fixed

- **A PFS root edited during a sync, on media written before the fix**:
  upstream's sync, carried until this fix, wrote the root's new entries
  ahead of the inodes an edit during the sync paired with them. A snapshot
  taken at that sync, or from the code a crash after it, kept a name that
  does not open, a replaced directory named by nothing with the files it
  held, or a link count its names disagree with. DragonFly does the same on
  its own media.

  The port's sync now holds the root's flush until those inodes are written,
  and `script/sync-root-entry.sh` checks it against upstream's flush as the
  control; the verification record has the readings ("A sync wrote the PFS
  root's entries ahead of their inodes"). A snapshot taken while a program
  `fsync`ed the root directory reached the same name by a second route, the
  `fsync`'s flush moving the blockset the snapshot copies; the port moves it
  only on the sync's final flush now ("A root fsync moved the slot a
  snapshot copies"). Up to 1.0.181 a restarted sync could also commit a
  directory's move without the earlier move it depended on, and a crash
  before the next sync then left the tree where no path reaches it.

  What earlier syncs, or DragonFly, already wrote stays on the media:
  neither tree's `fsck_hammer2` reports it, and `script/h2-dangling.py`
  reads it from an unmounted image.
- **Files the driver itself could damage, up to 1.0.181**, each fixed in
  1.0.182 and each read by a test that fails without the fix.
  - Where the free map was older than the files, the first writable mount
    marked the wrong blocks as in use for half of each 512 KiB, so later
    writes could land on old files. DragonFly does the same, by a run, and the
    three ports by their source. The tests make that state by hand; no power
    cut on record left it. A volume whose log shows such a mount wants one
    `hammer2 bulkfree` (`doc/USER_GUIDE.md`, "After a crash
    under a version before 1.0.182").
  - A recovery that failed, or was due at the mount of a second filesystem of
    the volume, was passed over.
  - A file of up to 512 bytes grown by `truncate` or `fallocate` beside other
    work could read back as zeros. One grown by a write lost its first bytes
    when the volume refused the block they were moving to, and a symbolic link
    longer than 512 bytes made on such a volume kept its name and lost its
    target. Neither was told to the program.
  - A PFS or a snapshot whose delete was refused for room left the list and
    stayed on the media, holding its blocks, until the next mount, and a
    second `pfs-delete` answered that there was none. A synchronization pass
    whose own snapshot met that took a second of the name beside it.
  - A file with check codes turned off could share a block with another file
    and then be rewritten in place, over both. In emergency mode a rewrite
    with bytes another file held was not written, and a rewrite of a file that
    shared its blocks went over the other file's.
  - Near a full volume, writes into files that had just been read, and stores
    through mappings, were accepted beyond what the volume could hold, and the
    commit that ran out of room kept none of them; `sync` and `fsync` answered
    `ENOSPC`. Every earlier version has this.
  - On a volume with no space to give, a refused `rename` could leave a file
    with no name, or its directory with the name twice, and a refused `link`
    raised the file's count.
  - On a volume of several disks the caches of all but the first were not
    flushed at a commit.
- **Since then**, each with a test that fails without the fix:
  - Up to 1.0.182 `stat(2)` answered 0 blocks for a file not yet committed,
    and for good for one of up to 512 bytes, which `tar --sparse` archives as
    zeros. A file removed while a program held it open kept its space after a
    power cut; a bulkfree gives it back since 1.0.183.
  - Up to 1.0.183 a cluster whose master was deleted and made anew could stop
    its copy's device, and later writes to the cluster failed with `EIO`.
  - Up to 1.0.185 a slave could keep blocks of a lost master beside a new one
    made on another disk, and read as verified. A slave remembers its master
    since 1.0.186; one that an older version has mounted beside the new
    master is made again by hand (`doc/USER_GUIDE.md`).
  - Up to 1.0.186 a volume that had stopped at a failed write could list a
    directory as empty with no error; the files were there after a new mount.

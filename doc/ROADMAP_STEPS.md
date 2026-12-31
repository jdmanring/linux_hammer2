# What each step after 1.1 holds

The scope of every open step of the [roadmap](README.roadmap.md), so that
nothing asked for is lost before the step has a design note. None of this is
built unless a line says so. When a step starts, its own note takes over: it
sets the criteria, and it may move a line to another step.

## The steps

- **P9, replay and return.** The short transaction log Dillon set apart as its
  own task, kept by the writer until a majority has flushed. A master that
  fell out returns by passes beside live writes and one final pass with writes
  held. A log that cannot be replayed is refused by name.
- **P10, copies on one host.** The `ncopies` the inode already carries, by
  directory and by file, for data and for metadata. Two copies of the metadata
  on a single disk are its first piece: a mirror helps who has two disks, and
  a laptop has one, where Btrfs keeps two by default. A read that fails its
  check takes another copy and writes the bad one again from it, and a device
  that fails its writes goes offline alone. A volume short of a copy says so,
  and refuses by name what it can no longer promise. Fewer copies at the write
  and the rest made behind it, as the 2015 design allows. The design note
  chooses between that design's copy ids and the 2018 design's devices that
  each reach everything from their own root.
- **P11, scrub and repair.** Every block and every copy read and checked at a
  rate the operator sets, paused and resumed, after a restart too, a damaged
  block named by its files. Repair writes only from a copy that checks, is one
  transaction, and is reported with what it replaced. The structure is checked
  with it while mounted: every reference reaches a block that is allocated,
  and none is lost.
- **P12, devices.** Add, remove, replace, evacuate and shrink while mounted; a
  spare taken into use; data spread over a new device; the mover of blocks;
  small blocks repacked. A volume that another host has mounted is refused. A
  lost device's contents rebuilt from the others.
- **P13, quotas and reservations.** By directory tree, PFS, user, group and
  project, for bytes and for inodes, with hard and soft limits and a grace
  time, and space promised to a PFS. Metadata counted, and compressed data
  both ways. The note decides first who pays for a block that snapshots or
  deduplication share, and what `df` then says.
- **P14, encryption.** As Dillon drew it: by file or tree, the keys with the
  client, so that a server or a replica stores what it cannot read; names and
  sizes hidden; compressed first and checked after. Then what he left open:
  changing and revoking a key, keys held by a TPM, erasing by destroying a
  key, a stream or a replica that stays encrypted, authenticity as something
  apart from a check code, and where its nonce and tag live beside a block
  reference of 128 bytes, and what deduplication or a discard may reveal.
  A snapshot nobody writes to can be shown to be genuine without a key of its
  own: with `sha192` below the PFS root, the block table in the root's inode
  vouches for every block under it, so a mount given a signed hash of that
  inode can refuse any other. It changes no format. `newfs_hammer2` would need
  the option, the mount a value to compare and a rule to refuse a block of
  another check, and a cryptographer has to say what a SHA-256 folded to 192
  bits is worth. A cold read of a large file then takes several times the
  processor's work, so it is a choice for such a snapshot and no default.
  `fscrypt` is weighed against it in the note.
- **P15, the fsync shortcut.** Dillon's, through spare space in the volume
  header. It is built only if P30 shows the need and no promise of `fsync` is
  weakened.
- **P16, streams and restore.** Full and incremental, resumed after a cut,
  checked end to end, each increment made without the sender keeping the
  snapshot before it, in a format another machine can keep, verify without
  restoring it, and restore. A replica or a snapshot mounted by itself with
  the master gone, and turned into a filesystem of its own, by one member or
  by a majority together. A list of the copies kept, and for each how much a
  restore would lose and how long it would take. A replica is never called a
  backup.
- **P17, seeing it.** Errors by device and block, a device's own health report,
  scrub, repair and rebuild progress. Operations and bytes a second, what the
  caches answer, space by kind, what compression and deduplication save, bytes
  written for each byte asked, latency spread. The holder, the term, each
  member's lag and last acknowledged change, who votes, and what failed and
  recovered when. The error counts are read without privilege, a file for each
  device, so that a disk check needs no root. Machine-readable, an event for
  each fault, and no assumption about the init system. A report file to attach
  to a bug, with no name, key or content of the user's in it.
- **P18, codes and failure domains.** Erasure coding, and placement that knows
  a controller, an enclosure, a host, a rack and a site. Scrub, repair and
  rebuild from parity come with it.
- **P19, the model.** The commit, the pass, a changing member set, revoked
  reads and more than one writer, explored to a bound and beside the cells:
  clocks that drift and jump, hosts suspended, frames late, repeated and out
  of order, elections at once, devices failing in a commit. A holder of three
  needs one other member and a holder of four or five needs two, so a cluster
  of three cannot show that the count is right: every size up to eight is
  modelled, and four, five and eight run on guests with the same splits and
  losses.
- **P20, shown.** Six workloads (a small machine, a desktop, builds and a Nix
  store, one large server, a cluster, a very large volume), each with its
  speed, middle and worst latencies, memory, processor time, space used,
  recovery time and what a failure loses. How each grows with the volume, the
  number of files and the number of hosts, how long a failure keeps the
  service away, and how many steps an operator takes to find a fault and undo
  it. All against others given the same redundancy and the same promise of
  durability. On several hosts the comparison is with what people run today, a sent
  stream and a failover script among them: steady writes with `fsync`, a lost
  writer, a network cut two against one, a member's return, and what is there
  afterwards. The time an `fsync` and a takeover may take is published from
  those runs, and a release that exceeds it does not ship.
- **P21, space.** `bulkfree` started by need, in the background and stoppable
  (`HAMMER2IOC_BULKFREE_ASYNC`), in bounded memory. It finds free space by a
  scan of every snapshot, since nothing counts references, so the note says
  first how a scan can read only what changed since the last. Discard of what
  it frees. Growth over several devices. A reserve that always leaves room for
  a remove, for root as well. Emergency mode replaced by something that never
  writes over a block a snapshot holds, which finishes a design Dillon called
  incomplete. A fault in one volume that stops no other, and an allocation
  that failed leaves the counts right.
- **P22, Linux's interfaces.** Birth time, the file flags DragonFly sets,
  `FICLONE`, `FIDEDUPERANGE` and a `copy_file_range()` that shares,
  `O_TMPFILE`, `RENAME_EXCHANGE`, `RENAME_WHITEOUT`, idmapped mounts, the
  label and shutdown ioctls, `fallocate()` that inserts and collapses a range
  and says plainly what it reserves, and a file handle that a reformatted
  volume refuses. The two rename flags come first: overlayfs moves a file of
  an image and removes a directory of one with them (`fs/overlayfs/dir.c`), so
  a container whose writable layer is on this filesystem cannot install a
  package without them. `O_DIRECT` opened and served through the cache without
  staying in it, the kernel's own `RWF_DONTCACHE`, so that a virtual machine
  or a database that insists on it runs and no block is held twice. The
  refusal of today was a decision, and is taken back because it turns those
  programs away.
- **P23, attributes.** `user.*`, `trusted.*` and `security.*`, POSIX ACLs,
  file capabilities, SELinux labels, project ids, inode generations, and names
  that ignore case, by directory. Where each lives beside a 1 KiB inode is the
  note's first answer. A candidate for the small ones is the inode's name
  area: an ordinary inode's name is in its directory entry, the area holds 18
  bytes made from the inode number, and the write-back of an inode copies its
  metadata alone, here and on DragonFly. That is a reading, so the first act is
  a pattern in the other 238 bytes and DragonFly's own changes of mode, owner,
  size and name over it. A PFS root keeps its label there, so the attributes
  of `/` need the second place. A capability kept there must be ignored once another
  system has written the file. An access list DragonFly does not see leaves
  the group with the list's mask, which the guide then has to say. The note says how a volume names what it carries, when
  an older reader may read it, when it must refuse, and how one goes back. A
  volume that DragonFly reads today it goes on reading: a form an older reader
  would have to refuse is never a default, and is put to the maintainer by
  name first.
- **P24, snapshots.** Held against deletion, read-only by choice, several PFS
  at one moment, a PFS put back in place, kept and dropped by age with the
  `AUTOSNAP` type the format reserves. A moment for an application to be
  consistent, an older volume header mounted to fetch what was there, and a
  whole volume held at a moment, every PFS of it, and put back.
- **P25, less space.** zstd with levels, compression and check codes by mount,
  tree and file, data that does not compress recognized early, compression
  again in the background. The batch deduper, in bounded memory; deduplication
  kept inside a tree when asked, every match compared byte by byte; and
  Dillon's unverified form, by tree, for data that can be fetched again.
- **P26, a cluster to install.** A supported daemon with its keys and
  addresses in `/etc/hammer2`, mutual identity by default, a member added,
  removed or returned by one command, the state of all from one query. The
  member set in the term, changed by a majority of the old set and of the new.
  Takeover with no operator where a majority allows it. A member that votes
  and holds no files. A key changed without an outage. What `fsync` promises
  chosen by name, for `write`, `fdatasync` and `syncfs` too: this host's disk,
  one other host, a majority, or this host now and the others after. A cut-off
  member serves reads if it was told to, says how old they are, and a cluster
  that has lost its majority goes on only by an operator's word. None of it is
  lowered in silence. The rate of a pass bounded, and the network delay past
  which a cluster is refused. The daemon carries links and reports: it grants
  nothing, and a cluster outlives its restart. A member restored from an old
  image refused.
- **P27, machines.** arm64 with 16 and 64 KiB pages, RISC-V, a big-endian
  reader or its refusal, a volume on `dm-crypt`, which two pages here advise
  and no run has read. Disks of 4 KiB sectors and those that only say 512, thin
  devices, a device reached by several paths, suspend, and two physical hosts
  for the clock the lease rests on. Power pulled from real machines, with disks
  whose write cache is known, and written beside it what that shows of the disk
  and what of this driver.
- **P28, databases and machines.** `NOWAIT` and io_uring paths that do not
  block, swap files, fs-verity, and Dillon's files written in place for those
  who give up snapshots of them. A read that goes past the cache is measured
  before it is built: P30's bench on a fast device, a database and a virtual
  machine, against P22's uncached reads, and it is built only if it is a
  quarter faster or saves a quarter of the processor time on one of them. A
  write past the cache is not built. The block must be copied before its check
  code is taken, since the program may change it meanwhile; Btrfs copies there
  for the same reason (`btrfs_dio_write()`, `IOMAP_DIO_BOUNCE`, Linux 7.4).
- **P29, placement.** Metadata and small blocks on a fast device, a read cache
  that can be lost, data moved by age, wear and policy, zoned devices.
- **P30, speed.** ext4, XFS, Btrfs, OpenZFS and bcachefs, each as its manual
  advises: large and small files, in order and at random, creates and removes,
  a snapshot made and dropped among thousands, `fsync`, a scrub beside work, a
  fast device with every processor writing. The first rounds are 1.1's (the
  roadmap's "The order from here"); this step sets the driver beside other file systems, and its
  readings are from then on what a later version is held to. The costs known
  at 1.0.189, in the processor's work against ext4's, are a cold read of a big
  file, four times, whose every block is checked here; a `sync` after many
  small changes, six times; a cold read of 4 KiB, under twice; and a small
  `fsync`, twice, with 131 KiB sent for ext4's 8. An `fsync` on a lease takes
  ten times one without. Creates did not go faster with more writers at
  1.0.182, which has not been timed since. Mount time after a clean unmount, a scan
  with ten thousand snapshots, and the memory it all takes are read there too.
- **P31, a release.** Packages for two distributions, modules signed for Secure
  Boot, an installer, an initramfs and a rescue system. A distribution living
  on a HAMMER2 root through upgrades and rollbacks, and what an upgrade and a
  downgrade may do to a volume. A library and a command line held stable. A
  boot loader that reads a volume or the page that says where `/boot` goes
  instead. A table of what runs on which, and the capability table as a file a
  program can read. The kernel's own fuzzer (syzkaller) run over the driver
  beside this tree's. The longterm kernels last of all, once development is
  complete. A private way to report a security fault, a branch for its fix and
  a notice when it is out. Steps for installing, recovering and retiring a
  volume that holds someone's only copy. Users who run it and a place their
  faults go, a second person who can review and release.
- **P32, coherent reads.** Every host reads what the writer last wrote, from
  its own cache, until the masters take that right back. A stale read only
  where it is asked for. What a disconnected host loses, and when.
- **P33, many writers.** A client hands a change to any master; the masters
  commit it among themselves in two phases, keep order where two changes meet,
  and answer in the four ways Dillon lists, from asynchronous to flushed.
  Different files, trees, names and byte ranges from different hosts at once,
  each under a right of its own size, and nothing asked of another host for
  work no other host is near. A lock a program takes on a file holds on every
  host. The one-writer lease stays, and stays right, for those who want it.
- **P34, the whole graph.** `CACHE`, `DUMMY`, `SOFT_SLAVE` and `SOFT_MASTER`:
  a disk that only caches a cluster, a host that works on while cut off and is
  reconciled after. The proxy for a host with fewer rights, and an
  administrator who can take cache state back from it. Groups coherent inside
  and synchronized between. A HAMMER2 device served to another host whole.
- **P35, the workers.** Upstream's pool for each element: compression, checks
  and device writes off the calling program, and a device or host that stops
  answering waited for by nobody who does not need it.
- **P36, rescue.** Offline repair of a structure, orphans and lost names
  found, a volume read by scanning its blocks when no root is left, for which
  Dillon wanted a mark and a parent in every inode, and an interrupted repair
  that can be run again. It says what it would change before it changes
  anything, and its exit status tells repaired, repaired with a loss, and not
  repaired apart.

## What only HAMMER2 does, and what finishes it

These are the reasons to choose it, so each is finished before it is called
done.

| what | where it stands | what finishes it |
|---|---|---|
| A snapshot at no cost, writable, a filesystem like any other | works; read by many runs | P24, and P30's reading with ten thousand of them |
| Nothing to replay after a crash | works; every flush leaves a whole filesystem | P15 without losing it, P21's scan cost, P36's older headers |
| No reference counts, so a tree of any size is removed at once | works, and the space returns only when somebody runs `bulkfree` twice | P21; P12's mover |
| Deduplication on for everyone, with no table | works among recent blocks | P25's batch pass, P17's figure of what it saves |
| Many roots on one disk, local and clustered together | works; two leased roots with writers on different hosts since 1.0.182, `cluster-three.sh H2_THREE=two` | P13's space for each |
| An `fsync` that a majority of ordinary hosts hold | works on two and three masters, taken over by hand | P26, then P32 and P33 |
| Replication by meaning and not by block, so members may differ in layout | works between single devices | P10 and P12 under a member, P16 |
| Little memory, because the kernel's own cache does the work | works at 2 GiB | P30's reading beside OpenZFS and Btrfs |
| One format, read by DragonFly, the BSD ports and Linux | works both ways | P23's note, held to by every extension |

## What the comparison asks of the lease

The lease is the part of this driver none of the others on one host has, and the
cluster filesystems have what it lacks.

- **A clock protects its readers.** GFS2 waits for a lost node to
  be fenced, CephFS's object store refuses an evicted client's write, and
  OCFS2 resets the node by a timer. Here each member writes its own disk,
  so a lost holder's late write reaches nobody else's, and is never
  acknowledged once a majority has a later term. The clock ends the lost
  holder's own reads before that (`LEASE_PROTOCOL_DESIGN.md`, section 8).
  P27 puts that clock on two machines before P26 claims a takeover time.
- **Taking over is by hand.** It is the largest gap a user of three hosts
  meets, and P26 is for it.
- **Membership is counted, not named.** The operator's written order keeps
  the members' rows alike. P26 replaces it with a member set in the term.
- **One writer holds a whole PFS** where the others lock by inode or byte
  range. Dillon's design has every host writing under a coherent cache, and
  P32 and P33 build it, each from a written consistency model and P19's.
  The lease is their ground: no safety rule of it is relaxed for a
  benchmark, and it stays for those who want one writer.
- **The failure matrix does not end with 1.1.** A release that touches the
  lease reruns the cells of two and three masters, each with its control.
  Two of those controls may never be dropped: an election that does not
  compare what each member holds (`three-lost-nolevel`), and a replica that
  does not ask its source's term (`three-handover-nohterm`).

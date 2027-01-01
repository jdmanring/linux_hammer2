# Security Model

What the port protects, what it assumes, and where the cluster link
stands. The cluster's security design, item by item, is the security table of `doc/CLUSTER_PROTOCOL_DESIGN.md`;
this page summarizes the parts an operator meets today.

## Integrity on the media

- Every block reference carries a check method, XXH64 by default, on data
  blocks and on every blockref, inode and indirect block, verified on
  read. `hammer2 setcheck` chooses another (`crc32`, `sha192`) or none
  at all, and no script here runs it. One byte changed in a data block
  is refused naming the check, and a volume header failing its CRC is not mounted
  (`doc/README.capabilities.md`, DataChecksum and MetadataChecksum).
- Writes are copy-on-write: a modified block is written to a new
  location and committed by the volume header, so a crash leaves the
  last committed tree. Space is reused only after the bulkfree scan.
- Scrubbing is offline only, `fsck_hammer2` over an unmounted volume.
- Built with `HAMMER2_INVARIANTS=1`, the carried core's assertions run;
  without it they are compiled out, and the port's own code fails an
  operation with an errno rather than asserting.

## What the device must do

The volume flush issues a device cache flush before it writes the volume
header (`hammer2_flush.c`, the `VOLUMESYNC` arm), the order DragonFly
uses, and a second one after it, which DragonFly does not, so the header
is on stable media when the commit returns. On a volume of several disks
the first of the two goes to every disk, since the header names blocks on
all of them; DragonFly and up to 1.0.181 this port asked the first disk
alone, and a power cut could take blocks of a committed file from the
others. A device or virtual disk
that acknowledges a cache flush without making the data durable can lose
the last committed transaction on power loss, as with any filesystem that
commits through a header. A cache flush that fails puts the device in
error as a failed write does: the media stays at its last commit,
writes on the device are refused with `EIO`, the next sync of each PFS
answers `EIO` and turns its mount read-only, and no header is written
over a failed flush, where DragonFly writes it and returns the error.

A lease cluster asks one thing more. A member's vote rests on its device
remembering what it granted and what it acknowledged, so one that loses a
flushed write, or is put back from an older image, votes on what it has
forgotten and can elect a member that lacks an acknowledged write. An image
taken while the member was the writer is worse: the member can be elected
on it, and the others copy its older files over the newer ones. Take
such a member out and add it as a new one.

`fsync` commits: after flushing the file's data and the inode's chains it
runs the PFS sync `syncfs(2)` runs, over the file and what was changed
together with it, through the volume header and both cache flushes, so a
file `fsync` returned on survives a power cut. Other files' changes are not
part of that promise: a file that grew keeps what it grew by when its new size
goes with the commit, and what was rewritten in it may still be in memory.
DragonFly's `fsync` stops at the inode and leaves the commit to the next
sync, up to thirty seconds later, and so do the three BSD ports; the
port differs because Linux defines `fsync` as durable on return
(`doc/README.porting.md`, "fsync commits the PFS"). A write that no
`fsync` or `sync` covered is committed by the syncer, which runs every thirty
seconds, or at once when dirty chains or dirty inodes pass half their limit,
and is lost if the power fails before that sync completes.

A device that fails a write stops its volume. The kernel's buffer cache does
not write a buffer again once its write has failed, so after one the port
commits nothing more to that device, neither a block nor a volume header.

**What a program sees.** A write or an `fsync` on any PFS of that volume
answers `EIO` from then on, a `syncfs` reports the failure once to each open
descriptor, and the mount is read-only. The media stays at the last commit
before the failure, and after an unmount the volume mounts from it and takes
writes again. Until then a read that needs a block the device never took
answers `EIO` since 1.0.187; before, a directory changed since that commit
could list as empty with no error, and a name in it answer `ENOENT`.

**What this does not cover.** A file whose check codes are turned off has
nothing to tell such a block by once it was flushed, and reads what the
media holds. A lease holder's term ends with its device since 1.0.171, so
its reads answer `EIO` too, and no volume in error is copied by a
synchronization pass.

**Older versions.** Before 1.0.116 the sync after a failed writeback wrote a
volume header naming the blocks that were lost, and the volume did not mount
again.

**A block that cannot be read.** Since 1.0.193 a volume stops at its last
commit too when a metadata block that a waiting change goes into cannot be
read or fails its check code, since the halves of a rename lie in different
inodes and one would be committed without the other. So whoever can damage
one such block on the device, or on what carries it, can stop the volume's
writes. A failure that belongs to one file, a data block the allocator could
not place, is reported on that file's descriptors and by `syncfs`, and the
volume goes on writing; a data block the device refused stops the volume
like any other block.

What each open descriptor is told, beside ext4 on the same device, is in
`doc/README.porting.md` under "fsync commits the PFS", and
`script/fsync-errseq.sh` is the reading.

## What is left in free space

A removed file's blocks stay on the device as they were until something is
written over them, as on other file systems, and so do old versions of changed
blocks. Whoever can read the device or an image of it can read them.

Before 1.0.194 free space could also hold what the computer's memory had held, a
piece of another program's file for example. The first piece stored in a 64 KiB
block made the driver write the whole block, and the rest of it had not been
cleared. No file showed it. `script/stale-memory.sh` looks for it on the disk.

## Local callers

Every HAMMER2 ioctl wants `CAP_SYS_ADMIN` except the version query and
`HAMMER2IOC_INODE_GET`, which any user with a file open on the volume
may issue. DragonFly also lets any user start a bulkfree scan; the port
does not, since a scan syncs every PFS on the device holding the global
mount lock (`hammer2_mntlk`), during which mounts, unmounts, pfs-delete
and every cluster request on the host wait, and then holds the device's
bulkfree lock across a pass over its metadata, which delays any other
scan. `test-fixtures.sh` reads the refusal as an unprivileged user.

The immutable and append-only flags that DragonFly's `chflags` sets are
kept in the inode and not enforced here: a file they protect on DragonFly
is protected on this port by its mode bits alone.

## The cluster link

- **Transport**: TCP carrying DragonFly's `dmsg` frames, plaintext unless
  the intake asks for TLS (the TLS bullet below). On a
  link whose peer announced `DMSG_SPAN_PROTO_2` both CRCs of every frame
  are verified and a mismatch ends the link; that is integrity against
  corruption, not authentication.
- **Admission**: the serving side serves a mounted PFS only while the device
  holds an enabled `copyinfo[]` row for its cluster id
  (`hammer2_remote_pfs()`, through `hammer2_remote_admitted()`), and an
  unmounted PFS only when it is a snapshot the same link took. Registering a
  remote master needs an enabled row whose type is MASTER.

  **Without TLS.** On a plaintext link the kernel verifies no peer identity,
  so any peer the userland service connects is admitted to every cluster the
  device has a row for; the test harness's `test/h2service.c` chooses whom
  to connect by a marker file. Run a plaintext cluster only between hosts on
  a network you control.

  **How many links.** A device holds up to seven links at once, one per key,
  and all plaintext links count as one: a new plaintext link replaces a
  plaintext one, and neither ends a keyed link nor takes over an element a
  keyed link has registered. Which element a span stands for is the peer's
  word: a peer whose key binds the cluster can announce another member's
  element and take its place here, so a key admits its holder to the whole
  cluster and not to one element of it.
- **What a connected peer can do**: the server serves a PFS whose cluster id
  a peer names, under the admission above.

  **What it learns.** On a plaintext link the device announces every PFS
  present when the peer answers the device's own `LNK_CONN`, cluster id
  included; on a TLS link it announces only the PFSs whose cluster ids the
  peer's key is bound to. The server refuses every modifying descriptor.

  **Snapshots.** Two snapshot commands outside the descriptor table do write
  the serving side's media, whatever the peer's span type. SNAPSHOT is
  served only from an admitted source that is mounted and is a MASTER
  element. The server names the snapshot itself, `<source
  label>.h2sync-peer`, with the connection's number after the suffix on
  every connection but the first, so a link holds at most one per source
  PFS. A source label of 128 bytes or more is refused. Before taking it the
  server deletes an unmounted PFS of that name only if it is itself a
  snapshot; one of any other kind is kept and the command refused.

  SNAPDEL deletes only a snapshot the same link took, found by its cluster
  id. A link's snapshots are deleted when the link is torn down, at the next
  intake or the unmount, not when the peer closes its end. `pfs-create`, the
  snapshot ioctl and every mount refuse a PFS name ending `.h2sync-src` or
  `.h2sync-peer`; a local pass's own stale delete also takes only a
  snapshot.

  Each snapshot costs space until it is deleted and the bulkfree scan has
  run.

  **The lease.** The lease commands LEASEREC and LEASETERM also write the
  serving side's media: a granted term, and a term raised toward the record
  the asker sends, at most 65,536 a request, go into the cluster's
  `copyinfo[]` rows and reach the next volume header. VERIFIED also raises
  the holder's count of acknowledged `fsync`s, credited only in the term the
  holder holds and at the cut of a snapshot that link took, and releases the
  holder's `fsync`s waiting on that count.

  A peer that never sends one holds each such `fsync`, and since 1.0.153
  each `syncfs` and `sync(2)`, for `lease_ack_ms` (30 s by default). After
  that `fsync` and `syncfs` answer `ETIMEDOUT`; `sync(2)` reports no error.

  **Renewal.** Since 1.0.155 the replica's own ping renews the holder's
  term, counted only over a link that bound the cluster by its key and only
  from a key serial the election counted, and since 1.0.164 a holder with no
  renewal for `remote_timeout_ms` (10 s) answers `EIO` to every read and
  write of the PFS until it is unmounted. So a peer that stops renewing, or
  whoever can cut the link for that long, takes the holder's PFS out of
  service, where withholding VERIFIED times out only the calls that wait for
  it.

  **Free space.** Since 1.0.154 VERIFIED also carries the replica's free and
  reserved bytes, which the holder's reserve reads while the link is up: a
  peer that sends a small figure has the holder refuse writes `ENOSPC`,
  which adds nothing to what withholding VERIFIED does to its `fsync`s. The
  fourth, HINT, sent by the holder after each such `fsync`'s commit, writes
  nothing and asks the receiver's synchronization thread for one more pass,
  which the thread runs one at a time whatever the number of hints.

  **Who is served.** They are served only over a link that bound the cluster
  by its key, never over plaintext, to a MASTER span of the cluster on that
  link with an enabled MASTER row for it. A SLAVE span on such a link is
  answered one question, whether this member holds the term, which writes
  nothing and tells it what its snapshot's reply does. A debug build's
  `lease_plaintext` parameter admits plaintext for the test harness
  (`doc/LEASE_PROTOCOL_DESIGN.md`, section 12 and "As built").

  No snapshot command and no lease command writes a device any mount of
  which is frozen: the server answers `EAGAIN` or `BUSY` and writes nothing,
  as the synchronization pass and the writing ioctls refuse such a device
  too.

  **The election.** The election (1.0.140) serves nothing new: it asks a
  peer with these two commands, writes only its own member's rows, and is
  started by a read-write mount or remount of a lease member (1.0.141) or a
  debug build's `lease_elect` parameter. A member that answers can refuse
  that mount, and one that does not answer delays it by the election's two
  asks, each bounded by `remote_timeout_ms`, before it fails; no run has
  read that wait.

  A member elected with an unfinished pass on its device rolls its element
  back to its recorded cut before it writes (1.0.165).

  A former holder mounted read-only replaces what it wrote past the cut a
  peer's LEASEREC answer names, once that answer shows a later held term
  (1.0.166). So a peer that holds the cluster's key can make that member
  discard those writes. This is the protocol's demotion, and as far as a
  member's word reaches.

  **A read-only member.** A read-only mount of a lease member (1.0.142) opens
  its device read-write, the upgrade a read-write remount makes, so the
  member's own term and pass can be written. `mount -o ro` of such a PFS writes
  its device though the mount itself refuses every write. A device that refuses
  the upgrade leaves the mount read-only with one line. Its reads
  reach one element at a time: its own between passes, once a pass has found
  the two equal, and otherwise the holder's.

  **The mount lock.** Each request holds the host's global mount lock
  (`hammer2_mntlk`) until it is answered, since a PFS carries no reference
  count that could hold it instead. That is up to `remote_timeout_ms` for
  the request plus the storage call's own run: for a read as long as the
  inode it names takes, for a snapshot command a flush of the PFS and any
  stale snapshot's delete. Meanwhile a mount, unmount, pfs-delete or
  bulkfree on the host waits, and the synchronization thread skips its pass.

  **The rows.** On a plaintext link a peer learns every cluster peer the
  host is configured to dial. The device sends it every `copyinfo` row with
  a nonzero copyid as `VOLCONF`, the label and the `span:HOST:PORT` path
  included; on a TLS link only the rows of its key's bound clusters. It does
  so on the peer's reply to the device's own `LNK_CONN` and again on each
  `REMOTE_ADD` and `REMOTE_DEL` (`hammer2_volconf_update()`). No kernel
  reads that message, but DragonFly's `hammer2 service` dials each row it
  receives. A PFS with a remote master and no lease mounts read-only.
- **TLS, with a pre-shared key**: an intake can ask for a PSK handshake
  through the kernel's handshake upcall (`cluster_tls=psk`, or `RECLUSTER`'s
  TLS inputs), with `tlshd` holding the keys and the kernel only their
  serials, and a server intake then admits only a peer whose key serial it
  named. Read on both guest kernels on one guest:

  - a link between two volumes over TCP loopback completes the handshake
    with `tlshd`, runs with kTLS on both sockets and carries no frame in the
    clear;
  - a wrong PSK is refused at both ends;
  - a server refuses a peer whose key `tlshd` found but the intake did not
    name.

  A TLS record that is not data is read by its type: a session ticket is
  dropped and the link serves on, and a KeyUpdate or an alert ends the link
  with a named line, read against a GnuTLS peer on both guest kernels.

  Between two guests, `test/h2service.c`'s dial takes the same TLS inputs,
  and `script/cluster-wire.sh H2_WIRE_TLS=1` runs that link through a relay
  that copies bytes, read on `h2debug-7.3tls` at 1.0.78 (37 checks with 0
  failed, run `wire-run-20261102-221701`, kept under
  `p7-notes/n9-5-wire-20261102-214846/` in the data tree); the two-host
  synchronization pass over TLS was read at 1.0.80 on both `-tls` kernels
  (`wire-run-20261103-111156` and `-113404`).

  **What a key is bound to.** Each key an intake admits is bound to the cluster
  ids the intake names for it (`RECLUSTER`'s key and cluster-id pairs, or
  `cluster_tls_clid=` after its `cluster_tls_key=` on the mount path). An
  intake naming a serial twice, binding no cluster id, or admitting a key it
  binds to no cluster id, is refused before any handshake. A TLS link records
  the key it proved and that set when its connection is installed, and refuses
  a span, a registration or a request for a cluster id outside the set, each
  with a named line (stage 5.5 of `doc/CLUSTER_PROTOCOL_DESIGN.md`).

  **A key that is revoked.** A revoked key is refused at its next handshake,
  but a link already up stays up, since TLS authenticates once per
  connection, and an intake that fails leaves the old link and its record
  running, an older and broader binding included when the new intake would
  have narrowed it. An intake that succeeds under another key leaves the old
  key's link up too, unless the peer's element is registered here and comes
  on the new link, which then ends the old. Unmounting the volume ends such
  a link, or removing the cluster's row stops its service at the next
  request, at the cost of every peer of that cluster.

  The `cluster_tls_required` module parameter (0 by default) refuses a
  plaintext intake when set to 1.

  **Not built:** x509 certificates, deferred in
  `doc/CLUSTER_PROTOCOL_DESIGN.md`'s TLS section with their trigger;
  `link_verifier`, the per-connection value its security table designs
  against a frame replayed onto another connection; revoking a live link
  without an unmount; and a rekey, so a KeyUpdate ends the link. A peer that
  keeps its link alive and never closes a request the client gave up on
  costs the client that request's state, under a kilobyte, and nothing it
  sent; past 4,096 of them the client ends the link.

## Not read here

Layering beneath dm-crypt or dm-integrity has not been run. Encryption
of the filesystem itself is P14 on the roadmap.

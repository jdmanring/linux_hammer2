How the cluster's parts were built and read
============================================

This was the opening of `doc/README.status.md` up to 1.0.191. It follows the
cluster from the local synchronization thread to the link over kernel TLS,
with the run behind each step, and is kept because some of those runs are
named nowhere else. For what the driver does now, read that page. "7.3" is
the kernel the runs were taken on.

## The cluster, step by step

The cluster's synchronization thread is carried and keeps a SLAVE on a
second local device in step with its MASTER, measured by
`script/cluster-sync.sh`.

- A write of less than a block, which left a stale slave's block at the
  master's tid with different contents at 1.0.93, now fills the block once
  and every element writes it, measured on both volumes;
- two MASTERs whose block is disputed heal it from a fully cached page or
  fail the write EIO through the quorum read.

- A stop forced into the pass's second round once the pass has copied the
  files it marked leaves their snapshot state on the slave's media, on the
  module before that change as on its own;
- an earlier reading of them lost was a stop that came before the pass
  reached them.

- A slave's teardown that scrapped thousands of inodes the pass had copied,
  in two runs of ten, was a mounted PFS's sync taking the flush transaction
  between the pass's re-flag of its kept inodes and its pass-end flush,
  which then skipped them and reported success;
- the re-flag now runs inside that flush's transaction, and a pass whose
  flush leaves a kept chain modified fails rather than verifying its copy in
  memory, measured by `cluster-sync.sh` under `H2_INTERFLUSH` with the old
  order as its control (the record's "The pass-end flush lost the copy").

- The quorum a two-MASTER cluster is decided by is reached and read by
  `script/cluster-quorum.sh`, which builds the `pfs_nmasters` of 2 that
  makes the quorum bind;
- a master on another host is read through a remote element over the
  transport P5 and P6 closed, and a slave's pass copies from it with P7's
  five criteria read on two hosts.

A PFS with a remote master stays read-only unless its masters share P8's
lease, built for two masters between 1.0.141 and 1.0.166 and for more in
1.0.175: one member writes as the term's holder and each other, mounted
read-only, is its replica (`doc/STATUS_SNAPSHOT.md` has what each does and
answers, `doc/LEASE_PROTOCOL_DESIGN.md` the design and what is not built).

The link runs over kernel TLS since 1.0.78 and the pass over it since
1.0.80, P7 is closed at 1.0.84 with those readings mapped to their runs, and
a lost quorum is read under the lease (`cluster-wire.sh H2_LEASE=outage`)
and unrun without one.

P4, local synchronization hardening, is closed on the Linux reading since
2026-10-16: a refused copy's key is retried by the next pass, measured by a
refused allocation that faulted the module before the change and converged
after it, and the pass-end flush runs on every pass, since the root's flags
cannot gate it and an idle pass's flush measures a few hundredths of a
millisecond against a five-second cadence.

- The thread's replace and destroy arms, which a slave's first pass never
  takes, are driven by changing the MASTER while the slave's device is away;
- the first drive found the replace arm copying the slave's old length out
  of a smaller master block, DragonFly's own line, fixed here and staged
  under `doc/upstream/`.

The crash cell's FreeBSD half is COULD-NOT-RUN by the detector's design. P5,
the cluster transport's interface and deterministic loopback, is closed on
the host since 2026-10-16: `test-transport.sh` drives `test/h2loop.c`, which
sits where DragonFly's service daemon sits and decides each frame's fate
from a seed, and reads every knob beside a control that must read zero.

P6, the message core, is closed since 2026-10-16: `kern_dmsg.c`,
`hammer2_iocom.c` and `hammer2_msgops.c` are carried whole behind
`HAMMER2IOC_RECLUSTER` and the mount's `cluster_fd=`, and `cluster-dmsg.sh`
reads the five exit criteria on the guest with `test/h2attach.c` playing the
daemon, 32 checks and 0 failed on the KASAN and lockdep kernels at P6's
close and 55 checks and 0 failed on both at P8 stage 1's close, which added
the CRC, protocol and span table checks, and 79 checks and 0 failed on both
at stage 2b's close (`dmsg-run-20261025-121901` on the lockdep kernel,
`dmsg-run-20261025-155025` on the KASAN kernel; the run before them read 4
failed, three of them the readdir's, since the stage 2a client asked for a
count the server had bounded four days earlier and nothing had run the
harness since, and one the kmemleak marker the host never counted), with
kmemleak scanned clean before the module unloads, an unmount under a held,
silent daemon completing by the core's own ten-retry shutdown in about
eleven seconds against under a tenth of a second when the daemon closes
first.

- The remote PFS layer above the core is P7's remote reach, ruled B and
  designed with P8's quorum protocol at `doc/CLUSTER_PROTOCOL_DESIGN.md`,
  whose stage 1 is built (the kernel verifies both CRCs on a connection
  whose peer announced `DMSG_SPAN_PROTO_2`, lists that peer's spans, and
  ends a `PROTO_1` connection on a frame in the HM2 space), whose stage 2a
  is built (the kernel announces `PROTO_2` itself and serves the eight read
  descriptors of the XOP API to such a peer from `hammer2_remote.c`, each
  reply read on both 7.3 kernels beside `stat`, `sha256sum` and the
  `hammer2` utility's own reading of the volume), and whose remote element's
  read side, stage 2b, is built (a `PROTO_2` link is a connection device
  whose chains are proxies for the peer's, and the slave's `CL` lists the
  master's files with every digest equal to the master's own,
  `cluster-wire.sh` 29 checks and 0 failed on both 7.3 kernels,
  `wire-run-20261025-211338` on the lockdep kernel and
  `wire-run-20261025-214847` on the KASAN kernel, with the five controls the
  roadmap row lists driven beside it), and whose slave's pass over the wire
  is built and read since 1.0.47 (under `H2_WIRE_PASS=1` the slave's device
  stays writable and its pass copies the master's `CL` through the remote
  element onto its own media, the two images then equal entry for entry and
  data block for data block by `hammer2 -v show` on the host and both clean
  by `fsck_hammer2`, `cluster-wire.sh` 31 checks and 0 failed on both 7.3
  kernels, `wire-run-20261026-015358` on the lockdep kernel and
  `wire-run-20261026-015707` on the KASAN kernel), and stage 2b is complete
  since 1.0.59;
- the detach from the local device's unmount is driven since 1.0.51 (under
  `H2_WIRE_LINKDEV=1` the slave's row and link go through a second volume,
  so its `ROOT` and `CL` unmount with the link up and the run reads the
  element detached once by the unmount on both 7.3 kernels, where a plain
  wire run reads the detach by the connection's end and `H2_WIRE_END=lost`
  the one by the span's deletion; a span its peer withdraws over a link that
  stays up takes that path too, driven since 1.0.82 under
  `H2_WIRE_CUT=withdraw`, whose control, the detach loop removed, leaves the
  element registered with its span gone until the device dials again);
- a local element holding an older copy of a block is driven since 1.0.52
  (under `H2_WIRE_STALE=1` the slave's device is opened read-only again
  after its pass and the master rewrites the 512 KiB file's first block, so
  `fiemap` on the slave reports that block `unknown_loc` and the rest at the
  slave's own addresses, the two images differing by that block alone and
  the slave reading the master's new digest, `cluster-wire.sh` 38 checks and
  0 failed on both 7.3 kernels);
- a `scanall` feed of the wrong shape under the pass is refused, read since
  1.0.53 (under `H2_WIRE_RETYPE=1` the relay turns the first directory entry
  fed to one of the slave's scans into a data block and signs the frame
  again; the slave refuses it, the scan ends `ENOTCONN`, that pass is
  unverified and a later one brings the slave level, `cluster-wire.sh` 34
  checks and 0 failed on both 7.3 kernels; the first run faulted the sync
  thread on deferrals a failed root scan had left for the next pass, which
  the pass now drains before it ends);
- a link cut inside the pass is resumed after both sides dial again, read
  since 1.0.54 (under `H2_WIRE_CUT=disconnect` the relay ends both
  connections at the close of a `scanall` call of the pass; the slave
  detaches by the span's deletion, the pass ends unverified with its target
  kept, every pass in the gap finds no quorum, and the first pass after the
  dial verifies on that target, `cluster-wire.sh` 36 checks and 0 failed on
  both 7.3 kernels, its control withholding the dial and leaving the slave
  short of the master, 25 and 0);
- a power cut of either guest inside the pass is resumed after the cut guest
  boots and both sides dial, read since 1.0.56 (under `H2_WIRE_CUT=slave`
  and `=master` the host destroys the guest once the slave's pass has
  updated 1000 inodes of 5310; the cut image reads clean by `fsck_hammer2`,
  the survivor's keepalive ends the link, and the pass after the dials
  verifies on the slave's kept target with the images equal by fingerprint
  and digest, `cluster-wire.sh` 36 and 37 checks and 0 failed on both 7.3
  kernels);
- a reply frame lost, repeated, reordered, trailing its call's close or
  delivered on the next call ends the link at receipt, read since 1.0.59
  (under `H2_WIRE_CUT=loss`, `dup`, `reorder`, `trail` and `late` the relay
  faults the last feed of a `scanall` call inside the pass; the slave prints
  the line of the sequence check `86a77f7` added, the pass ends unverified
  with its target kept unless a `trail` copy found its call gone and did
  nothing, and the pass after the dials verifies with the images equal,
  `cluster-wire.sh` 36 checks and 0 failed on both 7.3 kernels, the checks
  compiled out under `HAMMER2_NOCLIENTSEQ` leaving a lost feed and a feed
  from the previous call verified on a slave unequal to its master);
- the five negative controls the note names for stage 2's own mechanisms, a
  sixth for the snapshot command and a seventh for the order in which a
  reconnect reads the peer's `LNK_CONN` are run since 2026-10-26 by
  `cluster-wire.sh`, each reading the opposite of its plain run on both 7.3
  kernels, the routing's control reading `EOPNOTSUPP` on every attempt at
  the refusal now in front of the snapshot body on a connection device,
  where the body had faulted under KASAN;
- the keepalive is built and read since 1.0.48 (a `LNK_PING` transaction
  every half of `remote_timeout_ms` on a work item of its own, a ping
  unanswered for the bound ending the link by the reader's own shutdown,
  read under `H2_WIRE_SILENCE=1` as the slave's line once with the peer
  silent 2047 ms against a 2000 ms bound and the next listing not connected
  in 10 and 34 ms with no request timed out, `cluster-wire.sh` 31 checks and
  0 failed on both 7.3 kernels, `wire-run-20261026-031847` on the lockdep
  kernel and `wire-run-20261026-025848` on the KASAN kernel, beside the
  control built with `HAMMER2_NOKEEPALIVE`, 32 and 0 on both, whose listing
  waits out the bound, 4121 and 4102 ms, with its request ending
  `ETIMEDOUT`);
- the master-side snapshot command is built and read since 1.0.49
  (`DMSG_HM2_SNAPSHOT` and `DMSG_HM2_SNAPDEL` past the descriptors, the
  master taking a snapshot of the pass's suffix under its mount lock at the
  slave's request and feeding its root, the slave registering that root as a
  PFS of its own by the snapshot's cluster id, so P7's `snapshot_source`,
  `initial_convergence` and `incremental_convergence` are read over the
  wire: `cluster-wire.sh` under `H2_WIRE_PASS=1` 34 checks and 0 failed on
  both 7.3 kernels, the snapshot taken, verified and deleted, a second set
  reaching the slave by a later pass with the master then passed idle, and
  no snapshot left on either image; the run ids are in the record's entry);
- P7's local half, the synchronization pass reading a snapshot of the master
  element and keeping a snapshot of the slave as the last known-good copy,
  is built and read by `cluster-sync.sh` since 1.0.40
  (`doc/README.porting.md`, the snapshot section), so P7's five criteria
  read locally and on two hosts;
- its link runs over kernel TLS since 1.0.78 and the pass over it since
  1.0.80, the condition ruled on 2026-10-27, and P7 is closed at 1.0.84, the
  record's entry "P7's closure" mapping those readings to their runs at the
  closing tree, where a slave's blockset slot the thread's own flush had
  left stale was found and fixed.

- Stage 3.0 of the note timed one snapshot pass for a one-file change at
  32.7 to 33.0 s on a million-file tree against the thread's 5.12 s cadence
  (1.0.60);
- narrowed, the pass reads 12.7 s (1.0.71) and 11.3 s on the release build
  with TLS (1.0.72), still above the cadence, and the lever that skips
  unchanged subtrees is designed in `doc/SYNC_DESIGN.md` and built behind
  the `sync_prune` module parameter, off by default until the periodic
  unpruned round and its detection line exist.

Cache coherency is a design note rather than code: `doc/CCMS_DESIGN.md`
records that the coherency half was deleted upstream before it was written,
and that Dillon's design document puts it under the quorum protocol, which
no tree has written either. The surviving thread lock is carried and builds
as `hammer2_ccms.o`, with nothing here calling it; `doc/CCMS_REFERENCE.md`
holds the sources.

## The opening it followed

The driver mounts DragonFly-written HAMMER2 media read-write on Linux 7.4
and newer, and every operation it carries has been read back by DragonFly
itself. The release shape holds: eighteen gates invoked from a `git
archive`, thirteen run and pass, and the five that report could-not-run do
so for the reasons a tarball has. Two need a guest and a kernel tree at the
floor.

Three read `git`, which an archive does not carry: two read its history, and
`test-citations.sh` stops at its first read, which asks for the script at
`HEAD`, its prose half listing the documents it reads with `git ls-files`
and its rot check dating every carried line with `git blame`. That tally is
a reading and not a gate's output, since no gate runs the gates from an
archive.

It is the run of 2026-11-14 on this tree, taken because the sentence had
read fourteen and four since 1.0.66, when the prose half made the citations
gate stop in an archive where it had passed in one.

- The staged filings under `doc/upstream/` are the maintainer's to file,
  with their state recorded beside each;
- the throughput reading is taken, and the write path's one invariant that
  no check code can see is now measured rather than argued, a count of
  folios changed under the core reading 14160919 on a build with its guard
  removed and 0 with it.

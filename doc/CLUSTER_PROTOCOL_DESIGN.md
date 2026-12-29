# The cluster protocol: a master on another host, the quorum between masters, and the seven cluster ioctls

The joint design note for the remote reach of P7 and for P8. The
completion plan's rules say a decision that would change the media
format, the security model or distributed commit semantics stops at a
design note with alternatives and what each would have to prove, and that
the original protocol is reproduced before any replacement is weighed.
The remote reach was ruled B on 2026-10-19, a chain-level protocol in the
reserved `dmsg` space designed together with P8's quorum protocol as one
wire format, the daemon that holds the keys specified before any kernel
code (`doc/SYNC_DESIGN.md`, "Ruling, 2026-10-19"). This note is that
design. It settles what the research settles, and it records four
decisions that change commit semantics or the security model, each with
its alternatives and its proof obligations; where a decision turned out
to be an order of work rather than a choice between ends it is taken
inside the delegated work and said to be, and nothing is parked.

Read against the DragonFly clone at `250a8b4` with `lib/libdmsg` and
`sbin/hammer2` in its sparse checkout, Dillon's 2015 design document in
the DragonFly users list (version 3, not kept in this tree; version
6 of 2018, carried with the port's notes in `doc/DESIGN.md`, is the
version that names `update_tid`, the field this note takes as the
format's cluster field), the handoff's sixth
work package and security model under `proposals/hammer2-completion-handoff/`
(`HAMMER2_AGENT_HANDOFF.md`, sections 10 and 19), its cluster state model
(`HAMMER2_CLUSTER_STATE_MODEL.md`, invariants S1 to S10 and L1 to L4), the
kernel of record's `net/handshake/`, and this tree at `c3a1428`. A
`file:line` into this tree was read at that commit and is kept on the
tree's current line as the source moves, and the ones in tables are
checked against it by `script/test-citations.sh`. One into another tree
was read at the version its paragraph names (the DragonFly clone at
`250a8b4`, the kernel of record, upstream) and does not move.

## What the research established

Nothing remote exists in any tree. Upstream's seven cluster ioctls are
`copyinfo[]` bookkeeping: `REMOTE_SCAN`, `REMOTE_ADD` and `REMOTE_DEL`
read and write `voldata.copyinfo[]` and send one `LNK_HAMMER2_VOLCONF`
through `hammer2_volconf_update()`, `REMOTE_REP` and `SOCKET_SET` return
without doing anything, and `SOCKET_GET` returns `EOPNOTSUPP`
(`sys/vfs/hammer2/hammer2_ioctl.c:244-408` upstream); `RECLUSTER` takes
a descriptor and is the intake the port has since 1.0.33. The HM2 command
space has one `#define`, `DMSG_HM2_OPENPFS`, whose structure
`dmsg_hm2_openpfs` is defined nowhere; the VOP space has no command. The
kernel handles `LNK_CONN`, `LNK_SPAN`, `LNK_HAMMER2_VOLCONF` and
`DBG_SHELL` and nothing else. Kusumi's three ports carry none of it.

The original's own design for a remote element is written in a comment
the port carries, `hammer2_iocom.c:413-423`: remote PFSs "look similar to
local (direct storage) PFSs", "are merged with local PFSs", and "are
object-based and operate using an (inode,key) DMSG API instead of
hammer2_chain's + direct I/O. A high level XOP API is employed to retain
integrity across operations such as rename()s." The older comment in
`dmsg.h` lists chain-level operations (`LOOKUP`, `NEXT`, `LOCK`, `UNLOCK`,
`RESIZE`, `MODIFY`, `CREATE`, `DUPLICATE`, `DELDUP`, `DELETE`,
`SNAPSHOT`). Both are inside B. The `iocom` comment is the later intent,
it names the XOP layer the port already has, and it says remote PFSs do
not use chain operations; the chain-op list is the alternative this note
records and declines.

The port's XOP layer is synchronous and element-indexed, and every
property the remote element depends on was read:

| where | what it fixes |
|---|---|
| `hammer2_admin.c:502` | `hammer2_xop_start_except()` runs each element's storage function inline, in slot order, holding the order of the inodes it names where it changes a tree |
| `hammer2_admin.c:637` | `chain` must be set on `ip1->cluster.array[i]` for the element to enter `chk_mask`, so a slot with no chain is never run |
| `hammer2_admin.c:690` | an element that joins under a running XOP is not run, and `pr_notice_once()` says so once; registration can race a frontend XOP on a PFS mounted read-only, so it is not a warning |
| `hammer2_admin.c:917` | `hammer2_xop_feed()` indexes `collect[clindex]`, takes `hammer2_chain_ref_hold()`, and doubles every FIFO rather than refusing |
| `hammer2_admin.c:1012` | the collect's advance drops the previous chain with `hammer2_chain_drop_unhold()` |
| `hammer2_admin.c:746` | `hammer2_xop_retire()` caches the XOP's chains on the inode past the XOP, with a reference |
| `hammer2_cluster.c:199` | `nquorum` is `nbase / 2 + 1`, `nbase` being `pfs_nmasters`, or one while the PFS holds or is taking the lease term (`lease_holder`) |
| `hammer2_cluster.c:313` | `umasters` counts a master slot with no chain and no `CITEM_NULL` flag |
| `hammer2_cluster.c:394` | `HAMMER2_ERROR_EINPROGRESS` is returned while enough masters are still in progress to reach the quorum |
| `hammer2_cluster.c:422` | too few masters agreeing on the key returns `ESRCH`, and the tid disagreement `EDEADLK` below it |
| `hammer2_cluster.c:441` | a quorum whose agreeing masters all errored returns `EIO`, reachable only with a quorum |
| `hammer2_chain.c:1087` | `hammer2_chain_drop_data()` panics "data not NULL" for a chain with data and no `dio`, every type but VOLUME and FREEMAP |
| `hammer2_chain.c:1425` | `hammer2_chain_unlock()` calls it on every last unlock |
| `hammer2_chain.c:1275` | `hammer2_chain_load_data()` returns before touching the device when `chain->data` is set or the block part of `data_off` is zero, and reads through `hammer2_io_bread()` otherwise, an I/O error becoming the chain's `EIO` |
| `hammer2_io.c:1938` | `hammer2_io_bread()` is the read path from a chain to its device; `hammer2_io_new()` is the path for a chain being created, and `load_data` takes it for an `INITIAL` chain |
| `hammer2_io.c:291` | `hammer2_get_volume()` is reached on a dio-hash miss before the dio is allocated, and panics with no volume for the offset; `hpanic` sets the host-wide `hammer2_device_error` |
| `hammer2_io.c:1864` | `buf`, the no-folio block, is freed at the dio's last drop, and a dirty one is written through `bdev_file`'s mapping first |
| `hammer2_synchro.c:3779` | `hammer2_xop_start_except()` with the pass's own index excludes the target element from the source scan |
| `hammer2_synchro.c:3875` | a pass ends on any collect error but `ENOENT` |
| `hammer2_vfsops.c:1221` | `hammer2_pfsalloc()` merges every PFS root sharing a `pfs_clid` into one `pmp`, and a later mount joins an existing one |
| `hammer2_vfsops.c:1454` | `pfs_nmasters` is raised to the on-disk field and then to the count of visible masters |
| `hammer2_vfsops.c:1492` | `pfs_nmasters` at one or below is the only case in which a MASTER element gets no sync thread |
| `hammer2_vfsops.c:1876` | `pfs_hmps` selects the slots the unmount removes, those of the device going away; each slot's thread is deleted and the `pmp` freed when no slot remains |

No tree writes the on-disk `pfs_nmasters` at creation. Upstream reads it
into the in-memory count at mount, and on destroy decrements that count
and leaves the field with an `XXX`
(`sys/vfs/hammer2/hammer2_vfsops.c:527-528`, `:635-637` at `250a8b4`); the port writes it nowhere. So a master today counts
the masters it can see, and a master cut off from its peer has a quorum of
one. Dillon's quorum section (`DILLON_HAMMER2_DESIGN_2015.md:683-781`)
says the hard-block form "is easy to deal with" when "your MASTERs are
all local mounts"; on a network "masters cannot rely on clients to
moderate quorum transactions", masters "run a 2-phase commit amongst
themselves", a client "can submit modifying operations to a single
master" and "must still validate the quorum" for reads, with four client
acknowledgment modes, and the transaction log is "a separate development
task", which is P9.

The kernel verifies no CRC and keeps no span table. `kdmsg_iocom_thread_rd()`
checks the magic, the header size and the 1 MiB aux bound
(`kern_dmsg.c:383-419`); the CRCs are generated on transmit over the
aligned header with `hdr_crc` zeroed and over the aligned aux
(`:2149-2156`), which is what `libdmsg` computes too, and `dmsg_icrc32` is
`iscsi_crc32`, the port's CRC-32C mapping (`hammer2_compat.h:156`).
Received spans are open transactions under `state0`, and
`hammer2_autodmsg()` monitors them (`hammer2_iocom.c:429`): a span whose
`peer_type` is not HAMMER2 or whose `proto_version` is not
`DMSG_SPAN_PROTO_1` is closed with a reply, and only a `PROTO_1` HAMMER2
span, since stage 1 also a `PROTO_2` span from a connection that
announced it, is left open with a result (`:491-530`). The kernel fills its own
spans with `peer_id` set to the PFS's `pfs_clid`, `pfs_id` to its
`pfs_fsid`, `pfs_type` from the root inode and `proto_version` 1
before stage 2a, `PROTO_2` since (`:596-603`); a span carries no root inode. `msgid` is the kernel
address of the transaction's state (`kern_dmsg.c:1905`), and
`link_verifier` is read nowhere in `kern_dmsg.c`.

Two kernels are needed to test remoteness, since `hammer2_pfsalloc()`
makes two volumes in one kernel local elements of one cluster; the host
kernel is below the floor, so the second kernel is a second guest. The
deterministic loopback `test/h2loop.c` plays both kernel roles itself and
`test/h2attach.c` puts one kernel against a userland peer; neither relays
between two kernels yet.

Linux's native key and cipher mechanism for a kernel socket is kernel TLS
with the handshake upcall: `tls_client_hello_x509()`, `_psk()`, `_anon()`
and the server forms in `include/net/handshake.h`, used by NVMe-TCP and
sunrpc, where the agent `tlshd` holds the certificates or PSKs and
promotes the socket to the TLS ULP, so the kernel never sees a key.
`CONFIG_NET_HANDSHAKE` is a `bool` with `default y` and no prompt,
depending on `SUNRPC || NVME_TARGET_TCP || NVME_TCP`, none of which the
plain guest kernels set, and `CONFIG_TLS` and `CONFIG_CRYPTO_GCM` are unset in
them; the three `-tls` builds of 1.0.72 set `CONFIG_NET_HANDSHAKE`,
`CONFIG_TLS` and `CONFIG_CRYPTO_GCM`, and since 2026-11-02
`CONFIG_CRYPTO_CHACHA20POLY1305` and `CONFIG_CRYPTO_CCM`, since `tlshd`
negotiates any cipher kTLS defines whether or not the kernel can
install it. DragonFly's
`/etc/hammer2/remote/<name>.pub` and `<name>.none`,
with "auth failure: unknown host" when neither exists
(`lib/libdmsg/crypto.c:390-398` upstream), are the admission semantics
to preserve.

## The wire format

**The frame is DragonFly's.** `dmsg_hdr` is unchanged: magic, salt,
`msgid`, `circuit`, `link_verifier`, `cmd` with its flags and size,
`aux_crc`, `aux_bytes`, `error`, `aux_descr`, `hdr_crc`, 64-byte
alignment, `DMSG_HDR_MAX` 2048 and `DMSG_AUX_MAX` 1 MiB. A frame in a
protocol space the connection's peer did not announce ends the
connection as a bad magic does today.

**The vocabulary is the XOP API, in the HM2 space.** The 21 descriptors
`hammer2_admin.c` declares with `H2XOPDESCRIPTOR` are the commands, in
declaration order:

| index | descriptor | command | stage |
|---|---|---|---|
| 0 | `ipcluster` | `DMSG_HM2(0x010, dmsg_hm2_ipcluster)` | 2 |
| 1 | `readdir` | `DMSG_HM2(0x011, dmsg_hm2_readdir)` | 2 |
| 2 | `nresolve` | `DMSG_HM2(0x012, dmsg_hm2_nresolve)` | 2 |
| 3 | `unlink` | `DMSG_HM2(0x013, ...)` | 3 |
| 4 | `nrename` | `DMSG_HM2(0x014, ...)` | 3 |
| 5 | `scanlhc` | `DMSG_HM2(0x015, dmsg_hm2_scanlhc)` | 2 |
| 6 | `scanall` | `DMSG_HM2(0x016, dmsg_hm2_scanall)` | 2 |
| 7 | `lookup` | `DMSG_HM2(0x017, dmsg_hm2_lookup)` | 2 |
| 8 | `delete` | `DMSG_HM2(0x018, ...)` | 3 |
| 9 to 16 | `inode_mkdirent`, `inode_create`, `inode_create_det`, `inode_create_ins`, `inode_destroy`, `inode_chain_sync`, `inode_unlinkall`, `inode_connect` | `DMSG_HM2(0x019 ... 0x020, ...)` | 3 |
| 17 | `inode_flush` | `DMSG_HM2(0x021, ...)` | 3 |
| 18 | `strategy_read` | `DMSG_HM2(0x022, dmsg_hm2_strategy)` | 2 |
| 19 | `strategy_write` | `DMSG_HM2(0x023, dmsg_hm2_strategy)` | 3 |
| 20 | `bmap` | `DMSG_HM2(0x024, dmsg_hm2_bmap)` | 2 |
| reply | `dmsg_hm2_feed` | `DMSG_HM2(0x030, dmsg_hm2_feed)` | 2 |

`DMSG_HM2_OPENPFS` at `0x001` stays reserved and unused. `DMSG_HM2()`
encodes the structure's size into the command, so every command names
its structure: the request structure is one for all 21, `dmsg_hm2_xop`,
128 bytes, the header followed by the cluster id of the PFS the request
is for, the inode number the XOP runs under, two keys, two flag words
and a count, which the XOP arguments below reduce to; the reply
structure is `dmsg_hm2_feed`, 256 bytes, the header followed by a
`hammer2_blockref_t`, `bytes` and `error`, under its own command
`DMSG_HM2_FEED` at `0x030`, since a frame's size is the one its command
encodes and a feed is larger than a request. A request frame is the
command with `DMSGF_CREATE` and without `DELETE`, since the continuation
below needs the peer's direction open and a one-shot request is refused,
carrying the XOP's arguments that are not
pointers: the inode's key, the directory's key, `lkey` and `rkey` and
`nmax` for `readdir`, `lhc` for `scanlhc` and `lookup`, `key_beg`,
`key_end`, `resolve_flags` and `lookup_flags` for `scanall`, `lbase` for
`strategy_read`, `lbn` for `bmap`, the name as aux where the XOP carries
one. The lock modes a scan runs under come from no frame: `scanall` runs
shared, as the slave's own source scans do, and the request's
`lookup_flags` contribute `HAMMER2_LOOKUP_NODIRECT` and
`HAMMER2_LOOKUP_NODATA` alone (`HAMMER2_REMOTE_LOOKUPF`). `NODIRECT` is
whether a direct-data inode answers a scan beneath it as itself.
`NODATA` is what the seek and the extent map ask: the server then scans
without `HAMMER2_LOOKUP_ALWAYS` and feeds each data chain with `bytes`
0 and no aux, its size in the blockref's radix; without it the scan runs
with `ALWAYS`, which resolves data whatever else is asked, and the
slave's pass, which copies what it is fed, never asks it. The first version carried `NODATA` alone, and the first wire run read the consequence: the
slave's pass asks for `NODIRECT`, the server's scan of a direct-data file
fed the file's own inode as its child, the pass inserted inode 0x405
beneath itself 1091 times ("parent set for direct-data pkey
0000000000000405 ckey 0000000000000405"), and the unmount's flush
recursed to its depth limit and put the device in error. The
reply is a transaction of frames on the same `msgid`: each
`DMSGF_REPLY` frame is a `dmsg_hm2_feed`, one chain's `hammer2_blockref_t`
and its `bytes` and `error`, with the chain's data as aux when the XOP
returns data, at most one logical block of 64 KiB;
the transaction's `DELETE` is a feed frame with no chain. With
`DMSG_HM2_FEEDF_EOF` in its `flags` its `error` is the element's final
one, the one `hammer2_xop_feed()` would have been given with a `NULL`
chain, or the server's own error ending the scan; without it the element
fed only chains, as `ipcluster` and `lookup` do, its `error` is zero, and
the client feeds no end, so the collect sees the element as a local one
ending the same way would leave it. The closing frame of a `readdir`
also carries `rkey`, the key the server's scan stopped before after
`nmax` entries, or the request's own `key_end` echoed when it did not
stop before it, which the client lowers its own `rkey` to: the frontend emits no entry at or past
it and starts its next XOP there, as it does for a local element that
stopped first, so an entry the peer has not fed is never passed over.
Without it a directory of more than `nmax` entries on the master listed
only the first `nmax` through a slave holding none of it: the wire run's
control, the client's lowering removed, listed 255 of 300
(`wire-run-20261020-234654`). The client takes the key only from a
clean end after a full batch, and only when it lies past every key the
peer fed, and every key a readdir feeds lies at or past the request's
start, so each XOP starts beyond the last: a peer's key at or below
what it fed would restart the frontend's loop at the same key without
end, uninterruptibly, holding the directory's lock, and an entry keyed
below the start would let the stopping key fall back to it. A
descriptor that answers one chain takes one feed and a readdir `nmax`,
and every descriptor's keys rise, each above the one fed before it, as
a scan of leaves feeds them, which with the hash range check bounds a
`scanlhc` to `HAMMER2_DIRHASH_LOMASK` + 1 feeds; the window bounds the frames in flight and not their total, so
a peer past any of these is refused like a frame that is not a proxy.
The server holds a peer's `nmax` to between 1 and 255, the frontend's
own bound, since a count of 0 or less would never stop its scan. A
`scanall` that sets no limit has no count but its range (the pass's own
limit is under "The client side"): the seek and the extent map on a
cluster with a remote element (`hammer2_seek_scanall()`) bound theirs to
a chunk of key space, at most 1024 blocks after a chunk holding data, and
ask `NODATA`, so over the wire each block is a frame carrying a blockref
alone. A cluster of local elements walks its blockref arrays instead
(`hammer2_xop_seek()`), which has no remote index and never reaches the
wire. The client accepts a data chain with no
bytes only from a `scanall` that asked `NODATA` (`hammer2_remote_proxy()`);
from any other call it is not a proxy. Both directions of a mixed pair
keep answering: a server that predates the flag masks it out, its
`HAMMER2_REMOTE_LOOKUPF` being `NODIRECT` alone, and ships each block's
data, which the newer client takes as it did before, and a client that
predates it never asks. A request the server will not serve is closed
by kern_dmsg's own `LNK_ERROR` reply carrying `DMSG_ERR_NOSUPP`, so the
peer tells a served request from a refused one by the closing frame's
command, and a served scan that found nothing reads as zero feeds and
error zero rather than as a refusal, which the client reads as its
master unreachable and never as an empty answer. A reply
frame with no data for a type that has data, other than that data chain
of a `NODATA` scan and the range record below, is a protocol error and
ends the connection.

**The source's mark.** The snapshot reply's closing frame carries
`DMSG_HM2_FEEDF_BTIME` where the master's build gives the snapshot's root
the birth time of the root it was taken from. The SLAVE compares that
with its own root's to know a master made anew (`doc/SYNC_DESIGN.md`, "A
copy knows which master it was made from"). An older master sends the
flag at 0 and its snapshot has a birth time of its own, new at each pass,
so the SLAVE then goes by transaction ids alone, as it did before; an
older SLAVE does not read the flag.

**Lever 2 over the wire** (`doc/SYNC_DESIGN.md`, items 6 and 7). Three
additions, each in space only this port speaks and each failing closed
between mixed builds, by the rule the tag and sequence fields followed
below. The snapshot reply's closing frame carries the master's candidate
in eight bytes of `dmsg_hm2_feed.reserved` as `gen`, with
`DMSG_HM2_FEEDF_GEN`, set only when every leg of the master's own capture
passed; an older master sends neither, a message being allocated zeroed,
so its slave keeps the remote veto and never prunes. A `scanall` carrying
a threshold is a second request structure, `dmsg_hm2_xopp`, 192 bytes:
`dmsg_hm2_xop` followed by `prune_tid` and 56 reserved bytes, under the
same command number with the size its structure encodes
(`DMSG_HM2_XOPP()`). It goes only as the transaction's `CREATE`, the
continuations and the `DELETE` keeping the short form, and only from a
slave holding a candidate, which only a master that sends one gave it:
the flag is the version, and an older master never receives the long
form. The server admits 192 bytes for `scanall` alone and honors the
threshold only as a candidate this link sent for the scanned snapshot's
source under the attachment it had then (`hammer2_remote_prune_tid()`),
scanning whole otherwise, so the master's side does not rest on the
slave's guard. Under an honored threshold the scan feeds a range record,
an indirect blockref with `bytes` 0, never resolved. The client takes one
only under the threshold its own request carried, below it, unresolved
and inside the request's range, raises its ordering bound past the
record's whole range so a key inside it is refused, and counts it; an
older client never sends a threshold, so never receives one.

Every reply frame names its call and its place in it. The request
carries an eight-byte `tag` from a per-connection counter, each feed
echoes it in `dmsg_hm2_feed.tag` with the count of feeds sent before it
in `seq`, and the closing frame's `seq` is the count sent. Without them
nothing told one call's frames from another's: kern_dmsg writes `salt`
and checks it nowhere, and a `msgid` is a state's address, reused once
the state is freed. A lost feed read as a key absent on the master, a
repeated one was refused as not a proxy and stopped the scan with the
link up, and a frame left over from a closed call would be taken as the
next call's first on the same `msgid` whenever its key fell in that
call's range. On `h2debug-7.3` the allocator handed no `msgid` back in
the eight calls before the unmount of the one run that waited for it,
and on `h2kasan-7.3` the quarantine holds freed objects back from reuse
until its bounded FIFO evicts them, which makes a reuse rarer still, so
the wire harness's `late` cell makes the reuse by rewriting the copy's
`msgid` to the next call's. The client checks four things at a frame's
receipt, in this order, and each ends the connection:
- a frame whose call has closed: the close clears the state's pointer
  to its call before the call can be freed, so `HM2 peer sent a frame
  after its reply closed`;
- a tag not the call's: `another call's feed`;
- an index not the count received: `a feed out of sequence`;
- a closing count not the count received: `closed a reply short`.

The first guards memory. A copy reaches it only when the reader looks
the frame up before kern_dmsg's writer dequeues the call's `DELETE`:
the dequeue interlocks the state, and a reader that finds the interlock
waits until the send's cleanup has removed the state, then finds
nothing. So the wire harness's `trail` cell reads the test as a race
goes. `HAMMER2_CLOSEWAIT` holds the writer 20 ms before that dequeue,
and under `H2_WIRE_CLOSEWAIT=1` the cell read the line in 3 runs of 3
on each `-tls` kernel; a module with the test removed faults on the
next line, reading `call->cdev` through the cleared pointer (1.0.82).
`HAMMER2_NOCLIENTSEQ`
compiles out the other three, and is the build the wire harness's
`H2_WIRE_SEQ=control` reads the defects under. The fields were reserved
space in a frame only this port speaks, so no other implementation's
reader changes, but this port's own builds before the checks send a
zero tag and index under the same `PROTO_2`, and the handshake does not
tell the two apart: a client with the checks ends such a link at its
first feed with `another call's feed`, since the tag counter starts at
1. The version is left as it is because that failure is closed: a peer
built before the checks is refused at its first feed, never misread,
and every reading so far builds both ends from one tree.

**Versioning rides `proto_version`.** `DMSG_SPAN_PROTO_2` means "HM2 XOP
API version 1, CRCs verified". Upstream's test closes every span that is
not `PROTO_1`, so admitting `PROTO_2` edited that test
(`hammer2_iocom.c:509-513`, marked `XXX` as a core edit the port could
not avoid): a `PROTO_1` span stays open as upstream leaves it and never
becomes an element, and a span at a version the kernel does not know is
closed as upstream closes it. A frame in the HM2 space on a connection whose peer
announced `PROTO_1` ends the connection, and a `PROTO_2` span on such a
connection is closed rather than listed, so nothing enters the span
table from a connection whose frames are not verified. The announcement
is the peer's `LNK_CONN`, read once: the flag it sets is the
connection's for its life, cleared by a reconnect and not by a `CONN`
`DELETE`, so a later `CONN` on the same connection can turn it on and
nothing turns it off. In stage 1 the kernel's own `LNK_CONN` and spans
stayed at `PROTO_1`, since it had no HM2 vocabulary to announce; since
stage 2a gave it the server side both announce `PROTO_2`
(`hammer2_iocom.c:309`, `:603`). `libdmsg` reads neither field
(no occurrence of `proto_version` under `lib/libdmsg/` at the DragonFly
clone's head), so the daemon relays them unchanged, and a DragonFly
kernel reading the span closes it. That is the compatibility plan the
extension rule asks for: an old reader sees spans and nothing else, as
it does now, and a `PROTO_1` kernel reading a `PROTO_2` span closes it.

**The kernel verifies `hdr_crc` and `aux_crc` on every frame of a
`PROTO_2` connection**, because it acts on those frames. A mismatch ends
the connection with a named log line, as a bad magic does. `PROTO_1`
connections keep today's behavior, so `cluster-dmsg.sh`'s existing
readings hold. The porting document's paragraph calling this "a protocol
change weighed on its own" is rewritten with this weighing.

**A block is sent with the check code of its own bytes**, which for a
block changed in memory and not flushed is not the code its blockref
holds. A load on the host that changed it goes without the test until the
flush sets the new code; the peer's load tests. Until 1.0.182 the old code
went beside the new bytes, and a replica's `stat(2)` of a directory the
holder was writing in answered `EIO` at the wrong moment. The feed sets
the code of a modified inode, long name or indirect block on the copy it
sends; a data block's was set with its write.

**Flow control** is a window of `HAMMER2_XOPFIFO` (16) feeds per request:
the server stops at the window until a continuation frame (the request
command with `DMSGF_REPLY` clear and `CREATE` clear, on the same `msgid`)
arrives. The window bounds frames in flight on the link. It does not
bound the XOP's memory, since `hammer2_xop_feed()` grows every FIFO
rather than refusing and nothing drains a FIFO while a storage function
runs, so a reply's chains are all held before the collect, as a local
element's are. The window is enforced where it can be read, at the
client's receive: a server past the window ends the connection with a
named log line and the element errored.

## The remote element

**A remote element is a span-derived element**, as the carried comment
says. A `LNK_SPAN` with `peer_type` HAMMER2 and `proto_version`
`PROTO_2`, whose `peer_id` (the peer's `pfs_clid`) names a cluster id a
local `pmp` carries and is admitted by a `copyinfo[]` row with that
`pfs_clid`, and whose `pfs_type` is MASTER, is a candidate; a SLAVE's
span is monitored and never registered, since the only consumer of a
remote element in P8 is a quorum vote or a synchronization source and a
remote slave is neither. A per-connection registration work item, never the
server's queue, then fetches the remote PFS root (one `ipcluster`
request, the same frame shape as every reply) and registers the slot
with the root chain in hand, through
the steps a later local mount takes in `hammer2_pfsalloc()`
(`hammer2_vfsops.c:1363-1439`): `chain->pmp`, the reference, `array[j]`,
`pfs_types[j]` and `pfs_names[j]` from the root inode's data as that
path reads them from `ripdata`, with the span's `pfs_type` and `pfs_id`
checked against the root's `pfs_type` and `pfs_fsid` and a mismatch
registering nothing, `pfs_hmps[j]` the connection's device,
`pfs_iroot_blocksets[j]` from the root's data. Two steps of that path
are not taken for a remote slot: `mount_count` is not incremented,
since the device has no mount, the mount's and the unmount's loops
skipping a connection device by a test marked `XXX`
(`hammer2_vfsops.c:3506`, `:4578`), and **no sync thread is created**,
the registration in `hammer2_remote.c` not starting one. The thread would be the remote host's job for its own
element, and here it would walk its element by chains
(`hammer2_inode_chain()` at `hammer2_synchro.c:3805`, `chain_lookup` at
`:3823`, `chain_create` at `:4964`) through blockrefs that carry the
peer's real media offsets, and the first dio-hash miss would reach
`hammer2_get_volume()`'s panic, which sets the host-wide
`hammer2_device_error` and stops every device on the host writing. The
path also dereferences the chain, and a slot registered without one
would never run and would hold every collect on the PFS at
`EINPROGRESS`, so a span whose root cannot be read registers nothing,
logs once, and is retried when the connection is re-established, which
is the only retry the protocol offers: `hammer2_autodmsg()` has arms for
a span's `CREATE` and `DELETE` only (`hammer2_iocom.c:491, 532`) and
`libdmsg` sends `LNK_SPAN` only with `CREATE`, so there is no status
update to retry on. The fetch runs off the server's queue because two masters
span each other at once (the kernel spans every PFS,
`hammer2_iocom.c:577-588`), and a registration that waited on the one
thread that also serves the peer's requests would wait on a peer
waiting on it, both registrations failing at the bound. A span registers
against a `pmp` that holds an element on a block device of this host,
mounted or not. The first version of this note required a mounted
`pmp`, and the first wire run refuted it: a SLAVE alone has no master to
answer its root inode's collect, so its mount fails with `ENOENT`
(`hammer2_vfsops.c:3040-3045`, "failed to get root inode: 2"), and a
registration waiting for that mount waited for itself. DragonFly's mount
loops on that collect until a master appears; here the element comes
first and the mount follows it, which the harness reads as a SLAVE `CL`
that does not mount before the dial and does after. A remote slot on an
unmounted `pmp` would hold the `pmp` on `hammer2_pfslist` after its last
local device left, since `hammer2_pfsfree_scan()` removes only the
departing device's slots, so that function detaches every remote slot of
a `pmp` before it removes the last local one. In stage 2 a span
against a PFS mounted read-write is monitored and not registered, so the
read-only requirement holds at registration, and the mount and
`->reconfigure` hold it after, all three under `hammer2_mntlk` (the
client side section). The mount-time
`mount_count` increment for every slot (`hammer2_vfsops.c:3502-3547`)
skips a connection device by the same test as the other two sites.

Teardown is a port function, `hammer2_remote_detach(pmp, j)`, marked
`/* Linux */`: under `iroot->lock` it drops the slot's chain, clears
`iroot->cluster.focus` when that chain was the focus, as
`hammer2_pfsfree_scan()` does (`hammer2_vfsops.c:1907-1908`), clears
`array[j]`, sets `pfs_types[j]` to NONE, frees the name and the
`pfs_hmps` entry and recomputes `nchains` from the highest remaining
slot, the steps that function takes for a local device's slots
(`:1874-1919`) and nothing else of it, which freezes every thread, cleans
snapshots under `hammer2_mntlk`, syncs the PFS and remasters, and cannot
be called for one slot. It never frees a `pmp`: registration requires a
local element, and `hammer2_pfsfree_scan()` detaches every remote slot
of a `pmp` before it removes the last local one, so a detach cannot
empty a cluster, and `hammer2_pfsfree()` would in any case
assert `iroot->refs == 1` (`hammer2_vfsops.c:1699-1701`) on a mounted one;
the detach asserts that a slot remains. It runs under `hammer2_mntlk`,
the lock every walker of `hammer2_pfslist` holds (`:1237`, `:1798`,
`:2432`), and therefore never on the connection's reader thread: the
device unmount holds that lock through `hammer2_iocom_uninit()`
(`:4606`), which waits for the reader and writer threads to exit
(`kern_dmsg.c:298`), so a reader blocked on the lock would hang the
unmount with no bound. The reader queues the detach to the connection's
work item (the one registration uses). The work item takes the lock by
try-lock and requeues itself after a delay when refused, as the sync
pass tries again for a second (`hammer2_synchro.c:2125`), so a refusal
does not spin a worker through a bulkfree scan's hold, because every
caller of
`hammer2_unmount_helper()` holds `hammer2_mntlk` (`hammer2_vfsops.c:2386`,
`:6052`) and that helper both tears the connection down
(`hammer2_iocom_uninit()` at `:4606`) and may drop a slot's last chain,
so a wait there on an item blocked in `hammer2_lk_ex()` would hold the
lock the item needs. The item is one per connection, on the device
carrying the link, and holds a reference on the connection device only
while it runs; it reads the span table afresh each run, registers what
is untried and detaches what has lost its span, so a run that finds the
work already done does nothing.
The device's free flushes nothing; the connection's teardown disables
the item, delayed work, with `disable_delayed_work_sync()`
(`kernel/workqueue.c:4934` in the kernel of record), since
`cancel_delayed_work_sync()` re-enables the work on return and refuses a
requeue only while it runs, and the teardown loses
nothing by it because it detaches every remote slot itself. The
teardown runs where `hammer2_mntlk` can be taken: in
`hammer2_unmount_helper()`, which holds it, and on a `RECLUSTER` that
replaces a connection, on the ioctl caller's thread, never on the
reader.
A long holder of the lock delays a detach that long: a bulkfree scan
holds it across its synchronous sync of every PFS on the device, though
not across the pass that follows (`hammer2_ioctl_bulkfree_scan()`), and
the reader is not blocked by it. The detach runs on a span
`DELETE`, on a lost connection (`kern_dmsg.c` simulates the `DELETE`s at
link loss), and from `hammer2_pfsfree_scan()`, under the same lock,
for every remote slot of a PFS whose last local device is leaving, since a
remote slot's `pfs_hmps` never equals that device and the `pmp` would
otherwise keep a slot and outlive its last local element. Registration
pins nothing across its round trip: the work item fetches the root
holding only the connection, then takes `hammer2_mntlk`, finds the `pmp`
again by `pfs_clid` on `hammer2_pfslist` as the mount's own walk does
(`hammer2_vfsops.c:1237`), checks under the lock that it still has a
local element and is not mounted read-write, and registers; a `pmp`
freed between the fetch and the lock is not found and nothing
registers. Every inode's `ip->cluster.focus` is a copy
of the root cluster's taken without a reference
(`hammer2_inode.c:2375`); it is refreshed by the next collect and read
by no consumer between, and `RECLUSTER` no longer reads any focus (the
ioctls section). The connection's device is on no mount list: the
helper's `mount_count` accounting (`hammer2_vfsops.c:4574-4582`) skips
it by the same test, its `devvp_list` is initialized empty because
`hammer2_register_sb()` walks every slot's list
(`hammer2_ondisk.c:139-143`), and it is freed by a reference count the connection device alone
carries (`struct hammer2_dev` has none, `hammer2.h:1220-1308`, only
`mount_count` and `iofree_count`): one reference per chain allocated on
it, taken in `hammer2_chain_alloc()` (`hammer2_chain.c:183`) and dropped
where the chain is freed (`:1075`, not at `hammer2_chain_lastdrop()`'s
entry, which returns early for a chain that keeps children), two marked
lines, the link's own, dropped by its teardown, and the registration
item's, taken only while it runs.
The device's dios are not counted: a dio stays in the hash at its last
release (`hammer2_io.c:1864-1886`) and is freed by
`hammer2_io_hash_cleanup_all()` in the device's own free, as the block
device's are at `hammer2_vfsops.c:4706`, so a count on them would hold
the device forever.

The detach stops no synchronization thread, since a connection's slot
never has one: `hammer2_pfsalloc()` skips it (`hammer2_vfsops.c:1518`),
the element being the remote host's to write, whatever the P8 rule for
MASTER slots below. Before 1.0.121 a local MASTER joining a cluster that
counted a registered remote master started one there, which
`cluster-wire.sh`'s `H2_WIRE_JOIN=1` reads.

**Replies become ordinary chains of a media-less device, and
`hammer2_chain.c` is not edited for them.** The note's marked lines in
that file are listed in one place, under the test topology, so the XXX
table's count can be read against them. Each connection owns a `hammer2_dev` with no
block device, no `spmp` (`hammer2_chain_alloc()` compares the PFS it is
given with the device's `spmp` and keeps a non-`NULL` one), a dio hash,
and a handle table. A reply's chain is allocated against the device
with the peer's blockref and a synthetic `data_off`, a per-connection
handle number in 64 KiB units, never zero, with the block's radix; the
handle table maps the number to what the peer needs to find the chain
again: for an inode chain its own inode number, fetched by `ipcluster`,
and for a data or directory chain the inode the request ran under and
the chain's key, fetched by `lookup`. A handle stands for one block
version, the peer's `data_off`, which the peer's media does not reuse
while the block is live, under one of those identities: a deduplicated
block is live under two files' keys, and a refetch by the first file's
key would hand the second file the first file's current block, so a
feed whose block has a handle under another identity takes one of its
own. Two feeds of one version under one identity share a handle and
its dio, and the table grows with the versions a connection sees; it is
freed with the device, and pruning it is recorded at the definition
with the reading that would call for it. Only leaves are fed, since
`chain_lookup` and `chain_next` return leaves, so no indirect block is
ever a proxy.

**What a client refuses of a feed.** A blockref from the peer reaches
carried code that trusts the media for what the media's own writer
guarantees, so every block is checked where it enters, at the feed and
again at a refetch, since a block's check code is tested at its first
load and not after. Refused, and fed as a feed that is not a proxy,
which ends the element with `EIO`: a type other than an inode, a data
block or a dirent; a check method `testcheck` does not know, whose
default arm `hpanic`s every device on the host; a compression the
decode does not know; `keybits` past 63 or a key not aligned to it,
which the slave's pass copies into its own media and the core shifts
by; a dirent whose name is not where the media keeps it, in the
blockref up to its 64 bytes and in a block of at least its length past
them, since readdir picks one by the length; an inode block shorter
than an inode or whose name is longer than its 256-byte array; a block
whose size its radix does not give; a chain the request could not be
answered with, by its type and key: for `ipcluster` an inode of the
number asked for, for `readdir` and `scanlhc` a directory entry or an
inode, the first at or past its start key and the second in its hash
range, for `nresolve` an inode or an entry carrying an error, for
`scanall` its key range and what the scanned inode holds, entries and
inodes under a directory and data under a file, with the inode itself
only when `NODIRECT` was not asked, since the slave's pass inserts what
it is fed beneath the inode it scanned (`hammer2_synchro.c:4299-4304`);
the type is read from the slave's own inode, which never changes it,
but whether a file's data is embedded is not, since that copy is not
refreshed when the master's file grows past its inode and a rule read
from it refused an honest scan of the grown file, so the slave's insert
refuses a block beneath a direct-data inode itself, with a log line
(`hammer2_synchro.c:4885-4900`), where the carried create would take
the embedded bytes for a blockset, for `lookup` an
inode of the number asked for,
and for a read or `bmap` the data block covering the offset or
the file's own inode, which the core's lookup returns for every key of
a direct-data file, for a read only at offset 0 since the read
completion refuses an inode anywhere else (`hammer2_strategy.c:913-916`);
an errored inode is taken as the file's, since its frame carries no
number to check; a refetched block of another version than the proxy's, or whose
compression and check methods differ from the blockref the proxy keeps,
which the consumer decodes it under, or a refetched inode of another
number; and a feed of an inode or data block with neither bytes nor an
error. The inverse shape is not refused, and is a constraint on stage 3
rather than a check here: a direct-data inode fed for one the slave holds
with a blockset and blocks beneath it is copied over the blockset by the
replace arm (`hammer2_synchro.c:5324-5347`), leaving the blocks under an
inode that no longer points at them. No honest master gives embedded
data to an inode that has blocks, since the frontend only ever clears
the flag (`hammer2_inode.c:2655-2659`), so only a peer reaches it, and
only through a pass that writes, which stage 2b's read-only device
never runs; stage 3 refuses it or proves the blocks are freed before its
pass writes over the wire. An error the peer reports on a fed chain is taken only from the
media errors a chain carries, `EIO`, `CHECK` and `BADBREF`, and reads as
`EIO` otherwise, since the collect and its callers act on the other bits
as control: the sync pass restarts with no sleep on `EAGAIN`
(`hammer2_synchro.c:956-1062`), and `ESRCH` and `EDEADLK` are the
quorum's verdicts. **The element's end is judged the other way round**,
by what counts rather than by what does not: the error it feeds with its
`NULL` chain, which the quorum check reads as that master's vote, is
passed only when it is a clean end or `ENOENT`, what a master says of a
key, or `ETIMEDOUT`, which the check counts as unreachable whichever
side's bound ran out, and every other end reads as
`ENOTCONN`, the connection class decision C counts as unreachable
(`hammer2_remote_end()`). So a refusal, a server that could not take
`hammer2_mntlk` within its bound, a quiesce for the peer's unmount, a
frame this side refused, the peer's own media error and any code a later
stage adds all leave the master without a vote, and none is read as the
master having answered that the key does not exist, which with two
masters is the quorum's `ESRCH` and the collect stepping over every key
the local element holds. The thirteenth audit round found three ways a
peer's failure still read as that answer after each earlier round had
closed one, the refusal `DMSG_ERR_NOSUPP` mapped to `EOPNOTSUPP`, a frame
refused as a proxy ending the call `EIO`, and a server whose try for
`hammer2_mntlk` ran out answering with the refusal; listing the codes that
mean unreachable left every unlisted one on the answering side, and an
allowlist puts a way of failing nobody has named on the unreachable one.
The fourteenth found the two ends the allowlist did not see. A reply
closed cleanly with no end fed is an answer only from a one-chain
descriptor, after that chain, since a readdir or a scan always feeds its
end; any other such close, which a lookup whose parent the server cannot
resolve also sends (`hammer2_xops.c:922-926`), now reads as `ENOTCONN`
where it left the element counted in progress and the check at
`EINPROGRESS`. A frame this side cannot take, refused or out of memory,
ends the link, so no later key of the same scan is fed past it and read
the dropped one as absent before the call's end is seen. Two ends are
this side's own: a descriptor the element does not serve feeds
`EOPNOTSUPP` through the allowlist, no vote, and a flush or a chain
sync, which have no remote part in stage 2, feed a clean end, a vote of
success no peer gave, until stage 3 sends each as its own command. A
chain sync fed no vote until 1.0.148, and on a PFS whose only master is
remote it lost the quorum at every sync of a changed root, which
`syncfs(2)` then reported as `ENOTCONN` on a mount that wrote nothing.
A master that cannot read its own media is unreachable for that read,
which fails closed. What a peer that lies about a key is believed is the
security model's question, admission now and authentication in stage 5,
and not this one. Lever 2's range record concentrates that power: one
record at a low key, below the threshold, makes the slave skip every key
it covers, where a forged leaf misleads it about one key. The `scanall` shape guards the slave's pass, which the
wire run drives under `H2_WIRE_PASS=1`, and `H2_WIRE_RETYPE=1` reads it
since 2026-10-26: the relay turns the first directory entry the master
feeds to one of the slave's scans into a data block and signs the frame
again, the slave refuses the feed as not a proxy, the scan ends
`ENOTCONN`, that pass is unverified with the error, and the next pass
brings the slave level, the two images equal by fingerprint
(`wire-run-20261026-110048` on the lockdep kernel and `wire-run-20261026-110549` on
the KASAN kernel, 34 checks and 0 failed each). Its first run,
`wire-run-20261026-105103` with the same seed, faulted the slave's
sync thread in `hammer2_trans_sub()` under `hammer2_xop_alloc()` in a
later snapshot pass, a write to `modify_tid` at offset `0x6258` of a
`hammer2_pfs_t` no longer mapped (the oops kept as
`retype-debug-oops.txt`): the carried loop in the pass breaks on a root scan's
error other than `EAGAIN` before it drains the deferral list, the list
is the thread's, and the deferrals' inodes belonged to the snapshot PFS
the pass deletes, so the next pass's drain allocated an XOP on a freed
PFS. The pass now drains the list before it ends, marked `XXX` in
`hammer2_sync_pass()`, and the next root scan defers the same
directories again. The wire harness has five controls, two on what a feed
can answer and three on how the element ends, each read on the debug
kernel with the module built from `f126b2d`'s source (sha256
`d47e9de86433a37e`), the one the tree still builds. Under
`H2_WIRE_REKEY=1` its relay moves
the key of the first data block fed, the `bmap` of a file's first
block, one block up and signs the frame again, and the slave refuses
that feed and fails the call `ENOTCONN`, so fiemap reports the error and
`filefrag` lists no extent, every file still reading equal to the
master's (`wire-run-20261024-202905`); a check refusing nothing
would have listed the block as an extent. Since fiemap and the seek ask
`NODATA` their feeds carry no data, so the first block fed with its
data is FIBMAP's `bmap`, which the harness asks first with `filefrag -B`,
and FIEMAP then answers in the same run. Under `H2_WIRE_STRIP=1`, a
control added after those five, the relay drops that feed's data and zeroes its bytes instead, the shape a
`NODATA` scan is answered with, and the slave must refuse it as it
refuses the moved key, since a `bmap` did not ask `NODATA`. Under `H2_WIRE_DIRENT=1` the
relay turns the inode answering the first `nresolve`, the slave's stat of
a file, into a directory entry with no bytes, and the slave refuses that
feed and fails that one lookup `ENOTCONN`, every file then reading equal
to the master's (`wire-run-20261024-203028`); with `nresolve`
taking any entry, as it did before this check, the same control faulted
the slave through a null pointer in `hammer2_inode_get()`
(`wire-run-20261021-020154`). Under `H2_WIRE_REFUSE=1` the relay answers
that first `nresolve` with the refusal a server sends when it cannot take
a request, `LNK_ERROR` carrying `DMSG_ERR_NOSUPP`, and drops the real
answer; the stat fails not connected and the call ends `ENOTCONN`
(`wire-run-20261024-203326`),
where the module built before the allowlist returned the refusal as the
lookup's answer, "Operation not supported" with this one master
(`wire-run-20261021-045155`, module `77a271b1cfe20139`). Under
`H2_WIRE_STALL=5000` the slave's bound is 2000 ms and the relay holds
every frame due to the slave from the first `readdir` answer; the listing
fails not connected, both `readdir` calls end `ETIMEDOUT`, the sooner
after 2048 ms, and every file read after the stall equals the master's
(`wire-run-20261024-203151`). Under
`H2_WIRE_END` the slave lists an empty directory of the master's and the
relay rewrites the closing frames of the listing's two `getdents` calls,
two because the first has emitted `.` and `..` and the kernel returns
those rather than its error. With `aborted` their error becomes
`ABORTED`, what a server ends a request with while its unmount drains
it, and with `noeof` their error and EOF flag are cleared, a close with
no end fed; both read the listing not connected and both calls ending
`ENOTCONN` (`wire-run-20261021-152315` and `-152437`). With every end
passed through `hammer2_remote_end()`
unchanged, `aborted` fails the listing with `ABORTED`'s own "Interrupted
system call" (`wire-run-20261021-060728`, module `fd5c139bf73fb324`), and
the module before the fourteenth round fails `noeof` with "Operation now
in progress", the element counted in progress
(`wire-run-20261021-060606`, module `28bd2123661a311e`). Under
`H2_WIRE_END=lost` the relay sets the closing frames' byte count
instead, a closing feed carrying a chain, a shape the protocol gives no
meaning; the slave does not take it and ends the link at that frame
(`hammer2_remote.c:1940-1941`, `:2037-2043`), as it does for any frame it
cannot take, so no later frame is fed past the key the lost one held,
and the second call's request never reaches the wire, ending `ENOTCONN`
at the slave with no frame; the listing fails not connected, the first
`readdir` carrying the lost path's `EIO` and ending `ENOTCONN` with no
`readdir` ending otherwise, and the slave lists nothing afterwards,
thirty-seven frames relayed and one rewritten
(`wire-run-20261021-153331`, module `d47e9de86433a37e`, read again as
`wire-run-20261025-000853` under the check that reads the first line, 22
checks and 0 failed); the module built with that one refusal removed
takes the forged close as a clean end, lists the empty directory with rc
0, has both closes rewritten since the link survives and reads every
file after (`wire-run-20261024-230225`, module `ec6bca42546a0c44`).
Under `H2_WIRE_END=onefed` the relay rewrites as `noeof` does, but the
slave lists the 300-entry directory through `getdents64` with a 32-byte
buffer, room for one 24-byte entry, so every `readdir` asks for one
entry and each rewritten close follows one fed chain, the shape the
descriptor rule above was written for; the element reads both such
closes `ENOTCONN` by its own log line, and the listing completes over
302 entries with the dots, since each call has emitted its one entry
before the end is judged and the kernel returns the entries written
rather than the error, so the reading is the element's and not the
caller's (`wire-run-20261024-230420` and `wire-run-20261025-000727`,
module `d47e9de86433a37e`, 30 checks and 0 failed each); the module
before the descriptor rule, whose exemption keyed on the count, took
each such chain as the answer with no end fed and printed no such line,
the one check of 30 it fails (`wire-run-20261025-001017`, module
`09eeb032d2850ebe`, the tree at `1b9f739`; an earlier run of it,
`wire-run-20261024-230103`, fell under a harness whose onefed check
could not pass and is read for its line count alone).
What is not checked is what the media does not constrain either:
an inode's other fields, a data block's content and a directory's
entries are the peer's, as a local volume's are whoever wrote it.
That includes content that reaches a warning: a compressed block whose
length word or stream does not decode (`hammer2_strategy.c:433`, `:441`,
`:557`) and an inode with no links (`hammer2_inode.c:1115`) each warn
once through `WARN_ONCE` and fail the read with `EIO` or answer one
link, as the same bytes on a local volume do. A host booted with
`panic_on_warn` therefore admits a peer only on the terms it mounts a
volume it did not write, trusting the writer. A frame's shape is the
other kind: an inode fed for a read past a file's base is a frame no
honest peer sends, and the range check refuses it before the read
completion's warning sees it (`hammer2_strategy.c:913-916`). So is a
directory entry answering `nresolve` or `lookup`: both callers read the
answer as an inode (`hammer2_inode.c:1683-1684`, `:2936`), and an entry
with its name in the blockref has no data, so the read is through a
null pointer, a fault rather than a warning. The local storage
functions never feed one, since `nresolve` resolves its entry to the
inode (`hammer2_xops.c:365-370`) and `lookup` runs on the PFS root,
whose children by number are inodes.

**A block only the peer holds has no address here.** `bmap` answers
with the offset of the local element's block, and a remote element has
none to give. The XOP's offset is whichever element ran last, which
may lack the block or hold an older one, so the address is the focus's
own; with a remote focus it is taken from a local element the quorum
check matched to the focus by key and `modify_tid`, and a file or a
block no local element matches reports no physical address: fiemap marks its extents
`FIEMAP_EXTENT_UNKNOWN` and FIBMAP returns 0, as for a hole
(`hammer2_bmap_offset()`). The plain wire run drives the case with no
local element, its slave held empty. The matched case is driven under
`H2_WIRE_PASS=1` since 2026-10-26: the slave's device stays writable,
its pass copies the master's `CL` through the element, and `fiemap` of
the 512 KiB file then reports one extent with no `unknown_loc`, the
slave's own block (`wire-run-20261026-015358` on the lockdep kernel
and `wire-run-20261026-015707` on the KASAN kernel, 31
checks and 0 failed each). A local element holding an older copy of
the block is driven under `H2_WIRE_STALE=1` since 2026-10-26, by the
hold the pass mode gives it: the pass refuses on a device opened
read-only, so after the copy the slave's `ROOT` and `CL` unmount,
ending the link, its `ROOT` mounts again read-only, both sides dial
again by their rows, and the master rewrites the 512 KiB file's first
block. The slave's image then differs from the master's by that one
data block, two fingerprint lines at one inode and key; `fiemap` of the
file reports its first block `unknown_loc` and its other seven at the
slave's own addresses, the local chain of the first block older than the
focus by `modify_tid` and matched to it by none, and a file the master
left alone reports the slave's address for every block; and the digest
the slave reads is the master's new one (`wire-run-20261026-101910` on
the lockdep kernel and `wire-run-20261026-102423` on the KASAN kernel, 38 checks and 0
failed each). A local element holding the inode and lacking the block
is not driven by a run. Two kept runs before the pass mode existed had the
pass copy the master's tree into the slave over the wire,
`wire-run-20261020-200029` and `-203127`, on uncommitted code before
`4aab1d3`; the first shows the direct-data insertion described above,
ending in the flush's depth limit, and the second ended in a circular
locking report, so neither is a reading of the pass. `341671d`'s
message says no run has driven the pass over the wire, which those two
contradict; the first readings of the pass are the two runs above.

The reply's data is copied off the reader thread into the frame, and
the feed stashes it on the handle before it locks the new chain; the
lock's `load_data` reaches the device's `hammer2_io_getblk()`, which
takes the stash, so the first load costs no round trip. The block then
lives in a `hammer2_io_t` whose `buf` field, the form the port already
has for "the block when the page cache had no folio for it", holds it,
served by `hammer2_io_data()`. `hammer2_io_putblk()` frees `buf` at the
dio's last drop (`hammer2_io.c:1864-1881`), so a proxy kept past its XOP
(the retire's ccache, `ip->cluster` through `hammer2_inode_repoint()`,
the registered root) has no data, and **a later load refetches**: the
device's read looks the handle up and issues one request under the
bound. The refetch fills the block and nothing else: the proxy keeps the
blockref it was fed, and a load after the first does not test the check
code again (`hammer2_chain.c:1368-1381` tests it while
`HAMMER2_CHAIN_TESTEDGOOD` is clear or the device is in error). Until 1.0.182 a block the peer had
rewritten since was taken for the old one, and another proxy that found it
under the handle tested it against the old check code and failed a healthy
block; now the handle's own version is taken and no other. A
handle the peer no longer resolves reads `EIO` through the path
`load_data` already has (`hammer2_chain.c:1323-1329`).

No operation is meant to need one. The carried `hammer2_inode_get()` gives
up the block it has read while it waits for the inode's lock, which costs a
local volume nothing; here it was a round trip, and with the link gone in
between the caller read through a chain with no data. Since 1.0.182 it holds
the block to its return. `H2_LEASE=replica` had 27 to 50 refetches a run
before that and its check now wants none.

**The round trip holds no dio lock and no hash lock.**
`hammer2_io_alloc()` runs under `iohash_lock` exclusive and
`hammer2_io_hash_lookup()` takes `dio->lock` under it, so a wait inside
the DIO layer would hold `dio->lock` for the round trip while a second
thread on the same handle waited for it holding `iohash_lock`, which
serializes every DIO lookup on the device for a round trip. The
connection device's read path therefore fetches before it touches the
hash: `hammer2_io_getblk_conn()` looks the dio up and returns a GOOD one
at once, takes a reference on one that is not GOOD and drops its lock,
performs the fetch with no DIO lock held, and only then enters or
relocks the dio and fills it; a dio another thread filled meanwhile
keeps its block and the fetched one is freed. Two threads refetching one
handle send two requests; sharing one is recorded at the fetch with the
reading that would call for it. That is the object-based `(inode,key)`
API the carried comment describes, in the DIO layer, and refetch is the
normal path rather than the upgrade. So `load_data`, `unlock`,
`drop_data`, `lastdrop`, the ccache and `repoint` all run the carried
code unchanged. The dispatch between the block-device and handle forms
is in `hammer2_io.c` at three sites, each marked `/* Linux */`: the entry
of `hammer2_io_getblk()`, which every read, quick read and create goes
through; `hammer2_io_alloc()` before `hammer2_get_volume()`
(`:290-294`), where a miss on the media-less device must never reach
the volume lookup's panic; and the last drop, where a dirty block on the
device is refused rather than written through a `bdev_file` it does not
have. A fourth site is outside the DIO layer: `statfs` took the first
non-NULL `pfs_hmps` and would have read the connection device if a
remote slot ever preceded the local ones, so it takes the first slot on
a block device, `hammer2_pfs_first_bdev()` (`hammer2_vfsops.c:4057`),
the pick the remote-row ioctls and `RECLUSTER` share. A chain being
created (`hammer2_io_new()`, the `INITIAL` path) is refused on the
device with `WARN_ONCE` and reads `EIO`, since proxies are never created
locally and no write is sent to it in stage 2. One dispatch sits above
the DIO layer: `hammer2_xop_start_except()` calls the descriptor's
storage function per slot (`hammer2_admin.c:708-712`), and the marked
test there runs `hammer2_remote_xop()` first, which answers for a slot
whose `pfs_hmps` is a connection device, read under the root inode's
cluster spin that the registration and the detach write it under, and
feeds the closed-connection code for a slot holding a proxy whose device
is no longer the slot's. A frontend path that looks at every slot's
device without that lock (`hammer2_pfs_in_error()`,
`hammer2_remote_has_slot()`, `hammer2_pfs_bdev()`) reads the slot and
the device inside one RCU read section, and the connection device's
memory is freed a grace period after its last reference
(`hammer2_remote_dev_free()`); `H2_WIRE_SLOTHOLD` is the reading. The
synchronization pass asks whether its source's slot is a remote element
the same way (`hammer2_pfs_slot_is_conn()`) where it copies the
element's blockset without `hammer2_mntlk`, under which a slot is
detached before its device can go, and takes the device its stale
delete acts on from one read of the slot through `hammer2_pfs_bdev()`;
no run holds the pass at either. A chain with data and no `dio` was the first
shape considered and is not one the core allows:
`hammer2_chain_drop_data()` panics on it at the first last unlock, which
the collect's advance reaches on the first two-entry `readdir`. The
device is counted by its chains, the link and the work item while it
runs, and freed after the last, not at disconnect, because the ccache
and `ip->cluster` hold proxies past the XOP and past the connection.
A caller that frees proxies and then goes on using the device counts
itself first: `hammer2_pfs_delete_byname()` frees a snapshot's PFS and
then sends SNAPDEL on the snapshot's device, and once the link has
ended that PFS's chains are the last proxies, so it takes a reference
while the PFS still stands and drops it after the SNAPDEL;
`H2_WIRE_SNAPHOLD` is the reading, by the pass's own delete after a
second dial and by the unmount's delete of a snapshot the pass could
not. A delete the lock refused to any other holder, a mount or a PFS
create on any device, has no unmount behind it. The pass records the
snapshot's cluster id before the delete that may free it and, ahead of
its next test for a source, deletes a recorded snapshot under a try of
the lock, on the device `hammer2_pfs_dev_byclid()` finds it on; a lock
still held puts the pass off. The name would not do: every pass's
snapshot has the one name, and two slaves of one label share it.
`H2_WIRE_SNAPHOLD=refuse` is that reading with the link up. Ahead of
the test for a source, a pass that finds none, the link being down,
deletes it too, rather than leaving it to the unmount's cleanup. The
connection device is not freed then: it keeps the link's reference
until `hammer2_remote_conn_end()`, which a second dial or the teardown
runs, and is freed at that end as for any link. `H2_WIRE_SNAPHOLD=refusecut`
reads both, the relay hanging the pair up after the refusal with no
dial after it. The record is the thread's, so a thread
that ends with it unread leaves the snapshot until its device's
teardown: a `pfs-delete` of the element itself holds `hammer2_mntlk`
while `hammer2_pfsdealloc()` stops the thread, the pass the stop ends
is refused the lock for its own delete, and the thread then exits.
`hammer2_pfsdealloc()` freezes the thread and runs
`hammer2_sync_snap_cleanup()` before the stop, as the device's teardown
does; `script/sync-elem-delete.sh` reads it.

A pass holds its source snapshot's PFS from the snapshot to its own
delete (`pass_hold` in `struct hammer2_pfs`), and
`hammer2_pfs_delete_byname()` answers `EBUSY` for a held PFS as for a
mounted one. Before it, a `pfs-delete` of `<pfs>.h2sync-src` on the
master's device during a local pass found the name and freed the PFS
the pass was scanning; `cluster-sync.sh` under `H2_SYNC_SRCDEL=1` drives
that delete inside the pass. The pass's own deletes drop the hold
first, and the end reads the snapshot's device and cluster id before it
does, since a delete by name may free the PFS once the hold is gone.

Who may follow a slot of `pfs_hmps[]`, in one place, with `hammer2.h`
carrying the same rule beside the predicates. A slot is written under
`hammer2_mntlk`, and a remote element's also under the root inode's
cluster spin. A reader holds `hammer2_mntlk`; or reads the slot and
its device inside one RCU read section; or holds the cluster spin and
takes a reference before letting it go; or is an ioctl reading slot 0
of its mounted PFS, which no connection's device occupies, a remote
element registering above the local ones and a pass's proxy snapshot
taking no mount; or holds a chain, which counts its device.

**Alternatives recorded and declined.** A `NULL` slot with a side table
for the remote state fails at `hammer2_admin.c:637`, which never runs it,
and at `hammer2_cluster.c:313`, which counts it in progress forever. A
chain-owned data buffer with `dio == NULL` fails at
`hammer2_chain.c:1101`. Both are what a reader of the plan expected to
work, and both were refuted on the cited lines before any code.

## The server side

The reader thread never runs chain code. Each device has one ordered
workqueue, `hammer2_remote.c`, which is the design's service thread in
Linux's own form: one request runs at a time per connection, the reader
queues each HM2 request to it as a work item, and the connection's end
is a drain of that queue rather than a thread's lifecycle. A request
runs the local backend for the local element it names (the XOP's
storage function on the local chain for that slot alone), feeds one
reply frame per chain, honoring the window, and closes the transaction
with the element's final error. **The server resolves the request's
inode without an XOP.** The request names the inode by number; the
server resolves it with `hammer2_chain_inode_find()`
(`hammer2_chain.c:6548`), the nresolve hardlink arm's own path: it tries
`hammer2_inode_lookup()` (`hammer2_inode.c:807`),
which finds an inode already in memory and takes no dependency, and on
a miss finds the inode's chain by `hammer2_chain_lookup()` under the
local root, the PFS's inode tree keyed by inode number. The storage
function then runs on a server-side inode handle, a `hammer2_inode_t`
outside the inode hash holding that chain in the slot, its cluster set
in place since `hammer2_inode_repoint()` is the inode file's own, which
`hammer2_inode_chain()` reads under `cluster_spin` (`:617-641`, "The
inode does not have to be locked"), and the handle is dropped as any
inode is. `hammer2_inode_get()` is not used,
since it needs a collected XOP on the parent and that XOP takes the
dependency. The proof obligation, listed function by function in stage
2a's record, is that each read storage function reads nothing of `ip1`
but its cluster slot; the call sites are
`hammer2_xops.c:141, 173, 323, 920, 1031` and `hammer2_strategy.c`'s read. One of them indexes by slot:
`nresolve`'s hardlink arm calls `hammer2_chain_inode_find()` with the
request's `clindex` on the server's own `pmp` (`hammer2_xops.c:369`),
which reads that `pmp`'s inode at that slot (`hammer2_chain.c:6582`), so
the handle's slot is the server's own index for its element, never the
requester's. **The server takes no inode
dependency.** When this was written every XOP slept with no bound on any
other in flight on its inode, the ports' rule and since removed; what is
left is `xop_sem`, taken by the XOPs that change a tree. A server
that took either would form a cycle across hosts: A's XOP on inode X holds
A's dependency while it waits on B, B's on X holds B's while it waits on
A, each server's queue sleeps in the test, and every other request on
both connections queues behind them until the bound breaks the cycle
and reports a healthy cluster as unreachable. The read commands of
stage 2 run under the chain locks the storage function takes itself,
shared, which is what every XOP that only reads now runs under. A modifying command is outside stage
2's set and is answered `DMSG_ERR_NOSUPP`; how the protocol note
serializes them against the inode dependency is that note's.
A request names its PFS by cluster id, and the server serves a mounted
PFS with an element on the connection's device, found on
`hammer2_pfslist` under `hammer2_mntlk`, which the request then holds
until it is answered: `struct hammer2_pfs` carries no reference count
and `hammer2_pfsfree()` asserts the root inode's, so the lock every
mount, unmount and pfs-delete takes is what holds the PFS, and a request
runs in milliseconds. The lock is taken by try-lock within the bound,
since the unmount holds it while it waits for the server's queue to
drain and a blocking take there would wait on the unmount waiting on it;
a bulkfree scan holds it across its synchronous sync of every PFS on
the device, so a request started during that sync fails at the bound if
the sync outlasts it (not measured). A request that does not get the lock, at the
bound or because the request or the connection ended while it tried, is
answered with its transaction's closing frame carrying `ETIMEDOUT` or
`ABORTED`, and its log line says which, since neither says anything of
what the device holds; the peer reads both as this master unreachable.
The cost runs the other way too: a request holds the lock through its
window waits, so the bound is one deadline for the whole request, from
the start of its service to its closing frame, and every window wait
runs to what is left of it. A bound re-armed per window let a peer
continuing just inside it hold `hammer2_mntlk` for as many windows as
the scan has, about three and a half hours for a 20000-entry `scanall`
at ten seconds a window of sixteen. So a peer holds the lock for the
bound plus the storage function's own run, which the deadline does not
interrupt: for a read, a length the peer chooses by the inode it names;
for a snapshot command, the PFS flush and any stale snapshot's delete,
whose length the host's dirty state sets and whose timing the peer
chooses (over the kept guest logs of 2026-12-23, 14,437 snapshot requests with a
median of 16 ms, three over five seconds and the longest 10,039 ms), and one
that outlasts the peer's bound is kept and answers its next request, since
1.0.182, where it had been deleted and taken again and a source with as much
to write each time could never answer inside the bound; during which a mount, unmount, pfs-delete or bulkfree on
the host waits and the synchronization thread's try-lock fails and its
pass is skipped to its next cadence; the bound is the host's protection
against that peer, and stage 2b's measured default is what sets it. A
request for any other PFS is answered `DMSG_ERR_NOSUPP` and logged, and a
request arriving while the connection closes is answered
`DMSG_ERR_LOSTLINK`. A request for a command outside the stage's
set is answered the same way; the set is a property of the descriptor,
the eight read descriptors of the command table in stage 2 and never
the call's `HAMMER2_XOP_MODIFYING` flag, which the slave's pass sets on
its own source scans (`hammer2_synchro.c:1843`, `:3598`, `:3757`,
`:4631`) and which would refuse them. A peer that stops continuing holds
the connection's queue only to `remote_timeout_ms`, which the server's
window wait and its try for `hammer2_mntlk` share with the client side's
bound below. The queue closes with the connection: admission and
queueing run under one lock, so a quiesce that sets the closing flag
under it refuses every later request and its flush covers every earlier
one; a reconnect closes and drains the queue before the message core
replaces the connection, and the new connection's peer reopens it by
announcing `PROTO_2`, on the reader that admits, since no request is
legal before that announcement and a reopen on the ioctl's thread could
follow a valid first request; the device's teardown closes it for good
and drains it before the message threads are stopped and frees it after
they are gone, since the reader may deliver a frame until then, and an
announcement read during the teardown reopens nothing. A
request in flight at an unmount closes its transaction before the
simulated `DELETE`s run, and
an unmount with a remote peer silent completes through the ten-retry
shutdown `cluster-dmsg.sh` already reads.

## The client side

The remote storage function sends the request and waits on its state with
a bound, since a wait with no exit wedges an unmount. The bound is the
module parameter `remote_timeout_ms` beside `sync_snapshot`, ten seconds
since stage 2a built it as the server's bound, its default set from the
round trip stage 2b measures. It covers the whole reply
transaction from request to its `DELETE` and is not re-armed per frame: a
peer trickling one frame inside each bound would otherwise hold a sync
pass, whose freeze is acknowledged only at the top of the thread loop
through a `thr_wait` that sleeps in `hz*60` steps with no exit, and the
unmount with it. Until the peer's `DELETE` the bound is tested before a
queued frame is taken, so a peer that keeps the next frame queued
whenever the client asks is timed out like one that sends nothing. After
it the reply is complete and the peer has nothing left to send, so the
frames are consumed to the end whatever the consumer's own time, and a
master that answered in full is never counted unreachable for the time
the slave took to take its answer. Before the `DELETE` the bound does
count the consumer's time, `hammer2_xop_feed()` included, so an honest
reply that needs more than the bound to arrive fails: a scan of more
entries than the link carries in ten seconds reads its master as
unreachable on every pass and copies only the keys fed before it. On
the relay with no delay a 255-entry `readdir` took 19 to 21 ms on the
debug kernel (`wire-run-20261021-040812`'s `H2 REMOTE` lines), about
12000 entries a second, so the bound fails a single reply near 120000
entries at that rate and far fewer on a slower link. The pass therefore
asks in pieces, since 1.0.182. Its `scanall` carries a limit in the
request's `nmax`, 4 MiB with a chain counted as 16 KiB at the least, so
64 blocks or 256 entries; the storage function stops past it and lowers
the XOP's `key_end` to the last key it covered; the closing frame's
`rkey` carries that key; and the pass compares both sides up to it and
asks again from the key after. Each request has the whole bound to
itself, so a file of any length copies over a link that carries 4 MiB
inside it. Neither host holds more than a piece of a file for one scan,
where a scan to the end had held every block of it. The client takes the
key only from a clean end after at least one feed and not below the last
key fed: a slave destroys what it holds under the key and was not fed,
so a lower one is a scan that contradicts itself and reads as `EIO`. A
peer that knows no limit feeds the whole range and closes with
`HAMMER2_KEY_MAX`, which reads as a scan that ended. Until 1.0.182 the
obligation stood here as a sentence and nothing tracked it. A lease
replica that needed more than ten seconds for one file began it again on
every pass, never verified, and every `fsync` on the holder answered
`ETIMEDOUT`; no data was lost. A timed-out element feeds `HAMMER2_ERROR_ETIMEDOUT`
(`hammer2.h:335`), which the errno map returns as `ETIMEDOUT`
(`:2627-2628`), and retires normally; a connection that closes fails every
request pending on it at once with the same code. The aborted path at
`hammer2_admin.c:714` is not reused for this: it passes the POSIX
`ECONNABORTED` where `hammer2_xop_feed()` stores a `HAMMER2_ERROR_*`
bitmask, so 103 decodes as `EIO` at the first bit; the line is
upstream's (line 1227 of its `hammer2_admin.c`) and is recorded for
`doc/upstream/` staging in stage 2 with the check that directory
requires. The wait sits inside the element loop, which runs each element to
completion in slot order, so a remote element blocks every later slot
for the round trip, and an XOP that changes a tree blocks every other
such XOP on its inodes with it; a remote master registered after a local slave runs last
by construction. That cost is measured in stage 2b against the local
pass. **A silent loss is detected within the bound, not at the next
request.** `kern_dmsg` has no keepalive: `LNK_PING` is sent only to
unstick the reader at teardown (`kern_dmsg.c:306-314`) and is otherwise
only answered (`:1214-1222`), and a span carries no status (C10), so a
partition that drops frames and keeps the socket would be seen only
when a request timed out. A `PROTO_2` connection carries a second work item for the
keepalive alone, delayed work that neither the registration and detach
item nor a server busy in a request can hold up; it sends `LNK_PING`
every half of `remote_timeout_ms` as a `CREATE|DELETE` transaction with
a state callback, since the carried kernel answers no one-way `PING`
(C15) and a transaction without `DELETE` would leak a state per ping,
takes the reader's `DMSG_ERR_NOSUPP` reply as the answer, and when one
goes unanswered for the bound ends the connection by the reader's own
shutdown path (`KILLRX`, `kern_dmsg.c:144-155`), never by the teardown,
which disables the items and would wait on itself. That is what
`hammer2_remote_keepalive()` does since 2026-10-26, armed by the peer's
`PROTO_2` announcement on both ends of a link and stopped by the same
disable the registration item gets at a reconnect or the teardown: one
ping outstanding at a time, stamped when sent and cleared by the
callback's `DELETE`, real or simulated; a tick that finds the stamp a
bound old prints `HM2 peer silent for N ms, ending the link`, sets
`KILLRX` and shuts the descriptor down under the message lock, and
re-arms nothing, the reader's exit having set `KILLRX` for every later
tick to read. The link's end then reaches the element as its span
deleted, and a request sent after it is refused at once with
`ENOTCONN`: `EXITNOACC` is set, and the request is made under its lock.
The relay reads it under `--silence-on NAME` (`cluster-wire.sh`'s
`H2_WIRE_SILENCE=1`): the lookup of a name the master lacks is answered,
and from that answer's closing frame on every frame both ways is
dropped with the sockets open, so nothing is in flight when the frames
stop and only the keepalive can see it; the control built with
`HAMMER2_NOKEEPALIVE` arms no item and must read the silence at the
next request's bound alone, the request ending `ETIMEDOUT` in the
element's line while the caller reads `ENOTCONN` under both, a
timed-out element being no answer. The stall control passes the link's own
frames and holds the HM2 ones, so what it reads stays the request's
bound on a link the keepalive keeps alive, where a stall of everything
for 5000 ms under a 2000 ms bound would now end the link first. The
numbers are in the verification record's stage 2b entry. The reply printed `RCVMSG` on every frame,
debug-gated with the span table under 0x0100; at the wire run's rate
that print overran the guest's log ring and took the registration line
with it, so it has its own bit, 0x0400 (`hammer2_iocom.c:346`), one
marked line; "reachable" below means "answered within the
bound", and a write that arrives between the loss and its detection is
the protocol note's, named as such in the matrix.

**In stage 2 a PFS with a remote element is read-only at the VFS.** A
remote element registers on a PFS mounted read-only or not mounted at
all, so the property rests on three checks under one lock: registration
refuses a PFS mounted with `pmp->rdonly` clear, the mount refuses `rw`
while a remote slot exists, and `->reconfigure` refuses `rw` the same
way, taking `hammer2_mntlk` around its test and its write of
`pmp->rdonly`
(`hammer2_vfsops.c:4475-4493`; the read-only write at `:4452` takes no
lock, since it only restricts; the order `s_umount` then
`hammer2_mntlk` is the unmount's at `:6052`),
since without the lock a remount could pass its test, registration
install a slot, and the remount then clear the flag. That is Linux's
own refusal: `write(2)`,
`chmod`, `truncate` and every create return `EROFS` before a folio is
dirtied or an XOP is built (a mapped write cannot reach `page_mkwrite`
on a mount opened read-only), so nothing reaches
`writepages` and no page is left under writeback. A dispatch-time
refusal in the XOP layer was the first shape and is not the design: a
strategy write ends its folios only inside its storage function
(`hammer2_strategy.c:4342`, `:4357`, `:4357`), so a refusal before it
would leave every buffered write under writeback until unmount, and the
buffered writes and attribute changes dispatch no XOP at all
(`hammer2_vnops.c` starts one at `:130`, `:529`, `:916`, `:1134`, `:1134`,
`:3039`, `:3126`, `:3437` and `:4488`), so they would have returned 0 and lost
the update at the next `inode_chain_sync`, which clears `MODIFIED`
before it starts and on error only prints (`hammer2_inode.c:2682-2706`).
The slave's pass writes its element through chain calls and its own
flush (`hammer2_synchro.c:4973`, `:4973`, `:5142`, `:5251`, `:804-859`,
`:2353`), which a read-only superblock does not refuse, and it needs the
device open for writing: the open mode is the first mount's
(`sb_open_mode()`, `hammer2_ondisk.c:147`, `:197`), so stage 2b mounts
B's `ROOT` read-write before its `CL`, as `cluster-sync.sh` mounts
`ROOT` today. A `CL` mounted alone opens its device read-only, and the
port's bios do not consult the file's mode (`hammer2_ondisk.c:1090-1098`;
the block layer tests the device's own read-only flag and not the open
mode, `block/blk-core.c:565-582`, so a writable disk opened read-only
draws no warning at all), so a pass on it
would write silently to a volume whose mount-time recovery never ran
(`hammer2_vfsops.c:2680`); the pass therefore refuses to run while
`hmp->rdonly` is set, with a log line, and that line is stage 2b's
control. `rw` through `->reconfigure` is refused by the port's own test while a
remote element is registered on a PFS that is not a lease member
(`:4475-4481`), since the carried remount otherwise accepts ro to rw
(`:4482-4489`); a lease member's remount asks for the term instead, and
the election detaches every remote slot before it clears the flag
(`doc/LEASE_PROTOCOL_DESIGN.md`, section 4). A write let through by
a failed mount flag would run the local slave's storage function first
and modify its chain, the remote element, which serves no modifying
descriptor, would feed its end as `ENOTCONN`, the check would return
`ENOTCONN` with this one master unreachable, and the slave's created
chain would flush with no master agreeing. `EIO` at
`hammer2_cluster.c:441` is reachable only with a quorum. The mount
becomes writable only under the protocol a later note settles.

**The slave's pass over a remote master takes its source from the
master.** The default pass snapshots its source on the source element's
device (`hammer2_synchro.c:2114`, `:2192`), and `hammer2_pfs_snapshot()`
takes `hmp` from `pfs_hmps[clindex]` (`hammer2_ioctl.c:1327`): on the
connection device, where a create is refused, that would be at best a
pass that copies nothing and at worst its assertion that the modify
succeeded. So two commands past the 21 descriptors, built 2026-10-26,
have the master take the snapshot on its own device: `SNAPSHOT`
(`DMSG_HM2_SNAPSHOT`, index 21) carries the snapshot's name as the
request's aux and the cluster id of the PFS, the master deletes a stale
snapshot of the name as the local pass deletes a crash's, takes the
snapshot by the body the local pass uses (`hammer2_pfs_snapshot()`
under `hammer2_mntlk`, the PFS flushed first), records the name against
the link, and feeds the snapshot root's chain with the snapshot's
transaction id on the closing frame (`dmsg_hm2_feed.tid`); `SNAPDEL`
(index 22) deletes it and forgets it. Indices 23 to 25, LEASEREC, LEASETERM and VERIFIED, are the lease note's (`doc/LEASE_PROTOCOL_DESIGN.md`, "As built"). The server takes a name under the
pass's suffix alone, so a peer cannot have a PFS of its choosing created
or deleted; `SNAPDEL` deletes only a name the link recorded, answering
any other as nothing there, so a peer cannot delete a crash's leftover,
which the next `SNAPSHOT`'s stale delete takes, or another pass's live
source; and it serves an unmounted PFS by that suffix alone, so the
snapshot's reads are answered by the same path as a mounted PFS's and no
other unmounted PFS of the device is reachable whatever cluster id a peer
names. The served snapshot is not limited to the link's own: a snapshot
is named by a fresh random cluster id fed only to the link that took
it, and it is a past state of the PFS the admitted peer already reads
whole, so reading another pass's source, were its id known, exposes
nothing the peer lacks, and the limit is not built. The name is the source PFS's with the suffix, one per source per
device, as the local pass names its own, so a device serves one pass
from a given source at a time: a local slave's pass on the master's
device and a remote slave's over its one link would each take the
other's live source for a stale one and delete it, and what each pass
reads after that no run has driven. A second pass per source is the
trigger for a name that carries the requester, the slave's `pfs_fsid`,
and this note is where that decision is recorded.

A snapshot can come late. The master writes out what the PFS holds before
it takes one, inside the bound of the one request, and a master with more
to write than that takes answers a peer that has given up. Until 1.0.182
the peer's next request deleted the finished snapshot and began again, so
a master with as much to write each time was never copied. The snapshot
is kept now while the peer has asked for nothing by its id, and the next
request of the same name, source and data term is answered with it, older
by that much than one taken for the request. The pass is exact for the
cut it was given, and the pass after it takes the rest.

On the slave, the pass asks for an element on a
connection device by `hammer2_remote_snapshot_take()`, with the mount lock
let go while it waits, and that registers the fed root as the local
snapshot is registered, by `hammer2_pfsalloc()` under the lock taken
again, a PFS of its own by the snapshot's fresh cluster id with the
proxy as its one element, so the pass reads it through the carried XOPs
unchanged and every read goes over the wire under that id; the root is
taken only as a snapshot of the requested name, of type MASTER and
subtype snapshot, since a peer could feed any inode. The thread deletes
it as it deletes the local one, by name on the snapshot's own device
(`hammer2_synchro.c:2966`), where `hammer2_pfs_delete_byname()` frees
the PFS here and sends `SNAPDEL` by the snapshot's cluster id
(`hammer2_ioctl.c:1136`) instead of unlinking under a super-root; a delete
the lock refuses is the next pass's to make, or the unmount's cleanup's,
and both find the snapshot's device by its cluster id since the
element's slot may no longer name the link. A link that ends leaves the thread's snapshot PFS to the
thread (its one slot is the link's and the device dead under it, so the
pass reads `ENOTCONN` and the thread frees it), and leaves the master to
delete what the lost link left at the link's end, under the lock the
teardown's caller holds. The remote element's blockset, which no flush
on the slave writes, is refreshed from the master's root as the pass's
first read answered it, so the idle test holds over the wire: measured
on the first run, with the blockset left at its registration value a
quiet master that had changed once was snapshotted every pass. The
`snapshot_source` criterion is read over the wire by `cluster-wire.sh`
under `H2_WIRE_PASS=1`, with `initial_convergence` and
`incremental_convergence`; `interrupted_resume` over the wire is the
disconnect mid-pass the matrix names, read since 2026-10-26 under
`H2_WIRE_CUT=disconnect`: the relay ends both connections at the close
of a `scanall` call inside the pass, the slave detaches by the span's
deletion with its pass unverified and its target kept, every pass in the
gap finds no quorum since the slot is empty and `pfs_nmasters`
unchanged, and after both sides dial again the first pass verifies on
that target, with the master's snapshot of the cut pass deleted at the
master's own dial (`wire-run-20261026-130726` on the lockdep kernel and
`wire-run-20261026-130037` on the KASAN kernel, 36 checks and 0 failed
each). The slave dials read-only and starts the pass only once the
link's readings are taken, since a pass that began 2.5 to 4 s after the
element registered let the cut race the readings and the mount of `CL`.
`crash_recovery` over the wire is a power cut of either guest inside
the pass, read since 2026-10-26 under `H2_WIRE_CUT=slave` and `=master`.
It supersedes this note's first reading that the criterion is read
locally: with the master on another host the source is remote at the
restart, and the snapshot the pass reads sits on the other host's media,
so a cut on one host of two is a case the local run cannot reach. The
master's `CL` takes 5000 more files, and the host destroys the cut guest
once the slave's pass has updated 1000 inodes with its snapshot read
and no verdict. After a slave cut the image is clean by `fsck_hammer2`
and holds the target the pass took; the master's keepalive ends the
link, the master keeps the link's snapshot until the slave's next dial
and deletes it there, and the slave's recreated thread keeps the target
and takes none. After a master cut the image is clean, the slave's
keepalive ends the link, the in-flight `scanall` ends on its own
deadline, the element detaches by the span's deletion and the pass ends
unverified, and every request the pass sends after the link's end is
refused at once. In both, the pass after the dials verifies on the kept
target, five more files reach the slave, and the images are equal by
fingerprint and by every digest warm and cold; the run ids are in the
verification record's entry. One cut image held the source snapshot by
name, in a run whose slave then hung at its redial on a defect since
fixed and never asked for a snapshot, and no cut image since has, so
the restarted master's deletion of a stale source at its first
`SNAPSHOT` is unexercised.

The reply path's own faults are read since 2026-10-27 under
`H2_WIRE_CUT=loss`, `dup`, `reorder`, `trail` and `late`. The relay
counts the slave's `scanall` calls inside the pass and, from the Kth on,
faults the last feed of the first call with 2 to 15 feeds, a reply's
only partial window: it drops the feed, sends it twice, sends it after
the call's close, sends a copy after the close in the same write, or
delivers a copy as the first frame of the next `scanall` call with the
msgid rewritten and the header signed again. Before the sequence checks
of the frame section, a lost feed and a feed taken from the previous
call each left the slave verified and unequal to its master, and a
repeated feed was refused with the link left up; those readings are
taken under `HAMMER2_NOCLIENTSEQ`, which compiles the checks out. With
the checks, the slave ends the link at receipt with the line its check
prints, `closed a reply short` for `loss` and `reorder`, `out of
sequence` for `dup`, `another call's feed` for `late` and `after its
reply closed` for `trail`, and the readings of the disconnect follow:
the detach by the span's deletion, the pass unverified with its target
kept, the gap without a quorum, and after both dials a pass that
verifies with the images equal by fingerprint and digest. A `trail`
copy may instead find its call's state gone and do nothing, and the
pass then runs on and can verify before the relay hangs the pair up;
three of the four `trail` runs on the fixed module took that path, and
the fourth ended the link with `after its reply closed`. The run ids are in the
verification record's entry, and no run printed a KASAN report.

## The quorum protocol: what the carried core imposes, and the decision taken on it

The completion plan's rule stops a decision that changes distributed
commit semantics at a design note with alternatives and what each would
have to prove. Seven audit rounds of this note tried four shapes of
that decision against the carried code and refuted each on cited lines,
and what they established is not another shape but the set of facts any
cross-host commit on this core has to respect. They are listed first,
each with the line that holds it, because every candidate below is
judged against them and because the next design starts from them
rather than from the design document alone.

- **C1. The flush propagates `modify_tid` by maximum, per host.** A
  parent's `modify_tid` is raised to the largest child written back and
  never lowered (`hammer2_flush.c:1026-1028, 1083-1084`, upstream's lines 1018
  and 1066); two hosts flush on their own schedules, so an inode chain,
  an indirect block or the root reads two tids on a healthy cluster
  between one host's flush and the other's, and a maximum cannot show a
  missed transaction below it. The format's own comment calls
  `modify_tid` a cluster-level identifier that is "not propagated"
  (`hammer2_disk.h:611-617`), and the carried synchronizer depends on
  the propagation the code does anyway.
- **C2. Carried helpers modify a parent at the transaction's tid for
  its blockmap alone, on a schedule the host's flush sets.**
  `_hammer2_chain_delete_helper()` (`hammer2_chain.c:4088`) and
  `hammer2_chain_rename_obref()` (`:4049`) take that branch when the
  child is, or was before the rename's delete, `BLKMAPPED` (`:6257`,
  `:2455`; the rename's `obref` is filled only by the delete helper's
  blockmapped arm, `:4145`, and `:4048` asserts the flag is already
  clear), that is, already flushed into the parent on that host; `hammer2_chain_create_indirect()` modifies
  the parent at the transaction's tid when it splits a full blockset
  (`:4300`), and whether two hosts split at the same transaction depends
  on the parent's block table as each host's flush has laid it out,
  which no round measured. So any stamp taken at
  `hammer2_chain_modify()` moves with the flush schedule too, and
  `update_tid`, the field the format reserves for the cluster
  (`hammer2_disk.h:613`, `:654`, written by no tree), would need those
  sites excluded and, stamped at creation as a protocol would, still
  meets C8 and C9. The caller set is the semantic index's
  (`find_referencing_symbols` on `hammer2_chain_modify`, repeated until
  its count stopped moving at the per-file counts `grep` gives): nine
  sites in `hammer2_xops.c`, two each in `hammer2_ioctl.c`,
  `hammer2_synchro.c` and `hammer2_strategy.c`, one in
  `hammer2_vfsops.c`, the freemap's and bulkfree's on freemap chains,
  the flush's at mtid 0, and the thirteen in `hammer2_chain.c` itself.
- **C3. The core has no undo.** A modify copies the chain in place
  (`hammer2_chain.c:2016-2079`); a delete has modified the parent and
  removed the blockref before any protocol step could refuse it; only a
  create can be dropped. A commit protocol that applies at prepare
  cannot abort a modify or a delete with the media and the memory as
  they were.
- **C4. Inode numbers are a per-host counter.** `pmp->inode_tid` is
  seeded at attach (`hammer2_vfsops.c:1411`) and advanced by
  `hammer2_trans_newinum()` (`hammer2_flush.c:257-261`) from the VOP
  (`hammer2_vnops.c:694`); the flush writes it into the root's
  `pfs_inum` (`hammer2_flush.c:937-938`). Two coordinators issue the same
  inode numbers, and `hammer2_xop_inode_create()` answers the second
  `EEXIST` on every host (`hammer2_xops.c:1297-1300`).
- **C5. The frontend's inode is not refreshed by a chain commit.** A
  participant's `ip->meta` is written by its own VOPs and written back
  whole by `inode_chain_sync` (`hammer2_xops.c:1781`), so a commit that
  changed the chains under an inode on another host leaves this host's
  in-memory size, mode and times stale and its next sync overwrites the
  other's. `hammer2_inode_repoint()` moves chains, not meta.
- **C6. Elements run to completion before the collect, which waits on
  nothing and re-feeds nothing** (`hammer2_xop_start_except()` runs each
  storage function and retires it in the caller, `hammer2_admin.c:708-712`;
  the collect's comment at `:1075-1081` says so); a proxy's fields are its
  feed frame's. A visibility rule that asks the collect
  to wait for a peer's apply has no feed to wait on.
- **C7. The collect skips a key the check returns `ESRCH` for and ends the
  scan in `ENOENT`** (`hammer2_admin.c:1089-1107`, carried), and `readdir`
  ends on any collect error at the position it reached
  (`hammer2_vnops.c:552-554`), but for an `EDEADLK` at or past the chunk's
  `rkey`, which ends the chunk (`:546-551`), and maps the scan's final `ENOENT` to
  success (`:634-636`), so a key the check steps over vanishes from a
  listing that otherwise succeeds, and any other collect error ends the
  listing from that position on. Until 1.0.92 it skipped `EDEADLK` too, so
  a key held at two tids vanished the same way; it now fails that key,
  and the check returns `EDEADLK` also for a key some masters hold and the
  rest do not (decision C).
- **C8. PFS roots are stamped from each host's super-root counter at
  creation** (`hammer2_ioctl.c:791`, `:798`), and a mount-time repair of
  a mis-flagged root re-stamps its `mirror_tid` on one host, keeping
  `modify_tid` (`hammer2_vfsops.c:3395-3396`), so two roots of one
  cluster differ on `modify_tid` and `mirror_tid` from birth, and a
  stamp a protocol took at `hammer2_chain_modify()` would differ there
  too.
- **C9. The slave's pass re-stamps an inode copy at the replace with the
  master's propagated tid** (`hammer2_synchro.c:3616`, `:4685`, `:5251`),
  and it snapshots its source on the source element's own device
  (`:2114`, `:2192`; `hammer2_ioctl.c:1265`), which for a remote source is
  the master's, taken at the pass's request by the snapshot command.
- **C10. A span carries no status update** (the only `LNK_SPAN` arms
  are `CREATE` and `DELETE`, `hammer2_iocom.c:491`, `:532`), so a
  connected master learns nothing the protocol does not send it, and a
  fence or an outcome one coordinator holds is held by that coordinator
  alone until it is carried.
- **C11. Storage functions read host-local inode state**:
  `hammer2_xop_inode_create()` takes the parent's compression and check
  methods from the in-memory inode (`hammer2_xops.c:1323-1324`), so the
  same request can produce different chains on two hosts.
- **C12. A read-only state set at run time does not stop a writer
  already holding a descriptor.** The kernel tests `sb_rdonly` at
  `open` and in the path calls through `mnt_want_write`, not on the
  `write(2)` or `ftruncate` path (`fs/open.c:170` tests only
  `FMODE_WRITE`), and the port's own arms test `pmp->rdonly`
  (`hammer2_vnops.c:676`, `:867`, `:1025`, `:1253`, `:1918`, `:2421`,
  `:2846`, `:3809`, `:5279`), which a mount sets (`hammer2_vfsops.c:2992`) and only a remount
  (`:4452`, `hammer2_vfsops.c:4489`) or a lease member's grant
  (`hammer2_remote.c:6448`) rewrites;
  with it set, `fsync` returns 0 before the sync without reading the
  mapping's error (`hammer2_vnops.c:2709-2710`), and with it clear
  `fsync` syncs the inode and commits (`:2720-2762`). ext4 sets
  no `SB_RDONLY` at run time for this reason, keeping its own flag
  (`fs/ext4/super.c:794-801`); the port's one run-time flip sits inside
  `->sync_fs` with `s_umount` held (`hammer2_vfsops.c:5940`).
- **C13. Dirty data at the moment of a loss reaches the local master's
  media.** A strategy write runs the local storage function before the
  collect (`hammer2_strategy.c:4315-4317`), an inode sync clears
  `MODIFIED` and on error only prints (`hammer2_inode.c:2682-2706`), and
  the unmount's three syncs run on any superblock
  (`hammer2_vfsops.c:6064-6067`), so what was dirty when the quorum was
  lost is flushed to the local media with no peer agreeing, and C3 says
  it cannot be taken back. Fail-closed on the media under a loss is a
  property of the write path's design, not of a flag.
- **C14. A read served from the caches never reaches the quorum
  check.** Cached folios, the dentry cache and the in-memory inode
  answer `read`, `stat` and `getattr` (`hammer2_vnops.c:5183`) with no
  XOP; only an uncached lookup and `readdir`, which is an XOP per call
  (`:448`), reach the check. "A read under quorum loss" means those.
  Since 1.0.182 a pass that brought something new sends the cached ones
  to the check too, once each (`doc/LEASE_PROTOCOL_DESIGN.md`, "What a
  member keeps in memory").
- **C15. The carried kernel answers no one-way `LNK_PING`.** The
  receive path builds its switch from `msg->state->icmd`
  (`kern_dmsg.c:1205`), which is zero on `state0`, so a bare `PING`
  falls through to `hammer2_rcvdmsg()`, which ignores a one-way message
  and answers a transaction `DMSG_ERR_NOSUPP` (`hammer2_iocom.c:385-398`).
  A keepalive is either a transaction whose refusal is the answer, or
  one marked arm there.

### A. What PREPARE and COMMIT are in chain terms, and who coordinates

The state model asks for explicit transaction states, `NEW`, `PREPARING`,
`PREPARED`, `COMMITTING`, `COMMITTED`, `FLUSHING`, `DURABLE`, with
`ABORTED`, `FAILED`, `REQUIRES_REPLAY` and `REQUIRES_RESYNC` beside them,
and says a transaction's final state is not inferred from one packet.
Five candidates, with what each met.

1. **The client drives every master through XOPs and
   `hammer2_cluster_check()` decides**, the carried hard-block form over
   the wire. Precedent: the local two-master shape `cluster-quorum.sh`
   measures. Must prove: nothing, it is what exists. Fails: Dillon rules
   it out for networks because a client that loses a master
   mid-transaction leaves masters out of sync without their knowing; the
   local master's storage function modifies its chain before the check
   runs, so with the peer gone the created chain stays and flushes
   whichever code the check returns, the fork `partition` must not show;
   and C1 makes the check itself disagree on inode chains between two
   hosts' flushes. It stays the measured baseline of stage 3's first run.
2. **The receiving master coordinates a two-phase commit, prepare being
   the modification applied to a chain flagged off the flush.**
   Precedent: Dillon's "masters will run a 2-phase commit amongst
   themselves". Refuted by C3: no abort for a modify or a delete, the
   "dies during prepare" cell could not hold both media unchanged, and
   the aborted tid would flush into the root; a prepared chain is also
   visible to a reader on its host.
3. **The receiving master coordinates, prepare being an intent held in
   memory and applied at commit in tid order.** Precedent: the state
   model's `PREPARED` as a state no chain has entered. It removes the
   undo problem and was refuted on the rest: C4 (two coordinators
   collide on inode numbers), C5 (a commit on one host leaves the other
   host's inode stale and its next sync overwrites the commit), C6 (no
   way to make a commit visible on every host at once, since the collect
   cannot wait for a peer's apply), C11 (the same intent applies
   differently), and C10 for the fence it needed, which one coordinator
   held and the others did not; in a two-master cluster that fence is
   always held alone.
4. **P9's durable record and a write path that applies commits to the
   frontend.** The prepare is a record with a media home (a format
   extension, designed under the first rule), the coordinator allocates
   inode numbers for the cluster or each master owns a disjoint range
   written into the root, a commit applied on a host refreshes that
   host's in-memory inode from the committed chain, every master applies
   in the same order, a committed transaction becomes visible on a host
   only when the record says every master has applied it, and the stamp
   compared by the check is written by the protocol's own apply, not by
   `hammer2_chain_modify()`. Must prove: each of C1 to C11 by a control
   that turns the answering mechanism off, and the record's home against
   the media rule. Fails: it is more than P8 and P9 as the roadmap splits
   them, and none of it can be read until stage 2's remote element runs.

5. **One writer per PFS under a lease, replicated by P7's pass.** Per
   PFS one master holds a write lease with a term; only its host mounts
   the PFS writable, every other master's host is read-only unless it
   holds the lease, which is stage 2's read-only mount generalized. In
   P8's term clients mount at the holder and the replicas' hosts mount
   the PFS for the pass alone, since a replica's own reads would run the
   quorum check across its lagging element and the holder's (C1 applies
   to exactly that comparison), and forwarding a write from a replica
   needs a VOP-level command with a reply carrying the holder's inode
   number and errno, which the wire format does not have (the VOP space
   has no command, and the inode number is allocated at the receiving
   VOP, `hammer2_vnops.c:694`); both are Dillon's "a client can submit
   modifying operations to a single master"
   (`DILLON_HAMMER2_DESIGN_2015.md:729-731`) and both are the protocol
   note's to add, with their cost. The other masters
   run P7's pass against the holder over stage 2b's snapshot command, in
   the slave direction, which reverses decision B's "no thread for a
   MASTER" for that direction only; within one term every compared tid
   comes from the holder's counter and the pass stamps the replica from
   the source (`hammer2_synchro.c:1133-1135`, `:4685`, `:5251`) where it
   replaces, so C1 and C8 do not arise within a term, and one frontend
   with no forwarding means C3, C4, C5 and C11 do not arise while that
   frontend is the only one; replicas serve no reads of their own in
   P8's term, so C6 does not arise. The holder's own mount must hold its
   element alone for the per-key check, so that a read at the holder
   never compares against a lagging replica, and nothing in stage 2's
   registration keeps it so: registration admits any span whose
   `pfs_clid` matches, and `pfs_nmasters` raised to the on-disk count
   starts a thread on the holder's own slot with three masters
   (`hammer2_vfsops.c:1454`, `:1483-1522`), so the holder's refusal of
   elements in its term, and the membership change a demotion makes on a
   live mount, are obligations below; the quorum under 5 is the
   majority that acknowledges a pass, and decision C's `ENOTCONN` is
   what the stage-2 shape reads, a read-only mount whose cluster holds a
   remote master element, not what the holder's mount reads. C2 remains: the pass's inode
   insert and its destroy arm run at mtid 0 (`hammer2_synchro.c:4300-4303`, `:4109-4110`,
   `:4964-4987`), so the delete helper's and the split's stamps on a
   replica carry no source tid today, which is the first obligation
   below. An
   `fsync` on the holder returns when a majority including the holder
   has stamped at or above that flush's tid, Dillon's phase-2 mode.
   Failover: a majority persists term plus one durably, one field in
   `copyinfo`'s reserved space (`hammer2_disk.h:522`), a change of
   stated meaning under the first rule as `remote_pfs_type`'s is; the
   new holder is the member of that majority that is furthest along,
   which cannot be read from a tid the flush moves (C1 applies on a
   replica alone after a pass that kept a block, the status record's
   row on the kept block under a raised inode), so the election reads a stamp
   the pass would write on verification and the flush does not,
   `update_tid` being the format's candidate (decision B), which no tree
   writes today and whose stamping must first answer C2, C8 and C9; a replica refuses a source with a
   lower term; the old holder's unacknowledged writes are discarded by
   demoting it and letting the pass overwrite it. With two masters the majority is both, so losing either halts
   writes: fail closed (S1), and C10's two-master case is unavailability
   rather than a pretended fence. The demotion of a live holder is its
   hardest obligation and is unsolved here: a holder that lost its lease
   still has open descriptors and dirty folios (C12, C13), so "one
   frontend" holds only once it has stopped writing and the pass has
   overwritten it, and the mechanism that stops it is the shutdown
   state decision C names, raised by the loss of the term. Must prove:
   that demotion, read by a holder cut off mid-write whose media the
   pass then overwrites, and which the carried pass cannot do yet: the
   pass that overwrites the demoted holder runs on the demoted holder's
   own host with the PFS still mounted (the thread is per mount and per
   slot, `hammer2_vfsops.c:1483-1522`), that mount's frontend outlives
   the term while descriptors are open, its `MODIFIED` inodes are
   written back whole by the carried sync the pass itself calls on its
   mount (`hammer2_synchro.c:2353`, `hammer2_inode.c:2682-2706`), which is
   C5 on that host and moves a carried line to stop, and the snapshot pass keeps a slave chain it
   reads as newer at three arms (`hammer2_synchro.c:3706`, `:4167-4182`,
   `:4042`), which a demoted holder's writes, stamped from its own
   counter, will be whenever that counter ran ahead, and decision B's
   raise cannot order them, since tids never carried to the majority are
   never raised past: the ordering across a term, by term or by a
   demotion pass that disables the keep arms, is an open obligation; the pass's insert and
   destroy arms carry the source's tid so C2's three sites stamp the
   replica as the source was stamped, which today's pass does not do;
   the pass deletes chains the source lacks, its guarded arm under a
   snapshot (`:4041-4113`) included; which `copyinfo[]` row of a
   three-master PFS holds the term and how the election's messages
   travel (C10) and reach the volume header before the acknowledgment;
   the term is read before any write after a mount; the reserve check
   counts the free space of master slots alone
   (`hammer2_vfs_enospace()`, `hammer2_vfsops.c:3644-3655`) and a
   connection device's volume header is zeroed, so a remote master reads
   0 free and every create through a PFS with one is refused `ENOSPC`
   before it runs, which stage 2b's read-only gate control met first and
   worked around with a `chmod`; the master's free space reaches the
   slave by a span field or a request before the first write; the holder's mount
   admits no element in its term and the demotion adds the new holder's
   as a membership change on a live mount; the pass stamps `update_tid`
   on verification, after C2, C8 and C9 are answered for it, so the
   election has a stamp to read. Fails: it is one writer and
   not Dillon's concurrent multi-master commit; an `fsync` costs one
   pass; a format field changes meaning; and it needs the snapshot
   command and a write-capable wire pass before its first reading.

**Decision: 5, as the stage that builds 4.** Three candidates were
refuted on the code. 4 is where Dillon's design ends and where this
port's ends too, and it cannot exist without the transaction log Dillon
himself made "a separate development task"
(`DILLON_HAMMER2_DESIGN_2015.md:779-781`), a media-format record, an
inode allocation that is the cluster's and not the host's (C4), and a
frontend refreshed by a remote commit (C5), none of which can be built
or measured before a remote element runs. 5 needs one durable field,
reuses P7's pass and stage 2's element as its instruments, is a line of
Dillon's design, and everything it builds is a prerequisite of 4: the
durable term is one field of the record of membership and last agreed
commit that S1 to S3 need (decision B), the write-capable pass against
a master is what P9's reintegration of a stale master needs, and the
snapshot command over the wire is P7's in any case. What 4 later
discards is 5's shape and not its parts: the single writer and the
lease, replication by the pass, clients mounting at the holder alone,
the acknowledgment that costs a pass, and the election by stamp. So 5
is the first stage of 4 as far as its parts go, and it is taken here as
the next
step with 4 as the row after it, inside the delegated work, since an
order of work is not a choice between ends. A sixth shape, closing P8 on
stage 2 with a read-only remote master and a remote slave and moving
the write quorum to a row of its own, was weighed and declined: it ships
replication sooner and builds nothing of the quorum, a shim rather than
a stage. The detailed protocol of 5 is designed in its own note over
stage 2's running remote element, where C5, C6 and C11 are measured to
confirm they do not arise under it and where the number 5 stands or
falls on, the cost of one incremental pass over the relay, is a reading
rather than an estimate; stage 2b builds its snapshot command and its
write-capable pass in that order because 5 is the direction. That note is `doc/LEASE_PROTOCOL_DESIGN.md`; where it departs from this one (the election reads a level kept in the term's `copyinfo` row and leaves `update_tid` unwritten; the carried inode sync on a demoted holder is left running under its rule 2), it says so, and it governs. One
measurement can change the order before any code and needs only the
local fleet, as a new arm of `cluster-sync.sh`, since today it times a
convergence and an idle window and not one pass
(`:1148`, `:1174`) and builds volumes of its own: a volume of the million-tree size, one file
changed, and one snapshot-form pass (the create, the verify rounds and
the delete) timed against the thread's cadence of 5.12 s, which a
phase-2 `fsync` already waits out; a pass longer than the cadence makes
that `fsync` unusable as a default, and the next step is then the
latency question rather than the wire. Stages 1 and 2 need no part of this and proceed.

**The measurement is read, and the next step is latency.** On
`h2release-7.3` with a module of the source `1a92eac` committed (the record says how that identity is read), one file of the tree
rewritten on the master and the slave returned, three times a run, one
snapshot-form pass took 32976, 32784 and 32768 ms on a tree of 1,000,000
files (`cluster-run-20261027-023051`) and 3799, 2826 and 2511 ms on one
of 100,000 (`cluster-run-20261027-024915`), against 5120 ms; each of the
six timed passes verified in two rounds, and both runs ended with the
slave equal to its master, 26 checks and 0 failed. For a one-file change
the pass follows the tree and not the change. Each of the six ran three
root scans: the root, its rescan once the changed directory's deferral
drained (`hammer2_sync_pass()`, `hammer2_synchro.c:956-973`), and the
second verify round's. A pass with no deferral runs one fewer, as the
settle pass before the first change did, and each further verify round
adds one. A root scan walks every inode the PFS indexes, 1,001,003
iterations at the million; there each of the nine timed scans spent 2.7
to 2.8 s before its `START_SCAN` and 8.0 to 8.5 s merging. The same gap
precedes the stamp passes' scans of the live root, where no snapshot
element exists. Its cause was read at 100,000 files (1.0.63): the
elements' storage functions run inline to their end inside the XOP
start (`hammer2_admin.c:695-711`), 206 to 218 ms of each 0.76 to 0.89 s
scan there, before the merge reads its first entry; the FIFO doubles
rather than blocking (`:938-944`), so it holds every chain of the root
when the merge starts. When the thread survives to its next cadence, as after the
settle pass and the third change but not after the first two, which an
unmount followed, a verified pass is followed by one stamp pass that
scans the live root once more, 7.1 and 11.2 s at the million, and the
idle passes after it scan nothing. A 100,000-file run on `h2debug-7.3` read 33.2 to 33.7 s
(`cluster-run-20261027-022323`), the same total at a tenth of the tree,
which is that kernel's cost per iteration: the two release runs on one
kernel are the reading, the debug run is not. A line through the two
release means crosses the cadence near 160,000 files on this guest, an
estimate from two sizes. A phase-2 `fsync` that waits for a pass is
therefore not a default on a PFS of the million-tree size, and the
lease's acknowledgment, which waits on the same pass, inherits its
latency; the lease protocol note takes the pass's cost as its first
question, before the wire.

### B. Membership, epoch and stale rejection (S1 to S3)

**Membership is settled where the research settles it.** Today
`pfs_nmasters` is the masters a mount can see plus an on-disk field no
tree writes at creation (`hammer2_vfsops.c:1443-1465`), so a master cut off
from its peer has a quorum of one and the `partition` cell forks.
Candidates: (1) the masters visible, as carried; (2) the `copyinfo[]`
rows whose `pfs_clid` matches the PFS and whose `remote_pfs_type` is
MASTER, so a configured peer that is unreachable raises the quorum rather
than leaving it; (3) a written on-disk `pfs_nmasters` set by the
administrator. (2) reads an on-disk field documented as "probed direct
remote PFS type" (`hammer2_disk.h:514`) as configured membership, a change
of stated meaning recorded under the first rule. Its proof obligations:
the `pfs_clid` filter, without which ROOT and every snapshot on the
volume would read quorum 2 with one master visible; and that a master's
own synchronization pass never runs against a quorum it cannot meet,
since `hammer2_vfsops.c:1492` skips the thread only at `pfs_nmasters <=
1`, and the pass for a MASTER target excludes its own slot
(`hammer2_synchro.c:3779-3780`), reads `EINPROGRESS` with two masters
and exits (`:3875-3877`), copying nothing today in any tree
(`cluster-quorum.sh` counts threads at `:219` and has never measured
a pass). **In P8 a MASTER element gets no synchronization thread**: the
creation at `hammer2_vfsops.c:1492`, which today skips a MASTER slot only
when `pfs_nmasters` is at most one, skips every MASTER slot, one marked line with `DEFER(P9: reintegration of a
stale master)`, and `cluster-quorum.sh`'s check at `:893`, which asserts
two support threads as its only witness that `pfs_nmasters` is 2,
inverts to assert none and takes a new witness, a `hammer2_debug` print
of `pfs_nmasters` after `hammer2_pfsalloc()`'s count
(`hammer2_vfsops.c:1463-1464`), read from the klog as the harness reads its
other counts. A SLAVE's thread is unchanged on its host. **Taken:
(2) with both obligations.** Membership alone does not make a partition
fail closed: it gives the protocol a quorum to miss, and the protocol is
decision A's.

**`REMOTE_DEL` is a membership change made on one host**, which lowers
that host's quorum; it is the act the `partition` control uses to make a
fork, so under (2) it is a protocol operation the protocol note makes a
transaction, and until then the harness uses it only as that control.

**Level, epoch and the stale master are the protocol note's**, and this
note records what they cannot be. A master's level cannot be read from
any tid the flush moves (C1, C2, C8, C9): the root's `modify_tid`, the
modified chain's or its parent's, and a stamp taken at
`hammer2_chain_modify()` were each tried and each read two values on a
healthy cluster. A fence held in one coordinator's memory is not a
fence (C10): a three-master interleave with one restart left two masters
equal on a per-PFS commit measure with different applied sets, and in a
two-master cluster the only other master is the one being fenced. An
epoch derived from in-memory state is lost with every host, and the
all-restart case then falls back on media tids, which C1 excludes. So S1
to S3 need a durable record of membership and of the last agreed commit,
which is the record candidate 4 names and P9's extension provides, and
that record would also have to define the field the check compares;
`update_tid` is the format's candidate for it, and C2's three sites, C8
and C9 are what any stamping of it would have to answer first. Until that note, a master whose PFS is unmounted on its host
is offline: the server answers requests against an unmounted PFS
`DMSG_ERR_NOSUPP` and the registering side treats that as not available.
The Lamport raise the earlier rounds designed stands as a fact about any
future protocol: `pmp->modify_tid` is a per-PFS counter whose
`hammer2_trans_sub()` returns the value before the add
(`hammer2_flush.c:171`) and which is raised past the root's block table at each element's attach
(`hammer2_vfsops.c:1395-1398`) and past the root's tid at the mount (`:3025-3026`), so a participant that applies a carried
tid raises its counter to that tid plus one by compare-and-exchange, or
issues it twice.

### C. The errno of fail-closed

The three check codes map to `EINPROGRESS`, `ESRCH` and `EDEADLK`
(`hammer2.h:2597-2641`), and the collect turned `ESRCH` and `EDEADLK` at
the end of a scan into `ENOENT` (C7). Since 1.0.92 `EDEADLK` fails the
collect and reads as `EIO`, and only `ESRCH` still ends as `ENOENT`. With fewer than `nquorum` masters
agreeing the check returns at `hammer2_cluster.c:392-425`, before pass 3,
and `RDHARD` is set for a MASTER only in pass 3 (`:479-480`), so there is
no carried read of a local focus under quorum loss: today a `lookup`
under it reads `ENOENT`, "no such file", and a `readdir` reads empty.
Reads are already closed, with the wrong errno, and the state model
allows a local read only where the original semantics allow it and stale
data cannot be presented as current, which is Dillon's soft-master mode
and not a P8 mode. The handoff asks for one deterministic user-visible
value when a quorum cannot be formed. Candidates: the carried codes as
they fall out, which is `ENOENT` for reads and `ENOENT` or `EDEADLK` for
writes; `ENOTCONN` for no quorum reachable and `EIO` for a reachable
quorum that disagrees on media; `EAGAIN`, which the sync thread already
uses for its own retry and would be read as that. Precedent: NFS returns
`EIO` for a server it cannot reach by default and `ETIMEDOUT` under
`soft`. The design for `ENOTCONN` is independent of decision A and is
settled here: the check counts masters whose slot is absent or errored
with the connection class (`ETIMEDOUT`, the closed-connection code) and
returns a new `HAMMER2_ERROR_` bit, mapped to `ENOTCONN`, before the
`ESRCH`/`EDEADLK` split, so a read under quorum loss is `ENOTCONN` and
not "no such file". A remote element's every other way of ending
without an answer is put into that class where it is fed, so the check
needs no list of them (the remote element and the server above); the end-of-scan path that counts a `(NULL, error)`
master as agreeing (`hammer2_cluster.c:329-334`) excludes an unreachable
one. An absent master is counted against `pfs_nmasters`, which nothing
lowers (`hammer2_vfsops.c:1454-1464` only raise it) and which the detach
keeps: a detached slot is NONE and the check's passes never see it
(`hammer2_cluster.c:235-247`, `:284-293`), so a detach that lowered the
count would send the read back to today's `ESRCH` and `ENOENT`. The
errno is settled for the reads that reach the check and for nothing
else. A read served from the caches never reaches it (C14), so
the deterministic value is the uncached lookup's and `readdir`'s, and
the cell reads those with the caches dropped. Writes under a lost quorum
are the protocol note's: the check runs in the collect after every
element's storage function has run (C6), a refusal at XOP dispatch would
leave a strategy write's folios under writeback for good and would miss
the buffered writes that dispatch no XOP (the stage-2 paragraph records
both), a read-only state set at run time stops no writer already holding
a descriptor and makes `fsync` return 0 (C12), and what was dirty at the
loss reaches the local media regardless (C13). Each of those was a
design in an earlier round of this note and each was refuted on its
line, so this note records them as the facts the write half has to
answer. Linux has the mechanism those facts leave room for, and it is
not a flag on the superblock: a shutdown state of the kind ext4 and XFS
keep (`EXT4_IOC_SHUTDOWN`, `XFS_IOC_GOINGDOWN`, `fs/ext4/ioctl.c:868-878`,
`fs/xfs/xfs_fsops.c:451-475`), a flag of the port's own tested where
those two test theirs: every VOP that modifies, since the port's
create, unlink, rename, link, setattr, fallocate and time update modify
local chains before the collect (C6), `open` and `mmap` (row 8 made the
reads the port's own wrappers, `hammer2_vnops.c:4095`, and the mmap hook
on the kernel of record is `.mmap_prepare`, `:4099`, both refused
whatever the mode, as ext4 refuses), `write_iter`, `page_mkwrite`, `writepages`,
and the reads, which both refuse after a shutdown (`fs/ext4/file.c:138`, `fs/xfs/xfs_file.c:277`)
so that a cut-off holder never serves cached data as current; `fsync`
never returns 0 after the shutdown, as neither does (`fs/ext4/fsync.c:134`
returns `EIO`; `fs/xfs/xfs_file.c:95-100` returns the writeback's error
or `EIO`), and never the mapping's error alone, since a mapping
written locally before the loss is clean and would answer 0 for a write
no majority holds. The entries are in `hammer2_vnops.c` and
`hammer2_strategy.c`, which are the port's files and not carried
(`doc/README.status.md`, the origin table), so the refusals move no
carried line. What the state cannot do is take back what was dirty at
the loss (C13), nor stop the carried sync writing a `MODIFIED` inode's
meta back whole (`hammer2_inode.c:2682-2706`, a carried file); under
candidate 5 both are the demotion's problem, answered by the pass
overwriting the demoted holder. The lease note's rule 2 is the answer: whatever that sync writes after the loss carries a tid above the new holder's cut, and the demotion pass replaces it with no carried line moved.
Stopping the sync, which does move one, is the fallback if the stalled-writer cell shows a write the pass does not remove (`doc/LEASE_PROTOCOL_DESIGN.md`, section 7). It stays hard in full only under 4. The shutdown state is therefore the
protocol note's to design as part of 5's demotion, with the constraints
above as its acceptance list, and this note designs nothing of it. Must prove, for the settled half:
the value is the same from every uncached read for the same cluster
state, read in the `quorum_loss` cell from `cat` and `ls` after the
caches are dropped and from a `stat` of an uncached inode, which stage
2's read-only remote element can already read. The `EIO` of disagreement
depends on what disagreement is, which is decision A's protocol: the
errno map has no `pmp` (`hammer2.h:2603-2604`), the collect's skip (C7)
would hide a disputed key and `readdir` would end at it, so where the
mapping lives and what it must never fire on is the protocol note's.
**Taken: `ENOTCONN` for an uncached read with no quorum
reachable, settled now; the write half, and `EIO` for a reachable
quorum that disagrees on media, with their mechanisms deferred to the
protocol note under C12 and C13.** The read half's `EIO` is built for
local masters at 1.0.92 (`doc/README.porting.md`, "A key the masters
disagree on"): `hammer2_cluster_check()` returns `EDEADLK` for a key some
masters hold and the rest do not, neither side a quorum, as for a key
held at two tids, the collect fails it at its key, and the errno map
gives `EIO`. It does not fire on a key only a slave holds or one a
quorum lacks, and a master that ended on an error counts on neither
side. At 1.0.93 two changes narrowed it: a block a strategy write has put
on one master and not yet the next is run again rather than failed, and
where a master ended on an error and another holds the key without a
quorum the check returns that master's own error in place of `EDEADLK`.
The first is now the order: an XOP that changes a tree holds a per-inode
`xop_sem` for write across its elements, and the read, `bmap` and the
seek's scan run once more under its read side, an `EDEADLK` there being
final. A block write that can run one element holds the read side too,
there being no second element for it to be ahead of. The lookups rerun by their target since 1.0.95, and the unlink
holds its target's order across its collect (`doc/README.porting.md`,
the same section). What a disagreement is across hosts stays decision A's.

### D. The acknowledgment modes and MESI over the wire

Dillon's four client modes are fully async, phase-1 ack, phase-2 ack and
flush, selected by `sync` and `async` mount options the port already
parses. Candidates: all four in P8; phase-2 ack only; phase-1 ack as the
default with phase-2 under `sync`. Precedent: Dillon makes phase-2 the
`fsync` default "which at least guarantees that a network failure after
that point will not disrupt operations issued before the fsync". Must
prove: S5, that no client observes a transaction as committed
inconsistently with the mode it mounted with, read by a write and a
power cut between the phases. The cache sub-protocol over the wire (MESI,
S6 and S7) is named by one matrix cell and by no exit criterion.
**Recommendation: phase-2 ack as the default and the only mode in P8**,
async and phase-1 refused with `EINVAL` on a PFS with a remote element
until the mode is measured, the `async` option the port parses untouched
on every other mount, and the mode itself re-read by the protocol note,
since it fixes a write acknowledgment that candidate 5's pass implies, and
MESI over the wire deferred to its own step with its trigger named: the
first two-mount workload that reads stale data the quorum allowed.

## The security model

The handoff's section 19 lists what must be defined before remote cluster
functionality is exposed. Each item, and where the answer lives:

| item | answer |
|---|---|
| peer authentication | kernel TLS through the handshake upcall on the socket `RECLUSTER` or `cluster_fd=` hands in, PSK, requested by the intake, and required of every intake only when the module parameter `cluster_tls_required` is 1; it is 0 by default, so a plaintext intake is admitted unless the parameter is set (the TLS link section; a `copyinfo` row flag waits for 3.1; x509 is deferred there with its reasons and trigger); a peer is admitted only by a key serial the intake listed; no frame is read before the handshake completes, since the reader starts after it; `tlshd` holds the key material and the kernel only serials, DragonFly's boundary kept; built (1.0.74 to 1.0.79) and read on one guest at 1.0.75, between two guests at 1.0.78, and under the two-host pass at 1.0.80 (`wire-run-20261103-111156` on `h2debug-7.3tls`, `wire-run-20261103-113404` on `h2kasan-7.3tls`), a wrong key refused at both ends |
| peer identity | the span's `peer_id`, on a TLS link admitted only when it is a cluster id the intake bound to the key serial the handshake reported, the link's record holding both (stage 5.5); on a plaintext link, self-asserted and admitted only by an explicit `.none` marker, as DragonFly's `.none` admits a peer with no key |
| cluster id validation | a span registers only against a local `pmp` whose `pfs_clid` the span's `peer_id` names and a `copyinfo[]` row with that `pfs_clid` admits, and only after the fetched root inode's `pfs_clid`, `pfs_fsid` and `pfs_type` match the span's `peer_id`, `pfs_id` and `pfs_type`; a reply frame carries no id, and binds to the element by the connection and the open request |
| replay protection | deferred, with the trigger "a lease command admitted on a link that did not bind its cluster by key" (`doc/LEASE_PROTOCOL_DESIGN.md`, section 12): lease commands are admitted only on a link that bound its cluster by key, whose TLS refuses a replayed record. Not built. The design: `link_verifier`, a field of every frame header that the kernel today neither sets nor reads, becomes a per-connection random value chosen at `LNK_CONN` on a `PROTO_2` connection and checked on every frame, a mismatch ending the connection. Within a connection, a `msgid` is the kernel address of its transaction state (`kern_dmsg.c:1905`), reused once that state is freed. kern_dmsg keeps a state in its tree until both sides have sent `DELETE`, removing it at whichever comes second (`kdmsg_state_msgrx()` for the peer's, `kdmsg_state_cleanuptx()` for its own), so no new call takes the address while the old transaction is open. Once it is freed and reused, a late feed for the old call that lands on the new call's `msgid` is refused by the per-call tag and sequence every feed echoes, checked in `hammer2_rcall_reply()`: the wire harness's `late` cell makes that reuse, and `HAMMER2_NOCLIENTSEQ` is its control. A late closing frame that is not a feed, kern_dmsg's `LNK_ERROR`, carries neither, and ends the new call `ENOTCONN`, which counts as no vote: as a `REPLY|DELETE` only once that call has read its first reply, since kern_dmsg refuses one on a state that has not (`kdmsg_state_msgrx()`), and as an immediate refusal, which `kdmsg_msg_reply()` sends with `CREATE` set, at any point. TLS adds the record layer's protection within a connection |
| message freshness | the request's bound, `remote_timeout_ms`. A call that gives up sends its own `DELETE` (`hammer2_rcall_end()`) and keeps its state until the peer's: a frame before that is checked as any other and freed, since nobody will take it, and what was queued is freed at the close. After the peer's `DELETE` the state is gone, so a later mid-stream frame on that `msgid` reaches no call and is dropped (`hammer2_remote_rcvmsg()` ignores a reply on state0), and a later closing frame is dropped too: `kdmsg_state_msgrx()` answers a `REPLY|DELETE` for no state `EINVAL`, and the reader, as upstream's, calls `kdmsg_msg_receive_handling()` and reads the next frame without testing that status (`kern_dmsg.c:479`), so the link stays up. A call may also give up while its link is failing and the abort of its state is under way on another thread: its `DELETE` then goes out as any other and the abort finishes on the thread that began it, `kdmsg_state_cleanuptx()` starting one only after a `CREATE`; upstream starts a second there, which ran the call's callback on the thread closing the call, under the call's own mutex. The closed-call test in `hammer2_rcall_reply()` covers the other order, the peer's `DELETE` read before the client's own has left the writer, read with a control at 1.0.82. A peer that keeps its link alive and never closes the calls the client gave up on would have the client keep each one's state: the connection counts them, and past `hammer2_remote_unclosed_max`, 4,096, `hammer2_rcall_end()` ends the link, which closes them all. The count and not an age, since a server slow in one storage call closes many requests late and honestly. Such a server can still reach the count under enough callers, 80 of them on as many inodes retrying at a 2 s bound in about 100 s; every call on the link is timing out by then, and what it loses is the link, which it dials again |
| authorization by node type | no modifying XOP descriptor is served to any peer today: `hammer2_remote_rcvmsg()` answers one `DMSG_ERR_NOSUPP` whoever sends it, and a MASTER accepting modifying requests from a MASTER of the same cluster id is the lease protocol's, which the lease note designs (stage 3.1); the two snapshot commands past the descriptors are served, and write the serving side's media, whatever the peer's span type; the three lease commands after them, LEASEREC, LEASETERM and VERIFIED (indices 23 to 25), are served only over a link that bound the cluster by its key, to a MASTER span of the cluster on that link, with an enabled MASTER row for it, and write the serving side's media: LEASETERM a granted term into the cluster's rows, and either a raised term toward the asker's record, at most 65,536 a frame (`doc/LEASE_PROTOCOL_DESIGN.md`, section 3 and "As built"); for a MASTER the check is its `pfs_type` as the fetched root inode states it, cross-checked against its span at registration; a SLAVE's span registers no slot and fetches no root, so a slave requester is admitted by an enabled `copyinfo[]` row for the mounted PFS it names, whose cluster id a TLS link must also bind, or as a snapshot that link took (stage 5.5), and the commands it may send are the read set in either case, plus LEASEREC's one question, whether this member holds the term, over a link that bound the cluster by its key and moving no term, plus SNAPSHOT and SNAPDEL, bounded per link: one snapshot per MASTER source, named by the server, deletable only by the link that took it, deleted at the link's end (stage 5.5) |
| connection admission | closed by default: `h2service` dials only a peer with a `.pub` key or an explicit `.none` marker in its directory, as `libdmsg` refuses "unknown host"; the kernel registers a master's span only with a matching `copyinfo[]` row whose `remote_pfs_type` is MASTER, and serves a mounted PFS only with an enabled row for its cluster id and an unmounted one only as a snapshot that link took (stage 5.5); everything else is monitored and logged, not registered |
| removal and revocation | `REMOTE_DEL` clears the row, which under membership (2) is a membership change on one host (decision B); the slot is detached as the remote element section defines; the daemon drops the dial; a `.pub` removed or a key revoked takes effect at the next handshake, a live link staying up, with its record, until the volume is unmounted; without an unmount, `REMOTE_DEL` or disabling the cluster's row stops that cluster's service and registration on every link at the next request, at the cost of every peer of that cluster (stage 5.5), and takes no member out of a lease: a disabled row still counts, and the last one is not deleted while it names a term (`doc/LEASE_PROTOCOL_DESIGN.md`, section 17); an intake that fails leaves the old link and its binding running, a broader binding included when the new intake would have narrowed it |
| key storage | `tlshd`'s, outside the kernel and outside this tree; `h2service`'s key directory is the harness's for stages before 5 |
| encrypted transport | kernel TLS with a pre-shared key on an intake that asks for it, built (1.0.74 to 1.0.78); a link is plaintext otherwise, and a plaintext link sends a peer every `copyinfo` row with a nonzero copyid as `VOLCONF`, dial paths included: under `cluster-wire.sh H2_WIRE_TLS=1` neither guest's capture of the relay port nor the relay's own count holds a dmsg header, and under `H2_WIRE_RAW=1`, the same byte relay with TLS off, both hold it (`wire-run-20261102-221701` and `wire-run-20261102-222023`, 1.0.78; both arms again on both `-tls` kernels at 1.0.80); a KeyUpdate ends the link, since nothing here rekeys |
| a peer's hold on the host | each request a peer sends holds `hammer2_mntlk` until it is answered, up to `remote_timeout_ms` plus the storage call's own run, during which mounts, unmounts, `pfs-delete` and bulkfree on the host wait and the synchronization thread skips its pass; a PFS carries no reference count that could hold it instead (`doc/SECURITY_MODEL.md` gives the span of each command) |
| a stale node rejoining as current | decision B: what reads "behind" on a reconnecting master is the protocol note's, with the durable record it carries; this note records that no tid the flush moves can read it (C1, C2, C8, C9) and that a fence one coordinator holds is not one (C10); until then a master whose PFS is unmounted on its host is offline and registers nothing |

## The TLS link (stage 5: the intake and the reader built)

Kernel TLS reaches the link through the handshake upcall, and the upcall
fixes most of the shape. The citations in this section to `net/`,
`include/net/`, `kernel/` and `drivers/` are to `~/Projects/systems/kernels/linux-7.4`;
those to `src/tlshd/` are to ktls-utils 1.5.0 (GPL-2.0, the release of
2026-09-23), whose tarball, sha256
`221631ac1c10578a9cd03c45ace5f73491688661486b90969634dcda6511ac69`, sits
in the data tree beside its extraction `src-ktls-utils-1.5.0/`.
`tls_client_hello_psk()` and its siblings submit a request that pins the
socket's file (`net/handshake/request.c:274`) and return before any
handshake runs; the pin is dropped by whichever side owns the end
(`:336`, `:383`), and the request itself lives until the socket is
destructed (`:86-100`), so a second submit on the same socket fails
`EBUSY` (`:293-295`). `tlshd` accepts the request, which installs a
descriptor for the socket in `tlshd`, runs the handshake in userland,
installs the kernel TLS state on the socket, and reports through a
netlink command. The consumer's done function is called by
`handshake_complete()` (`:324-339`) from three sites, each in process
context: the accept handler with `-EIO` and no peer information when the
accept fails (`net/handshake/netlink.c:125-127`), `tlshd`'s report
(`:162`), and a network namespace's exit with `-ETIMEDOUT` (`:215`). One
bit, `HANDSHAKE_F_REQ_COMPLETED`, decides who owns the end: whichever of
completion and cancellation sets it first. `tls_handshake_cancel()`
returning true means this call set it, so the done function will never
run; false means either that the done function has run or is running,
or that no request is hashed for the socket at all (`net/handshake/request.c:359-363`),
which is the case for a socket never submitted and for one whose submit
failed, since the failure path destroys and unhashes the request without
calling the done function (`:314-318`). An accepted request that is
canceled leaves `tlshd` holding its descriptor and working on the
socket, and its own report later finds the bit set and does nothing.


**The intake.** Both intakes, `HAMMER2IOC_RECLUSTER` and the mount's
`cluster_fd=`, gain the same inputs: the mode (none or PSK), the role
(client or server), a keyring serial, and up to five key serials. The
ioctl carries them in its reserved bytes (`hammer2_ioctl.h:107-111`, 252
bytes unused), so the ioctl number and size do not change and a caller
that zeroes the structure asks for no TLS. The mount carries them as
`cluster_tls=psk`, `cluster_tls_role=client|server`,
`cluster_tls_keyring=<serial>` and `cluster_tls_key=<serial>`, the last
repeatable, as NFS takes its key serials as mount options
(`fs/nfs/fs_context.c:226-227`). The role cannot be the dialing side,
since both guests dial the relay, nor the cluster id, which both ends
share by construction, and the caller that hands the socket in is the
one that knows which end it is, so the role is an input of the intake.
Before anything is submitted the intake refuses, each with one named
line: a socket that is not TCP over IPv4 or IPv6 (`holdfp()` accepts any
connected stream socket, `hammer2_os.h:2062-2079`, and the submit any
socket with a file, `net/handshake/request.c:258-267`, so an `AF_UNIX`
pair would fail only when `tlshd` installed kernel TLS); a socket already
carrying an upper-layer protocol (`inet_csk_has_ulp()`,
`include/net/inet_connection_sock.h:348-351`); a client with other than
one key serial; a server with no keyring serial or no key serial. A
refusal, or any error the submit returns (`ESRCH` when no `tlshd` is
listening, `net/handshake/netlink.c:47-49`, among them), is
`RECLUSTER`'s return value; the mount prints the line and completes with
no link, as it does today on a bad `cluster_fd=`
(`hammer2_vfsops.c:2727`). The mount intake exists only on a device's
first mount (`:2714`, inside the branch that allocates the device;
`:2730-2738` is a later mount's), so these options on a later mount are
ignored as `cluster_fd=` is, and `RECLUSTER` is the intake for a device
already mounted. The security table's "or the `copyinfo` row says so" is
not built in stage 5: a row flag is a change of media meaning, and the
row's reserved bytes are the lease note's (stage 3.1) to assign, since
`REMOTE_ADD` copies a whole row from userland (`hammer2_ioctl.c:369`).
What stage 5 enforces instead is a module parameter,
`cluster_tls_required`: set, an intake asking for no TLS is refused the
same way, `EINVAL` from the ioctl and a named line with no link from the
mount. It defaults to 0, since the relay's content-keyed fault cells
read frames and stay plaintext. The upcall is a kernel option, not a
version: `NET_HANDSHAKE` is a hidden boolean set only when SUNRPC or an
NVMe TCP driver is configured (`net/Kconfig:94-97`), and of the trees
here only the three `-tls` builds set it. The intake tests it with
`IS_ENABLED()` before any handshake call, as `nvme-tcp` tests its own
TLS option (`drivers/nvme/host/tcp.c:284, 295`), so the module links on
a kernel without it, and there a PSK request is refused with
`EOPNOTSUPP` and one named line, and a plaintext intake works as before.

**The keys.** The kernel holds serials and `tlshd` the key material, so
the table's "the kernel none" is restated as "the kernel no key
material". A client passes its one key serial as the request's peer
identity, which `tls_client_hello_psk()` refuses to submit without
(`net/handshake/tlshd.c:347-349`). `tlshd` reads the key by serial,
whatever its type, the identity being the key's description
(`src/tlshd/keyring.c:56-83`) and the PSK its payload (`:95-113`). One
serial and not several: `tlshd` tries a further serial only after a
handshake that failed with `EACCES`, with a new ClientHello on the same
socket (`src/tlshd/client.c:675-680`), and by then the server's side
has reported its failure and ended the attempt. A server passes the
keyring serial, which the kernel links into `tlshd`'s process keyring
when `tlshd` accepts (`net/handshake/tlshd.c:112-143`, called at
`:204-206`); a serial `tlshd` may not link fails the accept, and so
reaches the done function as `-EIO`, not as a handshake failure. The
server then searches for a key of type `psk` whose description matches
the client's identity, first in its process keyring and then in its
session keyring (`src/tlshd/server.c:509-517`, `:540`), reporting the
serial it found (`:554`). That search is not confined to the keyring the
intake named: the session keyring holds NVMe's `.nvme` keyring
unconditionally (`src/tlshd/config.c:120-123`) and any keyring
`tlshd`'s configuration names, and the `psk` type matches a key whose
description begins with the identity sent
(`drivers/nvme/common/keyring.c:50-69`). So a server also passes the
serials it admits, up to five, and the work refuses a peer serial that
is not among them, with a named line, which is what makes a client
holding some other PSK `tlshd` can reach fail; and the harness gives
every hammer2 identity one fixed length, so none is a prefix of another.
The reported serial names the key the peer proved, so binding the span's
`peer_id` to it (the plan's 5.5) has an identity to bind to. The `psk`
key type is registered only by the `nvme-keyring` module
(`drivers/nvme/common/keyring.c:79, 268`), built as a module in the
`-tls` kernels. The server's search needs it; a client's key may be of
any type `tlshd` can read. Either guest can take the server role, so
the harness loads `nvme-keyring` on both; this module calls nothing in
it, and the dependency is stated in the testing page and the
capabilities row.

**x509 is not built in stage 5.** Three properties of the upcall and of
`tlshd` 1.5.0, each read on the source, leave it without what PSK gives.
An x509 server asks for a client certificate and does not require one
(`src/tlshd/server.c:462`): a client offering none completes with
success and no peer identity (`:341-343`, `net/handshake/tlshd.c:100`),
and every verified certificate reports the same value, `UINT_MAX`,
whatever its subject (`src/tlshd/server.c:378`), so the kernel could
refuse the first but could learn only membership of the trust store's
authority, never which peer, and nfsd reads it no further
(`net/sunrpc/svcsock.c:429-430`). Both sides check against `tlshd`'s
configured trust store or, with none, the system's
(`src/tlshd/client.c:62-67`, `src/tlshd/server.c:291-296`), which the
kernel cannot see. And an x509 client must pass the name the server's
certificate carries, since without one `tlshd` takes the reverse lookup
of the socket's peer (`src/tlshd/netlink.c:749-762`), which through the
relay names the relay or nothing; the handshake core keeps that name as
the caller's pointer (`net/handshake/tlshd.c:53`) and reads it in the
accept (`:222-224`) after the request has left the pending list
(`net/handshake/request.c:195-218`), where a cancel still returns true,
so the string must outlive an accept the caller has no way to wait for.
It is deferred with a trigger, a deployment that cannot distribute one
PSK per link, and building it then needs the client's peer name stored
for the module's life, the server refusing a client with no certificate,
the identity read from the certificate by a means the upcall does not
have today, and both trust stores named in the guests' configuration.

**One tail, run by one work item.** Every intake, plaintext included,
ends in the device's work item, which runs what
`hammer2_cluster_reconnect()` ran before this stage: the quiesce, then
`hammer2_cluster_tail()` (`hammer2_iocom.c:256-341`), which runs
`kdmsg_iocom_reconnect()`, `hammer2_ctl_connwait()`, the `LNK_CONN`
fields, `kdmsg_iocom_autoinitiate()` and `hammer2_remote_connected()`.
The plaintext case goes through it too,
because the `cluster_fd=` intake holds `hammer2_mntlk` from
`hammer2_vfsops.c:2386` to past the intake at `:2716-2726`, and the
tail's quiesce took it again in `hammer2_remote_conn_end()` (a
`down_write()`, `hammer2_os.h:212-215`) on
the same task, which hung the mount. `4aab1d3` added that take, and
`cluster-dmsg.sh`'s `H2_DMSG_CLUSTERFD=1` drives it: on `h2debug-7.3tls`
the mount stayed in D state at `hammer2_remote_quiesce()` under
`hammer2_get_tree()`, and lockdep reported `h2_mnt`, the lock's name,
acquired while already held (two runs, 2026-11-01). `RECLUSTER` was
called without the lock and did not hang. With the work item
(`072d2dd`) that mode's five checks pass on `h2debug-7.3tls` and
`h2kasan-7.3tls`, and the two-host pass, whose links all arrive by
`RECLUSTER`, reads as before; the verification record's entry "The
link's work item, read on the committed tree" has the runs. The work item is a
delayed work of the device, on `system_dfl_long_wq`
(`include/linux/workqueue.h:476`), since its wait for the lock can
outlast a bulkfree run; `system_unbound_wq` is deprecated in 7.3 and
warns on first use (`kernel/workqueue.c:2433-2436, 8481`), and the
device's `rm->wq` is flushed by the quiesce (`hammer2_remote.c:354`).
The work, the device's spinlock and its mutex (both below) are
initialized with the device once its volumes are read, before the first
failure path that tears it down (`hammer2_vfsops.c:2491`),
because `hammer2_iocom_uninit()`, which runs the teardown, runs on the
mount-failure paths before `hammer2_iocom_init()`
(`:2494`, `:2606`, `:2618`). For a successful attempt, in this order, the work takes `hammer2_mntlk`
by try-lock in a loop that sleeps 10 ms and leaves when no attempt is
hooked on the device, as the server's lookup does
(`hammer2_remote.c:1271-1281`); claims the attempt; waits on its
completion, signaled already for a plaintext attempt; calls the quiesce
with the lock held; and drops the lock. As built,
`hammer2_remote_conn_end()` lost its `final` argument, which had meant
both "closed" and "held", and neither takes nor drops the lock, since
both callers of the quiesce hold it, `hammer2_iocom_uninit()` and this
work (`hammer2_remote.c:7543-7554`). Claiming before
the quiesce means a teardown that unhooks the attempt first leaves the
old link alone. The rest of the tail takes no `hammer2_mntlk`: a server
request leaves its try-lock loop once the state is not open (`:1271-1273`)
and the quiesce has flushed their queue, and registration, the other
taker (`:7477`), is disabled in `conn_end` (`:7569-7570`) until
`hammer2_remote_connected()` enables it again. The intake returns once
the request is submitted or, in plaintext, once the work is queued, so a
return from `RECLUSTER` no longer means `LNK_CONN` is queued. The
harnesses wait on what the tail makes rather than on that return:
`cluster-dmsg.sh`'s `cluster_fd=` mode on the link's two message
threads, which the tail starts, `h2attach` on the kernel's `LNK_CONN`,
and `cluster-wire.sh` on the remote element's registration line, which
follows `hammer2_remote_connected()`. The tail's own line,
"cluster link handed to the message threads", is read by none of them.

**The attempt and its owner.** Each intake allocates an attempt holding
the device, the file, the inputs, a status that starts at
`-EINPROGRESS`, the peer serial the done function reports, a completion,
a deadline, and a submitted flag. The device has a spinlock of its own,
under which it points at its current attempt and under which the
attempt's status and submitted flag are written and read, and a mutex
that serializes its intakes and its teardown; the mount intake and the
unmount take the mutex inside `hammer2_mntlk`, and the work never takes
the mutex. One rule governs the file: whoever unhooks the attempt from
the device under the spinlock owns it, with its file and socket, and no
other path touches either; the work unhooks only an attempt marked
submitted. A second rule governs the memory: the completion of any
attempt that can be waited on is signaled exactly once, by the done
function as its last act, by the intake for a plaintext attempt, or,
after a cancel that returned true, by whichever of the teardown and the
work's timeout made the cancel, and every owner waits on it before
freeing the attempt, since the done function queues the work before it
signals. A failed submit's attempt is never signaled and never waited
on.

The intake, holding the mutex, tears down any attempt still hooked and
hooks the new one. A plaintext attempt has its completion signaled, is
then marked submitted with status 0, and the work is queued now. A PSK
attempt is
submitted; the attempt's own reference to the file is the caller's
reference the submit requires for its duration
(`net/handshake/request.c:245-249`), and nothing can drop it before the
attempt is marked submitted. A failed submit never reaches the done
function and has dropped its own pin (`:314-318`); the intake, still
holding the mutex, unhooks the attempt itself, so no teardown ever sees
it, then shuts the socket down, drops the file, frees the attempt and
returns the error. After a successful submit the intake, under the
spinlock, marks the attempt submitted and reads its status, and from
then on touches the attempt no more: with the status already set it
moves the work to now, and otherwise arms the work with
`queue_delayed_work()` at the deadline it copied before the submit,
which leaves a work already pending alone. The done function, under the
spinlock, records the status and the peer serial, then moves the work to
now with `mod_delayed_work()` and signals the completion; it blocks on
nothing and touches nothing of the device but its spinlock and its work.
The work reads the
hooked attempt under the spinlock and returns if there is none or it is
not yet marked submitted. A status still `-EINPROGRESS` before the
deadline re-arms the work at that deadline with `queue_delayed_work()`,
so a timer armed for an earlier attempt, or spent by a work that found
nothing, never leaves this one unbounded; past the deadline, the work
claims the attempt and ends it as a timeout: the cancel, the completion
signaled itself on true, the wait on the completion, a named line, the
socket shut down, the file dropped, the attempt freed. A failed status,
or a server's peer serial outside the intake's list, is claimed and
ended the same way, with the line naming the reason, and without the
mount lock. A success takes the lock, claims and quiesces as above; a
claim that finds nothing hooked drops the lock and returns. The claimed
file goes to `kdmsg_iocom_reconnect()`, which owns the reference from
then on (`kern_dmsg.c:132-134`).

The teardown, run by an intake that finds an attempt hooked and by
`hammer2_iocom_uninit()` before its quiesce, holds the mutex, so it never
finds a PSK attempt that is hooked and not yet submitted, and, in order:
1. under the spinlock, unhook the attempt if one is hooked, which makes
   the teardown its owner;
2. for an owned PSK attempt, `tls_handshake_cancel()` on its socket,
   signaling the completion itself on true; false means the done
   function has run or is running, since the request stays hashed until
   the socket is destructed and the owned file keeps the socket alive;
3. for an owned attempt, wait on the completion;
4. always, `cancel_delayed_work_sync()` on the device's work, which
   waits for a work past its claim, lets one queued by the done function
   find nothing hooked and return, and leaves the work disabled while it
   waits, so a done function racing it cannot queue it again;
5. for an owned attempt, `kernel_sock_shutdown(SHUT_RDWR)`, which ends
   a handshake `tlshd` still holds after a cancel that returned true;
6. for an owned attempt, drop the file and free the attempt.

The unmount runs this holding `hammer2_mntlk`. Step 4 cannot wait on a
work blocked on that lock: a work in its try-lock loop finds nothing
hooked after step 1 and returns, and a work past its claim holds the
lock only through the quiesce, which it cannot be in while the unmount
holds the lock, and takes it no more afterwards.

**The quiesce runs in the work item**, so the old link keeps serving
until the new handshake has succeeded, and a pending or failed attempt
costs nothing; `kdmsg_iocom_reconnect()` then replaces the descriptor
as it does today (`kern_dmsg.c:137-171`). The control of the plan's
5.3, a second `RECLUSTER` with a wrong PSK during a live link, reads
the first link still up.

**A failed handshake** prints one line naming the status or the reason,
registers nothing, shuts the socket down and drops the file. Nothing
redials: `h2service` hands the socket in, closes its descriptor and
exits, and nothing in userland reads the socket
(`test/h2service.c:21-25, 340-370`), so an asynchronous intake that returned 0 reports the failure
only in that line, and recovery is the next intake. The harness reads the
line and runs `h2service` again; a supervisor that redials is the
production daemon's, which this plan leaves out of scope. The bound is
the kernel's own, `cluster_tls_timeout_ms` (10000), as sunrpc and
NVMe-TCP each wait on their own timeout of ten seconds and then cancel
(`net/sunrpc/xprtsock.c:197, 2652-2666`, `drivers/nvme/host/tcp.c:52,
2065-2080`). It is read-only once the module is loaded, so deadlines,
copied while the intake holds the device's mutex, rise in intake order,
and a timer still pending for an earlier attempt expires no later than a
new attempt's deadline, where the re-arm takes over. The same value goes
to `tlshd` as `ta_timeout_ms`, which
reaches only `gnutls_handshake_set_timeout()` after the accept
(`src/tlshd/handshake.c:100`, `src/tlshd/netlink.c:741-742`) and so
bounds neither a request `tlshd` never accepts nor one whose handshake
child, forked per request (`src/tlshd/netlink.c:475-488`), dies without
reporting.

**The reader on a TLS link** reads data through `kernel_read()` as
before and reads a record that is not data the way sunrpc does
(`net/sunrpc/xprtsock.c:417-434`, `xs_sock_recvmsg()` falling to
`xs_sock_recv_cmsg()`). Given no control buffer, kTLS leaves such a
record queued (`net/tls/tls_sw.c:1935-1941`) and returns `EIO`
(`net/tls/tls_sw.c:1634-1649`), so on that errno, and only on a socket
with kTLS's receive context in a module built with the handshake
upcall, `fp_read()` reads the queued record again through
`sock_recvmsg()` with a control buffer, which `process_rx_list()`
(`net/tls/tls_sw.c:1671`) serves from the queue without blocking, until
`MSG_EOR` ends it, and dispatches on its type
(`hammer2_fp_tlsrec()` in `hammer2_os.h`): an alert of two bytes ends
the link with a named line unless it is `close_notify` or
`user_canceled`, which end it cleanly as end of stream; a
NewSessionTicket is dropped with a limited line and the read goes on,
in either role, since nothing tells the reader its role, but only when
its record holds that one message whole by its header's length, so no
message rides behind a ticket unread (GnuTLS writes each handshake
message in a record of its own, and a record of two, or of part of one,
ends the link, a `DEFER` with that trigger); the header is gathered
across reads, and a read that returns nothing ends the link; KeyUpdate sets
`key_update_pending` as it is decrypted (`net/tls/tls_sw.c:1573-1576`),
after which every read returns `-EKEYEXPIRED`
(`net/tls/tls_sw.c:1123-1124`), and since nothing rekeys after the
handshake the link ends at that record with a named line; any other
handshake message, any other record type and a malformed record end it
with a line. RFC 8446 section 5 also asks for an `unexpected_message`
alert there, which is not sent, since `tls_alert_send()` is not
exported at the kernel of record. The plaintext
reader, and every read on a TLS link that is not that `EIO`, is
unchanged. Writes need no change. Before this reader a completed PSK
link ended silently at the first record that was not data: the reader
stopped on the read's error with no line of its own (its only error
print, `kern_dmsg.c:483-485`, is compiled out).

Its reading is a peer that sends each record type on demand, which
`tlshd` does not. The peer is `h2attach`'s `tlspeer` action, built on
the guest with `-DH2_GNUTLS` against GnuTLS, the library `tlshd` links;
it is the TLS server and the kernel the client, since in TLS 1.3 only a
server sends NewSessionTicket (RFC 8446 section 4.6.1). It answers
`tlshd`'s handshake with the same key, read by serial, then carries the
frames through GnuTLS's own record layer, which sends a ticket
(`gnutls_session_ticket_send()`), a KeyUpdate, an alert and
`close_notify` with no kTLS install on its side, so the reading tests
the kernel's reader and nothing of the peer's. `cluster-dmsg.sh
H2_DMSG_TLS=1` runs it as arms 10 to 14: no record, a ticket, a
KeyUpdate, a fatal alert, and `user_canceled` then `close_notify`.

A PSK link between two kernels has completed on one guest, two volumes
over TCP loopback with `tlshd` answering both ends (`cluster-dmsg.sh
H2_DMSG_TLS=1`, arm 1): kTLS installed on both sockets, spans
exchanged, and the link up after five keepalive intervals. That reading
was taken at 1.0.75, under the reader before this one, which ended the
link at any record that was not data, so it reads that none reached
either end in that time. Why none did is a candidate: `tlshd` adds
`%NO_TICKETS` to every priority string (ktls-utils 1.5.0
`src/tlshd/ktls.c:477`), so it sends no session ticket. Between two
guests, `h2service dial` takes the TLS inputs and `cluster-wire.sh
H2_WIRE_TLS=1` runs the link through `h2loop --raw 1` (stage 5.6). That
was read once on `h2debug-7.3tls` at source `v1.0.4-853-g2761848-dirty`
(`p8-notes/n9-4-20261102-145536/` in the data tree): 37 checks with 0
failed over TLS (`wire-run-20261102-145555`, harness
`e4ecb958c7135c5e`), 33 with 0 failed through the same relay in
plaintext (`wire-run-20261102-145723`), and 18 with 0 failed with B
given a wrong key (`wire-run-20261102-145849`). None of the three runs
the synchronization pass; the two-host pass over TLS was first read at
1.0.80 (`wire-run-20261103-111156` on
`h2debug-7.3tls`, `wire-run-20261103-113404` on `h2kasan-7.3tls`).

**The identity a link proved, and what it admits (stage 5.5; designed,
and built in parts).** What the code did before it, at `03eff76`, each on
its source:
<!-- citations at 03eff76 -->
- The handshake reports one serial (`hammer2_link_done()`,
  `hammer2_iocom.c:662`). On a server it is the key the peer proved,
  chosen among the intake's admitted list (`hammer2_link_admitted()`,
  `:642`); on a client it is the client's own one key (`:615-617`),
  which a completed handshake shows the server also holds. The work
  frees the attempt that holds it after the tail has run (`:842`), so
  nothing records past the handshake which key a live link proved.
- A PSK proves only that both ends hold one key. Every holder of a key
  can stand for every other holder, so a key is one pair's, never shared
  across pairs; the harnesses make one key per pair per run.
- A span's `peer_id` is a cluster id. The kernel announces every inode
  under the super-root, each PFS, local pass snapshot and pass target
  alike, with `peer_id` set to its `pfs_clid` (`hammer2_update_spans()`,
  `:491`), and `hammer2_span_add()` copies a peer's from the frame
  unread (`:75`).
- The client side's registration admits a master's span by an enabled
  `copyinfo[]` row with its cluster id (`hammer2_remote_admitted()`,
  `hammer2_remote.c:2330`, whose one caller is `:2715`) and by the root
  it fetches; the row's `remote_pfs_type` is not read. That is the only
  admission check that reads a row.
- The device sends a peer every `copyinfo[]` row with a nonzero copyid
  as `VOLCONF`, label and path included: on the peer's reply to this
  end's `LNK_CONN` (`hammer2_iocom.c:358-379`) and again on each `REMOTE_ADD`
  and `REMOTE_DEL` (`hammer2_ioctl.c:218`, `:261`), all three through
  `hammer2_volconf_update()` (`hammer2_iocom.c:538`). No kernel reads
  it (upstream's comment, "go through the motions", `:308-311`), but
  DragonFly's `hammer2 service` does: it dials each row's `span:` path
  (`sbin/hammer2/cmd_service.c`, "VOLCONF CONNECT").
- The server reads a request's shape and nothing of who sent it.
  `hammer2_remote_pfs()` (`hammer2_remote.c:698`) serves any mounted PFS
  with an element on the device whose cluster id the request names, and
  any unmounted one named with the pass's suffix (`:735`). SNAPSHOT takes
  the name the peer sends, under that suffix (`:581`), and first deletes
  an unmounted PFS of that name (`:630`), whatever it is:
  `hammer2_pfs_delete_byname()` (`hammer2_ioctl.c:722`) refuses only a
  mounted PFS and reads no subtype. A local pass's source on the same
  device carries the same suffix (`hammer2_synchro.c:1127`). A
  snapshot's record on the link (`rm->snaps`) holds its name alone
  (`hammer2_remote.c:59-62`), and nothing bounds how many a peer takes.
- One device has one link: one iocom per `hammer2_dev_t`, `RECLUSTER`
  reaching the first block device of the mount, and the connection
  device made without one.
- Upstream binds nothing to a key: libdmsg admits a host by its address
  (`lib/libdmsg/crypto.c`, `dmsg_crypto_negotiate()`), and a span's
  `peer_id` is the peer's word. What follows is new design.
<!-- citations end -->

The rules, audited before any code:
1. **A link records what it proved, from the moment its connection
   exists.** The device embeds the record by value: the mode, the serial
   the handshake reported and the cluster ids the intake bound to that
   serial. Its zeroed state, as the device is allocated
   (`hammer2_vfsops.c:2471`), is a mode of its own, nothing proved, under
   which every span and every request is refused; a plaintext link
   records mode none, which admits as today. Every intake, plaintext
   included, reaches the descriptor swap through one path:
   `hammer2_link_work()` (`hammer2_iocom.c:1114`) calls
   `hammer2_cluster_tail()`, the one caller of `kdmsg_iocom_reconnect()`
   (`:288`). The work item stages the record on the device, and
   `kdmsg_iocom_reconnect()` installs it through a new swap hook, called
   with `msglk` held after the old threads are reaped and the flag is
   cleared (`kern_dmsg.c:154-175`) and before the new threads are created
   (`:184-187`), the hook set beside `auto_callback` (`hammer2_iocom.c:273`;
   XXX Linux at the call). The hook takes `link_spin` to install the
   record. So every reader is either the old connection's, running before
   the hook against the old record, or the new connection's, running
   after it against the new one: no frame is read, and no span or
   request is admitted, against a record that is empty or another
   connection's. The quiesce's comment (`hammer2_remote.c:325-340`)
   says only the new connection's peer lifts QUIESCED, but today the
   CONN callback calls `hammer2_remote_resume()` on every `PROTO_2`
   CREATE (`hammer2_iocom.c:453-457`), lifting QUIESCED to OPEN
   (`hammer2_remote.c:383-397`). The old peer can send such a CONN
   between the quiesce (`hammer2_iocom.c:1099`) and the reap, whether or
   not its connection announced `PROTO_2` before, and a SNAPSHOT
   admitted then is served after `:1113` and lands in `rm->snaps` after
   the conn end's drop, owned by the new link. That is a defect in
   today's quiesce, read from the code and not driven. So the same hook
   moves the queue from QUIESCED to a new state, AWAITING, under
   `rm->lock`, and the resume lifts only AWAITING to OPEN: before the
   hook, no reader of the old connection can admit a request; after it,
   none exists. The senders read the record where their connection is
   fixed. The reader thread (`hammer2_span_add()`, and
   `hammer2_update_spans()` with the `VOLCONF` dump on the peer's reply to
   this end's `LNK_CONN`, `:460-484`) belongs to one connection.
   `hammer2_volconf_update()` is also called from `REMOTE_ADD` and
   `REMOTE_DEL`, which hold the volume lock and not `hammer2_mntlk`
   (`hammer2_ioctl.c:311-372`, `:403-431`), so it reads `conn_state` and
   the record, filters, allocates and queues the frame within one hold
   of `msglk`, through `kdmsg_msg_write_locked()` made extern (XXX
   Linux), since `kdmsg_msg_write()` takes `msglk` itself
   (`kern_dmsg.c:2068`) and the lock is not recursive. `conn_state` is
   set and cleared with `msglk` held (`kern_dmsg.c:217-220`, `:262-266`),
   the CONN DELETE's reply is queued after that clear (`:268`, once the
   lock is released at `:267`), and the hook runs with `msglk` held, so the
   frame is queued on the connection whose record filtered it and ahead
   of that connection's DELETE, or not at all. That answers the race upstream's `XXX interlock` names
   (`hammer2_iocom.c:651`): a write queued after the DELETE trips the
   `KKASSERT` at `kern_dmsg.c:2117` under `HAMMER2_INVARIANTS`, and
   without it is discarded as a write to a dying circuit (`:2118`),
   since the reap's simulated failure marks every substate DYING
   (`:1452`); the message's reference keeps the state from being freed,
   so the frame never reaches another connection. The server's queue (`hammer2_remote_pfs()`, with
   `hammer2_mntlk` held, nesting outside `link_spin`) admits only in
   OPEN, which only the new connection reaches, and the registration
   work runs only after `hammer2_remote_connected()` (`hammer2_iocom.c:339`). Every
   reader takes `link_spin` and compares inside it. `link_spin` and
   `rm->lock` are never held together: the hook takes `rm->lock` to set
   AWAITING and releases it before it takes `link_spin`, and admission
   (`hammer2_remote.c:580`) reads no record under `rm->lock`.
   Nothing clears the record when a link ends, since a peer's close or
   the keepalive's kill runs no hook that could. It names a connection
   that is gone until the next swap replaces it, and no frame can arrive
   on that connection. Being embedded, it lives as long as the device,
   past `kdmsg_iocom_uninit()`.
2. **A key is bound to cluster ids by the intake, several per key.**
   `RECLUSTER`'s reserved bytes gain up to ten pairs of a key slot and a
   cluster id (20 bytes each, 204 with their count, of the 216 the
   argument reserves); a client's pairs all name its one key, so one
   link carries every cluster the pair shares, as one plaintext link does
   today. On the mount path `cluster_tls_clid=` binds to the
   `cluster_tls_key=` before it, and one before any key refuses the
   mount. `hammer2_link_check()` also refuses a serial listed twice,
   which it does not today, so a proved serial names one set, and a TLS
   intake that binds no cluster id at all, whose link would admit
   nothing; each refusal is a named line before any handshake is
   requested. `h2service` binds, in either role, the cluster id of the
   row it dials to each key it passes: `cluster-wire.sh` (`:3862-3863`)
   has A hold the key as server and B as client, each dialing for
   the one cluster id its row names (`:3867-3868`). The binding stays with the intake and off the media:
   `copyinfo`'s reserved bytes are the lease note's to assign.
3. **On a TLS link the bound set limits both directions.** Each end
   announces only a PFS whose cluster id its record binds, and sends
   `VOLCONF` only for a row whose cluster id its record binds. The test
   sits in `hammer2_volconf_update()`, so the `LNK_CONN` reply and both
   ioctls are covered (XXX: upstream sends every row). DragonFly's
   `hammer2 service` dials from those rows, and stage 4 decides what its
   hub receives; this port's `h2service` dials from its own directory
   and reads none. A plaintext link still receives every row, which
   `doc/SECURITY_MODEL.md` states. A span whose `peer_id` is not bound
   is refused at `hammer2_span_add()` with a named line and kept out of
   the table, and registration requires the same. A well-behaved peer
   therefore draws no refusal; a peer that announces past the bound set
   (an older module, or a hostile peer) draws one line per span through
   the rate-limited `hprintf`, since the peer chooses how many it sends.
   The server refuses a request naming a cluster id that is neither
   bound nor a snapshot this link took.
4. **On every link, plaintext included, the server checks the row.** A
   mounted PFS is served only with an enabled `copyinfo[]` row for its
   cluster id on the device: a second caller of
   `hammer2_remote_admitted()`, in `hammer2_remote_pfs()`. An unmounted
   PFS is served only as a snapshot this link took, found in `rm->snaps`
   by the cluster id its entry now records (`spmp->pfs_clid`, written at
   the entry's insert, `hammer2_remote.c:1092`, before the root is fed,
   and read under `rm->lock`); a snapshot carries a cluster id of its own
   that no row names. The name no longer admits anything to serving.
   Registration also requires the row's `remote_pfs_type` to be MASTER,
   so a peer bound to X whose PFS is a SLAVE cannot register as X's
   master where the row says otherwise. Every harness that reaches the
   server adds the row first: `cluster-dmsg.sh`'s HM2 arms add none today
   and gain one, and `cluster-wire.sh`'s rows (`:1299`, `:3431`) take
   `h2service`'s default, MASTER (`test/h2service.c:198-199`), but for
   A's outside `H2_LEASE`, typed SLAVE as B's `CL` is, since a MASTER row
   makes A's `CL` a lease member.
5. **The server names a peer's snapshot.** SNAPSHOT is served only from
   a source that passes 3 and 4, is mounted, and whose own `pfs_types[]`
   entry is MASTER; a snapshot the link took passes 4 unmounted, and the
   mount test keeps it from being a source. The server names the snapshot `<source label>.h2sync-peer`
   itself and ignores the name the peer sends, so a peer chooses no
   prefix and takes at most one snapshot per source PFS. A source label
   of `DMSG_LABEL_SIZE` (128) bytes or more is refused with a line: a
   span carries the label cut to 127 bytes (`hammer2_iocom.c:604-609`),
   so the client could not name the result, and the bound also keeps
   the name and its 12-byte suffix inside `HAMMER2_INODE_MAXNAME`. Both
   stale deletes, this one and the local pass's
   (`hammer2_synchro.c:2113`), pass a new flag to
   `hammer2_pfs_delete_byname()` (XXX at the function), which then
   deletes an unmounted PFS of the name only when its root's
   `pfs_subtype` is SNAPSHOT (the root's `meta`, copied at
   `hammer2_vfsops.c:1325`), as every snapshot this code makes is
   (`hammer2_ioctl.c:1589`). The lines naming what each deleted stay as
   they are (`hammer2_remote.c:1042`, `hammer2_synchro.c:2115`, under
   `hammer2_debug` `0x8000`), unlimited, since `cluster-wire.sh` counts
   them exactly (`:3168-3169`). A PFS of that name of any other subtype is
   kept, and the SNAPSHOT, or the local pass, is refused with a line
   through the rate-limited `hprintf`, as rule 3's are, since the local
   pass retries every cadence and a peer chooses how many SNAPSHOTs it
   sends; no harness counts that line exactly. Before it adds a new entry the server drops any entry of the
   same name, so `rm->snaps` holds at most one per source PFS. SNAPDEL
   finds its entry by the cluster id the request names and deletes by
   the name the entry records, ignoring the peer's. The client still
   sends its own name, so the request's shape is unchanged; its check of
   the fed root (`hammer2_remote.c:3215-3249`) compares the root's name
   exactly with `<label>.h2sync-peer`, the label being the `peer_label`
   of the master's span, where today it compares the name it sent, and
   its local proxy on the connection device keeps `.h2sync-src`. The
   suffix test splits in two: `.h2sync-src` for the local pass and the
   client's proxy, `.h2sync-peer` for a server's snapshot. The mount
   gate (`hammer2_remote_is_source()`, `:7217`, called at
   `hammer2_vfsops.c:2971`) refuses both, so neither is ever mounted;
   `pfs-create` and the snapshot ioctl (`hammer2_ioctl.c:684`, `:1152`)
   refuse a name ending in either (XXX). What remains is a PFS with such
   a name made before this change, or on the same media by DragonFly's
   or a BSD port's utility, which no ioctl here can refuse. It is never
   mounted here, and if its subtype is SNAPSHOT, which `hammer2
   snapshot` gives and `pfs-create` can be asked for
   (`hammer2_ioctl.c:803`), the next stale delete of its name deletes
   it. Version skew: a client older than this change compares the fed
   root with the name it sent, so every remote pass it runs fails at
   that check with its line, and the snapshot goes at the link's end;
   both ends move together. A `.h2sync-src` left on a server by a peer
   before the change is served no more. It is a SNAPSHOT, so if its
   name is the one a local pass on that device uses for its own source
   (`<label>.h2sync-src`, `hammer2_synchro.c:1940`), that pass's next
   stale delete removes it; otherwise it stays until `hammer2
   pfs-delete` removes it.
6. **Node type.** SNAPSHOT and SNAPDEL write the serving side's media, so
   they are not read commands. They are the read set's two exceptions, a
   SLAVE's thread being the requester: a link that passes 3 and 4 may
   send them whatever its spans' types, bounded per link by rule 5 (one
   snapshot per MASTER source, named by the server, deletable only by
   the link that took it, and deleted at the link's end). The modifying
   descriptors stay refused, as today. The security table's row and
   `doc/SECURITY_MODEL.md` say so.
7. **Revocation takes effect at the next handshake.** A link already up
   stays up, since TLS authenticates once per connection, and a failed
   intake leaves the old link and its record running
   (`hammer2_link_end()` frees only the attempt), including an older,
   broader binding when the new one would have narrowed it. Unmounting
   the volume ends such a link. Without an unmount, `REMOTE_DEL` of the
   cluster's row, or disabling it, stops that cluster's service on every
   link at the next request (rule 4), and its registration, at the cost
   of every peer of that cluster and not only the revoked one. It
   removes no member from a lease's majority. A
   disconnect intake, a revocation callback from the keyring and a
   rekey that authenticates again are the triggers that would narrow the
   remedy to one link, none built.
8. **One link is one peer.** It held while a device had one link to one
   kernel, and it holds since stage 4 gave a device one connection per
   peer, each with its own record, the entry chosen by the key the link
   proved (`doc/LEASE_PROTOCOL_DESIGN.md`, "One connection per peer, as
   built"). A relaying daemon in the style of DragonFly's `hammer2
   service` would carry several peers over one link, and a record per
   link would then bind the union of their keys; none is built.

Controls, each with its check removed in a scratch build and the
opposite read where the check executes, one guest, `cluster-dmsg.sh
H2_DMSG_TLS=1`. `tlspeer` takes only `--send ticket|keyupdate|alert|
close|none` today (`test/h2attach.c:1348`), and the HM2 requests are
separate actions (`:1970`), so HM2 requests and a `VOLCONF` count inside
`tlspeer`'s GnuTLS session are harness work this stage adds; the
plaintext arms use the existing `hm2*` actions. Every existing TLS arm
of `cluster-dmsg.sh` binds both volumes' ROOT cluster ids on each end,
which differ since each image is made by its own `newfs_hammer2`
(`cluster-dmsg.sh:157`, `:171`), so each end announces its ROOT and
accepts the other's, and rule 2's refusal of an empty binding does not
change what the arm reads. One more `HAMMER2_LOCKDEBUG` parameter,
`volconf_hold_ms`, holds `hammer2_volconf_update()` after its alloc. One
`HAMMER2_LOCKDEBUG` parameter serves several arms: `link_hold_ms`, a hold
in `hammer2_link_work()` after the quiesce (`hammer2_iocom.c:1099`) with
`hammer2_mntlk` still held, inside the window before the old reader is
reaped. The existing build flag `HAMMER2_NOSNAPSCOPE=1`
(`HAMMER2_CTL_NOSNAPSCOPE`, `hammer2_os.h:2284-2288`) is redefined
below.
- `tlspeer`, bound to cluster id X, announces a span for Y: refused with
  the line, no slot. Removed: the span enters the table.
- The server direction: the volume serving `tlslink` carries a second
  PFS Z its peer's key does not bind, and the client reads no span for
  Z. With the server's filter removed the client refuses Z with the
  line; with the client's check removed as well, Z enters its table.
- `VOLCONF`: the serving volume carries a row for X, which the key
  binds, and a row for Z, which it does not; `tlspeer` counts the
  `VOLCONF` frames it receives by cluster id, X's alone at the
  `LNK_CONN` reply and again after a `REMOTE_ADD` and a `REMOTE_DEL` of
  a third unbound row. Removed (the test in `hammer2_volconf_update()`):
  every row, both times. A plaintext link reads every row, as today.
- Registration's row type: a row for X whose `remote_pfs_type` is SLAVE,
  and a peer's MASTER span for X: not registered, with its line.
  Removed: registered.
- The intake: a server intake listing one serial twice, a TLS intake
  with no pair, and a mount with `cluster_tls_clid=` before any
  `cluster_tls_key=`, each refused with its line and no handshake
  requested. Removed: each proceeds.
- A key revoked after one completed handshake: the next handshake fails
  and the first link's keepalives continue.
- The quiesce (rule 1), with `link_hold_ms` set and a second intake
  arriving: a plaintext peer on the old connection sends a `PROTO_2`
  `LNK_CONN` CREATE during the hold and then SNAPSHOT, in two arms, one
  whose connection opened `PROTO_1` (`hm2proto1`) and one whose
  connection had already announced `PROTO_2`. Each refused at admission
  with `LOSTLINK`, no snapshot line, and no `.h2sync-peer` on the media
  once the new link is up. Removed (AWAITING, the resume lifting
  QUIESCED as today): in both arms the snapshot is served after the hold
  and is on the media under the new link. Sending a CONN on demand
  during a hold is harness work this stage adds.
- The senders (rule 1): the old connection's record binds X and the new
  intake's binds Y; during the hold a `REMOTE_ADD` of a row for Y, and
  `tlspeer` on the old connection counts the `VOLCONF` frames for Y: 0.
  Removed (the record installed by the work item, before the hold and
  the tail): 1. A second arm drives the reap itself: a
  `REMOTE_ADD` of a second row for X, which the old record binds, so its
  frame is queued, with `volconf_hold_ms` set and a reconnect during that
  hold, which as committed waits on `msglk`, so the frame precedes the
  old connection's DELETE. Whether the old socket then carries it
  depends on which `msglk` waiter runs next, the old writer from its
  one-second sleep (`kern_dmsg.c:538`) or the reconnect, which shuts the
  socket (`:144-153`), so no count at `tlspeer` is read. Two readings
  are, both fixed by the design: the order of the hold's end line and
  the reconnect's handed line in the klog, and a `HAMMER2_LOCKDEBUG`
  line `volconf queued on a dying circuit`, which
  `hammer2_volconf_update()` prints when the state it queues on carries
  `KDMSG_STATE_DYING`, read with `msglk` held at the queue. As
  committed: the hold's end line first, the handed line after it, and 0
  dying-circuit lines, since the reap that sets DYING (`:1452`) cannot
  start until the reconnect has `msglk` (`:143`). Removed (the write
  moved after the release, the hold between them, and the same line
  kept at the moved write), on a build without `HAMMER2_INVARIANTS`,
  whose `KKASSERT` at `kern_dmsg.c:2117` is a `BUG_ON`
  (`hammer2_compat.h:94`) that would kill the task holding `msglk` and
  the volume lock and wedge every later arm: the handed line first and
  1 dying-circuit line. In neither build does `tlspeer` on the new
  connection count a frame for that row. Two preconditions, each read
  before the verdict and an exit 2 when it fails. The old link was up
  until the reconnect's intake: no `CONN WAS TERMINATED` line
  (`hammer2_iocom.c:488`) before the intake, and its message threads
  present during the hold (the reader leaves only through `msglk`,
  `kern_dmsg.c:487`). The line is read up to the intake and not at the
  hold's start, since it prints after the abort releases `msglk`, so a
  link already dying can print it just after the hold starts. A link
  ending on its own leaves `conn_state` set and already DYING for a
  moment (`kern_dmsg.c:1486-1487`, cleared at `:262-266`), and a sender
  then prints the line in the committed build too. And in the removed
  build the handed line precedes the hold's end line, since a hold that
  ends before the reap reaches `conn_state` reads exactly as committed;
  nothing bounds the reap from above (its exit loop polls every hundredth
  of a second and only warns, `:645-668`), so the hold is sized from the
  link's own intake-to-handed gap, measured and printed on an idle link
  with no request in flight and no snapshot held, plus
  `cluster_tls_timeout_ms` (`hammer2_vfsops.c:289`).
- The record's order (rule 1), in a scratch build that installs the
  record after the tail, the new reader running, with `link_hold_ms`
  moved between the swap and that install, against the committed order
  with the same hold. Empty: the first link on a
  freshly mounted device, the new link's bound span refused against the
  nothing-proved record; the committed order reads no refusal. Older: a
  reconnect from a link whose record binds X to an intake binding Y,
  the peer announcing Y, refused against the older record; the
  committed order reads no refusal.
- SNAPSHOT (`hm2snap`, a new action): for a cluster id with no row,
  refused; for a bound cluster id with a row, served (the positive
  control), the media holding `<label>.h2sync-peer`; for a SLAVE source
  with a row, refused; naming a local pass's source by its cluster id,
  refused by rule 4 (unmounted, not in `rm->snaps`), and the source
  survives. Removed (the MASTER test): the SLAVE source is snapshotted.
- Rule 5's bounds. Two SNAPSHOTs of one source on one link: at the
  link's end one "left by the link deleted" line with error 0. Removed
  (the drop before the add): two lines of one name, the second error 2.
  A source labeled 128 bytes: refused with its line. Removed: the
  snapshot is made. An image made with `-L ROOT,CL,CL.h2sync-peer`,
  whose third PFS is MASTER of subtype none, then SNAPSHOT of CL:
  refused with its line and the PFS kept. Removed (the subtype test):
  that PFS deleted and replaced.
- SNAPDEL of the snapshot just taken, by its cluster id: served, the PFS
  gone. A decoy, an unmounted snapshot named `ZZ.decoy-snap` that
  `hammer2 snapshot` made, so its subtype is SNAPSHOT and its name carries
  neither suffix, named by its cluster id, read in four builds. As
  committed, rule 4 refuses it before SNAPDEL's body runs and the decoy
  is kept. With rule 4's unmounted gate removed, the body finds no entry
  for that cluster id and prints the not-ours line
  (`hammer2_remote.c:954`), the decoy kept. With SNAPDEL's scope removed
  alone (`HAMMER2_NOSNAPSCOPE=1`, now deleting the PFS the request
  resolved, by its own name), rule 4 refuses as committed. With both
  removed, the decoy is deleted. So behind rule 4 the scope check is
  redundant for an unmounted PFS. It stays for a mounted one: SNAPDEL
  naming CL's cluster id prints the not-ours line, and with the scope
  removed the delete fails `EBUSY` (`hammer2_ioctl.c:999`) and CL is
  kept.
- `pfs-create` and the snapshot ioctl of `a.h2sync-src` and of
  `a.h2sync-peer`: each refused. Removed: each made.
- A plaintext link asking for a cluster id with no row: refused, where
  it is served today.

On two guests, `cluster-wire.sh` changes where it reads names,
enumerated from `grep -n 'h2sync-' script/cluster-wire.sh` at
`46929098` (lines 147 to 2069). Every line number in this list is that
commit's, before the changes it describes:

<!-- citations at 46929098 -->
- A's image read for the server's snapshot by its exact name, `filename
  "CL.h2sync-src"` (`:1485`, `:1699`, `:1741`, `:1848`), reads
  `CL.h2sync-peer`, so those checks do not pass on a name no longer
  made; the checks built on those counts (`:1717`, `:1734`, `:1770`,
  `:1870`, `:1878`) move with them. `:715` and `:814` match the prefix
  `CL\.h2sync-` and already count both names.
- The klog patterns on `CL.h2sync-src` (`:799` to `:1020`) match the
  client's prints, `syncsnap: snapshot ... error` (`:799`, `:801`;
  `hammer2_synchro.c:1219`) and `syncsnap: remote snapshot ... tid`
  (`hammer2_remote.c:2259`), which keep the name the client sends, and
  stay.
- The SNAPDEL decoy (`cluster-wire.sh:147-151`, `:558`, `:1256-1257`,
  `:1443`, `:2062-2072`): the server now ignores the name the relay's
  `--rename-snapdel` gives the first SNAPDEL, so `H2_WIRE_SNAPDEL=1`
  reads the link's own snapshot deleted, the decoy kept and no not-ours
  line. Its control becomes a scratch build that deletes by the peer's
  name, which must delete the decoy. The decoy becomes the unmounted
  snapshot `ZZ.decoy-snap`, since both ioctls refuse the suffixes. Its
  name is 13 bytes, as `CL.h2sync-src` is, because `h2loop` renames only
  to a name of the length B sent (`test/h2loop.c:1047-1060`), so the
  relay's argument (`cluster-wire.sh:557`), the decoy's name passed to
  `setup.sh` (`:1442`), its creation, which becomes `hammer2 snapshot`
  in place of `pfs-create` (`:624`), the klog counts (`:1255-1256`) and
  the image reads (`:2065`) take that name. The
  cluster-id scope is read on one guest, where `h2attach` can name any
  cluster id.
- The span counts under `H2_WIRE_TLS=1`: each end announces only CL, the
  one bound cluster id, so A's table holds 1 span against `$nlb`
  (`:1614`), B's 1 against `$npa` (`:1615`), and B's unmount deletes 1
  times `$nlk` (`:1628`; `$nsx` comes from a cut cell, which does not run
  under TLS). The CL check (`:1616`) is unchanged, and under plaintext
  every count stays. On one guest, `cluster-dmsg.sh` arm 1 expects `nb +
  nc` spans (`:776`), counted from `H2 +RXSPAN`, which prints before the
  filter (`hammer2_iocom.c:400`, `hammer2_span_add()` at `:409`); with
  both ROOT cluster ids bound on each end it reads 2, one each way, and
  a count of the refusal line, read 0, is added beside it.
- SRCGATE (`cluster-wire.sh:161-169`, `:746-757`, `:1428`,
  `:2032-2046`): `pfs-create`
  refuses `ZZ.h2sync-src` now, so the PFS is made at `newfs_hammer2`
  (`:500`), which takes a comma-separated label list and passes through
  no ioctl (read on the host: `-L ROOT,ZZ.h2sync-src,ZZ.h2sync-peer`
  makes three MASTER PFSs, rc 0), and an arm for `ZZ.h2sync-peer` joins
  it, each refused read-write and read-only.
<!-- citations end -->

Stage 5.7, the two-guest readings after this code, reads
`H2_WIRE_PASS=1 H2_WIRE_TLS=1` over kTLS, the reading that shows a
link's own snapshot served without a row.

**Controls**, each read on `h2debug-7.3tls` and `h2kasan-7.3tls`. Every
relay mode but one parses frames (`relay_pair()` reads each through
`frame_read()`, `test/h2loop.c:1808`, which checks the magic at `:513`),
so a TLS stream through the frame relay ends at its first record as a
torn frame; the controls that cross the relay run through `--raw 1`,
which copies bytes (`relay_pair_raw()`) and refuses every frame knob. Two need an agent other than
`tlshd`, a stub on the handshake netlink family that subscribes to its
group, since with no listener the submit fails at once: one that never
accepts, so the request stays pending, and one that accepts and never
answers, so the cancel finds an accepted request. The reader started
before the handshake in a scratch build, which must make the handshake
fail; `cluster_fd=` with `cluster_tls=psk`, with `tcpdump` showing no
plaintext frame on that link; with no `tlshd` running, the intake
refused `ESRCH`; with the stub that never accepts, the attempt ending
in the timeout line at the bound; an unmount with a handshake pending
under each stub, with the `handshake_cancel` tracepoint
(`net/handshake/request.c:381`) read and kmemleak 0 on the KASAN kernel;
a second `RECLUSTER` with a wrong PSK during a live link, the first
link still up; a server whose client's identity matches only a key in
`.nvme`, which completes in `tlshd` and is refused by the serial check;
an `AF_UNIX` socket pair with `cluster_tls` set, refused at the intake;
a missing key, one named line and no element; `cluster_tls_required`
set and a plaintext intake refused; and `H2_DMSG_CLUSTERFD=1`, whose
checks fail before the work item and must pass after it.

## The failure matrix

The handoff's thirteen cells, written in the handoff's own terms, which
are those of a two-phase commit between masters. Under decision A's
choice of 5 most of the write cells change shape: there is no prepare
and no commit between masters, a transaction is a pass, and the cells
are rewritten around the lease's term changing hands and a holder being
demoted. The protocol note rewrites them before its first run, and the
count of thirteen is the handoff's and not evidence for 5. Each row here
names the invariant the cell holds the cluster to, from the state
model, what this note can say about it today, and the instrument that
reads it. The read
and transport rows are stage 2's and are read there.

| cell | topology | invariant and what is known | instrument |
|---|---|---|---|
| A dies during prepare | 2 masters | S1, S9: neither media changes and the client reads one errno; under candidate 1 the local master's chain is already modified before the check (fork, the baseline's expected result) | `fail_quorum_at=preparing` on A, both fingerprints against the pre-run, `fsck_hammer2` clean |
| A dies after prepare | 2 masters | S1, S5: no commit becomes visible on one side alone; the cell is the one that refuted candidate 2 (C3), and what B does with a half-finished transaction is the protocol note's | `fail_quorum_at=prepared`, B's kernel log after `remote_timeout_ms`, fingerprints |
| A dies before commit | 2 masters | as above, with the coordinator never sending commit | `fail_quorum_at=committing`, fingerprints |
| A dies after commit acknowledgment | 2 masters | S5, S9: the acknowledged write survives on B; A's state at restart is what the protocol note's level test must read, and C1 says it cannot be A's root tid | B's media holding the write, A's registration line, writes after it |
| B loses connectivity to A | 2 masters | S1: with the row present an uncached read returns `ENOTCONN` rather than the `ENOENT` the carried check gives today and the log names the transition once; what a write does after the loss, before and after the keepalive's detection, is the protocol note's (C12, C13) | the relay's silence (`--silence-on`, the partition that keeps the socket, read by `cluster-wire.sh` under `H2_WIRE_SILENCE=1` on the slave since 2026-10-26) or its partition for frames i..j, `cat` and `ls` with the caches dropped on both mounts after the keepalive's line, the errno and the log line; the write half's instruments are the protocol note's |
| A/B partition while C is reachable to one side | 3 masters | S1, S3: the side with two of three may commit, the lone side fails closed, and the lone master must not regain write authority on heal by reconnecting; the three-master interleave of round six is the schedule this cell runs | relay partition, writes on both sides, fingerprints: two equal and one behind, the lone master's registration line |
| all but one master disappear | 3 masters | S1: the survivor's uncached reads return `ENOTCONN` from the check and no read of its own focus is served, since the carried check has no such path and soft-master mode is not P8's; its writes are the protocol note's | relay disconnect of two, `cat` and `ls` with the caches dropped after the loss, the errno; the write half's instruments are the protocol note's |
| stale master reconnects | 2 masters, then 3 | S3, L1: with two masters nothing may commit while B is away and liveness must return on reconnect, both the protocol note's to deliver; with three, B returns behind and must neither vote nor be written through; what reads "behind" is the protocol note's | `stale_rejoin`: writes failing then succeeding on both sides; the three-master run's registration line on B, B's media unchanged, A's and C's unchanged by B |
| master storage is stale but reachable | 3 masters | S3, S8: a volume restored from an older image must not win a vote or be written through, and must not be the source of a repair; under the lease one restored from an image of the last holder does win (`LEASE_PROTOCOL_DESIGN.md`, section 17) | the restored image's registration line, its fingerprint unchanged, the two current masters continuing |
| client disappears during a transaction | 2 masters and a mount | S1, S5: the client's remount sees one outcome on both masters; under the baseline the client drives both and the cell is expected to show the half-done write the protocol note must prevent | the client guest's power cut between prepare and commit, both masters' fingerprints equal after settle |
| client reconnects after MESI state expiration | deferred with D | not in P8; the trigger is named | the row records the deferral and its trigger |
| transport reconnect during synchronization | a master and a slave on two hosts (stage 2b) | S10, L3: the slave's pass fails its in-flight copies, withholds its stamp, and the next pass after reconnect completes them; the source is the master's live root until the snapshot command exists, then its snapshot (C9) | relay disconnect mid-pass, the `H2_FAULT`-shaped reading `cluster-sync.sh` already has, under `H2_WIRE=1` |
| healthy | 2 and 3 masters | L1: every write commits on all, fingerprints equal, `fsck_hammer2` clean, no warning; the two-mount write race is the cell that reads C4 and C5 | the `2_master_matrix` and `3_master_matrix` baselines |

The instruments above are written for writes through every master's
mount; under candidate 5 the write cells run through the holder's mount
alone and the protocol note rewrites them. The `partition` cell's
negative control is the row removed on one side,
which gives that side a quorum of one under membership (2), so its write
commits locally through the partition: the fork the control exists to
show, and under the baseline (candidate 1) the cell is expected to fork
on both arms, since the local master modifies before the check. A second
arm removes both rows and writes on both sides; what the two sides read
of each other on heal is the protocol note's, and this note only requires
that neither media is changed by the other.

## The test topology

Stage 1 and stage 2a are the loopback the roadmap's rule asks for: one
kernel against a userland peer, every byte seeded, `test/h2attach.c`
playing a `PROTO_2` client. Stage 2b is the first run on a network,
permitted because 2a passed: `artix-s6-kde` cloned by `virt-clone` to a
second guest carrying the same three kernels; MASTER `CL` on guest A,
SLAVE `CL` on guest B with the same cluster id; `h2service` on each guest
dialing through `test/h2loop.c`'s relay mode on the host, which listens
for both guests, relays frames under the same seeded knobs and trace, and
replays. What the relay adds is the replayable trace and the scripted
faults, not determinism of two kernels' timing; two guests on one cpuset
read function, never a rate. The "dies at phase" cells use the in-kernel
knob `fail_quorum_at=<phase>` under `HAMMER2_LOCKDEBUG` beside P4's
`fail_alloc_after`. Every run keeps its log, the guests' kernel logs and
the relay's trace beside the images under
`~/Projects/systems/linux_hammer2-data/fixtures/`.

Negative controls in the subject at every stage: the CRC check off in a
scratch build must pass the bad frame; the client's window count off must
accept a server scripted past the window; admission off must register a
peer with no `.none` and no key; the stage 2 read-only mount off must land
a write on the slave alone; the pass's refusal under `hmp->rdonly` off
must write a `CL`-alone volume silently, read by its fingerprint; the
snapshot command's
routing at `hammer2_synchro.c:2188` off must make the wire pass's snapshot
reach the connection device and read `EOPNOTSUPP` on every attempt, the
refusal at `:1333`, never a fault in the body below it; the master's limit
of `SNAPDEL` to the link's own snapshots off must delete a snapshot the
link never took; the callback that reads the peer's `LNK_CONN` installed
where upstream installs it, with the reconnect held a second after the
reader starts so a `LNK_CONN` already queued is read in that hold, must
leave the slave never reading `PROTO_2`, closing every span and
registering nothing while the master reads the slave's;
`fail_quorum_at` with the protocol's abort path disabled must leave the
two masters' media different, under whatever protocol the later note
settles, and the controls for that protocol's mechanisms are that
note's to name. The CRC control is `cluster-dmsg.sh`'s; every stage 2
control after it is `cluster-wire.sh`'s since 2026-10-26, one per run,
each mode named in `doc/README.testing.md`.

**The marked lines stages 1 and 2 add to carried files**, so the XXX
table in `doc/README.status.md` can be read against them: in
`hammer2_chain.c`, the connection device's reference in
`hammer2_chain_alloc()` and at the chain's free (`:232`, `:1067`); in
`hammer2_cluster.c`, the unreachable-master count (`:164`), its test in
pass 2, which also keeps such a master out of the end-of-scan agreement
(`:318`), and the `ENOTCONN` return before the `ESRCH`/`EDEADLK` split
(`:396`), decision C's settled half; in `hammer2_admin.c`, the XOP-level
dispatch (`:709`); in `hammer2_iocom.c`, the span test admitting
`PROTO_2` (`:509-513`), the span table's count and lock at its
initialization (`:150-151`), the debug gate on the `RCVMSG` print
(`:346`), and the callback that reads the peer's `LNK_CONN` installed
before the reconnect starts the reader, with the control build's hold
after it (`:273-289`), and the remote element's two work items, the
registration that fetches a master's root and the keepalive, enabled
only once the kernel's own `LNK_CONN` is queued (`:339`), since with the
callback first a span read in the hold ran the registration and its
first HM2 frame reached the peer ahead of the announcement, which the
peer reads as a `PROTO_1` connection and ends; in `hammer2_ioctl.c`, a snapshot on a
connection device refused with `EOPNOTSUPP` (`:1338`); in
`hammer2_synchro.c`, the snapshot of a remote master's element asked of
that master (`:1767`), the remote element's blockset taken from the
master's answer (`:1868`) and a remote master's snapshot counted as a
source (`:1928`), the pass's refusal on a device opened read-only
(`:3176-3177`) and the insert's refusal beneath a direct-data inode
(`:4892-4895`); in `hammer2_inode.c`, the release that skips the caller's own
element in `hammer2_inode_get()` (`:1704`), the hang the first wire run
with a remote master found; in `hammer2_vfsops.c`, the remote slots'
detach before the last local device leaves (`:1823`), the
refusal of a read-write mount (`:2955`) and of `rw` through
`->reconfigure` (`:4477`) on a PFS that is not a lease member, both
under `hammer2_mntlk`, and the mount and
unmount `mount_count` loops skipping a connection device (`:3506`,
`:4578`); and in `hammer2.h`, the `ENOTCONN` bit and its errno-map
entries, and the device's span lock and connection pointer
(`span_spin`, `rconn`). The registration itself, with its refusal of a PFS mounted
read-write, its skipped sync thread and its `pfs_nmasters` print, is in
`hammer2_remote.c`, the port's own file. The protocol note lists its
own. The dispatch sites in `hammer2_io.c` are `/* Linux */` and not
`XXX`, since that file's split is the port's.

## The seven ioctls

They are carried as upstream wrote them: `RECLUSTER` is 65 with
`hammer2_ioc_recluster`, which the port has, and the other six are 68
to 71, 76 and 77 of `_IOWR('h', ...)` with `hammer2_ioc_remote_t` as
upstream's `sys/vfs/hammer2/hammer2_ioctl.h:73-83` declares it (`copyid`, `nextid`,
`fd`, `reserved03`, `reserved04[8]`, two `hammer2_volconf_t` copies),
with the handoff's validation list: every
field validated, unknown enum values and bad lengths refused, stable
errnos, malformed buffers under KASAN, races with unmount. `REMOTE_SCAN`,
`REMOTE_ADD` and `REMOTE_DEL` are the `copyinfo[]` bookkeeping through
`hammer2_volconf_update()`, which the port already has at
`hammer2_iocom.c:688`. Stage 6a decided their fields against
upstream's bodies, each change marked `XXX`: copyids 0 and 255, which
`hammer2_disk.h` reserves for an empty row and the local media, are
refused by `REMOTE_ADD` and `REMOTE_DEL` and never picked, a delete of an
empty row answers `ENOENT`, `REMOTE_REP` answers `EROFS` on a read-only
device, and `REMOTE_SCAN` finds the next row under the volume data lock;
`script/ioctl-remote.sh` reads each. `REMOTE_REP` and `SOCKET_SET` stay upstream's
returns of nothing and `SOCKET_GET` stays `EOPNOTSUPP`, each recorded in
the capabilities table with the upstream line, since inventing semantics
for them is an extension no document asks for. `REMOTE_ADD`'s `path` is
what `h2service` dials. `RECLUSTER` is the intake the port has since
1.0.33, with one change marked `XXX`: upstream hands the descriptor to
`cluster->focus->hmp`, and with a remote master the focus is a proxy, so
the socket would go to the connection device, and after a detach on a
lost connection, which is when `h2service` re-dials, the focus is
cleared and upstream's ioctl returns `EINVAL` for a cluster of more than
one element. It hands the descriptor to the first slot whose `pfs_hmps`
is a block device (`hammer2_ioctl.c:107`, handed over at `:111-113`), the pick
`hammer2_pfs_first_bdev()` makes for `statfs` too, and reads no focus.

## What this note does not settle

- Decision A's protocol in detail: the note takes candidate 5, a
  single writer under a durable lease replicated by P7's pass, as the
  stage that builds candidate 4, Dillon's concurrent commit with its
  durable record, and leaves the detailed protocol of 5 to its own note
  over stage 2's running remote element, where the cost of one pass over
  the relay is read rather than estimated. Decisions B (membership) and
  C (`ENOTCONN` for an uncached read in the stage-2 shape; the write
  half deferred) are taken, D's phase-2 acknowledgment is taken for P8
  and re-read by the protocol note; stages 1
  and 2 proceed on none of A.
- Level, epoch and the stale master (S1 to S3), which the protocol note
  carries with the record; this note records what they cannot be read
  from (C1, C2, C8, C9, C10).
- P9's durable record and replay, and the final blocked synchronization
  pass of reintegration.
- MESI over the wire, deferred under D with its trigger.
- The production daemon's packaging; `h2service` is the harness's
  program, and the consumer's package is the consumer's question.
- A third guest for the three-master cells, weighed by memory on the day.

## Provenance

Written 2026-10-20 from the plan approved the same day after three
review attempts: two lost to the inference gateway before writing
anything, the third returning ten findings against the plan, every one
verified on the lines it cited and folded in before this note was
written. The findings that shaped the design: a chain with data and no
`dio` panics in `hammer2_chain_drop_data()` at its first last-unlock,
which is why replies are ordinary chains of a media-less device served
by the DIO layer; a slot registered without a chain never runs and holds
the PFS at `EINPROGRESS`, which is why registration waits for the root;
a write beside a read-only remote master lands on the slave with
`EOPNOTSUPP`, which is why stage 2 mounts read-only; membership from
`copyinfo[]` changes who votes and the meaning of an on-disk field,
which is why it is decision B and not a settled point; `libdmsg`
refuses an unknown host, which is why admission is closed by default.
The first audit of this note (Claude Opus 5.5, 27 tool uses, 10.5 min,
2026-10-20) returned NO SIGN-OFF with nine findings and four wording
notes; every one was verified on the lines it cited and changed the
text: no sync thread for a remote slot and only MASTER spans register
(a thread on proxies would reach the volume lookup's host-wide panic);
reads under quorum loss fail closed already, with `ENOENT`, so decision
C gained the reachability code and two matrix rows lost their "reads
continue" result; a MASTER's pass in a two-master cluster copies
nothing today and the stale-rejoin instrument built a forked master, not
a behind one, so decision B gained the catch-up quorum and the
forked-versus-behind distinction and the matrix row moved its behind
case to three masters; `msgid` is a state address and `link_verifier`
unused, so the replay row names a new mechanism; the carried version
test closes every non-`PROTO_1` span, so admitting `PROTO_2` is a marked
core edit; the unmount's slot loop is the body of
`hammer2_pfsfree_scan()` and is not callable alone, so teardown is a
port function; the timeout feeds `ETIMEDOUT`, not the aborted path's
POSIX value in a bitmask field; the DIO dispatch is three sites and
`buf` is freed at the last drop, so refetch by handle is the normal
path; registration values come from the root inode, not the span. The
second audit (Claude Opus 5.5, 26 tool uses, 8.2 min) found all nine
fixes holding and returned NO SIGN-OFF on five new findings, each
verified and applied: the detach left a dangling focus that
`RECLUSTER` dereferences, so the detach clears it and the ioctl binds to
the first local device; the catch-up quorum of one let each master's
pass overwrite the other, so a master target copies forward only and
compares before it writes, with the two-direction signature as the fork
detector; registration on the service kthread deadlocked two masters
spanning each other, so it runs on a work item; a server taking the
inode dependency formed a cycle across hosts, so it takes none and the
prepare rule serializes; a remote slot on an unmounted PFS held it on
the list after its last device left, so registration requires a mounted
PFS and the detach frees an emptied one. Also from that round: the
handle records the parent inode and the tid, the waiter fills `buf`,
the mount-time `mount_count` site, `devvp_list`, and the XOP-level
dispatch at `hammer2_admin.c:708`. The third audit (Claude Opus 5.5, 28 tool uses, 11.2 min) found one of
the five round-two mechanisms holding and returned NO SIGN-OFF on six
new findings, three blocking, each verified and applied, and the
largest changed the note's shape: `modify_tid` is a per-PFS counter, so
the prepare carries the coordinator's tid and participants raise their
counter past it, a Lamport clock; the catch-up pass could not run from
a remote source under the default (the snapshot is taken on the source
element's device) and belonged to P9's reintegration exit, so P8 creates no synchronization thread for a MASTER element and, in
that round's text, fenced a master that is not level by its root tid,
which the fourth round refuted; the detach and registration had no named lock and the
obvious one deadlocks the unmount through `kdmsg_iocom_uninit()`'s wait
for the reader, so both run on the connection's work item under
`hammer2_mntlk` with the `pmp` found again under the lock, and the
detach never frees a `pmp`; the refetch under `dio->lock` serialized
the device and could cycle with the window, so the fetch precedes any
DIO lock; the server had no way to an inode without the dependency, so
it resolves the chain under the local root into a server-side handle;
a span has no status update, so the only retry is reconnect; a master
with its PFS unmounted is offline. The fourth audit (Claude Opus 5.5, 27 tool uses, 8.4 min) found five
of the six round-three mechanisms holding and returned NO SIGN-OFF on
six new findings, two blocking, each verified on the lines it cites and
applied: the root tid cannot say whether a master is level (the flush
raises by maximum on each host's own schedule, and a snapshot moves the
root at a local tid), so the fence by root tid and the FENCED
`pfs_types` value are gone and the prepare carries the tid of the chain
it modifies, refused where a participant's differs, the carried check's
own unit; the Lamport raise is to the carried tid plus one by
compare-and-exchange, since the counter holds the next tid to issue; a
work item flushed under `hammer2_mntlk` deadlocks the unmount, so the
item try-locks and requeues and the teardown cancels it; `hammer2 -v
show` cannot read a state the kernel holds, so the instrument is the log
line; the harness's thread check inverts and takes a `pfs_nmasters`
print as its witness; and the refetch fills the dio
`hammer2_io_putblk()` leaves in the hash rather than entering a second.
Its two notes without a finding, that `nresolve`'s hardlink arm indexes
the server's own slot and that a bulkfree scan holding the lock delays
a detach for its run (for its sync only, as the scan's code has it and
the detach paragraph now says), are recorded where they apply. The fifth audit (Claude Opus 5.5, 22 tool uses, 6.8 min) found four of
round four's six fixes holding and returned NO SIGN-OFF on six findings,
one blocking: the chain-level test compared parents and inode chains
whose `modify_tid` each host's flush raises on its own schedule, so a
healthy cluster would refuse creates and fail reads between two
flushes, and one tid cannot name what `nrename` or `inode_unlinkall`
touch; the late-commit repair leaned on the SLAVE thread's rescan set,
which a commit on another host cannot reach. Both led back to the
format's own distinction: `update_tid` is the cluster-level field,
written by no tree and not propagated by the flush, so the port writes
it at the core's one modify site and the check compares it; level is a
per-PFS `quorum_tid` raised only by commits and compared at a
registration transaction; commits apply in tid order with stale
prepares refused; a commit needs every connected unfenced master's
acknowledgment or fences the one that withheld it; an in-doubt
transaction holds and resolves against the coordinator's chain; and a
prepared chain counts as in flight to a reader. Also from that round:
the collect's skip on `EDEADLK` is carried and would hide a disputed
key, so the collect returns it on a PFS with a remote element;
`cancel_work_sync()` re-enables the work, so the teardown uses
`disable_work_sync()`; the eviction path means any hash miss enters a
dio; and the security table's row on a stale node named a catch-up P8
does not have. The sixth audit (Claude Opus 5.5, 20 tool uses, 7.9 min) found two of
round five's six mechanisms holding and returned NO SIGN-OFF on ten
findings, three blocking, which together refuted the comparison unit
and the level test a third time and the apply-at-prepare commit for the
first: `update_tid` stamped at every `chain_modify()` still moved with
the flush, because the carried delete and rename helpers modify a
parent at the transaction's tid only when the child is already
`BLKMAPPED` on that host; a fence held in one coordinator's memory let
a three-master interleave with one restart leave two masters equal on
`quorum_tid` with different applied sets; and a prepare applied to a
chain has no undo in the carried core for a modify or a delete, so an
abort could not hold the media unchanged and an aborted tid would have
flushed into the root. The design after that round is decision A's
candidate 3 with the record in memory: prepare is an intent, commit
applies it in tid order, a fence is a membership transaction every
unfenced master applies, the stamp excludes the two blockmap sites by
a modify flag, commit is visible only once every master has applied it,
an in-doubt intent resolves by the level the registration reads, the
connection device carries its own reference count, and the refetch
compares `update_tid` and takes the peer's `bref` whole. Also from that
round: the `EIO` mapping is the collect's, since the errno map has no
`pmp`; five negative controls for the new mechanisms; the marked lines
the design implies, listed per file; and the format's stated meaning
for `update_tid` recorded as changed under the first rule. The seventh
audit (Claude Opus 5.5, 21 tool uses, 7.5 min) found one half of one of
the six round-six mechanisms holding and returned NO SIGN-OFF on eleven
findings, four blocking: the intent model collides on per-host inode
numbers, leaves the other host's in-memory inode stale for its next
sync to overwrite, cannot be made visible on every host at once because
the collect re-feeds nothing, and applies the same request differently
where a storage function reads host-local state; the agreed fence
degenerates to one coordinator's memory in a two-master cluster and
admits an out-of-order prepare before it commits; the `update_tid`
stamp is moved by the slave's replace and differs on PFS roots from
birth; the slave's pass would snapshot on the connection device; and a
leftover candidate text presented two recommendations. The finding
count had not fallen in four rounds (6, 6, 10, 11), which the working
rules read as divergence, so this round's changes are not an eighth
mechanism: the quorum section now lists the eleven constraints the
carried core imposes, each with its line, records the four candidates
with the evidence against each, accepts none, recommends that the
protocol be designed in its own note over stage 2's running remote
element with P9's record weighed as a prerequisite, and puts that
resequencing to the maintainer; membership and `ENOTCONN` stay
recommended, the matrix states each cell's invariant and instrument,
the slave's pass takes its source from the master by a command, and the
device count leaves dios out. The eighth audit (Claude Opus 5.5, 21 tool uses, 10.1 min) verified
the eleven constraints on their lines, eight holding as written, two
overstated (the rename helper's condition is "was blockmapped before
the rename's delete", line 3401 of `hammer2_chain.c` asserting the flag clear; the mount-time
repair keeps `modify_tid`) and one cited at the wrong line (`C10` at
line 508 of `hammer2_iocom.c`, then the volume configuration; the span
arms were lines 367 and 405), each corrected, and returned NO SIGN-OFF on
seven findings, one blocking: three matrix rows promised unchanged
media under partition and quorum loss that an errno computed after the
storage functions have run cannot deliver. The fix is the audit's own:
a gate before dispatch that refuses a modifying XOP when the reachable
masters are below quorum, settled under decision C, and the stage-2
read-only gate moved to the same site so the slave's pass can still
write its element under a writable device. The round also put a fifth
candidate in front of decision A, one writer per PFS under a durable
lease replicated by P7's pass, which answers C1 to C11 at the price of
Dillon's concurrent commit; it is recorded with its obligations and
costs and recommended as where the protocol note starts, beside the
resequencing of P9. The finding count fell from eleven to seven. The
ninth audit (Claude Opus 5.5, 24 tool uses, 6.0 min) returned NO
SIGN-OFF on ten findings, two blocking, both in the gate the eighth
round added: a strategy write ends its folios only inside its storage
function, so a refusal at dispatch would leave every buffered write
under writeback until unmount, and buffered writes and attribute
changes dispatch no XOP, so they would have returned 0 and lost the
update at the next sync. The gate is gone; stage 2 mounts a PFS with a
remote element read-only at the VFS and decision C's write half is the
read-only state Linux already has, with queued writeback completed
through the strategy path's existing error arm. Also from that round: a
keepalive so a silent loss is detected within the bound; the modifying
set defined as the descriptors and not the call's flag, which the
slave's own scans carry; candidate 5 amended so that replicas serve no
reads of their own in P8's term and forwarding is named as a VOP-level
command the wire lacks, with the pass's mtid-0 arms as its first
obligation; the `update_tid` sentence in decision B reduced to a
candidate field; and three wording corrections. The tenth audit (Claude Opus 5.5, 22 tool uses, 7.6 min) verified the
stage-2 read-only mount on the kernel of record and the port's own arms,
and returned NO SIGN-OFF on nine findings, two blocking, both in the
run-time read-only state the ninth round's changes gave decision C: a
writer holding a descriptor is not stopped by `SB_RDONLY`, the port's
arms test a mount-time flag that makes `fsync` return 0 without the
mapping's error, ext4 keeps its own flag for the same reason, and what
was dirty at the loss is flushed to the local media by the unmount's
unconditional syncs. The write half under quorum loss is therefore
recorded as four more constraints, C12 to C15, and designed nowhere in
this note; decision C settles the uncached read's errno alone, since a
cached read never reaches the check. Also from that round: the carried
kernel answers no one-way `LNK_PING`, so the keepalive is a transaction
whose refusal is the answer, sent as delayed work; the `CL`-alone
control could not fire because the port's bios do not consult the
file's mode, so the pass refuses to run on a read-only device instead;
the matrix instruments are noted as the holder's alone under candidate
5; and the leftover word "gate" is gone. The eleventh audit (Claude Opus 5.5, 22 tool uses, 6.8 min) verified
C12 to C15 on their lines, the stage-2 read-only mount, the keepalive's
transaction shape and decision C's placement, and returned **SIGN-OFF**
with seven non-blocking findings, two medium and five low, which it
asked to be folded in before stage 2's code and which are applied in
the commit that records this: the remount's write of `pmp->rdonly` and
registration's test of it under one lock, since without it a remount
could pass its test while a slot was installed; the keepalive on a work
item of its own, as a `CREATE|DELETE` transaction with a state callback,
ending the connection by the reader's shutdown path and never by the
teardown; the detach's requeue after a delay; the `RCVMSG` print
debug-gated; C12's arm list and its remount sites completed; the one
remaining "gate" reworded; decision D's refusal scoped to a PFS with a
remote element and its mode left to the protocol note; and the detach
keeping `pfs_nmasters`, without which the read's errno would fall back
to today's. The text those seven changed was not audited again; it is
local to stage 2 and each change names its line. The finding counts
over the eleven rounds were 9, 5, 6, 6, 6, 10, 11, 7, 10, 9, 7, the
last with no blocking finding. After the sign-off a design review of
the decisions themselves (the architect role on Claude Opus 5.5, 6 tool
uses, 2.1 min), asked to weigh the choices as a senior developer rather
than to check citations, found that decision A's text carried two
recommendations at once, that candidate 5 was framed as possibly
against the mission when it is the stage that builds candidate 4 and
discards one rule, that the demotion of a live holder was 5's unsolved
obligation and unnamed, that the write half of fail-closed had a
mechanism in Linux's shutdown state the note had stopped short of, and
that the matrix's thirteen two-phase cells read as evidence for 5 when
they are the handoff's; and the maintainer, shown the decisions, read
A as an order of work and not a choice, which it is. The four defects
are fixed in the commit that records this and A is taken as 5 then 4.
The twelfth audit (Claude Opus 5.5, 17 tool uses, 4.3 min) read that
text and returned NO SIGN-OFF on nine findings, one blocking, each a
sentence or two and none touching stages 1 and 2: the shutdown
paragraph's `fsync` rule had reinstated the fsync-returns-0 defect
against the very precedent it cited, which returns `EIO`
unconditionally; the demotion's two supports were false on carried
lines, since the pass that overwrites a demoted holder runs on that
holder's own host under a frontend that outlives the term and whose
inodes the carried sync writes back whole, and the snapshot pass keeps
a chain it reads as newer at three arms; the election by "highest
stamp" met C1 on a replica alone; what 4 discards of 5 is its shape and
not one rule; the holder's mount and the check under 5 were unstated;
the measurement named a script that does not time a pass and a volume
it does not use; and two sentences still called A open. Each is applied
in the commit that records this. The thirteenth audit (Claude Opus 5.5,
16 tool uses, 4.5 min) verified every change of the twelfth on its
lines and returned **SIGN-OFF** with five non-blocking findings, all
inside the demotion and failover obligations the note calls unsolved,
applied in the commit that records this: decision B's raise cannot
order a demoted holder's tids, which were never carried, so the
ordering across a term is an open obligation; nothing in stage 2 keeps
the holder's mount to its own element, so that refusal and the
demotion's membership change are obligations; the frontend write-back
is the pass's own sync call and not the unmount's; the election's stamp
is one the pass would write and no tree writes today; and D's phase-2
acknowledgment is taken, not deferred. The counts over thirteen rounds
were 9, 5, 6, 6, 6, 10, 11, 7, 10, 9, 7, 9, 5, with the eleventh and
the thirteenth signed off.

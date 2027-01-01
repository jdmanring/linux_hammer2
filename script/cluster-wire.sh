#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Two kernels on the wire: stage 2b of doc/CLUSTER_PROTOCOL_DESIGN.md, the
# first run of the cluster transport on a network, permitted because the
# loopback stages passed. Guest A carries MASTER CL, guest B carries SLAVE
# CL with the same cluster id, each volume's ROOT mounted on its own guest;
# test/h2service.c on each guest dials test/h2loop.c's relay on this host,
# which pairs the two connections and relays frames under its seeded knobs
# with every decision traced. Two guests on one cpuset read function and
# never a rate.
#
# Phase 1, the link: each kernel's LNK_CONN announces DMSG_SPAN_PROTO_2 and
# the peer's log says so; each kernel's span table lists the peer's PFSs,
# one span per PFS the peer's own `hammer2 pfs-list` counts, the CL span
# among them with the shared cluster id and the peer's type; the connection
# outlives the VOLCONF frames each kernel sends on its CONN; the first
# unmount sends one DELETE per span and the peer's table empties by them;
# both modules unload with no message thread, no kernel warning and
# kmemleak clean. The fake pass: a relay that pairs nothing leaves both
# tables empty, so the span count is compared with the peer's PFS count,
# and the CL span is required by cluster id, which only the peer knows.
#
# H2_WIRE_REKEY=1 is the control on the read side's range check: the relay
# moves the key of the first data block fed with its data one block up and
# signs the frame again, so it passes both CRCs and only B's check of what
# a feed can answer refuses it. That block is the bmap of the 512 KiB
# file's first block, FIBMAP (filefrag -B) being the run's first read of a
# data block with its data aboard, and bmap takes the data arm a read
# takes; FIEMAP and the seek ask NODATA and their feeds carry none. The run
# must then read one rekey line in the trace and that one bmap feed
# refused, and every file's digest still equal to A's, warm and cold,
# since the knob fires once. The plain run's fiemap check reads
# unknown_loc, which only FIEMAP reports, and not filefrag's status alone,
# since filefrag falls back to FIBMAP when FIEMAP fails (e2fsprogs
# misc/filefrag.c).
#
# H2_WIRE_STRIP=1 is the control on where a data chain may come with no
# data: the relay drops the data of the same first feed, zeroing its bytes
# and signing it again, the shape a scanall asked NODATA is answered with.
# B accepts that shape only from such a scanall, so the run must read one
# strip line in the trace, that one bmap feed refused as a proxy and its
# bmap ended ENOTCONN, and every digest still equal to A's; a client taking
# a dataless data chain from any call refuses nothing.
#
# H2_WIRE_DIRENT=1 is the control on what a lookup takes: the relay turns
# the inode answering the first nresolve, B's stat of small.txt, into a
# directory entry with no bytes and signs it again. Its caller reads the
# answer as an inode, so a check taking any entry hands it a chain with no
# data and the stat faults on B. The run must read one bare-dirent line in
# the trace, that stat failing, that one nresolve feed refused and no
# other, and every digest equal to A's, warm and cold, since only the first
# lookup of the name was answered so.
#
# H2_WIRE_REFUSE=1 is the control on what B counts as a master's answer:
# the relay answers the first nresolve, B's stat of small.txt, with the
# refusal a server sends when it cannot take a request, and drops A's real
# answer. A refusal says nothing of the name, so B must read A as
# unreachable and the stat must fail "not connected". Read as an answer,
# the refusal is the lookup's result: with this one master the stat fails
# with the refusal's own "Operation not supported", and with two the
# quorum reads the name as absent. The run must read one refuse line in
# the trace, that stat failing not connected and neither absent nor
# unsupported, B's nresolve ending ENOTCONN, and every digest equal to A's.
#
# H2_WIRE_STALL=MS is the control on B's bound: B's reply bound is set to
# 2000 ms and the relay holds every frame due to B from the first readdir
# answer, B's listing of CL's root, for MS ms in order. A answers in full
# and B's call must end at its bound with the master read as unreachable:
# the listing fails not connected, B's readdir ends ETIMEDOUT, and the
# reads after the stall find every digest equal to A's. MS must exceed the
# 2000 ms bound.
#
# H2_WIRE_END=aborted, noeof, lost or onefed is the control on how B reads
# the end of a reply. Under the first three B lists an empty directory of
# A's before anything else is listed, and the relay rewrites the closing
# frames of the two getdents calls that listing makes, since the first
# has emitted . and .. and so hides its error: aborted sets their error
# to ABORTED, the code a server ends a request with while its unmount
# drains it, and noeof clears their error and EOF flag, a close with no
# end fed. Neither is an answer about the directory, so the listing must
# fail not connected and B's readdir end ENOTCONN. Taken as an answer,
# aborted fails the listing with ABORTED's own EINTR and noeof leaves the
# element counted in progress, EINPROGRESS. lost sets the closing frames'
# byte count instead, a closing feed carrying a chain, which the kernel
# answers one level up by ending the whole link; the relay arms both
# closes as in every mode, but the link ends at the first, so the second
# call's request never reaches the wire and ends ENOTCONN at the slave
# with no frame, and the run reads one rewrite in the trace and nothing
# after it. onefed is noeof on a listing of the 300-entry
# directory one entry per getdents call, a buffer with room for one entry
# making every readdir ask for one, so each rewritten close follows one
# fed chain: the rule that takes a clean close with no end as an answer
# only from a one-chain descriptor must read ENOTCONN on both, where the
# rule it replaced, keyed on the count, took the chain as the answer. The
# caller sees neither: each call has emitted its one entry before the end
# is judged and the kernel returns the entries written, so the listing
# completes, and the reading is the element's own log line.
#
# H2_WIRE_SILENCE=1 reads the keepalive: after every read above, B's bound
# is set to 2000 ms and B looks up a name A does not have, whose answer
# arms the relay's silence, a partition that drops every frame both ways
# with the sockets left open. No request is in flight, so only the
# keepalive can see it: B's kernel must end the link by its own line
# within the bound and a half of the next ping, the element detached by
# the span's deletion before any request, and B's next listing must fail
# not connected at once, under the bound, where a listing that waits out
# the bound times out instead. H2_WIRE_SILENCE=control builds the module
# with HAMMER2_NOKEEPALIVE, which arms no keepalive, and must read the
# opposite: no line, the listing timing out no sooner than the bound, the
# element still registered at B's unmount and detached by the connection's
# end. The caller reads not connected under both, since a timed-out
# element is no answer, so the time and the element's own ETIMEDOUT line
# tell them apart. Under either the plain reads before the silence hold.
# H2_WIRE_SILENCE=abort reads a call that ends while its link's writer is
# aborting it: under the silence, with B's bound at 5000 ms, one more lookup
# is sent and never answered, the relay hangs the pair up, and B's writer
# holds that call's abort 8000 ms after marking it (dmsg_abort_hold_ms). The
# call's own time-out must end it inside the hold. A module whose write to
# such a call runs the abort again hangs there, and B's unmount with it.
# H2_WIRE_SILENCE=late, under H2_WIRE_LINKDEV=1, reads a request made as its
# link ends: one more lookup waits 8000 ms between its test of the link and the
# making of its transaction (rcall_open_hold_ms), and the relay hangs the pair
# up inside that, so B's two link threads are gone when it goes on. It must be
# refused. A module that makes the transaction waits 8000 ms more before
# writing it (rcall_write_hold_ms), and vdc, whose link it was, is unmounted
# inside that: the write then reads a connection freed with its device.
# H2_WIRE_UNCLOSED=1 reads the bound on calls the peer never closes: the
# relay drops the closing frame of every answer to a lookup of a name
# beginning `unclosed.`, pings and every other frame passing. Eighty such
# lookups, sent in turn, time out at B's bound of 2000 ms, B's limit being 64
# (remote_unclosed_max), so the sixty-fifth ended must end the link by the
# kernel's own line. H2_WIRE_UNCLOSED=late sets the limit to 100 and
# delivers each closing frame 3000 ms late, to two such eighties one after
# the other: the calls closed late must leave the count, the link up and its
# files readable. H2_WIRE_UNCLOSED=control leaves the default of 4096, under
# which eighty end nothing, and B's unmount closes them.
#
# H2_WIRE_DETACHWRITE=1, under H2_WIRE_SILENCE=1, then reads whether a
# write reaches the slave element while its only master's slot is
# detached, the first open question of doc/SYNC_DESIGN.md for 1b: B's CL
# is remounted read-write, its root chmodded, which needs no lookup, and a
# name created, which does, and CL's root mode is read from B's media
# before and after each. The checks state what the code predicts; a FAIL
# is the other answer.
#
# H2_WIRE_WINDOW=1 is the control on B's window count: A loads a module
# built with HAMMER2_NOWINDOW, whose server sends every chain of a readdir
# with no continuation, and B a plain one. B's first listing of the
# 300-entry directory must end the link at the seventeenth feed by its own
# line, the readdir ending ENOTCONN and the listing failing not connected;
# every read after it finds the link gone, as under lost. The listings
# before it stay inside sixteen feeds and pass. H2_WIRE_WINDOW=control
# builds B's module with HAMMER2_NOCLIENTWINDOW, which takes those feeds,
# says so once, and lists the directory whole: the failure the count exists
# to stop. The fake pass, a link ended by anything else, lacks the line; a
# server that kept its window gives neither line, so the control is not
# satisfied by a run whose A was built plain.
#
# Four more controls switch off one refusal each in a scratch build of one
# side (the HAMMER2_CTL_ terms in hammer2_os.h) and read what the refusal
# exists to stop; the plain runs read the refusal itself.
# H2_WIRE_ROGATE=control builds B with HAMMER2_NOROGATE: B's CL remounts
# read-write beside the remote master, the live pass then fills the slave,
# and a chmod of small.txt there must reach the slave's inode on B's media
# and not the master's on A's. A create is refused ENOSPC before it gets
# that far, since the reserve check counts masters and the connection
# device reports no free space, so the write is a chmod in emergency mode,
# which the setattr check lets through.
# H2_WIRE_PASSREFUSE=control builds B with HAMMER2_NOPASSREFUSE and loads
# it with sync_snapshot=0: the live pass must write A's files onto B's
# device opened read-only with no refusal line, B's image then holding
# A's file entries by fingerprint.
# H2_WIRE_SNAPROUTE=control builds B with HAMMER2_NOSNAPROUTE under the
# pass: the pass's snapshot of the remote master falls through to the
# local snapshot, which must refuse the connection device before its body
# with EOPNOTSUPP, the snapshot failing by that errno alone and the slave
# copying nothing. Without that refusal the body faults under KASAN, which
# is how the refusal came to exist; any kernel warning fails the run.
# H2_WIRE_SNAPDEL=1 runs the pass with ZZ.decoy-snap made on A by
# `hammer2 snapshot`, an unmounted snapshot the link never took, and the
# relay gives the first SNAPDEL that name in place of the link's own, 13
# bytes as CL.h2sync-src is, since the relay renames only to a name of
# the sent length. The server reads no name since stage 5.5: it deletes
# the link's own snapshot, found by cluster id, and the decoy stays on
# A's image with no not-ours line. H2_WIRE_SNAPDEL=control needs
# H2_WIRE_KO_A, a scratch module whose SNAPDEL deletes by the peer's
# name, which must delete the decoy; one guest reads the cluster-id scope.
# H2_WIRE_SNAPROOT=1 runs the pass with the relay renaming the root A
# feeds in answer to B's first SNAPSHOT: ZZ.h2sync-peer for CL.h2sync-peer,
# the same length, its check set to none so the block's own check cannot
# refuse it first (h2loop --rename-snaproot). B must refuse that root by
# its name, the first snapshot failing EINVAL with the fed-a-root line,
# and a later pass verify, the images equal.
# H2_WIRE_KO_A=<ko> and H2_WIRE_KO_B=<ko> load a prebuilt module on that
# side instead of building one, for a scratch-build control; the header
# names it by sha256 and says it was given. Each side's module is read
# with nm -u against the tree's CONFIG_KASAN, so a run on a sanitizer
# kernel whose module carries no __asan import fails rather than reading
# no report as clean. Under H2_WIRE_PASS=1 each of B's snapshot passes is
# read from its begin to its end line as cluster-sync.sh's tree arm reads
# a change, and every run reads the keepalive's leg through A from the
# relay's microsecond us= field; see doc/history/harness-notes.md.
# H2_WIRE_SRCGATE=1 makes A's image with ZZ.h2sync-src and ZZ.h2sync-peer
# beside ROOT, at newfs_hammer2, since pfs-create refuses both suffixes,
# and before any link asks for each read-write, then read-only: a PFS of
# either suffix is a source a pass reads as immutable, and a mount of
# either kind would hold it against the next pass's delete, so all four
# must be refused with A's line each, and A's image must name both PFSs
# and hold no file written there. mount -w, since without it mount(8)
# retries read-only on EROFS. H2_WIRE_SRCGATE=control builds A with
# HAMMER2_NOSRCGATE, under which each mounts both ways and the file
# written there is on A's image.
# H2_WIRE_ADMIT=1 removes B's .none marker before its dial: h2service
# must refuse the row as DragonFly's daemon refuses an unknown host, and
# the dial then made with the marker back proceeds as a plain run.
# H2_WIRE_ADMIT=control builds B's h2service with H2SERVICE_NOADMIT, which
# must dial with no marker and no key, and B registers A's master.
# H2_WIRE_CONNWAIT=1 builds B with HAMMER2_CONNWAIT, which holds B's
# reconnect a second between its reader's start and the rest of its setup,
# so A's LNK_CONN, queued at the relay since A dialed, is read in the hold:
# with the callback installed before the reader, B must still read A's
# PROTO_2 and the run pass as a plain one. H2_WIRE_CONNWAIT=control adds
# HAMMER2_NOCONNFIX, which installs the callback where upstream does,
# after the hold: B must then answer the CONN with no callback, never read
# PROTO_2, close A's spans and register nothing, the link failure seen
# once by chance in wire-run-20261026-060929. Each reads B's hold line, so
# a module built without the hold passes neither.
#
# H2_WIRE_LINKDEV=1 reads the third way an element leaves. B's row and dial
# go through a second volume, vdc, mounted beside B's own, so the link is
# vdc's and the element's local device is vdb. The unmount helper ends a
# device's connection before it scans the PFSes, so on one volume the
# connection's end always detaches the element first; here B's vdb leaves
# with the link still up, and the element must be detached once, by the
# unmount's own detach in hammer2_pfsfree_scan(), before vdc's unmount ends
# the link. The plain run reads "connection ended" and no other path
# prints "unmount".
#
# H2_WIRE_SLOTHOLD=1 reads what keeps a connection's device under a
# frontend that has read its slot. B's module is built with
# HAMMER2_LOCKDEBUG, whose slot_hold_ms makes hammer2_pfs_in_error() wait,
# inside its read section, between reading a remote element's slot and
# looking at the device. After every read above, B's CL is unmounted and
# mounted again, so no inode but its root holds a proxy and the link's end
# leaves the device no reference; fsyncs of CL's root directory run with
# the hold at 1500 ms, and B dials again, which ends the first link under
# them. The run must read the device's "freed" line between one hold's two
# lines, every fsync 0, and no report. =control builds B with
# HAMMER2_NOSLOTGRACE as well, which frees the device at once: on a KASAN
# kernel the read after the hold is reported in hammer2_vop_fsync, and on
# any other the control is COULD-NOT-RUN, since nothing there sees a read
# of freed memory. A run where no hold spans the free has driven nothing,
# and says so in place of a pass.
#
# H2_WIRE_SNAPHOLD=redial and =unmount read what keeps a connection's
# device under the delete of a snapshot taken on it, which goes on to ask
# the master to delete its own after the snapshot's PFS here is freed. The
# pass runs first, as under H2_WIRE_PASS=1. Then B's CL is unmounted, so no
# inode of it holds a proxy, B's module, built with HAMMER2_LOCKDEBUG, has
# snapdel_hold_ms set, and A writes a third set. The pass that copies it
# waits before it deletes its snapshot, and waits again in the delete once
# the PFS is freed. redial: B dials again inside the first wait, which ends
# the link, so the snapshot's PFS holds the device's last references when
# the pass deletes it. unmount: B's device is unmounted inside the first
# wait, so the pass's delete is refused the lock and the unmount deletes the
# snapshot after it has ended the link. Either way the device must outlive
# the second wait and be freed within a second of its end, with no report:
# freed later, something else held it and the arm drove nothing. The control
# is a module whose delete takes no reference of its own, handed in as
# H2_WIRE_KO_B, on a KASAN kernel: the device is freed inside the second
# wait and the delete's next look at it is reported.
#
# H2_WIRE_SNAPHOLD=refuse reads what becomes of a snapshot of a remote
# source whose delete the lock refused to a holder that is no unmount. A
# second volume is attached to B as vdc. Inside the pass's wait B mounts
# it with pfsalloc_hold_ms set, which holds hammer2_mntlk in
# hammer2_pfsalloc() past the wait's end, so the pass's try at the lock
# is refused and its snapshot's PFS stays in memory with the link up.
# Both waits are then disarmed and A writes a fourth set. The pass that
# copies it must delete the left snapshot first, by its stale line, and
# at the end B's one connection device must be freed once and the module
# must report no object left at its last unmount, which it prints as a
# count and a kernel warning. A module that does not look for the left
# snapshot takes a second beside it and fails all three; it is the
# control, handed in as H2_WIRE_KO_B.
#
# H2_WIRE_SNAPHOLD=refusecut is the same refusal with no fourth set: the
# relay then hangs the pair up and nothing dials again, so B's element
# is detached by the spans the link's end deletes and every pass after it
# finds no source. One of those passes must delete the left snapshot
# before B's unmount, which then has none to delete. The connection
# device keeps the link's reference until hammer2_remote_conn_end(),
# which only a second dial or the teardown runs, so it is freed at B's
# unmount, once, and not before. A module that looks for the left
# snapshot only below its test for a source leaves it to the unmount's
# cleanup and fails that check alone; it is the control, handed in as
# H2_WIRE_KO_B.
#
# H2_WIRE_SNAPHOLD=newkey, under H2_WIRE_TLS=1, is a member that dials again
# by a second key while the link of its first is up. The pass waits as for
# redial, both sides dial through a second relay a hundred ports above the
# first, and B takes the element from the first link to the second. Two
# gaps the module closes are held open: detach_late has B's old link leave
# its slot, so the new one's registration meets it, and snaps_leave has A's
# old link keep the snapshot it held, as a crash of A does. B must count
# one master and read through it; A's next snapshot, under the second
# connection's name, must delete the one left under the first's. The
# controls are two modules: B's whose registration detaches no other slot
# counts two masters, and A's which deletes no other connection's snapshot
# leaves CL.h2sync-peer on its media until A unmounts.
#
# H2_WIRE_FREEHOLD=1 reads the unmount that leaves nothing mounted against
# a connection device not yet freed. The device's free runs on the module's
# work queue and releases its DIOs there; cdevfree_hold_ms, set on B's
# HAMMER2_LOCKDEBUG module before its unmounts, has that free sleep 15 s
# first. B's last unmount must wait for it: the hold's end before that
# unmount's line of counts, every count 0, no "left" line and no report. A
# module whose unmount reads the counts without waiting prints the DIOs as
# left and warns; it is the control, handed in as H2_WIRE_KO_B.
#
# H2_WIRE_JOIN=1 reads which slots of B's CL get a synchronization thread
# once a local element joins a cluster that has a remote one. After the
# pass's reads B's CL is unmounted and B creates CLM, a MASTER of A's
# cluster id, on a volume of its own, vdc: B's own rows carry the level
# its passes wrote, under which a blank master is refused, and that
# refusal is read first. hammer2_pfsalloc() adds CLM beside the slave and
# A's master; two masters are counted, so CLM's slot gets a thread, the
# premise, a MASTER getting none in a cluster of one. The remote master's
# slot must get none, its element being A's to write: one h2nod-CL
# thread, the slave's, and no refusal on clindex 1, read after CLM's
# second pass. CLM is then deleted, which must stop its thread, and vdc
# unmounted, through which A's element must stay registered. A module that
# starts a thread on every slot runs two and refuses clindex 1: the control.
#
# H2_LEASE=ackcut|ackidle|clientcut|copy|demote|elcut|elect|down|full|gap|gone|healthy|idle|join|joinpre|lapse|mediaerr|mount|nolink|outage|promote|prune|pruneraise|quiet|relink|renew|restart|replica|rodev|rootattr|stale|syncfs|wait runs an election of section 3 of
# doc/LEASE_PROTOCOL_DESIGN.md on two masters, under H2_WIRE_TLS=1, since
# the lease commands are served only on a link whose key binds the cluster
# (A1). B's CL is a MASTER of A's cluster id, both are mounted read-only
# before the dial (a PFS mounted read-write is not registered as a remote
# element, the stage-2 gate; each device stays read-write by its ROOT, so
# the grant can commit), each side's row names the other, and neither runs
# a snapshot pass
# (sync_snapshot=0), whose verified verdict would write a cut into the rows
# the compare reads. Both modules are built with HAMMER2_LOCKDEBUG for the
# lease_elect and lease_grant parameters. The compare's last key is the
# lower raw pfs_fsid, so each side's is read and the lower called L, the
# higher H; the conversion from the utility's string is checked by the
# cluster id's, which the rows on each image hold raw. elect: H, L, H, L,
# where H answers that another member leads and L takes terms 1 and 2.
# down: the relay hangs the pair up and B is refused three times by rule
# 1, its record unchanged. gap: H's record raised to K + 1 by two grants,
# then L elected at K + 2 in one round by rule 3 on the gather's reply.
# gone: L's election held after its gather (lease_elect_hold_ms), its CL
# unmounted in the hold, the election ending with ENOENT; then the CL
# mounts again, which waits on hammer2_mntlk, and L elects at term 1, which
# an election flag left set would refuse with EBUSY. mount: L's CL
# remounted read-write asks for the term (section 4, M3) and is elected at
# term 1, its element of H detached by the grant, and writes a file as the
# holder on a quorum of one; H's remount to read-write is then refused
# EROFS. nolink: the relay hangs the pair up and B's remount to read-write
# is refused ENOTCONN by rule 1. restart: L elected by its remount,
# unmounted, H's remount refused ENOTCONN by rule 1 since L, unmounted,
# answers no lease request, then L's fresh read-write mount elected at
# term 2, since a mount is a term change. replica: H's CL, mounted
# read-only before the dial, becomes a replica when the dial adds its row;
# L elected by its remount writes two files; H reads the first through
# L's element alone (R1), its own element never holding it, then with the
# link hung up reads the second ENOTCONN. rodev: B's row is added and
# B's ROOT unmounted before the dial, so B's CL mounted read-only is its
# device's first mount and a member's, which opens the device read-write;
# a grant of term 1 there commits through the replica's own element, and
# the mount stays read-only to a change of its root; then ROOT and the CL are mounted
# as the setup left them, and the dial adds no second row. join and
# joinpre read section 4's route 2: a third disk, vdc, carries a MASTER of
# CL made on B before B's own CL, alone on its device so it joins nothing,
# and is copied for A, since L, the guest that opens it, is known only once
# both CLs are mounted. join: L elected by its remount, then the disk's
# ROOT mounted on L, which opens it: the join refused with one line, a
# pfs-create of the cluster id there refused EBUSY, a second election of L,
# which a second local master would refuse, elected at term 2, and L
# writing as the holder. joinpre: the disk opened on L before the dial, so
# its MASTER joins L's CL before the rows make it a member; L registers H
# at clindex 2 with three masters, its remount to read-write is refused
# EBUSY with more than one local master, and none of its slots, holding no
# term, skips a pass as a holder's. copy: L elected by its remount; H,
# the replica, turns its snapshot pass on; L writes two files, and a
# verified pass, its source the holder's element (section 5), writes both
# to H's own media, read from the device after ROOT's sync commits it (the
# pass's flush writes no volume header on a replica); each fsync waits for H's credited VERIFIED; with the link hung up L writes a
# third, whose fsync answers ETIMEDOUT at the 3 s the cell sets lease_ack_ms to (inside the holder's 10 s bound), and H's passes
# find no source, verify nothing and leave it off H's media, and an fsync waiting when L's remount to read-only ends the term answers EIO; H's rows
# carry its verified cut. prune (N8d): copy's start with one file, which
# H's unpruned pass verifies, commits and has credited; then sync_prune is
# set on H with sync_prune_k 48, L writes 100 small files, whose pass on H
# compares more inodes than a narrowed round holds and so adopts its
# generation (until 1.0.163 a narrowed verification adopted none, and on a
# remote slave a pass over one file is narrowed), lease_ack_ms 10 s on L, and L writes a
# second file: H's pass prunes to a verification that keeps its target
# and neither commits nor acknowledges, and L's fsync answers ETIMEDOUT at
# the bound; its control is a module whose acknowledgment does not wait
# for a whole verification. idle: L elected by its remount writes one file
# after H's snapshot pass is on, H's pass verifies it, and with L quiet and
# the link up H's thread polls idle; the cell reads what each idle poll
# compares (the replica's root tid against the holder's) and whether it runs the idle stamp, which I2 refuses on a replica, then an fsync of the unchanged file on L, which returns at once (the idle compare); H2_LEASE_LIVE=1, its
# control, turns the live pass back on at the idle step; H2_LEASE_VSKEW=1 or 2, copy's, sends H's VERIFIED with its term or cut one past; H2_LEASE_ACKIDLE=1, idle's, skips the idle compare; H2_LEASE_HINTOFF=1, copy's, sends L's fsync no hint; H2_LEASE_FROZEN=1, idle's, then freezes both of L's mounts and hashes its device across three of H's polls, and H2_LEASE_FROZEN=ctl does so with H's sync threads frozen, its control; H2_LEASE_FROZEN=replica freezes H's mounts instead, L's file written first; H2_LEASE_SNAPIOC=1, idle's, runs a snapshot ioctl on L's ROOT with nothing frozen, the remount and the server's snapshot for H's poll already taken, so lockdep has seen every edge of the cycle the ioctl's sync under bulklk closed. ackidle: after idle's first verified pass H holds its next one 15 s before its level (sync_level_hold_ms); L fsyncs a new file (T1), and once H's pass for it is held, fsyncs that unchanged file again (T2), which sleeps in the acknowledgment wait; the credit for T1 lands below T2's ticket, and T2 must answer 0 by the idle compare read again after the credit, not ETIMEDOUT at L's 30 s bound; H2_LEASE_ACKIDLE=1 is its control too, and a module without the re-read handed in as both H2_WIRE_KO_A and H2_WIRE_KO_B the other (p8-notes/lease27/expected.md in the data tree). mount, restart, replica and join turn the wait off (lease_ack_off). Each cell's control is a module built without the rule it reads, handed
# in as H2_WIRE_KO_A and H2_WIRE_KO_B. The records are read from both
# images after the unmounts. Expected readings and the controls are in
# p8-notes/lease5/expected.md in the data tree.
#
# H2_WIRE_SEEKTIME=1 times the seek a remote element serves: A writes a
# 1 GiB file with every block written, seekdense.bin, and B asks SEEK_HOLE
# at 0 on it three times, each through hammer2_seek_scanall(), whose DEFER
# trigger names this reading. The digests read the file too, warm and
# cold, so each guest phase is given 900 s.
# H2_WIRE_STALE=1 reads bmap's answer with a local element behind the focus.
# It runs the pass, then B's device is opened again read-only and both sides
# dial again, so B's pass refuses and the slave keeps what it copied; A then
# rewrites the first 64 KiB block of the 512 KiB file. fiemap on B must report
# that block with no address, since the slave's copy is older than the
# master's, and the file's other blocks and an unchanged file at the slave's
# own address. The images must differ by that one data block. A slave brought
# level by its pass reports every address, which is the fake pass this mode
# rules out, and a slave matched to nothing reports none for the unchanged file.
#
# H2_WIRE_RETYPE=1 is the control on the shape the slave's pass reads, under
# the pass: the relay gives the first directory entry A feeds in answer to
# one of B's scanall requests the type of a data block and signs the frame
# again. B must refuse that feed, end the scan ENOTCONN and fail that pass
# with no verdict of verified, and a later pass must bring the slave level
# with the master all the same; a pass that took the block beneath the
# directory would leave a data block on B's media the master's has not.
# H2_WIRE_RETYPE=2, under H2_WIRE_PRUNE=1, does the same to the first range
# record a pruned pass is fed, the more pass's: refused, which ends that
# call and not the link, as every refused feed does; that pass unverified
# and adopting nothing, and the pass after it pruning again below the
# generation adopted before it, and verifying.
#
# H2_WIRE_PRUNE=1 runs lever 2 over the wire under H2_WIRE_PASS=1: A's fill
# gains the 5000-file bulk, so its inode index holds indirect blocks a later
# pass leaves unchanged, and B's sync_prune is set before any pass, with
# sync_prune_k 1, so every pass that prunes to its verdict is audited
# (N8d) and verifies whole, and at least one audit must read clean.  The
# first pass is unpruned with no generation.  B then waits for its idle
# stamp, the live pass a verified snapshot pass brings, before the more
# set is written, so that a snapshot pass and not the stamp carries it;
# the more pass prunes below the candidate A sent, A feeds range records
# and B skips every one while carrying the set, and the media compare as
# on any pass.  The other values are its controls, one a
# run: veto builds A with HAMMER2_LOCKDEBUG and arms its sync_veto_hook 3
# before the more set, so A's own queue leg refuses that snapshot's
# candidate and B's pass reads the remote veto; forged
# needs H2_WIRE_KO_B, a module whose long scan request asks one above the
# generation it holds, which A must refuse and scan whole; oldmaster needs
# H2_WIRE_KO_A and oldslave H2_WIRE_KO_B, each built before the wire carried
# the candidate, and neither pair prunes.
#
# H2_WIRE_TLS=1 runs the link over kernel TLS with a pre-shared key, stage
# 5 of the cluster note: the relay copies bytes (h2loop --raw 1), which it
# must, since it cannot read TLS records, and each kernel's handshake runs
# end to end through it with the tlshd on its own guest. One identity and
# one 32-byte payload are made here per run and carried into each guest's
# keyring over ssh's stdin, never written to a file; the payload is the
# secret both guests share, so it cannot stay on one of them as the
# one-guest harness's keys do. A dials as the server, admitting its own
# key's serial, and B as the client. Each guest captures its end of the
# relay's port, which must hold TLS records and no dmsg header, and the
# relay counts the same in the bytes it copied; the link must reach the
# message threads on both sides after a handshake its tlshd completed,
# with kTLS installed both ways. Each side's TLS dial with only a .none
# marker present is refused first, the daemon's .pub rule. H2_WIRE_RAW=1
# is the plaintext control: the same raw relay with no TLS, whose captures
# and counts must hold the header. H2_WIRE_TLS_WRONG=1 gives B the same
# identity with another payload: no link, a refusal line on each side and
# no element. The raw relay acts on no frame, so the frame controls are
# refused beside it; H2_WIRE_PASS=1 runs over it, and the keepalive's
# round trip, read from frame stamps, is not read.
#
# Exit 2 is COULD-NOT-RUN. Needs both guests (H2_GUEST_A, H2_GUEST_B), a
# kernel tree at KDIR matching the kernel both run, newfs_hammer2 here and
# hammer2 on the guests. Every run keeps both kernel logs and the relay's
# trace under the fixture directory.
set -u
cd "$(dirname "$0")/.." || exit 2

FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
GA=${H2_GUEST_A:-artix-s6-kde}
GB=${H2_GUEST_B:-artix-s6-h2b}
SA=${H2_GUEST_A_SSH:-root@192.168.122.16}
SB=${H2_GUEST_B_SSH:-root@192.168.122.64}
HOST_ADDR=${H2_HOST_ADDR:-192.168.122.1}
PORT=${H2_RELAY_PORT:-4800}
SEED=${H2_WIRE_SEED:-11}
REKEY=${H2_WIRE_REKEY:-0}
STRIP=${H2_WIRE_STRIP:-0}
DIRENT=${H2_WIRE_DIRENT:-0}
REFUSE=${H2_WIRE_REFUSE:-0}
STALL=${H2_WIRE_STALL:-0}
END=${H2_WIRE_END:-}
# H2_WIRE_PASS=1 runs the slave's synchronization pass over the wire: B's
# device stays writable (no second read-only open between the row and the
# dial), and the pass copies A's CL onto B's media, read by the host from
# both images after the guests are down, fingerprinted as cluster-sync.sh
# fingerprints its two volumes and checked by fsck_hammer2.  The pass reads
# a snapshot the master takes on its own device at B's request and serves
# over the link, deleted at B's request when the pass has verified; a
# second set written on A after the first pass must reach B's media by a
# later pass, and at the end neither image holds a snapshot of the pass.
# Each verified pass, and no other, writes its cut into B's copyinfo[]
# rows for the cluster as the replica's level, which
# script/h2-voldata.py reads from B's media at the end; A's rows carry
# none. A module older than the record fails that check.
# H2_WIRE_WALKS=0 sets B's sync_walks to 0 under H2_WIRE_PASS=1, the
# carried pass the levers are read against: its passes must take no stamp
# alone, resume no scan and narrow no round. A power cut reloads B's
# module, so the knob is refused beside one.
PASS=${H2_WIRE_PASS:-0}
WALKS=${H2_WIRE_WALKS:-}
SILENCE=${H2_WIRE_SILENCE:-0}
DETACHWRITE=${H2_WIRE_DETACHWRITE:-0}
UNCLOSED=${H2_WIRE_UNCLOSED:-0}
WINDOW=${H2_WIRE_WINDOW:-0}
ROGATE=${H2_WIRE_ROGATE:-0}; PASSREFUSE=${H2_WIRE_PASSREFUSE:-0}; SNAPROUTE=${H2_WIRE_SNAPROUTE:-0}
SRCGATE=${H2_WIRE_SRCGATE:-0}
SNAPDEL=${H2_WIRE_SNAPDEL:-0}; ADMIT=${H2_WIRE_ADMIT:-0}; CONNWAIT=${H2_WIRE_CONNWAIT:-0}
LINKDEV=${H2_WIRE_LINKDEV:-0}
SLOTHOLD=${H2_WIRE_SLOTHOLD:-0}
SNAPHOLD=${H2_WIRE_SNAPHOLD:-0}
FREEHOLD=${H2_WIRE_FREEHOLD:-0}
JOIN=${H2_WIRE_JOIN:-0}
LEASE=${H2_LEASE:-0}
LIVE=${H2_LEASE_LIVE:-0}	# the idle cell's control: the live pass on a replica again
VSKEW=${H2_LEASE_VSKEW:-0}	# copy's control: H's VERIFIED sent with its term (1) or cut (2) one past
ACKIDLE=${H2_LEASE_ACKIDLE:-0}	# idle's control: L's idle compare skipped, the clean fsync waits out the bound
HINTOFF=${H2_LEASE_HINTOFF:-0}	# copy's control: L's fsync sends no hint, H's pass waits out its poll
FROZEN=${H2_LEASE_FROZEN:-0}	# idle's: L's device hashed with both its mounts frozen; ctl, H's threads frozen too; replica, H's mounts frozen instead
case $FROZEN in 0|1|ctl|replica) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_FROZEN is 0, 1, ctl or replica" >&2; exit 2;; esac
# H2_LEASE=full, F1 (doc/LEASE_PROTOCOL_DESIGN.md, section 5): the holder's
# reserve reads the replica's room. H's ROOT is filled until H's device has
# H2_LEASE_KEEP MiB (128) above its reserve, then L's fsync of 1 MiB is
# credited with H's figure, then the arm H2_LEASE_FULL: full (L writes 512
# MiB, refused ENOSPC past H's room, its fsync 0), flushed (H's threads
# frozen, L writes 60% of H's room with dd's fsync, which answers ETIMEDOUT
# once committed, then as much again, refused partway), oldpeer (H's
# VERIFIED sends reserve 0, L's 512 MiB admitted), nolink (the relay hung
# up after the credit, L's 512 MiB admitted), late (the credit first, then
# H filled to 64 MiB, L's 256 MiB admitted and its fsync ETIMEDOUT, H's
# pass unverified with its target kept), long (H not filled; L writes one
# file of H2_LEASE_LONG MiB, 128, under H2_WIRE_DELAY, so that H's scan of
# it needs longer than remote_timeout_ms: asked in pieces each request is
# answered inside the bound and L's fsync returns 0), slowsnap (H not
# filled; every snapshot L takes is held 12 s inside its flush, as a sync of
# much dirty data holds one, so each outlasts its request's bound: H's next
# request takes the one that came late and L's fsync returns 0). Expected readings in
# p8-notes/lease18/design-reading.md in the data tree.
FULL=${H2_LEASE_FULL:-full}
case $FULL in full|flushed|oldpeer|nolink|late|long|slowsnap) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_FULL is full, flushed, oldpeer, nolink, late, long or slowsnap" >&2; exit 2;; esac
LONG=${H2_LEASE_LONG:-128}
[ "$FULL" != long ] || [ "${H2_WIRE_DELAY:-0}" -gt 0 ] || { echo "wire: COULD-NOT-RUN: H2_LEASE_FULL=long needs H2_WIRE_DELAY, or its file crosses inside the bound" >&2; exit 2; }
# H2_LEASE=renew, the renewal (doc/LEASE_PROTOCOL_DESIGN.md, section 8):
# L's remount elects it, the link is held 30 s while H, the replica, sends
# its record every L/4, then the relay hangs the pair up and 10 s more are
# read. The holder's anchor ages and the replica's renewals are counted at
# the hang-up and after. Controls: H2_WIRE_KO_A/B, one side's module
# without the renewal (no renewal either way, the link up until the
# hang-up), or with the holder's anchor write removed (ages never read).
# Expected readings in p8-notes/lease19/design-reading-a.md in the data
# tree. Since part (b) the holder lapses 10 s after its newest renewal,
# announced once by its work item, and renew waits for that line.
# H2_LEASE=lapse, the holder's bound (part b): renew's start, then the
# replica's next renewal held 13 s by lease_renew_hold_ms, so L's bound
# passes on a live link: one lapse line, the held renewal and those after
# it refused, no anchor after the lapse, no renewal recorded after the
# first refusal. H2_LEASE_LAPSE=grant sets the hold, 30 s, before L's
# remount instead, so L's only anchor is its grant's: L lapses 10 to 11 s
# after asking and refuses H's first renewal. Expected readings in
# p8-notes/lease19/design-reading-b.md.
# H2_LEASE=wait, the voter's wait (part c): renew's start, then L remounts
# read-only, ending its term, and read-write at once. H refuses L's next
# term, promised by its newest renewal, until W after it on H's clock; L's
# election waits, asks once more, and is elected one term later.
# H2_LEASE_WAIT=open hangs the pair up after L's read-only remount, closes
# and opens H's device and redials, so H's promise is its device's setup's.
# Since part (c) a re-election inside W of a served grant waits too
# (elect, restart, join). Expected readings in p8-notes/lease21/expected-c.md.
WAITARM=${H2_LEASE_WAIT:-renewal}
case $WAITARM in renewal|open) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_WAIT is renewal or open" >&2; exit 2;; esac
FKEEP=${H2_LEASE_KEEP:-128}
# H2_LEASE=promote, the promotion's rollback (row 8, increment 2): L
# elected writes lw, credited by H's verified pass (cut C); H's next pass
# is held 30 s after its first round, which copies L's lw2 (unacknowledged:
# L's bound on the acknowledgment is 1 s), so H's element holds lw2 beside
# a target at C; L remounts read-only and answers every lease command with
# a lost record (lease_rec_lost), a replaced device, the one shape in which
# a replica leads with two masters; H's remount to read-write elects it at
# term 2, ends the held pass at its round, rolls the element back to the
# target, raises its transaction id past C and the root, and writes, with
# no wait for an acknowledgment (L, the demoted holder, holds lw2, which
# rule 2 is for, increment 3). H then holds lw, not lw2. H2_LEASE_PROMOTE=long holds the rollback 12 s past its
# first round, longer than L, and reads that H, which L renews only once it
# holds the term, asked for it again and is not down at its first write. H2_LEASE_PROMOTE=frozen
# freezes H's ROOT, a sibling PFS on CL's device, before H's remount: the
# thread refuses the rollback, the remount answers EBUSY, H stays read-only
# and not the holder, its record keeps data_term 1 and the target, nothing
# is raised; H's sync threads are frozen before ROOT is thawed so no later
# pass moves the record the image is read for. H2_LEASE_PROMOTE=level holds
# H's pass that copied lw2 30 s after it verified and deleted its target and
# before its level (sync_level_hold_ms), so H's election finds no target,
# asks no rollback and takes term 2 held inside the hold; the level the pass
# then records must not overwrite the held record. H serves lw and lw2, both
# verified, and writes. Expected readings in p8-notes/lease23/expected.md.
PROMOTE=${H2_LEASE_PROMOTE:-short}
case $PROMOTE in short|long|frozen|level) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_PROMOTE is short, long, frozen or level" >&2; exit 2;; esac
# H2_LEASE=demote, the demoted holder's first pass (row 8, increment 3,
# rule 2): as promote's short arm to H's held pass, which copies lw2; L
# then writes 100 files (lb) and lw3, which no pass copies, and ends its
# term by unmounting CL and mounting it read-only with ROOT and the link
# left up (H2_LEASE_DEMOTE=remount: a remount to read-only), so L's CL
# gets H's element only from the mount's registration retry. H's remount
# to read-write elects it at term 2 (L answers with a lost record) and
# rolls its element back, then H writes its own lw3, and hw, acknowledged. L, a replica
# whose record says held at data term 1, asks H's record, finds term 2
# held, and its pass replaces every chain at or past H's cut: L's CL is
# then H's entry for entry and block for block on the media, lb and lw2
# gone, lw3 H's, and L's rows at data term 2, not held.
# H2_LEASE_DEMOTE=lost sets H's lease_rec_lost before its election, so H
# answers L's ask with no record: L runs no pass and keeps held. Expected
# readings in p8-notes/lease24/expected.md.
# H2_LEASE_DEMOTE=cut and =full are the state model's "repair interrupted"
# and "ENOSPC during repair", the repair being this pass. cut holds L's
# demotion pass after its first round and cuts L's power there: L, booted
# and dialed again, must demote again at the same cut and end as above. H's
# term outlives the boot by a bound of ten minutes (remote_timeout_ms), set when H's promise to L is over, since it sizes the election's wait too.
# full leaves L's device 32 MiB above its reserve and has H write 256 MiB
# with L's threads frozen, before L's pass: no pass may verify and L's record must keep data_term 1
# held; with ROOT's filler removed and freed by two bulkfree scans the
# next pass verifies and L ends as above.
# small is remount's with one more file: H's first after its election, hs,
# 200 bytes and so embedded in its inode, takes the number of a file with
# blocks that L lost. L's pass puts the one inode in place of the other, L
# reads hs, and H then grows it to 1 MiB, which L's next pass copies. A
# block L writes into lw after the last pass goes out at an id below the cut
# (write_tid_next), as a stalled writer's would, and must be H's after it.
DEMOTE=${H2_LEASE_DEMOTE:-mount}
case $DEMOTE in mount|remount|lost|cut|full|small) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_DEMOTE is mount, remount, lost, cut, full or small" >&2; exit 2;; esac
# H2_LEASE=elcut, row 9 (doc/LEASE_PROTOCOL_DESIGN.md, section 13): L,
# elected at term 1, its file copied by H's pass and its CL remounted
# read-only, remounts it read-write with fail_lease_at=$H2_LEASE_ELCUT, so
# its election holds at prepare (gathered, nothing granted), persist (its
# own grant committed, nothing asked) or grant (a majority's grants
# counted, nothing held). The host destroys L's guest there and reads its
# image; H, its link hung up, is refused a read-write remount for want of
# a majority's records; L boots again on what the cut left, its key
# provisioned again as at setup, both redial over TLS, L reads H's record
# by a LEASEREC and remounts read-write, which takes the next term.
# H2_LEASE_ELCUT=alone: once H's promise to L has run out (W, 10.012 s from
# its last renewal), L's election is held after its gather while the relay
# hangs the pair up: L's own grant alone, ENOTCONN, its term persisted and none
# held. L is the candidate and not H, whose refusal is for want of L's
# record alone: L's remount read-only released its term, the replica
# having verified lw. Expected readings in p8-notes/lease25/expected.md.
ELCUT=${H2_LEASE_ELCUT:-prepare}
case $ELCUT in prepare|persist|grant|alone) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_ELCUT is prepare, persist, grant or alone" >&2; exit 2;; esac
# H2_LEASE=ackcut, row 10 (doc/LEASE_PROTOCOL_DESIGN.md, section 13, "A
# dies after commit acknowledgment"): L, elected at term 1, its first file
# verified by H's pass, writes a second with an fsync under a 10 s bound,
# whose return is H's VERIFIED. H's own device is read at once and L's
# guest destroyed with no remount between, by elcut's cut; H's device is
# read again with L down, H's link is hung up and its read-write remount
# refused, and L boots again, redials over TLS and is elected at term 2.
# The subject is the acknowledged file named by H's device at the return
# and with L down; its control is the module whose replica does not commit
# at its verdict. Expected readings in p8-notes/lease26/expected.md.
# H2_LEASE=mediaerr, section 14's "local media failure" from the side the
# replica sees: L, elected at term 1, its first file verified by H's pass,
# writes a directory of 100 files whose syncfs meets a failed cache flush
# (fail_cache_flush, before the volume header), so L's device is in error
# and its media never name the directory.  H's own device is read after its
# next pass, or 120 s without one: it must not name what L's cannot commit.
# L's term stops at the failure and not at its bound: its next read answers
# EIO, and H's renewals are refused over a link that is up.
# L's guest is destroyed and booted again as ackcut's is, elected at term
# 2, and writes the same names with other bytes; H's pass verifies, and the
# two images must then hold one CL, entry for entry and block for block.
# Expected readings in p8-notes/lease28/expected.md.
# H2_LEASE=clientcut, section 13's "client disappears during a
# transaction": the client is L's own host.  L, elected at term 1, its
# first file verified by H's pass, has H's sync threads frozen, writes lw2
# with an fsync that waits for H, writes lu with none, and its guest is
# destroyed before the fsync returns.  L's cut image is read on the host
# for both names; L boots again as ackcut's does, is elected at term 2,
# and H's threads are thawed.  Neither write was acknowledged, so either
# may be there or not; what must hold is that both images carry what the
# cut left on L, entry for entry and block for block.
# H2_LEASE_CLIENTCUT=held leaves H's threads frozen after the return: the
# control, whose images differ by lw2.  Expected readings in
# p8-notes/lease29/expected.md.
CLIENTCUT=${H2_LEASE_CLIENTCUT:-thaw}
# H2_LEASE=healthy, section 13's healthy cell with two masters: L, elected
# at term 1, writes 100 files with an fsync each and a syncfs, and is
# remounted read-only, which releases its term at the cut H verified; H is
# elected at term 2 at once, no promise waited for, and L's demotion pass
# acts on nothing below the root. H writes 100 in its turn, each fsync
# waiting for L, and hands the term back the same way; L, at term 3,
# writes 10 and releases again, so its image carries a released record.
# H2_LEASE_HEALTHY=behind: H's threads frozen, L writes one more file with
# no sync before its remount: the term ends held and H is refused EROFS.
# H thawed, L is elected again, syncs, releases, and H is elected.
# H2_LEASE_HEALTHY=shared: the files one holder leaves in memory and the
# next changes. L makes one before its row makes it a member and holds it
# open; it then writes six, reads them back and keeps two open; H, elected,
# appends to one, truncates one, rewrites a block of one L has mapped, renames
# one, deletes one, puts a new file under the first's name and changes the
# root's mode. L, a replica, reads what H has, by name and through the open
# descriptors, before it takes the term back and after, and appends to the
# file H had grown: H then reads its own bytes with L's behind them.
# H2_LEASE_HEALTHY=overtake: L, its term released, is elected again and stops
# with term 2 on its own media and H not asked yet (fail_lease_at persist,
# 120 s).  In that hold L sends the question its sync thread asks at every
# poll, and H, asked to mount read-write, gathers L's record in an election
# of its own and is refused, L leading.  Neither may raise H to term 2, or H refuses the request that
# comes after as one already granted.
# Expected readings in p8-notes/lease32/expected.md.
HEALTHY=${H2_LEASE_HEALTHY:-tree}
case $HEALTHY in tree|behind|shared|overtake) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_HEALTHY is tree, behind, shared or overtake" >&2; exit 2;; esac
case $CLIENTCUT in thaw|held) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_CLIENTCUT is thaw or held" >&2; exit 2;; esac
# H2_LEASE=relink, section 13's "transport reconnect during
# synchronization" and section 14's reconnection: L, elected at term 1
# with a bound of 30 s (remote_timeout_ms), its first file verified by H's
# pass, writes lw2 with an fsync that waits; H's pass is held after the
# round that copied it (sync_round_hold_ms), the relay hangs the pair up
# in the hold and both ends dial again over TLS.  The held pass must end
# unverified with its target standing, the next one find that target and
# verify, and L's fsync return 0 in term 1, its renewals going on over
# the new link.  H2_LEASE_RELINK=late leaves L's bound at 10 s and dials
# 15 s after the hang-up: the control, whose term lapses under the fsync.
# =replay and =flip end the link by the bytes and not by a hang-up: the
# relay sends the next TLS record twice, or with a bit changed, and the
# end that reads it must fail the record (TlsDecryptError, one on the two
# guests) and end the link.  The next record of an idle link is a
# keepalive, 5 s apart, so the hold is 9 s there.  H2_WIRE_DELAY=<ms>
# holds each read of the relay up to that long, in order, under any cell.
# Expected readings in p8-notes/lease30/expected.md.
RELINK=${H2_LEASE_RELINK:-inside}
case $RELINK in inside|late|replay|flip) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_RELINK is inside, late, replay or flip" >&2; exit 2;; esac
# H2_LEASE=rootattr, section 6's claim for the one inode no parent's
# blockset names: L, elected at term 1, its first file verified by H's
# pass, has H's sync threads frozen and changes the mode of CL's own root,
# nothing below it.  The syncfs after that must wait for H and time out at
# a 3 s bound, since H's device still names the old mode; with the threads
# thawed a second change is acknowledged and on H's device at the return.
# The control is the module whose wait compares the root's blockset alone,
# whose first syncfs returns 0.  Expected readings in
# p8-notes/lease31/expected.md.
# H2_LEASE=quiet, a holder's syncfs of a tree H holds and has never been
# asked about: L writes a file with no fsync, its 30 s sync commits it, and
# H's pass verifies and acknowledges it under no fsync's ticket.  The
# syncfs then has nothing to write and must return 0, by the pass its hint
# asks of a replica that reads an equal root.  Then CL is unmounted on L
# and mounted again read-write, a holder that has seen no VERIFIED, and its
# syncfs must return 0 as well.  The control is the module whose hinted
# pass still takes the idle test: both time out.  Expected readings in
# p8-notes/lease31/expected.md.
# H2_LEASE=outage, section 13's "all but one master disappear" and its
# return: L, elected at term 1, makes files with an fsync each, one after
# another, and H's guest is destroyed under them.  Every fsync answered 0
# must be on H's cut image; the first after the cut answers EIO when L's
# bound passes, and none answers 0 again.  H, booted alone, is refused a
# read-write remount; L, its device closed and opened again, is elected by
# its level, its next fsync is acknowledged, and both images hold one CL,
# the unacknowledged file with it.  H2_LEASE_OUTAGE=ackoff: L's fsyncs wait
# for no replica, the control, whose last files H's cut image lacks.
# H2_LEASE=stale, "stale master reconnects" for the carried inode sync
# (C5): a process on L holds lw open and writes it, with no fsync, across
# the hang-up of the link and L's bound, so its inode is modified when the
# term ends and the 30 s sync writes it on L's device after that.  H's
# thread stands still from its first copy to its election, or a pass between
# the new link and the election copies L's tree as it is then.  H is
# elected at a later term (L answers with a lost record), and L's demotion pass
# must leave lw as H has it.  Its control is demote's, the module without
# rule 2.  Expected readings of both in p8-notes/stage4/expected.md.
OUTAGE=${H2_LEASE_OUTAGE:-wait}
case $OUTAGE in wait|ackoff) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_OUTAGE is wait or ackoff" >&2; exit 2;; esac
# the cells that destroy a guest, L's or outage's H, and boot it again: its
# key is kept for elcut_boot(), and it loads the module twice
LCUT=0; case $LEASE in ackcut|clientcut|mediaerr|outage) LCUT=1;; elcut) [ "$ELCUT" = alone ] || LCUT=1;; demote) [ "$DEMOTE" != cut ] || LCUT=1;; esac
LAPSE=${H2_LEASE_LAPSE:-renewal}	# lapse's: the hold after renewals (renewal) or before the grant (grant)
# H2_LEASE_PRUNE, prune's and pruneraise's: set (the default) writes H's
# sync_prune 1 and sync_walks 0; default leaves both as loaded, 0 and 1,
# and reads a lease replica pruning whatever sync_prune reads (7b), its
# control the module of a tree before that.  whole, pruneraise's alone: the
# held pass is an unpruned one, held between its verdict and its level.  Its
# level is recorded in the new term's name, which is right: the new term's
# holder is the peer it copied, and has written nothing before the cut anew.
PRUNEARM=${H2_LEASE_PRUNE:-set}
case $PRUNEARM:$LEASE in set:*|default:*|whole:pruneraise) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_PRUNE is set or default, or whole with pruneraise" >&2; exit 2;; esac
case $LAPSE in renewal|grant) ;; *) echo "wire: COULD-NOT-RUN: H2_LEASE_LAPSE is renewal or grant" >&2; exit 2;; esac
SNAPIOC=${H2_LEASE_SNAPIOC:-0}	# idle's: a snapshot ioctl on L's ROOT, nothing frozen, after a remount and the replica's polls
STALE=${H2_WIRE_STALE:-0}
SEEKTIME=${H2_WIRE_SEEKTIME:-0}
RETYPE=${H2_WIRE_RETYPE:-0}
PRUNE=${H2_WIRE_PRUNE:-0}
SNAPROOT=${H2_WIRE_SNAPROOT:-0}
TLS=${H2_WIRE_TLS:-0}; RAW=${H2_WIRE_RAW:-0}; TLSWRONG=${H2_WIRE_TLS_WRONG:-0}
# H2_WIRE_CUT=disconnect ends the link inside the pass: the relay closes
# both sides at the close of the first scanall call from the Kth on
# (H2_WIRE_CUT_AT) that fed 2 to 15 chains, so the scan stops partway; then,
# past the thread's idle sleep, both dial again and a later pass must
# converge.  control is the same cut with the dial withheld, which must
# leave the slave short of the master.  H2_WIRE_CUT_AT=1000000 alone under
# H2_WIRE_PASS=1 traces every call and reaches none, which is how K is read.
#
# H2_WIRE_CUT=slave and =master cut a guest's power inside the pass instead:
# A's CL is given 5000 more files, and once B's pass has updated
# H2_WIRE_CUT_DEPTH inodes (default 1000) the host destroys B or A.  The cut
# guest's image is read here while it is down, the survivor's keepalive ends
# its side of the link, the relay is started again on the same port with a
# second trace, and the cut guest boots again, loads the module on what the
# cut left and dials; the pass after the dial must verify and the slave
# converge as after the disconnect.
#
# The protocol cells fault the same call's last feed and leave the link to
# B: loss drops it, dup sends it twice, reorder sends it after the close,
# trail sends it, the close and a copy of it in one write, and late sends
# both as they came and delivers a copy of the feed as the first frame of
# B's next scanall call, its msgid rewritten to that call's and the frame
# signed again.  B's own end
# of the link is waited for, 10 s or 60 s for late, and failing it the relay
# hangs the pair up; then both dial as after the disconnect.  Each check of
# B's reply path ends the link with its own line, read as the cell's one HM2
# line; trail prints which of four things its copy did on B: ended the
# link, nothing, a refusal as not a proxy, or a KASAN report in
# hammer2_rcall_reply.  A late copy no later scanall call met makes the
# run void.
#
# H2_WIRE_SEQ=control builds B with HAMMER2_NOCLIENTSEQ, under loss, dup
# or late: with the tag, the index and the close's count unchecked the
# fault is taken, the link stays up to B's unmount and nothing dials.
#
# H2_WIRE_CLOSEWAIT=1, under trail, builds B with HAMMER2_CLOSEWAIT, which
# holds B's writer 20 ms before each client HM2 DELETE, so trail's copy is
# read while its state is still in kern_dmsg's tree: the outcome must be
# the closed-call line, with the hold's own line read, so a module built
# without the hold passes neither. H2_WIRE_CLOSEWAIT=control loads
# H2_WIRE_KO_B, a module built with the hold and the closed-call test
# removed: the copy must fault B in hammer2_rcall_reply. B is left faulted,
# unread and forced down by guest_off; a check that fails other than that
# one prints void and is not counted, so the exit status is the control's.
#
# H2_WIRE_CUT=withdraw passes the cut call's feed and close and then sends
# B a LNK_SPAN DELETE for A's CL span, the link left up: a span withdrawn
# as a daemon relaying spans withdraws one, which no kernel sends. B must
# detach the element by the span's deletion with the link up, read on B
# before the relay ends the pair, with B's pings answered after the
# withdrawal; then the cut's readings and the dial as for trail's silent
# copy.
CUT=${H2_WIRE_CUT:-}; CUTAT=${H2_WIRE_CUT_AT:-}; DEPTH=${H2_WIRE_CUT_DEPTH:-1000}
SEQ=${H2_WIRE_SEQ:-0}; VOID=; CLOSEWAIT=${H2_WIRE_CLOSEWAIT:-0}
case $CUT in ''|disconnect|control|loss|dup|reorder|trail|late|withdraw|slave|master) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_CUT is disconnect, control, loss, dup, reorder, trail, late, withdraw, slave or master" >&2; exit 2;; esac
case $CLOSEWAIT$CUT in 0*|1trail|controltrail) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_CLOSEWAIT is 1 or control, under H2_WIRE_CUT=trail" >&2; exit 2;; esac
[ "$CLOSEWAIT" != control ] || [ -n "${H2_WIRE_KO_B:-}" ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_CLOSEWAIT=control needs H2_WIRE_KO_B, a module built with HAMMER2_CLOSEWAIT and the closed-call test removed" >&2; exit 2; }
case $SEQ$CUT in 0*|controlloss|controldup|controllate) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SEQ is control, under H2_WIRE_CUT=loss, dup or late" >&2; exit 2;; esac
FAULT=disconnect; PROTO=0
case $CUT in loss|dup|reorder|trail|late|withdraw) FAULT=$CUT PROTO=1;; esac
POWER=0; case $CUT in slave|master) POWER=1;; esac
case $CUTAT in *[!0-9]*) echo "wire: COULD-NOT-RUN: H2_WIRE_CUT_AT is a call count" >&2; exit 2;; esac
case $DEPTH in ''|*[!0-9]*) echo "wire: COULD-NOT-RUN: H2_WIRE_CUT_DEPTH is an inode count" >&2; exit 2;; esac
[ "$DEPTH" -ge 1 ] && [ "$DEPTH" -lt 5000 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_CUT_DEPTH is 1 to 4999, inside the pass's 5311 files" >&2; exit 2; }
[ "$POWER" = 0 ] || [ -z "$CUTAT" ] || { echo "wire: COULD-NOT-RUN: a power cut is placed by H2_WIRE_CUT_DEPTH, not H2_WIRE_CUT_AT" >&2; exit 2; }
[ -z "$CUT" ] || [ "$POWER" = 1 ] || [ -n "$CUTAT" ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_CUT needs H2_WIRE_CUT_AT" >&2; exit 2; }
[ -n "$CUT" ] || [ -z "$CUTAT" ] || [ "$CUTAT" -ge 1000000 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_CUT_AT without H2_WIRE_CUT only traces, at 1000000" >&2; exit 2; }
case $RETYPE in 0|1|2) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_RETYPE is 1 or 2" >&2; exit 2;; esac
case $PRUNE in 0|1|veto|forged|oldmaster|oldslave) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_PRUNE is 1, veto, forged, oldmaster or oldslave" >&2; exit 2;; esac
[ "$RETYPE" != 2 ] || [ "$PRUNE" = 1 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_RETYPE=2 rides H2_WIRE_PRUNE=1" >&2; exit 2; }
[ "$PRUNE" = 0 ] || { [ -z "$CUT" ] && [ "${WALKS:-1}" = 1 ]; } || { echo "wire: COULD-NOT-RUN: H2_WIRE_PRUNE runs without a cut and with sync_walks 1" >&2; exit 2; }
case $PRUNE in forged|oldslave) [ -n "${H2_WIRE_KO_B:-}" ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_PRUNE=$PRUNE needs H2_WIRE_KO_B" >&2; exit 2; };; esac
[ "$PRUNE" != oldmaster ] || [ -n "${H2_WIRE_KO_A:-}" ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_PRUNE=oldmaster needs H2_WIRE_KO_A" >&2; exit 2; }
[ "$PRUNE" != veto ] || [ -z "${H2_WIRE_KO_A:-}" ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_PRUNE=veto builds A itself" >&2; exit 2; }
case $SNAPROOT in 0|1) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SNAPROOT is 1" >&2; exit 2;; esac
for c in "$TLS" "$RAW" "$TLSWRONG"; do
	case $c in 0|1) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_TLS, H2_WIRE_RAW and H2_WIRE_TLS_WRONG are 1" >&2; exit 2;; esac
done
[ "$TLSWRONG" = 0 ] || [ "$TLS" = 1 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_TLS_WRONG rides H2_WIRE_TLS=1" >&2; exit 2; }
[ "$TLS" = 0 ] || RAW=1
case $SLOTHOLD in 0|1|control) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SLOTHOLD is 1 or control" >&2; exit 2;; esac
case $SNAPHOLD in 0|redial|unmount|refuse|refusecut) ;; newkey) [ "$TLS" = 1 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_SNAPHOLD=newkey rides H2_WIRE_TLS=1" >&2; exit 2; };; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SNAPHOLD is redial, unmount, refuse, refusecut or newkey" >&2; exit 2;; esac
SREFUSE=0; case $SNAPHOLD in refuse|refusecut) SREFUSE=1;; esac
case $FREEHOLD in 0|1) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_FREEHOLD is 1" >&2; exit 2;; esac
case $JOIN in 0|1) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_JOIN is 1" >&2; exit 2;; esac
case $LEASE in 0) ;; ackcut|ackidle|clientcut|copy|demote|elcut|elect|down|full|gap|gone|healthy|idle|join|joinpre|lapse|mediaerr|mount|nolink|outage|promote|prune|pruneraise|quiet|relink|renew|restart|replica|rodev|rootattr|stale|syncfs|wait) [ "$TLS" = 1 ] || { echo "wire: COULD-NOT-RUN: H2_LEASE rides H2_WIRE_TLS=1, the link A1 serves the lease commands on" >&2; exit 2; };; *) echo "wire: COULD-NOT-RUN: H2_LEASE is ackcut, ackidle, copy, demote, elcut, elect, down, full, gap, gone, idle, join, joinpre, lapse, mediaerr, mount, nolink, promote, prune, pruneraise, quiet, relink, renew, restart, replica, rodev, rootattr, syncfs or wait" >&2; exit 2;; esac
JDISK=0; case $LEASE in join|joinpre) JDISK=1;; esac
case $STALE in 0|1) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_STALE is 1" >&2; exit 2;; esac
case $SEEKTIME in 0|1) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SEEKTIME is 1" >&2; exit 2;; esac
case $SILENCE in 0|1|control|abort) ;; late) [ "${H2_WIRE_LINKDEV:-0}" = 1 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_SILENCE=late rides H2_WIRE_LINKDEV=1" >&2; exit 2; };; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SILENCE is 1, control, abort or late" >&2; exit 2;; esac
case $UNCLOSED in 0|1|late|control) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_UNCLOSED is 1, late or control" >&2; exit 2;; esac
case $DETACHWRITE in 0) ;; 1) [ "$SILENCE" = 1 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_DETACHWRITE rides H2_WIRE_SILENCE=1" >&2; exit 2; };; *) echo "wire: COULD-NOT-RUN: H2_WIRE_DETACHWRITE is 1" >&2; exit 2;; esac
case $WINDOW in 0|1|control) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_WINDOW is 1 or control" >&2; exit 2;; esac
for c in "$ROGATE" "$PASSREFUSE" "$SNAPROUTE"; do
	case $c in 0|control) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_ROGATE, _PASSREFUSE and _SNAPROUTE are control" >&2; exit 2;; esac
done
case $CONNWAIT in 0|1|control) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_CONNWAIT is 1 or control" >&2; exit 2;; esac
case $LINKDEV in 0|1) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_LINKDEV is 1" >&2; exit 2;; esac
case $SRCGATE in 0|1|control) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SRCGATE is 1 or control" >&2; exit 2;; esac
case $WALKS in '') ;; 0|1) { [ "$PASS" = 1 ] && [ "$POWER" = 0 ]; } || { echo "wire: COULD-NOT-RUN: H2_WIRE_WALKS rides H2_WIRE_PASS=1 without a power cut" >&2; exit 2; };; *) echo "wire: COULD-NOT-RUN: H2_WIRE_WALKS is 0 or 1" >&2; exit 2;; esac
case $SNAPDEL$ADMIT in 00|10|control0|01|0control) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_SNAPDEL and H2_WIRE_ADMIT are 1 or control" >&2; exit 2;; esac
case $END in ''|aborted|noeof|lost|onefed) ;; *) echo "wire: COULD-NOT-RUN: H2_WIRE_END is aborted, noeof, lost or onefed" >&2; exit 2;; esac
case $STALL in ''|*[!0-9]*) echo "wire: COULD-NOT-RUN: H2_WIRE_STALL is milliseconds" >&2; exit 2;; esac
[ "$STALL" = 0 ] || [ "$STALL" -gt 2000 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_STALL must exceed B's 2000 ms bound" >&2; exit 2; }
nctl=0
for c in "$REKEY" "$STRIP" "$DIRENT" "$REFUSE"; do [ "$c" = 1 ] && nctl=$((nctl + 1)); done
[ "$STALL" = 0 ] || nctl=$((nctl + 1))
[ -z "$END" ] || nctl=$((nctl + 1))
[ "$PASS" = 1 ] && nctl=$((nctl + 1))
[ "$SILENCE" = 0 ] || nctl=$((nctl + 1))
[ "$UNCLOSED" = 0 ] || nctl=$((nctl + 1))
[ "$WINDOW" = 0 ] || nctl=$((nctl + 1))
[ "$LINKDEV" = 0 ] || [ "$SILENCE" = late ] || nctl=$((nctl + 1))
[ "$STALE" = 0 ] || nctl=$((nctl + 1))
[ "$SLOTHOLD" = 0 ] || nctl=$((nctl + 1))
[ "$SNAPHOLD" = 0 ] || [ "$SNAPHOLD" = newkey ] || nctl=$((nctl + 1))
[ "$FREEHOLD" = 0 ] || nctl=$((nctl + 1))
[ "$JOIN" = 0 ] || nctl=$((nctl + 1))
[ "$RETYPE" = 0 ] || nctl=$((nctl + 1))
case $PRUNE in 0|1) ;; *) nctl=$((nctl + 1));; esac
[ "$SNAPROOT" = 0 ] || nctl=$((nctl + 1))
[ -z "$CUT" ] || nctl=$((nctl + 1))
for c in "$ROGATE" "$PASSREFUSE" "$SNAPROUTE" "$SNAPDEL" "$SRCGATE" "$ADMIT" "$CONNWAIT"; do [ "$c" = 0 ] || nctl=$((nctl + 1)); done
[ "$nctl" -le 1 ] || { echo "wire: COULD-NOT-RUN: one control per run" >&2; exit 2; }
# The raw relay acts on no frame, so a control that needs one is refused
# beside it (H2_WIRE_DELAY holds bytes there, and frames elsewhere); the pass is not a relay control, and a wrong key leaves no
# link to pass over.
if [ "$RAW" = 1 ]; then
	[ "$((nctl - $([ "$PASS" = 1 ] && echo 1 || echo 0)))" = 0 ] && [ -z "${H2_WIRE_LOSS:-}${H2_WIRE_DUP:-}$CUTAT" ] && [ "$SEQ" = 0 ] || {
		echo "wire: COULD-NOT-RUN: H2_WIRE_TLS and H2_WIRE_RAW run alone or under H2_WIRE_PASS=1" >&2; exit 2; }
	[ "$TLSWRONG" = 0 ] || [ "$PASS" = 0 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_TLS_WRONG leaves no link for H2_WIRE_PASS" >&2; exit 2; }
fi
# the two snapshot controls, the stale element and the retype run under the pass
{ [ "$SNAPROUTE" = control ] || [ "$SNAPDEL" != 0 ] || [ "$STALE" = 1 ] || [ "$RETYPE" != 0 ] || [ "$PRUNE" != 0 ] || [ "$SNAPROOT" = 1 ] || [ -n "$CUT" ] || [ "$SNAPHOLD" != 0 ] || [ "$JOIN" = 1 ]; } && PASS=1
# the pass the retype or the cut fails ends unverified, once
UNV=$([ "$RETYPE" = 1 ] && echo 1 || echo 0); [ -z "$CUT" ] || UNV=1
# By the more pass's read: RETYPE=2 refuses the more pass, not the first.
UNVM=$UNV; [ "$RETYPE" != 2 ] || UNVM=1
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
# H2_REPEAT=n runs the cell n times, each on guests booted for it, as
# test-enospc.sh does: KASAN reports once per boot and lockdep turns itself
# off after one report, so a run on a boot that has reported reads nothing.
# Each run's output is kept, and the trail cell's outcomes are tallied from
# the line each run prints.
repeat=${H2_REPEAT:-1}
case $repeat in ''|*[!0-9]*) echo "wire: COULD-NOT-RUN: H2_REPEAT is a run count" >&2; exit 2;; esac
if [ "$repeat" -gt 1 ]; then
	logdir=${H2_LOGDIR:-$HOME/Projects/systems/linux_hammer2-data/p8-notes/wire-repeat-$(date +%Y%m%d-%H%M%S)}
	mkdir -p "$logdir" || exit 2
	# a batch runs this file once per run, so an edit made under it would
	# change the runs after the edit
	sum0=$(sha256sum < "$0") || exit 2
	pass=0; failed=0; cnr=0; i=1
	while [ "$i" -le "$repeat" ]; do
		$VIRSH destroy "$GA" >/dev/null 2>&1; $VIRSH destroy "$GB" >/dev/null 2>&1
		[ "$(sha256sum < "$0")" = "$sum0" ] || { echo "wire: COULD-NOT-RUN: this script changed while the batch was running" >&2; exit 2; }
		H2_REPEAT=1 sh "$0" > "$logdir/run-$i.log" 2>&1
		case $? in 0) pass=$((pass + 1)); v=pass;; 2) cnr=$((cnr + 1)); v=could-not-run;; *) failed=$((failed + 1)); v=fail;; esac
		echo "run $i: $v $(sed -n 's/^  trail-outcome //p' "$logdir/run-$i.log")"
		i=$((i + 1))
	done
	$VIRSH destroy "$GA" >/dev/null 2>&1; $VIRSH destroy "$GB" >/dev/null 2>&1
	echo "wire: $repeat runs, $pass passed, $failed failed, $cnr could not run; logs in $logdir"
	[ "$CUT" = trail ] && for o in closed silent notproxy kasan other; do
		echo "  trail-outcome $o $(cat "$logdir"/run-*.log | grep -c "^  trail-outcome $o\$")"
	done
	# A failure outranks a run that could not judge; could-not-run alone
	# is 2, never a failure.
	[ "$failed" = 0 ] || exit 1
	[ "$cnr" = 0 ] || exit 2
	exit 0
fi
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2")}
HAMMER2=${H2_HAMMER2:-$(command -v hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2")}
{ [ "$PASS" != 1 ] && [ "$ROGATE" = 0 ] && [ "$PASSREFUSE" = 0 ]; } || { [ -x "$HAMMER2" ] && [ -x "$FSCK" ]; } || { echo "wire: COULD-NOT-RUN: H2_WIRE_PASS and the controls reading an image need hammer2 and fsck_hammer2 on the host (H2_HAMMER2, H2_FSCK)" >&2; exit 2; }
SSH="ssh -o BatchMode=yes -o ConnectTimeout=5 -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
# a power cut's reads cross 5311 files over the wire, warm and cold; the
# bound scales on a KASAN tree, as cluster-sync.sh's does
RUNSECS=300; [ "$POWER" = 1 ] || [ "$SEEKTIME" = 1 ] || [ "$PRUNE" != 0 ] || [ "$UNCLOSED" = late ] && RUNSECS=900
grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=$((RUNSECS * 4))
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} $SSH"
W=$(mktemp -d) || exit 2
RELAY_PID=; RELAY2_PID=
GUESTS_SET=
# A COULD-NOT-RUN after the guests are set up (the relay not listening, a
# guest's module refused) leaves them with this run's volumes attached
# unless the exit itself takes them off.
cleanup() {
	rc=$?
	[ -n "$RELAY_PID" ] && kill "$RELAY_PID" 2>/dev/null
	[ -n "$RELAY2_PID" ] && kill "$RELAY2_PID" 2>/dev/null
	[ "$rc" = 2 ] && [ -n "$GUESTS_SET" ] && { guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; }
	rm -rf "$W"
}
trap cleanup EXIT

command -v virsh >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -x "$NEWFS" ] || { echo "wire: COULD-NOT-RUN: no newfs_hammer2 (H2_NEWFS)" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "wire: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
[ -d "$KDIR" ] || { echo "wire: COULD-NOT-RUN: no kernel tree at $KDIR" >&2; exit 2; }
for g in "$GA" "$GB"; do
	$VIRSH domstate "$g" >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: no guest $g" >&2; exit 2; }
done

guest_off() {	# guest_off <domain> <ssh>: unmount, unload, detach its volume
	if [ "$($VIRSH domstate "$1" 2>/dev/null)" = running ]; then
		timeout 45 $SSH "$2" 'umount -f /mnt/h2c 2>/dev/null; umount -f /mnt/h2r 2>/dev/null; umount -f /mnt/h2k 2>/dev/null; rmmod hammer2 2>/dev/null; true' >/dev/null 2>&1
	fi
	for t in vdb vdc; do
		$VIRSH detach-disk "$1" $t --live >/dev/null 2>&1
		$VIRSH detach-disk "$1" $t --config >/dev/null 2>&1
	done
}

build() {	# build <out> [make variables]: the module, kept as <out>
	out=$1; shift
	make -s clean >/dev/null 2>&1
	make -s KDIR="$KDIR" "$@" >/dev/null 2>&1 && cp src/sys/fs/hammer2/hammer2.ko "$out" || {
		echo "wire: COULD-NOT-RUN: module did not build against $KDIR${*:+ with $*}" >&2; exit 2; }
}
# One module for both guests, but a control switches a refusal off on the
# side that makes it: the window's on A's server, or with its count off
# B's client too, the keepalive on both, SNAPDEL's scope on A, and the
# read-only gate, the pass's refusal and the snapshot's routing on B, and
# the reconnect's hold on B, the side that dials second.
KO_A=$W/hammer2-a.ko; KO_B=$W/hammer2-b.ko
AFLAGS=; BFLAGS=
[ "$SILENCE" = control ] && AFLAGS=HAMMER2_NOKEEPALIVE=1 BFLAGS=HAMMER2_NOKEEPALIVE=1
[ "$WINDOW" = 0 ] || AFLAGS=HAMMER2_NOWINDOW=1
[ "$WINDOW" = control ] && BFLAGS=HAMMER2_NOCLIENTWINDOW=1
if [ "$SNAPDEL" = control ] && [ -z "${H2_WIRE_KO_A:-}" ]; then
	echo "wire: COULD-NOT-RUN: H2_WIRE_SNAPDEL=control needs H2_WIRE_KO_A, a scratch module whose SNAPDEL deletes by the peer's name" >&2; exit 2
fi
[ "$SRCGATE" = control ] && AFLAGS=HAMMER2_NOSRCGATE=1
[ "$ROGATE" = control ] && BFLAGS=HAMMER2_NOROGATE=1
[ "$PASSREFUSE" = control ] && BFLAGS=HAMMER2_NOPASSREFUSE=1
[ "$SNAPROUTE" = control ] && BFLAGS=HAMMER2_NOSNAPROUTE=1
[ "$CONNWAIT" = 1 ] && BFLAGS=HAMMER2_CONNWAIT=1
[ "$CONNWAIT" = control ] && BFLAGS="HAMMER2_CONNWAIT=1 HAMMER2_NOCONNFIX=1"
[ "$SEQ" = control ] && BFLAGS=HAMMER2_NOCLIENTSEQ=1
[ "$CLOSEWAIT" = 1 ] && BFLAGS=HAMMER2_CLOSEWAIT=1
[ "$SLOTHOLD" = 1 ] && BFLAGS=HAMMER2_LOCKDEBUG=1
[ "$SLOTHOLD" = control ] && BFLAGS="HAMMER2_LOCKDEBUG=1 HAMMER2_NOSLOTGRACE=1"
[ "$SNAPHOLD$UNCLOSED" = 00 ] && [ "$SILENCE" != abort ] && [ "$SILENCE" != late ] || BFLAGS=HAMMER2_LOCKDEBUG=1
[ "$SNAPHOLD" != newkey ] || AFLAGS=HAMMER2_LOCKDEBUG=1
[ "$FREEHOLD" = 0 ] || BFLAGS=HAMMER2_LOCKDEBUG=1
[ "$PRUNE" != veto ] || AFLAGS=HAMMER2_LOCKDEBUG=1
[ "$LEASE" = 0 ] || { AFLAGS=HAMMER2_LOCKDEBUG=1; BFLAGS=HAMMER2_LOCKDEBUG=1; }
# H2_WIRE_KO_A and H2_WIRE_KO_B load a prebuilt module on that side in place
# of the build, for a scratch-build control; each is named by its sha256 in
# the header, and a side given one builds nothing.
KO_A_GIVEN=${H2_WIRE_KO_A:-}; KO_B_GIVEN=${H2_WIRE_KO_B:-}
for k in "$KO_A_GIVEN" "$KO_B_GIVEN"; do
	[ -z "$k" ] || [ -r "$k" ] || { echo "wire: COULD-NOT-RUN: no module at $k" >&2; exit 2; }
done
if [ -n "$KO_B_GIVEN" ]; then cp "$KO_B_GIVEN" "$KO_B"; else build "$KO_B" $BFLAGS; fi
if [ -n "$KO_A_GIVEN" ]; then cp "$KO_A_GIVEN" "$KO_A"
elif [ "$AFLAGS" = "$BFLAGS" ] && [ -z "$KO_B_GIVEN" ]; then cp "$KO_B" "$KO_A"
else build "$KO_A" $AFLAGS; fi
# What the kernel tree configures against what each side's module carries:
# a KASAN run whose module has no __asan import reads no report and proves
# nothing. grep -c prints its count and exits 1 on none, so the status is
# discarded.
command -v nm >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: no nm, so the modules' instrumentation cannot be read" >&2; exit 2; }
[ -r "$KDIR/.config" ] || { echo "wire: COULD-NOT-RUN: $KDIR/.config is not readable, so what the tree configures is unknown" >&2; exit 2; }
WANT_ASAN=$(sed -n 's/^CONFIG_KASAN=//p' "$KDIR/.config")
ASAN_A=$(nm -u "$KO_A" 2>/dev/null | grep -c '__asan' || true); UBSAN_A=$(nm -u "$KO_A" 2>/dev/null | grep -c '__ubsan' || true)
ASAN_B=$(nm -u "$KO_B" 2>/dev/null | grep -c '__asan' || true); UBSAN_B=$(nm -u "$KO_B" 2>/dev/null | grep -c '__ubsan' || true)
[ "$SLOTHOLD" != control ] || [ "${ASAN_B:-0}" -ge 1 ] || { echo "wire: COULD-NOT-RUN: H2_WIRE_SLOTHOLD=control is read by KASAN, and B's module carries no __asan import" >&2; exit 2; }
# What was built, taken now: the tree can move before the report is written.
SRC_REV=$(git describe --always --dirty); KO_SUM=$(sha256sum < "$KO_B" | cut -d' ' -f1); KO_A_SUM=$(sha256sum < "$KO_A" | cut -d' ' -f1)
[ "$DEMOTE" != small ] || cc -static -O2 -o "$W/h2fh" test/hammer2-fh.c 2>"$W/cc.err" || {
	echo "wire: COULD-NOT-RUN: test/hammer2-fh.c did not build:" >&2; sed 's/^/        /' "$W/cc.err" >&2; exit 2; }
RELAY_SUM=$(sha256sum < test/h2loop.c | cut -d' ' -f1); WIRE_SUM=$(sha256sum < script/cluster-wire.sh | cut -d' ' -f1)
cc -static -O2 -Isrc/sys/fs/hammer2 -o "$W/h2service" test/h2service.c 2>"$W/cc.err" &&
    cc -static -O2 -Isrc/sys/fs/hammer2 $([ "$ADMIT" = control ] && echo -DH2SERVICE_NOADMIT) -o "$W/h2service-b" test/h2service.c 2>>"$W/cc.err" || {
	echo "wire: COULD-NOT-RUN: test/h2service.c did not build:" >&2; sed 's/^/        /' "$W/cc.err" >&2; exit 2; }
SVC_B_SUM=$(sha256sum < "$W/h2service-b" | cut -d' ' -f1)
cc -std=c11 -O1 -o "$W/h2loop" test/h2loop.c 2>"$W/cc.err" || {
	echo "wire: COULD-NOT-RUN: test/h2loop.c did not build:" >&2; sed 's/^/        /' "$W/cc.err" >&2; exit 2; }

guest_off "$GA" "$SA"
guest_off "$GB" "$SB"
GUESTS_SET=1
rm -f "$FIXDIR/wire-ja.img"
for g in a b $({ [ "$LINKDEV" = 1 ] || [ "$SREFUSE" = 1 ]; } && echo k) $({ [ "$JDISK" = 1 ] || [ "$JOIN" = 1 ]; } && echo j); do
	img=$FIXDIR/wire-$g.img
	rm -f "$img"
	labels=ROOT; [ "$g" = a ] && [ "$SRCGATE" != 0 ] && labels=ROOT,ZZ.h2sync-src,ZZ.h2sync-peer
	truncate -s 2G "$img" && "$NEWFS" -L "$labels" "$img" >/dev/null 2>&1 || {
		echo "wire: COULD-NOT-RUN: newfs_hammer2 failed on $img" >&2; exit 2; }
done
# The guest names its disks in the order it finds them, which is the order
# they were attached in and not the target written here: with the second
# volume attached first it was B's /dev/vdb, the pass wrote it, and the
# host then read an untouched wire-b.img. So the guest's own volume goes
# first, each disk carries its image's name as its serial, and setup.sh
# refuses a /dev/vdb with another's.
attach() {	# attach <domain> <image> [target [more]]: a guest that is off starts after its last disk
	state=$($VIRSH domstate "$1" 2>/dev/null)
	if [ "$state" = running ]; then how=--live; else how=--config; fi
	err=$($VIRSH attach-disk "$1" "$2" "${3:-vdb}" --targetbus virtio --serial "h2$(basename "$2" .img | tr -d -)" $how 2>&1) || {
		echo "wire: COULD-NOT-RUN: could not attach $2 to $1: $err" >&2; exit 2; }
	if [ "$state" != running ] && [ -z "${4:-}" ]; then
		$VIRSH start "$1" >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: $1 did not start" >&2; exit 2; }
	fi
}
attach "$GA" "$FIXDIR/wire-a.img"
if [ "$LINKDEV" = 1 ] || [ "$SREFUSE" = 1 ]; then
	attach "$GB" "$FIXDIR/wire-b.img" vdb more
	attach "$GB" "$FIXDIR/wire-k.img" vdc
elif [ "$JDISK" = 1 ] || [ "$JOIN" = 1 ]; then
	attach "$GB" "$FIXDIR/wire-b.img" vdb more
	attach "$GB" "$FIXDIR/wire-j.img" vdc
else
	attach "$GB" "$FIXDIR/wire-b.img"
fi
wait_ssh() {	# wait_ssh <domain> <ssh>
	n=0
	until $SSH "$2" true 2>/dev/null; do
		sleep 5; n=$((n + 1))
		[ $n -gt 60 ] && { echo "wire: COULD-NOT-RUN: $1 did not answer ssh in 5 minutes" >&2; exit 2; }
	done
}
wait_ssh "$GA" "$SA"
wait_ssh "$GB" "$SB"
ko_rel=$(modinfo -F vermagic "$KO_B" 2>/dev/null | cut -d' ' -f1)
to_guest() {	# to_guest <domain> <ssh>: its module and daemon, on a boot that can report
	g=$1; s=$2
	if [ "$g" = "$GA" ]; then ko=$KO_A svc=$W/h2service; else ko=$KO_B svc=$W/h2service-b; fi
	rel=$($SSH "$s" uname -r 2>/dev/null)
	[ "$rel" = "$ko_rel" ] || {
		echo "wire: COULD-NOT-RUN: the module is built for $ko_rel and $g runs $rel; point KDIR at the guests' kernel" >&2; exit 2; }
	$SSH "$s" 'command -v hammer2 >/dev/null 2>&1' || { echo "wire: COULD-NOT-RUN: no hammer2 utility on $g" >&2; exit 2; }
	# One lockdep report turns lockdep off until the next boot, and a run
	# on that boot reads "no report" with nothing checking.
	dl=$($SSH "$s" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
	[ "$dl" = 0 ] && {
		echo "wire: COULD-NOT-RUN: lockdep is off on $g since an earlier report; boot it again" >&2; exit 2; }
	# KASAN reports once per boot (mm/kasan/report.c, without
	# kasan_multi_shot), and every report taints the kernel B in
	# end_report(), as a bad page does, so the taint answers for the whole
	# boot where the ring answers only for what it still holds.
	tb=$($SSH "$s" cat /proc/sys/kernel/tainted 2>/dev/null)
	case $tb in ''|*[!0-9]*) echo "wire: COULD-NOT-RUN: $g's taint is unreadable: '${tb}'" >&2; exit 2 ;; esac
	[ $((tb & 32)) = 0 ] || {
		echo "wire: COULD-NOT-RUN: $g's boot is tainted B (a KASAN report or a bad page), so KASAN reports no more; boot it again" >&2; exit 2; }
	scp -q "$ko" "$s:/tmp/hammer2.ko" && scp -q "$svc" "$s:/tmp/h2service" &&
	    { [ "$DEMOTE" != small ] || scp -q "$W/h2fh" "$s:/tmp/h2fh"; } || {
		echo "wire: COULD-NOT-RUN: copy to $g failed" >&2; exit 2; }
}
to_guest "$GA" "$SA"
to_guest "$GB" "$SB"

stamp=$(date +%Y%m%d-%H%M%S)
: > "$W/relay.out"
relay_start() {	# relay_start <trace>: a relay on the port, its output appended
	n0=$(grep -c "relay listening" "$W/relay.out")
	"$W/h2loop" --relay "$PORT" --seed "$SEED" \
	    ${H2_WIRE_DELAY:+--delay-max "$H2_WIRE_DELAY"} ${H2_WIRE_LOSS:+--loss "$H2_WIRE_LOSS"} \
	    ${H2_WIRE_DUP:+--dup "$H2_WIRE_DUP"} --rekey-data "$REKEY" --strip-data "$STRIP" --bare-dirent "$DIRENT" \
	    --refuse-nresolve "$REFUSE" --retype-scan "$RETYPE" --stall-ms "$STALL" \
	    --end-readdir "$(case $END in aborted) echo 1;; noeof|onefed) echo 2;; lost) echo 3;; *) echo 0;; esac)" \
	    --silence-on "$([ "$SILENCE" = 0 ] || echo keepalive-marker)" \
	    --withhold-close "$([ "$UNCLOSED" = 0 ] || echo unclosed.)" \
	    --withhold-ms "$([ "$UNCLOSED" = late ] && echo 3000 || echo 0)" \
	    --rename-snapdel "$([ "$SNAPDEL" = 0 ] || echo ZZ.decoy-snap)" \
	    --rename-snaproot "$([ "$SNAPROOT" = 0 ] || echo ZZ.h2sync-peer)" \
	    ${CUTAT:+--cut-on-scan "$CUTAT" --cut-fault "$FAULT"} \
	    $([ "$RAW" = 1 ] && echo --raw 1) \
	    $([ "$LEASE" = relink ] && case $RELINK in replay|flip) echo --raw-fault "$RELINK";; esac) \
	    --trace "$1" >> "$W/relay.out" 2>&1 &
	RELAY_PID=$!
	rn=0; until [ "$(grep -c "relay listening" "$W/relay.out")" -gt "$n0" ] || [ $rn -ge 100 ]; do sleep 0.1; rn=$((rn + 1)); done
	[ "$(grep -c "relay listening" "$W/relay.out")" -gt "$n0" ] || { echo "wire: COULD-NOT-RUN: the relay did not listen on $PORT" >&2; cat "$W/relay.out" >&2; exit 2; }
}
relay_start "$FIXDIR/wire-run-$stamp.trace"

# The guest half, in phases the host sequences, since B's SLAVE needs A's
# cluster id and the dials must find the relay with A connected first.
# Every number a check reads is printed as `name value`.
cat > "$W/common.sh" <<'GUEST'
set -u
R=/mnt/h2r; C=/mnt/h2c
# The kernel log is streamed to a file from the load on, since a pass over
# the wire prints faster than the ring holds and dmesg alone loses the head.
K=/tmp/h2wire.klog
kl() { sh /tmp/kmsg-stream.sh --read $K; }
klog() { kl | grep -c "$1"; }
# a line the module prints at an action read just after it: the stream to
# $K can trail the print, so wait for one, at most 5 s
klog1() { n=0; until [ "$(klog "$1")" -ge 1 ] || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done; klog "$1"; }
threads() { ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^hammer2\(\.[0-9]\)\{0,1\}-msg' /tmp/h2ps; true; } || echo unread; }
# a dial's TLS arguments, which tls.sh key writes; none on a plaintext
# run. Read back only in the two shapes tls.sh writes, since they reach
# h2service as root.
TA=$(cat /run/h2tls/args 2>/dev/null)
printf '%s\n' "$TA" | grep -qxE '|--tls-role server --tls-keyring [0-9]+ --tls-key [0-9]+|--tls-role client --tls-key [0-9]+' || {
	echo "wire: COULD-NOT-RUN: /run/h2tls/args holds an unexpected dial argument" >&2; exit 2; }
GUEST
# clmode.awk -v n='"<name>"': the mode of <name> in CL, from a show on
# stdin; an inode prints its mode before its inum, a dirent no mode, so the
# mode is taken only by the inum that follows it. Read on a guest and here.
cat > "$W/clmode.awk" <<'AWK'
/filename "CL"$/ && !on && !past { on = 1; next }
on && /^ *} \(inode\.[0-9]*, "CL"\)/ { on = 0; past = 1; next }
!on { next }
$1 == "filename" { want = ($2 == n); next }
want && $1 == "inum" { inum = $2; want = 0 }
$1 == "mode" { m = $2 }
$1 == "inum" { if (m != "") mode[$2] = m; m = "" }
END { print (inum in mode) ? mode[inum] : "none" }
AWK
cat > "$W/setup.sh" <<'GUEST'
# setup <type> [<clid> [<sync_snapshot> [<decoy>]]]: load, mount ROOT,
# create CL, and on a master a snapshot of ROOT named <decoy>, or with
# srcgate count the two PFSs newfs made, print CL's id; bmaster is B's
# volume with CL a MASTER of <clid>, H2_LEASE's second member, and with
# jdisk the join disk's MASTER of <clid> made before it
if lsmod 2>/dev/null | grep -q '^hammer2' || mount 2>/dev/null | grep -q ' type hammer2'; then
	echo "wire: COULD-NOT-RUN: the guest still has hammer2 loaded or mounted" >&2; exit 2
fi
# kmsg-stream.sh reads the log, since dmesg -w resumes past lost records
# without a word; down.sh's --end says whether the stream is whole.
pkill -f 'dmesg -w' 2>/dev/null; sh /tmp/kmsg-stream.sh --stop
setsid -f sh -c 'exec sh /tmp/kmsg-stream.sh --start > /tmp/h2wire.klog 2>&1'
sh /tmp/kmsg-stream.sh --started /tmp/h2wire.klog
# an earlier run's markers and TLS arguments: a .pub left by a TLS run
# would admit the plaintext dial H2_WIRE_ADMIT=1 must see refused
rm -f /tmp/h2keys/peer.none /tmp/h2keys/peer.pub /run/h2tls/args
SNAP=${3:-1}	# sync_snapshot
{ echo scan > /sys/kernel/debug/kmemleak && echo scan > /sys/kernel/debug/kmemleak && echo clear > /sys/kernel/debug/kmemleak; } 2>/dev/null; echo "kmemleak-cleared"	# an earlier run's leaks are its own
insmod /tmp/hammer2.ko sync_snapshot=$SNAP || { echo "insmod failed"; exit 1; }
# the remote element's lines (0x100), and on a slave whose pass reads a
# snapshot the pass's own (0x8000), which name the snapshot's taking,
# verdict and deletion
dbg=256; { [ "$1" = slave ] && [ "$SNAP" = 1 ]; } || { [ -n "${4:-}" ] && [ "$4" != jdisk ]; } && dbg=$((256 + 32768))
echo $dbg > /sys/module/hammer2/parameters/debug 2>/dev/null
echo "sync-snapshot $(cat /sys/module/hammer2/parameters/sync_snapshot 2>/dev/null)"
mkdir -p $R $C /tmp/h2keys
ser=h2wire$([ "$1" = master ] && echo a || echo b)
[ "$(cat /sys/block/vdb/serial 2>/dev/null)" = $ser ] || { echo "wire: COULD-NOT-RUN: /dev/vdb is not this guest's volume, its serial $(cat /sys/block/vdb/serial 2>/dev/null) and not $ser" >&2; exit 2; }
mount -t hammer2 /dev/vdb@ROOT $R || { echo "mount failed"; exit 1; }
if [ "$1" = master ]; then
	hammer2 -s $R pfs-create CL >/dev/null 2>&1 || { echo "pfs-create failed"; exit 1; }
	case "${4:-}" in
	"") ;;
	srcgate) echo "srcgate-pfs $(hammer2 -s $R pfs-list 2>/dev/null | grep -cE 'ZZ\.h2sync-(src|peer)')";;
	*) hammer2 snapshot $R "$4" >/dev/null 2>&1; echo "decoy-rc $?";;
	esac
elif [ "$1" = bmaster ]; then
	# jdisk, H2_LEASE=join|joinpre: the join disk's MASTER of <clid> made
	# first, alone on vdc, so it joins no PFS (one master, no thread) and
	# its unmount frees that PFS before CL exists here
	if [ "${4:-}" = jdisk ]; then
		[ "$(cat /sys/block/vdc/serial 2>/dev/null)" = h2wirej ] || { echo "wire: COULD-NOT-RUN: /dev/vdc is not the join disk, its serial $(cat /sys/block/vdc/serial 2>/dev/null) and not h2wirej" >&2; exit 2; }
		mkdir -p /mnt/h2k
		mount -t hammer2 /dev/vdc@ROOT /mnt/h2k || { echo "mount vdc failed"; exit 1; }
		hammer2 -s /mnt/h2k -t MASTER -u "$2" pfs-create CL >/dev/null 2>&1; echo "jdisk-create-rc $?"
		umount /mnt/h2k; echo "jdisk-umount-rc $?"
	fi
	hammer2 -s $R -t MASTER -u "$2" pfs-create CL >/dev/null 2>&1 || { echo "second master pfs-create failed"; exit 1; }
else
	hammer2 -s $R -t SLAVE -u "$2" pfs-create CL >/dev/null 2>&1 || { echo "slave pfs-create failed"; exit 1; }
fi
echo "clid $(hammer2 -s $R pfs-clid CL 2>/dev/null)"
echo "pfs-count $(hammer2 -s $R pfs-list 2>/dev/null | awk 'NR>1' | grep -c .)"
# which utility reads the media: the C show and the Rust one stop short differently
echo "utility $(command -v hammer2) $(hammer2 --version 2>&1 | head -1)"
GUEST
cat > "$W/dial.sh" <<'GUEST'
# dial <clid> <host> <port> <ro|rw> [noadmit] [linkdev] [slavepeer]: one
# admitted row, then the dial; with ro the device is opened again read-only
# between the two, so the slave's pass refuses to run and every read on B's
# CL is the remote element's alone; with noadmit a dial is made first with
# no marker; with linkdev the row and the link are a second volume's, vdc;
# with slavepeer the row names its peer a SLAVE, as B's CL is outside
# H2_LEASE: a MASTER row would make A's CL a lease member, whose read-write
# mount runs an election (doc/LEASE_PROTOCOL_DESIGN.md, section 4); with
# rowmade the row is the lease mount step's and none is added here
RT=; case " $* " in *" slavepeer "*) RT="--type slave";; esac
L=$R
case " $* " in *" linkdev "*)
	mkdir -p /mnt/h2k
	mount -t hammer2 /dev/vdc@ROOT /mnt/h2k || { echo "mount vdc failed"; exit 1; }
	L=/mnt/h2k; echo "linkdev 1"
	# a connection spans its own device's PFSes, so A sees vdc's
	echo "link-pfs-count $(hammer2 -s $L pfs-list 2>/dev/null | awk 'NR>1' | grep -c .)";;
esac
touch /tmp/h2keys/peer.none
case " $* " in *" early "*)	# a name of this member's own, in use before a row makes it a member
	mount -o remount,rw $C && head -c 4096 /dev/urandom > $C/lease-early && sync -f $C && mount -o remount,ro $C; echo "early-rc $?"
	echo "early-sum $(sha256sum < $C/lease-early | cut -c1-16)"
	setsid sleep 900 < $C/lease-early > /dev/null 2>&1 & echo $! > /tmp/h2pin;;
esac
case " $* " in *" rowmade "*) echo "rowmade 1";; *)
/tmp/h2service add $L --clid "$1" --label peer --path "span:$2:$3" $RT | sed 's/^/add /'
# REMOTE_ADD only marks the volume data modified, as upstream's does, so
# the row is on media after the next 30 s syncer pass; a power cut sooner
# lost A's row on the lockdep kernel.  The ro remount below flushes B's.
sync -f $L; echo "add-sync-rc $?";;
esac
if [ "$4" = ro ]; then
	umount $R && mount -t hammer2 -o ro /dev/vdb@ROOT $R || { echo "ROOT read-only failed"; exit 1; }
	echo "root-ro 1"
fi
# A TLS dial admits by .pub alone: refused with .none present first
if [ -n "$TA" ]; then
	/tmp/h2service dial $L --keys /tmp/h2keys $TA > /tmp/h2wire.dialpub 2>&1; echo "tls-nonepub-rc $?"
	echo "tls-nonepub-refused $(grep -c 'which a TLS dial needs' /tmp/h2wire.dialpub)"
	rm -f /tmp/h2keys/peer.none; touch /tmp/h2keys/peer.pub
fi
if [ "${5:-}" = noadmit ]; then
	rm -f /tmp/h2keys/peer.none
	/tmp/h2service dial $L --keys /tmp/h2keys > /tmp/h2wire.dial0 2>&1; r=$?
	echo "noadmit-dial-rc $r"
	echo "noadmit-refused $(grep -c 'auth failure: unknown host' /tmp/h2wire.dial0)"
	sed 's/^/dial0 /' /tmp/h2wire.dial0
	touch /tmp/h2keys/peer.none
	[ "$r" = 0 ] && { echo "dial-rc 0"; exit 0; }
fi
# the dial's own status, not a pipe's
/tmp/h2service dial $L --keys /tmp/h2keys $TA > /tmp/h2wire.dial 2>&1; r=$?
sed 's/^/dial /' /tmp/h2wire.dial
echo "dial-rc $r"
GUEST
cat > "$W/fill.sh" <<'GUEST'
# fill [bulk]: A's MASTER CL mounted read-write and given a known tree; with
# "more", a second set written on the mounted CL after the slave's first
# pass, which a later pass must copy
if [ "${1:-}" = stale ]; then
	# the 512 KiB file's first block rewritten on the master alone, once
	# the slave's pass can no longer copy it
	dd if=/dev/urandom of=$C/big.bin bs=65536 count=1 conv=notrunc 2>/dev/null; echo "stale-write-rc $?"
	sync
	(cd $C && sha256sum ./big.bin) | sed 's/^\([0-9a-f]*\)  \(.*\)/stalesum \2 \1/'
	exit 0
fi
if [ "${1:-}" = hold ]; then
	# a third set, for the pass H2_WIRE_SNAPHOLD holds at its end
	mkdir -p $C/hold
	i=0; while [ $i -lt 5 ]; do head -c 4096 /dev/urandom > $C/hold/h$i; i=$((i + 1)); done
	sync
	echo "hold-files $(find $C/hold -type f | grep -c .)"
	exit 0
fi
if [ "${1:-}" = hold2 ]; then
	# a fourth set, for the pass after the one whose delete was refused
	mkdir -p $C/hold2
	i=0; while [ $i -lt 5 ]; do head -c 4096 /dev/urandom > $C/hold2/g$i; i=$((i + 1)); done
	sync
	echo "hold2-files $(find $C/hold2 -type f | grep -c .)"
	exit 0
fi
if [ "${1:-}" = more ]; then
	mkdir -p $C/more
	i=0; while [ $i -lt 5 ]; do head -c 4096 /dev/urandom > $C/more/m$i; i=$((i + 1)); done
	sync
	# one show for both counts: a pass's source snapshot on this device
	# holds the same five files, and is counted beside them; one taken
	# before them and not yet deleted on the media is waited out, 60 s
	n=0; while :; do
		ms=$(hammer2 -v show /dev/vdb 2>/dev/null)
		mf=$(printf '%s\n' "$ms" | grep -c 'filename "m[0-9]')
		[ "$mf" = $(( 5 * (1 + $(printf '%s\n' "$ms" | grep -c 'filename "CL\.h2sync-')) )) ] || [ $n -ge 60 ] && break
		sleep 2; n=$((n + 2))
	done
	echo "more-media-files $(printf '%s\n' "$ms" | grep -c 'filename "m[0-9]')"
	echo "more-media-snaps $(printf '%s\n' "$ms" | grep -c 'filename "CL\.h2sync-')"
	# which snapshot was counted, and when on this guest's klog clock
	echo "more-media-snapnames $(printf '%s\n' "$ms" | grep -o 'filename "CL\.h2sync-[a-z]*' | sed 's/filename "//' | tr '\n' ' ')"
	echo "more-media-uptime $(cut -d' ' -f1 /proc/uptime)"
	echo "more-files $(find $C/more -type f | grep -c .)"
	(cd $C && find ./more -type f | sort | xargs sha256sum) | sed 's/^\([0-9a-f]*\)  \(.*\)/sum \2 \1/'
	exit 0
fi
mount -t hammer2 /dev/vdb@CL $C || { echo "mount CL failed"; exit 1; }
mkdir -p $C/dir1
printf 'the remote element reads this line\n' > $C/small.txt
head -c 524288 /dev/urandom > $C/big.bin
head -c 262144 /dev/zero > $C/zeros.bin
# a sparse file, 1 MiB with data only at 0 and at 512 KiB, which B seeks
truncate -s 1048576 $C/sparse.bin
head -c 65536 /dev/urandom | dd of=$C/sparse.bin bs=65536 conv=notrunc 2>/dev/null
head -c 65536 /dev/urandom | dd of=$C/sparse.bin bs=65536 seek=8 conv=notrunc 2>/dev/null
head -c 70000 /dev/urandom > $C/dir1/inner.bin
echo long > "$C/a-name-longer-than-the-sixty-four-bytes-a-blockref-embeds-for-a-dirent.txt"
# More entries than one readdir XOP takes (HAMMER2_READDIR_NMAX, 255), so
# a listing on B crosses the peer's stopping key.
mkdir -p $C/many $C/empty
i=0; while [ $i -lt 300 ]; do : > $C/many/e$i; i=$((i + 1)); done
# with "bulk", 5000 files of 1 KiB more, b0000 to b4999, so a power cut
# placed by the pass's count of inodes lands with most of them to copy
if [ "${1:-}" = bulk ]; then
	mkdir -p $C/bulk
	head -c 5120000 /dev/urandom | (cd $C/bulk && split -b 1024 -a 4 -d - b)
	echo "bulk $(find $C/bulk -type f | grep -c .)"
fi
# with "seektime", 1 GiB with every block written, which B seeks across
case " $* " in *" seektime "*)
	head -c 1073741824 /dev/urandom > $C/seekdense.bin
	echo "seekdense-size $(stat -c %s $C/seekdense.bin)";;
esac
sync
echo "many $(find $C/many -mindepth 1 | grep -c .)"
# the pattern B's empty slave is read with, matched on the master's media
echo "media-files $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c 'filename "e[0-9]')"
echo "files $(cd $C && find . -type f | grep -c .)"
(cd $C && find . -type f | sort | xargs sha256sum) | sed 's/^\([0-9a-f]*\)  \(.*\)/sum \2 \1/'
GUEST
cat > "$W/lone.sh" <<'GUEST'
# lone: B's SLAVE CL alone has no master to answer its root, so it must not
# mount; what B later reads through CL can only have come over the wire
mount -t hammer2 -o ro /dev/vdb@CL $C 2>/dev/null; echo "lone-mount-rc $?"
mountpoint -q $C && umount $C
true
GUEST
cat > "$W/reg.sh" <<'GUEST'
# reg: B's kernel registered A's CL root as an element; at clindex 2 where
# a second local element holds 1 (H2_LEASE=joinpre).  reg <ms>: a link that late has its row's round trips to make first
n=0; until [ "${1:-0}" = 0 ] || [ "$(klog 'remote element CL registered at')" -ge 1 ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done; echo "log-registered $(klog 'remote element CL registered at clindex 1')"
echo "log-registered2 $(klog 'remote element CL registered at clindex 2')"
echo "log-nmasters $(kl | grep 'remote element CL registered' | tail -1 | sed 's/.*pfs_nmasters //')"
GUEST
cat > "$W/walks.sh" <<'GUEST'
# walks <n>: B's sync_walks, read once a pass, so set before any pass
echo "$1" > /sys/module/hammer2/parameters/sync_walks
echo "sync-walks $(cat /sys/module/hammer2/parameters/sync_walks 2>/dev/null)"
GUEST
cat > "$W/prune.sh" <<'GUEST'
# prune slave|master|idle|hook|read: lever 2 over the wire.  slave sets
# B's sync_prune before any pass (it taints the kernel U, by design), and
# its sync_prune_k to 1 where the module has it: every pass that prunes
# to its verdict is then audited and verifies whole, so the target goes
# as an unpruned pass's did before N8d, and the audit is read over the
# link;
# master adds A's pass lines (0x8000) to its debug; idle waits on B for
# the idle stamp, a full or cut shape; hook arms A's sync_veto_hook 3, the queue leg
# its next snapshot for a peer spends; read counts the lines a run is
# judged on
P=/sys/module/hammer2/parameters
case $1 in
slave)	echo 1 > $P/sync_prune || { echo "wire: COULD-NOT-RUN: the module has no sync_prune" >&2; exit 2; }
	[ ! -e $P/sync_prune_k ] || echo 1 > $P/sync_prune_k
	echo "sync-prune $(cat $P/sync_prune)"
	echo "sync-prune-k $(cat $P/sync_prune_k 2>/dev/null || echo absent)";;
master)	echo $(( $(cat $P/debug) | 32768 )) > $P/debug; echo "master-debug $(cat $P/debug)";;
idle)	# A snapshot pass stamps the slave's root with the snapshot's tid,
	# so the first poll after it runs the live pass that brings the root
	# to the live tid (doc/SYNC_DESIGN.md, "The idle stamp pass stays").
	# A set written on the master while that pass runs is copied by it,
	# and the pruned pass after it then has nothing to carry.  An idle
	# line reading the two roots equal is the stamp done, and the next poll
	# is 5 s off.  A copy's second pass is whole too: 130 s on a busy host.
	li=$(kl | wc -l); n=0
	until kl | tail -n +$((li + 1)) | awk '/syncsnap: idle clindex/ { for (i = 1; i <= NF; i++) { if ($i == "master") m = $(i + 1); if ($i == "slave") v = $(i + 1) } if (m == v) { f = 1; exit } } END { exit !f }' || [ $n -ge 300 ]; do sleep 1; n=$((n + 1)); done
	echo "h2probe: prune idle stamp done" > /dev/kmsg
	echo "prune-idle-wait $n";;
hook)	echo 3 > $P/sync_veto_hook || { echo "wire: COULD-NOT-RUN: the module has no sync_veto_hook" >&2; exit 2; }
	echo "hook-armed $(cat $P/sync_veto_hook)";;
read)	echo "prune-$(sh /tmp/kmsg-stream.sh --end $K)"
	echo "prune-lines $(klog 'syncsnap: prune clindex')"
	echo "prune-eligible $(klog 'syncsnap: prune clindex .* eligible ')"
	echo "prune-pruning $(klog 'syncsnap: pruning clindex')"; echo "prune-off $(klog 'syncsnap: prune off clindex')"
	echo "prune-first $(kl | grep -m1 'syncsnap: prune clindex' | sed 's/.*syncsnap: prune clindex [0-9]* //')"
	# HAMMER2_SNAPGEN_REMOTE is 0x0002, the last hex digit's second bit
	echo "prune-remote $(kl | grep 'syncsnap: prune clindex' | grep -c ' veto [0-9a-f][0-9a-f][0-9a-f][2367abef] ')"
	# under the range retype: the pass after the first unverified one, and the last generation adopted before it
	echo "prune-adopted $(kl | awk '/syncsnap: prune clindex/ { for (i = 1; i < NF; i++) if ($i == "gen") g = $(i + 1) } /syncsnap: verified clindex/ { a = g } /syncsnap: unverified clindex/ { exit } END { print a }')"; echo "prune-after-unverified $(kl | sed -n '/syncsnap: unverified clindex/,$p' | grep -m1 'syncsnap: prune clindex' | sed 's/.*syncsnap: prune clindex [0-9]* //')"
	kl | grep 'syncsnap: ranges clindex' | awk '{ for (i = 1; i < NF; i++) { if ($i == "fed") f = $(i + 1); if ($i == "skipped") k = $(i + 1) } if ($0 ~ / snapshot fed /) { sf += f; sk += k } else lf += f } END { printf "ranges-snap-fed %d\nranges-snap-skipped %d\nranges-live-fed %d\n", sf, sk, lf }'
	echo "ranges-lines $(klog 'syncsnap: ranges clindex')"
	# round 1 of each snapshot pass after the idle stamp, summed
	echo "prune-more-acted $(kl | sed -n '/h2probe: prune idle stamp done/,$p' | grep 'syncsnap: verify clindex [0-9]* round 1 acted' | awk '{ for (i = 1; i < NF; i++) if ($i == "acted") a += $(i + 1) } END { print a + 0 }')"
	echo "prune-more-passes $(kl | sed -n '/h2probe: prune idle stamp done/,$p' | grep -c 'syncsnap: begin clindex')"
	echo "peer-refused $(klog 'syncsnap: peer threshold .* refused')"
	# N8d: audits clean, void and unread, missed prunes, and pruned
	# verifications that kept the target, which K 1 leaves at 0
	echo "prune-audit $(klog 'syncsnap: audit clean clindex') $(klog 'syncsnap: audit void clindex') $(klog 'syncsnap: audit unread clindex') $(klog 'syncsnap: prune missed clindex') $(klog 'syncsnap: pruned verification clindex')"
	echo "hook-taken $(klog 'syncsnap: hook 3 clindex')";;
esac
GUEST
cat > "$W/ro.sh" <<'GUEST'
# ro: B's SLAVE CL mounted read-only beside its read-write ROOT, once the
# remote master is registered
mount -t hammer2 -o ro /dev/vdb@CL $C || { echo "mount CL ro failed"; exit 1; }
echo "ro-mounted 1"
GUEST
cat > "$W/srcgate.sh" <<'GUEST'
# srcgate: A's ZZ.h2sync-src and ZZ.h2sync-peer each asked for
# read-write, then read-only; each state read from /proc/mounts
S=/mnt/h2src; mkdir -p $S
st() { awk -v m=$S '$2 == m { split($4, o, ","); print o[1]; f = 1 } END { if (!f) print "none" }' /proc/mounts; }
echo "srcgate-$(sh /tmp/kmsg-stream.sh --end $K)"
n0=$(klog 'refused: a synchronization source')
for x in src peer; do
	mount -t hammer2 -w /dev/vdb@ZZ.h2sync-$x $S 2>/dev/null; echo "srcgate-$x-rw-rc $?"
	echo "srcgate-$x-rw-state $(st)"
	if [ "$(st)" != none ]; then
		echo x > $S/written-$x 2>/dev/null; echo "srcgate-$x-rw-write-rc $?"
		sync; umount $S
	fi
	mount -t hammer2 -o ro /dev/vdb@ZZ.h2sync-$x $S 2>/dev/null; echo "srcgate-$x-ro-rc $?"
	echo "srcgate-$x-ro-state $(st)"
	[ "$(st)" = none ] || umount $S
done
echo "srcgate-$(sh /tmp/kmsg-stream.sh --end $K)"
echo "srcgate-lines $(( $(klog 'refused: a synchronization source') - n0 ))"
GUEST
cat > "$W/pass.sh" <<'GUEST'
# pass: B's slave element is written by its synchronization pass from A's
# master over the wire; wait on the media, not the clock, for the master's
# 300-entry directory to appear under B's CL, with a bound, and then for
# the pass's snapshot to be deleted, which is the pass's end.  With "more",
# the second set's five files, and a later pass's end.
if [ "${1:-}" = first ]; then
	# a control's pass: whether one copies A's files, read within 180 s,
	# and what refused or failed on the way
	n=0
	until [ "$(hammer2 -v show /dev/vdb 2>/dev/null | grep -c 'filename "e[0-9]')" -ge 300 ] || [ $n -ge 180 ]; do sleep 2; n=$((n + 2)); done
	echo "first-wait-seconds $n"
	# the wait above is on the media, not on a line, so the counts read
	# after an end marker
	echo "first-$(sh /tmp/kmsg-stream.sh --end $K)"
	echo "first-media-files $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c 'filename "e[0-9]')"
	echo "first-refused-lines $(klog 'sync pass refused on clindex')"
	echo "first-snap-errors $(klog 'syncsnap: snapshot CL.h2sync-src error')"
	echo "first-remote-snaps $(klog 'syncsnap: remote snapshot CL.h2sync-src tid')"
	echo "first-snap-eopnotsupp $(klog 'syncsnap: snapshot CL.h2sync-src error 95$')"
	echo "first-sync-errors $(klog 'hammer2_sync_slaves: error')"
	exit 0
fi
if [ "${1:-}" = more ]; then
	# the first pass's own count, handed in: one read here, after the
	# fill, would already count a later pass that ended before it; the
	# third argument is how many pass ends to wait past it, 2 when the
	# more pass is refused and the next carries the set
	d0=${2:-$(klog 'syncsnap: remote delete .* error 00000000')}; ne=${3:-1}; n=0
	# a header written mid-pass carries the files beside a target taken
	# before their copy and deleted at the verdict, which a non-lease
	# pass commits only at the next sync: the wait is for the files and
	# for each snapshot on the media to hold them too
	mwait() {
		ms=$(hammer2 -v show /dev/vdb 2>/dev/null)
		mf=$(printf '%s\n' "$ms" | grep -c 'filename "m[0-9]')
		[ "$mf" -ge 5 ] && [ "$mf" = $(( 5 * (1 + $(printf '%s\n' "$ms" | grep -c 'filename "CL\.h2sync-')) )) ]
	}
	until mwait || [ $n -ge 180 ]; do sleep 2; n=$((n + 2)); done
	echo "more-wait-seconds $n"
	# a pass's target on this device holds them too, counted beside them
	ms=$(hammer2 -v show /dev/vdb 2>/dev/null)
	echo "more-media-files $(printf '%s\n' "$ms" | grep -c 'filename "m[0-9]')"
	echo "more-media-snaps $(printf '%s\n' "$ms" | grep -c 'filename "CL\.h2sync-')"
	# which snapshot was counted, and when on this guest's klog clock
	echo "more-media-snapnames $(printf '%s\n' "$ms" | grep -o 'filename "CL\.h2sync-[a-z]*' | sed 's/filename "//' | tr '\n' ' ')"
	echo "more-media-uptime $(cut -d' ' -f1 /proc/uptime)"
	n=0; until [ "$(klog 'syncsnap: remote delete .* error 00000000')" -ge $((d0 + ne)) ] || [ $n -ge 120 ]; do sleep 1; n=$((n + 1)); done
	echo "more-end-seconds $n"
	echo "more-snap-deleted $(( $(klog 'syncsnap: remote delete .* error 00000000') - d0 ))"
	echo "more-snap-verified $(klog 'syncsnap: verified clindex')"
	echo "more-snap-unverified $(klog 'syncsnap: unverified clindex')"
	# the idle test over the wire: with the master quiet again the thread
	# must stop snapshotting it, read as the taken count over 12 s
	t0=$(klog 'syncsnap: remote snapshot CL.h2sync-src tid'); sleep 12
	echo "more-snap-idle-taken $(( $(klog 'syncsnap: remote snapshot CL.h2sync-src tid') - t0 ))"
	echo "more-snap-idle-passes $(klog 'syncsnap: idle clindex')"
	exit 0
fi
n=0
until [ "$(hammer2 -v show /dev/vdb 2>/dev/null | grep -c 'filename "e[0-9]')" -ge 300 ] || [ $n -ge 240 ]; do sleep 2; n=$((n + 2)); done
echo "pass-wait-seconds $n"
echo "pass-media-files $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c 'filename "e[0-9]')"
# a pass that fails still deletes its snapshot, so under a control that
# fails one the end is the second deletion ($1)
n=0; until [ "$(klog 'syncsnap: remote delete .* error 00000000')" -ge "${1:-1}" ] || [ $n -ge 240 ]; do sleep 1; n=$((n + 1)); done
echo "pass-end-seconds $n"
echo "pass-snap-taken $(klog 'syncsnap: remote snapshot CL.h2sync-src tid')"
echo "pass-snap-bad $(klog 'syncsnap: remote snapshot CL.h2sync-src fed')"
echo "pass-snap-notwant $(klog 'syncsnap: remote snapshot CL.h2sync-src fed a root that is not CL.h2sync-peer')"
echo "pass-snap-einval $(klog 'syncsnap: snapshot CL.h2sync-src error 22$')"
echo "pass-snap-passes $(klog 'syncsnap: pass clindex')"
echo "pass-snap-verified $(klog 'syncsnap: verified clindex')"
echo "pass-snap-unverified $(klog 'syncsnap: unverified clindex')"
echo "pass-unverified-first $(kl | grep -m1 'syncsnap: unverified clindex' | sed 's/.*syncsnap: unverified clindex [0-9]* //')"
echo "pass-snap-interrupted $(klog 'syncsnap: interrupted clindex')"
# the thread passes from the slave's pfs-create, before the element is
# registered, and those find no source; one after the first snapshot would
# mean the element went away
echo "pass-snap-noquorum $(kl | sed -n '/syncsnap: remote snapshot CL.h2sync-src tid/,$p' | grep -c 'syncsnap: noquorum clindex')"
echo "pass-snap-deleted $(klog 'syncsnap: remote delete .* error 00000000')"
echo "pass-snap-delete-errors $(kl | grep 'syncsnap: remote delete' | grep -vc 'error 00000000')"
echo "pass-snap-target-taken $(klog 'syncsnap: target .* taken')"
# the scan's own debug line, "sync_slaves error N defer", is every return of
# it; an error is one neither 0 nor the deferral's EAGAIN (256)
echo "pass-errors $(kl | grep 'sync_slaves error' | grep -vc -E 'error (0|256) defer')"
echo "pass-sync-errors $(klog 'hammer2_sync_slaves: error')"
echo "pass-refused-lines $(klog 'sync pass refused on clindex')"
echo "pass-remote-xops $(klog 'H2 REMOTE ')"
echo "pass-remote-ends $(kl | grep 'H2 REMOTE ' | grep -c -v 'end=00000000')"
echo "pass-warnings $(kl | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops|circular locking|possible recursive')"
GUEST
cat > "$W/stale.sh" <<'GUEST'
# stale <down|up>: B's device opened again read-only after the pass, which
# ends the link, and dialed again, so the pass refuses on it and the slave
# keeps the copy it holds
if [ "$1" = down ]; then
	umount $C && umount $R || { echo "stale unmount failed"; exit 1; }
	echo "stale-detached $(klog1 'remote element CL at clindex 1 detached')"
	mount -t hammer2 -o ro /dev/vdb@ROOT $R || { echo "stale ROOT read-only failed"; exit 1; }
	exit 0
fi
/tmp/h2service dial $R --keys /tmp/h2keys $TA > /tmp/h2wire.dial2 2>&1; r=$?
sed 's/^/redial /' /tmp/h2wire.dial2
echo "stale-dial-rc $r"
n=0; until [ "$(klog 'remote element CL registered at clindex 1')" -ge 2 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
echo "stale-registered $(klog 'remote element CL registered at clindex 1')"
mount -t hammer2 -o ro /dev/vdb@CL $C || { echo "stale mount CL ro failed"; exit 1; }
GUEST
cat > "$W/hold.sh" <<'GUEST'
# hold [<ms>]: B's CL unmounted, so the next pass's snapshot holds the only
# proxies on the connection's device, and the two waits around that
# snapshot's delete armed
umount $C || { echo "snaphold unmount failed"; exit 1; }
H=/sys/module/hammer2/parameters/snapdel_hold_ms
echo ${1:-4000} > $H || { echo "wire: COULD-NOT-RUN: the module has no snapdel_hold_ms" >&2; exit 2; }
echo "snaphold-armed $(cat $H)"
GUEST
cat > "$W/newkey.sh" <<'GUEST'
# newkey held: B, the pass waiting before its delete, whose second wait is
# then disarmed
# newkey dial <knob> <clid> <host> <port> [slavepeer]: its row replaced by one of <port>, since a row is a member; the gap <knob> holds
# open, a row naming the second relay, and the dial by the second key
# newkey up: B, the element on the second link, its gap closed again, and
# the counts before A's fourth set
# newkey read: B, CL mounted on the second link and its files read
# newkey left: A, the snapshot the first link kept and what deleted it
P=/sys/module/hammer2/parameters
case $1 in
held)
	n=0; until [ "$(klog 'hammer2: snapshot delete held')" -ge 1 ] || [ $n -ge 600 ]; do sleep 0.2; n=$((n + 1)); done
	echo 0 > $P/snapdel_hold_ms
	echo "newkey-held $(klog 'hammer2: snapshot delete held')";;
dial)
	echo 1 > $P/$2 || { echo "wire: COULD-NOT-RUN: the module has no $2" >&2; exit 2; }
	[ "$2" != snaps_leave ] || echo $(( $(cat $P/debug) | 32768 )) > $P/debug	# the next snapshot's name
	TA=$(cat /run/h2tls/args2 2>/dev/null)
	printf '%s\n' "$TA" | grep -qxE -e '--tls-role server --tls-keyring [0-9]+ --tls-key [0-9]+|--tls-role client --tls-key [0-9]+' || {
		echo "wire: COULD-NOT-RUN: /run/h2tls/args2 holds an unexpected dial argument" >&2; exit 2; }
	id=$(/tmp/h2service add $R --clid "$3" --label peer --path "span:$4:$5" $([ "${6:-}" = slavepeer ] && echo --type slave) | sed -n 's/.*added copyid=//p'); /tmp/h2service del $R --path "span:$4:$(($5 - 100))" > /dev/null || { echo "wire: COULD-NOT-RUN: the member's first row was not replaced" >&2; exit 2; }
	/tmp/h2service dial $R --keys /tmp/h2keys --copyid "${id:-0}" $TA > /tmp/h2wire.dial6 2>&1; echo "newkey-dial-rc $?"
	sed 's/^/newkeydial /' /tmp/h2wire.dial6;;
up)
	G='remote element CL registered at clindex'
	n=0; until [ "$(klog "$G")" -ge 2 ] || [ $n -ge 300 ]; do sleep 0.2; n=$((n + 1)); done
	echo "newkey-in-hold $([ "$(klog 'hammer2: snapshot delete hold ended')" = 0 ] && echo 1 || echo 0)"
	echo "newkey-registered $(klog "$G")"
	echo "newkey-line $(kl | grep "$G" | tail -n 1 | sed 's/.*registered at //')"
	echo "newkey-ended $(klog 'remote CL came on a newer link')"
	echo 0 > $P/detach_late
	n=0; until [ "$(klog 'remote element CL at clindex 1 detached')" -ge 1 ] || [ $n -ge 50 ]; do sleep 0.2; n=$((n + 1)); done
	n=0; until [ "$(klog 'hammer2: snapshot delete hold ended')" -ge 1 ] || [ $n -ge 300 ]; do sleep 0.2; n=$((n + 1)); done
	echo "newkey-ends $(klog 'syncsnap: end clindex')"
	echo "newkey-snaps $(klog 'syncsnap: remote snapshot')";;
read)
	timeout 60 mount -t hammer2 -o ro /dev/vdb@CL $C 2>/dev/null; echo "newkey-mount-rc $?"
	# a cold read: every file's bytes come through the element
	timeout 120 find $C -type f -exec cat {} + > /tmp/h2newkey.bytes 2> /tmp/h2newkey.err; echo "newkey-read-rc $?"
	echo "newkey-files $(timeout 60 find $C -type f 2>/dev/null | grep -c .)"
	echo "newkey-read-err $(head -n 1 /tmp/h2newkey.err | sed 's/.*: //')";;
left)
	echo 0 > $P/snaps_leave
	echo "newkey-kept $(klog 'snapshot CL.h2sync-peer left by the link kept')"
	echo "newkey-stale-deleted $(klog 'syncsnap: CL.h2sync-peer, which no link holds, deleted for a peer, error 0')"
	echo "newkey-second-name $(klog 'syncsnap: snapshot CL.h2sync-peer1 for a peer tid')";;
esac
GUEST
cat > "$W/refuse.sh" <<'GUEST'
# refuse: inside the pass's wait before its delete, a second volume is
# mounted with pfsalloc_hold_ms set, which holds hammer2_mntlk in
# hammer2_pfsalloc() past the wait's end, so the delete's try at the lock
# is refused by a holder that is no unmount; then no wait stays armed
P=/sys/module/hammer2/parameters
rm -f /tmp/h2wire.refuse-rc; n=0; until [ "$(klog 'hammer2: snapshot delete held')" -ge 1 ] || [ $n -ge 600 ]; do sleep 0.2; n=$((n + 1)); done
echo "refuse-wait-ticks $n"
e0=$(klog 'syncsnap: end clindex')
mkdir -p /mnt/h2k
echo 6000 > $P/pfsalloc_hold_ms || { echo "wire: COULD-NOT-RUN: the module has no pfsalloc_hold_ms" >&2; exit 2; }
{ mount -t hammer2 -o ro /dev/vdc@ROOT /mnt/h2k; echo $? > /tmp/h2wire.refuse-rc; } < /dev/null > /tmp/h2wire.refuse 2>&1 &
mp=$!
n=0; until [ "$(klog 'hammer2: pfsalloc held')" -ge 1 ] || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
echo 0 > $P/pfsalloc_hold_ms; echo 0 > $P/snapdel_hold_ms
# "cut" is back at the refusal with the lock still held, ahead of the next poll
[ "${1:-}" = cut ] || { wait $mp; echo "refuse-mount-rc $(cat /tmp/h2wire.refuse-rc)"; umount /mnt/h2k || echo "refuse umount failed"; }
n=0; until [ "$(klog 'syncsnap: end clindex')" -gt "$e0" ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done
echo "refuse-held $(klog 'hammer2: pfsalloc held')"
echo "refuse-refused $(klog 'syncsnap: delete CL.h2sync-src error 11')"
echo "refuse-ends $(klog 'syncsnap: end clindex')"
echo "refuse-snaps $(klog 'syncsnap: remote snapshot')"
GUEST
cat > "$W/refuse2.sh" <<'GUEST'
# refuse2 <snapshots> <ends>, the counts at the refusal: the pass that
# copies A's fourth set, from its snapshot to its end, and then the
# passes after it until none ends for six seconds, past the cadence
n=0; until [ "$(klog 'syncsnap: remote snapshot')" -gt "$1" ] || [ $n -ge 300 ]; do sleep 0.2; n=$((n + 1)); done
echo "refuse-next-ticks $n"
n=0; until [ "$(klog 'syncsnap: end clindex')" -gt "$2" ] || [ $n -ge 300 ]; do sleep 0.2; n=$((n + 1)); done
n=0; e=$(klog 'syncsnap: end clindex'); until sleep 6; f=$(klog 'syncsnap: end clindex'); [ "$f" = "$e" ] || [ $n -ge 10 ]; do e=$f; n=$((n + 1)); done
echo "refuse-next-snaps $(klog 'syncsnap: remote snapshot')"
echo "refuse-next-ends $(klog 'syncsnap: end clindex')"
GUEST
cat > "$W/refusecut.sh" <<'GUEST'
# refusecut base: the counts before the relay hangs the pair up.
# refusecut down <detaches>: B's element detached by that, then three
# passes that find no source, what they deleted, and the devices freed,
# all before B's unmount
D='remote element CL at clindex 1 detached'
if [ "$1" = base ]; then
	echo "refusecut-detach-base $(klog "$D")"
	exit 0
fi; n=0; until [ -s /tmp/h2wire.refuse-rc ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done; echo "refuse-mount-rc $(cat /tmp/h2wire.refuse-rc)"; umount /mnt/h2k || echo "refuse umount failed"
n=0; until [ "$(klog "$D")" -gt "$2" ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done
echo "refusecut-detached $(( $(klog "$D") - $2 ))"
q0=$(klog 'syncsnap: noquorum clindex')
n=0; until [ $(( $(klog 'syncsnap: noquorum clindex') - q0 )) -ge 3 ] || [ $n -ge 150 ]; do sleep 0.2; n=$((n + 1)); done
echo "refusecut-noquorum $(( $(klog 'syncsnap: noquorum clindex') - q0 ))"
echo "refusecut-stale $(klog 'syncsnap: stale CL.h2sync-src deleted, left by a refused delete, error 0')"
echo "refusecut-cdev-freed $(klog 'H2 CDEV freed')"
GUEST
cat > "$W/abort.sh" <<'GUEST'
# abort: the pair hung up, the lookup's end and its element's, by the log's
# order against the hold
n=0; until [ "$(klog 'hammer2: dmsg abort hold ended')" -ge 1 ] || [ $n -ge 200 ]; do sleep 0.2; n=$((n + 1)); done
echo "abort-rc $(cat /tmp/h2wire.abrc 2>/dev/null)"
echo "abort-err $(sed -n '1s/.*: //p' /tmp/h2wire.aberr)"
kl | awk '
    /hammer2: dmsg abort held/ { h++; in_ = 1 }
    /hammer2: dmsg abort hold ended/ { e++; in_ = 0 }
    /H2 REMOTE .* end=00040000/ { if (in_) n++ }
    END { print "abort-holds " (h + 0) " " (e + 0); print "abort-ended-in-hold " (n + 0) }'
echo "abort-recursive $(klog 'possible recursive locking')"
GUEST
cat > "$W/late.sh" <<'GUEST'
# late: the pair hung up, B's link threads gone while the lookup is held, and
# once it is let go its end, or its second hold, and vdc's unmount
n=0; until [ "$(threads)" = 0 ] || [ $n -ge 60 ]; do sleep 0.2; n=$((n + 1)); done
echo "late-threads $(threads)"
echo "late-hold $(klog 'hammer2: remote call held') $(klog 'hammer2: remote call hold ended')"
W2="hammer2: remote call's write held"
n=0; until [ -s /tmp/h2wire.abrc ] || [ "$(klog "$W2")" -ge 1 ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done
umount /mnt/h2k; echo "late-vdc-umount-rc $?"
echo "late-write-hold $(klog "$W2") $(klog "hammer2: remote call's write hold ended")"
n=0; until [ -s /tmp/h2wire.abrc ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done
echo "late-rc $(cat /tmp/h2wire.abrc 2>/dev/null)"
echo "late-err $(sed -n '1s/.*: //p' /tmp/h2wire.aberr)"
echo "late-hold-after $(klog 'hammer2: remote call held') $(klog 'hammer2: remote call hold ended')"
GUEST
cat > "$W/join.sh" <<'GUEST'
# join <clid>: CLM, a MASTER and CL's second local element, made on vdc with
# A's master registered at clindex 1; the threads, read once CLM's thread
# has run two passes (each pass prints its clindex under 0x8000, and the
# loop that started it started any thread of clindex 1 first); then CLM
# deleted, which must stop its thread
P=/sys/module/hammer2/parameters
echo $(( $(cat $P/debug) | 32768 )) > $P/debug
if mountpoint -q $C; then umount $C || { echo "join: umount CL failed"; exit 1; }; fi
r0=$(klog 'sync pass refused on clindex 1')
hammer2 -s $R -t MASTER -u "$1" pfs-create CLM > /dev/null 2> /tmp/h2jn-err; echo "join-under-rc $?"; echo "join-under-err $(grep -v '^$' /tmp/h2jn-err | head -1)"; rm -f /tmp/h2jn-err; mkdir -p /mnt/h2k; [ "$(cat /sys/block/vdc/serial 2>/dev/null)" = h2wirej ] && mount -t hammer2 /dev/vdc@ROOT /mnt/h2k && hammer2 -s /mnt/h2k -t MASTER -u "$1" pfs-create CLM >/dev/null 2>&1; echo "join-create-rc $?"
n=0; until [ "$(klog 'sync_slaves pfs CLM clindex 2')" -ge 2 ] || [ $n -ge 150 ]; do sleep 0.2; n=$((n + 1)); done
echo "join-ticks $n"
echo "join-passes-clm $(klog 'sync_slaves pfs CLM clindex 2')"
if ps -eo comm= > /tmp/h2ps2 && test -s /tmp/h2ps2; then
	echo "join-threads-cl $(grep -cx 'h2nod-CL' /tmp/h2ps2)"
	echo "join-threads-clm $(grep -cx 'h2nod-CLM' /tmp/h2ps2)"
else
	echo "join-threads-cl unread"; echo "join-threads-clm unread"
fi
echo "join-refused-1 $(( $(klog 'sync pass refused on clindex 1') - r0 ))"
hammer2 -s /mnt/h2k pfs-delete CLM >/dev/null 2>&1; echo "join-delete-rc $?"
n=0; while { ps -eo comm= > /tmp/h2ps2 && grep -qx 'h2nod-CLM' /tmp/h2ps2; } && [ $n -lt 50 ]; do sleep 0.1; n=$((n + 1)); done
if ps -eo comm= > /tmp/h2ps2 && test -s /tmp/h2ps2; then
	echo "join-threads-clm-after $(grep -cx 'h2nod-CLM' /tmp/h2ps2)"
else
	echo "join-threads-clm-after unread"
fi; umount /mnt/h2k; echo "join-umount-rc $?"
GUEST
cat > "$W/lease.sh" <<'GUEST'
# lease <step> [args]: H2_LEASE's steps on this guest. mount: CL mounted
# read-only, its cluster and private ids as the utility prints them;
# elect <tag>: one election, the shell's status (0 elected, 1 refused,
# the errno being the line's) and the one line it printed; grant <term>:
# lease_grant on CL; base: the detach count before the relay hangs the
# pair up; cut <base>: that detach seen; gone: an election held after its
# gather, CL unmounted in the hold, then mounted again in the background
# with its status read under a bound, since a lock the election kept
# leaves the mount waiting; lines: the servers' refusals and the bound's,
# read at the end, with CL's mode, its h2nod-CL threads and the holder's
# skips, awaited 15 s on a read-write CL; rw <tag>: CL remounted read-write, the status, the
# election's line, the mode after and the detaches the grant made;
# rwmount <tag>: CL mounted read-write from unmounted, the same readings,
# rw's with reg awaiting the redial's registration first; ro <tag>: CL
# remounted read-only; dial <tag>: a redial; reopen <tag>: the device
# closed and opened again, then a redial; wtimes <tag>: the voter's
# promise lines against its last served LEASETERM, in ms on its clock;
# umount <tag>: CL unmounted; write <tag>: a file written and fsynced on CL,
# its status, time, error, digest and names on this guest's device; clean
# <tag> <name> [idleoff]: an fsync of that unchanged file, its status, time
# and error; ackoff: a holder's fsync waits for no acknowledgment; ackms
# <ms>: the wait's bound; acks <tag> <count>: that many files, an fsync
# each, the ones answered 0 counted, then a syncfs; read <tag> <name>: file <name> read on CL, its status, the
# error's first line and its digest; mount rodev <clid> <host> <port>: the
# row added on ROOT, then the device's first mount is CL read-only, a grant
# of term 1 there, a change to its root refused, then ROOT and CL as the
# setup had them; jopen <tag> <serial>: the join disk's ROOT mounted at
# /mnt/h2k once vdc carries that serial, the status and the refused joins;
# jcreate <tag> <clid>: a MASTER of <clid> created there, the status and
# the utility's error; skips <tag>: on a read-write CL the holder's skip
# line awaited 15 s, then the skips and the sync threads; jclose <tag>:
# the join disk unmounted
P=/sys/module/hammer2/parameters
E='hammer2: lease elect '
# an election's line, its cluster id after E; the hold's lines carry none
EL='hammer2: lease elect [0-9a-f-]*: '
D='remote element CL at clindex 1 detached'
H='hammer2: lease elect held '
J5='lease member admits no local element: CL left unattached'
SK='sync pass skipped on clindex [0-9]*: lease holder'
VF='syncsnap: verified clindex'
NQ='syncsnap: noquorum clindex'
IDL='syncsnap: idle clindex'
IST='syncsnap: idlestamp clindex'
NLV='syncsnap: live pass not run on lease replica clindex'
RG='remote element CL registered at clindex 1'
RQ="$RG\|lease: CL is no source"	# a link's answer either way
RT='lease replica asks [0-9]* span(s) of its cluster again'
DM='syncsnap: clindex [0-9]* demoted: '
SU='lease: promise from the device.s setup'
redial() {	# redial <tag>: dial.sh's dial again once the link's threads are gone
	n=0; until [ "$(threads)" = 0 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$1-threads $(threads)"
	klog "$RQ" > /tmp/h2reg0
	/tmp/h2service dial $R --keys /tmp/h2keys $TA > /tmp/h2wire.dial4 2>&1; echo "$1-rc $?"
}
eline() {	# eline <tag> <count before>: the election's line after that count
	n=0; until [ "$(klog "$EL")" -gt "$2" ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$1-lines $(( $(klog "$EL") - $2 ))"
	l=$(kl | grep "$EL" | tail -n +$(($2 + 1)) | head -1)
	echo "$1-clid $(printf '%s\n' "$l" | sed -n "s/.*$E\([^:]*\): .*/\1/p")"
	echo "$1-line $(printf '%s\n' "$l" | sed -n "s/.*$E[^:]*: //p")"
	# an election a promise refused (part c) prints a wait line and asks
	# once more: three lines, the outcome the last
	kl | grep "$EL" | tail -n +$(($2 + 1)) > /tmp/h2el
	echo "$1-last $(tail -1 /tmp/h2el | sed -n "s/.*$E[^:]*: //p")"
	echo "$1-waited $(grep -c "$E[^:]*: a promise holds, waiting " /tmp/h2el)"
	echo "$1-waitms $(sed -n "s/.*$E[^:]*: a promise holds, waiting \([0-9]*\) ms$/\1/p" /tmp/h2el | tail -1)"
}
case $1 in
mount)
	[ -w $P/lease_elect ] && [ -w $P/lease_grant ] && [ -w $P/lease_elect_hold_ms ] || { echo "wire: COULD-NOT-RUN: the module has no lease_elect, lease_grant or lease_elect_hold_ms; it is not a HAMMER2_LOCKDEBUG build with the election"; exit 2; }
	mkdir -p $C
	if [ "${2:-}" = rodev ]; then
		r0=$(klog 'sync pass refused on clindex')
		/tmp/h2service add $R --clid "$3" --label peer --path "span:$4:$5" | sed 's/^/rodev-add /'
		sync -f $R; echo "rodev-add-sync-rc $?"
		umount $R; echo "rodev-root-umount-rc $?"
		mount -t hammer2 -o ro /dev/vdb@CL $C; echo "rodev-mount-rc $?"
		echo "rodev-mount-ro $(awk -v c=$C '$2 == c { print ($4 ~ /^ro(,|$)/) ? 1 : 0 }' /proc/mounts)"
		echo "rodev-root-mounted $(awk -v r=$R '$2 == r { f = 1 } END { print f ? 1 : 0 }' /proc/mounts)"
		g0=$(klog 'hammer2: lease grant CL term 1 ')
		echo "CL 1" > $P/lease_grant 2>/dev/null; echo "rodev-grant-rc $?"
		echo "rodev-grant-line $(kl | grep 'hammer2: lease grant CL term 1 ' | tail -n +$((g0 + 1)) | head -1 | sed 's/.*hammer2: lease grant CL term 1 //')"
		# the root itself: a new name's lookup would answer first, and a
		# replica with no link answers it ENOTCONN as it answers any read
		touch $C 2> /tmp/h2rodev-err; echo "rodev-write-rc $?"
		echo "rodev-write-err $(head -1 /tmp/h2rodev-err | sed 's/.*: //')"
		echo "rodev-refused $(( $(klog 'sync pass refused on clindex') - r0 ))"
		umount $C; echo "rodev-cl-umount-rc $?"
		mount -t hammer2 /dev/vdb@ROOT $R; echo "rodev-root-mount-rc $?"
	fi
	mountpoint -q $C || mount -t hammer2 -o ro /dev/vdb@CL $C; echo "lease-mount-rc $?"
	echo "lease-mount-ro $(awk -v c=$C '$2 == c { print ($4 ~ /^ro(,|$)/) ? 1 : 0 }' /proc/mounts)"
	echo "lease-clid $(hammer2 -s $R pfs-clid CL 2>/dev/null)"
	echo "lease-fsid $(hammer2 -s $R pfs-fsid CL 2>/dev/null)"
	echo "lease-sync-snapshot $(cat $P/sync_snapshot)"
	;;
elect)
	n0=$(klog "$EL")
	echo CL > $P/lease_elect 2>/dev/null; echo "$2-rc $?"
	eline "$2" "$n0"
	;;
gone)
	rm -f /tmp/h2gone-rc /tmp/h2gone-mount
	h0=$(klog "$H"); n0=$(klog "$EL")
	echo 5000 > $P/lease_elect_hold_ms
	( echo CL > $P/lease_elect 2>/dev/null; echo $? > /tmp/h2gone-rc ) > /dev/null 2>&1 &
	n=0; until [ "$(klog "$H")" -gt "$h0" ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "gone-held $(( $(klog "$H") - h0 ))"
	umount $C; echo "gone-umount-rc $?"
	wait
	echo 0 > $P/lease_elect_hold_ms
	echo "gone-rc $(cat /tmp/h2gone-rc 2>/dev/null || echo unread)"
	eline gone "$n0"
	( mount -t hammer2 -o ro /dev/vdb@CL $C; echo $? > /tmp/h2gone-mount ) > /dev/null 2>&1 &
	n=0; until [ -s /tmp/h2gone-mount ] || [ $n -ge 60 ]; do sleep 0.5; n=$((n + 1)); done
	echo "gone-remount-rc $(cat /tmp/h2gone-mount 2>/dev/null || echo waiting)"
	;;
grant)
	echo "CL $2" > $P/lease_grant 2>/dev/null; echo "grant-$2-rc $?"
	echo "grant-$2-line $(klog1 "hammer2: lease grant CL term $2 error 0")"
	;;
base)
	echo "lease-detach-base $(klog "$D")"
	;;
cut)
	n=0; until [ "$(klog "$D")" -gt "$2" ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done
	echo "lease-detached $(( $(klog "$D") - $2 ))"
	;;
renew)
	# renew <tag>: the renewals so far, anchored here as the holder and
	# recorded here as the replica (row 8c, part a)
	echo "$2-from $(klog 'lease: renewal from serial')"
	echo "$2-by $(klog 'lease: renewed by serial')"
	;;
rhold)
	# rhold <ms> <tag>: the replica's next renewal held once (part b)
	echo "$2" > /sys/module/hammer2/parameters/lease_renew_hold_ms
	echo "$3-rc $?"
	;;
lapsew)
	# lapsew <tag>: the holder's lapse line, waited for up to 15 s
	n=0; until [ "$(klog 'lease: term [0-9]* lapsed')" -ge 1 ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-lapsed $(klog 'lease: term [0-9]* lapsed')"
	;;
hold)
	# hold <tag>: before the bound, a process holding CL's directory open
	# and a file of it mapped, never touched, that waits for down's go and
	# then reads the directory by getdents64 and the mapping in a child,
	# and asks for the remount read-only by mount(2): the readdir and the
	# fault refusals, which an open made after the bound never reaches;
	# with no go in its window it exits having done nothing.  A symlink
	# made beside it is down's readlink.
	rm -f /tmp/h2hold.ready /tmp/h2hold.go /tmp/h2hold.out $C/lease-link
	ln -s lease-hold $C/lease-link
	python3 - $C > /tmp/h2hold.out 2>&1 <<'PY' &
import ctypes, errno, mmap, os, sys, time
c = sys.argv[1]
d = os.open(c, os.O_RDONLY | os.O_DIRECTORY)
p = os.path.join(c, "lease-hold")
with open(p, "wb") as f:
    f.write(b"h" * 65536)
m = mmap.mmap(os.open(p, os.O_RDONLY), 65536, mmap.MAP_SHARED, mmap.PROT_READ)
open("/tmp/h2hold.ready", "w").close()
n = 0
while not os.path.exists("/tmp/h2hold.go") and n < 1500:
    time.sleep(0.1); n += 1
if not os.path.exists("/tmp/h2hold.go"):
    print("nogo"); sys.exit(0)
libc = ctypes.CDLL(None, use_errno=True)
buf = ctypes.create_string_buffer(4096)
r = libc.syscall(217, d, buf, 4096)
print("getdents", "ok" if r >= 0 else errno.errorcode.get(ctypes.get_errno(), "?"))
k = os.fork()
if k == 0:
    m[0]; os._exit(0)
st = os.waitpid(k, 0)[1]
print("mapsig", os.WTERMSIG(st) if os.WIFSIGNALED(st) else 0)
r = libc.mount(None, c.encode(), None, ctypes.c_ulong(32 | 1), None)
print("remount", "ok" if r == 0 else errno.errorcode.get(ctypes.get_errno(), "?"))
PY
	echo $! > /tmp/h2hold.pid
	n=0; until [ -f /tmp/h2hold.ready ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-ready $([ -f /tmp/h2hold.ready ] && echo 1 || echo 0)"
	;;
down)
	# down <tag>: a holder past its bound (row 8): its down line, then a
	# create, an open of CL's directory and a syncfs of CL with their
	# errors, a stat, then hold's process: its getdents64, its mapping's
	# read and its remount read-only by errno, with CL's mode after them
	n=0; until [ "$(klog 'lease term [0-9]* down: its bound passed')" -ge 1 ] || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-down $(klog 'lease term [0-9]* down: its bound passed')"
	{ : > $C/lease-$2-new; } 2> /tmp/h2dn-err; echo "$2-create-rc $?"
	echo "$2-create-err $(head -1 /tmp/h2dn-err | sed 's/.*: //')"
	ls $C > /dev/null 2> /tmp/h2dn-err; echo "$2-ls-rc $?"
	echo "$2-ls-err $(head -1 /tmp/h2dn-err | sed 's/.*: //')"
	sync -f $C 2> /tmp/h2dn-err; echo "$2-sf-rc $?"
	echo "$2-sf-err $(head -1 /tmp/h2dn-err | sed 's/.*: //')"
	stat $C > /dev/null 2>&1; echo "$2-stat-rc $?"
	readlink -v $C/lease-link > /dev/null 2> /tmp/h2dn-err; echo "$2-rl-rc $?"
	echo "$2-rl-err $(head -1 /tmp/h2dn-err | sed 's/.*: //')"
	: > /tmp/h2hold.go
	h=$(cat /tmp/h2hold.pid 2>/dev/null)
	n=0; while [ -n "$h" ] && kill -0 "$h" 2>/dev/null && [ $n -lt 100 ]; do sleep 0.1; n=$((n + 1)); done
	[ -z "$h" ] || kill "$h" 2>/dev/null
	echo "$2-getdents $(sed -n 's/^getdents //p' /tmp/h2hold.out)"
	echo "$2-mapsig $(sed -n 's/^mapsig //p' /tmp/h2hold.out)"
	echo "$2-remount $(sed -n 's/^remount //p' /tmp/h2hold.out)"
	echo "$2-mode $(awk -v c=$C '$2 == c { split($4, o, ","); print o[1] }' /proc/mounts)"
	rm -f /tmp/h2dn-err /tmp/h2hold.ready /tmp/h2hold.go /tmp/h2hold.pid
	;;
rw|rwmount)
	# rw <tag> reg: first the registration the dial step's redial makes,
	# awaited 15 s past the count it saved
	if [ "${3:-}" = reg ]; then
		g0=$(cat /tmp/h2reg0 2>/dev/null || echo 0)
		n=0; until [ "$(klog "$RQ")" -gt "$g0" ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
		echo "$2-reg $(( $(klog "$RQ") - g0 ))"
	fi
	n0=$(klog "$EL"); d0=$(klog 'detached: lease holder')
	t0=$(date +%s%N)
	if [ "$1" = rw ]; then mount -o remount,rw $C 2> /tmp/h2rw-err; else mount -t hammer2 /dev/vdb@CL $C 2> /tmp/h2rw-err; fi
	echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(head -1 /tmp/h2rw-err)"
	eline "$2" "$n0"
	echo "$2-mode $(awk -v c=$C '$2 == c { split($4, o, ","); print o[1]; f = 1 } END { if (!f) print "none" }' /proc/mounts)"
	echo "$2-detached $(( $(klog 'detached: lease holder') - d0 ))"
	;;
cro)
	# cro <tag> [remount]: CL to read-only with ROOT and the link left up,
	# by unmount and mount (section 7's route) or by a remount; then the
	# registration retry's line and the registration it makes, awaited 15 s
	g0=$(klog "$RG"); q0=$(klog "$RQ"); r0=$(klog "$RT")
	if [ "${3:-}" = remount ]; then
		mount -o remount,ro $C 2> /tmp/h2cro-err; echo "$2-rc $?"
	else
		umount $C 2> /tmp/h2cro-err; echo "$2-umount-rc $?"
		mount -t hammer2 -o ro /dev/vdb@CL $C 2>> /tmp/h2cro-err; echo "$2-rc $?"
	fi
	echo "$2-err $(head -1 /tmp/h2cro-err)"
	echo "$2-end $(kl | grep 'lease term [0-9]* \(released\|ended held\)' | tail -1 | sed 's/.*lease term/term/')"
	echo "$2-mode $(awk -v c=$C '$2 == c { split($4, o, ","); print o[1]; f = 1 } END { if (!f) print "none" }' /proc/mounts)"
	n=0; until [ "$(klog "$RQ")" -gt "$q0" ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-asks $(( $(klog "$RT") - r0 ))"
	echo "$2-reg $(( $(klog "$RG") - g0 ))"
	rm -f /tmp/h2cro-err
	;;
demoted)
	# demoted <tag> <verified count>: the demotion's line awaited 120 s,
	# then the verified pass after that line, 120 s; the refusals and
	# withdrawals, the demotion pass's rounds (its verify lines from the
	# demotion's line to its verified line), its level and its VERIFIED's
	# answer
	t=$2; v0=$3
	n=0; until [ "$(klog "$DM")" -ge 1 ] || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$t-demoted $(klog "$DM")"
	echo "$t-line $(kl | grep "$DM" | tail -1 | sed 's/.*demoted: //')"
	echo "$t-refused $(klog 'held at data term [0-9]*, no later holder answered')"
	echo "$t-refusal $(kl | grep 'no later holder answered' | tail -1 | sed 's/.*clindex [0-9]* //')"
	echo "$t-nosrc $(klog 'lease: CL is no source')"
	echo "$t-withdrawn $(klog 'demotion withdrawn')"
	n=0; until kl | awk 'index($0, "demoted: ") { a = 1 } a && /syncsnap: verified clindex/ { f = 1 } END { exit !f }' || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$t-verified $(( $(klog "$VF") - v0 ))"
	kl | awk 'index($0, "demoted: ") { a = 1; next } a && /syncsnap: (verify|level|acknowledged) clindex/ { print } a && /syncsnap: verified clindex/ { print; exit }' > /tmp/h2dm
	echo "$t-rounds $(grep -c 'syncsnap: verify clindex' /tmp/h2dm)"
	echo "$t-r1 $(grep 'syncsnap: verify clindex' /tmp/h2dm | head -1 | sed 's/.* round 1 //')"
	echo "$t-rlast $(grep 'syncsnap: verify clindex' /tmp/h2dm | tail -1 | sed 's/.* round [0-9]* //')"
	echo "$t-level $(grep 'syncsnap: level clindex' /tmp/h2dm | tail -1 | sed 's/.* error //')"
	echo "$t-ack $(grep 'syncsnap: acknowledged clindex' /tmp/h2dm | tail -1 | sed 's/.* error //')"
	echo "$t-closed $(grep -c 'syncsnap: verified clindex' /tmp/h2dm)"
	rm -f /tmp/h2dm
	;;
failat)
	# failat <tag> <phase>: fail_lease_at set and CL remounted read-write by
	# a process of its own, whose election holds at the phase for the host's
	# power cut; the phase's line awaited 150 s, a promise's wait coming
	# first in grant
	[ -w $P/fail_lease_at ] || { echo "wire: COULD-NOT-RUN: the module has no fail_lease_at; it predates row 9"; exit 2; }
	f0=$(klog "lease fail_lease_at $3: term"); n0=$(klog "$EL")
	echo "$2-debug $(cat $P/debug)"
	echo "$3" > $P/fail_lease_at; echo "$2-set $(cat $P/fail_lease_at)"
	rm -f /tmp/h2bgrw-rc /tmp/h2bgrw-err; echo "$n0" > /tmp/h2bgrw-n0
	setsid -f sh -c "mount -o remount,rw $C 2> /tmp/h2bgrw-err; echo \$? > /tmp/h2bgrw-rc" < /dev/null > /dev/null 2>&1
	n=0; until [ "$(klog "lease fail_lease_at $3: term")" -gt "$f0" ] || [ $n -ge 1500 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-lines $(( $(klog "lease fail_lease_at $3: term") - f0 ))"
	echo "$2-term $(kl | grep "lease fail_lease_at $3: term" | tail -1 | sed 's/.*: term //')"
	echo "$2-held $(klog 'lease fail_lease_at held ')"
	echo "$2-elections $(( $(klog "$EL") - n0 ))"
	;;
dbg)
	# dbg <tag>: the module's debug bits, which a power-cut guest loads
	# again (elcut_boot() reads fa-debug, so ackcut names its tag fa)
	echo "$2-debug $(cat $P/debug)"
	;;
served)
	# served <tag>: the LEASETERM requests this member served, and those it
	# refused (rate limited, so at least that many)
	echo "$2-serves $(klog 'H2 SERVE leaseterm ')"
	echo "$2-refusals $(klog 'HM2 leaseterm [0-9]* from .* answered')"
	;;
boot)
	# boot <tag> <debug>: the guest a power cut stopped, booted again as
	# setup.sh and lease.sh mount left a lease member: the stream, the
	# module with no snapshot pass and the debug bits it had, ROOT
	# read-write and CL read-only on what the cut left, the TLS dial's
	# marker; the device's setup promise and the term it names
	pkill -f 'dmesg -w' 2>/dev/null; sh /tmp/kmsg-stream.sh --stop
	setsid -f sh -c 'exec sh /tmp/kmsg-stream.sh --start > /tmp/h2wire.klog 2>&1'
	sh /tmp/kmsg-stream.sh --started /tmp/h2wire.klog
	echo "h2wire cut gap end" > /dev/kmsg
	echo "$2-serial $(cat /sys/block/vdb/serial 2>/dev/null)"
	{ echo scan > /sys/kernel/debug/kmemleak && echo scan > /sys/kernel/debug/kmemleak && echo clear > /sys/kernel/debug/kmemleak; } 2>/dev/null; echo "kmemleak-cleared"	# the boot's own objects are not the module's
	insmod /tmp/hammer2.ko sync_snapshot=0 || { echo "insmod failed"; exit 1; }
	echo "$3" > $P/debug 2>/dev/null; echo "$2-debug $(cat $P/debug)"
	mkdir -p $R $C /tmp/h2keys; touch /tmp/h2keys/peer.pub
	s0=$(klog "$SU")
	mount -t hammer2 /dev/vdb@ROOT $R; echo "$2-root-rc $?"
	mount -t hammer2 -o ro /dev/vdb@CL $C; echo "$2-cl-rc $?"
	echo "$2-setup $(( $(klog "$SU") - s0 ))"
	echo "$2-setup-term $(kl | grep "$SU" | tail -1 | sed -n 's/.*setup, term \([0-9]*\), .*/\1/p')"
	;;
askrec)
	# askrec <tag>: once the redial's registration is in (15 s past the
	# count dial saved), the peer's record by a LEASEREC this member sends
	# (lease_ask): the line's fields
	g0=$(cat /tmp/h2reg0 2>/dev/null || echo 0)
	n=0; until [ "$(klog "$RQ")" -gt "$g0" ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-reg $(( $(klog "$RQ") - g0 ))"
	a0=$(klog 'hammer2: lease ask CL rec ')
	echo "CL rec" > $P/lease_ask 2>/dev/null; echo "$2-rc $?"
	echo "$2-line $(kl | grep 'hammer2: lease ask CL rec ' | tail -n +$((a0 + 1)) | head -1 | sed 's/.*hammer2: lease ask CL rec 0 //')"
	;;
bgrw)
	# bgrw <tag>: CL remounted read-write by a process of its own, its
	# status kept; the election's hold line (lease_elect_hold_ms, set
	# before) awaited 15 s
	rm -f /tmp/h2bgrw-rc /tmp/h2bgrw-err; klog "$EL" > /tmp/h2bgrw-n0; h0=$(klog "$H")
	setsid -f sh -c "mount -o remount,rw $C 2> /tmp/h2bgrw-err; echo \$? > /tmp/h2bgrw-rc" < /dev/null > /dev/null 2>&1
	n=0; until [ "$(klog "$H")" -gt "$h0" ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-held $(( $(klog "$H") - h0 ))"
	;;
bgwait)
	# bgwait <tag>: bgrw's or failat's mount awaited 150 s: its status, the
	# election's line and CL's mode
	n=0; until [ -s /tmp/h2bgrw-rc ] || [ $n -ge 1500 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-rc $(cat /tmp/h2bgrw-rc 2>/dev/null || echo waiting)"
	echo "$2-err $(head -1 /tmp/h2bgrw-err 2>/dev/null)"
	eline "$2" "$(cat /tmp/h2bgrw-n0 2>/dev/null || echo 0)"
	echo "$2-mode $(awk -v c=$C '$2 == c { split($4, o, ","); print o[1]; f = 1 } END { if (!f) print "none" }' /proc/mounts)"
	rm -f /tmp/h2bgrw-rc /tmp/h2bgrw-err /tmp/h2bgrw-n0
	;;
ro)
	# ro <tag>: CL remounted read-only, which ends a holder's term and its
	# clock (part c's wait cell)
	mount -o remount,ro $C; echo "$2-rc $?"
	echo "$2-mode $(awk -v c=$C '$2 == c { split($4, o, ","); print o[1]; f = 1 } END { if (!f) print "none" }' /proc/mounts)"
	;;
dial)
	# dial <tag>: a redial by the row on ROOT, the registration count
	# saved for rw's reg
	redial "$2"
	;;
promised)
	# promised <tag>: until the promise of this device's last setup has run
	# out, so that an election meets the peer's own promise and burns no term
	set -- "$2" $(kl | grep "$SU" | tail -1 | sed -n 's/^\[ *\([0-9]*\)\..* W \([0-9]*\) ms.*/\1 \2/p')
	[ $# = 3 ] || { echo "$1-left none"; exit 0; }
	w=$(( $2 + $3 / 1000 + 2 - $(cut -d. -f1 /proc/uptime) ))
	echo "$1-left $w"; [ $w -le 0 ] || sleep $w
	;;
reopen)
	# reopen <tag>: this member's device closed and opened again, ROOT
	# read-write first so the device is, then CL read-only, and the dial;
	# the device's setup anchors its promise (part c, P1)
	umount $C; echo "$2-cl-umount-rc $?"
	umount $R; echo "$2-root-umount-rc $?"
	s0=$(klog "$SU")
	mount -t hammer2 /dev/vdb@ROOT $R; echo "$2-root-mount-rc $?"
	mount -t hammer2 -o ro /dev/vdb@CL $C; echo "$2-cl-mount-rc $?"
	echo "$2-setup $(( $(klog "$SU") - s0 ))"
	echo "$2-setup-term $(kl | grep "$SU" | tail -1 | sed -n 's/.*setup, term \([0-9]*\), .*/\1/p')"
	redial "$2"
	;;
wtimes)
	# wtimes <tag>: on the voter, its newest renewal, setup and refused
	# gather against its newest served LEASETERM, on its own clock, in ms;
	# a serve's start is its line's stamp less its ms field. The newest
	# renewal is the newest before
	# the last serve: a KASAN run read the next term's renewal, 0.8 s after
	# its grant and before this read, as the voter's newest
	kl > /tmp/h2wt
	awk -v t="$2" '
	function ts(s) { sub(/^\[ */, "", s); sub(/\].*/, "", s); return s * 1000 }
	/lease: renewed by serial/ { nr++; rt[nr] = ts($0) }
	/lease: promise from the device.s setup/ { set = ts($0) }
	/hammer2: lease gather by .*, promised by / { ref = ts($0); nref++
		why = $0; sub(/.* promised by /, "", why)
		left = $0; sub(/.* term granted for /, "", left); sub(/ ms more.*$/, "", left) }
	/HM2 leaseterm [0-9]* from .* answered 7,/ { a7++ }
	/H2 SERVE leaseterm / { ms = $0; sub(/.* ms=/, "", ms); srv = ts($0) - ms; ns++; sv[ns] = srv }
	END {
		for (i = 1; i <= nr; i++) if (!ns || rt[i] < sv[ns]) ren = rt[i]
		if (ref > ren) first = ref
		printf "%s-refused %d\n%s-why %s\n%s-left %d\n%s-answered7 %d\n", t, nref, t, why == "" ? "none" : why, t, left, t, a7
		printf "%s-request-renewal %d\n", t, ren && first ? first - ren : -1
		printf "%s-grant-renewal %d\n", t, ren && srv ? srv - ren : -1
		printf "%s-grant-setup %d\n", t, set && srv ? srv - set : -1
		printf "%s-grant-end %s\n", t, ref && srv ? sprintf("%d", srv - (ref + left)) : "none"
	}' /tmp/h2wt
	;;
umount)
	umount $C; echo "$2-rc $?"
	;;
bglive)	# bglive <tag>: for 15 s, files of the root appended to and synced one after another
	rm -f /tmp/h2bg-$2
	setsid sh -c "n=0; e=\$((\$(date +%s) + 15)); while [ \$(date +%s) -lt \$e ]; do dd if=/dev/zero of=$C/live-\$((n % 8)) bs=4k count=1 oflag=append conv=notrunc,fsync 2> /dev/null || break; n=\$((n + 1)); done; echo \$n > /tmp/h2bg-$2" < /dev/null > /dev/null 2>&1 &
	echo "$2-started 1";;
pending) # pending <tag>: a name on the media taken from a directory and nothing
	# synced, which leaves the directory changed in memory alone
	mkdir -p $C/live-d && : > $C/live-d/gone && : > $C/live-d/stays && sync -f $C && rm $C/live-d/gone; echo "$2-rc $?";;
churn)	# churn <tag> <s>: a file inside its inode written over and written back
	# with no flush, again and again, so its block changes in place
	head -c 200 /dev/urandom > $C/live-s && ln -f $C/live-s $C/live-t && sync -f $C; rm -f /tmp/h2bg-$2
	setsid sh -c "n=0; e=\$((\$(date +%s) + $3)); while [ \$(date +%s) -lt \$e ]; do dd if=/dev/urandom of=$C/live-s bs=200 count=1 conv=notrunc oflag=nocache 2> /dev/null || break; n=\$((n + 1)); done; echo \$n > /tmp/h2bg-$2" < /dev/null > /dev/null 2>&1 &
	echo "$2-started 1";;
crowd)	# crowd <tag> <s>: for <s> seconds two readers of that file's page beside
	# two lookups of its other name, all cold: one name's lookups wait for
	# each other and so do one page's reads.  rload_hold_ms keeps each block
	# 200 ms, a lookup starts 100 ms after its drop and a reader holds the name, so two versions meet
	: > /tmp/h2crowd.err; rm -f /tmp/h2crowd.n; e=$(($(date +%s) + $3)); b0=$(klog 'testcheck: failed')
	for i in 1 2 3 4; do
		(n=0; [ $((i % 2)) = 0 ] || exec 3< $C/live-s; while [ $(date +%s) -lt $e ]; do
			if [ $((i % 2)) = 1 ]; then cat $C/live-s; else echo 3 > /proc/sys/vm/drop_caches; sleep 0.1; stat $C/live-t; fi > /dev/null 2>> /tmp/h2crowd.err; n=$((n + 1))
		done; echo $n >> /tmp/h2crowd.n) &
	done
	wait; echo "$2-reads $(awk '{ s += $1 } END { print s + 0 }' /tmp/h2crowd.n)"; echo "$2-errors $(grep -c . /tmp/h2crowd.err)"
	echo "$2-err $(sed 's/.*: //' /tmp/h2crowd.err | sort | uniq -c | tr -s ' \n' ' ')"; echo "$2-badcheck $(( $(klog 'testcheck: failed') - b0 ))";;
asked)	# asked <tag>: the operations sent to the holder so far, and the blocks asked for again
	echo "$2-remote $(klog 'H2 REMOTE ')"; echo "$2-refetches $(klog 'H2 REFETCH')"
	;;
live)	# live <tag> <s> [<dir>]: for <s> seconds, the root and those files, or <dir>, read cold through the holder
	n=0; : > /tmp/h2live.err; e=$(($(date +%s) + $3))
	while [ $(date +%s) -lt $e ]; do
		echo 3 > /proc/sys/vm/drop_caches
		if [ -n "${4:-}" ]; then ls -l $C/$4 > /tmp/h2live.ls 2>> /tmp/h2live.err
		else stat $C > /dev/null 2>> /tmp/h2live.err; cat $C/live-[0-9] > /dev/null 2>> /tmp/h2live.err; fi
		n=$((n + 1))
	done
	echo "$2-rounds $n"; echo "$2-errors $(grep -c . /tmp/h2live.err)"
	echo "$2-err $(sed 's/.*: //' /tmp/h2live.err | sort | uniq -c | tr -s ' \n' ' ')"
	echo "$2-badcheck $(klog 'testcheck: failed')"; [ -z "${4:-}" ] || echo "$2-names $(sed -n 's/.* //p' /tmp/h2live.ls | grep -c .)";;
bgend)	# bgend <tag>: how many writes bglive made
	n=0; until [ -s /tmp/h2bg-$2 ] || [ $n -ge 150 ]; do sleep 0.2; n=$((n + 1)); done; echo "$2-writes $(cat /tmp/h2bg-$2 2>/dev/null)";;
pin)	# pin <tag> <name>: a process of this guest keeps the file open
	sleep 900 < $C/lease-$3 > /dev/null 2>&1 & echo $! > /tmp/h2pin; echo "$2-pinned $?";;
unpin)	# unpin <tag>: the file read through that process's descriptor, which then closes
	p=$(cat /tmp/h2pin); cat /proc/$p/fd/0 > /tmp/h2pin.out 2> /tmp/h2pin.err; echo "$2-rc $?"
	echo "$2-err $(sed 's/.*: //' /tmp/h2pin.err | head -1)"; echo "$2-sum $(sha256sum < /tmp/h2pin.out | cut -c1-16)"; kill $p; echo "$2-kill $?";;
reach)	# reach <tag>: CL's mount as an operator's tools find it
	mountpoint -q $C; echo "$2-mp $?"; df $C > /dev/null 2>&1; echo "$2-df $?";;
lsbg)	# lsbg <tag>: CL's root listed over and over by two readers until lsend
	: > /tmp/h2ls.err; rm -f /tmp/h2ls.n; : > /tmp/h2ls.go
	for i in 1 2; do setsid sh -c "n=0; while [ -e /tmp/h2ls.go ] && [ \$n -lt 100000 ]; do ls -f $C > /dev/null 2>> /tmp/h2ls.err; n=\$((n + 1)); done; echo \$n >> /tmp/h2ls.n" < /dev/null > /dev/null 2>&1 & done
	sleep 1; echo "$2-started 1";;
lsend)	# lsend <tag>: their rounds and what they were refused
	sleep 1; rm -f /tmp/h2ls.go; n=0; until [ "$(grep -c . /tmp/h2ls.n 2>/dev/null)" = 2 ] || [ $n -ge 150 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-rounds $(awk '{ s += $1 } END { print s + 0 }' /tmp/h2ls.n)"; echo "$2-errors $(grep -c . /tmp/h2ls.err)"
	echo "$2-err $(sed 's/.*: //' /tmp/h2ls.err | sort | uniq -c | tr -s ' \n' ' ')"
	echo "$2-reread $(klog 'root read again hold ended')";;
inums)	# inums <tag>: the numbers and 512-byte blocks of CL's files and directories
	echo "$2-list $(find $C -mindepth 1 -printf '%i:%b ' 2>/dev/null)";;
share)
	# share <tag> <step>: the shared cell's files; every step ends in one
	# line of what this member reads, name=size/sum a file or name=- for none
	l=$C/lease-
	case $3 in
	make)	for f in app cut mid; do head -c 1048576 /dev/urandom > ${l}$f; done
		for f in ren del keep; do head -c 65536 /dev/urandom > ${l}$f; done
		sync -f $C; echo "$2-rc $?";;
	hold)	setsid python3 -c '
import hashlib, mmap, os, signal, sys
fd = {n: os.open(sys.argv[1] + n, os.O_RDONLY) for n in ("app", "del")}
for n in fd: os.pread(fd[n], 1 << 22, 0)
m = os.open(sys.argv[1] + "mid", os.O_RDONLY)
k = os.open(sys.argv[1] + "keep", os.O_RDONLY); k = mmap.mmap(k, 0, prot=mmap.PROT_READ); m = mmap.mmap(m, 0, prot=mmap.PROT_READ)
bytes(m); bytes(k)
def say(sig, frame):
    w = []
    for n in sorted(fd) if sig == signal.SIGUSR1 else ():	# USR2: the mapping alone
        try:
            z = os.fstat(fd[n]).st_size
            w.append("%s=%d/%s" % (n, z, hashlib.sha256(os.pread(fd[n], 1 << 22, 0)).hexdigest()[:8]))
        except OSError as e:
            w.append("%s=%s" % (n, os.strerror(e.errno).replace(" ", "_")))
    w.append("mid=%d/%s" % (len(m), hashlib.sha256(bytes(m)).hexdigest()[:8]))
    with open("/tmp/h2sh.tmp", "w") as f: f.write(" ".join(w))
    os.rename("/tmp/h2sh.tmp", "/tmp/h2sh.said")
signal.signal(signal.SIGUSR1, say); signal.signal(signal.SIGUSR2, say)
open("/tmp/h2sh.pid", "w").write(str(os.getpid()))
while True: signal.pause()' $l < /dev/null > /dev/null 2>&1 &
		n=0; until [ -s /tmp/h2sh.pid ] || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done;;
	said|load) rm -f /tmp/h2sh.said; kill -$([ $3 = load ] && echo USR2 || echo USR1) "$(cat /tmp/h2sh.pid)"
		n=0; until [ -e /tmp/h2sh.said ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
		echo "$2-said $(cat /tmp/h2sh.said)"; echo "$2-walks $(kl | sed -n 's/.*syncsnap: \([0-9]*\) mapped files read again, error \([0-9]*\)$/\1:\2/p' | tr '\n' ' ')"; exit 0;;
	drop)	kill "$(cat /tmp/h2sh.pid)"; echo "$2-rc $?"; rm -f /tmp/h2sh.pid; exit 0;;
	change)	e=0
		head -c 1048576 /dev/urandom >> ${l}app || e=1; truncate -s 4096 ${l}cut || e=1
		dd if=/dev/urandom of=${l}mid bs=64k count=1 seek=3 conv=notrunc 2> /dev/null || e=1
		mv ${l}ren ${l}ner || e=1; rm ${l}del ${l}early || e=1; head -c 4096 /dev/urandom > ${l}early || e=1; head -c 65536 /dev/urandom > ${l}new || e=1
		chmod 711 $C || e=1
		sync -f $C || e=1; echo "$2-rc $e";;
	append)	head -c 65536 /dev/urandom > /tmp/h2sh.add; cat /tmp/h2sh.add >> ${l}app; e=$?; cp /tmp/h2sh.add ${l}add || e=1
		sync -f $C || e=1; echo "$2-rc $e"
		echo "$2-head $(head -c 2097152 ${l}app | sha256sum | cut -c1-8)"; echo "$2-tail $(tail -c 65536 ${l}app | sha256sum | cut -c1-8) $(sha256sum < /tmp/h2sh.add | cut -c1-8)";;
	esac
	w=" root=$(stat -c %a $C)"; for f in app cut mid ren del keep ner new add early; do
		if [ -e ${l}$f ]; then w="$w $f=$(stat -c %s ${l}$f)/$(sha256sum < ${l}$f 2>/dev/null | cut -c1-8)"; else w="$w $f=-"; fi
	done
	echo "$2-look$w"; echo "$2-names $(ls $C | sed -n 's/^lease-//p' | sort | tr '\n' ' ')"
	;;
fh)	# fh <tag> [save]: file handles kept of CL's files, or each opened again
	if [ "${3:-}" = save ]; then /tmp/h2fh -s /tmp/h2fh.kept $C/lease-*; echo "$2-rc $?"
	elif [ "${3:-}" = lost ]; then	# with no link: what the decoder itself answers, which open_by_handle_at makes ESTALE and nfsd does not
		t=/sys/kernel/tracing; mountpoint -q $t || mount -t tracefs nodev $t; echo 'r:h2fh hammer2:hammer2_fh_to_dentry ret=$retval:s64' > $t/kprobe_events; echo "$2-probe $?"
		echo 1 > $t/events/kprobes/h2fh/enable; /tmp/h2fh -o $C /tmp/h2fh.kept > /dev/null; echo "$2-run $?"; echo 0 > $t/events/kprobes/h2fh/enable
		echo "$2-calls $(grep -c 'h2fh: ' $t/trace)"; echo "$2-again $(grep -c 'ret=-110$' $t/trace)"; echo "$2-stale $(grep -c 'ret=-116$' $t/trace)"; echo > $t/kprobe_events
	else /tmp/h2fh -o $C /tmp/h2fh.kept | sed "s/^fh-/$2-/"; fi;;
small)	# small <tag> [<file>]: 200 bytes written, or another's read back
	[ -n "${3:-}" ] || { head -c 200 /dev/urandom > $C/lease-$2 && sync $C/lease-$2; echo "$2-rc $?"; }
	f=$C/lease-${3:-$2}; echo "$2-stat $(stat -c '%i %s %b' "$f" 2>&1)"
	echo "$2-sum $(sha256sum < "$f" | cut -c1-16)";;
over)	# over <tag> <file>: read cold, so it is in memory at its tid on the
	# media, then 64 KiB of it written in place and fsynced
	sync -f $C; echo 3 > /proc/sys/vm/drop_caches; echo "$2-was $(sha256sum < $C/lease-$3 | cut -c1-16)"
	dd if=/dev/urandom of=$C/lease-$3 bs=64k count=1 seek=3 conv=notrunc,fsync 2> /tmp/h2wr-err; echo "$2-rc $?"
	echo "$2-now $(sha256sum < $C/lease-$3 | cut -c1-16)"
	echo "$2-set $(klog 'set to 0000000000000003 by write_tid_next')";;
grow)	# grow <tag> <file>: 1 MiB appended
	dd if=/dev/urandom of=$C/lease-$3 bs=64k count=16 oflag=append conv=notrunc,fsync 2> /tmp/h2wr-err; echo "$2-rc $?"
	echo "$2-stat $(stat -c '%i %s' $C/lease-$3 2>&1)";;
write)
	t0=$(date +%s%N)
	dd if=/dev/urandom of=$C/lease-$2 bs=64k count=16 conv=fsync 2> /tmp/h2wr-err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(grep '^dd:' /tmp/h2wr-err | head -1 | sed 's/.*: //')"
	echo "$2-sum $(sha256sum < $C/lease-$2 | cut -c1-16)"; echo "$2-ino $(stat -c %i $C/lease-$2)"
	# this member's own device: the commit is done before any wait (row 7)
	echo "$2-own $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c "filename \"lease-$2\"")"
	;;
bgw)
	# bgw <tag> <name>: T1 of the ackidle cell, a file written and fsynced
	# in the background, its status and time left in /tmp/h2bg-<tag>
	echo "h2probe: ackidle $2 begin" > /dev/kmsg
	rm -f /tmp/h2bg-$2 /tmp/h2bg-$2.err
	setsid sh -c "t0=\$(date +%s%N); dd if=/dev/urandom of=$C/lease-$3 bs=64k count=16 conv=fsync 2> /tmp/h2bg-$2.err; r=\$?; echo \"\$r \$(( (\$(date +%s%N) - t0) / 1000000 ))\" > /tmp/h2bg-$2" < /dev/null > /dev/null 2>&1 &
	echo "$2-started 1"
	;;
bgacks)
	# bgacks <tag> <count>: files <tag>-<i> of 4 KiB in one directory, an
	# fsync each, one after another by a process of its own until three in a
	# row have failed or 240 s have passed; <count> answered 0 awaited 120 s
	mkdir -p $C/lease-$2; rm -f /tmp/h2ba-$2 /tmp/h2ba-$2.end
	cat > /tmp/h2ba.sh <<'BA'
i=0; bad=0; end=$(($(date +%s) + 240))
while [ $bad -lt 3 ] && [ "$(date +%s)" -lt $end ]; do
	t0=$(date +%s%N)
	dd if=/dev/urandom of="$2/lease-$1/$1-$i" bs=4096 count=1 conv=fsync 2> /tmp/h2ba-err; r=$?
	echo "$i $r $((($(date +%s%N) - t0) / 1000000)) $(grep '^dd:' /tmp/h2ba-err | head -1 | sed 's/.*: //')" >> /tmp/h2ba-$1
	if [ $r = 0 ]; then bad=0; else bad=$((bad + 1)); fi
	i=$((i + 1))
done
: > /tmp/h2ba-$1.end
BA
	setsid -f sh /tmp/h2ba.sh "$2" $C < /dev/null > /dev/null 2>&1
	n=0; until [ "$(awk '$2 == 0 { c++ } END { print c + 0 }' /tmp/h2ba-$2 2>/dev/null)" -ge "$3" ] || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-atstart $(awk '$2 == 0 { c++ } END { print c + 0 }' /tmp/h2ba-$2)"
	;;
bgacksend)
	# bgacksend <tag> <writer>: that writer's end awaited 250 s: the files
	# answered 0, those before the first failure and after it, the first
	# failure's time and error, and the failures
	n=0; until [ -e /tmp/h2ba-$3.end ] || [ $n -ge 500 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-ended $([ -e /tmp/h2ba-$3.end ] && echo 1 || echo 0)"
	awk -v t="$2" '$2 == 0 { ok++; if (f) late++; else lead++; next }
	    { if (!f) { f = 1; ms = $3; e = $0; sub(/^[0-9]+ [0-9]+ [0-9]+ /, "", e) } bad++ }
	    END { printf "%s-ok %d\n%s-lead %d\n%s-late %d\n%s-bad %d\n%s-firstms %d\n%s-firsterr %s\n", t, ok, t, lead, t, late, t, bad, t, ms, t, e }' /tmp/h2ba-$3
	rm -f /tmp/h2ba.sh /tmp/h2ba-err
	;;
stalew)
	# stalew <tag> <name>: a process that holds the file open and, ten times
	# a second and with no fsync, writes a count at its start and makes it
	# one byte longer, until a call fails; then it keeps the file open until
	# stalem's stop
	rm -f /tmp/h2sw.out /tmp/h2sw.ready /tmp/h2sw.stop
	setsid -f python3 - $C/lease-$3 > /tmp/h2sw.log 2>&1 <<'PY'
import errno, os, sys, time
d = os.open(sys.argv[1], os.O_RDWR)
size = os.fstat(d).st_size
n = 0
open("/tmp/h2sw.ready", "w").close()
end = time.monotonic() + 240
err = 0
while time.monotonic() < end:
    try:
        os.pwrite(d, b"%016d" % n, 0)
        os.ftruncate(d, size + n + 1)
    except OSError as e:
        err = e.errno
        break
    n += 1
    time.sleep(0.1)
with open("/tmp/h2sw.tmp", "w") as f:
    f.write("%d %d %s\n" % (n, size + n, errno.errorcode.get(err, "none")))
os.rename("/tmp/h2sw.tmp", "/tmp/h2sw.out")
while not os.path.exists("/tmp/h2sw.stop") and time.monotonic() < end + 60:
    time.sleep(0.1)
os.close(d)
os.rename("/tmp/h2sw.ready", "/tmp/h2sw.closed")
PY
	n=0; until [ -e /tmp/h2sw.ready ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-ready $([ -e /tmp/h2sw.ready ] && echo 1 || echo 0)"
	;;
stalem)
	# stalem <tag> <name>: once L's bound has failed stalew's process, the
	# size it last gave the file, the size this device names at once, and
	# whether the device comes to name the last one within 60 s, with the
	# term down; then the process is stopped and the file closed
	# CL's own section alone: a snapshot of it carries the same numbers
	cat > /tmp/h2sz.awk <<'SZ'
$1 == "filename" && $2 == "\"CL\"" && !on && !past { on = 1; next }
on && $1 == "}" && index($0, "\"CL\"") { on = 0; past = 1 }
!on { next }
$1 ~ /^inode\.[0-9]/ { k = "i"; next }
$1 ~ /^dirent\.[0-9]/ { k = "d"; next }
k == "i" && $1 == "inum" { m = $2 }
k == "i" && $1 == "size" { z[m] = $2 }
k == "d" && $1 == "filename" { hit = ($2 == f) }
k == "d" && $1 == "inum" && hit { w = $2 }
END { print z[w] }
SZ
	sz() { hammer2 -v show /dev/vdb 2>/dev/null | awk -v f="\"lease-$1\"" -f /tmp/h2sz.awk; }
	n=0; until [ -e /tmp/h2sw.out ] || [ $n -ge 300 ]; do sleep 0.1; n=$((n + 1)); done
	read w l e < /tmp/h2sw.out; b=$(sz "$3")
	echo "$2-writes $w"; echo "$2-size $l"; echo "$2-err $e"; echo "$2-before $b"
	n=0; a=$b; until [ "$a" = "$l" ] || [ $n -ge 60 ]; do sleep 1; a=$(sz "$3"); n=$((n + 1)); done
	echo "$2-after $a"; echo "$2-wait $n"
	echo "$2-down $(klog 'lease term [0-9]* down: its bound passed')"
	: > /tmp/h2sw.stop; n=0; until [ -e /tmp/h2sw.closed ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-closed $([ -e /tmp/h2sw.closed ] && echo 1 || echo 0)"; rm -f /tmp/h2sw.closed /tmp/h2sw.stop /tmp/h2sw.out /tmp/h2sz.awk
	;;
inflight)
	# inflight <tag> <t1> <name> <name2>: bgw's file named by this device,
	# awaited 20 s, <name2> written with no fsync, and whether bgw's fsync
	# has returned after both
	n=0; until [ "$(hammer2 -v show /dev/vdb 2>/dev/null | grep -c "filename \"lease-$4\"")" -ge 1 ] || [ $n -ge 40 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-own $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c "filename \"lease-$4\"")"
	dd if=/dev/urandom of=$C/lease-$5 bs=64k count=4 2> /dev/null; echo "$2-wr-rc $?"
	echo "$2-returned $([ -s /tmp/h2bg-$3 ] && echo 1 || echo 0)"
	;;
rattr)
	# rattr <tag> <mode>|-: the mode of CL's root changed, nothing below it
	# (- changes nothing), then syncfs(2): its status, time, error, and the
	# waits that called the tree held already
	i0=$(klog 'lease: fsync ticket [0-9]* idle')
	[ "$3" = - ] || { chmod "$3" $C; echo "$2-chmod-rc $?"; }
	t0=$(date +%s%N); sync -f $C 2> /tmp/h2ra-err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(head -1 /tmp/h2ra-err | sed 's/.*: //')"; rm -f /tmp/h2ra-err
	echo "$2-idle $(( $(klog 'lease: fsync ticket [0-9]* idle') - i0 ))"
	;;
credits)
	# credits <tag>: the credits L has counted and the newest one's ticket
	echo "$2-n $(klog 'lease: verified from .* ticket [0-9]* acked [0-9]*$')"
	echo "$2-ticket $(kl | sed -n 's/.*lease: verified from .* ticket \([0-9]*\) acked [0-9]*$/\1/p' | tail -1)"
	;;
rmode)
	# rmode <tag>: the mode of CL's root as this member's own device has it
	echo "$2-mode $(hammer2 -v show /dev/vdb 2>/dev/null | awk '/filename "CL"$/ { f = 1 } f && $1 == "mode" { print $2; exit }')"
	;;
bgdone)
	# bgdone <tag> <t1>: bgw's fsync awaited 90 s: its status, time, error
	n=0; until [ -s /tmp/h2bg-$3 ] || [ $n -ge 180 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-rc $(cut -d' ' -f1 /tmp/h2bg-$3 2>/dev/null || echo none)"
	echo "$2-ms $(cut -d' ' -f2 /tmp/h2bg-$3 2>/dev/null || echo none)"
	echo "$2-err $(head -1 /tmp/h2bg-$3.err 2>/dev/null | sed 's/.*: //')"
	;;
decrypt)
	# decrypt <tag>: the records this guest's kernel TLS failed to decrypt
	echo "$2-dec $(awk '$1 == "TlsDecryptError" { print $2; f = 1 } END { if (!f) print "unread" }' /proc/net/tls_stat 2>/dev/null)"
	;;
relinked)
	# relinked <tag>: in klog order from the round hold on: the hang-up's
	# detach inside the hold, the held pass's end, then the passes begun and
	# the targets taken after it (a standing one prints no line) and verified
	kl | awk '/hammer2: sync round held/ { a = 1; next }
	    !a { next }
	    /remote element CL at clindex 1 detached/ && !e { d++ }
	    /hammer2: sync round hold ended/ { e = 1 }
	    /syncsnap: (unverified|detached) clindex/ { x++ }
	    /syncsnap: verified clindex/ { if (!x) early++; else if (k) v++ }
	    x && /syncsnap: begin clindex/ { k++ }
	    x && k == 1 && /syncsnap: target CL.h2sync-tgt taken/ { t++ }
	    END { print d + 0, x + 0, early + 0, k + 0, t + 0, v + 0 }' > /tmp/h2rl
	read d x early k t v < /tmp/h2rl; rm -f /tmp/h2rl
	echo "$2-inhold $d"; echo "$2-ended $x"; echo "$2-early $early"
	echo "$2-begun $k"; echo "$2-taken $t"; echo "$2-verified $v"
	;;
t2)
	# t2 <tag> <name>: T2, an fsync of that unchanged file in the background,
	# awaited until it sleeps in the acknowledgment wait (its wchan), and
	# whether an idle line printed for it before then; status and time are
	# left in /tmp/h2bg-<tag>
	echo "h2probe: ackidle $2 begin" > /dev/kmsg
	rm -f /tmp/h2bg-$2 /tmp/h2bg-$2.err /tmp/h2bg-$2.pid
	setsid sh -c "t0=\$(date +%s%N); sync $C/lease-$3 2> /tmp/h2bg-$2.err & echo \$! > /tmp/h2bg-$2.pid; wait \$!; r=\$?; echo \"\$r \$(( (\$(date +%s%N) - t0) / 1000000 ))\" > /tmp/h2bg-$2" < /dev/null > /dev/null 2>&1 &
	n=0; until { [ -s /tmp/h2bg-$2.pid ] && grep -q lease_ack_wait /proc/$(cat /tmp/h2bg-$2.pid)/wchan 2>/dev/null; } || [ -s /tmp/h2bg-$2 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-wchan $(cat /proc/$(cat /tmp/h2bg-$2.pid 2>/dev/null || echo 0)/wchan 2>/dev/null || echo gone)"
	echo "$2-idle-early $(kl | sed -n "/h2probe: ackidle $2 begin/,\$p" | grep -c 'lease: fsync ticket [0-9]* idle')"
	;;
twait)
	# twait <tag> <t1> <t2>: both background fsyncs awaited 60 s, each one's
	# status, time and error, and since T2's mark the tickets of the acked,
	# idle and timed-out lines and of each credit
	n=0; until { [ -s /tmp/h2bg-$3 ] && [ -s /tmp/h2bg-$4 ]; } || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
	for t in $3 $4; do
		echo "$2-$t-rc $(cut -d' ' -f1 /tmp/h2bg-$t 2>/dev/null || echo none)"
		echo "$2-$t-ms $(cut -d' ' -f2 /tmp/h2bg-$t 2>/dev/null || echo none)"
		echo "$2-$t-err $(head -1 /tmp/h2bg-$t.err 2>/dev/null | sed 's/.*: //')"
	done
	kl | sed -n "/h2probe: ackidle $4 begin/,\$p" > /tmp/h2ai
	echo "$2-acked $(sed -n 's/.*lease: fsync ticket \([0-9]*\) acked$/\1/p' /tmp/h2ai | tr '\n' ' ')"
	echo "$2-idle $(sed -n 's/.*lease: fsync ticket \([0-9]*\) idle$/\1/p' /tmp/h2ai | tr '\n' ' ')"
	echo "$2-tout $(sed -n 's/.*lease fsync ticket \([0-9]*\) not acknowledged in .*/\1/p' /tmp/h2ai | tr '\n' ' ')"
	echo "$2-credits $(sed -n 's/.*lease: verified from .* ticket \([0-9]*\) acked [0-9]*$/\1/p' /tmp/h2ai | tr '\n' ' ')"
	rm -f /tmp/h2ai
	;;
heldend)
	# heldend <tag>: how many level holds have ended, read on H while T2 waits
	echo "$2-ended $(klog 'hammer2: sync level hold ended')"
	;;
clean)
	# clean <tag> <name>: an fsync of an unchanged file, its status, error
	# and time; idleoff: the debug build's idle compare skipped and no hint
	# sent, since a hinted replica runs a pass and answers it (control)
	if [ "${4:-}" = idleoff ]; then echo 1 > $P/lease_ack_idle_off && echo 1 > $P/lease_hint_off || exit 2; fi
	t0=$(date +%s%N)
	sync "$C/lease-$3" 2> /tmp/h2cl-err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(head -1 /tmp/h2cl-err | sed 's/.*: //')"
	;;
sfsync)
	# sfsync <tag> [race]: a file written with no fsync, then syncfs(2) of
	# CL: its status, time and error; with race, four writers each fsync a
	# file of their own in the background meanwhile, and their failures
	ps=
	if [ "${3:-}" = race ]; then
		for i in 1 2 3 4; do dd if=/dev/urandom of=$C/lease-$2-w$i bs=64k count=8 conv=fsync 2> /dev/null & ps="$ps $!"; done
	fi
	dd if=/dev/urandom of=$C/lease-$2 bs=64k count=8 2> /dev/null
	t0=$(date +%s%N); sync -f $C 2> /tmp/h2sf-err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(head -1 /tmp/h2sf-err | sed 's/.*: //')"
	w=0; for q in $ps; do wait $q || w=$((w + 1)); done; echo "$2-wfail $w"
	;;
onmedia)
	# onmedia <tag> <name>: whether this member's own device names the file
	echo "$2-media $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c "filename \"lease-$3\"")"
	;;
sffrz)
	# sffrz <tag>: syncfs(2) of CL while CL is frozen
	fsfreeze -f $C; echo "$2-frz $?"
	t0=$(date +%s%N); sync -f $C 2> /tmp/h2sf-err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	fsfreeze -u $C; echo "$2-thaw $?"
	;;
sfumt)
	# sfumt <tag>: a file written with no fsync, CL unmounted, timed, then
	# mounted read-only again
	dd if=/dev/urandom of=$C/lease-$2 bs=64k count=8 2> /dev/null
	t0=$(date +%s%N); umount $C; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	mount -t hammer2 -o ro /dev/vdb@CL $C; echo "$2-mount $?"
	;;
ended)
	# ended <tag> <name>: an fsync of that file through a read-only
	# descriptor, waiting for a credit no replica can send, and the
	# remount to read-only that ends the term under it: its status,
	# error and time, and the remount's status
	# remount once the fsync sleeps in the wait, read from its wchan: a
	# remount first would make the fsync a read-only mount's, 0 at once
	t0=$(date +%s%N)
	sync "$C/lease-$3" 2> /tmp/h2end-err & sp=$!
	n=0; until grep -q lease_ack_wait /proc/$sp/wchan 2>/dev/null || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-wchan $(cat /proc/$sp/wchan 2>/dev/null || echo gone)"
	mount -o remount,ro $C; echo "$2-remount-rc $?"
	wait $sp; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(head -1 /tmp/h2end-err | sed 's/.*: //')"
	;;
precut)
	# precut <tag>: this guest's stream ended and its reports counted, by
	# down.sh's own list, before a harness takes its power
	v=$(sh /tmp/kmsg-stream.sh --end $K); echo "$2-log ${v#stream }"
	echo "$2-warnings $(kl | grep -v 'MAX_LOCKDEP_ENTRIES too low' | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops|circular locking|possible recursive|enqueued on deprecated workqueue')"
	;;
ackoff)
	# the cells whose subject is not the acknowledgment: no wait (debug)
	[ -w $P/lease_ack_off ] && [ -w $P/lease_ack_idle_off ] || { echo "wire: COULD-NOT-RUN: the module has no lease_ack_off or lease_ack_idle_off; it is not a HAMMER2_LOCKDEBUG build with row 7's wait"; exit 2; }
	echo 1 > $P/lease_ack_off; echo "lease-ack-off $(cat $P/lease_ack_off)"
	;;
hintoff)
	# copy's control: the holder's fsync sends no hint (debug)
	[ -w $P/lease_hint_off ] || { echo "wire: COULD-NOT-RUN: the module has no lease_hint_off; it predates the hint"; exit 2; }
	echo 1 > $P/lease_hint_off; echo "lease-hint-off $(cat $P/lease_hint_off)"
	;;
iocsnap)
	# iocsnap <tag>: a snapshot ioctl on ROOT, nothing frozen; its rc,
	# whether the snapshot is listed after it, and how long it took
	t0=$(date +%s%N); hammer2 snapshot $R "$2-snap" > /tmp/h2si-ioc 2>&1; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(head -1 /tmp/h2si-ioc | sed 's/.*: //')"; rm -f /tmp/h2si-ioc
	echo "$2-listed $(hammer2 -s $R pfs-list 2>/dev/null | grep -c "$2-snap")"
	;;
frozen)
	# frozen <tag>: a file written without fsync, so the replica's next
	# poll finds the root changed, then CL and ROOT frozen, every mount of
	# this device; the device hashed through its page cache, which the
	# module's writes reach first, before and after 15 s (three of the
	# replica's polls), then ROOT thawed; a snapshot ioctl on ROOT with
	# CL still frozen on the same device, given 5 s before CL is thawed;
	# the module's refusals for a frozen device counted over the step.
	# frozen <tag> nowrite on a replica, whose file the holder wrote.
	f0=$(klog 'a device of the PFS is frozen')
	if [ "${3:-}" != nowrite ]; then
		dd if=/dev/urandom of=$C/lease-$2 bs=64k count=4 2> /dev/null; echo "$2-wr-rc $?"
	else
		echo "$2-wr-rc 0"
	fi
	fsfreeze -f $C; echo "$2-frz-cl $?"
	fsfreeze -f $R; echo "$2-frz-root $?"
	echo "$2-h0 $(sha256sum < /dev/vdb | cut -c1-16)"
	sleep 15
	echo "$2-h1 $(sha256sum < /dev/vdb | cut -c1-16)"
	fsfreeze -u $R; echo "$2-thaw-root $?"
	hammer2 snapshot $R "fz-$2" > /tmp/h2fz-ioc 2>&1 & ip=$!
	n=0; while kill -0 $ip 2> /dev/null && [ $n -lt 50 ]; do sleep 0.1; n=$((n + 1)); done
	if kill -0 $ip 2> /dev/null; then echo "$2-ioc-done 0"; else echo "$2-ioc-done 1"; fi
	# the passes begun here while CL still freezes the device; one begun
	# after the thaw below is not the window's
	echo "$2-begw $(klog 'syncsnap: begin clindex')"
	fsfreeze -u $C; echo "$2-thaw-cl $?"
	wait $ip; echo "$2-ioc-rc $?"
	echo "$2-ioc-err $(head -1 /tmp/h2fz-ioc | sed 's/.*: //')"
	rm -f /tmp/h2fz-ioc
	echo "$2-refused $(( $(klog 'a device of the PFS is frozen') - f0 ))"
	echo "$2-snaperr $(klog 'for a peer error')"
	;;
dirty)
	# dirty <tag>: a file written without fsync, for a replica's pass
	dd if=/dev/urandom of=$C/lease-$2 bs=64k count=4 2> /dev/null; echo "$2-wr-rc $?"
	;;
waitver)
	# waitver <tag> <base>: a verified pass past base, the count at the
	# frozen step's mark, up to 30 s; one in the window or after the thaw
	n=0; until [ "$(klog "$VF")" -gt "$3" ] || [ $n -ge 150 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-after $(( $(klog "$VF") - $3 ))"
	;;
mark)
	echo "$2-beg0 $(klog 'syncsnap: begin clindex')"
	echo "$2-ver0 $(klog "$VF")"
	;;
since)
	echo "$2-begins $(( $(klog 'syncsnap: begin clindex') - $3 ))"
	echo "$2-verified $(( $(klog "$VF") - $4 ))"
	;;
thrfreeze)
	# the frozen probe's control: every sync thread frozen (1) or thawed (0)
	[ -w $P/sync_freeze ] || { echo "wire: COULD-NOT-RUN: the module has no sync_freeze; it is not a HAMMER2_LOCKDEBUG build"; exit 2; }
	echo "$2" > $P/sync_freeze; echo "thr-freeze $(cat $P/sync_freeze)"
	;;
bulk)
	# <name> <count> [tag] [knob] small files in one directory, then one syncfs,
	# which waits for H's credited VERIFIED as an fsync does; a tag names a
	# second writing of the same files.  A knob is a parameter set to 1 right
	# before the syncfs: set in a phase ahead, the 30 s sync can spend it
	t=${4:-$2}; t0=$(date +%s%N); mkdir -p $C/lease-$2 && i=0
	while [ $i -lt $3 ]; do head -c 4096 /dev/urandom > $C/lease-$2/f$i || break; i=$((i + 1)); done
	[ -z "${5:-}" ] || { echo 1 > $P/$5 || { echo "wire: COULD-NOT-RUN: the module has no $5; it is not a HAMMER2_LOCKDEBUG build"; exit 2; }; echo "$t-$5 1"; }
	sync -f $C; echo "$t-rc $?"; echo "$t-files $i"
	echo "$t-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	;;
acks)
	# acks <tag> <count>: files in one directory, an fsync each, every
	# return counted, then a syncfs
	mkdir -p $C/lease-$2; i=0; ok=0
	while [ $i -lt $3 ]; do dd if=/dev/urandom of=$C/lease-$2/f$i bs=4096 count=1 conv=fsync 2> /tmp/h2acks-err && ok=$((ok + 1)); i=$((i + 1)); done
	echo "$2-ok $ok"; echo "$2-err $(grep '^dd:' /tmp/h2acks-err | head -1 | sed 's/.*: //')"
	sync -f $C; echo "$2-sync-rc $?"
	;;
ackms)
	# ackms <ms> [tag]: the acknowledgment's bound; a tag names a second
	# setting in one run, since val reads a name's first line
	[ -w $P/lease_ack_ms ] || { echo "wire: COULD-NOT-RUN: the module has no lease_ack_ms; it predates row 7's wait"; exit 2; }
	echo "$2" > $P/lease_ack_ms; echo "${3:-lease}-ack-ms $(cat $P/lease_ack_ms)"
	;;
nospace)
	# nospace <tag> <verified count>: three passes after the demotion's line
	# ended unverified, awaited 180 s, the last of them's figures, what
	# verified since, and the target on ROOT
	n=0; until [ "$(kl | awk 'index($0, "demoted: ") { a = 1 } a && /syncsnap: unverified clindex/ { n++ } END { print n + 0 }')" -ge 3 ] || [ $n -ge 360 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-unverified $(kl | awk 'index($0, "demoted: ") { a = 1 } a && /syncsnap: unverified clindex/ { n++ } END { print n + 0 }')"
	echo "$2-last $(kl | grep 'syncsnap: unverified clindex' | tail -1 | sed 's/.*unverified clindex [0-9]* //')"
	echo "$2-verified $(( $(klog "$VF") - $3 ))"
	echo "$2-levels $(kl | awk 'index($0, "demoted: ") { a = 1 } a && /syncsnap: level clindex/ { n++ } END { print n + 0 }')"
	;;
unfill)
	# unfill <tag> <fill's tag>: ROOT's filler removed and its blocks freed,
	# by two bulkfree scans; the room after
	rm $R/f1fill-$3; echo "$2-rm-rc $?"; sync -f $R
	hammer2 -s $R bulkfree $R > /tmp/h2bf 2>&1; echo "$2-bf1-rc $?"
	hammer2 -s $R bulkfree $R > /tmp/h2bf 2>&1; echo "$2-bf2-rc $?"
	set -- "$2" $(stat -f -c '%S %b %f' $R)
	echo "$1-room $(( ($4 * $2 - $3 * $2 / 20) / 1048576 ))"
	;;
room)
	# room <tag>: this device's MiB above its reserve and the reserve,
	# read through ROOT's statfs (f_bfree is allocator_free; the reserve
	# is a twentieth of the allocator's size, hammer2_get_tree())
	set -- "$2" $(stat -f -c '%S %b %f' $R)
	echo "$1-res $(( $3 * $2 / 20 / 1048576 ))"
	echo "$1-room $(( ($4 * $2 - $3 * $2 / 20) / 1048576 ))"
	;;
fill)
	# fill <tag> <MiB>: random bytes written to ROOT until this device has
	# <MiB> above its reserve, then ROOT synced; the room after
	set -- "$2" "$3" $(stat -f -c '%S %b %f' $R)
	n=$(( ($5 * $3 - $4 * $3 / 20) / 1048576 - $2 ))
	echo "$1-mib $n"
	if [ "$n" -gt 0 ]; then dd if=/dev/urandom of=$R/f1fill-$1 bs=1M count=$n 2> /tmp/h2fill-err; echo "$1-rc $?"; else echo "$1-rc 0"; fi
	sync -f $R; echo "$1-sync $?"
	set -- "$1" $(stat -f -c '%S %b %f' $R)
	echo "$1-room $(( ($4 * $2 - $3 * $2 / 20) / 1048576 ))"
	;;
big)
	# big <tag> <MiB> [fsync|ddfsync]: random bytes written to CL in MiB
	# blocks, dd's status, time, error and the MiB the file holds; fsync,
	# then an fsync of it, its status, time and error; ddfsync, dd's own
	c=; [ "${4:-}" = ddfsync ] && c=conv=fsync
	t0=$(date +%s%N)
	dd if=/dev/urandom of=$C/lease-$2 bs=1M count=$3 $c 2> /tmp/h2big-err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-err $(grep '^dd:' /tmp/h2big-err | head -1 | sed 's/.*: //')"
	echo "$2-mib $(( $(stat -c %s $C/lease-$2 2>/dev/null || echo 0) / 1048576 ))"
	if [ "${4:-}" = fsync ]; then
		t0=$(date +%s%N); sync "$C/lease-$2" 2> /tmp/h2big-err; echo "$2-fs-rc $?"
		echo "$2-fs-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
		echo "$2-fs-err $(head -1 /tmp/h2big-err | sed 's/.*: //')"
	fi
	;;
fz)
	# fz <tag> f|w|u: ROOT frozen in the background (f), since the freeze
	# waits in ->freeze_fs for a held pass's writers while ROOT's frozen
	# state, set before it, already refuses the rollback; the freeze's
	# status awaited 90 s (w); ROOT thawed (u)
	case $3 in
	f)	rm -f /tmp/h2fz-rc
		setsid sh -c "fsfreeze -f $R; echo \$? > /tmp/h2fz-rc" < /dev/null > /dev/null 2>&1 &
		echo "$2-started 1";;
	w)	n=0; until [ -s /tmp/h2fz-rc ] || [ $n -ge 180 ]; do sleep 0.5; n=$((n + 1)); done
		echo "$2-rc $(cat /tmp/h2fz-rc 2>/dev/null || echo none)";;
	u)	fsfreeze -u $R; echo "$2-rc $?";;
	esac
	;;
level)
	# level <tag>: the level hold's end awaited 60 s, then the level line
	# the held pass printed after it, its cut and error
	n=0; until [ "$(klog 'hammer2: sync level hold ended')" -ge 1 ] || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-ended $(klog 'hammer2: sync level hold ended')"
	n=0; until kl | sed -n '/hammer2: sync level hold ended/,$p' | grep -q 'syncsnap: level clindex' || [ $n -ge 20 ]; do sleep 0.5; n=$((n + 1)); done
	l=$(kl | sed -n '/hammer2: sync level hold ended/,$p' | grep 'syncsnap: level clindex' | head -1)
	echo "$2-cut $(printf '%s\n' "$l" | sed -n 's/.* cut \([0-9a-f]*\) error [0-9]*$/\1/p')"
	echo "$2-error $(printf '%s\n' "$l" | sed -n 's/.* error \([0-9]*\)$/\1/p')"
	;;
lheld)
	# lheld <tag> <name>...: as vheld for the hold before a level, which an
	# unpruned pass takes too; then what it recorded and committed, and the
	# named files on this device
	t=$2; shift 2
	echo "$t-early $(klog 'sync level hold ended')"
	n=0; until [ "$(klog 'sync level hold ended')" -ge 1 ] || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo 0 > $P/sync_level_hold_ms; echo 0 > $P/sync_prune_missed
	n=0; until kl | sed -n '/sync level hold ended/,$p' | grep -q 'syncsnap: commit clindex' || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
	kl | sed -n '/sync level hold ended/,$p' > /tmp/h2lh
	echo "$t-level $(sed -n 's/.*syncsnap: level clindex [0-9]* cut [0-9a-f]* error \([0-9]*\)$/\1/p' /tmp/h2lh | head -1)"
	echo "$t-commit $(sed -n 's/.*syncsnap: commit clindex [0-9]* error \([0-9]*\)$/\1/p' /tmp/h2lh | head -1)"
	echo "$t-term $(sed -n 's/.* holds the tree of term \([0-9]*\) whole$/\1/p' /tmp/h2lh | head -1)"
	echo "$t-pruned $(kl | sed '/sync level hold ended/q' | grep -c 'syncsnap: pruned verification clindex')"
	hammer2 -v show /dev/vdb > /tmp/h2show 2>/dev/null
	for f in "$@"; do echo "$t-media-$f $(grep -c "filename \"lease-$f\"" /tmp/h2show)"; done
	echo "$t-ver1 $(klog "$VF")"; rm -f /tmp/h2lh
	;;
tgt)
	# tgt <tag>: whether the pass's target snapshot is listed on ROOT
	echo "$2-listed $(hammer2 -s $R pfs-list 2>/dev/null | grep -c 'CL\.h2sync-tgt')"
	;;
read)
	cat $C/lease-$3 > /tmp/h2rd 2> /tmp/h2rd-err; echo "$2-rc $?"
	echo "$2-err $(head -1 /tmp/h2rd-err | sed 's/.*: //')"
	echo "$2-sum $(sha256sum < /tmp/h2rd | cut -c1-16)"
	rm -f /tmp/h2rd /tmp/h2rd-err
	;;
own)
	# own <tag> <name> [hold ms]: a cold read by the replica of its own
	# element (own_reads counts them).  Held, it goes on in the background
	# and ownend reads what became of it
	[ -w $P/own_hold_ms ] || { echo "wire: COULD-NOT-RUN: the module has no own_hold_ms; it is not a HAMMER2_LOCKDEBUG build"; exit 2; }
	echo 3 > /proc/sys/vm/drop_caches; n=$(cat $P/own_reads); rm -f /tmp/h2own-$2
	if [ -n "${4:-}" ]; then
		# the name is found first, so the read of the data alone is held
		stat $C/lease-$3 > /dev/null; n=$(cat $P/own_reads)
		echo "$4" > $P/own_hold_ms; setsid sh -c "sha256sum < $C/lease-$3 | cut -c1-16 > /tmp/h2own-$2" < /dev/null > /dev/null 2>&1 &
		i=0; while [ "$(cat $P/own_reads)" = "$n" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done; echo 0 > $P/own_hold_ms
	else echo "$2-sum $(sha256sum < $C/lease-$3 | cut -c1-16)"; fi
	echo "$2-reads $(($(cat $P/own_reads) - n))"
	;;
ownend)
	# ownend <tag>: the held read, waited for
	i=0; until [ -s /tmp/h2own-$2 ] || [ $i -ge 300 ]; do sleep 0.1; i=$((i+1)); done; echo "$2-sum $(cat /tmp/h2own-$2)"
	;;
param)
	# param <tag> <name> <value>: a module parameter set, read back
	echo "$4" > $P/$3 || { echo "wire: COULD-NOT-RUN: the module has no $3; it is not a HAMMER2_LOCKDEBUG build"; exit 2; }
	echo "$2-$3 $(cat $P/$3)"
	;;
held)
	# held <tag> [level]: the replica's pass held after a round that acted
	# (the promote cell), or before its level (the level arm), awaited
	# 120 s, and what its last round acted on.  One word: ssh joins the
	# arguments with spaces, so "sync level" reached here as two.
	w="sync ${3:-round}"
	n=0; until [ "$(klog "hammer2: $w held")" -ge 1 ] || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-held $(klog "hammer2: $w held")"
	echo "$2-acted $(kl | sed -n 's/.*syncsnap: verify clindex [0-9]* round [0-9]* acted \([0-9]*\) .*/\1/p' | tail -1)"
	;;
rollback)
	# rollback <tag>: after a promotion, the election's rollback and the
	# raise (row 8): the request, the pass it ended, the verdict, the
	# hold's lines, the raise's figures in hex, the down lines, the
	# renewals the holder served while it waited, and the target on ROOT
	echo 0 > $P/sync_round_hold_ms 2>/dev/null; echo 0 > $P/lease_p3_hold_ms 2>/dev/null
	echo 0 > $P/sync_level_hold_ms 2>/dev/null
	echo "$2-asked $(klog 'lease rollback clindex [0-9]* asked')"
	echo "$2-ended $(klog 'syncsnap: pass ended at round [0-9]* clindex [0-9]*: a rollback is asked')"
	echo "$2-verified $(klog 'lease rollback clindex .*, verified$')"
	echo "$2-notver $(klog 'lease rollback clindex .*, not verified$')"
	echo "$2-notarget $(klog 'lease rollback clindex [0-9]*: no target')"
	echo "$2-refused $(klog 'lease rollback clindex [0-9]* refused: a device of the PFS is frozen')"
	echo "$2-p3held $(klog 'hammer2: lease rollback held')"
	echo "$2-rounds $(kl | sed -n 's/.*lease rollback clindex [0-9]* from .*: rounds \([0-9]*\),.*/\1/p' | tail -1)"
	r=$(kl | grep 'lease term [0-9]* raise: ' | tail -1)
	echo "$2-raises $(klog 'lease term [0-9]* raise: ')"
	echo "$2-raise $(printf '%s\n' "$r" | sed -n 's/.*lease term \([0-9]*\) raise: transaction id \([0-9a-f]*\) to \([0-9a-f]*\), cut \([0-9a-f]*\), root \([0-9a-f]*\)$/\1 \2 \3 \4 \5/p')"
	echo "$2-down $(klog 'lease term [0-9]* down: its bound passed')"
	echo "$2-renew $(kl | awk '/lease rollback clindex [0-9]* asked/ { a = 1 } a && /lease rollback clindex .* from / { exit } a && /lease: renewal from serial / { n++ } END { print n + 0 }')"
	echo "$2-tgt $(hammer2 -s $R pfs-list 2>/dev/null | grep -c 'CL\.h2sync-tgt')"
	;;
lines)
	echo "lease-refused $(kl | sed -n '/H2 +RXSPAN.* .CL /,$p' | sed -n '/H2 SPANTAB [1-9]/,$p' | grep -c 'HM2 lease[a-z]* refused\|HM2 verified refused')"	# one sent ahead of its span is asked again
	echo "lease-credited $(klog 'lease: verified from')"
	echo "lease-notcounted $(klog 'not counted, holding')"; echo "lease-noterm $(klog 'not counted, holding 0')"
	echo "lease-bound $(klog 'refused: more than')"
	# the holder's fsync waits (row 7, part c): credited, idle, out of time
	echo "lease-fsync-acked $(klog 'lease: fsync ticket [0-9]* acked')"
	echo "lease-fsync-idle $(klog 'lease: fsync ticket [0-9]* idle')"
	echo "lease-fsync-timeout $(klog 'not acknowledged in [0-9]* ms')"
	echo "lease-fsync-ended $(klog 'ended before a replica held it')"
	# the hint (row 7, W1'): served on the replica, unsent on the holder
	echo "lease-hint-recv $(klog 'lease: hint from')"
	echo "lease-hint-unsent $(klog 'lease hint not sent')"
	# the renewal (row 8c, part a): the holder's anchors by their age, the
	# replica's renewals by what each pong carried
	echo "lease-renew-age $(klog 'lease: renewal from serial [0-9-]* term [0-9]*, age ')"
	echo "lease-renew-other $(klog 'lease: renewal from serial .*, not a member')"
	echo "lease-renew-unset $(klog 'lease: renewal from serial .*, no anchor: an old token')"
	echo "lease-renew-agemax $(kl | sed -n 's/.*lease: renewal from serial .*, age \([0-9]*\) ms$/\1/p' | sort -n | tail -1)"
	echo "lease-renewed $(klog 'lease: renewed by serial')"
	echo "lease-renewed-odd $(kl | grep 'lease: renewed by serial' | grep -vc 'state serving, L 10000 ms, ')"
	echo "lease-renewed-skew $(kl | sed -n 's/.*lease: renewed by serial \([0-9-]*\) .*, granted on serial \([0-9-]*\)$/\1 \2/p' | awk '$1 != $2' | grep -c .)"
	# the bound (part b): the lapse lines, by the work or by the serve, the
	# newest majority anchor's age in the first, the refusals on both sides,
	# and in klog order what followed the lapse and the first refusal
	echo "lease-lapsed $(klog 'lease: term [0-9]* lapsed')"
	echo "lease-lapsed-serve $(klog 'lease: term [0-9]* lapsed by serve')"
	echo "lease-lapsed-ms $(kl | sed -n 's/.*lease: term [0-9]* lapsed.*newest majority renewal \([0-9]*\) ms before$/\1/p' | head -1)"
	echo "lease-refused-serve $(klog 'lease: renewal from serial .*, refused, lapsed')"
	echo "lease-refused-by $(klog 'lease: refused by serial')"
	echo "lease-aged-after $(kl | awk '/lease: term [0-9]* lapsed/ { l = 1 } l && /lease: renewal from serial .*, age / { n++ } END { print n + 0 }')"
	echo "lease-renewed-after $(kl | awk '/lease: refused by serial/ { l = 1 } l && /lease: renewed by serial/ { n++ } END { print n + 0 }')"
	# T2: the CL's own slot has its thread after the rows or the mount; a
	# CL read-write is the holder (only a mount's election sets it), whose
	# thread polls every 5 s and skips each pass (route 3)
	m=$(awk -v c=$C '$2 == c { split($4, o, ","); print o[1]; f = 1 } END { if (!f) print "none" }' /proc/mounts)
	if [ "$m" = rw ]; then
		n=0; until [ "$(klog "$SK")" -ge 1 ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	fi
	echo "lease-cl-mode $m"
	echo "lease-skipped $(klog "$SK")"
	echo "lease-threads-cl $(ps -eo comm= > /tmp/h2ps4 && test -s /tmp/h2ps4 && { grep -cx 'h2nod-CL' /tmp/h2ps4; true; } || echo unread)"
	;;
jopen)
	n=0; until [ "$(cat /sys/block/vdc/serial 2>/dev/null)" = "$3" ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	[ "$(cat /sys/block/vdc/serial 2>/dev/null)" = "$3" ] || { echo "wire: COULD-NOT-RUN: /dev/vdc is not the join disk, its serial $(cat /sys/block/vdc/serial 2>/dev/null) and not $3" >&2; exit 2; }
	j0=$(klog "$J5")
	mkdir -p /mnt/h2k
	mount -t hammer2 /dev/vdc@ROOT /mnt/h2k; echo "$2-rc $?"
	echo "$2-refused $(( $(klog "$J5") - j0 ))"
	;;
jcreate)
	hammer2 -s /mnt/h2k -t MASTER -u "$3" pfs-create CLJ > /dev/null 2> /tmp/h2jc-err; echo "$2-rc $?"
	echo "$2-err $(grep -v '^$' /tmp/h2jc-err | head -1)"
	rm -f /tmp/h2jc-err
	;;
snap)
	# the snapshot pass turned on and its lines (0x8000), the counts before
	echo 1 > $P/sync_snapshot; echo $(( $(cat $P/debug) | 32768 )) > $P/debug
	echo "$2-snap $(cat $P/sync_snapshot)"
	if [ -n "${3:-}" ]; then echo "$3" > $P/lease_verified_skew; fi
	echo "$2-vskew $(cat $P/lease_verified_skew 2>/dev/null || echo none)"
	echo "$2-ver0 $(klog "$VF")"
	;;
pruneon)
	# lever 2 on this replica (N8d): sync_prune set, the audit 48 passes
	# off, so no audit falls inside the cell, and sync_walks 0. A replica's
	# source is a remote element, so a round after one that acted on 64
	# keys or fewer is narrowed, and until 1.0.163 a narrowed verification
	# adopted no generation: the bulk's pass acted on 302 keys, then 1,
	# then verified narrowed (trial 2, wire-run-20261216-200723-b.klog),
	# and no later pass could prune.
	# default: a lease replica prunes with sync_prune 0 (7b), sync_walks
	# left at 1, so only the audit's interval is written
	if [ "${3:-set}" = default ]; then
		echo 48 > $P/sync_prune_k || { echo "wire: COULD-NOT-RUN: the module has no sync_prune_k"; exit 2; }
	else
		echo 1 > $P/sync_prune && echo 48 > $P/sync_prune_k && echo 0 > $P/sync_walks ||
		    { echo "wire: COULD-NOT-RUN: the module has no sync_prune_k"; exit 2; }
	fi
	echo "$2-prune $(cat $P/sync_prune) $(cat $P/sync_prune_k) $(cat $P/sync_walks)"
	;;
vhold)
	# 7b: this replica's next pruned pass that verifies waits <ms> before
	# its verdict (debug build), the window a term raise lands in
	echo "$3" > $P/sync_verdict_hold_ms || { echo "wire: COULD-NOT-RUN: the module has no sync_verdict_hold_ms"; exit 2; }
	echo "$2-vhold $(cat $P/sync_verdict_hold_ms)"
	;;
vheld)
	# whether the hold had ended when this phase began (it runs after L's
	# election, which needs this member's grant), then the hold's end
	# awaited 120 s, the knob cleared, and after the end the level lines
	# refused as stale and the held pass's verdict
	t=$2
	echo "$t-early $(klog 'sync verdict hold ended')"
	n=0; until [ "$(klog 'sync verdict hold ended')" -ge 1 ] || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo 0 > $P/sync_verdict_hold_ms
	n=0; until kl | awk '/sync verdict hold ended/ { e = 1 } e && /syncsnap: pruned verification clindex/ { f = 1 } END { exit !f }' || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$t-held $(klog 'sync verdict held')"
	# a new-term pass before the held line would mean the held pass decided
	# its prune in the new term, after the raise, and could read no ESTALE
	echo "$t-newterm-before $(kl | awk '/sync verdict held/ { exit } /syncsnap: prune off clindex [0-9]*: new term$/ { c++ } END { print c + 0 }')"
	echo "$t-ended $(klog 'sync verdict hold ended')"
	echo "$t-stale $(kl | awk '/sync verdict hold ended/ { e = 1 } e && /syncsnap: level clindex [0-9]* cut [0-9a-f]* error 116$/ { c++ } END { print c + 0 }')"
	echo "$t-verdict $(kl | awk '/sync verdict hold ended/ { e = 1; next } e && /syncsnap: acknowledged clindex/ { a++ } e && /syncsnap: pruned verification clindex/ { v = ($0 ~ / credited, /) ? "credited" : "keeps"; exit } END { print (v == "" ? "none" : v), a + 0 }')"
	echo "$t-ver1 $(klog "$VF")"
	;;
pass)
	# a verified pass after <count>, awaited 120 s (the thread polls every
	# 5 s), then each named file on this guest's media, the volume read
	# whole, so a snapshot's copy would count too
	t=$2; v0=$3; shift 3
	n=0; until [ "$(klog "$VF")" -gt "$v0" ] || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$t-verified $(( $(klog "$VF") - v0 ))"
	echo "$t-wait $((n / 2))"
	echo "$t-ver1 $(klog "$VF")"
	echo "$t-nq1 $(klog "$NQ")"
	echo "$t-refused $(klog 'sync pass refused on clindex')"
	# a pass's commit prints before its verified line: the commits at
	# error 0 after the v0th verified line are the awaited passes' own
	echo "$t-commit-ok $(kl | awk -v v="$v0" -v vf="$VF" 'index($0, vf) { n++ } n >= v && /syncsnap: commit clindex [0-9]* error 0/ { c++ } END { print c + 0 }')"
	# the VERIFIED each commit sends, answered by the holder: 0 credited,
	# 1 not (row 7, part b); it prints between the commit and the verdict
	echo "$t-ack-ok $(kl | awk -v v="$v0" -v vf="$VF" 'index($0, vf) { n++ } n >= v && /syncsnap: acknowledged clindex [0-9]* error 0 answer 0$/ { c++ } END { print c + 0 }')"
	echo "$t-ack-stale $(kl | awk -v v="$v0" -v vf="$VF" 'index($0, vf) { n++ } n >= v && /syncsnap: acknowledged clindex [0-9]* error 0 answer 1$/ { c++ } END { print c + 0 }')"
	# verifications whose last round was pruned: off a lease replica they
	# keep the target (N8d), on one they are credited and the target goes
	# (7b); and passes a new term kept unpruned (7b, section 7).  The
	# verdict's line prints after its pass's verified line, so these
	# count from past the v0th, which is the pass before this phase's
	echo "$t-pruned $(kl | awk -v v="$v0" -v vf="$VF" 'index($0, vf) { n++ } n > v && /syncsnap: pruned verification clindex/ { c++ } END { print c + 0 }')"
	echo "$t-credited $(kl | awk -v v="$v0" -v vf="$VF" 'index($0, vf) { n++ } n > v && /syncsnap: pruned verification clindex [0-9]* credited, / { c++ } END { print c + 0 }')"
	echo "$t-keeps $(kl | awk -v v="$v0" -v vf="$VF" 'index($0, vf) { n++ } n > v && /syncsnap: pruned verification clindex [0-9]* keeps / { c++ } END { print c + 0 }')"
	echo "$t-newterm $(kl | awk -v v="$v0" -v vf="$VF" 'index($0, vf) { n++ } n >= v && /syncsnap: prune off clindex [0-9]*: new term$/ { c++ } END { print c + 0 }')"
	# the pass's flush writes no volume header on a replica, its own commit
	# at the verdict does (row 7): the device as that leaves it, then after
	# ROOT's sync
	hammer2 -v show /dev/vdb > /tmp/h2show 2>/dev/null
	for f in "$@"; do echo "$t-staged-$f $(grep -c "filename \"lease-$f\"" /tmp/h2show)"; done
	sync -f $R; echo "$t-sync-rc $?"
	hammer2 -v show /dev/vdb > /tmp/h2show 2>/dev/null
	for f in "$@"; do echo "$t-media-$f $(grep -c "filename \"lease-$f\"" /tmp/h2show)"; done
	# the pass's target snapshot on this device after the sync: a credited
	# verification deletes it (7b), an uncredited one keeps it
	echo "$t-tgt $(grep -c 'filename "CL.h2sync-tgt"' /tmp/h2show)"
	;;
idle)
	# with the link up after a verified pass: three idle polls awaited
	# 40 s (the thread polls every 5 s), then the idle and idle-stamp
	# lines since, the verified and no-source passes since, and of the
	# idle lines how many print the slave root's tid equal to the master's
	t=$2; i0=$(klog "$IDL"); s0=$(klog "$IST"); v0=$(klog "$VF"); q0=$(klog "$NQ"); l0=$(klog "$NLV")
	# live: the control, the live pass on the replica again (debug build)
	[ "${3:-}" = live ] && echo 1 > $P/sync_lease_live
	echo "$t-live $(cat $P/sync_lease_live 2>/dev/null || echo none)"
	n=0; until [ "$(klog "$IDL")" -ge $((i0 + 3)) ] || [ $n -ge 80 ]; do sleep 0.5; n=$((n + 1)); done
	kl | grep "$IDL" | tail -n +$((i0 + 1)) | sed -n 's/.* master \([0-9a-f]*\) slave \([0-9a-f]*\)$/\1 \2/p' > /tmp/h2idle
	echo "$t-idle $(grep -c . /tmp/h2idle)"
	echo "$t-wait $((n / 2))"
	echo "$t-equal $(awk '$1 == $2' /tmp/h2idle | grep -c .)"
	echo "$t-tids $(tail -n 1 /tmp/h2idle)"
	echo "$t-stamps $(( $(klog "$IST") - s0 ))"
	echo "$t-verified $(( $(klog "$VF") - v0 ))"
	echo "$t-noquorum $(( $(klog "$NQ") - q0 ))"
	echo "$t-notrun $(( $(klog "$NLV") - l0 ))"
	rm -f /tmp/h2idle
	;;
nopass)
	# with no source: two no-source passes after <noquorum count> awaited
	# 30 s, then the verified passes after <verified count> and the files
	t=$2; v0=$3; q0=$4; shift 4
	n=0; until [ "$(klog "$NQ")" -ge $((q0 + 2)) ] || [ $n -ge 60 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$t-noquorum $(( $(klog "$NQ") - q0 ))"
	echo "$t-verified $(( $(klog "$VF") - v0 ))"
	echo "$t-refused $(klog 'sync pass refused on clindex')"
	sync -f $R; echo "$t-sync-rc $?"
	hammer2 -v show /dev/vdb > /tmp/h2show 2>/dev/null
	for f in "$@"; do echo "$t-media-$f $(grep -c "filename \"lease-$f\"" /tmp/h2show)"; done
	;;
skips)
	# a holder's thread polls every 5 s; a PFS holding no term has none to skip
	if [ "$(awk -v c=$C '$2 == c { split($4, o, ","); print o[1] }' /proc/mounts)" = rw ]; then
		n=0; until [ "$(klog "$SK")" -ge 1 ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	fi
	echo "$2-skipped $(klog "$SK")"
	echo "$2-syncthreads $(ps -eo comm= > /tmp/h2ps3 && test -s /tmp/h2ps3 && { grep -c '^h2nod' /tmp/h2ps3; true; } || echo unread)"
	;;
jclose)
	umount /mnt/h2k; echo "$2-rc $?"
	;;
esac
GUEST
cat > "$W/redial.sh" <<'GUEST'
# redial: A dials again by the row already on its ROOT, once the link B's
# unmount ended has let its message threads go
n=0; until [ "$(threads)" = 0 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
echo "redial-threads-before $(threads)"
/tmp/h2service dial $R --keys /tmp/h2keys $TA > /tmp/h2wire.dial2 2>&1; echo "redial-rc $?"
GUEST
cat > "$W/cut.sh" <<'GUEST'
# cut <go|arm|mark|up|silent|wait|redial|resumed|peer [after]>: the link the relay closed inside
# the pass, read on B at the cut, on B again at the dial and after the pass
# that follows it, and on A for the snapshot the link left
V='syncsnap: (verified|newer|unverified|interrupted) clindex'
D='remote element CL at clindex 1 detached'
case $1 in
go)
	# the device read-only since the dial, the pass refused until now
	echo "cut-refused-before $(klog 'sync pass refused on clindex')"
	echo "cut-snap-before-go $(klog 'syncsnap: remote snapshot CL.h2sync-src tid')"
	# the count a power cut is placed from, before the pass can start
	echo "cut-update-base $(klog 'syncthr: update inode')"
	mount -o remount,rw $R; echo "cut-root-rw-rc $?"
	;;
arm)
	# arm <base> <depth>: a power cut's placement, once the pass has updated
	# <depth> inodes past <base> or ended; no sync, the cut takes what it finds
	n=0
	until [ $(( $(klog 'syncthr: update inode') - $2 )) -ge "$3" ] || [ "$(kl | grep -c -E "$V")" -ge 1 ] || [ $n -ge 2400 ]; do sleep 0.05; n=$((n + 1)); done
	echo "cut-arm-updates $(( $(klog 'syncthr: update inode') - $2 ))"
	echo "cut-arm-verdicts $(kl | grep -c -E "$V")"
	echo "cut-arm-snap $(klog 'syncsnap: remote snapshot CL.h2sync-src tid')"
	echo "cut-printk $(cat /proc/sys/kernel/printk | tr '\t' ' ')"
	;;
mark)
	# the host saw the relay's fault: a line in this log, and the pass's
	# snapshots and verdicts before it; the line trails the fault by the
	# host's poll and an ssh, about 0.4 s, as long as a verify round takes,
	# so its verdict count is printed and the placement is read from B's
	# own HM2 line or the relay's next call
	echo "h2wire fault seen" > /dev/kmsg
	n=0; until kl | grep -q 'h2wire fault seen' || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	echo "cut-mark-snap $(kl | awk '/h2wire fault seen/ { exit } /syncsnap: remote snapshot CL.h2sync-src tid/ { n++ } END { print n + 0 }')"
	echo "cut-mark-verdicts $(kl | awk -v v="$V" '/h2wire fault seen/ { exit } /syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { n++ } END { print n + 0 }')"
	;;
live)
	# withdraw: the span withdrawn with the link up, read before the relay
	# ends it; the detach can wait on the mount lock, 5 s at most
	n=0; until [ "$(klog "$D")" -ge 1 ] || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	echo "cut-live-detached $(klog "$D")"
	echo "cut-live-why $(kl | grep "$D" | sed 's/.*detached: //' | tr '\n' ' ')"
	echo "cut-live-rxspan-del $(klog 'H2 -RXSPAN')"
	echo "cut-live-ending $(klog 'ending the link')"
	echo "cut-live-noquorum $(kl | awk -v d="$D" '$0 ~ d { s = 1 } s && /syncsnap: noquorum clindex/ { n++ } END { print n + 0 }')"
	;;
oops)
	# H2_WIRE_CLOSEWAIT=control: the fault the removed test let through
	n=0; until [ "$(klog 'BUG: ')" -ge 1 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "cut-oops $(klog 'BUG: ')"
	echo "cut-oops-rcall $(kl | awk '/BUG: / { r = 1 } r && /hammer2_rcall_reply/ { n++; r = 0 } END { print n + 0 }')"
	echo "cut-closewait $(klog 'hammer2: client close held')"
	;;
hm2)
	# the verdicts before B's first HM2 line, which its check prints at the
	# frame's receipt: the fault on B's own clock, or none
	echo "cut-closewait $(klog 'hammer2: client close held')"
	echo "cut-hm2-verdicts $(kl | awk -v v="$V" '/hammer2: HM2 / { h = 1; exit } /syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { n++ } END { print h ? n + 0 : "none" }')"
	;;
up)
	# the link left up past the fault: the faulted pass's verdict, bounded,
	# and what B said of the link by then; read from the pass's snapshot,
	# which the placement check puts before the fault, since the mark can
	# trail the verdict
	nv() { kl | awk -v v="$V" '/syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { n++ } END { print n + 0 }'; }
	n=0; until [ "$(nv)" -ge 1 ] || [ $n -ge 240 ]; do sleep 1; n=$((n + 1)); done
	echo "cut-up-seconds $n"
	echo "cut-up-verdict $(kl | awk -v v="$V" '/syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { sub(/.*syncsnap: /, ""); print $1; exit }')"
	echo "cut-up-ending $(klog 'ending the link')"
	echo "cut-up-detached $(klog "$D")"
	echo "cut-up-notproxy $(klog 'not a proxy')"
	echo "cut-up-hm2 $(klog 'hammer2: HM2 ')"
	echo "cut-up-hm2-text $(kl | sed -n 's/.*hammer2: HM2 //p' | tr '\n' ';')"
	;;
silent)
	# the survivor's own end of the link, or 30 s, whichever came first
	t0=$(date +%s%N)
	n=0; until [ "$(klog 'HM2 peer silent')" -ge 1 ] || [ $n -ge 300 ]; do sleep 0.1; n=$((n + 1)); done
	echo "cut-silent-line $(klog 'HM2 peer silent')"
	echo "cut-silent-wait-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "cut-silent-ms $(kl | sed -n 's/.*HM2 peer silent for \([0-9]*\) ms.*/\1/p' | head -1)"
	echo "cut-silent-detached $(klog "$D")"
	;;
wait)
	n=0; until [ "$(klog "$D")" -ge 1 ] || [ $n -ge 240 ]; do sleep 1; n=$((n + 1)); done
	echo "cut-detach-seconds $n"
	n=0; until [ "$(kl | grep -c -E "$V")" -ge 1 ] || [ $n -ge 120 ]; do sleep 1; n=$((n + 1)); done
	echo "cut-verdict-seconds $n"
	# past the thread's 5 s idle sleep, since nothing wakes it on a detach;
	# the gap is read on the printk clock, from the verdict to this line
	sleep 7
	echo "h2wire cut gap end" > /dev/kmsg
	n=0; until kl | grep -q 'h2wire cut gap end' || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	echo "cut-gap-ms $(kl | awk -F'[][]' -v v="$V" '$0 ~ v && t == "" { t = $2 } /h2wire cut gap end/ { if (t != "") printf "%d\n", ($2 - t) * 1000; exit }')"
	echo "cut-detached $(klog "$D")"
	echo "cut-detached-why $(kl | grep "$D" | sed 's/.*detached: //' | tr '\n' ' ')"
	echo "cut-verified $(klog 'syncsnap: verified clindex')"
	echo "cut-unverified $(klog 'syncsnap: unverified clindex')"
	echo "cut-unverified-line $(kl | grep -m1 'syncsnap: unverified clindex' | sed 's/.*syncsnap: unverified clindex [0-9]* //')"
	echo "cut-other-verdicts $(kl | grep -c -E 'syncsnap: (newer|interrupted) clindex')"
	# the placement: the pass's snapshot read before the cut, and no verdict
	# between the two, or the cut fell after a pass had already ended
	echo "cut-snap-before $(kl | awk -v d="$D" '$0 ~ d { exit } /syncsnap: remote snapshot CL.h2sync-src tid/ { n++ } END { print n + 0 }')"
	echo "cut-verdicts-before $(kl | awk -v d="$D" -v v="$V" '$0 ~ d { exit } /syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { n++ } END { print n + 0 }')"
	# with the slot empty and pfs_nmasters unchanged every pass in the gap
	# finds no quorum and copies nothing
	echo "cut-noquorum $(kl | awk -v d="$D" '$0 ~ d { s = 1 } s && /syncsnap: noquorum clindex/ { n++ } END { print n + 0 }')"
	echo "cut-updates-before $(kl | awk -v d="$D" '$0 ~ d { exit } /syncthr: update inode/ { n++ } END { print n + 0 }')"
	# how each remote call that did not end clean ended, by its code
	echo "cut-remote-ends $(kl | grep 'H2 REMOTE ' | grep -v 'end=00000000' | sed 's/.*H2 REMOTE \([a-z_]*\) .* end=\([0-9a-f]*\).*/\1:\2/' | sort | uniq -c | awk '{ printf "%s=%s ", $2, $1 }')"
	# the remote calls that started after the link's end on B, the detach
	# or the first call to end ENOTCONN, whichever came first, and before
	# the verdict, a start being the line's time less its ms; a call ending
	# at its own deadline (ETIMEDOUT) is not the link's end, and a call
	# started after it waits on a link still up until the keepalive ends it;
	# the cut pass's verdict, the first after its snapshot, closes the
	# window even when it comes before the link's end
	kl | awk -F'[][]' -v d="$D" -v v="$V" '/syncsnap: remote snapshot CL.h2sync-src tid/ { p = 1 }
	    p && $0 ~ v { exit }
	    ($0 ~ d || (/H2 REMOTE / && /end=00080000/)) && t == "" { t = $2 + 0; next }
	    t != "" && /H2 REMOTE / { m = $0; sub(/.*ms=/, "", m); m += 0
		if ($2 - m / 1000 > t + 0.05) { n++; if (m >= 400) s++; if (m > x) x = m } }
	    END { printf "cut-after-calls %d\ncut-after-slow %d\ncut-after-max-ms %d\n", n, s, x }'
	echo "cut-target-taken $(klog 'syncsnap: target .* taken')"
	echo "cut-target-kept $(klog 'syncsnap: target .* kept')"
	echo "cut-scanall-notconn $(klog 'H2 REMOTE scanall .* end=00080000')"
	echo "cut-delete-errors $(kl | grep 'syncsnap: remote delete' | grep -vc 'error 00000000')"
	echo "cut-hm2 $(klog 'hammer2: HM2 ')"
	echo "cut-hm2-text $(kl | sed -n 's/.*hammer2: HM2 //p' | tr '\n' ';')"
	;;
redial)
	n=0; until [ "$(threads)" = 0 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "cut-threads-before $(threads)"
	/tmp/h2service dial $R --keys /tmp/h2keys > /tmp/h2wire.dial3 2>&1; r=$?
	sed 's/^/cutdial /' /tmp/h2wire.dial3
	echo "cut-dial-rc $r"
	n=0; until [ "$(klog 'remote element CL registered at clindex 1')" -ge 2 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
	echo "cut-registered $(klog 'remote element CL registered at clindex 1')"
	;;
resumed)
	# from the gap's line on: the first pass to read a snapshot is the
	# resumed one, and its target was taken before the cut
	kl | sed -n '/h2wire cut gap end/,$p' > /tmp/h2wire.after
	echo "cut-resumed-verdict $(awk -v v="$V" '/syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { sub(/.*syncsnap: /, ""); print $1; exit }' /tmp/h2wire.after)"
	echo "cut-resumed-target $(awk -v v="$V" '/syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } /syncsnap: target / { n++ } s && $0 ~ v { exit } END { print n + 0 }' /tmp/h2wire.after)"
	echo "cut-resumed-kept $(grep -c 'syncsnap: target .* kept' /tmp/h2wire.after)"
	# the first two verdicts in order, and each key a pass kept by its
	# tid rather than compared (debug 0x8000); a newer pass also deletes
	# its source, which ends pass.sh's wait, so the next verdict is
	# waited for here, bounded, and the wait printed
	nv() { kl | sed -n '/h2wire cut gap end/,$p' | awk -v v="$V" '/syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { n++ } END { print n + 0 }'; }
	n=0; if [ "$(nv)" = 1 ] && grep -q 'syncsnap: newer clindex' /tmp/h2wire.after; then
		until [ "$(nv)" -ge 2 ] || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done
		kl | sed -n '/h2wire cut gap end/,$p' > /tmp/h2wire.after
	fi
	echo "cut-resumed-second-wait $n"
	echo "cut-resumed-verdicts $(awk -v v="$V" '/syncsnap: remote snapshot CL.h2sync-src tid/ { s = 1 } s && $0 ~ v { sub(/.*syncsnap: /, ""); printf "%s ", $1; if (++n == 2) exit }' /tmp/h2wire.after)"
	echo "cut-resumed-kept-keys $(grep -c 'syncsnap: kept ' /tmp/h2wire.after)"
	grep -m 20 'syncsnap: kept ' /tmp/h2wire.after | sed 's/^/cut-resumed-kept-line /'
	echo "cut-resumed-hm2 $(grep -c 'hammer2: HM2 ' /tmp/h2wire.after)"
	;;
peer)
	# the link's snapshot on A is deleted at the next connection's end,
	# the redial's or the unmount's, never at the cut
	if [ "${2:-}" = after ]; then c=$(klog1 'snapshot .* left by the link deleted'); else c=$(klog 'snapshot .* left by the link deleted'); fi
	echo "cut-link-left${2:+-$2} $c"
	echo "cut-peer-hm2${2:+-$2} $(klog 'hammer2: HM2 ')"
	echo "cut-stale-deleted${2:+-$2} $(klog 'syncsnap: stale .* deleted for a peer')"
	;;
esac
GUEST
cat > "$W/read.sh" <<'GUEST'
# read <stall ms> <end mode or 0> <silence or 0> <rogate or 0>: B reads A's
# files through the element; the arguments ride ssh's command line, so none
# is empty
mountpoint -q $C || { echo "CL not mounted"; exit 1; }
P=/sys/module/hammer2/parameters/remote_timeout_ms
[ "${1:-0}" = 0 ] || echo 2000 > $P
echo "remote-timeout-ms $(cat $P)"
# the run's first lookup, so the dirent control knows the name it answers
stat $C/small.txt >/dev/null 2>/tmp/h2wire.staterr; echo "first-stat-rc $?"
echo "first-stat-notconn $(grep -c 'not connected' /tmp/h2wire.staterr)"
echo "first-stat-enoent $(grep -c 'No such file' /tmp/h2wire.staterr)"
echo "first-stat-unsupported $(grep -c 'not supported' /tmp/h2wire.staterr)"
echo "first-stat-err $(sed -n '1s/.*: //p' /tmp/h2wire.staterr)"
# the end control's listing, the run's first: the empty directory, or
# under onefed the 300-entry directory one entry per getdents64 call, a
# 32-byte buffer holding one 24-byte entry, so every readdir asks for one
if [ "${2:-}" = onefed ]; then
	python3 - $C/many <<'PY' 2>/tmp/h2wire.emptyerr; echo "empty-ls-rc $?"
import ctypes, os, sys
libc = ctypes.CDLL(None, use_errno=True)
fd = os.open(sys.argv[1], os.O_RDONLY | os.O_DIRECTORY)
buf = ctypes.create_string_buffer(32)
n = 1
calls = 0
while n > 0:
    n = libc.syscall(217, fd, buf, 32)
    if n < 0:
        sys.exit("getdents64: " + os.strerror(ctypes.get_errno()))
    calls += n > 0
print("onefed-entries %d" % calls)
PY
	echo "empty-ls-notconn $(grep -c 'not connected' /tmp/h2wire.emptyerr)"
	echo "empty-ls-err $(sed -n '1s/.*: //p' /tmp/h2wire.emptyerr)"
elif [ "${2:-0}" != 0 ]; then
	ls $C/empty >/dev/null 2>/tmp/h2wire.emptyerr; echo "empty-ls-rc $?"
	echo "empty-ls-notconn $(grep -c 'not connected' /tmp/h2wire.emptyerr)"
	echo "empty-ls-err $(sed -n '1s/.*: //p' /tmp/h2wire.emptyerr)"
fi
# and the first listing otherwise, which the stall control holds
echo "files $(cd $C && find . -type f 2>/tmp/h2wire.finderr | grep -c .)"
echo "find-notconn $(grep -c 'not connected' /tmp/h2wire.finderr)"
if [ "${1:-0}" != 0 ]; then
	sleep $(($1 / 1000 + 2))
	echo 10000 > $P
fi
echo "many $(find $C/many -mindepth 1 2>/dev/null | grep -c .)"
# FIBMAP is the bmap XOP over the wire, the run's first read of a data
# block with its data aboard, the one the rekey control moves
filefrag -B -v $C/big.bin > /tmp/h2wire.fibmap 2>&1; echo "fibmap-rc $?"
sed 's/^/fibmap /' /tmp/h2wire.fibmap
# fiemap and the seek are scanalls asking NODATA, served without data
filefrag -v $C/big.bin > /tmp/h2wire.frag 2>&1; echo "fiemap-rc $?"
echo "fiemap-extents $(grep -c '^ *[0-9][0-9]*:' /tmp/h2wire.frag)"
echo "fiemap-unknown $(grep '^ *[0-9][0-9]*:' /tmp/h2wire.frag | grep -c unknown_loc)"
echo "fiemap-first-unknown $(grep '^ *0: *0\.\.' /tmp/h2wire.frag | grep -c unknown_loc)"
sed 's/^/frag /' /tmp/h2wire.frag
filefrag -v $C/dir1/inner.bin > /tmp/h2wire.frag2 2>&1; echo "fiemap2-rc $?"
echo "fiemap2-extents $(grep -c '^ *[0-9][0-9]*:' /tmp/h2wire.frag2)"
echo "fiemap2-unknown $(grep '^ *[0-9][0-9]*:' /tmp/h2wire.frag2 | grep -c unknown_loc)"
sed 's/^/frag2 /' /tmp/h2wire.frag2
echo "inum-sparse $(stat -c %i $C/sparse.bin)"; echo "inum-big $(stat -c %i $C/big.bin)"
python3 - $C/sparse.bin <<'PY' 2>&1
import errno, os, sys
fd = os.open(sys.argv[1], os.O_RDONLY)
out = []
for off, wh in ((0, os.SEEK_HOLE), (65536, os.SEEK_DATA),
    (524288, os.SEEK_HOLE), (589824, os.SEEK_DATA)):
    try:
        out.append(str(os.lseek(fd, off, wh)))
    except OSError as e:
        out.append(errno.errorcode.get(e.errno, str(e.errno)))
print("seek-wire " + " ".join(out))
PY
# under H2_WIRE_SEEKTIME, SEEK_HOLE at 0 across 1 GiB of data, each
# through the remote element's scanall
[ -f $C/seekdense.bin ] && python3 - $C/seekdense.bin <<'PY' 2>&1
import os, sys, time
fd = os.open(sys.argv[1], os.O_RDONLY)
size = os.fstat(fd).st_size
ns, right = [], 0
for i in range(3):
    t = time.monotonic_ns()
    right += os.lseek(fd, 0, os.SEEK_HOLE) == size
    ns.append(time.monotonic_ns() - t)
ns.sort()
print("seekdense-hole median-ns %d max-ns %d n 3 right %d size %d" % (ns[1], ns[2], right, size))
PY
# a soft lockup in the digests is read against cpu0's hardirq and steal
# ticks and the interrupts behind them, before and after
irqs() { echo "$1 $(awk '/^cpu0 / { print "irq", $7, "softirq", $8, "steal", $9 }' /proc/stat) $(awk '/ttyS0|^ *(CAL|LOC):/ { printf "%s %s ", $1, $2 }' /proc/interrupts)"; }
irqs digest-irqs-before
(cd $C && find . -type f | sort | xargs sha256sum) 2>&1 | sed 's/^\([0-9a-f]*\)  \(.*\)/sum \2 \1/'
mount -o remount,rw $C 2>/dev/null; echo "remount-rc $?"
echo "log-remount-refused $(klog1 'read-write remount refused: a remote element')"
echo 3 > /proc/sys/vm/drop_caches
(cd $C && find . -type f | sort | xargs sha256sum) 2>&1 | sed 's/^\([0-9a-f]*\)  \(.*\)/cold \2 \1/'
irqs digest-irqs-after
echo "remote-xops $(klog 'H2 REMOTE ')"
# a failed folio read names each element's feed (debug 0x100)
echo "read-failed $(klog 'H2 READ inum')"
kl | grep -m 12 'H2 READ ' | sed 's/^/read-failed-line /'
# a soft lockup in an idle guest is read beside the host's preemption of it
echo "steal-ticks $(awk '/^cpu / { print $9 }' /proc/stat)"
echo "pass-refused $(klog 'sync pass refused on clindex')"
# the read-only gate's control: CL was remounted read-write above, so once
# the live pass has put small.txt on the slave it is written through CL,
# after every digest is taken, and the slave's inode read back at once,
# before a later pass can bring it level again
if [ "${4:-0}" != 0 ]; then
	n=0; until [ "$(hammer2 -v show /dev/vdb 2>/dev/null | grep -c 'filename "small.txt"')" -ge 1 ] || [ $n -ge 60 ]; do sleep 2; n=$((n + 2)); done
	echo "rogate-wait-seconds $n"
	hammer2 emergency-mode-enable $C > /tmp/h2wire.emerg 2>&1; echo "rogate-emerg-rc $?"
	echo 3 > /proc/sys/vm/drop_caches
	chmod 600 $C/small.txt 2>/tmp/h2wire.rogerr; echo "rogate-write-rc $?"
	echo "rogate-write-err $(sed -n '1s/.*: //p' /tmp/h2wire.rogerr)"
	sync
	echo "rogate-slave-mode $(hammer2 -v show /dev/vdb 2>/dev/null | awk -v n='"small.txt"' -f /tmp/clmode.awk)"
fi
show=$(hammer2 -v show /dev/vdb 2>&1); echo "slave-show-rc $?"
echo "slave-files $(printf '%s\n' "$show" | grep -c 'filename "e[0-9]')"
echo "slave-cl $(printf '%s\n' "$show" | grep -c 'filename "CL"')"
# show prints a name before it recurses and stops short of a subtree on a
# failed check, saying "failed)", while its status stays 0; the C show
# says "(bad block size" too, and the Rust one fails a read with a status
echo "slave-show-failed $(printf '%s\n' "$show" | grep -c -E 'failed\)|bad block size')"
echo "refetches $(klog 'H2 REFETCH')"
echo "log-not-proxy $(klog 'not a proxy')"
echo "log-not-proxy-bmap $(klog 'HM2 bmap feed of type 3 not a proxy')"
echo "log-not-proxy-nresolve $(klog 'HM2 nresolve feed of type 4 not a proxy')"
echo "log-not-proxy-scanall $(klog 'HM2 scanall feed of type 3 not a proxy')"
echo "log-scanall-notconn $(klog 'H2 REMOTE scanall .* end=00080000')"
echo "log-peer-sent $(klog 'HM2 peer sent')"
echo "log-window-ended $(klog 'HM2 peer sent a feed past the window')"
echo "log-window-taken $(klog 'HM2 feed past the window taken')"
echo "log-nresolve-notconn $(klog 'H2 REMOTE nresolve .* end=00080000')"
echo "log-readdir-timedout $(klog 'H2 REMOTE readdir .* end=00040000')"
echo "readdir-timedout-ms $(kl | sed -n 's/.*H2 REMOTE readdir .* end=00040000 ms=\([0-9]*\).*/\1/p' | sort -n | head -1)"
echo "log-readdir-notconn $(klog 'H2 REMOTE readdir .* end=00080000')"
echo "log-readdir-first $(kl | grep -m1 'H2 REMOTE readdir ' | sed 's/.* fed=/fed=/; s/ ms=.*//')"
echo "log-readdir-other $(kl | grep 'H2 REMOTE readdir ' | grep -vc 'end=00080000')"
echo "log-readdir-onefed-notconn $(klog 'H2 REMOTE readdir .* fed=1 error=00080000 end=00080000')"
echo "log-bmap-notconn $(klog 'H2 REMOTE bmap .* end=00080000')"
# the keepalive: a name A does not have arms the relay's silence at its
# answer, so no request is in flight when the frames stop; the bound is
# 2000 ms from here, the keepalive reading it at its next tick
if [ "${3:-0}" != 0 ]; then
	echo 2000 > $P; SD=$C; [ "$3" != late ] || SD=$C/dir1	# a lookup in the root holds the lock vdc's unmount takes to detach
	stat $SD/keepalive-marker >/dev/null 2>/tmp/h2wire.silerr; echo "silence-stat-rc $?"
	echo "silence-stat-enoent $(grep -c 'No such file' /tmp/h2wire.silerr)"
	case $3 in abort) H=dmsg_abort_hold_ms;; late) H=rcall_open_hold_ms;; *) H=;; esac
	if [ -n "$H" ]; then
		rm -f /tmp/h2wire.abrc
		echo 5000 > $P; echo 8000 > /sys/module/hammer2/parameters/$H || { echo "wire: COULD-NOT-RUN: the module has no $H" >&2; exit 2; }
		[ "$3" != late ] || echo 8000 > /sys/module/hammer2/parameters/rcall_write_hold_ms || { echo "wire: COULD-NOT-RUN: the module has no rcall_write_hold_ms" >&2; exit 2; }
		setsid sh -c "stat $SD/aborted-call > /dev/null 2> /tmp/h2wire.aberr; echo \$? > /tmp/h2wire.abrc" < /dev/null > /dev/null 2>&1 &
		sleep 1; exit 0
	fi
	t0=$(date +%s%N)
	n=0; until [ "$(klog 'HM2 peer silent')" -ge 1 ] || [ $n -ge 200 ]; do sleep 0.1; n=$((n + 1)); done
	echo "silence-line $(klog 'HM2 peer silent')"
	echo "silence-wait-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "silence-silent-ms $(kl | sed -n 's/.*HM2 peer silent for \([0-9]*\) ms.*/\1/p' | head -1)"
	echo "silence-detached $(klog1 'remote element CL at clindex 1 detached')"
	t0=$(date +%s%N)
	echo "silence-files $(cd $C && find . -type f 2>/tmp/h2wire.silerr | grep -c .)"
	echo "silence-find-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "silence-find-notconn $(grep -c 'not connected' /tmp/h2wire.silerr)"
	echo "silence-find-err $(sed -n '1s/.*: //p' /tmp/h2wire.silerr)"
	# a request that waited out the bound ends ETIMEDOUT in the element's
	# own line; the caller reads not connected either way, so the time
	# and this count tell the two apart
	echo "silence-timedout-ends $(klog 'H2 REMOTE .* end=00040000')"
	echo "silence-peer-sent $(klog 'HM2 peer sent')"
fi
# the calls the peer never closes: eighty lookups, sent in turn, ended at the
# bound, and eighty more once the first are closed where that is only late
if [ "${6:-0}" != 0 ]; then
	echo 2000 > $P; case $6 in 1) m=64;; late) m=100;; *) m=4096;; esac
	echo $m > ${P%/*}/remote_unclosed_max; echo "unclosed-max $(cat ${P%/*}/remote_unclosed_max)"
	t1=$(klog 'H2 REMOTE nresolve .* end=00040000')
	for r in 1 $([ "$6" = late ] && echo 2); do
		i=0; while [ $i -lt 80 ]; do stat $C/unclosed.$r.$i >/dev/null 2>&1 & i=$((i + 1)); done; wait
		[ "$6" != late ] || sleep 5
	done
	sleep 2
	echo "unclosed-timedout $(( $(klog 'H2 REMOTE nresolve .* end=00040000') - t1 ))"
	echo "unclosed-line $(klog 'ended requests open, ending the link')"
	echo "unclosed-detached $(klog1 'remote element CL at clindex 1 detached')"
	echo "unclosed-files $(cd $C && find . -type f 2>/tmp/h2wire.uncerr | grep -c .)"
	echo "unclosed-find-notconn $(grep -c 'not connected' /tmp/h2wire.uncerr)"
fi
# the slave written with its only master's slot detached: the gates open
# once the element is gone, a lookup collects from no master, and CL's
# root, held in memory since the mount, needs no lookup to be changed
if [ "${5:-0}" != 0 ]; then
	clroot() { sync; echo 3 > /proc/sys/vm/drop_caches; hammer2 -v show /dev/vdb 2>/dev/null | awk '/filename "CL"$/ { f = 1 } f && $1 == "mode" { print $2; exit }'; }
	echo "dw-root-mode-before $(clroot)"
	echo "dw-fsync-failed-before $(klog 'unable to fsync inode')"
	mount -o remount,rw $C 2>/tmp/h2wire.dwerr; echo "dw-remount-rc $?"
	echo "dw-remount-err $(sed -n '1s/.*: //p' /tmp/h2wire.dwerr)"
	chmod 700 $C 2>/tmp/h2wire.dwerr; echo "dw-chmod-rc $?"
	echo "dw-chmod-err $(sed -n '1s/.*: //p' /tmp/h2wire.dwerr)"
	echo "dw-root-mode-after $(clroot)"
	hammer2 emergency-mode-enable $C > /tmp/h2wire.emerg 2>&1; echo "dw-emerg-rc $?"
	chmod 711 $C 2>/tmp/h2wire.dwerr; echo "dw-chmod2-rc $?"
	echo "dw-chmod2-err $(sed -n '1s/.*: //p' /tmp/h2wire.dwerr)"
	echo "dw-root-mode-emerg $(clroot)"
	touch $C/dw-created 2>/tmp/h2wire.dwerr; echo "dw-create-rc $?"
	echo "dw-create-err $(sed -n '1s/.*: //p' /tmp/h2wire.dwerr)"
	echo "dw-created-on-media $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c 'filename "dw-created"')"
	echo "dw-fsync-failed $(klog 'unable to fsync inode')"
	mount -o remount,ro $C; echo "dw-remount-ro-rc $?"
fi
GUEST
cat > "$W/restart.sh" <<'GUEST'
# restart <master|slave> <clid> <host> <port>: the guest a power cut stopped,
# booted again: the module loaded on what the cut left with no pfs-create,
# ROOT mounted read-write (and on the master CL, for the second set), the
# row read back and added only if the cut lost it.  restart dial [slave]:
# the dial, and on the slave its registration.
mkdir -p $R $C /tmp/h2keys
touch /tmp/h2keys/peer.none
if [ "$1" = dial ]; then
	/tmp/h2service dial $R --keys /tmp/h2keys > /tmp/h2wire.dial3 2>&1; r=$?
	sed 's/^/restartdial /' /tmp/h2wire.dial3
	echo "restart-dial-rc $r"
	if [ "${2:-}" = slave ]; then
		n=0; until [ "$(klog 'remote element CL registered at clindex 1')" -ge 1 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
		echo "restart-registered $(klog 'remote element CL registered at clindex 1')"
	fi
	exit 0
fi
# A reader still running holds the stream every count so far read, which the
# new one truncates, so it is vouched for first; a guest booted again after a
# cut has none.
pgrep -f 'h2kmsg[-]start ' >/dev/null && echo "restart-$(sh /tmp/kmsg-stream.sh --end $K)"
pkill -f 'dmesg -w' 2>/dev/null; sh /tmp/kmsg-stream.sh --stop
setsid -f sh -c 'exec sh /tmp/kmsg-stream.sh --start > /tmp/h2wire.klog 2>&1'
sh /tmp/kmsg-stream.sh --started /tmp/h2wire.klog
# the resumed pass is read from this line on, as after the relay's cut
echo "h2wire cut gap end" > /dev/kmsg
{ echo scan > /sys/kernel/debug/kmemleak && echo scan > /sys/kernel/debug/kmemleak && echo clear > /sys/kernel/debug/kmemleak; } 2>/dev/null; echo "kmemleak-cleared"	# the boot's own objects are not the module's
insmod /tmp/hammer2.ko sync_snapshot=1 || { echo "insmod failed"; exit 1; }
echo $((256 + 32768)) > /sys/module/hammer2/parameters/debug 2>/dev/null
echo "restart-debug $(cat /sys/module/hammer2/parameters/debug 2>/dev/null)"
mount -t hammer2 /dev/vdb@ROOT $R || { echo "restart mount failed"; exit 1; }
hammer2 -s $R pfs-list 2>/dev/null | sed 's/^/restartpfs /'
if [ "$1" = master ]; then
	mount -t hammer2 /dev/vdb@CL $C || { echo "restart mount CL failed"; exit 1; }
fi
/tmp/h2service scan $R > /tmp/h2wire.scan 2>&1; echo "restart-scan-rc $?"
sed 's/^/restartscan /' /tmp/h2wire.scan
rows=$(sed -n 's/^h2service: \([0-9]*\) row.*/\1/p' /tmp/h2wire.scan)
echo "restart-rows ${rows:-none}"
# the master's row names B a SLAVE, as dial.sh's slavepeer does
[ "${rows:-0}" -ge 1 ] || /tmp/h2service add $R --clid "$2" --label peer --path "span:$3:$4" $([ "$1" = master ] && echo --type slave) | sed 's/^/restartadd /'
GUEST
cat > "$W/link.sh" <<'GUEST'
# link <peer clid> <peer type>: what the log and the table say of the peer
echo "log-proto2 $(klog 'peer speaks DMSG_SPAN_PROTO_2')"
echo "log-conn-terminated $(klog 'CONN WAS TERMINATED')"
echo "spans-rx $(klog 'H2 +RXSPAN')"
echo "span-cl $(kl | sed -e '/H2 +RXSPAN/{:a' -e '/type=/!{N;s/\n\[[ 0-9.]*\] //;ba' -e '}' -e '}' | grep 'H2 +RXSPAN' | grep -c "cl=$1 .*type=$2")"
# +RXSPAN is upstream's print in five calls, the label in the first and the
# cluster id and type in later ones a concurrent print can split from it: the
# lines up to its type= are joined, and the label is read off its line alone
echo "span-cl-label $(kl | grep -c 'H2 +RXSPAN cmd=[0-9a-f]* (CL  *) cl=')"
echo "spantab $(kl | grep '^\[.*H2 SPANTAB' | tail -1 | sed 's/.*SPANTAB //')"
echo "threads $(threads)"
echo "keepalive-line $(klog 'HM2 peer silent')"
echo "conn-held $(klog 'reconnect held a second')"
GUEST
cat > "$W/down.sh" <<'GUEST'
# down: unmount, the leak scan, unload
# H2_WIRE_SLOTHOLD: CL mounted afresh, so its root alone holds a proxy on
# the connection's device; fsyncs of the root directory, each held in its
# read of the element's slot; a second dial, which ends the first link.
if [ "${1:-0}" != 0 ]; then
	umount $C && mount -t hammer2 -o ro /dev/vdb@CL $C || { echo "slothold remount failed"; exit 1; }
	H=/sys/module/hammer2/parameters/slot_hold_ms
	echo 1500 > $H || { echo "wire: COULD-NOT-RUN: the module has no slot_hold_ms" >&2; exit 2; }
	( i=0; while [ $i -lt 5 ]; do sync $C; echo "rc $?"; i=$((i + 1)); done > /tmp/h2wire.slot 2>&1 ) &
	n=0; until [ "$(klog 'hammer2: slot 1 held')" -ge 1 ] || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	/tmp/h2service dial $R --keys /tmp/h2keys $TA > /tmp/h2wire.dial4 2>&1; echo "slothold-dial-rc $?"
	wait
	echo 0 > $H
	echo "slothold-fsyncs $(grep -c '^rc 0' /tmp/h2wire.slot) of $(grep -c '^rc ' /tmp/h2wire.slot)"
	echo "slothold-holds $(klog 'hammer2: slot 1 held')"
	echo "slothold-freed-in-hold $(kl | awk '/hammer2: slot 1 held/ { h = 1; f = 0 } /H2 CDEV freed/ { if (h) f = 1 } /hammer2: slot 1 hold ended/ { if (h && f) n++; h = 0 } END { print n + 0 }')"
	echo "slothold-kasan $(klog 'BUG: KASAN')"
	echo "slothold-kasan-fsync $(kl | awk '/BUG: KASAN/ { r = 1 } r && /hammer2_vop_fsync/ { n++; r = 0 } /Allocated by task|Freed by task|The buggy address|=====/ { r = 0 } END { print n + 0 }')"
fi
# H2_WIRE_SNAPHOLD: the pass copying A's third set waits before it deletes
# its snapshot. redial: a second dial inside the wait, and then the end of
# the delete's own wait. unmount: nothing here; the unmounts below start
# inside the wait.
SHOLD=${2:-0}
if [ "$SHOLD" != 0 ]; then
	n=0; until [ "$(klog 'hammer2: snapshot delete held')" -ge 1 ] || [ $n -ge 600 ]; do sleep 0.2; n=$((n + 1)); done
	echo "snaphold-wait-ticks $n"
	if [ "$SHOLD" = redial ]; then
		/tmp/h2service dial $R --keys /tmp/h2keys $TA > /tmp/h2wire.dial5 2>&1; echo "snaphold-dial-rc $?"
		n=0; until [ "$(klog 'hammer2: snapshot freed hold ended')" -ge 1 ] || [ $n -ge 100 ]; do sleep 0.2; n=$((n + 1)); done
		echo "snaphold-end-ticks $n"
	fi
fi
# H2_WIRE_FREEHOLD: the connection device's queued free sleeps first, so
# the unmount that leaves nothing mounted comes to its counts ahead of it
FHOLD=${3:-0}
if [ "$FHOLD" != 0 ]; then
	echo 15000 > /sys/module/hammer2/parameters/cdevfree_hold_ms || { echo "wire: COULD-NOT-RUN: the module has no cdevfree_hold_ms" >&2; exit 2; }
	echo "freehold-armed $(cat /sys/module/hammer2/parameters/cdevfree_hold_ms)"
fi
if mountpoint -q $C; then umount $C || echo "umount CL failed"; fi
# With CL unmounted the element stays registered while ROOT holds the
# device, so a read-write mount of CL is the mount path's own refusal; a
# write on the read-only mount is the VFS's, and tests nothing of it.
# -w: without it mount(8) retries read-only on EROFS and returns 0.
# Under H2_LEASE (fourth argument lease) a read-write mount of a lease
# member runs an election, which at teardown would move the record the
# host reads from the images, so it is not made.
if [ "${4:-0}" = lease ]; then echo "rw-mount-rc skipped"; else
mount -w -t hammer2 /dev/vdb@CL $C 2>/dev/null; echo "rw-mount-rc $?"
fi
echo "log-mount-refused $(klog1 'read-write mount refused: a remote element')"
if mountpoint -q $C; then umount $C; fi
umount $R || echo "umount failed"
# The link on vdc outlives B's own device, whose unmount detaches the
# element before the PFS is freed; the link ends at vdc's unmount.
if mountpoint -q /mnt/h2k; then
	echo "vdb-gone-detached $(klog1 'remote element CL at clindex 1 detached')"
	echo "vdb-gone-threads $(threads)"
	umount /mnt/h2k || echo "umount vdc failed"
fi
# The counts below include the unmounts' own lines, read after the end
# marker that follows them.
sh /tmp/kmsg-stream.sh --end $K
echo "cdev-freed $(klog 'H2 CDEV freed')"
echo "counts-left $(kl | grep -c -E '[0-9]+ (modified )?(chain|inode|dio) left')"
echo "log-detached $(klog 'remote element CL at clindex 1 detached')"
echo "detached-why $(kl | grep 'remote element CL at clindex 1 detached' | sed 's/.*detached: //' | tr '\n' ' ')"
echo "spans-del $(klog 'H2 -RXSPAN')"
echo "spans-rx-end $(klog 'H2 +RXSPAN')"
echo "spantab-end $(kl | grep '^\[.*H2 SPANTAB' | tail -1 | sed 's/.*SPANTAB //')"
# the server's side of a peer's snapshot: a snapshot it could not take, and
# one a lost link left for it to delete, both printed unconditionally
echo "snap-peer-errors $(klog 'syncsnap: snapshot .* for a peer error')"
echo "snap-link-left $(klog 'snapshot .* left by the link deleted')"
# a SNAPDEL the relay renamed to a snapshot the link never took: the
# server deletes the link's own by cluster id, or (in the scratch control)
# the decoy by the peer's name
echo "snapdel-not-ours $(klog 'syncsnap: peer named .*, not this link')"
echo "snapdel-decoy-deleted $(klog 'syncsnap: peer deleted ZZ.decoy-snap')"
echo "snapdel-own-deleted $(klog 'syncsnap: peer deleted CL.h2sync-peer')"
# H2_WIRE_FREEHOLD, by the log's order: the free's hold begun before the
# last unmount's line of counts, and ended before it or not
if [ "$FHOLD" != 0 ]; then
	echo "freehold-holds $(klog 'hammer2: connection device free held')"
	kl | awk '
	    /hammer2: connection device free held/ { h = NR }
	    /hammer2: connection device free hold ended/ { e = NR }
	    /hammer2_kill_sb[^ ]*: after unmount:/ { u = NR; clean = /after unmount: 0 inode, 0 chain, 0 modified, 0 dio/ }
	    END {
		print "freehold-pending " (h && u > h ? 1 : 0)
		print "freehold-unmount " (e && e < u ? "waited" : "ahead")
		print "freehold-clean " (clean + 0)
	    }'
	echo "freehold-left $(kl | grep -c -E '[0-9]+ (modified )?(chain|inode|dio) left')"
	echo "freehold-reports $(kl | grep -c -E 'BUG:|KASAN|Oops|refcount_t|WARNING')"
fi
# H2_WIRE_SNAPHOLD, by the log's order from the first wait on: the link's
# end inside it, the delete's wait, and the device's free before, inside
# or after that second wait, with the time from the wait's end to the free
if [ "$SHOLD" != 0 ]; then
	echo "snaphold-holds $(klog 'hammer2: snapshot delete held') $(klog 'hammer2: snapshot freed held')"
	kl | awk -F'[][]' '
	    /hammer2: snapshot delete held/ && !h1 { h1 = 1; next }
	    !h1 { next }
	    /hammer2: snapshot delete hold ended/ && h1 == 1 { h1 = 2; next }
	    /detached: connection ended/ && h1 == 1 { ended++ }
	    /hammer2: snapshot freed held/ && !h2 { h2 = 1; next }
	    /hammer2: snapshot freed hold ended/ && h2 == 1 { h2 = 2; t2 = $2 + 0; next }
	    /H2 CDEV freed/ && fr == "" { fr = !h2 ? "before" : (h2 == 1 ? "inside" : "after"); tf = $2 + 0 }
	    END { printf "snaphold-ended-in-wait %d\nsnaphold-second-wait %d\nsnaphold-freed %s\nsnaphold-free-after-us %d\n",
		ended, h2 + 0, fr == "" ? "never" : fr, fr == "after" ? (tf - t2) * 1000000 : -1 }'
	echo "snaphold-refused $(klog 'syncsnap: delete CL.h2sync-src error 11')"
	echo "snaphold-unmount-deleted $(klog 'syncsnap: unmount deleted CL.h2sync-src error 0')"
	echo "snaphold-reports $(kl | grep -c -E 'BUG:|KASAN|Oops|refcount_t|WARNING')"
	echo "refuse-stale-deleted $(klog 'syncsnap: stale CL.h2sync-src deleted, left by a refused delete, error 0')"
	echo "refuse-cdev-freed $(klog 'H2 CDEV freed')"
	echo "refuse-left $(kl | grep -c -E '[0-9]+ (modified )?(chain|inode|dio) left')"
	echo "snaphold-report-in-delete $(kl | awk '/BUG:|refcount_t:/ { r = 1 } r && /hammer2_pfs_delete_byname/ { n++; r = 0 } /Allocated by task|Freed by task|The buggy address|=====|end trace/ { r = 0 } END { print n + 0 }')"
fi
# blocks read through a page-cache folio larger than the block, which
# read-ahead on the device mapping makes; a block then sits at its offset
# in the folio, not at the folio's start
echo "io-large-folios $(cat /sys/module/hammer2/parameters/io_large_folios 2>/dev/null)"
# A proxy is classed apart from the media's chains, at its level on the
# peer; on level 0, the super-root's class, a contended inode lock in the
# sync pass read as a cycle through the mount's order. The classes are
# listed until the unload, and a kernel without lockdep has no file.
if [ -r /proc/lockdep ]; then
	echo "lockdep-remote $(grep -o 'h2ch_remote_[a-z]*/[0-9]*' /proc/lockdep | sort -u | tr '\n' ' ')"
else
	echo "lockdep-remote no-lockdep"
fi
# a report dates its object by jiffies and the log by the printk clock;
# the two read together here map one onto the other
echo "clock $(grep -m1 '^jiffies:' /proc/timer_list 2>/dev/null) $(grep -m1 '^now at' /proc/timer_list 2>/dev/null)"
sleep 6
if echo scan > /sys/kernel/debug/kmemleak 2>/dev/null && echo scan > /sys/kernel/debug/kmemleak; then
	echo "kmemleak $(grep -c hammer2 /sys/kernel/debug/kmemleak)"
	# kept while the module is loaded, so its frames have names
	grep -q hammer2 /sys/kernel/debug/kmemleak && sed 's/^/kmemleak-report /' /sys/kernel/debug/kmemleak | head -400
else
	echo "kmemleak unusable"
fi
# hammer2's range as /proc/modules gives it before rmmod, its core text's
# base and its total size, so the scan after the unload counts its frames
# and not another module's; init text, freed after the load, is outside
# it. The size is added to the base's low half alone, since a base above
# INT64_MAX is past some shells' arithmetic, and a base printed as zero
# (kptr_restrict) or a size that carries leaves the range unread.
mrange=$(awk '$1 == "hammer2" { printf "%s %d\n", $6, $2 }' /proc/modules)
mb=${mrange% *}; ms=${mrange#* }; me=
case $mb in
0x00000000*|*[!0-9a-fx]*) ;;
0x????????????????)
	ml=$((0x${mb#0x????????} + ms))
	[ "$ms" -gt 0 ] && [ "$ml" -le 4294967295 ] && me=$(printf '%s%08x' "${mb%????????}" "$ml") ;;
esac
echo "kmemleak-unloaded-range ${mb:-none} ${me:-none}"
timeout 120 rmmod hammer2 && echo "rmmod ok"
# Scanned again after the unload, whose frames now print as addresses: an
# object a module global held and the unload never freed is a leak only
# from here. Each reading scans twice, since a scan greys an object whose
# checksum changed since the last one (mm/kmemleak.c, kmemleak_scan) and a
# new object's starts at ~0, so a leak is reported at its second scan.
# The scans wait out kmemleak's minimum age, 5 s, so an object the unload
# itself left is old enough to be reported.
sleep 6
if [ -z "$me" ]; then
	echo "kmemleak-unloaded unread"
elif echo scan > /sys/kernel/debug/kmemleak 2>/dev/null && echo scan > /sys/kernel/debug/kmemleak; then
	h2n=$(awk -v b="$mb" -v e="$me" '{ a = $1 "" } a ~ /^0x/ && a >= b && a < e' /sys/kernel/debug/kmemleak | wc -l)
	echo "kmemleak-unloaded $h2n"
	[ "$h2n" = 0 ] || sed 's/^/kmemleak-unloaded-report /' /sys/kernel/debug/kmemleak | head -200
fi
# Counted after the unload, whose own work (the connection device's free,
# the module's queues drained) can report too, from a stream shown alive by
# a line written after it.
sleep 2
echo "h2wire end of unload" > /dev/kmsg
echo "klog-alive $(klog 'h2wire end of unload')"
# every snapshot this side took, by whether the root it copied was its
# element's as last flushed (a power-cut guest's first boot is in its
# precut klog, not counted here)
echo "snap-blockset-equal $(kl | grep -c 'syncsnap: snapshot .* blockset equal')"
echo "snap-blockset-stale $(kl | grep -c 'syncsnap: snapshot .* blockset stale')"
echo "snap-targets-taken $(kl | grep -c 'syncsnap: target .* taken')"
# taken targets with their own print, as cluster-sync.sh reads them
echo "snap-target-prints $(kl | awk '/syncsnap: snapshot [^ ]*\.h2sync-tgt blockset (equal|stale)/ { p = 1 } /syncsnap: target/ { if ($NF == "taken" && p) n++; p = 0 } END { print n + 0 }')"
# the connection device's balance of the blocks its frames carried, printed
# at its free: copied must equal framed plus replaced plus dropped plus
# diofreed plus devfreed, or a block was lost between two hands
echo "cdev-blocks $(kl | grep 'H2 CDEV freed: blocks' | tail -1 | sed 's/.*blocks //')"
# A lockdep table that fills turns lockdep off and says BUG; that is the
# guest kernel's table size (the KASAN build keeps the default, 2^15), not
# a report on the subject, so it is counted apart and named in the check,
# which it still fails: lockdep checks nothing for the rest of that run.
# The read-only gate's control enables emergency mode itself, and the
# carried ioctl says so in a line holding the word WARNING; that line is
# the harness's own act, not a report, so it is dropped by its full text.
echo "kernel-warnings $(kl | grep -v -e 'MAX_LOCKDEP_ENTRIES too low' -e 'hammer2_ioctl_emerg_mode: WARNING: Emergency mode enabled' | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops|circular locking|possible recursive|enqueued on deprecated workqueue')"
echo "lockdep-saturated $(klog 'MAX_LOCKDEP_ENTRIES too low')"
# the connection device's own refusals, warnings by design
echo "conn-warnings $(kl | grep 'WARNING' | grep -c -E 'hammer2_io_getblk_conn|hammer2_io\.c:')"
# after the run's last read, so a read that waited out its 30 s is refused
sh /tmp/kmsg-stream.sh --end $K
echo "threads-final $(threads)"
sh /tmp/kmsg-stream.sh --stop
GUEST
cat > "$W/tls.sh" <<'GUEST'
# tls <check|key ROLE IDENTITY|cap PORT|wait|stat|down>: kernel TLS on the
# link, provisioned as cluster-dmsg.sh's H2_DMSG_TLS=1 provisions one
# guest. check: what a handshake needs, COULD-NOT-RUN on any lack. key:
# the PSK read from stdin into ring hammer2-tls under @u, with the
# permissions tlshd needs to read it from its own session, read back from
# a session that reaches no ring, and the dial's arguments into
# /run/h2tls/args. Every file of this mode lives in /run/h2tls, made fresh
# by key with mode 700 under root's /run, so no other user can place one
# there, and each is read back in the shape written. cap: a capture of this guest's end of the relay's
# port. wait: the link's outcome line, bounded past the intake's 10 s.
# stat: what crossed and what the handshake left, read with the link up.
# down: the ring unlinked.
TL=/var/log/tlshd/current
CONF=/etc/tlshd/config; [ -e /etc/tlshd.conf ] && CONF=/etc/tlshd.conf
cnr() { echo "wire: COULD-NOT-RUN: $*"; exit 2; }
tstat() { v=$(awk -v k=$1 '$1 == k { print $2 }' /proc/net/tls_stat 2>/dev/null); echo "${v:--1}"; }
TD=/run/h2tls
tlog() { t0=$(cat $TD/tl0 2>/dev/null); case $t0 in ''|*[!0-9]*) t0=0;; esac; tail -n +$(( t0 + 1 )) $TL | grep -cE "Handshake (with .*|request) $1"; }
# Byte-aligned matches inside one packet, over the bytes tcpdump -x prints from
# the IP header on, and not the file's, whose record headers hold times: .018482 s
# reads "32 48 00 00". A second argument asks for a dmsg header's zero word at byte
# 56 too: ciphertext holds four given bytes by chance once in 4 GiB, and a run of
# 150 MB did. An unreadable capture is "unread", and every check on it fails.
ccount() {
	tcpdump -nn -x -r $TD/cap.pcap > $TD/cap.hex 2>/dev/null || { echo unread; return; }
	awk -v z="${2:-}" -v p="$(echo "$1" | tr -d ' ')" '
		function n(s,  i, k, c) { c = 0; k = 1; while ((i = index(substr(s, k), p)) > 0) { if ((k + i) % 2 == 0 && (!z || substr(s, k + i + 111, 8) == "00000000")) c++; k += i } return c }
		$1 ~ /^0x[0-9a-f]+:$/ { for (j = 2; j <= NF; j++) s = s $j; next }
		{ t += n(s); s = "" }
		END { print t + n(s) }' $TD/cap.hex
}
case $1 in
check)
	up=
	for p in $(pgrep -x tlshd); do
		[ "$(ps -o comm= -p "$(ps -o ppid= -p $p | tr -d ' ')")" = s6-supervise ] && up=$p
	done
	[ "$(grep -c ' handshake_req_alloc$' /proc/kallsyms)" = 1 ] || cnr "H2_WIRE_TLS needs a kernel with the handshake upcall"
	[ -n "$up" ] || cnr "no tlshd running as a child of s6-supervise"
	ll=$(awk -F= '/^\[/ { s = $0 } s == "[debug]" && $1 ~ /^[ \t]*loglevel[ \t]*$/ { gsub(/[ \t]/, "", $2); print $2 }' $CONF | tail -1)
	[ "${ll:-0}" -ge 1 ] 2>/dev/null || cnr "$CONF [debug] loglevel is '${ll:-unset}', below 1, so tlshd writes no completion line"
	[ -r $TL ] || cnr "no tlshd log at $TL"
	modprobe nvme-keyring || cnr "modprobe nvme-keyring failed"
	command -v keyctl >/dev/null 2>&1 || cnr "no keyctl"
	echo "tls-tlshd $up loglevel $ll"
	echo "tls-timeout-ms $(cat /sys/module/hammer2/parameters/cluster_tls_timeout_ms)"
	;;
key)
	read -r psk
	[ "${#psk}" = 64 ] || cnr "the key step read no 64-digit payload on stdin"
	rm -rf $TD && mkdir -m 700 $TD || cnr "$TD could not be made"
	ring=$(keyctl newring hammer2-tls @u) && keyctl setperm $ring 0x3f1b0000 || cnr "the keyring could not be made"
	echo $ring > $TD/ring
	k=$(printf %s "$psk" | keyctl padd psk "$3" $ring) && keyctl setperm $k 0x3f0b0000 || cnr "the key could not be made"
	[ "$(keyctl session - keyctl pipe $k 2>/dev/null)" = "$psk" ] || cnr "key $k does not read back from a session that reaches no ring"
	wc -l < $TL > $TD/tl0
	if [ "$2" = server ]; then echo "--tls-role server --tls-keyring $ring --tls-key $k"
	else echo "--tls-role client --tls-key $k"; fi > $TD/args
	echo "tls-key $2 ring $ring key $k identity $3 read=ok"
	;;
key2)	# a second key in the same ring, for H2_WIRE_SNAPHOLD=newkey's dial
	read -r psk
	[ "${#psk}" = 64 ] || cnr "the key2 step read no 64-digit payload on stdin"
	ring=$(cat $TD/ring 2>/dev/null)
	case $ring in ''|*[!0-9]*) cnr "no ring from the key step";; esac
	k=$(printf %s "$psk" | keyctl padd psk "$3" $ring) && keyctl setperm $k 0x3f0b0000 || cnr "the second key could not be made"
	[ "$(keyctl session - keyctl pipe $k 2>/dev/null)" = "$psk" ] || cnr "key $k does not read back from a session that reaches no ring"
	if [ "$2" = server ]; then echo "--tls-role server --tls-keyring $ring --tls-key $k"
	else echo "--tls-role client --tls-key $k"; fi > $TD/args2
	echo "tls-key2 $2 key $k identity $3 read=ok"
	;;
cap)
	command -v tcpdump >/dev/null 2>&1 || cnr "no tcpdump on the guest"
	[ -d $TD ] || mkdir -m 700 $TD || cnr "$TD could not be made"
	rm -f $TD/cap.pcap $TD/cap.err
	setsid -f sh -c "echo \$\$ > $TD/cap.pid; exec tcpdump -i any -U -w $TD/cap.pcap 'tcp port $2' </dev/null >/dev/null 2>$TD/cap.err"
	n=0; until grep -q listening $TD/cap.err 2>/dev/null || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	echo "tls-cap-listening $(grep -c listening $TD/cap.err 2>/dev/null)"
	;;
wait)
	n=0
	until [ $(( $(klog 'cluster link handed to the message threads') + $(klog 'cluster link refused:') )) -ge 1 ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	echo "tls-wait-tenths $n"
	;;
stat)
	# signalled only as the capture this mode started: a number whose
	# process is tcpdump
	pid=$(cat $TD/cap.pid 2>/dev/null)
	case $pid in ''|*[!0-9]*) pid=;; esac
	[ -n "$pid" ] && [ "$(cat /proc/$pid/comm 2>/dev/null)" = tcpdump ] && kill -INT $pid 2>/dev/null && timeout 5 tail --pid=$pid -f /dev/null
	echo "tls-cap-bytes $(wc -c < $TD/cap.pcap 2>/dev/null || echo 0)"
	echo "tls-cap-magic $(ccount '32 48 00 00' hdr)"
	echo "tls-cap-appdata $(ccount '17 03 03')"
	echo "tls-handed $(klog 'cluster link handed to the message threads')"
	# the intake's own lines, "refused:"; a refused span or snapshot is
	# "refused a", and the pass reads those
	echo "tls-refused $(klog 'cluster link refused:')"
	echo "tls-refused-line $(kl | grep -m1 'cluster link refused:' | sed 's/.*cluster link refused: //')"
	echo "tls-hs-ok $(tlog succeeded)"
	echo "tls-hs-failed $(tlog failed)"
	echo "tls-txsw $(tstat TlsCurrTxSw)"
	echo "tls-rxsw $(tstat TlsCurrRxSw)"
	;;
down)
	r=$(cat $TD/ring 2>/dev/null)
	case $r in ''|*[!0-9]*) r=;; esac
	[ -z "$r" ] || keyctl unlink $r @u >/dev/null 2>&1
	rm -f $TD/args $TD/args2 $TD/ring
	echo "tls-down 1"
	;;
esac
GUEST
to_scripts() {	# to_scripts <ssh>
	scp -q "$W/common.sh" "$W/clmode.awk" "$W/setup.sh" "$W/fill.sh" "$W/lone.sh" "$W/reg.sh" "$W/walks.sh" "$W/prune.sh" "$W/ro.sh" "$W/pass.sh" "$W/read.sh" "$W/dial.sh" "$W/link.sh" "$W/down.sh" "$W/stale.sh" "$W/redial.sh" "$W/hold.sh" "$W/newkey.sh" "$W/refuse.sh" "$W/refuse2.sh" "$W/refusecut.sh" "$W/abort.sh" "$W/late.sh" "$W/join.sh" "$W/lease.sh" "$W/cut.sh" "$W/restart.sh" "$W/srcgate.sh" "$W/tls.sh" script/kmsg-stream.sh "$1:/tmp/" || {
		echo "wire: COULD-NOT-RUN: copy to $1 failed" >&2; exit 2; }
}
to_scripts "$SA"
to_scripts "$SB"
phase() {	# phase <A|B> <script> [args]: run it on that guest, keep its output
	side=$1; script=$2; shift 2
	case $side in A) s=$SA;; B) s=$SB;; esac
	$RUN "$s" ". /tmp/common.sh; . /tmp/$script" "$@" > "$W/$side-$script.out" 2>&1
	rc=$?
	sed "s/^/$side /" "$W/$side-$script.out" >> "$W/out"
	if [ "$rc" = 2 ] || command grep -q "COULD-NOT-RUN" "$W/$side-$script.out"; then
		command grep -m1 "COULD-NOT-RUN" "$W/$side-$script.out" >&2 || echo "wire: COULD-NOT-RUN: $side $script exited 2 without a reason" >&2
		guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2
	fi
	[ "$rc" = 0 ] || { echo "wire: $side $script ended rc=$rc:" >&2; sed 's/^/  guest: /' "$W/$side-$script.out" >&2; }; [ -s "$W/$side-$script.out" ] || echo "wire: $side $script printed nothing" >&2
	return $rc
}
val() {	# val <A|B> <name>
	sed -n "s/^$1 $2 //p" "$W/out" | head -1
}
num() { case "$1" in ''|*[!0-9-]*) echo "$2";; *) echo "$1";; esac; }
nval() {	# nval <A|B> <name>: how many lines carry it, with or without a value
	grep -c -E "^$1 $2( |$)" "$W/out"
}
: > "$W/out"
adecoy=; [ "$SNAPDEL" = 0 ] || adecoy=ZZ.decoy-snap; [ "$SRCGATE" = 0 ] || adecoy=srcgate	# one control a run
phase A setup.sh master 0 $([ "$LEASE" = 0 ] && echo 1 || echo 0) $adecoy || { guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
[ "$SRCGATE" = 0 ] || phase A srcgate.sh
clid=$(val A clid)
[ -n "$clid" ] || { echo "wire: COULD-NOT-RUN: A's CL has no cluster id" >&2; guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
phase B setup.sh $([ "$LEASE" = 0 ] && echo slave || echo bmaster) "$clid" $({ [ "$PASSREFUSE" = control ] || [ "$LEASE" != 0 ]; } && echo 0 || echo 1) $([ "$JDISK" = 1 ] && echo jdisk) || { guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
# the join disk as B left it, unmounted, copied for A and attached there
# unopened; only L's copy is ever mounted
if [ "$JDISK" = 1 ]; then
	cp --sparse=always "$FIXDIR/wire-j.img" "$FIXDIR/wire-ja.img" || { echo "wire: COULD-NOT-RUN: the join disk was not copied for A" >&2; guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
	attach "$GA" "$FIXDIR/wire-ja.img" vdc
fi
[ -z "$WALKS" ] || phase B walks.sh "$WALKS"
[ "$PRUNE" = 0 ] || { phase B prune.sh slave && phase A prune.sh master; } || { guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
# H2_LEASE: no tree on A and no lone mount, B's CL being a MASTER
[ "$LEASE" != 0 ] || phase A fill.sh $({ [ "$POWER" = 1 ] || [ "$PRUNE" != 0 ]; } && echo bulk) $([ "$SEEKTIME" = 1 ] && echo seektime)
[ "$LEASE" != 0 ] || phase B lone.sh
# H2_LEASE: both CLs mounted before the dial, so each side's registration
# reads the other's root; an unmounted PFS's root is refused, and the
# span is then left monitored with no element registered
[ "$LEASE" = 0 ] || { phase A lease.sh mount; phase B lease.sh mount $([ "$LEASE" = rodev ] && echo rodev "$clid" "$HOST_ADDR" "$PORT"); }
# H2_LEASE: H and L named by raw pfs_fsid, read from the mounts above,
# fixed at each CL's creation and so known before the dial.
# rawid turns the utility's uuid string into the bytes the kernel compares:
# its first three fields byte-reversed, the rest as printed.
rawid() {
	printf '%s\n' "$1" | tr 'A-F' 'a-f' | awk -F- 'NF == 5 && length($1) == 8 && length($2) == 4 && length($3) == 4 && length($4) == 4 && length($5) == 12 {
		r = ""; for (i = 7; i >= 1; i -= 2) r = r substr($1, i, 2)
		print r substr($2, 3, 2) substr($2, 1, 2) substr($3, 3, 2) substr($3, 1, 2) $4 $5 }'
}
LH=; LL=
if [ "$LEASE" != 0 ]; then
	fa=$(rawid "$(val A lease-fsid)"); fb=$(rawid "$(val B lease-fsid)")
	if [ -n "$fa" ] && [ -n "$fb" ] && [ "$fa" != "$fb" ]; then
		LL=$(awk -v a="$fa" -v b="$fb" 'BEGIN { print (a "" < b "") ? "A" : "B" }')
		LH=A; [ "$LL" = A ] && LH=B
	fi
	echo "H lease-low ${LL:-unread} high ${LH:-unread}" >> "$W/out"
fi
# joinpre: the join disk opened on L before the rows, so its MASTER joins
# L's CL while L is no member yet
[ "$LEASE" != joinpre ] || [ -z "$LL" ] || phase $LL lease.sh jopen jp $([ "$LL" = A ] && echo h2wireja || echo h2wirej)
if [ "$TLS" = 1 ]; then
	# the payload lives in these variables and the ssh pipes alone
	PSK=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n'); PSKB=$PSK
	[ "$TLSWRONG" = 0 ] || PSKB=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')
	TLSID=hammer2-psk-$(od -An -N4 -tx1 /dev/urandom | tr -d ' \n')
	phase A tls.sh check
	phase B tls.sh check
	echo "$PSK" | { phase A tls.sh key server "$TLSID"; } || { guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
	echo "$PSKB" | { phase B tls.sh key client "$TLSID"; } || { guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
	[ "$LCUT" = 1 ] || { PSK= PSKB=; }
fi
[ "$RAW" = 0 ] || { phase A tls.sh cap "$PORT"; phase B tls.sh cap "$PORT"; }
phase A dial.sh "$clid" "$HOST_ADDR" "$PORT" rw $([ "$LEASE" = 0 ] && echo slavepeer) $([ "$LEASE$HEALTHY$LL" = healthysharedA ] && echo early)
phase B dial.sh "$clid" "$HOST_ADDR" "$PORT" $({ [ "$LEASE" != 0 ] || { [ "$PASS" = 1 ] && [ -z "$CUT" ]; }; } && echo rw || echo ro) $([ "$ADMIT" = 0 ] || echo noadmit) $([ "$LINKDEV" = 1 ] && echo linkdev) $([ "$LEASE" = rodev ] && echo rowmade) $([ "$LEASE$HEALTHY$LL" = healthysharedB ] && echo early)
[ "$TLS" = 0 ] || { phase A tls.sh wait; phase B tls.sh wait; }
sleep 3
BT=3; [ "$LEASE" = 0 ] || BT=6	# B's CL a SLAVE, or under H2_LEASE a MASTER
phase A link.sh "$clid" $BT	# A sees B's CL
phase B link.sh "$clid" 6	# B sees A's MASTER CL
phase B reg.sh "${H2_WIRE_DELAY:-0}"
[ "$LEASE" = 0 ] || phase A reg.sh "${H2_WIRE_DELAY:-0}"	# and A of B's, both being masters
if [ "$SNAPROUTE" = control ] || [ "$PASSREFUSE" = control ]; then PASSES=first
elif [ "$PASS" = 1 ]; then PASSES=full; else PASSES=none; fi
[ -n "$CUT" ] && PASSES=cut
[ "$POWER" = 1 ] && PASSES=power
# The power cut: the cut guest's log kept up to the cut, its power cut with
# no sync, and its image read here while it is down; then, once the
# survivor has ended its side, a new relay on the port and the guest booted
# again on what the cut left.
if [ "$CUT" = slave ]; then cg=$GB cs=$SB cl=b; else cg=$GA cs=$SA cl=a; fi
ci=$FIXDIR/wire-$cl.img
power_cut() {
	# A verdict that did not come back, or a klog that did not, is a stream
	# line that is not whole: the counts below would read 0 from nothing.
	pcv=$($RUN "$cs" 'sh /tmp/kmsg-stream.sh --end /tmp/h2wire.klog' 2>/dev/null)
	case "$pcv" in "stream "*) ;; *) pcv="stream COULD-NOT-READ: no verdict from $cs" ;; esac
	scp -q "$cs:/tmp/h2wire.klog" "$FIXDIR/wire-run-$stamp-$cl-precut.klog" 2>/dev/null ||
		pcv="stream COULD-NOT-READ: the precut klog was not copied from $cs"
	echo "H cut-precut-$pcv" >> "$W/out"
	$VIRSH destroy "$cg" >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: $cg did not stop" >&2; guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
	"$FSCK" "$ci" > "$FIXDIR/wire-run-$stamp-fsck-cut.txt" 2>&1; echo "H cut-fsck-rc $?" >> "$W/out"
	"$HAMMER2" -v show "$ci" > "$W/show.cut" 2>/dev/null
	{ echo "H cut-image-tgt $(grep -c 'filename "CL.h2sync-tgt"' "$W/show.cut")"
	  echo "H cut-image-peer $(grep -c 'filename "CL.h2sync-peer"' "$W/show.cut")"
	  echo "H cut-image-bulk $(grep -c 'filename "b[0-9]' "$W/show.cut")"
	  echo "H cut-precut-updates $(grep -c 'syncthr: update inode' "$FIXDIR/wire-run-$stamp-$cl-precut.klog" 2>/dev/null)"
	  echo "H cut-precut-verdicts $(grep -c -E 'syncsnap: (verified|newer|unverified|interrupted) clindex' "$FIXDIR/wire-run-$stamp-$cl-precut.klog" 2>/dev/null)"
	  echo "H cut-precut-hm2 $(grep -c 'hammer2: HM2 ' "$FIXDIR/wire-run-$stamp-$cl-precut.klog" 2>/dev/null)"
	  echo "H cut-precut-warnings $(grep -v 'MAX_LOCKDEP_ENTRIES too low' "$FIXDIR/wire-run-$stamp-$cl-precut.klog" 2>/dev/null | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops|circular locking|possible recursive|enqueued on deprecated workqueue')"; } >> "$W/out"
}
# For the plaintext link alone: a rebooted guest has lost its keyring, and
# neither this nor restart.sh provisions its key again, so the raw relay
# refuses every H2_WIRE_CUT.  Under TLS the lease cells cut instead, a
# guest through elcut_boot() and the link by relink's hang-up.
power_on() {
	kill "$RELAY_PID" 2>/dev/null; wait "$RELAY_PID" 2>/dev/null; RELAY_PID=
	relay_start "$FIXDIR/wire-run-$stamp-2.trace"
	$VIRSH domblklist "$cg" --inactive 2>/dev/null | grep -qw vdb || $VIRSH attach-disk "$cg" "$ci" vdb --targetbus virtio --config >/dev/null 2>&1 &&
	    $VIRSH start "$cg" >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: $cg did not start again on $ci" >&2; guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
	wait_ssh "$cg" "$cs"; to_guest "$cg" "$cs"; to_scripts "$cs"
}
# H2_LEASE=elcut's cut of L: its log kept up to the cut, its guest
# destroyed with no sync, its image's rows and fsck read while it is down;
# then the guest booted again on what the cut left with its key provisioned
# again as the setup did, since a booted guest has lost its keyring and
# would otherwise redial in plaintext
ecg=; ecs=; ecl=; ecsd=
elcut_cut() {	# elcut_cut [side]: L's guest, or that side's
	ecsd=${1:-$LL}
	case $ecsd in A) ecg=$GA ecs=$SA ecl=a;; *) ecg=$GB ecs=$SB ecl=b;; esac
	pcv=$($RUN "$ecs" 'sh /tmp/kmsg-stream.sh --end /tmp/h2wire.klog' 2>/dev/null)
	case "$pcv" in "stream "*) ;; *) pcv="stream COULD-NOT-READ: no verdict from $ecs" ;; esac
	scp -q "$ecs:/tmp/h2wire.klog" "$FIXDIR/wire-run-$stamp-$ecl-precut.klog" 2>/dev/null ||
		pcv="stream COULD-NOT-READ: the precut klog was not copied from $ecs"
	echo "H ec-precut-$pcv" >> "$W/out"
	$VIRSH destroy "$ecg" >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: $ecg did not stop" >&2; guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
	ecv=$FIXDIR/wire-run-$stamp-vol-cut.txt
	python3 -I "$(dirname "$0")/h2-voldata.py" "$FIXDIR/wire-$ecl.img" > "$ecv" 2>&1; echo "H ec-vol-rc $?" >> "$W/out"
	"$FSCK" "$FIXDIR/wire-$ecl.img" > "$FIXDIR/wire-run-$stamp-fsck-cut.txt" 2>&1; echo "H ec-fsck-rc $?" >> "$W/out"
	ecr=$(rawid "$(val A lease-clid)")
	{ echo "H ec-rows $(grep "^row .* clid $ecr " "$ecv" | sed 's/.* term \([0-9]*\) data_term \([0-9]*\) held \([0-9]*\) cut \(0x[0-9a-f]*\) .*/term \1 data_term \2 held \3 cut \4/' | sort | uniq -c | tr -s ' ' | tr '\n' ';')"
	  echo "H ec-precut-warnings $(grep -v 'MAX_LOCKDEP_ENTRIES too low' "$FIXDIR/wire-run-$stamp-$ecl-precut.klog" 2>/dev/null | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops|circular locking|possible recursive|enqueued on deprecated workqueue')"; } >> "$W/out"
}
elcut_boot() {
	if $VIRSH domblklist "$ecg" --inactive 2>/dev/null | grep -qw vdb; then
		$VIRSH start "$ecg" >/dev/null 2>&1 || { echo "wire: COULD-NOT-RUN: $ecg did not start again on its cut image" >&2; guest_off "$GA" "$SA"; guest_off "$GB" "$SB"; exit 2; }
	else
		attach "$ecg" "$FIXDIR/wire-$ecl.img"
	fi
	wait_ssh "$ecg" "$ecs"; to_guest "$ecg" "$ecs"; to_scripts "$ecs"
	# tlshd is a service of the boot, up some seconds after ssh
	n=0; until $SSH "$ecs" 'pgrep -x tlshd' >/dev/null 2>&1 || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done
	phase $ecsd lease.sh boot lb "$(val $ecsd fa-debug)" && phase $ecsd tls.sh check &&
	if [ "$ecsd" = A ]; then echo "$PSK" | { phase A tls.sh key server "$TLSID"; }
	else echo "$PSKB" | { phase B tls.sh key client "$TLSID"; }; fi
	rc=$?; PSK= PSKB=
	return $rc
}
# A protocol cell's fault: the relay's line for it, a mark in B's log at
# once, then 10 s, or 60 s for late's next scanall call, for B's own end
# of the link, which only a check on B makes; failing it the relay hangs
# the pair up, as nothing else would end a link left up, except under the
# control, whose link is read up.
fault_wait() {
	tr=$FIXDIR/wire-run-$stamp.trace
	n=0; until grep -q " $FAULT t=" "$tr" || [ $n -ge 2400 ]; do sleep 0.1; n=$((n + 1)); done
	echo "H fault-wait-ms $((n * 100))" >> "$W/out"
	t0=$(date +%s%N)
	grep -q " $FAULT t=" "$tr" && phase B cut.sh mark
	lim=10000; [ "$CUT" = late ] && lim=60000
	beof() { awk -v f=" $FAULT t=" 'index($0, f) { s = 1 } s && /^B eof / { n++ } END { print n + 0 }' "$tr"; }
	until [ "$(beof)" -ge 1 ] || [ $(( ($(date +%s%N) - t0) / 1000000 )) -ge $lim ]; do sleep 0.1; done
	if [ "$(beof)" -ge 1 ]; then first=eof; else first=timeout
		# withdraw's link is read up on B before the relay ends it
		[ "$CUT" != withdraw ] || phase B cut.sh live
		[ "$SEQ" = control ] || kill -USR1 "$RELAY_PID"; fi
	echo "H fault-first $first" >> "$W/out"
	echo "H fault-first-ms $(( ($(date +%s%N) - t0) / 1000000 ))" >> "$W/out"
}
# The cut: B dialed with its device read-only, so no pass runs before the
# readings above and CL's mount, which a cut would otherwise race (a pass
# starts at the thread's next 5 s tick after the registration and the cut
# falls 1 to 2 s into it); B's ROOT remounted read-write starts the pass.
# Then where the cut fell, and A's snapshot before any dial; the cell dials
# A and then B, and the resumed pass is read as a plain one is.
# a wrong key leaves no link, so nothing is read over one
[ "$TLSWRONG" = 1 ] || [ "$LEASE" != 0 ] || { phase B ro.sh && case $PASSES in
	cut)	phase B cut.sh go && { [ "$PROTO" = 0 ] || fault_wait; } &&
		if [ "$SEQ" = control ]; then phase B cut.sh up && phase B cut.sh hm2
		elif [ "$CLOSEWAIT" = control ]; then phase B cut.sh oops; else
		phase B cut.sh wait && { [ "$PROTO" = 0 ] || phase B cut.sh hm2; } && phase A cut.sh peer &&
		{ [ "$CUT" = control ] || { phase A redial.sh && phase A cut.sh peer after && phase B cut.sh redial &&
		    phase B pass.sh 1 && phase B cut.sh resumed && phase B prune.sh idle && phase A fill.sh more && phase B pass.sh more "$(val B pass-snap-deleted)"; }; }; fi;;
	full)	phase B pass.sh $([ "$RETYPE" = 1 ] && echo 2 || echo 1) && phase B prune.sh idle &&
		{ [ "$PRUNE" != veto ] || phase A prune.sh hook; } &&
		phase A fill.sh more && phase B pass.sh more "$(val B pass-snap-deleted)" $([ "$RETYPE" = 2 ] && echo 2 || echo 1) &&
		{ [ "$PRUNE" = 0 ] || { phase B prune.sh read && phase A prune.sh read; }; } &&
		{ [ "$STALE" = 0 ] || { phase B stale.sh down && phase A redial.sh && phase B stale.sh up && phase A fill.sh stale; }; };;
	first)	phase B pass.sh first;;
	power)	phase B cut.sh go && phase B cut.sh arm "$(val B cut-update-base)" "$DEPTH" && power_cut &&
		if [ "$CUT" = master ]; then
			phase B cut.sh silent && phase B cut.sh wait && power_on &&
			    phase A restart.sh master "$clid" "$HOST_ADDR" "$PORT" && phase A restart.sh dial && phase B cut.sh redial
		else
			phase A cut.sh silent && phase A cut.sh peer && power_on &&
			    phase B restart.sh slave "$clid" "$HOST_ADDR" "$PORT" && phase A redial.sh && phase A cut.sh peer after &&
			    phase B restart.sh dial slave && phase B ro.sh
		fi && phase B pass.sh 1 && phase B cut.sh resumed &&
		{ [ "$CUT" = slave ] || phase A cut.sh peer after; } &&
		phase A fill.sh more && phase B pass.sh more "$(val B pass-snap-deleted)";;
	*)	true;;
esac && [ "$CUT" != control ] && [ "$SEQ" != control ] && [ "$CLOSEWAIT" != control ] && phase B read.sh "$STALL" "${END:-0}" "$SILENCE" "$([ "$ROGATE" = 0 ] && echo 0 || echo rogate)" "$DETACHWRITE" "$UNCLOSED"; }
# what crossed, read with the link still up, so kTLS's counts are the link's;
# under H2_LEASE before the cells, since down ends the link
[ "$RAW" = 0 ] || { phase A tls.sh stat; phase B tls.sh stat; }
# H2_LEASE: the cell, on H and L as named before the dial
if [ "$LEASE" != 0 ]; then
	[ -n "$LL" ] && case $LEASE in
	elect)	phase $LH lease.sh elect h1 && phase $LL lease.sh elect l1 &&
		    phase $LH lease.sh elect h2 && phase $LL lease.sh elect l2;;
	down)	phase B lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase B lease.sh cut "$(num "$(val B lease-detach-base)" 0)" &&
		    phase B lease.sh elect d1 && phase B lease.sh elect d2 && phase B lease.sh elect d3;;
	gap)	phase $LH lease.sh grant 65536 && phase $LH lease.sh grant 65537 &&
		    phase $LL lease.sh elect g1;;
	gone)	phase $LL lease.sh gone && [ "$(val $LL gone-remount-rc)" = 0 ] &&
		    phase $LL lease.sh elect gone2;;
	mount)	phase $LL lease.sh ackoff && phase $LL lease.sh rw lm && phase $LL lease.sh write lw && phase $LH lease.sh rw hm;;
	renew)	phase $LL lease.sh rw lm && sleep 30 &&
		    phase $LL lease.sh renew r1 && phase $LH lease.sh renew r1 &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
		    phase $LL lease.sh renew r2 && phase $LH lease.sh renew r2 && sleep 10 &&
		    phase $LL lease.sh renew r3 && phase $LH lease.sh renew r3 &&
		    phase $LL lease.sh lapsew lw;;
	wait)	phase $LL lease.sh rw lm && sleep 30 &&
		    phase $LL lease.sh renew r1 && phase $LH lease.sh renew r1 && phase $LL lease.sh ro lo &&
		    if [ "$WAITARM" = open ]; then
			phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
			    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
			    if [ "$LH" = A ]; then phase A lease.sh reopen dc && phase B lease.sh dial dl
			    else phase A lease.sh dial dl && phase B lease.sh reopen dc; fi &&
			    phase $LL lease.sh rw lw reg
		    else phase $LL lease.sh rw lw; fi &&
		    phase $LH lease.sh wtimes wt;;
	lapse)	if [ "$LAPSE" = grant ]; then
			phase $LH lease.sh rhold 30000 rh && phase $LL lease.sh rw lm && phase $LL lease.sh hold lh &&
			    phase $LL lease.sh renew r1 && sleep 40
		else
			phase $LL lease.sh rw lm && phase $LL lease.sh hold lh && sleep 30 && phase $LL lease.sh renew r1 &&
			    phase $LH lease.sh rhold 13000 rh && sleep 22
		fi &&
		    phase $LL lease.sh renew r2 && phase $LL lease.sh lapsew lw && phase $LL lease.sh down ld &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)";;
	nolink)	phase B lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase B lease.sh cut "$(num "$(val B lease-detach-base)" 0)" && phase B lease.sh rw bn;;
	restart) phase $LL lease.sh ackoff && phase $LL lease.sh rw lm &&phase $LL lease.sh umount lu && phase $LH lease.sh rw hr &&
		    phase $LL lease.sh rwmount lr && phase $LL lease.sh write lw;;
	replica) phase $LL lease.sh ackoff && phase $LL lease.sh rw lm &&phase $LL lease.sh write lw && phase $LL lease.sh write lw2 &&
		    phase $LH lease.sh read hr1 lw && phase $LL lease.sh bglive lb && phase $LH lease.sh live hv 10 && phase $LL lease.sh bgend lb && phase $LL lease.sh pending lp && phase $LH lease.sh live hw 4 live-d &&
		    phase $LL lease.sh churn lx 14 && phase $LH lease.sh param hy rload_hold_ms 200 && phase $LH lease.sh crowd hx 10 && phase $LH lease.sh param hz rload_hold_ms 0 && phase $LL lease.sh bgend lx && phase $LH lease.sh asked hr &&
		    phase $LH lease.sh snap ce && phase $LH lease.sh waitver he "$(num "$(val $LH ce-ver0)" 0)" &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" && phase $LH lease.sh read hr2 lw2;;
	rodev)	true;;
	idle)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    phase $LH lease.sh idle ci $([ "$LIVE" = 1 ] && echo live) &&
		    phase $LL lease.sh ackms 10000 && phase $LL lease.sh clean cf lw $([ "$ACKIDLE" = 1 ] && echo idleoff) &&
		    phase $LH lease.sh own ow lw && phase $LH lease.sh own oh lw 5000 && phase $LL lease.sh write lo &&
		    phase $LH lease.sh ownend oh && phase $LH lease.sh own on lo &&
		    { [ "$SNAPIOC" = 0 ] || phase $LL lease.sh iocsnap si; } &&
		    { [ "$FROZEN" = 0 ] || { phase $LH lease.sh mark fm && { [ "$FROZEN" != ctl ] || phase $LH lease.sh thrfreeze 1; } &&
		    if [ "$FROZEN" = replica ]; then phase $LL lease.sh dirty fz && phase $LH lease.sh frozen fz nowrite; else phase $LL lease.sh frozen fz; fi &&
		    phase $LH lease.sh since fs "$(num "$(val $LH fm-beg0)" 0)" "$(num "$(val $LH fm-ver0)" 0)" &&
		    { [ "$FROZEN" != ctl ] || phase $LH lease.sh thrfreeze 0; } &&
		    phase $LH lease.sh waitver fw "$(num "$(val $LH fm-ver0)" 0)"; }; };;
	ackidle) phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    phase $LH lease.sh param rh sync_level_hold_ms 15000 && phase $LL lease.sh ackms 30000 &&
		    { [ "$ACKIDLE" != 1 ] || phase $LL lease.sh param ai lease_ack_idle_off 1; } &&
		    phase $LL lease.sh bgw t1 ai && phase $LH lease.sh held hd level &&
		    { [ "$ACKIDLE" != 1 ] || phase $LL lease.sh hintoff; } &&
		    phase $LL lease.sh t2 t2 ai && phase $LH lease.sh heldend he &&
		    phase $LL lease.sh twait tw t1 t2 && phase $LH lease.sh level lv &&
		    phase $LH lease.sh param rz sync_level_hold_ms 0;;
	syncfs)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh ackms 10000 &&
		    phase $LL lease.sh sfsync sa race && phase $LH lease.sh onmedia sam sa &&
		    phase $LH lease.sh base && phase $LL lease.sh ackms 3000 sk && kill -USR1 "$RELAY_PID" &&
		    phase $LL lease.sh sfsync sb && phase $LL lease.sh sffrz sf &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" && phase $LL lease.sh sfumt su;;
	full)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs $([ "$FULL" = oldpeer ] && echo 3) &&
		    phase $LL lease.sh ackms "$(case $FULL in full) echo 120000;; long|slowsnap) echo 240000;; *) echo 10000;; esac)" &&
		    { [ "$FULL" = late ] || [ "$FULL" = long ] || [ "$FULL" = slowsnap ] || phase $LH lease.sh fill ff "$FKEEP"; } &&
		    phase $LL lease.sh write lw && phase $LH lease.sh room fr && phase $LH lease.sh mark fm &&
		    case $FULL in
		    full)	phase $LL lease.sh big fb 512 fsync;;
		    long)	phase $LL lease.sh big fb "$LONG" fsync;;
		    slowsnap) phase $LL lease.sh param sh snapshot_hold_ms 12000 && phase $LL lease.sh big fb 4 fsync &&
			    phase $LL lease.sh param sg snapshot_hold_ms 0;;
		    oldpeer) phase $LL lease.sh big fb 512;;
		    flushed) FW=$(( ( $(num "$(val $LH fr-room)" 0) + $(num "$(val $LH fr-res)" 0) / 2 ) * 6 / 10 )) &&
			    phase $LH lease.sh thrfreeze 1 && phase $LL lease.sh big w1 "$FW" ddfsync &&
			    phase $LL lease.sh big w2 "$FW"; phase $LH lease.sh thrfreeze 0;;
		    nolink) phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
			    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
			    phase $LL lease.sh ackms 1000 nk && phase $LL lease.sh write lx && phase $LL lease.sh big fb 256;;
		    late)	phase $LH lease.sh fill ff 64 && phase $LH lease.sh mark fm2 &&
			    phase $LL lease.sh big fb 256 fsync && phase $LH lease.sh tgt ft &&
			    phase $LH lease.sh since fs "$(num "$(val $LH fm2-beg0)" 0)" "$(num "$(val $LH fm2-ver0)" 0)";;
		    esac;;
	copy)	{ [ "$HINTOFF" != 1 ] || phase $LL lease.sh hintoff; } &&
		    phase $LL lease.sh rw lm && phase $LH lease.sh snap cs $([ "$VSKEW" != 0 ] && echo "$VSKEW") &&
		    phase $LL lease.sh write lw && phase $LL lease.sh write lw2 && phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw lw2 &&
		    phase $LH lease.sh base && phase $LL lease.sh ackms 3000 ck && kill -USR1 "$RELAY_PID" && phase $LL lease.sh write lw3 &&
		    phase $LL lease.sh ended ce lw3 &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
		    phase $LH lease.sh nopass cn "$(num "$(val $LH cp-ver1)" 0)" "$(num "$(val $LH cp-nq1)" 0)" lw lw2 lw3;;
	promote) phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    if [ "$PROMOTE" = level ]; then phase $LH lease.sh param pm sync_prune_missed 1 && phase $LH lease.sh param rh sync_level_hold_ms 30000
		    else phase $LH lease.sh param rh sync_round_hold_ms 30000; fi &&
		    { [ "$PROMOTE" != long ] || phase $LH lease.sh param ph lease_p3_hold_ms 12000; } &&
		    phase $LL lease.sh ackms 1000 && phase $LL lease.sh write lw2 &&
		    if [ "$PROMOTE" = level ]; then phase $LH lease.sh held hd level; else phase $LH lease.sh held hd; fi &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
		    if [ "$LL" = A ]; then phase A lease.sh reopen lo && phase B lease.sh dial dl
		    else phase A lease.sh dial dl && phase B lease.sh reopen lo; fi &&
		    phase $LL lease.sh param rl lease_rec_lost 1 && phase $LL lease.sh promised pr &&
		    { [ "$PROMOTE" != frozen ] || phase $LH lease.sh fz fz f; } &&
		    phase $LH lease.sh rw hp reg && phase $LH lease.sh rollback rb &&
		    if [ "$PROMOTE" = frozen ]; then
			phase $LH lease.sh fz fw w && phase $LH lease.sh thrfreeze 1 && phase $LH lease.sh fz fu u
		    else
			{ [ "$PROMOTE" != level ] || phase $LH lease.sh level lv; } &&
			phase $LH lease.sh read hr1 lw && phase $LH lease.sh read hr2 lw2 &&
			    phase $LH lease.sh ackoff && phase $LH lease.sh write hw
		    fi;;
	demote)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw && { [ "$DEMOTE" != full ] || phase $LL lease.sh fill lf 32; } &&
		    phase $LH lease.sh param rh sync_round_hold_ms 60000 &&
		    phase $LL lease.sh ackms 1000 && phase $LL lease.sh write lw2 && phase $LH lease.sh held hd &&
		    { [ "$DEMOTE" != small ] || { phase $LL lease.sh param wt write_tid_next 3 && phase $LL lease.sh over ov lw; }; } &&
		    phase $LL lease.sh bulk lb 100 && phase $LL lease.sh write lw3 &&
		    { [ "$DEMOTE" != small ] || { phase $LL lease.sh inums li && phase $LL lease.sh fh fk save && phase $LH lease.sh read hx lw2; }; } &&
		    phase $LL lease.sh param rl lease_rec_lost 1 && phase $LL lease.sh mark dv &&
		    phase $LL lease.sh cro lo $(case $DEMOTE in remount|small) echo remount;; esac) &&
		    phase $LL lease.sh snap ls &&
		    { [ "$DEMOTE" != lost ] || phase $LH lease.sh param hl lease_rec_lost 1; } &&
		    case $DEMOTE in
		    cut)	phase $LL lease.sh param dh sync_round_hold_ms 120000 && sleep 12 && phase $LH lease.sh param hb remote_timeout_ms 600000 && phase $LL lease.sh param lb remote_timeout_ms 600000;;
		    full)	phase $LL lease.sh thrfreeze 1;;
		    *)	true;;
		    esac &&
		    phase $LH lease.sh rw hp && phase $LH lease.sh rollback rb &&
		    phase $LH lease.sh read hr2 lw2 && phase $LH lease.sh ackoff &&
		    { [ "$DEMOTE" != small ] || phase $LH lease.sh small hs; } &&
		    phase $LH lease.sh write lw3 &&
		    case $DEMOTE in
		    cut)	phase $LL lease.sh held hc && phase $LL lease.sh dbg fa && elcut_cut &&
			phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
			phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" && elcut_boot &&
			phase A lease.sh dial da && phase B lease.sh dial db &&
			phase $LL tls.sh wait && phase $LL tls.sh stat && phase $LL lease.sh snap lb2;;
		    full)	phase $LH lease.sh big hb 256 && phase $LL lease.sh thrfreeze 0 && phase $LL lease.sh nospace ns "$(num "$(val $LL dv-ver0)" 0)" &&
			phase $LL lease.sh unfill lu lf;;
		    *)	true;;
		    esac &&
		    phase $LL lease.sh demoted dm "$([ "$DEMOTE" = cut ] && echo 0 || num "$(val $LL dv-ver0)" 0)" &&
		    phase $LL lease.sh mark dq && phase $LH lease.sh param ak lease_ack_off $([ "$DEMOTE" = lost ] && echo 1 || echo 0) &&
		    { [ "$DEMOTE" != small ] || { phase $LL lease.sh small ls hs && phase $LH lease.sh small h3 lw3 && phase $LL lease.sh small l3 lw3 && phase $LL lease.sh small ol lw && phase $LH lease.sh small oh lw && phase $LL lease.sh fh fo && phase $LH lease.sh grow hg hs; }; } && phase $LH lease.sh write hw &&
		    { [ "$DEMOTE" = lost ] || { phase $LL lease.sh waitver dw "$(num "$(val $LL dq-ver0)" 0)" &&
		    phase $LL lease.sh pass dp "$(num "$(val $LL dq-ver0)" 0)" lw lw2 lb lw3 hw; }; } &&
		    { [ "$DEMOTE" != small ] || { phase $LL lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LL lease.sh cut "$(num "$(val $LL lease-detach-base)" 0)" && phase $LL lease.sh reach lz && phase $LL lease.sh fh lq lost; }; };;
	healthy)
		if [ "$HEALTHY" = shared ]; then
		phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh ackms 60000 && phase $LH lease.sh ackms 60000 &&
		    phase $LL lease.sh snap ls && phase $LL lease.sh share sa make && phase $LL lease.sh share sb hold &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" keep &&
		    phase $LL lease.sh cro lo remount && phase $LH lease.sh lsbg hb && phase $LH lease.sh param rw reread_hold_ms 12000 &&
		    phase $LH lease.sh rw hp && phase $LH lease.sh param rx reread_hold_ms 0 && phase $LH lease.sh lsend hb &&
		    phase $LL lease.sh demoted dm "$(num "$(val $LL ls-ver0)" 0)" && phase $LL lease.sh snap lt && phase $LL lease.sh param mf mapped_fail 107 && phase $LH lease.sh share hc change &&
		    phase $LL lease.sh pass lp "$(num "$(val $LL lt-ver0)" 0)" new &&
		    sleep 12 && phase $LL lease.sh share l0 load && phase $LL lease.sh share l1 look && phase $LL lease.sh share l1 said && phase $LL lease.sh unpin el &&
		    phase $LH lease.sh cro ho remount && phase $LL lease.sh rw lr &&
		    phase $LL lease.sh share l2 look && phase $LL lease.sh share l2 said &&
		    phase $LH lease.sh demoted dn "$(num "$(val $LH cp-ver1)" 0)" && phase $LH lease.sh snap ht &&
		    phase $LL lease.sh share l3 append && phase $LL lease.sh share l3 said && phase $LL lease.sh share l4 drop &&
		    phase $LH lease.sh pass hq "$(num "$(val $LH ht-ver0)" 0)" add && phase $LH lease.sh share h3 look &&
		    phase $LL lease.sh cro lz remount
		elif [ "$HEALTHY" = overtake ]; then
		phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    phase $LL lease.sh ackms 60000 && phase $LH lease.sh ackms 60000 && phase $LL lease.sh snap ls &&
		    phase $LL lease.sh acks wa 10 && phase $LL lease.sh cro lo remount && phase $LL lease.sh failat fa persist &&
		    phase $LL lease.sh askrec aq && phase $LH lease.sh rw hr && phase $LL lease.sh askrec ar &&
		    phase $LL lease.sh bgwait lr && phase $LL lease.sh acks wc 10
		else
		phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    phase $LL lease.sh ackms 60000 && phase $LH lease.sh ackms 60000 && phase $LL lease.sh snap ls &&
		    if [ "$HEALTHY" = behind ]; then
			phase $LL lease.sh acks wa 10 && phase $LH lease.sh thrfreeze 1 && phase $LL lease.sh dirty bw &&
			    phase $LL lease.sh cro lx remount && phase $LH lease.sh rw hx && phase $LH lease.sh thrfreeze 0 &&
			    phase $LL lease.sh rw lr && phase $LL lease.sh acks wc 10
		    else phase $LL lease.sh acks wa 100; fi &&
		    hs=$(date +%s%N) && phase $LL lease.sh cro lo remount && phase $LH lease.sh rw hp &&
		    echo "H hs-ms $(( ($(date +%s%N) - hs) / 1000000 ))" >> "$W/out" &&
		    phase $LL lease.sh demoted dm "$(num "$(val $LL ls-ver0)" 0)" && phase $LH lease.sh acks wb 100 &&
		    { [ "$HEALTHY" = behind ] || { hs=$(date +%s%N) && phase $LH lease.sh cro ho remount && phase $LL lease.sh rw lr &&
			echo "L hs-ms $(( ($(date +%s%N) - hs) / 1000000 ))" >> "$W/out" &&
			phase $LH lease.sh demoted dn "$(num "$(val $LH cp-ver1)" 0)" &&
			phase $LL lease.sh acks wc 10 && phase $LL lease.sh cro lz remount; }; }
		fi;;
	ackcut)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw && phase $LL lease.sh ackms 10000 &&
		    phase $LL lease.sh write lw2 && phase $LH lease.sh onmedia acm lw2 &&
		    phase $LL lease.sh dbg fa && elcut_cut && phase $LH lease.sh onmedia acc lw2 &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" && phase $LH lease.sh rw hn &&
		    elcut_boot &&
		    if [ "$LL" = A ]; then phase A lease.sh dial dl && phase B lease.sh dial dh
		    else phase A lease.sh dial dh && phase B lease.sh dial dl; fi &&
		    phase $LL tls.sh wait && phase $LL tls.sh stat &&
		    phase $LL lease.sh askrec ar && phase $LL lease.sh rw lr &&
		    phase $LL lease.sh onmedia lbm lw2 && phase $LH lease.sh onmedia acf lw2;;
	clientcut) phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw && phase $LL lease.sh ackms 60000 &&
		    phase $LL lease.sh dbg fa && phase $LH lease.sh thrfreeze 1 && phase $LL lease.sh bgw t1 lw2 &&
		    phase $LL lease.sh inflight fl t1 lw2 lu && phase $LH lease.sh onmedia hm lw2 && elcut_cut &&
		    { "$HAMMER2" -v show "$FIXDIR/wire-$ecl.img" > "$W/show.cc" 2>/dev/null; for f in lw lw2 lu; do echo "H cc-$f $(grep -c "filename \"lease-$f\"" "$W/show.cc")"; done >> "$W/out"; } &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
		    elcut_boot &&
		    if [ "$LL" = A ]; then phase A lease.sh dial dl && phase B lease.sh dial dh
		    else phase A lease.sh dial dh && phase B lease.sh dial dl; fi &&
		    phase $LL tls.sh wait && phase $LL tls.sh stat &&
		    phase $LL lease.sh askrec ar && phase $LL lease.sh rw lr && phase $LH lease.sh mark cm &&
		    { [ "$CLIENTCUT" = held ] || phase $LH lease.sh thrfreeze 0; } &&
		    phase $LH lease.sh pass cq "$(num "$(val $LH cm-ver0)" 0)" lw2 lu;;
	outage)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw && phase $LL lease.sh ackms 60000 &&
		    { [ "$OUTAGE" = wait ] || phase $LL lease.sh ackoff; } &&
		    phase $LH lease.sh dbg fa && phase $LL lease.sh bgacks wo 10 && elcut_cut "$LH" &&
		    { "$HAMMER2" -v show "$FIXDIR/wire-$ecl.img" > "$W/show.ou" 2>/dev/null; echo "H ou-show-rc $?" >> "$W/out"; } &&
		    phase $LL lease.sh bgacksend oe wo && phase $LL lease.sh lapsew lp && kill -USR1 "$RELAY_PID" &&
		    elcut_boot && phase $LH lease.sh snap hs && phase $LH lease.sh rw hn &&
		    if [ "$LL" = A ]; then phase A lease.sh reopen lo && phase B lease.sh dial dl
		    else phase A lease.sh dial dl && phase B lease.sh reopen lo; fi &&
		    phase $LH tls.sh wait && phase $LH tls.sh stat &&
		    phase $LL lease.sh rw lr reg && phase $LL lease.sh ackms 60000 lb && phase $LH lease.sh mark hm &&
		    phase $LL lease.sh write lw2 && phase $LH lease.sh pass oq "$(num "$(val $LH hm-ver0)" 0)" lw lw2;;
	stale)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    phase $LH lease.sh thrfreeze 1 && phase $LL lease.sh stalew sw lw &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
		    phase $LL lease.sh lapsew lp && phase $LL lease.sh stalem sm lw &&
		    phase $LL lease.sh snap ls && phase $LL lease.sh mark dv &&
		    if [ "$LL" = A ]; then phase A lease.sh reopen lo && phase B lease.sh dial dl
		    else phase A lease.sh dial dl && phase B lease.sh reopen lo; fi &&
		    phase $LL lease.sh param rl lease_rec_lost 1 &&
		    phase $LH lease.sh rw hp reg && phase $LH lease.sh thrfreeze 0 && phase $LH lease.sh read hr1 lw && phase $LH lease.sh ackoff &&
		    phase $LL lease.sh demoted dm "$(num "$(val $LL dv-ver0)" 0)" &&
		    phase $LL lease.sh mark dq && phase $LH lease.sh write hw &&
		    phase $LL lease.sh pass dp "$(num "$(val $LL dq-ver0)" 0)" lw hw;;
	relink)	# the voter's too while it is asked, which refuses another bound than its own
		{ [ "$RELINK" = late ] || { phase $LL lease.sh param rt remote_timeout_ms 30000 && phase $LH lease.sh param ru remote_timeout_ms 30000; }; } &&
		    phase $LL lease.sh rw lm && phase $LH lease.sh param rv remote_timeout_ms 10000 && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw && phase $LL lease.sh ackms 60000 &&
		    phase $LH lease.sh mark rm && phase $LH lease.sh param rh sync_round_hold_ms $(case $RELINK in replay|flip) echo 9000;; *) echo 5000;; esac) &&
		    phase $LL lease.sh bgw t1 lw2 && phase $LH lease.sh held rl &&
		    phase A lease.sh decrypt d0 && phase B lease.sh decrypt d0 &&
		    phase $LH lease.sh base && case $RELINK in replay|flip) kill -USR2 "$RELAY_PID";; *) kill -USR1 "$RELAY_PID";; esac &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
		    { [ "$RELINK" != late ] || sleep 15; } &&
		    phase A lease.sh dial da && phase B lease.sh dial db &&
		    phase $LH lease.sh param rz sync_round_hold_ms 0 &&
		    phase $LL lease.sh bgdone bd t1 &&
		    phase $LH lease.sh pass rp "$(num "$(val $LH rm-ver0)" 0)" lw2 && phase $LH lease.sh relinked rk &&
		    phase A lease.sh decrypt d1 && phase B lease.sh decrypt d1;;
	rootattr) phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw && phase $LH lease.sh rmode r0 &&
		    phase $LL lease.sh ackms 3000 && phase $LH lease.sh thrfreeze 1 &&
		    phase $LL lease.sh rattr ra 711 && phase $LL lease.sh rmode la && phase $LH lease.sh rmode ha &&
		    phase $LH lease.sh thrfreeze 0 && phase $LL lease.sh ackms 10000 rb &&
		    phase $LL lease.sh rattr rb 750 && phase $LH lease.sh rmode hb;;
	quiet)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh dirty qw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" qw && phase $LL lease.sh credits qc &&
		    phase $LL lease.sh ackms 10000 && phase $LL lease.sh rattr qa - &&
		    phase $LL lease.sh umount lu && phase $LL lease.sh rwmount lr && phase $LL lease.sh rattr qb -;;
	mediaerr) phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    phase $LH lease.sh mark me && phase $LL lease.sh bulk ld 100 ld fail_cache_flush &&
		    phase $LL lease.sh read er lw && phase $LL lease.sh param ff fail_cache_flush 0 &&
		    phase $LH lease.sh pass mp "$(num "$(val $LH me-ver0)" 0)" ld && phase $LL lease.sh onmedia mld ld &&
		    phase $LL lease.sh dbg fa && elcut_cut &&
		    phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
		    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" &&
		    elcut_boot &&
		    if [ "$LL" = A ]; then phase A lease.sh dial dl && phase B lease.sh dial dh
		    else phase A lease.sh dial dh && phase B lease.sh dial dl; fi &&
		    phase $LL tls.sh wait && phase $LL tls.sh stat &&
		    phase $LL lease.sh askrec ar && phase $LH lease.sh mark mf && phase $LL lease.sh rw lr &&
		    phase $LL lease.sh bulk ld 100 lc &&
		    phase $LH lease.sh pass mq "$(num "$(val $LH mf-ver0)" 0)" ld;;
	elcut)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs && phase $LL lease.sh write lw &&
		    phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw && phase $LL lease.sh ro lo &&
		    if [ "$ELCUT" = alone ]; then
			sleep 12 && phase $LL lease.sh param eh lease_elect_hold_ms 8000 && phase $LL lease.sh bgrw ra &&
			    kill -USR1 "$RELAY_PID" && phase $LL lease.sh bgwait ra &&
			    phase $LL lease.sh param eh0 lease_elect_hold_ms 0
		    else
			phase $LH lease.sh served sm && phase $LL lease.sh failat fa "$ELCUT" && elcut_cut &&
			    phase $LH lease.sh served sv && phase $LH lease.sh base && kill -USR1 "$RELAY_PID" &&
			    phase $LH lease.sh cut "$(num "$(val $LH lease-detach-base)" 0)" && phase $LH lease.sh rw hn &&
			    elcut_boot &&
			    if [ "$LL" = A ]; then phase A lease.sh dial dl && phase B lease.sh dial dh
			    else phase A lease.sh dial dh && phase B lease.sh dial dl; fi &&
			    phase $LL tls.sh wait && phase $LL tls.sh stat &&
			    phase $LL lease.sh askrec ar && phase $LL lease.sh rw lr
		    fi;;
	prune)	phase $LL lease.sh rw lm && phase $LH lease.sh snap cs &&
		    phase $LL lease.sh write lw && phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    phase $LH lease.sh pruneon pn $PRUNEARM && phase $LL lease.sh bulk lb 100 &&
		    phase $LH lease.sh pass pb "$(num "$(val $LH cp-ver1)" 0)" &&
		    phase $LL lease.sh ackms 10000 && phase $LL lease.sh write lw2 &&
		    phase $LH lease.sh pass pp "$(num "$(val $LH pb-ver1)" 0)" lw2 &&
		    phase $LL lease.sh ro lo && phase $LL lease.sh rw lj && phase $LL lease.sh write lw3 &&
		    phase $LH lease.sh pass pt "$(num "$(val $LH pp-ver1)" 0)" lw3 &&
		    phase $LL lease.sh write lw4 && phase $LH lease.sh pass pq "$(num "$(val $LH pt-ver1)" 0)" lw4;;
	pruneraise) phase $LL lease.sh rw lm && phase $LH lease.sh snap cs &&
		    phase $LL lease.sh write lw && phase $LH lease.sh pass cp "$(num "$(val $LH cs-ver0)" 0)" lw &&
		    if [ "$PRUNEARM" = whole ]; then
			phase $LH lease.sh param pm sync_prune_missed 1 && phase $LH lease.sh param rh sync_level_hold_ms 60000 &&
			phase $LL lease.sh ackms 10000 && phase $LL lease.sh write lw2 && phase $LH lease.sh held hd level &&
			phase $LL lease.sh ro lo && phase $LL lease.sh rw lj && phase $LH lease.sh lheld vx lw lw2
		    else phase $LH lease.sh pruneon pn $PRUNEARM && phase $LL lease.sh bulk lb 100 &&
		    phase $LH lease.sh pass pb "$(num "$(val $LH cp-ver1)" 0)" &&
		    phase $LH lease.sh vhold vh 60000 && phase $LL lease.sh ackms 10000 && phase $LL lease.sh write lw2 &&
		    phase $LL lease.sh ro lo && phase $LL lease.sh rw lj && phase $LH lease.sh vheld vx; fi &&
		    phase $LL lease.sh write lw3 && phase $LH lease.sh pass px "$(num "$(val $LH vx-ver1)" 0)" lw3;;
	join)	phase $LL lease.sh ackoff && phase $LL lease.sh rw lm &&phase $LL lease.sh jopen jo $([ "$LL" = A ] && echo h2wireja || echo h2wirej) &&
		    phase $LL lease.sh jcreate jc "$clid" && phase $LL lease.sh ro lo && phase $LL lease.sh rw lj && phase $LL lease.sh write lw &&
		    phase $LL lease.sh skips js && phase $LL lease.sh jclose jx;;
	joinpre) phase $LL lease.sh rw jr && phase $LL lease.sh skips js && phase $LL lease.sh jclose jx;;
	esac
	phase A lease.sh lines; phase B lease.sh lines
fi
# a faulted B unmounts nothing; guest_off forces it under its bound
# H2_WIRE_JOIN: a local MASTER joins once the pass's reads are taken
[ "$JOIN" = 0 ] || phase B join.sh "$clid"
# H2_WIRE_SNAPHOLD: the waits armed on B, then A's third set for the pass
# they hold; down.sh acts inside the first
[ "$SNAPHOLD" = 0 ] || { phase B hold.sh $([ "$SNAPHOLD" = newkey ] && echo 30000) && phase A fill.sh hold; }
# newkey: a second relay, a second key, and A's fourth set once B has the
# element on the second link
if [ "$SNAPHOLD" = newkey ]; then
	"$W/h2loop" --relay $((PORT + 100)) --seed "$SEED" --raw 1 --trace "$FIXDIR/wire-run-$stamp-2.trace" > "$W/relay2.out" 2>&1 &
	RELAY2_PID=$!
	rn=0; until grep -q 'relay listening' "$W/relay2.out" || [ $rn -ge 100 ]; do sleep 0.1; rn=$((rn + 1)); done
	grep -q 'relay listening' "$W/relay2.out" || { echo "wire: COULD-NOT-RUN: the second relay did not listen on $((PORT + 100))" >&2; exit 2; }
	PSK2=$(od -An -N32 -tx1 /dev/urandom | tr -d ' \n')
	TLSID2=hammer2-psk-$(od -An -N4 -tx1 /dev/urandom | tr -d ' \n')
	{ echo "$PSK2" | phase A tls.sh key2 server "$TLSID2"; } && { echo "$PSK2" | phase B tls.sh key2 client "$TLSID2"; } || exit 2
	PSK2=
	phase B newkey.sh held &&
	    phase A newkey.sh dial snaps_leave "$clid" "$HOST_ADDR" $((PORT + 100)) slavepeer &&
	    phase B newkey.sh dial detach_late "$clid" "$HOST_ADDR" $((PORT + 100)) &&
	    phase B newkey.sh up && phase A fill.sh hold2 &&
	    phase B refuse2.sh "$(num "$(val B newkey-snaps)" 0)" "$(num "$(val B newkey-ends)" 0)" &&
	    phase B newkey.sh read && phase A newkey.sh left
fi
[ "$SNAPHOLD" != refuse ] || { phase B refuse.sh && phase A fill.sh hold2 && phase B refuse2.sh "$(num "$(val B refuse-snaps)" 0)" "$(num "$(val B refuse-ends)" 0)"; }
# refusecut: the relay hangs the pair up after the refusal, as a fault no
# end reaches does, and nothing dials again
[ "$SNAPHOLD" != refusecut ] || { phase B refusecut.sh base && phase B refuse.sh cut && kill -USR1 "$RELAY_PID" && phase B refusecut.sh down "$(num "$(val B refusecut-detach-base)" 0)"; }
[ "$SILENCE" != abort ] || { kill -USR1 "$RELAY_PID" && phase B abort.sh; }
[ "$SILENCE" != late ] || { kill -USR1 "$RELAY_PID" && phase B late.sh; }
LM=0; [ "$LEASE" = 0 ] || LM=lease
[ "$CLOSEWAIT" = control ] || phase B down.sh "$SLOTHOLD" "$([ "$SNAPHOLD" = newkey ] && echo 0 || echo "$SNAPHOLD")" "$FREEHOLD" "$LM"
# B's down.sh, which vouches for its stream, does not run in that control
[ "$CLOSEWAIT" = control ] && echo "B $($RUN "$SB" 'sh /tmp/kmsg-stream.sh --end /tmp/h2wire.klog' 2>/dev/null)" >> "$W/out"
sleep 2
phase A link.sh "$clid" $BT	# after B's unmount: its spans deleted
phase A down.sh 0 0 0 "$LM"
[ "$TLS" = 0 ] || { phase A tls.sh down; phase B tls.sh down; }
# the raw pair's counts print once both ends are gone, which A's unmount
# makes; the relay is not stopped before its line, 5 s at most
if [ "$RAW" = 1 ]; then
	n=0; until grep -q 'pair done raw' "$W/relay.out" || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	scp -q "$SA:/run/h2tls/cap.pcap" "$FIXDIR/wire-run-$stamp-a.pcap" 2>/dev/null
	scp -q "$SB:/run/h2tls/cap.pcap" "$FIXDIR/wire-run-$stamp-b.pcap" 2>/dev/null
fi
kill "$RELAY_PID" 2>/dev/null; wait "$RELAY_PID" 2>/dev/null; RELAY_PID=
scp -q "$SA:/tmp/h2wire.klog" "$FIXDIR/wire-run-$stamp-a.klog" 2>/dev/null
scp -q "$SB:/tmp/h2wire.klog" "$FIXDIR/wire-run-$stamp-b.klog" 2>/dev/null
{ echo "source $SRC_REV"; echo "tls $TLS raw $RAW wrong $TLSWRONG"; echo "relay-sha256 $RELAY_SUM"; echo "harness-sha256 $WIRE_SUM"; echo "module-sha256 $KO_SUM"; echo "module-a-sha256 $KO_A_SUM"; echo "h2service-b-sha256 $SVC_B_SUM"; echo "guest-kernel $ko_rel"; echo "module-vermagic $(modinfo -F vermagic "$KO_B" 2>/dev/null)"; cat "$W/out"; cat "$W/relay.out"; } > "$FIXDIR/wire-run-$stamp.out" 2>/dev/null
echo "  kept  both kernel logs and the relay trace beside the images as wire-run-$stamp-{a,b}.klog and .trace"
guest_off "$GA" "$SA"
guest_off "$GB" "$SB"

# Every count a check below reads comes from a stream of a guest's kernel
# log: each guest's from its setup or restart to its down.sh, the cut
# guest's up to the cut. Each is vouched for by an end marker: --end waits
# until the reader has written the marker, so every record before it is in
# the klog when a count after it reads it. down.sh's counts and the source
# gate's read after one, and the precut counts read the klog copied after
# one; a count read mid-run otherwise reads what the reader had written by
# then. A stream that is not whole is a run this
# script cannot read, refused before any check can fail on what survived;
# so is a guest whose final stream line is missing. A verdict a guest reads
# mid-run carries a prefix (srcgate-, restart-, cut-precut-), so whole is
# judged on the last two words. One case is not the stream's: a guest that
# stopped answering, or whose unmount hung, after its kernel reported a
# fault, a lock taken back to user space or a task blocked past the
# hung-task bound. What was kept of its log holds the report, which is the
# subject's failure and exits 1; read as could-not-read it would hide a
# fault behind a status that asks for a rerun.
sw=$(command grep -E '^[ABH] ([a-z]+-)*stream ' "$W/out" | command grep -vE '[ -]stream whole$' | head -1)
[ -z "$sw" ] && command grep -qx 'A stream whole' "$W/out" && command grep -qx 'B stream whole' "$W/out" || {
	if [ -z "$sw" ]; then
		for g in a b; do
			br=$(command grep -m1 -E 'BUG: (KASAN|unable to handle|kernel NULL)|Oops: |general protection fault|WARNING: lock held when returning to user space|WARNING: possible recursive locking|INFO: task .* blocked for more than' "$FIXDIR/wire-run-$stamp-$g.klog" 2>/dev/null)
			[ -z "$br" ] || {
				echo "  FAIL  guest $g stopped answering or its teardown hung after a kernel report: $br"
				echo "wire: ended early, 1 failed; the run's other checks were not read"
				exit 1; }
		done
	fi
	echo "wire: COULD-NOT-READ: the guest's kernel log stream lost records: ${sw:-a guest's final stream line is missing}" >&2
	exit 2; }

fail=0; checks=0
check() {	# check <name> <0 ok / 1 fail> <reading>
	checks=$((checks + 1))
	if [ "$2" = 0 ]; then echo "  ok    $1: $3"; elif [ "$CLOSEWAIT" = control ] && [ "${1#control: }" = "$1" ]; then echo "  void  $1: B is left faulted and unread"; checks=$((checks - 1)); else echo "  FAIL  $1: $3"; fail=$((fail + 1)); fi
}
# inpass <trace>: a protocol cell's fault fell inside the pass: no verdict
# before B's first HM2 line, which its check prints at the frame's receipt,
# or with no such line the relay's next call opening within 1 s of the
# fault, against the thread's 5 s idle between passes; sets hv and fgap
inpass() {
	hv=$(val B cut-hm2-verdicts)
	ft=$(sed -n "s/.* $FAULT t=\([0-9]*\) call=.*/\1/p" "$1" 2>/dev/null | head -1)
	fgap=$(awk -v f=" $FAULT t=" -v ft="$ft" 'index($0, f) { s = 1; next } s && / open t=/ { sub(/.* t=/, ""); print $1 - ft; exit }' "$1" 2>/dev/null)
	if [ "$hv" = none ]; then [ "$(num "$fgap" 9999)" -lt 1000 ]; else [ "$(num "$hv" 1)" = 0 ]; fi
}
# A's link.sh ran twice; the first reading is the paired one, the second
# the one after B's unmount, so the second's values are read from the tail.
val2() { sed -n "s/^$1 $2 //p" "$W/out" | tail -1; }

echo "hammer2 cluster transport on the wire, $GA and $GB ($ko_rel), relay seed $SEED, source $SRC_REV, harness $(sha256sum < "$0" | cut -c1-16), module sha256 $(printf %.16s "$KO_SUM")$([ "$KO_A_SUM" = "$KO_SUM" ] || printf ', A'"'"'s %.16s' "$KO_A_SUM")${KO_B_GIVEN:+, B given}${KO_A_GIVEN:+, A given}:"
npa=$(num "$(val A pfs-count)" 0); npb=$(num "$(val B pfs-count)" 0)
# under LINKDEV B's link is vdc's, which spans vdc's PFSes and not B's CL
slv=1
nlb=$npb
[ "$LINKDEV" = 1 ] && { nlb=$(num "$(val B link-pfs-count)" 0); slv=0; }
[ "$npa" -ge 3 ] && [ "$npb" -ge 3 ]; check "each volume has ROOT, LOCAL and CL" $? "A $npa, B $npb"
[ "$(num "$(val A dial-rc)" 1)" = 0 ] && [ "$(num "$(val B dial-rc)" 1)" = 0 ]; check "link: both dials hand a connected TCP socket in" $? "A rc $(val A dial-rc), B rc $(val B dial-rc)"
# A wrong key: the intake refuses the link on each side with its line and
# hands nothing to the message threads, and B registers no element; every
# reading of a link below has none to read.
if [ "$TLSWRONG" = 1 ]; then
	for sd in A B; do
		[ "$(num "$(val $sd tls-refused)" 0)" -ge 1 ] && [ "$(num "$(val $sd tls-handed)" 1)" = 0 ] && [ "$(num "$(val $sd threads)" 1)" = 0 ]; check "wrong: $sd's intake refuses the link with its line and hands nothing in" $? "refused $(val $sd tls-refused) ($(val $sd tls-refused-line)), handed $(val $sd tls-handed), tlshd failures $(val $sd tls-hs-failed) and completions $(val $sd tls-hs-ok), message threads $(val $sd threads)"
	done
	[ "$(num "$(val B log-registered)" 1)" = 0 ]; check "wrong: B registers no element" $? "registered $(val B log-registered)"
else
# The callback's install off: B's reader answers A's LNK_CONN, read in the
# hold, with no callback, so B never reads PROTO_2 and closes every span of
# A's while A, whose CONN from B came after B's install, reads B's whole.
# The fake pass, a module with no hold, has no hold line on B.
if [ "$CONNWAIT" = control ]; then
	[ "$(num "$(val B conn-held)" 0)" = 1 ] && [ "$(num "$(val B log-proto2)" 1)" = 0 ] && [ "$(num "$(val B spans-rx)" 1)" = 0 ] && [ "$(num "$(val B log-registered)" 1)" = 0 ] && [ "$(nval B ro-mounted)" = 0 ] && [ "$(num "$(val A log-proto2)" 0)" = 1 ] && [ "$(num "$(val A spantab)" 0)" = "$nlb" ]; check "control: with the callback installed where upstream installs it B reads A's LNK_CONN in the hold, never reads PROTO_2 and closes A's spans" $? "B held $(val B conn-held), read PROTO_2 $(val B log-proto2), spans admitted $(val B spans-rx), table $(val B spantab), registered $(val B log-registered), CL mounted $(nval B ro-mounted); A read PROTO_2 $(val A log-proto2) and holds $(val A spantab) of $nlb spans; terminated A $(val A log-conn-terminated), B $(val B log-conn-terminated)"
else
[ "$CONNWAIT" = 1 ] && { [ "$(num "$(val B conn-held)" 0)" = 1 ]; check "control: B's reconnect held a second after its reader's start" $? "hold lines $(val B conn-held)"; }
[ "$(num "$(val A log-proto2)" 0)" = 1 ] && [ "$(num "$(val B log-proto2)" 0)" = 1 ]; check "link: each kernel reads the peer's PROTO_2 announcement once" $? "A $(val A log-proto2), B $(val B log-proto2)"
# over TLS each end announces only CL, the one cluster id the dial binds
# its key to (stage 5.5), whatever else the volume holds
if [ "$TLS" = 1 ]; then
	[ "$(num "$(val A spantab)" 0)" = 1 ]; check "link: A's span table holds B's one bound span, CL, of B's $nlb PFSs" $? "$(val A spantab) spans, $nlb PFSs"
	[ "$(num "$(val B spantab)" 0)" = 1 ]; check "link: B's span table holds A's one bound span, CL, of A's $npa PFSs" $? "$(val B spantab) spans, $npa PFSs"
else
[ "$(num "$(val A spantab)" 0)" = "$nlb" ]; check "link: A's span table holds one span per PFS of B's link device, counted against its pfs-list" $? "$(val A spantab) spans, $nlb PFSs"
[ "$(num "$(val B spantab)" 0)" = "$npa" ]; check "link: B's span table holds one span per PFS of A" $? "$(val B spantab) spans, $npa PFSs"
fi
# A's expected 0 under LINKDEV is read by label, which a split line keeps;
# each expected 1 is read by cluster id and type as well, which a split
# can only fail
[ "$(num "$(val A span-cl-label)" 9)" = "$slv" ] && { [ "$slv" = 0 ] || [ "$(num "$(val A span-cl)" 9)" = 1 ]; } && [ "$(num "$(val B span-cl-label)" 0)" = 1 ] && [ "$(num "$(val B span-cl)" 0)" = 1 ]; check "link: each sees the other's CL span by the shared cluster id and the peer's type" $? "A sees SLAVE $(val A span-cl) of $slv ($(val A span-cl-label) by label), B sees MASTER $(val B span-cl) ($(val B span-cl-label) by label)"
[ "$(num "$(val A log-conn-terminated)" 1)" = 0 ] && [ "$(num "$(val B log-conn-terminated)" 1)" = 0 ]; check "link: the connection outlives the VOLCONF frames" $? "terminated A $(val A log-conn-terminated), B $(val B log-conn-terminated)"
[ "$(num "$(val A threads)" 0)" = 2 ] && [ "$(num "$(val B threads)" 0)" = 2 ]; check "link: one pair of message threads on each guest" $? "A $(val A threads), B $(val B threads)"
# An image's CL, read with the guests down, entry for entry and block for
# block, as cluster-sync.sh reads its two volumes: the pass's and the
# demote cell's comparison of the two CLs. Inode check codes are left
# out, as there: a slave does not share its master's stamps.
fingerprint() {	# image
	"$HAMMER2" -v show "$1" 2>/dev/null | awk '
	/filename "CL"$/ && !on && !past { on = 1; next }
	on && /^ *} \(inode\.[0-9]*, "CL"\)/ { on = 0; past = 1; next }
	!on { next }
	/^ *inode\.[0-9]/ { mode = "inode"; next }
	/^ *dirent\.[0-9]/ { mode = "dirent"; name = ""; next }
	/^ *data\.[0-9]/ { mode = "data"; key = $3; next }
	/^ *(indirect|empty)\.[0-9]/ { mode = ""; next }
	mode == "dirent" && $1 == "filename" { name = $2 }
	mode == "dirent" && $1 == "inum" { dinum = $2 }
	mode == "dirent" && $1 == "type" { print "dirent", name, dinum, $2 }
	mode == "inode" && $1 == "inum" { inum = $2 }
	mode == "inode" && $1 == "type" { itype = $2 }
	mode == "inode" && $1 == "size" { print "inode", inum, itype, $2 }
	mode == "data" && /xxh=/ { sub(/.*xxh=/, ""); print "data", inum, key, $1 }
	' | LC_ALL=C sort
}
# lcut_checks <cell>: what a cell that destroys L and boots it again reads
# whatever its subject: the cut image, the boot, the redial and the election
lcut_checks() {
	ecv=$FIXDIR/wire-run-$stamp-vol-cut.txt
	n=$(awk -v c="$ecr" '$1 == "row" && index($0, " clid " c " ") { n++ } END { print n + 0 }' "$ecv" 2>/dev/null)
	k=$(awk -v c="$ecr" '$1 == "row" && index($0, " clid " c " ") && index($0, " term 1 data_term 1 held 1 cut 0x0000000000000000 ") { n++ } END { print n + 0 }' "$ecv" 2>/dev/null)
	[ "$(val H ec-precut-stream)" = whole ] && [ "$(num "$(val H ec-precut-warnings)" 1)" = 0 ] && [ "$(val H ec-vol-rc)" = 0 ] && [ "$(num "$(val H ec-fsck-rc)" 1)" = 0 ] && [ "$(num "$n" 0)" -ge 1 ] && [ "$k" = "$n" ]; check "$1: L's log to the cut is whole with no kernel report, and its image, read with its guest destroyed, is clean at term 1 held" $? "stream $(val H ec-precut-stream), reports $(val H ec-precut-warnings); rows $(val H ec-rows) reader rc $(val H ec-vol-rc), fsck rc $(val H ec-fsck-rc)"
	[ "$(val "$LL" lb-serial)" = "h2wire$ecl" ] && [ "$(val "$LL" lb-root-rc)" = 0 ] && [ "$(val "$LL" lb-cl-rc)" = 0 ] && [ "$(num "$(val "$LL" lb-setup)" 0)" = 1 ] && [ "$(val "$LL" lb-setup-term)" = 1 ]; check "$1: L boots again on its cut image and mounts ROOT and CL, its device's setup naming term 1" $? "${LL:-?} serial $(val "$LL" lb-serial), ROOT rc $(val "$LL" lb-root-rc), CL rc $(val "$LL" lb-cl-rc), setup lines $(val "$LL" lb-setup) at term $(val "$LL" lb-setup-term)"
	[ "$(num "$(val "$LL" tls-handed)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" tls-refused)" 1)" = 0 ] && [ "$(num "$(val "$LL" tls-hs-ok)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" tls-hs-failed)" 1)" = 0 ] && [ "$(num "$(val "$LL" ar-reg)" 0)" -ge 1 ] && [ "$(val "$LL" ar-rc)" = 0 ] && case "$(val "$LL" ar-line)" in "error 0 answer "*" term 1 data_term 1 held 0 cut "*) true;; *) false;; esac; check "$1: L's redial is handed over TLS, registers H's CL, and reads H's record at term 1, not held" $? "${LL:-?} handed $(val "$LL" tls-handed), refused $(val "$LL" tls-refused), handshakes ok $(val "$LL" tls-hs-ok) failed $(val "$LL" tls-hs-failed), registrations $(val "$LL" ar-reg); rc $(val "$LL" ar-rc): $(val "$LL" ar-line)"
	[ "$(val "$LL" lr-rc)" = 0 ] && [ "$(val "$LL" lr-mode)" = rw ] && [ "$(val "$LL" lr-last)" = "elected, error 0, term 2, members 2, records 2, votes 2, peer CL, record term 2 data_term 2 held 1" ]; check "$1: L's read-write remount elects it at term 2" $? "$(lrw "$LL" lr); mode $(val "$LL" lr-mode)"
}
# H2_LEASE: the election's readings, then the run's common tail; the
# slave-mode checks between are not this mode's (expected readings in
# p8-notes/lease5/expected.md in the data tree)
if [ "$LEASE" != 0 ]; then
	ca=$(val A lease-clid); cb=$(val B lease-clid); rc=$(rawid "$ca")
	python3 -I "$(dirname "$0")/h2-voldata.py" "$FIXDIR/wire-a.img" > "$W/vol.a" 2>&1; va=$?
	python3 -I "$(dirname "$0")/h2-voldata.py" "$FIXDIR/wire-b.img" > "$W/vol.b" 2>&1; vb=$?
	cp "$W/vol.a" "$FIXDIR/wire-run-$stamp-vol-a.txt"; cp "$W/vol.b" "$FIXDIR/wire-run-$stamp-vol-b.txt"
	"$FSCK" "$FIXDIR/wire-a.img" > "$W/fsck.a" 2>&1; fa=$?; "$FSCK" "$FIXDIR/wire-b.img" > "$W/fsck.b" 2>&1; fb=$?
	cp "$W/fsck.a" "$FIXDIR/wire-run-$stamp-fsck-a.txt"; cp "$W/fsck.b" "$FIXDIR/wire-run-$stamp-fsck-b.txt"	# kept: a nonzero is read, not guessed
	lrows() { [ -n "$rc" ] && grep "^row .* clid $rc " "$W/vol.$(printf %s "$1" | tr AB ab)"; }
	nra=$(lrows A | grep -c .); nrb=$(lrows B | grep -c .)
	[ "$va" = 0 ] && [ "$vb" = 0 ] && [ -n "$ca" ] && [ "$ca" = "$cb" ] && [ -n "$rc" ] && [ "$nra" -ge 1 ] && [ "$nrb" -ge 1 ]; check "lease: both CLs carry A's cluster id, and its raw form names a row on each image" $? "A ${ca:-unread}, B ${cb:-unread}, raw ${rc:-unread}, rows A $nra B $nrb (reader exit $va and $vb)"
	# joinpre: L's join disk's master holds clindex 1, so L registers H's
	# CL at 2 among three masters
	rg() {
		if [ "$LEASE" = joinpre ] && [ "$1" = "$LL" ]; then
			[ "$(num "$(val $1 log-registered)" 1)" = 0 ] && [ "$(num "$(val $1 log-registered2)" 0)" = 1 ] && [ "$(num "$(val $1 log-nmasters)" 0)" = 3 ]
		elif [ "$HEALTHY" = shared ] && [ "$1" = "$LL" ]; then	# it has a file from before its row and follows nobody yet
			[ "$(val $1 log-registered)" = 0 ] && [ "$(val $1 log-registered2)" = 0 ]
		else
			[ "$(num "$(val $1 log-registered)" 0)" = 1 ] && [ "$(num "$(val $1 log-registered2)" 1)" = 0 ] && [ "$(num "$(val $1 log-nmasters)" 0)" = 2 ]
		fi
	}
	rg A && rg B; check "lease: each side registers the other's CL at clindex 1 and counts two masters$([ "$LEASE" = joinpre ] && echo ', but L, at clindex 2 among three')$([ "$HEALTHY" = shared ] && echo ', but L, whose own files lead')" $? "A registered $(val A log-registered) at 1 and $(val A log-registered2) at 2, pfs_nmasters $(val A log-nmasters); B registered $(val B log-registered) at 1 and $(val B log-registered2) at 2, pfs_nmasters $(val B log-nmasters)"
	[ "$(num "$(val A lease-mount-rc)" 1)" = 0 ] && [ "$(num "$(val B lease-mount-rc)" 1)" = 0 ] && [ "$(val A lease-mount-ro)" = 1 ] && [ "$(val B lease-mount-ro)" = 1 ] && [ "$(val A lease-sync-snapshot)" = 0 ] && [ "$(val B lease-sync-snapshot)" = 0 ] && [ -n "$LL" ]; check "lease: both CLs mounted read-only with no snapshot pass, the members ordered by raw pfs_fsid" $? "mount rc A $(val A lease-mount-rc), B $(val B lease-mount-rc); read-only A $(val A lease-mount-ro), B $(val B lease-mount-ro); sync_snapshot A $(val A lease-sync-snapshot), B $(val B lease-sync-snapshot); fsid A $(val A lease-fsid), B $(val B lease-fsid); $(val H lease-low)"
	# el <side> <tag> <rc> <pattern>: one election, its status (a case
	# pattern), one line,
	# the line's cluster id the utility's, its text the pattern
	el() {
		[ -n "$1" ] && case "$(val $1 $2-rc)" in $3) true;; *) false;; esac && [ "$(val $1 $2-lines)" = 1 ] && [ "$(val $1 $2-clid)" = "$ca" ] &&
		    case "$(val $1 $2-line)" in $4) true;; *) false;; esac
	}
	lr() { echo "${1:-?} rc $(val "$1" $2-rc), $(val "$1" $2-lines) line(s), cluster $(val "$1" $2-clid): $(val "$1" $2-line)"; }
	# elw <side> <tag> <first> <last>: an election a promise refused (part
	# c): status 0, three lines, the refusal, the wait, the second asking's
	# outcome, the first and last matching their patterns
	elw() {
		[ -n "$1" ] && [ "$(val $1 $2-rc)" = 0 ] && [ "$(num "$(val $1 $2-lines)" 0)" -ge 3 ] && [ "$(val $1 $2-waited)" = 1 ] &&
		    [ "$(val $1 $2-clid)" = "$ca" ] && case "$(val $1 $2-line)" in $3) true;; *) false;; esac &&
		    case "$(val $1 $2-last)" in $4) true;; *) false;; esac
	}
	lrw() { echo "$(lr "$1" $2); waits $(val "$1" $2-waited) of $(val "$1" $2-waitms) ms; last: $(val "$1" $2-last)"; }
	# laterterm <side> <tag>: t, the term a later election won: a refusal after
	# the candidate's own grant was committed raises the term again, one by
	# its own device does not, so 2, or up to one more for each wait
	laterterm() {
		t=$(val "$1" $2-last | sed -n 's/^elected, error 0, term \([0-9][0-9]*\), .*/\1/p'); t=${t:-2}
		[ "$t" -ge 2 ] && [ "$t" -le $((2 + $(num "$(val "$1" $2-waited)" 0))) ] || t=2
	}
	PR="a member's promise holds, error 11, term 0, members 2, records 2, votes 0, peer CL, *"
	E2="elected, error 0, term 2, members 2, records 2, votes 2, peer CL, record term 2 data_term 2 held 1"
	# the bound's line (part b): one, by the work, its newest majority anchor
	# 10 to 11 s old, the timer wheel's level for a 10 s delay being 512 ms
	lapsed_ok() { lm=$(num "$(val "$1" lease-lapsed-ms)" 0); [ "$(num "$(val "$1" lease-lapsed)" 0)" = 1 ] && [ "$(num "$(val "$1" lease-lapsed-serve)" 1)" = 0 ] && [ "$lm" -ge 10000 ] && [ "$lm" -lt 11000 ]; }
	lapsed_show() { echo "${1:-?} lapse lines $(val "$1" lease-lapsed), by serve $(val "$1" lease-lapsed-serve), newest majority renewal $(val "$1" lease-lapsed-ms) ms before"; }
	# rec <side> <term> <data_term> <held>: every row of the cluster on that image
	rec() { n=$(lrows "$1" | grep -c .); k=$(lrows "$1" | grep -c " term $2 data_term $3 held $4 cut 0x0000000000000000 "); [ -n "$1" ] && [ "$n" -ge 1 ] && [ "$k" = "$n" ]; }
	# reca: rec whatever the cut, which a remount read-only writes where it
	# releases the term
	reca() { n=$(lrows "$1" | grep -c .); k=$(lrows "$1" | grep -c " term $2 data_term $3 held $4 cut "); [ -n "$1" ] && [ "$n" -ge 1 ] && [ "$k" = "$n" ]; }
	rr() { echo "${1:-?}: $(lrows "$1" | sed 's/.* term \([0-9]*\) data_term \([0-9]*\) held \([0-9]*\) cut \(0x[0-9a-f]*\) .*/term \1 data_term \2 held \3 cut \4/' | sort | uniq -c | tr -s ' ' | tr '\n' ';')"; }
	case $LEASE in
	elect)
		el "$LH" h1 1 "another member leads, error 30, term 0, members 2, records 2, votes 0, peer CL, record term 0 data_term 0 held 0"; check "elect: H, first, gathers L's record and answers that another member leads, the tie going to the lower pfs_fsid" $? "$(lr "$LH" h1)"
		el "$LL" l1 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1"; check "elect: L elects itself at term 1 with H's grant" $? "$(lr "$LL" l1)"
		el "$LH" h2 1 "another member leads, error 30, term 0, members 2, records 2, votes 0, peer CL, record term 1 data_term 0 held 0"; check "elect: H again answers that L, now held, leads, its record at L's term" $? "$(lr "$LH" h2)"
		elw "$LL" l2 "$PR" "$E2"; check "elect: L's second election, inside W of H's grant of term 1, is refused by H's promise with no term moved, waits and takes term 2" $? "$(lrw "$LL" l2)"
		rec "$LL" 2 2 1 && rec "$LH" 2 0 0; check "elect: the media carry L at term 2 held and H at term 2 not held, every row cut 0" $? "L $(rr "$LL") H $(rr "$LH")";;
	down)
		[ "$(num "$(val B lease-detached)" 0)" -ge 1 ]; check "down: B's element of A detached once the relay hung the pair up" $? "detach lines after the hang-up $(val B lease-detached)"
		for t in d1 d2 d3; do
			el B $t 1 "fewer than a majority's records, error 107, term 0, members 2, records 1, votes 0, peer *, record term 0 data_term 0 held 0"; check "down: $t is refused by rule 1 with no term moved" $? "$(lr B $t)"
		done
		rec B 0 0 0 && rec A 0 0 0; check "down: both media keep the record at term 0, not held, cut 0" $? "$(rr B) $(rr A)";;
	gap)
		[ "$(val "$LH" grant-65536-rc)" = 0 ] && [ "$(num "$(val "$LH" grant-65536-line)" 0)" = 1 ] && [ "$(val "$LH" grant-65537-rc)" = 0 ] && [ "$(num "$(val "$LH" grant-65537-line)" 0)" = 1 ]; check "gap: H's record raised to K + 1 by two grants of at most K" $? "${LH:-?} rc $(val "$LH" grant-65536-rc) and $(val "$LH" grant-65537-rc), lines $(val "$LH" grant-65536-line) and $(val "$LH" grant-65537-line)"
		el "$LL" g1 0 "elected, error 0, term 65538, members 2, records 2, votes 2, peer CL, record term 65538 data_term 65538 held 1"; check "gap: L, at 0, elects at K + 2 in one round, rule 3 raising it on the gather's reply" $? "$(lr "$LL" g1)"
		rec "$LL" 65538 65538 1 && rec "$LH" 65538 0 0; check "gap: the media carry L at term 65538 held and H at 65538 not held" $? "L $(rr "$LL") H $(rr "$LH")";;
	gone)
		[ "$(val "$LL" gone-held)" = 1 ] && [ "$(val "$LL" gone-umount-rc)" = 0 ]; check "gone: L's election held after its gather, and its CL unmounted in the hold" $? "${LL:-?} hold lines $(val "$LL" gone-held), unmount rc $(val "$LL" gone-umount-rc)"
		el "$LL" gone 1 "the PFS went away, error 2, term 0, members 2, records 1, votes 0, peer CL, record term 0 data_term 0 held 0"; check "gone: the held election ends with ENOENT, its PFS gone" $? "$(lr "$LL" gone)"
		[ "$(val "$LL" gone-remount-rc)" = 0 ]; check "gone: L's CL mounts again, so the election let hammer2_mntlk go" $? "${LL:-?} remount $(val "$LL" gone-remount-rc)"
		el "$LL" gone2 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1"; check "gone: L elects at term 1 on the remounted CL, the first election's flag cleared" $? "$(lr "$LL" gone2)"
		rec "$LL" 1 1 1 && rec "$LH" 1 0 0; check "gone: the media carry L at term 1 held and H at term 1 not held" $? "L $(rr "$LL") H $(rr "$LH")";;
	mount|restart)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1"; check "$LEASE: L's remount to read-write elects it at term 1" $? "$(lr "$LL" lm)"
		[ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lm-detached)" = 1 ]; check "$LEASE: L's CL is read-write after the grant, its element of H detached by it" $? "${LL:-?} mode $(val "$LL" lm-mode), detached $(val "$LL" lm-detached)"
		[ "$(val "$LL" lw-rc)" = 0 ]; check "$LEASE: L writes and fsyncs a file as the holder, its quorum its own element" $? "${LL:-?} rc $(val "$LL" lw-rc)"
		if [ "$LEASE" = mount ]; then
			el "$LH" hm '[1-9]*' "another member leads, error 30, term 0, members 2, records 2, votes 0, peer CL, record term 1 data_term 0 held 0" && [ "$(val "$LH" hm-mode)" = ro ]; check "mount: H's remount to read-write is refused EROFS, L holding the term, and H stays read-only" $? "$(lr "$LH" hm); mode $(val "$LH" hm-mode)"
			rec "$LL" 1 1 1 && rec "$LH" 1 0 0; check "mount: the media carry L at term 1 held and H at term 1 not held" $? "L $(rr "$LL") H $(rr "$LH")"
		else
			[ "$(val "$LL" lu-rc)" = 0 ]; check "restart: L's CL unmounts" $? "${LL:-?} rc $(val "$LL" lu-rc)"
			el "$LH" hr '[1-9]*' "fewer than a majority's records, error 107, term 0, members 2, records 1, votes 0, peer CL, record term 1 data_term 0 held 0" && [ "$(val "$LH" hr-mode)" = ro ]; check "restart: H's remount to read-write is refused ENOTCONN by rule 1, L, unmounted, answering no lease request" $? "$(lr "$LH" hr); mode $(val "$LH" hr-mode)"
			elw "$LL" lr "$PR" "$E2" && [ "$(val "$LL" lr-mode)" = rw ]; check "restart: L's fresh read-write mount, inside W of H's grant of term 1, waits out H's promise and is elected at term 2" $? "$(lrw "$LL" lr); mode $(val "$LL" lr-mode)"
			rec "$LL" 2 2 1 && rec "$LH" 2 0 0; check "restart: the media carry L at term 2 held and H at term 2 not held" $? "L $(rr "$LL") H $(rr "$LH")"
		fi;;
	renew)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ]; check "renew: L's remount to read-write elects it at term 1" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode)"
		ra=$(num "$(val "$LL" lease-renew-age)" 0); amax=$(num "$(val "$LL" lease-renew-agemax)" 99999); ma="10 6250 2"; [ "${H2_WIRE_DELAY:-0}" -lt 1000 ] || ma="6 $((5000 + H2_WIRE_DELAY)) 4"; set -- $ma	# a token later than the next tick costs that renewal
		[ "$ra" -ge "$1" ] && [ "$amax" -lt "$2" ] && [ "$(num "$(val "$LL" lease-renew-other)" 1)" = 0 ] && [ "$(num "$(val "$LL" lease-renew-unset)" 9)" -le "$3" ]; check "renew: L anchors H's renewals as a member's, at least $1 aged, each under $2 ms after the last, and at most $3 moving nothing, a token taken in the anchor's own millisecond" $? "${LL:-?} aged $ra, largest age ${amax} ms, not a member $(val "$LL" lease-renew-other), an old token $(val "$LL" lease-renew-unset)"
		f1=$(num "$(val "$LL" r1-from)" 0); b1=$(num "$(val "$LH" r1-by)" 0)
		[ "$b1" -ge 10 ] && [ $((f1 - b1)) -le 1 ] && [ $((b1 - f1)) -le 1 ] && [ "$(num "$(val "$LH" lease-renewed-odd)" 1)" = 0 ] && [ "$(num "$(val "$LH" lease-renewed-skew)" 1)" = 0 ]; check "renew: H records as many renewals as L anchored, within one, each a serving pong of L 10000 ms on the link H granted on" $? "${LL:-?} anchored $f1, ${LH:-?} renewed $b1 by the hang-up; other pongs $(val "$LH" lease-renewed-odd), other serial $(val "$LH" lease-renewed-skew)"
		f2=$(num "$(val "$LL" r2-from)" 0); b2=$(num "$(val "$LH" r2-by)" 0)
		[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$b1" -ge 1 ] && [ "$f2" -ge "$f1" ] && [ "$b2" -ge "$b1" ] && [ "$(val "$LL" r3-from)" = "$f2" ] && [ "$(val "$LH" r3-by)" = "$b2" ]; check "renew: renewals counted before the hang-up, and with the link hung up none follows on either side" $? "${LH:-?} detached $(val "$LH" lease-detached); ${LL:-?} anchored $(val "$LL" r2-from) then $(val "$LL" r3-from), ${LH:-?} renewed $(val "$LH" r2-by) then $(val "$LH" r3-by)"
		lapsed_ok "$LL" && [ "$(num "$(val "$LL" lease-refused-serve)" 1)" = 0 ] && [ "$(num "$(val "$LH" lease-refused-by)" 1)" = 0 ]; check "renew: L's bound passes once after the hang-up, announced by its work 10 to 11 s after its newest majority renewal, and no renewal was refused" $? "$(lapsed_show "$LL"); refused on L $(val "$LL" lease-refused-serve), on H $(val "$LH" lease-refused-by)"
		rec "$LL" 1 1 1 && rec "$LH" 1 0 0; check "renew: the media carry L at term 1 held and H at term 1 not held" $? "L $(rr "$LL") H $(rr "$LH")";;
	wait)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ]; check "wait: L's remount to read-write elects it at term 1" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode)"
		b1=$(num "$(val "$LH" r1-by)" 0)
		[ "$b1" -ge 10 ] && [ "$(val "$LL" lo-rc)" = 0 ] && [ "$(val "$LL" lo-mode)" = ro ]; check "wait: H records at least 10 renewals of term 1, then L's remount to read-only ends the term" $? "${LH:-?} renewed $b1; ${LL:-?} read-only rc $(val "$LL" lo-rc), mode $(val "$LL" lo-mode)"
		if [ "$WAITARM" = open ]; then
			[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(val "$LH" dc-cl-umount-rc)" = 0 ] && [ "$(val "$LH" dc-root-umount-rc)" = 0 ] &&
			    [ "$(val "$LH" dc-root-mount-rc)" = 0 ] && [ "$(val "$LH" dc-cl-mount-rc)" = 0 ] && [ "$(val "$LH" dc-setup)" = 1 ] &&
			    [ "$(val "$LH" dc-rc)" = 0 ] && [ "$(val "$LL" dl-rc)" = 0 ] && [ "$(num "$(val "$LL" lw-reg)" 0)" -ge 1 ]; check "wait: the pair hung up, H's device closed and opened again with one setup line, both sides dialed again and L registered H's CL" $? "${LH:-?} detached $(val "$LH" lease-detached), unmounts $(val "$LH" dc-cl-umount-rc) $(val "$LH" dc-root-umount-rc), mounts $(val "$LH" dc-root-mount-rc) $(val "$LH" dc-cl-mount-rc), setup lines $(val "$LH" dc-setup), dial $(val "$LH" dc-rc); ${LL:-?} dial $(val "$LL" dl-rc), registered $(val "$LL" lw-reg)"
			[ "$(val "$LH" dc-setup-term)" = 1 ]; check "wait: H's device setup anchors a promise from the term its media name, 1" $? "${LH:-?} setup term $(val "$LH" dc-setup-term)"
			why="the device's setup" since=$(num "$(val "$LH" wt-grant-setup)" -1) sn="its device's setup"
		else
			why="a renewal" since=$(num "$(val "$LH" wt-grant-renewal)" -1) sn="its newest renewal"
		fi
		elw "$LL" lw "$PR" "$E2" && [ "$(val "$LL" lw-mode)" = rw ]; check "wait: L's read-write remount is refused by H's promise, waits and is elected at term 2" $? "$(lrw "$LL" lw); $(val "$LL" lw-ms) ms; mode $(val "$LL" lw-mode)"
		[ "$(val "$LH" wt-refused)" = 1 ] && [ "$(val "$LH" wt-why)" = "$why" ] && [ "$(val "$LH" wt-answered7)" = 0 ]; check "wait: H refuses the gather once, promised by $why, and is asked for no term" $? "${LH:-?} refusals $(val "$LH" wt-refused) by $(val "$LH" wt-why), $(val "$LH" wt-left) ms left; terms refused PROMISED $(val "$LH" wt-answered7)"
		rf=$(num "$(val "$LH" wt-request-renewal)" -1)
		[ "$rf" -ge 0 ] && [ "$rf" -lt 10000 ]; check "wait: L's gather reached H inside L of H's newest renewal, where a grant would give two holders" $? "${LH:-?} the gather refused $rf ms after its newest renewal"
		ge=$(num "$(val "$LH" wt-grant-end)" -9999)
		[ "$since" -ge 10010 ] && [ "$ge" -ge -1 ]; check "wait: H grants term 2 at least W after $sn on its own clock, at or after the end its refusal named" $? "${LH:-?} serve of term 2 began $since ms after $sn, $ge ms after the refusal's end"
		rec "$LL" 2 2 1 && rec "$LH" 2 0 0; check "wait: the media carry L at term 2 held and H at term 2 not held" $? "L $(rr "$LL") H $(rr "$LH")";;
	lapse)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ]; check "lapse: L's remount to read-write elects it at term 1" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode)"
		f1=$(num "$(val "$LL" r1-from)" 0)
		if [ "$LAPSE" = grant ]; then
			[ "$f1" = 0 ] && [ "$(num "$(val "$LL" lease-renew-age)" 1)" = 0 ] && [ "$(val "$LH" rh-rc)" = 0 ]; check "lapse: H's renewal held from before the election, so L's only anchor is its grant's" $? "${LL:-?} anchored $f1 by its election, aged $(val "$LL" lease-renew-age) in all; hold rc $(val "$LH" rh-rc)"
		else
			[ "$f1" -ge 10 ] && [ "$(val "$LH" rh-rc)" = 0 ]; check "lapse: L anchored at least 10 renewals before H's renewal was held" $? "${LL:-?} anchored $f1; hold rc $(val "$LH" rh-rc)"
		fi
		lapsed_ok "$LL"; check "lapse: L's bound passes once, announced by its work 10 to 11 s after its newest majority anchor" $? "$(lapsed_show "$LL")"
		[ "$(num "$(val "$LL" lease-aged-after)" 1)" = 0 ] && [ "$(num "$(val "$LL" lease-refused-serve)" 0)" -ge 1 ]; check "lapse: after the bound L anchors nothing and refuses H's renewals" $? "${LL:-?} anchored after the lapse $(val "$LL" lease-aged-after), refused $(val "$LL" lease-refused-serve)"
		[ "$(num "$(val "$LH" lease-refused-by)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" lease-renewed-after)" 1)" = 0 ]; check "lapse: H records the refusal and no renewal after it" $? "${LH:-?} refused $(val "$LH" lease-refused-by), renewed after the first refusal $(val "$LH" lease-renewed-after)"
		# row 8: past its bound L is down, every read and write refused
		[ "$(val "$LL" lh-ready)" = 1 ] && [ "$(val "$LL" ld-down)" = 1 ] && [ "$(num "$(val "$LL" ld-create-rc)" 0)" != 0 ] && [ "$(val "$LL" ld-create-err)" = "Input/output error" ] &&
		    [ "$(val "$LL" ld-ls-err)" = "Input/output error" ] && [ "$(val "$LL" ld-sf-err)" = "Input/output error" ] &&
		    [ "$(val "$LL" ld-stat-rc)" = 0 ] && [ "$(val "$LL" ld-rl-err)" = "Input/output error" ] && [ "$(val "$LL" ld-getdents)" = EIO ] && [ "$(val "$LL" ld-mapsig)" = 7 ] &&
		    [ "$(val "$LL" ld-remount)" = EROFS ] && [ "$(val "$LL" ld-mode)" = rw ]
		check "lapse: past its bound L prints its down line once, refuses a create, an open, a syncfs, a readlink, a getdents and a mapped read of a descriptor and a mapping made before it, and its remount to read-only, and still answers a stat (row 8)" $? "${LL:-?} hold ready $(val "$LL" lh-ready); down $(val "$LL" ld-down); create rc $(val "$LL" ld-create-rc) '$(val "$LL" ld-create-err)'; open rc $(val "$LL" ld-ls-rc) '$(val "$LL" ld-ls-err)'; syncfs rc $(val "$LL" ld-sf-rc) '$(val "$LL" ld-sf-err)'; stat rc $(val "$LL" ld-stat-rc); readlink rc $(val "$LL" ld-rl-rc) '$(val "$LL" ld-rl-err)'; getdents $(val "$LL" ld-getdents); mapped read signal $(val "$LL" ld-mapsig); remount $(val "$LL" ld-remount), mode $(val "$LL" ld-mode)"
		rec "$LL" 1 1 1 && rec "$LH" 1 0 0; check "lapse: the media carry L at term 1 held and H at term 1 not held" $? "L $(rr "$LL") H $(rr "$LH")";;
	replica)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(val "$LL" lw2-rc)" = 0 ]; check "replica: L elected by its remount at term 1 writes two files as the holder" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode); writes $(val "$LL" lw-rc) $(val "$LL" lw2-rc)"
		[ "$(val "$LH" hr1-rc)" = 0 ] && [ -n "$(val "$LL" lw-sum)" ] && [ "$(val "$LH" hr1-sum)" = "$(val "$LL" lw-sum)" ]; check "replica: H, read-only, reads L's first file through L's element alone, its own element never holding it (R1)" $? "${LH:-?} rc $(val "$LH" hr1-rc) err '$(val "$LH" hr1-err)' sum $(val "$LH" hr1-sum), L's $(val "$LL" lw-sum)"
		[ "$(num "$(val "$LL" lb-writes)" 0)" -ge 20 ] && [ "$(num "$(val "$LH" hv-rounds)" 0)" -ge 10 ] && [ "$(val "$LH" hv-errors)" = 0 ] && [ "$(val "$LH" hv-badcheck)" = 0 ]; check "replica: while L writes and syncs, H's cold reads of the same root and files through it all succeed" $? "L wrote $(val "$LL" lb-writes); H rounds $(val "$LH" hv-rounds) errors $(val "$LH" hv-errors): $(val "$LH" hv-err); blocks refused $(val "$LH" hv-badcheck)"
		[ "$(val "$LL" lp-rc)" = 0 ] && [ "$(num "$(val "$LH" hw-rounds)" 0)" -ge 5 ] && [ "$(val "$LH" hw-errors)" = 0 ] && [ "$(val "$LH" hw-badcheck)" = 0 ]; check "replica: H lists a directory L took a name from and has not synced" $? "L rc $(val "$LL" lp-rc); H rounds $(val "$LH" hw-rounds) errors $(val "$LH" hw-errors): $(val "$LH" hw-err); blocks refused $(val "$LH" hw-badcheck); names $(val "$LH" hw-names)"
		[ "$(num "$(val "$LL" lx-writes)" 0)" -ge 200 ] && [ "$(num "$(val "$LH" hx-reads)" 0)" -ge 50 ] && [ "$(val "$LH" hy-rload_hold_ms)" = 200 ] && [ "$(val "$LH" hx-errors)" = 0 ] && [ "$(val "$LH" hx-badcheck)" = 0 ]; check "replica: two readers and two lookups at once of a file L writes over with no flush read no error and no refused block" $? "writes $(val "$LL" lx-writes); reads $(val "$LH" hx-reads), errors $(val "$LH" hx-errors) '$(val "$LH" hx-err)', blocks refused $(val "$LH" hx-badcheck)"
		[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(val "$LH" hr2-rc)" != 0 ] && [ "$(val "$LH" hr2-err)" = "Transport endpoint is not connected" ]; check "replica: with the link hung up H's element of L is detached and H's read of L's second file answers ENOTCONN" $? "${LH:-?} detached $(val "$LH" lease-detached), rc $(val "$LH" hr2-rc) err '$(val "$LH" hr2-err)'"
		[ "$(num "$(val "$LH" hr-remote)" 0)" -ge 100 ] && [ "$(val "$LH" hr-refetches)" = 0 ]; check "replica: H asks L for no block a second time" $? "$(val "$LH" hr-refetches) of $(val "$LH" hr-remote) remote operations"
		rec "$LL" 1 1 1 && reca "$LH" 1 1 0; check "replica: the media carry L at term 1 held and H at term 1 not held, its level the pass's" $? "L $(rr "$LL") H $(rr "$LH")";;
	syncfs)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ]; check "syncfs: L elected by its remount at term 1" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode)"
		[ "$(val "$LL" lease-ack-ms)" = 10000 ] && [ "$(val "$LL" sa-rc)" = 0 ] && [ "$(num "$(val "$LL" sa-wfail)" 1)" = 0 ] && [ "$(num "$(val "$LL" sa-ms)" 99999)" -lt 10000 ] && [ "$(num "$(val "$LH" sam-media)" 0)" -ge 1 ]; check "syncfs: a syncfs of L beside four fsync writers returns 0 within the bound, its file on H's device" $? "${LL:-?} rc $(val "$LL" sa-rc) '$(val "$LL" sa-err)' in $(val "$LL" sa-ms) ms, writers failed $(val "$LL" sa-wfail); ${LH:-?} names the file $(val "$LH" sam-media)"
		[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(val "$LL" sb-rc)" != 0 ] && [ "$(val "$LL" sb-err)" = "Connection timed out" ] && [ "$(val "$LL" sk-ack-ms)" = 3000 ] && [ "$(num "$(val "$LL" sb-ms)" 0)" -ge 3000 ] && [ "$(num "$(val "$LL" sb-ms)" 99999)" -lt 9000 ]; check "syncfs: with the link hung up a syncfs of L answers ETIMEDOUT at the acknowledgment's 3 s bound, inside L's own" $? "${LH:-?} detached $(val "$LH" lease-detached); ${LL:-?} lease_ack_ms $(val "$LL" sk-ack-ms), rc $(val "$LL" sb-rc) '$(val "$LL" sb-err)' in $(val "$LL" sb-ms) ms"
		[ "$(val "$LL" sf-frz)" = 0 ] && [ "$(val "$LL" sf-rc)" = 0 ] && [ "$(num "$(val "$LL" sf-ms)" 99999)" -lt 2000 ] && [ "$(val "$LL" sf-thaw)" = 0 ]; check "syncfs: a syncfs of frozen L returns 0 at once, the link hung up" $? "${LL:-?} freeze $(val "$LL" sf-frz), rc $(val "$LL" sf-rc) in $(val "$LL" sf-ms) ms, thaw $(val "$LL" sf-thaw)"
		[ "$(val "$LL" su-rc)" = 0 ] && [ "$(num "$(val "$LL" su-ms)" 99999)" -lt 5000 ] && [ "$(val "$LL" su-mount)" = 0 ]; check "syncfs: an unmount of L with a file to write and the link hung up does not wait" $? "${LL:-?} rc $(val "$LL" su-rc) in $(val "$LL" su-ms) ms, mounted read-only again $(val "$LL" su-mount)"
		;;
	full)
		# F1: L, the holder, reads H's room once H's VERIFIED is credited
		fr=$(num "$(val "$LH" fr-room)" 0); fq=$(num "$(val "$LH" fr-res)" 0); fcap=$((fr + fq / 2 + 8))
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LL" lease-credited)" 0)" -ge 1 ]; check "full: L elected at term 1, and its fsync of 1 MiB credited by H's VERIFIED" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode); write rc $(val "$LL" lw-rc) in $(val "$LL" lw-ms) ms; credits $(val "$LL" lease-credited)"
		[ "$FULL" = late ] || [ "$FULL" = long ] || [ "$FULL" = slowsnap ] || { [ "$(val "$LH" ff-rc)" = 0 ] && [ "$(val "$LH" ff-sync)" = 0 ] && [ "$fr" -ge $((FKEEP - 16)) ] && [ "$fr" -le $((FKEEP + 16)) ]; }; check "full: H's ROOT filled until H's device has about $FKEEP MiB above its reserve" $? "${LH:-?} fill $(val "$LH" ff-mib) MiB rc $(val "$LH" ff-rc) sync $(val "$LH" ff-sync); room ${fr} MiB, reserve ${fq} MiB"
		case $FULL in
		full)
			[ "$(val "$LL" fb-rc)" != 0 ] && [ "$(val "$LL" fb-err)" = "No space left on device" ] && [ "$(num "$(val "$LL" fb-mib)" 999)" -le "$fcap" ]; check "full: L's 512 MiB write is refused ENOSPC within H's room above half its reserve (F1)" $? "${LL:-?} rc $(val "$LL" fb-rc) '$(val "$LL" fb-err)', $(val "$LL" fb-mib) MiB written in $(val "$LL" fb-ms) ms, cap ${fcap} MiB"
			[ "$(val "$LL" fb-fs-rc)" = 0 ]; check "full: L's fsync of what was admitted returns 0, H holding it" $? "${LL:-?} rc $(val "$LL" fb-fs-rc) '$(val "$LL" fb-fs-err)' in $(val "$LL" fb-fs-ms) ms; credits $(val "$LL" lease-credited)";;
		long)
			[ "$(val "$LL" fb-rc)" = 0 ] && [ "$(num "$(val "$LL" fb-mib)" 0)" = "$LONG" ] && [ "$(val "$LL" fb-fs-rc)" = 0 ]; check "long: L's fsync of a file whose blocks take longer than one request's bound to cross returns 0" $? "${LL:-?} rc $(val "$LL" fb-rc), $(val "$LL" fb-mib) MiB; fsync rc $(val "$LL" fb-fs-rc) '$(val "$LL" fb-fs-err)' in $(val "$LL" fb-fs-ms) ms"
			# the scans L served of the inode that sent the most: how
			# many, the longest, the largest, the errors, and the ms the
			# whole file took to cross once, by the log's clock: the premise
			set -- $(sed -n 's/.*\[ *\([0-9.]*\)\] H2 SERVE scanall inum=\([0-9a-f]*\) fed=[0-9]* bytes=\([0-9]*\) error=\([0-9a-f]*\).* ms=\([0-9]*\)$/\2 \3 \4 \5 \1/p' "$FIXDIR/wire-run-$stamp-$(printf %s "$LL" | tr AB ab).klog" 2>/dev/null |
			    awk -v file=$((LONG * 1048576)) '{ b[$1] += $2; if (!($1 in f)) f[$1] = $5 * 1000 - $4; if (w[$1] < file) { w[$1] += $2; t[$1] = int($5 * 1000 - f[$1]) } n[$1]++; if ($4 > m[$1]) m[$1] = $4; if ($2 > z[$1]) z[$1] = $2; if ($3 !~ /^0+$/) e[$1]++ }
			    END { for (i in b) if (b[i] > b[k]) k = i; if (k != "") print n[k], m[k], z[k], e[k] + 0, t[k] }')
			[ $# = 5 ] && [ "$5" -gt 10000 ]; check "long: the file took longer than remote_timeout_ms to cross once, the premise" $? "${5:-none} ms over its first $LONG MiB served"
			[ $# = 5 ] && [ "$1" -ge $((LONG / 5)) ] && [ "$2" -lt 10000 ] && [ "$3" -le 4259840 ] && [ "$4" = 0 ]; check "long: L served it in pieces of 4 MiB, every one inside the bound" $? "${1:-no} scan(s), the longest ${2:-none} ms, the largest ${3:-none} bytes, ${4:-none} ended in error"
			fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
			cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
			nfl=$(grep -c ' FILE$' "$W/fp.a" 2>/dev/null)
			[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nfl" 0)" = 2 ] && cmp -s "$W/fp.a" "$W/fp.b"; check "long: the two images hold one CL, entry for entry and block for block, and are clean" $? "A $nfl file entries; $(diff "$W/fp.a" "$W/fp.b" 2>/dev/null | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb";;
		slowsnap)
			lk=$FIXDIR/wire-run-$stamp-$(printf %s "$LL" | tr AB ab).klog
			sl=$(sed -n '/hammer2: snapshot held 12000 ms/,$p' "$lk" 2>/dev/null | sed -n 's/.*H2 SERVE snapshot .* ms=\([0-9]*\)$/\1/p' | awk '$1 > 10000 { n++ } END { print n + 0 }')
			lt=$(grep -c 'late for its request, answers the next' "$lk" 2>/dev/null)
			[ "$(val "$LL" sh-snapshot_hold_ms)" = 12000 ] && [ "$(num "$sl" 0)" -ge 1 ]; check "slowsnap: L's snapshots outlast their request's bound, the premise" $? "hold $(val "$LL" sh-snapshot_hold_ms), snapshots served in over 10 s ${sl:-none}"
			[ "$(num "$lt" 0)" -ge 1 ]; check "slowsnap: a snapshot that came late answers H's next request" $? "${lt:-0} of them"
			[ "$(val "$LL" fb-rc)" = 0 ] && [ "$(val "$LL" fb-fs-rc)" = 0 ]; check "slowsnap: L's fsync returns 0" $? "${LL:-?} rc $(val "$LL" fb-rc); fsync rc $(val "$LL" fb-fs-rc) '$(val "$LL" fb-fs-err)' in $(val "$LL" fb-fs-ms) ms"
			fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
			cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
			[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(grep -c ' FILE$' "$W/fp.a" 2>/dev/null)" = 2 ] && cmp -s "$W/fp.a" "$W/fp.b"; check "slowsnap: the two images hold one CL, entry for entry and block for block, and are clean" $? "$(diff "$W/fp.a" "$W/fp.b" 2>/dev/null | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb";;
		oldpeer)
			[ "$(val "$LH" cs-vskew)" = 3 ] && [ "$(val "$LL" fb-rc)" = 0 ] && [ "$(num "$(val "$LL" fb-mib)" 0)" = 512 ]; check "oldpeer: H's VERIFIED carries no figure, and L admits all 512 MiB by its own room" $? "${LH:-?} skew $(val "$LH" cs-vskew); ${LL:-?} rc $(val "$LL" fb-rc) '$(val "$LL" fb-err)', $(val "$LL" fb-mib) MiB";;
		flushed)
			fw=$(( (fr + fq / 2) * 6 / 10 ))
			[ "$(val "$LL" w1-rc)" != 0 ] && [ "$(val "$LL" w1-err)" = "Connection timed out" ] && [ "$(num "$(val "$LL" w1-mib)" 0)" = "$fw" ]; check "flushed: with H's threads frozen L's first ${fw} MiB is committed and its fsync answers ETIMEDOUT" $? "${LL:-?} rc $(val "$LL" w1-rc) '$(val "$LL" w1-err)', $(val "$LL" w1-mib) MiB in $(val "$LL" w1-ms) ms"
			[ "$(val "$LL" w2-rc)" != 0 ] && [ "$(val "$LL" w2-err)" = "No space left on device" ] && [ "$(num "$(val "$LL" w2-mib)" 999)" -lt "$fw" ]; check "flushed: L's second ${fw} MiB is refused partway, the first charged against H's room with no new VERIFIED" $? "${LL:-?} rc $(val "$LL" w2-rc) '$(val "$LL" w2-err)', $(val "$LL" w2-mib) MiB";;
		nolink)
			[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" lease-hint-unsent)" 0)" -ge 1 ]; check "nolink: the relay hung up, H detached, and L's next hint refused by the dead link" $? "${LH:-?} detached $(val "$LH" lease-detached); ${LL:-?} hints unsent $(val "$LL" lease-hint-unsent), lx rc $(val "$LL" lx-rc) '$(val "$LL" lx-err)'"
			[ "$(val "$LL" fb-rc)" = 0 ] && [ "$(num "$(val "$LL" fb-mib)" 0)" = 256 ] && [ 256 -gt "$fcap" ]; check "nolink: with no link L admits all 256 MiB by its own room inside its bound, past H's last figure, a silent replica not a full disk" $? "${LL:-?} rc $(val "$LL" fb-rc) '$(val "$LL" fb-err)', $(val "$LL" fb-mib) MiB in $(val "$LL" fb-ms) ms, H's cap ${fcap} MiB";;
		late)
			[ "$(val "$LH" ff-rc)" = 0 ] && [ "$(num "$(val "$LH" ff-room)" 999)" -le 80 ] && [ "$(val "$LL" fb-rc)" = 0 ] && [ "$(num "$(val "$LL" fb-mib)" 0)" = 256 ]; check "late: H filled to about 64 MiB after the credit, and L admits its 256 MiB on the older figure" $? "${LH:-?} room $(val "$LH" ff-room) MiB; ${LL:-?} rc $(val "$LL" fb-rc) '$(val "$LL" fb-err)', $(val "$LL" fb-mib) MiB"
			[ "$(val "$LL" fb-fs-rc)" != 0 ] && [ "$(val "$LL" fb-fs-err)" = "Connection timed out" ] && [ "$(num "$(val "$LH" fs-verified)" 1)" = 0 ] && [ "$(num "$(val "$LH" ft-listed)" 0)" = 1 ]; check "late: L's fsync answers ETIMEDOUT, H's passes verify nothing, and H's target snapshot stays (F2's residual)" $? "${LL:-?} rc $(val "$LL" fb-fs-rc) '$(val "$LL" fb-fs-err)' in $(val "$LL" fb-fs-ms) ms; ${LH:-?} begins $(val "$LH" fs-begins), verified $(val "$LH" fs-verified), target listed $(val "$LH" ft-listed)"
			hk=$FIXDIR/wire-run-$stamp-$(printf %s "$LH" | tr AB ab).klog
			hcut=$(grep 'syncsnap: level clindex' "$hk" 2>/dev/null | tail -1 | sed -n 's/.* cut \([0-9a-f]\{16\}\) error 0$/\1/p')
			nh=$(lrows "$LH" | grep -c .); kh=$(lrows "$LH" | grep -c " term 1 data_term 1 held 0 cut 0x$hcut ")
			[ "$fb" = 0 ] && [ "$fa" = 0 ] && [ -n "$hcut" ] && [ "$nh" -ge 1 ] && [ "$kh" = "$nh" ]; check "late: both images check clean, and H's rows carry its last verified term and cut" $? "fsck A $fa B $fb; H $(rr "$LH"), H's last level cut ${hcut:-none}";;
		esac
		rec "$LL" 1 1 1; check "full: the media carry L at term 1 held" $? "L $(rr "$LL") H $(rr "$LH")";;
	prune)
		# the window opens at the snapshot's switch, so its first
		# verification is the thread's first and unpruned; a pass after it
		# may prune, which the KASAN build's slower write lets into the
		# window (lease22's final batch, wire-run-20261218-015133)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-pruned)" 9)" -lt "$(num "$(val "$LH" cp-verified)" 0)" ] && [ "$(num "$(val "$LH" cp-commit-ok)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-ack-ok)" 0)" -ge 1 ]
		check "prune: L elected writes a file, and H's unpruned pass verifies, commits and is credited" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc) in $(val "$LL" lw-ms) ms; ${LH:-?} verified $(val "$LH" cp-verified), pruned $(val "$LH" cp-pruned), commits $(val "$LH" cp-commit-ok), credited $(val "$LH" cp-ack-ok)"
		pnw="1 48 0"; [ "$PRUNEARM" = set ] || pnw="0 48 1"
		if [ "$(val "$LH" pn-prune)" != "$pnw" ] || { [ "$PRUNEARM" = set ] && [ "$(num "$(val "$LH" pp-pruned)" 0)" = 0 ]; }; then
			VOID="${VOID:+$VOID; }prune: no pass on H verified pruned (sync_prune, sync_prune_k and sync_walks $(val "$LH" pn-prune); L's bulk $(val "$LL" lb-files) file(s) rc $(val "$LL" lb-rc), its pass on H verified $(val "$LH" pb-verified) and pruned $(val "$LH" pb-pruned); pruned $(val "$LH" pp-pruned) of $(val "$LH" pp-verified) verified)"
		else
			# 7b: with sync_prune at 0 a lease replica still prunes
			if [ "$PRUNEARM" = default ]; then
				[ "$(num "$(val "$LH" pp-pruned)" 0)" -ge 1 ]; check "prune: H, a lease replica, prunes with sync_prune 0 and sync_walks 1 as loaded (7b)" $? "${LH:-?} sync_prune, sync_prune_k and sync_walks $(val "$LH" pn-prune); pruned $(val "$LH" pp-pruned) of $(val "$LH" pp-verified) verified; L's bulk $(val "$LL" lb-files) file(s), its pass on H verified $(val "$LH" pb-verified)"
			fi
			# 7b, choice (b): on a lease replica a pruned verification
			# records, commits and acknowledges, its target goes, and
			# the next pass's, taken at the same verdict, is committed
			[ "$(num "$(val "$LH" pp-credited)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" pp-keeps)" 1)" = 0 ] && [ "$(num "$(val "$LH" pp-tgt)" 0)" = 1 ] && [ "$(num "$(val "$LH" pp-commit-ok)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" pp-ack-ok)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" pp-staged-lw2)" 0)" -ge 1 ] && [ "$(val "$LL" lease-ack-ms)" = 10000 ] && [ "$(val "$LL" lw2-rc)" = 0 ] && [ "$(num "$(val "$LL" lw2-ms)" 99999)" -lt 10000 ]
			check "prune: a pruned verification on the lease replica is credited, commits L's file to H's device and acknowledges it, with the next pass's target in place of its own, and L's fsync returns 0 inside the bound (7b)" $? "${LH:-?} verified $(val "$LH" pp-verified), pruned $(val "$LH" pp-pruned), credited $(val "$LH" pp-credited), kept the target $(val "$LH" pp-keeps), target on H's device $(val "$LH" pp-tgt), commits $(val "$LH" pp-commit-ok), acknowledged $(val "$LH" pp-ack-ok), lw2 on H's device $(val "$LH" pp-staged-lw2); ${LL:-?} lease_ack_ms $(val "$LL" lease-ack-ms), rc $(val "$LL" lw2-rc) '$(val "$LL" lw2-err)' in $(val "$LL" lw2-ms) ms"
			# the level the credited pass recorded is H's on its rows
			hk=$FIXDIR/wire-run-$stamp-$(printf %s "$LH" | tr AB ab).klog
			pcut=$(awk '/syncsnap: pruned verification clindex [0-9]* credited, / { print c; exit } /syncsnap: begin clindex/ { c = "" } /syncsnap: level clindex [0-9]* cut [0-9a-f]* error 0$/ { c = $0; sub(/.* cut /, "", c); sub(/ .*/, "", c) }' "$hk" 2>/dev/null)
			[ -n "$pcut" ] && [ "$pcut" != 0000000000000000 ]; check "prune: the credited pruned pass recorded H's level at its own cut (7b)" $? "${LH:-?} level cut inside the first credited pass ${pcut:-none}"
			# a new term: L's remount to read-only and back elects it at
			# term 2; H's first pass after runs unpruned, and the pass after
			# that prunes and is credited again (7b, section 7)
			[ "$(val "$LL" lo-rc)" = 0 ] && elw "$LL" lj "$PR" "$E2" && [ "$(val "$LL" lw3-rc)" = 0 ] && [ "$(num "$(val "$LH" pt-newterm)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" pt-pruned)" 1)" = 0 ] && [ "$(num "$(val "$LH" pt-ack-ok)" 0)" -ge 1 ]
			check "prune: in the term L's second election starts, H's first verified pass is unpruned and credited (7b, section 7)" $? "read-only rc $(val "$LL" lo-rc); $(lrw "$LL" lj); lw3 rc $(val "$LL" lw3-rc) in $(val "$LL" lw3-ms) ms; ${LH:-?} new-term refusals $(val "$LH" pt-newterm), verified $(val "$LH" pt-verified), pruned $(val "$LH" pt-pruned), acknowledged $(val "$LH" pt-ack-ok)"
			[ "$(val "$LL" lw4-rc)" = 0 ] && [ "$(num "$(val "$LH" pq-credited)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" pq-staged-lw4)" 0)" -ge 1 ]
			check "prune: after an unpruned verification in the new term H prunes and is credited again" $? "lw4 rc $(val "$LL" lw4-rc) in $(val "$LL" lw4-ms) ms; ${LH:-?} pruned $(val "$LH" pq-pruned), credited $(val "$LH" pq-credited), lw4 on H's device $(val "$LH" pq-staged-lw4)"
		fi
		;;
	pruneraise)
		# 7b, code review round 2's B1: a term raised while a pruned pass
		# on H holds before its verdict; the level written in the new term
		# would credit a pruned pass as the new term's first verification
		# premise: H's held pass is pruned, no new-term pass came before it
		# (so its prune was decided in the old term), and L's second
		# election, whose majority needs H's grant, ended while the hold
		# was still on: the term moved between the decision and the verdict
		if [ "$PRUNEARM" = whole ]; then
			if [ "$(num "$(val "$LH" hd-held)" 0)" -lt 1 ] || [ "$(num "$(val "$LH" vx-early)" 1)" != 0 ] || [ "$(num "$(val "$LH" vx-pruned)" 1)" != 0 ] || [ "$(val "$LL" lo-rc)" != 0 ] || ! elw "$LL" lj "$PR" "$E2"; then
				VOID="${VOID:+$VOID; }pruneraise: no term raised between an unpruned verdict on H and its level (held $(val "$LH" hd-held), ended before L's election returned $(val "$LH" vx-early), pruned passes $(val "$LH" vx-pruned); L's read-only rc $(val "$LL" lo-rc), $(lrw "$LL" lj))"
			else
				[ "$(val "$LH" vx-level)" = 0 ] && [ "$(val "$LH" vx-commit)" = 0 ] && [ "$(val "$LH" vx-term)" = 2 ] && [ "$(num "$(val "$LH" vx-media-lw)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" vx-media-lw2)" 0)" -ge 1 ]
				check "pruneraise: the unpruned pass held over the raise records term 2's level, and what L had saved in term 1 is on H" $? "${LH:-?} level error $(val "$LH" vx-level), commit error $(val "$LH" vx-commit), term $(val "$LH" vx-term), lw $(val "$LH" vx-media-lw) and lw2 $(val "$LH" vx-media-lw2) on its device; $(lrw "$LL" lj)"
				[ "$(val "$LL" lw3-rc)" = 0 ] && [ "$(num "$(val "$LH" px-ack-ok)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" px-media-lw3)" 0)" -ge 1 ]
				check "pruneraise: L's save in term 2 is answered by a pass after that level, and is on H" $? "${LH:-?} acknowledged $(val "$LH" px-ack-ok), lw3 on its device $(val "$LH" px-media-lw3); lw3 rc $(val "$LL" lw3-rc) in $(val "$LL" lw3-ms) ms"
			fi
		elif [ "$(val "$LH" pn-prune)" != "$([ "$PRUNEARM" = set ] && echo "1 48 0" || echo "0 48 1")" ] || [ "$(num "$(val "$LH" vx-held)" 0)" != 1 ] || [ "$(num "$(val "$LH" vx-early)" 1)" != 0 ] || [ "$(num "$(val "$LH" vx-newterm-before)" 1)" != 0 ] || [ "$(val "$LL" lo-rc)" != 0 ] || ! elw "$LL" lj "$PR" "$E2"; then
			VOID="${VOID:+$VOID; }pruneraise: no term raised inside a held pruned verdict on H (prune $(val "$LH" pn-prune), hold $(val "$LH" vh-vhold) ms, held $(val "$LH" vx-held), ended before L's election returned $(val "$LH" vx-early), new-term passes before the hold $(val "$LH" vx-newterm-before); L's read-only rc $(val "$LL" lo-rc), $(lrw "$LL" lj))"
		else
			vv=$(val "$LH" vx-verdict); vk=${vv%% *}; va=${vv#* }
			[ "$(num "$(val "$LH" vx-stale)" 0)" -ge 1 ] && [ "$vk" = keeps ] && [ "$va" = 0 ]
			check "pruneraise: the held pruned pass whose term moved records no level (ESTALE), acknowledges nothing and keeps its target (7b, review round 2)" $? "${LH:-?} level lines refused stale $(val "$LH" vx-stale), verdict ${vk:-none}, acknowledgments before it ${va:-none}; $(lrw "$LL" lj)"
			[ "$(num "$(val "$LH" px-newterm)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" px-pruned)" 1)" = 0 ] && [ "$(num "$(val "$LH" px-ack-ok)" 0)" -ge 1 ] && [ "$(val "$LL" lw3-rc)" = 0 ]
			check "pruneraise: H's next verified pass, the new term's first, is unpruned and credited (section 7)" $? "${LH:-?} new-term refusals $(val "$LH" px-newterm), verified $(val "$LH" px-verified), pruned $(val "$LH" px-pruned), acknowledged $(val "$LH" px-ack-ok); lw3 rc $(val "$LL" lw3-rc) in $(val "$LL" lw3-ms) ms"
		fi
		;;
	copy)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(val "$LL" lw2-rc)" = 0 ]; check "copy: L elected by its remount at term 1 writes two files as the holder" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode); write rc $(val "$LL" lw-rc) and $(val "$LL" lw2-rc)"
		[ "$(val "$LH" cs-snap)" = 1 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw2)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-refused)" 1)" = 0 ] && [ "$(val "$LH" cp-sync-rc)" = 0 ]; check "copy: H's pass, its source the holder's element, verifies and writes L's two files to H's own media, committed by ROOT's sync" $? "${LH:-?} sync_snapshot $(val "$LH" cs-snap), verified $(val "$LH" cp-verified) after $(val "$LH" cp-wait) s, on H's media before the sync lw $(val "$LH" cp-staged-lw) lw2 $(val "$LH" cp-staged-lw2), sync rc $(val "$LH" cp-sync-rc), after lw $(val "$LH" cp-media-lw) lw2 $(val "$LH" cp-media-lw2), refusals $(val "$LH" cp-refused)"
		[ "$(num "$(val "$LH" cp-staged-lw)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-staged-lw2)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-commit-ok)" 0)" -ge 1 ]; check "copy: H's own commit at the verdict puts L's two files on H's device before any other sync (row 7)" $? "${LH:-?} commits at error 0 $(val "$LH" cp-commit-ok), on H's device before ROOT's sync lw $(val "$LH" cp-staged-lw) lw2 $(val "$LH" cp-staged-lw2)"
		# row 7, part b: the commit's VERIFIED, credited by L at the
		# tickets its snapshot's sync took, L's two fsyncs among them; the
		# snapshot pass is on before L writes, so a pass before the first
		# write may credit a lower ticket, and the largest is read
		lk=$FIXDIR/wire-run-$stamp-$(printf %s "$LL" | tr AB ab).klog
		ltk=$(grep 'lease: verified from' "$lk" 2>/dev/null | sed -n 's/.* ticket \([0-9]*\) acked .*/\1/p' | sort -n | tail -1)
		[ "$(num "$(val "$LH" cp-ack-ok)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-ack-stale)" 1)" = 0 ] && [ "$(num "$ltk" 0)" -ge 2 ]; check "copy: H's VERIFIED after its commit is credited by L at the tickets of the snapshot it verified (row 7, part b)" $? "${LH:-?} answered credited $(val "$LH" cp-ack-ok) not $(val "$LH" cp-ack-stale); ${LL:-?} largest credit at ticket ${ltk:-none}"
		# row 7, part c: each fsync of the holder returns once a replica holds
		# its commit; with the link hung up none can, and the bound answers.
		# One acked line at least: a pass that reads the ticket while that
		# fsync's commit runs credits it before the wait, which prints none
		# the hint: H's thread signalled by lw's and lw2's at least; lw3's
		# and the ended step's, after the cut, end in error before the bound
		[ "$(num "$(val "$LH" lease-hint-recv)" 0)" -ge 2 ] && [ "$(num "$(val "$LL" lease-hint-unsent)" 9)" -le 2 ]; check "copy: each of L's fsyncs hints H's thread (row 7, W1')" $? "${LH:-?} hints served $(val "$LH" lease-hint-recv), ${LL:-?} unsent $(val "$LL" lease-hint-unsent), fsyncs in $(val "$LL" lw-ms) and $(val "$LL" lw2-ms) ms"
		[ "$(val "$LL" lw-rc)" = 0 ] && [ "$(val "$LL" lw2-rc)" = 0 ] && [ "$(num "$(val "$LL" lease-fsync-acked)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" lw-ms)" 99999)" -lt 30000 ] && [ "$(num "$(val "$LL" lw2-ms)" 99999)" -lt 30000 ]; check "copy: L's two fsyncs return 0 once H's commit is credited, within the bound (row 7, part c)" $? "${LL:-?} rc $(val "$LL" lw-rc) and $(val "$LL" lw2-rc) in $(val "$LL" lw-ms) and $(val "$LL" lw2-ms) ms, waits credited $(val "$LL" lease-fsync-acked), idle $(val "$LL" lease-fsync-idle), errors '$(val "$LL" lw-err)' '$(val "$LL" lw2-err)'"
		[ "$(val "$LL" ck-ack-ms)" = 3000 ] && [ "$(val "$LL" lw3-rc)" != 0 ] && [ "$(val "$LL" lw3-err)" = "Connection timed out" ] && [ "$(num "$(val "$LL" lw3-ms)" 0)" -ge 3000 ] && [ "$(num "$(val "$LL" lw3-ms)" 99999)" -lt 9000 ] && [ "$(num "$(val "$LL" lease-fsync-timeout)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" lw3-own)" 0)" -ge 1 ]; check "copy: with the link hung up L's third fsync answers ETIMEDOUT at the acknowledgment's 3 s bound, inside L's own, its file on L's own device (row 7, part c)" $? "${LL:-?} lease_ack_ms $(val "$LL" ck-ack-ms), rc $(val "$LL" lw3-rc) '$(val "$LL" lw3-err)' in $(val "$LL" lw3-ms) ms, timeouts $(val "$LL" lease-fsync-timeout), on L's device $(val "$LL" lw3-own)"
		[ "$(val "$LL" ce-wchan)" = hammer2_lease_ack_wait ] && [ "$(val "$LL" ce-remount-rc)" = 0 ] && [ "$(val "$LL" ce-rc)" != 0 ] && [ "$(val "$LL" ce-err)" = "Input/output error" ] && [ "$(num "$(val "$LL" ce-ms)" 99999)" -lt 10000 ] && [ "$(num "$(val "$LL" lease-fsync-ended)" 0)" -ge 1 ]; check "copy: an fsync waiting on L when its remount to read-only ends the term answers EIO before the bound (row 7, part c)" $? "${LL:-?} fsync asleep in $(val "$LL" ce-wchan), remount rc $(val "$LL" ce-remount-rc), fsync rc $(val "$LL" ce-rc) '$(val "$LL" ce-err)' in $(val "$LL" ce-ms) ms, ended $(val "$LL" lease-fsync-ended), timeouts $(val "$LL" lease-fsync-timeout)"
		[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cn-noquorum)" 0)" -ge 2 ] && [ "$(num "$(val "$LH" cn-verified)" 1)" = 0 ] && [ "$(num "$(val "$LH" cn-refused)" 1)" = 0 ] && [ "$(num "$(val "$LH" cn-media-lw3)" 1)" = 0 ] && [ "$(num "$(val "$LH" cn-media-lw)" 0)" -ge 1 ]; check "copy: with the link hung up H's passes find no source, verify nothing, refuse nothing, and L's third file stays off H's media" $? "${LH:-?} detached $(val "$LH" lease-detached), no-source passes $(val "$LH" cn-noquorum), verified $(val "$LH" cn-verified), refusals $(val "$LH" cn-refused), on H's media lw $(val "$LH" cn-media-lw) lw3 $(val "$LH" cn-media-lw3)"
		# H's verified pass records its level: term 1, not held, its cut
		hk=$FIXDIR/wire-run-$stamp-$(printf %s "$LH" | tr AB ab).klog
		hcut=$(grep 'syncsnap: level clindex' "$hk" 2>/dev/null | tail -1 | sed -n 's/.* cut \([0-9a-f]\{16\}\) error 0$/\1/p')
		nh=$(lrows "$LH" | grep -c .); kh=$(lrows "$LH" | grep -c " term 1 data_term 1 held 0 cut 0x$hcut ")
		rec "$LL" 1 1 1 && [ -n "$hcut" ] && [ "$hcut" != 0000000000000000 ] && [ "$nh" -ge 1 ] && [ "$kh" = "$nh" ]; check "copy: the media carry L at term 1 held, and H at term 1, data_term 1, not held, with its last verified cut" $? "L $(rr "$LL") H $(rr "$LH"), H's last level cut ${hcut:-none}";;
	promote)
		# hgt <a> <b>: a above b, both 16 hex digits, so the order is the text's
		hgt() { [ ${#1} = 16 ] && [ ${#2} = 16 ] && [ "$1" != "$2" ] && printf '%s\n%s\n' "$2" "$1" | LC_ALL=C sort -c 2>/dev/null; }
		hk=$FIXDIR/wire-run-$stamp-$(printf %s "$LH" | tr AB ab).klog
		hcut=$(grep 'syncsnap: level clindex' "$hk" 2>/dev/null | grep ' error 0$' | tail -1 | sed -n 's/.* cut \([0-9a-f]\{16\}\) error 0$/\1/p')
		rr8=$(val "$LH" rb-raise); rt=$(echo "$rr8" | cut -d' ' -f1); ro8=$(echo "$rr8" | cut -d' ' -f2); rn=$(echo "$rr8" | cut -d' ' -f3); rcut=$(echo "$rr8" | cut -d' ' -f4); rroot=$(echo "$rr8" | cut -d' ' -f5)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ] && [ -n "$hcut" ] && [ "$hcut" != 0000000000000000 ]; check "promote: L elected at term 1 writes lw, and H's verified pass copies it and records its cut" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), lw on H's media $(val "$LH" cp-media-lw), cut ${hcut:-none}"
		[ "$(num "$(val "$LH" hd-held)" 0)" = 1 ] && { [ "$PROMOTE" = level ] || [ "$(num "$(val "$LH" hd-acted)" 0)" -ge 1 ]; } && [ "$(val "$LL" lw2-rc)" != 0 ] && [ "$(val "$LL" lw2-err)" = "Connection timed out" ]; check "promote: H's next pass copies lw2 in its first round and is held there, lw2 unacknowledged on L" $? "${LH:-?} holds $(val "$LH" hd-held), the round acted $(val "$LH" hd-acted); ${LL:-?} lw2 rc $(val "$LL" lw2-rc) '$(val "$LL" lw2-err)'"
		lk=$FIXDIR/wire-run-$stamp-$(printf %s "$LL" | tr AB ab).klog
		lreg=$(grep -c 'remote element CL registered at clindex' "$lk" 2>/dev/null)
		[ "$(val "$LL" lo-cl-umount-rc)" = 0 ] && [ "$(val "$LL" lo-root-umount-rc)" = 0 ] && [ "$(val "$LL" lo-root-mount-rc)" = 0 ] && [ "$(val "$LL" lo-cl-mount-rc)" = 0 ] && [ "$(val "$LL" lo-rc)" = 0 ] && [ "$(val "$LH" dl-rc)" = 0 ] && [ "$(num "$lreg" 0)" -ge 1 ] && [ "$(num "$(val "$LH" hp-reg)" 0)" -ge 1 ] && [ "$(val "$LL" rl-lease_rec_lost)" = 1 ]; check "promote: L ends its term by unmount and a read-only mount (section 7), both sides dial again and ask each other's record, and L answers with a lost one" $? "${LH:-?} detached $(val "$LH" lease-detached); ${LL:-?} unmounts $(val "$LL" lo-cl-umount-rc) $(val "$LL" lo-root-umount-rc), mounts $(val "$LL" lo-root-mount-rc) $(val "$LL" lo-cl-mount-rc), dial $(val "$LL" lo-rc), registrations ${lreg:-?}; ${LH:-?} dial $(val "$LH" dl-rc), registered $(val "$LH" hp-reg); lease_rec_lost $(val "$LL" rl-lease_rec_lost)"
		if [ "$PROMOTE" = frozen ]; then
			[ "$(val "$LH" fz-started)" = 1 ] && [ "$(val "$LH" fw-rc)" = 0 ] && [ "$(val "$LH" fu-rc)" = 0 ] && [ "$(num "$(val "$LH" thr-freeze)" 0)" -ge 1 ]; check "promote: H's ROOT is frozen across the remount and thawed after it, H's sync threads frozen first" $? "${LH:-?} freeze started $(val "$LH" fz-started), freeze rc $(val "$LH" fw-rc), sync threads frozen $(val "$LH" thr-freeze), thaw rc $(val "$LH" fu-rc)"
			[ "$(val "$LH" hp-rc)" != 0 ] && [ "$(val "$LH" hp-mode)" = ro ] && [ "$(val "$LH" hp-clid)" = "$ca" ] && case "$(val "$LH" hp-last)" in "the rollback did not verify, error 16, term 2, "*) true;; *) false;; esac; check "promote: H's remount to read-write wins term 2, the refused rollback answers EBUSY, and H stays read-only" $? "${LH:-?} rc $(val "$LH" hp-rc) '$(val "$LH" hp-err)', mode $(val "$LH" hp-mode), $(val "$LH" hp-lines) line(s), last: $(val "$LH" hp-last)"
			[ "$(num "$(val "$LH" rb-asked)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-ended)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-refused)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-verified)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-notver)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-notarget)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-tgt)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-raises)" 1)" = 0 ]; check "promote: the election asks H's thread for the rollback, which ends the held pass and is refused on the frozen device; the target is kept and nothing is raised" $? "${LH:-?} asked $(val "$LH" rb-asked), pass ended $(val "$LH" rb-ended), refused $(val "$LH" rb-refused), verified $(val "$LH" rb-verified) not $(val "$LH" rb-notver), no target $(val "$LH" rb-notarget), target listed $(val "$LH" rb-tgt), raises $(val "$LH" rb-raises)"
			nh=$(lrows "$LH" | grep -c .); kh=$(lrows "$LH" | grep -c " term 2 data_term 1 held 0 cut 0x$hcut ")
			[ -n "$hcut" ] && [ "$nh" -ge 1 ] && [ "$kh" = "$nh" ]; check "promote: H's media keep data_term 1, not held, and the cut it verified at; only the term it granted moved" $? "H $(rr "$LH"), level cut ${hcut:-none}"
		elif [ "$PROMOTE" = level ]; then
			[ "$(val "$LH" hp-rc)" = 0 ] && [ "$(val "$LH" hp-mode)" = rw ] && [ "$(val "$LH" hp-clid)" = "$ca" ] && [ "$(val "$LH" hp-last)" = "elected, error 0, term 2, members 2, records 2, votes 2, peer CL, record term 2 data_term 2 held 1" ]; check "promote: H's remount to read-write elects it at term 2 inside the level hold" $? "${LH:-?} rc $(val "$LH" hp-rc), mode $(val "$LH" hp-mode), $(val "$LH" hp-lines) line(s), last: $(val "$LH" hp-last)"
			[ "$(num "$(val "$LH" rb-asked)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-notarget)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-tgt)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-raises)" 0)" = 1 ] && [ "$rt" = 2 ] && [ "$rcut" = "$hcut" ] && hgt "$rn" "$rcut" && hgt "$rn" "$rroot"; check "promote: the held pass deleted its target, so the election asks no rollback, and rule 1 raises past the recorded cut and the root" $? "${LH:-?} asked $(val "$LH" rb-asked), no target $(val "$LH" rb-notarget), target listed $(val "$LH" rb-tgt), raises $(val "$LH" rb-raises): term ${rt:-?}, id ${ro8:-?} to ${rn:-?}, cut ${rcut:-?} (level ${hcut:-none}), root ${rroot:-?}"
			[ "$(num "$(val "$LH" lv-ended)" 0)" = 1 ] && [ "$(val "$LH" lv-error)" = 116 ]; check "promote: the held pass's level, read after the election took the term, is refused ESTALE" $? "${LH:-?} level hold ended $(val "$LH" lv-ended), level cut $(val "$LH" lv-cut) error $(val "$LH" lv-error)"
			[ "$(val "$LH" hr1-rc)" = 0 ] && [ "$(val "$LH" hr1-sum)" = "$(val "$LL" lw-sum)" ] && [ "$(val "$LH" hr2-rc)" = 0 ] && [ "$(val "$LH" hr2-sum)" = "$(val "$LL" lw2-sum)" ] && [ "$(val "$LH" hw-rc)" = 0 ]; check "promote: H, the holder, serves lw and lw2 as the verified pass copied them, and writes" $? "${LH:-?} lw rc $(val "$LH" hr1-rc) sum $(val "$LH" hr1-sum) against L's $(val "$LL" lw-sum); lw2 rc $(val "$LH" hr2-rc) sum $(val "$LH" hr2-sum) against L's $(val "$LL" lw2-sum); write rc $(val "$LH" hw-rc) '$(val "$LH" hw-err)'"
			nh=$(lrows "$LH" | grep -c .); kh=$(lrows "$LH" | grep -c " term 2 data_term 2 held 1 cut 0x$hcut ")
			[ -n "$hcut" ] && [ "$nh" -ge 1 ] && [ "$kh" = "$nh" ]; check "promote: H's media carry it at term 2 held at the cut recorded before the election, not the held pass's level" $? "H $(rr "$LH"), level cut ${hcut:-none}"
		else
			[ "$(val "$LH" hp-rc)" = 0 ] && [ "$(val "$LH" hp-mode)" = rw ] && [ "$(val "$LH" hp-clid)" = "$ca" ] && [ "$(val "$LH" hp-last)" = "elected, error 0, term 2, members 2, records 2, votes 2, peer CL, record term 2 data_term 2 held 1" ]; check "promote: H's remount to read-write elects it at term 2" $? "${LH:-?} rc $(val "$LH" hp-rc), mode $(val "$LH" hp-mode), $(val "$LH" hp-lines) line(s), last: $(val "$LH" hp-last)"
			[ "$(num "$(val "$LH" rb-asked)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-ended)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-verified)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-notver)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-notarget)" 1)" = 0 ] && [ "$(num "$(val "$LH" rb-tgt)" 1)" = 0 ]; check "promote: the election asks H's thread for the rollback, which ends the held pass, verifies, and the target is deleted" $? "${LH:-?} asked $(val "$LH" rb-asked), pass ended $(val "$LH" rb-ended), rollbacks verified $(val "$LH" rb-verified) not $(val "$LH" rb-notver), no target $(val "$LH" rb-notarget), rounds $(val "$LH" rb-rounds), target listed $(val "$LH" rb-tgt)"
			[ "$(num "$(val "$LH" rb-raises)" 0)" = 1 ] && [ "$rt" = 2 ] && [ "$rcut" = "$hcut" ] && hgt "$rn" "$rcut" && hgt "$rn" "$rroot"; check "promote: rule 1 raises H's transaction id past its recorded cut and its element root's newest at term 2" $? "${LH:-?} raises $(val "$LH" rb-raises): term ${rt:-?}, id ${ro8:-?} to ${rn:-?}, cut ${rcut:-?} (level ${hcut:-none}), root ${rroot:-?}"
			[ "$(val "$LH" hr1-rc)" = 0 ] && [ "$(val "$LH" hr1-sum)" = "$(val "$LL" lw-sum)" ] && [ "$(val "$LH" hr2-rc)" != 0 ] && [ "$(val "$LH" hr2-err)" = "No such file or directory" ] && [ "$(val "$LH" hw-rc)" = 0 ]; check "promote: H, the holder, serves lw as L wrote it and not lw2, and writes" $? "${LH:-?} lw rc $(val "$LH" hr1-rc) sum $(val "$LH" hr1-sum) against L's $(val "$LL" lw-sum); lw2 rc $(val "$LH" hr2-rc) '$(val "$LH" hr2-err)'; write rc $(val "$LH" hw-rc) '$(val "$LH" hw-err)'"
			if [ "$PROMOTE" = long ]; then
				[ "$(num "$(val "$LH" rb-p3held)" 0)" = 1 ] && [ "$(num "$(val "$LH" rb-rounds)" 0)" -ge 2 ] && [ "$(grep -c 'lease term 2 asked again: its rollback took' "$hk" 2>/dev/null)" = 1 ] && [ "$(num "$(val "$LH" rb-down)" 1)" = 0 ]; check "promote: after a rollback held 12 s, longer than L, H asks for the term again and is not down" $? "${LH:-?} rollback holds $(val "$LH" rb-p3held), rounds $(val "$LH" rb-rounds), renewals served while it waited $(val "$LH" rb-renew), down lines $(val "$LH" rb-down)"
			fi
			nh=$(lrows "$LH" | grep -c .); kh=$(lrows "$LH" | grep -c " term 2 data_term 2 held 1 cut 0x$hcut ")
			[ -n "$hcut" ] && [ "$nh" -ge 1 ] && [ "$kh" = "$nh" ]; check "promote: H's media carry it at term 2 held, its cut the one it verified at" $? "H $(rr "$LH"), level cut ${hcut:-none}"
		fi;;
	demote)
		hk=$FIXDIR/wire-run-$stamp-$(printf %s "$LH" | tr AB ab).klog
		hcut=$(grep 'syncsnap: level clindex' "$hk" 2>/dev/null | grep ' error 0$' | tail -1 | sed -n 's/.* cut \([0-9a-f]\{16\}\) error 0$/\1/p')
		fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
		cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
		fpl=$W/fp.$(printf %s "$LL" | tr AB ab); fph=$W/fp.$(printf %s "$LH" | tr AB ab)
		nfh=$(grep -c ' FILE$' "$fph" 2>/dev/null); ndh=$(grep -c '^data ' "$fph" 2>/dev/null)
		nlb=$(grep -c '^dirent "lease-lb" ' "$fpl" 2>/dev/null); nlw2=$(grep -c '^dirent "lease-lw2" ' "$fpl" 2>/dev/null)
		fpdiff=$(diff "$fpl" "$fph" 2>/dev/null | grep -c '^[<>]')
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ -n "$hcut" ] && [ "$hcut" != 0000000000000000 ]; check "demote: L elected at term 1 writes lw, and H's verified pass copies it and records its cut" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), cut ${hcut:-none}"
		[ "$(num "$(val "$LH" hd-held)" 0)" = 1 ] && [ "$(num "$(val "$LH" hd-acted)" 0)" -ge 1 ] && [ "$(val "$LL" lw2-rc)" != 0 ] && [ "$(num "$(val "$LL" lb-files)" 0)" = 100 ] && [ "$(val "$LL" lw3-rc)" != 0 ] && [ "$(num "$(val "$LL" lw3-own)" 0)" -ge 1 ]; check "demote: H's pass is held after copying lw2, and L writes 100 files and lw3 that no pass copies, none acknowledged" $? "${LH:-?} holds $(val "$LH" hd-held), acted $(val "$LH" hd-acted); ${LL:-?} lw2 rc $(val "$LL" lw2-rc) '$(val "$LL" lw2-err)', lb $(val "$LL" lb-files) files rc $(val "$LL" lb-rc), lw3 rc $(val "$LL" lw3-rc) '$(val "$LL" lw3-err)' on L's device $(val "$LL" lw3-own)"
		[ "$(val "$LL" lo-rc)" = 0 ] && [ "$(val "$LL" lo-mode)" = ro ] && { [ "$DEMOTE" = remount ] || [ "$DEMOTE" = small ] || [ "$(val "$LL" lo-umount-rc)" = 0 ]; } && [ "$(num "$(val "$LL" lo-asks)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" lo-reg)" 1)" = 0 ] && [ "$(val "$LL" rl-lease_rec_lost)" = 1 ]; check "demote: L ends its term by $([ "$DEMOTE" = remount ] && echo 'a remount' || echo 'unmount and mount') read-only with the link up, asks its link for H's span again and takes no source that lacks its writes" $? "${LL:-?} unmount rc $(val "$LL" lo-umount-rc), rc $(val "$LL" lo-rc) '$(val "$LL" lo-err)', mode $(val "$LL" lo-mode), retry lines $(val "$LL" lo-asks), registrations $(val "$LL" lo-reg); lease_rec_lost $(val "$LL" rl-lease_rec_lost)"
		[ "$(val "$LH" hp-rc)" = 0 ] && [ "$(val "$LH" hp-mode)" = rw ] && [ "$(val "$LH" hp-last)" = "elected, error 0, term 2, members 2, records 2, votes 2, peer CL, record term 2 data_term 2 held 1" ] && [ "$(num "$(val "$LH" rb-verified)" 0)" = 1 ] && [ "$(val "$LH" hr2-err)" = "No such file or directory" ] && [ "$(val "$LH" hw-rc)" = 0 ] && [ "$(val "$LH" lw3-rc)" = 0 ]; check "demote: H's remount elects it at term 2, its rollback drops lw2, and it writes hw and its own lw3" $? "${LH:-?} rc $(val "$LH" hp-rc), mode $(val "$LH" hp-mode), last: $(val "$LH" hp-last); rollbacks verified $(val "$LH" rb-verified); lw2 '$(val "$LH" hr2-err)'; hw rc $(val "$LH" hw-rc) '$(val "$LH" hw-err)', lw3 rc $(val "$LH" lw3-rc) '$(val "$LH" lw3-err)'"
		if [ "$DEMOTE" = lost ]; then
			[ "$(val "$LH" hl-lease_rec_lost)" = 1 ] && [ "$(num "$(val "$LL" dm-demoted)" 1)" = 0 ] && [ "$(num "$(val "$LL" dm-nosrc)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" dm-verified)" 1)" = 0 ]; check "demote: with H answering no record L finds no source, runs no pass and verifies nothing" $? "${LH:-?} lease_rec_lost $(val "$LH" hl-lease_rec_lost); ${LL:-?} demotions $(val "$LL" dm-demoted), refused as a source $(val "$LL" dm-nosrc), verified $(val "$LL" dm-verified)"
			rec "$LL" 2 1 1 || rec "$LL" 1 1 1; check "demote: L's media keep data_term 1 held" $? "L $(rr "$LL")"
		else
			case $DEMOTE in
			cut)
				pk=$FIXDIR/wire-run-$stamp-$ecl-precut.klog; pd=$(grep -c 'syncsnap: clindex [0-9]* demoted: ' "$pk" 2>/dev/null)
				[ "$(num "$(val "$LL" hc-held)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" hc-acted)" 0)" -ge 1 ] && [ "$(num "$pd" 0)" = 1 ] && [ "$(val H ec-precut-stream)" = whole ] && [ "$(num "$(val H ec-precut-warnings)" 1)" = 0 ]; check "demote-cut: L's power is cut inside its demotion pass, after a round that acted" $? "${LL:-?} holds $(val "$LL" hc-held), acted $(val "$LL" hc-acted), demotion lines before the cut $pd; stream $(val H ec-precut-stream), warnings $(val H ec-precut-warnings)"
				[ "$(val H ec-vol-rc)" = 0 ] && [ "$(num "$(val H ec-fsck-rc)" 1)" = 0 ] && case "$(val H ec-rows)" in *" data_term 2 "*) false;; *" data_term 1 held 1 "*) true;; *) false;; esac; check "demote-cut: L's image at the cut is clean and its record still says data_term 1 held" $? "rows $(val H ec-rows), reader rc $(val H ec-vol-rc), fsck rc $(val H ec-fsck-rc)"
				[ "$(val A da-rc)" = 0 ] && [ "$(val B db-rc)" = 0 ] && [ "$(val "$LL" lb-root-rc)" = 0 ] && [ "$(val "$LL" lb-cl-rc)" = 0 ]; check "demote-cut: L boots, mounts ROOT and CL on what the cut left, and both ends dial" $? "${LL:-?} ROOT rc $(val "$LL" lb-root-rc), CL rc $(val "$LL" lb-cl-rc); dials A $(val A da-rc) B $(val B db-rc)";;
			full)
				[ "$(num "$(val "$LL" lf-room)" 999)" -le 48 ] && [ "$(val "$LH" hb-rc)" = 0 ] && [ "$(num "$(val "$LH" hb-mib)" 0)" = 256 ]; check "demote-full: L's device is left about 32 MiB above its reserve and H writes 256 MiB" $? "${LL:-?} room $(val "$LL" lf-room) MiB; ${LH:-?} rc $(val "$LH" hb-rc) '$(val "$LH" hb-err)', $(val "$LH" hb-mib) MiB"
				[ "$(num "$(val "$LL" ns-unverified)" 0)" -ge 3 ] && [ "$(num "$(val "$LL" ns-verified)" 1)" = 0 ] && [ "$(num "$(val "$LL" ns-levels)" 1)" = 0 ]; check "demote-full: L's demotion passes find no room, verify nothing and record no level" $? "${LL:-?} unverified $(val "$LL" ns-unverified) (last: $(val "$LL" ns-last)), verified $(val "$LL" ns-verified), levels $(val "$LL" ns-levels)"
				[ "$(val "$LL" lu-rm-rc)" = 0 ] && [ "$(val "$LL" lu-bf1-rc)" = 0 ] && [ "$(val "$LL" lu-bf2-rc)" = 0 ] && [ "$(num "$(val "$LL" lu-room)" 0)" -ge 300 ]; check "demote-full: ROOT's filler is removed and two bulkfree scans give the room back" $? "${LL:-?} rm rc $(val "$LL" lu-rm-rc), bulkfree rc $(val "$LL" lu-bf1-rc) and $(val "$LL" lu-bf2-rc), room $(val "$LL" lu-room) MiB";;
			esac
			# a full device fails rounds, and each pass after it demotes again
			dml=$(num "$(val "$LL" dm-demoted)" 0)
			if [ "$DEMOTE" = full ]; then [ "$dml" -ge 2 ]; else [ "$dml" = 1 ]; fi && case "$(val "$LL" dm-line)" in "held at data term 1, source holds term 2 data term 2 cut $hcut") true;; *) false;; esac && [ "$(num "$(val "$LL" dm-withdrawn)" 1)" = 0 ] && [ "$(num "$(val "$LL" dm-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" dm-closed)" 0)" = 1 ] && { [ "$DEMOTE" = full ] || case "$(val "$LL" dm-r1)" in "acted 0 "*) false;; "acted "*" failed 0 "*) true;; *) false;; esac; } && [ "$(val "$LL" dm-level)" = 0 ] && [ "$(val "$LL" dm-ack)" = "0 answer 0" ]; check "demote: L's pass reads H's term 2 held, demotes at H's cut, acts in its first round, verifies, records its level and is credited" $? "${LL:-?} demotions $(val "$LL" dm-demoted): $(val "$LL" dm-line); withdrawn $(val "$LL" dm-withdrawn), refusals before $(val "$LL" dm-refused); verified $(val "$LL" dm-verified), rounds $(val "$LL" dm-rounds), round 1 $(val "$LL" dm-r1), last $(val "$LL" dm-rlast), level error $(val "$LL" dm-level), acknowledged error $(val "$LL" dm-ack); H's cut ${hcut:-none}"
			[ "$(num "$(val "$LL" dw-after)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" dp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" dp-media-lw2)" 1)" = 0 ] && [ "$(num "$(val "$LL" dp-media-lb)" 1)" = 0 ] && [ "$(num "$(val "$LL" dp-media-lw3)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" dp-media-hw)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" dp-media-lw)" 0)" -ge 1 ]; check "demote: L's passes after H's writes verify, and L's media hold lw, lw3 and hw, and neither lw2 nor lb" $? "${LL:-?} verified $(val "$LL" dw-after) then $(val "$LL" dp-verified); on L's media lw $(val "$LL" dp-media-lw) lw2 $(val "$LL" dp-media-lw2) lb $(val "$LL" dp-media-lb) lw3 $(val "$LL" dp-media-lw3) hw $(val "$LL" dp-media-hw)"
			[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nfh" 0)" -ge 3 ] && [ "$(num "$ndh" 0)" -gt 0 ] && [ "$nlb" = 0 ] && [ "$nlw2" = 0 ] && cmp -s "$fpl" "$fph"; check "demote: L's CL is H's entry for entry and block for block on the media, lw3 H's, and both images clean" $? "H $nfh file entries and $ndh data blocks; L lb entries $nlb, lw2 entries $nlw2; $fpdiff lines differ; fsck A rc $fa B rc $fb"
			if [ "$DEMOTE" = small ]; then
				hn=$(val "$LH" hs-stat); hn=${hn%% *}
				lb=$(val "$LL" li-list | tr ' ' '\n' | sed -n "s/^${hn:-none}:\([0-9]*\)$/\1/p")
				h3=$(val "$LH" h3-stat); l3=$(val "$LL" li-list | tr ' ' '\n' | sed -n "s/^${h3%% *}:\([0-9]*\)$/\1/p")
				[ "$(val "$LH" hs-rc)" = 0 ] && [ "$(num "$lb" 0)" -gt 0 ] && [ -n "$l3" ]; check "demote-small: H's 200-byte file takes the number of a directory L lost, and lw3 that of a file, the premise" $? "${LH:-?} hs rc $(val "$LH" hs-rc), $(val "$LH" hs-stat); ${LL:-?} blocks of inode ${hn:-none} before: ${lb:-none}; lw3 $h3, before: ${l3:-none}"
				# lw2 is in H's memory from here, and is what the
				# check above reads as gone once H is elected
				[ "$(val "$LH" hx-rc)" = 0 ] && [ -n "$(val "$LL" lw2-sum)" ] && [ "$(val "$LH" hx-sum)" = "$(val "$LL" lw2-sum)" ]; check "demote-small: H, a replica, has read lw2, which no pass verified, from L" $? "rc $(val "$LH" hx-rc) sum $(val "$LH" hx-sum), L's $(val "$LL" lw2-sum)"
				[ -n "$(val "$LH" h3-sum)" ] && [ "$(val "$LH" h3-sum) $h3" = "$(val "$LL" l3-sum) $(val "$LL" l3-stat)" ]; check "demote-small: L reads lw3 as H wrote it, not its own of that name or number" $? "H $h3 $(val "$LH" h3-sum); L $(val "$LL" l3-stat) $(val "$LL" l3-sum)"
				[ -n "$(val "$LH" hs-sum)" ] && [ "$(val "$LH" hs-sum)" = "$(val "$LL" ls-sum)" ] && [ "$(val "$LH" hs-stat)" = "$(val "$LL" ls-stat)" ]; check "demote-small: L reads the file as H wrote it, its size and its blocks with it" $? "H $(val "$LH" hs-stat) $(val "$LH" hs-sum); L $(val "$LL" ls-stat) $(val "$LL" ls-sum)"
				[ -n "$(val "$LL" ov-was)" ] && [ "$(val "$LL" ov-now)" != "$(val "$LL" ov-was)" ] && [ "$(val "$LL" ol-sum)" = "$(val "$LL" ov-was)" ] && [ "$(val "$LH" oh-sum)" = "$(val "$LL" ov-was)" ] && [ "$(num "$(val "$LL" ov-set)" 0)" -ge 1 ]; check "demote-small: a block L wrote into lw at an id below H's cut, and lost with its term, is in neither member's reads" $? "ids set $(val "$LL" ov-set); lw before $(val "$LL" ov-was), with the lost block $(val "$LL" ov-now), its fsync rc $(val "$LL" ov-rc); L reads $(val "$LL" ol-sum), H $(val "$LH" oh-sum)"
				# of lw, lw2, lb's directory and lw3, lw alone is still the file it was
				[ "$(val "$LL" fk-rc)" = 0 ] && [ "$(val "$LL" fo-kept)" = "8 opened 2 stale 6" ] && [ "$(val "$LL" fo-opened | sort -u)" = "$(val "$LL" lw-ino)" ]; check "demote-small: of the two handles L kept of each file, lw's open and each lost file's is stale, its number H's or not" $? "save rc $(val "$LL" fk-rc); kept $(val "$LL" fo-kept); opened $(val "$LL" fo-opened | tr '\n' ' '), lw $(val "$LL" lw-ino)"
				[ "$(val "$LL" lz-mp) $(val "$LL" lz-df)" = "0 0" ]; check "demote-small: with the link hung up after that pass L's mount is still found by mountpoint and df" $? "mountpoint, df rc $(val "$LL" lz-mp) $(val "$LL" lz-df)"
				[ "$(val "$LL" lq-probe)" = 0 ] && [ "$(num "$(val "$LL" lq-calls)" 0)" -ge 8 ] && [ "$(num "$(val "$LL" lq-again)" 0)" -ge 4 ]; check "demote-small: and a handle of a file L no longer has in memory is answered try again, not that the file is gone" $? "probe rc $(val "$LL" lq-probe), helper rc $(val "$LL" lq-run), decodes $(val "$LL" lq-calls), try again $(val "$LL" lq-again), stale $(val "$LL" lq-stale)"
				[ "$(val "$LH" hg-rc)" = 0 ] && [ "$(val "$LH" hg-stat)" = "$hn 1048776" ]; check "demote-small: H grows the file to 1 MiB and 200 bytes" $? "rc $(val "$LH" hg-rc), $(val "$LH" hg-stat)"
			fi
			n=$(lrows "$LL" | grep -c .); k=$(lrows "$LL" | grep -c " term 2 data_term 2 held 0 cut ")
			[ "$n" -ge 1 ] && [ "$k" = "$n" ] && rec_h=$(lrows "$LH" | grep -c " term 2 data_term 2 held 1 cut 0x$hcut ") && [ "$rec_h" -ge 1 ]; check "demote: L's media carry data_term 2, not held; H's term 2 held at its cut" $? "L $(rr "$LL") H $(rr "$LH")"
		fi;;
	healthy)
		hk() { echo "$FIXDIR/wire-run-$stamp-$(printf %s "$1" | tr AB ab).klog"; }
		# hand <from> <tag> <to> <tag> <term>: the release's line, its cut one
		# the taker's level recorded, and the taker elected with no wait
		hand() {
			hcut=$(val "$1" $2-end | sed -n 's/.* cut \([0-9a-f]\{16\}\), error 0$/\1/p')
			[ "$(val "$1" $2-rc)" = 0 ] && [ "$(val "$1" $2-mode)" = ro ] && [ "$(val "$1" $2-end)" = "term $5 released at data_term $5 cut $hcut, error 0" ] &&
			    [ -n "$hcut" ] && [ "$hcut" != 0000000000000000 ] && grep 'syncsnap: level clindex' "$(hk "$3")" | grep -q " cut $hcut error 0$" &&
			    [ "$(val "$3" $4-rc)" = 0 ] && [ "$(val "$3" $4-mode)" = rw ] && [ "$(val "$3" $4-lines)" = 1 ] &&
			    [ "$(val "$3" $4-last)" = "elected, error 0, term $(($5 + 1)), members 2, records 2, votes 2, peer CL, record term $(($5 + 1)) data_term $(($5 + 1)) held 1" ]
		}
		handw() { echo "${1:-?} rc $(val "$1" $2-rc) mode $(val "$1" $2-mode): $(val "$1" $2-end); $(lrw "$3" $4), mode $(val "$3" $4-mode)"; }
		quick() { [ "$(num "$(val "$1" $2-waited)" 1)" = 0 ] && [ "$(num "$(val "$1" $2-ms)" 9999)" -lt 5000 ] && [ "$(num "$(val "$3" hs-ms)" 99999)" -lt 10000 ]; }
		# still <side> <tag>: the demotion pass acted on the root at the most
		still() { case "$(val "$1" $2-r1)" in "acted 0 failed 0 "*|"acted 1 failed 0 "*) true;; *) false;; esac && [ "$(val "$1" $2-demoted)" = 1 ] && [ "$(num "$(val "$1" $2-verified)" 0)" -ge 1 ] && [ "$(val "$1" $2-ack)" = "0 answer 0" ]; }
		stillw() { echo "${1:-?} demotions $(val "$1" $2-demoted): $(val "$1" $2-line); round 1 $(val "$1" $2-r1), verified $(val "$1" $2-verified), acknowledged error $(val "$1" $2-ack)"; }
		acked() { [ "$(val "$1" $2-ok)" = $3 ] && [ "$(val "$1" $2-sync-rc)" = 0 ]; }
		ackedw() { echo "${1:-?} $2 $(val "$1" $2-ok) of $3 '$(val "$1" $2-err)', syncfs rc $(val "$1" $2-sync-rc)"; }
		fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
		cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
		nf=$(grep -c ' FILE$' "$W/fp.$(printf %s "$LH" | tr AB ab)" 2>/dev/null)
		if [ "$HEALTHY" = shared ]; then
			lk() { val "$1" $2-look; }; one() { val "$1" $2 | tr ' ' '\n' | sed -n "s/^$3=//p"; }
			hl=$(lk "$LH" hc); oa="app=$(one "$LH" hc-look app)"; om="mid=$(one "$LH" hc-look mid)"
			[ "$(val "$LL" sa-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(val "$LH" hc-rc)" = 0 ] && [ "$(one "$LH" hc-look app | cut -d/ -f1)" = 2097152 ] && [ "$(one "$LH" hc-look mid)" != "$(one "$LL" sa-look mid)" ] && [ "$(one "$LH" hc-look del)" = - ] && [ "$(one "$LH" hc-look keep)" = "$(one "$LL" sa-look keep)" ]; check "shared: L makes six files at term 1, and H, at term 2, changes five of them" $? "L rc $(val "$LL" sa-rc): $(lk "$LL" sa); H rc $(val "$LH" hc-rc): $hl"
			hand "$LL" lo "$LH" hp 1 && hand "$LH" ho "$LL" lr 2; check "shared: the term goes to H and comes back by remounts, each released and each taken" $? "$(handw "$LL" lo "$LH" hp); $(handw "$LH" ho "$LL" lr)"
			[ "$(num "$(val "$LH" hb-rounds)" 0)" -ge 100 ] && [ "$(val "$LH" hb-errors)" = 0 ] && [ "$(num "$(val "$LH" hb-reread)" 0)" -ge 1 ]; check "shared: H's root, listed over and over while H takes the term, is never refused, and H, 12 s between reading its root and that root's lock, takes the term all the same" $? "held $(val "$LH" hb-reread), rounds $(val "$LH" hb-rounds), errors $(val "$LH" hb-errors) '$(val "$LH" hb-err)'"
			[ -n "$hl" ] && [ "$(lk "$LL" l1)" = "$hl" ] && [ "$(val "$LL" l1-names)" = "$(val "$LH" hc-names)" ]; check "shared: L, a replica that holds H's tree, reads what H reads" $? "$(lk "$LL" l1); names $(val "$LL" l1-names)"
			[ -n "$(one "$LH" hc-look mid)" ] && [ "$(one "$LH" hc-look mid)" != "$(one "$LL" sa-look mid)" ] && [ "$(val "$LL" l0-said)" = "$om" ]; check "shared: a process of L that only loads from its mapping sees H's bytes after the pass, no call having asked for the file" $? "$(val "$LL" l0-said); H's $om, L's own mid=$(one "$LL" sa-look mid)"; case " $(val "$LL" l0-walks) " in *" 2:107 2:0 "*) true;; *) false;; esac; check "shared: the first of L's two mapped files answering ENOTCONN once, as for a bad block of H's, keeps the walk from neither the other nor the next poll" $? "files read and error, a walk each: $(val "$LL" l0-walks)"; es=$(val "$LL" early-sum); en=$(one "$LH" hc-look early); [ "$(val "$LL" early-rc)" = 0 ] && [ ${#es} = 16 ] && [ "$(one "$LL" sa-look early)" = "4096/${es%????????}" ] && [ -n "$en" ] && [ "$en" != - ] && [ "$en" != "4096/${es%????????}" ] && [ "$(one "$LL" l1-look early)" = "$en" ]; check "shared: a name L had open before its row made it a member is, after H replaced the file, H's file of that name" $? "made rc $(val "$LL" early-rc), L's own 4096/${es%????????}; H's $en; L reads $(one "$LL" l1-look early)"
			[ -n "$hl" ] && [ "$(lk "$LL" l2)" = "$hl" ] && [ "$(val "$LL" l2-names)" = "$(val "$LH" hc-names)" ]; check "shared: L, the holder again, reads what H left" $? "$(lk "$LL" l2); names $(val "$LL" l2-names)"
			k=1; for t in l1 l2; do case "$(val "$LL" $t-said)" in "$oa del="[A-Z]*" $om") ;; *) k=0;; esac; done; [ $k = 1 ]; check "shared: through what L kept open the grown file and the mapped one are H's and the deleted one an error" $? "replica $(val "$LL" l1-said); holder $(val "$LL" l2-said)"
			t=$(val "$LL" l3-tail); [ "$(val "$LL" l3-rc)" = 0 ] && [ "$(one "$LL" l3-look app | cut -d/ -f1)" = 2162688 ] && [ "$(val "$LL" l3-head)" = "$(one "$LH" hc-look app | cut -d/ -f2)" ] && [ -n "$t" ] && [ "${t% *}" = "${t#* }" ]; check "shared: L's append lands behind H's acknowledged bytes and changes none of them" $? "rc $(val "$LL" l3-rc), app $(one "$LL" l3-look app); first 2 MiB $(val "$LL" l3-head), H's $(one "$LH" hc-look app | cut -d/ -f2); tail $t"
			[ -n "$(lk "$LL" l3)" ] && [ "$(lk "$LH" h3)" = "$(lk "$LL" l3)" ] && [ "$(val "$LH" h3-names)" = "$(val "$LL" l3-names)" ]; check "shared: H, a replica in its turn, reads what L reads" $? "$(lk "$LH" h3); names $(val "$LH" h3-names)"
			[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nf" 0)" = 8 ] && cmp -s "$W/fp.a" "$W/fp.b"; check "shared: the two images hold one CL of 8 file entries, entry for entry and block for block, both clean" $? "H $nf entries; $(diff "$W/fp.a" "$W/fp.b" | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb"
		else
		wn=100 want=211 t1=1; [ "$HEALTHY" = tree ] || { wn=10 want=122; }; [ "$HEALTHY" != overtake ] || want=21
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && acked "$LL" wa $wn; check "healthy: L elected at term 1 has each of $wn fsyncs and its syncfs answered 0" $? "$(lr "$LL" lm); $(ackedw "$LL" wa $wn)"
		if [ "$HEALTHY" = behind ]; then
			[ "$(val "$LL" lx-rc)" = 0 ] && [ "$(val "$LL" lx-end)" = "term 1 ended held, error 0: this member alone may be elected next" ]; check "healthy: with a file no replica holds L's remount read-only ends its term held" $? "${LL:-?} rc $(val "$LL" lx-rc): $(val "$LL" lx-end)"
			[ "$(num "$(val "$LH" hx-rc)" 0)" != 0 ] && [ "$(val "$LH" hx-mode)" = ro ] && case "$(val "$LH" hx-last)" in "another member leads, error 30, "*) true;; *) false;; esac; check "healthy: H's remount to read-write is refused EROFS, L leading" $? "$(lrw "$LH" hx); mode $(val "$LH" hx-mode) '$(val "$LH" hx-err)'"
			t1=$(val "$LL" lr-last | sed -n 's/^elected, error 0, term \([0-9]*\), .*/\1/p')
			[ "$(val "$LL" lr-rc)" = 0 ] && [ "$(num "$t1" 0)" -ge 2 ] && acked "$LL" wc 10; check "healthy: L is elected again and, H thawed, has its fsyncs and syncfs answered 0" $? "$(lrw "$LL" lr); $(ackedw "$LL" wc 10)"
			t1=$(num "$t1" 0)
		fi
		if [ "$HEALTHY" = overtake ]; then
			case "$(val "$LL" lo-end)" in "term 1 released at data_term 1 cut "*", error 0") true;; *) false;; esac && [ "$(val "$LL" lo-rc)" = 0 ] && [ "$(val "$LL" fa-set)" = persist ] && [ "$(num "$(val "$LL" fa-lines)" 0)" = 1 ] && [ "$(val "$LL" fa-term)" = 2 ]; check "overtake: L releases term 1, and its next election stops with term 2 its own and H not asked" $? "${LL:-?} rc $(val "$LL" lo-rc): $(val "$LL" lo-end); fail_lease_at '$(val "$LL" fa-set)', lines $(val "$LL" fa-lines), term $(val "$LL" fa-term)"
			for k in "aq:the question L's sync thread asks" "ar:an election of H's own, refused since L leads,"; do
				g=${k%%:*}; [ $g = aq ] || { [ "$(num "$(val "$LH" hr-rc)" 0)" != 0 ] && [ "$(val "$LH" hr-mode)" = ro ] && case "$(val "$LH" hr-last)" in "another member leads, error 30, "*) true;; *) false;; esac; } && [ "$(val "$LL" $g-rc)" = 0 ] && case "$(val "$LL" $g-line)" in "error 0 answer 0 term 1 data_term 1 held 0 cut "*) true;; *) false;; esac; check "overtake: after ${k#*:} in that hold, H's record is at term 1 and not at the 2 it was shown" $? "H read by L, rc $(val "$LL" $g-rc): $(val "$LL" $g-line); H's election: $(lrw "$LH" hr)"
			done
			[ "$(val "$LL" lr-rc)" = 0 ] && [ "$(val "$LL" lr-mode)" = rw ] && [ "$(val "$LL" lr-last)" = "$E2" ] && acked "$LL" wc 10; check "overtake: H grants the request that comes after them: L is elected at term 2, its 10 fsyncs and its syncfs answered 0" $? "$(lrw "$LL" lr); mode $(val "$LL" lr-mode) '$(val "$LL" lr-err)'; $(ackedw "$LL" wc 10)"
			reca "$LL" 2 2 1 && reca "$LH" 2 2 0; check "overtake: the media carry term 2 held by L, and H's record in it not held" $? "L $(rr "$LL") H $(rr "$LH")"
		else
		hand "$LL" lo "$LH" hp $t1; check "healthy: L's remount read-only releases its term at a cut H's level recorded, and H is elected at the next" $? "$(handw "$LL" lo "$LH" hp)"
		quick "$LH" hp H; check "healthy: H's election waits for no promise, asked inside W of L's last renewal" $? "${LH:-?} waits $(val "$LH" hp-waited), $(val "$LH" hp-ms) ms; both remounts in $(val H hs-ms) ms"
		still "$LL" dm; check "healthy: L's demotion pass acts on nothing below the root, verifies and is credited" $? "$(stillw "$LL" dm)"
		acked "$LH" wb 100; check "healthy: H has each of its 100 fsyncs and its syncfs answered 0" $? "$(ackedw "$LH" wb 100)"
		t2=$((t1 + 1))
		if [ "$HEALTHY" = tree ]; then
			hand "$LH" ho "$LL" lr 2; check "healthy: H hands the term back and L is elected at term 3" $? "$(handw "$LH" ho "$LL" lr)"
			quick "$LL" lr L; check "healthy: L's election waits for no promise, asked inside W of H's last renewal" $? "${LL:-?} waits $(val "$LL" lr-waited), $(val "$LL" lr-ms) ms; both remounts in $(val L hs-ms) ms"
			still "$LH" dn; check "healthy: H's demotion pass acts on nothing below the root, verifies and is credited" $? "$(stillw "$LH" dn)"
			acked "$LL" wc 10; check "healthy: L has its 10 fsyncs and its syncfs answered 0 at term 3" $? "$(ackedw "$LL" wc 10)"
			lcut=$(val "$LL" lz-end | sed -n 's/^term 3 released at data_term 3 cut \([0-9a-f]\{16\}\), error 0$/\1/p')
			n=$(lrows "$LL" | grep -c .); k=$(lrows "$LL" | grep -c " term 3 data_term 3 held 1 cut 0x$lcut released 1 "); m=$(lrows "$LH" | grep -c " term 3 data_term 3 held 0 cut 0x$lcut released 0 ")
			[ -n "$lcut" ] && [ "$n" -ge 1 ] && [ "$k" = "$n" ] && [ "$m" -ge 1 ]; check "healthy: the media carry L's term 3 released at the cut H's rows carry not held" $? "$(val "$LL" lz-end); L $(rr "$LL") released on $k of $n rows; H $(rr "$LH")"
		else
			n=$(lrows "$LH" | grep -c .); k=$(lrows "$LH" | grep " term $t2 data_term $t2 held 1 " | grep -c " released 0 "); m=$(lrows "$LL" | grep " term $t2 data_term $t2 held 0 " | grep -c " released 0 ")
			[ "$n" -ge 1 ] && [ "$k" = "$n" ] && [ "$m" -ge 1 ]; check "healthy: the media carry H's term held and L's record demoted, neither released" $? "H $(rr "$LH") L $(rr "$LL")"
		fi
		fi
		[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nf" 0)" = "$want" ] && cmp -s "$W/fp.a" "$W/fp.b"; check "healthy: the two images hold one CL of $want file entries, entry for entry and block for block, both clean" $? "H $nf entries; $(diff "$W/fp.a" "$W/fp.b" | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb"
		fi;;
	ackcut)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ]; check "ackcut: L elected at term 1 writes lw and H's pass verifies it onto H's media" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), media lw $(val "$LH" cp-media-lw)"
		[ "$(val "$LL" lease-ack-ms)" = 10000 ] && [ "$(val "$LL" lw2-rc)" = 0 ] && [ "$(num "$(val "$LL" lw2-own)" 0)" -ge 1 ]; check "ackcut: L's fsync of lw2 under a 10 s bound returns 0, its own device naming it" $? "${LL:-?} bound $(val "$LL" lease-ack-ms), rc $(val "$LL" lw2-rc) after $(val "$LL" lw2-ms) ms '$(val "$LL" lw2-err)', own $(val "$LL" lw2-own)"
		# the subject: what the return acknowledged is named by H's own
		# device at once and with L down; the control's commit-less verdict
		# leaves it to ROOT's next sync
		[ "$(num "$(val "$LH" acm-media)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" acc-media)" 0)" -ge 1 ]; check "ackcut: H's own device names lw2 when L's fsync returns and with L's guest destroyed" $? "${LH:-?} at the return $(val "$LH" acm-media), with L down $(val "$LH" acc-media)"
		lcut_checks ackcut
		[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(val "$LH" hn-mode)" = ro ] && el "$LH" hn '[1-9]*' "fewer than a majority's records, error 107, term 0, members 2, records 1, votes 0, peer *, record term 1 data_term 1 held 0"; check "ackcut: with L down and its link hung up, H's read-write remount is refused ENOTCONN for want of a majority's records" $? "${LH:-?} detached $(val "$LH" lease-detached); $(lr "$LH" hn); mode $(val "$LH" hn-mode)"
		n=$(lrows "$LH" | grep -c .)
		[ "$(num "$(val "$LL" lbm-media)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" acf-media)" 0)" -ge 1 ] && rec "$LL" 2 2 1 && [ "$n" -ge 1 ] && [ "$(lrows "$LH" | grep -c -E " term 2 data_term (1|2) held 0 ")" = "$n" ]; check "ackcut: both devices name lw2 after the return, L at term 2 held and H at term 2 not held" $? "${LL:-?} lw2 $(val "$LL" lbm-media), ${LH:-?} lw2 $(val "$LH" acf-media); L $(rr "$LL") H $(rr "$LH")";;
	clientcut)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ]; check "clientcut: L elected at term 1 writes lw and H's pass verifies it onto H's media" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), media lw $(val "$LH" cp-media-lw)"
		[ "$(val "$LL" lease-ack-ms)" = 60000 ] && [ "$(num "$(val "$LH" thr-freeze)" 0)" -ge 1 ] && [ "$(val "$LL" t1-started)" = 1 ] && [ "$(num "$(val "$LL" fl-own)" 0)" -ge 1 ] && [ "$(val "$LL" fl-wr-rc)" = 0 ] && [ "$(val "$LL" fl-returned)" = 0 ] && [ "$(num "$(val "$LH" hm-media)" 1)" = 0 ]; check "clientcut: at the cut L's fsync of lw2 has not returned, L's device names lw2 and H's does not, and lu is written with no fsync" $? "${LL:-?} bound $(val "$LL" lease-ack-ms), lw2 own $(val "$LL" fl-own), returned $(val "$LL" fl-returned), lu rc $(val "$LL" fl-wr-rc); ${LH:-?} threads frozen $(val "$LH" thr-freeze), lw2 $(val "$LH" hm-media)"
		lcut_checks clientcut
		[ "$(num "$(val H cc-lw)" 0)" = 1 ] && [ "$(num "$(val H cc-lw2)" 0)" = 1 ] && [ -n "$(val H cc-lu)" ]; check "clientcut: L's cut image names lw and lw2, whatever it holds of lu" $? "lw $(val H cc-lw) lw2 $(val H cc-lw2) lu $(val H cc-lu)"
		[ "$(num "$(val "$LH" cq-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cq-ack-ok)" 0)" -ge 1 ]; check "clientcut: H's pass after L's return verifies and L credits it" $? "${LH:-?} verified $(val "$LH" cq-verified) in $(val "$LH" cq-wait) s, credited $(val "$LH" cq-ack-ok), media lw2 $(val "$LH" cq-media-lw2) lu $(val "$LH" cq-media-lu)"
		# the subject: both images carry what the cut left on L
		fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
		cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
		fpl=$W/fp.$(printf %s "$LL" | tr AB ab); fph=$W/fp.$(printf %s "$LH" | tr AB ab)
		nfl=$(grep -c ' FILE$' "$fpl" 2>/dev/null); nfh=$(grep -c ' FILE$' "$fph" 2>/dev/null); ndl=$(grep -c '^data ' "$fpl" 2>/dev/null)
		[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nfl" 0)" = $((2 + $(num "$(val H cc-lu)" 9))) ] && [ "$(num "$ndl" 0)" -ge 32 ] && cmp -s "$fpl" "$fph"; check "clientcut: both images carry CL as L's cut left it, entry for entry and block for block, and are clean" $? "L $nfl file entries and $ndl data blocks, H $nfh entries; $(diff "$fpl" "$fph" 2>/dev/null | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb";;
	outage)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ]; check "outage: L elected at term 1 writes lw and H's pass verifies it onto H's media" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), media lw $(val "$LH" cp-media-lw)"
		nok=$(num "$(val "$LL" oe-ok)" 0)
		[ "$(num "$(val "$LL" wo-atstart)" 0)" -ge 10 ] && [ "$(val "$LL" oe-ended)" = 1 ] && [ "$(val "$LL" oe-lead)" = "$nok" ] && [ "$(num "$(val "$LL" oe-late)" 1)" = 0 ] && [ "$(num "$(val "$LL" oe-bad)" 0)" = 3 ] && [ "$(val "$LL" oe-firsterr)" = "Input/output error" ] && [ "$(num "$(val "$LL" oe-firstms)" 99999)" -lt 15000 ] && [ "$(num "$(val "$LL" lp-lapsed)" 0)" = 1 ]; check "outage: with H's guest destroyed L's fsync answers EIO at its bound, and none answers 0 again" $? "${LL:-?} answered 0 $nok times ($(val "$LL" wo-atstart) before the cut), after the first failure $(val "$LL" oe-late); that one after $(val "$LL" oe-firstms) ms '$(val "$LL" oe-firsterr)', failures $(val "$LL" oe-bad), lapse lines $(val "$LL" lp-lapsed)"
		# the subject: what was acknowledged is on the member that is gone
		grep -o 'filename "wo-[0-9]*"' "$W/show.ou" 2>/dev/null | sort -u > "$W/ou.have"
		mis=0; i=0; while [ $i -lt "$nok" ]; do grep -q -F "filename \"wo-$i\"" "$W/ou.have" || mis=$((mis + 1)); i=$((i + 1)); done
		[ "$(val H ou-show-rc)" = 0 ] && [ "$nok" -ge 10 ] && [ "$mis" = 0 ]; check "outage: every file L's fsync answered 0 for is on H's image as the cut left it" $? "$nok answered 0, $mis missing, $(grep -c . "$W/ou.have") on the image (reader rc $(val H ou-show-rc))"
		ecv=$FIXDIR/wire-run-$stamp-vol-cut.txt
		n=$(awk -v c="$ecr" '$1 == "row" && index($0, " clid " c " ") { n++ } END { print n + 0 }' "$ecv" 2>/dev/null)
		k=$(awk -v c="$ecr" '$1 == "row" && index($0, " clid " c " ") && index($0, " term 1 data_term 1 held 0 ") { n++ } END { print n + 0 }' "$ecv" 2>/dev/null)
		[ "$(val H ec-precut-stream)" = whole ] && [ "$(num "$(val H ec-precut-warnings)" 1)" = 0 ] && [ "$(val H ec-vol-rc)" = 0 ] && [ "$(num "$(val H ec-fsck-rc)" 1)" = 0 ] && [ "$(num "$n" 0)" -ge 1 ] && [ "$k" = "$n" ]; check "outage: H's log to the cut is whole with no kernel report, and its image is clean at term 1, not held" $? "stream $(val H ec-precut-stream), reports $(val H ec-precut-warnings); rows $(val H ec-rows) reader rc $(val H ec-vol-rc), fsck rc $(val H ec-fsck-rc)"
		[ "$(val "$LH" lb-serial)" = "h2wire$ecl" ] && [ "$(val "$LH" lb-root-rc)" = 0 ] && [ "$(val "$LH" lb-cl-rc)" = 0 ] && [ "$(val "$LH" hn-mode)" = ro ] && el "$LH" hn '[1-9]*' "fewer than a majority's records, error 107, term 0, members 2, records 1, votes 0, peer *, record term 1 data_term 1 held 0"; check "outage: H boots on its cut image and, alone, is refused a read-write remount ENOTCONN" $? "${LH:-?} serial $(val "$LH" lb-serial), ROOT rc $(val "$LH" lb-root-rc), CL rc $(val "$LH" lb-cl-rc); $(lr "$LH" hn); mode $(val "$LH" hn-mode)"
		# H's device was set up at its boot, so its promise can hold L once
		t=2	# a refused gather moves no term, however often it waits
		[ "$(val "$LL" lo-cl-umount-rc)" = 0 ] && [ "$(val "$LL" lo-cl-mount-rc)" = 0 ] && [ "$(num "$(val "$LH" tls-handed)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" tls-hs-failed)" 1)" = 0 ] && [ "$(val "$LL" lr-rc)" = 0 ] && [ "$(val "$LL" lr-mode)" = rw ] && [ "$(val "$LL" lr-last)" = "elected, error 0, term $t, members 2, records 2, votes 2, peer CL, record term $t data_term $t held 1" ]; check "outage: L closes and opens its device, H dials again, and L is elected at term $t" $? "${LL:-?} unmount rc $(val "$LL" lo-cl-umount-rc), mount rc $(val "$LL" lo-cl-mount-rc); ${LH:-?} handed $(val "$LH" tls-handed), handshakes failed $(val "$LH" tls-hs-failed); $(lrw "$LL" lr)"
		[ "$(val "$LL" lw2-rc)" = 0 ] && [ "$(num "$(val "$LH" oq-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" oq-media-lw2)" 0)" -ge 1 ]; check "outage: L's fsync at term $t is acknowledged, H's media holding lw2" $? "${LL:-?} rc $(val "$LL" lw2-rc) after $(val "$LL" lw2-ms) ms '$(val "$LL" lw2-err)'; ${LH:-?} verified $(val "$LH" oq-verified), media lw2 $(val "$LH" oq-media-lw2)"
		fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
		cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
		fph=$W/fp.$(printf %s "$LH" | tr AB ab); nw=$(grep -c '^dirent "wo-[0-9]*" ' "$fph" 2>/dev/null); nh=$(lrows "$LH" | grep -c .)
		[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nw" 0)" -ge "$nok" ] && cmp -s "$W/fp.a" "$W/fp.b" && rec "$LL" $t $t 1 && [ "$nh" -ge 1 ] && [ "$(lrows "$LH" | grep -c " term $t data_term $t held 0 ")" = "$nh" ]; check "outage: both images hold one CL, every acknowledged file in it, L's record held at term $t and H's not" $? "$nw of the writer's files on H for $nok answered 0; $(diff "$W/fp.a" "$W/fp.b" 2>/dev/null | grep -c '^[<>]') lines differ; L $(rr "$LL") H $(rr "$LH"); fsck A rc $fa B rc $fb";;
	stale)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ]; check "stale: L elected at term 1 writes lw and H's pass verifies it onto H's media" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), media lw $(val "$LH" cp-media-lw)"
		[ "$(val "$LL" sw-ready)" = 1 ] && [ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" lp-lapsed)" 0)" = 1 ] && [ "$(num "$(val "$LL" sm-writes)" 0)" -ge 50 ] && [ "$(val "$LL" sm-err)" = EIO ]; check "stale: a process on L writes lw across the hang-up until L's bound answers it EIO" $? "${LL:-?} writes $(val "$LL" sm-writes) then $(val "$LL" sm-err), lapse lines $(val "$LL" lp-lapsed); ${LH:-?} detached $(val "$LH" lease-detached)"
		# the premise: the inode was modified at the bound, and written later
		[ -n "$(val "$LL" sm-before)" ] && [ "$(val "$LL" sm-before)" != "$(val "$LL" sm-size)" ] && [ "$(val "$LL" sm-after)" = "$(val "$LL" sm-size)" ] && [ "$(num "$(val "$LL" sm-down)" 0)" -ge 1 ] && [ "$(val "$LL" sm-closed)" = 1 ]; check "stale: the carried sync writes that inode on L's device after the term is down" $? "${LL:-?} last size $(val "$LL" sm-size); on the device $(val "$LL" sm-before) at the bound, $(val "$LL" sm-after) after $(val "$LL" sm-wait) s; down lines $(val "$LL" sm-down)"
		laterterm "$LH" hp
		[ "$(val "$LL" lo-cl-umount-rc)" = 0 ] && [ "$(val "$LH" hp-rc)" = 0 ] && [ "$(val "$LH" hp-mode)" = rw ] && [ "$(val "$LH" hp-last)" = "elected, error 0, term $t, members 2, records 2, votes 2, peer CL, record term $t data_term $t held 1" ] && [ "$(val "$LH" hr1-rc)" = 0 ] && [ "$(val "$LH" hw-rc)" = 0 ]; check "stale: H is elected at term $t, reads lw and writes hw" $? "${LL:-?} unmount rc $(val "$LL" lo-cl-umount-rc); $(lrw "$LH" hp); lw rc $(val "$LH" hr1-rc), hw rc $(val "$LH" hw-rc) '$(val "$LH" hw-err)'"
		[ "$(num "$(val "$LL" dm-demoted)" 0)" = 1 ] && [ "$(num "$(val "$LL" dm-verified)" 0)" -ge 1 ] && case "$(val "$LL" dm-r1)" in "acted 0 "*) false;; "acted "*" failed 0 "*) true;; *) false;; esac && [ "$(num "$(val "$LL" dp-verified)" 0)" -ge 1 ]; check "stale: L's pass demotes it, acts in its first round and verifies, as does the pass after H's write" $? "${LL:-?} demotions $(val "$LL" dm-demoted): $(val "$LL" dm-line); round 1 $(val "$LL" dm-r1), verified $(val "$LL" dm-verified) then $(val "$LL" dp-verified)"
		# the subject: nothing of the stale writes is left
		fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
		cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
		fpl=$W/fp.$(printf %s "$LL" | tr AB ab); fph=$W/fp.$(printf %s "$LH" | tr AB ab)
		lwz() { awk '$1 == "dirent" && $2 == "\"lease-lw\"" { i = $3 } $1 == "inode" { z[$2] = $4 } END { print z[i] }' "$1"; }
		zl=$(lwz "$fpl"); zh=$(lwz "$fph"); nfh=$(grep -c ' FILE$' "$fph" 2>/dev/null)
		[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ -n "$zh" ] && [ "$zl" = "$zh" ] && [ "$zh" != "$(val "$LL" sm-size)" ] && [ "$(num "$nfh" 0)" = 2 ] && cmp -s "$fpl" "$fph"; check "stale: L's lw is H's again, and the two images hold one CL, entry for entry and block for block, both clean" $? "lw size L ${zl:-unread}, H ${zh:-unread}, L's stale $(val "$LL" sm-size); $nfh file entries on H; $(diff "$fpl" "$fph" 2>/dev/null | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb";;
	relink)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ]; check "relink: L elected at term 1 writes lw and H's pass verifies it onto H's media" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), media lw $(val "$LH" cp-media-lw)"
		[ "$(num "$(val "$LH" rl-held)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" rl-acted)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" rk-inhold)" 0)" -ge 1 ]; check "relink: the pair is hung up while H's pass is held after a round that acted" $? "${LH:-?} held $(val "$LH" rl-held) after acting on $(val "$LH" rl-acted), detaches $(val "$LH" lease-detached), inside the hold $(val "$LH" rk-inhold)"
		[ "$(val A da-rc)" = 0 ] && [ "$(val B db-rc)" = 0 ] && [ "$(num "$(val "$LL" tls-refused)" 0)" = 0 ]; check "relink: both ends dial again over TLS" $? "A rc $(val A da-rc), threads left $(val A da-threads); B rc $(val B db-rc), threads left $(val B db-threads)"
		[ "$(num "$(val "$LH" rk-ended)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" rk-early)" 1)" = 0 ] && [ "$(num "$(val "$LH" rk-begun)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" rk-taken)" 1)" = 0 ]; check "relink: the held pass ends unverified, and the next one finds its target standing" $? "${LH:-?} ended unverified $(val "$LH" rk-ended), verified before that $(val "$LH" rk-early), passes begun since $(val "$LH" rk-begun), targets the first of them took $(val "$LH" rk-taken)"
		case $RELINK in replay|flip) want=1;; *) want=0;; esac
		dec=$(( $(num "$(val A d1-dec)" 99) - $(num "$(val A d0-dec)" 0) + $(num "$(val B d1-dec)" 99) - $(num "$(val B d0-dec)" 0) ))
		nrf=$(grep -c " $RELINK record n=" "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
		[ "$dec" = $want ] && [ "$(num "$nrf" 0)" = $want ]; check "relink: records that failed to decrypt on the two guests, $want, and records the relay altered or repeated, $want" $? "A $(val A d0-dec) to $(val A d1-dec), B $(val B d0-dec) to $(val B d1-dec); relay $RELINK $nrf"
		# the subject: the redial inside the bound keeps the term
		[ "$(val "$LL" bd-rc)" = 0 ] && [ "$(num "$(val "$LL" lease-lapsed)" 1)" = 0 ] && [ "$(num "$(val "$LL" lease-refused-serve)" 1)" = 0 ]; check "relink: L's fsync of lw2 returns 0 in term 1, which never lapses" $? "${LL:-?} rc $(val "$LL" bd-rc) after $(val "$LL" bd-ms) ms '$(val "$LL" bd-err)'; lapsed $(val "$LL" lease-lapsed) at $(val "$LL" lease-lapsed-ms) ms, renewals refused $(val "$LL" lease-refused-serve), oldest renewal aged $(val "$LL" lease-renew-agemax) ms"
		n=$(lrows "$LH" | grep -c .)
		[ "$(num "$(val "$LH" rk-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" rp-media-lw2)" 0)" -ge 1 ] && rec "$LL" 1 1 1 && [ "$n" -ge 1 ] && [ "$(lrows "$LH" | grep -c ' term 1 data_term 1 held 0 ')" = "$n" ]; check "relink: H's next pass verifies lw2 onto its media, both still at term 1" $? "${LH:-?} verified $(val "$LH" rk-verified), media lw2 $(val "$LH" rp-media-lw2); L $(rr "$LL") H $(rr "$LH")"
		fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
		cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
		nfl=$(grep -c ' FILE$' "$W/fp.a" 2>/dev/null); nfh=$(grep -c ' FILE$' "$W/fp.b" 2>/dev/null)
		[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nfl" 0)" = 2 ] && cmp -s "$W/fp.a" "$W/fp.b"; check "relink: the two images hold one CL, entry for entry and block for block, and are clean" $? "A $nfl file entries, B $nfh; $(diff "$W/fp.a" "$W/fp.b" 2>/dev/null | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb";;
	rootattr)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ -n "$(val "$LH" r0-mode)" ] && [ "$(val "$LH" r0-mode)" != 711 ]; check "rootattr: L elected at term 1 writes lw, H's pass verifies it, and H's device names CL's first mode" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), mode $(val "$LH" r0-mode)"
		[ "$(num "$(val "$LH" thr-freeze)" 0)" -ge 1 ] && [ "$(val "$LL" ra-chmod-rc)" = 0 ] && [ "$(val "$LL" la-mode)" = 711 ] && [ "$(val "$LH" ha-mode)" = "$(val "$LH" r0-mode)" ]; check "rootattr: with H's threads frozen L's device takes the root's new mode and H's keeps the old" $? "${LH:-?} threads frozen $(val "$LH" thr-freeze); chmod rc $(val "$LL" ra-chmod-rc), L's mode $(val "$LL" la-mode), H's $(val "$LH" ha-mode)"
		# the subject: 0 only for what the replica holds
		[ "$(num "$(val "$LL" ra-rc)" 0)" != 0 ] && [ "$(val "$LL" ra-err)" = "Connection timed out" ] && [ "$(val "$LL" ra-idle)" = 0 ]; check "rootattr: L's syncfs of a root mode H does not hold is not answered 0" $? "${LL:-?} rc $(val "$LL" ra-rc) after $(val "$LL" ra-ms) ms '$(val "$LL" ra-err)', called idle $(val "$LL" ra-idle)"
		[ "$(val "$LL" rb-rc)" = 0 ] && [ "$(val "$LH" hb-mode)" = 750 ]; check "rootattr: with the threads thawed the next change is acknowledged, and is on H's device at the return" $? "${LL:-?} rc $(val "$LL" rb-rc) after $(val "$LL" rb-ms) ms '$(val "$LL" rb-err)'; H's mode $(val "$LH" hb-mode)";;
	quiet)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" qw-wr-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-qw)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" qc-n)" 0)" -ge 1 ]; check "quiet: L elected at term 1 writes a file with no fsync, and H verifies it, under ticket 0 unless the 30 s sync came first" $? "$(lr "$LL" lm); write rc $(val "$LL" qw-wr-rc); ${LH:-?} verified $(val "$LH" cp-verified), media $(val "$LH" cp-media-qw); ${LL:-?} credits $(val "$LL" qc-n), newest ticket $(val "$LL" qc-ticket)"
		# the subject: H holds the tree, so the wait has something to end it
		[ "$(val "$LL" qa-rc)" = 0 ]; check "quiet: L's syncfs of the tree H holds returns 0" $? "${LL:-?} rc $(val "$LL" qa-rc) after $(val "$LL" qa-ms) ms '$(val "$LL" qa-err)', called idle $(val "$LL" qa-idle)"
		[ "$(val "$LL" lu-rc)" = 0 ] && [ "$(val "$LL" lr-rc)" = 0 ] && [ "$(val "$LL" lr-mode)" = rw ] && [ "$(val "$LL" qb-rc)" = 0 ]; check "quiet: CL mounted again read-write on L, its first syncfs returns 0 with nothing written" $? "${LL:-?} umount rc $(val "$LL" lu-rc); $(lrw "$LL" lr); mode $(val "$LL" lr-mode); rc $(val "$LL" qb-rc) after $(val "$LL" qb-ms) ms '$(val "$LL" qb-err)', called idle $(val "$LL" qb-idle)";;
	mediaerr)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ]; check "mediaerr: L elected at term 1 writes lw and H's pass verifies it onto H's media" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), media lw $(val "$LH" cp-media-lw)"
		[ "$(val "$LL" ld-fail_cache_flush)" = 1 ] && [ "$(val "$LL" ff-fail_cache_flush)" = 0 ] && [ "$(num "$(val "$LL" ld-files)" 0)" -ge 1 ] && [ "$(val "$LL" ld-rc)" != 0 ] && [ "$(num "$(grep -c 'the cache flush before the volume header failed' "$FIXDIR/wire-run-$stamp-$ecl-precut.klog" 2>/dev/null)" 0)" = 1 ] && [ "$(num "$(val "$LL" mld-media)" 1)" = 0 ]; check "mediaerr: L's syncfs of ld meets the failed flush and answers an error, its device in error and not naming ld" $? "${LL:-?} knob $(val "$LL" fe-fail_cache_flush), $(val "$LL" ld-files) files, rc $(val "$LL" ld-rc) after $(val "$LL" ld-ms) ms, on L's media $(val "$LL" mld-media)"
		pk=$FIXDIR/wire-run-$stamp-$ecl-precut.klog
		es=$(grep -c 'lease term 1 stopped: its device is in error' "$pk" 2>/dev/null); el0=$(grep -c 'lease: term 1 lapsed' "$pk" 2>/dev/null)
		[ "$(val "$LL" er-rc)" != 0 ] && [ "$(val "$LL" er-err)" = "Input/output error" ] && [ "$(num "$es" 0)" = 1 ] && [ "$(num "$el0" 1)" = 0 ] && [ "$(num "$(val "$LH" lease-refused-by)" 0)" -ge 1 ]; check "mediaerr: L's term stops at the failure, its read of lw answering EIO, and H's renewals are refused on the live link" $? "${LL:-?} read rc $(val "$LL" er-rc) '$(val "$LL" er-err)', stopped lines ${es:-none}, lapsed ${el0:-none}; ${LH:-?} refused by $(val "$LH" lease-refused-by)"
		# the subject: H's device names nothing L's cannot commit
		[ -n "$(val "$LH" mp-media-ld)" ] && [ "$(num "$(val "$LH" mp-staged-ld)" 1)" = 0 ] && [ "$(num "$(val "$LH" mp-media-ld)" 1)" = 0 ]; check "mediaerr: H's own device does not name ld while L's device is in error" $? "${LH:-?} verified $(val "$LH" mp-verified) in $(val "$LH" mp-wait) s, commits $(val "$LH" mp-commit-ok), ld staged $(val "$LH" mp-staged-ld), after ROOT's sync $(val "$LH" mp-media-ld); refusals $(val "$LH" mp-refused)"
		lcut_checks mediaerr
		[ "$(val "$LL" lc-rc)" = 0 ] && [ "$(num "$(val "$LL" lc-files)" 0)" = 100 ] && [ "$(num "$(val "$LH" mq-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" mq-media-ld)" 0)" -ge 1 ]; check "mediaerr: L at term 2 writes ld again with other bytes, its syncfs returns 0, and H's pass verifies" $? "${LL:-?} $(val "$LL" lc-files) files, rc $(val "$LL" lc-rc) after $(val "$LL" lc-ms) ms; ${LH:-?} verified $(val "$LH" mq-verified) in $(val "$LH" mq-wait) s, media ld $(val "$LH" mq-media-ld)"
		fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
		cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
		fpl=$W/fp.$(printf %s "$LL" | tr AB ab); fph=$W/fp.$(printf %s "$LH" | tr AB ab)
		nfl=$(grep -c ' FILE$' "$fpl" 2>/dev/null); nfh=$(grep -c ' FILE$' "$fph" 2>/dev/null); ndl=$(grep -c '^data ' "$fpl" 2>/dev/null)
		[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$(num "$nfl" 0)" -ge 101 ] && [ "$(num "$ndl" 0)" -ge 101 ] && cmp -s "$fpl" "$fph"; check "mediaerr: H's CL is L's entry for entry and block for block on the media, and both images clean" $? "L $nfl file entries and $ndl data blocks, H $nfh entries; $(diff "$fpl" "$fph" 2>/dev/null | grep -c '^[<>]') lines differ; fsck A rc $fa B rc $fb";;
	elcut)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lw-rc)" = 0 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(val "$LL" lo-rc)" = 0 ] && [ "$(val "$LL" lo-mode)" = ro ]; check "elcut: L elected at term 1 writes lw, H's pass verifies it, and L's CL goes read-only" $? "$(lr "$LL" lm); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified); remount rc $(val "$LL" lo-rc), mode $(val "$LL" lo-mode)"
		if [ "$ELCUT" = alone ]; then
			[ "$(val "$LL" eh-lease_elect_hold_ms)" = 8000 ] && [ "$(num "$(val "$LL" ra-held)" 0)" = 1 ]; check "elcut: L's read-write remount holds after its gather, and the relay hangs the pair up in the hold" $? "${LL:-?} hold set $(val "$LL" eh-lease_elect_hold_ms), hold lines $(val "$LL" ra-held)"
			[ "$(val "$LL" ra-mode)" = ro ] && el "$LL" ra '[1-9]*' "no majority granted the term, error 107, term 2, members 2, records 2, votes 1, peer CL, record term 2 data_term 1 held 1"; check "elcut: its own grant the only one, L's term 2 is refused ENOTCONN and its CL stays read-only" $? "$(lr "$LL" ra); mode $(val "$LL" ra-mode); '$(val "$LL" ra-err)'"
			n=$(lrows "$LH" | grep -c .)
			reca "$LL" 2 1 1 && [ "$n" -ge 1 ] && [ "$(lrows "$LH" | grep -c ' term 1 data_term 1 held 0 ')" = "$n" ]; check "elcut: L's media keep term 2 persisted alone, data term 1 held, and H's stay at term 1" $? "L $(rr "$LL") H $(rr "$LH")"
		else
			ecv=$FIXDIR/wire-run-$stamp-vol-cut.txt
			# awk, not grep: the row line holds one space between "clid <id>" and "term", so the
			# grep form's ".* " never matched it (trial 1, all three cut arms)
			ecrec() { n=$(awk -v c="$ecr" '$1 == "row" && index($0, " clid " c " ") { n++ } END { print n + 0 }' "$ecv" 2>/dev/null); k=$(awk -v c="$ecr" -v t="$1" -v d="$2" -v h="$3" '$1 == "row" && index($0, " clid " c " ") && index($0, " term " t " data_term " d " held " h " cut ") { n++ } END { print n + 0 }' "$ecv" 2>/dev/null); [ "$(num "$n" 0)" -ge 1 ] && [ "$k" = "$n" ]; }
			w=$(num "$(val "$LL" fa-term)" 0)
			[ "$(val "$LL" fa-set)" = "$ELCUT" ] && [ "$(num "$(val "$LL" fa-lines)" 0)" = 1 ] && [ "$(num "$(val "$LL" fa-held)" 0)" = 1 ] && { [ "$w" = 2 ] || { [ "$ELCUT" = grant ] && [ "$w" = 3 ]; }; } && [ "$(val H ec-precut-stream)" = whole ] && [ "$(num "$(val H ec-precut-warnings)" 1)" = 0 ]; check "elcut: L's read-write remount stops at $ELCUT asking term 2$([ "$ELCUT" = grant ] && echo ', or 3 after a promise'), and its log to the cut is whole with no kernel report" $? "${LL:-?} fail_lease_at '$(val "$LL" fa-set)', lines $(val "$LL" fa-lines), holds $(val "$LL" fa-held), term $(val "$LL" fa-term), election lines before it $(val "$LL" fa-elections); stream $(val H ec-precut-stream), reports $(val H ec-precut-warnings)"
			case $ELCUT in prepare) lt=1;; *) lt=$w;; esac
			[ "$(val H ec-vol-rc)" = 0 ] && [ "$(num "$(val H ec-fsck-rc)" 1)" = 0 ] && ecrec "$lt" 1 1; check "elcut: L's image, read with its guest destroyed, is clean and carries term $lt, data term 1 held" $? "rows $(val H ec-rows) reader rc $(val H ec-vol-rc), fsck rc $(val H ec-fsck-rc)"
			sd=$(( $(num "$(val "$LH" sv-serves)" 0) - $(num "$(val "$LH" sm-serves)" 0) ))
			if [ "$ELCUT" = grant ]; then [ "$sd" -ge 1 ]; else [ "$sd" = 0 ]; fi; check "elcut: H served $([ "$ELCUT" = grant ] && echo "L's request for term $w" || echo 'no LEASETERM') before the cut" $? "${LH:-?} LEASETERM served $sd, refused $(( $(num "$(val "$LH" sv-refusals)" 0) - $(num "$(val "$LH" sm-refusals)" 0) ))"
			ht=1; [ "$ELCUT" != grant ] || ht=$w
			[ "$(num "$(val "$LH" lease-detached)" 0)" -ge 1 ] && [ "$(val "$LH" hn-mode)" = ro ] && el "$LH" hn '[1-9]*' "fewer than a majority's records, error 107, term 0, members 2, records 1, votes 0, peer *, record term $ht data_term 1 held 0"; check "elcut: with L down and its link hung up, H's read-write remount is refused ENOTCONN for want of a majority's records" $? "${LH:-?} detached $(val "$LH" lease-detached); $(lr "$LH" hn); mode $(val "$LH" hn-mode)"
			[ "$(val "$LL" lb-serial)" = "h2wire$ecl" ] && [ "$(val "$LL" lb-root-rc)" = 0 ] && [ "$(val "$LL" lb-cl-rc)" = 0 ] && [ "$(num "$(val "$LL" lb-setup)" 0)" = 1 ] && [ "$(val "$LL" lb-setup-term)" = "$lt" ]; check "elcut: L boots again on its cut image and mounts ROOT and CL, its device's setup naming term $lt" $? "${LL:-?} serial $(val "$LL" lb-serial), ROOT rc $(val "$LL" lb-root-rc), CL rc $(val "$LL" lb-cl-rc), setup lines $(val "$LL" lb-setup) at term $(val "$LL" lb-setup-term)"
			[ "$(num "$(val "$LL" tls-handed)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" tls-refused)" 1)" = 0 ] && [ "$(num "$(val "$LL" tls-hs-ok)" 0)" -ge 1 ] && [ "$(num "$(val "$LL" tls-hs-failed)" 1)" = 0 ] && [ "$(num "$(val "$LL" ar-reg)" 0)" -ge 1 ]; check "elcut: L's key provisioned again, its redial is handed over TLS and registers H's CL" $? "${LL:-?} handed $(val "$LL" tls-handed), refused $(val "$LL" tls-refused), handshakes ok $(val "$LL" tls-hs-ok) failed $(val "$LL" tls-hs-failed), registrations $(val "$LL" ar-reg)"
			# rule 3 on L's ask: nobody won L's cut term, so H, raised to one short of it before it
			# answers, stays where its own grants left it ($ht)
			[ "$(val "$LL" ar-rc)" = 0 ] && case "$(val "$LL" ar-line)" in "error 0 answer "*" term $ht data_term 1 held 0 cut "*) true;; *) false;; esac; check "elcut: H's record, read by L's LEASEREC, is at term $ht, data term 1, not held" $? "${LL:-?} rc $(val "$LL" ar-rc): $(val "$LL" ar-line)"
			case $ELCUT in prepare) rt=2;; persist) rt=3;; *) rt=$((w + 1));; esac
			[ "$(val "$LL" lr-rc)" = 0 ] && [ "$(val "$LL" lr-mode)" = rw ] && [ "$(val "$LL" lr-last)" = "elected, error 0, term $rt, members 2, records 2, votes 2, peer CL, record term $rt data_term $rt held 1" ]; check "elcut: L's read-write remount elects it at term $rt, past every term a member persisted" $? "$(lrw "$LL" lr); mode $(val "$LL" lr-mode)"
			n=$(lrows "$LH" | grep -c .)
			reca "$LL" "$rt" "$rt" 1 && [ "$n" -ge 1 ] && [ "$(lrows "$LH" | grep -c -E " term $rt data_term (1|$rt) held 0 ")" = "$n" ]; check "elcut: the media carry L at term $rt held and H at term $rt not held" $? "L $(rr "$LL") H $(rr "$LH")"
		fi;;
	ackidle)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lw-rc)" = 0 ] &&
		    [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ]; check "ackidle: L elected at term 1 writes a file and H's pass verifies it, so a credited root exists" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode); write rc $(val "$LL" lw-rc); ${LH:-?} verified $(val "$LH" cp-verified), lw $(val "$LH" cp-media-lw)"
		# the premise: H's pass for T1 held before its level, and T2 asleep in
		# the wait before that hold ended, not answered idle at entry
		[ "$(num "$(val "$LH" hd-held)" 0)" -ge 1 ] && case "$(val "$LL" t2-wchan)" in *lease_ack_wait*) true;; *) false;; esac &&
		    [ "$(num "$(val "$LL" t2-idle-early)" 1)" = 0 ] && [ "$(num "$(val "$LH" he-ended)" 1)" = 0 ]; check "ackidle: H's pass for T1 is held before its level, and T2 sleeps in the acknowledgment wait before the hold ends" $? "${LH:-?} holds $(val "$LH" hd-held), ended while T2 waited $(val "$LH" he-ended); ${LL:-?} T2 wchan $(val "$LL" t2-wchan), idle at entry $(val "$LL" t2-idle-early)"
		# T1's ticket from its acked line, T2's from its idle or timeout line:
		# the first credit after T2 began is T1's, below T2's ticket; the
		# pass T2's hint asked for may add its own by this read
		at1=$(set -- $(val "$LL" tw-acked); echo "${1:-none}")
		at2=$(set -- $(val "$LL" tw-idle) $(val "$LL" tw-tout); echo "${1:-none}")
		[ "$(val "$LL" tw-t1-rc)" = 0 ] && [ "$(set -- $(val "$LL" tw-credits); echo "${1:-}")" = "$at1" ] && [ "$(num "$at1" 0)" -ge 1 ] && [ "$(num "$at2" 0)" -gt "$(num "$at1" 0)" ] &&
		    [ "$(num "$(val "$LH" lv-ended)" 0)" -ge 1 ] && [ "$(val "$LH" lv-error)" = 0 ]; check "ackidle: the first credit after T2 began is T1's, whose ticket is below T2's, and T1 returns 0" $? "${LL:-?} T1 rc $(val "$LL" tw-t1-rc) in $(val "$LL" tw-t1-ms) ms, credits since T2 '$(val "$LL" tw-credits)', T1 ticket $at1, T2 ticket $at2; ${LH:-?} hold ended $(val "$LH" lv-ended), level error $(val "$LH" lv-error)"
		# the subject: T2 answered by the idle compare read again after the
		# credit, well inside L's 30 s bound, and not by a timeout
		[ "$(val "$LL" tw-t2-rc)" = 0 ] && [ -n "$(val "$LL" tw-idle)" ] && [ -z "$(val "$LL" tw-tout)" ] && [ "$(num "$(val "$LL" tw-t2-ms)" 99999)" -lt 25000 ]; check "ackidle: T2, an fsync of the unchanged file, returns 0 by the idle compare after T1's credit, not ETIMEDOUT at the bound" $? "${LL:-?} T2 rc $(val "$LL" tw-t2-rc) '$(val "$LL" tw-t2-err)' in $(val "$LL" tw-t2-ms) ms, idle tickets '$(val "$LL" tw-idle)', timed out '$(val "$LL" tw-tout)', bound $(val "$LL" lease-ack-ms) ms, idle compare off $(val "$LL" ai-lease_ack_idle_off)"
		rec "$LL" 1 1 1; check "ackidle: the media carry L at term 1 held" $? "L $(rr "$LL") H $(rr "$LH")";;
	idle)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lw-rc)" = 0 ]; check "idle: L elected by its remount at term 1 writes a file as the holder" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode); write rc $(val "$LL" lw-rc)"
		[ "$(val "$LH" cs-snap)" = 1 ] && [ "$(num "$(val "$LH" cp-verified)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" cp-media-lw)" 0)" -ge 1 ] && [ "$(val "$LH" cp-sync-rc)" = 0 ]; check "idle: H's pass verifies and ROOT's sync commits L's file to H's media" $? "${LH:-?} sync_snapshot $(val "$LH" cs-snap), verified $(val "$LH" cp-verified) after $(val "$LH" cp-wait) s, sync rc $(val "$LH" cp-sync-rc), lw $(val "$LH" cp-media-lw)"
		[ -n "$(val "$LL" lw-sum)" ] && [ "$(val "$LH" ow-sum)" = "$(val "$LL" lw-sum)" ] && [ "$(num "$(val "$LH" ow-reads)" 0)" -ge 1 ]; check "own: between passes H reads L's file from its own element" $? "${LH:-?} sum $(val "$LH" ow-sum), L's $(val "$LL" lw-sum), $(val "$LH" ow-reads) read(s) of its own"
		[ "$(num "$(val "$LH" oh-reads)" 0)" -ge 1 ] && [ "$(val "$LL" lo-rc)" = 0 ] && [ "$(num "$(val "$LL" lo-ms)" 0)" -ge 3000 ]; check "own: a pass waits for a read of H's own element under way, and L's fsync with it" $? "held $(val "$LH" oh-reads) read(s) for 5000 ms, L's fsync rc $(val "$LL" lo-rc) in $(val "$LL" lo-ms) ms"
		[ -n "$(val "$LL" lo-sum)" ] && [ "$(val "$LH" oh-sum)" = "$(val "$LL" lw-sum)" ] && [ "$(val "$LH" on-sum)" = "$(val "$LL" lo-sum)" ]; check "own: the held read has the file whole, and the next one L's new file" $? "held $(val "$LH" oh-sum) of $(val "$LL" lw-sum), new $(val "$LH" on-sum) of $(val "$LL" lo-sum)"
		# the window is the reading's premise; what the polls do is printed,
		# and judged once increment 3 has a prediction to hold them to
		[ "$(num "$(val "$LH" ci-idle)" 0)" -ge 3 ]; check "idle: with L quiet and the link up H's thread polls idle three times after its pass" $? "${LH:-?} idle polls $(val "$LH" ci-idle) in $(val "$LH" ci-wait) s, slave tid equal to the master's in $(val "$LH" ci-equal), last master and slave $(val "$LH" ci-tids), idle stamps $(val "$LH" ci-stamps), verified passes $(val "$LH" ci-verified), no-source passes $(val "$LH" ci-noquorum)"
		[ "$(num "$(val "$LH" ci-stamps)" 0)" -ge 1 ] && [ "$(num "$(val "$LH" ci-notrun)" 0)" -ge "$(num "$(val "$LH" ci-stamps)" 1)" ]; check "idle: each idle stamp the replica's polls announce is refused, no live pass run (I2)" $? "${LH:-?} sync_lease_live $(val "$LH" ci-live), idle polls $(val "$LH" ci-idle), idle stamps $(val "$LH" ci-stamps), live passes not run $(val "$LH" ci-notrun)"
		[ "$(val "$LL" cf-rc)" = 0 ] && [ "$(num "$(val "$LL" cf-ms)" 99999)" -lt 2000 ] && [ "$(num "$(val "$LL" lease-fsync-idle)" 0)" -ge 1 ]; check "idle: an fsync of L's unchanged file returns 0 at once, the replica holding that tree (row 7, part c)" $? "${LL:-?} rc $(val "$LL" cf-rc) '$(val "$LL" cf-err)' in $(val "$LL" cf-ms) ms, waits idle $(val "$LL" lease-fsync-idle), credited $(val "$LL" lease-fsync-acked), timeouts $(val "$LL" lease-fsync-timeout); first write $(val "$LL" lw-ms) ms"
		rec "$LL" 1 1 1; check "idle: the media carry L at term 1 held" $? "L $(rr "$LL") H $(rr "$LH")"
		if [ "$SNAPIOC" != 0 ]; then
			[ "$(val "$LL" si-rc)" = 0 ] && [ "$(num "$(val "$LL" si-listed)" 0)" -ge 1 ]; check "idle: a snapshot ioctl on L's ROOT, nothing frozen, returns 0 and its snapshot is listed (the lock cycle is the common report check's)" $? "${LL:-?} rc $(val "$LL" si-rc) '$(val "$LL" si-err)' in $(val "$LL" si-ms) ms, listed $(val "$LL" si-listed)"
		fi
		if [ "$FROZEN" != 0 ]; then
			# fzp, not fb: that is B's fsck status. FG froze its mounts.
			if [ "$FROZEN" = replica ]; then FG=$LH; else FG=$LL; fi
			case $FROZEN in ctl) fzp=0;; replica) fzp=2;; *) fzp=1;; esac
			# The frozen replica counts its own passes before its CL thaw:
			# since runs after it, and a pass begun in between is not the
			# window's (a 5 s pass tick, 0.14 s after the thaw, in a run
			# of d7ded101).
			if [ "$fzp" = 2 ]; then fzb=$(( $(num "$(val "$LH" fz-begw)" 99999) - $(num "$(val "$LH" fm-beg0)" 0) )); else fzb=$(val "$LH" fs-begins); fi
			[ "$(val "$FG" fz-wr-rc)" = 0 ] && [ "$(val "$FG" fz-frz-cl)" = 0 ] && [ "$(val "$FG" fz-frz-root)" = 0 ] && [ "$(val "$FG" fz-thaw-root)" = 0 ] && [ "$(val "$FG" fz-thaw-cl)" = 0 ] &&
			    { { [ "$fzp" = 1 ] && [ "$(num "$(val "$LH" fs-begins)" 0)" -ge 1 ]; } || { [ "$fzp" != 1 ] && [ "$(num "$fzb" 1)" = 0 ]; }; }
			check "idle: a file written on L, every mount of ${FG:-?}'s device frozen and thawed, and H's passes begun in the window $(case $fzp in 1) echo 'at least one';; 0) echo 'none, its threads frozen';; *) echo 'none, its device frozen';; esac)" $? "${LL:-?} write $(val "$FG" fz-wr-rc), ${FG:-?} freeze CL $(val "$FG" fz-frz-cl) ROOT $(val "$FG" fz-frz-root), thaw ROOT $(val "$FG" fz-thaw-root) CL $(val "$FG" fz-thaw-cl); ${LH:-?} begins $fzb, verified $(val "$LH" fs-verified)"
			[ -n "$(val "$FG" fz-h0)" ] && [ "$(val "$FG" fz-h0)" = "$(val "$FG" fz-h1)" ]; check "idle: while every mount of ${FG:-?}'s device is frozen the device does not change, though the replica polls" $? "${FG:-?} device $(val "$FG" fz-h0) then $(val "$FG" fz-h1); refusals for a frozen device $(val "$FG" fz-refused); snapshots for a peer that failed $(val "$FG" fz-snaperr)"
			if [ "$fzp" != 0 ]; then
				[ "$(num "$(val "$FG" fz-refused)" 0)" -ge 1 ]; check "idle: the module refuses its own writes to the frozen device at least once ($([ "$fzp" = 1 ] && echo "the holder's service of the replica's poll" || echo "the replica's pass"))" $? "${FG:-?} refusals $(val "$FG" fz-refused)"
				[ "$(val "$FG" fz-ioc-done)" = 1 ] && [ "$(val "$FG" fz-ioc-rc)" != 0 ] && case "$(val "$FG" fz-ioc-err)" in *[Bb]usy*) true;; *) false;; esac; check "idle: a snapshot ioctl on ${FG:-?}'s thawed ROOT, CL frozen on its device, is refused busy at once" $? "${FG:-?} done in 5 s $(val "$FG" fz-ioc-done), rc $(val "$FG" fz-ioc-rc), '$(val "$FG" fz-ioc-err)'"
				[ "$(num "$(val "$LH" fw-after)" 0)" -ge 1 ]; check "idle: H's pass verifies after the freeze began, which a gated module can serve only after the thaw" $? "${LH:-?} verified since the mark $(val "$LH" fw-after)"
			fi
		fi;;
	rodev)
		[ "$(val B rodev-root-umount-rc)" = 0 ] && [ "$(val B rodev-mount-rc)" = 0 ] && [ "$(val B rodev-mount-ro)" = 1 ] && [ "$(val B rodev-root-mounted)" = 0 ]; check "rodev: B's CL mounted read-only is its device's first mount, ROOT unmounted" $? "ROOT umount $(val B rodev-root-umount-rc), CL mount $(val B rodev-mount-rc) read-only $(val B rodev-mount-ro), ROOT mounted $(val B rodev-root-mounted)"
		[ "$(val B rodev-grant-rc)" = 0 ] && [ "$(val B rodev-grant-line)" = "error 0" ]; check "rodev: a grant of term 1 on that read-only mount commits through the replica's own element" $? "rc $(val B rodev-grant-rc), line '$(val B rodev-grant-line)'"
		[ "$(val B rodev-write-rc)" != 0 ] && [ "$(val B rodev-write-err)" = "Read-only file system" ]; check "rodev: the mount still refuses a change to its root EROFS" $? "write rc $(val B rodev-write-rc) err '$(val B rodev-write-err)' (pass refusals $(val B rodev-refused))"
		[ "$(val B rodev-cl-umount-rc)" = 0 ] && [ "$(val B rodev-root-mount-rc)" = 0 ]; check "rodev: ROOT and the CL mounted again as the setup had them" $? "CL umount $(val B rodev-cl-umount-rc), ROOT mount $(val B rodev-root-mount-rc)"
		rec B 1 0 0 && rec A 0 0 0; check "rodev: B's media carry term 1 not held, and A's stay at 0, B's question for its source naming a term nobody won" $? "$(rr B) $(rr A)";;
	nolink)
		[ "$(num "$(val B lease-detached)" 0)" -ge 1 ]; check "nolink: B's element of A detached once the relay hung the pair up" $? "detach lines after the hang-up $(val B lease-detached)"
		el B bn '[1-9]*' "fewer than a majority's records, error 107, term 0, members 2, records 1, votes 0, peer *, record term 0 data_term 0 held 0" && [ "$(val B bn-mode)" = ro ] && [ "$(val B bn-detached)" = 0 ]; check "nolink: B's remount to read-write is refused ENOTCONN by rule 1, and B stays read-only" $? "$(lr B bn); mode $(val B bn-mode)"
		rec B 0 0 0 && rec A 0 0 0; check "nolink: both media keep the record at term 0, not held, cut 0" $? "$(rr B) $(rr A)";;
	join)
		el "$LL" lm 0 "elected, error 0, term 1, members 2, records 2, votes 2, peer CL, record term 1 data_term 1 held 1" && [ "$(val "$LL" lm-mode)" = rw ] && [ "$(val "$LL" lm-detached)" = 1 ]; check "join: L's remount to read-write elects it at term 1, its element of H detached" $? "$(lr "$LL" lm); mode $(val "$LL" lm-mode), detached $(val "$LL" lm-detached)"
		[ "$(val "$LL" jo-rc)" = 0 ] && [ "$(val "$LL" jo-refused)" = 1 ]; check "join: the join disk's ROOT mounts on L, the holder, and its MASTER of CL is left unattached with one line (route 2)" $? "${LL:-?} mount rc $(val "$LL" jo-rc), refused joins $(val "$LL" jo-refused)"
		[ "$(val "$LL" jc-rc)" != 0 ] && case "$(val "$LL" jc-err)" in *[Bb]usy*) true;; *) false;; esac; check "join: a pfs-create of the cluster id on L is refused EBUSY, CL being a member's" $? "${LL:-?} rc $(val "$LL" jc-rc), '$(val "$LL" jc-err)'"
		[ "$(val "$LL" lo-rc)" = 0 ] && elw "$LL" lj "$PR" "$E2" && [ "$(val "$LL" lj-mode)" = rw ]; check "join: L's read-only then read-write remount, a second election that more than one local master would refuse, waits out H's promise and is elected at term 2" $? "read-only rc $(val "$LL" lo-rc); $(lrw "$LL" lj); mode $(val "$LL" lj-mode)"
		[ "$(val "$LL" lw-rc)" = 0 ]; check "join: L writes and fsyncs a file as the holder" $? "${LL:-?} rc $(val "$LL" lw-rc)"
		[ "$(num "$(val "$LL" js-skipped)" 0)" -ge 1 ] && [ "$(val "$LL" js-syncthreads)" = 1 ] && [ "$(val "$LL" jx-rc)" = 0 ]; check "join: the holder runs one sync thread, its own slot's, which skips its passes (route 3), and the join disk unmounts" $? "${LL:-?} skips $(val "$LL" js-skipped), sync threads $(val "$LL" js-syncthreads), unmount rc $(val "$LL" jx-rc)"
		rec "$LL" 2 2 1 && rec "$LH" 2 0 0; check "join: the media carry L at term 2 held and H at term 2 not held" $? "L $(rr "$LL") H $(rr "$LH")";;
	joinpre)
		[ "$(val "$LL" jp-rc)" = 0 ] && [ "$(val "$LL" jp-refused)" = 0 ]; check "joinpre: the join disk opened on L before the dial joins its MASTER to L's CL, no member yet, with no refusal" $? "${LL:-?} mount rc $(val "$LL" jp-rc), refused joins $(val "$LL" jp-refused)"
		el "$LL" jr '[1-9]*' "more than one local master, error 16, term 0, members 2, records 1, votes 0, peer none, record term 0 data_term 0 held 0" && [ "$(val "$LL" jr-mode)" = ro ] && [ "$(val "$LL" jr-detached)" = 0 ]; check "joinpre: L's remount to read-write is refused EBUSY, more than one local master, and L stays read-only with its link" $? "$(lr "$LL" jr); mode $(val "$LL" jr-mode), detached $(val "$LL" jr-detached)"
		# route 3 is read only where L holds a term, which J1 forbids here;
		# its reading is the control that turns J1 off (expected.md)
		if [ "$(val "$LL" jr-mode)" = rw ]; then [ "$(num "$(val "$LL" js-skipped)" 0)" -ge 1 ]; else [ "$(val "$LL" js-skipped)" = 0 ]; fi && [ "$(val "$LL" jx-rc)" = 0 ]; check "joinpre: a holder's own slots skip their passes (route 3), a PFS holding no term skips none, and the join disk unmounts" $? "${LL:-?} mode $(val "$LL" jr-mode), skips $(val "$LL" js-skipped), sync threads $(val "$LL" js-syncthreads), unmount rc $(val "$LL" jx-rc)"
		rec "$LL" 0 0 0 && rec "$LH" 0 0 0; check "joinpre: both media keep the record at term 0, not held" $? "L $(rr "$LL") H $(rr "$LH")";;
	esac
	# T2: each CL's own slot has one thread, L's two in joinpre, where the
	# join disk's element joined before the rows; a holder skips (route 3)
	t2() {
		w=1; [ "$LEASE" = joinpre ] && [ "$1" = "$LL" ] && w=2
		[ "$(val $1 lease-threads-cl)" = $w ] && { [ "$(val $1 lease-cl-mode)" != rw ] || [ "$(num "$(val $1 lease-skipped)" 0)" -ge 1 ]; }
	}
	t2 A && t2 B; check "lease: each CL's own slot runs its sync thread (T2), and a CL read-write, the holder, skips its passes (route 3)" $? "A threads $(val A lease-threads-cl) mode $(val A lease-cl-mode) skips $(val A lease-skipped); B threads $(val B lease-threads-cl) mode $(val B lease-cl-mode) skips $(val B lease-skipped)"
	# restart: L, unmounted, refuses H's gather once; behind, outage, stale: H verifies while L holds no term, and L counts none of it
	nrf=0; [ "$LEASE" = restart ] && nrf=1; ncl=0; case $LEASE-$HEALTHY in healthy-behind|outage-*|stale-*) true;; *) false;; esac && ncl=$(num "$(val "${LL:-A}" lease-noterm)" 0)
	rfl=$(num "$(val "${LL:-A}" lease-refused)" 9); rfh=$(num "$(val "${LH:-B}" lease-refused)" 9)
	[ "$(num "$(val "${LL:-A}" lease-notcounted)" 9)" = "$ncl" ] && [ "$(num "$(val "${LH:-B}" lease-notcounted)" 9)" = 0 ]; check "lease: every VERIFIED a member received was credited, none named another term or cut (row 7), but those L had while it held no term ($ncl)" $? "not counted A $(val A lease-notcounted), B $(val B lease-notcounted); credited A $(val A lease-credited), B $(val B lease-credited)"
	[ "$rfl" = $nrf ] && [ "$rfh" = 0 ] && [ "$(num "$(val A lease-bound)" 1)" = 0 ] && [ "$(num "$(val B lease-bound)" 1)" = 0 ]; check "lease: the servers refused only what the cell predicts ($nrf by L) and the bound refused no term" $? "refusals L $rfl, H $rfh; bound lines A $(val A lease-bound), B $(val B lease-bound)"
	[ "$fa" = 0 ] && [ "$fb" = 0 ]; check "lease: both volumes are clean by fsck_hammer2" $? "A rc $fa, B rc $fb"
fi
if [ "$LEASE" = 0 ]; then
# under STALE B's device is unmounted twice, each time with A's spans held,
# and under the cut's disconnect B holds them over two links
nlk=$((STALE + 1)); case $CUT in disconnect|master|loss|dup|reorder|trail|late|withdraw) nlk=2;; esac
[ "$SEQ" = control ] && nlk=1
[ "$SNAPHOLD" = newkey ] && nlk=2
# A restarted on the cut media advertises the pass's source snapshot when
# the cut left it there; the stale delete that follows sends no span
# DELETE, as upstream's spans go out once at the LNK_CONN, so B holds it
# to the unmount
nsx=0; [ "$CUT" = master ] && nsx=$(num "$(val H cut-image-peer)" 0)
nsa=$npa; [ "$TLS" = 1 ] && nsa=1	# A's spans B holds: CL alone over TLS
[ "$(num "$(val2 A spantab)" 9)" = 0 ] && [ "$(num "$(val B spans-del)" 0)" = $((nsa * nlk + nsx)) ]; check "unmount: B's unmount deletes its spans and A's table empties" $? "A's table $(val2 A spantab) after, B deleted $(val B spans-del) of A's $nsa times $nlk and $nsx left on the cut media"
# The read side: B's empty SLAVE answers nothing, so every file B reads
# came through the remote element; the digests are A's own, taken on A.
sums() { sed -n "s/^$1 $2 //p" "$W/out" | sort; }
nfa=$(( $(num "$(val A files)" 0) + $(num "$(val A more-files)" 0) ))	# the pass mode's second set, read after it
# and the snapshot hold's third, written after B's listing and so counted
# on the media alone
nfh=$(( nfa + $(num "$(val A hold-files)" 0) + $(num "$(val A hold2-files)" 0) ))
[ "$(num "$(val B lone-mount-rc)" 0)" != 0 ]; check "remote: B's SLAVE CL alone does not mount, having no master" $? "rc $(val B lone-mount-rc)"
[ "$(num "$(val B log-registered)" 0)" = 1 ] && [ "$(num "$(val B log-nmasters)" 0)" = 1 ]; check "remote: B registers A's CL root as clindex 1, one master" $? "registered $(val B log-registered), pfs_nmasters $(val B log-nmasters)"
# Lost ends the link at the first rewritten close, and the window control
# at the first listing past sixteen feeds, so every read after it finds
# nothing: the live-link checks below do not apply to those modes, nor to
# the cut's control or the sequence control, which never dial again and
# read nothing after.
LINKLOST=0; { [ "$END" = lost ] || [ "$WINDOW" = 1 ] || [ "$CUT" = control ] || [ "$SEQ" = control ]; } && LINKLOST=1
[ "$LINKLOST" = 1 ] || [ "$STALL" != 0 ] || { [ "$nfa" -ge 5 ] && [ "$(num "$(val B files)" 0)" = "$nfa" ]; check "remote: B lists A's files through the element" $? "A $nfa, B $(val B files)"; }
[ "$LINKLOST" = 1 ] || { [ "$(num "$(val A many)" 0)" = 300 ] && [ "$(num "$(val B many)" 0)" = 300 ]; check "remote: B lists a directory larger than one readdir XOP takes" $? "A $(val A many), B $(val B many) of 300"; }
# The pass wrote B under the pass and under the pass-refusal control,
# whose live pass writes B's read-only device.
WRITTEN=0; { { [ "$PASS" = 1 ] && [ "$SNAPROUTE" = 0 ]; } || [ "$PASSREFUSE" = control ]; } && WRITTEN=1
# Both images read with the guests down (fingerprint(), above), and both
# clean by fsck.
if [ "$WRITTEN" = 1 ]; then
	fingerprint "$FIXDIR/wire-a.img" > "$W/fp.a"; fingerprint "$FIXDIR/wire-b.img" > "$W/fp.b"
	nfpa=$(grep -c ' FILE$' "$W/fp.a"); nfpb=$(grep -c ' FILE$' "$W/fp.b"); ndata=$(grep -c '^data ' "$W/fp.a")
	"$FSCK" "$FIXDIR/wire-a.img" > "$W/fsck.a" 2>&1; fa=$?; "$FSCK" "$FIXDIR/wire-b.img" > "$W/fsck.b" 2>&1; fb=$?
	cp "$W/fsck.a" "$FIXDIR/wire-run-$stamp-fsck-a.txt"; cp "$W/fsck.b" "$FIXDIR/wire-run-$stamp-fsck-b.txt"	# kept: a nonzero is read, not guessed
	cp "$W/fp.a" "$FIXDIR/wire-run-$stamp-fp-a.txt"; cp "$W/fp.b" "$FIXDIR/wire-run-$stamp-fp-b.txt"
fi
if [ "$PASS" = 1 ] && [ "$SNAPROUTE" = 0 ] && [ -z "$CUT" ]; then
	[ "$(num "$(val B sync-snapshot)" 0)" = 1 ] && [ "$(num "$(val B root-ro)" 0)" = 0 ] && [ "$(num "$(val B pass-refused-lines)" 1)" = 0 ] && [ "$(num "$(val B pass-media-files)" 0)" -ge 300 ] && [ "$(num "$(val B pass-errors)" 1)" = "$UNV" ] && [ "$(num "$(val B pass-sync-errors)" 1)" = "$UNV" ]; check "pass: B's pass runs on its writable device and writes A's files to B's media" $? "$(val B pass-media-files) of A's files on B's media after $(val B pass-wait-seconds) s, sync_snapshot $(val B sync-snapshot), refusals $(val B pass-refused-lines), errors $(val B pass-errors) and $(val B pass-sync-errors), $(val B pass-remote-xops) remote XOPs of which $(val B pass-remote-ends) ended other than clean"
	if [ "$STALE" = 1 ]; then
		# the one block A rewrote after the slave's last pass, and nothing else
		fpd=$(diff "$W/fp.a" "$W/fp.b" | sed -n 's/^[<>] //p')
		fpk=$(printf '%s\n' "$fpd" | awk '$1 == "data" { print $2, $3 }' | sort -u)
		[ "$nfa" -ge 300 ] && [ "$nfpa" = "$nfa" ] && [ "$nfpb" = "$nfa" ] && [ "$(printf '%s\n' "$fpd" | grep -c .)" = 2 ] && [ "$(printf '%s\n' "$fpd" | grep -c '^data ')" = 2 ] && [ "$(printf '%s\n' "$fpk" | grep -c .)" = 1 ]; check "stale: the slave's CL differs from the master's by one data block alone, the one A rewrote" $? "A $nfpa file entries and $ndata data blocks, B $nfpb; $(printf '%s\n' "$fpd" | grep -c .) lines differ, at inum and key $(printf '%s' "$fpk" | tr '\n' ';')"
	else
	[ "$nfa" -ge 300 ] && [ "$nfpa" = "$nfh" ] && [ "$ndata" -gt 0 ] && cmp -s "$W/fp.a" "$W/fp.b"; check "pass: the slave's CL matches the master's entry for entry and block for block on the media" $? "A $nfpa file entries and $ndata data blocks, B $nfpb; $(diff "$W/fp.a" "$W/fp.b" | grep -c '^[<>]') lines differ of $(wc -l < "$W/fp.a")"
	fi
	[ "$fa" = 0 ] && [ "$fb" = 0 ]; check "pass: both volumes are clean by fsck_hammer2" $? "A rc $fa, B rc $fb"
	# The replica's level (doc/LEASE_PROTOCOL_DESIGN.md, section 3, L2):
	# a verified pass, and only a verified one, writes its cut into every
	# row of B's naming the cluster, and the header on B's media carries
	# the last such cut; A, which runs no pass, carries none.
	bk=$FIXDIR/wire-run-$stamp-b.klog; mk=$(awk '/syncsnap: verified clindex/ { v = 1 } /was not copied from this master/ { if (v) l++; else e++ } END { print (e > 0) " after " l + 0 }' "$bk"); [ "$mk" = "${H2_WIRE_MARK:-1} after 0" ]; check "pass: B compares by content until a pass has verified against A's CL, and none after (H2_WIRE_MARK=0: a master whose build sends no mark)" $? "$mk"
	nlev=$(grep -c 'syncsnap: level clindex' "$bk"); nver=$(grep -c 'syncsnap: verified clindex' "$bk")
	lcut=$(grep 'syncsnap: level clindex' "$bk" | tail -1 | sed -n 's/.* cut \([0-9a-f]\{16\}\) error 0$/\1/p')
	python3 -I "$(dirname "$0")/h2-voldata.py" "$FIXDIR/wire-b.img" > "$W/vol.b" 2>&1; vb=$?
	python3 -I "$(dirname "$0")/h2-voldata.py" "$FIXDIR/wire-a.img" > "$W/vol.a" 2>&1; va=$?
	nrb=$(grep -c '^row ' "$W/vol.b"); nra=$(grep -c '^row ' "$W/vol.a")
	okb=$(grep -c "^row .* term 0 data_term 0 held 0 cut 0x$lcut " "$W/vol.b")
	oka=$(grep -c '^row .* term 0 data_term 0 held 0 cut 0x0000000000000000 ' "$W/vol.a")
	cp "$W/vol.a" "$FIXDIR/wire-run-$stamp-vol-a.txt"; cp "$W/vol.b" "$FIXDIR/wire-run-$stamp-vol-b.txt"
	[ "$vb" = 0 ] && [ "$va" = 0 ] && [ -n "$lcut" ] && [ "$nlev" = "$nver" ] && [ "$nrb" -ge 1 ] && [ "$okb" = "$nrb" ] && [ "$nra" -ge 1 ] && [ "$oka" = "$nra" ]; check "lease: each verified pass, and no other, records its cut in B's rows for the cluster, and B's media carries the last one" $? "level lines $nlev, verified $nver, last cut ${lcut:-none}; B $okb of $nrb rows carry it, A $oka of $nra rows carry none (reader exit $vb and $va)"
	# The snapshot pass over the wire: the master took the pass's source
	# snapshot at B's request and B read it, the pass verified against it,
	# and B had it deleted; the fake pass, a live pass, has no snapshot
	# line and no verdict, and a snapshot the master refused leaves its
	# error line on A.
	[ "$(num "$(val B pass-snap-taken)" 0)" -ge 1 ] && [ "$(num "$(val B pass-snap-bad)" -1)" = "$SNAPROOT" ] && [ "$(num "$(val B pass-snap-passes)" 0)" -ge 1 ] && [ "$(num "$(val B pass-snap-verified)" 0)" -ge 1 ] && [ "$(num "$(val B pass-snap-unverified)" 1)" = "$UNV" ] && [ "$(num "$(val B pass-snap-noquorum)" 1)" = 0 ] && [ "$(num "$(val B pass-snap-deleted)" 0)" -ge 1 ] && [ "$(num "$(val B pass-snap-delete-errors)" 1)" = 0 ] && [ "$(num "$(val A snap-peer-errors)" 1)" = 0 ]; check "pass: B's pass reads a snapshot the master takes at its request, verifies against it and has it deleted" $? "snapshots taken $(val B pass-snap-taken), bad $(val B pass-snap-bad), passes $(val B pass-snap-passes), verified $(val B pass-snap-verified), unverified $(val B pass-snap-unverified), no quorum $(val B pass-snap-noquorum), deleted $(val B pass-snap-deleted), delete errors $(val B pass-snap-delete-errors), target taken $(val B pass-snap-target-taken), A's errors $(val A snap-peer-errors), end after $(val B pass-end-seconds) s"
	# Incremental convergence: a set written on the master after the first
	# pass reaches the slave's media by a later pass, which also verifies
	# and deletes its snapshot; the digests read after include the set.
	[ "$(num "$(val A more-media-files)" 0)" = $(( 5 * (1 + $(num "$(val A more-media-snaps)" 0)) )) ] && [ "$(num "$(val B more-media-files)" 0)" = $(( 5 * (1 + $(num "$(val B more-media-snaps)" 0)) )) ] && [ "$(num "$(val B more-snap-deleted)" 0)" -ge 1 ] && [ "$(num "$(val B more-snap-unverified)" 1)" = "$UNVM" ] && [ "$(num "$(val B more-snap-verified)" 0)" -gt "$(num "$(val B pass-snap-verified)" 0)" ] && [ "$(num "$(val B more-snap-idle-taken)" 9)" -le 1 ] && [ "$(num "$(val B more-snap-idle-passes)" 0)" -ge 1 ]; check "pass: five files written on the master after the first pass reach the slave's media by a later pass, and a quiet master is then passed idle" $? "A $(val A more-media-files) on its media beside $(val A more-media-snaps) snapshot(s), B $(val B more-media-files) beside $(val B more-media-snaps) after $(val B more-wait-seconds) s, passes verified $(val B pass-snap-verified) then $(val B more-snap-verified), snapshots deleted $(val B more-snap-deleted) more, then $(val B more-snap-idle-taken) taken in 12 s with $(val B more-snap-idle-passes) idle passes"
	# Neither image holds a snapshot of the pass at the end: the source on
	# the master's, deleted at B's request, and the target on the slave's,
	# deleted when a pass verified; a lost link's leftovers would show as
	# A's own deletion line.
	sa=$("$HAMMER2" -v show "$FIXDIR/wire-a.img" 2>/dev/null | grep -c 'filename "CL.h2sync-peer[0-9]*"'); sb=$("$HAMMER2" -v show "$FIXDIR/wire-b.img" 2>/dev/null | grep -c 'filename "CL.h2sync-tgt"')
	# under H2_WIRE_SNAPHOLD the held pass's link ends before its delete can
	# ask, so that one snapshot is A's to delete at the link's end
	[ "$sa" = 0 ] && [ "$sb" = 0 ] && [ "$(num "$(val A snap-link-left)" 9)" = "$({ [ "$SNAPHOLD" = 0 ] || [ "$SNAPHOLD" = refuse ] || [ "$SNAPHOLD" = newkey ]; } && echo 0 || echo 1)" ]; check "pass: neither image holds a snapshot of the pass at the end" $? "CL.h2sync-peer on A $sa, CL.h2sync-tgt on B $sb, left by the link $(val A snap-link-left)"
elif [ "$POWER" = 1 ]; then
	# Where the power cut fell: past the first snapshot the pass read, with
	# no verdict before it, and B's inode updates above the count at the
	# go and short of it plus 5000, read on B's log kept to the cut or, A
	# cut, B's updates before its detach, since none follows A's end.
	ub=$(num "$(val B cut-update-base)" 0)
	if [ "$CUT" = slave ]; then uc=$(num "$(val H cut-precut-updates)" 0); vc=$(num "$(val H cut-precut-verdicts)" 1)
	# A cut, B's pass outlives A's power and may end on its own request's
	# deadline before the keepalive detaches (wire-run-20261026-151912:
	# unverified at 104.6 s, the detach at 108.7 s), so the verdict
	# before the cut is the one read at the arm, taken just before it, and
	# the master check below requires the one after to be unverified.
	else uc=$(num "$(val B cut-updates-before)" 0); vc=$(num "$(val B cut-arm-verdicts)" 1); fi
	[ "$(num "$(val B cut-arm-updates)" 0)" -ge "$DEPTH" ] && [ "$(num "$(val B cut-arm-verdicts)" 1)" = 0 ] && [ "$(num "$(val B cut-arm-snap)" 0)" -ge 1 ] && [ "$vc" = 0 ] && [ $((uc - ub)) -gt 0 ] && [ $((uc - ub)) -lt 5000 ] && [ "$(num "$(val B cut-snap-before-go)" 1)" = 0 ] && [ "$(num "$(val B cut-root-rw-rc)" 1)" = 0 ]; check "power: $CUT's power is cut inside the pass, its snapshot read and no verdict, with inodes still to copy" $? "armed at $(val B cut-arm-updates) updates of depth $DEPTH, $((uc - ub)) by the cut of 5311 files, verdicts at the arm $(val B cut-arm-verdicts) and by the cut $vc, snapshots read $(val B cut-arm-snap), printk $(val B cut-printk)"
	[ "$(num "$(val H cut-fsck-rc)" 1)" = 0 ] && [ "$(num "$(val H cut-precut-warnings)" 1)" = 0 ] && { [ "$CUT" = master ] || [ "$(num "$(val H cut-image-tgt)" 0)" = 1 ]; }; rc=$?
	# the status is taken before the name, whose substitution would set $?
	check "power: the cut image is clean by fsck_hammer2$([ "$CUT" = slave ] && echo " and holds the pass's target")" $rc "fsck rc $(val H cut-fsck-rc), CL.h2sync-tgt $(val H cut-image-tgt), CL.h2sync-peer $(val H cut-image-peer), bulk entries $(val H cut-image-bulk), warnings before the cut $(val H cut-precut-warnings), HM2 lines before it $(val H cut-precut-hm2)"
	if [ "$CUT" = slave ]; then
		# A's keepalive ends its side, with no element to detach; B boots
		# on its cut media, its thread keeps the target the cut left, and
		# A drops the link's snapshot at its redial.
		[ "$(num "$(val A cut-silent-line)" 0)" = 1 ] && [ "$(num "$(val A cut-silent-detached)" 1)" = 0 ] && [ "$(num "$(val A cut-peer-hm2)" 0)" = 1 ] && [ "$(num "$(val A cut-link-left)" 1)" = 0 ]; check "power: A's keepalive ends the link to the cut slave, A detaches nothing and keeps the link's snapshot" $? "silent lines $(val A cut-silent-line) after $(val A cut-silent-wait-ms) ms (silent $(val A cut-silent-ms) ms), detach lines $(val A cut-silent-detached), A's HM2 lines $(val A cut-peer-hm2), left-by-the-link deletions $(val A cut-link-left)"
		[ "$(num "$(val B restart-rows)" 0)" -ge 1 ] && [ "$(num "$(val B restart-registered)" 0)" = 1 ] && [ "$(num "$(val A cut-link-left-after)" 0)" = 1 ] && [ "$(num "$(val A redial-rc)" 1)" = 0 ] && [ "$(num "$(val B restart-dial-rc)" 1)" = 0 ]; check "power: B boots on the cut media with its row, both dial, and A drops the link's snapshot at its redial" $? "rows $(val B restart-rows), registered $(val B restart-registered), A's deletions $(val A cut-link-left-after), dials A rc $(val A redial-rc) B rc $(val B restart-dial-rc)"
		[ "$(num "$(val B cut-resumed-kept)" 0)" = 1 ] && [ "$(num "$(val B cut-resumed-target)" 1)" = 1 ]; check "power: B's recreated thread keeps the target the cut pass took, taking none" $? "kept $(val B cut-resumed-kept), target lines $(val B cut-resumed-target)"
	else
		# B's keepalive ends the link to the cut master and the span's
		# deletion detaches the slot; A boots, deletes the stale source at
		# B's first snapshot request, and has no link to drop.
		[ "$(num "$(val B cut-silent-line)" 0)" = 1 ] && [ "$(num "$(val B cut-detached)" 0)" = 1 ] && [ "$(val B cut-detached-why | sed 's/ *$//')" = "span deleted" ] && [ "$(num "$(val B cut-unverified)" 0)" = 1 ] && [ "$(num "$(val B cut-verified)" 1)" = 0 ] && [ "$(num "$(val B cut-other-verdicts)" 1)" = 0 ] && [ "$(num "$(val B cut-target-taken)" 0)" = 1 ] && [ "$(num "$(val B cut-noquorum)" 0)" -ge 1 ] && [ "$(num "$(val B cut-hm2)" 0)" = 1 ]; check "power: B's keepalive ends the link to the cut master, the span's deletion detaches it, and the pass ends unverified" $? "silent lines $(val B cut-silent-line) after $(val B cut-silent-wait-ms) ms (silent $(val B cut-silent-ms) ms), detached $(val B cut-detached) by $(val B cut-detached-why)after $(val B cut-detach-seconds) s, unverified $(val B cut-unverified) ($(val B cut-unverified-line)) verified $(val B cut-verified) other $(val B cut-other-verdicts), target taken $(val B cut-target-taken), no quorum $(val B cut-noquorum), HM2 lines $(val B cut-hm2), remote ends $(val B cut-remote-ends)"
		# the requests the cut pass sends after the link's end, one per
		# deferred directory, each refused at once and not at the writer's
		# next tick (wire-run-20261026-145438: 149 calls, each 500 ms or the
		# 10 s bound, before the redial's quiesce let the pass end)
		# A pass that stops at its first failed call sends none, so the
		# count is printed and only their speed is checked.
		[ "$(num "$(val B cut-after-slow)" 1)" = 0 ]; check "power: every request B's pass sends after the link's end is refused at once" $? "calls started after the link's end $(val B cut-after-calls), 400 ms or longer $(val B cut-after-slow), longest $(val B cut-after-max-ms) ms"
		x=$(num "$(val H cut-image-peer)" -1)
		[ "$(num "$(val A restart-debug)" 0)" = 33024 ] && [ "$(num "$(val A restart-rows)" 0)" -ge 1 ] && [ "$(num "$(val A restart-dial-rc)" 1)" = 0 ] && [ "$(num "$(val B cut-registered)" 0)" = 2 ] && [ "$(num "$(val A cut-stale-deleted-after)" -1)" = "$x" ] && [ "$(num "$(val A cut-link-left-after)" 1)" = 0 ] && [ "$(num "$(val A cut-peer-hm2-after)" 1)" = 0 ]; check "power: A boots on the cut media and deletes the stale source once per copy the cut left, with no link to drop" $? "debug $(val A restart-debug), rows $(val A restart-rows), dial rc $(val A restart-dial-rc), B registered $(val B cut-registered), stale deletions $(val A cut-stale-deleted-after) of $x on the cut image, left-by-the-link $(val A cut-link-left-after), A's HM2 lines $(val A cut-peer-hm2-after)"
		[ "$(num "$(val B cut-resumed-target)" 1)" = 0 ]; check "power: B's thread keeps its own target over the link's end, taking none" $? "target lines after $(val B cut-resumed-target)"
	fi
	sa=$("$HAMMER2" -v show "$FIXDIR/wire-a.img" 2>/dev/null | grep -c 'filename "CL.h2sync-peer[0-9]*"'); sb=$("$HAMMER2" -v show "$FIXDIR/wire-b.img" 2>/dev/null | grep -c 'filename "CL.h2sync-tgt"')
	nl=0; [ "$CUT" = slave ] && nl=1; nu=1; [ "$CUT" = slave ] && nu=0
	# The resumed pass keeps a key whose slave tid is above the source's
	# (hammer2_synchro.c, the two kept arms) and reads `newer`; on a
	# slave mounted read-only no frontend wrote it, so a kept key here
	# compares one host's tid with the other's, a candidate held for the
	# lease note (wire-run-20261026-154118: newer with 4 kept, then
	# verified). Corrected before the rerun: the resumed pass verifies,
	# or reads newer and the next verifies.
	case "$(val B cut-resumed-verdicts)" in "verified "*|"newer verified ") rv=0;; *) rv=1;; esac
	[ "$rv" = 0 ] && [ "$(num "$(val B cut-resumed-hm2)" 1)" = 0 ] && [ "$(num "$(val B pass-snap-deleted)" 0)" -ge 1 ]; check "power: the resumed pass verifies, or reads newer and the next pass verifies" $? "verdicts $(val B cut-resumed-verdicts)after a wait of $(val B cut-resumed-second-wait) s, keys kept by tid $(val B cut-resumed-kept-keys), HM2 lines after $(val B cut-resumed-hm2), deleted $(val B pass-snap-deleted), passes $(val B pass-snap-passes), no quorum $(val B pass-snap-noquorum), errors $(val B pass-errors) and $(val B pass-sync-errors), end after $(val B pass-end-seconds) s"
	[ "$(num "$(val A more-media-files)" 0)" = $(( 5 * (1 + $(num "$(val A more-media-snaps)" 0)) )) ] && [ "$(num "$(val B more-media-files)" 0)" = $(( 5 * (1 + $(num "$(val B more-media-snaps)" 0)) )) ] && [ "$(num "$(val B more-snap-deleted)" 0)" -ge 1 ] && [ "$(num "$(val B more-snap-unverified)" 9)" = "$nu" ]; check "power: five files written on the master after the resumed pass reach the slave by a later pass" $? "A $(val A more-media-files) beside $(val A more-media-snaps) snapshot(s), B $(val B more-media-files) beside $(val B more-media-snaps) after $(val B more-wait-seconds) s, deleted $(val B more-snap-deleted) more, unverified $(val B more-snap-unverified) of $nu"
	# A's fill is 306 files since the sparse file the seek reads (5aa5e193), the cut adds 5000 and the pass mode 5.
	[ "$fa" = 0 ] && [ "$fb" = 0 ] && [ "$nfa" = 5311 ] && [ "$nfpa" = "$nfa" ] && [ "$ndata" -gt 0 ] && cmp -s "$W/fp.a" "$W/fp.b" && [ "$sa" = 0 ] && [ "$sb" = 0 ] && [ "$(num "$(val A snap-link-left)" 9)" = "$nl" ]; check "power: both images clean, the slave's CL the master's entry for entry and block for block, and no snapshot of the pass left" $? "fsck A rc $fa B rc $fb; A $nfpa file entries of $nfa and $ndata data blocks, B $nfpb; $(diff "$W/fp.a" "$W/fp.b" | grep -c '^[<>]') lines differ; CL.h2sync-peer on A $sa, CL.h2sync-tgt on B $sb, A's left-by-the-link deletions $(val A snap-link-left) of $nl"
elif [ "$SEQ" = control ]; then
	# The sequence checks compiled out: the fault, placed as the cut's, is
	# taken, and the link stays up to B's unmount: no line of B's ending it,
	# no hangup, one pair, the cut call closed clean and a later call opened.
	# What B said is predicted per cell, late's from the two keys the relay
	# traced; the pass's verdict is printed.
	tr=$FIXDIR/wire-run-$stamp.trace
	ctr=$(sed -n "s/.* $FAULT t=[0-9]* call=\([0-9]*\) feeds=\([0-9]*\).*/\1 \2/p" "$tr" 2>/dev/null)
	cc=$(num "${ctr% *}" -1); cf=$(num "${ctr#* }" 0)
	cafter=$(awk -v c="$cc" '/ open t=/ { sub(/.*call=/, ""); if ($1 + 0 > c) n++ } END { print n + 0 }' "$tr" 2>/dev/null)
	ce=$(sed -n "s/.* close t=[0-9]* call=$cc feeds=[0-9]* error=\([0-9a-f]*\).*/\1/p" "$tr" 2>/dev/null | head -1)
	nh=$(grep -c '^hangup ' "$tr" 2>/dev/null); nbc=$(grep -c '^B connected ' "$tr" 2>/dev/null)
	inpass "$tr"; ip=$?
	[ "$(printf '%s\n' "$ctr" | grep -c .)" = 1 ] && [ "$cc" -ge "$CUTAT" ] && [ "$cf" -ge 2 ] && [ "$cf" -le 15 ] && [ "$(num "$(val B cut-mark-snap)" 0)" -ge 1 ] && [ "$ip" = 0 ] && [ "$(num "$(val B cut-refused-before)" 0)" -ge 1 ] && [ "$(num "$(val B cut-snap-before-go)" 1)" = 0 ] && [ "$(num "$(val B cut-root-rw-rc)" 1)" = 0 ]; check "control: the relay's $CUT fault falls inside the pass, in a scanall call from the ${CUTAT}th with 2 to 15 feeds" $? "call $cc of K $CUTAT with $cf feeds after $(val H fault-wait-ms) ms, $(num "$cafter" 0) calls opened after it, snapshots read before the mark $(val B cut-mark-snap), verdicts before B's HM2 line $hv, the next call $(num "$fgap" -) ms after it, verdicts before the mark $(val B cut-mark-verdicts); before the read-write remount (rc $(val B cut-root-rw-rc)) refusals $(val B cut-refused-before), snapshots $(val B cut-snap-before-go)"
	kc=$(sed -n 's/.* late-copy t=[0-9]* key=\([0-9a-f]*\).*/\1/p' "$tr" 2>/dev/null | head -1); kn=$(sed -n 's/.* late-new t=[0-9]* key=\([0-9a-f]*\).*/\1/p' "$tr" 2>/dev/null | head -1)
	case $CUT in
	loss) enp=0;;
	dup) enp=1;;
	# the copy is refused unless it is in the new call's range, and then
	# the call's own first feed unless its key is above the copy's
	# (hammer2_remote.c's feed loop); a call that feeds nothing of its own
	# leaves the copy its only frame
	late) kr=$(sed -n 's/.* late-copy t=[0-9]* key=[0-9a-f]* inrange=\([01]\).*/\1/p' "$tr" 2>/dev/null | head -1)
		lm=$(sed -n 's/.* msgid=\([0-9]*\) late-copy .*/\1/p' "$tr" 2>/dev/null | head -1)
		lf=$(awk -v m="msgid=$lm" '/ late-copy / { s = 1 } s && index($0, m " open ") { sub(/.*call=/, ""); c = $1 } c != "" && index($0, " close ") && index($0, " call=" c " ") { sub(/.*feeds=/, ""); print $1; exit }' "$tr" 2>/dev/null)
		if [ -z "$kc" ]; then enp=void; elif [ "$kr" != 1 ]; then enp=1; elif [ -n "$kn" ]; then [ "$(expr "x$kn" \> "x$kc")" = 1 ] && enp=0 || enp=1; elif [ "$lf" = 0 ]; then enp=0; else enp=void; fi;;
	esac
	if [ "$enp" = void ]; then
		VOID="late's copy met no scanall call after the fault, or that call's own feeds went unread (late-unspent $(grep -c '^late-unspent ' "$tr" 2>/dev/null), copy key ${kc:-none}, new key ${kn:-none}, the new call's feeds ${lf:-unread})"
	else
		[ "$(num "$(val B cut-up-notproxy)" -1)" = "$enp" ] && [ "$(num "$(val B cut-up-hm2)" -1)" = "$enp" ] && [ "$(num "$(val B cut-up-ending)" 1)" = 0 ] && [ "$(num "$(val B cut-up-detached)" 1)" = 0 ] && [ "$(val H fault-first)" = timeout ] && [ "$(num "$nh" 1)" = 0 ] && [ "$(num "$nbc" 0)" = 1 ] && [ "$ce" = 0 ] && [ "$(num "$cafter" 0)" -ge 1 ]; check "control: with the sequence checks off the $CUT fault is taken and the link stays up past it" $? "not a proxy $(val B cut-up-notproxy) of $enp, HM2 lines $(val B cut-up-hm2) ($(val B cut-up-hm2-text)), ending the link $(val B cut-up-ending), detached $(val B cut-up-detached), first $(val H fault-first) after $(val H fault-first-ms) ms, hangups $(num "$nh" 0), B's pairs $(num "$nbc" 0), the cut call's close error ${ce:-unread}, calls after $(num "$cafter" 0), keys copy ${kc:--} new ${kn:--}; verdict $(val B cut-up-verdict) after $(val B cut-up-seconds) s"
	fi
	# a fault the slave took leaves it unequal to the master under a verified
	# pass; printed, as the verdict is
	[ "$fa" = 0 ] && [ "$fb" = 0 ]; check "control: both volumes are clean by fsck_hammer2" $? "A rc $fa, B rc $fb; fingerprint lines only on A $(diff "$W/fp.a" "$W/fp.b" | grep -c '^<'), only on B $(diff "$W/fp.a" "$W/fp.b" | grep -c '^>')"
elif [ -n "$CUT" ]; then
	# Where the cut fell: in a scanall call from the Kth on, with 2 to 15
	# feeds, after the pass read its snapshot and before any verdict; under
	# disconnect the calls the relay counts after it on the next pair are
	# the upper bound, the pass having had more to scan.
	# A protocol cell's fault is its own trace line, read against the mark
	# written into B's log when the host saw it, since B's detach can follow
	# the fault by the 10 s wait; the disconnect is the cut line and the
	# relay's one disconnect, read against the detach.
	tr=$FIXDIR/wire-run-$stamp.trace
	fw=cut; sb4=cut-snap-before; ip=0; hv=-; fgap=-
	if [ "$PROTO" = 1 ]; then fw=$FAULT sb4=cut-mark-snap; inpass "$tr"; ip=$?; else [ "$(num "$(val B cut-verdicts-before)" 1)" = 0 ] || ip=1; fi
	ccut=$(sed -n "s/.* $fw t=[0-9]* call=\([0-9]*\) feeds=\([0-9]*\).*/\1 \2/p" "$tr" 2>/dev/null)
	cc=$(num "${ccut% *}" -1); cf=$(num "${ccut#* }" 0)
	cafter=$(awk -v c="$cc" '/ open t=/ { sub(/.*call=/, ""); if ($1 + 0 > c) n++ } END { print n + 0 }' "$tr" 2>/dev/null)
	ndisc=$(grep -c '^disconnect ' "$tr" 2>/dev/null); nd=1; [ "$PROTO" = 1 ] && nd=0
	[ "$(printf '%s\n' "$ccut" | grep -c .)" = 1 ] && [ "$cc" -ge "$CUTAT" ] && [ "$cf" -ge 2 ] && [ "$cf" -le 15 ] && [ "$(num "$ndisc" 9)" = "$nd" ] && { [ "$CUT" = control ] || [ "$(num "$cafter" 0)" -ge 1 ]; } && [ "$(num "$(val B $sb4)" 0)" -ge 1 ] && [ "$ip" = 0 ] && [ "$(num "$(val B cut-refused-before)" 0)" -ge 1 ] && [ "$(num "$(val B cut-snap-before-go)" 1)" = 0 ] && [ "$(num "$(val B cut-root-rw-rc)" 1)" = 0 ]; check "cut: the relay's $FAULT falls inside the pass, in a scanall call from the ${CUTAT}th with chains still to feed" $? "call $cc of K $CUTAT with $cf feeds, $(num "$cafter" 0) calls after it, disconnects $(num "$ndisc" 0), snapshots read before $(val B $sb4), verdicts between $(val B cut-verdicts-before) (B's HM2 line $hv, the next call $fgap ms after it, the mark $(val B cut-mark-verdicts)); before the read-write remount (rc $(val B cut-root-rw-rc)) refusals $(val B cut-refused-before), snapshots $(val B cut-snap-before-go)"
	# A protocol cell ends the link on B with the one line its check prints,
	# so B's reader ends the pair and no hangup follows; trail's copy may
	# instead find its state gone and do nothing, outcome (a), which only
	# the hangup ends. Late's copy meeting no later scanall call makes the
	# run void.
	pa=0; pv=0
	if [ "$PROTO" = 1 ]; then
		case $CUT in
		loss|reorder) el='peer closed a reply short, ending the link';;
		dup) el='peer sent a feed out of sequence, ending the link';;
		late) el="peer sent another call's feed, ending the link";;
		trail) el='peer sent a frame after its reply closed, ending the link';;
		withdraw) el='no line: the link stays up';;
		esac
		nh=$(grep -c '^hangup ' "$tr" 2>/dev/null)
		bk=$FIXDIR/wire-run-$stamp-b.klog
		nk=$(num "$(grep -c 'BUG: KASAN' "$bk" 2>/dev/null)" -1)
		nkr=$(awk '/BUG: KASAN/ { r = 1 } r && /hammer2_rcall_reply/ { n++; r = 0 } /Allocated by task|Freed by task|The buggy address|=====/ { r = 0 } END { print n + 0 }' "$bk" 2>/dev/null)
		nkr=$(num "$nkr" -1); np=$(num "$(grep -c 'not a proxy' "$bk" 2>/dev/null)" -1)
		if [ "$(val B cut-hm2-text)" = "$el;" ] && [ "$(val H fault-first)" = eof ] && [ "$(num "$nh" 1)" = 0 ]; then to=closed
		elif [ "$CUT" = trail ] && [ "$(num "$(val B cut-hm2)" 1)" = 0 ] && [ "$(val H fault-first)" = timeout ] && [ "$(num "$nh" 0)" = 1 ]; then to=silent; pa=1
		elif [ "$CUT" = withdraw ] && [ "$(num "$(val B cut-hm2)" 1)" = 0 ] && [ "$(val H fault-first)" = timeout ] && [ "$(num "$nh" 0)" = 1 ]; then to=withdrawn; pa=1
		else to=other; fi
		# B's pings A answered between the withdrawal and the relay's hangup:
		# the link up while the element left
		wp=$(awk '/ withdraw t=/ { s = 1; next } /^hangup / { exit } !s || !/ deliver / { next } { c = m = ""; for (i = 2; i <= NF; i++) { if ($i ~ /^cmd=/) c = substr($i, 5); else if ($i ~ /^msgid=/) m = substr($i, 7) } }
		    /^B>A / && substr(c, 3, 4) == "0001" && substr(c, 1, 1) ~ /^[cd]$/ { p[m] = 1 }
		    /^A>B / && substr(c, 1, 1) ~ /^[ef]$/ && (m in p) { n++; delete p[m] } END { print n + 0 }' "$tr" 2>/dev/null)
		# A silent copy leaves the pass running through the wait, and a
		# pass that verifies there deletes the source by its own path: A
		# has no snapshot left for the link, and with the master idle no
		# pass after the dial need print a verdict.
		[ "$pa" = 1 ] && [ "$(num "$(val B cut-verified)" 0)" = 1 ] && pv=1
		[ "$CUT" = trail ] && echo "  trail-outcome $to"
		if [ "$CUT" = late ] && grep -q '^late-unspent ' "$tr" 2>/dev/null; then
			VOID="late's copy met no scanall call after the fault before the pair ended"
		elif [ "$CUT" = withdraw ]; then
			[ "$to" = withdrawn ] && [ "$(num "$(val B cut-live-detached)" 0)" = 1 ] && [ "$(val B cut-live-why | sed 's/ *$//')" = "span deleted" ] && [ "$(num "$(val B cut-live-rxspan-del)" 0)" = 1 ] && [ "$(num "$(val B cut-live-ending)" 1)" = 0 ] && [ "$(grep -c ' withdraw-answer t=' "$tr" 2>/dev/null)" = 1 ] && [ "$(num "$wp" 0)" -ge 1 ] && [ "$nk" = 0 ]; check "withdraw: A's span withdrawn with the link up detaches B's element by the span's deletion, and the link stays up until the relay ends it" $? "outcome $to: detached $(val B cut-live-detached) by $(val B cut-live-why)with the link up, -RXSPAN $(val B cut-live-rxspan-del), ending the link $(val B cut-live-ending), B's answer dropped $(grep -c ' withdraw-answer t=' "$tr" 2>/dev/null), B's pings answered after it $(num "$wp" 0), no quorum by then $(val B cut-live-noquorum), first $(val H fault-first) after $(val H fault-first-ms) ms, hangups $(num "$nh" 0), KASAN reports $nk"
		elif [ "$CLOSEWAIT" = control ]; then
			[ "$(num "$(val B cut-oops-rcall)" 0)" -ge 1 ] && [ "$(num "$(val B cut-closewait)" 0)" -ge 1 ]; check "control: with the closed-call test removed the frame after the close faults B in hammer2_rcall_reply" $? "faults $(val B cut-oops), in hammer2_rcall_reply $(val B cut-oops-rcall), the hold's line $(val B cut-closewait)"
		elif [ "$CLOSEWAIT" = 1 ]; then
			[ "$to" = closed ] && [ "$(num "$(val B cut-closewait)" 0)" -ge 1 ] && [ "$nk" = 0 ] && [ "$np" = 0 ]; check "trail: with the writer held, the copy finds its state and B ends the link with the closed-call line" $? "outcome $to: the hold's line $(val B cut-closewait), HM2 lines $(val B cut-hm2) ($(val B cut-hm2-text)), first $(val H fault-first) after $(val H fault-first-ms) ms, hangups $(num "$nh" 0), not a proxy $np, KASAN reports $nk of which in hammer2_rcall_reply $nkr"
		else
			[ "$to" != other ] && [ "$nk" = 0 ] && [ "$np" = 0 ]; check "$CUT: B ends the link at the fault with the one line its check prints$([ "$CUT" = trail ] && echo ", or the copy does nothing and the relay hangs the pair up")" $? "outcome $to: HM2 lines $(val B cut-hm2) ($(val B cut-hm2-text)) of \"$el\", first $(val H fault-first) after $(val H fault-first-ms) ms, hangups $(num "$nh" 0), not a proxy $np, KASAN reports $nk of which in hammer2_rcall_reply $nkr, late keys $(sed -n 's/.* late-\(copy\|new\) t=[0-9]* key=/\1 /p' "$tr" 2>/dev/null | tr '\n' ' ')"
		fi
	fi
	# The link's end on B: the span's deletion detaches the slot, the call
	# in flight ends not connected, the pass unverified, its target kept,
	# and every pass in the gap finds no quorum. Under trail the copy can
	# end the link between calls with none in flight, and then the pass's
	# own ENOTCONN (0x00080000) is the reading.
	[ "$(num "$(val B cut-detached)" 0)" = 1 ] && [ "$(val B cut-detached-why | sed 's/ *$//')" = "span deleted" ] && { [ "$pa" = 1 ] || { { [ "$(num "$(val B cut-scanall-notconn)" 0)" -ge 1 ] || { [ "$CUT" = trail ] && [ "$(val B cut-unverified-line | sed 's/.* error //; s/ *$//')" = 524288 ]; }; } &&[ "$(num "$(val B cut-unverified)" 0)" = 1 ] && [ "$(num "$(val B cut-verified)" 1)" = 0 ] && [ "$(num "$(val B cut-other-verdicts)" 1)" = 0 ] && [ "$(num "$(val B cut-target-taken)" 0)" = 1 ] && [ "$(num "$(val B cut-target-kept)" 1)" = 0 ] && [ "$(num "$(val B cut-noquorum)" 0)" -ge 1 ]; }; } && { [ "$CUT" != withdraw ] || [ "$(num "$(val B cut-noquorum)" 0)" -ge 1 ]; } && [ "$(num "$(val B cut-gap-ms)" 0)" -ge 6000 ]; check "cut: B detaches by the span's deletion, the pass ends unverified with its target kept, and the gap finds no quorum" $? "detached $(val B cut-detached) by $(val B cut-detached-why)after $(val B cut-detach-seconds) s, scanall ended ENOTCONN $(val B cut-scanall-notconn), verdicts unverified $(val B cut-unverified) ($(val B cut-unverified-line)) verified $(val B cut-verified) other $(val B cut-other-verdicts), target taken $(val B cut-target-taken) kept $(val B cut-target-kept), no quorum $(val B cut-noquorum) in $(val B cut-gap-ms) ms, source deletions refused $(val B cut-delete-errors)"
	# Neither kernel says HM2 at a link the relay ended; A keeps the link's
	# snapshot until its next connection's end.
	{ [ "$PROTO" = 1 ] || [ "$(num "$(val B cut-hm2)" 1)" = 0 ]; } && [ "$(num "$(val A cut-peer-hm2)" 1)" = 0 ] && [ "$(num "$(val A cut-link-left)" 1)" = 0 ]; check "cut: no HM2 line on A$([ "$PROTO" = 1 ] || echo " or B"), and A keeps the link's snapshot past the cut" $? "B $(val B cut-hm2), A $(val A cut-peer-hm2) HM2 lines, A's left-by-the-link deletions $(val A cut-link-left)"
	sa=$("$HAMMER2" -v show "$FIXDIR/wire-a.img" 2>/dev/null | grep -c 'filename "CL.h2sync-peer[0-9]*"'); sb=$("$HAMMER2" -v show "$FIXDIR/wire-b.img" 2>/dev/null | grep -c 'filename "CL.h2sync-tgt"')
	[ "$fa" = 0 ] && [ "$fb" = 0 ]; check "cut: both volumes are clean by fsck_hammer2" $? "A rc $fa, B rc $fb"
	if [ "$CUT" = control ]; then
		# No dial: the slave stays short of the master, its target listed,
		# and A deletes the link's snapshot at its own unmount.
		[ "$nfa" -ge 300 ] && [ "$nfpb" -lt "$nfpa" ] && [ "$sb" = 1 ] && [ "$(num "$(val A snap-link-left)" 0)" = 1 ]; check "control: with no dial after the cut the slave stays short of the master and keeps its target" $? "file entries A $nfpa B $nfpb, CL.h2sync-tgt on B $sb, A's left-by-the-link deletions at its unmount $(val A snap-link-left), CL.h2sync-peer on A $sa"
	else
		[ "$(num "$(val A cut-link-left-after)" 0)" = $((1 - pv)) ] && [ "$(num "$(val A cut-peer-hm2-after)" 1)" = 0 ] && [ "$(num "$(val B cut-threads-before)" 1)" = 0 ] && [ "$(num "$(val B cut-dial-rc)" 1)" = 0 ] && [ "$(num "$(val B cut-registered)" 0)" = 2 ]; check "cut: A deletes the link's snapshot at its dial, and B dials again and registers A's root a second time" $? "A's deletions $(val A cut-link-left-after), A's HM2 lines $(val A cut-peer-hm2-after), B's threads before $(val B cut-threads-before), B rc $(val B cut-dial-rc), registered $(val B cut-registered)"
		{ [ "$(val B cut-resumed-verdict)" = verified ] || { [ "$pv" = 1 ] && [ -z "$(val B cut-resumed-verdict)" ]; }; } && { [ "$pa" = 1 ] || [ "$(num "$(val B cut-resumed-target)" 1)" = 0 ]; } && [ "$(num "$(val B cut-resumed-hm2)" 1)" = 0 ] && [ "$(num "$(val B pass-media-files)" 0)" -ge 300 ] && [ "$(num "$(val B pass-snap-deleted)" 0)" -ge 1 ]; rc=$?
		lbl="cut: the first pass after the dial verifies on the target the cut pass took"
		[ "$pv" = 1 ] && lbl="cut: the cut pass verified inside the relay's wait and deleted its own target"
		check "$lbl" $rc "resumed verdict $(val B cut-resumed-verdict), targets taken after $(val B cut-resumed-target), HM2 lines after $(val B cut-resumed-hm2), $(val B pass-media-files) of A's files on B's media, deleted $(val B pass-snap-deleted), passes $(val B pass-snap-passes), no quorum $(val B pass-snap-noquorum), errors $(val B pass-errors) and $(val B pass-sync-errors)"
		[ "$(num "$(val A more-media-files)" 0)" = $(( 5 * (1 + $(num "$(val A more-media-snaps)" 0)) )) ] && [ "$(num "$(val B more-media-files)" 0)" = $(( 5 * (1 + $(num "$(val B more-media-snaps)" 0)) )) ] && [ "$(num "$(val B more-snap-deleted)" 0)" -ge 1 ] && { [ "$pa" = 1 ] || [ "$(num "$(val B more-snap-unverified)" 0)" = 1 ]; }; check "cut: five files written on the master after the resumed pass reach the slave by a later pass" $? "A $(val A more-media-files) beside $(val A more-media-snaps) snapshot(s), B $(val B more-media-files) beside $(val B more-media-snaps) after $(val B more-wait-seconds) s, deleted $(val B more-snap-deleted) more, unverified $(val B more-snap-unverified) in all"
		[ "$nfa" -ge 300 ] && [ "$nfpa" = "$nfa" ] && [ "$ndata" -gt 0 ] && cmp -s "$W/fp.a" "$W/fp.b" && [ "$sa" = 0 ] && [ "$sb" = 0 ] && [ "$(num "$(val A snap-link-left)" 0)" = $((1 - pv)) ]; check "cut: the slave's CL matches the master's on the media and neither image holds a snapshot of the pass" $? "A $nfpa file entries and $ndata data blocks, B $nfpb; $(diff "$W/fp.a" "$W/fp.b" | grep -c '^[<>]') lines differ; CL.h2sync-peer on A $sa, CL.h2sync-tgt on B $sb, A's left-by-the-link deletions $(val A snap-link-left)"
	fi
elif [ "$PASSREFUSE" = control ]; then
	# The refusal off: the live pass writes the device opened read-only,
	# with no line saying so, and B's image holds A's file entries. The
	# image is the reading: the guest's own show of the device read none
	# of them in 180 s (ctl-kasan-passrefuse-ctl.log), so it is printed
	# beside and not judged.
	[ "$(num "$(val B root-ro)" 0)" = 1 ] && [ "$(num "$(val B sync-snapshot)" 1)" = 0 ] && [ "$(num "$(val B first-refused-lines)" 1)" = 0 ] && [ "$nfa" -ge 300 ] && [ "$nfpb" = "$nfpa" ]; check "control: with the pass's refusal off the live pass writes B's read-only device silently" $? "device read-only $(val B root-ro), refusal lines $(val B first-refused-lines), $(val B first-media-files) of A's files on B's media after $(val B first-wait-seconds) s, file entries A $nfpa B $nfpb by fingerprint, $(diff "$W/fp.a" "$W/fp.b" | grep -c '^[<>]') lines differ, fsck A rc $fa B rc $fb"
elif [ "$SNAPROUTE" = control ]; then
	# The routing off: the snapshot of the remote master runs the local
	# body on the connection device, which refuses the block it would
	# create; the pass takes no snapshot and copies nothing.
	[ "$(num "$(val B first-snap-eopnotsupp)" 0)" -ge 1 ] && [ "$(num "$(val B first-snap-eopnotsupp)" 0)" = "$(num "$(val B first-snap-errors)" 0)" ] && [ "$(num "$(val B first-remote-snaps)" 1)" = 0 ] && [ "$(num "$(val B first-media-files)" 1)" = 0 ]; check "control: with the snapshot's routing off the pass's snapshot reaches the connection device and is refused before the body" $? "snapshot errors $(val B first-snap-errors) of which EOPNOTSUPP $(val B first-snap-eopnotsupp), remote snapshots $(val B first-remote-snaps), $(val B first-media-files) files on B's media after $(val B first-wait-seconds) s"
elif [ "$ROGATE" = 0 ]; then
	# (under the gate's control CL is writable after its remount, and the
	# live pass fills the slave; its control check reads that)
	[ "$(num "$(val B pass-refused)" 0)" -ge 1 ] && [ "$(num "$(val B slave-show-rc)" 1)" = 0 ] && [ "$(num "$(val B slave-cl)" 0)" -ge 1 ] && [ "$(num "$(val B slave-show-failed)" 1)" = 0 ] && [ "$(num "$(val B slave-files)" 1)" = 0 ] && [ "$(num "$(val A media-files)" 0)" -ge 300 ]; check "remote: B's pass refuses its read-only device and the slave copies nothing" $? "refusal lines $(val B pass-refused), slave files $(val B slave-files) by $(val B utility)'s show rc $(val B slave-show-rc) reaching CL's root $(val B slave-cl) with $(val B slave-show-failed) failed reads, the pattern matching $(val A media-files) on A's media"
fi
# The file is on A alone, so no block has an address on B: every extent
# says so rather than reporting the 0 no local element supplied. After
# the pass the slave holds the block, and the address is the slave's,
# the local chain the check matched to the remote focus.
fx=$(num "$(val B fiemap-extents)" 0)
if [ "$STALE" = 1 ]; then
	# The slave's copy of the first block is older than the master's, so
	# the check leaves it out of the quorum and bmap has no local address
	# for that block; every other block, and every block of a file A left
	# alone, is the slave's own.
	[ "$(num "$(val B fiemap-rc)" 1)" = 0 ] && [ "$fx" -ge 2 ] && [ "$(num "$(val B fiemap-unknown)" 0)" = 1 ] && [ "$(num "$(val B fiemap-first-unknown)" 0)" = 1 ]; check "stale: fiemap of the rewritten file has no address for the block the slave holds stale and the slave's own for the rest" $? "rc $(val B fiemap-rc), $fx extent(s), $(val B fiemap-unknown) unknown_loc of which at logical 0 $(val B fiemap-first-unknown)"
	[ "$(num "$(val B fiemap2-rc)" 1)" = 0 ] && [ "$(num "$(val B fiemap2-extents)" 0)" -ge 1 ] && [ "$(num "$(val B fiemap2-unknown)" 1)" = 0 ]; check "stale: fiemap of a file A left alone reports the slave's own address for every block" $? "rc $(val B fiemap2-rc), $(val B fiemap2-extents) extent(s), $(val B fiemap2-unknown) unknown_loc"
elif [ "$WRITTEN" = 1 ]; then
	[ "$LINKLOST" = 1 ] || { [ "$(num "$(val B fiemap-rc)" 1)" = 0 ] && [ "$fx" -ge 1 ] && [ "$(num "$(val B fiemap-unknown)" 1)" = 0 ]; check "pass: fiemap of a 512 KiB file reports the slave's own address once the pass has written it" $? "rc $(val B fiemap-rc), $fx extent(s), $(val B fiemap-unknown) unknown_loc"; }
else
[ "$LINKLOST" = 1 ] || { [ "$(num "$(val B fiemap-rc)" 1)" = 0 ] && [ "$fx" -ge 1 ] && [ "$(num "$(val B fiemap-unknown)" 0)" = "$fx" ]; check "remote: fiemap of a 512 KiB file runs a scanall over the wire and claims no address" $? "rc $(val B fiemap-rc), $fx extent(s), $(val B fiemap-unknown) unknown_loc"; }
[ "$LINKLOST" = 1 ] || { [ "$(val B seek-wire)" = "65536 524288 589824 ENXIO" ]; check "remote: SEEK_HOLE and SEEK_DATA on a sparse file over the wire answer its layout" $? "answers $(val B seek-wire), want 65536 524288 589824 ENXIO"; }
# The seek's and the map's scanalls ask NODATA; A's server says so on each
# serve, and one that honours it ships no data. Every scanall A serves for
# the sparse file (the seek's four) and for the 512 KiB file (fiemap's)
# is counted, NODATA or not, so a seek or a map that stopped asking, an
# older server, or one ignoring the flag each fails it.
ndserve() {	# ndserve <inum>: scanall serves of that inode, then those not NODATA at bytes=0
	h=$(printf 'inum=%016x ' "$(num "$1" 0)")
	t=$(grep 'H2 SERVE scanall' "$FIXDIR/wire-run-$stamp-a.klog" 2>/dev/null | grep -c "$h")
	o=$(grep 'H2 SERVE scanall' "$FIXDIR/wire-run-$stamp-a.klog" 2>/dev/null | grep "$h" | grep -v ' bytes=0 .* nodata ' | grep -c .)
	echo "$t $o"
}
read -r nds ndso <<EOF
$(ndserve "$(val B inum-sparse)")
EOF
read -r ndm ndmo <<EOF
$(ndserve "$(val B inum-big)")
EOF
[ "$LINKLOST" = 1 ] || { [ "$(num "$nds" 0)" -ge 4 ] && [ "$(num "$ndm" 0)" -ge 1 ] && [ "$(num "$ndso" 1)" = 0 ] && [ "$(num "$ndmo" 1)" = 0 ]; check "remote: A serves the seek's and the map's scanalls without their data" $? "sparse file $nds serve(s), $ndso not NODATA at 0 bytes; 512 KiB file $ndm, $ndmo"; }
fi
if [ "$RETYPE" = 1 ]; then
	rt=$(grep -c ' retype ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$rt" 0)" = 1 ] && [ "$(num "$(val B log-not-proxy)" 0)" = 1 ] && [ "$(num "$(val B log-not-proxy-scanall)" 0)" = 1 ] && [ "$(num "$(val B log-scanall-notconn)" 0)" -ge 1 ] && [ "$(num "$(val B log-peer-sent)" 1)" = 0 ] && [ "$(num "$(val B pass-snap-unverified)" 0)" = 1 ]; check "control: a directory entry a scanall feeds as a data block passes the CRCs and B's pass refuses it" $? "retype lines $(num "$rt" 0), not-proxy $(val B log-not-proxy) of which scanall $(val B log-not-proxy-scanall), scanall ended ENOTCONN $(val B log-scanall-notconn), peer-sent $(val B log-peer-sent), unverified passes $(val B pass-snap-unverified) ($(val B pass-unverified-first)), pass errors $(val B pass-errors) and $(val B pass-sync-errors)"
fi
if [ "$RETYPE" = 2 ]; then
	rt=$(grep -c ' retype ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$rt" 0)" = 1 ] && [ "$(num "$(val B log-not-proxy-scanall)" 0)" = 1 ] && [ "$(num "$(val B log-scanall-notconn)" 0)" -ge 1 ] && [ "$(num "$(val B more-snap-unverified)" 0)" = 1 ]; check "control: a range record a pruned scan feeds as a data block passes the CRCs and B's pass refuses it" $? "retype lines $(num "$rt" 0), scanall not-proxy $(val B log-not-proxy-scanall), scanall ended ENOTCONN $(val B log-scanall-notconn), unverified passes $(val B more-snap-unverified)"
	g1=$(val B prune-adopted)
	case "$(val B prune-after-unverified)" in "eligible "*" last ${g1:-none}") true;; *) false;; esac; check "control: the refusal ends the call and not the link, and the pass after it prunes again below the generation adopted before it" $? "$(val B prune-after-unverified); adopted ${g1:-unread}"
fi
if [ "$PRUNE" != 0 ]; then
	pl=$(num "$(val B prune-lines)" 0); pe=$(num "$(val B prune-eligible)" 0); pp=$(num "$(val B prune-pruning)" 0); po=$(num "$(val B prune-off)" 0)
	rf=$(num "$(val B ranges-snap-fed)" -1); rk=$(num "$(val B ranges-snap-skipped)" -2); rl=$(num "$(val B ranges-live-fed)" 1)
	pr=$(num "$(val A peer-refused)" -1); pm=$(num "$(val B prune-remote)" -1)
	pd="prune lines $pl, eligible $pe of which told not to $po, pruning $pp, remote veto $pm; ranges fed $rf skipped $rk on snapshot passes, $rl on live; A refused $pr threshold(s); first: $(val B prune-first)"
	[ "$(val B sync-prune)" = 1 ] && [ "$pl" -ge 2 ] && [ "$rl" = 0 ]; check "prune: B runs with sync_prune set, every snapshot pass prints its prune line and no live pass is fed a range" $? "$pd"
	case "$(val B prune-first)" in "unpruned "*" last 0000000000000000") true;; *) false;; esac; check "prune: the first pass is unpruned, with no generation adopted" $? "$(val B prune-first)"
	# The premise of the next: the live pass the first pass's stamp brings
	# had run before the more set was written, so a snapshot pass carries it.
	[ "$(num "$(val B prune-idle-wait)" 300)" -lt 300 ]; check "prune: B's idle stamp ran before the more set was written" $? "roots equal after $(val B prune-idle-wait) s of a 300 s bound"
	# Five files and their directory, at least one key each.
	[ "$(num "$(val B prune-more-acted)" 0)" -ge 5 ]; check "prune: the snapshot passes after it carry the more set, at least one key a file" $? "round 1 acted $(val B prune-more-acted) over $(val B prune-more-passes) pass(es) begun after the stamp"
	case $PRUNE in
	1)	[ "$pp" -ge 1 ] && [ "$pp" = $((pe - po)) ] && [ "$rf" -gt 0 ] && [ "$rf" = "$rk" ] && [ "$pr" = 0 ]
		check "prune: the more pass prunes below the candidate A sent, A feeds range records and B skips every one" $? "$pd"
		set -- $(val B prune-audit)
		[ "$(val B sync-prune-k)" = 1 ] && [ "$(num "$1" 0)" -ge 1 ] && [ "$(num "$2" 1)" = 0 ] && [ "$(num "$3" 1)" = 0 ] && [ "$(num "$4" 1)" = 0 ] && [ "$(num "$5" 1)" = 0 ]
		check "prune: with sync_prune_k 1 every pass that prunes to its verdict is audited over the link, and no audit finds a difference" $? "sync_prune_k $(val B sync-prune-k); audits clean ${1:-none}, void ${2:-none}, unread ${3:-none}; missed ${4:-none}; pruned verifications kept ${5:-none}";;
	veto)	[ "$(num "$(val A hook-taken)" 0)" = 1 ] && [ "$pm" -ge 1 ]
		check "prune: A's queue leg refuses the hooked snapshot's candidate, and B's pass reads the remote veto" $? "hook taken $(val A hook-taken); $pd";;
	forged)	[ "$pp" -ge 1 ] && [ "$pr" -ge 1 ] && [ "$rf" = 0 ]
		check "prune: A refuses a threshold it never sent and scans whole, feeding no range" $? "$pd";;
	old*)	[ "$pp" = 0 ] && [ "$rf" = 0 ]
		check "prune: a pair with one side built before the wire carried the candidate prunes nothing" $? "$pd";;
	esac
fi
if [ "$SNAPROOT" = 1 ]; then
	rn=$(grep -c ' rename-snaproot ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$rn" 0)" = 1 ] && [ "$(num "$(val B pass-snap-notwant)" 0)" = 1 ] && [ "$(num "$(val B pass-snap-einval)" 0)" = 1 ] && [ "$(num "$(val B pass-snap-verified)" 0)" -ge 1 ]; check "control: a SNAPSHOT's root fed under another name, its CRCs and check good, is refused by B's name test and a later pass verifies" $? "rename lines $(num "$rn" 0), fed-a-root lines $(val B pass-snap-notwant), snapshot EINVAL lines $(val B pass-snap-einval), passes verified $(val B pass-snap-verified)"
fi
if [ "$REKEY" = 1 ] || [ "$STRIP" = 1 ]; then
	kw=rekey; what="a data feed moved off its key passes the CRCs and B refuses it"
	[ "$STRIP" = 1 ] && { kw=strip; what="a data feed of a bmap with its data dropped passes the CRCs and B refuses it"; }
	rk=$(grep -c " $kw " "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$rk" 0)" = 1 ] && [ "$(num "$(val B log-not-proxy)" 0)" = 1 ] && [ "$(num "$(val B log-not-proxy-bmap)" 0)" = 1 ] && [ -n "$(sums A sum)" ] && [ "$(sums A sum)" = "$(sums B sum)" ] && [ "$(sums A sum)" = "$(sums B cold)" ] && [ "$(num "$(val B log-peer-sent)" 1)" = 0 ] && [ "$(num "$(val B log-bmap-notconn)" 0)" -ge 1 ]; check "control: $what" $? "$kw lines $(num "$rk" 0), bmap ended ENOTCONN $(val B log-bmap-notconn), not-proxy $(val B log-not-proxy) of which bmap $(val B log-not-proxy-bmap), peer-sent $(val B log-peer-sent), fiemap $(val B fiemap-extents) extent(s) $(val B fiemap-unknown) unknown_loc, $(sums B sum | grep -c .) warm and $(sums B cold | grep -c .) cold of $(sums A sum | grep -c .) equal"
else
# under STALE A's digest of the rewritten file is the one taken after it
asums() { if [ "$STALE" = 1 ]; then sums A sum | sed "s|^\./big\.bin .*|$(val A stalesum)|" | sort; else sums A sum; fi; }
[ "$SEEKTIME" = 0 ] || [ "$LINKLOST" = 1 ] || { sd=$(val B seekdense-hole); [ "$(val A seekdense-size)" = 1073741824 ] && [ "$(printf '%s\n' "$sd" | sed -n 's/.* right \([0-9]*\) size 1073741824$/\1/p')" = 3 ]; check "seektime: SEEK_HOLE at 0 on a 1 GiB file over the wire answers its size" $? "A wrote $(val A seekdense-size), B: $sd"; }
[ "$STALE" = 0 ] || { [ "$(num "$(val A stale-write-rc)" 1)" = 0 ] && [ -n "$(val A stalesum)" ] && [ "$(val A stalesum)" != "$(sums A sum | grep '^\./big\.bin ')" ]; check "stale: A's rewrite of the file's first block changed its digest" $? "dd rc $(val A stale-write-rc), $(sums A sum | grep '^\./big\.bin ' | cut -c1-28) then $(val A stalesum | cut -c1-28)"; }
[ "$LINKLOST" = 1 ] || { [ -n "$(asums)" ] && [ "$(asums)" = "$(sums B sum)" ]; check "remote: every file's digest on B equals A's" $? "$(sums B sum | grep -c .) of $(asums | grep -c .) equal by sha256, blocks read in folios larger than the block A $(val A io-large-folios) B $(val B io-large-folios)"; }
[ "$LINKLOST" = 1 ] || { [ -n "$(asums)" ] && [ "$(asums)" = "$(sums B cold)" ]; check "remote: the same digests after B drops its caches" $? "$(sums B cold | grep -c .) read cold, cpu0 $(val B digest-irqs-before) then $(val B digest-irqs-after)"; }
fi
# B's snapshot passes, each read from its begin line to its end line in
# B's kernel log as cluster-sync.sh's tree arm reads a change: root scans
# from key 0, resumed segments, narrowed scans and unparsed START_SCAN
# lines, stamps alone, verify rounds, narrowed rounds and the keys they
# name, round 1's acted count, detach verdicts, the verdict and the
# reasons a round was carried. A run whose log holds no bracketed pass
# fails rather than passing every per-pass check on nothing. The snapshot
# routing control sets PASS but refuses every pass's snapshot, so no pass
# ends there; its own check reads that.
if [ "$PASS" = 1 ] && [ "$SNAPROUTE" != control ]; then
	bk=$FIXDIR/wire-run-$stamp-b.klog
	pv=$(awk '/syncsnap: begin clindex/ { p++; f = r = n = s = m = rd = nr = k = a1 = dt = 0; v = "none"; c = ""; in_p = 1; next }
	    !in_p { next }
	    /START_SCAN/ { if ($(NF - 1) != "beg" || $(NF - 3) != "end") m++; else if ($(NF - 2) !~ /^f+$/) n++; else if ($NF ~ /^0+$/) f++; else r++ }
	    /root stamp without a rescan/ { s++ }
	    /syncsnap: verify clindex/ { rd++; for (i = 1; i < NF; i++) if ($i == "round" && $(i + 1) == 1) for (j = i; j < NF; j++) if ($j == "acted") a1 = $(j + 1) }
	    /syncsnap: narrowed clindex/ { nr++; k += $NF }
	    /syncsnap: carried round clindex/ { x = $0; sub(/.*: /, "", x); gsub(/ /, "_", x); c = c x "," }
	    /syncsnap: detached clindex/ { dt++ }
	    /syncsnap: verified clindex/ { v = "verified" }
	    /syncsnap: end clindex/ { print "pass", p, f, r, n, s, m, rd, nr, k, a1, dt, v, (c == "" ? "-" : c); in_p = 0 }' "$bk" 2>/dev/null)
	np=$(printf '%s\n' "$pv" | grep -c '^pass ')
	printf '%s\n' "$pv" | grep '^pass ' | while read -r _ p f r n s m rd nr k a1 dt v c; do
		echo "  read  B pass $p: $f from key 0, $r resumed, $n narrowed scan(s) for $k key(s) in $nr of $rd round(s), $s stamp(s) alone, round 1 acted $a1, $v, carried for $c"
	done
	um=$(printf '%s\n' "$pv" | awk '/^pass / { m += $7 } END { print m + 0 }')
	[ "$np" -ge 1 ] && [ "$um" = 0 ]; check "B: every snapshot pass is read from its begin to its end, with every root scan's start key" $? "$np pass(es), $um START_SCAN line(s) without beg"
	# A narrowed round scans each key it names once.
	nb=$(printf '%s\n' "$pv" | awk '/^pass / && $5 != $10 { b = b $2 " " } END { print b }')
	nbr=${nb:+pass(es) $nb}
	[ "$np" -ge 1 ] && [ -z "$nb" ]; check "B: every narrowed round scans each key it names" $? "${nbr:-every pass}"
	if [ -n "$WALKS" ]; then
		[ "$(val B sync-walks)" = "$WALKS" ]; check "B: the module runs with the sync_walks asked for" $? "$(val B sync-walks) of $WALKS"
	fi
	if [ "$WALKS" = 0 ]; then
		cw=$(printf '%s\n' "$pv" | awk '/^pass / { r += $4; n += $5; s += $6 } END { print r + 0, s + 0, n + 0 }')
		[ "$cw" = "0 0 0" ]; check "B: the carried pass takes no stamp alone, resumes no scan and narrows no round" $? "${cw% * *} resumed, $(echo "$cw" | cut -d' ' -f2) alone, ${cw##* } narrowed"
	else
		# Under sync_walks 1 each round not narrowed makes one scan from key
		# 0, resumed segments and the stamp alone replacing the rescans; read
		# on verified passes, since a pass the link cut mid-round has a scan
		# with no round line after it.
		wb=$(printf '%s\n' "$pv" | awk '/^pass / && $13 == "verified" && $3 != $8 - $9 { b = b $2 " " } END { print b }')
		nv=$(printf '%s\n' "$pv" | grep -c ' verified ')
		# A run that leaves the link down verifies nothing, so the floor of
		# one verified pass holds only where the link is left up or redialed.
		if [ "$LINKLOST" = 1 ]; then nvmin=0; else nvmin=1; fi
		[ "$nv" -ge $nvmin ] && [ -z "$wb" ]; check "B: every verified pass makes one scan from key 0 a round not narrowed" $? "$nv verified${wb:+, not so in pass(es) $wb}"
	fi
	if [ -z "$CUT" ]; then
		nd=$(printf '%s\n' "$pv" | awk '/^pass / { d += $12 } END { print d + 0 }')
		[ "$nd" = 0 ]; check "B: no pass ends detached on a link left up" $? "$nd"
	fi
	# The more pass, the last verified one that acted in round 1: five
	# files and their directory, within the key set, so its second round
	# is narrowed.
	if [ "$WALKS" != 0 ] && { [ "$PASSES" = full ] || { [ "$PASSES" = cut ] && [ "$CUT" != control ] && [ "$SEQ" != control ]; }; }; then
		mp=$(printf '%s\n' "$pv" | awk '/^pass / && $13 == "verified" && $11 > 0 { l = $0 } END { print l }')
		set -- $mp
		if [ -n "$mp" ]; then md="pass $2, $9 of $8 round(s) narrowed, $5 scan(s) for ${10} key(s), round 1 acted ${11}, carried for ${14}"; else md="no verified pass acted"; fi
		[ -n "$mp" ] && [ "${9:-0}" -ge 1 ] && [ "${5:-x}" = "${10:-y}" ]; check "B: the more pass narrows its second round" $? "$md"
	fi
	# Scanall calls and the chains they fed per pass, when the relay
	# traced calls: the opens and the closes' feeds from a snapshot line to
	# B's SNAPDEL of it (CREATE, HM2 command 0x26), the counts the cost on
	# the link is read in. A pass that verifies nothing sends no SNAPDEL
	# and ends at the next snapshot line, marked open. The idle stamp
	# passes between a verdict and the next snapshot, each one call
	# walking the live root, fall outside, since their number varies with
	# timing (two in wire-run-20261028-231437, one in -233621). A root
	# walk is one call, so a walk saved shows in the feeds.
	tr=$FIXDIR/wire-run-$stamp.trace
	if grep -q ' snapshot t=' "$tr" 2>/dev/null; then
		echo "  read  scanall calls and chains fed per pass, from the relay's trace: $(awk '/ snapshot t=/ { if (s) printf "%d/%d(open) ", c, f; s = 1; c = f = 0; next } /^B>A .* cmd=[89cd]02026[0-9a-f]2 / { if (s) printf "%d/%d ", c, f; s = 0; next } s && / open t=/ { c++ } s && / close t=/ { for (i = 1; i <= NF; i++) if ($i ~ /^feeds=/) f += substr($i, 7) } END { if (s) printf "%d/%d(open)", c, f; print "" }' "$tr")"
	fi
fi
# The link's round trip from the relay's trace. Each side pings every
# half of the bound as a CREATE|DELETE LNK_PING and the other answers it
# on the same msgid with a REPLY, the carried kernel's refusal; each frame
# is stamped in microseconds when the relay took it. B's ping to A's
# answer is the relay's leg through A, A's to B's the leg through B, and
# the round trip is the two medians summed. A median under ten times the
# 1 us stamp says nothing, and fails.
if [ "$RAW" = 1 ]; then
	echo "  read  the round trip is not read: the raw relay stamps no frame"
elif [ "$LINKLOST" != 1 ] && [ "$SILENCE" = 0 ]; then
	tr=$FIXDIR/wire-run-$stamp.trace
	legs() {	# legs <pinger>: count, median, least, most of its pings' answers in us
		awk -v me="$1" '/ deliver / { c = u = m = ""; for (i = 2; i <= NF; i++) { if ($i ~ /^cmd=/) c = substr($i, 5); else if ($i ~ /^us=/) u = substr($i, 4); else if ($i ~ /^msgid=/) m = substr($i, 7) }
		    if (c == "" || u == "") next
		    split($1, d, ">")
		    if (d[1] == me && substr(c, 3, 4) == "0001" && substr(c, 1, 1) ~ /^[cd]$/) p[m] = u
		    else if (d[2] == me && substr(c, 1, 1) ~ /^[ef]$/ && (m in p)) { print u - p[m]; delete p[m] } }' "$tr" 2>/dev/null |
		    sort -n | awk '{ v[NR] = $1 } END { if (NR) print NR, v[int((NR + 1) / 2)], v[1], v[NR]; else print 0 }'
	}
	set -- $(legs B); la=${1:-0} ma=${2:-}; echo "  read  the leg through A, B's pings: ${1:-0} answered, median ${2:-none} us, least ${3:-none}, most ${4:-none}"
	set -- $(legs A); lb=${1:-0} mb=${2:-}; echo "  read  the leg through B, A's pings: ${1:-0} answered, median ${2:-none} us, least ${3:-none}, most ${4:-none}"
	[ "$la" -ge 1 ] && [ "$lb" -ge 1 ] && [ "${ma:-0}" -ge 10 ] && [ "${mb:-0}" -ge 10 ]; check "link: the round trip is read above the stamp's resolution" $? "$la and $lb ping(s) answered, ${ma:-none} + ${mb:-none} = $(( ${ma:-0} + ${mb:-0} )) us"
fi
if [ "$ROGATE" = control ]; then
	# The gate off: CL remounts read-write and a chmod through it reaches
	# the slave's inode on B's media and not the master's, B read live just
	# after the write and A from its image with the guests down; B's image
	# is printed beside, since a later pass may have brought it level.
	ma=$("$HAMMER2" -v show "$FIXDIR/wire-a.img" 2>/dev/null | awk -v n='"small.txt"' -f "$W/clmode.awk"); mb=$("$HAMMER2" -v show "$FIXDIR/wire-b.img" 2>/dev/null | awk -v n='"small.txt"' -f "$W/clmode.awk")
	[ "$(num "$(val B remount-rc)" 1)" = 0 ] && [ "$(num "$(val B log-remount-refused)" 1)" = 0 ] && [ "$(num "$(val B rogate-write-rc)" 1)" = 0 ] && [ "$(val B rogate-slave-mode)" = 600 ] && [ "$ma" = 644 ]; check "control: with the read-only gate off B's CL remounts read-write and a chmod lands on the slave alone" $? "remount rc $(val B remount-rc), refusal lines $(val B log-remount-refused), the pass's refusals before it $(val B pass-refused) and $(val B slave-files) files on the slave after, small.txt on the slave after $(val B rogate-wait-seconds) s, emergency mode rc $(val B rogate-emerg-rc), chmod rc $(val B rogate-write-rc) \"$(val B rogate-write-err)\", mode on B's media live $(val B rogate-slave-mode), in the images A $ma B $mb"
else
[ "$LINKLOST" = 1 ] || { [ "$(num "$(val B remount-rc)" 0)" != 0 ] && [ "$(num "$(val B log-remount-refused)" 0)" -ge 1 ]; check "remote: a read-write remount is refused while the element is registered" $? "remount rc $(val B remount-rc), refusal lines $(val B log-remount-refused)"; }
fi
if [ "$DIRENT" = 1 ]; then
	bd=$(grep -c ' bare-dirent ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$bd" 0)" = 1 ] && [ "$(num "$(val B first-stat-rc)" 0)" != 0 ] && [ "$(num "$(val B log-not-proxy)" 0)" = 1 ] && [ "$(num "$(val B log-not-proxy-nresolve)" 0)" = 1 ] && [ "$(num "$(val B log-peer-sent)" 1)" = 0 ] && [ "$(num "$(val B log-nresolve-notconn)" 0)" -ge 1 ]; check "control: an nresolve answered by a directory entry with no bytes is refused, not read as an inode" $? "bare-dirent lines $(num "$bd" 0), nresolve ended ENOTCONN $(val B log-nresolve-notconn), first stat rc $(val B first-stat-rc), not-proxy $(val B log-not-proxy) of which nresolve $(val B log-not-proxy-nresolve), peer-sent $(val B log-peer-sent)"
fi
if [ "$REFUSE" = 1 ]; then
	rf=$(grep -c ' refuse ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$rf" 0)" = 1 ] && [ "$(num "$(val B first-stat-rc)" 0)" != 0 ] && [ "$(num "$(val B first-stat-notconn)" 0)" = 1 ] && [ "$(num "$(val B first-stat-enoent)" 1)" = 0 ] && [ "$(num "$(val B first-stat-unsupported)" 1)" = 0 ] && [ "$(num "$(val B log-nresolve-notconn)" 0)" -ge 1 ]; check "control: a lookup the server refused reads the master unreachable, not as its answer" $? "refuse lines $(num "$rf" 0), first stat rc $(val B first-stat-rc) \"$(val B first-stat-err)\", not connected $(val B first-stat-notconn), no such file $(val B first-stat-enoent), not supported $(val B first-stat-unsupported), nresolve ended ENOTCONN $(val B log-nresolve-notconn)"
fi
if [ -n "$END" ]; then
	en=$(grep -c ' end .*mode=' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	if [ "$END" = lost ]; then
		[ "$(num "$en" 0)" = 1 ] && [ "$(num "$(val B empty-ls-rc)" 0)" != 0 ] && [ "$(num "$(val B empty-ls-notconn)" 0)" = 1 ] && [ "$(num "$(val B log-readdir-notconn)" 0)" -ge 1 ] && [ "$(val B log-readdir-first)" = "fed=0 error=00000001 end=00080000" ] && [ "$(num "$(val B log-readdir-other)" 1)" = 0 ] && [ "$(num "$(val B log-peer-sent)" 1)" -ge 1 ] && [ "$(num "$(val B files)" 0)" = 0 ] && [ "$(num "$(val B find-notconn)" 0)" -ge 1 ]; check "control: a closing feed with a chain ends the link, not as its answer" $? "end lines $(num "$en" 0), listing rc $(val B empty-ls-rc) \"$(val B empty-ls-err)\", not connected $(val B empty-ls-notconn), readdir ended ENOTCONN $(val B log-readdir-notconn) with the first \"$(val B log-readdir-first)\" and $(val B log-readdir-other) ending otherwise, peer-sent $(val B log-peer-sent), B listed $(val B files) after with $(val B find-notconn) not connected"
	elif [ "$END" = onefed ]; then
		[ "$(num "$en" 0)" = 2 ] && [ "$(num "$(val B log-readdir-onefed-notconn)" 0)" = 2 ] && [ "$(num "$(val B empty-ls-rc)" 1)" = 0 ] && [ "$(num "$(val B onefed-entries)" 0)" = 302 ] && [ "$(num "$(val B many)" 0)" = 300 ]; check "control: a clean close with no end after one fed chain is no answer from a readdir, which the entry it emitted hides from the caller" $? "end lines $(num "$en" 0), readdir with one chain fed ended ENOTCONN $(val B log-readdir-onefed-notconn), listing rc $(val B empty-ls-rc) over $(val B onefed-entries) entries with the dots, the directory listed whole after $(val B many)"
	else
		[ "$(num "$en" 0)" = 2 ] && [ "$(num "$(val B empty-ls-rc)" 0)" != 0 ] && [ "$(num "$(val B empty-ls-notconn)" 0)" = 1 ] && [ "$(num "$(val B log-readdir-notconn)" 0)" = 2 ]; check "control: a reply closed $END reads the master unreachable, not as its answer" $? "end lines $(num "$en" 0), listing rc $(val B empty-ls-rc) \"$(val B empty-ls-err)\", not connected $(val B empty-ls-notconn), readdir ended ENOTCONN $(val B log-readdir-notconn)"
	fi
fi
if [ "$STALL" != 0 ]; then
	st=$(grep -c ' stall ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$st" 0)" = 1 ] && [ "$(num "$(val B remote-timeout-ms)" 0)" = 2000 ] && [ "$(num "$(val B find-notconn)" 0)" -ge 1 ] && [ "$(num "$(val B log-readdir-timedout)" 0)" -ge 1 ] && [ "$(num "$(val B readdir-timedout-ms)" 0)" -ge 2000 ]; check "control: a reply held past B's bound ends the call with the master unreachable" $? "stall lines $(num "$st" 0) for $STALL ms, bound $(val B remote-timeout-ms) ms, shortest timed-out readdir $(val B readdir-timedout-ms) ms, listing not connected $(val B find-notconn), readdir ended ETIMEDOUT $(val B log-readdir-timedout), B listed $(val B files) of $nfa"
fi
[ "$REKEY" = 1 ] || [ "$STRIP" = 1 ] || [ "$DIRENT" = 1 ] || [ "$RETYPE" != 0 ] || [ "$LINKLOST" = 1 ] || [ "$PROTO" = 1 ] || { [ "$(num "$(val B log-not-proxy)" 1)" = 0 ] && [ "$(num "$(val B log-peer-sent)" 1)" = 0 ]; check "remote: no feed refused as a proxy, no protocol error" $? "not-proxy $(val B log-not-proxy), peer-sent $(val B log-peer-sent), $(val B remote-xops) remote XOPs, $(val B refetches) refetches"; }
if [ "$ROGATE" = control ]; then
	[ "$(num "$(val B rw-mount-rc)" 1)" = 0 ] && [ "$(num "$(val B log-mount-refused)" 1)" = 0 ]; check "control: with the read-only gate off a read-write mount of B's CL is taken beside the remote master" $? "mount rc $(val B rw-mount-rc), refusal lines $(val B log-mount-refused)"
else
[ "$LINKLOST" = 1 ] || [ "$SILENCE" = 1 ] || [ "$SILENCE" = abort ] || [ "$SILENCE" = late ] || [ "$UNCLOSED" = 1 ] || [ "$SLOTHOLD" != 0 ] || [ "$SNAPHOLD" = redial ] || [ "$SNAPHOLD" = refusecut ] || { [ "$(num "$(val B rw-mount-rc)" 0)" != 0 ] && [ "$(num "$(val B log-mount-refused)" 0)" -ge 1 ]; check "remote: a read-write mount of B's CL is refused while the element is registered" $? "mount rc $(val B rw-mount-rc), refusal lines $(val B log-mount-refused)"; }
fi
# A PFS of either pass suffix asked for read-write on A, and what A's
# image holds of the files written there.
if [ "$SRCGATE" != 0 ]; then
	# the PFSs' own names in the same read, so a show that failed
	# cannot read as no file written
	zs=$("$HAMMER2" -v show "$FIXDIR/wire-a.img" 2>/dev/null)
	zn=$(printf '%s\n' "$zs" | grep -cE 'filename "ZZ\.h2sync-(src|peer)"')
	zw=$(printf '%s\n' "$zs" | grep -c 'filename "written-')
	sv() { val A "srcgate-$1-$2"; }
	sg="PFSs made at newfs $(val A srcgate-pfs); src rw rc $(sv src rw-rc) $(sv src rw-state), ro rc $(sv src ro-rc) $(sv src ro-state); peer rw rc $(sv peer rw-rc) $(sv peer rw-state), ro rc $(sv peer ro-rc) $(sv peer ro-state); refusal lines $(val A srcgate-lines); named on A's image $zn, files written there $zw"
	ok=0
	if [ "$SRCGATE" = 1 ]; then
		for x in src peer; do
			[ "$(num "$(sv $x rw-rc)" 0)" != 0 ] && [ "$(sv $x rw-state)" = none ] && [ "$(num "$(sv $x ro-rc)" 0)" != 0 ] && [ "$(sv $x ro-state)" = none ] || ok=1
		done
		[ "$ok" = 0 ] && [ "$(num "$(val A srcgate-pfs)" 0)" = 2 ] && [ "$(num "$(val A srcgate-lines)" 0)" = 4 ] && [ "$zn" -ge 2 ] && [ "$zw" = 0 ]; check "a PFS of either pass suffix is refused a mount, read-write and read-only" $? "$sg"
	else
		for x in src peer; do
			[ "$(num "$(sv $x rw-rc)" 1)" = 0 ] && [ "$(sv $x rw-state)" = rw ] && [ "$(num "$(sv $x rw-write-rc)" 1)" = 0 ] && [ "$(num "$(sv $x ro-rc)" 1)" = 0 ] && [ "$(sv $x ro-state)" = ro ] || ok=1
		done
		[ "$ok" = 0 ] && [ "$(num "$(val A srcgate-pfs)" 0)" = 2 ] && [ "$(num "$(val A srcgate-lines)" 1)" = 0 ] && [ "$zn" -ge 2 ] && [ "$zw" -ge 2 ]; check "control: without the gate a PFS of either pass suffix mounts read-write and read-only, and a file written there reaches A's image" $? "$sg"
	fi
fi
# A SNAPDEL the relay renamed to ZZ.decoy-snap, an unmounted snapshot the
# link never took: the server deletes the link's own snapshot, found by
# cluster id, and the decoy stays; in the scratch control the decoy goes.
if [ "$SNAPDEL" != 0 ]; then
	rn=$(grep -c ' rename-snapdel ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	za=$("$HAMMER2" -v show "$FIXDIR/wire-a.img" 2>/dev/null | grep -c 'filename "ZZ.decoy-snap"')
	sd="renames $(num "$rn" 0), decoy snapshot rc $(val A decoy-rc), A's not-ours lines $(val A snapdel-not-ours), decoy deleted $(val A snapdel-decoy-deleted), own deleted $(val A snapdel-own-deleted), ZZ.decoy-snap on A's image $za"
	if [ "$SNAPDEL" = 1 ]; then
		[ "$(num "$rn" 0)" = 1 ] && [ "$(num "$(val A decoy-rc)" 1)" = 0 ] && [ "$(num "$(val A snapdel-not-ours)" 1)" = 0 ] && [ "$(num "$(val A snapdel-decoy-deleted)" 1)" = 0 ] && [ "$(num "$(val A snapdel-own-deleted)" 0)" -ge 1 ] && [ "$za" = 1 ]; check "a SNAPDEL whose name the relay changed deletes the link's own snapshot, by cluster id, and not the PFS it names" $? "$sd"
	else
		[ "$(num "$rn" 0)" = 1 ] && [ "$(num "$(val A decoy-rc)" 1)" = 0 ] && [ "$(num "$(val A snapdel-decoy-deleted)" 0)" = 1 ] && [ "$za" = 0 ]; check "control: a module whose SNAPDEL deletes by the peer's name deletes a snapshot its link never took" $? "$sd"
	fi
fi
# Admission in the daemon: a row whose label has no .none and no key.
if [ "$ADMIT" = 1 ]; then
	[ "$(num "$(val B noadmit-dial-rc)" 0)" != 0 ] && [ "$(num "$(val B noadmit-refused)" 0)" = 1 ] && [ "$(num "$(val B dial-rc)" 1)" = 0 ] && [ "$(num "$(val B log-registered)" 0)" = 1 ]; check "control: a peer with no .none and no key is refused at the dial, and dialed once the marker is there" $? "unmarked dial rc $(val B noadmit-dial-rc) with $(val B noadmit-refused) refusal, marked dial rc $(val B dial-rc), registered $(val B log-registered)"
elif [ "$ADMIT" = control ]; then
	[ "$(num "$(val B noadmit-dial-rc)" 1)" = 0 ] && [ "$(num "$(val B noadmit-refused)" 1)" = 0 ] && [ "$(num "$(val B log-registered)" 0)" = 1 ]; check "control: with admission off a peer with no .none and no key is dialed and its master registered" $? "unmarked dial rc $(val B noadmit-dial-rc) with $(val B noadmit-refused) refusal, registered $(val B log-registered)"
fi
# The plain run's detach is the connection's end at B's unmount; under lost
# and under the keepalive's silence the link ended first and the peer's
# span deletion detached it. Each run reads the path it expects, not a
# count of one by either.
dw=$(val B detached-why | sed 's/ *$//')
if [ "$LINKDEV" = 1 ] && [ "$SILENCE" != late ]; then
	[ "$(val B linkdev)" = 1 ] && [ "$(num "$(val B vdb-gone-detached)" 0)" = 1 ] && [ "$(num "$(val B vdb-gone-threads)" 0)" -ge 1 ] && [ "$(num "$(val B log-detached)" 0)" = 1 ] && [ "$dw" = "unmount" ]; check "remote: B's own device leaving first detaches the element once, by its unmount, with the link on vdc still up" $? "$(val B log-detached), by $dw, $(val B vdb-gone-detached) before vdc's unmount with $(val B vdb-gone-threads) link threads"
elif [ "$SEQ" = control ]; then
	[ "$(num "$(val B log-detached)" 0)" = 1 ] && [ "$dw" = "connection ended" ]; check "control: the link left up past the fault detaches the element once, by the connection's end at B's unmount" $? "$(val B log-detached), by $dw"
elif [ "$CUT" = disconnect ] || [ "$CUT" = master ] || [ "$PROTO" = 1 ]; then
	# the cut's by the span, the redial finding the slot already clear; the
	# second link's by B's unmount
	[ "$(num "$(val B log-detached)" 0)" = 2 ] && [ "$dw" = "span deleted connection ended" ]; check "cut: the element is detached once at the cut, by the span's deletion, and once at B's unmount" $? "$(val B log-detached), by $dw"
elif [ "$LINKLOST" = 1 ] || [ "$SILENCE" = 1 ] || [ "$SILENCE" = abort ] || [ "$SILENCE" = late ] || [ "$UNCLOSED" = 1 ]; then
	[ "$(num "$(val B log-detached)" 0)" = 1 ] && [ "$dw" = "span deleted" ]; check "remote: the link's end detaches the element once, by the span's deletion" $? "$(val B log-detached), by $dw"
elif [ "$STALE" = 1 ]; then
	[ "$(num "$(val B stale-detached)" 0)" = 1 ] && [ "$(num "$(val B log-detached)" 0)" = 2 ] && [ "$dw" = "connection ended connection ended" ]; check "stale: each of B's two device unmounts detaches the element once, by the connection's end" $? "$(val B stale-detached) at the first, $(val B log-detached) in all, by $dw"
	[ "$(num "$(val A redial-threads-before)" 1)" = 0 ] && [ "$(num "$(val A redial-rc)" 1)" = 0 ] && [ "$(num "$(val B stale-dial-rc)" 1)" = 0 ] && [ "$(num "$(val B stale-registered)" 0)" = 2 ]; check "stale: both sides dial again by their rows and B registers A's root a second time" $? "A's threads before $(val A redial-threads-before), A rc $(val A redial-rc), B rc $(val B stale-dial-rc), registered $(val B stale-registered)"
	[ "$(num "$(val B pass-refused)" 0)" -ge 1 ]; check "stale: B's pass refuses its read-only device, so the slave keeps what it copied" $? "refusal lines $(val B pass-refused)"
elif [ "$SNAPHOLD" = newkey ]; then
	# a module that leaves the first slot has the second at clindex 2,
	# whose detach this count does not read
	[ "$(num "$(val B log-detached)" 0)" = 2 ] && [ "$dw" = "span deleted connection ended" ]; check "newkey: the element leaves the first link once, by its span's deletion, and the second at B's unmount" $? "$(val B log-detached), by $dw"
elif [ "$SNAPHOLD" = refusecut ]; then
	[ "$(num "$(val B log-detached)" 0)" = 1 ] && [ "$dw" = "span deleted" ]; check "refusecut: the link's end with no dial detaches the element once, by its spans' deletion" $? "$(val B log-detached), by $dw"
else
	[ "$(num "$(val B log-detached)" 0)" = 1 ] && [ "$dw" = "connection ended" ]; check "remote: B's device unmount detaches the element once, by the connection's end" $? "$(val B log-detached), by $dw"
fi
# The snapshot hold. The first check is the premise, read on the fix and on
# its control alike: one pass waited, the link ended inside the wait, and
# the delete waited again with the snapshot's PFS freed. The second is the
# subject: the device freed after that wait, and at once, with no report.
if [ "$FREEHOLD" = 1 ]; then
	# The premise: the free's hold had begun when B's last unmount printed
	# its counts. The subject: that unmount waited for the hold's end,
	# and left nothing.
	[ "$(val B freehold-armed)" = 15000 ] && [ "$(num "$(val B freehold-holds)" 0)" = 1 ] && [ "$(num "$(val B freehold-pending)" 0)" = 1 ]
	check "device free: the connection device's free was held once, from before B's last unmount ended" $? "armed $(val B freehold-armed) ms, holds $(val B freehold-holds), begun before the last unmount's counts $(val B freehold-pending)"
	[ "$(val B freehold-unmount)" = waited ] && [ "$(num "$(val B freehold-clean)" 0)" = 1 ] && [ "$(num "$(val B freehold-left)" 1)" = 0 ] && [ "$(num "$(val B freehold-reports)" 1)" = 0 ]
	check "device free: B's last unmount waited for the held free and left no object" $? "the unmount $(val B freehold-unmount) the hold's end, its counts all zero $(val B freehold-clean), counts left $(val B freehold-left), reports $(val B freehold-reports)"
fi
if [ "$SNAPHOLD" = refuse ]; then
	# The first is the premise: the lock was held by a mount when the pass
	# tried it, the delete was refused, and a later pass took a snapshot.
	# The second is the subject: that pass deleted the left snapshot first,
	# the one connection device was freed, and the module left nothing.
	[ "$(val B snaphold-armed)" = 4000 ] && [ "$(num "$(val B refuse-mount-rc)" 1)" = 0 ] && [ "$(num "$(val B refuse-held)" 0)" -ge 1 ] && [ "$(num "$(val B refuse-refused)" 0)" -ge 1 ] && [ "$(num "$(val B refuse-next-snaps)" 0)" -gt "$(num "$(val B refuse-snaps)" 0)" ]
	check "snapshot refused: a mount held the lock at the pass's delete, which was refused, and a later pass ran" $? "mount rc $(val B refuse-mount-rc), holds $(val B refuse-held), refused $(val B refuse-refused), snapshots $(val B refuse-snaps) then $(val B refuse-next-snaps), ends $(val B refuse-ends) then $(val B refuse-next-ends)"
	[ "$(num "$(val B refuse-stale-deleted)" 0)" -ge 1 ] && [ "$(num "$(val B refuse-cdev-freed)" 0)" = 1 ] && [ "$(num "$(val B refuse-left)" 1)" = 0 ] && [ "$(num "$(val B snaphold-reports)" 1)" = 0 ]
	check "snapshot refused: the next pass deleted the left snapshot, and the device and every object were freed" $? "stale deletes $(val B refuse-stale-deleted), connection devices freed $(val B refuse-cdev-freed), counts left at the last unmount $(val B refuse-left), reports $(val B snaphold-reports)"
elif [ "$SNAPHOLD" = refusecut ]; then
	# The premise: the refusal as above, then the link's end with no dial
	# after it and passes that found no source. The subject: one of those
	# passes deleted the left snapshot before the unmount, the unmount's
	# cleanup found none, and the module left nothing. The device is held
	# by the link's reference to the unmount, so none is freed before it.
	[ "$(val B snaphold-armed)" = 4000 ] && [ "$(num "$(val B refuse-mount-rc)" 1)" = 0 ] && [ "$(num "$(val B refuse-held)" 0)" -ge 1 ] && [ "$(num "$(val B refuse-refused)" 0)" -ge 1 ] && [ "$(num "$(val B refusecut-detached)" 0)" = 1 ] && [ "$(num "$(val B refusecut-noquorum)" 0)" -ge 3 ]
	check "snapshot refused, link cut: the delete was refused, then the link ended and passes found no source" $? "mount rc $(val B refuse-mount-rc), holds $(val B refuse-held), refused $(val B refuse-refused), detached $(val B refusecut-detached), sourceless passes $(val B refusecut-noquorum)"
	[ "$(num "$(val B refusecut-stale)" 0)" -ge 1 ] && [ "$(num "$(val B snaphold-unmount-deleted)" 1)" = 0 ] && [ "$(num "$(val B refusecut-cdev-freed)" 1)" = 0 ] && [ "$(num "$(val B refuse-cdev-freed)" 0)" = 1 ] && [ "$(num "$(val B refuse-left)" 1)" = 0 ] && [ "$(num "$(val B snaphold-reports)" 1)" = 0 ]
	check "snapshot refused, link cut: a sourceless pass deleted the left snapshot before the unmount, and the device was freed at it" $? "stale deletes before the unmount $(val B refusecut-stale), devices freed then $(val B refusecut-cdev-freed) and in all $(val B refuse-cdev-freed), the unmount's deletes $(val B snaphold-unmount-deleted), counts left $(val B refuse-left), reports $(val B snaphold-reports)"
elif [ "$SNAPHOLD" = newkey ]; then
	# The first is the premise: both dials taken inside the pass's wait, the
	# element's second registration there too, the first link ended for it
	# and its snapshot kept on A when the next one is taken.  The other two
	# are the subjects.
	[ "$(val B snaphold-armed)" = 30000 ] && [ "$(num "$(val B newkey-held)" 0)" -ge 1 ] && [ "$(num "$(val A newkey-dial-rc)" 1)" = 0 ] && [ "$(num "$(val B newkey-dial-rc)" 1)" = 0 ] && [ "$(num "$(val B newkey-registered)" 0)" = 2 ] && [ "$(val B newkey-in-hold)" = 1 ] && [ "$(num "$(val B newkey-ended)" 0)" -ge 1 ] && [ "$(num "$(val A newkey-kept)" 0)" = 1 ]
	check "newkey: the member's second link takes its element inside the pass's wait, the first is ended, and A keeps the snapshot that one held" $? "held $(val B newkey-held), dials A rc $(val A newkey-dial-rc) B rc $(val B newkey-dial-rc), registrations $(val B newkey-registered), inside the wait $(val B newkey-in-hold), first link ended for it $(val B newkey-ended), snapshots kept $(val A newkey-kept)"
	[ "$(val B newkey-line)" = "clindex 1, pfs_nmasters 1" ] && [ "$(num "$(val B newkey-mount-rc)" 1)" = 0 ] && [ "$(num "$(val B newkey-read-rc)" 1)" = 0 ] && [ "$(num "$(val B newkey-files)" 0)" = "$nfh" ]
	check "newkey: B counts the one master once, and reads every file through its second link" $? "$(val B newkey-line); mount rc $(val B newkey-mount-rc), read rc $(val B newkey-read-rc) '$(val B newkey-read-err)', files $(val B newkey-files) of $nfh"
	[ "$(num "$(val A newkey-stale-deleted)" 0)" = 1 ] && [ "$(num "$(val A newkey-second-name)" 0)" -ge 1 ]
	check "newkey: A's next snapshot, under the second connection's name, deletes the one left under the first's" $? "stale deletes $(val A newkey-stale-deleted), snapshots named CL.h2sync-peer1 $(val A newkey-second-name)"
elif [ "$SNAPHOLD" != 0 ]; then
	if [ "$SNAPHOLD" = redial ]; then
		how="dial rc $(val B snaphold-dial-rc)"
		[ "$(num "$(val B snaphold-dial-rc)" 1)" = 0 ]
	else
		how="the pass's delete refused the lock $(val B snaphold-refused)"
		[ "$(num "$(val B snaphold-refused)" 0)" -ge 1 ]
	fi && [ "$(val B snaphold-armed)" = 4000 ] && [ "$(num "$(val B snaphold-ended-in-wait)" 0)" -ge 1 ] && [ "$(num "$(val B snaphold-second-wait)" 0)" -ge 1 ]
	check "snapshot hold: the link ended inside the pass's wait and the delete went on with the snapshot's PFS freed" $? "$how, waits $(val B snaphold-holds), link ends inside the first $(val B snaphold-ended-in-wait), second wait $(val B snaphold-second-wait) (2 is ended)"
	fa=$(num "$(val B snaphold-free-after-us)" -1)
	# the unmount's own line prints once its delete has returned 0
	[ "$(val B snaphold-freed)" = after ] && [ "$fa" -ge 0 ] && [ "$fa" -lt 1000000 ] && [ "$(num "$(val B snaphold-reports)" 1)" = 0 ] && { [ "$SNAPHOLD" = redial ] || [ "$(num "$(val B snaphold-unmount-deleted)" 0)" -ge 1 ]; }
	check "snapshot hold: the connection's device outlives the delete's wait, freed at its end, with no report" $? "freed $(val B snaphold-freed) the second wait, $fa us after its end; reports $(val B snaphold-reports), $(val B snaphold-report-in-delete) in hammer2_pfs_delete_byname$([ "$SNAPHOLD" = redial ] || echo "; the unmount's delete returned 0 $(val B snaphold-unmount-deleted) time(s)")"
fi
# The join: CLM's own thread is the premise, since a MASTER gets one only
# where two masters are counted, and it shows the process table is read.
if [ "$JOIN" = 1 ]; then
	[ "$(num "$(val B join-under-rc)" 0)" != 0 ] && [ "$(num "$(val B join-create-rc)" 1)" = 0 ] && [ "$(num "$(val B join-threads-clm)" 0)" = 1 ] && [ "$(num "$(val B join-passes-clm)" 0)" -ge 2 ]; check "join: CLM, a local MASTER joining A's registered master, gets its synchronization thread" $? "under B's rows rc $(val B join-under-rc) ($(val B join-under-err)), on vdc create rc $(val B join-create-rc), h2nod-CLM threads $(val B join-threads-clm), its passes $(val B join-passes-clm) after $(val B join-ticks) ticks"
	[ "$(num "$(val B join-threads-cl)" 9)" = 1 ] && [ "$(num "$(val B join-refused-1)" 1)" = 0 ]; check "join: the remote master's slot gets no synchronization thread" $? "h2nod-CL threads $(val B join-threads-cl), refusals on clindex 1 $(val B join-refused-1)"
	[ "$(num "$(val B join-delete-rc)" 1)" = 0 ] && [ "$(num "$(val B join-threads-clm-after)" 1)" = 0 ] && [ "$(num "$(val B join-umount-rc)" 1)" = 0 ]; check "join: CLM's delete stops its thread" $? "delete rc $(val B join-delete-rc), h2nod-CLM threads after $(val B join-threads-clm-after), vdc's unmount rc $(val B join-umount-rc)"
fi
# The slot hold: the device's free inside a reader's hold is the premise,
# read from the log's order; without it the arm drove nothing.
if [ "$SLOTHOLD" != 0 ]; then
	fih=$(num "$(val B slothold-freed-in-hold)" 0)
	[ "$(num "$(val B slothold-dial-rc)" 1)" = 0 ] && [ "$fih" -ge 1 ]; check "slot hold: the second dial ended the first link and the connection's device was freed inside a hold" $? "dial rc $(val B slothold-dial-rc), $(val B slothold-holds) hold(s), $fih with the free inside"
	if [ "$SLOTHOLD" = 1 ]; then
		[ "$(val B slothold-fsyncs)" = "5 of 5" ] && [ "$(num "$(val B slothold-kasan)" 1)" = 0 ]; check "slot hold: every fsync held in its read of the slot returned 0, with no report" $? "fsyncs $(val B slothold-fsyncs), KASAN reports $(val B slothold-kasan)"
	else
		[ "$(num "$(val B slothold-kasan-fsync)" 0)" -ge 1 ]; check "control: the device freed at once is read after the hold, and KASAN reports it in hammer2_vop_fsync" $? "KASAN reports $(val B slothold-kasan), $(val B slothold-kasan-fsync) in hammer2_vop_fsync"
	fi
fi
# The keepalive: the silence starts at the marker's answer, so nothing is
# in flight, and the link's end is the keepalive's own line or nothing.
# The fake pass, a link ended by anything else, is kept out by the line
# itself and by the protocol-error count; a listing that fails fast for
# another reason would still lack the line.
if [ "$SILENCE" != 0 ]; then
	sf=$(grep -c ' silence-from ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null); sd=$(grep -c ' silence ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null)
	[ "$(num "$sf" 0)" = 1 ] && [ "$(num "$sd" 0)" -ge 1 ] && [ "$(num "$(val B silence-stat-rc)" 0)" != 0 ] && [ "$(num "$(val B silence-stat-enoent)" 0)" = 1 ]; check "silence: the marker's lookup is answered absent and the relay drops every frame after its answer" $? "silence-from lines $(num "$sf" 0), dropped $(num "$sd" 0), stat rc $(val B silence-stat-rc) absent $(val B silence-stat-enoent)"
	if [ "$SILENCE" = abort ]; then
		[ "$(val B abort-holds)" = "1 1" ] && [ "$(num "$(val B abort-rc)" 0)" != 0 ]; check "abort: the pair hung up with one call unanswered, and B's writer held that call's abort once" $? "holds begun and ended $(val B abort-holds), lookup rc $(val B abort-rc) \"$(val B abort-err)\""
		[ "$(num "$(val B abort-ended-in-hold)" 0)" -ge 1 ] && [ "$(num "$(val B abort-recursive)" 1)" = 0 ]; check "abort: the call's own time-out ended it inside the hold" $? "requests timed out inside it $(val B abort-ended-in-hold), recursive lock reports $(val B abort-recursive)"
	elif [ "$SILENCE" = late ]; then
		[ "$(val B late-threads)" = 0 ] && [ "$(val B late-hold)" = "1 0" ] && [ "$(val B late-hold-after)" = "1 1" ]; check "late: B's link threads went while one request sat between its test of the link and its transaction" $? "threads left $(val B late-threads), holds begun and ended $(val B late-hold) then, $(val B late-hold-after) after"
		[ "$(num "$(val B late-rc)" 0)" != 0 ] && [ "$(val B late-write-hold)" = "0 0" ] && [ "$(num "$(val B late-vdc-umount-rc)" 1)" = 0 ]; check "late: the request is refused with no transaction made, so none is on the connection vdc's unmount frees" $? "lookup rc $(val B late-rc) \"$(val B late-err)\", transactions held before their write and written after vdc's unmount $(val B late-write-hold), unmount rc $(val B late-vdc-umount-rc)"
		[ "$(num "$(val B cdev-freed)" 0)" = 1 ] && [ "$(num "$(val B counts-left)" 1)" = 0 ]; check "late: the connection's device is freed at B's last unmount and no count is left" $? "devices freed $(val B cdev-freed), counts left $(val B counts-left)"
	elif [ "$SILENCE" = 1 ]; then
		[ "$(num "$(val B silence-line)" 0)" = 1 ] && [ "$(num "$(val B silence-silent-ms)" 0)" -ge 2000 ] && [ "$(num "$(val B silence-wait-ms)" 99999)" -lt 20000 ] && [ "$(num "$(val B silence-peer-sent)" 1)" = 0 ]; check "silence: B's keepalive ends the link once, the peer silent for no less than the bound, with no request in flight" $? "line $(val B silence-line) after $(val B silence-wait-ms) ms, silent $(val B silence-silent-ms) ms against the 2000 ms bound, protocol errors $(val B silence-peer-sent); A's line $(val2 A keepalive-line)"
		[ "$(num "$(val B silence-detached)" 0)" -ge 1 ] && [ "$(num "$(val B silence-find-notconn)" 0)" -ge 1 ] && [ "$(num "$(val B silence-find-ms)" 99999)" -lt 2000 ] && [ "$(num "$(val B silence-timedout-ends)" 1)" = 0 ]; check "silence: the element is detached before the next listing, which fails not connected at once with no request timed out" $? "detached $(val B silence-detached), listing \"$(val B silence-find-err)\" in $(val B silence-find-ms) ms, not connected $(val B silence-find-notconn), requests timed out $(val B silence-timedout-ends), $(val B silence-files) files"
		# The prediction from the code, doc/SYNC_DESIGN.md's first open
		# question for 1b: the inode sync starts on every element before
		# its collect fails, so a chmod of CL's root reaches the slave's
		# media with the master's slot detached, while a create's lookup
		# fails first. A FAIL here is the other answer, not a defect.
		if [ "$DETACHWRITE" = 1 ]; then
			[ "$(num "$(val B dw-remount-rc)" 1)" = 0 ] && [ "$(val B dw-root-mode-before)" != none ] && { [ "$(val B dw-root-mode-after)" = 700 ] || [ "$(val B dw-root-mode-emerg)" = 711 ]; }; check "detach write: with the master's slot detached B's CL remounts read-write and a chmod of its root reaches the slave's media" $? "remount rc $(val B dw-remount-rc) \"$(val B dw-remount-err)\"; root mode on B's media $(val B dw-root-mode-before) before, $(val B dw-root-mode-after) after chmod 700 (rc $(val B dw-chmod-rc) \"$(val B dw-chmod-err)\"), $(val B dw-root-mode-emerg) after chmod 711 in emergency mode (rc $(val B dw-chmod2-rc) \"$(val B dw-chmod2-err)\", enable rc $(val B dw-emerg-rc)); inode syncs failed $(val B dw-fsync-failed-before) before, $(val B dw-fsync-failed) after; read-only again rc $(val B dw-remount-ro-rc)"
			[ "$(num "$(val B dw-create-rc)" 0)" != 0 ] && [ "$(num "$(val B dw-created-on-media)" 1)" = 0 ]; check "detach write: a create through the same mount fails at its lookup and leaves no entry on the slave" $? "create rc $(val B dw-create-rc) \"$(val B dw-create-err)\", entries on B's media $(val B dw-created-on-media)"
		fi
	else
		[ "$(num "$(val B silence-line)" 1)" = 0 ] && [ "$(num "$(val2 A keepalive-line)" 1)" = 0 ] && [ "$(num "$(val B silence-detached)" 1)" = 0 ]; check "control: with no keepalive armed the silence is seen by neither kernel and the element stays" $? "lines B $(val B silence-line), A $(val2 A keepalive-line), detached $(val B silence-detached)"
		[ "$(num "$(val B silence-timedout-ends)" 0)" -ge 1 ] && [ "$(num "$(val B silence-find-ms)" 0)" -ge 2000 ] && [ "$(num "$(val B silence-find-notconn)" 0)" -ge 1 ]; check "control: the next listing waits out the bound, its request ending timed out, before the caller reads not connected" $? "listing \"$(val B silence-find-err)\" in $(val B silence-find-ms) ms, requests timed out $(val B silence-timedout-ends), not connected $(val B silence-find-notconn)"
	fi
fi
# The calls the peer never closes. The relay's count is the premise: each
# lookup was answered and its close kept back, so a link that ends for want
# of an answer is the keepalive's and not this.
if [ "$UNCLOSED" != 0 ]; then
	wh=$(grep -c ' withhold ' "$FIXDIR/wire-run-$stamp.trace" 2>/dev/null); wh=$(num "$wh" 0); to=$(num "$(val B unclosed-timedout)" 0)
	case $UNCLOSED in 1) m=64; [ "$wh" -gt 64 ] && [ "$to" -gt 64 ];; late) m=100; [ "$wh $to" = "160 160" ];; *) m=4096; [ "$wh $to" = "80 80" ];; esac && [ "$(val B unclosed-max)" = $m ]; check "unclosed: the lookups are answered, not closed, and ended at their bound" $? "closes withheld $wh, timed out $to, limit $(val B unclosed-max)"
	if [ "$UNCLOSED" = 1 ]; then
		[ "$(num "$(val B unclosed-line)" 0)" = 1 ] && [ "$(num "$(val B unclosed-detached)" 0)" -ge 1 ] && [ "$(num "$(val B unclosed-files)" 1)" = 0 ] && [ "$(num "$(val B unclosed-find-notconn)" 0)" -ge 1 ]; check "unclosed: the call past the limit ends the link once, by its line, and the element is detached" $? "line $(val B unclosed-line), detached $(val B unclosed-detached), files $(val B unclosed-files), not connected $(val B unclosed-find-notconn)"
	else
		[ "$(num "$(val B unclosed-line)" 1)" = 0 ] && [ "$(num "$(val B unclosed-detached)" 1)" = 0 ] && [ "$(num "$(val B unclosed-files)" 0)" -ge 1 ] && [ "$(num "$(val B unclosed-find-notconn)" 1)" = 0 ]; check "unclosed: the link stays up and serves $([ "$UNCLOSED" = late ] && echo "a peer that closes late" || echo "with eighty calls open under the default, the control")" $? "line $(val B unclosed-line), detached $(val B unclosed-detached), files $(val B unclosed-files), not connected $(val B unclosed-find-notconn)"
	fi
fi
# The window: A's server sends past it, so the count either ends the link
# by its own line at B's first listing of the 300-entry directory, or, in
# the control built without it, takes the feeds and says so once.
if [ "$WINDOW" = 1 ]; then
	[ "$(num "$(val B log-window-ended)" 0)" -ge 1 ] && [ "$(num "$(val B log-window-taken)" 1)" = 0 ] && [ "$(num "$(val B log-readdir-notconn)" 0)" -ge 1 ] && [ "$(num "$(val B find-notconn)" 0)" -ge 1 ] && [ "$(num "$(val B many)" 1)" = 0 ] && [ "$(num "$(val B first-stat-rc)" 1)" = 0 ]; check "control: a server past its window ends the link at B's count, not as an answer" $? "window lines $(val B log-window-ended), taken $(val B log-window-taken), readdir ended ENOTCONN $(val B log-readdir-notconn), listing not connected $(val B find-notconn) with $(val B files) of $nfa files, $(val B many) of 300 entries, the stat before it rc $(val B first-stat-rc)"
elif [ "$WINDOW" = control ]; then
	[ "$(num "$(val B log-window-taken)" 0)" = 1 ] && [ "$(num "$(val B log-window-ended)" 1)" = 0 ] && [ "$(num "$(val B many)" 0)" = 300 ]; check "control: with B's count off the feeds past the window are taken and the directory listed whole" $? "taken $(val B log-window-taken), window lines $(val B log-window-ended), $(val B many) of 300 entries"
fi
# The PFS root's proxy is at level 1 and a file's at 2, the media's own.
lr=$(val B lockdep-remote)
# Every inode lives under the PFS root, so an inode is at 1 (the root) or
# 2, a dirent at 2 or 3 and data at 3; any other class is a wrong level.
# Under H2_WIRE_PRUNE an indirect block is also fed, unresolved, as a
# range record, one level below its parent at whatever depth the pruned
# scan met it, which this check does not predict: below the root's.
lok='inode/[12]|dirent/[23]|data/3'
[ "$PRUNE" = 0 ] || lok="$lok|indirect/[2-9]"
lbad=$(printf '%s\n' $lr | grep -v -x -E "h2ch_remote_($lok)" | tr '\n' ' ')
case "$lr" in *h2ch_remote_inode/1*h2ch_remote_inode/2*) [ -z "$lbad" ];; *) false;; esac; check "remote: B classes its proxies apart, at their level on the peer" $? "${lr:-unread}${lbad:+; wrong level: $lbad}"
fi
fi
fi	# H2_LEASE
# The raw relay: each guest's capture of the relay's port and, under TLS,
# what its intake and tlshd say of the link. A plaintext link through the
# raw relay is the control, whose captures hold the dmsg header.
if [ "$RAW" = 1 ]; then
	for sd in A B; do
		if [ "$TLS" = 1 ]; then
			[ "$(num "$(val $sd tls-nonepub-rc)" 0)" = 1 ] && [ "$(num "$(val $sd tls-nonepub-refused)" 0)" = 1 ]; check "tls: $sd's TLS dial refuses a row marked only .none" $? "rc $(val $sd tls-nonepub-rc), refusal lines $(val $sd tls-nonepub-refused)"
			[ "$TLSWRONG" = 1 ] || { [ "$(num "$(val $sd tls-handed)" 0)" = 1 ] && [ "$(num "$(val $sd tls-refused)" 1)" = 0 ] && [ "$(num "$(val $sd tls-hs-ok)" 0)" -ge 1 ] && [ "$(num "$(val $sd tls-txsw)" 0)" = 1 ] && [ "$(num "$(val $sd tls-rxsw)" 0)" = 1 ]; check "tls: $sd's link reaches the message threads after a handshake its tlshd completed, kTLS on both directions" $? "handed $(val $sd tls-handed), refused $(val $sd tls-refused), tlshd completions $(val $sd tls-hs-ok) and failures $(val $sd tls-hs-failed), kTLS tx $(val $sd tls-txsw) rx $(val $sd tls-rxsw), wait $(val $sd tls-wait-tenths) tenths"; }
			[ "$(num "$(val $sd tls-cap-listening)" 0)" = 1 ] && [ "$(num "$(val $sd tls-cap-bytes)" 0)" -gt 0 ] && [ "$(num "$(val $sd tls-cap-magic)" 1)" = 0 ] && { [ "$TLSWRONG" = 1 ] || [ "$(num "$(val $sd tls-cap-appdata)" 0)" -gt 0 ]; }; check "tls: $sd's capture of the relay port holds no dmsg header$([ "$TLSWRONG" = 1 ] || echo ", and TLS application records")" $? "$(val $sd tls-cap-bytes) bytes, dmsg headers $(val $sd tls-cap-magic), application records $(val $sd tls-cap-appdata)"
		else
			[ "$(num "$(val $sd tls-cap-listening)" 0)" = 1 ] && [ "$(num "$(val $sd tls-cap-magic)" 0)" -ge 8 ]; check "control: $sd's capture of a plaintext link through the raw relay holds the dmsg header" $? "$(val $sd tls-cap-bytes) bytes, dmsg headers $(val $sd tls-cap-magic)"
		fi
	done
fi
for sd in A B; do
	# The report check below says nothing on a sanitizer kernel unless the
	# module loaded there carries the instrumentation.
	if [ "$sd" = A ]; then na=$ASAN_A; nu=$UBSAN_A; else na=$ASAN_B; nu=$UBSAN_B; fi
	if [ "$WANT_ASAN" = y ]; then
		[ "$na" -ge 1 ]; check "$sd: the module carries the instrumentation its kernel tree configures" $? "$na __asan and $nu __ubsan import(s)"
	else
		[ "$na" = 0 ]; check "$sd: the module carries no KASAN instrumentation, its kernel tree configuring none" $? "$na __asan and $nu __ubsan import(s); a KASAN report cannot be emitted on this kernel"
	fi
	# under the route control the connection device's refusal is a
	# warning by design, and the only one allowed
	kw=$(num "$(val $sd kernel-warnings)" 1)
	[ "$ROGATE" = control ] && [ "$sd" = B ] && kw=$((kw - $(num "$(val B conn-warnings)" 0)))
	[ "$kw" = 0 ] && [ "$(num "$(val $sd lockdep-saturated)" 1)" = 0 ] && [ "$(num "$(val $sd klog-alive)" 0)" = 1 ]; check "$sd: no kernel warning, lockdep or sanitizer report" $? "$(val $sd kernel-warnings) of which the connection device's refusals $(val $sd conn-warnings), lockdep table full $(val $sd lockdep-saturated), log stream alive $(val $sd klog-alive)"
	be=$(num "$(val $sd snap-blockset-equal)" 0); bs=$(num "$(val $sd snap-blockset-stale)" 1)
	# B's pass prints once per target it takes, and the defect this reads
	# shows only on a target after a link's first, so every target taken
	# in the same log must have its own print, and the pass at least one
	bw=0; tw=0; [ "$sd" = B ] && [ "$PASS" = 1 ] && [ "$SNAPROUTE" != control ] && { bw=1; tw=$(num "$(val B snap-targets-taken)" 1); }
	[ "$bs" = 0 ] && [ $((be + bs)) -ge "$bw" ] && [ "$(num "$(val $sd snap-target-prints)" 0)" -ge "$tw" ]; check "$sd: every snapshot copies its element's root as last flushed" $? "equal $(val $sd snap-blockset-equal), stale $(val $sd snap-blockset-stale), targets taken $(val $sd snap-targets-taken), $(val $sd snap-target-prints) of them with their own print$( [ "$bw" = 0 ] && echo ', none required: only the slave under the pass is held to a print')"
	case "$CUT$sd" in masterA|slaveB) cw=2;; *) cw=1;; esac	# a power-cut guest loads twice, once per boot
	[ "$LCUT" = 1 ] && [ "$sd" = "$ecsd" ] && cw=2	# so does the guest a lease cell cut
	c=$(grep "^$sd " "$W/out" | grep -o kmemleak-cleared | wc -l); k=$(val $sd kmemleak); m=$(nval $sd kmemleak)	# counted by occurrence, so a second marker glued to a line or beside the first on one line is a second clear
	u=$(val $sd kmemleak-unloaded); n=$(nval $sd kmemleak-unloaded); r=$(nval $sd kmemleak-unloaded-range)
	[ "$c" = "$cw" ] && [ "$k" = 0 ] && [ "$m" = 1 ] && [ "$n" = 1 ] && [ "$r" = 1 ] && [ "${u:-1}" = 0 ]; check "$sd: kmemleak finds nothing of hammer2's" $? "cleared $c time(s), $k printed $m time(s), after the unload ${u:-unread}, printed $n time(s) after $r range line(s)"
	[ "$(val $sd rmmod)" = ok ] && [ "$(num "$(val $sd threads-final)" 9)" = 0 ]; check "$sd: the module unloads with no message thread" $? "rmmod $(val $sd rmmod), threads $(val $sd threads-final)"
done
if [ "$RAW" = 1 ]; then
	set -- $(sed -n 's/.*pair done raw bytes a>b \([0-9]*\) b>a \([0-9]*\) magic a>b \([0-9]*\) b>a \([0-9]*\).*/\1 \2 \3 \4/p' "$W/relay.out" | tail -1)
	rab=$(num "${1:-}" 0) rba=$(num "${2:-}" 0) mab=${3:-none} mba=${4:-none}
	if [ "$TLSWRONG" = 1 ]; then
		# The server checks the PSK binder before any ServerHello, and
		# tlshd 1.5.0 sends no alert on a failed handshake
		# (src/tlshd/handshake.c:105-123), so only the ClientHello
		# crosses: A's side may read 0.
		[ "$rba" -gt 0 ] && [ "$mab" = 0 ] && [ "$mba" = 0 ]; check "relay: B's ClientHello crosses the raw relay and no dmsg header either way" $? "a>b $rab bytes, b>a $rba, headers $mab and $mba, trace wire-run-$stamp.trace"
	elif [ "$TLS" = 1 ]; then
		# The match is four bytes at any offset, which ciphertext hits by
		# chance once in 2^32 bytes: H2_LEASE=full moves 14.5 GB a>b and
		# read 8. A plaintext link carries a header per message, hundreds
		# of thousands at that volume, so the bound is four times chance
		# plus 8 each way, and the control below still reads at least 8.
		hab=$((rab / 1073741824 + 8)) hba=$((rba / 1073741824 + 8))
		[ "$rab" -gt 0 ] && [ "$rba" -gt 0 ] && [ "$(num "$mab" 999999999)" -le "$hab" ] && [ "$(num "$mba" 999999999)" -le "$hba" ]; check "relay: bytes cross both ways through the raw relay and no dmsg header among them beyond chance" $? "a>b $rab bytes, b>a $rba, headers $mab and $mba (bounds $hab and $hba), trace wire-run-$stamp.trace"
	else
		[ "$rab" -gt 0 ] && [ "$rba" -gt 0 ] && [ "$(num "$mab" 0)" -ge 8 ] && [ "$(num "$mba" 0)" -ge 8 ]; check "control: the raw relay counts the dmsg header in a plaintext link's bytes both ways" $? "a>b $rab bytes, b>a $rba, headers $mab and $mba, trace wire-run-$stamp.trace"
	fi
else
relay_frames=$(sed -n 's/.*pair done frames \([0-9]*\).*/\1/p' "$W/relay.out" | tail -1)
[ "$(num "$relay_frames" 0)" -ge 8 ]; check "relay: the trace holds the exchange, every frame a decision line" $? "$relay_frames frames, trace wire-run-$stamp.trace"
fi

echo "wire: $checks check(s), $fail failed"
[ "$fail" = 0 ] || exit 1
[ -z "$VOID" ] || { echo "wire: VOID: $VOID" >&2; exit 2; }

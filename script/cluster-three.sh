#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Three masters on three hosts: the lease over N members, stage 4 of
# doc/LEASE_PROTOCOL_DESIGN.md. Guests A, B and C each hold a MASTER CL of
# one cluster id, ROOT mounted beside it, and a link to each of the other
# two: one relay of test/h2loop.c on this host per pair, one pre-shared key
# per pair, two copyinfo rows a guest. cluster-wire.sh reads two hosts; what
# this one adds is what only a third can show.
#
# The guests' scripts are cluster-wire.sh's own (its common.sh, setup.sh,
# lease.sh, tls.sh and down.sh, read out of that file), so a verb means here
# what it means there; three.sh below holds what a second link needs.
#
# P is the member of the lowest pfs_fsid, which an even start elects. The
# run, on one boot of each guest:
#
#   1  P is elected by three votes; the other two register it as their
#      source and copy its first file; P's fsyncs are answered.
#   2  the relay between P and N is stopped until both end that link. N is
#      the member at the higher cut, so it leads the one it still reaches,
#      and it asks for a term: the other member's promise to P holds, so the
#      gather is refused, twice, and no term has moved. P, renewed by one
#      member of two, keeps its term past the bound N's silence would have
#      ended, and its fsyncs are answered.
#   3  the relay runs again and P and N dial; N registers P again and copies
#      what it missed.
#   4  the relay between P and the other member is stopped, and P writes
#      before either end has noticed: N answers each fsync at its own pace
#      and none waits for the silent member, which then joins again.
#   5  P is remounted read-only, releasing its term, and the member at P's
#      cut takes the next with P's vote, waiting for nothing. The third
#      member's source holds no term any more: its pass copies nothing, the
#      element goes, and it finds the new holder. Both copy the holder's
#      next file, and the three CLs then compare entry for entry.
#   6  the third member's volume is filled to 64 MiB above its reserve and
#      that figure credited: the holder still takes a 256 MiB file, since a
#      majority stores it without that member (F1).
#
# That is H2_THREE=handover, the default. The other cells are rows of the
# note's section 13 that need a third member, each on fresh volumes:
#
#   lost      the holder's power is cut after an fsync that one member
#             acknowledged and with a file no member did. The member without
#             the first is refused a term, the one holding it is elected; the
#             old holder boots, is refused, and its demotion pass loses its
#             source to a second power cut and finishes from the third holder.
#   minority  the holder is cut off from both others, which elect one of
#             themselves; it is refused alone and after the heal, and rejoins
#             as a replica.
#   suspend   the holder's machine is suspended to memory and the other two
#             elect one of themselves. Woken, it must find its bound passed
#             before it answers a read; then as minority's heal. The guest
#             needs <suspend-to-mem enabled='yes'/> and no watchdog that resets.
#   quorum    both others lose power under the holder's fsyncs, one after the
#             other. The first returns on an image taken before the writes and
#             is refused; the holder is elected with its vote and overwrites
#             it. H2_THREE_CONTROL=1 lets the holder's fsyncs wait for no one.
#   missed    the holder writes a block no member copies and is cut off; the
#             next holder writes the same block at the same transaction id,
#             the third member copies it and is elected in turn. The first
#             comes back two terms later: its demotion pass must take the
#             block, whose id is the source's and whose content is not. A
#             second file is written beside it, since a pass asks its source
#             ahead for every file but the first.
#   vote      a candidate is held between its gather and its request while the
#             old holder is elected again, has an fsync acknowledged by the
#             third member and lets the term go. Both refuse the candidate,
#             whose records are older than theirs.
#   slave     C holds a SLAVE of the cluster: no member, never asked for a
#             vote, it copies each holder in turn through a handover, lets
#             go of one whose term lapsed while the link to it stayed up,
#             and finds the next.
#   stale     a member reads, through the link, a file no member copied (it is
#             held in a pass that copies: until then it reads its own), and
#             the holder's power is cut. Elected, it must not serve the file
#             from its memory: neither its element nor the other's holds it.
#   member    a member leaves and comes back. The holder deletes its row with
#             the link up, which moves nothing in the term; it unmounts with
#             both peers silent, inside the bound; no term is granted while
#             the other two count differently, and one is once both rows are
#             gone, a voter whose remote_timeout_ms differs granting none
#             before; the last row's delete is refused. Then rows on every
#             device, its links last, and it is elected. Two rows more on
#             its own device then raise what its fsync waits for, and a
#             snapshot of the holder's tree, whose cluster id is its own, is
#             mounted read-write and written with no term.
#   leave     a member held inside the pass that copies the holder's last file
#             leaves the cluster: its rows are turned into no master's. It
#             reads its own copy, is elected alone, puts back the unfinished
#             pass, writes and waits for nobody, and no MASTER row brings it
#             back. The two that stay move the lease between them, and take
#             no vote and no byte from it; the one that holds it cannot leave
#             as it writes. Then one of the two is replaced by a blank member
#             under the row the other has for it. The one that left returns
#             as a blank member, whose PFS cannot be made before the old
#             one's rows are deleted. It leaves once more, its cluster not
#             mounted since the device was, mounts and reads its own copy
#             with no link up, and is replaced in the same term on new keys,
#             a stranger to the holder, which then outlives the third's silence.
#   replace   one member leaves, and of the two that stay the holder lets its
#             term go, leaves too and writes alone, which its replica is given
#             nothing of. Then its cluster
#             is deleted and a blank member made on its host and dialed. The
#             one with the acknowledged files stays read-only over several
#             polls, reads nothing from the blank one, is then elected by its
#             vote, and gives it the files.
#   form      first, on a PFS and a row of its own: the row says the PFS had a
#             file, so with the PFS deleted no blank master is made under it,
#             and a slave is.
#             Then a cluster is made around a PFS that has a file, beside two blank
#             members of which one has the lower pfs_fsid. The blank one is
#             refused the first term, the one with the file is elected and
#             gives it to both. Then a member is made that brings a file of
#             its own: no pass takes it away. Blank, the member copies all.
#   midpass   the holder's power is cut while both others are held inside the
#             pass that copies its last file. The one elected has the file on
#             its media in part and no pass verified it, so its election rolls
#             its tree back to the last pass that did before it serves a read.
#   prepare   the holder lets its term go and asks for the next, and its
#   persist   power is cut at that phase of the election: every record read
#   grant     and nothing granted, its own grant on its media and nothing
#             asked, or a majority's grants counted and nothing held. The
#             other two elect one of themselves, in persist at the number the
#             candidate had promised itself. The candidate boots, is refused
#             and rejoins as a replica.
#   client    the holder's power is cut while an fsync waits, the file on its
#             own media and on no other. It boots first, leads by its held
#             record and is elected by all three, and both others take the
#             file. A majority that goes on without such a write is lost's wu.
#             H2_THREE_CONTROL=1 leaves the others' sync threads frozen.
#   nobody    a member asks for the next term in the moment between the lapse
#             of its own promise to the holder and the other member's next one,
#             grants the term to itself, is refused by the other, and so holds
#             rows that name a term nobody won, above the holder's, which never
#             lapsed. It must follow the holder again, copy what it missed,
#             and be elected later. The bound is 30 s here, set on all three.
#   two       a second cluster CM of the same three hosts, over the same three
#             links. P holds both for 30 s, writing both at once, so each other
#             member renews two terms on one link. CM is then handed to Q, the
#             member whose last copy of it has the lower cut, and
#             P writes CL while Q writes CM, 30 s, each the other's replica.
#             The link between the two writers is stopped and both write on,
#             each answered by the third member; it returns and both catch up.
#
# H2_THREE_KO loads a prebuilt HAMMER2_LOCKDEBUG module on all three in
# place of the build, which is how a control runs. The controls, each a
# scratch build with one rule taken out, and the check each must fail, are
# in doc/history/harness-notes.md.
#
# A quorum of links is not a network: every guest runs on this host's one
# clock, and nothing here measures a rate.
#
# many: H2_MEMBERS masters, 3 to 8 and 5 unless named, each linked to every
#   other, so the relays take as many ports as there are pairs. Of n members
#   a holder needs n / 2 others: 1 of three, 2 of four or five.
#   1  the sync threads of all but one fewer than it needs are frozen. P's
#      fsync has the file on its own media and on those, and must not return
#      until one more member's thread runs.
#   2  the relays between two halves are stopped, P in the smaller one. P's
#      fsync answers EIO at its bound. The larger half elects a holder at
#      term 2; of an even count neither half may, and nobody writes until
#      the links are back.
#   3  as many guests as a majority can spare lose their power at once, and
#      the holder's fsyncs are still answered.
#   4  one more member's links are stopped: the holder's fsync answers EIO,
#      and it is elected again, at term 3, when that member is back.
#   5  the lost guests boot and copy what they missed.
#   Its control is a module that takes one member for a majority's others.
#
# Exit 0 when every check passed, 1 when one failed, 2 when the run could
# not be made or read.
set -u
cd "$(dirname "$0")/.." || exit 2
GA=${H2_GUEST_A:-artix-s6-h2e}; SA=${H2_GUEST_A_SSH:-root@192.168.122.70}
GB=${H2_GUEST_B:-artix-s6-h2f}; SB=${H2_GUEST_B_SSH:-root@192.168.122.71}
GC=${H2_GUEST_C:-artix-s6-h2g}; SC=${H2_GUEST_C_SSH:-root@192.168.122.72}
FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
HOST_ADDR=${H2_HOST_ADDR:-192.168.122.1}
GD=${H2_GUEST_D:-}; SD=${H2_GUEST_D_SSH:-}; GE=${H2_GUEST_E:-}; SE=${H2_GUEST_E_SSH:-}
GF=${H2_GUEST_F:-}; SF=${H2_GUEST_F_SSH:-}; GG=${H2_GUEST_G:-}; SG=${H2_GUEST_G_SSH:-}
GH=${H2_GUEST_H:-}; SH=${H2_GUEST_H_SSH:-}
PORT=${H2_RELAY_PORT:-4811}	# and one more for each pair after the first
SEED=${H2_WIRE_SEED:-1}
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2")}
HAMMER2=${H2_HAMMER2:-$(command -v hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2")}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
SSH="ssh -o BatchMode=yes -o ConnectTimeout=5 -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
RUNSECS=300; grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=1200
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} $SSH"
W=$(mktemp -d) || exit 2
PIDS=; GUESTS_SET=
CELL=${H2_THREE:-handover} CTL=${H2_THREE_CONTROL:-0}
case $CELL:$CTL in handover:0|lost:0|minority:0|suspend:0|quorum:[01]|missed:0|vote:0|slave:0|member:0|leave:0|replace:0|form:0|midpass:0|prepare:0|persist:0|grant:0|client:[01]|stale:0|two:0|many:0|nobody:0) ;; *) echo "three: COULD-NOT-RUN: no cell $CELL with control $CTL" >&2; exit 2;; esac
cnr() { [ "${fail:-0}" = 0 ] || { echo "three: ended at a premise that did not hold, $fail failed; the run's other checks were not read: $*"; exit 1; }; echo "three: COULD-NOT-RUN: $*" >&2; exit 2; }
NM=3; [ $CELL != many ] || NM=${H2_MEMBERS:-5}
case $NM in 3) GS="A B C";; 4) GS="A B C D";; 5) GS="A B C D E";; 6) GS="A B C D E F";; 7) GS="A B C D E F G";; 8) GS="A B C D E F G H";; *) cnr "a cluster of $NM members; the cell takes 3 to 8";; esac
sshof() { eval "echo \"\$S$1\""; }
domof() { eval "echo \"\$G$1\""; }
low() { printf %s "$1" | tr A-H a-h; }
PAIRS=; for g in $GS; do for h in $GS; do [ "$h" = "$g" ] || case $PAIRS in *"$h$g"*) ;; *) PAIRS="$PAIRS $g$h";; esac; done; done
pair() { case $PAIRS in *"$1$2"*) echo "$1$2";; *) echo "$2$1";; esac; }
for g in $GS; do [ -n "$(domof $g)" ] && [ -n "$(sshof $g)" ] || cnr "no guest $g named (H2_GUEST_$g, H2_GUEST_${g}_SSH)"; done

guest_off() {	# guest_off <side>: unmount, unload, detach its volume
	d=$(domof "$1")
	[ "$($VIRSH domstate "$d" 2>/dev/null)" != running ] ||
		timeout 45 $SSH "$(sshof "$1")" 'umount -f /mnt/h2m 2>/dev/null; umount -f /mnt/h2c 2>/dev/null; umount -f /mnt/h2r 2>/dev/null; rmmod hammer2 2>/dev/null; true' >/dev/null 2>&1
	$VIRSH detach-disk "$d" vdb --live >/dev/null 2>&1
	$VIRSH detach-disk "$d" vdb --config >/dev/null 2>&1
}
cleanup() {
	rc=$?
	for p in $PIDS; do kill -CONT "$p" 2>/dev/null; kill "$p" 2>/dev/null; done
	[ "$rc" = 2 ] && [ -n "$GUESTS_SET" ] && for g in $GS; do guest_off $g; done
	rm -rf "$W"
}
trap cleanup EXIT

command -v virsh >/dev/null 2>&1 || cnr "no virsh"
for f in "$NEWFS" "$HAMMER2" "$FSCK"; do [ -x "$f" ] || cnr "no utility at $f (H2_NEWFS, H2_HAMMER2, H2_FSCK)"; done
[ -d "$FIXDIR" ] || cnr "no $FIXDIR"
[ -r "$KDIR/.config" ] || cnr "no kernel tree at $KDIR"
for g in $GS; do $VIRSH domstate "$(domof $g)" >/dev/null 2>&1 || cnr "no guest $(domof $g)"; done

# the guest half, out of cluster-wire.sh
for f in common.sh setup.sh lease.sh tls.sh down.sh; do
	awk -v h="cat > \"\$W/$f\" <<'GUEST'" '$0 == h { on = 1; next } on && $0 == "GUEST" { exit } on' script/cluster-wire.sh > "$W/$f"
	[ -s "$W/$f" ] || cnr "script/cluster-wire.sh holds no guest script $f"
done
cat > "$W/three.sh" <<'GUEST'
# three <verb>: what a member with two links needs beside lease.sh.
# key <peer> <role> <identity>: the pair's PSK from stdin into the ring
# tls.sh key made, its dial arguments under the peer's name; first <peer>:
# tls.sh key's own arguments kept under that name; row <peer> <clid> <host>
# <port> [slave]: the row that dials it, of a MASTER or a SLAVE; rid <peer>
# <copyid>: that row's id on a guest booted again; dial <tag> <peer>: that row dialed;
# up <tag>: the links handed in since the last up, awaited 15 s; src <tag> <n>: the holder's element registered for
# the nth time, awaited 60 s; seen <tag>: links ended as silent so far, and
# silent <tag> <n>: the nth awaited 40 s; lat <tag> <count> <secs>: fsyncs of
# 4 KiB files one after another until either runs out, those answered 0, the
# slowest in ms and the links ended meanwhile; has <tag> <name>: a file on
# this member's own media, awaited 180 s, then the thread idle and ROOT
# synced; cut <tag>: the cut of its last level; gather <tag>: the gathers this
# member refused by a renewal's promise; ended <tag>: the last line
# of a term's end; own <tag> <name>: a file awaited 20 s on this member's own
# media; more <tag> <writer> <n>: n more fsyncs of lease.sh bgacks answered 0,
# awaited 60 s; frz <tag> and thw <tag>: ROOT synced and frozen, so the host
# can copy the volume, and thawed; zzz <tag> <name>: suspended to memory, and
# at once on waking that file read and another made; woke <tag>: how each was
# answered, and the clocks' account of the sleep; left <tag>: elements gone since their member held no term;
# gone <tag> <n>: a SLAVE's idle sources let go for the same past the nth,
# awaited 40 s;
# over <tag> <name>: the one block of a file written and fsynced, tid <tag>
# <name>: that block's transaction id and check code on this member's media,
# and the blocks its passes found with their source's id and not its content;
# big <tag> <MiB>: a file of random bytes and its fsync; del <tag> <peer>: the
# row that dials it deleted, the rows left, the links and elements ended
# meanwhile; leave <tag>: CL and ROOT unmounted, the time and the link
# threads left; back <tag>: mounted again as lease.sh boot mounts them
# The second cluster's: mk [<clid>]: CM made, a MASTER of that cluster id,
# and mounted read-only; mrw and mro <tag>: CM taken and let go by a remount;
# wr <tag> <secs> <name:dir> ...: a writer a directory, all at once, a 4 KiB
# file and its fsync ten times a second, then one file lease-<name>; mcut
# <tag>: the cut of the last CM snapshot copied; moff: CM unmounted
P=/sys/module/hammer2/parameters
RG='remote element CL registered at clindex 1'
IDL='syncsnap: idle clindex'
SI='HM2 peer silent for'
GN='detached: it does not hold the lease'
HD='cluster link handed to the message threads'
D=/run/h2tls
M=/mnt/h2m
case $1 in
key)
	read -r psk
	[ "${#psk}" = 64 ] || { echo "three: COULD-NOT-RUN: the key step read no 64-digit payload on stdin"; exit 2; }
	ring=$(cat $D/ring)
	k=$(printf %s "$psk" | keyctl padd psk "$4" $ring) && keyctl setperm $k 0x3f0b0000 || { echo "three: COULD-NOT-RUN: the second key could not be made"; exit 2; }
	if [ "$3" = server ]; then echo "--tls-role server --tls-keyring $ring --tls-key $k"; else echo "--tls-role client --tls-key $k"; fi > $D/args-$2
	echo "key-$2 1"
	;;
first)
	cp $D/args $D/args-$2; echo "key-$2 1"
	;;
row)
	mkdir -p /tmp/h2keys; touch /tmp/h2keys/$2.pub
	/tmp/h2service add $R --clid "$3" --label $2 --path "span:$4:$5" $([ "${6:-}" = slave ] && echo --type slave) > /tmp/h2three.row; echo "row-$2-rc $?"
	sed -n 's/^h2service: added copyid=//p' /tmp/h2three.row > /tmp/h2three.id-$2
	echo "row-$2 $(cat /tmp/h2three.id-$2)"
	sync -f $R
	;;
rid)
	mkdir -p /tmp/h2keys; touch /tmp/h2keys/$2.pub; echo "$3" > /tmp/h2three.id-$2; echo "rid-$2 $3"
	;;
own)
	n=0; f=0
	while [ $n -lt 20 ]; do
		f=$(hammer2 -v show /dev/vdb 2>/dev/null | grep -c "filename \"lease-$3\""); [ "$f" = 0 ] || break
		sleep 1; n=$((n + 1))
	done
	echo "$2-media $f"
	;;
more)
	oks() { awk '$2 == 0 { c++ } END { print c + 0 }' /tmp/h2ba-$3; }
	c0=$(oks "$@"); n=0; until [ "$(oks "$@")" -ge $((c0 + $4)) ] || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
	echo "$2-from $c0"; echo "$2-more $(( $(oks "$@") - c0 ))"
	;;
frz)
	sync -f $R; fsfreeze -f $R; echo "$2-frz $?"
	;;
thw)
	fsfreeze -u $R; echo "$2-thw $?"
	;;
zzz)
	grep -q deep /sys/power/mem_sleep || { echo "three: COULD-NOT-RUN: this guest has no suspend to memory"; exit 2; }
	echo deep > /sys/power/mem_sleep; rm -f /tmp/h2three.woke
	cat > /tmp/h2three-zzz.sh <<-EOF
	clocks() { python3 -c 'import time; print(int(time.clock_gettime(time.CLOCK_BOOTTIME) - time.clock_gettime(time.CLOCK_MONOTONIC)))'; }
	c0=\$(clocks); sleep 1
	echo mem > /sys/power/state; src=\$?
	cat $C/lease-$3 > /dev/null 2> /tmp/h2three.rerr; rrc=\$?
	touch $C/lease-$2 2> /tmp/h2three.werr; wrc=\$?
	{ echo "$2-slept-rc \$src"; echo "$2-slept \$((\$(clocks) - c0))"
	  echo "$2-read \$rrc \$(sed 's/.*: //' /tmp/h2three.rerr | head -1)"
	  echo "$2-make \$wrc \$(sed 's/.*: //' /tmp/h2three.werr | head -1)"; } > /tmp/h2three.tmp
	mv /tmp/h2three.tmp /tmp/h2three.woke
	EOF
	setsid sh /tmp/h2three-zzz.sh > /dev/null 2>&1 < /dev/null &
	;;
woke)
	n=0; until [ -s /tmp/h2three.woke ] || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
	cat /tmp/h2three.woke
	;;
dial)
	/tmp/h2service dial $R --keys /tmp/h2keys --copyid "$(cat /tmp/h2three.id-$3)" $(cat $D/args-$3) ${4:-} ${5:-} > /tmp/h2three.dial 2>&1; echo "$2-$3-rc $?"
	sed 's/^/dial /' /tmp/h2three.dial
	;;
up)
	h0=$(cat /tmp/h2three.up 2>/dev/null || echo 0)
	n=0; until [ "$(klog "$HD")" -gt "$h0" ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done
	klog "$HD" > /tmp/h2three.up; echo "$2-handed $(( $(cat /tmp/h2three.up) - h0 ))"
	;;
src)
	n=0; until [ "$(klog "$RG")" -ge "$3" ] || [ $n -ge 300 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-reg $(klog "$RG")"; echo "$2-wait $((n / 5))"
	;;
fresh)	# fresh <tag>: the device let go and ROOT mounted again, CL not, as after a boot
	umount $R; a=$?; mount -t hammer2 /dev/vdb@ROOT $R; echo "$2-rc $a $?"; klog "$RG" > /tmp/h2three.reg0
	;;
joined)	# joined <tag>: one registration more than fresh counted
	i=$(cat /tmp/h2three.reg0); n=0; until [ "$(klog "$RG")" -gt "$i" ] || [ $n -ge 300 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-more $(($(klog "$RG") > i))"
	;;
seen)
	echo "$2-silent0 $(klog "$SI")"; echo "$2-reg0 $(klog "$RG")"
	;;
silent)
	n=0; until [ "$(klog "$SI")" -ge "$3" ] || [ $n -ge 200 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-silent $(klog "$SI")"
	;;
pend)	# pend <tag> <t>: whether lease.sh bgw's fsync has still to return
	[ -s /tmp/h2bg-$3 ] && echo "$2-pending 0" || echo "$2-pending 1"
	;;
lat)
	mkdir -p $C/lease-$2; s0=$(klog "$SI"); i=0; ok=0; max=0; end=$(($(date +%s%N) + $4 * 1000000000))
	while [ $i -lt "$3" ] && [ "$(date +%s%N)" -lt $end ]; do
		t0=$(date +%s%N)
		dd if=/dev/urandom of=$C/lease-$2/f$i bs=4096 count=1 conv=fsync 2> /tmp/h2three.err && ok=$((ok + 1))
		ms=$(( ($(date +%s%N) - t0) / 1000000 )); [ $ms -le $max ] || max=$ms
		i=$((i + 1))
	done
	echo "$2-n $i"; echo "$2-ok $ok"; echo "$2-max $max"; echo "$2-err $(grep '^dd:' /tmp/h2three.err | head -1 | sed 's/.*: //')"
	echo "$2-ended $(( $(klog "$SI") - s0 ))"
	;;
has)
	n=0; f=0
	while [ $n -lt 90 ]; do
		f=$(hammer2 -v show /dev/vdb 2>/dev/null | grep -c "filename \"lease-$3\""); [ "$f" = 0 ] || break
		sleep 2; n=$((n + 1))
	done
	echo "$2-media $f"; echo "$2-wait $((n * 2))"
	i0=$(klog "$IDL"); n=0; until [ "$(klog "$IDL")" -gt "$i0" ] || [ $n -ge 150 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-idle $(( $(klog "$IDL") - i0 ))"
	sync -f $R; echo "$2-sync-rc $?"
	;;
cut)
	echo "$2-cut $(kl | sed -n 's/.*syncsnap: level clindex [0-9]* cut \([0-9a-f]\{16\}\) error 0$/\1/p' | tail -1)"
	;;
moved)	# from letting CM's former holder go to the next snapshot asked of a holder, and to the
	# letting go from the last hint before it
	kl | awk -v k="$2" '
		/remote element CM at .* detached: it does not hold/ || /remote snapshot CM\.h2sync-src/ || /lease: hint from CM for/ {
			match($0, /\[ *[0-9]+\.[0-9]+\]/); t = substr($0, RSTART + 1, RLENGTH - 2) * 1000
			if (/detached/) { d = t; ms = -1; w = h ? t - h : -1 } else if (/hint/) h = t
			else if (d && ms < 0) ms = t - d
		}
		END { printf "%s-moved %d\n%s-asked %d\n", k, d ? ms : -1, k, d ? w : -1 }'
	;;
ended)
	echo "$2-end $(kl | grep 'lease term [0-9]* \(released\|ended held\)' | tail -1 | sed 's/.*lease term/term/')"
	;;
left)
	echo "$2-left $(klog "detached: it does not hold this member's term")"
	echo "$2-idle $(klog "$GN")"
	echo "$2-nopass $(kl | grep 'source holds term 0, ' | grep -c 'no pass, delete error 0')"
	echo "$2-first $(klog 'first pass in term')"
	echo "$2-first-line $(kl | grep 'first pass in term' | tail -1 | sed 's/.*first pass in //')"
	;;
gone)
	n=0; until [ "$(klog "$GN")" -gt "$3" ] || [ $n -ge 200 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-gone $(( $(klog "$GN") - $3 ))"; echo "$2-wait $((n / 5))"
	;;
rows)	# rows <tag>: whether this member left a term nobody won
	e='hammer2: lease term [0-9]* was won by nobody'
	echo "$2-lapses $(klog 'lease: term [0-9]* lapsed')"; echo "$2-followed $(klog "$e")"; echo "$2-line $(kl | grep "$e" | tail -1 | sed 's/.*hammer2: //')"
	;;
gather)
	echo "$2-gathers $(klog 'lease gather by .*: no term granted for .*, promised by a renewal')"
	;;
over)	# over <tag> <file> [file]: a block of the file written again, and one of the other in the same moment
	t0=$(date +%s%N)
	[ -z "$4" ] || dd if=/dev/urandom of=$C/lease-$4 bs=64k count=1 conv=notrunc,fsync 2> /dev/null &
	dd if=/dev/urandom of=$C/lease-$3 bs=64k count=1 conv=notrunc,fsync 2> /tmp/h2three.err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"; echo "$2-err $(grep '^dd:' /tmp/h2three.err | head -1 | sed 's/.*: //')"; wait
	;;
tid)
	echo "$2-tid $(hammer2 -v show /dev/vdb 2>/dev/null | awk -v want="$(printf %x "$(stat -c %i $C/lease-$3)")" '
	/filename "CL"$/ && !on && !past { on = 1; next }
	on && /^ *} \(inode\.[0-9]*, "CL"\)/ { exit }
	!on { next }
	/^ *(inode|dirent|indirect|empty)\.[0-9]/ { d = 0 }
	/^ *data\.[0-9]/ { d = 1 }
	!d && $1 == "inum" { i = $2; sub(/^0x0*/, "", i) }
	d && i == want && match($0, /mod=[0-9a-f]+/) { t = substr($0, RSTART + 4, RLENGTH - 4) }
	d && i == want && match($0, /xxh=[0-9a-f]+/) { print t, substr($0, RSTART + 4, RLENGTH - 4); exit }')"
	echo "$2-twice $(klog 'syncsnap: one tid, two contents')"
	;;
del)
	e0=$(klog 'ending the link\|remote element CL at clindex 1 detached'); h0=$(threads)
	/tmp/h2service del $R --copyid "$(cat /tmp/h2three.id-$3)" > /tmp/h2three.del 2>&1; echo "$2-rc $?"
	echo "$2-err $(sed -n 's/^h2service: REMOTE_DEL: //p' /tmp/h2three.del)"
	echo "$2-rows $(/tmp/h2service scan $R | sed -n 's/^h2service: \([0-9]*\) row(s)$/\1/p')"
	sleep 2; echo "$2-ended $(( $(klog 'ending the link\|remote element CL at clindex 1 detached') - e0 + h0 - $(threads) ))"
	;;
way)	# way <tag> <file>: a snapshot of CL, a PFS of a cluster id of its own, written
	e0=$(klog 'hammer2: lease elect'); mkdir -p /mnt/h2out
	hammer2 snapshot $C OUT > /dev/null 2>&1; r=$?; mount -t hammer2 /dev/vdb@OUT /mnt/h2out; r="$r $?"
	echo "$2-sum $(sha256sum < /mnt/h2out/lease-$3 | cut -c1-16)"
	dd if=/dev/urandom of=/mnt/h2out/way bs=64k count=4 conv=fsync 2> /dev/null; r="$r $?"; sync -f /mnt/h2out; r="$r $?"
	umount /mnt/h2out; r="$r $?"; hammer2 -s $R pfs-delete OUT > /dev/null 2>&1; echo "$2-rc $r $?"
	echo "$2-elects $(( $(klog 'hammer2: lease elect') - e0 ))"
	;;
brings)	# brings <tag> <clid> <name> <row> ...: this host's CL made anew with no rows and written, a filesystem of its own
	t=$2 cl=$3 f=$4; shift 4
	umount $C; hammer2 -s $R pfs-delete CL > /dev/null 2>&1; echo "$t-delpfs $?"
	for w; do /tmp/h2service del $R --copyid "$(cat /tmp/h2three.id-$w)" > /dev/null 2>&1; done
	hammer2 -s $R -t MASTER -u "$cl" pfs-create CL > /dev/null 2>&1; echo "$t-create $?"
	sync -f $R; mount -t hammer2 /dev/vdb@CL $C; echo "$t-rw $?"
	dd if=/dev/urandom of=$C/lease-$f bs=64k count=16 conv=fsync 2> /dev/null; echo "$t-dd $?"
	echo "$t-sum $(sha256sum < $C/lease-$f | cut -c1-16)"
	mount -o remount,ro $C; echo "$t-ro $?"
	echo "$t-fsid $(hammer2 -s $R pfs-fsid CL 2>/dev/null)"
	;;
marks)	# marks <tag>: what a deleted PFS's row, made while it had a file, lets be made in its place
	hammer2 -s $R pfs-create OW > /dev/null 2>&1; cl=$(hammer2 -s $R pfs-clid OW)
	mkdir -p /mnt/h2ow; mount -t hammer2 /dev/vdb@OW /mnt/h2ow && echo own > /mnt/h2ow/own; echo "$2-own $?"; umount /mnt/h2ow
	id=$(/tmp/h2service add $R --clid "$cl" --label ow --path span:nobody:1 | sed -n 's/^h2service: added copyid=//p')
	hammer2 -s $R pfs-delete OW > /dev/null 2>&1; echo "$2-delpfs $?"
	hammer2 -s $R -t MASTER -u "$cl" pfs-create OW > /dev/null 2>&1; echo "$2-master $(($? != 0))"
	hammer2 -s $R -t SLAVE -u "$cl" pfs-create OW > /dev/null 2>&1; echo "$2-slave $?"
	hammer2 -s $R pfs-delete OW > /dev/null 2>&1; /tmp/h2service del $R --copyid "$id" > /dev/null 2>&1; echo "$2-delrow $?"
	hammer2 -s $R -t MASTER -u "$cl" pfs-create OW > /dev/null 2>&1; echo "$2-again $?"
	hammer2 -s $R pfs-delete OW > /dev/null 2>&1; echo "$2-gone $?"
	;;
kept)	# kept <tag> <name>: what a member that brought files still has after three polls
	sleep 16; echo "$2-media $(hammer2 -v show /dev/vdb 2>/dev/null | grep -c "filename \"lease-$3\"")"
	echo "$2-said $(klog 'has files from before its cluster')"
	;;
busy)	# busy <n>: the super-root's transaction ids moved on, as a used volume's are
	i=0; while [ $i -lt $2 ]; do hammer2 -s $R pfs-create T > /dev/null 2>&1; hammer2 -s $R pfs-delete T > /dev/null 2>&1; i=$((i + 1)); done; echo "busy $i"
	;;
regs)
	echo "$2-n $(klog 'remote element CL registered')"; echo "$2-hung $(klog 'detached: connection ended')"
	;;
anew|anewrow)	# anew <tag> <clid> <host> <row> <port> ...: this host's CL deleted and a blank one made; anewrow mounts it before its rows
	k=$1 t=$2 cl=$3 h=$4; shift 4
	bmount() { sync -f $R; mount -t hammer2 -o ro /dev/vdb@CL $C; echo "$t-cl $?"; }
	umount $C; hammer2 -s $R pfs-delete CL > /dev/null 2>&1; echo "$t-delpfs $?"
	hammer2 -s $R -t MASTER -u "$cl" pfs-create CL > /dev/null 2>&1; r=$?; echo "$t-early-rc $((r != 0))"
	r=; for w; do case $w in p*) /tmp/h2service del $R --copyid "$(cat /tmp/h2three.id-$w)" > /dev/null 2>&1; r="$r $?";; esac; done; echo "$t-dels${r}"
	hammer2 -s $R -t MASTER -u "$cl" pfs-create CL > /dev/null 2>&1; echo "$t-create $?"
	[ $k = anew ] || bmount
	for w; do
		case $w in p*) p=$w; continue;; esac
		/tmp/h2service add $R --clid "$cl" --label $p --path "span:$h:$w" | sed -n 's/^h2service: added copyid=//p' > /tmp/h2three.id-$p
	done
	[ $k = anewrow ] || bmount
	;;
cl)	# cl <tag> on|off: CL mounted read-only, or unmounted, ROOT staying
	if [ "$3" = on ]; then mount -t hammer2 -o ro /dev/vdb@CL $C 2> /tmp/h2three.cl; else umount $C 2> /tmp/h2three.cl; fi; echo "$2-rc $?"
	echo "$2-err $(head -1 /tmp/h2three.cl)"
	;;
quit)	# quit <tag> <row> <clid>: the row, of that cluster still, turned into no master's
	/tmp/h2service add $R --copyid "$(cat /tmp/h2three.id-$3)" --clid "$4" --label $3 --path span:left:1 --type "${5:-none}" > /dev/null 2> /tmp/h2three.quit; echo "$2-rc $?"
	echo "$2-err $(sed -n 's/^h2service: REMOTE_ADD: //p' /tmp/h2three.quit)"
	;;
leave)
	t0=$(date +%s%N)
	umount $C; echo "$2-cl-rc $?"; umount $R; echo "$2-root-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"
	echo "$2-threads $(threads)"; echo "$2-shut $(klog 'shitcanning unresponsive pipe')"
	;;
back)
	mount -t hammer2 /dev/vdb@ROOT $R; echo "$2-root-rc $?"
	mount -t hammer2 -o ro /dev/vdb@CL $C; echo "$2-cl-rc $?"
	;;
mk)
	hammer2 -s $R -t MASTER ${2:+-u "$2"} pfs-create CM > /dev/null 2>&1; echo "cm-create $?"
	sync -f $R; mkdir -p $M; mount -t hammer2 -o ro /dev/vdb@CM $M; echo "cm-mount $?"
	echo "cm-clid $(hammer2 -s $R pfs-clid CM)"; echo "cm-fsid $(hammer2 -s $R pfs-fsid CM)"
	;;
mrw)
	n0=$(klog 'hammer2: lease elect'); t0=$(date +%s%N)
	mount -o remount,rw $M 2> /tmp/h2three.err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"; echo "$2-err $(head -1 /tmp/h2three.err)"
	n=0; until [ "$(klog 'hammer2: lease elect')" -gt "$n0" ] || [ $n -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
	echo "$2-last $(kl | grep 'hammer2: lease elect' | tail -n +$((n0 + 1)) | tail -1 | sed 's/.*lease elect [^:]*: //')"
	lv='hammer2: lease cut .* released the tree this member holds'
	echo "$2-level $(klog "$lv")"; echo "$2-own $(kl | grep "$lv" | tail -1 | sed 's/.*lease cut \([0-9a-f]*\) .*/\1/')"
	echo "$2-mode $(awk -v m=$M '$2 == m { split($4, o, ","); print o[1] }' /proc/mounts)"
	;;
mro)
	mount -o remount,ro $M; echo "$2-rc $?"
	;;
wr)
	t=$2 s=$3; shift 3
	for w; do
		(	f=${w%%:*} d=${w#*:}/two-${w%%:*} i=0 ok=0 max=0 err=; end=$(($(date +%s) + s)); mkdir -p $d
			while [ "$(date +%s)" -lt $end ]; do
				t0=$(date +%s%N)
				if dd if=/dev/urandom of=$d/$f-$i bs=4096 count=1 conv=fsync 2> /tmp/h2wr-$f.err; then ok=$((ok + 1)); else err=${err:-$(grep '^dd:' /tmp/h2wr-$f.err | head -1 | sed 's/.*: //')}; fi
				ms=$(( ($(date +%s%N) - t0) / 1000000 )); [ $ms -le $max ] || max=$ms
				i=$((i + 1)); sleep 0.1
			done
			dd if=/dev/urandom of=${w#*:}/lease-$f bs=4096 count=1 conv=fsync 2> /dev/null; r=$?
			{ echo "$f-n $i"; echo "$f-ok $ok"; echo "$f-max $max"; echo "$f-err $err"; echo "$f-last $r"; } > /tmp/h2wr-$f.out
		) &
	done
	wait
	for w; do cat /tmp/h2wr-${w%%:*}.out; done
	echo "$t-lapsed $(klog 'lease: term [0-9]* lapsed')"
	;;
mcut)
	echo "$2-cut $(kl | sed -n 's/.*remote snapshot CM.h2sync-src tid \([0-9a-f]\{16\}\) .*/\1/p' | tail -1)"
	;;
moff)
	umount $M; echo "cm-umount $?"
	;;
big)
	t0=$(date +%s%N)
	dd if=/dev/urandom of=$C/lease-$2 bs=1M count="$3" conv=fsync 2> /tmp/h2three.err; echo "$2-rc $?"
	echo "$2-ms $(( ($(date +%s%N) - t0) / 1000000 ))"; echo "$2-err $(grep '^dd:' /tmp/h2three.err | head -1 | sed 's/.*: //')"
	echo "$2-mib $(( $(stat -c %s $C/lease-$2 2>/dev/null || echo 0) / 1048576 ))"
	;;
esac
GUEST

KO=$W/hammer2.ko
if [ -n "${H2_THREE_KO:-}" ]; then
	cp "$H2_THREE_KO" "$KO" 2>/dev/null || cnr "no module at $H2_THREE_KO"
else
	make -s clean >/dev/null 2>&1
	make -s KDIR="$KDIR" HAMMER2_LOCKDEBUG=1 >/dev/null 2>&1 && cp src/sys/fs/hammer2/hammer2.ko "$KO" || cnr "the module did not build against $KDIR"
fi
KO_SUM=$(sha256sum < "$KO" | cut -c1-16); ko_rel=$(modinfo -F vermagic "$KO" 2>/dev/null | cut -d' ' -f1)
WANT_ASAN=$(sed -n 's/^CONFIG_KASAN=//p' "$KDIR/.config")
NASAN=$(nm -u "$KO" 2>/dev/null | grep -c __asan)
SRC_REV=$(git describe --always --dirty)
cc -static -O2 -Isrc/sys/fs/hammer2 -o "$W/h2service" test/h2service.c 2>"$W/cc.err" &&
    cc -std=c11 -O1 -o "$W/h2loop" test/h2loop.c 2>>"$W/cc.err" || { cat "$W/cc.err" >&2; cnr "test/h2service.c or test/h2loop.c did not build"; }

for g in $GS; do guest_off $g; done
GUESTS_SET=1
for g in $GS; do
	img=$FIXDIR/three-$(low $g).img; d=$(domof $g)
	rm -f "$img"
	truncate -s 2G "$img" && "$NEWFS" -L ROOT "$img" >/dev/null 2>&1 || cnr "newfs_hammer2 failed on $img"
	st=$($VIRSH domstate "$d" 2>/dev/null)
	# setup.sh reads the serial of the volume it is about to write
	err=$($VIRSH attach-disk "$d" "$img" vdb --targetbus virtio --serial h2wire$([ $g = A ] && echo a || echo b) $([ "$st" = running ] && echo --live || echo --config) 2>&1) || cnr "could not attach $img to $d: $err"
	[ "$st" = running ] || $VIRSH start "$d" >/dev/null 2>&1 || cnr "$d did not start"
done
ready() {	# ready <side>: a guest that answers, on a boot that can report, given its files
	s=$(sshof $1); d=$(domof $1)
	n=0; until $SSH "$s" true 2>/dev/null; do sleep 5; n=$((n + 1)); [ $n -le 60 ] || cnr "$d did not answer ssh in 5 minutes"; done
	rel=$($SSH "$s" uname -r 2>/dev/null)
	[ "$rel" = "$ko_rel" ] || cnr "the module is built for $ko_rel and $d runs $rel; point KDIR at the guests' kernel"
	# one lockdep or KASAN report silences the checker until the next boot
	[ "$($SSH "$s" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")" != 0 ] || cnr "lockdep is off on $d since an earlier report; boot it again"
	tb=$($SSH "$s" cat /proc/sys/kernel/tainted 2>/dev/null)
	case $tb in ''|*[!0-9]*) cnr "$d's taint is unreadable: '$tb'";; esac
	[ $((tb & 32)) = 0 ] || cnr "$d's boot is tainted B, so KASAN reports no more; boot it again"
	scp -q "$KO" "$s:/tmp/hammer2.ko" && scp -q "$W/h2service" "$W/common.sh" "$W/setup.sh" "$W/lease.sh" "$W/tls.sh" "$W/down.sh" "$W/three.sh" script/kmsg-stream.sh "$s:/tmp/" || cnr "copy to $d failed"
}
for g in $GS; do ready $g; done

stamp=$(date +%Y%m%d-%H%M%S)
: > "$W/out"
phase() {	# phase <side> <script> [args]: run it on that guest, keep its output
	side=$1; script=$2; shift 2
	$RUN "$(sshof "$side")" ". /tmp/common.sh; . /tmp/$script" "$@" > "$W/$side-$script.out" 2>&1; rc=$?
	sed "s/^/$side /" "$W/$side-$script.out" >> "$W/out"
	if [ "$rc" = 2 ] || command grep -q COULD-NOT-RUN "$W/$side-$script.out"; then
		command grep -m1 COULD-NOT-RUN "$W/$side-$script.out" >&2
		cp "$W/out" "$FIXDIR/three-run-$stamp.out"
		cnr "$side $script $* ended rc=$rc"
	fi
	[ "$rc" = 0 ] || { echo "three: $side $script $* ended rc=$rc:" >&2; sed 's/^/  guest: /' "$W/$side-$script.out" >&2; }; [ -s "$W/$side-$script.out" ] || echo "three: $side $script $* printed nothing" >&2
	return $rc
}
val() { sed -n "s/^$1 $2 //p" "$W/out" | head -1; }
is() { [ "$(val "$1" "$2")" = "$3" ]; }
num() { case "$1" in ''|*[!0-9-]*) echo "$2";; *) echo "$1";; esac; }
rawid() {	# the utility's uuid as the bytes the kernel compares
	printf '%s\n' "$1" | tr 'A-F' 'a-f' | awk -F- 'NF == 5 && length($0) == 36 {
		r = ""; for (i = 7; i >= 1; i -= 2) r = r substr($1, i, 2)
		print r substr($2, 3, 2) substr($2, 1, 2) substr($3, 3, 2) substr($3, 1, 2) $4 $5 }'
}

# the pairs: port offset, and which end is the TLS server
portof() { po=0; for pp in $PAIRS; do case $1 in "$pp"|"${pp#?}${pp%?}") echo $((PORT + po)); return;; esac; po=$((po + 1)); done; }
for p in $PAIRS; do
	"$W/h2loop" --relay "$(portof $p)" --seed "$SEED" --raw 1 --trace "$FIXDIR/three-run-$stamp-$p.trace" > "$W/relay.$p" 2>&1 &
	eval "R_$p=$!"; PIDS="$PIDS $!"
done
rn=0; until [ "$(grep -l 'relay listening' "$W"/relay.* | wc -l)" = "$(echo $PAIRS | wc -w)" ] || [ $rn -ge 100 ]; do sleep 0.1; rn=$((rn + 1)); done
for p in $PAIRS; do grep -q 'relay listening' "$W/relay.$p" || { cat "$W/relay.$p" >&2; cnr "the relay did not listen on $(portof $p)"; }; done
relaysig() {	# relaysig <signal> <side> <side>
	eval "kill -$1 \$R_$(pair "$2" "$3")"
}

phase A setup.sh master 0 0 || exit 2
clid=$(val A clid); [ -n "$clid" ] || cnr "A's CL has no cluster id"
MEM=$GS; [ $CELL != slave ] || MEM="A B"
for g in ${GS#A }; do
	t=bmaster; [ $CELL$g != slaveC ] || t=slave
	phase $g setup.sh $t "$clid" 0 || exit 2
done
for g in $MEM; do phase $g lease.sh mount; done
CMB=	# the second cluster, bound to each link's key beside the dialed row's
if [ $CELL = two ]; then
	phase A three.sh mk; cmid=$(val A cm-clid); [ -n "$cmid" ] || cnr "A's CM has no cluster id"
	for g in B C; do phase $g three.sh mk "$cmid"; done
	CMB="--bind $cmid"
fi
for g in $GS; do phase $g tls.sh check; done
key1() { od -An -N32 -tx1 /dev/urandom | tr -d ' \n'; }
for p in $PAIRS; do eval "K_$p=$(key1)"; done; ID=hammer2-psk-$(od -An -N4 -tx1 /dev/urandom | tr -d ' \n')
# the payloads live in these variables, for a guest booted again too, and in
# the ssh pipes alone
keys() {	# keys <side>: its pairs' keys, the first by tls.sh, which makes the ring
	kf=1
	for kh in $GS; do
		[ "$kh" != "$1" ] || continue
		kp=$(pair "$1" "$kh"); kr=client; [ "$kp" != "$1$kh" ] || kr=server
		eval "kk=\$K_$kp"
		if [ $kf = 1 ]; then echo "$kk" | { phase "$1" tls.sh key $kr "$ID-$(low $kp)"; } && phase "$1" three.sh first "p$kh" || return 1; kf=0
		else echo "$kk" | { phase "$1" three.sh key "p$kh" $kr "$ID-$(low $kp)"; } || return 1; fi
	done
}
rekey() {	# rekey <side> <side>: a new key for the pair's next dial, at both ends
	kp=$(pair "$1" "$2"); eval "K_$kp=$(key1)"; eval "kk=\$K_$kp"
	echo "$kk" | { phase "${kp%?}" three.sh key "p${kp#?}" server "$ID-$(low $kp)-new"; } &&
		echo "$kk" | { phase "${kp#?}" three.sh key "p${kp%?}" client "$ID-$(low $kp)-new"; }
}
for g in $GS; do keys $g || exit 2; done
for g in $GS; do for h in $GS; do
	[ $g = $h ] || phase $g three.sh row p$h "$clid" "$HOST_ADDR" "$(portof $g$h)" $([ $CELL$h != slaveC ] || echo slave)
	[ $g = $h ] || [ $CELL != two ] || phase $g three.sh row m$h "$cmid" "$HOST_ADDR" "$(portof $g$h)"
done; done
# one pair at a time: each end's handshake needs the other's dial, so the
# waits come after both
# A guest whose power went leaves its half of the pair open on the relay,
# which takes no other until that ends.
link() {	# link <tag> <side> <side>
	lp=$(pair "$2" "$3")
	eval "ln=\${LN_$lp:-0}; LN_$lp=\$((\${LN_$lp:-0} + 1))"
	[ "$(grep -c 'pair done' "$W/relay.$lp")" -ge "$ln" ] || { relaysig USR1 "$2" "$3"; sleep 1; }
	phase "$2" three.sh dial "$1" "p$3" $CMB; phase "$3" three.sh dial "$1" "p$2" $CMB
	phase "$2" three.sh up "$1-p$3"; phase "$3" three.sh up "$1-p$2"
}
for g in $GS; do $RUN "$(sshof $g)" 'rm -f /tmp/h2three.up'; done
for p in $PAIRS; do link d0 ${p%?} ${p#?}; done
sleep 3

# P by the lowest pfs_fsid; Q and S the other two
set -- $(for g in $MEM; do echo "$(rawid "$(val $g lease-fsid)") $g"; done | sort | awk 'NF == 2 { print $2 }')
[ $# = $(echo $MEM | wc -w) ] || cnr "a member's pfs_fsid is unread"
P=$1 Q=$2 S=${3:-C}; shift; REST=$*	# the others in the order of their ids
higher() {	# higher <tag> <side> <side>: the one whose last level's cut is the higher
	printf '%s %s\n%s %s\n' "$(val "$2" "$1-cut")" "$2" "$(val "$3" "$1-cut")" "$3" | sort -r | awk 'NR == 1 { print $2 }'
}
other() { for g in $GS; do case $g in "$1"|"$2") ;; *) echo $g;; esac; done; }
N=; O=; H=; T=
pcut() {	# pcut <side> <tag>: its power, and what its image then holds
	d=$(domof $1); s=$(sshof $1); img=$FIXDIR/three-$(low $1).img; f=$FIXDIR/three-run-$stamp-cut-$2
	phase $1 lease.sh precut $2; scp -q "$s:/tmp/h2wire.klog" "$f.klog" 2>/dev/null; echo "H $2-klog $?" >> "$W/out"
	$VIRSH destroy "$d" >/dev/null 2>&1 || cnr "$d did not stop"
	cutread $1 $2
}
cutread() {	# cutread <side> <tag>: what the image of a guest without power holds
	img=$FIXDIR/three-$(low $1).img; f=$FIXDIR/three-run-$stamp-cut-$2
	python3 -I script/h2-voldata.py "$img" > "$f-vol.txt" 2>&1
	"$FSCK" "$img" > "$f-fsck.txt" 2>&1; fr=$?
	"$HAMMER2" -v show "$img" > "$f-show.txt" 2>/dev/null; sr=$?
	{ echo "H $2-fsck $fr"; echo "H $2-show $sr"
	  echo "H $2-rows $(grep "^row .* clid $(rawid "$clid") " "$f-vol.txt" | sed 's/.* \(term [0-9]* data_term [0-9]* held [0-9]*\) .*/\1/' | sort -u | tr '\n' ';')"; } >> "$W/out"
}
boot() {	# boot <side> <tag>: on what its image holds, its keys and rows, no link yet
	d=$(domof $1)
	$VIRSH domblklist "$d" --inactive 2>/dev/null | grep -qw vdb ||
		$VIRSH attach-disk "$d" "$FIXDIR/three-$(low $1).img" vdb --targetbus virtio --serial h2wire$([ $1 = A ] && echo a || echo b) --config >/dev/null 2>&1 || cnr "could not attach $1's volume again"
	$VIRSH start "$d" >/dev/null 2>&1 || cnr "$d did not start again"
	ready $1
	# tlshd is a service of the boot, up some seconds after ssh
	n=0; until $SSH "$(sshof $1)" 'rm -f /tmp/h2three.up; pgrep -x tlshd' >/dev/null 2>&1 || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done
	phase $1 lease.sh boot $2 256; phase $1 lease.sh snap $2; phase $1 lease.sh ackms 60000 $2
	phase $1 tls.sh check; keys $1 || exit 2
	for h in $GS; do [ $1 = $h ] || phase $1 three.sh rid p$h "$(val $1 row-p$h)"; done
}
steps_lost() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	O=$Q N=$S
	phase $O lease.sh thrfreeze 1; phase $P lease.sh write wa
	phase $N lease.sh onmedia am wa; phase $O lease.sh onmedia am wa
	phase $N lease.sh thrfreeze 1; phase $P lease.sh bgw bu wu; phase $P three.sh own ou wu
	pcut $P c1
	for g in $O $N; do phase $g lease.sh thrfreeze 0; done
	phase $O lease.sh rw oo; phase $N lease.sh rw nn; phase $N lease.sh read ra wa
	phase $N lease.sh write wn; phase $O three.sh has h2 wn
	# the old holder, its demotion pass held after the round that acted
	boot $P bp; phase $P lease.sh param rh sync_round_hold_ms 60000
	link d1 $P $N; link d1 $P $O
	phase $P lease.sh held rh; phase $P lease.sh rw p1
	pcut $N c2
	phase $P lease.sh rw p2; phase $P lease.sh param rz sync_round_hold_ms 0
	phase $O lease.sh rw on; phase $O lease.sh ackms 180000 la; phase $O lease.sh write wo
	phase $P three.sh has h3 wo; phase $P three.sh left dm
	boot $N bn; link d2 $N $P; link d2 $N $O
	phase $N three.sh has h4 wo; phase $N three.sh left dn
	H=$O FT=3
}
highest() {	# highest <tag> <side> ...: the one whose last level's cut leads, the lower id of two alike
	ht=$1; shift; hn=0
	for hg; do hn=$((hn + 1)); echo "$(val "$hg" "$ht-cut") $hn $hg"; done | sort -k1,1r -k2,2n | awk 'NR == 1 { print $3 }'
}
across() {	# across <signal> <"sides"> <"sides">: every relay between the two groups
	for ag in $2; do for ah in $3; do relaysig "$1" "$ag" "$ah"; done; done
}
without() { wl=; for wg in $1; do case " $2 " in *" $wg "*) ;; *) wl="$wl $wg";; esac; done; echo $wl; }
steps_many() {
	need=$((NM / 2))	# the others a majority takes, beside the holder
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $REST; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	# 1: need - 1 of the others answer, then one more
	set -- $REST; LIVE=; while [ $# -gt $((NM - need)) ]; do LIVE="$LIVE $1"; shift; done
	TH=$1; for g in "$@"; do phase $g lease.sh thrfreeze 1; done
	phase $P lease.sh ackms 180000 la; phase $P lease.sh bgw bu wa; phase $P three.sh own ou wa
	for g in $LIVE; do phase $g three.sh own oa wa; done
	sleep 5; phase $P three.sh pend pe bu; phase $TH lease.sh onmedia ob wa
	phase $TH lease.sh thrfreeze 0; phase $P lease.sh bgdone bd bu; phase $TH lease.sh onmedia oc wa
	shift; for g in "$@"; do phase $g lease.sh thrfreeze 0; done
	for g in $REST; do phase $g three.sh has h2 wa; phase $g three.sh cut c2; done
	# 2: the cluster split in two, P in the smaller half or in one of two alike
	NEAR=$P; for g in $REST; do [ "$(echo $NEAR | wc -w)" -ge $need ] || NEAR="$NEAR $g"; done
	FAR=$(without "$GS" "$NEAR"); N=$(highest c2 $(without "$REST" "$NEAR"))
	across STOP "$NEAR" "$FAR"
	phase $P lease.sh write wp; phase $P lease.sh lapsew lp
	phase $N lease.sh rw nn
	if [ $((NM % 2)) = 1 ]; then
		phase $N lease.sh write wn; for g in $(without "$FAR" $N); do phase $g three.sh has h3 wn; done
	fi
	phase $P lease.sh cro pc; phase $P lease.sh rw p1
	across CONT "$NEAR" "$FAR"; sleep 1
	for g in $NEAR; do for h in $FAR; do link d1 $g $h; done; done
	H=$N; [ $((NM % 2)) = 1 ] || { H=$P; phase $P lease.sh rw p2; }
	phase $H lease.sh ackms 60000 lh; phase $H lease.sh write w2
	OTHERS=$(without "$GS" $H); for g in $OTHERS; do phase $g three.sh has h4 w2; done
	# 3: as many guests' power as a majority can spare, at once
	LOST=; for g in $OTHERS; do [ "$(echo $LOST | wc -w)" -ge $(((NM - 1) / 2)) ] || LOST="$LOST $g"; done
	UP=$(without "$OTHERS" "$LOST")
	for g in $LOST; do phase $g lease.sh precut c3; done
	for g in $LOST; do $VIRSH destroy "$(domof $g)" >/dev/null 2>&1 || cnr "$(domof $g) did not stop"; done
	for g in $LOST; do cutread $g c3$(low $g); done
	phase $H three.sh lat lt 20 60; for g in $UP; do phase $g three.sh has h5 lt; done
	# 4: one more, by its links
	V=${UP##* }; STAY=$(without "$H $UP" $V)
	across STOP $V "$STAY"
	phase $H lease.sh write wz; phase $H lease.sh cro hc; phase $H lease.sh rw q1
	across CONT $V "$STAY"; sleep 1; for g in $STAY; do link d2 $V $g; done
	phase $H lease.sh rw q2; phase $H lease.sh ackms 180000 lq; phase $H lease.sh write w3
	for g in $UP; do phase $g three.sh has h6 w3; done
	# 5: the lost guests back, each on what its power left
	BACK="$H $UP"
	for g in $LOST; do
		boot $g bk; for bh in $BACK; do link d3 $g $bh; done
		BACK="$BACK $g"; phase $g three.sh has h7 w3
	done
	phase $H lease.sh onmedia xp wp; phase $H lease.sh onmedia xz wz
	FT=3
}
steps_minority() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	relaysig STOP $P $N; relaysig STOP $P $O
	phase $P lease.sh write wp; phase $P lease.sh lapsew lp
	phase $N lease.sh rw nn; phase $N lease.sh write wn; phase $O three.sh has h2 wn
	phase $P lease.sh cro pc; phase $P lease.sh rw p1
	H=$N FT=2
	relaysig CONT $P $N; relaysig CONT $P $O; sleep 1
	link d1 $P $N; link d1 $P $O
	phase $P lease.sh rw p2; phase $P three.sh has h3 wn; phase $P three.sh left dm
	phase $N lease.sh write wm; for g in $P $O; do phase $g three.sh has h4 wm; done
}
steps_suspend() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N"); d=$(domof $P)
	case $($VIRSH dumpxml "$d") in *"<watchdog model='itco' action='reset'"*) cnr "$d has a watchdog that resets it after a wake; define it with action='none'";; esac; phase $P three.sh zzz zz w1
	n=0; until [ "$($VIRSH domstate "$d")" = pmsuspended ]; do sleep 1; n=$((n + 1)); [ $n -le 60 ] || cnr "$d did not suspend in a minute"; done
	phase $N lease.sh rw nn; phase $N lease.sh write wn; phase $O three.sh has h2 wn
	$VIRSH dompmwakeup "$d" > /dev/null 2>&1 || cnr "$d did not wake"
	n=0; until timeout 10 $SSH "$(sshof $P)" true 2>/dev/null; do sleep 1; n=$((n + 1)); [ $n -le 60 ] || cnr "$d did not answer ssh a minute after waking"; done
	phase $P three.sh woke zz; phase $P lease.sh lapsew lp; phase $P lease.sh cro pc
	H=$N FT=2
	link d1 $P $N; link d1 $P $O
	phase $P lease.sh rw p2; phase $P three.sh has h3 wn; phase $P three.sh left dm
	phase $N lease.sh write wm; for g in $P $O; do phase $g three.sh has h4 wm; done
}
steps_quorum() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	O=$Q N=$S
	for g in $O $N; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	phase $O three.sh frz of; cp --sparse=always "$FIXDIR/three-$(low $O).img" "$FIXDIR/three-old.img"; echo "H old-rc $?" >> "$W/out"
	phase $O three.sh thw of
	[ $CTL = 0 ] || phase $P lease.sh ackoff
	phase $P lease.sh bgacks wo 10; pcut $O c1; phase $P three.sh more mo wo 10
	pcut $N c2
	phase $P lease.sh bgacksend oe wo; phase $P lease.sh lapsew lp
	phase $P lease.sh cro pc; phase $P lease.sh rw p1
	mv "$FIXDIR/three-old.img" "$FIXDIR/three-$(low $O).img"
	boot $O bo; phase $O lease.sh thrfreeze 1; link d1 $P $O
	phase $O lease.sh onmedia om wo; phase $O lease.sh rw oo
	phase $P lease.sh rw p2; phase $O lease.sh thrfreeze 0
	phase $P lease.sh ackms 180000 la; phase $P lease.sh write w2; phase $O three.sh has h2 w2
	boot $N bn; link d2 $N $P; link d2 $N $O
	phase $N three.sh has h3 w2
	H=$P FT=2
}
steps_missed() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1; phase $P three.sh over oc mc; phase $P three.sh over ow mb
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 mb; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	relaysig STOP $P $N; relaysig STOP $P $O
	phase $P three.sh over os mb mc; phase $P lease.sh lapsew lp; phase $P three.sh tid pt mb
	X=$(val $P pt-tid); X=${X%% *}; [ -n "$X" ] || cnr "the stray's transaction id is unread"
	phase $N lease.sh rw nn; phase $N lease.sh param wt write_tid_next $((0x$X)); phase $N three.sh over on mb
	phase $N three.sh tid nt mb; phase $N lease.sh write wn; phase $O three.sh has h2 wn
	phase $N lease.sh ro lo; phase $O lease.sh rw oo; phase $O three.sh tid ot mb
	phase $P lease.sh cro pc
	relaysig CONT $P $N; relaysig CONT $P $O; sleep 1
	link d1 $P $N; link d1 $P $O
	phase $O lease.sh write wo; for g in $P $N; do phase $g three.sh has h3 wo; done
	phase $P three.sh tid pf mb; phase $P three.sh tid pc mc; phase $O three.sh tid oc mc; phase $P three.sh left dm
	H=$O FT=3
}
steps_elcut() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	phase $P lease.sh ro lo; for g in $Q $S; do phase $g lease.sh served sm; done
	phase $P lease.sh failat fa $CELL
	for g in $Q $S; do phase $g lease.sh served sv; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	pcut $P c1
	FT=$(num "$(val $P fa-term)" 2); [ $CELL != grant ] || FT=$((FT + 1))
	phase $N lease.sh rw nn; phase $N lease.sh write wn; phase $O three.sh has h2 wn
	boot $P bp; link d1 $P $N; link d1 $P $O
	phase $P lease.sh rw p1; phase $P three.sh has h3 wn; phase $P three.sh left dm
	phase $N lease.sh write wm; for g in $P $O; do phase $g three.sh has h4 wm; done
	H=$N
}
steps_prepare() { steps_elcut; }
steps_persist() { steps_elcut; }
steps_grant() { steps_elcut; }
steps_client() {
	N=$Q O=$S
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $N $O; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	for g in $N $O; do phase $g lease.sh thrfreeze 1; done
	phase $P lease.sh bgw bu w2; phase $P lease.sh inflight fl bu w2 wu
	for g in $N $O; do phase $g lease.sh onmedia hm w2; done
	pcut $P c1
	boot $P bp; link d1 $P $N; link d1 $P $O
	phase $P lease.sh rw p2
	[ $CTL = 1 ] || for g in $N $O; do phase $g lease.sh thrfreeze 0; done
	phase $P lease.sh write w3; for g in $N $O; do phase $g three.sh has h2 w3; done
	H=$P FT=2
}
steps_stale() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	# N reads its own element until a pass begins to copy, so it is held
	# after the round that copied wt.  w2 comes later than that pass's
	# snapshot, and reaches N through the link alone
	phase $O lease.sh thrfreeze 1; phase $N lease.sh param sh sync_round_hold_ms 30000
	phase $P lease.sh bgw bt wt
	phase $N lease.sh held nh; phase $N lease.sh param sz sync_round_hold_ms 0
	phase $P lease.sh bgw bu w2; phase $P lease.sh inflight fl bu w2 wu
	phase $N lease.sh read nr w2; phase $N lease.sh pin np w2
	pcut $P c1
	phase $O lease.sh thrfreeze 0
	phase $N lease.sh rw nn; phase $N lease.sh read n2 w2; phase $N lease.sh unpin nq; phase $N lease.sh write wn; phase $O three.sh has h2 wn
	boot $P bp; link d1 $P $N; link d1 $P $O
	phase $P three.sh has h3 wn
	H=$N FT=2
}
steps_vote() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	phase $P lease.sh ro lo; phase $N lease.sh thrfreeze 1
	phase $N lease.sh param eh lease_elect_hold_ms 45000; phase $N lease.sh bgrw bw
	phase $N lease.sh param e0 lease_elect_hold_ms 0
	phase $P lease.sh rw p2; phase $P lease.sh write wa; phase $O lease.sh onmedia am wa; phase $P lease.sh ro l2
	phase $N lease.sh bgwait bw
	phase $P lease.sh rw p3; phase $N lease.sh thrfreeze 0; phase $P lease.sh write w4
	for g in $N $O; do phase $g three.sh has h2 w4; done
	H=$P FT=4
}
steps_nobody() {
	for g in $GS; do phase $g lease.sh param rt remote_timeout_ms 30000; done
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	# O's promise runs out while N alone renews P; then N is cut off too,
	# asks O, and is held till its own has run out, O back at P meanwhile
	relaysig USR1 $P $O; sleep 45
	phase $N lease.sh param eh lease_elect_hold_ms 42000; relaysig USR1 $P $N; T0=$(date +%s)
	phase $N lease.sh bgrw bw; phase $N lease.sh param e0 lease_elect_hold_ms 0
	link d1 $P $O; phase $O three.sh src s2 2; echo "H back-s $(($(date +%s) - T0))" >> "$W/out"
	sleep 25; phase $N lease.sh bgwait bw
	phase $P lease.sh write w2; link d2 $P $N; phase $N three.sh has h2 w2; phase $O three.sh has h2 w2
	phase $N three.sh rows nr; phase $P three.sh rows pr
	phase $P lease.sh ro lo; phase $N lease.sh rw nn; phase $N lease.sh write w3
	for g in $P $O; do phase $g three.sh has h3 w3; done
	H=$N FT=2
}
steps_slave() {
	N=$Q O=C
	# two masters copy each other before the first term, and while they do
	# the one that leads changes at every pass: no pass runs until P holds
	phase $P lease.sh rw lm
	for g in $GS; do phase $g lease.sh snap cs; done
	phase $P lease.sh write w1
	for g in $N C; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	phase $P three.sh lat la 20 60; phase $P lease.sh write w3
	for g in $N C; do phase $g three.sh has h2 w3; done
	phase $P lease.sh ro lo; phase $P three.sh ended lo; phase $N lease.sh rw nn
	phase $N lease.sh write w4
	phase $P three.sh has h3 w4; phase C three.sh has h3 w4
	phase $N lease.sh write w5; for g in $P C; do phase $g three.sh has h4 w5; done
	phase C three.sh left cl
	# the holder cut from the other member alone, C's link to it up and idle
	relaysig STOP $P $N; phase $N lease.sh lapsew ln; phase C three.sh gone cg "$(val C cl-idle)"
	relaysig CONT $P $N; sleep 1; link d1 $P $N
	phase $N lease.sh cro nc; phase $N lease.sh rw n3; phase $N lease.sh write w6
	for g in $P C; do phase $g three.sh has h5 w6; done
	phase C lease.sh served cs
	H=$N FT=3
}
steps_member() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	phase $P three.sh del dl p$O; phase $O three.sh seen dl; phase $P three.sh lat la 20 60
	for g in $N $O; do phase $g three.sh has h2 la; done
	# one more file, which only the member that stays can verify: a term let
	# go names the last cut verified, and a member behind it is not elected
	relaysig STOP $P $O; relaysig STOP $N $O; phase $P lease.sh write wq
	phase $O three.sh leave lv
	relaysig CONT $P $O; relaysig CONT $N $O
	phase $P lease.sh ro lo; phase $N lease.sh rw nh
	phase $N three.sh del dn p$O
	phase $P lease.sh param lt remote_timeout_ms 5000; phase $N lease.sh rw nt; phase $P lease.sh param lu remote_timeout_ms 10000
	phase $N lease.sh rw nn; phase $N lease.sh write wn; phase $P three.sh has h3 wn
	phase $P three.sh del dx p$N; phase $N lease.sh write wm; phase $P three.sh has h4 wm
	phase $P three.sh row p$O "$clid" "$HOST_ADDR" "$(portof $P$O)"; phase $N three.sh row p$O "$clid" "$HOST_ADDR" "$(portof $N$O)"
	phase $O three.sh back bo; link d1 $P $O; link d1 $N $O
	phase $O three.sh has h5 wm; phase $N lease.sh write wr; for g in $P $O; do phase $g three.sh has h6 wr; done
	phase $P lease.sh thrfreeze 1; phase $N lease.sh write wl	# as above, for O
	phase $N lease.sh ro l2; phase $O lease.sh rw on; phase $P lease.sh thrfreeze 0; phase $O lease.sh write wo
	for g in $P $N; do phase $g three.sh has h7 wo; done
	# two members more by the holder's rows alone, in its term: three of five
	phase $O three.sh row px "$clid" "$HOST_ADDR" 1; phase $O three.sh row py "$clid" "$HOST_ADDR" 2
	phase $N lease.sh thrfreeze 1; phase $O lease.sh ackms 5000 xa; phase $O lease.sh write wx
	phase $N lease.sh thrfreeze 0; phase $O lease.sh ackms 60000 xb; phase $O lease.sh write wy
	for g in $P $N; do phase $g three.sh has h8 wy; done
	phase $O three.sh del ex px; phase $O three.sh del ey py
	phase $O three.sh way wy2 wo
	H=$O FT=3
}
steps_leave() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	O=$Q N=$S
	# O leaves from inside the pass that copies w2, which P and N hold
	phase $O lease.sh param rh sync_round_hold_ms 60000
	phase $P lease.sh write w2; phase $O lease.sh held hd; phase $O lease.sh param rz sync_round_hold_ms 0
	phase $O three.sh quit ga p$P "$clid"; phase $O three.sh quit gb p$N "$clid"
	phase $O lease.sh read r1 w1
	phase $O lease.sh rw oo; phase $O lease.sh rollback rb
	phase $O lease.sh read o1 w1; phase $O lease.sh read o2 w2; phase $O lease.sh write wo
	phase $O three.sh quit gc p$P "$clid" master
	for g in $P $N; do phase $g three.sh del dx p$O; done
	# the two that stay go on, with O up beside them holding a term of its own;
	# the holder, whose last row this is, cannot leave as it writes
	phase $P three.sh quit gw p$N "$clid"
	phase $P lease.sh write w3; phase $N three.sh has h3 w3
	phase $P lease.sh ro lo; phase $N lease.sh rw nn; phase $N lease.sh write w4; phase $P three.sh has h4 w4
	phase $P lease.sh read p4 w4; phase $P lease.sh read po wo
	# one of the two is replaced by a blank one, under the row the other has
	# and over the link that stands, mounted before its own row; then the
	# dial the guide ends with, by which N learns of the new PFS
	phase $N lease.sh ro l2
	phase $P three.sh anewrow pn "$clid" "$HOST_ADDR" p$N "$(portof $P$N)"
	phase $N lease.sh rw n3; phase $N lease.sh write w6; phase $P three.sh has h6 w6
	# past the bound with that member alone, on the link that names the new PFS
	link d1 $P $N; sleep 12; phase $N lease.sh write wr; phase $P three.sh has h9 wr
	# the way back is a blank member: its PFS deleted, then its rows, then both made anew
	phase $O three.sh anew an "$clid" "$HOST_ADDR" p$P "$(portof $P$O)" p$N "$(portof $N$O)"
	for g in $P $N; do phase $g three.sh row p$O "$clid" "$HOST_ADDR" "$(portof $g$O)"; done
	link d1 $P $O; link d1 $N $O
	phase $N lease.sh write w5; for g in $P $O; do phase $g three.sh has h5 w5; done
	# O leaves again, its cluster not mounted since the device was, though a
	# link has registered the holder for it, and is replaced in the same term
	phase $O three.sh cl cf off; phase $O three.sh fresh fr
	link d1 $P $O; link d1 $N $O; phase $O three.sh joined jn
	phase $O three.sh quit gd p$P "$clid"; phase $O three.sh quit ge p$N "$clid"
	for g in $P $N; do phase $g three.sh del dz p$O; done
	relaysig USR1 "$P" "$O"; relaysig USR1 "$N" "$O"; sleep 3
	phase $O three.sh cl co on; phase $O lease.sh read r5 w5
	phase $O three.sh anew aq "$clid" "$HOST_ADDR" p$P "$(portof $P$O)" p$N "$(portof $N$O)"
	# on a known key the holder would give it the old one's place at once
	rekey $P $O && rekey $N $O || exit 2
	for g in $P $N; do phase $g three.sh row p$O "$clid" "$HOST_ADDR" "$(portof $g$O)"; done
	link d1 $P $O; link d1 $N $O
	phase $N lease.sh write w7; phase $O three.sh has h7 w7
	# with P silent past the bound the term rests on the one that came in it
	relaysig STOP "$P" "$N"; sleep 25
	phase $N lease.sh write w8; phase $O three.sh has h8 w8
	relaysig CONT "$P" "$N"; sleep 1
	link d2 "$P" "$N"; phase $P three.sh has h8 w8
	H=$N FT=3
}
steps_replace() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	O=$Q N=$S
	phase $O three.sh quit ga p$P "$clid"; phase $O three.sh quit gb p$N "$clid"
	for g in $P $N; do phase $g three.sh del dx p$O; done
	phase $P lease.sh write w2; phase $N three.sh has h2 w2
	# P lets its term go and leaves with N's source still its element, since
	# of two members N drops none, and writes on in a term of its own
	phase $P lease.sh ro lo; phase $P three.sh quit gq p$N "$clid"
	phase $P lease.sh rw oo; phase $P lease.sh write wo; phase $N lease.sh read no wo
	# P's host is lost with its link, and a blank member made on it
	phase $P three.sh busy 100; phase $N three.sh regs ra
	relaysig USR1 $P $N; sleep 3
	phase $P three.sh anew pn "$clid" "$HOST_ADDR" p$N "$(portof $P$N)"
	phase $P lease.sh thrfreeze 1	# or it copies N first, and is blank no more
	link d1 $P $N; sleep 20; phase $N three.sh regs rb
	phase $N lease.sh read r1 w1; phase $N lease.sh read r2 w2
	phase $N lease.sh rw n3; phase $P lease.sh thrfreeze 0; phase $N lease.sh read r3 w1; phase $N lease.sh read r4 w2
	phase $N lease.sh write w3; phase $P three.sh has h3 w3
	phase $P lease.sh read p2 w2
	phase $O three.sh anew an "$clid" "$HOST_ADDR" p$P "$(portof $P$O)" p$N "$(portof $N$O)"
	for g in $P $N; do phase $g three.sh row p$O "$clid" "$HOST_ADDR" "$(portof $g$O)"; done
	link d1 $P $O; link d1 $N $O
	phase $N lease.sh write w4; for g in $P $O; do phase $g three.sh has h4 w4; done
	H=$N FT=2
}
steps_form() {
	phase $P three.sh marks mk
	b=0; while :; do
		phase $S three.sh brings br$b "$clid" old p$P p$Q
		[ "$(printf '%s\n%s\n' "$(rawid "$(val $P lease-fsid)")" "$(rawid "$(val $S br$b-fsid)")" | sort | head -1)" = "$(rawid "$(val $P lease-fsid)")" ] && break
		b=$((b + 1)); [ $b -lt 12 ] || cnr "no pfs_fsid above P's in 12 tries"
	done
	for h in $P $Q; do phase $S three.sh row p$h "$clid" "$HOST_ADDR" "$(portof $S$h)"; done
	link d1 $P $S; link d1 $Q $S
	phase $P lease.sh rw bp; phase $S lease.sh rw lm; phase $S lease.sh read r1 old
	for g in $P $Q; do phase $g three.sh has h1 old; done
	phase $S lease.sh write w1; for g in $P $Q; do phase $g three.sh has h2 w1; done
	phase $Q three.sh brings bq "$clid" mine p$P p$S
	for h in $P $S; do phase $Q three.sh row p$h "$clid" "$HOST_ADDR" "$(portof $Q$h)"; done
	link d1 $P $Q; link d1 $Q $S
	phase $Q three.sh kept kq mine; phase $S lease.sh write w2; phase $P three.sh has h3 w2
	phase $Q three.sh anew an "$clid" "$HOST_ADDR" p$P "$(portof $P$Q)" p$S "$(portof $S$Q)"
	link d1 $P $Q; link d1 $Q $S
	phase $S lease.sh write w3; for g in $P $Q; do phase $g three.sh has h4 w3; done
	H=$S FT=1
}
steps_midpass() {
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	for g in $N $O; do phase $g lease.sh param rh sync_round_hold_ms 60000; done
	phase $P lease.sh bgw bu w2
	for g in $N $O; do phase $g lease.sh held hd; phase $g lease.sh param rz sync_round_hold_ms 0; done
	phase $P three.sh own ou w2; pcut $P c1
	phase $N lease.sh rw nn; phase $N lease.sh rollback rb
	phase $N lease.sh read n1 w1; phase $N lease.sh read n2 w2
	phase $N lease.sh write wn; phase $O three.sh has h2 wn
	boot $P bp; link d1 $P $N; link d1 $P $O
	phase $P three.sh has h3 wn
	H=$N FT=2
}
steps_handover() {
	# 1
	phase $P lease.sh rw lm && phase $P lease.sh write w1 &&
	    for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	phase $P three.sh lat la 20 60
	for g in $Q $S; do phase $g three.sh has h2 la; phase $g three.sh cut c2; done
	N=$(higher c2 "$Q" "$S"); O=$(other "$P" "$N")
	# 2, with no write before N's election: the other member would hold
	# it, lead N, and the gather would end there
	relaysig STOP "$P" "$N"
	phase $P three.sh silent e1 1; phase $N three.sh silent e1 1
	phase $N lease.sh rw nv; phase $O three.sh gather og
	phase $P three.sh lat lb 20 60
	# 3
	relaysig CONT "$P" "$N"; sleep 1
	link d1 "$P" "$N"
	phase $N three.sh src s2 2; phase $N three.sh has h3 lb
	# 4
	relaysig STOP "$P" "$O"
	phase $P three.sh lat ls 200 6
	phase $P three.sh silent e2 2; phase $O three.sh silent e2 1
	relaysig CONT "$P" "$O"; sleep 1
	link d2 "$P" "$O"
	phase $O three.sh src s2 2; phase $O three.sh has h4 ls
	# 5
	phase $P lease.sh write w3
	for g in $Q $S; do phase $g three.sh has h5 w3; phase $g three.sh cut c3; done
	H=$(higher c3 "$Q" "$S"); T=$(other "$P" "$H")
	phase $P lease.sh lines
	phase $P lease.sh ro lo; phase $H lease.sh rw hp; phase $P three.sh ended lo
	phase $H lease.sh write w4
	phase $P three.sh has h6 w4; phase $T three.sh has h6 w4
	phase $P three.sh left pl; phase $T three.sh left tl
	shows
	# 6
	phase $T lease.sh fill ff 64; phase $H lease.sh write w5
	phase $T three.sh has h7 w5; phase $P three.sh has h7 w5
	phase $H three.sh big fb 256; phase $P three.sh has h8 fb
}
steps_two() {	# a refused move of CM ends the cell: what follows needs its writer
	END=
	# CM's first holder is its lowest pfs_fsid, as P is CL's; then P's
	M1=$(for g in $GS; do echo "$(rawid "$(val $g cm-fsid)") $g"; done | sort | awk 'NR == 1 { print $2 }')
	phase $P lease.sh rw lm; phase $P lease.sh write w1
	phase $M1 three.sh mrw m1; phase $M1 three.sh wr m1w 1 ma:/mnt/h2m
	for g in $Q $S; do phase $g three.sh src s1 1; phase $g three.sh has h1 w1; done
	MT=1
	if [ $M1 != $P ]; then
		for g in $(other $M1 $P) $P; do phase $g three.sh has h2 ma; done
		phase $M1 three.sh mro m1o; phase $P three.sh mrw m2; MT=2
		is $P m2-mode rw || { END=m2 H=$P FT=1; return; }
	fi
	# 1: both held by P
	phase $P three.sh wr both 30 ca:/mnt/h2c mb:/mnt/h2m
	for g in $Q $S; do phase $g three.sh has h3 ca; phase $g three.sh has h4 mb; done
	# 2: two writers, the second the member that copied CM's last tree in
	# the earlier snapshot, so the release names the other's cut
	for g in $Q $S; do phase $g three.sh mcut c4; done
	S=$(higher c4 "$Q" "$S"); Q=$(other "$P" "$S")
	phase $P three.sh mro m2o
	# refused by both, whose bound differs, after P's answer names the level
	phase $Q lease.sh param q5 remote_timeout_ms 5000; phase $Q three.sh mrw m2r
	phase $Q lease.sh param q10 remote_timeout_ms 10000
	phase $Q three.sh mrw m3; MT=$((MT + 1))
	is $Q m3-mode rw || { END=m3 H=$P FT=1; return; }
	# a write now, so a hint finds S with the former holder still its source
	phase $Q three.sh wr m3w 1 mf:/mnt/h2m
	two() { phase $P three.sh wr $1 30 $2:/mnt/h2c & tp=$!; phase $Q three.sh wr $1 30 $3:/mnt/h2m; wait $tp; }
	# the two ask for each other's tree at once: their threads are frozen while both write, thawed
	# together, and each first pass is held at its request for longer than the thaws are apart
	# (the freeze waits for a pass under the mount lock, so the hold is set after it); the thaw is
	# 4 s ahead of a whole ten seconds, where a control that keeps the lock has both hosts take it
	for g in $P $Q; do phase $g lease.sh param fr sync_freeze 1; phase $g lease.sh param sr snapreq_hold_ms 3000; done
	two each cb mc & tw=$!
	sleep 4; sleep $(((16 - $(date +%s) % 10) % 10)); T0=$(date +%s%3N)
	phase $P lease.sh param ft sync_freeze 0 & tf=$!; phase $Q lease.sh param ft sync_freeze 0; wait $tf
	THAW=$(($(date +%s%3N) - T0)); sleep 5
	for g in $P $Q; do phase $g lease.sh param sz snapreq_hold_ms 0; done
	wait $tw; phase $S three.sh moved mv
	phase $S three.sh has h5 cb; phase $S three.sh has h6 mc; phase $Q three.sh has h5 cb; phase $P three.sh has h6 mc
	# 3: the two writers' own link stopped
	relaysig STOP $P $Q; phase $P three.sh silent e1 1; phase $Q three.sh silent e1 1
	two cut cd md
	phase $S three.sh has h7 cd; phase $S three.sh has h8 md
	relaysig CONT $P $Q; sleep 1; link d1 $P $Q
	phase $Q three.sh has h7 cd; phase $P three.sh has h8 md
	H=$P FT=1
}
shows() { for g in $GS; do $RUN "$(sshof $g)" 'hammer2 -v show /dev/vdb' > "$W/show.$g" 2>/dev/null; done; }
for g in $GS; do phase $g three.sh seen up; [ $CELL = slave ] || phase $g lease.sh snap cs; phase $g lease.sh ackms 60000; done
FT=2; steps_$CELL
[ $CELL = handover ] || shows
[ $CELL != two ] || for g in $P $S $Q; do phase $g three.sh moff; done	# CM's holder last
DN=; for g in $GS; do [ $g = "$H" ] || DN="$DN $g"; done	# the holder goes last
for g in $DN $H; do phase $g down.sh 0 0 0 lease; phase $g tls.sh down; done
for g in $GS; do scp -q "$(sshof $g):/tmp/h2wire.klog" "$FIXDIR/three-run-$stamp-$(low $g).klog" 2>/dev/null; done
{ echo "source $SRC_REV"; echo "harness-sha256 $(sha256sum < script/cluster-three.sh | cut -c1-16)"; echo "module-sha256 $KO_SUM"; echo "guest-kernel $ko_rel"; echo "cell $CELL $CTL"; echo "roles P $P N $N O $O H $H T $T"; cat "$W/out"; } > "$FIXDIR/three-run-$stamp.out"
for g in $GS; do guest_off $g; done
for g in $GS; do
	command grep -qx "$g stream whole" "$W/out" && ! command grep -E "^$g ([a-z]+-)*stream " "$W/out" | command grep -qvE 'stream whole$' && continue
	br=$(command grep -m1 -E 'BUG: |Oops: |general protection fault|WARNING: |INFO: task .* blocked for more than' "$FIXDIR/three-run-$stamp-$(low $g).klog" 2>/dev/null)
	[ -z "$br" ] || { echo "  FAIL  guest $g stopped answering or its teardown hung after a kernel report: $br"; echo "three: ended early, 1 failed; the run's other checks were not read"; exit 1; }
	echo "three: COULD-NOT-READ: guest $g's kernel log stream is not whole" >&2; exit 2
done

fail=0; checks=0
check() {	# check <name> <0 ok / 1 fail> <reading>
	checks=$((checks + 1))
	if [ "$2" = 0 ]; then echo "  ok    $1: $3"; else echo "  FAIL  $1: $3"; fail=$((fail + 1)); fi
}
ge() { [ "$(num "$(val "$1" "$2")" -1)" -ge "$3" ]; }
# has's two readings; a pass's own snapshot names the file a second time, and the tree check counts each once
got() { ge "$1" "$2-media" 1 && ge "$1" "$2-idle" 1; }
gotw() { echo "$1 on media $(val "$1" "$2-media") after $(val "$1" "$2-wait") s, idle $(val "$1" "$2-idle")"; }
el() { echo "$1 rc $(val "$1" $2-rc) mode $(val "$1" $2-mode) in $(val "$1" $2-ms) ms, waits $(val "$1" $2-waited): $(val "$1" $2-last)"; }
latw() { echo "$1 $(val "$1" $2-ok) of $(val "$1" $2-n) answered 0, slowest $(val "$1" $2-max) ms '$(val "$1" $2-err)', links ended meanwhile $(val "$1" $2-ended)"; }
lat() { ge "$1" $2-n "$3" && [ "$(val "$1" $2-ok)" = "$(val "$1" $2-n)" ]; }
klc() { command grep -c "$2" "$FIXDIR/three-run-$stamp-$(low "$1").klog"; }

echo "hammer2 lease over $NM masters, $(for g in $GS; do domof $g; done | tr '\n' ' ')($ko_rel), source $SRC_REV, module $KO_SUM${H2_THREE_KO:+ given}, run three-run-$stamp, cell $CELL$([ $CTL = 0 ] || echo ' control'): P $P, N $N, O $O, then holder $H${T:+, third $T}"
r=0; for g in $GS; do for h in $GS; do [ $g = $h ] || { is $g row-p$h-rc 0 && is $g d0-p$h-rc 0 && is $g d0-p$h-handed 1; } || r=1; done; done
check "links: each member's two rows are written and dialed, and each TLS link is handed to the message threads" $r "$(for g in $GS; do for h in $GS; do [ $g = $h ] || printf '%s to %s rc %s handed %s; ' $g $h "$(val $g d0-p$h-rc)" "$(val $g d0-p$h-handed)"; done; done)"
# two members register each other whatever either holds
r=0; for g in $GS; do w=0; [ "$MEM" = "$GS" ] || case $g in A|B) w=1;; esac; is $g up-reg0 $w || r=1; done
check "source: with no holder only two members of two register each other" $r "registrations A $(val A up-reg0) B $(val B up-reg0) C $(val C up-reg0)"
m=$(echo $MEM | wc -w)
won() { is "$1" $2-rc 0 && is "$1" $2-mode rw && is "$1" $2-last "elected, error 0, term $3, members $m, records $4, votes $5, peer CL, record term $3 data_term $3 held 1"; }
lost() { [ "$(num "$(val "$1" $2-rc)" 0)" != 0 ] && is "$1" $2-mode ro && case $(val "$1" $2-last) in "$3, error $4, term 0, members $m, records $5, votes 0, peer "*", record $6") ;; *) false;; esac; }
FP=$P; [ $CELL != form ] || FP=$S
won $FP lm 1 $m $m; check "elect: $([ $CELL = form ] && echo 'the member with the file' || echo P) is elected at term 1 by $m votes" $? "$(el $FP lm)"
cutck() {	# cutck <side> <tag> <row>: a power-cut guest's log and image
	is $1 $2-log whole && is $1 $2-warnings 0 && shift && is H $1-klog 0 && is H $1-fsck 0 && is H $1-show 0 && is H $1-rows "$2;"
}
cutw() { echo "$1 log $(val $1 $2-log), reports $(val $1 $2-warnings), $(shift; echo "copied rc $(val H $1-klog), fsck rc $(val H $1-fsck), reader rc $(val H $1-show), rows $(val H $1-rows)")"; }
oncut() { command grep -c "filename \"$2\"" "$FIXDIR/three-run-$stamp-cut-$1-show.txt"; }
wrote() { echo "$1 $2 rc $(val "$1" $2-rc) '$(val "$1" $2-err)' after $(val "$1" $2-ms) ms"; }
dem() { case $(val "$1" $2-first-line) in "$3, source elected at cut "*) ;; *) false;; esac; }	# the demotion pass, with the record it began on
demw() { echo "$1 first passes in a term $(val "$1" $2-first) ($(val "$1" $2-first-line))"; }
copied() { for g in "$@"; do ge $g s1-reg 1 && got $g h1 || return 1; done; }
checks_lost() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	is $P wa-rc 0 && ge $N am-media 1 && is $O am-media 0; check "ack: P's fsync of wa is answered 0 with the file on one other member's media" $? "$(wrote $P wa); on N's media $(val $N am-media), on O's $(val $O am-media)"
	cutck $P c1 "term 1 data_term 1 held 1" && [ "$(oncut c1 lease-wa)" -ge 1 ] && [ "$(oncut c1 lease-wu)" -ge 1 ]; check "cut: P's image is clean at term 1, held, with wa and with wu, whose fsync no member had answered" $? "$(cutw $P c1); wa $(oncut c1 lease-wa) wu $(oncut c1 lease-wu), own media before it $(val $P ou-media)"
	lost $O oo "another member leads" 30 2 "term 1 data_term 1 held 0"; check "level: the member without wa is refused, since the other leads it, and no term has moved" $? "$(el $O oo)"
	# the credit that decides it came from a pruned pass, whose own cut leads
	cl=$(awk '/syncsnap: begin / { c = "" } /syncsnap: level .* error 0$/ { c = $0; sub(/.* cut /, "", c); sub(/ .*/, "", c) } /pruned verification clindex [0-9]* credited/ { print "pruned", (c == "" ? "none" : c); exit } /lease elect /{ exit }' "$FIXDIR/three-run-$stamp-cut-c2.klog")
	case $cl in "pruned 00000000"*) :;; *) false;; esac; check "ack: the pass of N that answered for wa was pruned and recorded its cut" $? "${cl:-no pruned pass before the election}"
	won $N nn 2 2 2 && is $N ra-rc 0 && [ -n "$(val $P wa-sum)" ] && is $N ra-sum "$(val $P wa-sum)"; check "elect: the member holding wa is elected at term 2 by two votes of three and reads wa as P wrote it" $? "$(el $N nn); sum $(val $N ra-sum), P's $(val $P wa-sum)"
	is $N wn-rc 0 && got $O h2; check "ack: the new holder's fsync is answered with P's guest down, and the third member holds the file" $? "$(wrote $N wn); $(gotw $O h2)"
	ge $P rh-held 1 && lost $P p1 "another member leads" 30 3 "term 2 data_term 1 held 1"; check "stale: P boots and, in the middle of its demotion pass, is refused a term" $? "held $(val $P rh-held); $(el $P p1)"
	cutck $N c2 "term 2 data_term 2 held 1"; check "cut: the second holder's image, its power cut in that pass, is clean at term 2, held" $? "$(cutw $N c2)"
	lost $P p2 "another member leads" 30 2 "term 2 data_term 1 held 1"; check "repair: with the pass's source gone P is still refused, its demotion unfinished" $? "$(el $P p2)"
	won $O on 3 2 2 && is $O wo-rc 0; check "elect: the third member, level with the second holder, is elected at term 3 by P's vote and its fsync is answered" $? "$(el $O on); $(wrote $O wo)"
	got $P h3 && dem $P dm "term 3: data term 1 held 1"; check "repair: P's demotion finishes from the third holder" $? "$(gotw $P h3); $(demw $P dm)"
	got $N h4 && dem $N dn "term 3: data term 2 held 1"; check "rejoin: the second holder boots, is demoted and copies the third's file" $? "$(gotw $N h4); $(demw $N dn)"
	want=4 what="w1, wa, wn and wo, without wu"
}
checks_many() {
	maj=$((need + 1)) f=$(((NM - 1) / 2)) half=$((NM / 2)) odd=$((NM % 2))
	r=0; w=; for g in $REST; do ge $g s1-reg 1 && got $g h1 || r=1; w="$w$(gotw $g h1); "; done
	check "source: each of the others registers the holder and copies its first file" $r "$w"
	r=0; w=; for g in $LIVE; do ge $g oa-media 1 || r=1; w="$w$g $(val $g oa-media) "; done
	[ $r = 0 ] && ge $P ou-media 1 && is $TH ob-media 0 && is $P pe-pending 1; check "ack: with the file on $((need - 1)) other member(s) of the $need a majority takes, P's fsync has not returned" $? "pending $(val $P pe-pending); on media: P $(val $P ou-media), ${w:-no other }and $TH $(val $TH ob-media)"
	is $P bd-rc 0 && ge $TH oc-media 1; check "ack: one more member copies it and the fsync is answered 0" $? "rc $(val $P bd-rc) '$(val $P bd-err)' after $(val $P bd-ms) ms, on $TH's media $(val $TH oc-media)"
	r=0; w=; for g in $REST; do got $g h2 || r=1; w="$w$(gotw $g h2); "; done; check "ack: every member has it once their threads run" $r "$w"
	[ "$(num "$(val $P wp-rc)" 0)" != 0 ] && is $P wp-err "Input/output error" && [ "$(num "$(val $P wp-ms)" 99999)" -lt 15000 ] && is $P lp-lapsed 1; check "split: P, with $((half - 1)) of the others, has its fsync answered EIO at its bound" $? "P's side $NEAR, the other $FAR; $(wrote $P wp), lapses $(val $P lp-lapsed)"
	lost $P p1 "fewer than a majority's records" 107 $half "term 1 data_term 1 held 1"; check "split: P is refused a term while it lasts" $? "$(el $P p1)"
	if [ $odd = 1 ]; then
		won $N nn 2 $maj $maj && is $N wn-rc 0; r=$?; w=; for g in $(without "$FAR" $N); do got $g h3 || r=1; w="$w$(gotw $g h3); "; done
		check "split: the other side's $maj elect one of them at term 2, and its fsync is answered" $r "$(el $N nn); $(wrote $N wn); $w"
	else
		case $(val $N nn-last) in "fewer than a majority's records, error 107, term 0, members $NM, records $half, votes 0, "*) [ "$(num "$(val $N nn-rc)" 0)" != 0 ] && is $N nn-mode ro;; *) false;; esac; check "split: the other half is refused a term too, so nobody writes" $? "$(el $N nn)"
		won $P p2 2 $NM $NM; check "heal: P is elected at term 2 by all $NM" $? "$(el $P p2)"
	fi
	r=0; is $H w2-rc 0 || r=1; w=; for g in $OTHERS; do got $g h4 || r=1; w="$w$(gotw $g h4); "; done; check "heal: every member copies the holder's next file" $r "$(wrote $H w2); $w"
	r=0; w=; for g in $LOST; do t=c3$(low $g); is $g c3-log whole && is $g c3-warnings 0 && is H $t-fsck 0 && is H $t-show 0 && is H $t-rows "term 2 data_term 2 held 0;" || r=1; w="$w$g log $(val $g c3-log), reports $(val $g c3-warnings), fsck rc $(val H $t-fsck), rows $(val H $t-rows) "; done
	check "lost: $f guest(s) without power at once, each image clean at the holder's term" $r "$w"
	r=0; lat $H lt 5 || r=1; w=; for g in $UP; do got $g h5 || r=1; w="$w$(gotw $g h5); "; done; check "lost: the holder's fsyncs are still answered 0 by the $need left" $r "$(latw $H lt); $w"
	[ "$(num "$(val $H wz-rc)" 0)" != 0 ] && is $H wz-err "Input/output error" && lost $H q1 "fewer than a majority's records" 107 $need "term 2 data_term 2 held 1"; check "one more: the holder's fsync is answered EIO and it is refused a term" $? "$(wrote $H wz); $(el $H q1)"
	won $H q2 3 $((NM - f)) $((NM - f)) && is $H w3-rc 0; r=$?; w=; for g in $UP; do got $g h6 || r=1; w="$w$(gotw $g h6); "; done; check "one back: $((NM - f)) of $NM elect it at term 3 and its fsync is answered" $r "$(el $H q2); $(wrote $H w3); $w"
	r=0; w=; for g in $LOST; do got $g h7 || r=1; w="$w$(gotw $g h7); "; done; check "return: each lost guest boots on what its power left and copies the file" $r "$w"
	want=$((4 + odd + $(num "$(val $H lt-n)" 0) + $(num "$(val $H xp-media)" 0) + $(num "$(val $H xz-media)" 0))) what="every file answered 0 and what the holder kept of two that were not"
}
checks_minority() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	[ "$(num "$(val $P wp-rc)" 0)" != 0 ] && is $P wp-err "Input/output error" && [ "$(num "$(val $P wp-ms)" 99999)" -lt 15000 ] && is $P lp-lapsed 1; check "alone: P, cut from both others, has its fsync answered EIO at its bound" $? "$(wrote $P wp), lapses $(val $P lp-lapsed)"
	won $N nn 2 2 2 && is $N wn-rc 0 && got $O h2; check "majority: one of the other two is elected at term 2 by the other's vote, and its fsync is answered" $? "$(el $N nn); $(wrote $N wn); $(gotw $O h2)"
	lost $P p1 "fewer than a majority's records" 107 1 "term 1 data_term 1 held 1"; check "alone: P is refused a term while the partition lasts" $? "$(el $P p1); term's end $(val $P pc-end)"
	want=3 what="w1, wn and wm, without wp"
	lost $P p2 "another member leads" 30 3 "term 2 data_term 1 held 1" || lost $P p2 "another member leads" 30 3 "term 2 data_term 2 held 0"; check "heal: P is refused a term once both links are back" $? "$(el $P p2)"
	got $P h3 && dem $P dm "term 2: data term 1 held 1"; check "heal: P's demotion pass copies the new holder's file" $? "$(gotw $P h3); $(demw $P dm)"
	is $N wm-rc 0 && got $P h4 && got $O h4; check "heal: both others copy the holder's next file" $? "$(wrote $N wm); $(gotw $P h4); $(gotw $O h4)"
}
checks_suspend() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	won $N nn 2 2 2 && is $N wn-rc 0 && got $O h2; check "asleep: with P suspended one of the other two is elected at term 2 by the other's vote, and its fsync is answered" $? "$(el $N nn); $(wrote $N wn); $(gotw $O h2)"
	is $P zz-slept-rc 0 && ge $P zz-slept 11; check "asleep: P slept past its bound by its boot clock, which its monotonic clock did not count" $? "suspend rc $(val $P zz-slept-rc), $(val $P zz-slept) s"
	is $P zz-read "1 Input/output error" && is $P zz-make "1 Input/output error" && is $P lp-lapsed 1; check "woken: P's first read and its first create answer EIO, its term's bound passed in its sleep" $? "read $(val $P zz-read), create $(val $P zz-make), lapses $(val $P lp-lapsed)"
	want=3 what="w1, wn and wm, without P's of its waking"
	lost $P p2 "another member leads" 30 3 "term 2 data_term 1 held 1" || lost $P p2 "another member leads" 30 3 "term 2 data_term 2 held 0"; check "heal: P is refused a term once both links are back" $? "$(el $P p2)"
	got $P h3 && dem $P dm "term 2: data term 1 held 1"; check "heal: P's demotion pass copies the new holder's file" $? "$(gotw $P h3); $(demw $P dm)"
	is $N wm-rc 0 && got $P h4 && got $O h4; check "heal: both others copy the holder's next file" $? "$(wrote $N wm); $(gotw $P h4); $(gotw $O h4)"
}
checks_quorum() {
	copied $Q $S && is H old-rc 0 && is $O of-frz 0 && is $O of-thw 0; check "source: both others copy the holder's first file, and one's volume is copied aside as it then is" $? "$(gotw $Q h1); $(gotw $S h1); copy rc $(val H old-rc)"
	cutck $O c1 "term 1 data_term 1 held 0" && ge $P wo-atstart 10 && ge $P mo-more 10; check "one down: with one member's power cut P's fsyncs go on being answered 0" $? "$(cutw $O c1); before it $(val $P wo-atstart), after it $(val $P mo-more) more"
	nok=$(num "$(val $P oe-ok)" 0)
	cutck $N c2 "term 1 data_term 1 held 0" && is $P oe-ended 1 && is $P oe-lead $nok && is $P oe-late 0 && is $P oe-bad 3 && is $P oe-firsterr "Input/output error" && [ "$(num "$(val $P oe-firstms)" 99999)" -lt 15000 ] && is $P lp-lapsed 1; check "both down: P's fsync is answered EIO at its bound and none is answered 0 again" $? "$(cutw $N c2); answered 0 $nok times, after the first failure $(val $P oe-late); that one after $(val $P oe-firstms) ms '$(val $P oe-firsterr)', failures $(val $P oe-bad), lapses $(val $P lp-lapsed)"
	command grep -o 'filename "wo-[0-9]*"' "$FIXDIR/three-run-$stamp-cut-c2-show.txt" | sort -u > "$W/have"
	mis=0; i=0; while [ $i -lt "$nok" ]; do grep -q -F "filename \"wo-$i\"" "$W/have" || mis=$((mis + 1)); i=$((i + 1)); done
	[ "$nok" -ge 20 ] && [ $mis = 0 ]; check "ack: every file whose fsync was answered 0 is on the image of the member cut last" $? "$nok answered 0, $mis missing"
	lost $P p1 "fewer than a majority's records" 107 1 "term 1 data_term 1 held 1"; check "alone: P is refused a term while both are down" $? "$(el $P p1); term's end $(val $P pc-end)"
	is $O om-media 0 && lost $O oo "another member leads" 30 2 "term 1 data_term 1 held 0"; check "old image: the member returned on the older volume is refused a term" $? "the writer's files there $(val $O om-media); $(el $O oo)"
	won $P p2 2 2 2 && is $P w2-rc 0 && got $O h2; check "return: P is elected at term 2 by that member's vote, and its pass brings the old volume level" $? "$(el $P p2); $(wrote $P w2); $(gotw $O h2)"
	got $N h3; check "return: the member cut last boots and copies what it missed" $? "$(gotw $N h3)"
	want=$((nok + 3)) what="w1, w2, the $nok answered and the one that was not"
}
checks_missed() {
	copied $Q $S && is $P ow-rc 0; check "source: both others register the holder and copy its first files" $? "$(gotw $Q h1); $(gotw $S h1)"
	xt=$(val $P pt-tid) nt=$(val $N nt-tid) ot=$(val $O ot-tid) pf=$(val $P pf-tid)
	[ "$(num "$(val $P os-rc)" 0)" != 0 ] && is $P os-err "Input/output error" && is $P lp-lapsed 1 && [ -n "$xt" ]; check "stray: P, cut from both others, writes the block again and has its fsync answered EIO at its bound" $? "$(wrote $P os), lapses $(val $P lp-lapsed); block $xt"
	won $N nn 2 2 2 && is $N on-rc 0 && [ "${nt%% *}" = "${xt%% *}" ] && [ "${nt##* }" != "${xt##* }" ]; check "one tid: the next holder writes the block at the stray's transaction id, with other bytes, and its fsync is answered" $? "$(el $N nn); $(wrote $N on); block $nt"
	got $O h2 && [ "$ot" = "$nt" ] && won $O oo 3 2 2; check "elect: the third member holds that block and is elected at term 3" $? "$(gotw $O h2); block $ot; $(el $O oo)"
	got $P h3 && dem $P dm "term 3: data term 1 held 1"; check "rejoin: P's demotion pass copies the holder's file" $? "$(gotw $P h3); $(demw $P dm)"
	[ -n "$pf" ] && [ "$pf" = "$ot" ] && is $P pf-twice 1; check "missed: the pass took the block whose transaction id its source shared" $? "P's block $pf, the holder's $ot; found by content $(val $P pf-twice)"
	pc=$(val $P pc-tid) oc=$(val $O oc-tid); [ -n "$pc" ] && [ "${pc##* }" = "${oc##* }" ]; check "missed: the other file P wrote alone has the holder's block again" $? "P's block $pc, the holder's $oc"
	got $N h3; check "rejoin: the second holder copies it too" $? "$(gotw $N h3)"
	want=5 what="w1, mb, mc, wn and wo"
}
checks_elcut() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	w=$(num "$(val $P fa-term)" 0); case $CELL in prepare) lt=1;; *) lt=$w;; esac
	is $P lo-rc 0 && is $P fa-set $CELL && is $P fa-lines 1 && is $P fa-held 1 && { [ "$w" = 2 ] || { [ $CELL = grant ] && [ "$w" = 3 ]; }; }; check "$CELL: P lets its term go, asks for the next and stops at $CELL" $? "release rc $(val $P lo-rc); fail_lease_at '$(val $P fa-set)', lines $(val $P fa-lines), holds $(val $P fa-held), term $w"
	sd=0; for g in $Q $S; do sd=$((sd + $(num "$(val $g sv-serves)" 0) - $(num "$(val $g sm-serves)" 0))); done
	if [ $CELL = grant ]; then [ $sd -ge 1 ]; else [ $sd = 0 ]; fi; check "$CELL: before the cut the others were $([ $CELL = grant ] && echo asked || echo 'not asked') for the term" $? "$sd LEASETERM served"
	cutck $P c1 "term $lt data_term 1 held 1"; check "cut: P's image is clean at term $lt, its data still term 1's" $? "$(cutw $P c1)"
	won $N nn $FT 2 2 && is $N wn-rc 0 && got $O h2; check "majority: with P down one of the other two is elected at term $FT by the other's vote, and its fsync is answered" $? "$(el $N nn); $(wrote $N wn); $(gotw $O h2)"
	lost $P p1 "another member leads" 30 3 "term $FT data_term 1 held 1" || lost $P p1 "another member leads" 30 3 "term $FT data_term $FT held 0"; check "return: P boots and is refused a term" $? "$(el $P p1)"
	got $P h3 && dem $P dm "term $FT: data term 1 held 1"; check "return: P's demotion pass copies the new holder's file" $? "$(gotw $P h3); $(demw $P dm)"
	is $N wm-rc 0 && got $P h4 && got $O h4; check "return: both others copy the holder's next file" $? "$(wrote $N wm); $(gotw $P h4); $(gotw $O h4)"
	# a member asked for its vote while it has no source commits its own rows
	e=$(($(klc A 'vnode flush failed') + $(klc B 'vnode flush failed') + $(klc C 'vnode flush failed'))); [ "$e" = 0 ]; check "own: no member's sync of its own element left an error for a later fsync" $? "$e line(s)"
	want=3 what="w1, wn and wm"
}
checks_prepare() { checks_elcut; }
checks_persist() { checks_elcut; }
checks_grant() { checks_elcut; }
checks_client() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	ge $P fl-own 1 && is $P fl-wr-rc 0 && is $P fl-returned 0 && is $N hm-media 0 && is $O hm-media 0; check "waiting: P's fsync of w2 has not returned, and only P's media name the file" $? "P's own $(val $P fl-own), returned $(val $P fl-returned); $N $(val $N hm-media), $O $(val $O hm-media)"
	wu=0; [ "$(oncut c1 lease-wu)" = 0 ] || wu=1
	cutck $P c1 "term 1 data_term 1 held 1" && [ "$(oncut c1 lease-w2)" -ge 1 ]; check "cut: P's image is clean at term 1, held, with w2" $? "$(cutw $P c1); w2 $(oncut c1 lease-w2) wu $(oncut c1 lease-wu)"
	won $P p2 2 3 3; check "return: P boots and is elected at term 2 by all three" $? "$(el $P p2)"
	is $P w3-rc 0 && got $N h2 && got $O h2; check "return: P's next fsync is answered and both others hold the file" $? "$(wrote $P w3); $(gotw $N h2); $(gotw $O h2)"
	want=$((3 + wu)) what="w1, w2 and w3$([ $wu = 0 ] || echo ', and wu, which the cut left on P')"
}
checks_stale() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	ge $P fl-own 1 && is $P fl-returned 0 && ge $N nh-held 1 && is $N nr-rc 0; check "waiting: P's fsync of w2 has not returned, and N, held in its pass, has read the file from P" $? "P's own $(val $P fl-own), returned $(val $P fl-returned); $N held $(val $N nh-held), read rc $(val $N nr-rc) sum $(val $N nr-sum)"
	won $N nn 2 2 2; check "majority: with P down N is elected at term 2 by the other's vote" $? "$(el $N nn)"
	[ "$(num "$(val $N n2-rc)" 0)" != 0 ] && is $N n2-err "No such file or directory" && is $N nq-err "Stale file handle"; check "stale: the new holder no longer has the file it read and keeps open, which no member that is up holds" $? "by name rc $(val $N n2-rc) '$(val $N n2-err)' sum $(val $N n2-sum); by the descriptor rc $(val $N nq-rc) '$(val $N nq-err)' sum $(val $N nq-sum)"
	is $N wn-rc 0 && got $O h2 && got $P h3; check "return: the next holder's fsync is answered and both others hold its file" $? "$(wrote $N wn); $(gotw $O h2); $(gotw $P h3)"
	want=2 what="w1 and wn, w2 and what followed it given up"
}
checks_vote() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	is $N bw-held 1 && is $P lo-rc 0; check "gather: with the term let go, a member is held after its gather" $? "$N held $(val $N bw-held)"
	won $P p2 2 3 3 && is $P wa-rc 0 && ge $O am-media 1 && is $P l2-rc 0; check "ack: in that hold P is elected again, its fsync is answered by the third member, and it lets the term go" $? "$(el $P p2); $(wrote $P wa), on $O's media $(val $O am-media)"
	[ "$(num "$(val $N bw-rc)" 0)" != 0 ] && is $N bw-mode ro && case $(val $N bw-last) in "no majority granted the term, error 30, term 3, members 3, records 3, votes 1, peer "*", record term 3 data_term 1 held 0") ;; *) false;; esac; check "vote: both members refuse the held candidate, whose records theirs lead" $? "$(el $N bw)"
	won $P p3 4 3 3 && is $P w4-rc 0; check "elect: P is elected at term 4 and its fsync is answered" $? "$(el $P p3); $(wrote $P w4)"
	got $N h2 && got $O h2; check "rejoin: both others copy it" $? "$(gotw $N h2); $(gotw $O h2)"
	want=3 what="w1, wa and w4"
}
checks_slave() {
	copied $N C; check "source: the other master and the SLAVE copy the holder's first file" $? "$(gotw $N h1); $(gotw C h1)"
	lat $P la 20 && got $N h2 && got C h2; check "ack: P's 20 fsyncs are answered 0, and both others hold its last file" $? "$(latw $P la); $(gotw $N h2); $(gotw C h2)"
	is $P lo-rc 0 && won $N nn 2 2 2 && is $N nn-waited 0; check "handover: the other master is elected at term 2 by P's vote alone, the SLAVE no member" $? "$(val $P lo-end); $(el $N nn)"
	is C cs-serves 0; check "SLAVE: no candidate asked it for a term" $? "LEASETERM served $(val C cs-serves)"
	got C h3 && got C h4; check "SLAVE: it copies the new holder's files" $? "$(gotw C h3); $(gotw C h4); sources left $(val C cl-left) and idle $(val C cl-idle), passes refused $(val C cl-nopass)"
	got $P h3 && got $P h4; check "handover: the old holder copies them" $? "$(gotw $P h3); $(gotw $P h4)"
	is $N ln-lapsed 1 && is C cg-gone 1; check "lapse: the SLAVE lets its idle source go once the holder's term has lapsed, its own link to it still up" $? "lapses $(val $N ln-lapsed), let go $(val C cg-gone) after $(val C cg-wait) s"
	won $N n3 3 2 2 && got $P h5 && got C h5; check "lapse: elected again at term 3, the holder is found by both others and its file copied" $? "$(el $N n3); $(gotw $P h5); $(gotw C h5)"
	want=25 what="the holders' five and the 20 fsynced"
}
checks_member() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	is $P dl-rc 0 && is $P dl-rows 1 && is $P dl-ended 0 && is $O dl-silent0 0 && lat $P la 20 && is $P la-ended 0 && got $N h2 && got $O h2; check "delete: the holder deletes a member's row with the link up; the link and the term stay, and its fsyncs reach both" $? "rc $(val $P dl-rc), rows left $(val $P dl-rows), links or elements ended $(val $P dl-ended); $(latw $P la); $(gotw $N h2); $(gotw $O h2)"
	is $O lv-cl-rc 0 && is $O lv-root-rc 0 && [ "$(num "$(val $O lv-ms)" 99999)" -lt 29000 ] && is $O lv-threads 0; check "leave: that member unmounts with both peers silent, inside two links' bound of 10 s each and with no link thread left" $? "rc $(val $O lv-cl-rc) and $(val $O lv-root-rc) in $(val $O lv-ms) ms, threads $(val $O lv-threads), links shut by the bound $(val $O lv-shut)"
	is $P wq-rc 0 && is $P lo-rc 0 && lost $N nh "no majority would grant a term" 30 2 "term 1 data_term 1 held 0"; check "half: with one device counting two members and the other three, no term is granted and none has moved" $? "$(el $N nh)"
	is $N dn-rc 0 && is $N dn-rows 1; r=$?; m=2; [ $r = 0 ] && won $N nn 2 2 2 && is $N wn-rc 0 && got $P h3; r=$?; m=3; check "two: with both rows deleted that member is elected by two of two, and its fsync is answered" $r "$(el $N nn); $(wrote $N wn); $(gotw $P h3)"
	is $P dx-rc 1 && is $P dx-err "Device or resource busy" && is $P dx-rows 1 && is $P dx-ended 0 && is $N wm-rc 0 && got $P h4; check "last row: its delete is refused, and the member goes on copying" $? "rc $(val $P dx-rc) '$(val $P dx-err)', rows $(val $P dx-rows), ended $(val $P dx-ended); $(wrote $N wm); $(gotw $P h4)"
	is $O bo-root-rc 0 && is $O bo-cl-rc 0 && got $O h5 && is $N wr-rc 0 && got $P h6 && got $O h6; check "return: with a row on every device and its links last, the member copies what it missed and what follows" $? "$(gotw $O h5); $(wrote $N wr); $(gotw $P h6); $(gotw $O h6)"
	is $N wl-rc 0 && is $N l2-rc 0 && is $O on-rc 0 && is $O on-mode rw && case $(val $O on-last) in "elected, error 0, term 3, members 3, records 3, votes "[23]", peer CL, record term 3 data_term 3 held 1") ;; *) false;; esac && is $O wo-rc 0 && got $P h7 && got $N h7; check "return: it is elected at term 3 among three, and both others copy its file" $? "$(el $O on); $(wrote $O wo); $(gotw $P h7); $(gotw $N h7)"
	m=2; is $P lt-remote_timeout_ms 5000 && lost $N nt "no majority would grant a term" 30 2 "term 1 data_term 1 held 0"; r=$?; m=3; check "bound: a member whose remote_timeout_ms is not the candidate's grants it no term" $r "$(el $N nt)"
	is $O row-px-rc 0 && is $O row-py-rc 0 && is $O wx-err "Connection timed out" && [ "$(num "$(val $O wx-ms)" 0)" -ge 5000 ] && is $O wy-rc 0 && got $P h8 && got $N h8 && is $O ex-rc 0 && is $O ey-rc 0; check "added: with two rows more in its term one member's copy no longer answers the holder's fsync, and two do" $? "$(wrote $O wx); $(wrote $O wy); $(gotw $P h8); $(gotw $N h8); dels $(val $O ex-rc) $(val $O ey-rc)"
	is $O wy2-rc "0 0 0 0 0 0" && [ "$(val $O wy2-elects)" = 0 ] && [ -n "$(val $O wy2-sum)" ] && is $O wy2-sum "$(val $O wo-sum)"; check "way out: a snapshot of the holder's tree mounts read-write, reads wo and takes a write, with no term asked for" $? "snapshot, mount, write, sync, unmount, delete rc $(val $O wy2-rc); elections $(val $O wy2-elects); sum $(val $O wy2-sum), wo's $(val $O wo-sum)"
	want=29 what="w1, wq, wn, wm, wr, wl, wo, wx, wy and the 20 fsynced"
}
checks_leave() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	ge $O hd-held 1 && ge $O hd-acted 1 && is $P w2-rc 0; check "cut: O was held inside the pass that copies w2, which the others hold" $? "held $(val $O hd-held) acted $(val $O hd-acted); $(wrote $P w2)"
	is $O ga-rc 0 && is $O gb-rc 0 && is $O r1-rc 0 && is $O r1-sum "$(val $P w1-sum)"; check "leave: O's two rows are no master's, and its read-only mount reads its own copy of w1 with no holder" $? "rc $(val $O ga-rc) $(val $O gb-rc); w1 rc $(val $O r1-rc) '$(val $O r1-err)' sum $(val $O r1-sum), P's $(val $P w1-sum)"
	is $O oo-rc 0 && is $O oo-mode rw && is $O oo-last "elected, error 0, term 2, members 1, records 1, votes 1, peer none, record term 2 data_term 2 held 1"; check "alone: O is elected by itself, a cluster of one" $? "$(el $O oo)"
	is $O rb-asked 1 && is $O rb-verified 1 && is $O rb-notver 0 && is $O rb-tgt 0 && is $O o1-rc 0 && is $O o1-sum "$(val $P w1-sum)" && [ "$(num "$(val $O o2-rc)" 0)" != 0 ] && is $O o2-err "No such file or directory"; check "alone: its unfinished pass is rolled back, w1 is whole and w2 is not there" $? "verified $(val $O rb-verified) not $(val $O rb-notver), target left $(val $O rb-tgt); w1 sum $(val $O o1-sum); w2 rc $(val $O o2-rc) '$(val $O o2-err)'"
	is $O wo-rc 0 && [ "$(num "$(val $O wo-ms)" 99999)" -lt 5000 ]; check "alone: its write and fsync wait for nobody" $? "$(wrote $O wo)"
	is $O gc-rc 1 && is $O gc-err "Device or resource busy"; check "back: a MASTER row does not bring it back" $? "rc $(val $O gc-rc) '$(val $O gc-err)'"
	is $P gw-rc 1 && is $P gw-err "Device or resource busy"; check "writer: the holder's last MASTER row is not turned while it writes" $? "rc $(val $P gw-rc) '$(val $P gw-err)'"
	is $P w3-rc 0 && got $N h3 && m=2 && won $N nn 2 2 2; r=$?; m=3; [ $r = 0 ] && is $N w4-rc 0 && got $P h4; check "stay: the other two go on, and N is elected by P's vote and its own" $? "$(wrote $P w3); $(gotw $N h3); $(el $N nn); $(wrote $N w4); $(gotw $P h4)"
	is $P p4-rc 0 && is $P p4-sum "$(val $N w4-sum)" && [ "$(num "$(val $P po-rc)" 0)" != 0 ] && is $P po-err "No such file or directory"; check "stay: P's source is N and never O, which holds a term of its own" $? "w4 rc $(val $P p4-rc) sum $(val $P p4-sum), N's $(val $N w4-sum); wo rc $(val $P po-rc) '$(val $P po-err)'"
	is $N l2-rc 0 && is $P pn-delpfs 0 && is $P pn-early-rc 1 && is $P pn-dels 0 && is $P pn-create 0 && is $P pn-cl 0; r=$?; m=2; [ $r = 0 ] && won $N n3 3 2 2 && is $N w6-rc 0 && got $P h6; r=$?; m=3; check "replace: of the two one is made anew as a blank member and its row on the other left alone; it gives its vote, and copies the holder" $r "pfs-delete rc $(val $P pn-delpfs), pfs-create over the row rc $(val $P pn-early-rc), row deleted rc $(val $P pn-dels), pfs-create rc $(val $P pn-create), mount rc $(val $P pn-cl); $(el $N n3); $(wrote $N w6); $(gotw $P h6)"
	is $N wr-rc 0 && got $P h9; check "same key: a member made anew counts for the holder from the link that first names it, with no other member" $? "$(wrote $N wr); $(gotw $P h9)"
	is $O an-delpfs 0 && is $O an-early-rc 1 && is $O an-dels "0 0" && is $O an-create 0 && is $O an-cl 0 && is $N w5-rc 0 && got $P h5 && got $O h5; check "anew: O's PFS deleted, a blank one of the cluster is refused until its rows are, and as a new member it copies the holder" $? "pfs-delete rc $(val $O an-delpfs), pfs-create over the rows rc $(val $O an-early-rc), rows deleted rc $(val $O an-dels), pfs-create rc $(val $O an-create), mount rc $(val $O an-cl); $(wrote $N w5); $(gotw $P h5); $(gotw $O h5)"
	is $O cf-rc 0 && is $O fr-rc "0 0" && is $O jn-more 1 && is $O gd-rc 0 && is $O ge-rc 0 && is $O co-rc 0 && is $O r5-rc 0 && is $O r5-sum "$(val $N w5-sum)"; check "unmounted: O, its cluster not mounted since the device was and the holder registered for it, leaves, and with its links ended mounts and reads its own copy" $? "unmount rc $(val $O cf-rc), device again rc $(val $O fr-rc), registered $(val $O jn-more), rows rc $(val $O gd-rc) $(val $O ge-rc), mount rc $(val $O co-rc) '$(val $O co-err)'; w5 rc $(val $O r5-rc) sum $(val $O r5-sum), N's $(val $N w5-sum)"
	is $O aq-dels "0 0" && is $O aq-create 0 && is $O aq-cl 0 && is $N w7-rc 0 && got $O h7 && is $N w8-rc 0 && got $O h8 && got $P h8; check "same term: a member that came in another's place in N's term, on new keys, keeps that term when the third is silent past the bound" $? "rows deleted rc $(val $O aq-dels), pfs-create rc $(val $O aq-create), mount rc $(val $O aq-cl); $(wrote $N w7); $(gotw $O h7); $(wrote $N w8); $(gotw $O h8); $(gotw $P h8)"
	want=9 what="w1 to w8 and wr, without wo"
}
checks_replace() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	is $O ga-rc 0 && is $O gb-rc 0 && is $P w2-rc 0 && got $N h2; check "two: O leaves, and the two that stay both hold w2" $? "rows rc $(val $O ga-rc) $(val $O gb-rc); $(wrote $P w2); $(gotw $N h2)"
	is $P lo-rc 0 && is $P gq-rc 0 && is $P oo-mode rw && is $P oo-last "elected, error 0, term 2, members 1, records 1, votes 1, peer none, record term 2 data_term 2 held 1" && is $P wo-rc 0 && [ "$(num "$(val $N no-rc)" 0)" != 0 ]; check "left: P lets its term go, leaves and writes alone, and N, which still has it for its source, is given none of it" $? "remount rc $(val $P lo-rc), row rc $(val $P gq-rc); $(el $P oo); $(wrote $P wo); N's read rc $(val $N no-rc) '$(val $N no-err)'"
	is $P pn-delpfs 0 && is $P pn-early-rc 1 && is $P pn-dels 0 && is $P pn-create 0 && is $P pn-cl 0 && [ "$(num "$(val $P thr-freeze)" 0)" -ge 1 ]; check "blank: the holder's PFS and row are deleted, and a blank member is made on its host with its pass held" $? "threads frozen $(val $P thr-freeze), pfs-delete rc $(val $P pn-delpfs), pfs-create over the row rc $(val $P pn-early-rc), row deleted rc $(val $P pn-dels), pfs-create rc $(val $P pn-create), mount rc $(val $P pn-cl)"
	e="Transport endpoint is not connected"; [ "$(val $N rb-n)" = "$(val $N ra-n)" ] && is $N r1-err "$e" && is $N r2-err "$e"; check "keep: N takes the blank member for no source, and over 20 s read-only answers no file as absent" $? "registered $(val $N ra-n) then $(val $N rb-n) times; w1 rc $(val $N r1-rc) '$(val $N r1-err)', w2 rc $(val $N r2-rc) '$(val $N r2-err)'"
	m=2; won $N n3 2 2 2 && is $N r3-rc 0 && is $N r3-sum "$(val $P w1-sum)" && is $N r4-rc 0 && is $N r4-sum "$(val $P w2-sum)" && is $N w3-rc 0 && got $P h3 && is $P p2-rc 0 && is $P p2-sum "$(val $P w2-sum)"; r=$?; m=3; check "elect: N is elected by the blank member's vote, has both files whole and gives them to it" $r "$(el $N n3); w1 sum $(val $N r3-sum), P's $(val $P w1-sum); w2 sum $(val $N r4-sum), P's $(val $P w2-sum); $(wrote $N w3); $(gotw $P h3); w2 rc $(val $P p2-rc) sum $(val $P p2-sum)"
	is $O an-create 0 && is $O an-cl 0 && is $N w4-rc 0 && got $P h4 && got $O h4; check "anew: O comes back as a blank member too and copies the holder" $? "pfs-create rc $(val $O an-create), mount rc $(val $O an-cl); $(wrote $N w4); $(gotw $P h4); $(gotw $O h4)"
	want=4 what="w1 to w4"
}
checks_form() {
	is $P mk-own 0 && is $P mk-delpfs 0 && is $P mk-master 1 && is $P mk-slave 0 && is $P mk-delrow 0 && is $P mk-again 0 && is $P mk-gone 0; check "row: one made over a PFS with a file refuses a blank master in its place and takes a slave, and once it is deleted takes the master" $? "write rc $(val $P mk-own), pfs-delete rc $(val $P mk-delpfs), master refused $(val $P mk-master), slave rc $(val $P mk-slave), row's delete rc $(val $P mk-delrow), master rc $(val $P mk-again), last delete rc $(val $P mk-gone)"
	is $S br$b-create 0 && is $S br$b-rw 0 && is $S br$b-dd 0 && is $S br$b-ro 0; check "form: a member is made with a file written before its rows, and a blank one has the lower pfs_fsid" $? "try $((b + 1)): pfs-create rc $(val $S br$b-create), mount rc $(val $S br$b-rw), write rc $(val $S br$b-dd), remount rc $(val $S br$b-ro)"
	lost $P bp "another member leads" 30 3 "term 0 data_term 0 held 0"; check "form: the blank member is refused the first term" $? "$(el $P bp)"
	is $S r1-rc 0 && [ -n "$(val $S br$b-sum)" ] && is $S r1-sum "$(val $S br$b-sum)" && got $P h1 && got $Q h1 && is $S w1-rc 0 && got $P h2 && got $Q h2; check "form: the member with the file has it after its election and gives it to both" $? "sum $(val $S r1-sum), written $(val $S br$b-sum); $(gotw $P h1); $(gotw $Q h1); $(wrote $S w1); $(gotw $P h2); $(gotw $Q h2)"
	c=$(klc $P 'CL holds the tree of term 1 whole'); [ "$c" = 1 ]; check "form: a member's log says once that it holds the term's tree" $? "P $c line(s)"
	is $Q bq-create 0 && is $Q bq-dd 0 && ge $Q kq-media 1 && ge $Q kq-said 1 && is $S w2-rc 0 && got $P h3; check "own: a member that brings a file of its own keeps it, and the other two go on" $? "pfs-create rc $(val $Q bq-create), write rc $(val $Q bq-dd); on media after 16 s $(val $Q kq-media), passes refused $(val $Q kq-said); $(wrote $S w2); $(gotw $P h3)"
	is $Q an-create 0 && is $Q an-cl 0 && is $S w3-rc 0 && got $P h4 && got $Q h4; check "anew: blank, it copies the holder" $? "pfs-create rc $(val $Q an-create), mount rc $(val $Q an-cl); $(wrote $S w3); $(gotw $P h4); $(gotw $Q h4)"
	want=4 what="old and w1 to w3"
}
checks_midpass() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	r=0; for g in $N $O; do ge $g hd-held 1 && ge $g hd-acted 1 || r=1; done; [ $r = 0 ] && ge $P ou-media 1; check "cut: both others were held inside the pass that copies w2, which P's own media had, when P's power was cut" $? "$N held $(val $N hd-held) acted $(val $N hd-acted); $O held $(val $O hd-held) acted $(val $O hd-acted); own $(val $P ou-media)"
	won $N nn 2 2 2; check "elect: with P down N is elected at term 2 by the other's vote" $? "$(el $N nn)"
	is $N rb-asked 1 && is $N rb-ended 1 && is $N rb-verified 1 && is $N rb-notver 0 && is $N rb-tgt 0; check "rollback: the election ends N's held pass, and its tree is put back to the last verified one before the term is held" $? "asked $(val $N rb-asked), pass ended $(val $N rb-ended), verified $(val $N rb-verified) not $(val $N rb-notver), target left $(val $N rb-tgt)"
	is $N n1-rc 0 && [ -n "$(val $P w1-sum)" ] && is $N n1-sum "$(val $P w1-sum)" && [ "$(num "$(val $N n2-rc)" 0)" != 0 ] && is $N n2-err "No such file or directory"; check "read: N serves w1 as P wrote it and nothing of w2" $? "w1 rc $(val $N n1-rc) sum $(val $N n1-sum), P's $(val $P w1-sum); w2 rc $(val $N n2-rc) '$(val $N n2-err)' sum $(val $N n2-sum)"
	is $N wn-rc 0 && got $O h2 && got $P h3; check "return: N's fsync is answered and both others hold its file" $? "$(wrote $N wn); $(gotw $O h2); $(gotw $P h3)"
	want=2 what="w1 and wn, w2 given up"
}
checks_two() {
	early() { echo "three: ended early, $fail failed; the run's other checks were not read"; exit 1; }
	r=0; for g in $GS; do is $g cm-create 0 && is $g cm-mount 0 || r=1; for h in $GS; do [ $g = $h ] || is $g row-m$h-rc 0 || r=1; done; done
	check "two: a second cluster is made of the same three hosts, its rows beside the first's" $r "create $(val A cm-create) $(val B cm-create) $(val C cm-create), mount $(val A cm-mount) $(val B cm-mount) $(val C cm-mount)"
	cw() { echo "$1 $2: $(val $1 $2-ok) of $(val $1 $2-n) answered 0, slowest $(val $1 $2-max) ms '$(val $1 $2-err)', last rc $(val $1 $2-last)"; }
	cg() { ge $1 $2-n 20 && [ "$(val $1 $2-ok)" = "$(val $1 $2-n)" ] && is $1 $2-last 0 && [ "$(num "$(val $1 $2-max)" 99999)" -lt ${3:-9000} ]; }
	mw() { is $1 $2-rc 0 && is $1 $2-mode rw && case $(val $1 $2-last) in "elected, error 0, term $3, members 3, "*"record term $3 data_term $3 held 1") ;; *) false;; esac; }
	is $M1 m1-mode rw && if [ $M1 != $P ]; then mw $M1 m1 1 && mw $P m2 2; else mw $P m1 1; fi; check "elect: P, which holds CL, is given CM's term too" $? "$M1 $(val $M1 m1-last)$([ $M1 = $P ] || echo "; $P $(val $P m2-last)")"
	[ "$END" != m2 ] || early
	cg $P ca 5000 && cg $P mb 5000 && is $P both-lapsed 0; check "one holder: P writes both for 30 s, three times the bound, keeps both terms, and no fsync waits out a thread's 5 s poll" $? "$(cw $P ca); $(cw $P mb); lapses $(val $P both-lapsed)"
	got $Q h3 && got $S h3 && got $Q h4 && got $S h4; check "one holder: both others copy both" $? "CL $(gotw $Q h3); $(gotw $S h3); CM $(gotw $Q h4); $(gotw $S h4)"
	# the election after it is told so again, which it is not once its own cut is as high
	[ "$(num "$(val $Q m2r-rc)" 0)" != 0 ] && is $Q m2r-mode ro && ge $Q m2r-level 1 && ge $Q m3-level $(($(num "$(val $Q m2r-level)" 0) + 1)) && [ -n "$(val $Q m2r-own)" ] && [ "$(val $Q m2r-own)" = "$(val $Q m3-own)" ]; check "elect: refused by both others after one of them named its tree as the released one, that member keeps the cut it recorded" $? "$(val $Q m2r-last); told so $(val $Q m2r-level) then $(val $Q m3-level) times, its cut $(val $Q m2r-own) then $(val $Q m3-own)"
	[ "$(val $Q c4-cut)" != "$(val $S c4-cut)" ] && ge $Q m3-level 1 && mw $Q m3 $MT; check "elect: the member with the same tree at the lower cut is elected in CM, P holding CL" $? "$Q cut $(val $Q c4-cut), $S cut $(val $S c4-cut), told so $(val $Q m3-level); $(val $Q m3-last)"
	[ "$END" != m3 ] || early
	[ "${THAW:-9999}" -lt 2500 ] || cnr "the two writers were thawed in ${THAW:-?} ms, so their requests need not have met"
	cg $P cb && cg $Q mc && is $P each-lapsed 0 && is $Q each-lapsed 0 && ge $P fr-sync_freeze 1 && ge $Q fr-sync_freeze 1 && is $P ft-sync_freeze 0 && is $Q ft-sync_freeze 0; check "two writers: P writes CL and Q writes CM at once, each asking for the other's tree at once, and each fsync is answered 0" $? "thawed in ${THAW:-?} ms; $(cw $P cb); $(cw $Q mc); lapses $(val $P each-lapsed) $(val $Q each-lapsed)"
	ge $S mv-asked 0 && [ "$(val $S mv-asked)" -lt 5000 ] || cnr "no hint asked $S for a pass as it let CM's former holder go: $(val $S mv-asked) ms before"
	ge $S mv-moved 0 && [ "$(num "$(val $S mv-moved)" 99999)" -lt 1500 ]; check "elect: the third member, let go by CM's former holder, copies from the new one without waiting for its 5 s poll" $? "$S after $(val $S mv-moved) ms"
	got $S h5 && got $S h6 && got $Q h5 && got $P h6; check "two writers: each is the other's replica, and the third member has both" $? "$(gotw $S h5); $(gotw $S h6); $(gotw $Q h5); $(gotw $P h6)"
	is $P e1-silent 1 && is $Q e1-silent 1 && cg $P cd && cg $Q md && is $P cut-lapsed 0 && is $Q cut-lapsed 0; check "cut: with no link between the two writers each writes on, answered by the third member" $? "$(cw $P cd); $(cw $Q md); lapses $(val $P cut-lapsed) $(val $Q cut-lapsed)"
	got $S h7 && got $S h8 && got $Q h7 && got $P h8; check "return: the link is back and each copies what it missed of the other's" $? "$(gotw $S h7); $(gotw $S h8); $(gotw $Q h7); $(gotw $P h8)"
	want=$(( $(num "$(val $P ca-n)" 0) + $(num "$(val $P cb-n)" 0) + $(num "$(val $P cd-n)" 0) + 4 )) what="every file written"
	wantm=$(( $(num "$(val $M1 ma-n)" 0) + $(num "$(val $P mb-n)" 0) + $(num "$(val $Q mf-n)" 0) + $(num "$(val $Q mc-n)" 0) + $(num "$(val $Q md-n)" 0) + 5 ))
}
checks_nobody() {
	copied $Q $S; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
	b=$(num "$(val H back-s)" 99); [ $b -lt 20 ] || cnr "the other member was back at the holder after $b s, past what the holder's term can wait"
	is $N bw-held 1 && [ "$(num "$(val $N bw-rc)" 0)" != 0 ] && is $N bw-mode ro && case $(val $N bw-line) in *", term 2, members 3, records 2, votes 1, "*", record term 2 data_term 1 held 0") ;; *) false;; esac; check "nobody: that member grants itself term 2 and the other refuses it, back at the holder $b s after the cut" $? "$(val $N bw-line); then $(el $N bw)"
	is $P w2-rc 0 && is $P pr-lapses 0; check "nobody: the holder of term 1 never lapsed and its fsync is answered" $? "$(wrote $P w2), lapses $(val $P pr-lapses)"
	is $N nr-followed 1 && got $N h2 && got $O h2; check "nobody: it follows the holder of term 1 again and copies the file it missed" $? "followed $(val $N nr-followed) ($(val $N nr-line)); $(gotw $N h2); $(gotw $O h2)"
	is $P lo-rc 0 && won $N nn 2 3 2 && is $N w3-rc 0; check "elect: the holder lets its term go and that member wins term 2 after all" $? "$(el $N nn); $(wrote $N w3)"
	got $P h3 && got $O h3; check "elect: both others copy its file" $? "$(gotw $P h3); $(gotw $O h3)"
	want=3 what="w1, w2 and w3"
}
checks_handover() {
ge $Q s1-reg 1 && ge $S s1-reg 1 && got $Q h1 && got $S h1; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
lat $P la 20; check "ack: each of P's 20 fsyncs is answered 0" $? "$(latw $P la)"
is $P e1-silent 1 && is $N e1-silent 1; check "silent: P and N each end the stopped link once" $? "P $(val $P e1-silent) N $(val $N e1-silent)"
[ "$(num "$(val $N nv-rc)" 0)" != 0 ] && is $N nv-mode ro && is $N nv-waited 1 && is $N nv-last "a member's promise holds, error 11, term 0, members 3, records 2, votes 0, peer CL, record term 1 data_term 1 held 0"; check "prevote: N, cut from the holder alone, is refused by the other member's promise twice and takes no term" $? "$(el $N nv)"
ge $O og-gathers 2; check "prevote: that member refused every gather by a renewal's promise to the holder" $? "$O refused $(val $O og-gathers)"
lat $P lb 20 && is $P lease-lapsed 0; check "one down: P, renewed by one member of two, keeps its term and has its 20 fsyncs answered 0" $? "$(latw $P lb); lapses $(val $P lease-lapsed)"
ge $N s2-reg 2 && got $N h3; check "rejoin: N registers the holder again over the new link and copies what it missed" $? "registrations $(val $N s2-reg) after $(val $N s2-wait) s; $(gotw $N h3)"
lat $P ls 5 && is $P ls-ended 0 && [ "$(num "$(val $P ls-max)" 99999)" -lt 9000 ]; check "silent: with the other member silent and its link still up, P's fsyncs are answered by N and none waits for it" $? "$(latw $P ls)"
ge $O s2-reg 2 && got $O h4; check "rejoin: that member registers the holder again and copies what it missed" $? "registrations $(val $O s2-reg) after $(val $O s2-wait) s; $(gotw $O h4)"
got $Q h5 && got $S h5; check "handover: both others hold P's last file before it" $? "$(gotw $Q h5); $(gotw $S h5); cuts $Q $(val $Q c3-cut) $S $(val $S c3-cut)"
hcut=$(val $P lo-end | sed -n 's/^term 1 released at data_term 1 cut \([0-9a-f]\{16\}\), error 0$/\1/p')
is $P lo-rc 0 && is $P lo-mode ro && [ -n "$hcut" ] && [ "$hcut" = "$(val "$H" c3-cut)" ]; check "handover: P's remount read-only releases its term at the cut the next holder recorded" $? "$(val $P lo-end)"
is $H hp-rc 0 && is $H hp-mode rw && is $H hp-waited 0 && is $H hp-last "elected, error 0, term 2, members 3, records 3, votes 2, peer CL, record term 2 data_term 2 held 1"; check "handover: that member is elected at term 2 by P's vote, waiting for no promise" $? "$(el $H hp)"
got $T h6 && ge $T tl-left 1 && ge $T tl-nopass 1 && ge $T tl-first 2; check "source: the third member's old source holds no term, its pass copies nothing, and it moves to the new holder and copies its file" $? "left $(val $T tl-left), passes refused $(val $T tl-nopass), first passes $(val $T tl-first) ($(val $T tl-first-line)); $(gotw $T h6)"
got $P h6 && ge $P pl-first 1; check "source: the old holder copies the new one's file by a first pass in its term" $? "first passes $(val $P pl-first) ($(val $P pl-first-line)); $(gotw $P h6)"
want=$(( $(num "$(val $P la-n)" 0) + $(num "$(val $P lb-n)" 0) + $(num "$(val $P ls-n)" 0) + 3 )) what="every file written"
}
alike() { for g in ${GS#A }; do cmp -s "$W/$1.A" "$W/$1.$g" || return 1; done; }
checks_$CELL
# a CL as cluster-wire.sh compares two of them, entry for entry and block for block
sed -n '/^fingerprint() {/,/^}/p' script/cluster-wire.sh | sed -e '1d' -e '$d' -e "s/^\t\"\$HAMMER2\" -v show \"\$1\" 2>\/dev\/null | awk '//" -e "s/^\t' | LC_ALL=C sort\$//" > "$W/fp.awk"
for g in $GS; do awk -f "$W/fp.awk" "$W/show.$g" 2>/dev/null | LC_ALL=C sort > "$W/fp.$g"; cp "$W/fp.$g" "$FIXDIR/three-run-$stamp-fp-$(low $g).txt"; done
nf=$(grep -c ' FILE$' "$W/fp.A")
[ "$nf" = "$want" ] && alike fp; check "tree: the $NM media hold one CL of $want file entries, $what, entry for entry and block for block" $? "A $nf entries; lines differing$(for g in ${GS#A }; do printf ' A and %s %s' $g "$(diff "$W/fp.A" "$W/fp.$g" | grep -c '^[<>]')"; done)"
if [ $CELL = two ]; then
sed 's/"CL/"CM/g' "$W/fp.awk" > "$W/fpm.awk"
for g in $GS; do awk -f "$W/fpm.awk" "$W/show.$g" 2>/dev/null | LC_ALL=C sort > "$W/fpm.$g"; cp "$W/fpm.$g" "$FIXDIR/three-run-$stamp-fpm-$(low $g).txt"; done
nm=$(grep -c ' FILE$' "$W/fpm.A")
[ "$nm" = "$wantm" ] && alike fpm; check "tree: the $NM media hold one CM of $wantm file entries, entry for entry and block for block" $? "A $nm entries; lines differing$(for g in ${GS#A }; do printf ' A and %s %s' $g "$(diff "$W/fpm.A" "$W/fpm.$g" | grep -c '^[<>]')"; done)"
fi
if [ $CELL = handover ]; then
is $T ff-rc 0 && [ "$(num "$(val $T ff-room)" 999)" -le 80 ] && got $T h7 && got $P h7; check "room: the third member is at $(val $T ff-room) MiB above its reserve, and its figure is credited" $? "filled $(val $T ff-mib) MiB rc $(val $T ff-rc); $(gotw $T h7)"
is $H fb-rc 0 && is $H fb-mib 256 && got $P h8; check "room: the holder still stores 256 MiB, which it and P hold (F1 by the roomiest a majority needs)" $? "$H rc $(val $H fb-rc) '$(val $H fb-err)', $(val $H fb-mib) MiB in $(val $H fb-ms) ms; $(gotw $P h8)"
fi
rc=$(rawid "$clid"); m=0; w=
for g in $GS; do
	img=$FIXDIR/three-$(low $g).img
	python3 -I script/h2-voldata.py "$img" > "$FIXDIR/three-run-$stamp-vol-$(low $g).txt" 2>&1
	"$FSCK" "$img" > "$FIXDIR/three-run-$stamp-fsck-$(low $g).txt" 2>&1; f=$?
	h=0; [ $g != "$H" ] || h=1
	n=$(grep -c "^row .* clid $rc " "$FIXDIR/three-run-$stamp-vol-$(low $g).txt"); k=$(grep -c "^row .* clid $rc term $FT data_term $FT held $h " "$FIXDIR/three-run-$stamp-vol-$(low $g).txt")
	# the SLAVE's rows are read and not judged: it is no member
	[ "$f" = 0 ] && [ "$n" -ge 2 ] && { [ "$k" = "$n" ] || [ $CELL$g = slaveC ]; } || m=1
	w="$w$g fsck rc $f, $k of $n rows; "
done
check "media: the $NM images check clean, every member's row at term $FT, held on the holder's alone" $m "$w"
for g in $GS; do
	is $g kernel-warnings 0 && is $g lockdep-saturated 0 && is $g klog-alive 1 && { [ "$WANT_ASAN" != y ] || [ "$NASAN" -ge 1 ]; }; check "$g: no kernel warning, lockdep or sanitizer report" $? "$(val $g kernel-warnings), lockdep table full $(val $g lockdep-saturated), log stream alive $(val $g klog-alive), $NASAN __asan imports"
	is $g kmemleak 0 && is $g kmemleak-unloaded 0 && is $g rmmod ok && is $g threads-final 0; check "$g: kmemleak finds nothing of hammer2's and the module unloads" $? "$(val $g kmemleak), after the unload $(val $g kmemleak-unloaded), rmmod $(val $g rmmod), threads $(val $g threads-final)"
done
echo "three: $checks check(s), $fail failed"
[ "$fail" = 0 ] || exit 1

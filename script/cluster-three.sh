#!/bin/sh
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
# H2_THREE_KO loads a prebuilt HAMMER2_LOCKDEBUG module on all three in
# place of the build, which is how a control runs. The controls, each a
# scratch build with one rule taken out, and the check each must fail, are
# in doc/README.testing.md.
#
# A quorum of links is not a network: every guest runs on this host's one
# clock, and nothing here measures a rate.
#
# Exit 0 when every check passed, 1 when one failed, 2 when the run could
# not be made or read.
set -u
cd "$(dirname "$0")/.." || exit 2
GA=${H2_GUEST_A:-artix-s6-h2e}; SA=${H2_GUEST_A_SSH:-root@192.168.122.70}
GB=${H2_GUEST_B:-artix-s6-h2f}; SB=${H2_GUEST_B_SSH:-root@192.168.122.71}
GC=${H2_GUEST_C:-artix-s6-h2g}; SC=${H2_GUEST_C_SSH:-root@192.168.122.72}
FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/linux_hammer2-data/fixtures}
HOST_ADDR=${H2_HOST_ADDR:-192.168.122.1}
PORT=${H2_RELAY_PORT:-4811}	# and the two after it
SEED=${H2_WIRE_SEED:-1}
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/hammer2-utils-upstream/target/release/newfs_hammer2")}
HAMMER2=${H2_HAMMER2:-$(command -v hammer2 2>/dev/null || echo "$HOME/Projects/hammer2-utils-upstream/target/release/hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$HOME/Projects/hammer2-utils-upstream/target/release/fsck_hammer2")}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
SSH="ssh -o BatchMode=yes -o ConnectTimeout=5 -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
RUNSECS=300; grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=1200
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} $SSH"
W=$(mktemp -d) || exit 2
PIDS=; GUESTS_SET=
cnr() { echo "three: COULD-NOT-RUN: $*" >&2; exit 2; }
sshof() { case $1 in A) echo "$SA";; B) echo "$SB";; C) echo "$SC";; esac; }
domof() { case $1 in A) echo "$GA";; B) echo "$GB";; C) echo "$GC";; esac; }
low() { printf %s "$1" | tr ABC abc; }

guest_off() {	# guest_off <side>: unmount, unload, detach its volume
	d=$(domof "$1")
	[ "$($VIRSH domstate "$d" 2>/dev/null)" != running ] ||
		timeout 45 $SSH "$(sshof "$1")" 'umount -f /mnt/h2c 2>/dev/null; umount -f /mnt/h2r 2>/dev/null; rmmod hammer2 2>/dev/null; true' >/dev/null 2>&1
	$VIRSH detach-disk "$d" vdb --live >/dev/null 2>&1
	$VIRSH detach-disk "$d" vdb --config >/dev/null 2>&1
}
cleanup() {
	rc=$?
	for p in $PIDS; do kill -CONT "$p" 2>/dev/null; kill "$p" 2>/dev/null; done
	[ "$rc" = 2 ] && [ -n "$GUESTS_SET" ] && for g in A B C; do guest_off $g; done
	rm -rf "$W"
}
trap cleanup EXIT

command -v virsh >/dev/null 2>&1 || cnr "no virsh"
for f in "$NEWFS" "$HAMMER2" "$FSCK"; do [ -x "$f" ] || cnr "no utility at $f (H2_NEWFS, H2_HAMMER2, H2_FSCK)"; done
[ -d "$FIXDIR" ] || cnr "no $FIXDIR"
[ -r "$KDIR/.config" ] || cnr "no kernel tree at $KDIR"
for g in A B C; do $VIRSH domstate "$(domof $g)" >/dev/null 2>&1 || cnr "no guest $(domof $g)"; done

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
# <port>: the MASTER row that dials it; dial <tag> <peer>: that row dialed;
# up <tag>: the links handed in since the last up, awaited 15 s; src <tag> <n>: the holder's element registered for
# the nth time, awaited 60 s; seen <tag>: links ended as silent so far, and
# silent <tag> <n>: the nth awaited 40 s; lat <tag> <count> <secs>: fsyncs of
# 4 KiB files one after another until either runs out, those answered 0, the
# slowest in ms and the links ended meanwhile; has <tag> <name>: a file on
# this member's own media, awaited 180 s, then the thread idle and ROOT
# synced; cut <tag>: the cut of its last level; gather <tag>: the gathers this
# member refused by a renewal's promise; ended <tag>: the last line
# of a term's end; left <tag>: elements gone since their member held no term;
# big <tag> <MiB>: a file of random bytes and its fsync
P=/sys/module/hammer2/parameters
RG='remote element CL registered at clindex 1'
IDL='syncsnap: idle clindex'
SI='HM2 peer silent for'
HD='cluster link handed to the message threads'
D=/run/h2tls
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
	/tmp/h2service add $R --clid "$3" --label $2 --path "span:$4:$5" > /tmp/h2three.row; echo "row-$2-rc $?"
	sed -n 's/^h2service: added copyid=//p' /tmp/h2three.row > /tmp/h2three.id-$2
	echo "row-$2 $(cat /tmp/h2three.id-$2)"
	sync -f $R
	;;
dial)
	/tmp/h2service dial $R --keys /tmp/h2keys --copyid "$(cat /tmp/h2three.id-$3)" $(cat $D/args-$3) > /tmp/h2three.dial 2>&1; echo "$2-$3-rc $?"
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
seen)
	echo "$2-silent0 $(klog "$SI")"; echo "$2-reg0 $(klog "$RG")"
	;;
silent)
	n=0; until [ "$(klog "$SI")" -ge "$3" ] || [ $n -ge 200 ]; do sleep 0.2; n=$((n + 1)); done
	echo "$2-silent $(klog "$SI")"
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
ended)
	echo "$2-end $(kl | grep 'lease term [0-9]* \(released\|ended held\)' | tail -1 | sed 's/.*lease term/term/')"
	;;
left)
	echo "$2-left $(klog "detached: it does not hold this member's term")"
	echo "$2-nopass $(kl | grep 'source holds term 0, ' | grep -c 'no pass, delete error 0')"
	echo "$2-first $(klog 'first pass in term')"
	echo "$2-first-line $(kl | grep 'first pass in term' | tail -1 | sed 's/.*first pass in //')"
	;;
gather)
	echo "$2-gathers $(klog 'lease gather by .*: no term granted for .*, promised by a renewal')"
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

for g in A B C; do guest_off $g; done
GUESTS_SET=1
for g in A B C; do
	img=$FIXDIR/three-$(low $g).img; d=$(domof $g)
	rm -f "$img"
	truncate -s 2G "$img" && "$NEWFS" -L ROOT "$img" >/dev/null 2>&1 || cnr "newfs_hammer2 failed on $img"
	st=$($VIRSH domstate "$d" 2>/dev/null)
	# setup.sh reads the serial of the volume it is about to write
	err=$($VIRSH attach-disk "$d" "$img" vdb --targetbus virtio --serial h2wire$([ $g = A ] && echo a || echo b) $([ "$st" = running ] && echo --live || echo --config) 2>&1) || cnr "could not attach $img to $d: $err"
	[ "$st" = running ] || $VIRSH start "$d" >/dev/null 2>&1 || cnr "$d did not start"
done
for g in A B C; do
	s=$(sshof $g); d=$(domof $g)
	n=0; until $SSH "$s" true 2>/dev/null; do sleep 5; n=$((n + 1)); [ $n -le 60 ] || cnr "$d did not answer ssh in 5 minutes"; done
	rel=$($SSH "$s" uname -r 2>/dev/null)
	[ "$rel" = "$ko_rel" ] || cnr "the module is built for $ko_rel and $d runs $rel; point KDIR at the guests' kernel"
	# one lockdep or KASAN report silences the checker until the next boot
	[ "$($SSH "$s" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")" != 0 ] || cnr "lockdep is off on $d since an earlier report; boot it again"
	tb=$($SSH "$s" cat /proc/sys/kernel/tainted 2>/dev/null)
	case $tb in ''|*[!0-9]*) cnr "$d's taint is unreadable: '$tb'";; esac
	[ $((tb & 32)) = 0 ] || cnr "$d's boot is tainted B, so KASAN reports no more; boot it again"
	scp -q "$KO" "$s:/tmp/hammer2.ko" && scp -q "$W/h2service" "$W/common.sh" "$W/setup.sh" "$W/lease.sh" "$W/tls.sh" "$W/down.sh" "$W/three.sh" script/kmsg-stream.sh "$s:/tmp/" || cnr "copy to $d failed"
done

stamp=$(date +%Y%m%d-%H%M%S)
: > "$W/out"
phase() {	# phase <side> <script> [args]: run it on that guest, keep its output
	side=$1; script=$2; shift 2
	$RUN "$(sshof "$side")" ". /tmp/common.sh; . /tmp/$script" "$@" > "$W/$side.out" 2>&1; rc=$?
	sed "s/^/$side /" "$W/$side.out" >> "$W/out"
	if [ "$rc" = 2 ] || command grep -q COULD-NOT-RUN "$W/$side.out"; then
		command grep -m1 COULD-NOT-RUN "$W/$side.out" >&2
		cp "$W/out" "$FIXDIR/three-run-$stamp.out"
		cnr "$side $script $* ended rc=$rc"
	fi
	[ "$rc" = 0 ] || { echo "three: $side $script $* ended rc=$rc:" >&2; sed 's/^/  guest: /' "$W/$side.out" >&2; }
	return $rc
}
val() { sed -n "s/^$1 $2 //p" "$W/out" | head -1; }
num() { case "$1" in ''|*[!0-9-]*) echo "$2";; *) echo "$1";; esac; }
rawid() {	# the utility's uuid as the bytes the kernel compares
	printf '%s\n' "$1" | tr 'A-F' 'a-f' | awk -F- 'NF == 5 && length($0) == 36 {
		r = ""; for (i = 7; i >= 1; i -= 2) r = r substr($1, i, 2)
		print r substr($2, 3, 2) substr($2, 1, 2) substr($3, 3, 2) substr($3, 1, 2) $4 $5 }'
}

# the pairs: port offset, and which end is the TLS server
portof() { case $1 in AB|BA) echo "$PORT";; AC|CA) echo $((PORT + 1));; BC|CB) echo $((PORT + 2));; esac; }
for p in AB AC BC; do
	"$W/h2loop" --relay "$(portof $p)" --seed "$SEED" --raw 1 --trace "$FIXDIR/three-run-$stamp-$p.trace" > "$W/relay.$p" 2>&1 &
	eval "R_$p=$!"; PIDS="$PIDS $!"
done
sleep 0.5
for p in AB AC BC; do grep -q 'relay listening' "$W/relay.$p" || { cat "$W/relay.$p" >&2; cnr "the relay did not listen on $(portof $p)"; }; done
relaysig() {	# relaysig <signal> <side> <side>
	case $2$3 in AB|BA) p=$R_AB;; AC|CA) p=$R_AC;; BC|CB) p=$R_BC;; esac
	kill -"$1" "$p"
}

phase A setup.sh master 0 0 || exit 2
clid=$(val A clid); [ -n "$clid" ] || cnr "A's CL has no cluster id"
for g in B C; do phase $g setup.sh bmaster "$clid" 0 || exit 2; done
for g in A B C; do phase $g lease.sh mount; phase $g tls.sh check; done
key1() { od -An -N32 -tx1 /dev/urandom | tr -d ' \n'; }
K_AB=$(key1); K_AC=$(key1); K_BC=$(key1); ID=hammer2-psk-$(od -An -N4 -tx1 /dev/urandom | tr -d ' \n')
# the payloads live in these variables and the ssh pipes alone
{ echo "$K_AB" | phase A tls.sh key server "$ID-ab"; } && { echo "$K_AB" | phase B tls.sh key client "$ID-ab"; } &&
    { echo "$K_AC" | phase C tls.sh key client "$ID-ac"; } &&
    phase A three.sh first pB && phase B three.sh first pA && phase C three.sh first pA &&
    { echo "$K_AC" | phase A three.sh key pC server "$ID-ac"; } &&
    { echo "$K_BC" | phase B three.sh key pC server "$ID-bc"; } &&
    { echo "$K_BC" | phase C three.sh key pB client "$ID-bc"; } || exit 2
K_AB= K_AC= K_BC=
for g in A B C; do for h in A B C; do
	[ $g = $h ] || phase $g three.sh row p$h "$clid" "$HOST_ADDR" "$(portof $g$h)"
done; done
# one pair at a time: each end's handshake needs the other's dial, so the
# waits come after both
link() {	# link <tag> <side> <side>
	phase "$2" three.sh dial "$1" "p$3"; phase "$3" three.sh dial "$1" "p$2"
	phase "$2" three.sh up "$1-p$3"; phase "$3" three.sh up "$1-p$2"
}
for g in A B C; do $RUN "$(sshof $g)" 'rm -f /tmp/h2three.up'; done
link d0 A B; link d0 A C; link d0 B C
sleep 3

# P by the lowest pfs_fsid; Q and S the other two
set -- $(for g in A B C; do echo "$(rawid "$(val $g lease-fsid)") $g"; done | sort | awk 'NF == 2 { print $2 }')
[ $# = 3 ] || cnr "a member's pfs_fsid is unread"
P=$1 Q=$2 S=$3
higher() {	# higher <tag> <side> <side>: the one whose last level's cut is the higher
	printf '%s %s\n%s %s\n' "$(val "$2" "$1-cut")" "$2" "$(val "$3" "$1-cut")" "$3" | sort -r | awk 'NR == 1 { print $2 }'
}
other() { for g in A B C; do case $g in "$1"|"$2") ;; *) echo $g;; esac; done; }
N=; O=; H=; T=
steps() {
	for g in A B C; do phase $g three.sh seen up; phase $g lease.sh snap cs; phase $g lease.sh ackms 60000; done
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
	for g in A B C; do $RUN "$(sshof $g)" 'hammer2 -v show /dev/vdb' > "$W/show.$g" 2>/dev/null; done
	# 6
	phase $T lease.sh fill ff 64; phase $H lease.sh write w5
	phase $T three.sh has h7 w5; phase $P three.sh has h7 w5
	phase $H three.sh big fb 256; phase $P three.sh has h8 fb
	return 0
}
steps
for g in $T $P $H; do phase $g down.sh 0 0 0 lease; phase $g tls.sh down; done
for g in A B C; do scp -q "$(sshof $g):/tmp/h2wire.klog" "$FIXDIR/three-run-$stamp-$(low $g).klog" 2>/dev/null; done
{ echo "source $SRC_REV"; echo "harness-sha256 $(sha256sum < script/cluster-three.sh | cut -c1-16)"; echo "module-sha256 $KO_SUM"; echo "guest-kernel $ko_rel"; echo "roles P $P N $N O $O H $H T $T"; cat "$W/out"; } > "$FIXDIR/three-run-$stamp.out"
for g in A B C; do guest_off $g; done
for g in A B C; do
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
is() { [ "$(val "$1" "$2")" = "$3" ]; }
ge() { [ "$(num "$(val "$1" "$2")" -1)" -ge "$3" ]; }
got() { is "$1" "$2-media" 1 && ge "$1" "$2-idle" 1; }	# has's two readings
gotw() { echo "$1 on media $(val "$1" "$2-media") after $(val "$1" "$2-wait") s, idle $(val "$1" "$2-idle")"; }
el() { echo "$1 rc $(val "$1" $2-rc) mode $(val "$1" $2-mode) in $(val "$1" $2-ms) ms, waits $(val "$1" $2-waited): $(val "$1" $2-last)"; }
latw() { echo "$1 $(val "$1" $2-ok) of $(val "$1" $2-n) answered 0, slowest $(val "$1" $2-max) ms '$(val "$1" $2-err)', links ended meanwhile $(val "$1" $2-ended)"; }
lat() { ge "$1" $2-n "$3" && [ "$(val "$1" $2-ok)" = "$(val "$1" $2-n)" ]; }
klc() { command grep -c "$2" "$FIXDIR/three-run-$stamp-$(low "$1").klog"; }

echo "hammer2 lease over three masters, $GA, $GB and $GC ($ko_rel), source $SRC_REV, module $KO_SUM${H2_THREE_KO:+ given}, run three-run-$stamp: P $P, N $N, O $O, then holder $H, third $T"
r=0; for g in A B C; do for h in A B C; do [ $g = $h ] || { is $g row-p$h-rc 0 && is $g d0-p$h-rc 0 && is $g d0-p$h-handed 1; } || r=1; done; done
check "links: each member's two rows are written and dialed, and each TLS link is handed to the message threads" $r "$(for g in A B C; do for h in A B C; do [ $g = $h ] || printf '%s to %s rc %s handed %s; ' $g $h "$(val $g d0-p$h-rc)" "$(val $g d0-p$h-handed)"; done; done)"
r=0; for g in A B C; do is $g up-reg0 0 || r=1; done
check "source: with no holder no member registers another" $r "registrations A $(val A up-reg0) B $(val B up-reg0) C $(val C up-reg0)"
is $P lm-rc 0 && is $P lm-mode rw && is $P lm-last "elected, error 0, term 1, members 3, records 3, votes 3, peer CL, record term 1 data_term 1 held 1"; check "elect: P is elected at term 1 by three votes" $? "$(el $P lm)"
ge $Q s1-reg 1 && ge $S s1-reg 1 && got $Q h1 && got $S h1; check "source: both others register the holder and copy its first file" $? "$(gotw $Q h1); $(gotw $S h1)"
lat $P la 20; check "ack: each of P's 20 fsyncs is answered 0" $? "$(latw $P la)"
is $P e1-silent 1 && is $N e1-silent 1; check "silent: P and N each end the stopped link once" $? "P $(val $P e1-silent) N $(val $N e1-silent)"
[ "$(num "$(val $N nv-rc)" 0)" != 0 ] && is $N nv-mode ro && is $N nv-waited 1 && is $N nv-last "a member's promise holds, error 11, term 0, members 3, records 2, votes 0, peer CL, record term 1 data_term 1 held 0"; check "prevote: N, cut from the holder alone, is refused by the other member's promise twice and takes no term" $? "$(el $N nv)"
is $O og-gathers 2; check "prevote: that member refused both gathers by a renewal's promise to the holder" $? "$O refused $(val $O og-gathers)"
lat $P lb 20 && is $P lease-lapsed 0; check "one down: P, renewed by one member of two, keeps its term and has its 20 fsyncs answered 0" $? "$(latw $P lb); lapses $(val $P lease-lapsed)"
is $N s2-reg 2 && got $N h3; check "rejoin: N registers the holder again over the new link and copies what it missed" $? "registrations $(val $N s2-reg) after $(val $N s2-wait) s; $(gotw $N h3)"
lat $P ls 5 && is $P ls-ended 0 && [ "$(num "$(val $P ls-max)" 99999)" -lt 5000 ]; check "silent: with the other member silent and its link still up, P's fsyncs are answered by N and none waits for it" $? "$(latw $P ls)"
is $O s2-reg 2 && got $O h4; check "rejoin: that member registers the holder again and copies what it missed" $? "registrations $(val $O s2-reg) after $(val $O s2-wait) s; $(gotw $O h4)"
got $Q h5 && got $S h5; check "handover: both others hold P's last file before it" $? "$(gotw $Q h5); $(gotw $S h5); cuts $Q $(val $Q c3-cut) $S $(val $S c3-cut)"
hcut=$(val $P lo-end | sed -n 's/^term 1 released at data_term 1 cut \([0-9a-f]\{16\}\), error 0$/\1/p')
is $P lo-rc 0 && is $P lo-mode ro && [ -n "$hcut" ] && [ "$hcut" = "$(val "$H" c3-cut)" ]; check "handover: P's remount read-only releases its term at the cut the next holder recorded" $? "$(val $P lo-end)"
is $H hp-rc 0 && is $H hp-mode rw && is $H hp-waited 0 && is $H hp-last "elected, error 0, term 2, members 3, records 3, votes 2, peer CL, record term 2 data_term 2 held 1"; check "handover: that member is elected at term 2 by P's vote, waiting for no promise" $? "$(el $H hp)"
got $T h6 && ge $T tl-left 1 && ge $T tl-nopass 1 && ge $T tl-first 2; check "source: the third member's old source holds no term, its pass copies nothing, and it moves to the new holder and copies its file" $? "left $(val $T tl-left), passes refused $(val $T tl-nopass), first passes $(val $T tl-first) ($(val $T tl-first-line)); $(gotw $T h6)"
got $P h6 && ge $P pl-first 1; check "source: the old holder copies the new one's file by a first pass in its term" $? "first passes $(val $P pl-first) ($(val $P pl-first-line)); $(gotw $P h6)"
# a CL as cluster-wire.sh compares two of them, entry for entry and block for block
sed -n '/^fingerprint() {/,/^}/p' script/cluster-wire.sh | sed -e '1d' -e '$d' -e "s/^\t\"\$HAMMER2\" -v show \"\$1\" 2>\/dev\/null | awk '//" -e "s/^\t' | LC_ALL=C sort\$//" > "$W/fp.awk"
for g in A B C; do awk -f "$W/fp.awk" "$W/show.$g" 2>/dev/null | LC_ALL=C sort > "$W/fp.$g"; cp "$W/fp.$g" "$FIXDIR/three-run-$stamp-fp-$(low $g).txt"; done
nf=$(grep -c ' FILE$' "$W/fp.A"); want=$(( $(num "$(val $P la-n)" 0) + $(num "$(val $P lb-n)" 0) + $(num "$(val $P ls-n)" 0) + 3 ))
[ "$nf" = "$want" ] && cmp -s "$W/fp.A" "$W/fp.B" && cmp -s "$W/fp.A" "$W/fp.C"; check "tree: the three media hold one CL of $want file entries, entry for entry and block for block" $? "A $nf entries; lines differing A and B $(diff "$W/fp.A" "$W/fp.B" | grep -c '^[<>]'), A and C $(diff "$W/fp.A" "$W/fp.C" | grep -c '^[<>]')"
is $T ff-rc 0 && [ "$(num "$(val $T ff-room)" 999)" -le 80 ] && got $T h7 && got $P h7; check "room: the third member is at $(val $T ff-room) MiB above its reserve, and its figure is credited" $? "filled $(val $T ff-mib) MiB rc $(val $T ff-rc); $(gotw $T h7)"
is $H fb-rc 0 && is $H fb-mib 256 && got $P h8; check "room: the holder still stores 256 MiB, which it and P hold (F1 by the roomiest a majority needs)" $? "$H rc $(val $H fb-rc) '$(val $H fb-err)', $(val $H fb-mib) MiB in $(val $H fb-ms) ms; $(gotw $P h8)"
rc=$(rawid "$clid"); m=0; w=
for g in A B C; do
	img=$FIXDIR/three-$(low $g).img
	python3 -I script/h2-voldata.py "$img" > "$FIXDIR/three-run-$stamp-vol-$(low $g).txt" 2>&1
	"$FSCK" "$img" > "$FIXDIR/three-run-$stamp-fsck-$(low $g).txt" 2>&1; f=$?
	h=0; [ $g != "$H" ] || h=1
	n=$(grep -c "^row .* clid $rc " "$FIXDIR/three-run-$stamp-vol-$(low $g).txt"); k=$(grep -c "^row .* clid $rc term 2 data_term 2 held $h " "$FIXDIR/three-run-$stamp-vol-$(low $g).txt")
	[ "$f" = 0 ] && [ "$n" -ge 2 ] && [ "$k" = "$n" ] || m=1
	w="$w$g fsck rc $f, $k of $n rows; "
done
check "media: the three images check clean, every row at term 2, held on the holder's alone" $m "$w"
for g in A B C; do
	is $g kernel-warnings 0 && is $g lockdep-saturated 0 && is $g klog-alive 1 && { [ "$WANT_ASAN" != y ] || [ "$NASAN" -ge 1 ]; }; check "$g: no kernel warning, lockdep or sanitizer report" $? "$(val $g kernel-warnings), lockdep table full $(val $g lockdep-saturated), log stream alive $(val $g klog-alive), $NASAN __asan imports"
	is $g kmemleak 0 && is $g kmemleak-unloaded 0 && is $g rmmod ok && is $g threads-final 0; check "$g: kmemleak finds nothing of hammer2's and the module unloads" $? "$(val $g kmemleak), after the unload $(val $g kmemleak-unloaded), rmmod $(val $g rmmod), threads $(val $g threads-final)"
done
echo "three: $checks check(s), $fail failed"
[ "$fail" = 0 ] || exit 1

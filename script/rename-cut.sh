#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# A directory renamed into another parent, both parents fsynced, the power cut.
#
# Btrfs lost a volume to this workload on 2026-12-24: its log kept both names of
# a directory that had just been made, the replay gave a directory two links, and
# the mount failed. This filesystem has no log, and its fsync commits everything
# the change touched, so no part should be on media without the rest. Read here:
#
# Eight writers each make a directory under spool/, write and fsync two files in
# it, rename it into spool/staging/ and fsync both parents from two processes at
# once, beside a ninth that fills and removes files. When both fsyncs have
# returned the writer prints the directory's number, which leaves the guest by its
# ssh: what the host holds is what was acknowledged. The host destroys the guest
# at a moment that moves from round to round. The image is read by
# h2-dangling.py (one name for each directory, no name without its inode, link
# counts) and fsck_hammer2, then the guest mounts it read-write and each
# acknowledged directory must be in staging/ alone, with both files whole.
#
# H2_CUT_FAULT=1 is the control for the reader of the media: the round's dump is
# given a second name for one directory, which must be found.
# H2_ROUNDS (12), H2_KO. Needs one guest; exit 2 is could-not-run, 1 a failure.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/rename-cut.img
U=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$U/newfs_hammer2} FSCK=${H2_FSCK:-$U/fsck_hammer2} SHOW=${H2_SHOW:-$U/hammer2}
[ -x "$NEWFS" ] && [ -x "$SHOW" ] && [ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no hammer2-utils"; exit 2; }
ROUNDS=${H2_ROUNDS:-12}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=4 -o BatchMode=yes"
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W"' EXIT
nf=0; acked=0; cnr=0
bad() { echo "  FAIL  $*"; nf=$((nf + 1)); }
seen() {	# the guest's udev has made the disk's link, within 30 s
	$SSH "$GUEST_SSH" "i=0; until [ -b /dev/disk/by-id/virtio-$1 ]; do [ \$i -lt 30 ] || exit 1; sleep 1; i=\$((i+1)); done"
}
up() {
	virsh start $GUEST >/dev/null 2>&1; i=0
	until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 2; i=$((i+1)); [ $i -ge 90 ] && { echo "COULD-NOT-RUN: no ssh"; virsh destroy $GUEST >/dev/null 2>&1; exit 2; }; done
	# One lockdep report turns lockdep off until the next boot.
	dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
	[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; cut_power; exit 2; }
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial H2CUT >/dev/null 2>&1 && seen H2CUT &&
	    scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && $SSH "$GUEST_SSH" 'insmod /tmp/h2.ko && mkdir -p /mnt/r' ||
	    { echo "COULD-NOT-RUN: disk or module"; virsh destroy $GUEST >/dev/null 2>&1; exit 2; }
}
cut_power() { virsh destroy $GUEST >/dev/null 2>&1; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
echo "rename-cut: module $(sha256sum "$KO" | cut -c1-16)"

cat > "$W/write.sh" <<'GUEST'
D=/dev/disk/by-id/virtio-H2CUT; R=$1
mount -t hammer2 $D@ROOT /mnt/r || exit 1
S=/mnt/r/spool; mkdir -p $S/staging && sync
w() {
	n=0
	while :; do
		d=r$R-w$1-$n
		mkdir $S/$d && echo "data $d" > $S/$d/a && echo "manifest $d" > $S/$d/m &&
		sync $S/$d/a $S/$d/m $S/$d && mv $S/$d $S/staging/$d || { echo "stopped $d"; return; }
		sync $S & p=$!; sync $S/staging; q=$?; wait $p && [ $q = 0 ] && echo "ack $d"
		n=$((n+1))
	done
}
echo go
for k in 1 2 3 4 5 6 7 8; do w $k & done
while :; do i=0; while [ $i -lt 200 ]; do echo $i > /mnt/r/n$i; i=$((i+1)); done; rm -f /mnt/r/n*; done
GUEST
cat > "$W/read.sh" <<'GUEST'
dmesg -C; echo h2ring-start > /dev/kmsg
mount -t hammer2 /dev/disk/by-id/virtio-H2CUT@ROOT /mnt/r; echo "mount $?"
S=/mnt/r/spool; n=0
while read d; do
	n=$((n+1))
	[ ! -e $S/$d ] || echo "BAD $d kept its old name"
	[ "$(cat $S/staging/$d/a 2>&1)" = "data $d" ] && [ "$(cat $S/staging/$d/m 2>&1)" = "manifest $d" ] || echo "BAD $d lost"
done < /tmp/acked
echo "checked $n"
echo after > /mnt/r/after-$1 && sync; echo "write $?"
umount /mnt/r && rmmod hammer2; echo "umount $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "reports $(dmesg | grep -c 'WARNING\|BUG\|UBSAN\|Oops\|left$')"
GUEST

r=1
while [ $r -le "$ROUNDS" ]; do
	rm -f "$IMG"; truncate -s 2G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
	up; scp -q "$W/write.sh" "$GUEST_SSH:/tmp/"
	$SSH "$GUEST_SSH" "sh /tmp/write.sh $r" > "$W/out" 2>/dev/null & wp=$!
	i=0; until grep -q '^go' "$W/out" || [ $i -ge 100 ]; do sleep 0.2; i=$((i+1)); done
	sleep "$((2 + r % 5)).$((r * 37 % 100))"
	cut_power; kill $wp 2>/dev/null; wait $wp 2>/dev/null
	sed -n 's/^ack \(r[0-9]*-w[0-9]*-[0-9]*\)$/\1/p' "$W/out" > "$W/acked"; a=$(wc -l < "$W/acked")
	grep '^stopped' "$W/out" | head -3 | grep . && bad "round $r: a writer stopped on an error"
	echo "round $r: $a acknowledged"; [ "$a" -gt 0 ] || cnr=$((cnr + 1)); acked=$((acked + a))
	"$FSCK" "$IMG" >/dev/null 2>&1 || bad "round $r: fsck_hammer2 on the cut image"
	H2_HAMMER2=$SHOW python3 script/h2-dangling.py "$IMG" ROOT > "$W/dang" 2>&1; s=$?
	tail -n 3 "$W/dang" | sed 's/^/  /'
	# the ninth writer's file, cut off between its name and its inode, is a space the next bulkfree finds (nameless.sh)
	[ $s != 1 ] || ! grep -q ' 0 without an inode, [1-9][0-9]* inode(s) no entry names, 0 more .* reaches, 0 named' "$W/dang" ||
	    grep '^  ' "$W/dang" | grep -qv '^  orphan    inum 0x[0-9a-f]*, 0 entries under it, nlinks 0$' || { echo "  read  round $r: a removed file's inode is left"; s=0; }
	[ $s = 0 ] || bad "round $r: h2-dangling.py exit $s"
	if [ "${H2_CUT_FAULT:-0}" = 1 ]; then
		"$SHOW" -v show "$IMG" > "$W/dump" 2>/dev/null
		python3 - "$W/dump" <<'PY' || { echo "COULD-NOT-RUN: no entry to double"; exit 2; }
import re, sys
L = open(sys.argv[1], errors="replace").read().split("\n")
at = [i for i, l in enumerate(L) if re.match(r"^\s*dirent\.\d+ ", l) and any("filename \"r" in x and "-w" in x for x in L[i:i+8])]
if not at: sys.exit(1)
i = at[0]; j = i + 1
while not re.match(r"^\s*\} \(dirent", L[j]): j += 1
j += 1
open(sys.argv[1], "w").write("\n".join(L[:j] + L[i:j] + L[j:]))
PY
		python3 script/h2-dangling.py --dump "$W/dump" ROOT > "$W/dang2" 2>&1; s=$?
		tail -n 3 "$W/dang2" | sed 's/^/  doubled: /'; [ $s = 1 ] || bad "round $r: the doubled entry was not found (exit $s)"
	fi
	up; scp -q "$W/read.sh" "$W/acked" "$GUEST_SSH:/tmp/"
	timeout 300 $SSH "$GUEST_SSH" "sh /tmp/read.sh $r" > "$W/read" 2>&1
	sed 's/^/  guest /' "$W/read" | grep -v ' 0$\|ring whole'
	for x in "mount 0" "checked $a" "write 0" "umount 0" "reports 0"; do grep -qx "$x" "$W/read" || bad "round $r: no line '$x'"; done
	grep -q 'ring whole' "$W/read" || { echo "rename-cut: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
	! grep -q '^BAD' "$W/read" || bad "round $r: $(grep -c '^BAD' "$W/read") acknowledged rename(s) not as acknowledged"
	virsh shutdown $GUEST >/dev/null 2>&1; i=0
	while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 1; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || cut_power
	"$FSCK" "$IMG" >/dev/null 2>&1 || bad "round $r: fsck_hammer2 after the mount"
	r=$((r + 1))
done
echo "rename-cut: $ROUNDS round(s), $acked acknowledged rename(s), $nf failed"
[ $nf = 0 ] || exit 1
[ $cnr = 0 ] || { echo "rename-cut: COULD-NOT-RUN: $cnr round(s) acknowledged nothing" >&2; exit 2; }

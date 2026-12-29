#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a sync leaves out the blocks nothing names, and only those.
#
# A file renamed and then removed between two syncs leaves the inode's new
# block dirty with no table naming it, and the sync drops the write.  Buffers
# are 4 KiB and hold four inodes, so one is dropped only when all four are
# gone, and a place taken again after a bulkfree is written again.
#
#   writes   4,000 small files are renamed and half of them removed, whole
#            buffers at a time: the sync writes at least 1,500 KiB less than
#            the one after the same renames with nothing removed.
#   rounds   eight rounds rename 4,000 files and keep one in four of the first
#            half, so each buffer there holds one live inode and three gone
#            ones.  Two bulkfrees between rounds let the places be taken again
#            while the device's buffers stay in memory.  After an unmount every
#            file kept must read back and nothing else may be there.
#   racing   4,000 times four files are made and three of them removed while
#            another process syncs without a pause.  A place given up after a
#            sync wrote the live inode beside it must not take that write
#            along: in the rounds the sync writes the live one afterward, and
#            a buffer dropped too early does no harm.
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's kernel.
# Needs the fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=$FIX/unnamed.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
trap 'rm -f "$T"' EXIT
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1; virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
up() {	# a booted guest with the volume attached and the module copied
	virsh start $GUEST >/dev/null 2>&1 || { sleep 5; virsh start $GUEST >/dev/null 2>&1; }
	i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
	kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
	[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2unnamed >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
	scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
}
rm -f "$IMG"; truncate -s "${H2_SIZE:-2G}" "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
echo "unnamed: module $(sha256sum "$KO" | cut -c1-16)"
up
timeout 3000 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2unnamed ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2unnamed); mkdir -p /mnt/h2u; m=/mnt/h2u
mount -t hammer2 $d@ROOT $m || { echo "mount failed"; exit 9; }
kib() { awk '{print int($7 / 2)}' /sys/block/${d#/dev/}/stat; }
fill() {	# round: its files made, on the media, and renamed
	mkdir $m/a$1 $m/b$1; cd $m/a$1; for i in $(seq 4000); do echo $1.$i > f$i; done
	cd $m; sync -f $m; k0=$(kib); seq -f "a$1/f%g" 4000 | xargs mv -t b$1
}
fill x; sync -f $m; echo "nothing removed $(($(kib) - k0)) KiB"
fill y; seq -f "by/f%g" 2001 4000 | xargs rm; sync -f $m; echo "half removed $(($(kib) - k0)) KiB"
b=0
for r in 1 2 3 4 5 6 7 8; do
	fill $r; seq 4000 | awk -v r=$r '$1 > 2000 || $1 % 4 {print "b" r "/f" $1}' | xargs rm; sync -f $m
	hammer2 bulkfree $m > /dev/null 2>&1 || b=1; sync -f $m; hammer2 bulkfree $m > /dev/null 2>&1 || b=1; sync -f $m
done
echo "every bulkfree status $b"
mkdir $m/c $m/d; (while [ -d $m/d ]; do sync -f $m; done) 2> /dev/null & bg=$!
n=0; for i in $(seq 4000); do
	for j in 1 2 3 4; do echo c.$i.$j > $m/c/$i.$j; done; rm $m/c/$i.1 $m/c/$i.2 $m/c/$i.3 && n=$((n + 1))
done
rmdir $m/d; wait $bg
cd /; umount $m && echo 3 > /proc/sys/vm/drop_caches && mount -t hammer2 $d@ROOT $m || echo "remount failed"
good=0; for r in 1 2 3 4 5 6 7 8; do for i in $(seq 4 4 2000); do
	v=; read -r v < $m/b$r/f$i && [ "$v" = $r.$i ] && good=$((good + 1)); done; done 2> /dev/null
echo "kept files whole $good, names $(find $m/b[1-8] -type f | wc -l)"
good=0; for i in $(seq 4000); do v=; read -r v < $m/c/$i.4 && [ "$v" = c.$i.4 ] && good=$((good + 1)); done 2> /dev/null
echo "of $n made under syncs $good whole, names $(find $m/c -type f | wc -l)"
umount $m; echo "umount $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep -E "cut here|WARNING:|BUG:|check code|CHECK" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && { echo "unnamed: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
"$FSCK" "$IMG" >/dev/null 2>&1; echo "  host fsck $?" | tee -a "$T"
n() { sed -n "s/^  guest $1 removed \([0-9]*\) KiB$/\1/p" "$T"; }
all=$(n nothing) half=$(n half)
nc=$((nc + 1)); [ -n "$all" ] && [ -n "$half" ] && [ $((half + 1500)) -le "$all" ] && echo "  ok    the sync left out the inodes of removed files" ||
	{ echo "  FAIL  the sync wrote ${half:-?} KiB with half the files gone and ${all:-?} with none"; nf=$((nf + 1)); }
want "no bulkfree failed" 'guest every bulkfree status 0$'
want "every kept file is whole and no removed one is there" 'guest kept files whole 4000, names 4000$'
want "a file made beside removed ones under syncs is whole" 'guest of 4000 made under syncs 4000 whole, names 4000$'
want "fsck_hammer2 passes" 'host fsck 0$'
want "umount returned 0" 'guest umount 0$'
want "rmmod returned 0" 'guest rmmod 0$'
echo "unnamed: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "unnamed: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
want "lockdep is still on" 'guest debug_locks (1|none)$'
[ $nf = 0 ] || exit 1
exit 0

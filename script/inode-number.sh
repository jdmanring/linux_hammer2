#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a new file is ever given the number of a file that is there.
#
# A PFS's next inode number is kept in its root and counted in memory. The
# counter was read at the PFS's own mount, while a flush of the root writes it
# back whatever mounted the device. The two devices of a cluster are mounted
# by ROOT ahead of the cluster itself, a pass runs there, and it wrote 0. The
# cluster's first create then took the lowest number, which a file had: with
# that file in memory the create was refused EEXIST and removed the file.
#
#   seeded  a cluster of one MASTER and one SLAVE with 60 files, unmounted
#           with a pass owed, its devices mounted by ROOT and left for 20 s.
#           The number on both devices must stay above the files'.
#   low     the same with inum_seed at 0, which leaves the counter to the
#           cluster's mount as before, so the number on the media is 0. A
#           volume an earlier version left so must be written safely.
#   lowcold the same with the old files not read ahead of the creates.
#
# The copy's device is mounted first, and the root's mode is changed on the
# master alone just before the unmount (sync_slave_nofront), as with the
# copy's device away: the settings of the element that
# joined first were written over the master's.
#
# Each arm then reads the old files (but lowcold), creates 60 more, and looks
# for both sets by content, before and after another mount.
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's kernel.
# One without inum_seed, an earlier version's, runs the first arm alone and
# must fail it. Needs the fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IM=$FIX/inode-number-m.img IS=$FIX/inode-number-s.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
trap 'rm -f "$T"' EXIT
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1; virsh detach-disk $GUEST vdc >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
for i in "$IM" "$IS"; do
	rm -f "$i"; truncate -s 2G "$i" && "$NEWFS" -L ROOT "$i" >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: newfs"; exit 2; }
done
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IM" vdb --targetbus virtio --serial h2inumm >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IS" vdc --targetbus virtio --serial h2inums >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "inode-number: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 900 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
P=/sys/module/hammer2/parameters
mkdir -p /mnt/h2m /mnt/h2s /mnt/h2c; ready=0
for i in 1 2 3 4 5 6 7 8 9 10; do
	[ -b /dev/disk/by-id/virtio-h2inumm ] && [ -b /dev/disk/by-id/virtio-h2inums ] && ready=1 && break; sleep 1
done
[ $ready = 1 ] || { echo "no disks"; exit 9; }
dm=$(readlink -f /dev/disk/by-id/virtio-h2inumm) ds=$(readlink -f /dev/disk/by-id/virtio-h2inums)
next() {	# the next number a device's CL root names
	v=$(hammer2 -v show $1 2> /dev/null | awk '/filename *"CL"/{f = 1} f && $1 == "pfs_inum"{print $2; exit}'); echo $((${v:-0})); }
wrong() { (cd /mnt/h2c && sha256sum -c /tmp/h2sums 2> /dev/null | grep -vc ': OK$'); }	# a file that is gone reads FAILED
mount -t hammer2 $dm@ROOT /mnt/h2m && hammer2 -s /mnt/h2m pfs-create CL > /dev/null 2>&1 &&
    id=$(hammer2 -s /mnt/h2m pfs-clid CL 2>/dev/null) && mount -t hammer2 $dm@CL /mnt/h2c &&
    mount -t hammer2 $ds@ROOT /mnt/h2s && hammer2 -s /mnt/h2s pfs-create -t SLAVE -u "$id" CL > /dev/null 2>&1 || { echo "mount failed"; exit 9; }
for k in $(seq 60); do echo "old $k" > /mnt/h2c/old$k; done; sync; sleep 20
(cd /mnt/h2c && sha256sum old*) > /tmp/h2sums; arms=seeded; [ -w $P/inum_seed ] && arms="seeded low lowcold"
mode=700
for a in $arms; do
	[ $a = seeded ] || echo 0 > $P/inum_seed
	[ -w $P/sync_slave_nofront ] && echo 1 > $P/sync_freeze && echo 1 > $P/sync_slave_nofront
	mode=$((mode + 1)); chmod $mode /mnt/h2c; echo $a > /mnt/h2c/late-$a; sync	# what the pass at the next mount copies
	top=$(stat -c %i /mnt/h2c/* | sort -n | tail -n 1)
	umount /mnt/h2c; umount /mnt/h2s; umount /mnt/h2m; echo 3 > /proc/sys/vm/drop_caches
	[ -w $P/sync_slave_nofront ] && echo 0 > $P/sync_slave_nofront && echo 0 > $P/sync_freeze
	mount -t hammer2 $ds@ROOT /mnt/h2s && mount -t hammer2 $dm@ROOT /mnt/h2m || { echo "remount failed"; exit 9; }
	sleep 20; sync; m=$(next $dm) s=$(next $ds)
	echo "$a number after the wait: master $([ $m -gt $top ] && echo above || echo $m) copy $([ $s -gt $top ] && echo above || echo $s)"
	mount -t hammer2 $dm@CL /mnt/h2c || { echo "remount failed"; exit 9; }
	[ $a = lowcold ] || cat /mnt/h2c/old* > /dev/null
	bad=0; for k in $(seq 60); do echo "$a $k" > /mnt/h2c/$a$k || bad=$((bad + 1)); done 2> /dev/null
	(cd /mnt/h2c && sha256sum $a[0-9]*) >> /tmp/h2sums 2> /dev/null; sync	# an error it met is told to the next fsync(2) and syncfs(2)
	r=0; sync /mnt/h2c/old1 || r=1; sync -f /mnt/h2c || r=$((r + 2))
	echo "$a creates failed $bad of 60, sync $r, numbers twice $(stat -c %i /mnt/h2c/* | sort | uniq -d | wc -l), files wrong $(wrong)"
	umount /mnt/h2c; echo 3 > /proc/sys/vm/drop_caches; mount -t hammer2 $dm@CL /mnt/h2c || { echo "remount failed"; exit 9; }
	echo "$a after a remount files wrong $(wrong) of $(wc -l < /tmp/h2sums), root mode $([ $(stat -c %a /mnt/h2c) = $mode ] && echo kept || echo $(stat -c %a /mnt/h2c) for $mode)"
done
umount /mnt/h2c; umount /mnt/h2s; umount /mnt/h2m; echo "umount $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep -E "cut here|WARNING:|BUG:" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|no disks|mount failed)$' "$T") && {
	echo "inode-number: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
n=60
for a in seeded low lowcold; do n=$((n + 60))
	if [ $a = seeded ]; then want "seeded: both devices name a number above the files'" 'guest seeded number after the wait: master above copy above$'
	else want "$a: the master names a number below them" "guest $a number after the wait: master 0 "; fi
	want "$a: 60 files are created and nothing there changes" "guest $a creates failed 0 of 60, sync 0, numbers twice 0, files wrong 0\$"
	want "$a: all are whole after a remount, and the root has its mode" "guest $a after a remount files wrong 0 of $n, root mode kept\$"
done
python3 "$(dirname "$0")/h2-dangling.py" "$IM" CL 2>&1 | sed 's/^/  host /' | tee -a "$T"
want "the master holds no entry without an inode and no inode without a name" 'host .* 0 without an inode, 0 inode\(s\) no entry names'
want "rmmod returned 0" 'guest rmmod 0$'
echo "inode-number: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "inode-number: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
[ $nf = 0 ] || exit 1
exit 0

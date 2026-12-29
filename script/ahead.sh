#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether the segments the allocator takes ahead ever cost more than space.
#
# When a type of block is first allocated from a 4 MiB segment, the whole
# segment is marked allocated in the freemap and its blocks are handed out of
# memory.  A block handed out must be one nobody else is given, across a
# bulkfree, an unmount and a power cut, and what is left over must come back.
#
#   cut      files saved one by one, then the guest's power cut with segments
#            taken: every file whole at the next mount.
#   returns  a bulkfree frees what the cut left of the segments, more than the
#            tree's own old blocks account for.  A second set of files is
#            written after two bulkfrees, the volume is unmounted and mounted,
#            and the next bulkfree finds less than 200 blocks to stage: the
#            unmount gave the segments back.  Six rounds of a 6 MiB file
#            written and removed and two bulkfrees must leave the free count
#            where the first round did.  Then 900 MiB of data and 3,000
#            small files are written, and every set must read as written.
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
IMG=$FIX/ahead.img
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
powercut() {
	virsh destroy $GUEST >/dev/null 2>&1; virsh detach-disk $GUEST vdb --config >/dev/null 2>&1; sleep 2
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
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2ahead >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
	scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
}
rm -f "$IMG"; truncate -s "${H2_SIZE:-2G}" "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
echo "ahead: module $(sha256sum "$KO" | cut -c1-16)"
up
timeout 600 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2ahead ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2ahead); mkdir -p /mnt/h2a
mount -t hammer2 $d@ROOT /mnt/h2a || { echo "mount failed"; exit 9; }
mkdir /mnt/h2a/a; cd /mnt/h2a/a
for k in $(seq 200); do head -c $((k * 617)) /dev/urandom | dd of=f$k bs=1M conv=fsync 2> /dev/null; done
sha256sum f* > ../SUMS.a; sync; sync
echo "saved $(ls | wc -l) files"
REMOTE
powercut
up
timeout 1800 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2ahead ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2ahead); mkdir -p /mnt/h2a; m=/mnt/h2a
mount -t hammer2 $d@ROOT $m || { echo "mount failed"; exit 9; }
sum() { (cd $m/$1 && sha256sum -c ../SUMS.$1 2>&1 | grep -c ": OK$"); }
staged() { dmesg | sed -n "s/.*transition->staged *//p" | tail -n 1; }
echo "after the cut $(sum a) of 200 whole"
b=0; hammer2 bulkfree $m > /dev/null 2>&1 || b=1; sync; echo "the cut left $(staged) blocks to stage"
hammer2 bulkfree $m > /dev/null 2>&1 || b=1; sync
mkdir $m/b; for k in $(seq 40); do head -c $((k * 617)) /dev/urandom > $m/b/f$k; done; (cd $m/b; sha256sum f* > ../SUMS.b); sync
umount $m && mount -t hammer2 $d@ROOT $m || echo "remount failed"
hammer2 bulkfree $m > /dev/null 2>&1 || b=1; sync; echo "the unmount left $(staged) blocks to stage"
avail() { stat -f -c %f $m; }
for r in 0 1 2 3 4 5; do
	dd if=/dev/urandom of=$m/round bs=1M count=6 2> /dev/null; sync; rm $m/round; sync
	hammer2 bulkfree $m > /dev/null 2>&1 || b=1; sync; hammer2 bulkfree $m > /dev/null 2>&1 || b=1; sync
	[ $r = 0 ] && f0=$(avail)
done
echo "five rounds moved the free count by $(($(avail) - f0)) blocks"
echo "every bulkfree status $b"
mkdir $m/c; dd if=/dev/urandom of=$m/big bs=1M count=900 2> /dev/null
for k in $(seq 3000); do head -c $((k + 600)) /dev/urandom > $m/c/f$k; done; (cd $m/c; sha256sum f* > ../SUMS.c)
sync; umount $m && mount -t hammer2 $d@ROOT $m || echo "remount failed"
echo "at the end $(sum a) $(sum b) $(sum c) whole"
umount $m; echo "umount $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep -E "cut here|WARNING:|BUG:|giving back" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && { echo "ahead: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
grep -q 'guest saved 200 files$' "$T" || { echo "ahead: COULD-NOT-READ: the first set was not written" >&2; exit 2; }
"$FSCK" "$IMG" >/dev/null 2>&1; echo "  host fsck $?" | tee -a "$T"
n() { sed -n "s/^  guest the $1 left \([0-9]*\) blocks.*/\1/p" "$T"; }
left=$(n cut) um=$(n unmount)
want "every file saved before the cut is whole" 'guest after the cut 200 of 200 whole$'
nc=$((nc + 1)); [ "${um:-9999}" -lt 200 ] && echo "  ok    the unmount gave the segments back" || { echo "  FAIL  the unmount left ${um:-no} blocks allocated that no block uses"; nf=$((nf + 1)); }
want "rounds of a file and two bulkfrees leave the free count within 2 MiB" 'guest five rounds moved the free count by -?([0-9]|[12][0-9]|3[0-2]) blocks$'
want "no bulkfree failed" 'guest every bulkfree status 0$'
want "every set reads as written at the end" 'guest at the end 200 40 3000 whole$'
want "fsck_hammer2 passes" 'host fsck 0$'
want "umount returned 0" 'guest umount 0$'
want "rmmod returned 0" 'guest rmmod 0$'
echo "ahead: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "ahead: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
want "lockdep is still on" 'guest debug_locks (1|none)$'
[ $nf = 0 ] || exit 1
[ "${left:-0}" -ge 256 ] || { echo "ahead: COULD-NOT-READ: the cut left ${left:-no} blocks, so no segment was taken when it came" >&2; exit 2; }
exit 0

#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What a power cut leaves of files removed while they were open, and whether a
# bulkfree gives it back.
#
# A removed file keeps its inode until its last descriptor closes, and a sync
# before that writes it with a link count of 0. Cut there, the volume holds an
# inode no entry names, and its blocks are in use to every bulkfree: ext4 and
# xfs list such inodes on the media and free them at the next mount, and this
# format has no list. The bulkfree scan reads every inode, so it finds them.
#
#   cut     20 files of 1 MiB and one directory in ROOT, 5 files in a second
#           PFS of the volume, removed while open; sync; the guest's power cut.
#           The media must hold them nameless, or the run says nothing.
#   passes  both PFSs mounted, 3 more files removed while open and synced, and
#           three bulkfrees asked of ROOT. Every nameless inode of both PFSs
#           must be gone and their space free, and the 3 open files must read
#           as written, also after the freed space is written over.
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
IMG=$FIX/nameless.img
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
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2nameless >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
	scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
}
names() {	# label: the nameless inodes of each PFS on the media
	for p in ROOT TWO; do
		python3 "$(dirname "$0")/h2-dangling.py" "$IMG" $p 2>&1 | sed "s/^/  host $1 $p /" | tee -a "$T"
	done
}
rm -f "$IMG"; truncate -s 2G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
echo "nameless: module $(sha256sum "$KO" | cut -c1-16)"
up
timeout 300 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2nameless ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2nameless); mkdir -p /mnt/h2a /mnt/h2b
mount -t hammer2 $d@ROOT /mnt/h2a && hammer2 -s /mnt/h2a pfs-create TWO > /dev/null 2>&1 &&
    mount -t hammer2 $d@TWO /mnt/h2b || { echo "mount failed"; exit 9; }
for k in $(seq 20); do head -c 1048576 /dev/urandom > /mnt/h2a/gone$k; echo "keep $k" > /mnt/h2a/keep$k; done
for k in $(seq 5); do head -c 1048576 /dev/urandom > /mnt/h2b/gone$k; echo "keep $k" > /mnt/h2b/keep$k; done
mkdir /mnt/h2a/gonedir; sync
for f in /mnt/h2a/gone* /mnt/h2b/gone*; do setsid sleep 600 < $f > /dev/null 2>&1 & done; sleep 1
rm /mnt/h2a/gone? /mnt/h2a/gone?? /mnt/h2b/gone*; rmdir /mnt/h2a/gonedir; sync; sync
echo "removed while open, names left $(ls /mnt/h2a /mnt/h2b | grep -c gone)"
REMOTE
powercut
names cut
up
timeout 900 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2nameless ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2nameless); mkdir -p /mnt/h2a /mnt/h2b
mount -t hammer2 $d@ROOT /mnt/h2a && mount -t hammer2 $d@TWO /mnt/h2b || { echo "mount failed"; exit 9; }
used() { sync; df --output=used -k /mnt/h2a | tail -n 1 | tr -d ' '; }
for k in 1 2 3; do head -c 1048576 /dev/urandom > /mnt/h2a/open$k; done; sync
pids=; for k in 1 2 3; do setsid sleep 600 < /mnt/h2a/open$k > /dev/null 2>&1 & pids="$pids $!"; done; sleep 1
sums() { for p in $pids; do sha256sum < /proc/$p/fd/0; done | sha256sum | cut -c1-16; }
was=$(sums); rm /mnt/h2a/open*; sync; u0=$(used)
r=0; for k in 1 2 3; do hammer2 bulkfree /mnt/h2a > /dev/null 2>&1 || r=1; sync; done; u1=$(used)
echo "three bulkfrees status $r, freed $([ $((u0 - u1)) -ge 25600 ] && echo all || echo $((u0 - u1)) KiB) of 25600 KiB"
dd if=/dev/urandom of=/mnt/h2a/over bs=1M count=200 2> /dev/null; sync; echo 3 > /proc/sys/vm/drop_caches
echo "open files $([ "$(sums)" = "$was" ] && echo whole || echo CHANGED)"
kill $pids; sleep 1; echo "kept files $(cat /mnt/h2a/keep* | wc -l) and $(cat /mnt/h2b/keep* | wc -l)"
umount /mnt/h2b; umount /mnt/h2a; echo "umount $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep "bulkfree removed" | sed "s/^/klog /"
dmesg | grep -E "cut here|WARNING:|BUG:" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && { echo "nameless: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
grep -Eq 'host cut ROOT .* 21 inode\(s\) no entry names' "$T" && grep -Eq 'host cut TWO .* 5 inode\(s\) no entry names' "$T" || {
	echo "nameless: COULD-NOT-READ: the cut left other than 21 and 5 nameless inodes" >&2; exit 2; }
names passes
"$FSCK" "$IMG" >/dev/null 2>&1; echo "  host fsck $?" | tee -a "$T"
want "the scan removes the 26 of both PFSs" 'klog .*bulkfree removed 26 files'
want "ROOT holds no inode without a name" 'host passes ROOT .* 0 without an inode, 0 inode\(s\) no entry names'
want "nor does the PFS the bulkfree was not asked of" 'host passes TWO .* 0 without an inode, 0 inode\(s\) no entry names'
want "their space is free after three passes" 'guest three bulkfrees status 0, freed all of'
want "the files still open read as written" 'guest open files whole$'
want "the files with names are there" 'guest kept files 20 and 5$'
want "fsck_hammer2 passes" 'host fsck 0$'
want "umount returned 0" 'guest umount 0$'
want "rmmod returned 0" 'guest rmmod 0$'
echo "nameless: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "nameless: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
want "lockdep is still on" 'guest debug_locks (1|none)$'
[ $nf = 0 ] || exit 1
exit 0

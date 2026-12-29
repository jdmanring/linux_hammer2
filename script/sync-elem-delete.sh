#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a pfs-delete of a cluster element whose synchronization thread is
# in a pass leaves that pass's source snapshot behind.
#
# hammer2_pfs_delete_byname() holds hammer2_mntlk across the element's
# removal, and hammer2_pfsdealloc() stops the element's thread there. The
# pass the stop ends reaches its own delete of its source snapshot, whose
# try of the lock the ioctl's hold refuses, and records the refusal for
# the next pass or the unmount's cleanup (thr->snap_left). The element is
# gone, so neither comes: the thread exits with the record and the
# snapshot stays on the master's device, listed and in memory, until that
# device's teardown. The fix freezes the thread and runs the cleanup that
# hammer2_pfsfree_scan() runs, under the ioctl's lock, before the stop.
#
# Two volumes on one guest, found by serial and named vdb and vdc
# below by their roles: a MASTER CL on vdb with NFILES files written,
# CL unmounted so its PFS has no mount, then a SLAVE CL on vdc, whose
# creation starts the thread; its first pass copies every file from a
# snapshot of the master. Once that snapshot is listed the slave element
# is deleted by name from vdc's ROOT mount.
#
#   premise  the delete met the pass between its snapshot and its end: the
#            pass printed its interrupted line and its own delete refused
#            (error 11), and no verdict came before the delete. A run
#            whose pass ended first is COULD-NOT-RUN, not a pass.
#   subject  after the delete returns, no CL.h2sync-src is listed on vdb,
#            and the thread's left snapshot was deleted under the ioctl's
#            lock (its cleanup's line, error 0). The module before the fix
#            lists it and prints no cleanup line.
#
# Every run also reads, after the last unmount and the unload: no h2
# thread left, rmmod 0, and no WARNING, BUG, KASAN, Oops, lockdep, cut
# here or "left" line in the log, behind the ring marker. H2_KO names a
# module for the guest's kernel; no debug knob is needed. Needs the
# fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IA=$FIX/elem-delete-a.img IB=$FIX/elem-delete-b.img
NFILES=${H2_NFILES:-20000}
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
	virsh detach-disk $GUEST vdc >/dev/null 2>&1; virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; destroyed=1; }
}
destroyed=0
for img in "$IA" "$IB"; do
	rm -f "$img"; truncate -s 2G "$img" && "$NEWFS" -L ROOT "$img" >/dev/null 2>&1 ||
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
# Each disk carries its image's name as its serial, and the guest finds
# each volume by it: a guest slow to probe (the KASAN build) can name the
# second hot-added disk vdb.
virsh attach-disk $GUEST "$IA" vdb --targetbus virtio --serial h2elemdela >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IB" vdc --targetbus virtio --serial h2elemdelb >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "sync-elem-delete: module $(sha256sum "$KO" | cut -c1-16) on $kr, $NFILES files"
timeout 900 $SSH "$GUEST_SSH" "NFILES=$NFILES sh" <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
byserial() { for b in /sys/block/vd*; do [ "$(cat $b/serial 2>/dev/null)" = "$1" ] && echo /dev/${b##*/}; done; }
A=$(byserial h2elemdela) B=$(byserial h2elemdelb)
[ -b "$A" ] && [ -b "$B" ] && [ "$A" != "$B" ] || { echo "disk by serial not found: master '$A', slave '$B'"; exit 9; }
echo "disks master $A slave $B"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko debug=0x8000 || { echo "insmod failed"; exit 9; }
klog() { dmesg | grep -c "$1"; }
mkdir -p /mnt/h2m /mnt/h2c /mnt/h2s
mount -t hammer2 $A@ROOT /mnt/h2m || { echo "mount vdb ROOT failed"; exit 9; }
hammer2 -s /mnt/h2m pfs-create CL >/dev/null 2>&1 || { echo "master pfs-create failed"; exit 9; }
clid=$(hammer2 -s /mnt/h2m pfs-list | awk '$3=="CL"{print $2}')
mount -t hammer2 $A@CL /mnt/h2c || { echo "mount vdb CL failed"; exit 9; }
mkdir /mnt/h2c/d
i=0; while [ $i -lt $NFILES ]; do head -c 4096 /dev/urandom > /mnt/h2c/d/f$i; i=$((i + 1)); done
sync
umount /mnt/h2c || { echo "umount vdb CL failed"; exit 9; }
mount -t hammer2 $B@ROOT /mnt/h2s || { echo "mount vdc ROOT failed"; exit 9; }
hammer2 -s /mnt/h2s -t SLAVE -u "$clid" pfs-create CL >/dev/null 2>&1 || { echo "slave pfs-create failed"; exit 9; }
verdicts() { dmesg | grep -cE 'syncsnap: (verified|unverified|newer) clindex'; }
i=0; until [ "$(hammer2 -s /mnt/h2m pfs-list 2>/dev/null | grep -c h2sync-src)" -ge 1 ] || [ $i -ge 600 ]; do sleep 0.1; i=$((i + 1)); done
[ "$(hammer2 -s /mnt/h2m pfs-list 2>/dev/null | grep -c h2sync-src)" -ge 1 ] || { echo "no source snapshot within 60 s"; exit 9; }
v0=$(verdicts)
hammer2 -s /mnt/h2s pfs-delete CL > /tmp/elemdel.out 2>&1; echo "delete rc $?"
echo "in-pass $([ "$(verdicts)" = "$v0" ]; echo $?)"
echo "interrupted $(klog 'syncsnap: interrupted clindex')"
echo "pass-refused $(klog 'syncsnap: delete CL.h2sync-src error 11')"
echo "src-listed-after $(hammer2 -s /mnt/h2m pfs-list 2>/dev/null | grep -c h2sync-src)"
echo "cleanup-deleted $(klog 'syncsnap: unmount deleted CL.h2sync-src error 0')"
echo "threads-after-delete $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
umount /mnt/h2s; echo "umount vdc ROOT $?"
umount /mnt/h2m; echo "umount vdb ROOT $?"
# A process list that cannot be read prints "unread", not a 0 that passes.
echo "h2 threads after the last unmount $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2' /tmp/h2ps; true; } || echo unread)"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") left $(dmesg | grep -cE '[0-9]+ (modified )?(chain|inode|dio) left')"
REMOTE
down
v=$(grep -E 'guest (insmod failed|disk by serial not found|mount vd. (ROOT|CL) failed|umount vdb CL failed|(master|slave) pfs-create failed|no source snapshot within)' "$T") && {
	echo "sync-elem-delete: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
# The premise: without the delete meeting the pass in flight the run read
# nothing of the subject.
grep -Eq 'guest in-pass 0$' "$T" && grep -Eq 'guest interrupted [1-9]' "$T" && grep -Eq 'guest pass-refused [1-9]' "$T" || {
	echo "sync-elem-delete: COULD-NOT-RUN: the delete did not meet the pass between its snapshot and its end" >&2
	grep -E 'guest (in-pass|interrupted|pass-refused) ' "$T" >&2; exit 2; }
want "the delete returned 0" 'guest delete rc 0$'
want "the element's thread is gone after the delete" 'guest threads-after-delete 0$'
want "no source snapshot is listed on the master after the delete" 'guest src-listed-after 0$'
want "the left snapshot was deleted under the delete's lock" 'guest cleanup-deleted 1$'
want "both unmounts returned 0" 'guest umount vdc ROOT 0$'
want "no hammer2 thread outlived the last unmount" 'guest h2 threads after the last unmount 0$'
want "rmmod returned 0" 'guest rmmod 0$'
nc=$((nc + 1))
[ $destroyed = 0 ] && echo "  ok    the guest shut down by itself" ||
    { echo "  FAIL  the guest shut down by itself"; nf=$((nf + 1)); }
echo "sync-elem-delete: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "sync-elem-delete: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep, cut-here or left line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0 left 0$'
[ $nf = 0 ] || exit 1
exit 0

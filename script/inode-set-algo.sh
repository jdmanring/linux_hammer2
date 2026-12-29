#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether the inode-set ioctl stores a check or compression algorithm the
# write path has no arm for. HAMMER2IOC_INODE_SET copies both bytes from the
# caller; the write path then switches on them, and an unknown check
# algorithm reaches hpanic() in hammer2_chain_setcheck(), which marks the
# module's devices in error so that every mount on the machine stops
# writing, while an unknown compression method prints "unknown compression
# method" and writes the block uncompressed. The module refuses either with
# EINVAL before storing it.
#
# One volume on the guest, ROOT mounted. Four files, each given its value
# through test/hammer2-ioctl-exercise.c -a and then 256 KiB written, in
# this order, the one that can put the module in error last:
#
#   comp-ok    zlib at level 9 (0x93): set 0, the file reads back equal
#   check-ok   SHA192 (4): set 0, the file reads back equal
#   comp-bad   method 9: set EINVAL (-22), no "unknown compression method"
#              line, the file reads back equal
#   check-bad  algorithm 9: set EINVAL, no "bad check type" line, and a
#              file written after it is written and synced (the module
#              not in error)
#
# Before them, one file of 128 MiB is written while its compression is set
# to LZ4 and to zlib in turn (-f): it reads back equal after a remount, so
# no block was compressed one way and named the other. H2_FLIP=1 runs that
# file alone, for the control: a module that reads the setting twice.
#
# The three files written before check-bad are compared with their hashes
# after an unmount and a mount. The control is a module without the
# refusal: both sets return 0, both lines print, and the write after
# check-bad fails. H2_KO names a module for the guest's kernel. Needs the
# fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IA=$FIX/inode-set-algo.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
X=$(mktemp) || exit 2
trap 'rm -f "$T" "$X"' EXIT
cc -static -O2 -I"$(dirname "$0")/../src/sys/fs/hammer2" -o "$X" \
    "$(dirname "$0")/../test/hammer2-ioctl-exercise.c" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: the exerciser did not build"; exit 2; }
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
rm -f "$IA"; truncate -s 1G "$IA" && "$NEWFS" -L ROOT "$IA" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IA" vdb --targetbus virtio >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$X" "$GUEST_SSH:/tmp/h2ioctl" ||
    { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "inode-set-algo: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 300 $SSH "$GUEST_SSH" H2_FLIP=${H2_FLIP:-0} sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
chmod 755 /tmp/h2ioctl; mkdir -p /mnt/h2a
mount -t hammer2 /dev/vdb@ROOT /mnt/h2a || { echo "mount failed"; exit 9; }
echo "flip $(/tmp/h2ioctl -f /mnt/h2a/flip) exit $?"
sha256sum /mnt/h2a/flip > /tmp/h2flip; sync -f /mnt/h2a
[ "$H2_FLIP" = 1 ] || for a in "comp-ok comp 0x93" "check-ok check 4" "comp-bad comp 9" "check-bad check 9"; do
	set -- $a
	: > /mnt/h2a/$1
	echo "$1 $(/tmp/h2ioctl -a /mnt/h2a/$1 $2 $3)"
	head -c 262144 /dev/urandom > /mnt/h2a/$1; echo "$1 write $?"
	sync /mnt/h2a/$1; echo "$1 sync $?"
	[ $1 = check-bad ] || sha256sum /mnt/h2a/$1 >> /tmp/h2sums
done
head -c 65536 /dev/urandom > /mnt/h2a/after; w=$?; sync -f /mnt/h2a; echo "after write $w syncfs $?"
umount /mnt/h2a; echo "umount $?"
mount -t hammer2 /dev/vdb@ROOT /mnt/h2a && sha256sum -c /tmp/h2flip >/dev/null 2>&1; echo "flip after remount $?"
umount /mnt/h2a
mount -t hammer2 /dev/vdb@ROOT /mnt/h2a && sha256sum -c /tmp/h2sums >/dev/null 2>&1; echo "sums after remount $?"
umount /mnt/h2a 2>/dev/null
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "lines: unknown-comp $(dmesg | grep -c 'unknown compression method') bad-check $(dmesg | grep -c 'bad check type')"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && {
	echo "inode-set-algo: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
want "a file is written while its compression is set 100 times or more" 'guest flip flip [0-9]{3,} 0 exit 0$'
want "that file reads back equal after a remount" 'guest flip after remount 0$'
if [ "${H2_FLIP:-0}" != 1 ]; then
want "zlib at level 9 is stored" 'guest comp-ok inode-set-comp 0$'
want "SHA192 is stored" 'guest check-ok inode-set-check 0$'
want "compression method 9 is refused with EINVAL" 'guest comp-bad inode-set-comp -22$'
want "check algorithm 9 is refused with EINVAL" 'guest check-bad inode-set-check -22$'
want "comp-ok is written and synced" 'guest comp-ok sync 0$'
want "check-ok is written and synced" 'guest check-ok sync 0$'
want "comp-bad is written and synced" 'guest comp-bad sync 0$'
want "a file is written and synced after check-bad" 'guest after write 0 syncfs 0$'
want "the files read back equal after a remount" 'guest sums after remount 0$'
fi
want "no unknown method and no bad check type is printed" 'guest lines: unknown-comp 0 bad-check 0$'
want "rmmod returned 0" 'guest rmmod 0$'
echo "inode-set-algo: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "inode-set-algo: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
[ $nf = 0 ] || exit 1
exit 0

#!/bin/sh
# The copyinfo[] ioctls driven past every edge of their fields, on a
# guest: HAMMER2IOC_REMOTE_SCAN, _ADD, _DEL and _REP through
# test/h2ioctl-remote.c, first on a read-write mount of a volume with no
# rows, then after a read-only remount. Each case's value is the errno the
# module answers, negated, or a count; this script holds what each must be.
#
# What the module decides beyond upstream's bodies, and what fails on a
# module without it (the control, 190d668e):
#
#   copyids 0 and 255 are reserved by the format (hammer2_disk.h, beside
#   copyinfo[]): ADD and DEL refuse an explicit one with EINVAL, and ADD's
#   pick stops at 254 with ENOSPC. The control stores a row at 0 and at
#   255 (0 and 0 where -22 and -22 are expected), so 1 row survives the
#   refusals and the fill ends at 255 rows; it deletes rows 0 and 255
#   (0, 0 where -22, -22).
#   DEL of an explicit empty row answers ENOENT, as the path search does;
#   the control rewrites the empty row and answers 0.
#   REP on a read-only device answers EROFS; the control marks the volume
#   data modified and answers 0.
#
# SCAN finding nextid under the volume data lock has no case: it fails
# only against an ADD or DEL racing the walk, and is read from code.
#
# Then the module is unloaded, and fsck_hammer2 reads the image on the
# host. H2_KO names a module for the guest's kernel. Needs the fleet; exits
# 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/linux_hammer2-data/fixtures}
IR=$FIX/ioctl-remote.img
NEWFS=${H2_NEWFS:-$HOME/Projects/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$HOME/Projects/hammer2-utils-upstream/target/release/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
X=$(mktemp) || exit 2
trap 'rm -f "$T" "$X"' EXIT
cc -static -O2 -I"$(dirname "$0")/../src/sys/fs/hammer2" -o "$X" \
    "$(dirname "$0")/../test/h2ioctl-remote.c" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: the exerciser did not build"; exit 2; }
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
is() {	# case name, value
	want "$1 answers $2" "^  guest case $1 $2\$"
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
rm -f "$IR"; truncate -s 1G "$IR" && "$NEWFS" -L ROOT "$IR" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no fsck_hammer2 at $FSCK"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IR" vdb --targetbus virtio >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$X" "$GUEST_SSH:/tmp/h2remote" ||
    { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "ioctl-remote: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 300 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
chmod 755 /tmp/h2remote; mkdir -p /mnt/h2r
mount -t hammer2 /dev/vdb@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote rw /mnt/h2r; echo "rw exit $?"
umount /mnt/h2r; echo "umount $?"
mount -t hammer2 -o ro /dev/vdb@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote ro /mnt/h2r; echo "ro exit $?"
umount /mnt/h2r; echo "umount ro $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") ubsan $(dmesg | grep -c "UBSAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") left $(dmesg | grep -c " left$")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && {
	echo "ioctl-remote: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
fo=$("$FSCK" "$IR" 2>&1); fs=$?
want "the exerciser ran on the read-write mount" '^  guest rw exit 0$'
want "the exerciser ran on the read-only mount" '^  guest ro exit 0$'
is scan-copyid-neg -22
is scan-copyid-256 -22
is scan-copyid-0 0
is scan-copyid-255 0
is rows-at-start 0
is add-copyid-256 -22
is add-copyid-0 -22
is add-copyid-255 -22
is add-type-unknown -22
is add-flags-unknown -22
is rows-after-refusals 0
is add-unterminated 0
is add-auto-copyid-in-range 0
is add-unterminated-reads-terminated 0
is del-unterminated-by-path 0
is rows-after-unterminated 0
is add-fill-rows 254
is add-fill-last -28
is add-fill-stops-at-254 0
is rows-after-fill 254
is del-copyid-256 -22
is del-copyid-0 -22
is del-copyid-255 -22
is del-path-unknown -2
is del-copyid-5 0
is del-empty-slot -2
is del-by-path 0
is rows-after-dels 252
is rep-copyid-neg -22
is rep-copyid-1 0
is forged-size -25
is unmapped-buffer -14
is ro-scan 0
is ro-rows 252
is ro-add -30
is ro-del -30
is ro-rep -30
want "the unmounts and rmmod returned 0" '^  guest rmmod 0$'
[ $fs = 0 ]; r=$?; nc=$((nc + 1))
[ $r = 0 ] && echo "  ok    fsck_hammer2 reads the image clean" ||
    { echo "  FAIL  fsck_hammer2 reads the image clean: exit $fs"; echo "$fo" | tail -5 | sed 's/^/        /'; nf=$((nf + 1)); }
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "ioctl-remote: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, UBSAN, oops, lockdep, cut-here or left line in the log" \
    '^  guest log: warn 0 bug 0 kasan 0 ubsan 0 oops 0 circular 0 cut 0 left 0$'
echo "ioctl-remote: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
exit 0

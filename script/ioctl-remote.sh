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
#   A row's lease bytes are the volume's (doc/LEASE_PROTOCOL_DESIGN.md,
#   section 12): ADD of a row whose cluster has no row here stores zero
#   whatever userland sends, and ADD over that row keeps the zero. A
#   module of b26a96ee's source stores userland's term and cut
#   (add-lease-bytes-ignored 1 where 0). The two refusals that keep a
#   granted term, DEL of a cluster's last row and ADD over it for another
#   cluster, answer EBUSY only while a term is nonzero, which nothing sets
#   before the grant is built, so neither has a case here.
#
# SCAN finding nextid under the volume data lock has no case: it fails
# only against an ADD or DEL racing the walk, and is read from code.
#
# Then a second volume, under a dm-flakey table, is put in error: row
# "pre" and PFS PREPFS are made and synced, the table is swapped to
# error_writes, and a file's fsync fails, which marks the device
# (hammer2_devvp_sync()). On the device in error, before any syncfs turns
# the mount read-only, every writing ioctl is issued once on a request it
# would take on a healthy device: REMOTE_ADD, _DEL and _REP, PFS_CREATE,
# PFS_DELETE of PREPFS, PFS_SNAPSHOT, INODE_SET, BULKFREE_SCAN and GROWFS.
# Each answers EIO, as every VFS writer does on a device in error. The
# control, a module of 8af43490's source, answers 0 to all nine, each a
# success for a change no volume header will carry, and its DEL leaves
# row "pre" deleted in memory (err-pre-row 1 where 0). The table is
# healed, the volume unmounted and mounted again in the same module load,
# and the media read: row "pre" and PREPFS present, ERRPFS and ERRSNAP
# absent. HAMMER2IOC_DESTROY is built only with HAMMER2_INVARIANTS and is
# not driven. A run whose fsync did not fail, or whose mount was already
# read-only, has not put the device in error and is COULD-NOT-RUN.
#
# Then the module is unloaded, and fsck_hammer2 reads both images on the
# host. H2_KO names a module for the guest's kernel; H2_DM_FLAKEY names a
# dm-flakey.ko for it, which no guest kernel here builds. Needs the fleet;
# exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}; FL=${H2_DM_FLAKEY:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
[ -n "$FL" ] && [ -f "$FL" ] || { echo "COULD-NOT-RUN: H2_DM_FLAKEY names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/linux_hammer2-data/fixtures}
IR=$FIX/ioctl-remote.img IE=$FIX/ioctl-remote-err.img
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
	virsh detach-disk $GUEST "$IE" >/dev/null 2>&1
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
rm -f "$IR" "$IE"; truncate -s 1G "$IR" "$IE" && "$NEWFS" -L ROOT "$IR" >/dev/null 2>&1 &&
    "$NEWFS" -L ROOT "$IE" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no fsck_hammer2 at $FSCK"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r)
for m in "$KO" "$FL"; do
	vm=$(modinfo -F vermagic "$m" | cut -d' ' -f1)
	[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: $m is for $vm, $GUEST runs $kr"; down; exit 2; }
done
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IR" vdb --targetbus virtio --serial h2iorem >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IE" vdc --targetbus virtio --serial h2ioerr >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$FL" "$GUEST_SSH:/tmp/dm-flakey.ko" &&
    scp -q "$X" "$GUEST_SSH:/tmp/h2remote" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "ioctl-remote: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 300 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
modprobe dm_mod; insmod /tmp/dm-flakey.ko; insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
chmod 755 /tmp/h2remote; mkdir -p /mnt/h2r
# By serial: the guest names hot-added disks in its own order, so the
# target names given to virsh are not the guest's /dev names.
i=0; until { [ -b /dev/disk/by-id/virtio-h2iorem ] && [ -b /dev/disk/by-id/virtio-h2ioerr ]; } || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
r=$(readlink -f /dev/disk/by-id/virtio-h2iorem)
[ -b "$r" ] || { echo "mount failed"; exit 9; }
mount -t hammer2 $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote rw /mnt/h2r; echo "rw exit $?"
umount /mnt/h2r; echo "umount $?"
mount -t hammer2 -o ro $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote ro /mnt/h2r; echo "ro exit $?"
umount /mnt/h2r; echo "umount ro $?"
i=0; until [ -b /dev/disk/by-id/virtio-h2ioerr ] || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2ioerr); sz=$(blockdev --getsz $d)
ok="0 $sz flakey $d 0 180 0"; bad="0 $sz flakey $d 0 0 180 1 error_writes"
dmsetup create h2ie --table "$ok" || { echo "dmsetup failed"; exit 9; }
swap() { dmsetup suspend --nolockfs h2ie && dmsetup load h2ie --table "$1" && dmsetup resume h2ie; echo "swap $2 $?"; }
mkdir -p /mnt/h2e; mount -t hammer2 /dev/mapper/h2ie@ROOT /mnt/h2e || { echo "mount failed"; exit 9; }
/tmp/h2remote errsetup /mnt/h2e; echo "errsetup exit $?"
echo x > /mnt/h2e/f; sync -f /mnt/h2e; echo "pre-sync $?"
swap "$bad" bad
dd if=/dev/urandom of=/mnt/h2e/g bs=64k count=4 conv=fsync 2>/dev/null; echo "fsync-on-bad $?"
echo "write-failed-lines $(dmesg | grep -c 'a write failed')"
awk '$2 == "/mnt/h2e" {print "mount-opts " $4}' /proc/mounts
/tmp/h2remote err /mnt/h2e /mnt/h2e/f; echo "err exit $?"
swap "$ok" heal
umount /mnt/h2e; echo "umount err $?"
mount -t hammer2 /dev/mapper/h2ie@ROOT /mnt/h2e || { echo "mount failed"; exit 9; }
/tmp/h2remote errafter /mnt/h2e; echo "errafter exit $?"
umount /mnt/h2e; echo "umount after $?"
dmsetup remove h2ie; echo "dmsetup remove $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") ubsan $(dmesg | grep -c "UBSAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") left $(dmesg | grep -c " left$")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed|dmsetup failed)$' "$T") && {
	echo "ioctl-remote: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
v=$(grep -E '^  guest (fsync-on-bad 0|write-failed-lines 0|mount-opts ro)' "$T") ||
    grep -Eq '^  guest mount-opts rw' "$T" || v="no mount-opts line"
[ -n "$v" ] && { echo "ioctl-remote: COULD-NOT-RUN: the device was not put in error (${v#  guest })" >&2; exit 2; }
fo=$("$FSCK" "$IR" 2>&1); fs=$?
eo=$("$FSCK" "$IE" 2>&1); es=$?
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
is add-lease-bytes-ignored 0
is del-lease-row 0
is rows-after-lease 0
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
want "the device-in-error volume was set up" '^  guest errsetup exit 0$'
is setup-add-pre 0
is setup-pre-row 0
is setup-pfs-create 0
want "the setup was synced before the device failed" '^  guest pre-sync 0$'
want "the exerciser ran on the device in error" '^  guest err exit 0$'
is err-add -5
is err-del -5
is err-rep -5
is err-pre-row 0
is err-rows 1
is err-pfs-create -5
is err-pfs-delete -5
is err-snapshot -5
is err-inode-get 0
is err-inode-set -5
is err-bulkfree -5
is err-growfs -5
is err-growfs-modified 0
want "the exerciser ran after the remount" '^  guest errafter exit 0$'
is after-pre-row 0
is after-rows 1
is after-lookup-PREPFS 0
is after-lookup-ERRPFS -2
is after-lookup-ERRSNAP -2
want "rmmod returned 0" '^  guest rmmod 0$'
[ $fs = 0 ]; r=$?; nc=$((nc + 1))
[ $r = 0 ] && echo "  ok    fsck_hammer2 reads the image clean" ||
    { echo "  FAIL  fsck_hammer2 reads the image clean: exit $fs"; echo "$fo" | tail -5 | sed 's/^/        /'; nf=$((nf + 1)); }
[ $es = 0 ]; r=$?; nc=$((nc + 1))
[ $r = 0 ] && echo "  ok    fsck_hammer2 reads the device-in-error image clean" ||
    { echo "  FAIL  fsck_hammer2 reads the device-in-error image clean: exit $es"; echo "$eo" | tail -5 | sed 's/^/        /'; nf=$((nf + 1)); }
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "ioctl-remote: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, UBSAN, oops, lockdep, cut-here or left line in the log" \
    '^  guest log: warn 0 bug 0 kasan 0 ubsan 0 oops 0 circular 0 cut 0 left 0$'
echo "ioctl-remote: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
exit 0

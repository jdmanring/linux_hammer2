#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What a mounted volume answers to each operation a Linux program may ask of
# a filesystem: doc/README.capabilities.md's tables of what is served and
# what is refused are read from this script's answers.
#
# One 4 GiB volume, mounted at ROOT. test/hammer2-caps.c makes the calls and
# prints a name and an answer for each; the shell part adds what takes a
# second mount: mount options, remounts, one PFS mounted twice, a loop
# device, overlayfs over and under, and the commands an ordinary user may
# issue. The table below is the expectation, one line a name: an answer that
# differs fails, and so does a name on one side only, so an operation cannot
# be added to one and not the other. H2_KO names a module for the guest's
# kernel; without it the tree's own is used. The guest kernels carry no loop
# device and no overlayfs: H2_CAPS_MODS names a directory with a loop.ko and
# an overlay.ko built for them, and without it those three answers are void.
# H2_CAPS_PRINT=1 prints the answers and judges nothing. Needs the fleet;
# exits 2 without it, 1 on a failed check.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-src/sys/fs/hammer2/hammer2.ko}
[ -f "$KO" ] || { echo "COULD-NOT-RUN: no module, H2_KO names one"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=$FIX/capabilities.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
HAMMER2=${H2_HAMMER2:-$(dirname "$NEWFS")/hammer2} FSCK=${H2_FSCK:-$(dirname "$NEWFS")/fsck_hammer2}
[ -x "$HAMMER2" ] && [ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no hammer2 or fsck_hammer2"; exit 2; }
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp -d) || exit 2
trap 'rm -rf "$T"' EXIT
expected() { cat <<'TABLE'
node-fifo ok
node-char ok
node-block ok
node-whiteout ok
node-socket ok
name-255 ok
name-256 ENAMETOOLONG
name-257 ENAMETOOLONG
symlink-4095 ok
symlink-read 4095
link ok
link-directory EPERM
link-count ok
rename-replace ok
rename-noreplace ok
rename-noreplace-exists EEXIST
rename-exchange EINVAL
rename-whiteout EINVAL
tmpfile EOPNOTSUPP
setgid-directory ok
setgid-inherited ok
xattr-user-set EOPNOTSUPP
xattr-trusted-set EOPNOTSUPP
xattr-security-set EOPNOTSUPP
xattr-get EOPNOTSUPP
xattr-list 0
acl-get EOPNOTSUPP
acl-set EOPNOTSUPP
flags-get ENOTTY
flags-set ENOTTY
project-get ENOTTY
time-grain 1000000000.123456000
time-before-1970 0.000000000
time-2500 16725225600.000000000
time-top 18446744073708.000000000
statx-btime no
statx-dioalign no
statx-blksize 65536
time-set 1000000000.000000000
atime-moves-with-read ok
atime-after-remount mtime
open-direct EINVAL
fallocate ok
fallocate-keep-size ok
fallocate-punch ok
fallocate-zero ok
fallocate-unshare ok
fallocate-collapse EOPNOTSUPP
fallocate-insert EOPNOTSUPP
fallocate-write-zeroes EOPNOTSUPP
clone EOPNOTSUPP
dedupe-range EOPNOTSUPP
copy-file-range ok
sendfile ok
splice-read ok
splice-write ok
read-nowait ok
read-dontcache EOPNOTSUPP
write-dsync ok
write-atomic EOPNOTSUPP
write-append ok
size-top ok
size-top-is 9223372036854775807
size-sparse-write ok
sync-file-range ok
fdatasync ok
syncfs ok
mmap-shared ok
msync ok
mmap-sync-dax EOPNOTSUPP
flock ok
lock-posix ok
lock-ofd ok
lease-write ok
inotify ok
trim ENOTTY
label-get ENOTTY
uuid-get ENOTTY
shutdown ENOTTY
verity ENOTTY
encryption-policy ENOTTY
swap-file EINVAL
quota ENOSYS
idmapped-mount EINVAL
statfs-type 0x48414d32
statfs-bsize 65536
statfs-namelen 255
statfs-ffree 0
exec 0
exec-mapped 0
readdir-32bit 0
readdir-32bit-names 0
readdir-32bit-seek 0
option-unknown refused
option-noatime 0
option-emerg 0
option-shown rw,relatime
remount-ro 0
write-ro refused
remount-rw 0
mount-twice refused
mount-twice-ro refused
mount-bind 0
mount-no-label refused
loop-ext4 0
overlay-lower 0
overlay-upper 0
freeze 0
frozen-write waits
thaw 0
user-inode-get 0
user-pfs-list refused
root-pfs-list 0
TABLE
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
cc -static -O2 -o "$T/caps" test/hammer2-caps.c && cc -static -O2 -o "$T/dents" test/getdents-resume.c || { echo "COULD-NOT-RUN: the exerciser does not build"; exit 2; }
rm -f "$IMG"
truncate -s 4G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2caps >/dev/null 2>&1 || { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$HAMMER2" "$GUEST_SSH:/tmp/h2util" && scp -q "$T/caps" "$GUEST_SSH:/tmp/h2caps" &&
    scp -q "$T/dents" "$GUEST_SSH:/tmp/h2dents" ||
    { echo "COULD-NOT-RUN: copy"; down; exit 2; }
for m in loop overlay; do
	[ -z "${H2_CAPS_MODS:-}" ] || scp -q "$H2_CAPS_MODS/$m.ko" "$GUEST_SSH:/tmp/$m.ko" || { echo "COULD-NOT-RUN: H2_CAPS_MODS has no $m.ko"; down; exit 2; }
done
echo "capabilities: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 600 $SSH "$GUEST_SSH" sh <<"REMOTE" > "$T/out" 2>&1
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "SETUP insmod failed"; exit 9; }
chmod 755 /tmp/h2util /tmp/h2caps /tmp/h2dents; mkdir -p /mnt/h2a /mnt/h2b /mnt/h2c /mnt/h2d
D=/dev/disk/by-id/virtio-h2caps
for i in 1 2 3 4 5 6 7 8 9 10; do [ -b $D ] && break; sleep 1; done
D=$(readlink -f $D)
mount -t hammer2 $D@ROOT /mnt/h2a || { echo "SETUP mount failed"; exit 9; }
ans() { n=$1; shift; "$@" > /dev/null 2>&1; echo "$n $?"; }
ref() { n=$1; shift; "$@" > /dev/null 2>&1 && echo "$n taken" || echo "$n refused"; }
mkdir -m 777 /mnt/h2a/w && timeout 300 /tmp/h2caps /mnt/h2a/w; echo "SETUP exerciser $?"
mkdir -p /mnt/h2r && mount -t tmpfs none /mnt/h2r && { timeout 300 /tmp/h2caps /mnt/h2r | sed 's/^/REF /'; umount /mnt/h2r; }
cp /tmp/h2util /mnt/h2a/prog; sync -f /mnt/h2a
ans exec /mnt/h2a/prog --help
echo 3 > /proc/sys/vm/drop_caches
ans exec-mapped /mnt/h2a/prog --help
mkdir /mnt/h2a/d32 /mnt/h2a/n32; i=0; while [ $i -lt 1000 ]; do : > /mnt/h2a/d32/file-$i; i=$((i+1)); done
/tmp/h2dents /mnt/h2a/n32 names || echo "SETUP names failed"
ans readdir-32bit /tmp/h2dents /mnt/h2a/d32 compat
ans readdir-32bit-names /tmp/h2dents /mnt/h2a/n32 compat
ans readdir-32bit-seek /tmp/h2dents /mnt/h2a/n32 seek
umount /mnt/h2a
ref option-unknown mount -t hammer2 -o nosuchoption $D@ROOT /mnt/h2a
ans option-noatime mount -t hammer2 -o noatime $D@ROOT /mnt/h2a; umount /mnt/h2a
ans option-emerg mount -t hammer2 -o emerg $D@ROOT /mnt/h2a
echo "option-shown $(awk '$2 == "/mnt/h2a" {print $4}' /proc/mounts)"; umount /mnt/h2a
mount -t hammer2 $D@ROOT /mnt/h2a
[ "$(stat -c %X /mnt/h2a/prog)" = "$(stat -c %Y /mnt/h2a/prog)" ] && echo "atime-after-remount mtime" || echo "atime-after-remount own"
ans remount-ro mount -o remount,ro /mnt/h2a
ref write-ro touch /mnt/h2a/ro
ans remount-rw mount -o remount,rw /mnt/h2a
ref mount-twice mount -t hammer2 $D@ROOT /mnt/h2b; umount /mnt/h2b 2>/dev/null
ref mount-twice-ro mount -t hammer2 -o ro $D@ROOT /mnt/h2b; umount /mnt/h2b 2>/dev/null
ans mount-bind mount --bind /mnt/h2a/w /mnt/h2b; umount /mnt/h2b
ref mount-no-label mount -t hammer2 $D /mnt/h2b; umount /mnt/h2b 2>/dev/null
truncate -s 256M /mnt/h2a/ext4.img; mkfs.ext4 -q /mnt/h2a/ext4.img
insmod /tmp/loop.ko 2>/dev/null; insmod /tmp/overlay.ko 2>/dev/null
need() { grep -qw "$1" $2 || { echo "$3 no-kernel-support"; return 1; }; }
need loop /proc/devices loop-ext4 && ans loop-ext4 sh -c 'mount -o loop /mnt/h2a/ext4.img /mnt/h2c && cp /tmp/h2util /mnt/h2c/ && sync -f /mnt/h2c && umount /mnt/h2c && e2fsck -fn /mnt/h2a/ext4.img'
mkdir -p /mnt/h2a/low /mnt/h2a/up /mnt/h2a/work /tmp/h2ov/up /tmp/h2ov/work; echo low > /mnt/h2a/low/f
mount -t tmpfs none /tmp/h2ov; mkdir -p /tmp/h2ov/up /tmp/h2ov/work
need overlay /proc/filesystems overlay-lower && ans overlay-lower sh -c 'mount -t overlay -o lowerdir=/mnt/h2a/low,upperdir=/tmp/h2ov/up,workdir=/tmp/h2ov/work none /mnt/h2d && echo new > /mnt/h2d/f && [ "$(cat /mnt/h2d/f /mnt/h2a/low/f | tr "\n" " ")" = "new low " ]'
umount /mnt/h2d 2>/dev/null; umount /tmp/h2ov
need overlay /proc/filesystems overlay-upper && ans overlay-upper sh -c 'mount -t overlay -o lowerdir=/mnt/h2a/low,upperdir=/mnt/h2a/up,workdir=/mnt/h2a/work none /mnt/h2d && echo new > /mnt/h2d/f && [ "$(cat /mnt/h2d/f /mnt/h2a/low/f | tr "\n" " ")" = "new low " ]'
umount /mnt/h2d 2>/dev/null
ans freeze fsfreeze -f /mnt/h2a
touch /mnt/h2a/frozen & p=$!; sleep 2; kill -0 $p 2>/dev/null && echo "frozen-write waits" || echo "frozen-write done"
ans thaw fsfreeze -u /mnt/h2a; wait $p
ans user-inode-get setpriv --reuid 65534 --regid 65534 --clear-groups /tmp/h2util -s /mnt/h2a/w stat /mnt/h2a/w/f
ref user-pfs-list setpriv --reuid 65534 --regid 65534 --clear-groups /tmp/h2util -s /mnt/h2a pfs-list
ans root-pfs-list /tmp/h2util -s /mnt/h2a pfs-list
umount /mnt/h2a; echo "SETUP umount $?"; rmmod hammer2; echo "SETUP rmmod $?"; rm -f /tmp/loop.ko /tmp/overlay.ko
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "SETUP log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
dmesg | grep -E "cut here|WARNING:|BUG:|hammer2.*(error|refused)" | head -n 30 | sed "s/^/KLOG /"
REMOTE
down
grep -E '^(SETUP|KLOG|ring) ' "$T/out" | sed 's/^/  guest /'
grep -E 'SETUP (insmod|mount) failed' "$T/out" >/dev/null && { echo "capabilities: COULD-NOT-RUN"; exit 2; }
grep -Ev '^(SETUP|KLOG|REF|ring) ' "$T/out" > "$T/got"; expected > "$T/want"
[ -z "${H2_CAPS_PRINT:-}" ] || { cat "$T/got"; grep '^REF ' "$T/out"; exit 0; }
awk 'NR == FNR { n = $1; $1 = ""; w[n] = $0; next }
{ n = $1; $1 = ""; seen[n] = 1
  if (!(n in w)) { print "  FAIL  " n ":" $0 ", not in the table"; f++ }
  else if ($0 == " no-kernel-support") { print "  void  " n ": the guest kernel has no such facility"; v++ }
  else if (w[n] != $0) { print "  FAIL  " n ":" $0 ", expected" w[n]; f++ }
  else print "  ok    " n $0; c++ }
END { for (n in w) if (!(n in seen)) { print "  FAIL  " n ": no answer"; f++; c++ }
  print "capabilities: " c " answer(s), " v + 0 " void, " f + 0 " failed"; exit f > 0 }' "$T/want" "$T/got"; nf=$?
fail() { echo "  FAIL  $1"; nf=1; }
# The refusals are the volume's: the guest's tmpfs takes each of these.
for n in rename-exchange rename-whiteout tmpfile xattr-user-set xattr-trusted-set xattr-security-set acl-set flags-set \
    project-get statx-btime open-direct uuid-get idmapped-mount; do
	grep -qx "REF $n ok" "$T/out" || fail "the reference takes $n, so that the refusal above is the volume's"
done
grep -q '^SETUP exerciser 0$' "$T/out" || fail "the exerciser ran to its end"
grep -q '^SETUP umount 0$' "$T/out" && grep -q '^SETUP rmmod 0$' "$T/out" || fail "the volume unmounted and the module unloaded"
"$FSCK" "$IMG" > /dev/null 2>&1 || fail "fsck_hammer2 accepts the image"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T/out" && ! grep -q 'ring COULD-NOT-READ' "$T/out" || {
	echo "capabilities: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
grep -q '^SETUP log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$' "$T/out" || { fail "no kernel report in the log"; exit 1; }
exit 0

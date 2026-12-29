#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# The copyinfo[] ioctls beside a remount, an unmount and a sibling PFS.
#
# HAMMER2IOC_REMOTE_ADD, _DEL and _SCAN reach the volume header's rows
# through the mount they are issued on. The descriptor keeps that mount, so
# the ioctl cannot outlive its own superblock; what can move under it is the
# read-only flag, the superblock's successor after a lazy unmount, the
# device's list of mounts, and the rows themselves. For H2_RACE_SECS on one
# volume of two PFSes, R1 and R2:
#
# - four racers each open R1, write one of four shared rows, read all four,
#   delete one and close (test/h2ioctl-race.c);
# - R1 is remounted read-only and read-write in a loop;
# - R1 is unmounted lazily every second and mounted again, so its teardown
#   runs in whichever racer closes the last descriptor;
# - R2 is mounted, written and unmounted in a loop.
#
# Each loop must have gone round ten times or the run is void. Every row read
# must agree with itself: a row is one number repeated through its fields,
# and one read or written outside the volume data lock is counted as torn.
# Every answer must be 0, EROFS or, for a delete, ENOENT. When the loops have
# ended the shared rows are deleted and row 20 is added, and that row alone
# must be there after a remount, and on the media as the host reads it.
#
# The control is a module whose SCAN copies its row outside the volume data
# lock, as upstream's reads the next row: torn above 0, and nothing else.
#
# H2_KO names a module for the guest's kernel. Needs the fleet; exits 2
# without it or when a loop did not run, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
SECS=${H2_RACE_SECS:-60}
IR=$FIX/ioctl-race.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
[ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no fsck_hammer2 at $FSCK"; exit 2; }
T=$(mktemp) || exit 2
X=$(mktemp) || exit 2
trap 'rm -f "$T" "$X"' EXIT
cc -static -O2 -I"$(dirname "$0")/../src/sys/fs/hammer2" -o "$X" \
    "$(dirname "$0")/../test/h2ioctl-race.c" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: the racer did not build"; exit 2; }
nf=0; nc=0
ok() {	# description, status, what was read
	nc=$((nc + 1))
	[ "$2" = 0 ] && echo "  ok    $1: $3" || { echo "  FAIL  $1: $3"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
rm -f "$IR"; truncate -s 1G "$IR" && "$NEWFS" -L R1,R2 "$IR" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: $GUEST did not answer ssh in 5 minutes"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r)
vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: $KO is for $vm, $GUEST runs $kr"; down; exit 2; }
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "${dl:-1}" = 1 ] || { echo "COULD-NOT-RUN: lockdep is off on $GUEST before the run"; down; exit 2; }
virsh attach-disk $GUEST "$IR" vdb --targetbus virtio --serial h2iorace >/dev/null 2>&1 &&
    scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$X" "$GUEST_SSH:/tmp/h2race" ||
    { echo "COULD-NOT-RUN: attach or copy"; down; exit 2; }
echo "ioctl-race: module $(sha256sum "$KO" | cut -c1-16) on $kr, $SECS s"
timeout $((SECS + 240)) $SSH "$GUEST_SSH" "SECS=$SECS sh -s" <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "void insmod failed"; exit 9; }
chmod 755 /tmp/h2race; mkdir -p /mnt/r1 /mnt/r2
i=0; until [ -b /dev/disk/by-id/virtio-h2iorace ] || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2iorace)
mount -t hammer2 "$d@R1" /mnt/r1 || { echo "void mount failed"; exit 9; }
end=$(( $(date +%s) + SECS ))
more() { [ "$(date +%s)" -lt $end ]; }
# On the mount by name and not the path: between the unmount and the mount
# /mnt/r1 is the guest's own root filesystem.
( n=0; b=0; while more; do
	mount -t hammer2 -o remount,ro "$d@R1" /mnt/r1 2>/dev/null &&
	    mount -t hammer2 -o remount,rw "$d@R1" /mnt/r1 2>/dev/null && n=$((n+1)) || b=$((b+1))
  done; echo "remounts $n missed $b" ) &
( n=0; b=0; while more; do
	sleep 1; umount -l /mnt/r1 || { b=$((b+1)); continue; }
	i=0; until mount -t hammer2 "$d@R1" /mnt/r1 2>/dev/null; do sleep 0.1; i=$((i+1)); [ $i -lt 100 ] || break; done
	[ $i -lt 100 ] && n=$((n+1)) || b=$((b+1))
  done; echo "unmounts $n missed $b" ) &
( n=0; b=0; while more; do
	mount -t hammer2 "$d@R2" /mnt/r2 && echo $n > /mnt/r2/f && umount /mnt/r2 && n=$((n+1)) || b=$((b+1))
  done; echo "siblings $n missed $b" ) &
for r in 1 2 3 4; do /tmp/h2race race /mnt/r1 "$SECS" & done
wait
mountpoint -q /mnt/r1 || mount -t hammer2 "$d@R1" /mnt/r1
mount -t hammer2 -o remount,rw "$d@R1" /mnt/r1; echo "last remount $?"
/tmp/h2race final /mnt/r1
sync -f /mnt/r1; echo "sync $?"; umount /mnt/r1; echo "umount $?"
mount -t hammer2 -o ro "$d@R1" /mnt/r1; /tmp/h2race check /mnt/r1; umount /mnt/r1
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") ubsan $(dmesg | grep -c "UBSAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") left $(dmesg | grep -c " left$")"
echo "lockdep $(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null)"
dmesg | grep -B2 -A25 -m1 "WARNING:\|BUG:\|KASAN\|circular" | sed 's/^/report /'
REMOTE
down
v=$(sed -n 's/^  guest void //p' "$T")
[ -z "$v" ] || { echo "ioctl-race: COULD-NOT-RUN: $v" >&2; exit 2; }
for l in remounts unmounts siblings; do
	n=$(sed -n "s/^  guest $l \([0-9]*\) missed .*/\1/p" "$T")
	[ "${n:-0}" -ge 10 ] || { echo "ioctl-race: COULD-NOT-RUN: the $l loop went round ${n:-no} times" >&2; exit 2; }
done
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "ioctl-race: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
sum() { awk -v f="$1" '/^  guest race / { n++; for (i = 3; i < NF; i += 2) if ($i == f) s += $(i + 1) } END { print n == 4 ? s + 0 : "none" }' "$T"; }
seen=$(sum seen) torn=$(sum torn) odd=$(sum odd)
[ "$(sum adds)" != none ] && [ "$(sum adds)" -ge 1000 ] && [ "$seen" -ge 1000 ]
ok "four racers wrote and read the shared rows" $? "adds $(sum adds), dels $(sum dels), rows read $seen, read-only $(sum erofs), between mounts $(sum away)"
[ "$torn" = 0 ]; ok "no row was read torn" $? "$torn of $seen"
[ "$odd" = 0 ]; ok "every answer was 0, EROFS or a delete's ENOENT" $? "$odd others"
grep -q '^  guest final del 0 add 0$' "$T"; ok "the rows are deleted and row 20 added after the races" $? "$(grep -o 'final .*' "$T")"
grep -q '^  guest sync 0$' "$T" && grep -q '^  guest umount 0$' "$T" && grep -q '^  guest rmmod 0$' "$T"
ok "the volume syncs and unmounts and the module unloads" $? "$(sed -n 's/^  guest \(sync\|umount\|rmmod\) /\1 /p' "$T" | tr '\n' ' ')"
grep -q '^  guest check rows 1 last-whole 1$' "$T"; ok "the next mount reads row 20 alone, whole" $? "$(grep -o 'check .*' "$T")"
o=$(python3 -I "$(dirname "$0")/h2-voldata.py" "$IR" 2>&1); s=$?
n=$(printf '%s\n' "$o" | grep -c '^row ')
[ $s = 0 ] && [ "$n" = 1 ] && printf '%s\n' "$o" | grep -q '^row 20 .* path f1a1f1a1'
ok "and so does the host, from the image" $? "$n row(s), exit $s"
"$FSCK" "$IR" >/dev/null 2>&1; s=$?
ok "fsck_hammer2 reads the image clean" $s "exit $s"
grep -q '^  guest log: warn 0 bug 0 kasan 0 ubsan 0 oops 0 circular 0 cut 0 left 0$' "$T" && ! grep -q '^  guest lockdep 0$' "$T"
ok "no kernel report, lockdep still on where the kernel has it, nothing left at the unload" $? "$(grep -o 'log: .*' "$T"), $(grep -o 'lockdep.*' "$T")"
echo "ioctl-race: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1

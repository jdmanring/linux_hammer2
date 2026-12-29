#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether bulkfree survives a freemap it cannot read. The volume header names
# four blocks of the freemap, a leaf for each GiB; past that a node block sits
# between. The pass looks the live leaf up through the node, and where the
# node fails its check code the lookup returns no chain. The message about it
# read the chain's error all the same, a NULL pointer fault under the
# freemap's lock, in this port and in DragonFly.
#
# The guest fills an 8 GiB volume past 4 GiB, unmounts it, changes one byte of
# the node block and mounts it again. The pass must end, print that the lookup
# failed, and leave a volume that unmounts. H2_BADMAP=alloc writes files there
# instead: a write that needs space the node describes must be told, where the
# allocator took the failed lookup for a missing leaf and made one under a
# block that was never read. The node's place is read from the
# media by the guest's hammer2(8): a volume with no node is COULD-NOT-RUN, and
# one whose node did not fail its check fails the run.
#
# H2_KO names a module for the guest's kernel. Exits 2 without the fleet, 1 on
# a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IA=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/bulkfree-badmap.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
trap 'rm -f "$T" "$IA"' EXIT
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
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
rm -f "$IA"; truncate -s 8G "$IA" && "$NEWFS" -L ROOT "$IA" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IA" vdb --targetbus virtio >/dev/null 2>&1 || { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "bulkfree-badmap: module $(sha256sum "$KO" | cut -c1-16) on $kr"
ARM=${H2_BADMAP:-pass}
timeout 1500 $SSH "$GUEST_SSH" sh -s $ARM <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg; R=/mnt/bm; D=/dev/vdb; mkdir -p $R
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
mount -t hammer2 $D@ROOT $R || { echo "mount failed"; exit 9; }
for i in 1 2 3 4 5; do head -c 1000000000 /dev/urandom > $R/f$i || echo "write $i failed"; done
sync; umount $R; echo 3 > /proc/sys/vm/drop_caches
o=$(hammer2 freemap $D 2>/dev/null | awk '/freemap_node\./ { print $2; exit }')
[ -n "$o" ] || { echo "no freemap node"; exit 9; }
o=$((0x$o & ~63)); b=$(dd if=$D bs=1 skip=$((o + 8)) count=1 2>/dev/null | od -An -tu1 | tr -d ' ')
printf "\\$(printf %o $((b ^ 255)))" | dd of=$D bs=1 seek=$((o + 8)) conv=notrunc,fsync 2>/dev/null; echo "node at $o changed $?"
echo 3 > /proc/sys/vm/drop_caches; mount -t hammer2 $D@ROOT $R || { echo "remount failed"; exit 9; }
if [ $1 = alloc ]; then timeout 600 dd if=/dev/urandom of=$R/new bs=1M count=64 conv=fsync 2>/dev/null; echo "alloc ended $?"
else timeout 600 hammer2 -s $R bulkfree $R > /dev/null 2>&1; echo "pass ended $?"; fi
echo "lookup failed $(dmesg | grep -cE 'freemap lookup error near|looking up the leaf at data_off') time(s)"
sum=$(head -c 1000000 $R/f1 | wc -c); echo "file read $sum"
rm -f /tmp/h2umount; ( umount $R; echo $? > /tmp/h2umount ) &
i=0; while [ ! -s /tmp/h2umount ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done; u=$(cat /tmp/h2umount 2>/dev/null); echo "umount ${u:-hung}"
[ "$u" = 0 ] && { rmmod hammer2; echo "rmmod $?"; }
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | awk '/WARNING: .* at |BUG:|Oops|RIP: 0010/ { print "report: " $0 }' | head -n 12
echo "log: warn $(dmesg | grep -c "WARNING: .* at ") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed|remount failed|no freemap node)$' "$T") && { echo "bulkfree-badmap: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
want "the node block was changed" 'guest node at [1-9][0-9]* changed 0$'
if [ $ARM = alloc ]; then want "the write was told" 'guest alloc ended 1$'
else want "the pass ended by itself" 'guest pass ended ([0-9]|[1-9][0-9]|1[01][0-9])$'; fi
want "it met the node that fails its check code" 'guest lookup failed [1-9][0-9]* time'
want "a file still reads" 'guest file read 1000000$'
want "the volume unmounts" 'guest umount 0$'
want "the module unloads" 'guest rmmod 0$'
echo "bulkfree-badmap: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "bulkfree-badmap: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
[ $nf = 0 ] || exit 1
exit 0

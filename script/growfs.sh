#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a volume grown while mounted holds data in the new space and mounts
# again. HAMMER2IOC_GROWFS moves the sizes in the volume header, clears a
# header copy the volume grows over, and syncs.
#
# Two volumes of 1 GiB on 9 GiB disks, so that the growth takes in all three
# spare header copies, one of format version 1 and one of version 2. Each is
# mounted at ROOT, given a file, grown to its disk with "hammer2 growfs", and
# given 1.5 GiB more, which does not fit in the old size. It is then
# unmounted, mounted, and its files compared with their hashes; the host runs
# fsck_hammer2 on the image.
#
# A volume of 2 GiB on a third disk is then grown with each request of the
# growth failed in turn, by the kernel's own fault injection: where growfs
# answers 0 the new size must be there after the next mount.
#
# Three controls. The last is a module that does not look at what the sync at
# the end of growfs answers, as upstream does not. The others are each a module without one half of the fix. One clears the
# header copies through the DIO layer, which knows no volume past the old
# size: the first growth puts the module's devices in error and nothing after
# it is written on either volume. The other adds the growth to total_size whatever the version: a
# version 1 header keeps 0 there and the mount refuses one that does not
# (hammer2_verify_volumes_1()), so that volume does not mount again and the
# version 2 one does. H2_KO names a module for the guest's kernel. Needs the
# fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
I1=$FIX/growfs-v1.img I2=$FIX/growfs-v2.img I3=$FIX/growfs-fail.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
HAMMER2=${H2_HAMMER2:-$(dirname "$NEWFS")/hammer2} FSCK=${H2_FSCK:-$(dirname "$NEWFS")/fsck_hammer2}
[ -x "$HAMMER2" ] && [ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no hammer2 or fsck_hammer2"; exit 2; }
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
	virsh detach-disk $GUEST vdd >/dev/null 2>&1; rm -f "$I3"
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
for v in 1 2; do
	eval "i=\$I$v"; rm -f "$i"
	truncate -s 9G "$i" && "$NEWFS" -V $v -s 1G -L ROOT "$i" >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: newfs, version $v"; exit 2; }
done
rm -f "$I3"; truncate -s 4G "$I3" || exit 2
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$I1" vdb --targetbus virtio --serial growv1 >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$I2" vdc --targetbus virtio --serial growv2 >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$I3" vdd --targetbus virtio --serial growfail >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$HAMMER2" "$GUEST_SSH:/tmp/h2util" &&
    scp -q "$NEWFS" "$GUEST_SSH:/tmp/h2newfs" ||
    { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "growfs: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 900 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
chmod 755 /tmp/h2util; mkdir -p /mnt/h2a; ready=0
for i in 1 2 3 4 5 6 7 8 9 10; do
	[ -b /dev/disk/by-id/virtio-growv1 ] && [ -b /dev/disk/by-id/virtio-growv2 ] && ready=1 && break; sleep 1
done
[ $ready = 1 ] || { echo "no disks"; exit 9; }
for v in 1 2; do
	d=$(readlink -f /dev/disk/by-id/virtio-growv$v)
	mount -t hammer2 $d@ROOT /mnt/h2a || { echo "mount failed"; exit 9; }
	b=$(df -B1M --output=size /mnt/h2a | tail -n 1)
	head -c 67108864 /dev/urandom > /mnt/h2a/before; sync -f /mnt/h2a
	echo 1 > /proc/sys/vm/drop_caches	# the new header places too, which the mount has read
	/tmp/h2util growfs /mnt/h2a > /dev/null 2>&1; g=$?
	echo "v$v growfs $g size $((b)) to $(($(df -B1M --output=size /mnt/h2a | tail -n 1)))"
	head -c 1610612736 /dev/urandom > /mnt/h2a/beyond; w=$?
	sync -f /mnt/h2a; echo "v$v beyond write $w syncfs $?"
	echo "v$v sizes refused $(python3 -c 'import fcntl, os, struct
f = os.open("/mnt/h2a", os.O_RDONLY)
for size in 0, 1 << 30, 1 << 50:	# as it is, smaller, larger than the disk
    a = bytearray(struct.pack("=Qii56x", size, 0, 0))
    try: fcntl.ioctl(f, 0xc0000000 | len(a) << 16 | ord("h") << 8 | 96, a); print(0, struct.unpack_from("=i", a, 8)[0], end=" ")
    except OSError as e: print(e.errno, end=" ")')$(($(df -B1M --output=size /mnt/h2a | tail -n 1)))"
	(cd /mnt/h2a && sha256sum before beyond) > /tmp/h2sums$v
	umount /mnt/h2a; echo "v$v umount $?"
	mount -t hammer2 $d@ROOT /mnt/h2a; echo "v$v mount-again $?"
	(cd /mnt/h2a && sha256sum -c /tmp/h2sums$v) > /dev/null 2>&1; echo "v$v sums $?"
	# a header copy is written at each sync in turn; fsck_hammer2 0.5.0 aborts on one still clear
	for n in 1 2 3 4; do echo $n > /mnt/h2a/turn; sync -f /mnt/h2a; done 2> /dev/null
	umount /mnt/h2a 2>/dev/null
done
# Each request of one growfs failed in turn: the kernel counts this disk's
# requests from its boot on, and "times" reads 0 once the fault was met.
F=/sys/kernel/debug/fail_make_request d=$(readlink -f /dev/disk/by-id/virtio-growfail) n=0 c=0 over=0
mib() { stat -f -c '%b*%S' /mnt/h2a | awk -F'*' '{ printf "%d", $1 * $2 / 1048576 }'; }
chmod 755 /tmp/h2newfs
if [ -d $F ]; then
	echo 1 > /sys/block/${d##*/}/make-it-fail; echo 0 > $F/verbose; echo 0 > $F/space
	while [ $n -lt 60 ] && [ $over -lt 2 ]; do
		for s in 0 2048; do dd if=/dev/zero of=$d bs=1M seek=$s count=8 2> /dev/null; done
		/tmp/h2newfs -s 2G -L ROOT $d > /dev/null 2>&1 && mount -t hammer2 $d@ROOT /mnt/h2a || { echo "fail-round could not start"; break; }
		n=$((n + 1)); echo keep$n > /mnt/h2a/f; sync; o=$(mib); echo 1 > /proc/sys/vm/drop_caches
		c=$((c + n)); echo $c > $F/interval; echo 1 > $F/times; echo 100 > $F/probability
		/tmp/h2util growfs /mnt/h2a > /dev/null 2>&1; g=$?; m=$(cat $F/times)
		while [ $(cat $F/times) != 0 ]; do dd if=$d of=/dev/null bs=4k count=1 iflag=direct 2> /dev/null; done
		echo 0 > $F/probability; umount /mnt/h2a
		mount -t hammer2 $d@ROOT /mnt/h2a; b=$(mib); grep -q keep$n /mnt/h2a/f; k=$?; umount /mnt/h2a
		[ $m = 0 ] && over=0 || over=$((over + 1))
		echo "fail-round $n met $((1 - m)) growfs $g grown $([ $b -gt $((o + 1000)) ] && echo yes || echo no) file $k"
	done
else
	echo "fail-rounds not run: the kernel has no fail_make_request"
fi
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep -E "growfs|illegal base|must be 0|cut here|WARNING:|BUG:" | head -n 40 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed|no disks)$' "$T") && {
	echo "growfs: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
for v in 1 2; do
	eval "i=\$I$v"
	want "version $v: grown from at most 1024 MiB to over 8000" "guest v$v growfs 0 size ([0-9]{3}|10[0-2][0-9]) to [89][0-9]{3}\$"
	want "version $v: the same size changes nothing, a smaller one and one past the disk are refused" "guest v$v sizes refused 0 0 22 22 [89][0-9]{3}\$"
	want "version $v: 1.5 GiB more is written and synced" "guest v$v beyond write 0 syncfs 0\$"
	want "version $v: it mounts again" "guest v$v mount-again 0\$"
	want "version $v: the files read back equal" "guest v$v sums 0\$"
	"$FSCK" "$i" > /dev/null 2>&1; echo "  host v$v fsck $?" | tee -a "$T"
	want "version $v: fsck_hammer2 accepts the image" "host v$v fsck 0\$"
done
if grep -q 'guest fail-rounds not run' "$T"; then
	echo "  not run: a growth whose requests fail, which needs CONFIG_FAIL_MAKE_REQUEST"
else
	want "two or more requests of a growth were failed, each in its turn" 'guest fail-round 2 met 1 '
	want "a growth with no request failed succeeds" 'guest fail-round [0-9]+ met 0 growfs 0 grown yes file 0$'
	echo "answered 0 and not grown: $(grep -Ec 'guest fail-round [0-9]+ met . growfs 0 grown no ' "$T"), file lost: $(grep -Ec 'guest fail-round [0-9]+ met .* file [1-9]' "$T"), not started: $(grep -c 'guest fail-round could not' "$T")" | tee -a "$T"
	want "a growth that was not saved says so, and no file is lost" '^answered 0 and not grown: 0, file lost: 0, not started: 0$'
fi
want "rmmod returned 0" 'guest rmmod 0$'
echo "growfs: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "growfs: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
[ $nf = 0 ] || exit 1
exit 0

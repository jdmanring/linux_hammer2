#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a commit empties the write cache of every disk of a volume.
#
# The volume header names blocks on all of a volume's disks, so each must have
# written its cache out before the header is written. One volume of two 1 GiB
# disks is filled past the first; then a file is written and fsynced 20 times
# and the flush requests each disk completed are read from its stat file, beside
# the writes. A round counts when the second disk took a write in it. The first
# disk carries the header and must see two flushes a commit, one on each side of
# it; the second must see one. The block layer's own trace says in which order:
# no header may be issued while the second disk has completed a write since its
# last flush.
#
# Control: a module from before the change (H2_KO), under which the second disk
# is written and never flushed. Needs one guest; exit 2 is could-not-run, 1 a
# failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/flush-disks
U=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$U/newfs_hammer2} FSCK=${H2_FSCK:-$U/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
trap 'rm -f "$T"' EXIT
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
seen() {	# the guest's udev has made the disk's link, within 30 s
	$SSH "$GUEST_SSH" "i=0; until [ -b /dev/disk/by-id/virtio-$1 ]; do [ \$i -lt 30 ] || exit 1; sleep 1; i=\$((i+1)); done"
}
rm -f "$IMG"-[01].img; truncate -s 1G "$IMG-0.img" "$IMG-1.img" &&
    "$NEWFS" -L ROOT "$IMG-0.img" "$IMG-1.img" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IMG-0.img" vdb --targetbus virtio --serial H2D0 >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IMG-1.img" vdc --targetbus virtio --serial H2D1 >/dev/null 2>&1 && seen H2D0 && seen H2D1 &&
    scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: disks or module"; down; exit 2; }
echo "flush-disks: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 2700 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
a=$(readlink -f /dev/disk/by-id/virtio-H2D0); b=$(readlink -f /dev/disk/by-id/virtio-H2D1)
sa=/sys/block/${a##*/}; sb=/sys/block/${b##*/}
echo "caches $(cat $sa/queue/write_cache), $(cat $sb/queue/write_cache)"
insmod /tmp/h2.ko && mkdir -p /mnt/r && mount -t hammer2 $a:$b@ROOT /mnt/r || { echo "mount failed"; exit 1; }
dd if=/dev/urandom of=/mnt/r/fill bs=1M count=1300 conv=fsync 2>/dev/null; echo "fill $?"
sync; r=0; hit=0; f0=0; f1=0
E=/sys/kernel/tracing; mountpoint -q $E || mount -t tracefs none $E; echo 65536 > $E/buffer_size_kb
echo 1 > $E/events/block/block_rq_issue/enable && echo 1 > $E/events/block/block_rq_complete/enable; echo > $E/trace; echo 1 > $E/tracing_on
while [ $r -lt 20 ]; do
	set -- $(cat $sa/stat); w0=$5 p0=${16}; set -- $(cat $sb/stat); w1=$5 p1=${16}
	dd if=/dev/urandom of=/mnt/r/s$r bs=64k count=4 conv=fsync 2>/dev/null || echo "fsync failed"
	set -- $(cat $sa/stat); n0=$((${16} - p0)); set -- $(cat $sb/stat); x1=$(($5 - w1)); n1=$((${16} - p1))
	if [ $x1 -gt 0 ]; then hit=$((hit+1)); [ $n0 -ge 2 ] && f0=$((f0+1)); [ $n1 -ge 1 ] && f1=$((f1+1)); fi
	r=$((r+1))
done
echo 0 > $E/tracing_on; echo 0 > $E/events/block/enable
# The header is the write at sector 0 of the first disk.  When it is issued, no
# write of the second disk may have completed since that disk's last flush,
# which completes as a write of no sectors.
awk -v a=$(cat $sa/dev) -v b=$(cat $sb/dev) 'BEGIN { sub(":", ",", a); sub(":", ",", b) }
	/^#/ { if (/entries-in-buffer/) { split($3, n, "/"); lost = n[2] - n[1] } next }
	{ for (i = 1; i < NF; i++) if ($i ~ /^block_rq_(issue|complete):$/) break; ev = $i; dev = $(i+1); op = $(i+2) }
	ev ~ /complete/ && dev == b { if (op ~ /^F/) wet = 0; if (op ~ /W/ && !/ \+ 0 /) { wet = 1; w++ } }
	ev ~ /issue/ && dev == a && op ~ /W/ && / \(\) 0 \+ / { h++; if (wet) bad++ }
	END { printf "headers %d ahead of the second disk %d, its writes %d, events lost %d\n", h, bad, w, lost }' $E/trace
echo "commits $hit first $f0 second $f1"
[ $hit -gt 0 ] && [ $f0 = $hit ] && echo "first disk flushed each time"
[ $hit -gt 0 ] && [ $f1 = $hit ] && echo "second disk flushed each time"
umount /mnt/r && rmmod hammer2; echo "umount $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep 'WARNING\|BUG\|UBSAN\|Oops\|left$'
echo "reports $(dmesg | grep -c 'WARNING\|BUG\|UBSAN\|Oops\|left$')"
REMOTE
for t in vdb vdc; do virsh detach-disk $GUEST $t >/dev/null 2>&1; done
down
grep -q 'caches write back, write back' "$T" || { echo "COULD-NOT-RUN: a disk without a write cache is sent no flush"; exit 2; }
grep -Eq 'commits [1-9]' "$T" || { echo "COULD-NOT-RUN: no commit wrote the second disk"; exit 2; }
want "the first disk is flushed on both sides of each header" "first disk flushed each time"
want "the second disk is flushed at each commit" "second disk flushed each time"
want "and before the header is written, 20 headers or more" "headers ([2-9][0-9]|[0-9]{3,}) ahead of the second disk 0, its writes [1-9][0-9]*, events lost 0$"
want "the unmount and the unload return" "umount 0"
"$FSCK" "$IMG-0.img:$IMG-1.img" >/dev/null 2>&1; echo "fsck exit $?" >> "$T"
want "the volume checks clean" "^fsck exit 0"
want "no kernel report" "reports 0"
grep -q 'ring whole' "$T" || { echo "flush-disks: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
echo "flush-disks: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1

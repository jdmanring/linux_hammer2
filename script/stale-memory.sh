#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What memory held before must not reach the disk.  The first piece allocated in
# a 64 KiB block makes the block in memory without reading it, and the rest of it
# went to the volume's free space uncleared.  Most of the guest's memory is filled
# with a marker and freed, 3,000 files of a few bytes and 200 of text that
# compresses are written, and the host looks for the marker in the image.
#
# A kernel that clears memory as it hands it out (init_on_alloc, on in the debug
# and the KASAN build) hides the fault: the script refuses to run on one.
# Control: the module whose hammer2_bmap_alloc() calls hammer2_io_newnz(), which
# does not clear, leaves thousands of markers.
#
# H2_KO names a module for the guest's kernel.  Needs one guest; exits 2 without
# it, 1 on a failed check.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/stale-memory.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
MARK=H2STALE$$x
W=$(mktemp -d) || exit 2
# the image may hold what the guest's memory held: the owner's alone, and gone at the end
trap 'rm -rf "$W" "$IMG"' EXIT
nc=0 nf=0
check() {	# description, status, detail
	nc=$((nc + 1))
	[ "$2" = 0 ] && echo "  ok    $1: $3" || { echo "  FAIL  $1: $3"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i + 1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
void() { echo "stale-memory: COULD-NOT-RUN: $1" >&2; down; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
rm -f "$IMG"; (umask 077; truncate -s 4G "$IMG") && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i + 1)); [ $i -ge 60 ] && void "no ssh"; done
$SSH "$GUEST_SSH" 'dmesg' | grep -q 'mem auto-init:.*heap alloc:off' || void "the guest's kernel clears memory as it hands it out"
virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2stale >/dev/null 2>&1 || void "attach"
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || void "copy"
echo "stale-memory: module $(sha256sum "$KO" | cut -c1-16) on $($SSH "$GUEST_SSH" 'uname -r')"

timeout 900 $SSH "$GUEST_SSH" "M=$MARK; $(cat <<'E2'
D=/dev/disk/by-id/virtio-h2stale; n=0; until [ -b $D ] || [ $n -ge 30 ]; do sleep 1; n=$((n + 1)); done
dmesg -C; echo h2ring-start > /dev/kmsg; insmod /tmp/h2.ko && mkdir -p /mnt/st /mnt/stm || exit 9
echo 3 > /proc/sys/vm/drop_caches; mount -t tmpfs -o size=95% t /mnt/stm || exit 9
set -- $(awk '/^MemTotal/ {t = $2} /^MemAvailable/ {a = $2} END {print int(t / 1024), int(a * 0.85 / 1024)}' /proc/meminfo)
yes $M | head -c $2M > /mnt/stm/m; echo "marked $(($(stat -c %s /mnt/stm/m) / 1048576)) of $1 MiB"; rm /mnt/stm/m; umount /mnt/stm
mount -t hammer2 $D@ROOT /mnt/st || exit 9
seq 1 20000 > /tmp/st.txt
i=0; while [ $i -lt 3000 ]; do echo $i > /mnt/st/s$i || exit 9; i=$((i + 1)); done
i=0; while [ $i -lt 200 ]; do head -c $((3000 + i * 300)) /tmp/st.txt > /mnt/st/c$i || exit 9; i=$((i + 1)); done
umount /mnt/st && mount -t hammer2 $D@ROOT /mnt/st || exit 9
b=0 i=0; while [ $i -lt 3000 ]; do read -r x < /mnt/st/s$i; [ "$x" = $i ] || b=$((b + 1)); i=$((i + 1)); done
i=0; while [ $i -lt 200 ]; do head -c $((3000 + i * 300)) /tmp/st.txt | cmp -s - /mnt/st/c$i || b=$((b + 1)); i=$((i + 1)); done
echo "files bad $b"; umount /mnt/st && rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
echo "log $(dmesg | grep -c 'WARNING:\|BUG:\|Oops\|cut here\|INFO: task')"
E2
)" > "$W/out" 2>&1; r=$?
sed 's/^/  guest /' "$W/out"
[ $r = 0 ] || void "the guest's part ended $r"
down
set -- $(sed -n 's/^marked \([0-9]*\) of \([0-9]*\) MiB$/\1 \2/p' "$W/out")
[ "${1:-0}" -gt $((${2:-0} / 2)) ] || { echo "stale-memory: COULD-NOT-RUN: under half of the memory was marked" >&2; exit 2; }
LC_ALL=C grep -a -o -F "$MARK" "$IMG" > "$W/found"
[ $? -le 1 ] || { echo "stale-memory: COULD-NOT-RUN: the image was not read" >&2; exit 2; }
n=$(wc -l < "$W/found")
[ "$n" = 0 ]; check "what memory held before is not on the disk" $? "$n marker(s) in the image"
grep -q '^files bad 0$' "$W/out"; check "every file is whole after a mount" $? "$(grep '^files bad' "$W/out")"
grep -q '^ring whole$' "$W/out" || void "the guest's kernel ring lost its start marker"
grep -q '^debug_locks \(1\|none\)$' "$W/out" && grep -q '^rmmod 0$' "$W/out" && grep -q '^log 0$' "$W/out"; check "the module unloads and the log is clean" $? "$(grep '^log' "$W/out")"
echo "stale-memory: $nc check(s), $nf failed"
[ $nf = 0 ]

#!/bin/sh
# What a mount does when the freemap recovery after a crash cannot finish.
#
# The recovery marks every block the last flush wrote as allocated. Where it
# stops part of the way, a mount that went on writing would commit a header
# calling the freemap current, and the allocator could hand out blocks of live
# files. So the mount, and a remount to read-write, must be refused, the media
# left as it was, and a read-only mount must still reach the files.
#
# One volume is filled on the guest, its header's freemap_tid is then set to 0
# on the host, as a crash ahead of the freemap's flush leaves it (further back,
# so that the recovery reads the whole tree), and four copies are taken:
#
#   whole  no damage. The recovery announces itself and the mount writes: the
#          arm that shows the refusals below are the damage's.
#   tree   one byte of an indirect block inside the PFS changed.
#   map    one byte of the freemap leaf changed, so no block can be marked.
#   late   no damage, ROOT mounted read-only first and the volume's second PFS
#          read-write after it: the recovery is due at that mount. In the tree
#          and map arms the same mount must be refused.
#
# Control: a module from before the check (H2_KO), which mounts the damaged
# two read-write and fails the refusals, and one from before the second mount
# recovered, which fails that check in all three arms that make it. Needs one guest; exit 2 is could-not-run,
# 1 a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/linux_hammer2-data/fixtures}
IMG=$FIX/recovery-refuse
U=$HOME/Projects/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$U/newfs_hammer2} SHOW=${H2_SHOW:-$U/hammer2} FSCK=${H2_FSCK:-$U/fsck_hammer2}
[ -x "$NEWFS" ] && [ -x "$SHOW" ] && [ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no hammer2-utils"; exit 2; }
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
attach() {	# image target serial
	virsh attach-disk $GUEST "$1" "$2" --targetbus virtio --serial "$3" >/dev/null 2>&1 && seen "$3" ||
	    { echo "COULD-NOT-RUN: attach $3"; down; exit 2; }
}
rm -f "$IMG"-*.img; truncate -s 1G "$IMG-base.img" && "$NEWFS" -L ROOT "$IMG-base.img" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
attach "$IMG-base.img" vdb H2BASE
echo "recovery-refuse: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 600 $SSH "$GUEST_SSH" sh <<"REMOTE" || { echo "COULD-NOT-RUN: the volume was not filled"; down; exit 2; }
insmod /tmp/h2.ko && mkdir -p /mnt/r && mount -t hammer2 /dev/disk/by-id/virtio-H2BASE@ROOT /mnt/r || exit 1
i=0; while [ $i -lt 3000 ]; do echo "file $i" > /mnt/r/f$i || exit 1; i=$((i+1)); done
dd if=/dev/urandom of=/mnt/r/big bs=1M count=64 2>/dev/null && sync && hammer2 -s /mnt/r pfs-create SECOND >/dev/null && umount /mnt/r && sync
REMOTE
virsh detach-disk $GUEST vdb >/dev/null 2>&1
python3 - "$IMG" "$SHOW" <<'PY' || { echo "COULD-NOT-RUN: the copies were not made"; down; exit 2; }
import re, shutil, struct, subprocess, sys
base, show = sys.argv[1], sys.argv[2]
tbl = []
for i in range(256):
    c = i
    for _ in range(8):
        c = (c >> 1) ^ 0x82F63B78 if c & 1 else c >> 1
    tbl.append(c)
def crc32c(data):
    c = 0xFFFFFFFF
    for b in data:
        c = tbl[(c ^ b) & 0xFF] ^ (c >> 8)
    return c ^ 0xFFFFFFFF
def last(cmd, pat):
    o = subprocess.run([show, *cmd, base + "-base.img"], stdout=-1, stderr=-2, text=True, errors="replace")
    m = re.findall(pat, o.stdout, re.M)
    if o.returncode or not m:
        sys.exit(f"{cmd}: status {o.returncode}, {len(m)} block(s)")
    v = int(m[-1], 16)
    return v & ~0x3F, 1 << (v & 0x3F)
where = {"whole": None, "late": None,
         "tree": last(["show"], r"^\s+indirect\.\d+\s+([0-9a-f]{16}) "),
         "map": last(["freemap"], r"^\s+freemap_leaf\.\d+\s+([0-9a-f]{16}) ")}
with open(base + "-base.img", "r+b") as f:
    h = bytearray(f.read(65536))
    if struct.unpack_from("<I", h, 0x1FC)[0] != crc32c(h[0:508]):
        sys.exit("the header's checksum does not verify before the change")
    mirror, = struct.unpack_from("<Q", h, 0x78)
    struct.pack_into("<Q", h, 0x90, 0)
    struct.pack_into("<I", h, 0x1FC, crc32c(h[0:508]))
    struct.pack_into("<I", h, 0xFFFC, crc32c(h[0:65532]))
    f.seek(0); f.write(h)
for arm, at in where.items():
    p = f"{base}-{arm}.img"
    shutil.copyfile(base + "-base.img", p)
    if at:
        with open(p, "r+b") as f:
            f.seek(at[0] + at[1] // 4); b = f.read(1)
            f.seek(-1, 1); f.write(bytes([b[0] ^ 0xFF]))
        print(f"  {arm}: a byte of the {at[1]} byte block at {at[0]:#x} changed")
print(f"  freemap_tid 0, mirror_tid {mirror:#x}")
PY
attach "$IMG-whole.img" vdb H2WHOLE; attach "$IMG-tree.img" vdc H2TREE; attach "$IMG-map.img" vdd H2MAP; attach "$IMG-late.img" vde H2LATE
timeout 900 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg; mkdir -p /mnt/s
sum() { blockdev --flushbufs $1; dd if=$1 bs=1M iflag=direct 2>/dev/null | sha256sum | cut -c1-16; }
for arm in whole tree map; do
	d=/dev/disk/by-id/virtio-H2$(echo $arm | tr a-z A-Z)
	s=$(sum $d); m=$(dmesg | wc -l)
	mount -t hammer2 $d@ROOT /mnt/r 2>/dev/null; echo "$arm rw mount exit $?"
	if grep -q ' /mnt/r ' /proc/mounts; then
		dd if=/dev/urandom of=/mnt/r/after bs=1M count=8 2>/dev/null; sync; echo "$arm wrote"
		umount /mnt/r
	fi
	dmesg | tail -n +$((m+1)) | grep -q 'freemap recovery' && echo "$arm recovery announced"
	dmesg | tail -n +$((m+1)) | grep -q 'freemap could not be brought up to date' && echo "$arm refusal named"
	[ "$s" = "$(sum $d)" ] && echo "$arm media same" || echo "$arm media changed"
	[ $arm = whole ] && continue
	mount -t hammer2 -o ro $d@ROOT /mnt/r; echo "$arm ro mount exit $?"
	n=0; for f in /mnt/r/f*; do [ "$(cat $f 2>/dev/null)" = "file ${f#/mnt/r/f}" ] && n=$((n+1)); done; echo "$arm files read $n"
	mount -t hammer2 $d@SECOND /mnt/s 2>/dev/null; echo "$arm second PFS exit $?"
	grep -q ' /mnt/s ' /proc/mounts && { echo x > /mnt/s/x; umount /mnt/s; }
	mount -o remount,rw /mnt/r 2>/dev/null; echo "$arm remount exit $?"
	mount -o remount,rw /mnt/r 2>/dev/null; echo "$arm second remount exit $?"
	touch /mnt/r/new 2>/dev/null; echo "$arm create exit $?"
	umount /mnt/r; echo "$arm umount exit $?"
	[ "$s" = "$(sum $d)" ] && echo "$arm media same at the end" || echo "$arm media changed at the end"
done
d=/dev/disk/by-id/virtio-H2LATE; s=$(sum $d); m=$(dmesg | wc -l)
mount -t hammer2 -o ro $d@ROOT /mnt/r; echo "late ro mount exit $?"
[ "$s" = "$(sum $d)" ] && echo "late media same"
dmesg | tail -n +$((m+1)) | grep -q 'freemap recovery' && echo "late recovered early"
mount -t hammer2 $d@SECOND /mnt/s; echo "late second PFS exit $?"
dmesg | tail -n +$((m+1)) | grep -q 'freemap recovery' && echo "late recovery announced"
dd if=/dev/urandom of=/mnt/s/after bs=1M count=8 2>/dev/null; sync; umount /mnt/s; umount /mnt/r; echo "late umount exit $?"
rmmod hammer2; echo "rmmod exit $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep 'WARNING\|BUG\|UBSAN\|Oops\|left$'
echo "reports $(dmesg | grep -c 'WARNING\|BUG\|UBSAN\|Oops\|left$')"
REMOTE
for t in vdb vdc vdd vde; do virsh detach-disk $GUEST $t >/dev/null 2>&1; done
down
want "a sound volume is recovered" "whole recovery announced"
want "and mounted read-write" "whole rw mount exit 0"
for arm in tree map; do
	want "$arm: the read-write mount is refused" "$arm rw mount exit [1-9]"
	want "$arm: the log names the refusal and the read-only way in" "$arm refusal named"
	want "$arm: the refused mount left the media alone" "$arm media same$"
	want "$arm: a read-only mount works" "$arm ro mount exit 0"
	want "$arm: files are read through it" "$arm files read $([ $arm = map ] && echo '3000$' || echo '[1-9]')"
	want "$arm: the second PFS is refused read-write" "$arm second PFS exit [1-9]"
	want "$arm: the remount to read-write is refused" "$arm remount exit [1-9]"
	want "$arm: and refused again" "$arm second remount exit [1-9]"
	want "$arm: no file is created" "$arm create exit [1-9]"
	want "$arm: the unmount returns" "$arm umount exit 0"
	want "$arm: the media is as it was" "$arm media same at the end"
done
"$FSCK" "$IMG-whole.img" >/dev/null 2>&1; echo "fsck exit $?" >> "$T"
want "the recovered volume checks clean" "^fsck exit 0"
want "late: the read-only mount works" "late ro mount exit 0"
want "late: and leaves the media alone" "late media same"
want "late: the second PFS mounts read-write" "late second PFS exit 0"
want "late: which is when the volume is recovered" "late recovery announced"
want "late: and unmounts" "late umount exit 0"
"$FSCK" "$IMG-late.img" >/dev/null 2>&1; echo "late fsck exit $?" >> "$T"
want "late: the volume checks clean" "late fsck exit 0"
want "the module unloads" "rmmod exit 0"
want "no kernel report" "reports 0"
grep -q 'ring whole' "$T" || { echo "recovery-refuse: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
echo "recovery-refuse: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1

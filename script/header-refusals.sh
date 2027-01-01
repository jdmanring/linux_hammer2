#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Every field the mount checks in a volume header, wrong one at a time and with
# the check codes right, so that the test of the field answers and not the
# check code ahead of it, which is all a random change ever meets.
#
# Four disks: a volume of format version 1, one of version 2, and one of
# version 2 on two disks.  The host makes a changed header for each case
# (header_cases() below), the guest writes it to the disk, mounts, looks for
# the line the kernel has for that refusal, and puts the header back.  A case
# is met only if the mount failed AND its own line was printed.
#
# The control goes first and again at the end: the same headers through the
# same steps with nothing changed must mount.  Without it a header this script
# gets wrong would be refused every time, and every case would look met.
#
# Not here, since nothing can reach them: "volume id must be 0" and "non zero
# id" (only volume 0 is ever the root), "NULL devvp", "inconsistent id" (a
# volume's id is its place in the table), and version 1's "non zero offset",
# which the test of the whole table answers first.
#
# H2_KO names a module for the guest's kernel.  Needs the fleet; exits 2
# without it, 1 on a failed check.  --cases prints the cases and makes nothing.
set -u
header_cases() {	# <dir with 1 2 3 4: the first 64 KiB of each disk> <out dir>, or --cases
	python3 -I - "$@" <<'PY'
import struct, sys
from pathlib import Path
T = []
for i in range(256):
    c = i
    for _ in range(8): c = (c >> 1) ^ (0x82F63B78 & -(c & 1))
    T.append(c)
def crc(b):
    c = 0xffffffff
    for x in b: c = T[(c ^ x) & 255] ^ (c >> 8)
    return c ^ 0xffffffff
assert crc(b"123456789") == 0xE3069283
G, M = 1 << 30, 1 << 20
SIZE, VER, ID, NVOL, FSID, FSTYPE, TOTAL, ROOT = 0x28, 0x30, 0x3B, 0x3C, 0x40, 0x50, 0xC0, 0x200
LOFF = lambda n: 0xE00 + 8 * n
Q, D, B = "<Q", "<I", "<B"
NONE = (1 << 64) - 1
# name | disks | [(disk, offset, format, value)] | check codes made anew: s sector 1, h sector 0, v whole | the kernel's line
C = [
 ("v1-count", "1", [(1, NVOL, B, 1)], "shv", "volume count 1 must be 0"),
 ("v1-total", "1", [(1, TOTAL, Q, G)], "shv", "total size .* must be 0"),
 ("v1-offset0", "1", [(1, LOFF(0), Q, G)], "shv", r"volume offset\[0\] .* must be 0"),
 ("v1-offset5", "1", [(1, LOFF(5), Q, 8 * M)], "shv", r"volume offset\[5\] .* must be 0"),
 ("v1-align", "1", [(1, SIZE, Q, G - 4096)], "shv", "size is not .* aligned"),
 ("v1-two", "1:2", [(2, None, 1, None), (2, ID, B, 1)], "shv", "only 1 volume supported"),
 ("same-id", "1:2", [(2, None, 1, None)], "shv", "volume id 0 already initialized"),
 ("too-big", "2", [(2, SIZE, Q, 64 * G)], "shv", "exceeds device size"),
 ("size-0", "2", [(2, SIZE, Q, 0)], "shv", "has size of 0"),
 ("size-none", "2", [(2, SIZE, Q, NONE)], "shv", "has bad size"),
 ("offset-none", "2", [(2, LOFF(0), Q, NONE)], "shv", "has bad offset"),
 ("no-root", "2", [(2, ID, B, 1)], "shv", "root volume not found"),
 ("id-200", "2", [(2, ID, B, 200)], "shv", "has bad volume id 200"),
 ("version-0", "2", [(2, VER, D, 0)], "shv", "bad volume version 0"),
 ("version-5", "2", [(2, VER, D, 5)], "shv", "bad volume version 5"),
 ("version-4-unknown-option", "2", [(2, VER, D, 4), (2, 0xA0, Q, 0x08)], "shv", "bad volume version 4"),
 ("fstype", "2", [(2, FSTYPE, B, 0xEE)], "shv", "volume fstype uuid .* must be"),
 ("magic", "2", [(2, 0, B, 0x55)], "shv", "bad magic"),
 ("endian", "2", [(2, 0, "swap", None)], "shv", "reverse-endian filesystem detected"),
 ("crc-sector0", "2", [(2, 0x68, B, 0x55)], "", "crc mismatch sect0"),
 ("crc-sector1", "2", [(2, ROOT + 300, B, 0x55)], "", "crc mismatch sect1"),
 ("crc-whole", "2", [(2, 0x9100, B, 0x55)], "", "crc mismatch vh"),
 ("root-type", "2", [(2, ROOT, B, 0)], "shv", "super-root"),
 ("root-check", "2", [(2, ROOT + 64, Q, 0x5555)], "shv", "super-root"),
 ("one-of-two", "3", [], "shv", "requires 2 devices, 1 specified"),
 ("v2-total", "3:4", [(3, TOTAL, Q, G)], "shv", "does not equal sum of volumes"),
 ("v2-offset1", "3:4", [(3, LOFF(1), Q, NONE)], "shv", r"volume offset\[1\] .* must not be -1"),
 ("v2-offset2", "3:4", [(3, LOFF(2), Q, 0)], "shv", r"volume offset\[2\] .* must be -1"),
 ("v2-unaligned", "3:4", [(4, LOFF(1), Q, G + 8 * M)], "shv", "offset .* not .* aligned"),
 ("v2-gap", "3:4", [(4, LOFF(1), Q, 2 * G)], "shv", "inconsistent offset"),
 ("v2-first", "3:4", [(3, LOFF(0), Q, G)], "shv", "has non zero offset"),
 ("v2-small", "3:4", [(3, SIZE, Q, G // 2), (3, TOTAL, Q, G + G // 2)], "shv", "size must be >="),
 ("v2-align-first", "3:4", [(3, SIZE, Q, G + 8 * M), (3, TOTAL, Q, 2 * G + 8 * M)], "shv", "size is not .* aligned"),
 ("v2-align-last", "3:4", [(4, SIZE, Q, G - 4096), (3, TOTAL, Q, 2 * G - 4096)], "shv", "size is not .* aligned"),
 ("v2-version", "3:4", [(4, VER, D, 3)], "shv", "volume version mismatch 2 vs 3"),
 ("v2-count", "3:4", [(4, NVOL, B, 3)], "shv", "volume count mismatch 2 vs 3"),
 ("v2-fsid", "3:4", [(4, FSID, B, 0xEE)], "shv", "fsid"),
 ("v2-fstype", "3:4", [(4, FSTYPE, B, 0xEE)], "shv", "fstype"),
]
C = [(f"plain-{d.replace(':', '')}", d, [], "shv", "-") for d in ("1", "2", "3:4")] + C + \
    [(f"again-{d.replace(':', '')}", d, [], "shv", "-") for d in ("1", "2", "3:4")]
if sys.argv[1] == "--cases":
    for c in C: print(c[0], c[1], c[4])
    sys.exit()
src, out = map(Path, sys.argv[1:]); h0 = {n: (src/str(n)).read_bytes() for n in (1, 2, 3, 4)}
assert all(len(b) == 65536 for b in h0.values())
with (out/"list").open("w") as f:
    for name, disks, ed, codes, line in C:
        h = {n: bytearray(b) for n, b in h0.items()}
        for n, off, fmt, val in ed:
            if off is None: h[n][:] = h0[fmt]
            elif fmt == "swap": h[n][off:off + 8] = h[n][off:off + 8][::-1]
            else: struct.pack_into(fmt, h[n], off, val)
        for n in map(int, disks.split(":")):
            b = h[n]
            if "s" in codes: struct.pack_into(D, b, 0x1E0 + 24, crc(b[512:1024]))
            if "h" in codes: struct.pack_into(D, b, 0x1E0 + 28, crc(b[:508]))
            if "v" in codes: struct.pack_into(D, b, 65532, crc(b[:65532]))
            if not ed: assert b == h0[n], f"{name}: the codes made here are not the volume's own"
            (out/f"{name}.{n}").write_bytes(b)
        f.write(f"{name} {disks} {line}\n")
PY
}
[ "${1:-}" != --cases ] || { header_cases --cases; exit; }
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$(dirname "$NEWFS")/fsck_hammer2}
[ -x "$NEWFS" ] && [ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no newfs_hammer2 or fsck_hammer2"; exit 2; }
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
W=$(mktemp -d) || exit 2; T=$W/log
trap 'rm -rf "$W"' EXIT
nf=0; nc=0
check() { nc=$((nc + 1)); if [ "$2" = 0 ]; then echo "  ok    $1"; else echo "  FAIL  $1"; nf=$((nf + 1)); fi; }
down() {
	for d in vdb vdc vdd vde; do virsh detach-disk $GUEST $d >/dev/null 2>&1; done
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
I=$FIX/header-refusals
rm -f "$I-1.img" "$I-2.img" "$I-3.img" "$I-4.img"; truncate -s 1G "$I-1.img" "$I-2.img" "$I-3.img" "$I-4.img" &&
    "$NEWFS" -V 1 -L ROOT "$I-1.img" >/dev/null 2>&1 && "$NEWFS" -V 2 -L ROOT "$I-2.img" >/dev/null 2>&1 &&
    "$NEWFS" -L ROOT "$I-3.img" "$I-4.img" >/dev/null 2>&1 && truncate -s 1088M "$I-3.img" ||
    { echo "COULD-NOT-RUN: newfs"; exit 2; }
mkdir "$W/in" "$W/h2cases"
for n in 1 2 3 4; do dd if="$I-$n.img" of="$W/in/$n" bs=64k count=1 2>/dev/null; done
header_cases "$W/in" "$W/h2cases" || { echo "COULD-NOT-RUN: the cases were not made"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
n=1; for d in vdb vdc vdd vde; do
	virsh attach-disk $GUEST "$I-$n.img" $d --targetbus virtio --serial hdr$n >/dev/null 2>&1 || { echo "COULD-NOT-RUN: attach"; down; exit 2; }
	n=$((n + 1)); done
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -qr "$W/h2cases" "$GUEST_SSH:/tmp/" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "header-refusals: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 900 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" > "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
mkdir -p /mnt/h2a; cd /tmp/h2cases || exit 9
for i in 1 2 3 4 5 6 7 8 9 10; do n=0; for k in 1 2 3 4; do [ -b /dev/disk/by-id/virtio-hdr$k ] && n=$((n + 1)); done; [ $n = 4 ] && break; sleep 1; done
[ $n = 4 ] || { echo "no disks"; exit 9; }
for k in 1 2 3 4; do eval "d$k=$(readlink -f /dev/disk/by-id/virtio-hdr$k)"; done
while read -r name disks line; do
	set -- $(echo $disks | tr : ' '); m=
	for k; do eval "dd if=$name.$k of=\$d$k bs=64k conv=notrunc,fsync 2>/dev/null; m=\$m:\$d$k"; done
	echo "h2case $name" > /dev/kmsg
	mount -t hammer2 "${m#:}@ROOT" /mnt/h2a > /dev/null 2>&1; s=$?
	[ $s != 0 ] || { ls /mnt/h2a > /dev/null; umount /mnt/h2a || echo "umount failed at $name"; }
	hit=$(dmesg | sed -n "/h2case $name\$/,\$p" | grep hammer2 | grep -cE -- "$line")
	echo "case $name mount $s line $hit"
	[ $s = 0 ] || [ $hit -gt 0 ] || dmesg | sed -n "/h2case $name\$/,\$p" | grep hammer2 | head -n 4 | sed 's/^/klog /'
	for k; do eval "dd if=plain-$(echo $k | sed 's/[34]/34/').$k of=\$d$k bs=64k conv=notrunc,fsync 2>/dev/null"; done
done < list
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|no disks)$' "$T") && { echo "header-refusals: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
grep -E 'klog|umount failed' "$T"
while read -r name disks line; do
	r=$(sed -n "s/^  guest case $name mount //p" "$T")
	case $name in
	plain-*|again-*) case $r in "0 line "*) s=0;; *) s=1;; esac; check "$name: the header as it was mounts ($r)" $s;;
	*) case $r in ""|"0 line "*|*" line 0") s=1;; *) s=0;; esac; check "$name: refused, \"$line\" ($r)" $s;;
	esac
done < "$W/h2cases/list"
for n in 1 2; do "$FSCK" "$I-$n.img" > /dev/null 2>&1; check "fsck_hammer2 accepts disk $n afterwards" $?; done
"$FSCK" "$I-3.img:$I-4.img" > /dev/null 2>&1; check "fsck_hammer2 accepts the pair afterwards" $?
grep -q 'guest rmmod 0$' "$T"; check "rmmod returned 0" $?
grep -q 'ring whole' "$T" || { echo "header-refusals: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
grep -q 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$' "$T"; check "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" $?
echo "header-refusals: $nc check(s), $nf failed"
[ $nf = 0 ]

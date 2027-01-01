#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# F4, both directions, on a volume formatted here.
# A tree written by this port, mounted and verified on DragonFly, then the
# reverse. The image is formatted on the host by hammer2-utils' newfs_hammer2
# so nothing on it is DragonFly's until DragonFly's turn: Linux writes a tree,
# one file of it under zlib, and its manifest, DragonFly checks the manifest, writes a tree of its own
# with a manifest, moves one of Linux's files and removes another, and Linux
# checks DragonFly's manifest and what is left of its own.
# The tree also holds a log saved line by line under fsync(2) and a set of
# programs left to the driver's own sync, whose blocks LZ4 made by going on
# from an earlier save and by a second, stronger try; the module's counters
# must say that both happened. One file of 48 MB
# has two levels of Linux's index blocks, whose size DragonFly does not make
# for a file; DragonFly writes blocks and parts of blocks inside it, a block
# past a gap, and more at its end, and cuts a second one. Every checksum on
# both sides comes from the writer, so neither reader is compared against
# itself.
#
# H2_F4_TERM=1 puts a cluster row carrying a lease term on the volume first:
# Linux makes a second PFS, ROOT, adds a row naming its cluster and commits
# term 3 to it (the debug build's lease_grant, so the module is built with
# HAMMER2_LOCKDEBUG=1), and the host reads that row from the image after
# each of the three turns. The tree that is exchanged stays in a PFS of
# its own: a row with a term makes a member of the cluster it names, and a
# member's read-only mount reads through its holder, which this volume
# has none of. DragonFly knows no such record; it must mount,
# check, write and fsck the volume as it does any other and leave the
# record as it found it. The fresh image is read first and must hold no row.
#
# H2_F4_OPTS=pagesums mounts with that option here, and DragonFly reads and
# writes the volume with the sums on it. A page of each of 100 blocks is then
# read cold: with the sums the disk gives less than 2 MiB for them, and 6 MiB
# or more without.
#
# It boots each guest in turn, one at a time, and shuts each down.
# EXIT 2 IS COULD-NOT-RUN AND IS NEVER A PASS, as in test-fixtures.sh.
set -u
cd "$(dirname "$0")/.." || exit 2

FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=${H2_F4_IMAGE:-$FIXDIR/f4-roundtrip.img}
TERM3=${H2_F4_TERM:-0}
LABEL=${H2_F4_LABEL:-LINUX}
OPTS=${H2_F4_OPTS:-}
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
DFLY=${H2_DFLY_GUEST:-dragonflybsd642}
DFLY_SSH=${H2_DFLY_SSH:-root@192.168.122.42}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2")}
HAMMER2=${H2_HAMMER2:-$(command -v hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/hammer2")}
W=$(mktemp -d) || exit 2
# The long runs are bounded from this side. A guest whose task hangs, on a
# hung mount or a wedged unmount, keeps sshd answering and the ssh open,
# and the script would wait on it forever; the fuzzer bounds each image
# the same way. 124 from timeout is reported as the guest hanging, which
# is a finding, not a pass and not a skip.
# The bound scales on a KASAN tree, as cluster-sync.sh's does, so a slower
# kernel is not read as a hang.
RUNSECS=1800; grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=$((RUNSECS * 4))
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} ssh -o ServerAliveInterval=15 -o ServerAliveCountMax=4"

# The negative control for every host fsck verdict: a sparse copy of the
# same image with one volume header byte complemented must fail the same
# fsck_hammer2, naming the header CRC. Without it a checker that accepts
# anything, a wrong binary on the path, or a copy that landed elsewhere
# all read as a pass. The byte is complemented rather than set, so the
# alteration cannot be a no-op for a value it already had; offset 256 is
# inside the first CRC section and clear of the magic and the CRC itself.
fsck_control() {	# image
	c=$FIXDIR/control.img
	cp --sparse=always "$1" "$c" || { echo "  FAIL  could not copy $1 for the fsck control"; return 1; }
	b=$(dd if="$c" bs=1 skip=256 count=1 status=none | od -An -tu1 | tr -d ' ')
	printf "\\$(printf %o $((b ^ 255)))" | dd of="$c" bs=1 seek=256 conv=notrunc status=none
	o=$("$FSCK" "$c" 2>&1); s=$?
	rm -f "$c"
	if [ "$s" != 0 ] && printf '%s\n' "$o" | grep -q "volume header crc mismatch"; then
		echo "  ok    host fsck_hammer2 refuses the same image with one header byte changed"
		return 0
	fi
	echo "  FAIL  host fsck_hammer2 accepted the image with one header byte changed, so its pass proves nothing"
	return 1
}
trap 'rm -rf "$W"' EXIT

command -v virsh >/dev/null 2>&1 || { echo "f4: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -x "$NEWFS" ] || { echo "f4: COULD-NOT-RUN: no newfs_hammer2 (H2_NEWFS)" >&2; exit 2; }
[ -x "$FSCK" ] || { echo "f4: COULD-NOT-RUN: no fsck_hammer2 (H2_FSCK)" >&2; exit 2; }
[ -x "$HAMMER2" ] || { echo "f4: COULD-NOT-RUN: no hammer2 (H2_HAMMER2)" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "f4: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
[ -d "$KDIR" ] || { echo "f4: COULD-NOT-RUN: no kernel tree at $KDIR" >&2; exit 2; }
for g in "$GUEST" "$DFLY"; do
	$VIRSH domstate "$g" >/dev/null 2>&1 || { echo "f4: COULD-NOT-RUN: no guest $g" >&2; exit 2; }
done
for g in "$GUEST" "$DFLY"; do
	[ "$($VIRSH domstate "$g")" = "shut off" ] || { echo "f4: COULD-NOT-RUN: $g is running" >&2; exit 2; }
done

make -s clean >/dev/null 2>&1
ld=; [ "$TERM3" = 1 ] && ld=HAMMER2_LOCKDEBUG=1
make -s KDIR="$KDIR" $ld >/dev/null 2>&1 || {
	echo "f4: COULD-NOT-RUN: module did not build against $KDIR" >&2; exit 2; }
KO=src/sys/fs/hammer2/hammer2.ko
: > "$W/h2remote"
[ "$TERM3" != 1 ] || cc -static -O2 -Isrc/sys/fs/hammer2 -o "$W/h2remote" test/h2ioctl-remote.c >/dev/null 2>&1 || {
	echo "f4: COULD-NOT-RUN: the row's writer did not build" >&2; exit 2; }

rm -f "$IMG"
truncate -s 2G "$IMG" && "$NEWFS" -L "$LABEL" "$IMG" >/dev/null 2>&1 || {
	echo "f4: COULD-NOT-RUN: newfs_hammer2 failed on $IMG" >&2; exit 2; }

fail=0; ringcnr=
term_is() {	# term_is <when> <term, or empty for no row>
	[ "$TERM3" = 1 ] || return 0
	o=$(python3 -I script/h2-voldata.py "$IMG" 2>&1) || {
		echo "  FAIL  $1: the header did not read: $(printf '%s\n' "$o" | tail -1)"; fail=$((fail + 1)); return 0; }
	v=$(printf '%s\n' "$o" | sed -n 's/^row .* term \([0-9]*\) data_term .* path lease$/\1/p')
	[ "$v" = "$2" ] && echo "  ok    $1: the row's term is '${2:-no row}'" || {
		echo "  FAIL  $1: the row's term is '${v:-no row}' where '${2:-no row}'"; fail=$((fail + 1)); }
}
term_is "as formatted" ""
boot() {	# boot <guest> <ssh>; the image is attached first
	$VIRSH attach-disk "$1" "$IMG" vdb --targetbus virtio --config >/dev/null 2>&1
	$VIRSH start "$1" >/dev/null 2>&1 || { echo "  COULD-NOT-RUN  $1 did not start"; return 1; }
	n=0
	until ssh -o ConnectTimeout=3 -o BatchMode=yes "$2" true 2>/dev/null; do
		sleep 5; n=$((n + 1)); [ $n -gt 60 ] && { echo "  COULD-NOT-RUN  $1 did not answer ssh in 5 minutes, host load $(cut -d" " -f1-3 /proc/loadavg)"; return 1; }
	done
	return 0	# not the status of the loop's last test
}
down() {	# down <guest> <ssh>
	ssh -o ConnectTimeout=5 "$2" 'sync; poweroff' >/dev/null 2>&1
	n=0
	until [ "$($VIRSH domstate "$1")" = "shut off" ]; do
		sleep 3; n=$((n + 1)); [ $n -gt 60 ] && { $VIRSH destroy "$1" >/dev/null 2>&1; break; }
	done
	$VIRSH detach-disk "$1" vdb --config >/dev/null 2>&1
}

# 1. Linux writes.
cat > "$W/linux-write.sh" <<GUEST
dev=\$(ls /dev/vd? | tail -1); mkdir -p /mnt/f4
rmmod hammer2 2>/dev/null; insmod /tmp/hammer2.ko || exit 1; dmesg -C; echo h2ring-start > /dev/kmsg
mount -t hammer2 ${OPTS:+-o $OPTS} \$dev@$LABEL /mnt/f4 || { echo "mount failed"; exit 1; }
cd /mnt/f4
mkdir -p tree/sub tree/log tree/prog; echo "made on linux" > tree/hello
P=/sys/module/hammer2/parameters; j=\$(cat \$P/comp_joined); a=\$(cat \$P/comp_again)
# a log goes on from its last save once it is past its first block
seq 1 20000 > tree/log/text; i=0; while [ \$i -lt 400 ]; do echo "line \$i of a log that is saved as it grows, \$((i * 7919 % 1000003))" >> tree/log/text; sync tree/log/text; i=\$((i+1)); done
# the background writer's blocks are not all tried again, so it is held off for the driver's own sync
sysctl -qw vm.dirty_background_bytes=1600000000 vm.dirty_bytes=2400000000; for b in /sys/class/bdi/hammer2-*/min_ratio; do echo 40 > \$b; done
find /usr/bin -maxdepth 1 -type f -size +64k -size -1024k | sort | head -300 | xargs cp -t tree/prog
i=0; while [ \$(cat \$P/comp_again) = \$a ] && [ \$i -lt 90 ]; do sleep 1; i=\$((i+1)); done
sync -f .; echo "joined \$((\$(cat \$P/comp_joined) - j)) again \$((\$(cat \$P/comp_again) - a)) after \$i s"
head -c 200000 /dev/urandom > tree/rand200k; head -c 1000000 /dev/zero > tree/zeros1m
head -c 50331648 /dev/urandom > tree/big; head -c 50331648 /dev/urandom > tree/cut
printf 'x%.0s' \$(seq 1 3000) > tree/sub/compressible; ln -s ../hello tree/sub/link; ln tree/hello tree/hard
mkdir tree/zlib; chmod 755 /tmp/hammer2; /tmp/hammer2 setcomp zlib tree/zlib; seq 1 60000 > tree/zlib/text; sync -f .
echo "zlib \$(/tmp/hammer2 stat tree/zlib/text | grep -c zlib) size \$(stat -c %s tree/zlib/text) kept \$((\$(stat -c %b tree/zlib/text) * 512))"
i=0; while [ \$i -lt 300 ]; do echo \$i > tree/sub/f\$i; i=\$((i+1)); done
find tree -type f | sort | xargs md5sum > /tmp/linux.md5; cp /tmp/linux.md5 tree/linux.md5
echo "written \$(find tree -type f | wc -l) files"
cd /; sync
if [ $TERM3 = 1 ]; then
	/tmp/hammer2 -s /mnt/f4 pfs-create ROOT > /dev/null 2>&1; mkdir -p /mnt/f4r
	mount -t hammer2 \$dev@ROOT /mnt/f4r || { echo "no ROOT"; exit 1; }
	chmod 755 /tmp/h2remote; /tmp/h2remote leaseadd /mnt/f4r || { echo "no row"; exit 1; }
	sync -f /mnt/f4r; echo "ROOT 3" > /sys/module/hammer2/parameters/lease_grant; echo "grant \$?"
	umount /mnt/f4r || exit 1
fi
umount /mnt/f4 || exit 1
mount -t hammer2 -o ro \$dev@$LABEL /mnt/f4 || exit 1
cd /mnt/f4 && md5sum -c --quiet tree/linux.md5 && echo "linux re-read: all match"; cd /; umount /mnt/f4
rmmod hammer2
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "debug_locks \$(awk '/debug_locks:/{print \$2}' /proc/lockdep_stats)"; echo "kmsg lines \$(dmesg | wc -l)"; dmesg | grep 'WARNING\|BUG\|UBSAN\|Oops\|blocked for more than'; dmesg | grep -c 'WARNING\|BUG\|UBSAN\|Oops\|blocked for more than' | sed 's/^/reports /'
GUEST
boot "$GUEST" "$GUEST_SSH" || { down "$GUEST" "$GUEST_SSH"; exit 2; }
scp -q -o ConnectTimeout=5 "$KO" "$W/linux-write.sh" "$W/h2remote" "$HAMMER2" "$GUEST_SSH:/tmp/" || { echo "f4: COULD-NOT-RUN: scp failed" >&2; down "$GUEST" "$GUEST_SSH"; exit 2; }
out=$($RUN "$GUEST_SSH" 'sh /tmp/linux-write.sh' 2>&1)
[ $? = 124 ] && { echo "  FAIL  the guest hung: the run exceeded ${H2_RUN_TIMEOUT:-$RUNSECS}s"; fail=$((fail + 1)); }
printf '%s\n' "$out" | sed 's/^/  linux   /'
printf '%s\n' "$out" | grep -q "linux re-read: all match" || fail=$((fail + 1))
printf '%s\n' "$out" | awk '/^zlib /{ok = $2 > 0 && $6 > 0 && $6 < $4} END{exit !ok}' && echo "  ok    a file stored under zlib is on the volume, smaller than its size" || {
	echo "  FAIL  no file on the volume is stored under zlib"; fail=$((fail + 1)); }
printf '%s\n' "$out" | awk '/^joined /{ok = $2 > 0 && $4 > 0} END{exit !ok}' && echo "  ok    LZ4 went on from earlier saves and tried blocks a second time" || {
	echo "  FAIL  LZ4 went on from no save, or tried no block a second time"; fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q "^debug_locks 1$" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "^kmsg lines [1-9]" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "^reports 0$" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q 'ring whole' && ! printf '%s\n' "$out" | grep -q 'ring COULD-NOT-READ' || ringcnr="$ringcnr linux-write"
down "$GUEST" "$GUEST_SSH"
"$FSCK" "$IMG" >/dev/null 2>&1 && echo "  ok    host fsck_hammer2 after linux" || { echo "  FAIL  host fsck_hammer2 after linux"; fail=$((fail + 1)); }
fsck_control "$IMG" || fail=$((fail + 1))
echo "  read  index blocks after linux, count and log2 of the size: $("$HAMMER2" -v show "$IMG" 2>/dev/null | sed -n 's/^ *indirect\.[0-9]* *[0-9a-f]*\([0-9a-f]\) .*/\1/p' | sort | uniq -c | tr -s ' \n' ' ')"
term_is "after linux" 3

# 2. DragonFly checks and writes. Its manifest is written off the volume
# and copied in, as Linux's is: the shell creates a redirect's file while
# find is still listing the directory, so a manifest written in place can
# list itself, with the sum of its own empty start, and fail its check.
cat > "$W/dfly.sh" <<GUEST
mkdir -p /mnt/f4; mount_hammer2 /dev/vbd1@$LABEL /mnt/f4 || { echo "mount failed"; exit 1; }
cd /mnt/f4
bad=0; n=0; while read sum path; do n=\$((n+1)); [ "\$(md5 -q "\$path")" = "\$sum" ] || bad=\$((bad+1)); done < tree/linux.md5
echo "dragonfly checked \$n files, \$bad mismatches"
[ "\$(cat tree/sub/link)" = "made on linux" ] && echo "symlink followed"
mkdir -p back/deep; echo "made on dragonfly" > back/hello; dd if=/dev/random of=back/rand300k bs=1000 count=300 2>/dev/null
i=0; while [ \$i -lt 200 ]; do echo \$i > back/deep/g\$i; i=\$((i+1)); done
mv tree/sub/f0 back/moved; rm tree/sub/f1
i=0; while [ \$i -lt 40 ]; do
	dd if=/dev/random of=tree/big bs=64k count=1 seek=\$((i * 19 + 3)) conv=notrunc 2>/dev/null || echo "big: write failed"
	dd if=/dev/random of=tree/big bs=4k count=1 seek=\$((i * 293 + 11)) conv=notrunc 2>/dev/null || echo "big: write failed"
	i=\$((i+1)); done
dd if=/dev/random of=tree/big bs=1m count=24 seek=48 conv=notrunc 2>/dev/null || echo "big: write failed"
dd if=/dev/random of=tree/big bs=64k count=1 seek=9000 conv=notrunc 2>/dev/null || echo "big: write failed"
truncate -s 21000001 tree/cut && mv tree/big back/big && mv tree/cut back/cut && echo "large files changed"
find back -type f | sort | xargs md5 -r | sed 's/ /  /' > /tmp/dfly.md5; cp /tmp/dfly.md5 back/dfly.md5; echo "dragonfly wrote \$(find back -type f | wc -l | tr -d ' ') files"
cd /; umount /mnt/f4; fsck_hammer2 /dev/vbd1 >/dev/null 2>&1 && echo "dragonfly fsck clean"
GUEST
boot "$DFLY" "$DFLY_SSH" || { down "$DFLY" "$DFLY_SSH"; exit 2; }
scp -q -o ConnectTimeout=5 "$W/dfly.sh" "$DFLY_SSH:/tmp/" || { echo "f4: COULD-NOT-RUN: scp failed" >&2; down "$DFLY" "$DFLY_SSH"; exit 2; }
out=$($RUN "$DFLY_SSH" 'sh /tmp/dfly.sh' 2>&1)
[ $? = 124 ] && { echo "  FAIL  the guest hung: the run exceeded ${H2_RUN_TIMEOUT:-$RUNSECS}s"; fail=$((fail + 1)); }
printf '%s\n' "$out" | sed 's/^/  dfly    /'
# The count is asserted with the verdict: "checked 0 files, 0 mismatches"
# is what an empty manifest or a mount that landed elsewhere prints.
printf '%s\n' "$out" | grep -q "checked [1-9][0-9]* files, 0 mismatches" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "symlink followed" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "large files changed" && ! printf '%s\n' "$out" | grep -q "write failed" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "dragonfly fsck clean" || fail=$((fail + 1))
down "$DFLY" "$DFLY_SSH"
term_is "after dragonfly" 3

# 3. Linux reads DragonFly's.
cat > "$W/linux-read.sh" <<GUEST
dev=\$(ls /dev/vd? | tail -1); mkdir -p /mnt/f4
rmmod hammer2 2>/dev/null; insmod /tmp/hammer2.ko || exit 1; dmesg -C; echo h2ring-start > /dev/kmsg
mount -t hammer2 -o ro \$dev@$LABEL /mnt/f4 || exit 1
cd /mnt/f4
md5sum -c --quiet back/dfly.md5 && echo "linux read dragonfly's \$(wc -l < back/dfly.md5) files: all match"
sed '/sub\/f0\$/d;/sub\/f1\$/d;/tree\/big\$/d;/tree\/cut\$/d' tree/linux.md5 | md5sum -c --quiet && echo "linux's own tree still matches"
[ -e tree/sub/f1 ] || echo "removed file is gone"
echo 3 > /proc/sys/vm/drop_caches; s=/sys/block/\${dev##*/}/stat; a=\$(awk '{print \$3}' \$s)
i=0; while [ \$i -lt 100 ]; do dd if=back/cut bs=4096 skip=\$((i * 16 + i * 7 % 16)) count=1 2>/dev/null; i=\$((i+1)); done | wc -c
echo "100 pages took \$(((\$(awk '{print \$3}' \$s) - a) / 2)) KiB"
cd /; umount /mnt/f4
rmmod hammer2
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "debug_locks \$(awk '/debug_locks:/{print \$2}' /proc/lockdep_stats)"; echo "kmsg lines \$(dmesg | wc -l)"; dmesg | grep 'WARNING\|BUG\|UBSAN\|Oops\|blocked for more than'; dmesg | grep -c 'WARNING\|BUG\|UBSAN\|Oops\|blocked for more than' | sed 's/^/reports /'
GUEST
boot "$GUEST" "$GUEST_SSH" || { down "$GUEST" "$GUEST_SSH"; exit 2; }
scp -q -o ConnectTimeout=5 "$KO" "$W/linux-read.sh" "$GUEST_SSH:/tmp/" || { echo "f4: COULD-NOT-RUN: scp failed" >&2; down "$GUEST" "$GUEST_SSH"; exit 2; }
out=$($RUN "$GUEST_SSH" 'sh /tmp/linux-read.sh' 2>&1)
[ $? = 124 ] && { echo "  FAIL  the guest hung: the run exceeded ${H2_RUN_TIMEOUT:-$RUNSECS}s"; fail=$((fail + 1)); }
printf '%s\n' "$out" | sed 's/^/  linux   /'
printf '%s\n' "$out" | grep -q "files: all match" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "own tree still matches" || fail=$((fail + 1))
k=$(printf '%s\n' "$out" | sed -n 's/^100 pages took \([0-9]*\) KiB$/\1/p'); k=${k:--1}
case ",$OPTS," in
*,pagesums,*) [ "$k" -ge 400 ] && [ "$k" -lt 2048 ] ;;
*) [ "$k" -ge 6144 ] ;;
esac && echo "  ok    100 pages read alone took $k KiB" || { echo "  FAIL  100 pages read alone took $k KiB"; fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q "^debug_locks 1$" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "^kmsg lines [1-9]" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q "^reports 0$" || fail=$((fail + 1))
printf '%s\n' "$out" | grep -q 'ring whole' && ! printf '%s\n' "$out" | grep -q 'ring COULD-NOT-READ' || ringcnr="$ringcnr linux-read"
down "$GUEST" "$GUEST_SSH"
term_is "after the last read" 3
"$FSCK" "$IMG" >/dev/null 2>&1 && echo "  ok    host fsck_hammer2 after dragonfly" || { echo "  FAIL  host fsck_hammer2 after dragonfly"; fail=$((fail + 1)); }

make -s clean >/dev/null 2>&1
echo "f4: both directions on $IMG, $fail failure(s)"
[ -z "$ringcnr" ] || { echo "f4: COULD-NOT-READ: the guest's kernel ring lost its start marker:$ringcnr" >&2; exit 2; }
[ $fail = 0 ] || exit 1

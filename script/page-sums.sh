#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# A volume mounted with pagesums keeps a sum for each 4 KiB of a block, so that
# a cold read of one page reads and checks that page alone.
#
#   alone    a page of each of 100 blocks is read cold by read(2), and three of
#            each through a mapping advised to be read at random: each must be
#            the file's, and the disk may give less than 2 MiB for it.  Of a file
#            written without the option they must read 6 MiB or more, which
#            shows that the count sees the difference.
#   damaged  each of the sixteen pages of a block is damaged on the disk in
#            turn, and every page is read cold by itself: the damaged one must
#            fail, and the other fifteen must be the file's.
#   older    a module without the sums (H2_KO_OLD) reads the file whole, writes
#            a page into each of 64 blocks and leaves the old sums beside the
#            new check codes: every page must read as written here after it.
#   again    the same writes by this module without the option.
#   fsx      fsx in calls of a page at most, beside a loop that syncs and drops
#            the cache: every seed must pass.
#
# Control: the module that takes any sum for right returns the damaged page.
#
# H2_KO and H2_KO_OLD name modules for the guest's kernel, H2_FSX an fsx binary.
# Needs one guest; exits 2 without it, 1 on a failed check.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-}; OLD=${H2_KO_OLD:-}; FSX=${H2_FSX:-$HOME/Projects/forks/xfstests-dev/ltp/fsx}
[ -f "$KO" ] && [ -f "$OLD" ] && [ -x "$FSX" ] || { echo "COULD-NOT-RUN: H2_KO, H2_KO_OLD or H2_FSX names no file"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/page-sums.img
TOOLS=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$TOOLS/newfs_hammer2}; FSCK=${H2_FSCK:-$TOOLS/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W" "$IMG"' EXIT
nc=0 nf=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eqx -- "$2" "$W/out" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i + 1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
void() { echo "page-sums: COULD-NOT-RUN: $1" >&2; down; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
rm -f "$IMG"; truncate -s 4G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i + 1)); [ $i -ge 60 ] && void "no ssh"; done
virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2sums >/dev/null 2>&1 || void "attach"
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$OLD" "$GUEST_SSH:/tmp/h2old.ko" && scp -q "$FSX" "$GUEST_SSH:/tmp/fsx" || void "copy"
echo "page-sums: module $(sha256sum "$KO" | cut -c1-16), older $(sha256sum "$OLD" | cut -c1-16)"

timeout 1800 $SSH "$GUEST_SSH" sh -s <<'E2' > "$W/out" 2>&1; r=$?
l=/dev/disk/by-id/virtio-h2sums; n=0; until [ -b $l ] || [ $n -ge 30 ]; do sleep 1; n=$((n + 1)); done
d=$(readlink -f $l); echo never > /sys/kernel/mm/transparent_hugepage/enabled	# khugepaged reads a mapped file whole
m=/mnt/h2s; r=/dev/shm/h2sums; mkdir -p $m; dmesg -C; echo h2ring-start > /dev/kmsg
on() { insmod $1 && mount -t hammer2 $2 $d@ROOT $m || { echo "no mount with $1 $2"; exit 9; }; }
off() { umount $m && rmmod hammer2 || { echo "no unmount"; exit 9; }; }
cold() { sync; echo 3 > /proc/sys/vm/drop_caches; }
page() { dd if=$1 bs=4096 skip=$2 count=1 2> /dev/null | sha1sum; }
KiB() { echo $(($(awk '{print $3}' /sys/block/${d##*/}/stat) / 2)); }
# a page of each of 100 blocks, another place in each: what was read, what was wrong
hundred() {	# file, what
	cold; a=$(KiB) b=0 k=0
	while [ $k -lt 100 ]; do p=$((k * 16 + k * 7 % 16)); [ "$(page $m/$1 $p)" = "$(page $r $p)" ] || b=$((b + 1)); k=$((k + 1)); done
	echo "$2 reads took $(($(KiB) - a)) KiB, wrong $b"
	cold; a=$(KiB) c= k=0	# three pages of each, so that two find another one cached
	while [ $k -lt 300 ]; do c="$c -c 'mread -v $(((k % 100 * 16 + k * 7 % 16) * 4096)) 4096'"; k=$((k + 1)); done
	eval "xfs_io -r -c 'mmap -r 0 8388608' -c 'madvise -r' $c $m/$1" > /tmp/h2s.m; a=$(($(KiB) - a))
	eval "xfs_io -r -c 'mmap -r 0 8388608' $c $r" | cmp -s - /tmp/h2s.m; echo "$2 faults took $a KiB, differ $? in $(wc -l < /tmp/h2s.m) lines"
}
same() { cold; cmp -s $r $m/f; echo "$1 whole $?"; cold; b=0 k=0
	while [ $k -lt 128 ]; do for p in 0 3 9; do cold; [ "$(page $m/f $((k * 16 + p)))" = "$(page $r $((k * 16 + p)))" ] || b=$((b + 1)); done; k=$((k + 1)); done
	echo "$1 pages wrong $b"; }
change() { k=0; while [ $k -lt 64 ]; do head -c 4096 /dev/urandom > /tmp/h2s.p
	for o in $r $m/f; do dd if=/tmp/h2s.p of=$o bs=4096 seek=$((k * 16 + 3)) conv=notrunc 2> /dev/null; done; k=$((k + 1)); done; }

head -c 8388608 /dev/urandom > $r
on /tmp/h2.ko "-o pagesums"; cp $r $m/f; off
on /tmp/h2.ko ""; head -c 8388608 /dev/urandom > $r.2; cp $r.2 $m/plain; off
on /tmp/h2.ko ""; hundred f "with sums"; mv $r $r.1; mv $r.2 $r; hundred plain "without sums"; rm $r; mv $r.1 $r
same "with sums"
# the 64 KiB blocks FIEMAP counts in, from the volume's start
set -- $(filefrag -v $m/f | awk -F'[ :.]+' '$2 == 0 || ($2 ~ /^[0-9]+$/ && $3 <= 5) {print $3, $5}' | tail -n 1); at=$((($2 + 5 - $1) * 65536))
off; q=0 good=0 fail=0 lies=0
dd if=$d bs=65536 skip=$((at / 65536)) count=1 2> /dev/null | cmp -s -n 65536 - $r 0 $((5 * 65536)); echo "the block found $?"
while [ $q -lt 16 ]; do
	dd if=/dev/urandom of=$d bs=4096 seek=$((at / 4096 + q)) count=1 conv=notrunc,fsync 2> /dev/null
	on /tmp/h2.ko ""; p=0
	while [ $p -lt 16 ]; do cold
		if dd if=$m/f of=/tmp/h2s.p bs=4096 skip=$((80 + p)) count=1 2> /dev/null; then
			[ "$(sha1sum < /tmp/h2s.p)" = "$(page $r $((80 + p)))" ] && good=$((good + 1)) || lies=$((lies + 1))
		else [ $p = $q ] && fail=$((fail + 1)); fi; p=$((p + 1)); done
	off; dd if=$r of=$d bs=4096 skip=$((80 + q)) seek=$((at / 4096 + q)) count=1 conv=notrunc,fsync 2> /dev/null; q=$((q + 1))
done
echo "damaged pages refused $fail, the others right $good, wrong bytes returned $lies"
on /tmp/h2old.ko ""; cold; cmp -s $r $m/f; echo "an older module reads it $?"; change; off
on /tmp/h2.ko ""; same "after an older module"; off
on /tmp/h2.ko "-o pagesums"; cp $r $m/f; off; on /tmp/h2.ko ""; change; off
on /tmp/h2.ko ""; same "written again without them"; off
on /tmp/h2.ko "-o pagesums"; (while :; do sync; echo 3 > /proc/sys/vm/drop_caches; sleep 0.2; done) & bg=$!
n=0 b=0; for s in 1 2 3 4; do n=$((n + 1)); timeout 300 /tmp/fsx -q -S $s -N 20000 -l 2097152 -o 4096 $m/x$s > /tmp/fsx.$s 2>&1 || { b=$((b + 1)); tail -n 4 /tmp/fsx.$s; }; done
kill $bg; wait $bg 2> /dev/null; echo "fsx ran $n seeds, $b failed"; off
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
echo "log $(dmesg | grep -c 'WARNING:\|BUG:\|Oops\|cut here\|INFO: task\|circular')"
E2
sed 's/^/  guest /' "$W/out"
[ $r = 0 ] || void "the guest's part ended $r"
down
# a count of KiB within bounds, and nothing wrong
took() {	# description, line, least, most, end of the line
	nc=$((nc + 1)); v=$(sed -n "s/^$2 took \([0-9]*\) KiB, $5\$/\1/p" "$W/out")
	[ "${v:--1}" -ge $3 ] && [ "${v:--1}" -le $4 ] && echo "  ok    $1 ($v KiB)" || { echo "  FAIL  $1: ${v:-no right reading} KiB, expected $3 to $4"; nf=$((nf + 1)); }
}
took "100 single pages are read alone" "with sums reads" 400 2047 "wrong 0"
took "and so they are through a mapping" "with sums faults" 400 2047 "differ 0 in 76800 lines"
took "without sums their blocks are read" "without sums reads" 6144 20000 "wrong 0"
took "and so they are through a mapping" "without sums faults" 6144 20000 "differ 0 in 76800 lines"
want "the file is whole" 'with sums whole 0'
want "every page read by itself is the file's" 'with sums pages wrong 0'
want "the block to damage was found" 'the block found 0'
want "a damaged page is refused and the fifteen beside it are read" 'damaged pages refused 16, the others right 240, wrong bytes returned 0'
want "a module without sums reads the file" 'an older module reads it 0'
for w in "after an older module" "written again without them"; do
	want "$w the file is whole" "$w whole 0"; want "$w every page is as written" "$w pages wrong 0"
done
want "every fsx seed passed" 'fsx ran 4 seeds, 0 failed'
grep -qx 'ring whole' "$W/out" || void "the guest's kernel ring lost its start marker"
want "lockdep is still on" 'debug_locks (1|none)'
want "the log is clean" 'log 0'
"$FSCK" "$IMG" > "$W/fsck" 2>&1; nc=$((nc + 1))
[ $? = 0 ] && ! grep -qi 'bad \|fail' "$W/fsck" && echo "  ok    fsck_hammer2 is clean" || { echo "  FAIL  fsck_hammer2: $(tail -n 2 "$W/fsck")"; nf=$((nf + 1)); }
echo "page-sums: $nc check(s), $nf failed"
[ $nf = 0 ]

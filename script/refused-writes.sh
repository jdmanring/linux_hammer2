#!/bin/sh
# Whether a file keeps its bytes where the driver changes how it stores them,
# and whether a change the allocator refuses is told and made later.
#
# One 4 GiB volume, ROOT mounted, three parts:
#
#   grow     files of 100 bytes, stored in their inodes, grown to 5000 by
#            truncate and by fallocate, with and without a thread starting
#            writeback on each (test/grow-race.c). Every file keeps its
#            first 100 bytes.
#   share    a file with no check codes is written in place, so it must not
#            take a block another file holds; one written in emergency mode,
#            and one whose old blocks have another size, must read back what
#            was written; and an ordinary copy still takes no space.
#   refuse   the allocator refuses (fail_alloc_after) a truncation, a sync's
#            inserts and removes, zeros over bytes, and a small file's
#            growth. Each is told, and once the refusals stop the next sync
#            makes the change: no old bytes come back and no new file is
#            lost.
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's kernel.
# Control: a module from before the changes, which loses files in the first
# part, corrupts them in the second and fails six checks of the third.
# Needs the fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/linux_hammer2-data/fixtures}
IA=$FIX/refused-writes.img
NEWFS=${H2_NEWFS:-$HOME/Projects/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$(dirname "$NEWFS")/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
X=$(mktemp) || exit 2
G=$(mktemp) || exit 2
trap 'rm -f "$T" "$X" "$G"' EXIT
cc -static -O2 -I"$(dirname "$0")/../src/sys/fs/hammer2" -o "$X" \
    "$(dirname "$0")/../test/hammer2-ioctl-exercise.c" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: the exerciser did not build"; exit 2; }
cc -static -O2 -pthread -o "$G" "$(dirname "$0")/../test/grow-race.c" ||
    { echo "COULD-NOT-RUN: grow-race does not build"; exit 2; }
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
rm -f "$IA"; truncate -s 4G "$IA" && "$NEWFS" -L ROOT "$IA" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IA" vdb --targetbus virtio >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$X" "$GUEST_SSH:/tmp/h2ioctl" && scp -q "$G" "$GUEST_SSH:/tmp/growrace" ||
    { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "refused-writes: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 900 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
P=/sys/module/hammer2/parameters; R=/mnt/r; D=/dev/vdb@ROOT
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
[ -w $P/fail_alloc_after ] || { echo "no fail_alloc_after"; rmmod hammer2; exit 9; }
chmod 755 /tmp/h2ioctl /tmp/growrace; mkdir -p $R
mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }
cold() { sync; echo 3 > /proc/sys/vm/drop_caches; }
remount() { umount $R && mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }; }
same() { [ "$2" = "$3" ] && echo "$1: as expected" || echo "$1: $2, expected $3"; }
sum() { sha256sum < $1 2>/dev/null | cut -c1-16; }

mkdir $R/g0 $R/g1 $R/g2 $R/g3
/tmp/growrace $R/g0 5000 truncate 0; /tmp/growrace $R/g1 5000 fallocate 0
/tmp/growrace $R/g2 5000 truncate 1; /tmp/growrace $R/g3 5000 fallocate 1

rnd() { head -c 1048576 /dev/urandom > /tmp/$1; }
over() { dd if=/tmp/$1 of=$2 bs=64k conv=notrunc 2>/dev/null || echo "write of $2 failed"; }
used() { sync; sync; df -k --output=used $R | tail -n 1; }
nocheck() { : > $1; /tmp/h2ioctl -a $1 check 0; }
for f in p q r s t u; do rnd $f; done
nocheck $R/b1; cat /tmp/q >> $R/b1; cold; cat /tmp/p > $R/a1; sync
over p $R/b1; cold; same "share no check over its own blocks" "$(sum $R/b1)" "$(sum /tmp/p)"
cat /tmp/r > $R/a2; sync; nocheck $R/b2; cat /tmp/r >> $R/b2; cold; remount
over s $R/b2; cold; same "share no check beside its twin" "$(sum $R/a2)" "$(sum /tmp/r)"
same "share no check rewritten" "$(sum $R/b2)" "$(sum /tmp/s)"
cat /tmp/t > $R/c3; cold; cat /tmp/u > $R/a3; sync
hammer2 -s $R emergency-mode-enable $R >/dev/null; echo "share emergency on $?"
over u $R/c3; sync; hammer2 -s $R emergency-mode-disable $R >/dev/null; echo "share emergency off $?"
cold; same "share emergency mode" "$(sum $R/c3)" "$(sum /tmp/u)"
a=$(used); cat /tmp/u > $R/b4; b=$(used); echo "share copy took $((b - a)) KiB"
yes compress | head -c 1048576 > $R/d4; cold; a=$(used); over u $R/d4; b=$(used)
echo "share smaller blocks took $((b - a)) KiB"; cold
same "share smaller blocks" "$(sum $R/d4)" "$(sum /tmp/u)"

refuse() { echo 1 > $P/fail_alloc_after; }
allow() { echo 0 > $P/fail_alloc_after; }
x() { head -c $1 /dev/zero | tr '\0' x; }
nx() { tr -cd x < $1 | wc -c; }
files() { set -- $(stat -f -c '%c %d' $R); echo $(($1 - $2)); }
eight="1 2 3 4 5 6 7 8"
x 1048576 > $R/t1; cold; refuse; truncate -s 4096 $R/t1 2>/dev/null; echo "refuse truncate rc $?"; allow
truncate -s 1048576 $R/t1; cold; same "refuse truncate then grow" "$(nx $R/t1)" 4096
x 1048576 > $R/t2; cold; refuse; truncate -s 4096 $R/t2 2>/dev/null
sync -f $R/t2 2>/dev/null; echo "refuse truncate syncfs rc $?"; allow; cold; remount
same "refuse truncate size after a remount" "$(stat -c %s $R/t2)" 4096
x 1048576 > $R/t3; cold; refuse; truncate -s 4096 $R/t3 2>/dev/null
echo 3 > /proc/sys/vm/drop_caches; sync; allow; cold
same "refuse truncate size after an eviction" "$(stat -c %s $R/t3)" 4096
truncate -s 1048576 $R/t3; cold; same "refuse truncate evicted then grown" "$(nx $R/t3)" 4096
mkdir $R/d5; cold; for i in $eight; do : > $R/d5/n$i; done; refuse
sync -f $R 2>/dev/null; echo "refuse insert syncfs rc $?"; allow; cold; remount
same "refuse insert files after a remount" "$(stat -c %i $R/d5/n* 2>/dev/null | sort -u | grep -c .)" 8
mkdir $R/d6; for i in $eight; do echo bye > $R/d6/n$i; done; cold; a=$(files); rm $R/d6/n*; refuse
sync -f $R 2>/dev/null; echo "refuse remove syncfs rc $?"; allow; cold; remount
same "refuse remove inodes after a remount" "$((a - $(files)))" 8
x 65536 > $R/t7; cold; refuse; dd if=/dev/zero of=$R/t7 bs=64k count=1 conv=notrunc,fsync 2>/dev/null
echo "refuse zeros rc $?"; allow
x 100 > $R/t8; cold; refuse; x 5000 >> $R/t8 2>/dev/null; echo "refuse small growth rc $?"; allow
cold; same "refuse small growth bytes" "$(nx $R/t8)" "$(stat -c %s $R/t8)"

umount $R; echo "umount $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING: .* at ") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") ubsan $(dmesg | grep -c "UBSAN") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed|no fail_alloc_after)$' "$T") && {
	echo "refused-writes: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
for how in truncate fallocate; do for w in 0 1; do
	want "grow: $how with $w writer(s) keeps every file" "guest $how with $w writer\(s\): 0 of 5000 files"
done; done
for c in "no check over its own blocks" "no check beside its twin" "no check rewritten" "emergency mode" "smaller blocks"; do
	want "share: $c reads back" "guest share $c: as expected"
done
want "share: emergency mode was on" 'guest share emergency on 0$'
want "share: a copy takes no space" 'guest share copy took -?[0-9]{1,2} KiB$'
want "share: nor over smaller blocks" 'guest share smaller blocks took -?[0-9]{1,2} KiB$'
want "refuse: the truncation is told" 'guest refuse truncate rc [1-9]'
want "refuse: and by the sync" 'guest refuse truncate syncfs rc [1-9]'
want "refuse: the insert is told" 'guest refuse insert syncfs rc [1-9]'
want "refuse: the remove is told" 'guest refuse remove syncfs rc [1-9]'
want "refuse: the zeros are told" 'guest refuse zeros rc [1-9]'
want "refuse: the growth is told" 'guest refuse small growth rc [1-9]'
for c in "truncate then grow" "truncate size after a remount" "truncate size after an eviction" \
    "truncate evicted then grown" "insert files after a remount" "remove inodes after a remount" "small growth bytes"; do
	want "refuse: $c" "guest refuse $c: as expected"
done
want "the volume unmounts" 'guest umount 0$'
want "the module unloads" 'guest rmmod 0$'
"$FSCK" "$IA" >/dev/null 2>&1; echo "  host fsck $?" | tee -a "$T"
want "the volume checks clean" 'host fsck 0$'
echo "refused-writes: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "refused-writes: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, UBSAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 ubsan 0 cut 0$'
[ $nf = 0 ] || exit 1
exit 0

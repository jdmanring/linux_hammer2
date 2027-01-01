#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a file keeps its bytes where the driver changes how it stores them,
# and whether a change the allocator refuses is told and made later.
#
# One 4 GiB volume, ROOT mounted, four parts:
#
#   grow     files of 100 bytes, stored in their inodes, grown to 5000 by
#            truncate and by fallocate, with and without a thread starting
#            writeback on each (test/grow-race.c). Every file keeps its
#            first 100 bytes. A file of one page whose writeback is held
#            after its size is read (wsize_hold_ms) is appended to and
#            synced inside the hold, and reads back whole.
#   share    a file with no check codes is written in place, so it must not
#            take a block another file holds; one written in emergency mode,
#            and one rewritten there after a remount while another file
#            holds its blocks, which must leave the other file as it was,
#            and one whose old blocks have another size, must read back what
#            was written; and an ordinary copy still takes no space. The
#            setting changed inside one block's write (check_hold_ms) leaves
#            the block as it was named, and the file it would have shared
#            with keeps its bytes when the block is written again.
#            A rewrite in emergency mode with every allocation refused
#            fails and leaves the file it shared with alone. A truncation
#            beside a store through a mapping (blockdirty_hold_ms) leaves
#            no folio past the new end, and one into a block that cannot
#            be read fails with the size unchanged, as does a growth past
#            one, also when it is asked again.
#            A symbolic link's target, a small file as it is, lands in a
#            page folio and takes no lock under the directory's. The link
#            is made a level down: an inode lock's lockdep class is its
#            level, and the files that are read sit at that one.
#            A directory, a file and a link made with no memory for the
#            inode the VFS keeps (failslab, in hammer2_igetv() alone, where
#            the kernel has it) are refused and leave no name.
#            A file refused its name and a link refused its target are
#            held with the directory locked (noname_hold_ms) while a sync
#            starts, and both must end: the inode that got no name was let
#            go under that lock, which the syncer waits for with the inode
#            still on its queue.
#   gone     the disk answers every request with an error while a program
#            holds a file open whose inode's block is no longer cached: its
#            save is told and nothing faults. So is a save past the end
#            of what a file's inode indexes when the index block fails its
#            check code. An index block kept in memory for the changes below
#            it is let go from the page cache, and the disk then answers an
#            error for it, or other bytes, or nothing at all: the sync and
#            the unmount end, and damage read is not written on under a new
#            check code.
#   refuse   the allocator refuses (fail_alloc_after) a truncation, a sync's
#            inserts and removes, zeros over bytes, and a small file's
#            growth. Each is told, and once the refusals stop the next sync
#            makes the change: no old bytes come back and no new file is
#            lost. With more inodes unwritten than the limit at which a call
#            waits for the syncer, a removal still returns. A PFS whose delete
#            was refused is deleted when the delete is asked again.
#   each     twenty-one calls that change a name, a size or a link count, each in
#            directories of its own, with the k-th allocation of the call and
#            its sync refused, alone and with every one after it, k from 1 to
#            12. A call that failed has changed nothing, one that did not has
#            done what it does unrefused, and a remount finds what the call
#            left in memory.
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's kernel.
# Control: a module from before the changes, which loses files in the first
# part, corrupts them in the second, fails six checks of the third, and in the
# last loses renamed files and keeps the link counts of refused calls. One
# from before the symbolic link's fix cuts a long target at 512 bytes, and
# one with the wait's way out removed leaves the removal waiting until it is
# killed. One that reads the check setting a second time in a block's write
# fails the first of the two checks on the changed setting.
# Needs the fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IA=$FIX/refused-writes.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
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
timeout 3000 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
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
far=$(printf 'far%03000d' 9); mkdir $R/ls
( i=0; while [ $i -lt 300 ]; do ln -s $far $R/ls/$i; i=$((i + 1)); done ) & w=$!
while kill -0 $w 2>/dev/null; do sync; done; wait $w; cold; remount
echo "links beside syncs: $(for f in $R/ls/*; do readlink $f; done | grep -c "^$far\$") of 300 read whole"; rm -r $R/ls
head -c 8192 /dev/urandom > /tmp/z; cold; head -c 4096 /tmp/z > $R/z1
[ -w $P/wsize_hold_ms ] && echo 3000 > $P/wsize_hold_ms; sync -f $R & j=$!; sleep 1
h=$(dmesg | grep -c 'write size held'); [ -w $P/wsize_hold_ms ] && echo 0 > $P/wsize_hold_ms; e=$(dmesg | grep -c 'write size hold ended')
dd if=/tmp/z of=$R/z1 bs=4096 skip=1 seek=1 conv=notrunc,fsync 2>/dev/null; echo "grow append rc $?"; wait $j; cold; remount
same "grow appended inside a writeback" "held $h ended $e $(sum $R/z1)" "held 1 ended 0 $(sum /tmp/z)"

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
rnd v; rnd w; cat /tmp/v > $R/a5; sync; nocheck $R/b5; cold
[ -w $P/check_hold_ms ] && echo 3000 > $P/check_hold_ms; cat /tmp/v >> $R/b5; sync -f $R & j=$!; sleep 1
h=$(dmesg | grep -c 'block check held'); /tmp/h2ioctl -a $R/b5 check 3; e=$(dmesg | grep -c 'block check hold ended')
[ -w $P/check_hold_ms ] && echo 0 > $P/check_hold_ms; wait $j; cold; remount
over w $R/b5; cold
same "share check changed in a write" "held $h ended $e $(sum $R/a5)" "held 1 ended 0 $(sum /tmp/v)"
same "share check changed rewritten" "$(sum $R/b5)" "$(sum /tmp/w)"
rnd x; rnd y; cat /tmp/x > $R/a6; a=$(used); cat /tmp/x > $R/b6; b=$(used); cold; remount
hammer2 -s $R emergency-mode-enable $R >/dev/null; over y $R/b6; sync
hammer2 -s $R emergency-mode-disable $R >/dev/null; cold
same "share emergency beside its twin" "took $(( (b - a) / 512 )) on $(dmesg | grep -c 'Emergency mode enabled') $(sum $R/a6)" "took 0 on 2 $(sum /tmp/x)"
same "share emergency rewritten" "$(sum $R/b6)" "$(sum /tmp/y)"
rnd z; cat /tmp/x > $R/a7; cat /tmp/x > $R/b7; cold; remount
hammer2 -s $R emergency-mode-enable $R >/dev/null; echo 1 > $P/fail_alloc_seen; echo 1 > $P/fail_alloc_after
over z $R/b7; sync -f $R 2>/dev/null; s=$?; echo 0 > $P/fail_alloc_after; echo 0 > $P/fail_alloc_seen
hammer2 -s $R emergency-mode-disable $R >/dev/null; cold; remount
same "share emergency refused beside its twin" "sync $((s > 0)) $(sum $R/a7)" "sync 1 $(sum /tmp/x)"
# the option does what the mode set by the utility does: an inode is written where it lies
echo e > $R/em; i=$(printf '"0x%016x"' $(stat -c %i $R/em)); umount $R
place() { hammer2 show /dev/vdb 2>/dev/null | awk -v n="$i" '$1 ~ /^inode\./ { at = $2 } $1 == "filename" && $2 == n { print at; exit }'; }
a=$(place); mount -t hammer2 -o emerg $D $R || { echo "mount failed"; exit 9; }; chmod 600 $R/em; umount $R; b=$(place)
mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }; chmod 640 $R/em; umount $R; c=$(place); mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }
echo "emerg option: at ${a:-none} then $b, without it $c"
same "emerg option writes an inode in its place" "$([ -n "$a" ] && [ "$a" = "$b" ]; echo $?) $([ "$b" != "$c" ]; echo $?) $(stat -c %a $R/em)" "0 0 640"
head -c 114688 /dev/zero | tr '\0' x > $R/m8; cold; remount	# a whole last block is cached in one folio, and has no others to dirty
[ -w $P/blockdirty_hold_ms ] && echo 3000 > $P/blockdirty_hold_ms
( xfs_io -c "mmap -rw 0 131072" -c "mwrite -S 0x5a 69632 1" $R/m8 >/dev/null ) 2>/dev/null & w=$!; sleep 1
truncate -s 4096 $R/m8; wait $w 2>/dev/null; [ -w $P/blockdirty_hold_ms ] && echo 0 > $P/blockdirty_hold_ms
same "truncate beside a mapped store" "held $(dmesg | grep -c 'block dirty held') block past the end $(xfs_io -r -c 'mmap -r 0 131072' -c mincore $R/m8 | awk -F'[(:)]' '$2 + $3 > 65536 { n += ($2 + $3 - ($2 > 65536 ? $2 : 65536)) / 4096 } END { print n + 0 }')" "held 2 block past the end 0"
spoil() {	# <file> <bytes>: a file whose second block fails its check code
head -c $2 /dev/urandom > $1; cold
o=$(xfs_io -r -c 'fiemap -e -v' $1 | awk -v s=137 '{ gsub(/[\[\]:]/, "", $2); split($2, f, "\\.\\."); split($3, p, "\\.\\."); if ($1 ~ /^[0-9]+:$/ && f[1] <= s && s <= f[2]) print p[1] + s - f[1] }')
umount $R; dd if=/dev/urandom of=/dev/vdb bs=512 seek=${o:-x} count=1 conv=notrunc oflag=direct 2>/dev/null
mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }
}
spoil $R/t9 196608
truncate -s 70000 $R/t9 2>/dev/null; s=$?; a=$(stat -c %s $R/t9); cold; remount; b=$(stat -c %s $R/t9); rm -f $R/t9; cold
same "truncate into a block that cannot be read" "rc $((s > 0)) size $a then $b" "rc 1 size 196608 then 196608"
spoil $R/t10 100000
truncate -s 300000 $R/t10 2>/dev/null; s=$?; a=$(stat -c %s $R/t10); truncate -s 300000 $R/t10 2>/dev/null; t=$?; cold; remount
same "grow past a block that cannot be read" "rc $((s > 0)) again $((t > 0)) size $a then $(stat -c %s $R/t10)" "rc 1 again 1 size 100000 then 100000"
rm -f $R/t10; cold
# a file of half a block or less is cached in pages, a link's target among them
mkdir $R/dl; cold; cat $R/m8 > /dev/null
ln -s a-target-in-a-page-folio $R/dl/l9 2>/dev/null; s=$?
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
same "symlink in a page folio" "rc $s target $(readlink $R/dl/l9) circular $(dmesg | grep -c circular)" "rc 0 target a-target-in-a-page-folio circular 0"
f=/sys/kernel/debug/failslab
if [ -w $f/probability ]; then
	mkdir $R/nm; r=0; g=0; ls $R/nm
	a=$(awk '$3 == "hammer2_igetv" { print $1 }' /proc/kallsyms)
	b=$(awk -v a="$a" '$4 == "[hammer2]" && $1 > a { print $1 }' /proc/kallsyms | sort | head -n 1)
	echo 0x$a > $f/require-start; echo 0x$b > $f/require-end
	echo N > $f/ignore-gfp-wait; echo Y > $f/task-filter; echo 0 > $f/verbose; echo 1000 > $f/times; echo 100 > $f/probability
	for c in "mkdir $R/nm/d" "touch $R/nm/f" "ln -s target $R/nm/l"; do
		sh -c "echo 1 > /proc/self/make-it-fail; exec $c" 2>/dev/null || r=$((r + 1)); done
	echo 0 > $f/probability; a=$(cat $f/times); echo N > $f/task-filter; echo Y > $f/ignore-gfp-wait
	echo 0 > $f/require-start; echo 0xffffffffffffffff > $f/require-end
	n=$(ls $R/nm | wc -l)
	for c in "mkdir $R/nm/d" "touch $R/nm/f" "ln -s target $R/nm/l"; do $c 2>/dev/null && g=$((g + 1)); done; remount
	same "creations with no memory for the inode" "refused $r failed $((a < 1000)) names $n again $g after a remount $(ls $R/nm | wc -l)" "refused 3 failed 1 names 0 again 3 after a remount 3"
else
	echo "creations with no memory for the inode: no fault injection on this kernel"
fi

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
hammer2 -s $R pfs-create PD > /dev/null 2>&1; echo "refuse pfs made $?"; cold; refuse
hammer2 -s $R pfs-delete PD > /dev/null 2>&1; a=$?; allow; hammer2 -s $R pfs-delete PX > /dev/null 2>&1; x=$?; hammer2 -s $R pfs-delete PD > /dev/null 2>&1
echo "refuse pfs-delete rc $a other $x again $?"; cold; remount
echo "refuse pfs after a remount $(hammer2 -s $R pfs-list 2>/dev/null | grep -cw PD)"
echo 0 > $P/dedup_enable; for k in 1 2 3 4 5 6; do x 100 > $R/s$k; done; cold; bad=0; r=0
for k in 1 2 3 4 5 6; do
	echo 1 > $P/fail_alloc_seen; echo 1 > $P/fail_alloc_count; echo $k > $P/fail_alloc_after
	x 5000 | tr x y 2>/dev/null >> $R/s$k; rc=$?; sync -f $R 2>/dev/null; s=$?
	echo 0 > $P/fail_alloc_after; echo 0 > $P/fail_alloc_count; sync; eval rc$k=$rc s$k=$s
done; cold; remount
for k in 1 2 3 4 5 6; do
	eval rc=\$rc$k s=\$s$k; set -- $(stat -c %s $R/s$k) $(nx $R/s$k) $(tr -cd y < $R/s$k | wc -c)
	echo "refuse step $k rc $rc sync $s size $1 x $2 y $3"; [ $rc = 0 ] || r=$((r + 1))
	case "$1 $2 $3" in "5100 100 5000") ;; "100 100 0") [ $rc != 0 ] || bad=$((bad + 1));;
	"5100 100 0") [ $s != 0 ] || bad=$((bad + 1));; *) bad=$((bad + 1));; esac
done; echo 1 > $P/dedup_enable
same "refuse step bytes" $bad 0; echo "refuse step refused at the write $r"
lim=$(cat $P/limit_dirty_inodes 2>/dev/null); mkdir $R/d9; cold; for i in $eight 9 10 11 12 13 14 15 16; do : > $R/d9/n$i; done
echo 8 > $P/limit_dirty_inodes 2>/dev/null; echo "refuse limit $(cat $P/limit_dirty_inodes 2>/dev/null)"; refuse; sync -f $R 2>/dev/null
timeout 30 rm -f $R/d9/n1 2>/dev/null; s=$?; allow; n=16; [ $s = 0 ] && n=15
[ $s = 124 ] && echo "refuse removal past the limit waited until it was killed" || echo "refuse removal past the limit returned $s"
echo ${lim:-100} > $P/limit_dirty_inodes 2>/dev/null; cold; remount
same "refuse files past the limit after a remount" "$(ls $R/d9 | grep -c .)" $n

L=$(printf 'long%0120d' 7); M=$(printf 'more%0120d' 8); many=$(seq 100 159)
far=$(printf 'far%03000d' 9)
list() { (cd $1 && find . -printf '%P %y %n %i %l\n' 2>&1 | sort); }
tree() { (cd $1 && find . -printf '%P %y %n %l\n' 2>&1 | sort); }
op() { case $1 in
rename) mv a/2 a/z;; rename-dir-to-dir) mv a/2 b/z;; rename-to-long) mv a/2 b/$L;;
rename-from-long) mv a/$M b/z;; rename-long-to-long) mv a/$M b/$L;; rename-over) mv -f a/2 b/2;;
rename-over-long) mv -f a/$M b/$M;; rename-directory) mv a/d b/z;; rename-over-directory) mv -T a/d b/d;;
link) ln a/2 b/z;; link-long) ln a/2 b/$L;; create) : > b/z;; create-long) : > b/$L;; mkdir) mkdir b/z;;
mkdir-long) mkdir b/$L;; symlink) ln -s a/2 b/z;; symlink-far) ln -s $far b/z;;
unlink) rm b/2;; unlink-long) rm b/$M;; rmdir) rmdir b/d;;
truncate) truncate -s 70000 a/2;; esac; }
OPS="rename rename-dir-to-dir rename-to-long rename-from-long rename-long-to-long rename-over rename-over-long rename-directory
rename-over-directory link link-long create create-long mkdir mkdir-long symlink symlink-far unlink unlink-long rmdir truncate"
E=/tmp/h2each; mkdir -p $E; : > $E/refused; : > $E/told; : > $E/wrong; r=0
for fill in "" "$many"; do for c in 1 0; do for k in 0 1 2 3 4 5 6 7 8 9 10 11 12; do	# 0: none refused, the reference
	r=$((r + 1)); W=$R/each$r
	for o in $OPS; do
		mkdir -p $W/$o/a/d $W/$o/b/d; for i in 1 2 $M $fill; do echo $i > $W/$o/a/$i; echo $i > $W/$o/b/$i; done; ln $W/$o/b/2 $W/$o/hold
	done; sync; sync
	for o in $OPS; do
		list $W/$o > $E/before; echo 1 > $P/fail_alloc_seen; echo $c > $P/fail_alloc_count; echo $k > $P/fail_alloc_after
		(cd $W/$o; op $o) 2>/dev/null; rc=$?; sync -f $W 2>/dev/null; s=$?
		n=$(cat $P/fail_alloc_seen); echo 0 > $P/fail_alloc_after; echo 0 > $P/fail_alloc_count; list $W/$o > $E/after.$o
		[ $k != 0 ] || { tree $W/$o > $E/good.$o; continue; }
		[ $n -le $k ] || echo $o >> $E/refused; [ $rc$s = 00 ] || echo $o >> $E/told
		if [ $rc = 0 ]; then tree $W/$o | cmp -s - $E/good.$o; else cmp -s $E/before $E/after.$o; fi ||
			{ echo $o >> $E/wrong; echo "each $o fill ${#fill} refusal $k count $c: rc $rc and the wrong tree"; list $W/$o | diff $E/before - | grep '^[<>]' | head -n 4; }
	done; sync; remount
	for o in $OPS; do list $W/$o | cmp -s - $E/after.$o || { echo $o >> $E/wrong; echo "each $o fill ${#fill} refusal $k count $c: a remount differs"; list $W/$o | diff $E/after.$o - | grep '^[<>]' | head -n 4; }; done
	rm -rf $W; [ ! -e $W ] || echo left >> $E/wrong
done; done; done
echo "each left behind $(grep -cx left $E/wrong)"
for o in $OPS; do echo "each $o: refused $(grep -cx $o $E/refused) told $(grep -cx $o $E/told) wrong $(grep -cx $o $E/wrong)"; done

mkdir $R/gone; head -c 524288 /dev/urandom > $R/gone/f; umount $R
modprobe dm_mod 2>/dev/null; sz=$(blockdev --getsz /dev/vdb); echo "0 $sz linear /dev/vdb 0" | dmsetup create h2gone
mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
dead() { dmsetup suspend --nolockfs h2gone; echo "0 ${2:-$sz} $1" | dmsetup load h2gone; dmsetup resume h2gone; }
# a new inode whose block holds others is made on a disk that cannot read it: the freemap and the directory are in memory, that block is not
met() { dmesg | grep -c 'chain_modify[(:].*inode blockref I/O error'; }
m=$(cat $P/cluster_meta_read); echo 0 > $P/cluster_meta_read; was=$(met); k=0; r=0
while [ $k -lt 60 ] && [ $(met) = $was ]; do	# another number of files each time: with one number the directory's own inode kept the block in memory
	k=$((k + 1)); (cd $R/gone && seq -f near$k.%g $((25 + k * 7 % 64)) | xargs touch) 2> /dev/null
	# a try whose errors met something else stopped the volume, and it stays so until it is mounted again
	sync -f $R || { umount $R; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }; continue; }
	echo 2 > /proc/sys/vm/drop_caches
	xfs_io -c 'fadvise -d 4m 1t' /dev/mapper/h2gone; ls -f $R/gone > /dev/null
	dd if=/dev/mapper/h2gone of=/dev/null bs=64k count=64 2> /dev/null; dead error	# the freemap, which the drop may have taken
	( : > $R/gone/new$k ) 2> /dev/null; r=$?; dead "linear /dev/vdb 0"; echo "gone try $k rc $r: $(dmesg | grep -vE 'device-mapper|suppressed' | tail -n 3 | cut -c16-150 | tr '\n' '|')"
done; echo $m > $P/cluster_meta_read
echo "gone create met $(($(met) - was)) rc $r"
[ $r -lt 128 ] || { dmesg | grep "BUG:\|exited with"; exit 8; }	# the directory is locked for good
exec 7<>$R/gone/f; cat <&7 > /dev/null; echo 1 > /proc/sys/vm/drop_caches	# the inodes stay, their blocks go
dead error
( head -c 65536 /dev/zero | tr '\0' z | dd of=/dev/fd/7 bs=64k seek=1 conv=notrunc,fsync 2>/dev/null; echo "gone save rc $?" )
exec 7>&-; rm -f /tmp/h2umount; ( umount $R; echo $? > /tmp/h2umount ) &
i=0; while [ ! -s /tmp/h2umount ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done; u=$(cat /tmp/h2umount); u=${u:-hung}
dead "linear /dev/vdb 0"; dmsetup remove h2gone
[ "$u" = 0 ] && { mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }
head -c 1048576 /dev/urandom > $R/idx; n=$(printf '0x%016x' $(stat -c %i $R/idx)); sync; umount $R
o=$(hammer2 show /dev/vdb 2>/dev/null | awk -v n=$n '$1 == "inum" { f = $2 == n } f && /indirect\./ { print $2; exit }')
[ -n "$o" ] && dd if=/dev/vdb of=/tmp/h2idx bs=64 skip=$(((0x$o & ~63) / 64)) count=1 2>/dev/null && dd if=/dev/urandom of=/dev/vdb bs=64 seek=$(((0x$o & ~63) / 64)) count=1 conv=notrunc,fsync 2>/dev/null; echo "index block found ${o:+1}"
echo 3 > /proc/sys/vm/drop_caches; mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }
( head -c 65536 /dev/zero | tr '\0' z | dd of=$R/idx bs=64k seek=12 conv=notrunc,fsync 2>/dev/null; echo "index save rc $?" )	# zeros would be a hole, and make nothing
rm -f /tmp/h2umount; ( umount $R; echo $? > /tmp/h2umount ) &
i=0; while [ ! -s /tmp/h2umount ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done; u=$(cat /tmp/h2umount); u=${u:-hung}
[ -n "$o" ] && dd if=/tmp/h2idx of=/dev/vdb bs=64 seek=$(((0x$o & ~63) / 64)) conv=notrunc,fsync 2>/dev/null	# whole again, for the check of the volume
sz=$(blockdev --getsz /dev/vdb); echo "0 $sz linear /dev/vdb 0" | dmsetup create h2gone; }
# an index block is in memory for what is below it, its bytes gone from the page cache, and the disk's next answer for it is not what it held
top() { dmesg | grep -cE 'chain_load_data.*(indirect|inode|dirent) blockref I/O error|chain_modify.*blockref I/O error|testcheck.*failed: chain indirect'; }
drops() { for k in 1 2 3; do echo 2 > /proc/sys/vm/drop_caches; echo 1 > /proc/sys/vm/drop_caches; xfs_io -c 'fadvise -d 0 4g' /dev/mapper/h2gone; done; was=$(top) st=$(stopped); }
stopped() { dmesg | grep -c 'a block that a change goes into cannot be read'; }
ends() {	# <case>: a sync and the unmount, which has a minute; u is its status
	rm -f /tmp/h2umount; ( sync -f $R 2>/dev/null; echo "top $1 sync rc $?"; umount $R; echo $? > /tmp/h2umount ) < /dev/null > /tmp/h2top 2>&1 &
	i=0; while [ ! -s /tmp/h2umount ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done; u=$(cat /tmp/h2umount); u=${u:-hung}; cat /tmp/h2top
	echo "top $1: umount $u, met $([ $(top) -gt $was ] && echo 1 || echo 0)"
	echo "top $1: stopped the volume $(($(stopped) - st))"
	[ $st = $(stopped) ] || dmesg | grep hammer2 | grep -B6 'a block that a change goes into cannot be read' | tail -n 7; }
for w in unreadable damaged dead; do [ "$u" = 0 ] || break
	mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	if [ $w = damaged ]; then f=$R/few/200; mkdir $R/few; for k in $(seq 300); do echo $k > $R/few/$k; done; else f=$R/top; head -c 67108864 /dev/urandom > $f; fi
	n=$(printf '0x%016x' $(stat -c %i $f)); sync -f $R; umount $R; echo 3 > /proc/sys/vm/drop_caches
	# damaged: the block that names the file's inode.  Else one of the file's own, in 64 KiB that hold no other's: the disk is read by that much
	o=$(hammer2 show /dev/vdb 2>/dev/null | awk -v n=$n -v w=$w '/(indirect|inode)\./ && $2 ~ /^[0-9a-f]+$/ { d = match($0, /[^ ]/); if (f && d <= fd) f = 0
			if (/inode\./) { pd = d; p = ""; for (i in at) if (i + 0 >= d) delete at[i]; else if (i + 0 > q || p == "") { q = i + 0; p = at[i] } } else at[d] = $2
			if (f) own[++m] = $2; else other[substr($2, 1, 12)] = 1 }
		$1 == "inum" && $2 == n { if (w == "damaged") { print p; exit } f = 1; fd = pd }
		END { for (i = 1; i <= m; i++) if (!(substr(own[i], 1, 12) in other)) { print own[i]; exit } }'); [ -n "$o" ] || { echo "top $w: no index block"; break; }
	a=$(((0x$o & ~63) / 512)); b=$(((1 << (0x$o & 63)) / 512)); mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	exec 7<> $f; cat <&7 > /dev/null; [ $w = damaged ] && cat $R/few/* > /dev/null || for k in 0 8 16 24 32 40 48 56; do
		xfs_io -c "pwrite -S 0x5a $((k * 1048576)) 65536" -c "sync_range -b $((k * 1048576)) 65536" -c "sync_range -w 0 67108864" -c "sync_range -a 0 67108864" $f > /dev/null; done
	[ $w != dead ] || rm $f
	drops; case $w in
	unreadable) dead "linear /dev/vdb 0
$a $b error
$((a + b)) $((sz - a - b)) linear /dev/vdb $((a + b))" $a; rm $f;;
	damaged) dd if=/dev/vdb of=/tmp/h2idx bs=512 skip=$a count=$b 2>/dev/null; dd if=/dev/urandom of=/dev/vdb bs=512 seek=$((a + 2)) count=1 conv=notrunc,fsync 2>/dev/null; rm $f;;
	dead) dead error;;
	esac; exec 7>&-
	ends $w
	[ "$u" = 0 ] || break; dead "linear /dev/vdb 0"
	[ $w != damaged ] || { dd if=/tmp/h2idx of=/dev/vdb bs=512 seek=$a conv=notrunc,fsync 2>/dev/null; echo 3 > /proc/sys/vm/drop_caches
		mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
		[ $(cat $R/few/* 2>/dev/null | grep -c .) -ge 299 ] && echo "top damaged whole again: as expected" || echo "top damaged whole again: files lost"; umount $R; }
done
if [ "$u" = 0 ]; then	# files moved into a directory whose index block is then unreadable
	mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	mkdir $R/from $R/to; for k in $(seq 300); do echo $k > $R/to/$k; done; for k in $(seq 40); do echo $k > $R/from/$k; done
	n=$(printf '0x%016x' $(stat -c %i $R/to)); sync -f $R; umount $R; echo 3 > /proc/sys/vm/drop_caches
	o=$(hammer2 show /dev/vdb 2>/dev/null | awk -v n=$n '/indirect\./ && f { print $2; exit } $1 == "inum" { f = $2 == n }')
	mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	cat $R/to/* $R/from/* > /dev/null; for k in $(seq 40); do mv $R/from/$k $R/to/m$k; done; drops
	if [ -n "$o" ]; then a=$(((0x$o & ~63) / 512)); b=$(((1 << (0x$o & 63)) / 512))
		dead "linear /dev/vdb 0
$a $b error
$((a + b)) $((sz - a - b)) linear /dev/vdb $((a + b))" $a; ends moved; else echo "top moved: no index block"; umount $R; fi
	if [ "$u" = 0 ]; then dead "linear /dev/vdb 0"; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
		n=0; for k in $(seq 40); do [ "$(cat $R/from/$k $R/to/m$k 2>/dev/null)" = $k ] && n=$((n + 1)); done; echo "top moved: $n of 40 under one name"; umount $R; fi
	# the same moves with one allocation of the sync refused, then a power cut; in the last round a second sync comes before the cut
	# the old directory's names are long, so that they lie in blocks of their own
	q=$(printf 'n%099d' 0); mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	rm -rf $R/from $R/to/m*; mkdir $R/long; for j in $(seq 60); do echo $j > $R/long/$q$j; done; umount $R; u=$?
	lost=0 told=0 again=1; for k in $(seq 13); do [ "$u" = 0 ] || break
		mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
		for j in $(seq 40); do [ ! -e $R/to/m$j ] || mv $R/to/m$j $R/long/$q$j; done; sync -f $R; umount $R; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }; sync -f $R; for j in $(seq 40); do mv $R/long/$q$j $R/to/m$j; done
		echo 0 > $P/fail_alloc_seen; echo 1 > $P/fail_alloc_count; echo $k > $P/fail_alloc_after; sync -f $R 2> /dev/null || told=$((told + 1)); echo 0 > $P/fail_alloc_after
		[ $k != 13 ] || { true > $R/to/x; echo 0 > $P/fail_alloc_seen; echo 1 > $P/fail_alloc_count; echo 1 > $P/fail_alloc_after; hammer2 snapshot $R noroom 2> /dev/null; echo "top no room: snapshot rc $?"
			echo 0 > $P/fail_alloc_after; sync -f $R 2> /dev/null; sync -f $R; again=$?; }	# the first is told of the snapshot's sync
		dead error; umount $R; u=$?; dead "linear /dev/vdb 0"; [ "$u" = 0 ] || break; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
		for j in $(seq 40); do [ "$(cat $R/long/$q$j $R/to/m$j 2>/dev/null)" = $j ] || lost=$((lost + 1)); done; new=$(ls $R/to | grep -c m); echo "no room round $k: lost $lost, $new moved"; umount $R
	done; echo "top no room: umount $u, told $told of 13, not under one name $lost; synced again rc $again, $new of 40 moved"
	# two directories 6000 inodes apart lie under two index blocks, which the end of the sync puts into the PFS root's.  On a volume made
	# anew each time, round m counts a sync's allocations and 4 to 2 refuse seven in a row from so far before the last: the flusher asks
	# four times for each of the two blocks, and the last question alone is answered
	lost=0 told=0 all=0; for k in m 4 3 2; do [ "$u" = 0 ] || break
		newfs_hammer2 -L ROOT /dev/mapper/h2gone > /dev/null 2>&1; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
		mkdir $R/far $R/many; for j in $(seq 150); do seq 100 > $R/far/f$j; done; ( cd $R/many && seq 6000 | xargs touch ); mkdir $R/long; for j in $(seq 60); do echo $j > $R/long/$q$j; done
		sync -f $R; umount $R; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }; sync -f $R; for j in $(seq 40); do mv $R/long/$q$j $R/far/m$j; done
		a=$((all - k)); [ $k != m ] || a=1000000; echo 0 > $P/fail_alloc_seen; echo 7 > $P/fail_alloc_count; echo $a > $P/fail_alloc_after
		sync -f $R 2> /dev/null || told=$((told + 1)); [ $k != m ] || all=$(cat $P/fail_alloc_seen); echo 0 > $P/fail_alloc_after
		dead error; umount $R; u=$?; dead "linear /dev/vdb 0"; [ "$u" = 0 ] || break; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
		n=0; for j in $(seq 40); do [ "$(cat $R/long/$q$j $R/far/m$j 2>/dev/null)" = $j ] || n=$((n + 1)); done; echo "no room late, $k: from $a of $all: lost $n, $(ls $R/far | grep -c m) moved"; lost=$((lost + n)); umount $R
	done; echo "top no room late: umount $u, told $told of 3, not under one name $lost"
	# a file's blocks are given out and no sync commits them: two bulkfree passes must not free them under it
	[ "$u" = 0 ] && { mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	sync -f $R; for j in a b; do head -c 16777216 /dev/urandom > /tmp/n$j; done; cat /tmp/na > $R/na; xfs_io -c "sync_range -w 0 16777216" -c "sync_range -a 0 16777216" $R/na
	echo 0 > $P/fail_alloc_seen; echo 1000000 > $P/fail_alloc_count; echo 1 > $P/fail_alloc_after; f=0; for j in 1 2; do hammer2 -s $R bulkfree $R > /dev/null 2>&1 || f=$((f + 1)); done; echo 0 > $P/fail_alloc_after
	cat /tmp/nb > $R/nb; sync -f $R 2> /dev/null; sync -f $R; w=$?; umount $R; u=$?; mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	for j in a b; do cmp /tmp/n$j $R/n$j > /dev/null 2>&1; j=$?; w="$w $j"; done; hammer2 -s $R bulkfree $R > /dev/null 2>&1; echo "top no room: bulkfree refused $f of 2, sync and two files $w, with room $?"
	mkdir $R/unsaved; n=$(dmesg | grep -c 'no room for the last changes'); echo 0 > $P/fail_alloc_seen; echo 1000000 > $P/fail_alloc_count; echo 1 > $P/fail_alloc_after; umount $R; u=$?; echo 0 > $P/fail_alloc_after
	n=$(($(dmesg | grep -c 'no room for the last changes') - n)); mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "mount failed"; exit 9; }
	echo "top no room: unmounted $u, said $n, unsaved $(ls $R | grep -c unsaved), saved $(cmp /tmp/na $R/na > /dev/null 2>&1; echo $?)"; umount $R; u=$?; n=$(($(dmesg | grep -c 'no room for the last changes'))); echo "top no room: said $n in all"; rm -f /tmp/na /tmp/nb; }
fi; [ "$u" = 0 ] && dmsetup remove h2gone
[ "$u" = 0 ] && { mount -t hammer2 $D $R || { echo "mount failed"; exit 9; }
l=$(printf 'n%0199d' 0) hung=0 end=0; echo 1500 > $P/noname_hold_ms; dmesg | grep -c 'no name held' > /tmp/h2h0
rm -f /tmp/h2held	# no redirect round the loop: a stuck child would hold the saved stdout, and with it the connection
for w in file link; do [ $hung = 0 ] || break; mkdir $R/dz$w; sync; for k in 1 2 3 4 5 6; do [ $hung = 0 ] || break
	echo 0 > $P/fail_alloc_seen; echo 1 > $P/fail_alloc_count; echo $k > $P/fail_alloc_after; rm -f /tmp/h2c1 /tmp/h2c2
	( if [ $w = file ]; then true > $R/dz$w/$l$k; else ln -s $l$l$l $R/dz$w/l$k; fi 2>/dev/null; echo $? > /tmp/h2c1 ) < /dev/null > /dev/null 2>&1 &
	sleep 0.7; ( sync -f $R; echo $? > /tmp/h2c2 ) < /dev/null > /dev/null 2>&1 &
	i=0; while { [ ! -s /tmp/h2c1 ] || [ ! -s /tmp/h2c2 ]; } && [ $i -lt 30 ]; do sleep 1; i=$((i + 1)); done
	if [ $i -lt 30 ]; then end=$((end + 1)); allow; else hung=1; fi; done; echo "$w held $(dmesg | grep -c 'no name held')" >> /tmp/h2held; done
echo "no name beside a sync: ended $end of 12, held $(cat /tmp/h2h0) $(awk '{ print $3 }' /tmp/h2held | tr '\n' ' ')"; echo 0 > $P/noname_hold_ms
[ $hung = 0 ] || { echo "no name: hung"; dmesg | tail -n 5; exit 8; }
rm -f /tmp/h2umount; ( umount $R; echo $? > /tmp/h2umount ) &
i=0; while [ ! -s /tmp/h2umount ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done; u=$(cat /tmp/h2umount); u=${u:-hung}; }
echo "umount $u"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING: .* at ") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") ubsan $(dmesg | grep -c "UBSAN") cut $(dmesg | grep -c "cut here")"
dmesg | awk '/circular|WARNING: .* at |BUG:|Oops|UBSAN|cut here/ { n = 90 } n > 0 { print "report: " $0; n-- }' | head -n 400
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed|no fail_alloc_after)$' "$T") && {
	echo "refused-writes: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
for how in truncate fallocate; do for w in 0 1; do
	want "grow: $how with $w writer(s) keeps every file" "guest $how with $w writer\(s\): 0 of 5000 files"
done; done
want "grow: a file appended to inside its writeback reads whole" 'guest grow appended inside a writeback: as expected$'
want "grow: the append was told nothing" 'guest grow append rc 0$'
for c in "no check over its own blocks" "no check beside its twin" "no check rewritten" "emergency mode" "smaller blocks" \
    "check changed in a write" "check changed rewritten" "emergency beside its twin" "emergency rewritten" \
    "emergency refused beside its twin"; do
	want "share: $c reads back" "guest share $c: as expected"
done
want "share: emergency mode was on" 'guest share emergency on 0$'
want "truncate: a mapped store beside it leaves no folio in a block past the new end" 'guest truncate beside a mapped store: as expected$'
want "truncate: a block that cannot be read fails it with the size unchanged" 'guest truncate into a block that cannot be read: as expected$'
want "grow: past a block that cannot be read fails, twice, with the size unchanged" 'guest grow past a block that cannot be read: as expected$'
want "gone: a file made on a disk that stopped answering is refused and its program not killed" 'guest gone create met [1-9][0-9]* rc 1$'
want "gone: a save to an open file whose disk stopped answering is told and not killed" 'guest gone save rc 1$'
want "gone: the index block to fail was found" 'guest index block found 1$'
want "gone: a save under an index block that cannot be read is told and not killed" 'guest index save rc 1$'
want "top: a block that cannot be read, over changes of a removed file: sync and unmount end" 'guest top unreadable: umount 0, met 1$'
want "top: and as the file is gone the volume goes on" 'guest top unreadable: stopped the volume 0$'
want "top: a block that comes back damaged is not written on: the sync is told" 'guest top damaged sync rc 1$'
want "top: and the unmount ends" 'guest top damaged: umount 0, met 1$'
want "top: with its bytes back every file it names is there" 'guest top damaged whole again: as expected$'
want "top: a disk dead before the sync of a removal: the unmount ends" 'guest top dead: umount 0, met 1$'
want "top: a directory's block unreadable after moves into it: the sync is told" 'guest top moved sync rc 1$'
want "top: and the unmount ends" 'guest top moved: umount 0,'
want "top: and the volume stops there" 'guest top moved: stopped the volume 1$'
want "top: each moved file is under one name, the old or the new" 'guest top moved: 40 of 40 under one name$'
want "top: one allocation of a sync refused, then a power cut: each moved file under one name" 'guest top no room: umount 0, told 13 of 13, not under one name 0;'
want "top: a snapshot whose sync found no room is refused" 'guest top no room: snapshot rc [1-9][0-9]*$'
want "top: refusals close to the end of a sync, then a power cut: each moved file under one name" 'guest top no room late: umount 0, told 3 of 3, not under one name 0$'
want "top: an unmount that finds no room says so, and keeps what was saved" 'guest top no room: unmounted 0, said 1, unsaved 0, saved 0$'
want "top: and no other unmount says it" 'guest top no room: said 1 in all$'
want "top: a bulkfree whose sync found no room frees nothing" 'guest top no room: bulkfree refused 2 of 2, sync and two files 0 0 0, with room 0$'
want "top: and the next sync has them all" 'guest top no room: .* synced again rc 0, 40 of 40 moved$'
want "symlink: a target written into a page folio takes no lock under the directory's" 'guest symlink in a page folio: as expected$'
want "create: one with no memory for its inode leaves no name" 'guest creations with no memory for the inode: (as expected|no fault injection on this kernel)$'
want "no name: a sync inside a create refused its name, or a link its target, ends with it" 'guest no name beside a sync: ended 12 of 12,'
h=$(sed -n 's/.*no name beside a sync: .* held \([0-9][0-9]*\) \([0-9][0-9]*\) \([0-9][0-9]*\) *$/\1 \2 \3/p' "$T"); set -- ${h:-0 0 0}
[ "$2" -gt "$1" ] && [ "$3" -gt "$2" ] && echo "guest no name held for both" >> "$T"
want "no name: both were met with the directory locked" 'guest no name held for both$'
want "emergency: the mount option has an inode written in its place" 'guest emerg option writes an inode in its place: as expected$'
want "share: a copy takes no space" 'guest share copy took -?[0-9]{1,2} KiB$'
want "share: nor over smaller blocks" 'guest share smaller blocks took -?[0-9]{1,2} KiB$'
want "links: 300 long links made beside syncs read whole" 'guest links beside syncs: 300 of 300 read whole$'
want "refuse: the truncation is told" 'guest refuse truncate rc [1-9]'
want "refuse: and by the sync" 'guest refuse truncate syncfs rc [1-9]'
want "refuse: the insert is told" 'guest refuse insert syncfs rc [1-9]'
want "refuse: the remove is told" 'guest refuse remove syncfs rc [1-9]'
want "refuse: the zeros are told" 'guest refuse zeros rc [1-9]'
want "refuse: the growth is told" 'guest refuse small growth rc [1-9]'
want "refuse: a small growth is refused at the write by two of its allocations" 'guest refuse step refused at the write ([2-9]|[1-9][0-9])$'
want "refuse: the limit of unwritten inodes was lowered" 'guest refuse limit 8$'
want "refuse: a removal past the limit returns" 'guest refuse removal past the limit returned [0-9]+$'
for c in "truncate then grow" "truncate size after a remount" "truncate size after an eviction" \
    "truncate evicted then grown" "insert files after a remount" "remove inodes after a remount" "small growth bytes" "step bytes" \
    "files past the limit after a remount"; do
	want "refuse: $c" "guest refuse $c: as expected"
done
want "refuse: a PFS whose delete was refused room is deleted when asked again, a name that is no PFS refused between" 'guest refuse pfs-delete rc [1-9][0-9]* other [1-9][0-9]* again 0$'
want "refuse: the deleted PFS is gone after a remount" 'guest refuse pfs after a remount 0$'
grep "guest each .*: refused" "$T" | while read -r _ _ o _ n _; do
	[ "$n" -ge 1 ] || echo "  guest each call never refused: $o"
done | tee -a "$T"
nc=$((nc + 1)); n=$(grep -c "guest each .*: refused" "$T"); [ "$n" = 21 ] && ! grep -q "each call never refused" "$T" &&
	echo "  ok    each: all 21 calls were refused room" || { echo "  FAIL  each: $n of 21 calls read, or one never refused"; nf=$((nf + 1)); }
want "each: every directory could be removed after" 'guest each left behind 0$'
for o in $(sed -n 's/.*guest each \([a-z-]*\): refused.*/\1/p' "$T"); do
	want "each: $o leaves the tree as it was or as it says" "guest each $o: refused [0-9]+ told [0-9]+ wrong 0\$"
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

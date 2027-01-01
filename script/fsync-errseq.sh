#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What fsync(2) and syncfs(2) tell each descriptor when the device fails,
# and what the media holds once it works again. test/fsync-errseq.c makes
# the calls; the device is a dm table swapped under the mounted volume
# (suspend --nolockfs, load, resume) for one fsync and swapped back. ext4
# runs every sequence on the same target beside HAMMER2 and is the
# reference: its column is checked first, and a run where ext4 does not
# read as the kernel of record's ext4 does is COULD-NOT-RUN, not a result.
#
# Two ways to fail and three sequences, six arms, each on a
# fresh volume but `seek`, which takes the one before it:
#
#   error   dm's error target: every bio fails, reads too. xfstests'
#           dmerror helpers load this one. The failing fsync fails on a
#           read its flush needs, and no write is lost. Since 1.0.193 a
#           change that cannot go into the tree for that stops the volume
#           at its last commit, as a lost write does and as XFS and btrfs
#           do (hammer2_dev_unread()). The read is the freemap's, and an allocator that
#           holds space it took ahead does without it: the write goes out
#           and fails, which is the flakey arms' case. So each sequence
#           runs a bulkfree ahead of the failure, which gives that space
#           back, and takes the freemap's zone, the first 4 MiB, out of the
#           cache; the names are read back by an ls.  A bulkfree forgets
#           which blocks hold which bytes, so the same bytes written
#           again would need a block: HAMMER2's rewrite is an fchmod(2).
#   flakey  dm-flakey error_writes: writes fail and reads pass, so the
#           fsync's commit loses blocks. A failed write puts the device
#           in error (hammer2_devvp_sync()): no volume header is written
#           after it, the media stays at its last commit, and every fsync
#           answers EIO. So does the first syncfs, whose ->sync_fs leaves
#           the mount read-only; a later syncfs is answered by the VFS,
#           which syncs nothing on a read-only mount (fs/sync.c) and
#           reports the error once to a descriptor that has not read it.
#   484     xfstests generic/484's sequence: write and fsync; fail;
#           rewrite and fdatasync; heal; syncfs twice on a descriptor
#           opened after the failure, and once on another.
#   orig    files a, b and c written and fsync'ed through A, B and C; b
#           rewritten; fail; fsync(B); heal; then fsync(A) twice,
#           syncfs(B), syncfs(C) twice, fsync on a descriptor opened
#           afterwards, fsync(B).
#   seek    under error, after error-data: h holds one block fsync'ed and a second whose
#           write fails, so it is in the page cache and in no tree. read(2),
#           SEEK_DATA, SEEK_HOLE, FIEMAP and cp(1) are asked for it. ext4's
#           answers are printed and judge nothing: it allocates the block
#           before the write that fails, so its tree has one.
#
# Under the error target the rewrite's bytes decide which write meets the
# device. error-484 and error-orig change a mode on HAMMER2 and rewrite the
# bytes already there on ext4, as the xfstests case does: no data block is
# allocated, and HAMMER2's failure is the inode's update in the flush, which
# names no file to the block layer. error-data runs orig with other bytes:
# the data block's allocation fails in the file's own writeback, and the error is
# the file's, as a failed page write is ext4's. The flakey arms write
# other bytes, so the media says which write it holds. Which write failed
# is read from the log and not assumed: the strategy layer prints a line
# for a data block it could not place, and each error arm is checked for
# having one or none.
#
# The flakey-orig arm's volume carries a second PFS, made and mounted
# before the sequence, its one file written with an fsync. After the
# sequence that file is written over without an fsync and a second file
# is created. The first is the write only the PFS's own entry check can
# refuse: it allocates nothing and reaches the device at no sync the arm
# runs. The second is the one that did harm before a PFS read its
# device's mark: the create went to the allocator, which read a freemap
# block back from the mapping the first PFS's sync had emptied and failed
# its check code. The arm counts those lines up to that unmount, which
# reads lost blocks again and is told so. Making and mounting the
# second PFS on a fresh volume is a reading too, since a module that
# stops every volume for one device's failure refuses it. An arm whose
# marker is gone from the kernel log has its log counts unread, and the
# run is COULD-NOT-RUN.
#
# After each sequence: a write with fsync to the volume, and in the flakey
# arms one to a second HAMMER2 volume mounted beside it, which must go on
# writing; the count of "a write failed" lines the arm logged; an unmount
# and a mount in the same module load, each file's size, first byte and
# read status, and a write with fsync to the remounted volume.
#
# Before the device was put in error a volume given one failed writeback
# and then a sync did not mount again: the next flush's volume header
# named the blocks the writeback had lost. That is the flakey arms'
# "mounts again" check, and a module without the mark fails it.
#
# H2_KO names a module built for the guest's kernel; H2_DM_FLAKEY names a
# dm-flakey.ko for it, which no guest kernel here builds. Needs the fleet;
# exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}; FL=${H2_DM_FLAKEY:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
[ -n "$FL" ] && [ -f "$FL" ] || { echo "COULD-NOT-RUN: H2_DM_FLAKEY names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
HERE=$(cd "$(dirname "$0")" && pwd)
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
trap 'rm -f "$T"' EXIT
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
# Disks: one fresh HAMMER2 volume an arm (1 to 5), the second volume (b),
# and one for ext4 (x), each found on the guest by its serial.
DISKS="1 2 3 4 5 b x"
down() {
	for s in $DISKS; do virsh detach-disk $GUEST "$FIX/fsync-errseq-$s.img" >/dev/null 2>&1; done
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; destroyed=1; }
	for s in $DISKS; do rm -f "$FIX/fsync-errseq-$s.img"; done
}
destroyed=0
for s in $DISKS; do
	img=$FIX/fsync-errseq-$s.img
	rm -f "$img"; truncate -s 2G "$img" || { echo "COULD-NOT-RUN: image"; exit 2; }
	[ $s = x ] || "$NEWFS" "$img" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
done
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
fv=$(modinfo -F vermagic "$FL" | cut -d' ' -f1)
[ "$kr" = "$fv" ] || { echo "COULD-NOT-RUN: dm-flakey is for $fv, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
t=b
for s in $DISKS; do
	virsh attach-disk $GUEST "$FIX/fsync-errseq-$s.img" vd$t --targetbus virtio --serial h2es$s >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: attach $s"; down; exit 2; }
	t=$(echo $t | tr 'b-h' 'c-i')
done
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$FL" "$GUEST_SSH:/tmp/dm-flakey.ko" &&
    scp -q "$HERE/../test/fsync-errseq.c" "$GUEST_SSH:/tmp/fsync-errseq.c" ||
    { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "fsync-errseq: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 600 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
cc -O2 -o /tmp/fsync-errseq /tmp/fsync-errseq.c || { echo "compile failed"; exit 9; }
modprobe dm_mod; insmod /tmp/dm-flakey.ko 2>/dev/null
dmsetup targets | grep -q '^flakey ' && dmsetup targets | grep -q '^error ' ||
    { echo "no flakey or error target"; exit 9; }
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
dev() { readlink -f /dev/disk/by-id/virtio-h2es$1; }
i=0; until [ -b "$(dev x)" ] && [ -b "$(dev b)" ] && [ -b "$(dev 5)" ] || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
for s in 1 2 3 4 5 b x; do [ -b "$(dev $s)" ] || { echo "disk $s absent"; exit 9; }; done
command -v hammer2 >/dev/null 2>&1 || { echo "no hammer2 command"; exit 9; }
mkdir -p /mnt/es /mnt/es2
mount -t hammer2 "$(dev b)" /mnt/es2 || { echo "second volume mount failed"; exit 9; }
put() { dd if=/dev/zero of="$1" bs=4k count=1 conv=fsync 2>/dev/null; }
n=0
for arm in error-484 error-orig error-data error-seek flakey-484 flakey-orig; do
	tgt=${arm%-*}; seq=${arm#*-}; fill=other
	[ $tgt = error ] && fill=same
	[ $seq = data ] && { seq=orig; fill=other; }
	[ $seq = seek ] && fill=other
	[ $seq = seek ] || n=$((n + 1))	# on error-data's volume, which goes on working
	for fs in hammer2 ext4; do
		d=$(dev x); [ $fs = hammer2 ] && d=$(dev $n)
		sz=$(blockdev --getsz "$d")
		if [ $tgt = flakey ]; then
			ok="0 $sz flakey $d 0 180 0"; bad="0 $sz flakey $d 0 0 180 1 error_writes"
		else
			ok="0 $sz linear $d 0"; bad="0 $sz error"
		fi
		printf '#!/bin/sh\ndmsetup suspend --nolockfs h2es && dmsetup load h2es --table "%s" && dmsetup resume h2es\n' "$bad" > /tmp/es-fail
		printf '#!/bin/sh\ndmsetup suspend --nolockfs h2es && dmsetup load h2es --table "%s" && dmsetup resume h2es\n' "$ok" > /tmp/es-heal
		printf '#!/bin/sh\nhammer2 bulkfree /mnt/es > /dev/null && sync -f /mnt/es && echo 2 > /proc/sys/vm/drop_caches && dd if=/dev/mapper/h2es of=/dev/null bs=1M count=4 iflag=nocache 2> /dev/null && ls -l /mnt/es > /dev/null\n' > /tmp/es-give
		chmod +x /tmp/es-fail /tmp/es-heal /tmp/es-give
		give=
		[ $fs = hammer2 ] && [ $tgt = error ] && give=/tmp/es-give
		dmsetup create h2es --table "$ok" || { echo "$arm $fs dmsetup failed"; exit 9; }
		[ $fs = hammer2 ] || mkfs.ext4 -q -F /dev/mapper/h2es || { echo "$arm mkfs.ext4 failed"; exit 9; }
		mount -t $fs /dev/mapper/h2es /mnt/es || { echo "$arm $fs first mount failed"; exit 9; }
		p2=
		[ $arm = flakey-orig ] && [ $fs = hammer2 ] && {
			mkdir -p /mnt/es3
			hammer2 -s /mnt/es pfs-create P2 >/dev/null 2>&1 &&
			    mount -t hammer2 /dev/mapper/h2es@P2 /mnt/es3 && put /mnt/es3/p
			p2=$?; echo "$arm $fs second-pfs-setup $p2"
			[ $p2 = 0 ] || umount /mnt/es3 2>/dev/null
		}
		echo "h2es-arm $arm $fs" > /dev/kmsg
		how=$fill; [ -n "$give" ] && [ $fill = same ] && how=mode
		/tmp/fsync-errseq /mnt/es /tmp/es-fail /tmp/es-heal $seq $how $give 2>&1 | sed "s/^/$arm $fs /"
		[ $seq = seek ] && {
			cp /mnt/es/h /tmp/es-h; echo "$arm $fs cp-rc $?"
			cmp -s /mnt/es/h /tmp/es-h; echo "$arm $fs cp-cmp $?"
			rm -f /tmp/es-h
		}
		[ "$p2" = 0 ] && {
			dd if=/dev/zero of=/mnt/es3/p bs=4k count=1 conv=notrunc 2>/dev/null; echo "$arm $fs second-pfs-write $?"
			dd if=/dev/zero of=/mnt/es3/q bs=4k count=1 2>/dev/null; echo "$arm $fs second-pfs-create $?"
			echo "h2es-refused" > /dev/kmsg	# what follows reads lost blocks, whose check codes fail
			umount /mnt/es3; echo "$arm $fs second-pfs-umount $?"
		}
		put /mnt/es/z; echo "$arm $fs later-write $?"
		[ $fs = hammer2 ] && { put /mnt/es2/$arm; echo "$arm $fs beside-write $?"; }
		ls /mnt/es > /tmp/es-ls 2>/dev/null; echo "$arm $fs listing $? names $(grep -c '^[abcs]$' /tmp/es-ls)"
		[ $seq = 484 ] && { stat /mnt/es/s 2>&1 >/dev/null | grep -q 'No such file' && echo "$arm $fs lookup s denied" || echo "$arm $fs lookup s not denied"; }
		umount /mnt/es; echo "$arm $fs umount $?"
		dmesg | awk -v m="h2es-arm $arm $fs" 'index($0, m) { on = 1 } on' > /tmp/es-klog
		if [ -s /tmp/es-klog ]; then
			echo "$arm $fs write-failed-lines $(grep -c 'hammer2: .*a write failed' /tmp/es-klog)"
			echo "$arm $fs data-error-lines $(grep -c 'hammer2_xop_strategy_write[^ ]*: error' /tmp/es-klog)"
			echo "$arm $fs check-failed-lines $(sed '/h2es-refused$/,$d' /tmp/es-klog | grep -c 'hammer2_chain_testcheck[^ ]*: failed')"
		else
			echo "$arm $fs log lines unread"
		fi
		if mount -t $fs /dev/mapper/h2es /mnt/es 2>/dev/null; then
			echo "$arm $fs mounts again"
			for f in a b c s; do
				[ -e /mnt/es/$f ] || { echo "$arm $fs media $f absent"; continue; }
				c=$(dd if=/mnt/es/$f bs=1 count=1 2>/dev/null | od -An -tx1 | tr -d ' ')
				cat /mnt/es/$f > /dev/null 2>&1
				echo "$arm $fs media $f size $(stat -c %s /mnt/es/$f) first ${c:-none} read $?"
			done
			put /mnt/es/n; echo "$arm $fs remount-write $?"
			umount /mnt/es; echo "$arm $fs umount2 $?"
		else
			echo "$arm $fs does not mount again"
		fi
		dmsetup remove h2es || { echo "$arm $fs dmsetup remove failed"; exit 9; }
	done
done
# header: reads of the header's block fail, all else works; then writes go nowhere, so the media is as the second fsync left it
d=$(dev 1); sz=$(blockdev --getsz "$d"); swap() { dmsetup suspend --nolockfs h2es && printf '%s\n' "$1" | dmsetup load h2es && dmsetup resume h2es; }
dmsetup create h2es --table "0 $sz linear $d 0" && mount -t hammer2 /dev/mapper/h2es /mnt/es || { echo "header dmsetup failed"; exit 9; }
printf '%4096s' '' | tr ' ' h > /mnt/es/h; sync -f /mnt/es; sync -f /mnt/es
swap "0 128 flakey $d 0 0 180 1 error_reads
128 $((sz - 128)) linear $d 128"; echo "header swap $?"
echo 3 > /proc/sys/vm/drop_caches
dd if=/dev/mapper/h2es of=/dev/null bs=64k count=1 iflag=direct 2>/dev/null; echo "header direct-read $?"
printf '%4096s' '' | tr ' ' H | dd of=/mnt/es/h conv=notrunc,fsync 2>/dev/null; echo "header fsync $?"
sync /mnt/es/h 2>/dev/null; echo "header fsync-again $?"
swap "0 $sz flakey $d 0 0 180 1 drop_writes" || echo "header dmsetup failed"
umount /mnt/es; echo "header umount $?"
swap "0 $sz linear $d 0" || echo "header dmsetup failed"
echo 3 > /proc/sys/vm/drop_caches
mount -t hammer2 /dev/mapper/h2es /mnt/es; echo "header mount $?"
echo "header media h first $(dd if=/mnt/es/h bs=1 count=1 2>/dev/null | od -An -tx1 | tr -d ' ')"
umount /mnt/es; dmsetup remove h2es || echo "header dmsetup remove failed"
umount /mnt/es2; echo "second volume umount $?"
echo "h2 threads after the last unmount $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2' /tmp/h2ps; true; } || echo unread)"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") hung $(dmesg | grep -c "blocked for more than")"
echo h2es-remote-end
REMOTE
# A block that ended early (its timeout, a lost ssh, a dead guest) printed
# no end line, and every reading after the point it stopped is missing, not
# wrong. A guest that still answers and logged a BUG, an oops or a hung
# task is a failed run; anything else could not be told.
grep -q '^  guest h2es-remote-end$' "$T" || {
	nb=$($SSH "$GUEST_SSH" "dmesg | grep -cE 'BUG:|Oops|blocked for more than'" 2>/dev/null)
	down
	[ "${nb:-0}" -ge 1 ] 2>/dev/null && {
		echo "fsync-errseq: FAIL: the guest's block ended early with $nb BUG, oops or hung-task line(s) in its log"; exit 1; }
	echo "fsync-errseq: COULD-NOT-RUN: the guest's block did not reach its end (its timeout, a lost ssh or a dead guest)" >&2; exit 2; }
down
# The exerciser exits 2 when the command that swaps the table fails, and
# its status is lost in the pipe that prefixes its lines; its message is not.
v=$(grep -E 'guest (compile failed|no flakey or error target|insmod failed|no hammer2 command|disk . absent|second volume mount failed|.* (dmsetup failed|mkfs.ext4 failed|first mount failed|dmsetup remove failed|log lines unread|/tmp/es-(fail|heal|give) failed))' "$T") && {
	echo "fsync-errseq: COULD-NOT-RUN: $(echo "$v" | head -1 | sed 's/^  guest //')" >&2; exit 2; }
# One line of the run per call: "<arm> <fs> <step> <rc> <errno name or ->".
tbl() {	# arm fs: the calls' results in order, on one line
	sed -n "s/^  guest $1 $2 \([a-zA-Z0-9-]*\) \(-\{0,1\}[0-9][0-9]*\) \([A-Z-][A-Z]*\)\$/\3/p" "$T" | tr '\n' ' ' | sed 's/ $//'
}
is() {	# description, arm, fs, the table wanted
	nc=$((nc + 1)); got=$(tbl "$2" "$3")
	[ "$got" = "$4" ] && echo "  ok    $1" || { echo "  FAIL  $1: read [$got], wanted [$4]"; nf=$((nf + 1)); }
}
# The reference first: ext4 on the same target, as the kernel of record's
# ext4 reads. A different column means the sequence or the target is not
# what this script was written against.
E484="- EIO EIO - -"
for a in error-484 flakey-484; do
	[ "$(tbl $a ext4)" = "$E484" ] || {
		echo "fsync-errseq: COULD-NOT-RUN: ext4 read [$(tbl $a ext4)] in $a, the reference is [$E484]" >&2; exit 2; }
done
EORIG="- - - EIO - - EIO EIO - - -"
for a in flakey-orig error-orig error-data; do
	[ "$(tbl $a ext4)" = "$EORIG" ] || {
		echo "fsync-errseq: COULD-NOT-RUN: ext4 read [$(tbl $a ext4)] in $a, the reference is [$EORIG]" >&2; exit 2; }
done
# error: a flush that could not read the device. EIO to the fdatasync, to
# the first syncfs on a descriptor opened afterwards and to nothing more.
is "error-484: fdatasync EIO, one syncfs EIO, then none" error-484 hammer2 "$E484"
want "error-484: no write failed" 'guest error-484 hammer2 write-failed-lines 0$'
want "error-484: the failure was not a data block's" 'guest error-484 hammer2 data-error-lines 0$'
want "error-484: the volume stays at its last commit" 'guest error-484 hammer2 later-write 1$'
want "error-484: mounts again" 'guest error-484 hammer2 mounts again$'
want "error-484: s holds the bytes of the fsync before the failure" 'guest error-484 hammer2 media s size 4096 first 73 read 0$'
# A flush's failure names no file, and the volume stopped at it, so each
# later fsync answers EIO whichever file it names, where ext4, whose failure
# was a page of b, answers 0. The second syncfs on C answers 0 as the VFS
# syncs nothing on a mount that the first one made read-only.
is "error-orig: every fsync and the older syncfs are told, as the volume stopped" error-orig hammer2 "- - - EIO EIO EIO EIO EIO - EIO EIO"
want "error-orig: the failure was not a data block's" 'guest error-orig hammer2 data-error-lines 0$'
# A data block's failed write is its file's: ext4's column.
want "error-data: the failure was a data block's" 'guest error-data hammer2 data-error-lines [1-9]'
is "error-data: the failure is told to b's descriptor and to syncfs alone" error-data hammer2 "$EORIG"
for a in error-orig error-data; do
	want "$a: no write failed" "guest $a hammer2 write-failed-lines 0\$"
	want "$a: mounts again" "guest $a hammer2 mounts again\$"
	want "$a: a reads back" "guest $a hammer2 media a size 4096 first 61 read 0\$"
	want "$a: b holds the bytes of its fsync before the failure" "guest $a hammer2 media b size 4096 first 62 read 0\$"
	want "$a: c reads back" "guest $a hammer2 media c size 4096 first 63 read 0\$"
done
# The block whose write failed is in the page cache and not in the file's
# tree. What read(2) returns of it, a copy has to take: cp(1) finds a file's
# data by SEEK_DATA, and one that leaves the block out ends with status 0. The
# first two are the premise, the write failed and the bytes are still there.
want "error-seek: the second block's write failed" 'guest error-seek hammer2 data-error-lines [1-9]'
want "error-seek: read(2) still returns the block" 'guest error-seek hammer2 seek-read-byte 48$'
is "error-seek: the fsync that lost it says so" error-seek hammer2 "- EIO"
want "error-seek: SEEK_DATA finds it" 'guest error-seek hammer2 seek-data-at 65536$'
want "error-seek: SEEK_HOLE does not stop at it" 'guest error-seek hammer2 seek-hole-at 131072$'
want "error-seek: a copy by the two leaves nothing out" 'guest error-seek hammer2 seek-copy-lost 0$'
want "error-seek: cp(1) copies what cat(1) reads" 'guest error-seek hammer2 cp-cmp 0$'
want "error-seek: FIEMAP lists it" 'guest error-seek hammer2 seek-fiemap-bytes 131072$'
want "error-seek: mounts again" 'guest error-seek hammer2 mounts again$'
want "flakey-484: a file saved before the fault is not called absent" 'guest flakey-484 hammer2 lookup s not denied$'
# flakey: the commit lost blocks, so the device is in error from the
# failing call on, and the media is the last commit's.
for a in flakey-484 flakey-orig; do
	want "$a: a failed write was logged" "guest $a hammer2 write-failed-lines [1-9]"
	want "$a: a later write to the volume is refused" "guest $a hammer2 later-write [1-9]"
	want "$a: the stopped volume's directory lists its files or an error" "guest $a hammer2 listing ([1-9][0-9]* names|0 names [1-9])"
	want "$a: the volume beside it goes on writing" "guest $a hammer2 beside-write 0\$"
	want "$a: the unmount returned 0" "guest $a hammer2 umount 0\$"
	want "$a: mounts again" "guest $a hammer2 mounts again\$"
	want "$a: the remounted volume takes a write" "guest $a hammer2 remount-write 0\$"
done
# A PFS is in error when its device is: the second PFS of the failed
# volume, which no sync of its own has told, refuses a write over its
# file that asks for no fsync, and a create, and no block is read back
# for it from the mapping the failure emptied.
want "flakey-orig: a second PFS is made, mounted and written on the fresh volume" 'guest flakey-orig hammer2 second-pfs-setup 0$'
want "flakey-orig: a second PFS on the failed volume refuses a write at once" 'guest flakey-orig hammer2 second-pfs-write [1-9]'
want "flakey-orig: the second PFS refuses a create" 'guest flakey-orig hammer2 second-pfs-create [1-9]'
want "flakey-orig: no chain failed its check code before that PFS unmounts" 'guest flakey-orig hammer2 check-failed-lines 0$'
want "flakey-orig: the second PFS unmounted" 'guest flakey-orig hammer2 second-pfs-umount 0$'
is "flakey-484: EIO from the failing fdatasync and from the first syncfs" flakey-484 hammer2 "$E484"
want "flakey-484: s holds the bytes of the last commit" 'guest flakey-484 hammer2 media s size 4096 first 73 read 0$'
is "flakey-orig: EIO from every fsync after the failure, and once from syncfs on each descriptor" flakey-orig hammer2 "- - - EIO EIO EIO EIO EIO - EIO EIO"
want "flakey-orig: a reads back" 'guest flakey-orig hammer2 media a size 4096 first 61 read 0$'
want "flakey-orig: c reads back" 'guest flakey-orig hammer2 media c size 4096 first 63 read 0$'
want "flakey-orig: b holds the bytes of the last commit" 'guest flakey-orig hammer2 media b size 4096 first 62 read 0$'
want "header: its block does not read" 'guest header direct-read [1-9]'
want "header: an fsync writes one whose block does not read" 'guest header fsync 0$'
want "header: what the fsync answered for is on the media" 'guest header media h first 48$'
want "the second volume unmounted" 'guest second volume umount 0$'
want "no hammer2 thread outlived the last unmount" 'guest h2 threads after the last unmount 0$'
want "rmmod returned 0" 'guest rmmod 0$'
nc=$((nc + 1))
[ $destroyed = 0 ] && echo "  ok    the guest shut down by itself" ||
    { echo "  FAIL  the guest shut down by itself"; nf=$((nf + 1)); }
echo "fsync-errseq: $nc check(s), $nf failed"
# A failure above is read from userland and stands whether or not the
# ring survived; the counts below are the ring's and need it.
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "fsync-errseq: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, lockdep, cut-here or hung-task line in the log" 'guest log: warn 0 bug 0 kasan 0 circular 0 cut 0 hung 0$'
[ $nf = 0 ] || exit 1
exit 0

#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What an fsync that commits a part of the tree leaves on the media.
#
# An fsync commits its file and what the file's names depend on, not the whole
# PFS, so the parts left for a later commit must not be missed by the part that
# went. Two arms:
#
# steps  Each step makes changes that share no inode, fsyncs one of them, and
#        the host copies the image as it stands, which is what a power cut
#        would leave (the host keeps every write the guest completed).
#          tree    X/W/Z moves to q/Z, then X to q/Z/Y/X, and a new file in
#                  X's old parent is fsynced: the second move alone is a loop
#                  no path reaches (a directory's own fsync commits everything)
#          root    names of the volume's root are made, removed and moved, and
#                  a file elsewhere is fsynced: the root's names hang in the
#                  tree each commit writes, and must be all there or all not;
#                  rootfew, a name out of the root's own table, which goes
#          reaped  files are removed by the thousand and a helper takes their
#                  inodes out of the index; a file elsewhere is fsynced: no
#                  name may be left without its inode
#          dir     a file moves from a subdirectory of A to a directory
#                  elsewhere, and A is fsynced: the media has the new name
#                  (xfstests generic/335)
#          gone    a file is removed while it is open, a new one beside it is
#                  fsynced, the file is closed and a file elsewhere is
#                  fsynced: no inode without a name may be left
#          punch   a block is punched out of a file, the device's own writeback
#                  sends the index block that lost it, and a second block is
#                  punched out: the index block changes again where it stands,
#                  clean by then, and the commit must send it again
#          room K  the fsync of a new file is refused its Kth allocation, and
#                  the fsync asked again answers 0: the name must be there
#                  (the next step's first sync is told of the refusal, once)
#          emerg   files are removed in emergency mode, which edits a
#                  directory's blocks in place, and a file elsewhere is fsynced
#          emergoff  the same with the mode turned off ahead of the fsync
#          range   a file is overwritten between the sync's writeback of it
#                  and the lock of its inode; then the flusher, held between
#                  its blocks, has written the first, and msync(2) of that one
#                  answers 0: the copy, mounted, must have it.  The sync has
#                  written both where it works, and the flusher finds nothing
#          append  a file grows in that window of the sync: the copy may hold
#                  the old size or the new bytes, never the new size over zeros
#          waiter  a file grows on beside a sync that is held: its writer may be
#                  slowed and must not stand still until the sync ends
#          line    a file written faster than a disk of 20 MB/s: at most 64 MiB
#                  of it is on its way at a time, since a write over a block
#                  that is waits until the disk has it
#          header  the volume header's block has left the cache and memory for
#                  it is refused under the commit: the fsync must answer 0 all
#                  the same (a kernel that can refuse page allocations)
#          stale   memory is refused to a mount that reads the volume headers:
#                  it may fail, and must not take an older header instead
#          grown   a file is cut to nothing, written anew and longer, and
#                  renamed; an fsync of a new file beside it commits the name
#                  and the size, and so must have the bytes too
#          under   a block is overwritten, the flusher has marked it clean and
#                  is held ahead of naming its new place, and an fsync of the
#                  file answers 0: the copy must have the new bytes
#          direct  a whole block goes to the device straight from its file and
#                  is held there while an fsync of the file names its place:
#                  the copy, made in that time, must read, as the header may
#                  not be written ahead of the block
#          inplace 4 KiB of a file without check codes, written where they
#                  lie, are held on their way to the device: the file's fsync
#                  waits for them, and the copy has them beside the old bytes
#          copied  4 KiB of an ordinary file, their block already on its way
#                  from a private copy when the fsync comes: the same
#          share   a seek holds one file's inode, and with it a device block
#                  that twenty new files' inodes share; an fsync of the last
#                  one answers 0: the copy, made in that time, must hold every
#                  inode its header names
#          twin    a file is written back and never synced, and one with the same
#                  bytes, whose blocks are therefore the first one's, is
#                  fsynced: the copy must have them, though no commit has
#                  been asked for the file that stored them
#          killed  programs are killed in their save on a slow disk, with the
#                  caches emptied all the time: a read their save waits for is
#                  not a failed one, and the saves after them answer 0
#          moved   the disk fails for the length of one create, in which the
#                  freemap's leaf is moved to its next place and that place
#                  cannot be read: the disk back, no block is given out twice
# load   Tasks fsync eight kinds of change beside tasks that only create
#        (test/commit-group.c), the host destroys the guest at a moment that
#        moves from round to round, and what was acknowledged is looked for.
#
# record The same load for H2_RECORD seconds or until 400 MiB are free, eight
#        tasks a kind of change, on dm-log-writes, which records every write.
#        script/commit-replay.py then reads the volume as it stood after each
#        volume header on a disk that lost its whole cache just then: some
#        hundreds of commits where the load arm cuts at one.  Not run by
#        default: it needs that target's module as H2_DM_LOGWRITES, built for
#        the guest's kernel, and room for the log beside the image.  Its control
#        lost 10 of 3,870 commits, so a run of the control that passes says
#        little.
#
# Every image is read by fsck_hammer2 and h2-dangling.py. The control is a
# module whose commit takes the marked groups whatever state the PFS is in.
# H2_ARM ("steps load"), H2_ROUNDS (4), H2_ROOM (10), H2_RECORD (150),
# H2_KO, which must be a
# HAMMER2_LOCKDEBUG=1 build for the room steps. Needs one guest; exit 2 is
# could-not-run, 1 a failure.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/commit-group.img
U=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$U/newfs_hammer2} FSCK=${H2_FSCK:-$U/fsck_hammer2} SHOW=${H2_SHOW:-$U/hammer2}
[ -x "$NEWFS" ] && [ -x "$SHOW" ] && [ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no hammer2-utils"; exit 2; }
ARM=${H2_ARM:-steps load} ROUNDS=${H2_ROUNDS:-4} ROOM=${H2_ROOM:-10} RECORD=${H2_RECORD:-150} LW=${H2_DM_LOGWRITES:-}
for x in $ARM; do case $x in steps|load|record) ;; *) echo "COULD-NOT-RUN: no arm $x"; exit 2 ;; esac; done
case $ROUNDS$ROOM$RECORD in *[!0-9]*) echo "COULD-NOT-RUN: H2_ROUNDS, H2_ROOM and H2_RECORD are numbers"; exit 2 ;; esac
case " $ARM " in *" record "*) [ -f "$LW" ] || { echo "COULD-NOT-RUN: H2_DM_LOGWRITES names no module"; exit 2; } ;; esac
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=4 -o BatchMode=yes"
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W"; rm -f "$IMG.cut" "$IMG.range" "$IMG.append" "$IMG.grown" "$IMG.twin" "$IMG.under" "$IMG.log" "$IMG.rep"' EXIT
nc=0; nf=0; void=
check() { nc=$((nc + 1)); if [ "$2" = 0 ]; then echo "  ok    $1"; else echo "  FAIL  $1: $3"; nf=$((nf + 1)); fi; }
cut_power() { virsh destroy $GUEST >/dev/null 2>&1; }
cnr() { echo "commit-group: COULD-NOT-RUN: $*"; cut_power; [ $nf = 0 ] || exit 1; exit 2; }	# a failed check stands
up() {
	virsh start $GUEST >/dev/null 2>&1; i=0
	until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 2; i=$((i+1)); [ $i -ge 90 ] && cnr "no ssh"; done
	# One lockdep report turns lockdep off until the next boot.
	dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
	[ "$dl" = 0 ] && cnr "lockdep is off on $GUEST since an earlier report"
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial H2GRP >/dev/null 2>&1 &&
	    $SSH "$GUEST_SSH" 'i=0; until [ -b /dev/disk/by-id/virtio-H2GRP ]; do [ $i -lt 30 ] || exit 1; sleep 1; i=$((i+1)); done' &&
	    scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$W/commit-group" "$GUEST_SSH:/tmp/" &&
	    $SSH "$GUEST_SSH" 'dmesg -C; echo h2ring-start > /dev/kmsg; insmod /tmp/h2.ko && mkdir -p /mnt/r && mount -t hammer2 /dev/disk/by-id/virtio-H2GRP@ROOT /mnt/r' ||
	    cnr "disk, module or mount"
}
down() {	# $1: what ran; the guest's own reports, then off
	$SSH "$GUEST_SSH" 'umount /mnt/r && rmmod hammer2; echo "umount $?"
		test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
		echo "reports $(dmesg | grep -v "Emergency mode" | grep -c "WARNING\|BUG\|UBSAN\|Oops\|left$")"' > "$W/down" 2>&1
	sed 's/^/  guest /' "$W/down"
	grep -q 'ring whole' "$W/down" || { echo "commit-group: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; cut_power; exit 2; }
	grep -qx 'umount 0' "$W/down" && grep -qx 'reports 0' "$W/down"
	check "$1: unmounted and unloaded with no kernel report" $? "$(tr '\n' ' ' < "$W/down")"
	virsh shutdown $GUEST >/dev/null 2>&1; i=0
	while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 1; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || cut_power
}
image() { rm -f "$IMG"; truncate -s 4G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || cnr "newfs"; }
whole() {	# $1 image, $2 what, $3 -b for the newest header alone; both readers of the media
	"$FSCK" ${3:-} "$1" > "$W/fsck" 2>&1; s=$?
	check "$2: fsck_hammer2 finds the image sound" $s "exit $s, $(grep -i -m1 'fail\|bad\|error' "$W/fsck")"
	H2_HAMMER2=$SHOW python3 script/h2-dangling.py "$1" ROOT > "$W/dang" 2>&1; s=$?
	check "$2: every name has its inode and every inode a path from the root" $s "exit $s, $(grep -m1 . "$W/dang")"
}
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
cc -Wall -Wextra -O2 -static -o "$W/commit-group" test/commit-group.c || { echo "COULD-NOT-RUN: test/commit-group.c does not compile"; exit 2; }
echo "commit-group: module $(sha256sum "$KO" | cut -c1-16), arms $ARM"

# One step: $1 its name, stdin its commands, which end by printing "rc N".
# Each begins at a mount of its own: the syncer commits 30 s after one, and a
# commit of its between a call's return and the copy hid what the call lost.
step() {
	{ cat <<'G'; cat; } | timeout 120 $SSH "$GUEST_SSH" sh -s > "$W/step" 2>&1
i=0; while pidof xfs_io > /dev/null; do [ $i -lt 60 ] || { echo "the step before did not end"; exit 1; }; sleep 1; i=$((i+1)); done
umount /mnt/r && mount -t hammer2 /dev/disk/by-id/virtio-H2GRP@ROOT /mnt/r && cd /mnt/r || { echo "no mount of its own"; exit 1; }
G
	[ $? != 124 ] || { check "step $1 ends" 1 "not in 120 s"; cnr "step $1 hangs"; }
	rc=$(sed -n 's/^rc \([0-9]*\)$/\1/p' "$W/step")
	[ -n "$rc" ] || cnr "step $1: $(tail -n 1 "$W/step")"
	cp --reflink=auto "$IMG" "$IMG.cut" || cnr "no copy of the image"
}
if case " $ARM " in *" steps "*) ;; *) false ;; esac; then
	image; up
	# first: where the new inodes go is known on a new volume alone
	step share <<'G'
P=/sys/module/hammer2/parameters
[ -e $P/iblock_hold_ms ] || { echo "the module lacks iblock_hold_ms"; exit 1; }
# 35 inodes first: a save that has to split the table naming the held one waits for it
mkdir share && for i in $(seq 34); do echo $i > share/e$i || exit 1; done
: > share/held && truncate -s 1M share/held && sync -f . || { echo "no file"; exit 1; }
echo 20000 > $P/iblock_hold_ms
xfs_io -c 'seek -h 0' share/held > /dev/null 2>&1 &
i=0; until dmesg | grep -q 'inode block held'; do [ $i -lt 100 ] || { echo "the seek was not held"; exit 1; }; sleep 0.1; i=$((i+1)); done
for i in $(seq 20); do echo $i > share/f$i || exit 1; done
printf 'inums'; for f in held $(seq -f f%g 20); do printf ' %016x' $(stat -c %i share/$f); done; echo
sync share/f20; r=$?
dmesg | grep -q 'inode block hold ended' && { echo "the hold ended ahead of the fsync"; exit 1; }
echo "rc $r"
G
	check "share: the fsync answers 0" "$rc" "exit $rc"
	# how many of the twenty lie in the held inode's 64 KiB and not in its 4 KiB
	n=$("$SHOW" -v show "$IMG.cut" 2>/dev/null | awk -v l="$(sed -n 's/^inums //p' "$W/step")" '
		BEGIN { k = split(l, a, " "); for (i = 1; i <= k; i++) want[a[i] "/0"] = i }
		$1 ~ /^inode\./ && ($3 in want) && !($3 in off) { off[$3] = $2 }
		END { h = off[a[1] "/0"]; for (i = 2; i <= k; i++) { o = off[a[i] "/0"]
			if (o && substr(o, 1, 12) == substr(h, 1, 12) && substr(o, 13, 1) != substr(h, 13, 1)) n++ }; print n + 0 }')
	echo "  read  share: $n of 20 inodes in other 4 KiB of the held block"
	[ "$n" -gt 0 ] || void="no inode of the step share lay in the held block"
	whole "$IMG.cut" "share"
	$SSH "$GUEST_SSH" 'i=0; while pidof xfs_io > /dev/null; do [ $i -lt 60 ] || exit 1; sleep 1; i=$((i+1)); done' || cnr "the held seek did not end"
	# the root's table holds a few names beside the index itself: one taken out of it goes to the media with its group
	step rootfew <<'G'
P=/sys/module/hammer2/parameters
mkdir rf && echo a > rf/f && echo b > rootfew && sync -f . || exit 1
n=$(cat $P/root_left 2> /dev/null); rm rootfew && chmod 600 rf/f && sync rf/f; r=$?
echo "left $(($(cat $P/root_left 2> /dev/null) - n))"; echo "rc $r"
G
	check "rootfew: the fsync answers 0" "$rc" "exit $rc"
	sed -n 's/^left .*/  read  rootfew: commits that left the names: &/p' "$W/step"
	whole "$IMG.cut" "rootfew"
	# and a root with many: what changed there has nothing to do with a file elsewhere, and waits
	step root <<'G'
P=/sys/module/hammer2/parameters
mkdir root.else && echo a > root.else/f && for i in $(seq 60); do echo $i > rootold$i || exit 1; done && sync -f . || exit 1
n=$(cat $P/root_left 2> /dev/null)
for i in $(seq 200); do echo $i > rootnew$i || exit 1; done
rm rootold1 rootold2 && mv rootold3 rootnew.3 && mkdir rootnew.d && echo x > rootnew.d/x && mv rootold4 rootnew.d/rootmoved && ln rootold5 rootnew.5 || exit 1
chmod 600 root.else/f && sync root.else/f; r=$?
echo "left $(($(cat $P/root_left 2> /dev/null) - n))"; echo "rc $r"
G
	check "root: the fsync answers 0" "$rc" "exit $rc"
	sed -n 's/^left .*/  read  root: commits that left the names: &/p' "$W/step"
	whole "$IMG.cut" "root"
	"$SHOW" -v show "$IMG.cut" > "$W/show" 2>/dev/null
	n=$(grep -c 'filename "rootold' "$W/show"); m=$(grep -c 'filename "root\(new\|moved\)' "$W/show")
	echo "  read  root: $n old name(s), $m new"
	case $n.$m in 60.0|56.204) s=0 ;; *) s=1 ;; esac
	check "root: the change of the root is there whole or not at all" $s "$n old names of 60 or 56, $m new of 0 or 204"
	step rootafter <<'G'
ls /mnt/r > /dev/null; sync -f .; echo "rc $?"
G
	check "rootafter: a sync answers 0" "$rc" "exit $rc"
	whole "$IMG.cut" "rootafter"
	# Nobody has saved for 30 s as the module sees it: the mount is new and the step makes its first save last.
	step reaped <<'G'
P=/sys/module/hammer2/parameters
mkdir reaped reaped.else && echo a > reaped.else/f && for i in $(seq 6000); do : > reaped/f$i; done; sync -f . || exit 1
cd / && umount /mnt/r && mount -t hammer2 /dev/disk/by-id/virtio-H2GRP@ROOT /mnt/r && cd /mnt/r || exit 1
n=$(cat $P/reaped 2> /dev/null); ls reaped | sed 's,^,reaped/,' | head -n 5000 | xargs rm
i=0; while [ "$(cat $P/reaped 2> /dev/null)" = "$n" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
chmod 600 reaped.else/f && sync reaped.else/f; r=$?
echo "taken $(($(cat $P/reaped 2> /dev/null) - n))"; echo "rc $r"
G
	check "reaped: the fsync answers 0" "$rc" "exit $rc"
	sed -n 's/^taken .*/  read  reaped: removed inodes ahead of the sync: &/p' "$W/step"
	[ "$(sed -n 's/^taken //p' "$W/step")" != 0 ] || void="no removed inode left the index ahead of a sync"
	whole "$IMG.cut" "reaped"
	step tree <<'G'
mkdir -p p/X/W/Z/Y q && echo d > p/X/W/keep && sync -f . || exit 1
mv p/X/W/Z q/Z && mv p/X q/Z/Y/X || exit 1
: > p/t && sync p/t; echo "rc $?"
G
	check "tree: the fsync answers 0" "$rc" "exit $rc"
	whole "$IMG.cut" "tree"
	step dir <<'G'
mkdir -p dir/b dir.else && echo a > dir/b/dirold && sync -f . || exit 1
mv dir/b/dirold dir.else/dirnew && : > dir/bar && sync dir; echo "rc $?"
G
	check "dir: the fsync answers 0" "$rc" "exit $rc"
	whole "$IMG.cut" "dir"
	"$SHOW" -v show "$IMG.cut" > "$W/show" 2>/dev/null
	grep -q 'filename "bar"' "$W/show" || void="the step dir's own new file is not on the media"
	grep -q 'filename "dirnew"' "$W/show" && ! grep -q 'filename "dirold"' "$W/show"
	check "dir: a directory's fsync keeps the move below it" $? "the media has the old name or not the new one"
	# ahead of emerg: a device that was in that mode is committed whole for good
	step gone <<'G'
mkdir gone gone.else && echo a > gone.else/f && head -c 1048576 /dev/urandom > gone/f && sync -f . || exit 1
exec 3< gone/f; rm gone/f && : > gone/t && sync gone/t; s=$?; exec 3<&-
[ $s = 0 ] && chmod 600 gone.else/f && sync gone.else/f; echo "rc $?"
G
	check "gone: the fsyncs answer 0" "$rc" "exit $rc"
	whole "$IMG.cut" "gone"
	# An index block with two entries left is folded into its file by a save of
	# the first block, while a writeback stands between the two.  The save
	# flushes the file itself only beside a commit, so one is held.
	step fold <<'G'
P=/sys/module/hammer2/parameters; T=/sys/kernel/tracing
held() { i=0; until [ $(dmesg | tail -n +$((from+1)) | grep -c "$1 held") -ge $2 ]; do [ $i -lt 150 ] || { echo "not held: $1"; exit 1; }; sleep 0.1; i=$((i+1)); done; }
mountpoint -q $T || mount -t tracefs nodev $T
echo 'r:h2fold hammer2:hammer2_chain_indirect_maintenance ret=$retval:s32' > $T/kprobe_events && echo 'ret == 1' > $T/events/kprobes/h2fold/filter || { echo "no probe"; exit 1; }
dd if=/dev/urandom of=fold bs=1M count=16 2> /dev/null && : > fold.else && sync -f . && echo 3 > /proc/sys/vm/drop_caches || { echo "no file"; exit 1; }
from=$(dmesg | wc -l); echo x > fold.else; echo 20000 > $P/syncq_hold_ms; sync -f . & s=$!
held "sync inode" 1
truncate -s 128k fold && head -c 131072 /dev/zero | tr '\0' N | dd of=fold conv=notrunc bs=64k iflag=fullblock 2> /dev/null
echo 6000 > $P/wsize_hold_ms; xfs_io -c 'sync_range -w 0 128k' fold > /dev/null 2>&1 & w=$!
held "write size" 2; echo 0 > $P/wsize_hold_ms; echo > $T/trace; echo 1 > $T/events/kprobes/h2fold/enable
xfs_io -c 'mmap -rw 0 128k' -c 'msync -s 0 64k' fold > /tmp/h2msync 2>&1 & y=$!
sleep 3; n=$(grep -c 'h2fold: ' $T/trace); e=$(dmesg | tail -n +$((from+1)) | grep -c "write size hold ended")
echo 0 > $T/events/kprobes/h2fold/enable; echo > $T/kprobe_events
[ $n -gt 0 ] && [ $e = 1 ] || { echo "no index block was folded between the two blocks: $n folds, $e holds ended"; exit 1; }
wait $w; wait $y; wait $s; [ ! -s /tmp/h2msync ] && sync -f .; r=$?
cd / && umount /mnt/r && mount -t hammer2 /dev/disk/by-id/virtio-H2GRP@ROOT /mnt/r || exit 1
[ "$(stat -c %s /mnt/r/fold) $(tr -d N < /mnt/r/fold | wc -c)" = "131072 0" ] || r=9
echo "rc $r"
G
	check "fold: both blocks are the file's after a remount" "$rc" "exit $rc"
	whole "$IMG.cut" "fold"
	step punch <<'G'
D=/dev/disk/by-id/virtio-H2GRP
dd if=/dev/urandom of=punch bs=1M count=4 2> /dev/null && sync -f . && cp punch /tmp/h2punch && echo 3 > /proc/sys/vm/drop_caches || { echo "no file"; exit 1; }
for k in 10 20; do for f in punch /tmp/h2punch; do xfs_io -c "fpunch $((k * 65536)) 65536" $f || exit 1; done; sync $D || exit 1; done
sync -f .; r=$?
cd / && umount /mnt/r && mount -t hammer2 $D@ROOT /mnt/r && cmp /mnt/r/punch /tmp/h2punch || r=9
rm -f /tmp/h2punch; echo "rc $r"
G
	check "punch: the file is as left after a remount" "$rc" "exit $rc"
	whole "$IMG.cut" "punch"
	$SSH "$GUEST_SSH" 'test -e /sys/module/hammer2/parameters/fail_alloc_after' || cnr "the module has no fail_alloc_after: not a HAMMER2_LOCKDEBUG=1 build"
	k=1; hit=0
	while [ $k -le "$ROOM" ]; do
		step "room $k" <<G
P=/sys/module/hammer2/parameters
mkdir room$k && { sync -f . 2>/dev/null || sync -f .; } && echo "data $k" > room$k/name$k || exit 1
echo 1 > \$P/fail_alloc_seen; echo 1 > \$P/fail_alloc_count; echo $k > \$P/fail_alloc_after
sync room$k/name$k; echo "first \$? left \$(cat \$P/fail_alloc_after)"
echo 0 > \$P/fail_alloc_after; echo 0 > \$P/fail_alloc_count
sync room$k/name$k; echo "rc \$?"
G
		f=$(sed -n 's/^first \([0-9]* left [0-9]*\)$/\1/p' "$W/step")
		echo "  read  room $k: first fsync $f, second $rc"
		case $f in *"left 0") hit=$((hit + 1)) ;; *) break ;; esac	# no such allocation
		if [ "$rc" = 0 ]; then
			whole "$IMG.cut" "room $k"
			"$SHOW" -v show "$IMG.cut" 2>/dev/null | grep -q "filename \"name$k\""
			check "room $k: the name the second fsync answered for is on the media" $? "not found"
		fi
		k=$((k + 1))
	done
	[ $hit -gt 0 ] || void="no allocation of a new file's fsync was refused"
	for m in emerg emergoff; do
		off=:; [ $m = emergoff ] && off='hammer2 emergency-mode-disable /mnt/r >/dev/null'
		step $m <<G
mkdir $m $m.else && echo a > $m.else/f || exit 1
i=0; while [ \$i -lt 3000 ]; do : > $m/file\$i; i=\$((i+1)); done
sync -f . && hammer2 emergency-mode-enable /mnt/r >/dev/null || exit 1
i=0; while [ \$i -lt 3000 ]; do rm $m/file\$i || exit 1; i=\$((i+7)); done
$off
chmod 600 $m.else/f && sync $m.else/f; echo "rc \$?"
hammer2 emergency-mode-disable /mnt/r >/dev/null
G
		check "$m: the fsync answers 0" "$rc" "exit $rc"
		# The tree of an older header holds the blocks the mode edited.
		whole "$IMG.cut" "$m" -b
	done
	# The cache is dropped so range's two blocks come back as two folios: one of
	# both goes to the device in one call, with no hold between its blocks.  A
	# sync that works leaves the flusher neither, and no hold is reported.
	for m in range append; do
		if [ $m = range ]; then n=1; else n=2; fi
		step $m <<G
P=/sys/module/hammer2/parameters
fill() { head -c \$2 /dev/zero | tr '\0' \$1; }
held() { i=0; while [ \$(dmesg | grep -c "\$1 held") -lt \$2 ]; do [ \$i -lt \$3 ] || return 1; sleep 0.1; i=\$((i+1)); done; }
fill O 131072 > $m && sync -f . && echo 3 > /proc/sys/vm/drop_caches && command -v xfs_io > /dev/null || { echo "no file or no xfs_io"; exit 1; }
chmod 600 $m; echo 3000 > \$P/syncq_hold_ms; sync -f . & s=\$!
held "sync inode" $n 150 || { echo "the sync was not held"; exit 1; }
if [ $m = range ]; then fill N 131072 | dd of=$m conv=notrunc bs=64k iflag=fullblock 2>/dev/null; else fill A 4096 >> $m; fi
wait \$s; r=\$?
if [ $m = range ]; then
	echo 8000 > \$P/wsize_hold_ms; xfs_io -c 'sync_range -w 0 128k' $m > /dev/null 2>&1 &
	held "write size" 2 100; echo "flusher \$?"
	xfs_io -c 'mmap -rw 0 128k' -c 'msync -s 0 64k' $m > /tmp/h2msync 2>&1 && [ ! -s /tmp/h2msync ] || r=9
	echo 0 > \$P/wsize_hold_ms
fi
echo "rc \$r"
G
		check "$m: the call answers 0" "$rc" "exit $rc"
		sed -n 's/^flusher 0$/  read  range: the flusher was held between two blocks the sync had left/p' "$W/step"
		mv "$IMG.cut" "$IMG.$m" || cnr "no copy of the image"
	done
	# The sync is held at own1, ahead of the long file.
	step waiter <<'G'
P=/sys/module/hammer2/parameters
no() { echo "$1: $(dmesg | grep 'sync inode h' | tail -n 4 | cut -c1-80 | tr '\n' ';')"; exit 1; }
n=$(dmesg | grep -c 'sync inode held')
echo 1 > own1 && dd if=/dev/zero of=waiter bs=1M count=100 2> /dev/null || no "no file"
echo 20000 > $P/syncq_hold_ms; sync -f . & a=$!
i=0; while [ $(dmesg | grep -c 'sync inode held') -le $n ]; do [ $i -lt 100 ] || no "the sync was not held"; sleep 0.1; i=$((i+1)); done
dd if=/dev/zero of=waiter bs=1M count=8 oflag=append conv=notrunc 2> /dev/null & w=$!
r=1; i=0; while [ $i -lt 120 ]; do kill -0 $w 2> /dev/null || { r=0; break; }; sleep 0.1; i=$((i+1)); done
kill -0 $a 2> /dev/null || no "the sync ended ahead of the look"
wait $w && wait $a && [ "$(stat -c %s waiter)" = 113246208 ] || r=2
rm waiter own1; echo "rc $r"
G
	check "waiter: a file grows on beside a held sync" "$rc" "exit $rc"
	virsh blkdeviotune $GUEST vdb --total-bytes-sec 20000000 --live > /dev/null 2>&1 || cnr "the disk could not be slowed"
	step line <<'G'
echo 16777216 > /proc/sys/vm/dirty_background_bytes
dd if=/dev/urandom of=line bs=1M count=500 2> /dev/null & w=$!
most=0; seen=0; i=0
while [ $i -lt 40 ]; do
	[ $i -lt 24 ] || { k=$(awk '$1 == "Writeback:" {print $2}' /proc/meminfo); [ $k = 0 ] || seen=$((seen+1)); [ $k -le $most ] || most=$k; }
	sleep 0.5; i=$((i+1))
done
wait $w || { echo "no file"; exit 1; }
rm line; echo 10 > /proc/sys/vm/dirty_background_ratio
[ $seen -ge 12 ] || { echo "written back at $seen of 16 looks"; exit 1; }
echo "under way, most: $((most / 1024)) MiB"; [ $most -le 65536 ]; echo "rc $?"
G
	virsh blkdeviotune $GUEST vdb --total-bytes-sec 0 --live > /dev/null 2>&1 || cnr "the disk stays slow"
	sed -n 's/^under way.*/  read  line: &/p' "$W/step"
	check "line: no more than 64 MiB is on its way to a slow disk" "$rc" "$(sed -n 's/^under way, //p' "$W/step")"
	step header <<'G'
x=/sys/kernel/debug/fail_page_alloc
[ -w $x/probability ] || { echo "no refusals"; echo "rc 0"; exit 0; }
cat /proc/kallsyms > /tmp/ks
a=$(awk '$3 == "hammer2_xop_inode_flush_chain" {print $1}' /tmp/ks)
b=$(awk -v a="$a" '$4 == "[hammer2]" && $1 > a {print $1}' /tmp/ks | sort | head -n 1)
[ -n "$a" ] && [ -n "$b" ] || { echo "no flush function"; exit 1; }
sync -f .; echo 0x$a > $x/require-start; echo 0x$b > $x/require-end; echo 32 > $x/stacktrace-depth
echo 4 > $x/min-order; echo N > $x/ignore-gfp-wait; echo N > $x/ignore-gfp-highmem; echo 0 > $x/verbose; echo 1000 > $x/times; r=0
for k in 1 2 3 4; do
	echo $k > header$k; echo 1 > /proc/sys/vm/drop_caches; echo 100 > $x/probability
	xfs_io -c fsync header$k 2>&1 | sed "s/^/save $k: /" > /tmp/hs; [ -s /tmp/hs ] && { cat /tmp/hs; r=1; }
	echo 0 > $x/probability
done
echo "refused $((1000 - $(cat $x/times))) pieces of memory"
echo 0 > $x/require-start; echo 0xffffffffffffffff > $x/require-end; echo 1 > $x/min-order; echo Y > $x/ignore-gfp-wait; echo Y > $x/ignore-gfp-highmem
sync -f . || r=2; rm header?; echo "rc $r"
G
	if grep -q '^no refusals' "$W/step"; then echo "  read  header: this kernel refuses no page"
	else
		sed -n 's/^\(refused\|save\) .*/  read  header: &/p' "$W/step"
		check "header: a commit whose header got no memory answers 0" "$rc" "$(sed -n 's/^save [0-9]*: //p' "$W/step" | sort | uniq -c | tr '\n' ' ')"
	fi
	step stale <<'G'
x=/sys/kernel/debug/fail_page_alloc d=/dev/disk/by-id/virtio-H2GRP; v=$d@ROOT
[ -w $x/probability ] || { echo "no refusals"; echo "rc 0"; exit 0; }
cat /proc/kallsyms > /tmp/ks
a=$(awk '$3 == "hammer2_init_volumes" {print $1}' /tmp/ks)
b=$(awk -v a="$a" '$4 == "[hammer2]" && $1 > a {print $1}' /tmp/ks | sort | head -n 1)
[ -n "$a" ] && [ -n "$b" ] || { echo "no header function"; exit 1; }
echo 0x$a > $x/require-start; echo 0x$b > $x/require-end; echo 32 > $x/stacktrace-depth
echo 4 > $x/min-order; echo N > $x/ignore-gfp-wait; echo N > $x/ignore-gfp-highmem; echo 0 > $x/verbose; r=0; not=0; new=0
for k in 1 2 3 4; do
	# The headers are put back as the fsync left them, as a cut would: an unmount writes the same state into both.
	echo $k > stale && sync stale || exit 1
	for z in 0 32768; do dd if=$d of=/tmp/vh$z bs=64k skip=$z count=1 iflag=direct 2> /dev/null || exit 1; done
	cd / && umount /mnt/r || { echo "no unmount"; exit 1; }
	for z in 0 32768; do dd if=/tmp/vh$z of=$d bs=64k seek=$z count=1 oflag=direct 2> /dev/null || exit 1; done
	for n in 1 2 3 4 5 6 7 8 9; do
		echo $n > $x/times; echo 100 > $x/probability; mount -t hammer2 -o ro $v /mnt/r 2> /dev/null; m=$?; echo 0 > $x/probability
		[ $m = 0 ] || { not=$((not+1)); continue; }
		g=$(cat /mnt/r/stale 2>&1); umount /mnt/r || exit 1
		if [ "$g" = $k ]; then new=$((new+1)); else echo "save $k, $n refusals: read $g"; r=1; fi
	done
	mount -t hammer2 $v /mnt/r && cd /mnt/r || { echo "no mount again"; exit 1; }
done
echo "refused mounts $not, whole $new"
echo 0 > $x/require-start; echo 0xffffffffffffffff > $x/require-end; echo 1 > $x/min-order; echo Y > $x/ignore-gfp-wait; echo Y > $x/ignore-gfp-highmem
rm stale; [ $((not + r)) -gt 0 ] || { echo "no memory was refused"; exit 1; }; echo "rc $r"
G
	if grep -q '^no refusals' "$W/step"; then echo "  read  stale: this kernel refuses no page"
	else
		sed -n 's/^\(refused\|save\) .*/  read  stale: &/p' "$W/step"
		check "stale: no mount short of memory takes an older header" "$rc" "$(grep -c '^save' "$W/step") mounts did"
	fi
	step grown <<'G'
fill() { head -c $2 /dev/zero | tr '\0' $1; }
fill O 65536 > grown.a && sync -f . || { echo "no file"; exit 1; }
{ fill N 131072; fill A 65536; } > grown.a && mv grown.a grown && : > grown.t && sync grown.t; echo "rc $?"
G
	check "grown: the fsync answers 0" "$rc" "exit $rc"
	mv "$IMG.cut" "$IMG.grown" || cnr "no copy of the image"
	step twin <<'G'
fill() { head -c 131072 /dev/zero | tr '\0' X; }	# compressed, so the blocks go by the device's cache
mkdir -p twin.else && sync -f . && fill > twin.else/first || exit 1
xfs_io -c 'sync_range -w 0 128k' twin.else/first && xfs_io -c 'sync_range -a 0 128k' twin.else/first || exit 1
fill > twin && sync twin; echo "rc $?"
G
	check "twin: the fsync answers 0" "$rc" "exit $rc"
	whole "$IMG.cut" "twin"
	mv "$IMG.cut" "$IMG.twin" || cnr "no copy of the image"
	step under <<'G'
P=/sys/module/hammer2/parameters
fill() { head -c 65536 /dev/zero | tr '\0' $1; }
n() { dmesg | grep -c "write size held"; }
fill O | dd of=under bs=64k iflag=fullblock 2>/dev/null && sync -f . ||	# whole blocks: a smaller folio is written under the inode's order
    { echo "no file"; exit 1; }
fill N | dd of=under conv=notrunc bs=64k iflag=fullblock 2>/dev/null; was=$(n)
echo 5000 > $P/wsize_hold_ms; xfs_io -c 'sync_range -w 0 64k' under > /dev/null 2>&1 &
i=0; while [ $(n) -le $was ]; do [ $i -lt 100 ] || { echo "the flusher was not held"; exit 1; }; sleep 0.1; i=$((i+1)); done
echo 0 > $P/wsize_hold_ms; sync under; r=$?
echo "rc $r"
G
	check "under: the fsync answers 0" "$rc" "exit $rc"
	mv "$IMG.cut" "$IMG.under" || cnr "no copy of the image"
	step inplace <<'G'
P=/sys/module/hammer2/parameters
[ -e $P/direct_hold_ms ] || { echo "the module lacks direct_hold_ms"; exit 1; }
: > inplace && hammer2 setcheck none inplace > /dev/null && hammer2 setcomp none inplace > /dev/null || { echo "setcheck failed"; exit 1; }
head -c 131072 /dev/zero | tr '\0' O | dd of=inplace bs=64k iflag=fullblock conv=notrunc 2> /dev/null && sync -f . || { echo "no file"; exit 1; }
n() { dmesg | grep -c 'direct write of .* held'; }
head -c 4096 /dev/zero | tr '\0' N | dd of=inplace bs=4096 seek=2 conv=notrunc 2> /dev/null; was=$(n)
echo 3000 > $P/direct_hold_ms; sync inplace; r=$?; echo 0 > $P/direct_hold_ms
[ $(n) -gt $was ] || { echo "no write went straight from the file"; exit 1; }
echo "rc $r"
G
	check "inplace: the fsync answers 0" "$rc" "exit $rc"
	mv "$IMG.cut" "$IMG.inplace" || cnr "no copy of the image"
	step copied <<'G'
P=/sys/module/hammer2/parameters
[ -e $P/direct_hold_ms ] || { echo "the module lacks direct_hold_ms"; exit 1; }
: > copied && hammer2 setcomp none copied > /dev/null || { echo "setcomp failed"; exit 1; }
head -c 131072 /dev/zero | tr '\0' O | dd of=copied bs=64k iflag=fullblock conv=notrunc 2> /dev/null && sync -f . || { echo "no file"; exit 1; }
n() { dmesg | grep -c 'direct write of a copy at .* held'; }
for s in 2 4 6 8 10 12; do head -c 4096 /dev/zero | tr '\0' N | dd of=copied bs=4096 seek=$s conv=notrunc 2> /dev/null; done; was=$(n)	# more parts than small blocks cut
echo 8000 > $P/direct_hold_ms; xfs_io -c 'sync_range -w 0 64k' copied > /dev/null 2>&1; echo 0 > $P/direct_hold_ms
[ $(n) -gt $was ] || { echo "no copy went out"; exit 1; }
sync copied; r=$?
echo "rc $r"
G
	check "copied: the fsync answers 0" "$rc" "exit $rc"
	mv "$IMG.cut" "$IMG.copied" || cnr "no copy of the image"
	# A write begun under the second hold would wait for the inode's lock,
	# so it is begun ahead of the fsync and held past its timestamp.
	step direct <<'G'
P=/sys/module/hammer2/parameters
[ -e $P/synclk_hold_ms ] && [ -e $P/write_hold_ms ] || { echo "the module lacks a hold"; exit 1; }
dd if=/dev/urandom of=direct bs=1M count=4 2> /dev/null && sync -f . && head -c 65536 /dev/urandom > /tmp/h2new || { echo "no file"; exit 1; }
from=$(dmesg | wc -l)	# the steps ahead of this one print the same lines
seen() { i=0; until dmesg | tail -n +$((from+1)) | grep -q "$1"; do [ $i -lt 100 ] || { echo "no line: $1"; exit 1; }; sleep 0.1; i=$((i+1)); done; }
echo 3000 > $P/write_hold_ms
xfs_io -c 'pwrite -b 64k -i /tmp/h2new 0 64k' -c 'sync_range -w 0 64k' direct > /dev/null 2>&1 &
seen ' write held'; echo 5000 > $P/synclk_hold_ms; echo 20000 > $P/direct_hold_ms
xfs_io -c fsync direct > /dev/null 2>&1 &
seen 'sync locked inode held'; seen 'direct write of .* held'; echo 0 > $P/direct_hold_ms
sleep 7; echo "rc 0"
G
	mv "$IMG.cut" "$IMG.direct" || cnr "no copy of the image"
	$SSH "$GUEST_SSH" 'i=0; while pidof xfs_io > /dev/null; do [ $i -lt 60 ] || exit 1; sleep 1; i=$((i+1)); done' || cnr "the held write did not end"
	$SSH "$GUEST_SSH" 'umount /mnt/r' || cnr "umount ahead of the copies"
	for m in range append grown twin under inplace copied direct; do	# one at a time: they are one PFS on two disks
		virsh attach-disk $GUEST "$IMG.$m" vdc --targetbus virtio --serial H2$m >/dev/null 2>&1 || cnr "the copy $m not attached"
		$SSH "$GUEST_SSH" "i=0; until [ -b /dev/disk/by-id/virtio-H2$m ]; do [ \$i -lt 30 ] || exit 1; sleep 1; i=\$((i+1)); done
			mount -t hammer2 /dev/disk/by-id/virtio-H2$m@ROOT /mnt/r && cd /mnt/r || exit 1
			echo \"size \$(stat -c %s $m) first \$(head -c 65536 $m | tr -d N | wc -c) tail \$(tail -c +131073 $m | tr -d A | wc -c) .\"; cd /; umount /mnt/r" > "$W/copy" 2>&1 ||
		    cnr "the copy $m: $(tail -n 1 "$W/copy")"
		virsh detach-disk $GUEST vdc >/dev/null 2>&1
		echo "  read  $m: $(cat "$W/copy")"
		if [ $m = range ]; then grep -qx 'size 131072 first 0 tail 0 .' "$W/copy"
		elif [ $m = grown ]; then grep -qx 'size 196608 first 0 tail 0 .' "$W/copy"
		elif [ $m = under ]; then grep -qx 'size 65536 first 0 tail 0 .' "$W/copy"
		elif [ $m = inplace ]; then grep -qx 'size 131072 first 61440 tail 0 .' "$W/copy"
		elif [ $m = copied ]; then grep -qx 'size 131072 first 40960 tail 0 .' "$W/copy"
		elif [ $m = direct ]; then grep -qx 'size 4194304 first [1-9][0-9]* tail [1-9][0-9]* .' "$W/copy"
		else grep -qx 'size \(131072\|135168\) first 65536 tail 0 .' "$W/copy"; fi
		check "$m: the copy holds what the call answered for" $? "$(cat "$W/copy")"
		rm -f "$IMG.$m"
	done
	$SSH "$GUEST_SSH" 'mount -t hammer2 /dev/disk/by-id/virtio-H2GRP@ROOT /mnt/r' || cnr "the volume did not mount again"
	virsh blkdeviotune $GUEST vdb --read-iops-sec 20 --live > /dev/null 2>&1 || cnr "the disk could not be slowed"
	step killed <<'G'
mkdir killed && (cd killed && seq -f n%g 4000 | xargs touch) && sync -f . || { echo "no files"; exit 1; }
n() { dmesg | grep -c 'blockref I/O error'; }
P=/sys/module/hammer2/parameters/cluster_meta_read
[ -w $P ] || { echo "the module lacks cluster_meta_read"; exit 1; }
was=$(n); r=0; k=0; ra=$(cat $P); echo 0 > $P	# as where the read-ahead got no memory: the reader starts the read
while :; do echo 3 > /proc/sys/vm/drop_caches; done & d=$!
for i in $(seq 30); do
	xfs_io -f -c 'pwrite -q 0 4k' -c fsync killed/k$i > /dev/null 2>&1 & p=$!
	sleep 0.$((i % 4))5; kill -9 $p 2> /dev/null; wait $p 2> /dev/null; [ $? != 137 ] || k=$((k+1))
	echo $i > killed/s$i && sync killed/s$i 2> /dev/null || r=$((r+1))
done
kill $d; wait $d 2> /dev/null; echo $ra > $P
[ $k -ge 10 ] || { echo "$k of 30 were killed at work, reads given up $(($(n) - was)), refused $r"; exit 1; }
echo "killed $k of 30, reads given up $(($(n) - was)), saves refused after them $r"
[ $(n) = $was ] && [ $r = 0 ]; echo "rc $?"
G
	virsh blkdeviotune $GUEST vdb --read-iops-sec 0 --live > /dev/null 2>&1 || cnr "the disk stays slow"
	sed -n 's/^killed .*/  read  killed: &/p' "$W/step"
	check "killed: a program killed in its save leaves the volume to the others" "$rc" "$(sed -n 's/^killed //p' "$W/step")"
	whole "$IMG.cut" "killed"
	step moved <<'G'
R=/mnt/r; P=/sys/module/hammer2/parameters; cd /; umount $R; b=$(readlink -f /dev/disk/by-id/virtio-H2GRP)
modprobe dm_mod 2> /dev/null; sz=$(blockdev --getsz $b); echo "0 $sz linear $b 0" | dmsetup create h2gone
turn() { dmsetup suspend --nolockfs h2gone; echo "0 $sz $1" | dmsetup load h2gone; dmsetup resume h2gone; }
on() { mount -t hammer2 /dev/mapper/h2gone@ROOT $R || { echo "no mount in round $k"; exit 1; }; }
met() { dmesg | grep -c "chain_modify[(:].*$1 blockref I/O error"; }
f=$(met freemap_leaf); a=$(met ''); k=0; bad=0; on; mkdir $R/moved; : > /tmp/sums
m=$(cat $P/cluster_meta_read); echo 0 > $P/cluster_meta_read
while [ $k -lt 26 ]; do	# ten rounds without a fault: every place of the leaf then holds an older copy
	k=$((k + 1)); for i in 1 2 3 4; do head -c 131072 /dev/urandom > $R/moved/d$k.$i; done
	sync -f $R || bad=$((bad + 1)); (cd $R/moved && sha256sum d$k.*) >> /tmp/sums; umount $R || { echo "no unmount in round $k"; exit 1; }
	on; ls -f $R/moved > /dev/null	# the device's cache begins empty; every second of the eight places of the freemap's leaf is read into it
	for i in 0 2 4 6; do dd if=/dev/mapper/h2gone of=/dev/null bs=64k skip=$((1 + 5 * (i + k / 2 % 2))) count=1 2> /dev/null; done
	[ $k -gt 10 ] || continue
	turn error; ( : > $R/moved/e$k ) 2> /dev/null; turn "linear $b 0"	# in half the rounds its present place is there and the next is not
done; echo $m > $P/cluster_meta_read
sync -f $R; s=$?; umount $R || { echo "no unmount"; exit 1; }; dmsetup remove h2gone; mount -t hammer2 $b@ROOT $R || { echo "no mount"; exit 1; }
cd $R/moved; w=$(sha256sum -c /tmp/sums 2> /dev/null | grep -vc ': OK$')
echo "moved: of a freemap leaf $(($(met freemap_leaf) - f)), of any block $(($(met '') - a)), saves refused $bad last $s, files wrong $w of $(wc -l < /tmp/sums)"
[ $(($(met freemap_leaf) - f)) -gt 0 ] || { echo "no read of a freemap leaf's new place failed"; exit 1; }
[ $w = 0 ] && [ $bad$s = 00 ]; echo "rc $?"
G
	check "moved: a block that could not be read when it was changed keeps its place" "$rc" "$(sed -n 's/^moved: //p' "$W/step")"
	sed -n 's/^moved: /  read  moved: /p' "$W/step"
	whole "$IMG.cut" "moved"
	down steps
fi

r=1
while case " $ARM " in *" load "*) [ $r -le "$ROUNDS" ] ;; *) false ;; esac; do
	image; up
	$SSH "$GUEST_SSH" 'mkdir /mnt/r/w && /tmp/commit-group prep /mnt/r/w 3000' > "$W/prep" 2>&1 || cnr "prep: $(tail -n 1 "$W/prep")"
	$SSH "$GUEST_SSH" '/tmp/commit-group run /mnt/r/w 3000 1 8' > "$W/out" 2>/dev/null & wp=$!
	i=0; until grep -q '^ack' "$W/out" || [ $i -ge 150 ]; do sleep 0.2; i=$((i+1)); done
	sleep "$((3 + r * 3 % 8)).$((r * 37 % 100))"
	cut_power; kill $wp 2>/dev/null; wait $wp 2>/dev/null
	sed -n 's/^ack \([a-z]* [0-9]*\) \.$/\1/p' "$W/out" > "$W/acked"; a=$(wc -l < "$W/acked")
	echo "  read  round $r: $a acknowledged, $(sed -n 's/^made \([0-9]*\) \.$/\1/p' "$W/out" | tail -n 1) made; $(cut -d' ' -f1 "$W/acked" | sort | uniq -c | tr -s ' \n' ' ')"
	[ "$(cut -d' ' -f1 "$W/acked" | sort -u | wc -l)" = 8 ] || void="round $r: a kind of change was never acknowledged"
	! grep -q '^stopped' "$W/out"; check "round $r: no call failed" $? "$(grep -m1 '^stopped' "$W/out")"
	whole "$IMG" "round $r"
	up; scp -q "$W/acked" "$GUEST_SSH:/tmp/" || cnr "scp"
	timeout 600 $SSH "$GUEST_SSH" '/tmp/commit-group check /mnt/r/w < /tmp/acked' > "$W/read" 2>&1; s=$?
	grep '^BAD\|^dirren' "$W/read" | sed 's/^/  guest /'
	[ $s = 0 ] && grep -qx "checked $a" "$W/read"
	check "round $r: every acknowledged change is on the volume" $? "exit $s, $(tail -n 1 "$W/read")"
	down "round $r"
	r=$((r + 1))
done

if case " $ARM " in *" record "*) ;; *) false ;; esac; then
	image; rm -f "$IMG.log" "$IMG.rep" "$IMG".bad*; truncate -s 60G "$IMG.log" || cnr "no log image"
	up
	virsh attach-disk $GUEST "$IMG.log" vdc --targetbus virtio --serial H2LOG >/dev/null 2>&1 &&
	    scp -q "$LW" "$GUEST_SSH:/tmp/dm-log-writes.ko" && $SSH "$GUEST_SSH" 'umount /mnt/r' || cnr "the log's disk or module"
	cp --reflink=auto "$IMG" "$IMG.rep" || cnr "no copy of the image"
	$SSH "$GUEST_SSH" sh -s "$RECORD" > "$W/rec" 2>&1 <<'G'
d=$(readlink -f /dev/disk/by-id/virtio-H2GRP); i=0
until l=$(readlink -e /dev/disk/by-id/virtio-H2LOG); do [ $i -lt 30 ] || { echo "no log disk"; exit 2; }; sleep 1; i=$((i+1)); done
modprobe dm_mod; insmod /tmp/dm-log-writes.ko && dmsetup create h2lw --table "0 $(blockdev --getsz $d) log-writes $d $l" &&
    mount -t hammer2 /dev/mapper/h2lw@ROOT /mnt/r || { echo "no recorder"; exit 2; }
mkdir /mnt/r/w && /tmp/commit-group prep /mnt/r/w 3000 > /dev/null || { echo "prep"; exit 2; }
/tmp/commit-group run /mnt/r/w 3000 8 8 > /tmp/out & p=$!
# an overwritten block's space is not free before a bulkfree
i=0; while [ $i -lt $1 ] && [ $(df -B1M --output=avail /mnt/r | tail -n 1) -gt 400 ]; do sleep 1; i=$((i+1)); done
pkill -9 -x commit-group; echo "load of $i s"
i=0; while pidof commit-group > /dev/null; do [ $i -lt 120 ] || { echo "the load does not end"; exit 2; }; sleep 1; i=$((i+1)); done
wait $p 2> /dev/null
echo "acknowledged $(grep -c '^ack' /tmp/out) stopped $(grep -c '^stopped' /tmp/out)"
grep '^stopped' /tmp/out | sed 's/.* at //' | sort | uniq -c; echo "allocation failures $(dmesg | grep -c 'page allocation failure')"
! grep -q '^stopped' /tmp/out || dmesg | grep -i 'hammer2\|log-writes\|I/O error\|allocation failure' | tail -n 20
df -B1M --output=size,avail /mnt/r | tail -n 1 | sed 's/^/MiB size and free:/'
umount /mnt/r && dmsetup remove h2lw && rmmod dm_log_writes || { echo "the recorder does not end"; exit 2; }
dmesg | grep -q 'log-writes.*\(rror\|disabl\|ran out\)' && { echo "the recorder failed"; exit 2; }
mount -t hammer2 $d@ROOT /mnt/r && echo recorded
G
	s=$?; sed 's/^/  guest /' "$W/rec"
	[ $s = 0 ] && grep -qx recorded "$W/rec" || cnr "record: $(tail -n 1 "$W/rec")"
	grep -q '^acknowledged [1-9][0-9]* stopped 0$' "$W/rec"; check "record: changes were acknowledged and no call failed" $? "$(grep '^ack' "$W/rec")"
	down record
	H2_FSCK=$FSCK python3 script/commit-replay.py "$IMG.rep" "$IMG.log" "$IMG" > "$W/replay" 2>&1; s=$?
	sed 's/^/  /' "$W/replay"; [ $s != 2 ] || cnr "replay: $(tail -n 1 "$W/replay")"
	check "record: the volume is sound after every volume header" $s "$(tail -n 1 "$W/replay")"
fi
echo "commit-group: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
[ -z "$void" ] || { echo "commit-group: COULD-NOT-RUN: $void" >&2; exit 2; }

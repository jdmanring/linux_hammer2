#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether the free-space reserve counts the dirty pages of every PFS that
# allocates on a device, run on the guest by script/test-enospc.sh with
# the module loaded. Two shapes, each on fresh volumes:
#
#   pfs      ROOT and P2 on one volume, each mounted. 1.0.107 fixed this:
#            each PFS superblock had its own bdi and counted only its own
#            pages, so both writes below were admitted and writeback lost
#            blocks of both files.
#   cluster  ROOT on each of two volumes and CL a MASTER on both, mounted
#            from the first. 1.0.108 fixed this: CL's pages sit on the
#            first device's bdi and allocate on both, and a PFS on the
#            second counted only the second's bdi; CL's file lost blocks.
#
# Each shape fills one volume through its ROOT until root's margin is
# near 4.3 times the reserve, then, as root, with dirty limits raised and
# clean caches dropped, writes X = free - 2R - 24 MiB through one PFS and
# X through the other, no sync between. One X fits under the margin and
# two do not, so the second write must be refused. The files are hashed
# from the page cache, synced, unmounted, the caches dropped, remounted
# and hashed again from the media.
#
# The window must hold up to the second write: if writeback allocated
# the first file's blocks before then, a refusal comes from the free count
# and says nothing about the dirty count. Three writers can do that, and
# each is shut out (inc7/window-probe-hold*-d533dda7.out, traced):
#
#   reclaim     wakes the flusher on a guest full of clean pages, as the
#               KASAN build did before the caches were dropped.
#   the flusher wakes five seconds after a bdi's first dirty page, and
#               writes in the background once the bdi's own dirty count
#               passes its share of the background threshold
#               (wb_over_bg_thresh()). A bdi with no writeout history
#               gets about an eighth of the global threshold, under one X,
#               so each bdi's min_ratio is raised for the window (ratio()
#               below): 40, a share of 640 MB, above the two X the
#               unfixed module leaves on one bdi, and lower where more
#               bdis would pass the sum of 100 the kernel allows.
#   the syncer  hammer2_sync_work() runs sync_filesystem() every 30 s from
#               each PFS's mount, at a phase the fill leaves anywhere,
#               so the shape's mounts are remounted just before the
#               window and both writes end well inside its first 30 s.
#
# Every hammer2 bdi's BdiWritten is read before the first write and after
# it, and the host refuses a reading where it moved. Writeback during the
# second write is the check working, not leaking: a write whose dirty
# sum puts free under twice the reserve is made data-sync
# (hammer2_file_write_iter()), so it allocates as it goes and the
# refusal that follows reads a current free count. The unfixed module
# never counts the other PFS's pages, never reaches that line, and
# admits the second write whole.
#
# Three more shapes ask the reserve about a page smaller than its block,
# each on a volume of its own:
#
#   warm     16,000 files of 20 KiB, the volume then filled to within
#            48 MiB of twice its reserve; every file is read, and then
#            each file's first byte is written by pwrite().  The read
#            leaves 4 KiB pages in the cache where a cold write makes one
#            folio for the block, and a page going dirty was counted as
#            4 KiB while the media gave its block: about 13,600 rewrites
#            were accepted where about 3,700 fit, and the sync after them
#            kept none.
#   map      the same files, the byte stored through a shared mapping.
#   grow     8,000 files of 60 KiB, every file read, then a byte written
#            at offset 65,535 of each.  The write starts past the end, so
#            the old tail is zeroed (hammer2_zero_tail()) and one page
#            goes dirty where the block, now 64 KiB, has fifteen clean
#            ones before it.
#
# And one asks it about a folio larger than its blocks, on the volume the
# last of those three left, its fill removed and freed:
#
#   part     44 files of 1 MiB read into the cache, a byte written in each,
#            which dirties 44 blocks in folios the page cache counts whole,
#            and then one file written until the volume refuses.  What free
#            has above root's line afterwards is room the refusal withheld.
#
# The exerciser makes the 16,000 rewrites with no process per file, and
# the flusher's share is raised as above.  Writeback inside the loop is
# expected here: near the line a write is made data-sync, so the refusals
# read a current free count.  The syncer is not shut out, since a sync
# inside the loop only allocates what was accepted so far; the result
# line carries the loop's length for reading a run where it mattered.
#
# Prints lines beginning "multi <shape> "; the host judges them. Devices,
# found by the serials the host attached them with since the guest names
# hot-added disks in probe order: h2share-a and -b for the cluster, -c for
# the two PFS, -d, -e and -f for the small files, each a fresh volume
# labelled ROOT.
set -u
TARGET=431048619 MLO=410000000 MHI=452000000
GAP=50331648
h1='' h2='' clid=''
db=$(sysctl -n vm.dirty_background_bytes) dbr=$(sysctl -n vm.dirty_background_ratio)
dy=$(sysctl -n vm.dirty_bytes) dyr=$(sysctl -n vm.dirty_ratio)
cleanup() {
	cd /
	for m in /mnt/h2mq /mnt/h2mp /mnt/h2ma /mnt/h2mb /mnt/h2mc /mnt/h2ms; do
		umount $m 2>/dev/null
	done
	if [ "$db" = 0 ]; then sysctl -qw vm.dirty_background_ratio=$dbr; else sysctl -qw vm.dirty_background_bytes=$db; fi
	if [ "$dy" = 0 ]; then sysctl -qw vm.dirty_ratio=$dyr; else sysctl -qw vm.dirty_bytes=$dy; fi
}
trap cleanup EXIT
mount -t debugfs none /sys/kernel/debug 2>/dev/null
mkdir -p /mnt/h2ma /mnt/h2mb /mnt/h2mc /mnt/h2mq /mnt/h2mp /mnt/h2ms
for d in a b c d e f; do
	n=0
	while [ ! -b /dev/disk/by-id/virtio-h2share-$d ] && [ $n -lt 30 ]; do sleep 1; n=$((n + 1)); done
	[ -b /dev/disk/by-id/virtio-h2share-$d ] || { echo "multi setup VOID no disk with serial h2share-$d"; exit 0; }
done
A=$(readlink -f /dev/disk/by-id/virtio-h2share-a)
B=$(readlink -f /dev/disk/by-id/virtio-h2share-b)
C=$(readlink -f /dev/disk/by-id/virtio-h2share-c)
D=$(readlink -f /dev/disk/by-id/virtio-h2share-d)
E=$(readlink -f /dev/disk/by-id/virtio-h2share-e)
F=$(readlink -f /dev/disk/by-id/virtio-h2share-f)

# Root's margin on a mount, free and reserve, from statfs: f_bfree is the
# free count and f_bavail the free count less the whole reserve.
margin() {
	set -- $(stat -f -c "%f %a %S" "$1")
	f=$(($1 * $3)) r=$((($1 - $2) * $3))
	echo $((f - r / 2)) $f $r
}
# The sum of every hammer2 bdi's BdiWritten, or nothing when no stats
# file is readable (no debugfs, no bdi), since a sum over none reads 0
# and would pass every window.
written() {
	t=0 n=0
	for s in /sys/kernel/debug/bdi/hammer2-*/stats; do
		[ -r "$s" ] || continue
		t=$((t + $(sed -n "s/^BdiWritten: *\([0-9]*\) kB/\1/p" "$s")))
		n=$((n + 1))
	done
	[ $n -gt 0 ] && echo $t
}
# Not judged: each bdi's written count, the filled volume's free blocks,
# and the page and reclaim counters, for reading a window that did not
# hold.
wdiag() {
	for s in /sys/kernel/debug/bdi/hammer2-*/stats; do
		[ -r "$s" ] || continue
		d=${s%/stats}
		printf "%s %s/%s/%s " "${d##*/}" \
		    "$(sed -n "s/^BdiWritten: *\([0-9]*\) kB/\1/p" "$s")" \
		    "$(sed -n "s/^BdiDirtied: *\([0-9]*\) kB/\1/p" "$s")" \
		    "$(sed -n "s/^BdiWriteback: *\([0-9]*\) kB/\1/p" "$s")"
	done
	printf "avail %s " "$(stat -f -c %a "$1")"
	awk "/^(nr_dirty|nr_writeback|pgscan_kswapd|pgscan_direct) / {printf \"%s %s \", \$1, \$2}" /proc/vmstat
	awk "/^MemFree:/ {print \"MemFree\", \$2}" /proc/meminfo
}
# Every hammer2 bdi's min_ratio set to $1, read back; fails on none found
# or one that did not take, since a write the kernel refuses past the sum
# of 100 is accepted by the shell either way. "share" is 40, or 90 split
# among the bdis where that is less: a module with a bdi per superblock
# (before 1.0.107) gives the cluster three, each holding one X at most,
# and 30 of 1.6 GB is still above one X.
ratio() {
	v=$1
	set -- /sys/class/bdi/hammer2-*/min_ratio
	[ -e "$1" ] || return 1
	if [ "$v" = share ]; then
		v=$((90 / $#)); [ $v -gt 40 ] && v=40
	fi
	for r; do
		echo "$v" > "$r" 2>/dev/null
		[ "$(cat "$r")" = "$v" ] || return 1
	done
}
remount_cluster() {
	umount /mnt/h2mq; umount /mnt/h2mb; umount /mnt/h2ma
	echo 3 > /proc/sys/vm/drop_caches
	mount -t hammer2 $A@ROOT /mnt/h2ma && mount -t hammer2 $B@ROOT /mnt/h2mb &&
	    mount -t hammer2 $A@CL /mnt/h2mq
}
remount_pfs() {
	umount /mnt/h2mp; umount /mnt/h2mc
	echo 3 > /proc/sys/vm/drop_caches
	mount -t hammer2 $C@ROOT /mnt/h2mc && mount -t hammer2 $C@P2 /mnt/h2mp
}
ddw() {
	o=$(dd if=/dev/urandom of="$1" bs=64k count=$2 2>&1)
	b=$(echo "$o" | sed -n "s/^\([0-9]*\) bytes.*/\1/p")
	echo "${b:-0} $(echo "$o" | grep -qi "no space" && echo ENOSPC || echo ok)"
}

# shape name fill-mount first-file second-file remount-command
shape() {
	name=$1 fm=$2 f1=$3 f2=$4 remount=$5
	set -- $(margin "$fm"); m=$1
	i=0
	while [ $i -lt 30 ] && [ "$m" -gt "$MHI" ]; do
		n=$(( (m - TARGET) / 2 / 65536 )); [ $n -lt 1 ] && n=1
		dd if=/dev/urandom of="$fm/fill.$i" bs=64k count=$n status=none 2>/dev/null
		sync
		i=$((i + 1)); set -- $(margin "$fm"); m=$1
	done
	set -- $(margin "$fm"); m=$1 free=$2 res=$3
	if [ "$m" -lt "$MLO" ] || [ "$m" -gt "$MHI" ]; then
		echo "multi $name VOID margin $m after $i fill steps, outside $MLO to $MHI"
		return
	fi
	x=$(( (free - 2 * res - 25165824) / 65536 ))
	sysctl -qw vm.dirty_background_bytes=1600000000 vm.dirty_bytes=2400000000
	$remount || { echo "multi $name VOID remount failed"; return; }
	ratio share || { echo "multi $name VOID min_ratio did not take"; return; }
	sync; echo 3 > /proc/sys/vm/drop_caches
	w0=$(written)
	[ -n "$w0" ] || { echo "multi $name VOID no hammer2 bdi stats readable"; return; }
	echo "multi $name window go: $(wdiag "$fm")"
	set -- $(ddw "$f1" $x); b1=$1 e1=$2
	w1=$(written)
	[ -n "$w1" ] || { echo "multi $name VOID no hammer2 bdi stats readable"; return; }
	echo "multi $name window first: $(wdiag "$fm")"
	set -- $(ddw "$f2" $x); b2=$1 e2=$2
	echo "multi $name window second: $(wdiag "$fm")"
	echo "multi $name RESULT margin $m free $free reserve $res X $((x * 65536)) first $b1 $e1 second $b2 $e2 written-before-second $((w1 - w0)) kB"
	h1=$(sha256sum "$f1" "$f2" 2>/dev/null | cut -d" " -f1)
	sync
	ratio 0
}

# The cluster: A and B, CL a MASTER on both, mounted from A; B's
# ROOT is filled, so CL's free count is vdd's.
mount -t hammer2 $A@ROOT /mnt/h2ma &&
    hammer2 -s /mnt/h2ma pfs-create CL >/dev/null 2>&1 &&
    clid=$(hammer2 -s /mnt/h2ma pfs-clid CL 2>/dev/null) &&
    mount -t hammer2 $B@ROOT /mnt/h2mb &&
    hammer2 -s /mnt/h2mb -t MASTER -u "$clid" pfs-create CL >/dev/null 2>&1 &&
    mount -t hammer2 $A@CL /mnt/h2mq ||
    { echo "multi cluster VOID setup failed"; clid=; }
if [ -n "$clid" ]; then
	shape cluster /mnt/h2mb /mnt/h2mq/w1 /mnt/h2mb/w2 remount_cluster
	remount_cluster &&
	    h2=$(sha256sum /mnt/h2mq/w1 /mnt/h2mb/w2 2>/dev/null | cut -d" " -f1)
	echo "multi cluster hashes $(echo "$h1" | grep -c .) before, $(echo "${h2:-}" | grep -c .) read back, $( [ "$h1" = "${h2:-}" ] && echo same || echo differ)"
	umount /mnt/h2mq; umount /mnt/h2mb; umount /mnt/h2ma
fi

# small name device files size [write [offset]]: the small files' shape
# on one fresh volume. The byte is read back from where it was put: the
# first of each file, or with an offset the last, which is the byte only
# in a file that grew. rest hashes what the byte's write must leave alone
# in every file: all but its first byte, or with an offset the file as it
# was made. A write into one page of a block dirties the block's other
# pages, and those are the bytes that would show one dirtied unread.
# The mapped store also zeroes each file past its third page, so its
# block is written at another physical size than it had; what it must
# leave alone is the first three pages less their first byte, hashed as
# hex with that byte cut from each file's line.
rest() {
	if [ -z "$how" ]; then head -q -c 12288 $mp/s/f* | od -An -v -tx1 -w12288 | cut -c4-
	elif [ -z "$at" ]; then tail -q -c +2 $mp/s/f*; else head -q -c $sz $mp/s/f*; fi 2>/dev/null |
	    sha256sum | cut -c1-16
}
small() {
	name=$1 dv=$2 NF=$3 sz=$4 how=${5:-} at=${6:-} mp=/mnt/h2ms
	rd=head; [ -z "$at" ] || rd=tail
	mount -t hammer2 $dv@ROOT $mp && mkdir $mp/s &&
	    tr -d Z < /dev/urandom | head -c $((NF * sz)) | split -b $sz -a 5 -d - $mp/s/f ||
	    { echo "multi $name VOID setup failed"; return; }
	sync
	set -- $(margin $mp); f=$2 r=$3
	i=0
	while [ $i -lt 30 ] && [ $((f - 2 * r - GAP)) -gt 8388608 ]; do
		n=$(( (f - 2 * r - GAP) / 2 / 65536 )); [ $n -lt 1 ] && n=1
		dd if=/dev/urandom of=$mp/fill.$i bs=64k count=$n status=none 2>/dev/null
		sync
		i=$((i + 1)); set -- $(margin $mp); f=$2
	done
	over=$((f - 2 * r))
	nf=$(ls $mp/s | wc -l); z0=$($rd -q -c1 $mp/s/f* 2>/dev/null | tr -cd Z | wc -c)
	if [ "$nf" != $NF ] || [ "$z0" != 0 ] || [ $over -le 0 ] || [ $over -gt $((GAP + 8388608)) ]; then
		echo "multi $name VOID $nf files, $z0 holding the byte already, $over bytes above twice the reserve after $i fill steps"
		umount $mp; return
	fi
	# the hash of no input would compare equal to itself after the run
	r0=$(rest); r1=none
	[ "$r0" != e3b0c44298fc1c14 ] || { echo "multi $name VOID the files' other bytes did not read"; umount $mp; return; }
	sysctl -qw vm.dirty_background_bytes=1600000000 vm.dirty_bytes=2400000000
	umount $mp; echo 3 > /proc/sys/vm/drop_caches
	mount -t hammer2 $dv@ROOT $mp || { echo "multi $name VOID remount failed"; return; }
	ratio share || { echo "multi $name VOID min_ratio did not take"; umount $mp; return; }
	sync; echo 3 > /proc/sys/vm/drop_caches
	w0=$(written)
	[ -n "$w0" ] || { echo "multi $name VOID no hammer2 bdi stats readable"; umount $mp; return; }
	[ -z "$how" ] || find $mp/s -type f -exec cat {} + > /dev/null
	t0=$(date +%s%N)
	set -- $(/tmp/h2mmaptest $mp/s/f each 0 $NF $how $at)
	a=${1:-0} x=${2:-0}
	w1=$(written) ms=$(( ($(date +%s%N) - t0) / 1000000 ))
	sync -f $mp; sr=$?
	ratio 0
	[ $((a + x)) = $NF ] || { echo "multi $name VOID the exerciser counted $a and $x for $NF files"; umount $mp; return; }
	# A volume that does not mount again kept nothing a reader can have.
	k=0 u=$NF
	umount $mp; echo 3 > /proc/sys/vm/drop_caches
	if mount -t hammer2 $dv@ROOT $mp; then
		k=$($rd -q -c1 $mp/s/f* 2>/tmp/h2small.err | tr -cd Z | wc -c); u=$(wc -l < /tmp/h2small.err)
		r1=$(rest)
		umount $mp
	fi
	echo "multi $name RESULT files $NF over $over accepted $a refused $x kept $k unreadable $u sync $sr written-in-loop $((w1 - w0)) kB in $ms ms rest $([ "$r0" = "$r1" ] && echo same || echo differ)"
}
small warm $D 16000 20480 write
small map $E 16000 20480
small grow $F 8000 61440 write 65535

# The larger folio's shape, on $F.
part() {
	mp=/mnt/h2ms NF=44
	mount -t hammer2 $F@ROOT $mp && rm -rf $mp/s $mp/fill.* 2> /tmp/h2part.err ||
	    { echo "multi part VOID setup failed: $(tail -n 1 /tmp/h2part.err)"; return; }
	# ahead of the mkdir: the shape before this one left the volume at its reserve
	for i in 1 2; do sync; hammer2 -s $mp bulkfree $mp > /dev/null 2>&1 || { echo "multi part VOID bulkfree failed"; umount $mp; return; }; done
	mkdir $mp/s 2> /tmp/h2part.err || { echo "multi part VOID setup failed: $(tail -n 1 /tmp/h2part.err)"; umount $mp; return; }
	sync; set -- $(margin $mp); f=$2 r=$3 fl=$((NF * 1048576))
	i=0
	while [ $i -lt 30 ] && [ $((f - 2 * r - GAP - fl)) -gt 8388608 ]; do
		n=$(( (f - 2 * r - GAP - fl) / 2 / 65536 )); [ $n -lt 1 ] && n=1
		dd if=/dev/urandom of=$mp/fill.$i bs=64k count=$n status=none 2>/dev/null
		sync
		i=$((i + 1)); set -- $(margin $mp); f=$2
	done
	sysctl -qw vm.dirty_background_bytes=1600000000 vm.dirty_bytes=2400000000
	umount $mp; echo 3 > /proc/sys/vm/drop_caches
	mount -t hammer2 $F@ROOT $mp || { echo "multi part VOID remount failed"; return; }
	ratio share || { echo "multi part VOID min_ratio did not take"; umount $mp; return; }
	# Written here, a MiB a call, which makes a folio of a MiB.  A file read
	# from its start gets the smallest folio first, whatever its size.
	tr -d Z < /dev/urandom | head -c $fl | split -b 1048576 -a 5 -d - /dev/shm/h2pf &&
	    for x in /dev/shm/h2pf*; do dd if=$x of=$mp/s/f${x#/dev/shm/h2pf} bs=1M status=none || break; done &&
	    sync && [ "$(find $mp/s -size 1048576c | wc -l)" = $NF ] ||
	    { echo "multi part VOID its files were not written"; rm -f /dev/shm/h2pf*; umount $mp; return; }
	rm -f /dev/shm/h2pf*; set -- $(margin $mp); f=$2 r=$3	# ratio() took r
	over=$((f - 2 * r)) root=$((r / 2))
	[ $over -gt $fl ] && [ $over -le $((GAP + 8388608)) ] || {
		echo "multi part VOID $over bytes above twice the reserve after $i fill steps"; umount $mp; return; }
	w0=$(written) t0=$(date +%s%N)
	set -- $(/tmp/h2mmaptest $mp/s/f each 0 $NF write); a=${1:-0}
	w1=$(written) dty=$(awk '/^Dirty:/ {print $2}' /proc/meminfo)
	dd if=/dev/urandom of=$mp/last bs=1M 2> /tmp/h2part.err; e=$(grep -ci "no space" /tmp/h2part.err)
	ms=$(( ($(date +%s%N) - t0) / 1000000 ))
	sync -f $mp; sr=$?
	ratio 0
	# below the reserve nothing is available, and margin() has no reserve to read
	left=$(($(margin $mp | cut -d" " -f2) - root)) got=$(stat -c %s $mp/last)
	umount $mp; echo 3 > /proc/sys/vm/drop_caches; k=0
	mount -t hammer2 $F@ROOT $mp && { k=$(head -q -c1 $mp/s/f* | tr -cd Z | wc -c); umount $mp; }
	echo "multi part RESULT files $NF over $over changed $a dirty $dty kB written-before $((w1 - w0)) kB last $got refused $e left $left kept $k sync $sr in $ms ms"
}
part

# Two PFS on one volume: C's ROOT and P2, ROOT filled.
h1='' h2=''
mount -t hammer2 $C@ROOT /mnt/h2mc &&
    hammer2 -s /mnt/h2mc pfs-create P2 >/dev/null 2>&1 &&
    mount -t hammer2 $C@P2 /mnt/h2mp ||
    { echo "multi pfs VOID setup failed"; exit 0; }
shape pfs /mnt/h2mc /mnt/h2mp/w1 /mnt/h2mc/w2 remount_pfs
remount_pfs &&
    h2=$(sha256sum /mnt/h2mp/w1 /mnt/h2mc/w2 2>/dev/null | cut -d" " -f1)
echo "multi pfs hashes $(echo "$h1" | grep -c .) before, $(echo "${h2:-}" | grep -c .) read back, $( [ "$h1" = "${h2:-}" ] && echo same || echo differ)"

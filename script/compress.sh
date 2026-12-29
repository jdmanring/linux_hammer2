#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether files that compress read back as they were written, however their
# blocks were compressed: going on from the last save, eight side by side, or
# a second time by the stronger LZ4 where nobody waits.
#
#   save     three rounds of 4,000 small writes to four files at their end and
#            over their last blocks, with cuts, most of them followed by an
#            fsync: at least 1,500 blocks went on from their last save.  Then
#            400 saves of a log that stays under 64 KiB, where the driver has
#            to look for what changed: at least 250 went on.
#   bulk     runs of up to 2 MiB to four files, by write and through a mapping,
#            while another process syncs without a pause, with LZ4 and zlib.
#   batch    one file of the guest's programs, written and synced with one task
#            compressing and with eight: the same bytes, and as much room but
#            for 2 MiB, which shared blocks may move.
#   spare    a set of programs left to the driver's own sync is smaller than
#            the same set synced by request, and only the first is compressed
#            a second time.  Needs the kernel's lz4hc_compress module.
#   store    script/hammer2-recompress.py stores 200 libraries again by zlib:
#            their bytes and times stay, their room falls by a quarter or
#            more, and a file held open, or opened meanwhile, keeps its setting.
#
# Every file is compared after a remount.  Debug builds unpack each block that
# went on from a save and warn where it reads back wrong.
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's kernel.
# H2_ARM names the steps to run, all of them by default, and H2_RECOMPRESS
# another program for the last.  Needs the fleet;
# exits 2 without it, 1 on a failed check.
set -u
cd "$(dirname "$0")/.." || exit 2
ARMS=${H2_ARM:-save bulk batch spare store}
for x in $ARMS; do case $x in save|bulk|batch|spare|store) ;; *) echo "COULD-NOT-RUN: no step $x"; exit 2 ;; esac; done
[ -n "$(echo $ARMS)" ] || { echo "COULD-NOT-RUN: H2_ARM names no step"; exit 2; }
RC=${H2_RECOMPRESS:-script/hammer2-recompress.py}
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=$FIX/compress.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2; B=$(mktemp) || exit 2
trap 'rm -f "$T" "$B"' EXIT
cc -Wall -Wextra -O2 -static -o "$B" test/compress-save.c || { echo "COULD-NOT-RUN: test/compress-save.c does not compile"; exit 2; }
nf=0; nc=0
arm() { case " $ARMS " in *" $1 "*) ;; *) return 1 ;; esac; }
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
num() { sed -n "s/^  guest $1 \([0-9]*\)\$/\1/p" "$T" | head -n 1; }
less() {	# description, a, b: both read, and a at most b
	nc=$((nc + 1))
	[ -n "$2" ] && [ -n "$3" ] && [ "$2" -le "$3" ] && echo "  ok    $1 ($2, $3)" ||
		{ echo "  FAIL  $1 (${2:-none}, ${3:-none})"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1; virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
up() {	# a booted guest with the volume attached and the module copied
	virsh start $GUEST >/dev/null 2>&1 || { sleep 5; virsh start $GUEST >/dev/null 2>&1; }
	i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
	kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
	[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2compress >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
	scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$B" "$GUEST_SSH:/tmp/compress-save" &&
	    scp -q "$RC" "$GUEST_SSH:/tmp/recompress.py" &&
	    $SSH "$GUEST_SSH" chmod 755 /tmp/compress-save || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
}
rm -f "$IMG"; truncate -s "${H2_SIZE:-4G}" "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
echo "compress: module $(sha256sum "$KO" | cut -c1-16), steps $ARMS"
up
{ echo "ARMS='$ARMS'"; cat <<"REMOTE"; } | timeout 5000 $SSH "$GUEST_SSH" sh 2>&1 | sed "s/^/  guest /" | tee -a "$T"
arm() { case " $ARMS " in *" $1 "*) ;; *) return 1 ;; esac; }
dmesg -C; echo h2ring-start > /dev/kmsg
modprobe lz4hc_compress 2>/dev/null
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2compress ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2compress); m=/mnt/h2c; P=/sys/module/hammer2/parameters; S=/dev/shm/h2c
mkdir -p $m $S
mnt() { mount -t hammer2 $d@ROOT $m || { echo "mount failed"; exit 9; }; }
again() { cd /; umount $m; echo 3 > /proc/sys/vm/drop_caches; mnt; }
count() { cat $P/$1 2>/dev/null || echo 0; }
same() {	# shadow directory, directory: how many files are the same
	n=0; for f in $(cd $1 && find . -type f); do cmp $1/$f $2/$f && n=$((n + 1)); done; echo $n
}
mnt
if arm save; then
	a=$(count comp_joined)
	for s in 1 2 3; do mkdir -p $m/save/$s $S/save/$s; /tmp/compress-save $m/save/$s $S/save/$s $s save || echo "save failed"; done
	echo "gone on $(($(count comp_joined) - a))"
	# a log that stays in its first block, whose folios do not say what changed
	a=$(count comp_joined); mkdir $m/save/log $S/save/log; for f in $m $S; do : > $f/save/log/f; done
	i=0; while [ $i -lt 400 ]; do for f in $m $S; do echo "line $i of a log that is saved as it grows, $((i * 7919 % 1000003))" >> $f/save/log/f; done; sync $m/save/log/f; i=$((i + 1)); done
	echo "small on $(($(count comp_joined) - a))"
	again; echo "save whole $(same $S/save $m/save)"; rm -r /dev/shm/h2c/save
fi
if arm bulk; then
	for c in lz4 zlib; do
		mkdir -p $m/bulk/$c $S/bulk/$c; hammer2 setcomp $c $m/bulk/$c > /dev/null || echo "setcomp failed"
		: > /tmp/h2syncing; (n=0; while [ -e /tmp/h2syncing ]; do sync -f $m; n=$((n + 1)); done; echo "syncs beside $c $n") & bg=$!
		/tmp/compress-save $m/bulk/$c $S/bulk/$c 7 bulk || echo "bulk failed"
		rm /tmp/h2syncing; wait $bg
	done
	again; echo "bulk whole $(same $S/bulk $m/bulk)"; rm -r /dev/shm/h2c/bulk
fi
if arm batch; then
	find /usr/bin /usr/lib -xdev -type f -size +16k -size -32768k | LC_ALL=C sort | tr '\n' '\0' | xargs -0 cat 2>/dev/null | head -c 64M > $S/prog
	for c in lz4 zlib; do for t in 1 8; do
		echo $t > $P/comp_tasks || echo "no comp_tasks"
		mkdir $m/batch; hammer2 setcomp $c $m/batch > /dev/null || echo "setcomp failed"
		cp $S/prog $m/batch/f; sync -f $m; again
		cmp $S/prog $m/batch/f && echo "batch $c$t whole"; echo "room $c$t $(du -k $m/batch/f | cut -f1)"
		rm -r /mnt/h2c/batch; again	# the next copy finds nothing to share
	done; done
	rm $S/prog
fi
if arm spare && [ -e $P/comp_again ]; then
	find /usr/bin /usr/lib -xdev -type f -size +1k -size -32768k | LC_ALL=C sort | awk 'NR % 5 == 1' | head -n 1200 > /tmp/set
	# the background writer may have a program waiting for it, so what it takes is not tried again: it is held off,
	# by the limits and by the volume's share of them, which a new mount has none of
	sysctl -qw vm.dirty_background_bytes=1600000000 vm.dirty_bytes=2400000000
	# who wrote is printed from the kernel's own trace, which has no line for the batches of the driver's round
	E=/sys/kernel/tracing; mountpoint -q $E || mount -t tracefs none $E; E=$E/events/writeback/writeback_start
	for s in left asked; do
		for b in /sys/class/bdi/hammer2-*/min_ratio; do echo 40 > $b || echo "min_ratio not set"; done
		echo > ${E%/events*}/trace; echo 1 > $E/enable
		mkdir $m/spare; a=$(count comp_again); tar cf - -T /tmp/set 2>/dev/null | tar xf - -C $m/spare
		if [ $s = asked ]; then sync; else
			i=0; while [ $i -lt 40 ] || { [ $i -lt 120 ] && [ "$(awk '/^(Dirty|Writeback):/ {n += $2} END {print n}' /proc/meminfo)" -ge 512 ]; }; do sleep 1; i=$((i + 1)); done
		fi
		echo 0 > $E/enable; echo "written $s by $(grep -o 'bdi hammer2.*reason=[a-z_]*' ${E%/events*}/trace | sed 's/.*reason=//' | sort | uniq -c | tr -s ' \n' ' ')"
		echo "again $s $(($(count comp_again) - a))"; echo "room $s $(du -sk $m/spare | cut -f1)"
		again; n=0; while read -r f; do cmp "$f" "$m/spare$f" && n=$((n + 1)); done < /tmp/set; echo "$s whole $n of $(wc -l < /tmp/set)"
		rm -r /mnt/h2c/spare; again
	done
fi
if arm store; then
	mkdir $m/store; find /usr/lib -xdev -type f -name '*.so*' -size +64k | LC_ALL=C sort | head -n 200 > /tmp/set
	while read -r f; do cp -p --parents "$f" $m/store; done < /tmp/set; sync -f $m
	all() { while read -r f; do echo "$m/store$f"; done < /tmp/set; }
	stamps() { all | tr '\n' '\0' | xargs -0 stat -c '%n %y %s' | sha256sum; }
	told() { printf '%s' "$1" | sed 's/.*: //'; }
	method() { hammer2 printinode "$1" | sed -n 's/.*comp_algo = \([0-9]*\).*/\1/p'; }
	t=$(stamps); echo "store set $(wc -l < /tmp/set)"; echo "store before $(du -sk $m/store | cut -f1)"
	f=$(all | head -n 1); a=$(method "$f"); sleep 60 < "$f" & bg=$!; sleep 1
	echo "store held: $(told "$(python3 /tmp/recompress.py zlib:6 "$f")")"; [ "$(method "$f")" = "$a" ] && echo "store held kept"; kill $bg; wait $bg 2>/dev/null
	all | tr '\n' '\0' | xargs -0 python3 /tmp/recompress.py zlib:6 > /tmp/told; echo "store rc $?"
	echo "store again $(grep -c ': stored again$' /tmp/told)"; sync -f $m; echo "store after $(du -sk $m/store | cut -f1)"
	[ "$(stamps)" = "$t" ] && echo "store times same"
	# opened in the middle: a file of text that takes seconds
	head -c 512M /dev/zero | tr '\0' 'x' > $m/store/big; sync -f $m; a=$(method $m/store/big)
	python3 /tmp/recompress.py zlib:6 $m/store/big > /tmp/told & bg=$!
	i=0; while [ "$(awk '/LEASE/ {n++} END {print n + 0}' /proc/locks)" = 0 ] && [ $i -lt 100 ]; do sleep .05; i=$((i + 1)); done
	head -c 1 $m/store/big > /dev/null; wait $bg; echo "store opened: $(told "$(cat /tmp/told)")"
	[ "$(method $m/store/big)" = "$a" ] && echo "store opened kept"
	again; n=0; while read -r f; do cmp "$f" "$m/store$f" && n=$((n + 1)); done < /tmp/set; echo "store whole $n of $(wc -l < /tmp/set)"
	[ "$(tr -d x < $m/store/big | wc -c) $(stat -c %s $m/store/big)" = "0 536870912" ] && echo "store opened whole"
fi
cd /; umount $m; echo "umount $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep -E "cut here|WARNING:|BUG:|check code|CHECK|in two goes" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && { echo "compress: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
"$FSCK" "$IMG" >/dev/null 2>&1; echo "  host fsck $?" | tee -a "$T"
if arm save; then
	less "blocks went on from their last save" 1500 "$(num 'gone on')"
	less "saves of a log in its first block went on" 250 "$(num 'small on')"
	want "every file saved so is whole" 'guest save whole 13$'
fi
arm bulk && want "every file written beside a sync is whole" 'guest bulk whole 8$'
if arm batch; then for c in lz4 zlib; do
	want "$c with one task is whole" "guest batch ${c}1 whole\$"
	want "$c with eight tasks is whole" "guest batch ${c}8 whole\$"
	o=$(num "room ${c}1") e=$(num "room ${c}8")
	less "$c with eight tasks takes no more room" "$e" "$((${o:-0} + 2048))"
done; fi
if arm spare; then
	if grep -q 'guest again left ' "$T"; then
		less "blocks nobody waited for were compressed again" 100 "$(num 'again left')"
		want "a sync by request does not do so" 'guest again asked 0$'
		a=$(num 'room asked'); less "the set left alone is smaller by 4 percent" "$(num 'room left')" "$((${a:-0} * 96 / 100))"
		want "the set left alone is whole" 'guest left whole ([0-9]+) of \1$'
		want "the set synced by request is whole" 'guest asked whole ([0-9]+) of \1$'
	else echo "  skip  spare: the guest's kernel has no lz4hc_compress"; fi
fi
if arm store; then
	want "a file somebody holds open is passed over" 'guest store held: in use$'
	want "and keeps its setting" 'guest store held kept$'
	want "every other file is stored again" 'guest store rc 0$'
	n=$(num 'store set'); less "as many as there are" "${n:-1000000}" "$(num 'store again')"
	a=$(num 'store before'); less "their room falls by a quarter" "$(num 'store after')" "$((${a:-0} * 3 / 4))"
	want "their times are the same" 'guest store times same$'
	want "their bytes are the same" 'guest store whole ([0-9]+) of \1$'
	want "a file opened meanwhile is given up" 'guest store opened: given up, somebody opened it$'
	want "it keeps its setting" 'guest store opened kept$'
	want "and its bytes" 'guest store opened whole$'
fi
want "fsck_hammer2 passes" 'host fsck 0$'
want "umount returned 0" 'guest umount 0$'
want "rmmod returned 0" 'guest rmmod 0$'
echo "compress: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "compress: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
want "lockdep is still on" 'guest debug_locks (1|none)$'
[ $nf = 0 ] || exit 1
exit 0

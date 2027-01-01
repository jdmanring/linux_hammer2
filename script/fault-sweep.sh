#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Each change to a volume with each of its disk requests failed in turn.
#
# A fault in the driver's error handling shows where one request fails at one
# moment, and a test that waits for that moment meets it by luck. The kernel's
# /proc/self/fail-nth fails the n-th request a task submits. For each op this
# mounts the volume cold, runs the op with n = 1, saves a new file and calls
# syncfs(2), mounts again and reads all that was answered for; then n = 2, and
# so on until the op ends with no request left to fail. One request fails
# once: the next read of the same block is a good one, which is how a block
# read from the wrong place shows. test/fault-sweep.c has the ops and says
# what is owed after an op that answered an error.
#
# Five arms, H2_ARM: "io" as above; "disk", which fails the n-th request to the
# disk whoever asks for it, the flusher's and the read-ahead's with the op's,
# and goes on through the syncfs; "mem", which fails the n-th allocation in
# the same way, those that may sleep too; "work", which fails an allocation of
# the module in whatever task asks, its workers with the op's, in a hundred
# places from the op's start to the end of the syncfs; and "kill", which kills the op's
# program after n ms on a disk of H2_SWEEP_IOPS requests a second, until it ends
# ahead of the kill. In all the driver's own metadata read-ahead is off unless
# H2_SWEEP_AHEAD=1: it starts the reads elsewhere, and a request of its own that
# fails is read again. One counter of a task's serves every kind of
# fault, so the kinds an arm does not mean are given a stack nobody has.
#
# A round that met no fault proves nothing, so each op has to meet one, and in
# every arm but "kill" to end with one that did not, or the run is void
# (exit 2). The controls are the modules before 41ee8e2f ("kill") and before 20d6e5d9 ("io", and
# "disk" in rewrite and append: which block is read n-th depends on the syncs before).
#
# H2_KO names a module for the guest's kernel, which needs
# CONFIG_FAULT_INJECTION with CONFIG_FAIL_MAKE_REQUEST for "io", and
# CONFIG_FAILSLAB for "mem" and "work", and that with the stack filter. H2_OPS runs some ops alone; H2_SWEEP_MOUNT has
# options for the first mount, which the volume keeps (smallblocks, savelog).
# Needs one guest; exit 2 is could-not-run, 1 a failure.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/fault-sweep.img
U=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$U/newfs_hammer2} FSCK=${H2_FSCK:-$U/fsck_hammer2} SHOW=${H2_SHOW:-$U/hammer2}
[ -x "$NEWFS" ] && [ -x "$SHOW" ] && [ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no hammer2-utils"; exit 2; }
ALL="create save mkdir symlink link rename unlink rmdir rewrite patch append shrink chmod read readdir syncfs umount mount"
ARM=${H2_ARM:-io disk mem work kill} OPS=${H2_OPS:-$ALL} MOST=${H2_ROUNDS:-900} IOPS=${H2_SWEEP_IOPS:-300} AHEAD=${H2_SWEEP_AHEAD:-0}
for x in $ARM; do case $x in io|disk|mem|work|kill) ;; *) echo "COULD-NOT-RUN: no arm $x"; exit 2 ;; esac; done
for x in $OPS; do case " $ALL many " in *" $x "*) ;; *) echo "COULD-NOT-RUN: no op $x"; exit 2 ;; esac; done
case $MOST$IOPS$AHEAD in *[!0-9]*) echo "COULD-NOT-RUN: H2_ROUNDS, H2_SWEEP_IOPS and H2_SWEEP_AHEAD are numbers"; exit 2 ;; esac
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=4 -o BatchMode=yes"
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W"' EXIT
nc=0; nf=0; void=
check() { nc=$((nc + 1)); if [ "$2" = 0 ]; then echo "  ok    $1"; else echo "  FAIL  $1: $3"; nf=$((nf + 1)); fi; }
off() {
	virsh shutdown $GUEST >/dev/null 2>&1; i=0
	while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 1; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || virsh destroy $GUEST >/dev/null 2>&1
}
cnr() { echo "fault-sweep: COULD-NOT-RUN: $*"; virsh destroy $GUEST >/dev/null 2>&1; [ $nf = 0 ] || exit 1; exit 2; }
up() {	# $1 the arm; a volume and a boot of its own, since one report turns lockdep off
	rm -f "$IMG"; truncate -s 4G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || cnr "newfs"
	virsh start $GUEST >/dev/null 2>&1; i=0
	until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 2; i=$((i+1)); [ $i -ge 90 ] && cnr "no ssh"; done
	# One lockdep report turns lockdep off until the next boot.
	dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
	[ "$dl" = 0 ] && cnr "lockdep is off on $GUEST since an earlier report"
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial H2SWEEP >/dev/null 2>&1 &&
	    $SSH "$GUEST_SSH" 'i=0; until [ -b /dev/disk/by-id/virtio-H2SWEEP ]; do [ $i -lt 30 ] || exit 1; sleep 1; i=$((i+1)); done' &&
	    scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$W/fault-sweep" "$GUEST_SSH:/tmp/" &&
	    $SSH "$GUEST_SSH" "dmesg -C; echo h2ring-start > /dev/kmsg; insmod /tmp/h2.ko && mkdir -p /mnt/r && : > /tmp/acks
		[ $AHEAD = 1 ] || echo 0 > /sys/module/hammer2/parameters/cluster_meta_read" || cnr "disk or module"
	[ $1 = kill ] || $SSH "$GUEST_SSH" sh -s $1 <<'G' || cnr "the guest's kernel has no fault to inject for the arm $1"
[ -e /proc/self/fail-nth ] && [ -d /sys/kernel/debug/fail_make_request ] && cd /sys/kernel/debug || exit 1
echo 1 > /sys/block/$(basename $(readlink -f /dev/disk/by-id/virtio-H2SWEEP))/make-it-fail || exit 1
case $1 in mem|work) [ -d failslab ] || exit 1 ;; esac
for d in fail*; do
	[ -e $d/require-end ] || continue
	if [ $1.$d = work.failslab ]; then	# where the module is in memory, and who asked goes to the trace
		a=$(cat /sys/module/hammer2/sections/.text) z=$(awk '$1 == "hammer2" { print $2 }' /proc/modules)
		echo $a > $d/require-start && printf '0x%x\n' $((a + z)) > $d/require-end && echo 32 > $d/stacktrace-depth &&
		    echo N > $d/ignore-gfp-wait && echo 0 > $d/verbose || exit 1
		# the kernel's own line is left out for the allocations that say they may fail
		mountpoint -q /sys/kernel/tracing || mount -t tracefs t /sys/kernel/tracing; T=/sys/kernel/tracing
		echo 'r:h2fail should_failslab ret=$retval:s32' > $T/kprobe_events && echo 'ret != 0' > $T/events/kprobes/h2fail/filter &&
		    echo 'stacktrace if ret != 0' > $T/events/kprobes/h2fail/trigger && echo 1 > $T/events/kprobes/h2fail/enable || exit 1
		continue
	fi
	case $1.$d in io.fail_make_request|disk.fail_make_request|mem.failslab|mem.fail_page_alloc) [ ! -e $d/ignore-gfp-wait ] || echo N > $d/ignore-gfp-wait ;;
	*) echo 1 > $d/require-start && echo 1 > $d/require-end || exit 1 ;; esac
	echo 0 > $d/verbose
done
G
	$SSH "$GUEST_SSH" "mount -t hammer2 ${H2_SWEEP_MOUNT:+-o $H2_SWEEP_MOUNT} /dev/disk/by-id/virtio-H2SWEEP@ROOT /mnt/r && mkdir /mnt/r/after && umount /mnt/r" || cnr "the first mount"
	[ $1 != kill ] || virsh blkdeviotune $GUEST vdb --total-iops-sec "$IOPS" --live >/dev/null 2>&1 || cnr "the disk is not slowed"
}
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
cc -Wall -Wextra -O2 -static -o "$W/fault-sweep" test/fault-sweep.c || { echo "COULD-NOT-RUN: test/fault-sweep.c does not compile"; exit 2; }
echo "fault-sweep: module $(sha256sum "$KO" | cut -c1-16), arms $ARM, read-ahead $AHEAD"

for arm in $ARM; do
	up $arm
	was=$nf
	for op in $OPS $([ $arm = work ] && [ -z "${H2_OPS:-}" ] && echo many); do	# 150 files, for a sync with helpers
		# what one op broke is not the next one's
		[ $was = $nf ] || { was=$nf; virsh destroy $GUEST >/dev/null 2>&1; up $arm; }
		timeout 1500 $SSH "$GUEST_SSH" sh -s $arm $op "$MOST" > "$W/op" 2>&1 <<'G'
arm=$1 op=$2 most=$3 R=/mnt/r S=/tmp/fault-sweep A=/tmp/acks
files=45 all=10; case $arm in mem|work) files=250 all=50 ;; esac	# an op allocates more often than it reads the disk
export SWEEP_DEV=$(readlink -f /dev/disk/by-id/virtio-H2SWEEP)@ROOT SWEEP_COUNT=$files
case $op in re*|patch|link|unlink|rmdir|append|shrink|chmod) [ $most -le $files ] || most=$files ;; esac	# one of the files made ahead goes in a round
stop() { echo "stopped in round $n: $*"; dmesg | grep hammer2 | tail -n 3; exit 1; }
on() { mountpoint -q $R || mount -t hammer2 $SWEEP_DEV $R || stop "no mount"; }
off() { ! mountpoint -q $R || umount $R || stop "no unmount"; echo 1 > /proc/sys/vm/drop_caches; }
n=0; met=0; over=0; refused=0; answers=; on
$S make $files $R $op - $A && sync -f $R || stop "the op's files"
while [ $n -lt $most ] && [ $over -lt 3 ]; do	# a program may end by chance ahead of one kill, or the flusher write in fewer pieces
	n=$((n + 1)); off; [ $op = mount ] || on
	l=$($S $arm $n $R $op $n $A); s=$?
	case $s in 0) met=$((met + 1)); over=0 ;; 1) case $arm in io|mem) over=3 ;; *) over=$((over + 1)) ;; esac ;; *) stop "$l" ;; esac
	answers="$answers $(echo "$l" | sed 's/.*answer \([0-9]*\) sync \([0-9]*\) .*/\1.\2/')"; on
	# what the volume does next; a device in error refuses it until the next mount
	l=$($S io 0 $R after $op$n $A); case $l in *"answer 0 sync 0 "*) ;; *) refused=$((refused + 1)) ;; esac
	off; on; last=8; [ $op != many ] || last=151; [ $((n % all)) != 0 ] || last=0	# all of it now and then and at the end
	$S check $last $R - - $A > /tmp/out || { cat /tmp/out; stop "after: $l"; }
done
off; on; $S check 0 $R - - $A > /tmp/out || { cat /tmp/out; stop "at the end"; }
off; echo "met $met of $n rounds, over $over, new files refused $refused, answers (op.sync) $(echo $answers | tr ' ' '\n' | sort | uniq -c | awk '{ printf "%s%s x%d", (NR > 1 ? ", " : ""), $2, $1 }')"
[ $arm != work ] || { echo "asked by $(awk '/h2fail:/ { c = $1; sub(/-[0-9]+$/, "", c); sub(/[0-9:\/].*/, "", c); w = 1; next }
	w && / => hammer2_/ { f = $2; sub(/[.+].*/, "", f); print c ":" f; w = 0 }' /sys/kernel/tracing/trace | sort | uniq -c | sort -rn |
	awk '{ printf "%s%s x%d", (NR > 1 ? ", " : ""), $2, $1 }')"; echo > /sys/kernel/tracing/trace; }
tail -n 1 /tmp/out; echo ended
G
		s=$?
		[ $s != 124 ] && [ $s != 255 ] || { sh script/guest-dmesg.sh $GUEST > "$IMG.klog" 2>&1; check "$arm $op: every round ends" 1 "not in 1500 s, the guest's log is in $IMG.klog"; cnr "$arm $op hangs"; }
		sed -n "s/^met /  read  $arm $op: met /p; s/^asked by /  read  $arm $op: asked by /p" "$W/op"
		grep -qx ended "$W/op"; check "$arm $op: all that was answered for is there, each block its file's own" $? "$(grep -v '^ended' "$W/op" | head -n 6 | tr '\n' ';')"
		grep -q '^met [1-9]' "$W/op" || void="$arm $op met no fault"
		[ $arm = kill ] || grep -q ' over 3,' "$W/op" || void="$arm $op has more requests than rounds"
		# a task that died in the driver holds the mount for good; the guest ends here and the image is read as a cut leaves it
		# the log is read after each op: a few hundred rounds' mounts fill the ring
		timeout 120 $SSH "$GUEST_SSH" 'umount /mnt/r 2> /dev/null; ! mountpoint -q /mnt/r || exit 1
			test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
			dmesg | grep "WARNING\|BUG\|UBSAN\|KASAN\|Oops\|left$" | head -n 5
			echo "reports $(dmesg | grep -v "Emergency mode" | grep -c "WARNING\|BUG\|UBSAN\|KASAN\|Oops\|left$")"
			dmesg -C; echo h2ring-start > /dev/kmsg' > "$W/ring" 2>&1 || {
			check "$arm $op: the volume unmounts" 1 "$(timeout 20 $SSH "$GUEST_SSH" 'dmesg | grep -m1 "kernel BUG\|KASAN:\|Oops"')"; virsh destroy $GUEST >/dev/null 2>&1; }
		[ "$(virsh domstate $GUEST)" = "shut off" ] || { grep -q 'ring whole' "$W/ring"; check "$arm $op: the guest's log was read whole" $? "the kernel ring lost its start marker"
			grep -qx 'reports 0' "$W/ring"; check "$arm $op: no kernel report" $? "$(grep -v '^ring' "$W/ring" | head -n 3 | tr '\n' ';')"; }
		cp --reflink=auto "$IMG" "$IMG.cut" || cnr "no copy of the image"
		"$FSCK" "$IMG.cut" > "$W/fsck" 2>&1; s=$?
		check "$arm $op: fsck_hammer2 finds the image sound" $s "exit $s, $(grep -i -m1 'fail\|bad\|error' "$W/fsck")"
		H2_HAMMER2=$SHOW python3 script/h2-dangling.py "$IMG.cut" ROOT > "$W/dang" 2>&1; s=$?
		check "$arm $op: every name has its inode and every inode a path from the root" $s "exit $s, $(grep -m1 . "$W/dang")"
	done
	[ "$(virsh domstate $GUEST)" != "shut off" ] || continue	# the last op's failure ended the guest
	timeout 300 $SSH "$GUEST_SSH" 'umount /mnt/r 2> /dev/null; echo "pages written alone $(cat /sys/module/hammer2/parameters/pieces_cut)"; rmmod hammer2; echo "rmmod $?"
		test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
		dmesg | grep "WARNING\|BUG\|UBSAN\|KASAN\|Oops\|left$" | head -n 5
		echo "reports $(dmesg | grep -v "Emergency mode" | grep -c "WARNING\|BUG\|UBSAN\|KASAN\|Oops\|left$")"' > "$W/down" 2>&1
	sed 's/^/  guest /' "$W/down"
	grep -q 'ring whole' "$W/down" || { echo "fault-sweep: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; off; [ $nf = 0 ] || exit 1; exit 2; }
	grep -qx 'rmmod 0' "$W/down" && grep -qx 'reports 0' "$W/down"
	check "$arm: unloaded with no kernel report" $? "$(tr '\n' ' ' < "$W/down")"
	off
done
rm -f "$IMG.cut"
echo "fault-sweep: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
[ -z "$void" ] || { echo "fault-sweep: COULD-NOT-RUN: $void" >&2; exit 2; }

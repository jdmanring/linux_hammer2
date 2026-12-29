#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# A million-file tree, written here, counted after a remount and by DragonFly.
# 0.9 asks for million-file trees with the number they produced, and a run
# without a number is not a pass. This is the first of its criteria that
# needs only the fleet: a tree of H2_TREE_FILES files under H2_TREE_FANOUT
# directories is created through the write path, synced, unmounted and
# remounted here, and every reading is a number: the create rate, the sync
# and unmount times, the memory the tree took, the count after the remount
# with the page cache dropped, the cold walk time, and DragonFly's count of
# the same volume. The kernel-warning count is scoped past the module load
# as test-enospc.sh scopes it, and lockdep is read on both sides.
#
# Exit 2 without the two guests, the tools or a kernel tree. One guest at
# a time: the Linux guest writes and is shut down, then DragonFly reads.
set -u
# Run from a private copy: the shell reads a script as it goes, so an
# edit to this file during a run lands in the middle of the run, and did.
# The copy's name says nothing about the tree, and make builds the tree
# it is run in, so the root is found from this file's own name, once, and
# an H2_REPEAT child, which runs a copy of the copy, inherits it.
if [ -z "${H2_TREE_COPY:-}" ]; then
	H2_TREE_SRC=${H2_TREE_SRC:-$(cd "$(dirname "$0")/.." && pwd)} || exit 2
	export H2_TREE_SRC
	c=$(mktemp) || exit 2
	cat "$0" > "$c"
	H2_TREE_COPY=$c exec sh "$c" "$@"
fi
trap 'rm -f "$H2_TREE_COPY"' EXIT
cd "$H2_TREE_SRC" || exit 2
FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=${H2_TREE_IMAGE:-$FIXDIR/million-tree.img}
SIZE=${H2_TREE_SIZE:-8G}
N=${H2_TREE_FILES:-1000000}
MODARGS=${H2_TREE_MODARGS:-}	# module parameters for the guest's insmod, for a control
# H2_TREE_PERF names a perf binary on the host: the guest's run is then
# recorded from the module's load to its unload under `perf record -a -g
# -k CLOCK_MONOTONIC`, and its data and the guest's kallsyms are kept in
# H2_TREE_PERF_OUT (made if absent). A profiled run's times are not
# readings; the tree-phase line slices the profile, its last two fields
# being one instant in the phases' seconds and in /proc/uptime's, which
# is that clock on a guest that never suspends.
PERF=${H2_TREE_PERF:-}
PERFOUT=${H2_TREE_PERF_OUT:-}
PERFON=:; PERFOFF=:
if [ -n "$PERF" ]; then
	[ -x "$PERF" ] || { echo "tree: COULD-NOT-RUN: H2_TREE_PERF=$PERF is not executable" >&2; exit 2; }
	[ -n "$PERFOUT" ] && mkdir -p "$PERFOUT" || { echo "tree: COULD-NOT-RUN: H2_TREE_PERF needs H2_TREE_PERF_OUT" >&2; exit 2; }
	# Started after the module loads, since perf maps the modules it finds
	# at its start and prints a later one's frames as addresses, and in a
	# subshell, so the guest script's bare wait does not wait for it.
	PERFON='(/tmp/perf record -q -a -g -F 999 -k CLOCK_MONOTONIC -o /tmp/perf.data >/dev/null 2>&1 & echo $! > /tmp/perf.pid); sleep 2'
	PERFOFF='kill -INT $(cat /tmp/perf.pid); tail --pid=$(cat /tmp/perf.pid) -f /dev/null; cat /proc/kallsyms > /tmp/kallsyms'
fi
GUESTPRE=${H2_TREE_GUESTPRE:-:}	# run on the guest before insmod, for a control (echo off > /sys/kernel/debug/kmemleak)
FAN=${H2_TREE_FANOUT:-1000}
WRITERS=${H2_TREE_WRITERS:-1}	# shells writing at once, each its share of the directories
CHURN=${H2_TREE_CHURN:-0}	# 1: delete and recreate a tenth of the tree with a snapshot taken through it, then delete the whole tree, timed
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
DFLY=${H2_DFLY_GUEST:-dragonflybsd642}
DFLY_SSH=${H2_DFLY_SSH:-root@192.168.122.42}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2")}
W=$(mktemp -d) || exit 2
# Bounded from this side, as pfs-domains.sh bounds its runs: a guest whose
# task hangs keeps sshd answering. A million files take longer than the
# other scripts' work, so the default bound is an hour.
# The bound scales on a KASAN tree, as cluster-sync.sh's does, so a slower
# kernel is not read as a hang.
RUNSECS=3600; grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=$((RUNSECS * 4))
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} ssh -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
trap 'rm -rf "$W" "$H2_TREE_COPY"' EXIT

fsck_control() {	# image; the negative control every host fsck verdict carries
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

command -v virsh >/dev/null 2>&1 || { echo "tree: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -x "$NEWFS" ] || { echo "tree: COULD-NOT-RUN: no newfs_hammer2 (H2_NEWFS)" >&2; exit 2; }
[ -x "$FSCK" ] || { echo "tree: COULD-NOT-RUN: no fsck_hammer2 (H2_FSCK)" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "tree: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
[ -d "$KDIR" ] || { echo "tree: COULD-NOT-RUN: no kernel tree at $KDIR" >&2; exit 2; }
for g in "$GUEST" "$DFLY"; do
	$VIRSH domstate "$g" >/dev/null 2>&1 || { echo "tree: COULD-NOT-RUN: no guest $g" >&2; exit 2; }
done
[ -z "$($VIRSH list --name | tr -d ' \n')" ] || {
	echo "tree: COULD-NOT-RUN: a guest is running: $($VIRSH list --name | tr '\n' ' ')" >&2; exit 2; }

# H2_REPEAT=n runs the whole thing n times and tallies the outcomes, as
# test-enospc.sh does. A lock cycle is a race, so one clean run after a
# lock change is a run and not a rate; the tally is the rate. Each run is
# a child of this copy with its own log, and a hung guest costs only its
# own run: the hang branch destroys it and the next run boots it afresh.
# Nothing is summed that was not counted: the tally asserts it saw as
# many outcomes as it ran.
repeat=${H2_REPEAT:-1}
case $repeat in
''|*[!0-9]*) echo "tree: COULD-NOT-RUN: H2_REPEAT is not a number" >&2; exit 2 ;;
esac
[ -z "$PERF" ] || [ "$repeat" -le 1 ] || { echo "tree: COULD-NOT-RUN: H2_TREE_PERF keeps one run's profile, and H2_REPEAT is $repeat" >&2; exit 2; }
if [ "$repeat" -gt 1 ]; then
	pass=0; failed=0; cnr=0; seen=0; i=1
	logdir=${H2_LOGDIR:-$(mktemp -d)} || exit 2
	mkdir -p "$logdir" || exit 2
	while [ "$i" -le "$repeat" ]; do
		log=$logdir/run-$i.log
		H2_REPEAT=1 H2_TREE_COPY= sh "$H2_TREE_COPY" > "$log" 2>&1
		st=$?
		seen=$((seen + 1))
		case $st in
		0) pass=$((pass + 1)); verdict=pass ;;
		2) cnr=$((cnr + 1)); verdict=could-not-run ;;
		*) failed=$((failed + 1)); verdict=fail ;;
		esac
		echo "run $i: $verdict"
		# The readings that tell one run from another, kept per run so
		# the tally is not the only record.
		command sed -n "s/^  \(linux   created .*\)$/      \1/p;\
		    s/^  \(linux   churn .*\)$/      \1/p;\
		    s/^  \(linux   counted .*\)$/      \1/p;\
		    s/^  \(linux   deleted .*\)$/      \1/p;\
		    s/^  \(linux   debug_locks [0-9]*\)$/      \1/p;\
		    s/^  \(linux   kernel warnings .*\)$/      \1/p;\
		    s/^  \(dfly    dragonfly counted .*\)$/      \1/p;\
		    s/^  \(FAIL .*\)$/      \1/p;\
		    s/^  \(COULD-NOT-RUN .*\)$/      \1/p;\
		    s/^\(tree: COULD-NOT-RUN.*\)$/      \1/p" "$log"
		i=$((i + 1))
	done
	echo "tree: $seen run(s), $pass pass, $failed fail, $cnr could-not-run"
	echo "tree: the runs are kept in $logdir"
	[ "$seen" -eq "$repeat" ] || {
		echo "tree: FAIL: ran $repeat but tallied $seen" >&2; exit 1; }
	# A failure outranks a run that could not judge; could-not-run alone
	# is 2, never a failure.
	[ "$failed" -eq 0 ] || exit 1
	[ "$cnr" -eq 0 ] || exit 2
	exit 0
fi

make -s clean >/dev/null 2>&1
make -s KDIR="$KDIR" >/dev/null 2>&1 || {
	echo "tree: COULD-NOT-RUN: module did not build against $KDIR" >&2; exit 2; }
KO=src/sys/fs/hammer2/hammer2.ko
built=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
[ -z "$(git status --porcelain -- src 2>/dev/null)" ] || built="$built-dirty"

rm -f "$IMG"
truncate -s "$SIZE" "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || {
	echo "tree: COULD-NOT-RUN: newfs_hammer2 failed on $IMG" >&2; exit 2; }

fail=0; ringcnr=
boot() {	# boot <guest> <ssh>; the image is attached first
	$VIRSH attach-disk "$1" "$IMG" vdb --targetbus virtio --config >/dev/null 2>&1
	$VIRSH start "$1" >/dev/null 2>&1 || { echo "  COULD-NOT-RUN  $1 did not start"; return 1; }
	n=0
	until ssh -o ConnectTimeout=3 -o BatchMode=yes "$2" true 2>/dev/null; do
		sleep 5; n=$((n + 1)); [ $n -gt 60 ] && { echo "  COULD-NOT-RUN  $1 did not answer ssh in 5 minutes, host load $(cut -d" " -f1-3 /proc/loadavg)"; return 1; }
	done
	return 0
}
down() {	# down <guest> <ssh>
	ssh -o ConnectTimeout=5 "$2" 'sync; poweroff' >/dev/null 2>&1
	n=0
	until [ "$($VIRSH domstate "$1")" = "shut off" ]; do
		sleep 3; n=$((n + 1)); [ $n -gt 60 ] && { $VIRSH destroy "$1" >/dev/null 2>&1; break; }
	done
	$VIRSH detach-disk "$1" vdb --config >/dev/null 2>&1
}

# 1. Linux writes the tree, syncs, unmounts, remounts and counts.
# Every file holds its own path, one line, so the tree is data as well as
# inodes and DragonFly can spot-check content. The shell writes with its
# own builtins, no process per file, so the rate is the driver's and not
# fork's. Times are whole seconds from date; the numbers are minutes.
per=$((N / FAN)); [ $per -gt 0 ] || per=1
cat > "$W/linux.sh" <<GUEST
dev=\$(ls /dev/vd? | tail -1); mkdir -p /mnt/tree
$GUESTPRE
rmmod hammer2 2>/dev/null; insmod /tmp/hammer2.ko $MODARGS || exit 1; dmesg -C; echo h2ring-start > /dev/kmsg
$PERFON
mem() { awk '/MemAvailable/{print \$2}' /proc/meminfo; }
mount -t hammer2 \$dev@ROOT /mnt/tree || { echo "mount failed"; exit 1; }
echo "memtotal \$(awk '/MemTotal/{print \$2}' /proc/meminfo) kB, kmemleak \$(echo stack=on > /sys/kernel/debug/kmemleak 2>/dev/null && echo on || echo off)"
echo "memavailable before \$(mem) kB"
echo "slab before \$(awk '/^Slab:/{print \$2}' /proc/meminfo) kB, unreclaimable \$(awk '/^SUnreclaim:/{print \$2}' /proc/meminfo) kB"
echo "debug_locks before \$(awk '/debug_locks:/{print \$2}' /proc/lockdep_stats)"
vm() { awk '/^(pgscan_direct|pgsteal_direct|pgscan_kswapd|pgsteal_kswapd|allocstall_normal|allocstall_movable|compact_stall|compact_fail|compact_success|nr_slab_unreclaimable|nr_file_pages|nr_dirty|workingset_refault_file) /{printf "%s=%s ", \$1, \$2}' /proc/vmstat; echo; }
echo "vmstat before \$(vm)"
t0=\$(date +%s)
# One shell per writer, each taking the directories congruent to its
# number, so W=1 is the serial tree and W>1 is the parallel build. Each
# writer reports its own count and the first refusal it met, its reason
# read from the writer's standard error, which is a file: a command
# substitution around each write to capture it forked a shell a file,
# and a profiled create's samples were 86% the shells' and 9% under any
# frame of the module.
w=0
while [ \$w -lt $WRITERS ]; do
	( d=\$w; n=0
	while [ \$d -lt $FAN ]; do
		mkdir /mnt/tree/d\$d || break
		i=0
		while [ \$i -lt $per ]; do
			echo "d\$d/f\$i" > /mnt/tree/d\$d/f\$i || {
				echo "write refused at file \$n of writer \$w: \$(tail -1 /tmp/writer\$w.err)"
				# What reclaim did, read at the moment it mattered.
				echo "vmstat at refusal \$(vm)"
				echo "buddyinfo at refusal: \$(cat /proc/buddyinfo | tr -s ' ' | tr '\n' ';')"
				echo "top slabs at refusal: \$(awk 'NR>2{print \$1, \$3*\$4/1024}' /proc/slabinfo | sort -k2 -rn | head -6 | tr '\n' ';')"
				echo "inodes cached at refusal: \$(cut -d' ' -f1-2 /proc/sys/fs/inode-nr)"
				break 2; }
			i=\$((i + 1)); n=\$((n + 1))
		done
		d=\$((d + $WRITERS))
	done
	echo "\$n" > /tmp/writer\$w.count ) 2>/tmp/writer\$w.err &
	w=\$((w + 1))
done
wait
n=0; w=0
while [ \$w -lt $WRITERS ]; do n=\$((n + \$(cat /tmp/writer\$w.count))); w=\$((w + 1)); done
d=\$(ls -d /mnt/tree/d* | wc -l)
t1=\$(date +%s)
echo "created \$n files in \$d directories in \$((t1 - t0)) s"
echo "vmstat after create \$(vm)"
echo "nofs scope \$(cat /sys/module/hammer2/parameters/nofs_scope 2>/dev/null || echo unknown)"
echo "memavailable after create \$(mem) kB"
echo "slab after create \$(awk '/^Slab:/{print \$2}' /proc/meminfo) kB, unreclaimable \$(awk '/^SUnreclaim:/{print \$2}' /proc/meminfo) kB"
if [ $CHURN = 1 ]; then
	# A tenth of the tree is deleted and written again while a snapshot
	# is taken through it. What the snapshot holds is whatever it caught;
	# the reading is that it mounts, counts, and every file in it holds
	# its own path, on both sides.
	# Milliseconds: in whole seconds a churn of about four read 4 against
	# 5 and 6 between two modules and settled nothing (n10-6-seq22). The
	# churn is timed inside its own shell, so the sleep and the snapshot's
	# wait are not in its reading.
	tc=\$(date +%s%N)
	( d=0; while [ \$d -lt $((FAN / 10)) ]; do
		rm -rf /mnt/tree/d\$d; mkdir /mnt/tree/d\$d; i=0
		while [ \$i -lt $per ]; do echo "d\$d/f\$i" > /mnt/tree/d\$d/f\$i; i=\$((i + 1)); done
		d=\$((d + 1)); done
	  echo "churn alone \$(( (\$(date +%s%N) - tc) / 1000000 )) ms" ) &
	sleep 3; ts=\$(date +%s%N)
	hammer2 snapshot /mnt/tree SNAP1 >/dev/null 2>&1; s=\$?
	echo "snapshot under churn exit \$s in \$(( (\$(date +%s%N) - ts) / 1000000 )) ms"
	wait
	echo "churn of $((FAN / 10)) directories, $((per * FAN / 10)) files deleted and written again, in \$(( (\$(date +%s%N) - tc) / 1000000 )) ms"
	t1=\$(date +%s)
fi
sync; t2=\$(date +%s)
echo "sync took \$((t2 - t1)) s"
echo "memavailable after sync \$(mem) kB"
echo "blocks used \$(stat -f -c '%b %a' /mnt/tree)"
umount /mnt/tree; s=\$?; t3=\$(date +%s)
echo "umount exit \$s in \$((t3 - t2)) s"
mount -t hammer2 \$dev@ROOT /mnt/tree || { echo "remount failed"; exit 1; }
echo 3 > /proc/sys/vm/drop_caches
t4=\$(date +%s)
# A walk's errors are read, not dropped: a name whose inode is not on the
# media prints "No such file or directory" and only lowers the count, and a
# count both sides agree on passed it (n10-6-seq22, a snapshot's d68).
c=\$(find /mnt/tree -type f 2>/tmp/walk.err | wc -l); t5=\$(date +%s)
echo "counted \$c files after remount, cold walk \$((t5 - t4)) s"
echo "tree-phase create \$t0 \$t1 sync \$t1 \$t2 umount \$t2 \$t3 walk \$t4 \$t5 at \$(date +%s) \$(cut -d' ' -f1 /proc/uptime)"
echo "walk errors \$(grep -c . /tmp/walk.err)"; head -3 /tmp/walk.err
echo "memavailable after walk \$(mem) kB"
bad=0; k=0
while [ \$k -lt 200 ]; do
	dd=\$((k * 7919 % $FAN)); ff=\$((k * 104729 % $per))
	[ -f /mnt/tree/d\$dd/f\$ff ] && [ "\$(cat /mnt/tree/d\$dd/f\$ff)" = "d\$dd/f\$ff" ] || bad=\$((bad + 1))
	k=\$((k + 1))
done
echo "spot check 200 files, \$bad wrong"
if [ $CHURN = 1 ]; then
	mkdir -p /mnt/snap
	mount -t hammer2 -o ro \$dev@SNAP1 /mnt/snap || echo "snapshot mount failed"
	sc=\$(find /mnt/snap -type f 2>/tmp/snapwalk.err | wc -l)
	echo "snapshot walk errors \$(grep -c . /tmp/snapwalk.err)"; head -3 /tmp/snapwalk.err
	sb=0; sk=0
	for f in \$(find /mnt/snap -type f | awk 'NR % 5003 == 1' | head -200); do
		[ "\$(cat \$f)" = "\${f#/mnt/snap/}" ] || sb=\$((sb + 1)); sk=\$((sk + 1))
	done
	echo "snapshot counted \$sc files, spot check \$sk files, \$sb wrong"
	umount /mnt/snap; echo "snapshot umount exit \$?"
	# The whole tree deleted, timed, and what the volume gave back: the
	# store garbage collection reading. A walk that met a name without its
	# inode leaves the tree in place instead, so the image the host keeps
	# holds the live tree beside the snapshot. rm -f is silent on such a
	# name, so what the delete left is read by a walk whose errors count.
	if [ -f /tmp/walk.err ] && [ -f /tmp/snapwalk.err ] && [ "\$(cat /tmp/walk.err /tmp/snapwalk.err | grep -c .)" = 0 ]; then
		td=\$(date +%s%N); rm -rf /mnt/tree/d*; sync
		echo "deleted the tree in \$(( (\$(date +%s%N) - td) / 1000000 )) ms, blocks used \$(stat -f -c '%b %a' /mnt/tree), memavailable \$(mem) kB"
		echo "left \$(find /mnt/tree -type f 2>/tmp/leftwalk.err | wc -l) files"
		echo "left walk errors \$(grep -c . /tmp/leftwalk.err)"; head -3 /tmp/leftwalk.err
	else
		echo "delete skipped: a walk met errors, and the image keeps the tree"
	fi
fi
umount /mnt/tree; echo "second umount exit \$?"
$PERFOFF
rmmod hammer2; echo "rmmod exit \$?"
echo "debug_locks \$(awk '/debug_locks:/{print \$2}' /proc/lockdep_stats)"
# A lockdep ceiling is the guest kernel's configuration running out, not
# a report about the driver, and it reads as neither pass nor failure
# for the lock question; the host tells them apart by this line.
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "lockdep ceiling \$(dmesg | grep -c 'BUG: MAX_LOCKDEP')"
# What turned lockdep off, when it is off: a ceiling prints no cut-here
# line and reads as nothing without this. The lockdep_stats counters
# say how close the run came even when it stayed on.
# The whole first report, not a grep of it: a lockdep report is the
# finding, and a dozen matched lines of one lose the two chains it
# names. A lockdep report prints no cut-here line, so the warning
# count below does not see it; this is what does.
dmesg | sed -n '/possible circular locking\|held lock freed\|MAX_LOCKDEP\|unlock balance\|possible recursive locking\|inconsistent lock state/,+160p' | head -170 | sed 's/^/lockdep: /'
grep -E 'lock-classes|direct dependencies|dependency chains|stack-trace entries' /proc/lockdep_stats | sed 's/^ */lockdep_stats: /'
echo "kmsg lines \$(dmesg | wc -l)"
echo "kernel warnings \$(dmesg | grep -c 'cut here\|page allocation failure\|BUG: KASAN\|Oops')"
dmesg | grep -m1 -A30 'cut here\|page allocation failure\|BUG: KASAN\|Oops' | head -32
GUEST
echo "  built from $built, $N files under $FAN directories on a $SIZE volume"
boot "$GUEST" "$GUEST_SSH" || { down "$GUEST" "$GUEST_SSH"; exit 2; }
scp -q -o ConnectTimeout=5 "$KO" "$W/linux.sh" "$GUEST_SSH:/tmp/" || { echo "tree: COULD-NOT-RUN: scp failed" >&2; down "$GUEST" "$GUEST_SSH"; exit 2; }
[ -z "$PERF" ] || scp -q -o ConnectTimeout=5 "$PERF" "$GUEST_SSH:/tmp/perf" >/dev/null 2>&1 || {
	echo "tree: COULD-NOT-RUN: could not copy perf to the guest" >&2; down "$GUEST" "$GUEST_SSH"; exit 2; }
out=$($RUN "$GUEST_SSH" 'sh /tmp/linux.sh' 2>&1); st=$?
printf '%s\n' "$out" | sed 's/^/  linux   /'
if [ -n "$PERF" ]; then
	for f in perf.data kallsyms; do
		scp -q -o ConnectTimeout=5 "$GUEST_SSH:/tmp/$f" "$PERFOUT/linux.$f" >/dev/null 2>&1 && [ -s "$PERFOUT/linux.$f" ] || {
			echo "  FAIL  the profiled run kept no $f"; fail=$((fail + 1)); }
	done
	ssh -o ConnectTimeout=5 "$GUEST_SSH" 'rm -f /tmp/perf.data /tmp/kallsyms' >/dev/null 2>&1
fi
if [ $st = 124 ]; then
	# The report a hang leaves is read before the guest is reset, through
	# the agent since ssh is usually wedged with the mount, and the guest
	# is destroyed rather than shut down, a shutdown needing the unmount
	# that hung.
	echo "  FAIL  the guest hung: the run exceeded ${H2_RUN_TIMEOUT:-$RUNSECS}s"; fail=$((fail + 1))
	sh script/guest-dmesg.sh "$GUEST" 2>&1 | sed 's/^/  hang    /'
	$VIRSH destroy "$GUEST" >/dev/null 2>&1
fi
down "$GUEST" "$GUEST_SSH"
printf '%s\n' "$out" | grep -q "^created $N files" || { echo "  FAIL  the tree was not created whole"; fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q "^counted $N files after remount" || { echo "  FAIL  the remount did not count every file"; fail=$((fail + 1)); }
if [ $CHURN = 1 ]; then
	for want in "^snapshot under churn exit 0" "^snapshot walk errors 0$" "^snapshot counted [1-9]" "^snapshot umount exit 0"; do
		printf '%s\n' "$out" | grep -q "$want" || { echo "  FAIL  wanted $want"; fail=$((fail + 1)); }
	done
	# A skipped delete has failed on its walk already, and its two lines
	# are not there to read.
	printf '%s\n' "$out" | grep -q "^delete skipped" || for want in "^left 0 files$" "^left walk errors 0$"; do
		printf '%s\n' "$out" | grep -q "$want" || { echo "  FAIL  wanted $want"; fail=$((fail + 1)); }
	done
	printf '%s\n' "$out" | grep -q "^snapshot counted [0-9]* files, spot check [1-9][0-9]* files, 0 wrong" || { echo "  FAIL  the snapshot read wrong content"; fail=$((fail + 1)); }
	snapn=$(printf '%s\n' "$out" | sed -n 's/^snapshot counted \([0-9]*\) files.*/\1/p')
	skipped=0; printf '%s\n' "$out" | grep -q "^delete skipped" && skipped=1
fi
for want in "^walk errors 0$" "^spot check 200 files, 0 wrong" "^umount exit 0 " "^second umount exit 0$" "^rmmod exit 0$" "^kmsg lines [1-9]" "^kernel warnings 0$"; do
	printf '%s\n' "$out" | grep -q "$want" || { echo "  FAIL  wanted $want"; fail=$((fail + 1)); }
done
printf '%s\n' "$out" | grep -q 'ring whole' && ! printf '%s\n' "$out" | grep -q 'ring COULD-NOT-READ' || ringcnr="$ringcnr linux"
if printf '%s\n' "$out" | grep -q "^debug_locks 0$"; then
	if printf '%s\n' "$out" | grep -q "^lockdep ceiling [1-9]"; then
		echo "  note  lockdep hit a ceiling of the guest kernel's configuration, so the"
		echo "        lock reading for this run is NOT available; not counted either way"
	else
		echo "  FAIL  lockdep turned itself off during the run"; fail=$((fail + 1))
	fi
fi
"$FSCK" "$IMG" >/dev/null 2>&1 && echo "  ok    host fsck_hammer2 after linux" || { echo "  FAIL  host fsck_hammer2 after linux"; fail=$((fail + 1)); }
fsck_control "$IMG" || fail=$((fail + 1))
# A walk that met a name without its inode keeps the image as this side
# left it, before DragonFly mounts it, since the media is the reading.
kept=0
if printf '%s\n' "$out" | grep -q "^walk errors [1-9]\|^snapshot walk errors [1-9]\|^left walk errors [1-9]"; then
	cp --sparse=always "$IMG" "$IMG.failed" && kept=1 && echo "  kept  the image as linux left it, $IMG.failed"
fi

# 2. DragonFly counts the same tree and spot-checks content.
cat > "$W/dfly.sh" <<GUEST
mkdir -p /mnt/tree
mount_hammer2 /dev/vbd1@ROOT /mnt/tree || { echo "mount failed"; exit 1; }
if [ $CHURN = 1 ]; then
	echo "dragonfly counted \$(find /mnt/tree -type f 2>/tmp/delwalk.err | wc -l | tr -d ' ') files in the deleted tree"
	echo "dragonfly deleted-tree walk errors \$(grep -c . /tmp/delwalk.err | tr -d ' ')"; head -3 /tmp/delwalk.err
	umount /mnt/tree
	mount_hammer2 /dev/vbd1@SNAP1 /mnt/tree || { echo "snapshot mount failed"; exit 1; }
fi
t0=\$(date +%s)
c=\$(find /mnt/tree -type f 2>/tmp/walk.err | wc -l | tr -d ' '); t1=\$(date +%s)
echo "dragonfly counted \$c files, walk \$((t1 - t0)) s"
echo "dragonfly walk errors \$(grep -c . /tmp/walk.err | tr -d ' ')"; head -3 /tmp/walk.err
bad=0; k=0
if [ $CHURN = 1 ]; then
	# The snapshot holds whatever the churn had written when it was
	# taken, so the sample comes from what is there, not from the plan.
	for f in \$(find /mnt/tree -type f | awk 'NR % 5003 == 1' | head -200); do
		[ "\$(cat \$f)" = "\${f#/mnt/tree/}" ] || bad=\$((bad + 1)); k=\$((k + 1))
	done
else
	while [ \$k -lt 200 ]; do
		dd=\$((k * 7919 % $FAN)); ff=\$((k * 104729 % $per))
		[ "\$(cat /mnt/tree/d\$dd/f\$ff)" = "d\$dd/f\$ff" ] || bad=\$((bad + 1))
		k=\$((k + 1))
	done
fi
echo "dragonfly spot check \$k files, \$bad wrong"
umount /mnt/tree
t2=\$(date +%s); fsck_hammer2 /dev/vbd1 >/dev/null 2>&1 && echo "dragonfly fsck clean in \$((\$(date +%s) - t2)) s"
GUEST
boot "$DFLY" "$DFLY_SSH" || { down "$DFLY" "$DFLY_SSH"; exit 2; }
scp -q -o ConnectTimeout=5 "$W/dfly.sh" "$DFLY_SSH:/tmp/" || { echo "tree: COULD-NOT-RUN: scp failed" >&2; down "$DFLY" "$DFLY_SSH"; exit 2; }
out=$($RUN "$DFLY_SSH" 'sh /tmp/dfly.sh' 2>&1)
[ $? = 124 ] && { echo "  FAIL  the guest hung: the run exceeded ${H2_RUN_TIMEOUT:-$RUNSECS}s"; fail=$((fail + 1)); }
printf '%s\n' "$out" | sed 's/^/  dfly    /'
down "$DFLY" "$DFLY_SSH"
if [ $CHURN = 1 ]; then
	# A skipped delete leaves the tree whole, so DragonFly's count of it is
	# the live tree, and the run has failed on the walk that skipped it.
	if [ $skipped = 1 ]; then
		echo "  skip  DragonFly's count of the deleted tree: this side skipped the delete"
	else
		printf '%s\n' "$out" | grep -q "^dragonfly counted 0 files in the deleted tree" || { echo "  FAIL  DragonFly found files in the deleted tree"; fail=$((fail + 1)); }
	fi
	printf '%s\n' "$out" | grep -q "^dragonfly deleted-tree walk errors 0$" || { echo "  FAIL  DragonFly's walk of the deleted tree met a name it could not open"; fail=$((fail + 1)); }
	printf '%s\n' "$out" | grep -q "^dragonfly counted $snapn files" || { echo "  FAIL  DragonFly did not count the snapshot as this side did"; fail=$((fail + 1)); }
else
	printf '%s\n' "$out" | grep -q "^dragonfly counted $N files" || { echo "  FAIL  DragonFly did not count every file"; fail=$((fail + 1)); }
fi
printf '%s\n' "$out" | grep -q "^dragonfly spot check [1-9][0-9]* files, 0 wrong" || { echo "  FAIL  DragonFly read wrong content"; fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q "^dragonfly walk errors 0$" || { echo "  FAIL  DragonFly's walk met a name it could not open"; fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q "^dragonfly fsck clean" || { echo "  FAIL  DragonFly's checker"; fail=$((fail + 1)); }
# DragonFly's walk erring where this side's did not keeps the image too,
# as DragonFly left it.
if printf '%s\n' "$out" | grep -q "^dragonfly walk errors [1-9]\|^dragonfly deleted-tree walk errors [1-9]" && [ $kept = 0 ]; then
	cp --sparse=always "$IMG" "$IMG.failed" && echo "  kept  the image as dragonfly left it, $IMG.failed"
fi
"$FSCK" "$IMG" >/dev/null 2>&1 && echo "  ok    host fsck_hammer2 after dragonfly" || { echo "  FAIL  host fsck_hammer2 after dragonfly"; fail=$((fail + 1)); }
fsck_control "$IMG" || fail=$((fail + 1))

make -s clean >/dev/null 2>&1
echo "tree: $N files written here and counted on both sides, $fail failure(s)"
[ -z "$ringcnr" ] || { echo "tree: COULD-NOT-READ: the guest's kernel ring lost its start marker:$ringcnr" >&2; exit 2; }
[ $fail = 0 ] || exit 1

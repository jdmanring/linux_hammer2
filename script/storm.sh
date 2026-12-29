#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Mixed load on a volume for a fixed time, and what it left behind.
#
# test/hammer2-storm.c runs mapped writers, write-then-fsync writers,
# fdatasync batchers and readers on one set of files at once and checks
# every cell it reads.  This builds the module and the exerciser, attaches
# a fresh volume to the guest, runs it in cycles, then unmounts,
# drops the cache, remounts and has the exerciser check every cell against
# the last write each received, and checks the image with fsck_hammer2.
# Memory available and unreclaimable slab are printed before and after, so
# a long run reports growth as a number.  It is P2's mixed-load and
# storm reading, and with H2_STORM_CYCLES in the hundreds its soak.
#
#   KDIR=~/Projects/systems/kernels/linux-7.4 bash script/storm.sh
#   H2_STORM_CYCLES=800 KDIR=... bash script/storm.sh    a soak, hours long
#
# Not a gate.  Exit 2 without the guest, the tools or a kernel tree.
set -u
cd "$(dirname "$0")/.." || exit 2
FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=$FIXDIR/storm.img
SIZE=${H2_STORM_SIZE:-8G}
# A cycle ends when its writers have written the cells the volume budget
# buys, so its length is not set here.  SECS is the ceiling a cycle may
# run for, which ends a cycle on a slow host before its count does and
# bounds the hang detection below.
SECS=${H2_STORM_SECS:-300}
FILES=${H2_STORM_FILES:-8}
CYCLES=${H2_STORM_CYCLES:-1}
# A 4 KiB cell write costs a 64 KiB block and its share of the inode's
# indirect blocks rewritten beside it, and nothing is freed until bulkfree
# runs.  A cycle is therefore sized from the volume and not from the
# clock, because a cycle that outruns the allocator dies on the reserve
# check and its checks are then about a run that was cut off.
#
# The size is a count of cell writes, which the exerciser stops at.  The
# cost of a write is a property of the format and the same at any rate,
# 60.4 to 65.9 KB over 45 cycles of five runs, where the rate of the load
# moved between 4 and 108 MB/s inside one afternoon on one host: a cycle
# given the seconds a 5 s sample of the rate bought filled the volume in
# two of those three runs.  H2_STORM_PEROP is the cost a write is charged
# at; the default is a quarter above the measured one, so the count ends
# a cycle inside its budget, and each cycle's spend is checked against
# the budget so that a format whose cost has grown past the charge fails
# here and not on the reserve.
PEROP=${H2_STORM_PEROP:-81920}
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2}
KO=${H2_KO:-src/sys/fs/hammer2/hammer2.ko}	# H2_KO: a module built elsewhere, a control's

case $SECS in ''|*[!0-9]*) echo "storm: COULD-NOT-RUN: H2_STORM_SECS is not a number" >&2; exit 2 ;; esac
case $CYCLES in ''|0|*[!0-9]*) echo "storm: COULD-NOT-RUN: H2_STORM_CYCLES is not a positive number" >&2; exit 2 ;; esac
case $PEROP in ''|0|*[!0-9]*) echo "storm: COULD-NOT-RUN: H2_STORM_PEROP is not a positive number" >&2; exit 2 ;; esac
# The volume's size in bytes, so the budget is a fraction of the volume
# the run was actually given and not of a size named here.
case $SIZE in
*G|*g) VOL=$(( ${SIZE%[Gg]} * 1024 * 1024 * 1024 )) ;;
*M|*m) VOL=$(( ${SIZE%[Mm]} * 1024 * 1024 )) ;;
*K|*k) VOL=$(( ${SIZE%[Kk]} * 1024 )) ;;
*) VOL=$SIZE ;;
esac
case $VOL in ''|0|*[!0-9]*) echo "storm: COULD-NOT-RUN: H2_STORM_SIZE=$SIZE is not a size" >&2; exit 2 ;; esac
# A cycle may spend half the volume, data and meta together.  Every cycle
# is bulkfreed and removed before the next, so nothing carries over.  The
# allocator keeps a twentieth in reserve (allocator_size / 20,
# hammer2_vfsops.c, 400 MB on an 8G volume), and a cycle that spent the
# whole volume would leave nothing for the metadata the next cycle's
# writes need.
BUDGET=$((VOL / 2))
WRITES=$((BUDGET / PEROP))
[ "$WRITES" -ge 1 ] || { echo "storm: COULD-NOT-RUN: the budget buys no write at $PEROP B each" >&2; exit 2; }
echo "storm: a cycle may spend $BUDGET B of $VOL B, $WRITES cell writes at $PEROP B each"
[ -x "$NEWFS" ] || { echo "storm: COULD-NOT-RUN: no newfs_hammer2 at $NEWFS" >&2; exit 2; }
[ -x "$FSCK" ] || { echo "storm: COULD-NOT-RUN: no fsck_hammer2 at $FSCK" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "storm: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
[ -f "$KDIR/Makefile" ] || { echo "storm: COULD-NOT-RUN: KDIR=$KDIR is not a kernel tree" >&2; exit 2; }
command -v virsh >/dev/null 2>&1 || { echo "storm: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -n "${H2_KO:-}" ] || make KDIR="$KDIR" >/dev/null 2>&1 || { echo "storm: FAIL: the module does not build against $KDIR"; exit 1; }
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W"' EXIT
cc -static -O2 -o "$W/storm" test/hammer2-storm.c 2>/dev/null || {
	echo "storm: COULD-NOT-RUN: the exerciser did not compile" >&2; exit 2; }
# The exerciser's own checks have to be able to fail before its pass means
# anything.  In memory: one case ends a run by a count of writes inside a
# minute, which a disk under $TMPDIR may not reach.
TMPDIR=/dev/shm "$W/storm" --selftest >/dev/null || { echo "storm: FAIL: the exerciser's selftest failed"; exit 1; }

ssh -o ConnectTimeout=4 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null || {
	echo "storm: COULD-NOT-RUN: $GUEST does not answer ssh" >&2; exit 2; }
guest_rel=$(ssh "$GUEST_SSH" 'uname -r' 2>/dev/null)
ko_rel=$(modinfo -F vermagic "$KO" 2>/dev/null | awk '{print $1}')
[ "$guest_rel" = "$ko_rel" ] || {
	echo "storm: COULD-NOT-RUN: the module is for $ko_rel and $GUEST runs $guest_rel" >&2; exit 2; }
# One lockdep report turns lockdep off until the next boot, and a run
# on that boot reads "no report" with nothing checking.
dl=$(ssh -o BatchMode=yes "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && {
	echo "storm: COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report; boot it again" >&2; exit 2; }

rm -f "$IMG"
truncate -s "$SIZE" "$IMG" && "$NEWFS" -L STORM "$IMG" >/dev/null 2>&1 || {
	echo "storm: COULD-NOT-RUN: newfs_hammer2 failed" >&2; exit 2; }
detach() { $VIRSH detach-disk "$GUEST" vdb --live >/dev/null 2>&1; }
detach
$VIRSH attach-disk "$GUEST" "$IMG" vdb --targetbus virtio --live >/dev/null 2>&1 || {
	echo "storm: COULD-NOT-RUN: could not attach $IMG" >&2; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$W/storm" "$GUEST_SSH:/tmp/h2storm" || {
	detach; echo "storm: COULD-NOT-RUN: copy to the guest failed" >&2; exit 2; }

run='
i=0; while [ ! -b /dev/vdb ] && [ $i -lt 10 ]; do sleep 1; i=$((i+1)); done
mem() { echo "mem available $(awk "/MemAvailable/{print \$2}" /proc/meminfo) kB, unreclaimable slab $(awk "/SUnreclaim/{print \$2}" /proc/meminfo) kB"; }
dmesg -C; echo h2ring-start > /dev/kmsg
rmmod hammer2 2>/dev/null
lsmod | command grep -q "^hammer2 " && { echo "SETUP a hammer2 module is in use on the guest"; exit 0; }
insmod /tmp/h2.ko || { echo "SETUP insmod failed"; exit 0; }
mkdir -p /mnt/storm
mount -t hammer2 /dev/vdb@STORM /mnt/storm || { echo "SETUP mount failed"; exit 0; }
ALLOC=/sys/module/hammer2/parameters
[ -r "$ALLOC/alloc_data_bytes" ] || { echo "SETUP the module has no alloc counters, so a cycle cost cannot be read"; exit 0; }
echo "before: $(mem)"
# A cell rewritten in place costs a block, and nothing is freed until
# bulkfree has run twice, so a fixed set of files fills any volume: an
# 8G one in about a minute of this load.  Each cycle therefore runs for
# a bounded time, is checked after a remount, and is then reclaimed by
# the two bulkfree passes that are the only way this filesystem frees.
# The set is removed after the passes, not before, because a remove on
# a full volume is refused by the reserve check upstream carries too.
for cyc in $(seq 1 NCYC); do
	echo "== cycle $cyc of NCYC"
	# The cost of a cycle is read from the counters the module keeps,
	# which are cumulative and never reset, so a cycle spend is the delta
	# across it.  df reports the same allocator_free field from the
	# in-memory copy and would serve as well while the volume is
	# mounted; the counters are used because they are the same reading
	# the allocator itself makes and they are already there.
	d0=$(($(cat $ALLOC/alloc_data_bytes) + $(cat $ALLOC/alloc_meta_bytes)))
	echo "cost before cycle $cyc: data $(cat $ALLOC/alloc_data_bytes) meta $(cat $ALLOC/alloc_meta_bytes)"
	/tmp/h2storm /mnt/storm CYCLEN FILES NWRITE
	echo "run exit $?"
	d1=$(($(cat $ALLOC/alloc_data_bytes) + $(cat $ALLOC/alloc_meta_bytes)))
	spent=$((d1 - d0))
	echo "cycle spend $spent B of BUDGET B"
	[ "$spent" -le BUDGET ] && echo "cycle within budget 1" || echo "cycle within budget 0"
	# A store through a shared mapping with no msync, on a file nothing
	# wrote through write(2) after its sync: the only thing carrying it to
	# the media is writeback queueing the inode for the sync.  Nothing
	# checked that before a mapped write to a synced file read back as the
	# old bytes after a remount; the exerciser above msyncs every cell.
	xfs_io -f -c "pwrite -S 0xab 0 1m" /mnt/storm/quiet >/dev/null; sync
	xfs_io -c "mmap -rw 0 1m" -c "mwrite -S 0xcd 65536 65536" -c munmap /mnt/storm/quiet
	umount /mnt/storm; echo "umount exit $?"
	sync; echo 3 > /proc/sys/vm/drop_caches
	mount -t hammer2 /dev/vdb@STORM /mnt/storm || { echo "SETUP remount failed"; exit 0; }
	if [ "$(od -A n -t x1 -j 65536 -N 1 /mnt/storm/quiet | tr -d " ")" = cd ]; then
		echo "quiet-mmap kept 1"; else echo "quiet-mmap kept 0"; fi
	/tmp/h2storm --verify /mnt/storm FILES | sed "s/^storm-/verify-/"
	for n in 1 2; do
		hammer2 -s /mnt/storm bulkfree /mnt/storm >/dev/null 2>&1
		echo "bulkfree $n of cycle $cyc exit $?"
		sync
	done
	rm -f /mnt/storm/storm.*; echo "remove of cycle $cyc exit $?"
	sync
	echo "cost after cycle $cyc: data $(cat $ALLOC/alloc_data_bytes) meta $(cat $ALLOC/alloc_meta_bytes)"
	umount /mnt/storm; echo "second umount exit $?"
	if [ "$cyc" -lt NCYC ]; then
		mount -t hammer2 /dev/vdb@STORM /mnt/storm || { echo "SETUP remount failed"; exit 0; }
	fi
done
rmmod hammer2; echo "rmmod exit $?"
echo "after unload: $(mem)"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: bug $(dmesg | grep -c "kernel BUG") oops $(dmesg | grep -ci oops) warn $(dmesg | grep -c "WARNING:") kasan $(dmesg | grep -c "BUG: KASAN") ubsan $(dmesg | grep -c "UBSAN:") lockdep $(dmesg | grep -c "possible circular locking")"
'
run=$(printf '%s' "$run" | sed "s/CYCLEN/$SECS/g; s/FILES/$FILES/g; s/NCYC/$CYCLES/g; s/NWRITE/$WRITES/g; s/BUDGET/$BUDGET/g")
# The bound is each cycle at the ceiling, a fifth of it again, and ten
# minutes for its remount, checks and two bulkfree passes.
# H2_STORM_BOUND overrides.
BOUND=${H2_STORM_BOUND:-$((CYCLES * (SECS + SECS / 5 + 600)))}
echo "storm: $CYCLES cycles, each at most $SECS s, called hung at $BOUND s"
# The guest output is streamed to a file as it arrives and read back
# from there, rather than captured into a variable that is printed
# only when ssh returns.  A soak is hours long, and a capture prints
# nothing until it ends, so a run that is making progress and a run
# that hung an hour ago look the same from here; a dropped
# connection would also take the whole run's output with it.  The
# file is the progress signal: `tail -f` it.  H2_STORM_LOG names it.
# The log goes beside the image, not in /tmp, because a reading a
# document cites has to outlive the run that produced it: a /tmp log
# is overwritten by the next run and the citation then traces to
# nothing.  H2_STORM_LOG overrides.
STORM_LOG=${H2_STORM_LOG:-$FIXDIR/storm.log}
echo "storm: guest output follows to $STORM_LOG"
# The ssh writes the log itself, so the status is its own and not a
# pipeline's, which a sh without PIPESTATUS cannot report.  A reader
# follows the log with `tail -f`; the run's own output is printed
# from the log once it returns, so a soak reports progress while it
# runs and the checks read the same bytes either way.
timeout "$BOUND" ssh -o ServerAliveInterval=15 -o ServerAliveCountMax=8 "$GUEST_SSH" "$run" > "$STORM_LOG" 2>&1
rc=$?
out=$(cat "$STORM_LOG")
printf '%s\n' "$out" | sed 's/^/  /'
if [ "$rc" -eq 124 ]; then
	# What the guest holds is read before anything is torn down, through
	# the agent since ssh may be wedged with the mount: the workers'
	# CPU time and wait channel tell a spin from a sleep, and the sysrq
	# dumps say what each is waiting on.
	echo "storm: FAIL: the guest did not finish within $BOUND s"
	sh script/guest-dmesg.sh "$GUEST" 2>&1 | sed 's/^/  hang    /'
	detach
	exit 1
fi
# A non-zero that is not 124 is the guest or its session ending without
# finishing (an ssh drop returns 255). The checks below would grade empty
# output as the subject failing, and the detach below would eject a volume
# the guest may still hold, which is the ACPI hotplug that wedges it in the
# port's own sync path. Both are avoided: this is COULD-NOT-RUN.
if [ "$rc" != 0 ]; then
	sh script/guest-dmesg.sh "$GUEST" 2>&1 | sed 's/^/  drop    /'
	detach
	echo "storm: COULD-NOT-RUN: the guest session ended rc=$rc without finishing" >&2
	exit 2
fi
# The counts below say whether the ring held a report.  Its text goes
# with the guest unless it is kept, so the ring is saved beside the log.
KLOG=${STORM_LOG%.log}.klog
if ssh -o ConnectTimeout=4 -o BatchMode=yes "$GUEST_SSH" dmesg > "$KLOG" 2>/dev/null; then
	echo "storm: the guest's kernel ring is kept at $KLOG, $(wc -l < "$KLOG") lines"
else
	echo "storm: the guest's kernel ring was not read"
fi
detach
case $out in *SETUP*) echo "storm: COULD-NOT-RUN: $(printf '%s\n' "$out" | command grep -m1 SETUP)" >&2; exit 2 ;; esac

fail=0; ringcnr=
# A worker that died is named with its role and signal by the exerciser.
printf '%s\n' "$out" | command grep '^storm-fail worker ' | sed 's/^/  FAIL  /'
# Each per-cycle line has to appear once per cycle and every one of them
# has to read clean: a grep for one clean line would pass a run whose
# first cycle was clean and whose last was not.
for want in '^storm-failures 0$' '^verify-failures 0$' '^quiet-mmap kept 1$' '^run exit 0$' '^umount exit 0$' \
    '^cycle within budget 1$' \
    '^second umount exit 0$' '^bulkfree 1 of cycle [0-9]* exit 0$' \
    '^bulkfree 2 of cycle [0-9]* exit 0$' '^remove of cycle [0-9]* exit 0$'; do
	n=$(printf '%s\n' "$out" | command grep -c "$want")
	[ "$n" -eq "$CYCLES" ] || {
		echo "  FAIL  $n lines matching $want where $CYCLES are wanted"; fail=$((fail + 1)); }
done
for want in '^rmmod exit 0$' '^log: bug 0 oops 0 warn 0 kasan 0 ubsan 0 lockdep 0$'; do
	printf '%s\n' "$out" | command grep -q "$want" || {
		echo "  FAIL  no line matching $want"; fail=$((fail + 1)); }
done
printf '%s\n' "$out" | grep -q 'ring whole' && ! printf '%s\n' "$out" | grep -q 'ring COULD-NOT-READ' || ringcnr="$ringcnr linux"
printf '%s\n' "$out" | command grep '^cost after cycle ' | sed 's/^/  note  /'
# Each cycle has to have spent bytes: a cycle that allocated nothing is a
# cycle whose clean checks are a reading about an idle filesystem.  The
# reading is the per-cycle delta, `cycle spend`, and not the cumulative
# `cost after cycle N`, which is non-zero for every cycle after the first
# whatever that cycle did: a check on the cumulative figure can only fail
# on cycle 1 and is inert after it.
n=$(printf '%s\n' "$out" | command grep -c "^cycle spend [1-9][0-9]* B")
[ "$n" -eq "$CYCLES" ] || {
	echo "  FAIL  $n cycle(s) spent bytes where $CYCLES are wanted"; fail=$((fail + 1)); }
# A run whose roles did nothing would pass every check above, so each
# role's count is required to be non-zero here as well as in the exerciser.
printf '%s\n' "$out" | command grep -q '^storm-ops .* 0$' && {
	echo "  FAIL  a role completed no operation"; fail=$((fail + 1)); }
"$FSCK" "$IMG" >/dev/null 2>&1 && echo "  ok    fsck_hammer2 clean after the run" || {
	echo "  FAIL  fsck_hammer2 after the run"; fail=$((fail + 1)); }
echo "storm: $CYCLES cycles over $FILES files, $fail failures"
[ -z "$ringcnr" ] || { echo "storm: COULD-NOT-READ: the guest's kernel ring lost its start marker:$ringcnr" >&2; exit 2; }
[ "$fail" -eq 0 ] || exit 1

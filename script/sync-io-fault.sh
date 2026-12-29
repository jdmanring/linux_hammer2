#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# I/O faults during a cluster SLAVE's synchronization, on the guest.  P4's
# fourth exit criterion, and the one this tree had no instrument for.
#
# What is being asked: when a block I/O fails underneath the synchronization
# thread, does the port fail clearly and keep the media it already wrote, or
# does it lose data or wedge?  The thread's copies reach the media through
# two paths, and both are below the block layer, which is where the kernel's
# own fail_make_request fault injector sits:
#
#   hammer2_io_buf_io()   bio_alloc + submit_bio_wait, for a block held in a
#                         buffer of the port's own;
#   the device's dirty pages, written back by sync_blockdev() from
#   hammer2_flush()'s device loop.
#
# Why fail_make_request and not the alternatives:
#   - dm-flakey and dm-dust are the usual tools and neither is built on this
#     guest (CONFIG_DM_FLAKEY and CONFIG_DM_DUST are not set), measured;
#   - fail_function is not built either;
#   - fail_make_request IS (CONFIG_FAIL_MAKE_REQUEST=y), and it fires on the
#     bio as it reaches the block layer, which is above the driver and below
#     the filesystem, so it catches both paths above.
#
# Four things make this able to fail where it aims, and each is a way a run
# here could pass while proving nothing:
#
#   - fail_make_request needs TWO conditions, not one.  should_fail_request()
#     is `bdev_test_flag(part, BD_MAKE_IT_FAIL) && should_fail(...)`, so the
#     per-device flag must be set as well as the fault attributes, through
#     /sys/block/<dev>/make-it-fail or the module's own flag.  A run that
#     sets only the attributes injects nothing.
#   - the fault is bound to the MODULE's text range with require-start/end,
#     read from the built module's symbol table (hammer2_flush and
#     hammer2_io_* are the frames a copy passes through).  A whole-device
#     fault would fail every read the guest makes, including its own root
#     filesystem, and the run would measure the guest dying rather than the
#     port's handling.
#   - the count of injected failures is read back and required nonzero.  A
#     zero means the instrument did not reach its control, which is exit 2
#     and never a pass.
#   - the trace must name a hammer2 frame.  The count alone says a failure
#     was injected; only the trace says it landed in the port.
#
# The fake pass this is written against, stated before the run: a green run
# whose injection count is zero, or whose trace names no hammer2 frame, is a
# run that failed nothing and measured nothing.  Both are checks below.
#
# Exit 0 pass, 1 fail, 2 could not run.  Needs the guest fleet and a kernel
# tree with CONFIG_FAIL_MAKE_REQUEST and CONFIG_FAULT_INJECTION_DEBUG_FS.
set -u
cd "$(dirname "$0")/.." || exit 2

GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2")}
HAMMER2=${H2_HAMMER2:-$(command -v hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/hammer2")}
# The bound scales on a KASAN tree, as cluster-sync.sh's does, so a slower
# kernel is not read as a hang.
RUNSECS=600; grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=$((RUNSECS * 4))
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} ssh -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
IMG=$FIXDIR/sync-io.img
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W"' EXIT

command -v virsh >/dev/null 2>&1 || { echo "sync-io: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -x "$NEWFS" ] || { echo "sync-io: COULD-NOT-RUN: no newfs_hammer2 (H2_NEWFS)" >&2; exit 2; }
[ -x "$FSCK" ] || { echo "sync-io: COULD-NOT-RUN: no fsck_hammer2 (H2_FSCK)" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "sync-io: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
[ -d "$KDIR" ] || { echo "sync-io: COULD-NOT-RUN: no kernel tree at $KDIR" >&2; exit 2; }
grep -q '^CONFIG_FAIL_MAKE_REQUEST=y' "$KDIR/.config" 2>/dev/null || {
	echo "sync-io: COULD-NOT-RUN: $KDIR has no CONFIG_FAIL_MAKE_REQUEST" >&2; exit 2; }
grep -q '^CONFIG_FAULT_INJECTION_DEBUG_FS=y' "$KDIR/.config" 2>/dev/null || {
	echo "sync-io: COULD-NOT-RUN: $KDIR has no FAULT_INJECTION_DEBUG_FS" >&2; exit 2; }
state=$($VIRSH domstate "$GUEST" 2>/dev/null) || {
	echo "sync-io: COULD-NOT-RUN: no guest $GUEST" >&2; exit 2; }
[ "$state" = running ] || { echo "sync-io: COULD-NOT-RUN: $GUEST is $state" >&2; exit 2; }
ssh -o ConnectTimeout=5 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null || {
	echo "sync-io: COULD-NOT-RUN: $GUEST does not answer ssh" >&2; exit 2; }

krel=$(cat "$KDIR/include/config/kernel.release" 2>/dev/null)
grel=$($RUN "$GUEST_SSH" uname -r 2>/dev/null)
[ -n "$krel" ] && [ "$krel" = "$grel" ] || {
	echo "sync-io: COULD-NOT-RUN: the module is for ${krel:-?} and $GUEST runs ${grel:-?}" >&2
	exit 2; }
# One lockdep report turns lockdep off until the next boot, and a run
# on that boot reads "no report" with nothing checking.
dl=$(ssh -o BatchMode=yes "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && {
	echo "sync-io: COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report; boot it again" >&2; exit 2; }

# fail_make_request lives under debugfs; a guest that has it configured but
# not mounted is an instrument that did not reach the control, so exit 2.
$RUN "$GUEST_SSH" '[ -d /sys/kernel/debug/fail_make_request ] || mount -t debugfs none /sys/kernel/debug 2>/dev/null; [ -d /sys/kernel/debug/fail_make_request ]' >/dev/null 2>&1 || {
	echo "sync-io: COULD-NOT-RUN: no /sys/kernel/debug/fail_make_request on $GUEST" >&2; exit 2; }

# The guest must be clean before anything is detached: a detach of a volume
# still mounted reaches the guest as an ACPI hotplug and its flush of the
# ejected device hpanics the port (measured 2026-10-13 in cluster-sync.sh).
if [ "$state" = running ]; then
	dirty=$($RUN "$GUEST_SSH" 'lsmod 2>/dev/null | grep -c "^hammer2" || true
		mount 2>/dev/null | grep -c " type hammer2" || true' 2>/dev/null | tr '\n' ' ')
	case "$dirty" in
	"0 0"*|"") ;;
	*) echo "sync-io: COULD-NOT-RUN: the guest still has a hammer2 module or mount ($dirty)" >&2; exit 2 ;;
	esac
fi

make -s clean >/dev/null 2>&1
make -s KDIR="$KDIR" >/dev/null 2>&1 || {
	echo "sync-io: COULD-NOT-RUN: module did not build against $KDIR" >&2; exit 2; }
KO=src/sys/fs/hammer2/hammer2.ko
nm -u "$KO" 2>/dev/null | grep -q '__asan' || {
	echo "sync-io: COULD-NOT-RUN: $KDIR is not a KASAN tree, so a memory report here would say nothing" >&2; exit 2; }

# The module's text extent, from its .text SECTION and not from a symbol.
# `nm` prints symbols in ALPHABETICAL order, so "the first T symbol" is an
# arbitrary address and not the start of the text: measured 2026-10-14, it
# gave 0x7d6c0 for a module whose .text spans 0x0..0x88405, so the armed range
# excluded most of the code -- including hammer2_freemap_alloc at 0xfa80 and
# every other frame below 0x7d6c0, which is why the fault never fired however
# the other gates read.  objdump -h prints the section's own VMA and size, and
# for a module it is 0 plus the size.
TEXT_OFF=$(objdump -h "$KO" 2>/dev/null | awk '$2==".text" {print $4; exit}')
TEXT_SIZE=$(objdump -h "$KO" 2>/dev/null | awk '$2==".text" {print $3; exit}')
[ -n "$TEXT_OFF" ] && [ -n "$TEXT_SIZE" ] || {
	echo "sync-io: COULD-NOT-RUN: no .text extent in $KO" >&2; exit 2; }

for d in vdb; do
	$VIRSH detach-disk "$GUEST" $d --live >/dev/null 2>&1
	$VIRSH detach-disk "$GUEST" $d --config >/dev/null 2>&1
done
rm -f "$IMG"
truncate -s 2G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || {
	echo "sync-io: COULD-NOT-RUN: newfs_hammer2 failed on $IMG" >&2; exit 2; }
if [ "$state" = running ]; then how=--live; else how=--config; fi
$VIRSH attach-disk "$GUEST" "$IMG" vdb --targetbus virtio $how >/dev/null 2>&1 || {
	echo "sync-io: COULD-NOT-RUN: could not attach $IMG" >&2; exit 2; }
n=0
until ssh -o ConnectTimeout=3 -o BatchMode=yes "$GUEST_SSH" 'test -b /dev/vdb' 2>/dev/null; do
	sleep 2; n=$((n + 1))
	[ $n -gt 30 ] && { echo "sync-io: COULD-NOT-RUN: /dev/vdb did not appear" >&2; exit 2; }
done

scp -q "$KO" "$GUEST_SSH:/tmp/hammer2.ko" || {
	echo "sync-io: COULD-NOT-RUN: could not copy the module" >&2; exit 2; }

out=$($RUN "$GUEST_SSH" sh -s "$TEXT_OFF" "$TEXT_SIZE" <<'GUEST'
set -u
rmmod hammer2 2>/dev/null
mkdir -p /mnt/h2a
dmesg -C; echo h2ring-start > /dev/kmsg
{ echo scan > /sys/kernel/debug/kmemleak && echo scan > /sys/kernel/debug/kmemleak && echo clear > /sys/kernel/debug/kmemleak; } 2>/dev/null; echo "kmemleak-cleared"	# an earlier run's leaks are its own
insmod /tmp/hammer2.ko debug=0x8000 || { echo "insmod-failed"; exit 0; }

# A MASTER set is written first and faultlessly, so the run has media to lose
# and a starting state to compare against.
mount -t hammer2 /dev/vdb@ROOT /mnt/h2a || { echo "base-mount-failed"; exit 0; }
hammer2 -s /mnt/h2a pfs-create CL >/dev/null 2>&1 || { echo "pfs-create-failed"; exit 0; }
mkdir -p /mnt/h2a/set
i=0; while [ $i -lt 200 ]; do head -c 4096 /dev/urandom > /mnt/h2a/set/f$i; i=$((i + 1)); done
sync
echo "base-files $(ls /mnt/h2a/set | wc -l)"
# Each clear below erases what came before it, so that phase is counted first.
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "base-warnings $(dmesg | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops')"
dmesg -C; echo h2ring-start > /dev/kmsg

# The fault.  fail_make_request needs the per-device make-it-fail flag AND the
# attributes; setting only one injects nothing, which is the fake pass this
# instrument is written against.
fs=/sys/kernel/debug/fail_make_request
# Disarm on EVERY exit, including the ctl-failed paths below. The fault is
# guest-wide while armed (probability 100 plus the device flag), so a run that
# returned between arming and disarming would leave the next run's I/O failing
# at random and the reading would be about this run's residue.
# require-end resets to ULONG_MAX, NOT zero.  fail_stacktrace() seeds
# `found = (require_start == 0 && require_end == ULONG_MAX)`, so writing 0
# there makes the stack filter reject every bio and the fault can never fire.
# Measured 2026-10-14: with require-end 0 and every other gate open, 82 calls
# to should_fail_bio injected nothing; with ULONG_MAX the next run injected on
# the first bio.  A disarm that writes 0 therefore poisons the guest for every
# later run, which is what the first version of this script did.
disarm() {
	echo 0 > $fs/probability 2>/dev/null
	echo 0 > $fs/times 2>/dev/null
	echo 0 > $fs/verbose 2>/dev/null
	echo 0 > /sys/block/vdb/make-it-fail 2>/dev/null
	echo 0 > $fs/require-start 2>/dev/null
	echo 0xffffffffffffffff > $fs/require-end 2>/dev/null
	echo N > $fs/task-filter 2>/dev/null
}
trap disarm 0
# Start from the reset state, because a previous run (or a previous version of
# this script) can leave require-end 0, which silently disables the fault.
echo 0 > $fs/probability
echo 0 > $fs/times
echo 0 > $fs/require-start
echo 0xffffffffffffffff > $fs/require-end
off=$1; size=$2
base=$(cat /sys/module/hammer2/sections/.text 2>/dev/null)
[ -n "$off" ] && [ -n "$size" ] && [ -n "$base" ] || { echo "ctl-failed: no offset, size or text base"; exit 0; }
lo=$(printf '0x%x' $(( base + 0x$off )) 2>/dev/null)
hi=$(printf '0x%x' $(( base + 0x$off + 0x$size )) 2>/dev/null)
[ -n "$lo" ] && [ -n "$hi" ] || { echo "ctl-failed: range arithmetic failed"; exit 0; }

# The block layer's make-it-fail takes an INTEGER, not Y/N.  Its store is
# `sscanf(buf, "%d", &i)`, so `echo Y` parses to nothing, sets no flag, and
# still returns 0: the write reports success while doing nothing, which is
# how the first run of this instrument injected 0 and passed its setup.  The
# failslab attributes take Y/N instead, and this line was copied from that
# idiom.  Read back, because the failure mode is a silent no-op.
# The fault is scoped to the WRITE TASK, not to the device.  The CL pfs
# started above has a sync thread submitting its own bios, and with
# interval 1 and probability 100 the first four bios ANY task submits consume
# the whole `times` budget -- measured 2026-10-14, four runs reporting
# `times moved 0` with every gate reading open, because the thread ate the
# budget before the write loop began.  task-filter makes the fault fire only
# for a task whose own /proc/<pid>/make-it-fail is set, and the write loop
# runs in a child that sets it.  The same scoping is what the sibling
# alloc-fault instrument uses, for the same reason.
echo Y > $fs/task-filter || { echo "ctl-failed: task-filter"; exit 0; }
echo 1 > /sys/block/vdb/make-it-fail 2>/dev/null || { echo "ctl-failed: no make-it-fail on vdb"; exit 0; }
[ "$(cat /sys/block/vdb/make-it-fail 2>/dev/null)" = 1 ] || {
	echo "ctl-failed: make-it-fail did not take (it takes an integer, not Y/N)"; exit 0; }
echo "$lo" > $fs/require-start  || { echo "ctl-failed"; exit 0; }
echo "$hi" > $fs/require-end    || { echo "ctl-failed"; exit 0; }
# The armed range is read back and must be the range intended: require-end 0
# or a value below require-start makes fail_stacktrace reject every bio, and
# the run would report injected 0 with the fault seemingly armed.
rb_lo=$(cat $fs/require-start); rb_hi=$(cat $fs/require-end)
[ "$rb_lo" = "$lo" ] && [ "$rb_hi" = "$hi" ] && [ "$rb_hi" != "0x0000000000000000" ] || {
	echo "ctl-failed: range did not take ($rb_lo..$rb_hi, wanted $lo..$hi)"; exit 0; }
echo 100 > $fs/probability || { echo "ctl-failed: probability"; exit 0; }
echo 1 > $fs/interval    || { echo "ctl-failed: interval"; exit 0; }
# A few failures, not a flood: the question is how the port takes ONE failed
# write, and a device that fails every bio measures a dead device instead.
echo 4 > $fs/times       || { echo "ctl-failed: times"; exit 0; }
echo 0 > $fs/space
echo 2 > $fs/verbose
# The arm is read back: a control that accepted the write and did not take
# would inject nothing, and every check below would pass on I/O that never
# failed.
[ "$(cat $fs/probability)" = 100 ] || { echo "ctl-failed: probability did not take"; exit 0; }
# The count of injections comes from the TRACE, not from `times`.  `times`
# decrements in should_fail_ex before fail_dump, but fail_dump is suppressed
# for FAULT_NOWARN allocations, and a bio submitted with REQ_NOWAIT carries it,
# so the counter can move without a line and a line can appear for a call the
# counter did not charge.  `dmesg -C` clears the ring so the trace below counts
# only this window.  Measured 2026-08-26 in the sibling: a run that counted an
# injection without either the trace or the module's own log line had not
# reached the code it named.
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "arm-warnings $(dmesg | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops')"
dmesg -C; echo h2ring-start > /dev/kmsg
before=$(cat $fs/times)
echo "io-range $lo $hi"
echo "require-readback $(cat $fs/require-start) $(cat $fs/require-end)"
echo "make-it-fail $(cat /sys/block/vdb/make-it-fail)"

# A write into the set with the fault armed.  This is the port's own I/O path
# through the page cache writeback and hammer2_io_buf_io.
# The writing child sets its own make-it-fail, which is what task-filter
# reads.  Its stderr is kept: a failed write is the subject, and discarding it
# would hide a segfaulting writer.
# The sync is the child's too: a small write sends nothing to the device by
# itself, so with the sync outside the fault had no I/O of a marked task.
( echo 1 > /proc/self/make-it-fail
  i=0; while [ $i -lt 40 ]; do
	head -c 8192 /dev/urandom > /mnt/h2a/set/g$i || echo "write-failed g$i"
	i=$((i + 1))
  done
  sync -f /mnt/h2a/set || echo "sync-failed" ) 2>&1 | sed 's/^/  writer: /' | head -6
after=$(cat $fs/times 2>/dev/null)

# Disarm before anything else is read, so the postmortem is not faulted too.
disarm

cnt=$(( ${before:-0} - ${after:-0} ))
echo "injected $cnt"
# The trace is the count that matters: a forcing line with a hammer2 frame is
# an injection in the port, and it is what the checks below read.
fl=$(dmesg | grep -c 'FAULT_INJECTION: forcing')
echo "forcing-lines $fl"
echo "in-hammer2 $(dmesg | grep -A40 'FAULT_INJECTION: forcing' | grep -c 'hammer2')"
dmesg | grep -A10 'FAULT_INJECTION: forcing' | grep -E 'hammer2' | head -4 | sed 's/^/  trace: /'

# The criterion, both halves: is the media the port already wrote still
# readable, and did the port fail clearly rather than wedge?
# A stopped volume may refuse to list a directory that changed since its last
# commit.  It may not list it short and say nothing.
ls /mnt/h2a/set > /tmp/h2a-set 2>/dev/null; echo "list-status $?"
echo "files-after $(wc -l < /tmp/h2a-set)"
bad=0
i=0; while [ $i -lt 200 ]; do
	head -c 1 /mnt/h2a/set/f$i >/dev/null 2>&1 || bad=$((bad + 1))
	i=$((i + 1))
done
echo "unreadable-base $bad"
umount /mnt/h2a && echo "umount-ok" || echo "umount-failed"
# And what the last commit left is there once it is mounted anew.
mount -t hammer2 /dev/vdb@ROOT /mnt/h2a && {
	again=0
	i=0; while [ $i -lt 200 ]; do
		[ "$(head -c 4096 /mnt/h2a/set/f$i 2>/dev/null | wc -c)" = 4096 ] &&
			again=$((again + 1))
		i=$((i + 1))
	done
	echo "files-again $again"
	umount /mnt/h2a || echo "umount-failed"; }
sync
sleep 6
if echo scan > /sys/kernel/debug/kmemleak 2>/dev/null && echo scan > /sys/kernel/debug/kmemleak; then
	echo "kmemleak $(grep -c hammer2 /sys/kernel/debug/kmemleak)"
else
	echo "kmemleak unusable"
fi
# hammer2's range as /proc/modules gives it before rmmod, its core text's
# base and its total size, so the scan after the unload counts its frames
# and not another module's; init text, freed after the load, is outside
# it. The size is added to the base's low half alone, since a base above
# INT64_MAX is past some shells' arithmetic, and a base printed as zero
# (kptr_restrict) or a size that carries leaves the range unread.
mrange=$(awk '$1 == "hammer2" { printf "%s %d\n", $6, $2 }' /proc/modules)
mb=${mrange% *}; ms=${mrange#* }; me=
case $mb in
0x00000000*|*[!0-9a-fx]*) ;;
0x????????????????)
	ml=$((0x${mb#0x????????} + ms))
	[ "$ms" -gt 0 ] && [ "$ml" -le 4294967295 ] && me=$(printf '%s%08x' "${mb%????????}" "$ml") ;;
esac
echo "kmemleak-unloaded-range ${mb:-none} ${me:-none}"
rmmod hammer2 && echo "rmmod ok"
# Scanned again after the unload, whose frames now print as addresses: an
# object a module global held and the unload never freed is a leak only
# from here. Each reading scans twice, since a scan greys an object whose
# checksum changed since the last one (mm/kmemleak.c, kmemleak_scan) and a
# new object's starts at ~0, so a leak is reported at its second scan.
# The scans wait out kmemleak's minimum age, 5 s, so an object the unload
# itself left is old enough to be reported.
sleep 6
if [ -z "$me" ]; then
	echo "kmemleak-unloaded unread"
elif echo scan > /sys/kernel/debug/kmemleak 2>/dev/null && echo scan > /sys/kernel/debug/kmemleak; then
	h2n=$(awk -v b="$mb" -v e="$me" '{ a = $1 "" } a ~ /^0x/ && a >= b && a < e' /sys/kernel/debug/kmemleak | wc -l)
	echo "kmemleak-unloaded $h2n"
	[ "$h2n" = 0 ] || sed 's/^/kmemleak-unloaded-report /' /sys/kernel/debug/kmemleak | head -200
fi
# Counted after the unload and not ahead of the unmount, where it sat: the
# last unmount and the unload are where the module warns of an object left
# allocated, and a count taken before them could not see it.
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "warnings $(dmesg | grep -c -E 'WARNING|BUG:|UBSAN:|KASAN|Oops')"
echo "done"
GUEST
)
rc=$?
[ $rc -eq 124 ] && { echo "sync-io: FAIL: the guest run hung past ${H2_RUN_TIMEOUT:-$RUNSECS}s" >&2; exit 1; }

for d in vdb; do
	$VIRSH detach-disk "$GUEST" $d --live >/dev/null 2>&1
	$VIRSH detach-disk "$GUEST" $d --config >/dev/null 2>&1
done

printf '%s\n' "$out" > "$W/out"
val() { sed -n "s/^$1 //p" "$W/out" | head -1; }
nval() { grep -c -E "^$1( |$)" "$W/out"; }	# how many lines carry the name, with or without a value
for m in insmod-failed base-mount-failed pfs-create-failed ctl-failed; do
	case "$out" in
	*"$m"*) echo "sync-io: COULD-NOT-RUN: the setup stopped at $m" >&2; exit 2 ;;
	esac
done

fail=0; checks=0
check() {
	checks=$((checks + 1))
	if [ "$2" = 0 ]; then echo "  ok    $1: $3"; else echo "  FAIL  $1: $3"; fail=$((fail + 1)); fi
}

# The injection is the instrument.  Zero injected means the run measured
# nothing and every check below would pass on I/O that never failed.
inj=$(val injected); fl=$(val forcing-lines)
# The trace is the authority: `times` can move without a line and a line can
# appear without the counter moving, so the count is the FORCING lines.
[ "${fl:-0}" -gt 0 ] 2>/dev/null
check "the fault was injected" $? "${fl:-none} forcing line(s), times moved ${inj:-none}; the device flag, the attributes AND require-end=ULONG_MAX are all required"

# The trace is the landing proof: the count says a bio failed, and only the
# trace says it failed in the port's own text.
h=$(val in-hammer2)
[ "${h:-0}" -gt 0 ] 2>/dev/null
check "the failure lands in the port's I/O" $? "${h:-none} hammer2 frame(s) in the trace"
# The instrument's own arming readings, always printed.  A run that injects
# nothing has to say WHAT it armed, or the next reader cannot tell an arm that
# did not take from a fault that did not fire -- which cost this script four
# runs on 2026-10-14.
printf '  note  aimed range: %s\n' "$(val io-range)"
printf '  note  readback:    %s\n' "$(val require-readback)"
printf '  note  device flag: %s\n' "$(val make-it-fail)"
printf '  note  times moved: %s\n' "$(val injected)"
printf '%s\n' "$out" | sed -n 's/^  trace: /  trace: /p'

# The criterion: what the port wrote before the fault is still whole, and the
# port failed rather than wedged.
base=$(val files-after)
ls=$(val list-status)
{ [ "${base:-0}" -ge 200 ] && [ "$ls" = 0 ]; } 2>/dev/null || [ "${ls:-0}" -gt 0 ] 2>/dev/null
check "the stopped volume lists the set whole or says that it cannot" $? "${base:-none} name(s) of 200, ls exit ${ls:-none}"
again=$(val files-again)
[ "${again:-0}" = 200 ]
check "the set written before the fault is there after a new mount" $? "${again:-none} file(s) whole, 200 written"
u=$(val unreadable-base)
[ "${u:-1}" = 0 ]
check "every file written before the fault still reads" $? "${u:-none} unreadable"
case "$out" in
*umount-ok*) r=0 ;;
*) r=1 ;;
esac
check "the volume unmounts after the fault rather than wedging" $r "$(printf '%s\n' "$out" | sed -n '/umount-/p' | head -1)"
grep -q '^rmmod ok' "$W/out"
check "the module unloads" $? "$(grep -c '^rmmod ok' "$W/out") of 1"
for ph in base-warnings arm-warnings warnings; do
	w=$(val $ph)
	[ "${w:-1}" = 0 ]
	check "no kernel warning, KASAN or UBSAN report ($ph)" $? "${w:-none}"
done
ringcnr=
[ "$(grep -c 'ring whole' "$W/out")" = 3 ] && ! grep -q 'ring COULD-NOT-READ' "$W/out" || ringcnr=" linux"
c=$(grep -o kmemleak-cleared "$W/out" | wc -l); l=$(val kmemleak); m=$(nval kmemleak); u=$(val kmemleak-unloaded); n=$(nval kmemleak-unloaded); r=$(nval kmemleak-unloaded-range)	# counted by occurrence, so a second marker glued to a line or beside the first on one line is a second clear
case "$l" in
0) [ "$c" = 1 ] && [ "$m" = 1 ] && [ "$n" = 1 ] && [ "$r" = 1 ] && [ "${u:-1}" = 0 ]; check "kmemleak reports nothing of hammer2's" $? "cleared $c time(s), $l printed $m time(s), after the unload ${u:-unread}, printed $n time(s) after $r range line(s)" ;;
unusable) check "kmemleak is usable" 1 "the scan refused" ;;
"") check "kmemleak was read before the unload" 1 "no reading before the unload, $n after it with $r range line(s)" ;;
*) check "kmemleak reports nothing of hammer2's" 1 "$l" ;;
esac

echo "sync-io: $checks check(s), $fail failed"
[ -z "$ringcnr" ] || { echo "sync-io: COULD-NOT-READ: the guest's kernel ring lost its start marker:$ringcnr" >&2; exit 2; }
[ "$fail" = 0 ] || exit 1
exit 0

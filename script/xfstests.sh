#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# xfstests against this port on the guest, a list of tests at a time.
#
# xfstests is the conformance suite every Linux filesystem answers to, and
# the first test run here, generic/001, found a defect three weeks of this
# tree's own gates had not: SEEK_HOLE called every file small enough to
# live in the inode a hole, so cp wrote zeros. Its tests are written to
# the VFS contract rather than to this driver, so a result here is about
# the contract.
#
# The suite is upstream's, at the clone named by H2_XFSTESTS, with
# test/xfstests/hammer2.patch applied to a scratch copy: a common/hammer2
# naming newfs_hammer2 as the format step, and the two arms in common/config
# and common/rc that select it. The clone itself is never written to. The
# patch is the whole adapter because the port meets the rest of the device
# contract already: a bare device mounts the DATA PFS newfs_hammer2 makes by
# default, which is what xfstests hands it.
#
# Two scratch volumes are made and attached, since TEST_DEV and SCRATCH_DEV
# must differ, and found on the guest by their contents rather than by a
# device name: libvirt's target names and the guest's enumeration drift
# apart across attach cycles, and a run that formatted the guest's wrong
# disk would be the worst possible outcome of a test harness.
#
#   bash script/xfstests.sh generic/001 generic/013 ...
#   H2_XFSTESTS_TESTS="-g quick" bash script/xfstests.sh
#
# A result is about the suite's version as well as the port's, so the
# clone's commit is printed with every run. src/locktest, which generic/131,
# 571, 786 and 787 run, needs upstream's a952ecb ("src/locktest.c: fix
# build failure of struct delegation") against a C library whose fcntl.h
# defines F_GETDELEG without the structure, as glibc 2.44 does; without it
# those four report locktest missing and are not this port's result.
#
# The tests this format cannot pass and the behavior it shares with
# DragonFly are handed to check as -E from test/xfstests/hammer2.exclude,
# which says why for each. check prints an expunged test with no Ran: line
# and no failure, so every test expunged is counted and named below, and a
# batch where every test named is expunged is COULD-NOT-RUN rather than a
# pass. H2_XFSTESTS_EXCLUDE names another list, or none to run them all.
#
# H2_DM_FLAKEY names a dm-flakey.ko built for the guest's kernel, whose own
# configuration has none: without it the tests that cut a volume off from its
# disk are skipped, and a run of the quick group passes with none of them read.
#
# Exit 2 without the guest, the clone, newfs_hammer2 or a kernel tree, and
# 1 on any test that failed. A test xfstests skips is neither.
set -u
cd "$(dirname "$0")/.." || exit 2
ROOT=$(pwd)
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
XFS=${H2_XFSTESTS:-$HOME/Projects/forks/xfstests-dev}
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
PATCH=$ROOT/test/xfstests/hammer2.patch
KO=src/sys/fs/hammer2/hammer2.ko
# A test that never ends is a finding, not a long run: generic/274 filled
# with zeros, which this format does not store, and ran for an hour with
# its writer in balance_dirty_pages. Each test is bounded, and the guest
# side outlives a killed ssh, so a check left by an earlier run is stopped
# before this one starts.
PER=${H2_XFSTESTS_TIMEOUT:-900}
TESTS=${H2_XFSTESTS_TESTS:-$*}
EXCL=${H2_XFSTESTS_EXCLUDE:-$ROOT/test/xfstests/hammer2.exclude}

[ -n "$TESTS" ] || { echo "xfstests: COULD-NOT-RUN: no tests named" >&2; exit 2; }
[ "$EXCL" = none ] || [ -f "$EXCL" ] || { echo "xfstests: COULD-NOT-RUN: no exclude list at $EXCL" >&2; exit 2; }
[ -x "$XFS/check" ] || { echo "xfstests: COULD-NOT-RUN: no xfstests clone at $XFS" >&2; exit 2; }
[ -f "$XFS/include/builddefs" ] || { echo "xfstests: COULD-NOT-RUN: $XFS is not configured" >&2; exit 2; }
[ -x "$NEWFS" ] || { echo "xfstests: COULD-NOT-RUN: no newfs_hammer2 at $NEWFS" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "xfstests: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
[ -f "$KDIR/Makefile" ] || { echo "xfstests: COULD-NOT-RUN: KDIR=$KDIR is not a kernel tree" >&2; exit 2; }
command -v virsh >/dev/null 2>&1 || { echo "xfstests: COULD-NOT-RUN: no virsh" >&2; exit 2; }
make KDIR="$KDIR" >/dev/null 2>&1 || { echo "xfstests: FAIL: the module does not build against $KDIR"; exit 1; }

work=$(mktemp -d) || exit 2
TV=$FIXDIR/xfstests-test.img
SV=$FIXDIR/xfstests-scratch.img
detach() {
	for t in vdx vdy; do
		$VIRSH detach-disk "$GUEST" "$t" --live >/dev/null 2>&1
		$VIRSH detach-disk "$GUEST" "$t" --config >/dev/null 2>&1
	done
}
cleanup() { detach; rm -rf "$work"; rm -f "$TV" "$SV"; }
trap cleanup EXIT

# The adapter goes on a copy, so the clone stays upstream's.
tar -C "$XFS" --exclude=.git -cf - . | tar -C "$work" -xf - || exit 2
(cd "$work" && patch -p1 -s < "$PATCH") || {
	echo "xfstests: COULD-NOT-RUN: $PATCH does not apply to $XFS" >&2; exit 2; }

ssh -o ConnectTimeout=4 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null || {
	echo "xfstests: COULD-NOT-RUN: $GUEST does not answer ssh" >&2; exit 2; }
guest_rel=$(ssh "$GUEST_SSH" 'uname -r' 2>/dev/null)
ko_rel=$(modinfo -F vermagic "$KO" 2>/dev/null | awk '{print $1}')
[ "$guest_rel" = "$ko_rel" ] || {
	echo "xfstests: COULD-NOT-RUN: the module is for $ko_rel and $GUEST runs $guest_rel" >&2; exit 2; }
# One lockdep report turns lockdep off until the next boot, and a run
# on that boot reads "no report" with nothing checking.
dl=$(ssh -o BatchMode=yes "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && {
	echo "xfstests: COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report; boot it again" >&2; exit 2; }

# Made with newfs_hammer2's defaults, so each has the DATA PFS a bare
# device mounts. xfstests reformats the scratch volume itself. A remove
# frees nothing here until two bulkfree passes run, and no test runs
# them, so a test that churns more than the volume holds, generic/127's
# four 100000-operation fsx runs among them, ends in ENOSPC on a volume
# that is mostly freed blocks. H2_XFSTESTS_SIZE gives such a test room.
for img in "$TV" "$SV"; do
	rm -f "$img"; truncate -s "${H2_XFSTESTS_SIZE:-3G}" "$img"
	"$NEWFS" "$img" >/dev/null 2>&1 || {
		echo "xfstests: COULD-NOT-RUN: newfs_hammer2 failed on $img" >&2; exit 2; }
done
detach
$VIRSH attach-disk "$GUEST" "$TV" vdx --targetbus virtio --serial h2xtest >/dev/null 2>&1 &&
$VIRSH attach-disk "$GUEST" "$SV" vdy --targetbus virtio --serial h2xscratch >/dev/null 2>&1 || {
	echo "xfstests: COULD-NOT-RUN: could not attach the volumes" >&2; exit 2; }

ssh "$GUEST_SSH" 'rm -rf /root/h2xfstests; mkdir -p /root/h2xfstests' &&
tar -C "$work" -cf - . | ssh "$GUEST_SSH" 'tar -C /root/h2xfstests -xf -' &&
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || {
	echo "xfstests: COULD-NOT-RUN: copy to the guest failed" >&2; exit 2; }
[ -z "${H2_DM_FLAKEY:-}" ] || { scp -q "$H2_DM_FLAKEY" "$GUEST_SSH:/tmp/dm-flakey.ko" &&
ssh "$GUEST_SSH" 'modprobe dm_mod; [ -d /sys/module/dm_flakey ] || insmod /tmp/dm-flakey.ko'; } || {
	echo "xfstests: COULD-NOT-RUN: $H2_DM_FLAKEY did not load on $GUEST" >&2; exit 2; }

# The devices are found by serial, which libvirt passes through unchanged,
# so the names below are the guest's own and cannot be another disk.
# dmsetup waits for udev to finish with a new device, so a udev queue that
# is not draining holds every test on the error, flakey and thin targets at
# its bound: generic/338 sat eight minutes behind a udevd blocked on a log
# pipe nobody read. The settle below asks the queue first, and a queue that
# does not answer is SETUP, since no test can be read against it.
run='
set -u
i=0; while [ ! -e /dev/disk/by-id/virtio-h2xscratch ] && [ $i -lt 15 ]; do sleep 1; i=$((i+1)); done
T=$(readlink -f /dev/disk/by-id/virtio-h2xtest)
S=$(readlink -f /dev/disk/by-id/virtio-h2xscratch)
[ -b "$T" ] && [ -b "$S" ] && [ "$T" != "$S" ] || { echo "SETUP the volumes are not both present"; exit 0; }
pkill -f "^/bin/bash ./check " 2>/dev/null; sleep 1
umount /mnt/h2xtest /mnt/h2xscratch 2>/dev/null
rmmod hammer2 2>/dev/null; insmod /tmp/h2.ko || { echo "SETUP insmod failed"; exit 0; }
udevadm settle -t 10 || { echo "SETUP udevadm settle did not return in 10 s, so a device-mapper test would wait on udev for its whole bound"; exit 0; }
mkdir -p /mnt/h2xtest /mnt/h2xscratch
cd /root/h2xfstests || exit 0
printf "%s\n" "export FSTYP=hammer2" "export TEST_DEV=$T" "export TEST_DIR=/mnt/h2xtest" \
    "export SCRATCH_DEV=$S" "export SCRATCH_MNT=/mnt/h2xscratch" \
    "export NEWFS_HAMMER2=/root/h2xfstests/newfs_hammer2" > local.config
'
scp -q "$NEWFS" "$GUEST_SSH:/root/h2xfstests/newfs_hammer2" || exit 2
eopt=
[ "$EXCL" = none ] || {
	scp -q "$EXCL" "$GUEST_SSH:/root/h2xfstests/hammer2.exclude" || exit 2
	eopt='-E hammer2.exclude'
}
# A group (-g quick) is expanded on the guest, where check can read the
# devices local.config names, into the list the loop below runs one test
# at a time: the loop is what bounds each test, and handed the group's
# two words it ran "check -g" and "check quick", which the gate read
# as no test executed. A group that expands to nothing is SETUP. fsx
# writes its verdict to <file>.fsxlog on the test volume as well as to the
# test's output, which generic/127 gathers from six concurrent runs
# through one shared file, so each log's last line is printed, the test
# volume mounted again where check has unmounted it: the line says whether
# that run finished. The remount's status is printed, and "fsxlog none"
# when no log is there, so a failed remount does not read as no fsx run.
out=$(ssh "$GUEST_SSH" "echo h2ring-start > /dev/kmsg
$run
tests=\"$TESTS\"
case \"\$tests\" in -g*) tests=\$(./check -n \$tests 2>/dev/null | grep -oE '^[a-z]+/[0-9]+' | tr '\\n' ' ') ;; esac
[ -n \"\$tests\" ] || echo \"SETUP the test selection $TESTS expanded to no test\"
for t in \$tests; do timeout -k 30 $PER ./check $eopt \$t 2>&1 || [ \$? -ne 124 ] || { echo; echo \"TIMEOUT \$t after ${PER}s\"; }; done
mountpoint -q /mnt/h2xtest || { mount -t hammer2 -o ro \$T /mnt/h2xtest 2>/dev/null; echo \"fsxlog remount exit \$?\"; }
nf=0; for f in /mnt/h2xtest/*.fsxlog; do [ -f \"\$f\" ] && nf=\$((nf + 1)) && echo \"fsxlog \${f##*/}: \$(tail -n 1 \"\$f\")\"; done
[ \$nf -gt 0 ] || echo \"fsxlog none\"
umount /mnt/h2xtest /mnt/h2xscratch 2>/dev/null
rmmod hammer2; echo \"rmmod exit \$?\"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo \"volumes stopped by a failed write \$(dmesg | grep -c \"nothing more is committed\")\"
echo \"log: bug \$(dmesg | grep -c \"kernel BUG\") oops \$(dmesg | grep -ci oops) warn \$(dmesg | grep -c \"WARNING:\") kasan \$(dmesg | grep -c \"BUG: KASAN\") ubsan \$(dmesg | grep -c \"UBSAN:\")\"" 2>&1)
echo "  suite: $(git -C "$XFS" log -1 --format='%h %s' 2>/dev/null)"
printf '%s\n' "$out" | sed 's/^/  /'

case $out in *SETUP*) echo "xfstests: COULD-NOT-RUN: $(printf '%s\n' "$out" | command grep -m1 SETUP)" >&2; exit 2 ;; esac
# One check per test, so every summary line is joined: a single sed -n
# without the join keeps the lines apart and counts only by word.
ran=$(printf '%s\n' "$out" | sed -n 's/^Ran: //p' | tr '\n' ' ')
failed=$(printf '%s\n' "$out" | sed -n 's/^Failures: //p' | tr '\n' ' ')
notrun=$(printf '%s\n' "$out" | sed -n 's/^Not run: //p' | tr '\n' ' ')
timedout=$(printf '%s\n' "$out" | sed -n 's/^TIMEOUT \([^ ]*\).*/\1/p' | tr '\n' ' ')
# check prints an expunged test as its name, spaces and [expunged], with
# no Ran: line, so the expunged are read from that line and never from Ran.
expunged=$(printf '%s\n' "$out" | sed -n 's/^\([a-z][a-z]*\/[0-9][0-9]*\)[[:space:]]*\[expunged\].*/\1/p' | tr '\n' ' ')
expunged=$(printf '%s\n' "$expunged" | sed 's/ *$//')
failed="$failed$timedout"
failed=$(printf '%s\n' "$failed" | sed 's/^ *//; s/ *$//')
# check prints "Passed all N tests" whether or not any of the N executed:
# a test that skips with _notrun is counted among them. So the pass is
# what ran less what was not run, and a batch where nothing executed is
# COULD-NOT-RUN rather than a pass. The first concurrency batch read
# "Passed all 7 tests" with all seven skipped.
nran=$(printf '%s\n' "$ran" | wc -w)
nskip=$(printf '%s\n' "$notrun" | wc -w)
nexec=$((nran - nskip))
nexp=$(printf '%s\n' "$expunged" | wc -w)
summary="xfstests: $nexec of $nran executed, $nskip not run (${notrun:-none}), $nexp expunged (${expunged:-none}); failed ${failed:-none}"
# A failed test's .out.bad and .full are on the guest until the next run's
# setup removes them, so they are copied off beside the images, a timed-out
# test's and an unclean log's run as well.
keep() {
	k=$FIXDIR/xfstests-results-$(date +%Y%m%d-%H%M%S)
	scp -qr "$GUEST_SSH:/root/h2xfstests/results" "$k" && echo "  results kept in $k" || echo "  results not copied off"
}
# A test killed at its bound wrote no Ran line, and a hang is a failure,
# so it is counted before the check that nothing ran. The summary is
# printed on this path too: the quick group's second run ended on one
# timeout and left no line counting the 646 it had run.
[ -n "$timedout" ] && { echo "  FAIL  timed out after ${PER}s: $timedout"; keep; echo "$summary"; exit 1; }
[ -n "$ran" ] || [ -z "$expunged" ] || { echo "xfstests: COULD-NOT-RUN: every test named is expunged: $expunged" >&2; exit 2; }
[ -n "$ran" ] || { echo "xfstests: COULD-NOT-RUN: check ran no test" >&2; exit 2; }
fail=0; ringcnr=
[ -n "$failed" ] && fail=1
printf '%s\n' "$out" | command grep -q '^log: bug 0 oops 0 warn 0 kasan 0 ubsan 0$' || {
	echo "  FAIL  the kernel log is not clean"; fail=1; }
printf '%s\n' "$out" | grep -q 'ring whole' && ! printf '%s\n' "$out" | grep -q 'ring COULD-NOT-READ' || ringcnr="$ringcnr linux"
[ "$fail" -eq 0 ] || keep
echo "$summary"
[ -z "$ringcnr" ] || { echo "xfstests: COULD-NOT-READ: the guest's kernel ring lost its start marker:$ringcnr" >&2; exit 2; }
[ "$fail" -eq 0 ] || exit 1
[ "$nexec" -gt 0 ] || { echo "xfstests: COULD-NOT-RUN: every test named was skipped" >&2; exit 2; }
exit 0

#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# The CCMS thread lock under lockdep, on the guest.
#
# Nothing in the module calls the CCMS lock, so a lockdep run of the
# ordinary module has nothing to observe.  This builds the module with
# HAMMER2_CCMS_LOCKTEST=1, which starts two kernel threads at load that
# take the carried lock in every way it implements (shared, exclusive,
# upgrade and downgrade, nonblock), loads it on the guest, lets it run, and
# reads what lockdep reported.  P3's fourth exit criterion is this reading.
#
# What a fake pass looks like, and what stops each one:
#   - lockdep off.  A kernel without it, or one where a taint has already
#     turned it off (debug_locks 0), reports nothing on any lock.  The run
#     requires CONFIG_PROVE_LOCKING in the tree the module is built against
#     and debug_locks 1 on the guest both before the load and after the
#     unload; 0 before is could-not-run, 0 after is a failure, since this
#     run turned it off.
#   - the threads never took the lock.  The unload prints the rounds the
#     threads ran; zero rounds is a failure, because a clean report about a
#     lock nobody took says nothing.
#   - the report read from the wrong window.  dmesg is cleared before the
#     load and read after the unload, so nothing from an earlier run counts.
#   - a leak at the unload.  The report is read before the unload, which a
#     broken lock can wedge, and the module warns of an object left
#     allocated only as it unloads; once rmmod has returned, the log is
#     read again and a report in it fails the run.
#
# Cannot prove: anything about a caller of this lock, since there is none;
# it proves lockdep's view of the lock on its own.
#
# Exit 0 pass, 1 fail, 2 could not run.  Needs the guest fleet.
set -u
cd "$(dirname "$0")/.." || exit 2

KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
SECS=${H2_CCMS_LOCKTEST_SECS:-60}
RUN="timeout $((SECS + 300)) ssh -o ServerAliveInterval=15 -o ServerAliveCountMax=4"

command -v virsh >/dev/null 2>&1 || { echo "ccms-lockdep: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -d "$KDIR" ] || { echo "ccms-lockdep: COULD-NOT-RUN: no kernel tree at $KDIR" >&2; exit 2; }
grep -q '^CONFIG_PROVE_LOCKING=y' "$KDIR/.config" 2>/dev/null || {
	echo "ccms-lockdep: COULD-NOT-RUN: $KDIR is not a PROVE_LOCKING kernel" >&2; exit 2; }
state=$($VIRSH domstate "$GUEST" 2>/dev/null) || {
	echo "ccms-lockdep: COULD-NOT-RUN: no guest $GUEST" >&2; exit 2; }
[ "$state" = running ] || { echo "ccms-lockdep: COULD-NOT-RUN: $GUEST is $state" >&2; exit 2; }
ssh -o ConnectTimeout=5 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null || {
	echo "ccms-lockdep: COULD-NOT-RUN: $GUEST does not answer ssh" >&2; exit 2; }


krel=$(cat "$KDIR/include/config/kernel.release" 2>/dev/null)
grel=$($RUN "$GUEST_SSH" uname -r 2>/dev/null)
[ -n "$krel" ] && [ "$krel" = "$grel" ] || {
	echo "ccms-lockdep: COULD-NOT-RUN: the module is for ${krel:-?} and $GUEST runs ${grel:-?}" >&2
	exit 2; }


make -s clean >/dev/null 2>&1
make -s KDIR="$KDIR" HAMMER2_CCMS_LOCKTEST=1 >/dev/null 2>&1 || {
	echo "ccms-lockdep: COULD-NOT-RUN: module did not build against $KDIR" >&2; exit 2; }
KO=src/sys/fs/hammer2/hammer2.ko
n=$(nm "$KO" 2>/dev/null | grep -c 'ccms_locktest_start' || true)
[ "$n" -gt 0 ] || { echo "ccms-lockdep: FAIL: the built module carries no lock exercise" >&2; exit 1; }
scp -q "$KO" "$GUEST_SSH:/tmp/hammer2.ko" || {
	echo "ccms-lockdep: COULD-NOT-RUN: could not copy the module" >&2; exit 2; }

out=$($RUN "$GUEST_SSH" sh -s "$SECS" <<'GUEST'
secs=$1
dl() { awk '/debug_locks:/{print $2}' /proc/lockdep_stats; }
lsmod | grep -q '^hammer2 ' && { echo "busy"; exit 0; }
echo "debug-locks-before $(dl)"
rm -f /tmp/h2-rmmod-rc
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/hammer2.ko || { echo "insmod-failed"; exit 0; }
sleep "$secs"
# Read the report BEFORE the unload. A lock the run broke wedges its
# threads in an uninterruptible sleep, and then rmmod waits in
# kthread_stop() in D state, which timeout(1) cannot kill: measured, the
# first control run never got past the unload. Everything lockdep says is
# already in the log by now, so it is read here and the unload is only
# attempted afterwards, in the background, with its own verdict.
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "lockdep-reports $(dmesg | grep -cE 'possible circular locking|possible recursive locking|inconsistent lock state|bad unlock balance|held lock freed|BUG: sleeping function called|WARNING: .*lock|DEBUG_RWSEMS_WARN_ON')"
echo "kasan $(dmesg | grep -c 'BUG: KASAN\|UBSAN:')"
echo "bug $(dmesg | grep -cE '^\[[ 0-9.]*\] (BUG|kernel BUG|Oops):')"
echo "debug-locks-mid $(dl)"
echo "---report---"
dmesg | grep -A40 -E 'possible circular locking|possible recursive locking|inconsistent lock state|bad unlock balance|held lock freed|DEBUG_RWSEMS_WARN_ON|BUG:' | head -60
echo "---end---"
( rmmod hammer2 >/dev/null 2>&1; echo $? > /tmp/h2-rmmod-rc ) </dev/null >/dev/null 2>&1 &
i=0
while [ ! -s /tmp/h2-rmmod-rc ] && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
if [ -s /tmp/h2-rmmod-rc ] && [ "$(cat /tmp/h2-rmmod-rc)" = 0 ]; then
	echo "debug-locks-after $(dl)"
	dmesg | grep 'ccms locktest rounds' | sed 's/.*ccms locktest rounds /rounds /'
	# Read again once the unload has returned, which is where the module
	# warns of an object left allocated; the reads above come before it.
	test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
	echo "unload-reports $(dmesg | grep -cE 'WARNING|BUG:|KASAN|UBSAN:|Oops')"
else
	echo "rmmod-failed"
fi
rm -f /tmp/h2-rmmod-rc
GUEST
)
rc=$?
[ $rc -eq 124 ] && { echo "ccms-lockdep: FAIL: the guest run hung" >&2; exit 1; }

get() { printf '%s\n' "$out" | sed -n "s/^$1 //p" | head -1; }
case "$out" in
*busy*) echo "ccms-lockdep: COULD-NOT-RUN: hammer2 is already loaded on $GUEST" >&2; exit 2 ;;
*insmod-failed*) echo "ccms-lockdep: FAIL: the module did not load" >&2; exit 1 ;;
esac
case "$out" in
*rmmod-failed*) unload=no ;;
*) unload=ok ;;
esac

before=$(get debug-locks-before)
rounds=$(printf '%s\n' "$out" | sed -n 's/^rounds \([0-9]*\),.*/\1/p')
fstate=$(printf '%s\n' "$out" | sed -n 's/^rounds [0-9]*, \(.*\)/\1/p')
reports=$(get lockdep-reports)
kasan=$(get kasan)
bug=$(get bug)

if [ "$before" != 1 ]; then
	echo "ccms-lockdep: COULD-NOT-RUN: debug_locks is ${before:-?} on $GUEST before the load," >&2
	echo "         so lockdep is already off and a clean run would say nothing; reboot it" >&2
	exit 2
fi

bad=0
check() {
	if [ "$2" = ok ]; then printf '  ok     %s\n' "$1"
	else printf '  FAIL   %s\n' "$1"; bad=$((bad + 1)); fi
}
[ "${rounds:-0}" -gt 0 ] && r=ok || r=no
check "the threads took the lock: ${rounds:-0} round(s), ending $fstate" $r
[ "$fstate" = "count 0 upgrade 0" ] && r=ok || r=no
check "the lock ends unlocked with no upgrade pending" $r
mid=$(get debug-locks-mid)
[ "$mid" = 1 ] && r=ok || r=no
check "lockdep still on after the run: debug_locks ${mid:-?}" $r
[ "${reports:-1}" = 0 ] && r=ok || r=no
check "lockdep reports: ${reports:-?}" $r
[ "${kasan:-1}" = 0 ] && r=ok || r=no
check "KASAN and UBSAN reports: ${kasan:-?}" $r
[ "${bug:-1}" = 0 ] && r=ok || r=no
check "BUG lines: ${bug:-?}" $r
check "the module unloaded, so the threads stopped" $unload
n=7
if [ $unload = ok ]; then
	n=9
	u=$(get unload-reports)
	[ "${u:-1}" = 0 ] && r=ok || r=no
	check "kernel reports through the unload: ${u:-?}" $r
	a=$(get debug-locks-after)
	[ "$a" = 1 ] && r=ok || r=no
	check "lockdep still on after the unload: debug_locks ${a:-?}" $r
fi

ringcnr=
printf '%s\n' "$out" | grep -q 'ring whole' && ! printf '%s\n' "$out" | grep -q 'ring COULD-NOT-READ' || ringcnr=" linux"
[ -z "$ringcnr" ] || { echo "ccms-lockdep: COULD-NOT-READ: the guest's kernel ring lost its start marker:$ringcnr" >&2; exit 2; }
if [ $bad -ne 0 ]; then
	printf '%s\n' "$out" | sed -n '/^---report---$/,$p'
	echo "ccms-lockdep: $bad failed"
	exit 1
fi
echo "ccms-lockdep: $n check(s), 0 failed, $SECS s on $grel"
exit 0

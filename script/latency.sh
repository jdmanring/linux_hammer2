#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Per-operation latency: random reads of a page and of a block, and fsync,
# on this port and on the reference filesystems beside it.
#
# Every performance number this tree had was sequential.  Sequential
# throughput is where a copy-on-write filesystem with 64 KiB blocks and a
# checksum per block is expected to look good; random small I/O and the
# cost of making one write durable are where the same design is expected
# to pay, and neither was measured anywhere here.  The instrument that
# says nothing about the other half is `throughput.sh`, so this is the
# other half rather than an edit to it.
#
# The measurement itself lives in `test/hammer2-latency.c` because
# percentiles over per-operation timings cannot be taken honestly in
# shell.  That binary runs on three filesystems in one guest: HAMMER2,
# ext4 and btrfs.  On the last two it is the negative control, since a
# reading that could not come out any other way is not a measurement, and
# `tmpfs` is refused on the host as a fourth because a latency served
# from the page cache is not a filesystem's.
#
# A cache reading is the failure this is built around.  A random read
# answered from memory reports hundreds of nanoseconds and would flatter
# every filesystem equally, so the exerciser asserts a median above a
# microsecond and the driving side drops the caches before each pass,
# with the file sized well above the guest's RAM.
#
# Throughput is printed, never judged: a run fails on a kernel warning, a
# missing reading, a hash mismatch or a filesystem that did not answer.
# The numbers are a comparison, and the comparison is the point.
#
# Exits 2 without the fleet or the tools. Not a gate.
#
#   H2_LAT_MIB=1024          file size, MiB (must exceed the guest's RAM)
#   H2_LAT_OPS=2000          operations per pass
#   H2_LAT_IMAGE             the HAMMER2 image (H2_FIXTURE_DIR by default)
#   H2_LAT_MODARGS           module parameters for the guest's insmod
#   H2_LAT_PERF              a perf binary on the host: each pass then runs
#                            under `perf record -a -g -k CLOCK_MONOTONIC`, and
#                            its data and the guest's kallsyms, read before the
#                            module unloads, are kept in H2_LAT_PERF_OUT (made
#                            if absent). Profiled latencies are not latency
#                            readings, since the sampler runs on every CPU; the
#                            exerciser's lat-phase lines slice the profile.
#   KDIR                     the kernel of record's build tree, required

# Run from a private copy so an edit to this file during a run cannot be
# read by the shell mid-way; throughput.sh does the same.
if [ -z "${H2_LAT_COPY:-}" ]; then
	cd "$(dirname "$0")/.." || exit 2
	c=$(mktemp) || exit 2
	cp "$0" "$c" || exit 2
	H2_LAT_COPY=$c exec sh "$c" "$@"
fi
trap 'rm -f "$H2_LAT_COPY"' EXIT

FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=${H2_LAT_IMAGE:-$FIXDIR/latency.img}
EXT4=${H2_LAT_EXT4:-$FIXDIR/latency-ext4.img}
BTRFS=${H2_LAT_BTRFS:-$FIXDIR/latency-btrfs.img}
MIB=${H2_LAT_MIB:-1024}
OPS=${H2_LAT_OPS:-2000}
MODARGS=${H2_LAT_MODARGS:-}
PERF=${H2_LAT_PERF:-}
PERFOUT=${H2_LAT_PERF_OUT:-}
LATCMD=/tmp/h2lat
KSYMS=:
REPEAT=${H2_REPEAT:-1}
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
UTILS=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$UTILS/newfs_hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$UTILS/fsck_hammer2")}
W=$(mktemp -d) || exit 2
# The bound scales on a KASAN tree, as cluster-sync.sh's does, so a slower
# kernel is not read as a hang.
RUNSECS=3600; grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=$((RUNSECS * 4))
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} ssh -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
fail=0; ringcnr=

# The numbers are compared between filesystems, so the guest and its
# memory are part of the reading: a latency taken on a guest whose page
# cache holds the whole file is a cache reading whatever the exerciser
# does, and the file size below is chosen against the guest's RAM so that
# cannot happen.  Both are printed.
if [ -n "$PERF" ]; then
	[ -x "$PERF" ] || { echo "latency: COULD-NOT-RUN: H2_LAT_PERF=$PERF is not executable" >&2; exit 2; }
	[ -n "$PERFOUT" ] && mkdir -p "$PERFOUT" || { echo "latency: COULD-NOT-RUN: H2_LAT_PERF needs H2_LAT_PERF_OUT" >&2; exit 2; }
	LATCMD="/tmp/perf record -q -a -g -k CLOCK_MONOTONIC -o /tmp/perf.data -- /tmp/h2lat"
	KSYMS='cat /proc/kallsyms > /tmp/kallsyms'
fi
case "$MIB" in ''|*[!0-9]*) echo "latency: COULD-NOT-RUN: H2_LAT_MIB is not a number" >&2; exit 2 ;; esac
case "$OPS" in ''|*[!0-9]*) echo "latency: COULD-NOT-RUN: H2_LAT_OPS is not a number" >&2; exit 2 ;; esac
[ "$MIB" -gt 0 ] || { echo "latency: COULD-NOT-RUN: H2_LAT_MIB must be positive" >&2; exit 2; }
[ "$OPS" -gt 0 ] || { echo "latency: COULD-NOT-RUN: H2_LAT_OPS must be positive" >&2; exit 2; }
case "$REPEAT" in ''|*[!0-9]*|0) echo "latency: COULD-NOT-RUN: H2_REPEAT must be a positive number" >&2; exit 2 ;; esac
[ "$MIB" -ge 256 ] || { echo "latency: COULD-NOT-RUN: H2_LAT_MIB below 256 MiB cannot exceed a guest's cache" >&2; exit 2; }

command -v virsh >/dev/null 2>&1 || { echo "latency: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -f "$KDIR/Makefile" ] || { echo "latency: COULD-NOT-RUN: KDIR=$KDIR is not a build tree" >&2; exit 2; }
# The tree is KERNEL_REF's version, read where it is pinned. The host's
# own release used to excuse the check, and the host is not the guest.
# The path is the tree's: $0 is the private copy, outside it.
ref=$(sed -n 's/^KERNEL_REF=//p' script/test-syntax.sh)
[ "$(sed -n 's/^VERSION = //p' "$KDIR/Makefile").$(sed -n 's/^PATCHLEVEL = //p' "$KDIR/Makefile")" = "$ref" ] || {
	echo "latency: COULD-NOT-RUN: KDIR=$KDIR is not $ref, the kernel of record;" >&2
	echo "          point KDIR at the guest's kernel tree" >&2; exit 2; }

# The module has to be the one this tree builds, or the reading is of an
# older port.  Built here against the kernel of record, as every fleet
# script does, and the build is the gate that says it is sound.  The paths
# are relative to the repository root, which the re-exec above set as the
# cwd, so they resolve the same in the private copy as in the tree.
make -s clean >/dev/null 2>&1
make -s KDIR="$KDIR" >/dev/null 2>&1 || {
	echo "latency: COULD-NOT-RUN: the module did not build" >&2; exit 2; }
KO=src/sys/fs/hammer2/hammer2.ko
[ -f "$KO" ] || { echo "latency: COULD-NOT-RUN: no $KO" >&2; exit 2; }
# Which source the numbers are of, as million-tree.sh prints it, with the
# module's own hash beside it: a reading with no tree line names nothing.
built=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
[ -z "$(git status --porcelain -- src 2>/dev/null)" ] || built="$built-dirty"
echo "built from $built, module $(sha256sum < "$KO" | cut -c1-16), against $KDIR"

# The exerciser, compiled on the host and run on the guest.  Static, since
# the guest need not carry a matching libc.
cc -static -O2 -o "$W/h2lat" test/hammer2-latency.c 2>/dev/null || {
	echo "latency: COULD-NOT-RUN: the latency exerciser did not compile" >&2; exit 2; }

# Three images.  HAMMER2 is this port's; ext4 and btrfs are the controls,
# and each is given a filesystem here.  The first version of this wrote
# the two control images with `truncate` alone and left them raw, so both
# refused to mount and the run produced no control readings at all while
# its own mount check, not this comment, was the only thing that said so.
# Each pass fills the file, rewrites it in place and unlinks it, and
# HAMMER2 returns none of that to the freemap until a bulkfree scan
# runs, so its volume holds every pass: about 1.3 times the file each.
# At three times the file a third repeat ran out of space at 526 MiB.
# The images are sparse, so the size costs nothing the run does not write.
vol=$((MIB * (2 * REPEAT + 1) + 512))
rm -f "$IMG" "$EXT4" "$BTRFS"
truncate -s "${vol}M" "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || {
	echo "latency: COULD-NOT-RUN: newfs_hammer2 failed on $IMG" >&2; exit 2; }
truncate -s "${vol}M" "$EXT4" && mkfs.ext4 -q -F "$EXT4" >/dev/null 2>&1 || {
	echo "latency: COULD-NOT-RUN: mkfs.ext4 failed on $EXT4" >&2; exit 2; }
truncate -s "${vol}M" "$BTRFS" && mkfs.btrfs -q -f "$BTRFS" >/dev/null 2>&1 || {
	echo "latency: COULD-NOT-RUN: mkfs.btrfs failed on $BTRFS" >&2; exit 2; }
# Assert each image carries the filesystem just written.  A `mkfs` that
# wrote nothing leaves a file that looks right and mounts nowhere.  The
# match is case-insensitive because the two tools do not agree on case:
# `file` reports "ext4 filesystem data" but "BTRFS Filesystem".
for pair in "$EXT4:ext4" "$BTRFS:btrfs"; do
	i=${pair%:*}; want=${pair##*:}
	got=$(file -b "$i" 2>/dev/null)
	case "$(printf '%s' "$got" | tr 'A-Z' 'a-z')" in
	*"$want"*) ;;
	*) echo "latency: COULD-NOT-RUN: $i is '$got', not a $want filesystem" >&2; exit 2 ;;
	esac
done

boot() {
	# The start's own error is kept.  Swallowing it made a run report
	# "did not start" for three attempts with the cause nowhere, which is
	# the shape a check must not have: the message named the guest and
	# the reason was discarded before anyone could read it.
	$VIRSH attach-disk "$GUEST" "$IMG" vdb --targetbus virtio --config 2>&1 | sed 's/^/  attach vdb: /'
	$VIRSH attach-disk "$GUEST" "$EXT4" vdc --targetbus virtio --config 2>&1 | sed 's/^/  attach vdc: /'
	$VIRSH attach-disk "$GUEST" "$BTRFS" vdd --targetbus virtio --config 2>&1 | sed 's/^/  attach vdd: /'
	serr=$($VIRSH start "$GUEST" 2>&1)
	src=$?
	if [ "$src" != 0 ]; then
		printf '%s\n' "$serr" | sed 's/^/  start: /' >&2
		echo "latency: COULD-NOT-RUN: $GUEST did not start (rc=$src)" >&2
		return 1
	fi
	n=0
	until ssh -o ConnectTimeout=3 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null; do
		sleep 5; n=$((n + 1))
		[ $n -gt 60 ] && { echo "latency: COULD-NOT-RUN: $GUEST did not answer ssh in 5 minutes" >&2; return 1; }
	done
	# A guest whose lockdep an earlier report turned off counts no report.
	[ "$(ssh -o BatchMode=yes "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")" = 0 ] && {
		echo "latency: COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report; boot it again" >&2; return 1; }
	return 0
}
down() {
	ssh -o ConnectTimeout=5 "$GUEST_SSH" 'sync; poweroff' >/dev/null 2>&1
	n=0
	until [ "$($VIRSH domstate "$GUEST" 2>/dev/null)" = "shut off" ]; do
		sleep 3; n=$((n + 1)); [ $n -gt 60 ] && { $VIRSH destroy "$GUEST" >/dev/null 2>&1; break; }
	done
	$VIRSH detach-disk "$GUEST" vdb --config >/dev/null 2>&1
	$VIRSH detach-disk "$GUEST" vdc --config >/dev/null 2>&1
	$VIRSH detach-disk "$GUEST" vdd --config >/dev/null 2>&1
}

state=$($VIRSH domstate "$GUEST" 2>/dev/null | tr -d '\r')
# A guest already running is refused rather than reused.  Its disks are
# whatever the last run attached, which may be nothing, and this script
# has no way to tell that apart from the set it is about to make: the
# first version of this read "running" as "already booted" and skipped the
# attach, so the run mounted nothing and reported COULD-NOT-RUN for a
# reason that named the guest instead of the missing disks.
case "$state" in
shut*|"") boot || exit 2 ;;
*) echo "latency: COULD-NOT-RUN: $GUEST is $state; the images this run made" >&2
   echo "        cannot be attached to it, so shut it down and rerun" >&2; exit 2 ;;
esac

scp -q -o ConnectTimeout=5 "$W/h2lat" "$GUEST_SSH:/tmp/h2lat" >/dev/null 2>&1 || {
	echo "latency: COULD-NOT-RUN: could not copy the exerciser to the guest" >&2
	down; exit 2; }
scp -q -o ConnectTimeout=5 "$KO" "$GUEST_SSH:/tmp/hammer2.ko" >/dev/null 2>&1 || {
	echo "latency: COULD-NOT-RUN: could not copy the module to the guest" >&2
	down; exit 2; }
[ -z "$PERF" ] || scp -q -o ConnectTimeout=5 "$PERF" "$GUEST_SSH:/tmp/perf" >/dev/null 2>&1 || {
	echo "latency: COULD-NOT-RUN: could not copy perf to the guest" >&2
	down; exit 2; }

# The host's tmpfs is the fourth control and needs no guest: it is what a
# reading served from memory looks like, and it must fail the exerciser's
# own cache check so that the check is known to be live.
#
# It runs "$W/h2lat", where the exerciser is built, and not /tmp/h2lat,
# which is the copy scp put on the guest.  Running the guest's path here
# meant this control ran a file the host does not have: it printed "No
# such file or directory" and the script did not fail on it, so the one
# control that shows the cache check is live had never run on the host.
echo "== tmpfs, the cache control (must report cache speed and fail its own check)"
mkdir -p /tmp/latctl
ctlout=$("$W/h2lat" /tmp/latctl tmpfs 64 200 2>&1)
printf '%s\n' "$ctlout" | sed 's/^/  /'
rmdir /tmp/latctl 2>/dev/null
# The control's own failure is the point, and its output is what says it
# ran.  Without this the whole line can be a command-not-found and the run
# continues, which is how the guest's path came to be used here unnoticed:
# a control that cannot run is not a control, and the numbers below are
# only as good as its having run.
printf '%s\n' "$ctlout" | command grep -q '^lat-' || {
	echo "latency: COULD-NOT-RUN: the tmpfs cache control produced no reading," >&2
	echo "         so the exerciser did not run on the host and the cache" >&2
	echo "         check is not known to be live" >&2
	down; exit 2; }

n=0
while [ "$n" -lt "$REPEAT" ]; do
	i=0
	while [ "$i" -lt 3 ]; do
		fs=
		case $i in
		0) fs=h2 ;;
		1) fs=e4 ;;
		2) fs=bt ;;
		esac
		out=$($RUN "$GUEST_SSH" "
			set -u
			insmod /tmp/hammer2.ko $MODARGS 2>/dev/null || true
			mkdir -p /mnt/h2 /mnt/e4 /mnt/bt
			mount -t hammer2 /dev/vdb@ROOT /mnt/h2 2>/dev/null || echo 'h2 mount refused'
			mount -t ext4 /dev/vdc /mnt/e4 2>/dev/null || echo 'e4 mount refused'
			mount -t btrfs /dev/vdd /mnt/bt 2>/dev/null || echo 'bt mount refused'
			echo \"guest kernel \$(uname -r), mem \$(awk '/MemTotal/{printf \"%d\", \$2/1024}' /proc/meminfo) MiB\"
			# The measurement runs only if the filesystem under test is
			# actually mounted.  Without this the binary would write to
			# the mount point as an ordinary directory on the guest's
			# root filesystem and print a full set of readings that
			# describe the root filesystem instead: the first run of
			# this script did exactly that for ext4 and btrfs, whose
			# images had been created and never formatted, and the two
			# "controls" then agreed with each other to within one
			# percent because they were the same filesystem.
			if mountpoint -q /mnt/$fs; then
				# The cache is dropped before the pass that reads, so a
				# random read reaches the media.  It is not dropped before
				# the write passes, where it would only add noise.
				sync; echo 3 > /proc/sys/vm/drop_caches
				dmesg -C; echo h2ring-start > /dev/kmsg
				$LATCMD /mnt/$fs $fs $MIB $OPS 2>&1
				$KSYMS
				m=1
			else
				echo \"SKIP /mnt/$fs is not a mount point, so no reading was taken\"
				m=0
			fi
			umount /mnt/h2 /mnt/e4 /mnt/bt 2>/dev/null
			rmmod hammer2 2>/dev/null || true
			# Counted after the unmount and the unload, which are where the
			# module warns of an object left allocated.
			if [ \$m = 1 ]; then
				test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
				echo \"kernel warnings \$(dmesg | grep -c 'cut here\|page allocation failure\|BUG: KASAN\|Oops')\"
			fi
		" 2>&1)
		printf '%s\n' "$out" | sed 's/^/  /'
		if [ -n "$PERF" ]; then
			for f in perf.data kallsyms; do
				scp -q -o ConnectTimeout=5 "$GUEST_SSH:/tmp/$f" "$PERFOUT/$fs-$n.$f" >/dev/null 2>&1 && [ -s "$PERFOUT/$fs-$n.$f" ] || {
					echo "  FAIL  $fs kept no $f"; fail=$((fail + 1)); }
			done
			ssh -o ConnectTimeout=5 "$GUEST_SSH" 'rm -f /tmp/perf.data /tmp/kallsyms' >/dev/null 2>&1
		fi
		# A pass whose own filesystem was not mounted took no reading,
		# and that is a failure rather than a skip to record: a missing
		# control is the reason to distrust every number beside it.
		if printf '%s\n' "$out" | grep -q "^SKIP /mnt/${fs} is not a mount point"; then
			echo "  FAIL  $fs was not mounted, so this pass took no reading"
			fail=$((fail + 1))
			i=$((i + 1)); continue
		fi
		printf '%s\n' "$out" | grep -q "^${fs} mount refused" && { echo "  FAIL  $fs did not mount"; fail=$((fail + 1)); }
		# A pass that ran must report each of its readings.  A missing
		# one is the failure this catches: a loop that silently skipped
		# the measurement would otherwise read as a clean run.
		for m in randread4k randread64k willneed64k advise64k randwrite4k_fsync fsync_batch8; do
			printf '%s\n' "$out" | grep -q "^lat-summary $fs $m " || {
				echo "  FAIL  $fs produced no $m reading"; fail=$((fail + 1)); }
		done
		# The guest runs as root, so a drop refused there leaves the
		# reads after it warm and their figures the page cache's.
		printf '%s\n' "$out" | grep -q "^lat-check $fs caches not dropped" && {
			echo "  FAIL  $fs read with its caches not dropped"; fail=$((fail + 1)); }
		printf '%s\n' "$out" | grep -q "^lat-failures 0" || {
			echo "  FAIL  $fs reported a failed check"; fail=$((fail + 1)); }
		printf '%s\n' "$out" | grep -q "^kernel warnings 0" || {
			echo "  FAIL  $fs run left a kernel warning"; fail=$((fail + 1)); }
		printf '%s\n' "$out" | grep -q 'ring whole' && ! printf '%s\n' "$out" | grep -q 'ring COULD-NOT-READ' || ringcnr="$ringcnr $fs"
		i=$((i + 1))
	done
	n=$((n + 1))
done

"$FSCK" "$IMG" >/dev/null 2>&1 && echo "  ok    host fsck_hammer2 after the run" || {
	echo "  FAIL  host fsck_hammer2 after the run"; fail=$((fail + 1)); }

down
rm -rf "$W"
echo "latency: $REPEAT pass(es) at $OPS op(s) over a $MIB MiB file, $fail failure(s)"
[ -z "$ringcnr" ] || { echo "latency: COULD-NOT-READ: the guest's kernel ring lost its start marker:$ringcnr" >&2; exit 2; }
[ "$fail" = 0 ] || exit 1

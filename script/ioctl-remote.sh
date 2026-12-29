#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# The copyinfo[] ioctls driven past every edge of their fields, on a
# guest: HAMMER2IOC_REMOTE_SCAN, _ADD, _DEL and _REP through
# test/h2ioctl-remote.c, first on a read-write mount of a volume with no
# rows, then after a read-only remount. Each case's value is the errno the
# module answers, negated, or a count; this script holds what each must be.
#
# What the module decides beyond upstream's bodies, and what fails on a
# module without it (the control, 285824f6):
#
#   copyids 0 and 255 are reserved by the format (hammer2_disk.h, beside
#   copyinfo[]): ADD and DEL refuse an explicit one with EINVAL, and ADD's
#   pick stops at 254 with ENOSPC. The control stores a row at 0 and at
#   255 (0 and 0 where -22 and -22 are expected), so 1 row survives the
#   refusals and the fill ends at 255 rows; it deletes rows 0 and 255
#   (0, 0 where -22, -22).
#   DEL of an explicit empty row answers ENOENT, as the path search does;
#   the control rewrites the empty row and answers 0.
#   REP on a read-only device answers EROFS; the control marks the volume
#   data modified and answers 0.
#   A row's lease bytes are the volume's (doc/LEASE_PROTOCOL_DESIGN.md,
#   section 12): ADD of a row whose cluster has no row here stores zero
#   whatever userland sends, and ADD over that row keeps the zero. A
#   module of 2c792bb2's source stores userland's term and cut
#   (add-lease-bytes-ignored 1 where 0).
#
# Then the volume is mounted read-write again for the grant (section 2,
# the write order), reached through the debug build's lease_grant
# parameter; a module built without HAMMER2_LOCKDEBUG has none, and the
# run is COULD-NOT-RUN. A grant with no row naming PFS ROOT's cluster
# answers ENOENT; row "lease" is added, term 3 is granted, and 3 again
# and 2 answer EALREADY. The two refusals that keep a granted term, DEL
# of the cluster's last row and ADD over it for another cluster, answer
# EBUSY and leave the row as it was; a second row of the cluster takes
# term 3 from the record, and its delete, not the last, is taken.
# The last MASTER row of the cluster is refused another type, and its delete
# with a SLAVE's row beside it. A read-write mount is then refused: the row
# is disabled, and a row that carries a term counts whether enabled or not.
# Mounted read-only on a device set read-only, a grant of term 4 answers
# EROFS, and the header on the media then carries row "lease" at term 3. The control for the two
# refusals is a module whose last-row test answers no (0 where -16,
# each); for the read-only one, a module without it.
#
# SCAN finding nextid under the volume data lock has no case: it fails
# only against an ADD or DEL racing the walk, and is read from code.
#
# Then a second volume, under a dm-flakey table, is put in error: row
# "pre" and PFS PREPFS are made and synced, the table is swapped to
# error_writes, and a file's fsync fails, which marks the device
# (hammer2_devvp_sync()). On the device in error, before any syncfs turns
# the mount read-only, every writing ioctl is issued once on a request it
# would take on a healthy device: REMOTE_ADD, _DEL and _REP, PFS_CREATE,
# PFS_DELETE of PREPFS, PFS_SNAPSHOT, INODE_SET, BULKFREE_SCAN and GROWFS.
# Each answers EIO, as every VFS writer does on a device in error. The
# control, a module of 00d754de's source, answers 0 to all nine, each a
# success for a change no volume header will carry, and its DEL leaves
# row "pre" deleted in memory (err-pre-row 1 where 0). The table is
# healed, the volume unmounted and mounted again in the same module load,
# and the media read: row "pre" and PREPFS present, ERRPFS and ERRSNAP
# absent. HAMMER2IOC_DESTROY is built only with HAMMER2_INVARIANTS and is
# not driven. A run whose fsync did not fail, or whose mount was already
# read-only, has not put the device in error and is COULD-NOT-RUN.
#
# Row "pre" names PFS ROOT's cluster, and term 2 is granted while the
# device is healthy. Then the table is swapped to one that fails the
# volume header's block alone, dm's error target over the first 64 KiB
# and the rest linear; the error target is sent no cache flush, so the
# flushes succeed. With nothing dirty, term 3 is granted: the header
# write fails, the device is not yet marked, and the grant answers EIO
# from the PFS's error sequence alone. The control, a module that does
# not read that sequence, answers 0. Under error_writes the empty flush
# bio fails too (flakey_map()), so the cache flush ahead of the header
# would fail first and mark the device (hammer2_dev_flush_failed()),
# and the sequence would not be the only check that saw it; a cache
# flush failed at the grant is counted and must be 0. The table then
# goes to error_writes for the fsync that follows. After the heal and remount the media's term is 2, the last
# committed, since the failed fsync after it marked the device and the
# unmount wrote no header; term 3, never answered, is then granted and
# is on the media at the end. Then a grant moves the term by at most
# 65,536 (doc/LEASE_PROTOCOL_DESIGN.md, section 3): 65540, 65,537 above
# 3, answers ERANGE with one refusal line and leaves the record, and
# 65539 is granted. The control, a module of 2791eb1b's source, grants
# 65540 (0 where -34). Last, a flush of the device's chains that fails
# skips the volume header and marks neither the mapping's sequence nor the
# device: the debug build's fail_cache_flush at site 3 fails the grant's
# chain flush as a parent modify out of space would (hammer2_flush.c), and
# term 65540 granted must answer EIO, the volume step having printed its
# flush error. Refused allocations do not reach it: a new inode enters
# the tree at sync, so its insert fails first and the flush has nothing
# to modify. The control, a module whose commit does not read the volume
# step's count, answers 0. The unmount commits 65540, the media's term at
# the end.
#
# H2_LEASE_CUT=1 runs only the power-cut cell (section 13,
# fail_lease_at=persist): row "lease" committed at term 0, the grant of
# term 3 held by lease_persist_hold_ms after its commit and before its
# answer, the guest destroyed inside the hold, and the media read on the
# host: term 3 with no answer given. The control, a module whose hold
# comes before the commit, leaves term 0. The guest's log is not read.
#
# H2_FLUSH_FAIL=1 runs only the failed cache flush, through the debug
# build's fail_cache_flush, which fails the volume step's flush before the
# volume header (1) or after it (2) once. Three volumes, each PFS ROOT:
# on the first, row "lease" committed at term 0, then term 3 granted with
# flush 1 failing in the grant's own sync; on the second and third, row
# "pre" and PFS PREPFS made, synced and PREPFS mounted, row "lease" added
# on ROOT (REMOTE_ADD syncs nothing), and PREPFS synced with flush 2 and
# flush 1 failing. Either failure marks the device: the grant answers EIO
# and a later write is refused; ROOT's own sync answers EIO, though the
# failure was its sibling's; and a failed flush 1 writes no header, so
# the media keeps term 0 on the first volume and no row "lease" on the
# third. The second's header was written before its failed flush and
# carries the row. The control, a module of cbc24abf's source, marks
# nothing, admits the write, answers 0 to both ROOT syncs, and leaves
# term 3 and row "lease" on the media.
#
# Then the module is unloaded, and fsck_hammer2 reads both images on the
# host. H2_KO names a module for the guest's kernel; H2_DM_FLAKEY names a
# dm-flakey.ko for it, which no guest kernel here builds. Needs the fleet;
# exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}; FL=${H2_DM_FLAKEY:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
[ -n "$FL" ] && [ -f "$FL" ] || { echo "COULD-NOT-RUN: H2_DM_FLAKEY names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IR=$FIX/ioctl-remote.img IE=$FIX/ioctl-remote-err.img IF=$FIX/ioctl-remote-flush.img
FF=${H2_FLUSH_FAIL:-0}
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
FSCK=${H2_FSCK:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
X=$(mktemp) || exit 2
trap 'rm -f "$T" "$X"' EXIT
cc -static -O2 -I"$(dirname "$0")/../src/sys/fs/hammer2" -o "$X" \
    "$(dirname "$0")/../test/h2ioctl-remote.c" >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: the exerciser did not build"; exit 2; }
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
is() {	# case name, value
	want "$1 answers $2" "^  guest case $1 $2\$"
}
media() {	# description, image, row path, term ("" for no such row)
	o=$(python3 -I "$(dirname "$0")/h2-voldata.py" "$2" 2>&1); ms=$?
	v=$(printf '%s\n' "$o" | sed -n "s/^row .* term \([0-9]*\) data_term .* path $3\$/\1/p")
	nr=$(printf '%s\n' "$o" | grep -c '^row ')
	nc=$((nc + 1))
	# A header that did not read, or read with no row, is no answer:
	# every image here carries a row, and "no such row" is a claim.
	if [ $ms != 0 ] || [ "$nr" = 0 ]; then
		echo "  FAIL  $1: the header read no row (exit $ms): $(printf '%s' "$o" | tail -1)"; nf=$((nf + 1))
	elif [ "$v" = "$4" ]; then
		echo "  ok    $1"
	else
		echo "  FAIL  $1: term '${v:-no row}' where '${4:-no row}'"; nf=$((nf + 1))
	fi
}
down() {
	virsh detach-disk $GUEST "$IE" >/dev/null 2>&1
	[ "$FF" = 1 ] && virsh detach-disk $GUEST "$IF" >/dev/null 2>&1
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
rm -f "$IR" "$IE"; truncate -s 1G "$IR" "$IE" && "$NEWFS" -L ROOT "$IR" >/dev/null 2>&1 &&
    "$NEWFS" -L ROOT "$IE" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
if [ "$FF" = 1 ]; then
	rm -f "$IF"; truncate -s 1G "$IF" && "$NEWFS" -L ROOT "$IF" >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: newfs"; exit 2; }
fi
[ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no fsck_hammer2 at $FSCK"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r)
for m in "$KO" "$FL"; do
	vm=$(modinfo -F vermagic "$m" | cut -d' ' -f1)
	[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: $m is for $vm, $GUEST runs $kr"; down; exit 2; }
done
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IR" vdb --targetbus virtio --serial h2iorem >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IE" vdc --targetbus virtio --serial h2ioerr >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
[ "$FF" = 1 ] && { virsh attach-disk $GUEST "$IF" vdd --targetbus virtio --serial h2ioflush >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$FL" "$GUEST_SSH:/tmp/dm-flakey.ko" &&
    scp -q "$X" "$GUEST_SSH:/tmp/h2remote" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "ioctl-remote: module $(sha256sum "$KO" | cut -c1-16) on $kr"
if [ "${H2_LEASE_CUT:-0}" = 1 ]; then
	timeout 120 $SSH "$GUEST_SSH" sh <<"CUT" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
[ -e /sys/module/hammer2/parameters/lease_grant ] || { echo "no lease_grant"; exit 9; }
chmod 755 /tmp/h2remote; mkdir -p /mnt/h2r
i=0; until [ -b /dev/disk/by-id/virtio-h2iorem ] || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
r=$(readlink -f /dev/disk/by-id/virtio-h2iorem)
[ -b "$r" ] && mount -t hammer2 $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote leaseadd /mnt/h2r; echo "leaseadd exit $?"
sync -f /mnt/h2r; echo "cut-sync $?"
echo 120000 > /sys/module/hammer2/parameters/lease_persist_hold_ms
setsid sh -c 'echo "ROOT 3" > /sys/module/hammer2/parameters/lease_grant' </dev/null >/dev/null 2>&1 &
i=0; until dmesg | grep -q "hammer2: lease persist held" || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
dmesg | grep -q "hammer2: lease persist held" && echo "cut held" || echo "cut not held"
echo "cut answers $(dmesg | grep -c 'hammer2: lease grant ROOT term 3')"
CUT
	virsh destroy $GUEST >/dev/null 2>&1
	down
	v=$(grep -E 'guest (insmod failed|mount failed|no lease_grant)$' "$T") && {
		echo "ioctl-remote: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
	want "row lease was added" '^  guest leaseadd exit 0$'
	is lease-add 0
	is lease-add-under-writer -16
	is lease-add-term 0
	want "the row was committed before the grant" '^  guest cut-sync 0$'
	want "the grant reached its hold after the commit" '^  guest cut held$'
	want "no answer left before the cut" '^  guest cut answers 0$'
	media "the media carries term 3 after the cut" "$IR" lease 3
	fo=$("$FSCK" "$IR" 2>&1); fs=$?; nc=$((nc + 1))
	[ $fs = 0 ] && echo "  ok    fsck_hammer2 reads the image clean" ||
	    { echo "  FAIL  fsck_hammer2 reads the image clean: exit $fs"; echo "$fo" | tail -5 | sed 's/^/        /'; nf=$((nf + 1)); }
	echo "ioctl-remote: cut: $nc check(s), $nf failed"
	[ $nf = 0 ] || exit 1
	exit 0
fi
if [ "$FF" = 1 ]; then
	timeout 180 $SSH "$GUEST_SSH" sh <<"FLUSH" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
[ -e /sys/module/hammer2/parameters/fail_cache_flush ] || { echo "no fail_cache_flush"; exit 9; }
grant() {
	echo "ROOT $1" > /sys/module/hammer2/parameters/lease_grant 2>/dev/null
	e=$(dmesg | sed -n "s/.*hammer2: lease grant ROOT term $1 error \([0-9]*\)\$/\1/p" | tail -1)
	case "$e" in "") e=none ;; 0) ;; *) e=-$e ;; esac
	echo "case grant-$2 $e"
}
marks() { dmesg | grep -c 'nothing more is committed'; }
fails() { dmesg | grep -c "cache flush $1 failed"; }
chmod 755 /tmp/h2remote; mkdir -p /mnt/f1 /mnt/f2 /mnt/f3 /mnt/p2 /mnt/p3
i=0; until { [ -b /dev/disk/by-id/virtio-h2iorem ] && [ -b /dev/disk/by-id/virtio-h2ioerr ] && [ -b /dev/disk/by-id/virtio-h2ioflush ]; } || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2iorem)
[ -b "$d" ] && mount -t hammer2 $d@ROOT /mnt/f1 || { echo "mount failed"; exit 9; }
/tmp/h2remote leaseadd /mnt/f1 >/dev/null; echo "ff1-leaseadd exit $?"
sync -f /mnt/f1; echo "case ff1-sync0 $?"
m0=$(marks); f0=$(fails 1)
echo 1 > /sys/module/hammer2/parameters/fail_cache_flush
grant 3 ff1
echo "case ff1-fired $(( $(fails 1) - f0 ))"
echo "case ff1-marked $(( $(marks) - m0 ))"
echo y 2>/dev/null > /mnt/f1/y; echo "case ff1-write $?"
umount /mnt/f1; echo "case ff1-umount $?"
for n in 2 3; do
	case $n in 2) s=h2ioerr k=2 ;; 3) s=h2ioflush k=1 ;; esac
	d=$(readlink -f /dev/disk/by-id/virtio-$s)
	[ -b "$d" ] && mount -t hammer2 $d@ROOT /mnt/f$n || { echo "mount failed"; exit 9; }
	/tmp/h2remote errsetup /mnt/f$n >/dev/null; echo "ff$n-errsetup exit $?"
	sync -f /mnt/f$n; echo "case ff$n-sync0 $?"
	mount -t hammer2 $d@PREPFS /mnt/p$n || { echo "mount failed"; exit 9; }
	/tmp/h2remote leaseadd /mnt/f$n >/dev/null; echo "ff$n-leaseadd exit $?"
	m0=$(marks); f0=$(fails $k)
	echo $k > /sys/module/hammer2/parameters/fail_cache_flush
	sync -f /mnt/p$n 2>/dev/null; echo "case ff$n-sibling-sync $?"
	echo "case ff$n-fired $(( $(fails $k) - f0 ))"
	echo "case ff$n-marked $(( $(marks) - m0 ))"
	sync -f /mnt/f$n 2>/dev/null; echo "case ff$n-root-sync $?"
	umount /mnt/p$n && umount /mnt/f$n; echo "case ff$n-umount $?"
done
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") ubsan $(dmesg | grep -c "UBSAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") left $(dmesg | grep -c " left$")"
FLUSH
	down
	v=$(grep -E 'guest (insmod failed|mount failed|no fail_cache_flush)$' "$T") && {
		echo "ioctl-remote: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
	for n in 1 2 3; do
		# A row never added would read as the fix's "no row lease".
		want "row lease was added on volume $n" "^  guest ff$n-leaseadd exit 0\$"
		[ $n = 1 ] || want "row pre and PREPFS were made on volume $n" "^  guest ff$n-errsetup exit 0\$"
		is ff$n-sync0 0
		is ff$n-fired 1
		is ff$n-marked 1
		is ff$n-umount 0
	done
	is grant-ff1 -5
	is ff1-write 1
	media "the failed grant left term 0 on the media" "$IR" lease 0
	for n in 2 3; do
		is ff$n-sibling-sync 1
		is ff$n-root-sync 1
	done
	media "the header before the failed flush 2 carries row lease" "$IE" lease 0
	media "the failed flush 1 left no row lease on the media" "$IF" lease ""
	want "rmmod returned 0" '^  guest rmmod 0$'
	for i in "$IR" "$IE" "$IF"; do
		fo=$("$FSCK" "$i" 2>&1); fs=$?; nc=$((nc + 1))
		[ $fs = 0 ] && echo "  ok    fsck_hammer2 reads $(basename "$i") clean" ||
		    { echo "  FAIL  fsck_hammer2 reads $(basename "$i") clean: exit $fs"; echo "$fo" | tail -5 | sed 's/^/        /'; nf=$((nf + 1)); }
	done
	grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
		echo "ioctl-remote: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
	want "no warning, BUG, KASAN, UBSAN, oops, lockdep, cut-here or left line in the log" \
	    '^  guest log: warn 0 bug 0 kasan 0 ubsan 0 oops 0 circular 0 cut 0 left 0$'
	echo "ioctl-remote: flush: $nc check(s), $nf failed"
	[ $nf = 0 ] || exit 1
	exit 0
fi
timeout 300 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
modprobe dm_mod; insmod /tmp/dm-flakey.ko; insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
[ -e /sys/module/hammer2/parameters/lease_grant ] || { echo "no lease_grant"; exit 9; }
# A grant of term $1 to PFS ROOT, printed as case grant-$2 with the
# module's answer negated, as the exerciser prints an errno.
grant() {
	echo "ROOT $1" > /sys/module/hammer2/parameters/lease_grant 2>/dev/null
	e=$(dmesg | sed -n "s/.*hammer2: lease grant ROOT term $1 error \([0-9]*\)\$/\1/p" | tail -1)
	case "$e" in "") e=none ;; 0) ;; *) e=-$e ;; esac
	echo "case grant-$2 $e"
}
chmod 755 /tmp/h2remote; mkdir -p /mnt/h2r
# By serial: the guest names hot-added disks in its own order, so the
# target names given to virsh are not the guest's /dev names.
i=0; until { [ -b /dev/disk/by-id/virtio-h2iorem ] && [ -b /dev/disk/by-id/virtio-h2ioerr ]; } || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
r=$(readlink -f /dev/disk/by-id/virtio-h2iorem)
[ -b "$r" ] || { echo "mount failed"; exit 9; }
mount -t hammer2 $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote rw /mnt/h2r; echo "rw exit $?"
umount /mnt/h2r; echo "umount $?"
mount -t hammer2 -o ro $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote ro /mnt/h2r; echo "ro exit $?"
umount /mnt/h2r; echo "umount ro $?"
mount -t hammer2 $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
grant 2 norow
/tmp/h2remote leaseadd /mnt/h2r; echo "leaseadd exit $?"
grant 3 first
grant 3 again
grant 2 lower
/tmp/h2remote lease /mnt/h2r; echo "lease exit $?"
umount /mnt/h2r; echo "umount lease $?"
# Its one row is disabled and carries a term, so ROOT is a member still, and
# with nobody to answer it is given no term to write under.
mount -t hammer2 $r@ROOT /mnt/h2r 2> /dev/null; s=$?; echo "case lease-rw-mount $s"; [ $s != 0 ] || umount /mnt/h2r
echo "lease-rw-lines $(dmesg | grep -c "lease elect .*: fewer than a majority's records, error 107, term 0, members 2, records 1,")"
# A member's read-only mount opens its device read-write for the pass, so
# the refusal is read on a device that takes no write.
blockdev --setro $r
mount -t hammer2 -o ro $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
grant 4 ro
umount /mnt/h2r; echo "umount lease ro $?"
blockdev --setrw $r
# The row turned into no master's: ROOT has left its cluster and is written
# alone, in a term of its own.
mount -t hammer2 -o ro $r@ROOT /mnt/h2r || { echo "mount failed"; exit 9; }
/tmp/h2remote leave /mnt/h2r; echo "leave exit $?"
umount /mnt/h2r; echo "umount leave $?"
mount -t hammer2 $r@ROOT /mnt/h2r 2> /dev/null; echo "case leave-rw-mount $?"
echo left > /mnt/h2r/left; sync -f /mnt/h2r; echo "case leave-sync $?"
umount /mnt/h2r; echo "umount left $?"
echo "leave-lines $(dmesg | grep -c "lease elect .*: elected, error 0, term 4, members 1, records 1, votes 1,")"
i=0; until [ -b /dev/disk/by-id/virtio-h2ioerr ] || [ $i -ge 30 ]; do sleep 1; i=$((i+1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2ioerr); sz=$(blockdev --getsz $d)
ok="0 $sz flakey $d 0 180 0"; bad="0 $sz flakey $d 0 0 180 1 error_writes"
hdr="0 128 error
128 $((sz - 128)) linear $d 128"
dmsetup create h2ie --table "$ok" || { echo "dmsetup failed"; exit 9; }
swap() { dmsetup suspend --nolockfs h2ie && printf '%s\n' "$1" | dmsetup load h2ie && dmsetup resume h2ie; echo "swap $2 $?"; }
mkdir -p /mnt/h2e; mount -t hammer2 /dev/mapper/h2ie@ROOT /mnt/h2e || { echo "mount failed"; exit 9; }
/tmp/h2remote errsetup /mnt/h2e; echo "errsetup exit $?"
grant 2 healthy
echo x > /mnt/h2e/f; sync -f /mnt/h2e; echo "pre-sync $?"
swap "$hdr" hdr
grant 3 bad
echo "write-failed-at-grant $(dmesg | grep -c 'a write failed')"
echo "flush-failed-at-grant $(dmesg | grep -c 'the cache flush')"
swap "$bad" bad
dd if=/dev/urandom of=/mnt/h2e/g bs=64k count=4 conv=fsync 2>/dev/null; echo "fsync-on-bad $?"
# A block written from the page cache fails in the file's own writeback,
# ahead of the commit that puts the device in error for it.  The commit is
# an fsync(2): a syncfs(2) would turn the mount read-only.
sync /mnt/h2e/f 2>/dev/null
echo "write-failed-lines $(dmesg | grep -c 'a write failed')"
dmesg | grep -i 'hammer2\|I/O error\|h2ie' | tail -n 25 | sed 's/^/klog-on-bad /'
awk '$2 == "/mnt/h2e" {print "mount-opts " $4}' /proc/mounts
# Refused before it writes: the exerciser reads the row's term from
# memory, which a grant that reached the sync would have moved to 4.
grant 4 marked
/tmp/h2remote err /mnt/h2e /mnt/h2e/f; echo "err exit $?"
swap "$ok" heal
umount /mnt/h2e; echo "umount err $?"
mount -t hammer2 -o ro /dev/mapper/h2ie@ROOT /mnt/h2e || { echo "mount failed"; exit 9; }	# a member now
/tmp/h2remote errafter /mnt/h2e; echo "errafter exit $?"
# The remount's setup anchors a promise from the term the media name (the
# voter's wait, W): a grant inside W is refused, then made once the
# milliseconds the refusal named have passed.
grant 3 promised
echo "promised-lines $(dmesg | grep -c 'lease term 3 refused: promised by the device.s setup for ')"
pm=$(dmesg | sed -n 's/.*lease term 3 refused: promised by the device.s setup for \([0-9]*\) ms more$/\1/p' | tail -1)
sleep $(( ${pm:-0} / 1000 + 1 ))
grant 3 healed
grant 65540 range
echo "range-lines $(dmesg | grep -c 'lease term 65540 refused: more than 65536 above the record.s 3$')"
grant 65539 step
n0=$(dmesg | grep -c 'flush_error 0x')
echo 3 > /sys/module/hammer2/parameters/fail_cache_flush
grant 65540 alloc
echo 0 > /sys/module/hammer2/parameters/fail_cache_flush
echo "alloc-flush-lines $(( $(dmesg | grep -c 'flush_error 0x') - n0 ))"
umount /mnt/h2e; echo "umount after $?"
dmsetup remove h2ie; echo "dmsetup remove $?"
rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") ubsan $(dmesg | grep -c "UBSAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") left $(dmesg | grep -c " left$")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed|dmsetup failed|no lease_grant)$' "$T") && {
	echo "ioctl-remote: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
v=$(grep -E '^  guest (fsync-on-bad 0|write-failed-lines 0|mount-opts ro)' "$T") ||
    grep -Eq '^  guest mount-opts rw' "$T" || v="no mount-opts line"
[ -n "$v" ] && { echo "ioctl-remote: COULD-NOT-RUN: the device was not put in error (${v#  guest })" >&2; exit 2; }
fo=$("$FSCK" "$IR" 2>&1); fs=$?
eo=$("$FSCK" "$IE" 2>&1); es=$?
want "the exerciser ran on the read-write mount" '^  guest rw exit 0$'
want "the exerciser ran on the read-only mount" '^  guest ro exit 0$'
is scan-copyid-neg -22
is scan-copyid-256 -22
is scan-copyid-0 0
is scan-copyid-255 0
is rows-at-start 0
is add-copyid-256 -22
is add-copyid-0 -22
is add-copyid-255 -22
is add-type-unknown -22
is add-flags-unknown -22
is rows-after-refusals 0
is add-lease-bytes-ignored 0
is del-lease-row 0
is rows-after-lease 0
is add-unterminated 0
is add-auto-copyid-in-range 0
is add-unterminated-reads-terminated 0
is del-unterminated-by-path 0
is rows-after-unterminated 0
is add-fill-rows 254
is add-fill-last -28
is add-fill-stops-at-254 0
is rows-after-fill 254
is del-copyid-256 -22
is del-copyid-0 -22
is del-copyid-255 -22
is del-path-unknown -2
is del-copyid-5 0
is del-empty-slot -2
is del-by-path 0
is rows-after-dels 252
is rep-copyid-neg -22
is rep-copyid-1 0
is forged-size -25
is unmapped-buffer -14
is ro-scan 0
is ro-rows 252
is ro-add -30
is ro-del -30
is ro-rep -30
is grant-norow -2
want "the exerciser added the lease row" '^  guest leaseadd exit 0$'
is lease-clid 0
is lease-add 0
is lease-add-under-writer -16
is lease-add-term 0
is grant-first 0
is grant-again -114
is grant-lower -114
want "the exerciser ran on the granted rows" '^  guest lease exit 0$'
is lease-clid-again 0
is lease-row-term 3
is lease-del-last -16
is lease-row-after-del 3
is lease-add-other-over -16
is lease-row-clid-kept 0
is lease-add-second 0
is lease-second-term 3
is lease-del-second 0
is lease-del-last-again -16
is lease-retype-last -16
is lease-add-slave 0
is lease-del-last-master -16
is lease-del-slave 0
is lease-row-final-term 3
is lease-rw-mount 32
want "the member whose one row is disabled asked for a term and got none" '^  guest lease-rw-lines 1$'
want "the exerciser took ROOT out of its cluster" '^  guest leave exit 0$'
is leave-clid 0
is leave-retype 0
is leave-term 3
is leave-del-last -16
is leave-add-master -16
is leave-retype-back -16
is leave-rows-term 3
is leave-rw-mount 0
is leave-sync 0
want "a member that left is elected alone, a cluster of one" '^  guest leave-lines 1$'
is grant-ro -30
media "the media carries row lease at term 4, the one the member that left was elected in" "$IR" lease 4
media "the media carries no row lease2" "$IR" lease2 ""
want "the device-in-error volume was set up" '^  guest errsetup exit 0$'
is setup-clid 0
is setup-add-pre 0
is setup-pre-row 0
is setup-pfs-create 0
is grant-healthy 0
want "the setup was synced before the device failed" '^  guest pre-sync 0$'
is grant-bad -5
want "the table failing the header alone was loaded" '^  guest swap hdr 0$'
want "the failed grant marked no device, so the error sequence alone answered" '^  guest write-failed-at-grant 0$'
want "no cache flush failed at the grant, so the header write was the failure" '^  guest flush-failed-at-grant 0$'
want "the error_writes table was loaded for the fsync" '^  guest swap bad 0$'
is grant-marked -5
want "the exerciser ran on the device in error" '^  guest err exit 0$'
is err-add -5
is err-del -5
is err-rep -5
is err-pre-row 0
is err-pre-term 3
is err-rows 1
is err-pfs-create -5
is err-pfs-delete -5
is err-snapshot -5
is err-inode-get 0
is err-inode-set -5
is err-bulkfree -5
is err-growfs -5
is err-growfs-modified 0
want "the exerciser ran after the remount" '^  guest errafter exit 0$'
is after-pre-row 0
is after-pre-term 2
is after-rows 1
is after-lookup-PREPFS 0
is after-lookup-ERRPFS -2
is after-lookup-ERRSNAP -2
is grant-promised -11
want "the remount's setup promise refused that grant once" '^  guest promised-lines 1$'
is grant-healed 0
is grant-range -34
want "the refused grant printed its line once" '^  guest range-lines 1$'
is grant-step 0
want "site 3 failed the grant's chain flush in the volume step" '^  guest alloc-flush-lines [1-9][0-9]*$'
is grant-alloc -5
media "the device-in-error volume's media carries row pre at term 65540" "$IE" pre 65540
want "rmmod returned 0" '^  guest rmmod 0$'
[ $fs = 0 ]; r=$?; nc=$((nc + 1))
[ $r = 0 ] && echo "  ok    fsck_hammer2 reads the image clean" ||
    { echo "  FAIL  fsck_hammer2 reads the image clean: exit $fs"; echo "$fo" | tail -5 | sed 's/^/        /'; nf=$((nf + 1)); }
[ $es = 0 ]; r=$?; nc=$((nc + 1))
[ $r = 0 ] && echo "  ok    fsck_hammer2 reads the device-in-error image clean" ||
    { echo "  FAIL  fsck_hammer2 reads the device-in-error image clean: exit $es"; echo "$eo" | tail -5 | sed 's/^/        /'; nf=$((nf + 1)); }
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "ioctl-remote: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, UBSAN, oops, lockdep, cut-here or left line in the log" \
    '^  guest log: warn 0 bug 0 kasan 0 ubsan 0 oops 0 circular 0 cut 0 left 0$'
echo "ioctl-remote: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
exit 0

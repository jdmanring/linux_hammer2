#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a slave key the synchronization pass kept outlives a restart of
# the thread under an inode whose tid reads as its master's.
#
# The pass copies an inode's meta and destroys keys under it without
# stamping it, and stamps it with the master's tid only after a clean
# scan of its subtree. The flush raises an inode to its newest child's
# tid regardless (hammer2_flush.c, the blockref update), so a scan that
# kept a key can leave the inode reading equal to the master's with the
# kept key under it. The thread's rescan set makes the next pass look
# again; a module reload or a PFS teardown loses the set, and every pass
# after it reads the two inodes equal and skips the subtree. The first
# pass after a thread start keeps every slave key the master lacks, its
# snapshot cut being 0, so a slave that returns after the master punched
# a block and restarts again before its second pass keeps that block. The
# fix: a target snapshot found kept at a pass's start, the mark of a slave
# holding an unverified pass's writes, makes that pass compare every
# inode once.
#
# One guest, two volumes found by serial, read below as A and B:
#   1  a MASTER CL on A with file F of four 64 KiB blocks and 50 small
#      files, a SLAVE CL on B, whose creation starts the thread; the run
#      waits for a verified pass.
#   2  B unmounted, which stops the thread. On A: block 1 of F punched,
#      synced, block 3 rewritten, synced; both unmounted, rmmod.
#   3  insmod, both mounted: the first pass, then both unmounted before a
#      second can start, rmmod, and F read from each volume's media.
#   4  insmod, both mounted, passes until one verifies, both unmounted at
#      once, rmmod, and F read again. The unmount follows the verdict
#      before the next poll, since the idle stamp's live pass after a
#      verified one compares by the inode's own tid and would remove the
#      key by itself, hiding what the snapshot passes did.
#
#   premise  phase 3's pass kept key 0x10000 of F and did not verify, and
#            after it F's inode tid on B equals A's while B holds the key
#            and A does not. A run without it is COULD-NOT-RUN.
#   subject  phase 4 found the target kept and compared every inode
#            ("syncthr: rescan all"); that pass, its cut 0 again, kept the
#            key and ended newer, not verified; a later pass removed it and
#            verified, and CL on B no longer holds key 0x10000. The module
#            before the fixes verifies phase 4's first pass with nothing
#            compared and leaves the key on B; the module with the rescan
#            alone verifies the pass that kept the key; the module without
#            the transaction id's seed at the elements' attach, CL being
#            mounted in neither phase 3 nor 4, cuts below every key, keeps
#            the key on every pass and verifies none in the phase's wait.
#
# Every run also reads, after the last unload: no h2 thread left, every
# rmmod 0, and no WARNING, BUG, KASAN, Oops, lockdep, cut here or "left"
# line in the log, behind the ring marker. H2_KO names a module for the
# guest's kernel; no debug knob is needed. Needs the fleet; exits 2
# without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IA=$FIX/restart-rescan-a.img IB=$FIX/restart-rescan-b.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) || exit 2
trap 'rm -f "$T"' EXIT
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdc >/dev/null 2>&1; virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; destroyed=1; }
}
destroyed=0
for img in "$IA" "$IB"; do
	rm -f "$img"; truncate -s 2G "$img" && "$NEWFS" -L ROOT "$img" >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: newfs"; exit 2; }
done
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
# Each disk carries its image's name as its serial, and the guest finds
# each volume by it: a guest slow to probe can name the second disk vdb.
virsh attach-disk $GUEST "$IA" vdb --targetbus virtio --serial h2rescana >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IB" vdc --targetbus virtio --serial h2rescanb >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "sync-restart-rescan: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 1200 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
byserial() { for b in /sys/block/vd*; do [ "$(cat $b/serial 2>/dev/null)" = "$1" ] && echo /dev/${b##*/}; done; }
A=$(byserial h2rescana) B=$(byserial h2rescanb)
[ -b "$A" ] && [ -b "$B" ] && [ "$A" != "$B" ] || { echo "SETUP disk by serial not found: master '$A', slave '$B'"; exit 9; }
echo "disks master $A slave $B"
dmesg -C; echo h2ring-start > /dev/kmsg
after() {	# marker, extended regex: matching lines since the marker
	dmesg | awk -v m="$1" -v r="$2" 'index($0, m) { n = 0; on = 1; next } on && $0 ~ r { n++ } END { print n + 0 }'
}
V='syncsnap: (verified|unverified|newer) clindex'
load() { insmod /tmp/h2.ko debug=0x8000 || { echo "SETUP insmod failed"; exit 9; }; }
unload() { rmmod hammer2; echo "rmmod $1 $?"; }
mountboth() {
	mount -t hammer2 $A@ROOT /mnt/h2m || { echo "SETUP mount A ROOT failed"; exit 9; }
	mount -t hammer2 $B@ROOT /mnt/h2s || { echo "SETUP mount B ROOT failed"; exit 9; }
}
# phase: F's inode tid and data keys on each volume. F has one inum in
# every PFS that holds it, so each copy is named by its PFS: a PFS root is
# the inode numbered 1, whose filename line comes before its inum line.
# CL's copy is tagged by the volume alone (A, B), which the checks read;
# another PFS's (the target snapshot) as volume:name, printed and not read.
media() {
	for v in A:$A B:$B; do
		hammer2 -v show ${v#*:} 2>/dev/null | awk -v p="$1" -v t=${v%%:*} -v n="$INO" '
		/^ *(inode|indirect|empty|dirent|data)\.[0-9]/ { mode = $1; sub(/\..*/, "", mode) }
		mode == "inode" && /^ *inode\.[0-9]/ { im = ""; next }
		mode == "data" && /^ *data\.[0-9]/ { key = $3; next }
		mode == "inode" && $1 == "filename" { fn = $2; gsub(/"/, "", fn) }
		mode == "inode" && /mod=/ && im == "" { im = $0; sub(/.*mod=/, "", im); sub(/ .*/, "", im) }
		mode == "inode" && $1 == "inum" {
			inum = $2
			if (inum == "0x0000000000000001") tag = (fn == "CL") ? t : t ":" fn
			if (inum == n) print p, tag, "inode-mod", im
		}
		mode == "data" && /mod=/ { m = $0; sub(/.*mod=/, "", m); sub(/ .*/, "", m); if (inum == n) print p, tag, "data", key, m; mode = "" }'
	done
}
pass_lines() {	# marker, prefix
	dmesg | awk -v m="$1" 'index($0, m) { on = 1 } on && /syncsnap: (kept|target|verify|verified|unverified)|syncthr: rescan all/' | sed "s/^/$2 /"
}
mkdir -p /mnt/h2m /mnt/h2c /mnt/h2s
# 1
load
mount -t hammer2 $A@ROOT /mnt/h2m || { echo "SETUP mount A ROOT failed"; exit 9; }
hammer2 -s /mnt/h2m pfs-create CL >/dev/null 2>&1 || { echo "SETUP master pfs-create failed"; exit 9; }
clid=$(hammer2 -s /mnt/h2m pfs-list | awk '$3=="CL"{print $2}')
mount -t hammer2 $A@CL /mnt/h2c || { echo "SETUP mount A CL failed"; exit 9; }
mkdir /mnt/h2c/d; i=0; while [ $i -lt 50 ]; do head -c 3000 /dev/urandom > /mnt/h2c/d/f$i; i=$((i + 1)); done
dd if=/dev/urandom of=/mnt/h2c/F bs=64k count=4 2>/dev/null; sync
INO=$(printf '0x%016x' "$(stat -c %i /mnt/h2c/F)"); echo "F inum $INO"
umount /mnt/h2c || { echo "SETUP umount A CL failed"; exit 9; }
mount -t hammer2 $B@ROOT /mnt/h2s || { echo "SETUP mount B ROOT failed"; exit 9; }
echo h2rescan-phase1 > /dev/kmsg
hammer2 -s /mnt/h2s -t SLAVE -u "$clid" pfs-create CL >/dev/null 2>&1 || { echo "SETUP slave pfs-create failed"; exit 9; }
i=0; until [ "$(after h2rescan-phase1 'syncsnap: verified clindex')" -ge 1 ] || [ $i -ge 1200 ]; do sleep 0.1; i=$((i + 1)); done
[ "$(after h2rescan-phase1 'syncsnap: verified clindex')" -ge 1 ] || { echo "SETUP no verified pass in phase 1 within 120 s"; exit 9; }
# 2
umount /mnt/h2s || { echo "SETUP umount B ROOT failed"; exit 9; }
echo "phase2 threads $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
mount -t hammer2 $A@CL /mnt/h2c || { echo "SETUP mount A CL failed"; exit 9; }
fallocate -p -o 65536 -l 65536 /mnt/h2c/F || { echo "SETUP punch failed"; exit 9; }
sync
dd if=/dev/urandom of=/mnt/h2c/F bs=64k seek=3 count=1 conv=notrunc 2>/dev/null; sync
umount /mnt/h2c; umount /mnt/h2m; unload phase2
# 3
load; echo h2rescan-phase3 > /dev/kmsg; mountboth
i=0; until [ "$(after h2rescan-phase3 "$V")" -ge 1 ] || [ $i -ge 2400 ]; do sleep 0.05; i=$((i + 1)); done
umount /mnt/h2s; umount /mnt/h2m
echo "phase3 verdicts $(after h2rescan-phase3 "$V") verified $(after h2rescan-phase3 'syncsnap: verified clindex') kept $(after h2rescan-phase3 'syncsnap: kept absent 0000000000010000/') rescanall $(after h2rescan-phase3 'syncthr: rescan all') target-kept $(after h2rescan-phase3 'syncsnap: target .* kept')"
pass_lines h2rescan-phase3 phase3-klog
unload phase3
media phase3
# 4
load; echo h2rescan-phase4 > /dev/kmsg; mountboth
i=0; until [ "$(after h2rescan-phase4 'syncsnap: verified clindex')" -ge 1 ] || [ $i -ge 3600 ]; do sleep 0.05; i=$((i + 1)); done
umount /mnt/h2s; echo "umount B ROOT $?"
umount /mnt/h2m; echo "umount A ROOT $?"
echo "phase4 verdicts $(after h2rescan-phase4 "$V") verified $(after h2rescan-phase4 'syncsnap: verified clindex') newer $(after h2rescan-phase4 'syncsnap: newer clindex') kept $(after h2rescan-phase4 'syncsnap: kept absent 0000000000010000/') rescanall $(after h2rescan-phase4 'syncthr: rescan all') target-kept $(after h2rescan-phase4 'syncsnap: target .* kept')"
pass_lines h2rescan-phase4 phase4-klog
# A process list that cannot be read prints "unread", not a 0 that passes.
echo "h2 threads after the last unmount $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2' /tmp/h2ps; true; } || echo unread)"
unload phase4
media phase4
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here") left $(dmesg | grep -cE '[0-9]+ (modified )?(chain|inode|dio) left')"
REMOTE
down
v=$(grep -E 'guest SETUP' "$T") && { echo "sync-restart-rescan: COULD-NOT-RUN: ${v#  guest SETUP }" >&2; exit 2; }
# F's inode tid and key 0x10000 in CL on a volume after a phase; a target
# snapshot's copy of F is printed under its own tag and not counted.
imod() { awk -v p="$1" -v t="$2" '$2 == p && $3 == t && $4 == "inode-mod" { print $5; exit }' "$T"; }
nkey() { awk -v p="$1" -v t="$2" '$2 == p && $3 == t && $4 == "data" && $5 ~ /^0000000000010000\// { n++ } END { print n + 0 }' "$T"; }
pv() { awk -v p="$1" -v k="$2" '$2 == p && $3 == "verdicts" { for (i = 3; i < NF; i += 2) if ($i == k) print $(i + 1) }' "$T"; }
am=$(imod phase3 A) bm=$(imod phase3 B)
echo "sync-restart-rescan: phase 3 F inode tid A ${am:-none} B ${bm:-none}, key 0x10000 A $(nkey phase3 A) B $(nkey phase3 B); phase 4 A $(nkey phase4 A) B $(nkey phase4 B)"
# The premise: one pass in phase 3 kept the punched block and did not
# verify, and left F's inode on B reading A's tid over it.
[ "$(pv phase3 verdicts)" = 1 ] && [ "$(pv phase3 verified)" = 0 ] && [ "$(pv phase3 kept)" -ge 1 ] 2>/dev/null &&
    [ -n "$am" ] && [ "$am" = "$bm" ] && [ "$(nkey phase3 A)" = 0 ] && [ "$(nkey phase3 B)" -ge 1 ] || {
	echo "sync-restart-rescan: COULD-NOT-RUN: phase 3 did not leave F's inode equal over a kept key after one pass" >&2
	grep -E 'guest phase3 ' "$T" >&2; exit 2; }
want "phase 4's first pass found the target kept, and a pass verified" 'guest phase4 verdicts [0-9]+ verified [1-9][0-9]* newer [0-9]+ kept [0-9]+ rescanall [0-9]+ target-kept [1-9]'
want "phase 4 compared every inode once" 'guest phase4 verdicts [0-9]+ verified [0-9]+ newer [0-9]+ kept [0-9]+ rescanall 1 '
want "the pass that kept the key ended newer, not verified" 'guest phase4 verdicts [0-9]+ verified [0-9]+ newer [1-9][0-9]* kept [1-9]'
nc=$((nc + 1))
[ "$(nkey phase4 B)" = 0 ] && [ "$(nkey phase4 A)" = 0 ] && echo "  ok    the punched block is gone from the slave" ||
    { echo "  FAIL  the punched block is gone from the slave (B holds key 0x10000 $(nkey phase4 B) time(s))"; nf=$((nf + 1)); }
want "both unmounts of phase 4 returned 0" 'guest umount B ROOT 0$'
want "and the second" 'guest umount A ROOT 0$'
want "no hammer2 thread outlived the last unmount" 'guest h2 threads after the last unmount 0$'
nc=$((nc + 1))
[ "$(grep -cE 'guest rmmod phase[234] 0$' "$T")" = 3 ] && echo "  ok    the three rmmods returned 0" ||
    { echo "  FAIL  the three rmmods returned 0"; nf=$((nf + 1)); }
nc=$((nc + 1))
[ $destroyed = 0 ] && echo "  ok    the guest shut down by itself" ||
    { echo "  FAIL  the guest shut down by itself"; nf=$((nf + 1)); }
echo "sync-restart-rescan: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "sync-restart-rescan: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep, cut-here or left line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0 left 0$'
[ $nf = 0 ] || exit 1
exit 0

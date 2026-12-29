#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether names go into a directory and come out of it as they were given,
# where a create no longer looks for a free key before it takes one and
# creates of one directory run side by side.
#
#   collide  test/h2collide.c makes 60 names that share one directory hash,
#            at 48, 80 and 200 letters (an entry holds up to 64 of its
#            block reference's bytes and a longer name takes a block), and at
#            48 and 80 in turn, where a long name lies between two short,
#            then creates, looks up, lists, renames and removes them.
#   crowd    eight tasks make 40000 files in one directory. The listing must
#            be the names given, from memory and again from the disk, and
#            the count right after some are removed.
#   saves    32 tasks write and fsync(2) in that directory at once; what
#            they wrote is read back after a remount.
#   find     41 files stay in a directory that four tasks fill with 20000
#            others and empty again, five times, with the caches dropped all
#            the while. Four tasks look for the 41, which must be found every
#            time, and for 41 that were never made. A search that begins at a
#            block kept from an earlier one meets blocks here that have left
#            the directory.
#   folded   2000 files beside six are removed, and the lookup of one of the
#            six is held between finding the block of the inode index it
#            begins at and locking it (near_hold_ms) while a sync empties and
#            folds that block. The file must be found.
#
# A module whose create gives up on the first key that is taken must fail
# the first; that is the control.
#
# H2_KO names a module for the guest's kernel. Needs the fleet; exits 2
# without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IM=$FIX/names.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) && B=$(mktemp) || exit 2
trap 'rm -f "$T" "$B"' EXIT
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
cc -O2 -Wall -static -o "$B" "$(dirname "$0")/../test/h2collide.c" || { echo "COULD-NOT-RUN: cc"; exit 2; }
rm -f "$IM"; truncate -s 4G "$IM" && "$NEWFS" -L ROOT "$IM" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
# One lockdep report turns lockdep off until the next boot.
dl=$($SSH "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && { echo "COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report"; down; exit 2; }
virsh attach-disk $GUEST "$IM" vdb --targetbus virtio --serial h2names >/dev/null 2>&1 || { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$B" "$GUEST_SSH:/tmp/h2collide" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "names: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 1200 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg; chmod 755 /tmp/h2collide
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2names ] && [ $i -lt 20 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2names); M=/mnt/h2names; mkdir -p $M
mount -t hammer2 $d@ROOT $M || { echo "mount failed"; exit 9; }
P=/sys/module/hammer2/parameters; mkdir $M/h $M/g; seq -f "$M/h/k%g" 6 | xargs touch; seq -f "$M/g/x%g" 2000 | xargs touch; sync
echo 3 > /proc/sys/vm/drop_caches; stat $M/h/k1 > /dev/null; b=$?; seq -f "$M/g/x%g" 2000 | xargs rm; echo 1 > /proc/sys/vm/drop_caches
echo 4000 > $P/near_hold_ms; (stat -c %n $M/h/k6 > /tmp/h2near 2>&1; echo $? >> /tmp/h2near) & sleep 1
h=$(dmesg | grep -c "near held"); g=$(dmesg | grep -c "near hold ended"); sync; e=$(dmesg | grep -c "near hold ended"); wait
echo "folded warm $b held $((h + 0))/$g synced inside $((1 - e)) stat $(tr '\n' ' ' < /tmp/h2near)left $(ls -U $M/h | wc -l)"
for l in 48 80 200 "48 80" "80 48"; do /tmp/h2collide "$M/c$l" 60 $l; echo "collide $l rc $?"; done
given() { for t in 1 2 3 4 5 6 7 8; do seq -f "f$t-%g" 5000; done | sort | sha256sum; }
got() { ls -U $M/d | sort | sha256sum; }
mkdir $M/d; for t in 1 2 3 4 5 6 7 8; do (cd $M/d && seq -f "f$t-%g" 5000 | xargs touch) & done; wait
echo "crowd in memory $([ "$(got)" = "$(given)" ] && echo same || echo differs)"
sync; echo 3 > /proc/sys/vm/drop_caches
echo "crowd from disk $([ "$(got)" = "$(given)" ] && echo same || echo differs)"
(cd $M/d && seq -f "f1-%g" 1 2 5000 | xargs rm); echo "crowd after removal $(ls -U $M/d | wc -l)"
mkdir $M/e; (cd $M/e && seq -f "k%g" 0 500 20000 | xargs touch); : > /tmp/h2find
for t in 1 2 3 4; do (r=0 m=0 g=0; cd $M/e; while [ -e /tmp/h2find ]; do
	m=$((m + 41 - $(seq -f "k%g" 0 500 20000 | xargs stat -c %n 2> /dev/null | wc -l)))
	g=$((g + $(seq -f "n%g" 0 500 20000 | xargs stat -c %n 2> /dev/null | wc -l))); r=$((r + 1)); done
	echo "$r $m $g" > /tmp/h2found.$t) & done
(while [ -e /tmp/h2find ]; do echo 2 > /proc/sys/vm/drop_caches; sleep 0.1; done) &
for r in 1 2 3 4 5; do
	for t in 1 2 3 4; do (cd $M/e && seq -f "x$t-%g" 5000 | xargs touch && seq -f "x$t-%g" 5000 | xargs rm) & p="$p $!"; done
	wait $p; p=; sync -f $M/e; done
rm /tmp/h2find; wait
echo "find $(cat /tmp/h2found.* | awk '{r += $1; m += $2; g += $3} END {print (r > 20 ? "ran" : "ran too little"), r, "missed", m, "made up", g}') left $(ls -U $M/e | wc -l)"
for t in $(seq 32); do (n=0; for r in $(seq 40); do
	printf '%4096s' "$t-$r" | dd of=$M/d/s$t bs=4096 count=1 iflag=fullblock conv=notrunc,fsync 2> /dev/null || n=$((n + 1)); done
	echo "$n" > /tmp/h2save.$t) & done; wait
echo "saves failed $(cat /tmp/h2save.* | awk '{n += $1} END {print n + 0}') of $(cat /tmp/h2save.* | wc -l) tasks"; rm -f /tmp/h2save.*
umount $M; mount -t hammer2 $d@ROOT $M || { echo "remount failed"; exit 9; }
n=0; for t in $(seq 32); do [ "$(tr -d ' ' < $M/d/s$t)" = "$t-40" ] && n=$((n + 1)); done; echo "saves read back $n"
umount $M; echo "umount $?"; rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep -E "cut here|WARNING:|BUG:" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && {
	echo "names: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
for l in 48 80 200 "48 80" "80 48"; do want "60 names of $l letters and one hash come out as given" "guest collide $l rc 0\$"; done
want "a crowded directory lists the names given" 'guest crowd in memory same$'
want "and again from the disk" 'guest crowd from disk same$'
want "and holds 37500 after 2500 are removed" 'guest crowd after removal 37500$'
want "41 names are found all the while their directory is filled and emptied" 'guest find ran [0-9]+ missed 0 made up 0 left 41$'
want "a name is found when a sync folds the block its search was to begin at" 'guest folded warm 0 held 1/0 synced inside 1 stat [^ ]*/h/k6 0 left 6$'
want "no save of 32 tasks failed" 'guest saves failed 0 of 32 tasks$'
want "and each task's last one is there after a remount" 'guest saves read back 32$'
want "rmmod returned 0" 'guest rmmod 0$'
python3 "$(dirname "$0")/h2-dangling.py" "$IM" ROOT 2>&1 | sed 's/^/  host /' | tee -a "$T"
want "the image holds no entry without an inode and no inode without a name" 'host .* 0 without an inode, 0 inode\(s\) no entry names'
echo "names: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "names: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
[ $nf = 0 ] || exit 1
exit 0

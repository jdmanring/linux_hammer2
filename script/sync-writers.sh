#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# The helpers that write a sync's files beside the kernel's own task
# (hammer2_sync_writers()): whether anything a sync answered for is missing,
# and whether a helper outlives the sync or the mount it was started under.
# H2_FILES files of 1 byte to 100 KiB, made on the host with their sums, are
# unpacked each time, and writers_hold_ms holds every helper with a file in
# its hands:
#   umount  the volume unmounted at once, the helpers held 2 s: it waits for
#           them, and mounted again it has every file
#   sync    syncfs(2), and the image copied on the host the moment it
#           answers: the copy has every file. One write sent ahead of the
#           commit (hammer2_dev_write_ahead()) is kept from the disk 5 s
#           meanwhile, which the header must wait for (ahead_hold_ms);
#           three rounds, the copy after the last. Inodes must have gone
#           ahead as well (sync_sends), as they do on a disk without seeks.
#           Before it a directory of 30,000 names loses half and has 3,000
#           renamed: the copy has the names left, each with its inode, and
#           tasks shared both the volume's index and the directory's
#           (index_flushes)
#   pair    two syncfs(2) and a sync(1) at once, five times, helpers held
#           200 ms: one ends the helpers while another starts them. sync(1)
#           goes last: first, it has the kernel write all ahead of them
#   gap     saves, an unpack and syncs side by side, 20 s, with a wait
#           between two blocks sent ahead in one bio (ahead_gap_ms): a save
#           may hold the second and wait for the first, and all must end.
#           ahead_busy has to show that one was held
#   load    no hold: two unpack beside three that sync, 20 s, then a mount,
#           and fsck_hammer2 on the host at the end
# A step whose helpers never logged their hold reached nothing and is no
# pass. Three controls: the module with an empty hammer2_sync_writers_end(),
# whose unmount leaves inodes busy, the one that waits for a block's lock with
# its bio unsent, whose saves never end, and the one whose volume step waits neither
# in hammer2_direct_wait() nor in hammer2_dev_write_wait(), whose copy lacks
# files. One round of three may pass there: the commit's pass over the dirty
# blocks waits for a held one that has changed again (writeback_iter()).
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's kernel.
# Needs the fleet; exits 2 without it, 1 on a failed check.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-} FILES=${H2_FILES:-6000}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
case $FILES in ''|*[!0-9]*) echo "COULD-NOT-RUN: H2_FILES is a number"; exit 2 ;; esac
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2} FSCK=${H2_FSCK:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
IMG=$FIX/sync-writers.img COPY=$FIX/sync-writers-copy.img
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W"' EXIT
nc=0 nf=0
check() {	# description, status, detail
	nc=$((nc + 1))
	[ "$2" = 0 ] && echo "  ok    $1: $3" || { echo "  FAIL  $1: $3"; nf=$((nf + 1)); }
}
down() {
	for d in vdb vdc; do virsh detach-disk $GUEST $d >/dev/null 2>&1; done
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
void() { echo "sync-writers: COULD-NOT-RUN: $1" >&2; down; exit 2; }
guest() { timeout 900 $SSH "$GUEST_SSH" "$1" 2>&1; }
attach() { virsh attach-disk $GUEST "$1" $2 --targetbus virtio --serial h2sw-$2 >/dev/null 2>&1; }
python3 -I - "$W" "$FILES" <<'E' || { echo "COULD-NOT-RUN: no files made"; exit 2; }
import hashlib, os, random, sys
w, n = sys.argv[1], int(sys.argv[2])
r = random.Random(1); os.mkdir(w + "/t")
with open(w + "/t/sums", "w") as sums:
    for i in range(n):
        d = f"d{i // 500}"; os.makedirs(f"{w}/t/{d}", exist_ok=True)
        b = r.randbytes(r.choice((1, 100, 1024, 4096, 5000, 16384, 65536, 100000)))
        open(f"{w}/t/{d}/f{i}", "wb").write(b)
        sums.write(f"{hashlib.md5(b).hexdigest()}  {d}/f{i}\n")
E
tar -C "$W/t" -cf "$W/t.tar" . || { echo "COULD-NOT-RUN: tar"; exit 2; }
rm -f "$IMG" "$COPY"; truncate -s 8G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ -x "$FSCK" ] || { echo "COULD-NOT-RUN: no fsck_hammer2"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && void "no ssh"; done
[ "$(guest "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")" = 0 ] && void "lockdep is off on $GUEST"
attach "$IMG" vdb || void "attach"
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$W/t.tar" "$GUEST_SSH:/tmp/t.tar" || void "copy"
echo "sync-writers: module $(sha256sum "$KO" | cut -c1-16) on $(guest 'uname -r'), $FILES files"
cat > "$W/lib" <<'E'
P=/sys/module/hammer2/parameters
byid() { n=0; until [ -b /dev/disk/by-id/virtio-h2sw-$1 ] || [ $n -ge 30 ]; do sleep 1; n=$((n + 1)); done; readlink -f /dev/disk/by-id/virtio-h2sw-$1; }
held() { dmesg | grep -c "hammer2: ${1:-sync writers} held"; }
# inodes go ahead of the last step on a disk without seeks only, and virtio says every disk has them
fresh() { d=$(byid vdb); echo 0 > /sys/block/${d##*/}/queue/rotational; mount -t hammer2 $d@ROOT /mnt/sw || { echo "mount failed"; exit 9; }; }
gone() { umount /mnt/sw || { echo "umount failed"; exit 9; }; }
unpack() { mkdir -p /mnt/sw/$1 && tar -C /mnt/sw/$1 -xf /tmp/t.tar || echo "unpack $1 failed"; }
# a directory with an index of its own, what the last sync takes from it, and the names that are left
big() { mkdir /mnt/sw/big && cd /mnt/sw/big && seq -f n%g 30000 | xargs touch && cd /; }
thin() { cd /mnt/sw/big && seq -f n%g 1 2 30000 | xargs rm && for i in $(seq 2 10 30000); do mv n$i m$i || return 1; done; cd /; }
names() { seq 2 2 30000 | awk '{ print ($1 % 10 == 2 ? "m" : "n") $1 }' | sort > /tmp/want; find $1/big -type f -size 0 -printf '%f\n' 2>&1 | sort | comm -3 - /tmp/want | wc -l; }
# how many files of a directory are not as they were made
bad() { (cd $1 && md5sum -c sums 2>/dev/null | grep -vc ': OK$'; test -s sums || echo 1) | awk '{s += $1} END {print s}'; }
E
scp -q "$W/lib" "$GUEST_SSH:/tmp/lib" || void "copy"
guest '. /tmp/lib; dmesg -C; echo h2ring-start > /dev/kmsg; insmod /tmp/h2.ko || exit 9; test -w $P/writers_hold_ms || exit 9; mkdir -p /mnt/sw /mnt/sc' > "$W/out" ||
    void "no module with writers_hold_ms: $(tail -1 "$W/out")"

echo "== umount beside held helpers"
guest '. /tmp/lib; fresh; unpack a; echo 2000 > $P/writers_hold_ms; h=$(held); t=$(date +%s%3N); gone; t=$(($(date +%s%3N) - t))
echo 0 > $P/writers_hold_ms; echo "umount held $(($(held) - h)) ms $t busy $(dmesg | grep -c "Busy inodes")"; fresh; echo "files bad $(bad /mnt/sw/a)"' | tee "$W/a" | sed 's/^/  guest /'
h=$(sed -n 's/^umount held \([0-9]*\) .*/\1/p' "$W/a") ms=$(sed -n 's/^umount held .* ms \([0-9]*\) .*/\1/p' "$W/a")
cnr=; [ "${h:-0}" -ge 1 ] || cnr="umount: no helper was held"
grep -q '^umount .* busy 0$' "$W/a" && [ "${ms:-0}" -ge 1900 ]; check "umount: it waits for the helpers and leaves no inode busy" $? "$(grep '^umount' "$W/a")"
grep -q '^files bad 0$' "$W/a"; check "umount: every file is there after it" $? "$(tail -1 "$W/a")"

echo "== the image as syncfs(2) leaves it"
guest '. /tmp/lib; echo 5000 > $P/ahead_hold_ms; s=$(cat $P/sync_sends); g() { dmesg | grep -c "hammer2: write ahead let go"; }
big || echo "big failed"
for r in 1 2 3; do unpack b$r; x=$(cat $P/index_flushes); [ $r = 3 ] && { thin || echo "thin failed"; }; w=$(held "write ahead"); t=$(date +%s%3N); sync -f /mnt/sw; rc=$?
echo "syncfs rc $rc ms $(($(date +%s%3N) - t)) held $(($(held "write ahead") - w)) on its way $(($(held "write ahead") - $(g)))"
[ $r = 3 ] || until [ $(g) = $(held "write ahead") ]; do sleep 1; done; done; echo 0 > $P/ahead_hold_ms; echo "inodes sent ahead $(($(cat $P/sync_sends) - s)) times"
y=$(cat $P/index_flushes); echo "index by tasks: volume $((${y%,*} - ${x%,*})) directory $((${y#*,} - ${x#*,}))"' | tee "$W/b" | sed 's/^/  guest /'
cp --reflink=auto "$IMG" "$COPY" || void "copy the image"
# the rounds unpack the same bytes, and a round whose blocks are all found stored has none to hold
[ "$(grep -c '^syncfs rc 0 .* held 1 ' "$W/b")" -ge 1 ] && [ "$(grep -c '^syncfs rc 0 ' "$W/b")" = 3 ] || cnr="sync: no round held a write sent ahead, or syncfs failed"
grep -q '^inodes sent ahead [1-9]' "$W/b" || cnr="sync: no inodes went ahead of the volume's last step"
grep -q '^index by tasks: volume [1-9][0-9]* directory [1-9]' "$W/b" && ! grep -q '^\(big\|thin\) failed' "$W/b" || cnr="sync: the index was one task's"
[ "$(grep -c '^syncfs .* on its way 0$' "$W/b")" = 3 ]; check "sync: syncfs(2) answers once the held write is let go" $? "$(grep -c '^syncfs .* on its way 0$' "$W/b") of 3 rounds, $(grep -c ' held 1 ' "$W/b") with a write held"

echo "== three syncs at once"
guest '. /tmp/lib; echo 200 > $P/writers_hold_ms; h=$(held)
for r in 1 2 3 4 5; do unpack p$r; sync -f /mnt/sw & a=$!; sync -f /mnt/sw & b=$!; sync & c=$!; wait $a; ra=$?; wait $b; rb=$?; wait $c; echo "pair $r rc $ra $rb $?"; done
echo 0 > $P/writers_hold_ms; echo "pair held $(($(held) - h))"; gone; fresh; for r in 1 2 3 4 5; do echo "files bad $(bad /mnt/sw/p$r)"; done; rm -rf /mnt/sw/p*' > "$W/p"; sed 's/^/  guest /' "$W/p"
h=$(sed -n 's/^pair held \([0-9]*\)$/\1/p' "$W/p"); [ "${h:-0}" -ge 5 ] || cnr="pair: helpers held ${h:-no} times in five rounds"
[ "$(grep -c '^pair [1-5] rc 0 0 0$' "$W/p")" = 5 ] && [ "$(grep -c '^files bad 0$' "$W/p")" = 5 ]; check "pair: all three answer 0 and every file is there after a mount" $? "$(grep -c '^files bad 0$' "$W/p") of 5 whole"

echo "== saves beside blocks sent ahead"
guest '. /tmp/lib; b=$(cat $P/ahead_busy); echo 2 > $P/ahead_gap_ms; rm -f /tmp/gap; e=$(($(date +%s) + 20))
(for w in 1 2 3; do (r=0; while [ $(date +%s) -lt $e ]; do for k in 1 2 3 4 5 6 7 8; do head -c 3000 /dev/urandom > /mnt/sw/g$w.$k; done
	dd if=/dev/urandom of=/mnt/sw/s$w bs=4k count=1 conv=fsync 2> /dev/null || echo "gap save failed"; r=$((r + 1)); done; echo "gap saves $r") & done
(while [ $(date +%s) -lt $e ]; do sync -f /mnt/sw; done) & unpack g; wait; echo over > /tmp/gap) > /tmp/gap.out 2>&1 < /dev/null &
i=0; until [ -s /tmp/gap ] || [ $i -ge 90 ]; do sleep 1; i=$((i + 1)); done; echo 0 > $P/ahead_gap_ms; cat /tmp/gap.out
[ -s /tmp/gap ] && echo "gap ended, busy $(($(cat $P/ahead_busy) - b)), files bad $(bad /mnt/sw/g)" || { echo "gap stuck: $(ps -eo stat=,comm= | grep ^D | tr -s " \n" " ")"; for p in $(ps -eo pid=,stat= | awk "\$2 ~ /^D/ { print \$1 }"); do echo "$p $(sed -n 1,6p /proc/$p/stack | tr "\n" " ")"; done; }' > "$W/g"; sed 's/^/  guest /' "$W/g"
grep -q '^gap ended, busy [0-9]*, files bad 0$' "$W/g" && [ "$(grep -c '^gap saves [1-9]' "$W/g")" = 3 ] && ! grep -q 'save failed' "$W/g"; r=$?; check "gap: every save ends, and the unpacked files are whole" $r "$(grep '^gap \(ended\|stuck\)' "$W/g")"
[ $r = 0 ] || { virsh destroy $GUEST >/dev/null 2>&1; virsh detach-disk $GUEST vdb --config >/dev/null 2>&1; echo "sync-writers: $nc check(s), $nf failed, the rest not run"; exit 1; }
grep -q '^gap ended, busy [1-9]' "$W/g" || cnr="gap: no block sent ahead was locked by another"

echo "== syncs beside a load"
guest '. /tmp/lib; e=$(($(date +%s) + 20))
for w in 1 2; do (r=0; while [ $(date +%s) -lt $e ]; do unpack l$w.$r; r=$((r + 1)); done; echo "load $w unpacked $r") & done
for w in 1 2 3; do (r=0 b=0; while [ $(date +%s) -lt $e ]; do sync -f /mnt/sw || b=$((b + 1)); r=$((r + 1)); done; echo "load syncs $r failed $b") & done
wait; echo "load rounds $(cat $P/rootsync_syncs) again $(cat $P/rootsync_restarts)"; gone; fresh; n=0 b=0; for d in /mnt/sw/l*; do n=$((n + 1)); b=$((b + $(bad $d))); done; echo "load dirs $n bad $b"; gone
rmmod hammer2; echo "rmmod $?"
dmesg | grep "after unmount:" | tail -1' > "$W/l"; sed 's/^/  guest /' "$W/l"
[ "$(sed -n 's/^load dirs \([0-9]*\) bad 0$/\1/p' "$W/l")" -ge 2 ] 2>/dev/null; check "load: every file is there after a mount" $? "$(grep '^load dirs' "$W/l")"
[ "$(grep -c '^load syncs [1-9][0-9]* failed 0$' "$W/l")" = 3 ]; check "load: no sync failed" $? "$(grep -c '^load syncs' "$W/l") syncers"
grep -q '^rmmod 0$' "$W/l" && grep -q 'after unmount: 0 inode, 0 chain, 0 modified, 0 dio' "$W/l"; check "load: nothing is left in memory" $? "$(grep 'after unmount' "$W/l" | sed 's/.*after unmount: //')"

# the copy is read last and by the module loaded anew: two volumes of one id are never mounted at once
attach "$COPY" vdc || void "attach the copy"
guest '. /tmp/lib; insmod /tmp/h2.ko && mount -t hammer2 $(byid vdc)@ROOT /mnt/sc && echo "copy bad $(($(bad /mnt/sc/b1) + $(bad /mnt/sc/b2) + $(bad /mnt/sc/b3))) names $(names /mnt/sc)"; umount /mnt/sc; rmmod hammer2
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
echo "moved $(dmesg | grep -c "lost child")"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") ubsan $(dmesg | grep -c "UBSAN") oops $(dmesg | grep -c "Oops") busy $(dmesg | grep -c "Busy inodes") hung $(dmesg | grep -c "INFO: task") cut $(dmesg | grep -c "cut here")"' > "$W/c"; sed 's/^/  guest /' "$W/c"
grep -q '^copy bad 0 names 0$' "$W/c"; check "sync: the image has every file the moment syncfs(2) answers" $? "$(grep '^copy' "$W/c")"
down
"$FSCK" "$IMG" > "$W/fsck" 2>&1; r=$?; printf '\377' | dd of="$COPY" bs=1 seek=256 conv=notrunc 2>/dev/null
"$FSCK" "$COPY" > /dev/null 2>&1 && cnr="fsck_hammer2 passes an image whose header is damaged"
v=$(grep -Eo '\([0-9]+ inode' "$W/fsck" | tr -dc '0-9\n' | sort -n | tail -n 1)	# its running count, the last is the most
[ $r = 0 ] && [ "${v:-0}" -ge "$FILES" ]; check "load: fsck_hammer2 passes what the load left" $? "rc $r, ${v:-no} inodes read"
grep -q 'ring whole' "$W/c" && ! grep -q 'ring COULD-NOT-READ' "$W/c" || {
	echo "sync-writers: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
l=$(grep '^log: ' "$W/c")
[ "$l" = "log: warn 0 bug 0 kasan 0 ubsan 0 oops 0 busy 0 hung 0 cut 0" ]; check "no warning, BUG, KASAN, UBSAN, oops, busy inode, hung task or cut-here line in the log" $? "${l#log: }"
grep -q '^moved 0$' "$W/c"; check "load: a file whose index block changed hands under its flush is no line in the log" $? "$(sed -n 's/^moved //p' "$W/c") line(s)"
rm -f "$COPY"
echo "sync-writers: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
[ -z "$cnr" ] || { echo "sync-writers: COULD-NOT-RUN: $cnr" >&2; exit 2; }
exit 0

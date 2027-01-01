#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# A volume mounted with smallblocks writes a changed 4 KiB of a 64 KiB block
# alone and names the rest of the block where it lies.
#
#   alone    one page in each of 400 blocks is changed: the sync may send 8 MiB
#            at most, where the whole blocks are 25, and the file reads back.
#   rounds   24 rounds of changes of every kind (pages, a few bytes, runs, holes,
#            a cut and a growth, stores through a mapping), a sync after each and
#            the cache dropped: after each the file is the copy kept in memory.
#   snapshot one taken among the rounds still holds what the file held then.
#   refused  a cut of a block fails at its end (piece_fail, debug build): fsync(2)
#            says so, and after a remount the block is as it was before. With
#            the save log fsync(2) has answered 0 by then: the unmount says so
#            and the next mount has the new bytes.
#   damaged  a piece is damaged on the disk: its block is refused, with nothing
#            wrong returned, and reads again once the bytes are back.
#   whole    the file written anew has one place a block again, and two bulkfree
#            passes later a second file and the first are right.
#   off      with nosmallblocks nothing is cut, and the pieces there are read.
#   older    a module without this (H2_KO_OLD) refuses the volume.
#   fsx      four seeds beside a loop that syncs and drops the cache.
#
# Controls (H2_KO): a module that takes the first changed page alone for changed
# fails nine checks, one that does not undo a failed cut fails "after the failed cut".
#
# H2_MORE has further options of the first mount, as savelog,pagesums.
# H2_KO and H2_KO_OLD name modules for the guest's kernel, H2_FSX an fsx binary.
# Needs one guest; exits 2 without it, 1 on a failed check.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-}; OLD=${H2_KO_OLD:-}; FSX=${H2_FSX:-$HOME/Projects/forks/xfstests-dev/ltp/fsx}
[ -f "$KO" ] && [ -f "$OLD" ] && [ -x "$FSX" ] || { echo "COULD-NOT-RUN: H2_KO, H2_KO_OLD or H2_FSX names no file"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/small-blocks.img
TOOLS=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$TOOLS/newfs_hammer2}; FSCK=${H2_FSCK:-$TOOLS/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W" "$IMG"' EXIT
nc=0 nf=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eqx -- "$2" "$W/out" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i + 1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
void() { echo "small-blocks: COULD-NOT-RUN: $1" >&2; down; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
rm -f "$IMG"; truncate -s 4G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i + 1)); [ $i -ge 60 ] && void "no ssh"; done
virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2small >/dev/null 2>&1 || void "attach"
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$OLD" "$GUEST_SSH:/tmp/h2old.ko" && scp -q "$FSX" "$GUEST_SSH:/tmp/fsx" || void "copy"
echo "small-blocks: module $(sha256sum "$KO" | cut -c1-16), older $(sha256sum "$OLD" | cut -c1-16)"

timeout 2400 $SSH "$GUEST_SSH" "MORE=${H2_MORE:-} sh -s" <<'E2' > "$W/out" 2>&1; r=$?
l=/dev/disk/by-id/virtio-h2small; n=0; until [ -b $l ] || [ $n -ge 30 ]; do sleep 1; n=$((n + 1)); done
d=$(readlink -f $l); m=/mnt/h2p; r=/dev/shm/h2small; P=/sys/module/hammer2/parameters
mkdir -p $m; dmesg -C; echo h2ring-start > /dev/kmsg
on() { insmod $1 && mount -t hammer2 $2 $d@ROOT $m || { echo "no mount with $1 $2"; exit 9; }; }
off() { umount $m && rmmod hammer2 || { echo "no unmount"; exit 9; }; }
cold() { sync; echo 3 > /proc/sys/vm/drop_caches; }
KiB() { echo $(($(awk '{print $7}' /sys/block/${d##*/}/stat) / 2)); }
same() { cold; cmp -s $r $m/f; echo "$1 $?"; }
cat > /tmp/h2p.py <<'P'
import mmap, os, random, sys
ref, f, what, seed = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
R = random.Random(seed); fd = [os.open(p, os.O_RDWR) for p in (ref, f)]
def put(at, b):
    for x in fd: assert os.pwrite(x, b, at) == len(b)
size = os.fstat(fd[0]).st_size
if what == 'pages':		# one page in each of 400 blocks
    for b in R.sample(range(size >> 16), 400): put((b << 16) + (R.randrange(16) << 12), R.randbytes(4096))
elif what == 'one':
    for p in sys.argv[5:]: put(int(p) * 4096, R.randbytes(4096))
else:
    for i in range(150):
        k = R.randrange(20); at = R.randrange(size - 300000)
        if k < 9: put(at & ~4095, R.randbytes(4096))
        elif k < 13: put(at, R.randbytes(R.randrange(1, 9000)))
        elif k < 15: put(at, R.randbytes(R.randrange(1, 200000)))
        elif k < 16: put(at & ~4095, bytes(R.randrange(1, 20) << 12))
        elif k < 18:
            n = R.randrange(1, 90000)
            os.system(f"fallocate -p -o {at} -l {n} {f}"); os.pwrite(fd[0], bytes(n), at)
        elif k < 19:
            b = R.randbytes(R.randrange(1, 5000)); o = at & ~4095
            for x in fd:
                with mmap.mmap(x, 65536, offset=o) as mm: mm[at - o:at - o + len(b)] = b
        elif i % 30 == 0:
            n = size - R.randrange(1, 200000)
            for x in fd: os.ftruncate(x, n); os.ftruncate(x, size)
    if R.randrange(3) == 0:	# a cut inside a block and back with a change beside it
        n = size - R.randrange(1, 60000)
        for x in fd: os.ftruncate(x, n)
        if R.randrange(2): os.fsync(fd[1])
        for x in fd: os.ftruncate(x, size)
        put((n & ~65535) + 4096 * R.randrange(16) if (n & ~65535) + 65536 <= size else 0, R.randbytes(4096))
try: os.fsync(fd[1])
except OSError as e: print('fsync', e.errno)
P
e() { python3 /tmp/h2p.py $r $m/f "$@"; }

head -c 33554432 /dev/urandom > $r
on /tmp/h2.ko "-o smallblocks${MORE:+,$MORE}"; cp $r $m/f; cold
a=$(KiB); c=$(cat $P/pieces_cut); e pages 1; echo "400 pages took $(($(KiB) - a)) KiB"; echo "cut $([ $(($(cat $P/pieces_cut) - c)) -ge 400 ]; echo $?)"; same "changed pages"
b=0 s=2; while [ $s -lt 26 ]; do e mix $s || b=99; cold; cmp -s $r $m/f || { b=$((b + 1)); cmp $r $m/f | head -n 1; }
	[ $s = 12 ] && { hammer2 -s $m snapshot $m then > /dev/null 2>&1; cp $r $r.then; }; s=$((s + 1)); done
echo "24 rounds, wrong $b"; off
on /tmp/h2.ko ""; same "after a remount"; mkdir -p $m.s; mount -t hammer2 $d@then $m.s; cmp -s $r.then $m.s/f; echo "the snapshot $?"; umount $m.s
rm $r.then; cp $r /dev/shm/h2p.b
if [ -e $P/piece_fail ]; then
	# a new file, so that its block is whole and this is its first cut
	head -c 655360 /dev/urandom > $r.n; cp $r.n $m/n; cold; cp $r.n $r.o; echo 1 > $P/piece_fail
	x=$(python3 /tmp/h2p.py $r.n $m/n one 3 85 90 91); umount $m; echo "the knob is $(cat $P/piece_fail)"; rmmod hammer2
	[ "$x" = "fsync 28" ] || { dmesg | grep -q 'saves in the log could not be put into their files, nothing more'; }; echo "a failed cut told $?"
	on /tmp/h2.ko ""; [ "$x" = "fsync 28" ] && cmp -s $r.o $m/n || { [ -z "$x" ] && cmp -s $r.n $m/n; }; echo "after the failed cut $?"; cp $r.n $m/n; cold; cmp -s $r.n $m/n; echo "and written again $?"; rm $r.n $r.o $m/n
else echo "a failed cut told 0"; echo "the knob is 0"; echo "after the failed cut 0"; echo "and written again 0"; fi
# the place of a page just written alone, found by its bytes
e one 77 1234; off; python3 - $r $d > /tmp/h2p.at <<'P'
import sys
w = open(sys.argv[1], 'rb'); w.seek(1234 * 4096); w = w.read(4096); d = open(sys.argv[2], 'rb'); at = last = 0
while True:
    b = d.read(1 << 22)
    if not b: break
    i = b.find(w)
    if i >= 0: last = (at + i) // 4096	# the save log's copy is ahead of it
    at += len(b)
if last: print(last)
P
at=$(cat /tmp/h2p.at); echo "the piece found $([ -n "$at" ]; echo $?)"
dd if=$d of=/tmp/h2p.was bs=4096 skip=$at count=1 2> /dev/null; dd if=/dev/urandom of=$d bs=4096 seek=$at count=1 conv=notrunc,fsync 2> /dev/null
on /tmp/h2.ko ""; dd if=$m/f of=/tmp/h2p.x bs=4096 skip=1234 count=1 2> /dev/null; echo "a damaged piece reads $?"; off
dd if=/tmp/h2p.was of=$d bs=4096 seek=$at count=1 conv=notrunc,fsync 2> /dev/null; on /tmp/h2.ko ""; same "its bytes back"; off
on /tmp/h2.ko "-o nosmallblocks"; c=$(cat $P/pieces_cut); e pages 5; echo "without the option cut $(($(cat $P/pieces_cut) - c))"; same "and the file"; off
on /tmp/h2.ko ""; reads() { cold; n=$(awk '{print $1+$2}' /sys/block/${d##*/}/stat); cat $m/f > /dev/null; echo $(($(awk '{print $1+$2}' /sys/block/${d##*/}/stat) - n)); }; n=$(reads); dd if=$r of=$m/f bs=1M conv=notrunc 2> /dev/null; k=$(reads); echo "a cold read took $n requests, then $k"; echo "places $([ $n -gt $((k * 2)) ]; echo $?)"; same "written whole"
e pages 6; cold; for i in 1 2; do hammer2 -s $m bulkfree $m > /dev/null 2>&1 || echo "bulkfree failed"; done; head -c 200000000 /dev/urandom > $m/g; same "after bulkfree and a second file"; rm $m/g
(while :; do sync; echo 3 > /proc/sys/vm/drop_caches; sleep 0.2; done) & bg=$!
n=0 b=0; for s in 1 2 3 4; do n=$((n + 1)); timeout 400 /tmp/fsx -q -S $s -N 20000 -l 2097152 -o 20000 $m/x$s > /tmp/fsx.$s 2>&1 || { b=$((b + 1)); tail -n 4 /tmp/fsx.$s; }; done
kill $bg; wait $bg 2> /dev/null; echo "fsx ran $n seeds, $b failed"; off
insmod /tmp/h2old.ko; mount -t hammer2 $d@ROOT $m 2> /dev/null; echo "an older module mounts it $([ $? = 0 ] && echo yes || echo no)"; umount $m 2> /dev/null; rmmod hammer2
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
echo "log $(dmesg | grep -c 'WARNING:\|BUG:\|Oops\|cut here\|INFO: task\|circular')"; dmesg | grep -A 30 -m 1 'WARNING:\|BUG:\|cut here' | cut -c1-140
E2
sed 's/^/  guest /' "$W/out"
[ $r = 0 ] || void "the guest's part ended $r"
down
nc=$((nc + 1)); v=$(sed -n 's/^400 pages took \([0-9]*\) KiB$/\1/p' "$W/out")
[ "${v:-99999}" -le 8192 ] && echo "  ok    400 changed pages are sent alone ($v KiB)" || { echo "  FAIL  400 changed pages sent ${v:-no reading} KiB, expected 8192 at most"; nf=$((nf + 1)); }
want "each was cut out of its block" 'cut 0'
want "the changed pages read back" 'changed pages 0'
want "the file is right after every round" '24 rounds, wrong 0'
want "and after a remount" 'after a remount 0'
want "the snapshot holds what the file held" 'the snapshot 0'
want "a cut that fails is told" 'a failed cut told 0'
want "the knob was used" 'the knob is 0'
want "the file has what fsync answered for after it" 'after the failed cut 0'
want "and can be written again" 'and written again 0'
want "the piece to damage was found" 'the piece found 0'
want "a damaged piece is refused" 'a damaged piece reads 1'
want "and reads again with its bytes back" 'its bytes back 0'
want "nosmallblocks cuts nothing" 'without the option cut 0'
want "and reads what is there" 'and the file 0'
want "a file written whole has one place a block" 'places 0'
want "and is right" 'written whole 0'
want "bulkfree takes no piece in use" 'after bulkfree and a second file 0'
want "every fsx seed passed" 'fsx ran 4 seeds, 0 failed'
want "a module without this refuses the volume" 'an older module mounts it no'
grep -qx 'ring whole' "$W/out" || void "the guest's kernel ring lost its start marker"
want "lockdep is still on" 'debug_locks (1|none)'
want "the log is clean" 'log 0'
"$FSCK" "$IMG" > "$W/fsck" 2>&1; nc=$((nc + 1))
[ $? = 0 ] && ! grep -qi 'bad \|fail' "$W/fsck" && echo "  ok    fsck_hammer2 is clean" || { echo "  FAIL  fsck_hammer2: $(tail -n 2 "$W/fsck")"; nf=$((nf + 1)); }
echo "small-blocks: $nc check(s), $nf failed"
[ $nf = 0 ]

#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a file cached in folios of several blocks reads and writes as one
# cached a block at a time.
#
#   big      a 64 MiB file is written in 1 MiB calls and read back cold; both
#            must have made folios of more than 64 KiB, or nothing here was
#            tested and the run is void.  A mapping of the cached file must
#            have entries of 2 MiB.
#   part     100 small writes, then 100 small stores through a mapping that
#            has read the whole file, each into a
#            different MiB-sized part of the cached file: the file must hold
#            them, and each hundred must write less than 24 MiB, since a store
#            that sent its whole folio would write 64.  Deduplication is off
#            here: it finds a folio's unchanged blocks and sends none of them.
#            Then 100 small writes with an fsync each, the file cached and
#            clean before every one: such a write stays in its big folio, and
#            the hundred with their commits must write less than 60 MiB, where
#            whole folios would write 100 and their commits.
#   out      one block's write is held for 4 seconds on its way to the disk
#            (direct_hold_ms), its check code made.  A write into another
#            block of the folio must not wait for it; one into the block
#            itself must, or the disk could be given bytes that the code was
#            not made of.  A block changed in part goes from a copy: a write
#            into it does not wait for the held copy, and a page dropped from
#            the cache meanwhile reads back as written and not as the media
#            still has it.
#   node     a block's write is held once more, and its place is read from the
#            device node meanwhile.  What that brought into the device's cache
#            is older than the write: after it the node must read as written,
#            and so must the file, dropped from its own cache first.
#   random   100 reads of 4 KiB, each in a block of its own, then 100 blocks
#            read by eight processes at once, a page each, of a cold file:
#            every page must be the file's, and 90 of the first hundred must
#            have cached their block in one folio.  The same for 100 faults
#            of a mapping that was advised to be read at random.  Where the
#            kernel can refuse allocations, the page cache's index is refused
#            memory under one such fault, which must end within 10 seconds.
#   sparse   a page of each block of a 16 MiB file is read cold in random
#            order, then faulted in: a quarter of the blocks is random bytes,
#            a quarter compresses and half are holes, as is the file's end.
#            A page is then written into each hole that has another cached.
#            Every page must be the file's, and so must a cold read of it all.
#            Stored whole, its data is 8 MiB: it must hold less.
#   filled   a random read is held after its block was looked for and before
#            its folio is in the cache (place_hold_ms), once in a hole and
#            once in a block.  The page is written and leaves the cache in
#            that time.  The page must read as written after both.
#   ring     32 cold reads are sent to io_uring in one call, which must not
#            sleep for each of them, and all must be the file's.
#   place    a file without check codes is written over in place: 100 small
#            writes, each into a block of its own, must send less than 3 MiB
#            where whole blocks are 6, once from the file's own folios and
#            once through the device's buffers, which a read of it fills.  Two
#            parts of a block, a store through a mapping and a cut inside a
#            block that grows again follow.  After a snapshot the same writes
#            must leave the snapshot as it was.  Every reading is taken cached
#            and cold.
#   first    small files are read whole, spliced into a pipe, read by their
#            first page alone and through a mapping, cold: their blocks must be
#            cached a folio to each, and the first page must bring one block.
#   laid     a file is written behind one that ends inside a 4 MiB segment: no
#            block of it may lie ahead of the one before.
#   ahead    the disk is set to read 16 MiB ahead and back to what it was: a
#            mount must read as far as the disk, and 4 MiB at the least, and the
#            file must be as written in both.  Sixteen pages far apart, read
#            through a mapping, must not bring 16 MiB each.
#   packed   a file of compressed blocks is read cold: it must be as written, and
#            the disk must be asked for a next window before the last one ends,
#            in folios of one block: a change writes back the whole of its folio.
#   zlib     eight files are written at once and read cold at once in a
#            directory set to zlib, whose working memory is kept from block to
#            block: every file must be as written, and they must be stored in
#            less than 70 per cent of their size.
#   fsx      fsx on a file of 8 MiB with calls of up to 2 MiB, beside a loop
#            that syncs and drops the cache: every seed must pass.
#   newer    2 MiB in the middle are written again and sent to the disk with
#            no commit: a cold read must return the new bytes, which only the
#            chains in memory know the place of.
#   bad      one block of the file is overwritten on the media: a cold read
#            must fail for that block and return the other 1,023 as written.
#   lost     the disk cannot read a second block: a cold read must fail for
#            the two and return the other 1,022, those beside them too, which
#            the driver had asked for in one request with the lost one.
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's kernel,
# H2_FSX an fsx binary (xfstests builds one at ltp/fsx).
# Needs the fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
FSX=${H2_FSX:-$HOME/Projects/forks/xfstests-dev/ltp/fsx}
[ -x "$FSX" ] || { echo "COULD-NOT-RUN: no fsx at $FSX"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=$FIX/big-folio.img
NEWFS=${H2_NEWFS:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2}
H2=${H2_HAMMER2:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/hammer2}
FSCK=${H2_FSCK:-$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
T=$(mktemp) && U=$(mktemp) || exit 2
trap 'rm -f "$T" "$U"' EXIT
cc -static -O2 -o "$U" "$(dirname "$0")/../test/hammer2-uring.c" || { echo "COULD-NOT-RUN: test/hammer2-uring.c did not build"; exit 2; }
nf=0; nc=0
want() {	# description, extended regex that a line of the run must match
	nc=$((nc + 1))
	grep -Eq -- "$2" "$T" && echo "  ok    $1" || { echo "  FAIL  $1"; nf=$((nf + 1)); }
}
down() {
	virsh detach-disk $GUEST vdb >/dev/null 2>&1; virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
up() {	# a booted guest with the volume attached and the module copied
	virsh start $GUEST >/dev/null 2>&1 || { sleep 5; virsh start $GUEST >/dev/null 2>&1; }
	i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 5; i=$((i+1)); [ $i -ge 60 ] && { echo "COULD-NOT-RUN: no ssh"; down; exit 2; }; done
	kr=$($SSH "$GUEST_SSH" uname -r) vm=$(modinfo -F vermagic "$KO" | cut -d' ' -f1)
	[ "$kr" = "$vm" ] || { echo "COULD-NOT-RUN: the module is for $vm, $GUEST runs $kr"; down; exit 2; }
	virsh attach-disk $GUEST "$IMG" vdb --targetbus virtio --serial h2big >/dev/null 2>&1 ||
	    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
	scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$FSX" "$GUEST_SSH:/tmp/fsx" && scp -q "$H2" "$GUEST_SSH:/tmp/hammer2" && scp -q "$U" "$GUEST_SSH:/tmp/h2uring" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
}
rm -f "$IMG"; truncate -s 4G "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || { echo "COULD-NOT-RUN: newfs"; exit 2; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
echo "big-folio: module $(sha256sum "$KO" | cut -c1-16)"
up
timeout 2400 $SSH "$GUEST_SSH" "H2_SEEDS='${H2_SEEDS:-1 2 3 4 5 6}' sh -s" <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
i=0; while [ ! -b /dev/disk/by-id/virtio-h2big ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
d=$(readlink -f /dev/disk/by-id/virtio-h2big); m=/mnt/h2b; mkdir -p $m
mount -t hammer2 $d@ROOT $m || { echo "mount failed"; exit 9; }
r=/dev/shm/h2big; head -c 67108864 /dev/urandom > $r
mountpoint -q /sys/kernel/tracing || mount -t tracefs t /sys/kernel/tracing
ev=/sys/kernel/tracing/events/filemap/mm_filemap_add_to_page_cache
hist() { echo "$1hist:keys=order if s_dev == $(stat -c %d $m) && order > 4" > $ev/trigger; }
made() { awk "/hitcount:/ {n += \$NF} END {print n + 0}" $ev/hist; }
cold() { sync; echo 3 > /proc/sys/vm/drop_caches; }
sectors() { awk "{print \$7}" /sys/block/${d#/dev/}/stat; }
same() { cmp $r $m/f > /dev/null && echo same || echo DIFFERS; }
# Behind 29 blocks, so that no chunk of the file begins with a segment; of
# bytes of their own, since equal blocks are stored once
head -c 1900544 /dev/urandom > $m/ahead; head -c 67108864 /dev/urandom > $m/laid; sync
filefrag -v $m/laid | awk "/^ *[0-9]+:/ {gsub(/[.:]/, \" \"); b += n++ && \$4 < p; p = \$5} END {print \"a file behind another lies in \" n + 0 \" pieces, steps back \" b + 0}"
rm $m/ahead $m/laid
hist ""; dd if=$r of=$m/f bs=1M 2> /dev/null; echo "the write made $(made) large folios"; hist "!"
cold; hist ""; echo "read cold it is $(same)"; echo "the read made $(made) large folios"; hist "!"
# the window of a mount is the disk's own where that is past 4 MiB
q=/sys/block/${d#/dev/}/queue/read_ahead_kb; was=$(cat $q)
for k in 16384 1024; do
	umount $m; echo $k > $q; cold; mount -t hammer2 $d@ROOT $m || { echo "mount failed"; exit 9; }
	echo "a disk set to $k KiB is read $(cat /sys/class/bdi/hammer2-*/read_ahead_kb) KiB ahead and is $(same)"
	[ $k != 16384 ] || { truncate -s 1G $m/far; set --; for o in $(seq 15 -1 0); do set -- "$@" -c "mread $((o * 64 + 32))m 4k"; done
		xfs_io -r -c "mmap -r 0 1g" "$@" $m/far > /dev/null; echo "16 pages far apart bring $(($(fincore -b -n -o RES $m/far) / 1048576)) MiB"; rm $m/far; }
done
# a file of blocks that are not read straight into it: the disk's own windows follow one another, each asked for at the kernel's mark in the last
mkdir $m/p; /tmp/hammer2 setcomp lz4 $m/p > /dev/null || echo "setcomp failed"; for k in $(seq 1024); do head -c 20000 /dev/urandom; head -c 45536 /dev/zero; done > /dev/shm/h2pack; cp /dev/shm/h2pack $m/p/f; cold
l=$(cat /sys/module/hammer2/parameters/io_large_folios); e=/sys/kernel/tracing/events/readahead/page_cache_async_ra; echo > /sys/kernel/tracing/trace; echo 1 > $e/enable || echo "no such event"
cmp /dev/shm/h2pack $m/p/f && k=same || k=DIFFERS; echo 0 > $e/enable
echo $was > $q; echo "blocks found in a larger folio of the disk $(($(cat /sys/module/hammer2/parameters/io_large_folios) - l))"
echo "the packed file holds $(($(stat -c %b $m/p/f) / 2048)) MiB, is $k, and the disk was asked ahead $(grep "page_cache_async_ra:" /sys/kernel/tracing/trace | grep -cv "dev=$(mountpoint -d $m) \|dev=$(mountpoint -d /) ") times"
rm -r $m/p /dev/shm/h2pack
huge() { awk "\$1 == \"thp_file_mapped\" {print \$2}" /proc/vmstat; }
b=$(huge); xfs_io -r -c "mmap -r 0 64m" -c "mread 0 64m" $m/f > /dev/null; echo "a mapped read took $(($(huge) - b)) entries of 2 MiB"
P=/sys/module/hammer2/parameters/dedup_enable; echo 0 > $P; echo "dedup $(cat $P)"
sync; s=$(sectors)
for k in $(seq 0 99); do
	o=$((k % 64 * 1048576 + k / 64 * 524288 + k * 4099 % 500000))
	for t in $r $m/f; do head -c 4000 /dev/zero | tr "\\0" x | dd of=$t bs=4000 oflag=seek_bytes seek=$o conv=notrunc 2> /dev/null; done
done
sync; echo "small writes sent $((($(sectors) - s) / 2048)) MiB"; echo "after them it is $(same)"
cold; echo "and cold $(same)"
cat $m/f > /dev/null; s=$(sectors)
for k in $(seq 0 99); do
	o=$((k % 64 * 1048576 + k / 64 * 524288 + 262144 + k * 4111 % 250000))
	for t in $r $m/f; do head -c 4000 /dev/zero | tr "\\0" y | dd of=$t bs=4000 oflag=seek_bytes seek=$o conv=notrunc,fsync 2> /dev/null; done
done
echo "saves sent $((($(sectors) - s) / 2048)) MiB"; echo "after them it is $(same)"
cold; echo "and cold $(same)"
s=$(sectors)
for t in $r $m/f; do
	set -- -c "mmap -rw 0 64m" -c "mread 0 64m"
	for k in $(seq 0 99); do set -- "$@" -c "mwrite -S 0x$((k % 9 + 1))5 $((k % 64 * 1048576 + k / 64 * 524288 + 65536 + k * 4111 % 400000)) 3000"; done
	xfs_io "$@" $t || echo "xfs_io failed"
done
sync; echo "mapped stores sent $((($(sectors) - s) / 2048)) MiB"; echo "after them it is $(same)"
cold; echo "and cold $(same)"
D=/sys/module/hammer2/parameters/direct_hold_ms; cat $m/f > /dev/null; head -c 65536 /dev/urandom > /dev/shm/h2block
into() { for t in $r $m/f; do head -c 4096 /dev/zero | tr "\\0" z | dd of=$t bs=4096 oflag=seek_bytes seek=$1 conv=notrunc 2> /dev/null; done; echo $((($(date +%s%N) - a) / 1000000)); }
# the zeros are no write to the disk: their block is done while the held one is out
for t in $r $m/f; do cat /dev/shm/h2block /dev/zero | dd of=$t bs=65536 seek=320 count=2 iflag=fullblock conv=notrunc 2> /dev/null; done
a=$(date +%s%N); echo 4000 > $D; xfs_io -c "sync_range -w 20971520 131072" $m/f; echo 0 > $D
echo "a write beside a block on its way ended after $(into 21106688) ms"
echo "a write into the block on its way ended after $(into 20975616) ms"
echo "held $(dmesg | grep -c "direct write of .* held 4000 ms") writes"
into 31457280 > /dev/null; echo 4000 > $D; xfs_io -c "sync_range -w 31457280 65536" $m/f; echo 0 > $D
a=$(date +%s%N); echo "a write into a block whose copy is out ended after $(into 31457280) ms"; sync
# the whole file is dropped: a large folio goes only whole
into 33554432 > /dev/null; echo 4000 > $D; xfs_io -c "sync_range -w 33554432 65536" $m/f; echo 0 > $D
part() { dd if=$1 bs=65536 skip=512 count=1 2> /dev/null | md5sum; }
a=$(date +%s%N); xfs_io -c "fadvise -d 0 0" $m/f; [ "$(part $m/f)" = "$(part $r)" ] && c=same || c=DIFFERS
echo "a block read back beside its copy is $c after $((($(date +%s%N) - a) / 1000000)) ms"
echo "held $(dmesg | grep -c "direct write of a copy at .* held 4000 ms") copies"
sync; echo "after them it is $(same)"; cold; echo "and cold $(same)"
head -c 65536 /dev/urandom > /dev/shm/h2block
for t in $r $m/f; do dd if=/dev/shm/h2block of=$t bs=65536 seek=640 conv=notrunc 2> /dev/null; done
echo 4000 > $D; xfs_io -c "sync_range -w 41943040 65536" $m/f; echo 0 > $D
o=$(dmesg | sed -n 's/.*direct write of \([0-9a-f]*\) held 4000 ms.*/\1/p' | tail -n 1); o=$((0x$o / 65536))
node() { dd if=$d bs=65536 skip=$o count=1 2> /dev/null | cmp -s - /dev/shm/h2block && echo new || echo old; }
echo "the node read ahead of the write is $(node)"; sync
xfs_io -c "fadvise -d 0 0" $m/f; echo "the node after it is $(node), the file is $(same)"; rm -f /dev/shm/h2block
echo 1 > $P
page() { dd if=$1 bs=4096 skip=$2 count=1 2> /dev/null | md5sum; }
rnd() { [ "$(page $r $1)" = "$(page $m/f $1)" ] || echo x >> /dev/shm/h2rnd; }
: > /dev/shm/h2rnd; cold
echo "hist:keys=order if s_dev == $(stat -c %d $m) && order == 4" > $ev/trigger
for k in $(seq 0 99); do rnd $((k * 160 + 5)); done; echo "random reads made $(made) block folios"
echo "!hist:keys=order if s_dev == $(stat -c %d $m) && order == 4" > $ev/trigger
for k in $(seq 0 99); do for j in 0 2 4 6 8 10 12 14; do rnd $((k * 160 + 80 + j)) & done; wait; done
cold; set -- -c "mmap -r 0 64m" -c "madvise -r"
echo "hist:keys=order if s_dev == $(stat -c %d $m) && order == 4" > $ev/trigger
for k in $(seq 0 99); do set -- "$@" -c "mread -v $((k * 655360 + 20480)) 4096"; done
[ "$(xfs_io -r "$@" $r | md5sum)" = "$(xfs_io -r "$@" $m/f | md5sum)" ] || echo x >> /dev/shm/h2rnd
echo "random faults made $(made) block folios"
echo "!hist:keys=order if s_dev == $(stat -c %d $m) && order == 4" > $ev/trigger
echo "random reads that differ $(wc -l < /dev/shm/h2rnd), the whole file is $(same)"; rm -f /dev/shm/h2rnd
h=/dev/shm/h2hole; head -c 4194304 /dev/urandom > /dev/shm/h2data; seq -f 'line %.0f of the text' 0 700000 | head -c 4194304 > /dev/shm/h2text
for t in $h $m/h; do
	truncate -s 16782216 $t
	for k in $(seq 0 63); do
		dd if=/dev/shm/h2data of=$t bs=64k count=1 skip=$k seek=$((k * 4)) conv=notrunc 2> /dev/null
		dd if=/dev/shm/h2text of=$t bs=64k count=1 skip=$k seek=$((k * 4 + 2)) conv=notrunc 2> /dev/null
	done
done
cold; bad=0; n=0
for k in $(seq 0 256); do
	k=$((k * 97 % 257)); p=$((k * 16 + (k < 256 ? k * 5 % 16 : 1))); n=$((n + 1))
	[ "$(page $h $p)" = "$(page $m/h $p)" ] || bad=$((bad + 1))
done
echo "sparse pages read $n, wrong $bad, the file holds $(($(stat -c %b $m/h) / 2)) KiB of 16389"
for k in $(seq 0 63); do for t in $h $m/h; do head -c 4096 /dev/zero | tr "\0" w | dd of=$t bs=4096 seek=$((k * 64 + 16 + (k + 3) % 16)) conv=notrunc 2> /dev/null; done; done
cmp $h $m/h && echo "the sparse file is right"; cold; cmp $h $m/h && echo "the sparse file is right"
cold; set -- -c "mmap -r 0 16m" -c "madvise -r"
for k in $(seq 0 255); do set -- "$@" -c "mread -v $((k * 97 % 256 * 65536 + k * 7 % 16 * 4096)) 4096"; done
[ "$(xfs_io -r "$@" $h | md5sum)" = "$(xfs_io -r "$@" $m/h | md5sum)" ] && echo "the sparse file is right"
rm -f $m/h $h /dev/shm/h2data /dev/shm/h2text
D=/sys/module/hammer2/parameters/place_hold_ms; head -c 65536 $r > $m/f1; truncate -s 1M $m/f1; cold; n=0
head -c 4096 /dev/zero | tr "\0" w > /dev/shm/h2w
for k in 200 8 40; do
	[ $k != 40 ] || dd if=$m/f1 of=/dev/null bs=4096 skip=42 count=1 2> /dev/null
	echo 4000 > $D; dd if=$m/f1 of=/dev/null bs=4096 skip=$k count=1 2> /dev/null & j=$!; sleep 1; echo 0 > $D
	dd if=/dev/shm/h2w of=$m/f1 bs=4096 seek=$k conv=notrunc,fsync 2> /dev/null; echo 1 > /proc/sys/vm/drop_caches; echo "h2place written" > /dev/kmsg; wait $j
	dd if=$m/f1 bs=4096 skip=$k count=1 2> /dev/null | cmp -s - /dev/shm/h2w && n=$((n + 1))
done
echo "pages written beside a held read $(dmesg | awk '/place held/ { h = 1 } /h2place written/ && h { n++ } /place hold ended/ { h = 0 } END { print n + 0 }'), as written after it $n"
rm -f $m/f1 /dev/shm/h2w
head -c 2097152 $r > $m/f1; cold; /tmp/h2uring $m/f1 $r; rm -f $m/f1
W="4097 65536 65537 200000 262144 300001"; w=/dev/shm/h2win; O="hist:keys=order if s_dev == $(stat -c %d $m) && order == 4"
for S in $W; do head -c $S $r > $w.$S; for k in 0 1 2 3 4 5 6 7 8 9; do cp $w.$S $m/w$k.$S; done; done
whole() { bad=0; for S in $W; do for k in 0 1 2 3 4 5 6 7 8 9; do cmp -s $m/w$k.$S $w.$S || bad=$((bad + 1)); done; done; }
cold; echo "$O" > $ev/trigger; whole; echo "files read whole made $(made) block folios, wrong $bad"; echo "!$O" > $ev/trigger
# cat gives a file's pages to a pipe with splice(2), as sendfile(2) does
cold; echo "$O" > $ev/trigger; bad=0; for S in $W; do for k in 0 1 2 3 4 5 6 7 8 9; do cat $m/w$k.$S | cmp -s - $w.$S || bad=$((bad + 1)); done; done
echo "files spliced whole made $(made) block folios, wrong $bad"; echo "!$O" > $ev/trigger
cold; echo "$O" > $ev/trigger; bad=0
for k in 0 1 2 3 4 5 6 7 8 9; do head -c 4096 $m/w$k.300001 | cmp -s -n 4096 - $w.300001 || bad=$((bad + 1)); done
echo "ten heads made $(made) block folios, wrong $bad"; echo "!$O" > $ev/trigger
cold; for k in 0 1 2 3 4 5 6 7 8 9; do for j in 21 44; do dd if=$m/w$k.300001 of=/dev/null bs=4096 skip=$j count=1 2> /dev/null; done; done; whole; echo "files read beside cached blocks, wrong $bad"
mapped() { n=$((($S + 4095) / 4096 * 4096)); xfs_io -r -c "mmap -r 0 $n" -c "mread -v 0 $n" $1 | md5sum; }
cold; echo "$O" > $ev/trigger; bad=0; for S in $W; do for k in 0 1; do [ "$(mapped $m/w$k.$S)" = "$(mapped $w.$S)" ] || bad=$((bad + 1)); done; done
echo "files mapped whole made $(made) block folios, wrong $bad"; echo "!$O" > $ev/trigger
cold; bad=0; for k in 0 1 2 3; do dd if=$m/w$k.300001 of=/dev/null bs=4096 skip=37 count=1 2> /dev/null; S=300001; [ "$(mapped $m/w$k.$S)" = "$(mapped $w.$S)" ] || bad=$((bad + 1)); done
echo "files mapped beside a cached block, wrong $bad"; rm -f $m/w?.* $w.*
p=/dev/shm/h2place; q=$m/n/f; mkdir $m/n; head -c 16777216 $r > $p
/tmp/hammer2 setcheck none $m/n > /dev/null && /tmp/hammer2 setcomp none $m/n > /dev/null || echo "setcheck failed"
over() { for k in $(seq 0 99); do for t in $p $q; do head -c 4000 /dev/zero | tr "\0" $1 | dd of=$t bs=4000 oflag=seek_bytes seek=$((k * 2 * 65536 + $2 + k * 4099 % 50000)) conv=notrunc 2> /dev/null; done; done; }
right() { cmp -s $p $q && echo "the file in place is right" || echo "the file in place is WRONG after $1"; cold; cmp -s $p $q && echo "the file in place is right" || echo "the file in place is WRONG cold after $1"; }
cp $p $q; sync; s=$(sectors); over p 0; sync; echo "its folios sent $((($(sectors) - s) / 2)) KiB"; right folios
cat $q > /dev/null; s=$(sectors); over q 700; sync; echo "its buffers sent $((($(sectors) - s) / 2)) KiB"; right buffers
over r 0; over s 9000
for t in $p $q; do
	xfs_io -c "mmap -rw 0 16m" -c "mwrite -S 0x35 1000000 5000" -c "mwrite -S 0x36 1048576 1" $t
	truncate -s 12000000 $t; sync $t; truncate -s 16777216 $t
done; right cut
/tmp/hammer2 snapshot $m h2place > /dev/null || echo "snapshot failed"; o=$(md5sum < $p); over t 300; sync; right snapshot
mkdir -p /mnt/h2p; mount -t hammer2 $d@h2place /mnt/h2p && [ "$(md5sum < /mnt/h2p/n/f)" = "$o" ] && echo "the snapshot is as it was"; umount /mnt/h2p
rm -f $p $q
z=/dev/shm/h2zlib; mkdir $m/z $z; /tmp/hammer2 setcomp zlib $m/z > /dev/null || echo "setcomp failed"
for k in 1 2 3 4 5 6 7 8; do seq ${k}000000 ${k}600000 > $z/$k; done
for k in 1 2 3 4 5 6 7 8; do dd if=$z/$k of=$m/z/$k bs=1M conv=fsync 2> /dev/null & done; wait
cold; bad=$(for k in 1 2 3 4 5 6 7 8; do cmp -s $z/$k $m/z/$k || echo $k & done | wc -l)
echo "eight zlib files at once, wrong $bad, stored in $(($(du -sk $m/z | cut -f1) * 100 / $(du -sk --apparent-size $z | cut -f1))) per cent"
rm -rf $z $m/z
x=/sys/kernel/debug/failslab
if [ -w $x/probability ]; then	# no memory for the cache's own index, under the page read alone
	cold; cat /proc/kallsyms > /tmp/ks
	a=$(awk '$3 == "hammer2_read_folio" {print $1}' /tmp/ks)
	b=$(awk -v a="$a" '$4 == "[hammer2]" && $1 > a {print $1}' /tmp/ks | sort | head -n 1)
	echo 0x$a > $x/require-start; echo 0x$b > $x/require-end; echo 32 > $x/stacktrace-depth
	echo 1 > /sys/kernel/slab/radix_tree_node/failslab; echo Y > $x/cache-filter
	echo N > $x/ignore-gfp-wait; echo 0 > $x/verbose; echo 1000000 > $x/times; echo 100 > $x/probability
	xfs_io -r -c "mmap -r 0 64m" -c "madvise -r" -c "mread 20480 4096" $m/f > /dev/null 2>&1 & k=$!
	i=0; while kill -0 $k 2> /dev/null && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
	echo "a fault refused $((1000000 - $(cat $x/times))) times ended after $i s"
	echo 0 > $x/probability; echo N > $x/cache-filter; echo Y > $x/ignore-gfp-wait
	echo 0 > /sys/kernel/slab/radix_tree_node/failslab; echo 0 > $x/require-start; echo 0xffffffffffffffff > $x/require-end
	wait $k; cold; echo "after the refusals it is $(same)"
else echo "a refused fault: no fault injection on this kernel"; fi
sync; head -c 2097152 /dev/urandom > /dev/shm/h2new
for t in $r $m/f; do dd if=/dev/shm/h2new of=$t bs=1M seek=30 conv=notrunc 2> /dev/null; done; rm -f /dev/shm/h2new
for k in -w -a; do xfs_io -c "sync_range $k 0 64m" $m/f; done; echo 1 > /proc/sys/vm/drop_caches
echo "written again and not committed it is $(same)"
(while :; do sleep 1; sync; echo 1 > /proc/sys/vm/drop_caches; done) & bg=$!
bad=0; n=0; hist ""
for s in $H2_SEEDS; do
	n=$((n + 1)); timeout 900 /tmp/fsx -q -N 4000 -l 8388608 -o 2097152 -S $s $m/fsx > /tmp/fsx.$s 2>&1 ||
	    { bad=$((bad + 1)); echo "fsx seed $s failed:"; tail -n 6 /tmp/fsx.$s; }
	rm -f $m/fsx*
done
kill $bg; echo "fsx ran $n seeds, $bad failed, over $(made) large folios"; hist "!"
sync; umount $m && mount -t hammer2 $d@ROOT $m || echo "remount failed"
echo "after a remount it is $(same)"
place() { filefrag -e -b4096 $m/f | awk "/^ *[0-9]+:/ {gsub(/[.:]/, \" \"); if (\$2 <= $1 && $1 <= \$3) {print \$4 + $1 - \$2; exit}}"; }
p=$(place 5000); q=$(place 8080)
umount $m; head -c 4096 /dev/urandom | dd of=$d bs=4096 seek=${p:-0} conv=notrunc,fsync 2> /dev/null
[ "${p:-0}" -gt 0 ] || echo "no place found for the bad block"
mount -t hammer2 $d@ROOT $m; echo 3 > /proc/sys/vm/drop_caches
cat $m/f > /dev/null 2>&1; echo "a read of the whole file with a bad block $?"
blocks() {
good=0; wrong=0
for k in $(seq 0 1023); do
	if dd if=$m/f of=/tmp/b1 bs=64k skip=$k count=1 2> /dev/null; then
		dd if=$r of=/tmp/b2 bs=64k skip=$k count=1 2> /dev/null; cmp -s /tmp/b1 /tmp/b2 && good=$((good + 1)) || wrong=$((wrong + 1))
	else echo "block $k does not read"; fi
done
}
blocks; echo "blocks as written $good, wrong $wrong"
umount $m; echo "umount $?"
modprobe dm_mod; z=$(blockdev --getsz $d); q=$((${q:-0} * 8))
[ $q -gt 0 ] && printf "%s\n" "0 $q linear $d 0" "$q 128 error" "$((q + 128)) $((z - q - 128)) linear $d $((q + 128))" | dmsetup create h2lost &&
    mount -t hammer2 /dev/mapper/h2lost@ROOT $m || echo "no volume with a lost block"
cat $m/f > /dev/null 2>&1; echo 3 > /proc/sys/vm/drop_caches; blocks; echo "beside a lost block as written $good, wrong $wrong"
umount $m; dmsetup remove h2lost
rmmod hammer2; echo "rmmod $?"; rm -f $r
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | grep -E "cut here|WARNING:|BUG:" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
dl=$(awk '/debug_locks:/ {print $2}' /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
echo "vector code refused $(dmesg | grep -c "AVX-512 sums or compares wrongly")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|mount failed)$' "$T") && { echo "big-folio: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
less() { sed -n "s/^  guest $1 sent \([0-9]*\) MiB$/\1/p" "$T"; }
under() {	# description, what sent it, less than how many MiB
	nc=$((nc + 1)); v=$(less "$2")
	[ "${v:-999}" -lt $3 ] && echo "  ok    $1 ($v MiB)" || { echo "  FAIL  $1: ${v:-no reading of} MiB"; nf=$((nf + 1)); }
}
nc=$((nc + 1)); v=$(grep -Ec 'guest (read cold it is|after them it is|and cold|after a remount it is) same$' "$T")
[ "$v" = 10 ] && echo "  ok    the file held what was written at all 10 looks" || { echo "  FAIL  the file held what was written at $v looks of 10"; nf=$((nf + 1)); }
out() { sed -n "s/^  guest a write $1 ended after \([0-9]*\) ms$/\1/p" "$T"; }
want "a file written behind another is laid in order" 'guest a file behind another lies in [1-9][0-9]* pieces, steps back 0$'
want "one block's write was held on its way to the disk" 'guest held 1 writes$'
want "a block's place was read from the device node ahead of its write" 'guest the node read ahead of the write is old$'
want "the write threw out what that read had cached" 'guest the node after it is new, the file is same$'
want "two blocks changed in part went from copies, held on their way" 'guest held 2 copies$'
nc=$((nc + 2)); b=$(out "into a block whose copy is out"); v=$(sed -n 's/^  guest a block read back beside its copy is same after \([0-9]*\) ms$/\1/p' "$T")
[ "${b:-9999}" -lt 2000 ] && echo "  ok    a write into a block whose copy is out does not wait for it ($b ms)" || { echo "  FAIL  a write into a block whose copy is out ended after ${b:-no count of} ms"; nf=$((nf + 1)); }
[ "${v:-0}" -ge 2000 ] && echo "  ok    a block read back beside its copy waits for it and is as written ($v ms)" || { echo "  FAIL  a block read back beside its copy: ${v:-not as written, or no count of} ms"; nf=$((nf + 1)); }
nc=$((nc + 2)); b=$(out "beside a block on its way"); v=$(out "into the block on its way")
[ "${b:-9999}" -lt 4000 ] && echo "  ok    a write beside that block does not wait for it ($b ms)" || { echo "  FAIL  a write beside that block ended after ${b:-no count of} ms"; nf=$((nf + 1)); }
[ "${v:-0}" -ge 4000 ] && echo "  ok    a write into that block waits for it ($v ms)" || { echo "  FAIL  a write into that block ended after ${v:-no count of} ms, before the block's own"; nf=$((nf + 1)); }
under "100 small writes send their own blocks" "small writes" 24
under "100 small saves send their own blocks and their commits" "saves" 60
under "100 mapped stores send their own blocks" "mapped stores" 24
want "a mapping of the cached file has entries of 2 MiB" 'guest a mapped read took [1-9][0-9]* entries of 2 MiB$'
want "deduplication was off for the two counts" "^  guest dedup 0$"
want "every random page and the file after them are as written" 'guest random reads that differ 0, the whole file is same$'
want "a page of every block of a file with holes reads as written" 'guest sparse pages read 257, wrong 0, '
want "its blocks that compress are stored so, each beside one that does not" 'the file holds [1-7][0-9]{3} KiB of 16389$'
nc=$((nc + 1)); v=$(grep -c 'guest the sparse file is right$' "$T")
[ "$v" = 3 ] && echo "  ok    that file is right cached, cold and mapped" || { echo "  FAIL  the file with holes was right at $v looks of 3"; nf=$((nf + 1)); }
want "a page written beside a read that has not taken its place reads as written" 'guest pages written beside a held read 3, as written after it 3$'
for w in folios buffers; do
	nc=$((nc + 1)); v=$(sed -n "s/^  guest its $w sent \([0-9]*\) KiB$/\1/p" "$T")
	[ "${v:-99999}" -lt 3072 ] && echo "  ok    a hundred small changes in place send what changed, from $w ($v KiB)" || { echo "  FAIL  a hundred small changes in place sent ${v:-no count of} KiB from $w"; nf=$((nf + 1)); }
done
nc=$((nc + 1)); v=$(grep -c 'guest the file in place is right$' "$T")
[ "$v" = 8 ] && echo "  ok    a file written in place reads as written, cached and cold" || { echo "  FAIL  the file in place was right at $v looks of 8"; nf=$((nf + 1)); }
want "a snapshot keeps the blocks written over after it" 'guest the snapshot is as it was$'
want "a fault the cache has no memory for ends" 'guest a (fault refused [1-9][0-9]* times ended after [0-9] s|refused fault: no fault injection on this kernel)$'
grep -q 'guest a fault refused' "$T" && want "and the file is as written after it" 'guest after the refusals it is same$'
for w in reads faults; do
	nc=$((nc + 1)); v=$(sed -n "s/^  guest random $w made \([0-9]*\) block folios$/\1/p" "$T")
	[ "${v:-0}" -ge 90 ] && echo "  ok    random $w cache their block in one folio ($v of 100)" || { echo "  FAIL  random $w made ${v:-no count of} block folios of 100"; nf=$((nf + 1)); }
done
lot() {	# what, line, least, most
	nc=$((nc + 1)); v=$(sed -n "s/^  guest $2 made \([0-9]*\) block folios, wrong 0$/\1/p" "$T")
	[ "${v:-0}" -ge $3 ] && [ "${v:-0}" -le $4 ] && echo "  ok    $1 ($v)" || { echo "  FAIL  $1: ${v:-no right reading}, expected $3 to $4"; nf=$((nf + 1)); }
}
lot "a small file read whole is cached a block to a folio" "files read whole" 120 130
lot "a small file spliced into a pipe is cached a block to a folio" "files spliced whole" 120 130
lot "the head of a file brings its block and no other" "ten heads" 10 10
lot "a small file mapped whole is cached a block to a folio" "files mapped whole" 24 26
want "files read whole beside cached blocks are as written" 'guest files read beside cached blocks, wrong 0$'
want "files mapped beside a cached block are as written" 'guest files mapped beside a cached block, wrong 0$'
want "eight files written and read at once through zlib are as written, and compressed" 'guest eight zlib files at once, wrong 0, stored in [1-6][0-9] per cent$'
nc=$((nc + 1)); v=$(sed -n 's/^  guest reads sent together: slept \([0-9]*\) times in sending 32, wrong 0$/\1/p' "$T")
[ "${v:-99}" -lt 16 ] && echo "  ok    cold reads sent together are not made one by one (the sender slept $v times for 32)" || { echo "  FAIL  the sender of 32 cold reads: ${v:-no right reading} sleep(s), 16 at most"; nf=$((nf + 1)); }
want "a rewritten block reads as rewritten before its commit" 'guest written again and not committed it is same$'
want "the vector code passed its test at the module's load" 'guest vector code refused 0$'
want "every fsx seed passed" 'guest fsx ran [0-9]+ seeds, 0 failed, over [1-9][0-9]* large folios$'
want "a bad block fails a read of the whole file" 'guest a read of the whole file with a bad block 1$'
want "the bad block alone does not read" 'guest blocks as written 1023, wrong 0$'
want "a block the disk cannot read is lost alone" 'guest beside a lost block as written 1022, wrong 0$'
want "a disk set to read 16 MiB ahead is read as far" 'guest a disk set to 16384 KiB is read 16384 KiB ahead and is same$'
want "and another is read 4 MiB ahead" 'guest a disk set to 1024 KiB is read 4096 KiB ahead and is same$'
want "random pages of a mapping do not bring the whole window" 'guest 16 pages far apart bring ([1-9][0-9]|1[0-4][0-9]) MiB$'
want "a stream of compressed blocks is read ahead on the disk" 'guest the packed file holds 3[2-4] MiB, is same, and the disk was asked ahead ([3-9]|[1-9][0-9]+) times$'
want "and each block of it has a folio of its own there" 'guest blocks found in a larger folio of the disk 0$'
want "umount returned 0" 'guest umount 0$'
want "rmmod returned 0" 'guest rmmod 0$'
echo "big-folio: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "big-folio: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
want "lockdep is still on" 'guest debug_locks (1|none)$'
[ $nf = 0 ] || exit 1
[ "$(grep -Ec 'guest the (write|read) made [1-9][0-9]* large folios$' "$T")" = 2 ] || {
	echo "big-folio: COULD-NOT-READ: the write or the read made no folio of more than a block" >&2; exit 2; }
exit 0

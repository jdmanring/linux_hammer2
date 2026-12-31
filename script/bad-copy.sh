#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Whether a copy's trouble stays the copy's. A cluster of one MASTER and one
# SLAVE on two volumes answers from the master: a block that fails its check
# code on the SLAVE, or a change the SLAVE refuses, must not be the call's
# error. hammer2_cluster_check() counted it until the change this reads.
#
#   rmdir  the copy is kept from the unlinks (sync_slave_nofront) and its
#          thread is held (sync_freeze), so it still has the entries of a
#          directory the master has emptied. rmdir(2) must return 0. Without
#          the change it answered ENOTEMPTY with the name gone from the
#          master, and the directory's inode stayed there with no name. The
#          entries are 200, in indirect blocks: a few sit in the inode's own
#          block table, and removing one moves the inode's transaction id,
#          so the copy's answer no longer matches the quorum's.
#   refuse the copy's thread held, twelve rounds each make a name and write
#          over a file, with the k-th allocation of the round and its sync
#          refused once on the copy's disk (fail_alloc_dev). The thread's
#          passes run, and twelve rounds more are refused on the master's:
#          together, the passes the first were owed put the second right.
#          After its passes both devices hold the same inodes, names and
#          blocks, and no pass read verified over a block of the copy it
#          had kept for being newer. An
#          inode is stamped with one transaction id on both, whichever of
#          them refused a part, and passes that verified left the copy with
#          old bytes, or with a name and a block the master had refused.
#   read   with everything unmounted, one byte is changed on the SLAVE's
#          device in the data block of one file and in the inode of a small
#          one, which holds its bytes. Both files must read back whole.
#          Without the change both answered EIO.
#   late   a directory is removed, and the removal synced, between a live
#          pass's scan of it on the copy and its stamp (sync_stamp_hold_ms).
#          The pass and every later sync(2) must end. Before 1.0.182 the pass
#          kept a lock on the copy's block, waited for it in its own flush,
#          and nothing on the cluster could be synced or unmounted again.
#   index  one byte is changed, as above, in the index blocks of a directory
#          of 200 names, and a name is made in the directory. The copy's
#          thread finds none of the 200 on its device and must fail them, not
#          insert them below the block it could not read, where there is no
#          data to insert into.
#   again  a second cluster's master is removed and made anew under its
#          cluster id with the copy's disk away, so its first files take
#          numbers the copy holds as directories of 200 names and as a file
#          of blocks. Three are small files, whose bytes lie where the old
#          inode has its block table, and two of them then grow to 1 MiB.
#          The fourth, a file of blocks, has a directory's number. The copy
#          must come to hold what the new master holds, and a sync must end.
#          Before the change this reads, the file's first block was put into
#          the directory's full table, and the copy's thread stopped with a
#          kernel report.
#   other  a third cluster's master is lost with its disk, and one is made on
#          another disk under its cluster id by the same calls, so that its
#          blocks take the ids the lost one's had, with other bytes in them.
#          The two media are compared for blocks of one id first. The copy's
#          thread is held while a file is made on the cluster, then let go.
#          The copy must come to hold the new master's bytes, by one pass
#          that compares content, and by none after the next mount. Without
#          the change it kept the lost master's blocks and read verified.
#
# The copy's failed check is read from the kernel log, so a byte changed
# where nothing reads it fails the run rather than passing it. That line is
# limited to ten in five seconds, so the reads are six seconds apart.
#
# H2_KO names a module built with HAMMER2_LOCKDEBUG=1 for the guest's
# kernel. Needs the fleet; exits 2 without it, 1 on a failed check.
set -u
KO=${H2_KO:-}
[ -n "$KO" ] && [ -f "$KO" ] || { echo "COULD-NOT-RUN: H2_KO names no module"; exit 2; }
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
FIX=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IM=$FIX/bad-copy-m.img IS=$FIX/bad-copy-s.img IO=$FIX/bad-copy-o.img IN=$FIX/bad-copy-n.img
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
	for d in vdb vdc vdd vde; do virsh detach-disk $GUEST $d >/dev/null 2>&1; done
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i+1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
for i in "$IM" "$IS" "$IO" "$IN"; do
	rm -f "$i"; truncate -s 2G "$i" && "$NEWFS" -L ROOT "$i" >/dev/null 2>&1 ||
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
virsh attach-disk $GUEST "$IM" vdb --targetbus virtio --serial badcopym >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IS" vdc --targetbus virtio --serial badcopys >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IO" vdd --targetbus virtio --serial badcopyo >/dev/null 2>&1 &&
    virsh attach-disk $GUEST "$IN" vde --targetbus virtio --serial badcopyn >/dev/null 2>&1 ||
    { echo "COULD-NOT-RUN: attach"; down; exit 2; }
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" || { echo "COULD-NOT-RUN: copy"; down; exit 2; }
echo "bad-copy: module $(sha256sum "$KO" | cut -c1-16) on $kr"
timeout 1200 $SSH "$GUEST_SSH" sh <<"REMOTE" 2>&1 | sed "s/^/  guest /" | tee -a "$T"
dmesg -C; echo h2ring-start > /dev/kmsg
insmod /tmp/h2.ko || { echo "insmod failed"; exit 9; }
P=/sys/module/hammer2/parameters
[ -w $P/sync_slave_nofront ] && [ -w $P/sync_freeze ] || { echo "no sync_slave_nofront: not a HAMMER2_LOCKDEBUG module"; exit 9; }
mkdir -p /mnt/h2m /mnt/h2s /mnt/h2c; ready=0
for i in 1 2 3 4 5 6 7 8 9 10; do
	[ -b /dev/disk/by-id/virtio-badcopym ] && [ -b /dev/disk/by-id/virtio-badcopys ] &&
	    [ -b /dev/disk/by-id/virtio-badcopyo ] && [ -b /dev/disk/by-id/virtio-badcopyn ] && ready=1 && break; sleep 1
done
[ $ready = 1 ] || { echo "no disks"; exit 9; }
dm=$(readlink -f /dev/disk/by-id/virtio-badcopym) ds=$(readlink -f /dev/disk/by-id/virtio-badcopys)
mount -t hammer2 $dm@ROOT /mnt/h2m && hammer2 -s /mnt/h2m pfs-create CL > /dev/null 2>&1 &&
    id=$(hammer2 -s /mnt/h2m pfs-clid CL 2>/dev/null) && mount -t hammer2 $dm@CL /mnt/h2c || { echo "mount failed"; exit 9; }
for f in data clean; do { printf 'H2MARK-%s-block' $f; head -c 65000 /dev/urandom; } > /mnt/h2c/$f; done
printf 'H2SMALL-in-the-inode-itself' > /mnt/h2c/small
mkdir /mnt/h2c/dir && (cd /mnt/h2c/dir && seq 200 | xargs touch)
mkdir /mnt/h2c/index && (cd /mnt/h2c/index && seq -f H2INDEX-name-%g 200 | xargs touch); sync
(cd /mnt/h2c && sha256sum data small clean) > /tmp/h2sums
mount -t hammer2 $ds@ROOT /mnt/h2s && hammer2 -s /mnt/h2s pfs-create -t SLAVE -u "$id" CL > /dev/null 2>&1 || { echo "mount failed"; exit 9; }
sleep 20
echo 1 > $P/sync_freeze; echo 1 > $P/sync_slave_nofront
(cd /mnt/h2c/dir && seq 200 | xargs rm); echo "rm-inside $? left $(ls /mnt/h2c/dir | wc -l)"
echo 0 > $P/sync_slave_nofront
rmdir /mnt/h2c/dir 2> /tmp/h2err; echo "rmdir $? $(cut -c1-90 /tmp/h2err)"
for k in $(seq 24); do mkdir /mnt/h2c/r$k; head -c 65536 /dev/urandom > /mnt/h2c/r$k/o; done; sync
echo 0 > $P/sync_freeze; sleep 25; echo 1 > $P/sync_freeze; sleep 6; j=0
echo 32768 > $P/debug	# the passes' own lines, 0x8000; a pass owed to the rmdir above ended without them
echo h2owed-start > /dev/kmsg
for d in $ds $dm; do
	r=0; f=0; echo $(stat -Lc %r $d) > $P/fail_alloc_dev
	for k in $(seq 12); do
		j=$((j + 1)); { printf 'H2NEW-data-%s-' $j; head -c 65500 /dev/urandom; } > /tmp/h2new
		echo 1 > $P/fail_alloc_seen; echo 1 > $P/fail_alloc_count; echo $k > $P/fail_alloc_after
		touch /mnt/h2c/r$j/H2NEW-name-$j- 2> /dev/null || f=$((f + 1)); dd if=/tmp/h2new of=/mnt/h2c/r$j/o bs=64k conv=notrunc 2> /dev/null || f=$((f + 1))
		sync 2> /dev/null; [ $(cat $P/fail_alloc_after) = 0 ] && r=$((r + 1)); echo 0 > $P/fail_alloc_after
	done; echo "refused on $([ $d = $dm ] && echo master || echo copy) $r of 12 calls failed $f"
	echo 0 > $P/fail_alloc_dev; sync; echo 0 > $P/sync_freeze; sleep 40; sync; sleep 10; echo 1 > $P/sync_freeze; sleep 6
done; echo 0 > $P/sync_freeze; echo 0 > $P/debug; sync
dmesg | awk '/h2owed-start/ { n = v = b = all = own = 0 } /one of master and slave alone/ { own = 1; n++ } /syncsnap: begin/ { k = 0 } /syncsnap: kept newer/ && own { k++; all++ }
	/syncsnap: verified/ && own { v++; if (k) b++; own = 0 } END { printf "owed passes %d verified %d, with a newer block kept %d of %d kept\n", n, v, b, all }'
umount /mnt/h2c; umount /mnt/h2s; umount /mnt/h2m; echo 3 > /proc/sys/vm/drop_caches
# every inode, name and block of a PFS on a device, one a line
rec() { hammer2 -v show $1 2> /dev/null | awk -v pfs="\"$3\"" '
{ match($0, /^ */); d = RLENGTH }
$1 ~ /^(inode|dirent|data|indirect)\.[0-9]+$/ { k = $1; sub(/\..*/, "", k); split($3, a, "/"); t = ""; if (on && d <= od) on = 0
	if (!on) { if (k == "inode") { t = "pfs"; pd = d } next }
	if (k == "inode") ino = a[1]; if (k != "indirect") t = k; next }
t == "pfs" && $1 == "filename" { if ($2 == pfs) { on = 1; od = pd; ino = "root" } t = "" }
!on { next }
t == "data" && match($0, /xxh=[0-9a-f]+/) { print "data", ino, a[1], substr($0, RSTART, RLENGTH); t = "" }
t == "dirent" && $1 == "filename" { print "dirent", ino, a[1], $2; t = "" }
t == "inode" && $1 == "size" { gsub(/[ \t]+/, " "); print "inode", ino $0; t = "" }
' | LC_ALL=C sort > $2; }
rec $dm /tmp/h2recm CL; rec $ds /tmp/h2recs CL
echo "compare master $(wc -l < /tmp/h2recm) copy $(wc -l < /tmp/h2recs) only master $(LC_ALL=C comm -23 /tmp/h2recm /tmp/h2recs | wc -l) only copy $(LC_ALL=C comm -13 /tmp/h2recm /tmp/h2recs | wc -l)"
LC_ALL=C comm -3 /tmp/h2recm /tmp/h2recs | head -n 40 | tr '\t' ' ' | sed 's/^/differs /'
for k in H2MARK-data-block H2SMALL-in-the-inode H2INDEX-name-; do
	n=0; for o in $(LC_ALL=C grep -abo $k $ds | cut -d: -f1); do
		printf X | dd of=$ds bs=1 seek=$((o + 3)) conv=notrunc,fsync 2> /dev/null && n=$((n + 1)); done
	echo "changed $k in $n place(s)"
done
echo 3 > /proc/sys/vm/drop_caches
mount -t hammer2 $ds@ROOT /mnt/h2s && mount -t hammer2 $dm@ROOT /mnt/h2m && mount -t hammer2 $dm@CL /mnt/h2c || { echo "remount failed"; exit 9; }
for f in data small clean; do
	sleep 6; echo "h2read $f" > /dev/kmsg; (cd /mnt/h2c && grep " $f\$" /tmp/h2sums | sha256sum -c) > /tmp/h2out 2>&1
	echo "read $f $? $(head -n 1 /tmp/h2out | cut -c1-90)"
done
echo "h2read after" > /dev/kmsg
[ -e /mnt/h2c/dir ] && echo "dir still there" || echo "dir gone"
mkdir /mnt/h2c/late && touch /mnt/h2c/late/a; sync; sleep 12
echo 1 > $P/sync_freeze; echo 0 > $P/sync_snapshot; echo 1 > $P/sync_slave_nofront
touch /mnt/h2c/late/b; sync; echo 0 > $P/sync_slave_nofront
stat -c %i /mnt/h2c/late > $P/sync_live_defer_inum; echo 10000 > $P/sync_stamp_hold_ms; echo 0 > $P/sync_freeze
i=0; until dmesg | grep -q "sync stamp held" || [ $i -ge 40 ]; do sleep 1; i=$((i + 1)); done
rm -r /mnt/h2c/late; echo "late removed $?"; sync
dmesg | grep -q "sync stamp held" && ! dmesg | grep -q "sync stamp hold ended" && echo "late inside the hold" || { echo "late not inside a hold"; dmesg | tail -n 30; }
sleep 15; sync > /dev/null 2>&1 & p=$!
i=0; while kill -0 $p 2> /dev/null && [ $i -lt 45 ]; do sleep 1; i=$((i + 1)); done
kill -0 $p 2> /dev/null && hung=1 || hung=0
echo "late sync hung $hung"
[ $hung = 1 ] || { echo "h2read index" > /dev/kmsg; touch /mnt/h2c/index/new; echo "index made $?"; sync; sleep 20; echo "h2read past" > /dev/kmsg
timeout 60 sync; echo "index sync $? names $(ls /mnt/h2c/index | wc -l)"; umount /mnt/h2c
echo 1 > $P/sync_snapshot; echo 32768 > $P/debug; echo h2again-start > /dev/kmsg
hammer2 -s /mnt/h2m pfs-create CN > /dev/null 2>&1 && id=$(hammer2 -s /mnt/h2m pfs-clid CN 2> /dev/null) && mount -t hammer2 $dm@CN /mnt/h2c &&
    hammer2 -s /mnt/h2s pfs-create -t SLAVE -u "$id" CN > /dev/null 2>&1 || { echo "again no cluster"; dmesg | grep "nothing more is committed" | sed "s/^/again /"; }
names() { mkdir $1; echo one > $1/n1; for k in $(seq 2 200); do ln $1/n1 $1/n$k; done; }
cd /mnt/h2c; names d1; head -c 1048576 /dev/urandom > blocks; names d2; names d3; old=$(stat -c %i d1 blocks d2 d3 | tr '\n' ' '); cd /
n=0; while :; do	# the first pass compares by content and takes back what was written beside it, the next puts it there
	sync; sleep 20; sync; echo 3 > /proc/sys/vm/drop_caches; rec $ds /tmp/h2reco CN; k=$(grep -c ^dirent /tmp/h2reco); n=$((n + 1))
	echo "again reading $n names $k"; [ $k = 604 ] || [ $n -ge 6 ] && break; done
echo "again copy held names $k blocks $(grep -c ^data /tmp/h2reco)"; echo 0 > $P/debug
dmesg | awk '/h2again-start/ { t = ""; v = 0 } /syncsnap: (verify|verified|newer clindex|unverified)|rescan all|was not copied/ && v++ < 24 { t = t "again pass " $0 "\n" } END { printf "%s", t }'
umount /mnt/h2c; umount /mnt/h2s	# the next number is counted in memory while either disk is mounted
hammer2 -s /mnt/h2m pfs-delete CN > /dev/null 2>&1; echo "again removed $?"
hammer2 -s /mnt/h2m pfs-create -t MASTER -u "$id" CN > /dev/null 2>&1 && mount -t hammer2 $dm@CN /mnt/h2c; echo "again made $?"
cd /mnt/h2c; for f in s1 p1 s2; do echo "small $f" > $f; done; head -c 1048576 /dev/urandom > big; echo p2 > p2; echo "small s3" > s3
[ "$old" = "$(stat -c %i s1 s2 big s3 | tr '\n' ' ')" ] && echo "again numbers taken over" || echo "again numbers $old now $(stat -c %i s1 s2 big s3 | tr '\n' ' ')"
cd /; sync; umount /mnt/h2c; umount /mnt/h2m
mount -t hammer2 $ds@ROOT /mnt/h2s; echo 1 > $P/sync_freeze; mount -t hammer2 $dm@ROOT /mnt/h2m; mount -t hammer2 $dm@CN /mnt/h2c; echo "again joined $?"
cat /mnt/h2c/s? > /dev/null	# puts the copy's old index block in memory, the thread held ahead of its first pass
echo 0 > $P/sync_freeze; sleep 20; head -c 1048576 /dev/urandom >> /mnt/h2c/s1; head -c 1048576 /dev/urandom >> /mnt/h2c/s2
sync > /dev/null 2>&1 & p=$!
i=0; while kill -0 $p 2> /dev/null && [ $i -lt 60 ]; do sleep 1; i=$((i + 1)); done
kill -0 $p 2> /dev/null && hung=1
echo "again sync hung $hung"; sleep 20; }
[ $hung = 1 ] || { umount /mnt/h2c; umount /mnt/h2s; umount /mnt/h2m; echo "umount $?"
echo 3 > /proc/sys/vm/drop_caches; rec $dm /tmp/h2recm CN; rec $ds /tmp/h2recs CN
echo "again master $(wc -l < /tmp/h2recm) copy $(wc -l < /tmp/h2recs) only master $(LC_ALL=C comm -23 /tmp/h2recm /tmp/h2recs | wc -l) only copy $(LC_ALL=C comm -13 /tmp/h2recm /tmp/h2recs | wc -l)"
LC_ALL=C comm -3 /tmp/h2recm /tmp/h2recs | head -n 20 | tr '\t' ' ' | sed 's/^/again differs /'
do=$(readlink -f /dev/disk/by-id/virtio-badcopyo) dn=$(readlink -f /dev/disk/by-id/virtio-badcopyn) id=$(cat /proc/sys/kernel/random/uuid)
make() { mount -t hammer2 $1@ROOT /mnt/h2m && hammer2 -s /mnt/h2m pfs-create -t MASTER -u "$id" CO > /dev/null 2>&1 && mount -t hammer2 $1@CO /mnt/h2c || echo "other no master"
	for k in 1 2 3 4 5 6 7 8; do head -c 65536 /dev/urandom > /mnt/h2c/f$k; sync; done; $2 /mnt/h2c/x; sync; }
stamps() { hammer2 -v show $1 2> /dev/null | awk '$1 ~ /^(inode|data)\./ { k = $1; sub(/\..*/, "", k); split($3, a, "/"); if (k == "inode") ino = a[1]; w = 1; next }
	w && match($0, /mod=[0-9a-f]+/) { print k, ino, a[1], substr($0, RSTART, RLENGTH); w = 0 }' | LC_ALL=C sort > $2; }
make $do mkdir; mount -t hammer2 $ds@ROOT /mnt/h2s && hammer2 -s /mnt/h2s pfs-create -t SLAVE -u "$id" CO > /dev/null 2>&1 || echo "other no copy"
sleep 20; sync; umount /mnt/h2c; umount /mnt/h2s; umount /mnt/h2m; make $dn touch; umount /mnt/h2c; umount /mnt/h2m
echo 3 > /proc/sys/vm/drop_caches; stamps $do /tmp/h2sto; stamps $dn /tmp/h2stn; rec $ds /tmp/h2reco CO; LC_ALL=C comm -12 /tmp/h2sto /tmp/h2stn > /tmp/h2same
echo "other copy held blocks $(grep -c ^data /tmp/h2reco), of one id on both masters blocks $(grep -c ^data /tmp/h2same) inodes $(grep -c ^inode /tmp/h2same)"
content() { dmesg | awk '/h2other-start/ { n = 0 } /was not copied from this master/ { n++ } END { print n + 0 }'; }
echo 32768 > $P/debug; echo h2other-start > /dev/kmsg
mount -t hammer2 $ds@ROOT /mnt/h2s; echo 1 > $P/sync_freeze; mount -t hammer2 $dn@ROOT /mnt/h2m; mount -t hammer2 $dn@CO /mnt/h2c; echo "other joined $?"
echo early > /mnt/h2c/early; mkdir /mnt/h2c/e; for k in $(seq 40); do echo $k > /mnt/h2c/e/a$k; done; chmod 750 /mnt/h2c; sync; echo 8000 > $P/sync_scan_hold_ms; echo 0 > $P/sync_freeze
held() { dmesg | awk -v w="$1" '/h2other-start/ { n = 0 } index($0, w) { n++ } END { print n + 0 }'; }
n=0; until [ "$(held 'sync scan held')" -ge 1 ] || [ $n -ge 150 ]; do sleep 0.1; n=$((n + 1)); done; echo 0 > $P/sync_scan_hold_ms
k=0; while [ $k -lt 400 ]; do k=$((k + 1)); echo $k > /mnt/h2c/e/w$k; sleep 0.04; done & head -c 65536 /dev/urandom >> /mnt/h2c/f3; rm /mnt/h2c/f8; sync
echo "other written inside the pass $(held 'sync scan held') ended $(held 'sync scan hold ended')"; wait; echo "other written on past it, ended $(held 'sync scan hold ended')"
dmesg | awk '/h2other-start/ { d = i = v = 0; t = "" } /destroy focus/ { d++ } /syncsnap: reinsert/ { i++ } /syncsnap: (verify|verified|newer clindex|unverified)|rescan all/ && v++ < 24 { t = t "other pass " $0 "\n" } END { printf "%s", t; print "other names taken back " d + 0 " put again " i + 0 }'; sleep 20; sync; sleep 10; echo "other passes by content $(content)"
umount /mnt/h2c; umount /mnt/h2s; umount /mnt/h2m; echo 3 > /proc/sys/vm/drop_caches; rec $dn /tmp/h2recm CO; rec $ds /tmp/h2recs CO
echo "other master $(wc -l < /tmp/h2recm) copy $(wc -l < /tmp/h2recs) only master $(LC_ALL=C comm -23 /tmp/h2recm /tmp/h2recs | wc -l) only copy $(LC_ALL=C comm -13 /tmp/h2recm /tmp/h2recs | wc -l), the lost one's blocks $(LC_ALL=C comm -12 /tmp/h2reco /tmp/h2recs | grep -c ^data)"
LC_ALL=C comm -3 /tmp/h2recm /tmp/h2recs | head -n 20 | tr '\t' ' ' | sed 's/^/other differs /'
echo h2other-start > /dev/kmsg; mount -t hammer2 $ds@ROOT /mnt/h2s; mount -t hammer2 $dn@ROOT /mnt/h2m; mount -t hammer2 $dn@CO /mnt/h2c
echo more > /mnt/h2c/more; sync; sleep 15; echo "other after a new mount verified $(dmesg | awk '/h2other-start/ { n = 0 } /syncsnap: verified/ { n++ } END { print (n > 0) }') by content $(content)"
umount /mnt/h2c; umount /mnt/h2s; umount /mnt/h2m; echo 0 > $P/debug
rmmod hammer2; echo "rmmod $?"; }
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dmesg | awk '/h2read /{f = $NF; n[f] = 0} /testcheck/{if (f) n[f]++} END{for (f in n) print "checks " f " " n[f]}'
dmesg | grep -E "cut here|WARNING:|BUG:" | head -n 20 | sed "s/^/klog /"
echo "log: warn $(dmesg | grep -c "WARNING:") bug $(dmesg | grep -c "BUG:") kasan $(dmesg | grep -c "KASAN") oops $(dmesg | grep -c "Oops") circular $(dmesg | grep -c "circular") cut $(dmesg | grep -c "cut here")"
REMOTE
down
v=$(grep -E 'guest (insmod failed|no sync_slave_nofront.*|no disks|mount failed|remount failed)$' "$T") && {
	echo "bad-copy: COULD-NOT-RUN: ${v#  guest }" >&2; exit 2; }
want "the unlinks the copy did not see returned 0" 'guest rm-inside 0 left 0$'
want "rmdir returned 0 with the entries left on the copy" 'guest rmdir 0 $'
want "the directory is gone after a remount" 'guest dir gone$'
want "allocations were refused on the master's disk" 'guest refused on master ([6-9]|1[0-2]) of 12 '
want "allocations were refused on the copy's, and no call failed for it" 'guest refused on copy ([6-9]|1[0-2]) of 12 calls failed 0$'
want "no pass read verified with what the master refused still on the copy" 'guest owed passes 2 verified 2, with a newer block kept 0 of [1-9][0-9]* kept$'
want "the copy holds what its master holds after its passes" 'guest compare master [1-9][0-9]{2} copy [1-9][0-9]{2} only master 0 only copy 0$'
want "the copy's data block was changed in one place" 'guest changed H2MARK-data-block in 1 place'
want "the copy's inode was changed" 'guest changed H2SMALL-in-the-inode in [1-9][0-9]* place'
want "the file with the bad block reads back whole" 'guest read data 0 '
want "its read met the copy's failed check" 'guest checks data [1-9]'
want "the small file with the bad inode reads back whole" 'guest read small 0 '
want "its read met the copy's failed check" 'guest checks small [1-9]'
want "the untouched file reads back whole" 'guest read clean 0 '
want "its read met no failed check" 'guest checks clean 0$'
want "a directory was removed inside the pass's hold" 'guest late removed 0$'
want "and its removal was synced there" 'guest late inside the hold$'
want "the sync after the pass ended" 'guest late sync hung 0$'
want "the names of the copy's directory were changed on its device" 'guest changed H2INDEX-name- in [1-9]'
want "a name was made in that directory" 'guest index made 0$'
want "the copy's thread met the index block's failed check" 'guest checks index [1-9]'
want "the sync after it ended and the directory has its names" 'guest index sync 0 names 201$'
want "a copy held a cluster's three directories and its file of blocks" 'guest again copy held names 604 blocks 1[6-9]$'
want "its master was removed and made anew, and its files took their numbers" 'guest again numbers taken over$'
want "the copy was put back beside it" 'guest again joined 0$'
want "a sync after the copy's pass ends" 'guest again sync hung 0$'
want "the copy holds what the new master holds" 'guest again master [1-9][0-9] copy [1-9][0-9] only master 0 only copy 0$'
want "two masters on two disks gave blocks one id" 'guest other copy held blocks 8, of one id on both masters blocks [1-8] '
want "the copy of the lost one was put beside the new one" 'guest other joined 0$'
want "the cluster was written while that pass was held after its snapshot" 'guest other written inside the pass 1 ended 0$'
want "and on past the hold's end, in a directory both hold" 'guest other written on past it, ended 1$'
want "the compare takes back some of the names written beside it" 'guest other names taken back [1-9]'
want "one pass compared it by content" 'guest other passes by content 1$'
want "and it holds the new master's bytes and none of the lost one's" 'guest other master [1-9][0-9]+ copy [1-9][0-9]+ only master 0 only copy 0, the lost one.s blocks 0$'
want "after a new mount passes go by ids again" 'guest other after a new mount verified 1 by content 0$'
python3 "$(dirname "$0")/h2-dangling.py" "$IM" CL 2>&1 | sed 's/^/  host /' | tee -a "$T"
want "the master holds no entry without an inode and no inode without a name" 'host .* 0 without an inode, 0 inode\(s\) no entry names'
want "rmmod returned 0" 'guest rmmod 0$'
echo "bad-copy: $nc check(s), $nf failed"
[ $nf = 0 ] || exit 1
grep -q 'ring whole' "$T" && ! grep -q 'ring COULD-NOT-READ' "$T" || {
	echo "bad-copy: COULD-NOT-READ: the guest's kernel ring lost its start marker" >&2; exit 2; }
want "no warning, BUG, KASAN, oops, lockdep or cut-here line in the log" 'guest log: warn 0 bug 0 kasan 0 oops 0 circular 0 cut 0$'
[ $nf = 0 ] || exit 1
exit 0

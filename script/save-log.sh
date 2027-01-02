#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What a power cut leaves of files saved through the save log (-o savelog).
#
#   cuts     Six tasks change a file each and save every step
#            (test/save-log.c), beside one that makes, renames and removes
#            files, while the host copies the disk's image some times, in one
#            instant each, which is what a cut would leave.  The steps
#            acknowledged before a copy began are noted first.  Each copy is
#            mounted: a read-only mount must leave it as it is, a writable one
#            must have every acknowledged step, and so must the mount after it.
#            Of four loads the first two have writes alone, whose records come
#            in long rows with no commit between them.  In the second a write of
#            the log is left out now and then, which a debug module does by
#            itself (fail_cache_flush); in the third that and a commit that ends
#            ahead of its header.  The fourth is on a volume of 1 GiB that
#            another task fills.
#   taken    Most saves of the run must have gone to the log, or the cuts say
#            nothing about it.
#   replay   Some copies must have had saves in the log that were put back.
#   format   A module that does not know the log (H2_KO_OLD) must refuse a
#            volume with it, and mount the same volume after a mount with
#            nosavelog.  All four copies of the header must have the new
#            version when the mount that turns the log on or off returns, since a
#            damaged one sends the next mount to another.  fsck_hammer2 must
#            find each copy sound after one.
#   edited   The log of a copy is written over with one that has a field changed
#            and its check code made good (script/save-log-edit.py).  One that
#            is not the volume's must be left alone, and one that cannot be
#            right must make the mount a read-only one with no file changed.
#            H2_EDITS (30) more have random bytes, and only must not harm the
#            kernel.
#   half     One of three saved files has a block the disk cannot read.  The
#            mount is read-only and stays so, and with the block back the next
#            one has all three saves.
#   off      A volume mounted without the option keeps its version.
#
# Controls, each a module with one line changed: a saved file that is not
# counted for the next commit, its pages not written by that commit, a base that
# is always the same, a save answered ahead of its write, and a change the log
# does not hold that is not noted.  Each must lose a step in "cuts".
#
# H2_ROUNDS (4) loads of H2_LOAD (12) seconds with H2_CUTS (6) copies each.
# H2_KO names the module, H2_KO_OLD one without the log.  Needs one guest; exits
# 2 without it, 1 on a failed check.
set -u
cd "$(dirname "$0")/.." || exit 2
KO=${H2_KO:-}; OLD=${H2_KO_OLD:-}; ROUNDS=${H2_ROUNDS:-4}; CUTS=${H2_CUTS:-6}; LOAD=${H2_LOAD:-12} EDITS=${H2_EDITS:-30}
[ -f "$KO" ] && [ -f "$OLD" ] || { echo "COULD-NOT-RUN: H2_KO or H2_KO_OLD names no module"; exit 2; }
case $ROUNDS$CUTS$LOAD$EDITS in *[!0-9]*) echo "COULD-NOT-RUN: H2_ROUNDS, H2_CUTS, H2_LOAD and H2_EDITS are numbers"; exit 2 ;; esac
export LIBVIRT_DEFAULT_URI=${H2_LIBVIRT_URI:-qemu:///system}
command -v virsh >/dev/null 2>&1 || { echo "COULD-NOT-RUN: no virsh"; exit 2; }
GUEST=${H2_GUEST:-artix-s6-kde}; GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
IMG=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}/save-log.img
U=$HOME/Projects/reference/hammer2-utils-upstream/target/release
NEWFS=${H2_NEWFS:-$U/newfs_hammer2}; FSCK=${H2_FSCK:-$U/fsck_hammer2}
SSH="ssh -o ServerAliveInterval=5 -o ServerAliveCountMax=6 -o ConnectTimeout=5 -o BatchMode=yes"
W=$(mktemp -d) || exit 2
trap 'rm -rf "${W:?}"; rm -f "$IMG" "$IMG.cut"' EXIT
nc=0 nf=0 T=6
check() { nc=$((nc + 1)); if [ "$2" = 0 ]; then echo "  ok    $1"; else echo "  FAIL  $1: $3"; nf=$((nf + 1)); fi; }
down() {
	virsh shutdown $GUEST >/dev/null 2>&1
	i=0; while [ "$(virsh domstate $GUEST)" != "shut off" ] && [ $i -lt 45 ]; do sleep 2; i=$((i + 1)); done
	[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "guest did not shut down, destroyed"; virsh destroy $GUEST >/dev/null 2>&1; }
}
void() { echo "save-log: COULD-NOT-RUN: $1" >&2; down; [ $nf = 0 ] || exit 1; exit 2; }
guest() { timeout ${2:-300} $SSH "$GUEST_SSH" ". /tmp/lib; $1"; }
disk() { virsh attach-disk $GUEST "$1" vdb --targetbus virtio --serial h2save >/dev/null 2>&1 && guest 'disk' || void "attach"; }
nodisk() { virsh detach-disk $GUEST vdb >/dev/null 2>&1; guest 'i=0; while [ -e $D ] && [ $i -lt 30 ]; do sleep 1; i=$((i + 1)); done; ! [ -e $D ]' || void "detach"; }
image() { rm -f "$IMG"; truncate -s ${1:-4G} "$IMG" && "$NEWFS" -L ROOT "$IMG" >/dev/null 2>&1 || void "newfs"; }
version() { od -A n -t u4 -j $((${2:-0} * 2147483648 + 48)) -N 4 "$1" | tr -d ' '; }
versions() { echo "$(version "$IMG" 0)$(version "$IMG" 1)$(version "$IMG" 2)$(version "$IMG" 3)"; }
[ "$(virsh domstate $GUEST)" = "shut off" ] || { echo "COULD-NOT-RUN: $GUEST is $(virsh domstate $GUEST)"; exit 2; }
cc -Wall -Wextra -O2 -static -o "$W/save-log" test/save-log.c || { echo "COULD-NOT-RUN: test/save-log.c does not compile"; exit 2; }
cat > "$W/lib" <<'E2'
D=/dev/disk/by-id/virtio-h2save P=/sys/module/hammer2/parameters R=/mnt/sl A=/dev/shm/ack
disk() { i=0; until [ -b $D ] || [ $i -ge 30 ]; do sleep 1; i=$((i + 1)); done; [ -b $D ]; }
on() { mount -t hammer2 $1 $D@ROOT $R; }
head8() { dd if=$D bs=1M count=8 iflag=direct 2> /dev/null | sha1sum; }
E2
virsh start $GUEST >/dev/null 2>&1
i=0; until $SSH "$GUEST_SSH" true 2>/dev/null; do sleep 2; i=$((i + 1)); [ $i -ge 90 ] && void "no ssh"; done
scp -q "$KO" "$GUEST_SSH:/tmp/h2.ko" && scp -q "$OLD" "$GUEST_SSH:/tmp/h2old.ko" && scp -q "$W/save-log" "$W/lib" "$GUEST_SSH:/tmp/" || void "copy"
guest 'dmesg -C; echo h2ring-start > /dev/kmsg; insmod /tmp/h2.ko && mkdir -p $R' || void "module"
echo "save-log: module $(sha256sum "$KO" | cut -c1-16), older $(sha256sum "$OLD" | cut -c1-16), $ROUNDS loads, $CUTS copies each"

r=0 saves=0 taken=0 bad=0 seen=0 put=0 moved=0 sound=0
while [ $r -lt $ROUNDS ]; do
	r=$((r + 1)); k=$((r % 4)) p=; [ $k = 1 ] || [ $k = 2 ] && p=plain; [ $k = 0 ] && image 1G || image; v0=$(version "$IMG"); disk "$IMG"
	guest 'on "-o savelog" && rm -rf /dev/shm/ack && mkdir $A && cut -d, -f1 $P/savelog_count > /tmp/was' || void "mount"
	guest "rm -f /tmp/end; [ $k != 2 ] && [ $k != 3 ] || ! [ -w \$P/fail_cache_flush ] ||
		(while [ ! -e /tmp/end ]; do echo 4 > \$P/fail_cache_flush; sleep 0.7; [ $k = 2 ] || echo 3 > \$P/fail_cache_flush; sleep 0.3; done; echo 0 > \$P/fail_cache_flush) &
		[ $k != 0 ] || head -c 1200M /dev/urandom > \$R/fill 2> /dev/null &
		/tmp/save-log run \$R \$A $T $LOAD $p; s=\$?; touch /tmp/end; wait; echo ran \$s
		[ $k != 2 ] && [ $k != 3 ] || echo \$(dmesg | grep -c 'cache flush 4 failed') log writes failed on purpose so far
		echo took \$((\$(cut -d, -f1 \$P/savelog_count) - \$(cat /tmp/was)))" > "$W/run" 2>&1 & w=$!
	c=0; sleep 2
	while [ $c -lt $CUTS ]; do
		c=$((c + 1)); mkdir "$W/a$r.$c"
		guest 'tar -C $A -cf - .' 30 2>/dev/null | tar -C "$W/a$r.$c" -xf - && cp --reflink=always "$IMG" "$IMG.cut$c" || void "no copy of the image"
		sleep 1.$((c * 37 % 10))
	done
	wait $w; grep -qx 'ran 0' "$W/run" || check "load $r runs to its end" 1 "$(grep -v '^task' "$W/run" | tr '\n' ' ')"
	saves=$((saves + $(awk '/^task .* steps,/ { n += $3 } END { print n + 0 }' "$W/run"))); n=$(sed -n 's/^took //p' "$W/run"); taken=$((taken + ${n:-0}))
	guest 'umount $R && on "" && /tmp/save-log check $R $A '"$T $p"'; s=$?; umount $R && exit $s' > "$W/after" 2>&1 ||
		{ bad=$((bad + 1)); sed "s/^/  load $r, after an unmount: /" "$W/after" | grep -v right; }
	nodisk; c=0
	while [ $c -lt $CUTS ]; do
		c=$((c + 1)); mv "$IMG.cut$c" "$IMG.cut"; disk "$IMG.cut"; seen=$((seen + 1))
		tar -C "$W/a$r.$c" -cf - . | guest 'rm -rf /dev/shm/ack && mkdir $A && tar -C $A -xf -' || void "no acknowledged steps"
		guest 'a=$(head8); on "-o ro" && ls -l $R > /dev/null; umount $R; [ "$a" = "$(head8)" ] || echo "a read-only mount wrote"
			b=$(cut -d, -f2 $P/savelog_count); on "" || echo "no mount: LOST"; /tmp/save-log check $R $A '"$T $p"' || echo "LOST in the first mount"
			echo "put $(($(cut -d, -f2 $P/savelog_count) - b))"; umount $R
			on "-o nosavelog"; /tmp/save-log check $R $A '"$T $p"' > /dev/null || echo "LOST in the second mount"; : > $R/end; umount $R; echo over' > "$W/cut" 2>&1
		n=$(sed -n 's/^put //p' "$W/cut"); put=$((put + ${n:-0})); [ ${n:-0} = 0 ] || moved=$((moved + 1))
		if grep -q 'LOST\|wrote' "$W/cut" || ! grep -qx over "$W/cut"; then bad=$((bad + 1)); sed "s/^/  load $r copy $c: /" "$W/cut" | grep -v right; fi
		nodisk; "$FSCK" "$IMG.cut" > "$W/fsck" 2>&1 && [ "$(version "$IMG.cut")" = "$v0" ] && sound=$((sound + 1)) || tail -n 2 "$W/fsck"
		rm -f "$IMG.cut"
	done
	echo "  load $r: $(grep -v '^task' "$W/run" | tr '\n' ' ')"
done
check "every acknowledged step is in all of $seen copies" "$bad" "$bad lost one"
[ $taken -gt $((saves / 2)) ]; check "the log took most saves ($taken of $saves)" $? "it did not"
[ $moved -gt 0 ]; check "saves were put back from the log ($put in $moved copies)" $? "none"
[ $sound = $seen ]; check "fsck_hammer2 finds each sound, with its version back" $? "$sound of $seen"

image 1G; disk "$IMG"	# with one header: what a mount writes is all in the first 8 MiB
guest 'on "-o savelog" && hammer2 -s $R pfs-create OTHER > /dev/null 2>&1; for i in 1 2 3; do head -c 90000 /dev/urandom > $R/e$i; done; sync; cat $R/e1 $R/e2 $R/e3 | sha1sum > /tmp/old
	xfs_io -c fsync $R/e1; xfs_io -c fsync $R/e2; xfs_io -c fsync $R/e3	# the first save of a file is a commit
	for i in 1 2 3; do xfs_io -c "pwrite -q -S $i $((i * 9000)) 700" -c "pwrite -q -S $i 90000 $((i * 40))" -c fsync $R/e$i; done
	cat $R/e1 $R/e2 $R/e3 | sha1sum > /tmp/new' && cp --reflink=always "$IMG" "$IMG.cut" || void "no saves to edit"
guest 'umount $R'; nodisk; mkdir "$W/edit"; cp --reflink=always "$IMG.cut" "$IMG.other" || void "no copy of the image"
disk "$IMG.other"	# a block of the second file the disk cannot read: the first file's save is in its pages by then, and no commit may end what waits for the others
guest 'modprobe dm_mod 2> /dev/null; sz=$(blockdev --getsz $D); M=/dev/mapper/h2sl; echo "0 $sz linear $D 0" | dmsetup create h2sl; mount -t hammer2 -o ro $M@ROOT $R
	z=$(xfs_io -r -c "fiemap -v" $R/e2 | awk "\$1 == \"0:\" {split(\$3, p, \".\"); print int(p[1] / 128) * 128}"); umount $R
	printf "0 %s linear $D 0\n%s 128 error\n%s %s linear $D %s\n" $z $z $((z + 128)) $((sz - z - 128)) $((z + 128)) | dmsetup load h2sl && dmsetup suspend h2sl && dmsetup resume h2sl; echo "table $?"
	echo 3 > /proc/sys/vm/drop_caches; mount -t hammer2 $M@ROOT $R; echo "mount $?"; touch $R/w 2> /dev/null && echo "it writes"; mount -o remount,rw $R 2> /dev/null && echo "it is writable"
	echo "met $(dmesg | grep -c "save log: inode .*: error -5") $(dmesg | grep -c "save log: not replayed into files half done")"; sync; umount $R; echo "off $?"
	echo "0 $sz linear $D 0" | dmsetup load h2sl && dmsetup suspend h2sl && dmsetup resume h2sl; echo 3 > /proc/sys/vm/drop_caches; mount -t hammer2 $M@ROOT $R
	[ "$(cat $R/e1 $R/e2 $R/e3 | sha1sum)" = "$(cat /tmp/new)" ]; echo "put back $?"; umount $R; dmsetup remove h2sl; echo "gone $?"' > "$W/half" 2>&1
[ "$(tr '\n' ' ' < "$W/half")" = "table 0 mount 0 met 1 1 off 0 put back 0 gone 0 " ]; check "saves wait when one of them cannot be put back" $? "$(tr '\n' ' ' < "$W/half")$(guest 'dmesg | grep "save log" | tail -n 6 | cut -c 1-120')"
nodisk; cp --reflink=always "$IMG.cut" "$IMG.other" || void "no copy of the image"
disk "$IMG.other"	# another part of the volume, mounted without the log, leaves what waits in it for its own
guest 'mkdir -p /tmp/other; n=$(dmesg | grep -c "stays on, .* has saves waiting"); mount -t hammer2 -o nosavelog ${D%%@*}@OTHER /tmp/other; echo "other $?"; echo "stays $(($(dmesg | grep -c "stays on, .* has saves waiting") - n))"; umount /tmp/other
	on "" && [ "$(cat $R/e1 $R/e2 $R/e3 | sha1sum)" = "$(cat /tmp/new)" ]; echo "put back $?"; umount $R' > "$W/other" 2>&1
grep -qx 'other 0' "$W/other" && grep -qx 'stays 1' "$W/other" && grep -qx 'put back 0' "$W/other"
check "saves wait for their own part while another is mounted without the log" $? "$(tr '\n' ' ' < "$W/other")"; nodisk; rm -f "$IMG.other"
python3 script/save-log-edit.py "$IMG.cut" "$W/edit" $EDITS | sed 's/^/  edited: /'; [ -n "$(ls "$W/edit")" ] || void "no save log in the copy"
disk "$IMG.cut"; tar -C "$W/edit" -cf - . | guest 'mkdir -p /tmp/edit && tar -C /tmp/edit -xf -'
guest 'dd if=$D of=/dev/shm/head bs=1M count=8 2> /dev/null; for f in /tmp/edit/*; do
	dd if=/dev/shm/head of=$D bs=1M conv=notrunc oflag=direct 2> /dev/null; dd if=$f of=$D bs=64k seek=41 conv=notrunc oflag=direct 2> /dev/null
	want=${f##*-} got=none; if on ""; then s=$(cat $R/e1 $R/e2 $R/e3 | sha1sum); touch $R/w 2> /dev/null && w=rw || w=ro
	[ "$s" = "$(cat /tmp/old)" ] && got=old; [ "$s" = "$(cat /tmp/new)" ] && got=new; [ $got$w = oldro ] && got=ro; umount $R; fi
	# a refused log is still there: its bytes put right, the next mount has the saves
	[ $got != ro ] || { dd if=/dev/shm/head of=$D bs=64k skip=41 seek=41 count=$((($(stat -c %s $f) + 65535) / 65536)) conv=notrunc oflag=direct 2> /dev/null
		on "" && [ "$(cat $R/e1 $R/e2 $R/e3 | sha1sum)" = "$(cat /tmp/new)" ] && echo "edited kept" || echo "edited LOST: ${f##*/}"; umount $R; }
	[ $want = any ] || [ $got = $want ] && echo "edited right" || echo "edited WRONG: ${f##*/}: $got"; done' 900 > "$W/edited" 2>&1
n=$(ls "$W/edit" | wc -l); k=$(grep -cx 'edited kept' "$W/edited"); [ "$(grep -cx 'edited right' "$W/edited")" = "$n" ]; check "$n edited logs: put back, left alone or refused" $? "$(grep -v 'right\|kept' "$W/edited" | tr '\n' ' ')"
[ "$k" -gt 0 ] && ! grep -q LOST "$W/edited"; check "a refused log keeps its saves for the next mount ($k logs)" $? "$(grep LOST "$W/edited" | tr '\n' ' ')"
nodisk; rm -f "$IMG.cut"

image 8G; v0=$(version "$IMG"); disk "$IMG"
guest 'on "" && echo a > $R/a && sync && umount $R' || void "mount"; v1=$(version "$IMG")
guest 'on "-o savelog"' || void "mount"; on4=$(versions)
guest 'echo b > $R/b && sync && echo c >> $R/b && xfs_io -c fsync $R/b && umount $R' || void "mount"; v2=$(version "$IMG")
[ "$v0" = "$v1" ] && [ "$v2" = 4 ]; check "a volume without the option keeps its version, and has 4 with it" $? "$v0 $v1 $v2"
guest 'rmmod hammer2; insmod /tmp/h2old.ko; on "" 2> /dev/null; echo "older with it $?"; umount $R 2> /dev/null; rmmod hammer2
	insmod /tmp/h2.ko; on "-o nosavelog"' > "$W/old" 2>&1; off4=$(versions)
[ "$on4" = 4444 ] && [ "$off4" = "$v0$v0$v0$v0" ]; check "each copy of the header has the version when the mount returns" $? "on $on4 off $off4"
guest 'echo d > $R/d && umount $R; rmmod hammer2
	insmod /tmp/h2old.ko; on ""; echo "older after it $? $(cat $R/a $R/b $R/d | tr "\n" " ")"; umount $R; rmmod hammer2; insmod /tmp/h2.ko' >> "$W/old" 2>&1
grep -Eqx 'older with it [1-9][0-9]*' "$W/old"; check "an older module refuses the volume" $? "$(tr '\n' ' ' < "$W/old")"
grep -qx 'older after it 0 a b c d ' "$W/old"; check "and mounts it after nosavelog" $? "$(tr '\n' ' ' < "$W/old")"
guest 'rmmod hammer2; echo "rmmod $?"
test -x /var/lib/h2ring-flood && /var/lib/h2ring-flood; dmesg | grep -q h2ring-start && echo ring whole || echo ring COULD-NOT-READ
dl=$(awk "/debug_locks:/ {print \$2}" /proc/lockdep_stats 2>/dev/null); echo "debug_locks ${dl:-none}"
echo "log $(dmesg | grep -c "WARNING:\|BUG:\|Oops\|cut here\|INFO: task\|circular\|UBSAN")"; dmesg | grep "WARNING:\|BUG:\|UBSAN\|save log" | tail -n 12' > "$W/end" 2>&1
grep -qx 'ring whole' "$W/end" || void "the guest's kernel ring lost its start marker"
grep -qx 'log 0' "$W/end" && grep -qx 'rmmod 0' "$W/end" && grep -Eqx 'debug_locks (1|none)' "$W/end"; check "the module unloads and the kernel reported nothing" $? "$(tr '\n' ' ' < "$W/end")"
down
echo "save-log: $nc check(s), $nf failed"
[ $nf = 0 ]

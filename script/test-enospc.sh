#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What a full volume does, which nothing here had ever asked.
#
# Every write measurement in this tree was taken on a volume with room
# in it. This one fills a volume until the first write fails, then calls
# sync(2), and reads lockdep on both sides of each step.
#
# It runs five exercisers from test/ before the fill, and each count is
# checked for being non-zero before it is believed: hammer2-seek.c,
# hammer2-dedup.c, hammer2-fallocate.c, hammer2-fiemap.c and
# hammer2-fh.c. The last two are why the rule is written down here: the
# file-handle surface and the freeze vops landed with their counts in CHANGELOG.md and the readiness audit and
# no script in this repository running the file that produced them, and
# test-inventory.sh knows a file is NAMED, never that anything runs it.
#
# Its first runs found a circular lock dependency: lockdep stayed
# enabled through 583 files and 2 GiB of writing and disabled itself
# during the sync that followed. The report named two orders,
#
#   hammer2_write_end -> hammer2_inode_chain_sync   holds h2ip, takes h2ch_inode
#   hammer2_vfs_sync_pmp                            holds h2ch_inode, takes h2ip
#
# and the cause was hammer2_chain_create() clearing a caller's chain
# pointer on the ENOSPC path, which skipped the caller's own release and
# left the chain locked. Eight runs reported the cycle before that fix
# and none has since. doc/history/verification-record.md carries the
# whole account.
#
# The report is read by streaming /dev/kmsg for the whole run, because
# the ring wraps before a fill ends, and it is printed before the
# unmount, because the unmount is where a bad run loses the log.
#
# A lockdep report of any kind fails this script, is captured whole
# past the banner, and names the build that produced it, because the
# two reports the early runs saw were captured as neither.
#
# Nothing here is judged by a process's exit status alone. The unmount
# is judged by whether the filesystem went away, because the unmount
# process is killed on these runs by something outside this script and
# the status alone read for several runs as an unmount that hung.
#
# EXIT 2 IS COULD-NOT-RUN AND IS NEVER A PASS, as in test-fixtures.sh.
set -u
cd "$(dirname "$0")/.." || exit 2

# The mapped write's check, read from the run's output on stdin, with the
# user's threshold when $1 is nonempty. Prints why it fails, or nothing.
# A function so --selftest drives it with outputs no run has to produce.
fault_verdicts() {
	fv_in=$(cat)
	fv_fl=$(printf '%s\n' "$fv_in" | command grep '^probe fault ')
	fv_mx=$(printf '%s\n' "$fv_in" | sed -n 's/^mmap on the full volume exit \([0-9]*\) .*/\1/p')
	# probe fault VERDICT B bytes on the dirty count D, F free, reserve R
	fv_bad=$(printf '%s\n' "$fv_fl" | awk -v u="${1:-}" 'NF {
	    d = $10; sub(",", "", d); t = u ? $14 : int($14 / 2)
	    if ($3 != (($11 - $4 - d < t) ? "refuses" : "admits")) print }')
	fv_last=$(printf '%s\n' "$fv_fl" | tail -1 | awk '{ print $3 }')
	# Each folio of the 128 KiB store is judged once, so a store that
	# completes has admitted folios summing to the whole of it: a gate
	# that judged the first folio and let the rest through unasked
	# would otherwise pass on one admission.
	fv_adm=$(printf '%s\n' "$fv_fl" | awk '$3 == "admits" { s += $4 } END { print s + 0 }')
	# No fault line leaves no last verdict, which no exit matches.
	if [ -n "$fv_bad" ]; then
		echo "a fault verdict is not the reserve's on its own numbers:"
		printf '%s\n' "$fv_bad"
	elif ! { [ "$fv_last" = refuses ] && [ "$fv_mx" = 135 ]; } &&
	    ! { [ "$fv_last" = admits ] && [ "$fv_mx" = 0 ]; }; then
		echo "the mapped write's exit ${fv_mx:-unread} is not its last fault verdict, ${fv_last:-none}:"
		printf '%s\n' "$fv_in" | command grep -e '^mmap on the full volume' -e '^probe fault ' | tail -2
	elif [ "$fv_mx" = 0 ] && [ "$fv_adm" != 131072 ]; then
		echo "the mapped write of 131072 bytes completed with $fv_adm admitted by its faults:"
		printf '%s\n' "$fv_fl" | tail -1
	fi
}

# The shared reserve's check, read from test/hammer2-reserve-share.sh's
# lines on stdin. For each shape it prints "VOID <why>" where the reading
# cannot judge, why it fails, or nothing. A refusal after writeback had
# allocated the first file's blocks came from the free count, so it says
# nothing about the dirty count and is void, not a pass; writeback during
# the second write is the data-sync write the check makes near the line.
multi_verdicts() {
	mv_in=$(cat)
	# Not one line from the arm: it did not run, which says nothing about
	# either shape. One shape with lines and one without still fails.
	printf '%s\n' "$mv_in" | command grep -q '^multi ' || {
		echo "VOID the shared-reserve arm printed no line"; return; }
	for mv_s in cluster pfs; do
		mv_v=$(printf '%s\n' "$mv_in" | command grep -m1 -e "^multi $mv_s VOID" -e '^multi setup VOID')
		mv_r=$(printf '%s\n' "$mv_in" | command grep -m1 "^multi $mv_s RESULT ")
		mv_h=$(printf '%s\n' "$mv_in" | sed -n "s/^multi $mv_s hashes //p")
		if [ -n "$mv_v" ]; then
			echo "VOID $mv_v"; continue
		elif [ -z "$mv_r" ]; then
			echo "the $mv_s shape printed no result"; continue
		fi
		# multi S RESULT margin M free F reserve R X x first B1 E1 second B2 E2 written-before-second W kB
		set -- $mv_r
		# A line cut short leaves the fields below unset, which under
		# set -u ends this function with nothing printed.
		if [ $# -ne 20 ]; then
			echo "VOID the $mv_s result line has $# fields, not 20"
		elif [ "${19}" != 0 ]; then
			echo "VOID the $mv_s window did not hold: ${19} kB written back before the second write"
		elif [ "${14}" != ok ]; then
			echo "VOID the $mv_s shape's first write was refused, so its margin was not the one set"
		else
			[ "${17}" = ok ] &&
			    echo "the $mv_s shape admitted both writes, $((${13} + ${16} - $5)) bytes past root's margin"
			[ "$mv_h" = "2 before, 2 read back, same" ] ||
			    echo "the $mv_s shape's files did not read back as written: ${mv_h:-no hash line}"
		fi
	done
}

# The small files' check, read from the same script's "multi warm",
# "multi map" and "multi grow" lines: one byte put into each of 16,000
# files of 20 KiB on a volume filled to within 48 MiB of twice its
# reserve, by write(2) into a page a read had cached and by a store
# through a shared mapping whose fault reads that page alone, so the
# write fault reads the rest of the block, the mapping first zeroing
# each file past its third page, so the block is written at another
# physical size than it had, and one written past the end
# of each of 8,000 cached files of 60 KiB, which grows the file inside
# its block.
# A page smaller than its block was counted as a page while the media
# gave the block, so the volume accepted rewrites it had no room for and
# the sync after them kept none. A block written at another size took
# media for the old size too, which no count of pages saw, and the sync
# ran out of room the same way. Every rewrite accepted must be on the
# media after a remount, with the sync answering 0 and every other byte
# of every file as it was. A run that refused none never came to the
# reserve and judges nothing. With no line from the script at all, the
# check above has already said so.
small_verdicts() {
	sv_in=$(cat)
	printf '%s\n' "$sv_in" | command grep -q '^multi ' || return 0
	for sv_s in warm map grow; do
		sv_v=$(printf '%s\n' "$sv_in" | command grep -m1 -e "^multi $sv_s VOID" -e '^multi setup VOID')
		sv_r=$(printf '%s\n' "$sv_in" | command grep -m1 "^multi $sv_s RESULT ")
		if [ -n "$sv_v" ]; then
			echo "VOID $sv_v"; continue
		elif [ -z "$sv_r" ]; then
			echo "the $sv_s rewrite printed no result"; continue
		fi
		# multi S RESULT files N over O accepted A refused X kept K unreadable U sync R written-in-loop W kB in T ms rest same|differ
		set -- $sv_r
		if [ $# -ne 25 ]; then
			echo "VOID the $sv_s result line has $# fields, not 25"
		elif [ "${13}" != "$9" ] || [ "${15}" != 0 ] || [ "${25}" != same ] || [ "${17}" != 0 ]; then
			echo "the $sv_s rewrite accepted $9 and the media kept ${13}, ${15} unreadable, the sync answering ${17}, the files' other bytes ${25}"
		elif [ "$9" = 0 ] || [ "${11}" = 0 ]; then
			echo "VOID the $sv_s rewrite accepted $9 and refused ${11}, so the reserve was not what answered"
		fi
	done
}

# The larger folio's check, from the same script's "multi part" line. The
# page cache counts a dirty folio whole, and a byte written into a cached
# folio of 1 MiB needs room for one block, so a refusal judged by the page
# cache's count left up to a MiB a file free and called the volume full.
# What is left above root's line may be the last call's own size and the
# metadata's: 8 MiB. The window is void where the folios were written back,
# or were not counted whole, before the last file was begun.
part_verdicts() {
	pv_in=$(cat)
	printf '%s\n' "$pv_in" | command grep -q '^multi ' || return 0
	pv_v=$(printf '%s\n' "$pv_in" | command grep -m1 -e '^multi part VOID' -e '^multi setup VOID')
	[ -z "$pv_v" ] || { echo "VOID $pv_v"; return 0; }
	# multi part RESULT files N over O changed A dirty D kB written-before W kB last B refused E left L kept K sync R in T ms
	set -- $(printf '%s\n' "$pv_in" | command grep -m1 '^multi part RESULT ')
	if [ $# = 0 ]; then
		echo "the shape of a byte in each larger folio printed no result"
	elif [ $# -ne 28 ]; then
		echo "VOID the part result line has $# fields, not 28"
	elif [ "$9" != "$5" ] || [ "${23}" != "$5" ] || [ "${25}" != 0 ]; then
		echo "a byte in each of $5 larger folios: $9 written, ${23} kept, the sync answering ${25}"
	elif [ "${19}" != 1 ]; then
		echo "VOID the part shape's last file ended with no refusal"
	elif [ "${14}" != 0 ] || [ "${11}" -lt $(($5 * 1000)) ]; then
		echo "VOID the part shape's window: ${11} kB dirty and ${14} kB written before the last file"
	elif [ "${21}" -gt 8388608 ]; then
		echo "the volume answered that it was full with ${21} bytes free above root's line"
	fi
}

# --selftest: the control this script did not have. Every gate in this
# tree carries one; the reproducer did not, and its readings are exactly
# the kind that fail silently. Several have never been observed to take a
# value other than their default, so any of them could have stopped
# matching and every run would still have read clean. Three did stop
# matching: a banner spelled from memory rather than from
# kernel/locking/lockdep.c, a fallback bound to a command that cannot
# fail, and a count taken before the event it counted.
#
# Each reading is checked in BOTH directions against a line the kernel
# really prints: the pattern must match that line, and must not match an
# empty log. The pattern is then required to appear in this file, because
# the remote block is one quoted string and cannot share a variable with
# the host half, so these are copies and copies drift. A pattern edited
# there and not here fails this check rather than going quiet.
# The seek exerciser's note that no HAMMER2_LOCKDEBUG module answered,
# printed by test/hammer2-seek.c and failed below on a LOCKDEBUG run.
H2_SEEK_NOTE='no HAMMER2_LOCKDEBUG module answers'
if [ "${1:-}" = "--selftest" ]; then
	t=$(mktemp -d) || exit 2
	trap 'rm -rf "$t"' EXIT
	sfail=0 nread=0
	# This file without the selftest, so a pattern is looked for where
	# the run uses it and not where this block names it.
	command sed '/^if \[ "${1:-}" = "--selftest" \]; then$/,/^fi$/d' "$0" \
	    > "$t/rest"
	[ -s "$t/rest" ] || {
		echo "enospc: FAIL: the selftest could not separate itself" >&2
		exit 1; }
	check() { # label pattern sample-line
		nread=$((nread + 1))
		printf '%s\n' "$3" > "$t/pos"
		# A log of ordinary lines, not an empty one. Almost any
		# pattern fails to match nothing, so an empty file tests
		# nothing; what matters is that a pattern does not fire on
		# a healthy run's log, which is what this is.
		printf '%s\n' \
		    "6,100,1,-;hammer2: hammer2_vfs_mount: mounted vdb" \
		    "6,101,1,-;hammer2: hammer2_vfs_statfs: 0 blocks free" \
		    "4,102,1,-;EXT4-fs (vda1): mounted filesystem" \
		    "6,103,1,-;systemd: Reached target Local File Systems" \
		    > "$t/neg"
		command grep -q "$2" "$t/pos" || {
			echo "  FAIL  $1: the pattern does not match the line"
			echo "        it is there to read"
			sfail=$((sfail + 1)); }
		if command grep -q "$2" "$t/neg"; then
			echo "  FAIL  $1: the pattern fires on a healthy"
			echo "        run's log, so it cannot report absence"
			sfail=$((sfail + 1))
		fi
		# Searched in the run's half of this file only. A search
		# whose pattern sits in its own command line finds itself,
		# and both the argument below and the sample beside it
		# contain the pattern, so neither a match nor a count of
		# them says anything about the code that runs.
		command grep -qF "$2" "$t/rest" || {
			echo "  FAIL  $1: this pattern is not the one the run"
			echo "        uses; they have drifted apart"
			sfail=$((sfail + 1)); }
		[ "$sfail" -eq 0 ] && echo "  ok    $1"
	}
	check "the cycle count" \
	    "possible circular locking dependency" \
	    "4,1043,34351285,-;WARNING: possible circular locking dependency detected"
	check "a held lock freed" \
	    "held lock freed" \
	    "4,900,1,-;WARNING: held lock freed!"
	check "a lockdep ceiling" \
	    "BUG: MAX_[A-Z_]* too low!" \
	    "4,901,1,-;BUG: MAX_LOCKDEP_KEYS too low!"
	check "an unlock imbalance" \
	    "bad unlock balance" \
	    "4,902,1,-;WARNING: bad unlock balance detected!"
	check "an out of memory kill" \
	    "Out of memory: Killed" \
	    "3,903,1,-;Out of memory: Killed process 2300 (umount)"
	check "the chain dropped under its own lock" \
	    "holds its lock" \
	    "4,904,1,-;hammer2: last drop of inode chain 0000000000000402 while this task holds its lock"
	check "what the module still holds" \
	    "after unmount: .*" \
	    "6,905,1,-;hammer2: hammer2_kill_sb: after unmount: 0 inode, 4 chain, 0 modified, 0 dio still allocated"
	check "a kernel warning" \
	    "cut here" \
	    "6,969,39981586,-;------------[ cut here ]------------"
	check "an allocation the kernel gave up on, which prints no cut-here line" \
	    "page allocation failure" \
	    "4,1213,1207040551,-;sh: page allocation failure: order:4, mode:0x141c4a(GFP_NOFS|__GFP_HIGHMEM|__GFP_MOVABLE|__GFP_WRITE|__GFP_COMP|__GFP_HARDWALL), nodemask=(null),cpuset=3,mems_allowed=0"
	check "a KASAN report, which prints no cut-here line" \
	    "BUG: KASAN: " \
	    "3,1300,1,-;BUG: KASAN: slab-use-after-free in hammer2_chain_drop+0x5e/0x3a0 [hammer2]"
	check "a UBSAN report's own line, printed after its cut-here line" \
	    "UBSAN: " \
	    "3,1301,1,-;UBSAN: shift-out-of-bounds in fs/hammer2/hammer2_chain.c:1234:20"
	check "a kernel fault" \
	    "Oops: " \
	    "4,1073,1,-;Oops: Oops: 0000 [#1] SMP NOPTI"
	check "where it faulted" \
	    "RIP: [0-9]*:[a-zA-Z0-9_]*+0x[0-9a-f]*" \
	    "4,1077,1,-;RIP: 0010:hammer2_flush_core+0x206/0x910 [hammer2]"
	check "a chain on a freed PFS" \
	    "holds freed pmp" \
	    "6,910,1,-;hammer2: hammer2_flush_core: inode chain 0000000000000402/0 holds freed pmp, flags 00144002"
	check "a busy inode" \
	    "Busy inodes after unmount" \
	    "4,906,1,-;VFS: Busy inodes after unmount of vdb (hammer2)"
	check "a held chain" \
	    "sync_pmp entry" \
	    "6,907,1,-;hammer2: __hammer2_dbg_held_chains: sync_pmp entry: chain type 1 key 0000000000000402"
	# The note lives in another file, so the drift check above cannot
	# see it: a reworded note would leave the verdict matching nothing.
	nread=$((nread + 1))
	if command grep -qF "$H2_SEEK_NOTE" test/hammer2-seek.c; then
		echo "  ok    the seek exerciser's no-LOCKDEBUG note"
	else
		echo "  FAIL  test/hammer2-seek.c no longer prints \"$H2_SEEK_NOTE\","
		echo "        so a LOCKDEBUG run skipping its media-only checks passes"
		sfail=$((sfail + 1))
	fi
	# The mapped write's check on an output of each shape, the first three
	# numbers as runs printed them: the two must pass, the rest must fail.
	fcase() { # label pass|fail user output-line...
		nread=$((nread + 1))
		fl=$1 fw=$2 fu=$3; shift 3
		got=$(printf '%s\n' "$@" | fault_verdicts "$fu")
		if { [ "$fw" = pass ] && [ -z "$got" ]; } ||
		    { [ "$fw" = fail ] && [ -n "$got" ]; }; then
			echo "  ok    the mapped-write check, $fl: $fw"
		else
			echo "  FAIL  the mapped-write check should $fw $fl, and read: ${got:-nothing}"
			sfail=$((sfail + 1))
		fi
	}
	m135='mmap on the full volume exit 135 :'
	m0='mmap on the full volume exit 0 : mmap test ok'
	pf='probe fault'
	r='reserve 100243865'
	fcase "a refused fault and its SIGBUS" pass "" "$m135" \
	    "$pf refuses 4096 bytes on the dirty count 0, 50085888 free, $r"
	fcase "pages admitted until the exact count reached the threshold" pass "" "$m135" \
	    "$pf admits 4096 bytes on the dirty count 0, 50151424 free, $r" \
	    "$pf admits 4096 bytes on the dirty count 24576, 50151424 free, $r" \
	    "$pf refuses 4096 bytes on the dirty count 28672, 50151424 free, $r"
	pg="$pf admits 4096 bytes on the dirty count 0, 50184192 free, $r"
	fcase "32 pages admitted within 128K of the threshold" pass "" "$m0" \
	    "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" \
	    "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" \
	    "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" \
	    "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg" "$pg"
	fcase "two 64 KiB folios admitted" pass "" "$m0" \
	    "$pf admits 65536 bytes on the dirty count 0, 50300000 free, $r" \
	    "$pf admits 65536 bytes on the dirty count 0, 50300000 free, $r"
	fcase "a store that completed on one admitted page" fail "" "$m0" "$pg"
	fcase "a mapped write no fault judged" fail "" "$m0"
	fcase "an admission its numbers refuse" fail "" "$m0" \
	    "$pf admits 4096 bytes on the dirty count 0, 50085888 free, $r"
	fcase "a SIGBUS no fault verdict gave" fail "" "$m135" \
	    "$pf admits 4096 bytes on the dirty count 0, 50184192 free, $r"
	fcase "a refusal the exerciser survived" fail "" "$m0" \
	    "$pf refuses 4096 bytes on the dirty count 28672, 50151424 free, $r"
	fcase "a refusal and an exit that is not its SIGBUS" fail "" \
	    'mmap on the full volume exit 1 : msync: Input/output error' \
	    "$pf refuses 4096 bytes on the dirty count 28672, 50151424 free, $r"
	fcase "a user refused above root's threshold" pass 1 "$m135" \
	    "$pf refuses 4096 bytes on the dirty count 0, 60000000 free, $r"
	fcase "root refused above root's threshold" fail "" "$m135" \
	    "$pf refuses 4096 bytes on the dirty count 0, 60000000 free, $r"
	# The shared reserve's check, on lines of the shapes runs printed:
	# pass, fail, or void, which the run reports as COULD-NOT-RUN.
	vcase() { # verdict-function its-name label pass|fail|void output-line...
		nread=$((nread + 1))
		vf=$1 vn=$2 ml=$3 mw=$4; shift 4
		got=$(printf '%s\n' "$@" | $vf)
		case $mw in
		pass) [ -z "$got" ] ;;
		void) [ -n "$got" ] && ! printf '%s\n' "$got" | command grep -qv '^VOID ' ;;
		fail) [ -n "$got" ] && printf '%s\n' "$got" | command grep -qv '^VOID ' ;;
		esac && { echo "  ok    $vn, $ml: $mw"; return; }
		echo "  FAIL  $vn should $mw $ml, and read: ${got:-nothing}"
		sfail=$((sfail + 1))
	}
	mcase() { vcase multi_verdicts "the shared-reserve check" "$@"; }
	scase() { vcase small_verdicts "the small files' check" "$@"; }
	pcase() { vcase part_verdicts "the larger folio's check" "$@"; }
	pcase "a volume filled to root's line" pass \
	    'multi part RESULT files 44 over 54919168 changed 44 dirty 45060 kB written-before 0 kB last 201326592 refused 1 left 1835008 kept 44 sync 0 in 2114 ms'
	pcase "a volume its last sync took below root's line" pass \
	    'multi part RESULT files 44 over 54919168 changed 44 dirty 45060 kB written-before 0 kB last 201326592 refused 1 left -196608 kept 44 sync 0 in 2114 ms'
	pcase "a volume called full with the folios' room free" fail \
	    'multi part RESULT files 44 over 54919168 changed 44 dirty 45060 kB written-before 0 kB last 158334976 refused 1 left 43253760 kept 44 sync 0 in 2114 ms'
	pcase "a changed byte lost" fail \
	    'multi part RESULT files 44 over 54919168 changed 44 dirty 45060 kB written-before 0 kB last 201326592 refused 1 left 1835008 kept 43 sync 0 in 2114 ms'
	pcase "the larger folios written back early" void \
	    'multi part RESULT files 44 over 54919168 changed 44 dirty 45060 kB written-before 45056 kB last 201326592 refused 1 left 1835008 kept 44 sync 0 in 2114 ms'
	pcase "blocks counted and not folios" void \
	    'multi part RESULT files 44 over 54919168 changed 44 dirty 2820 kB written-before 0 kB last 201326592 refused 1 left 1835008 kept 44 sync 0 in 2114 ms'
	pcase "no refusal of the last file" void \
	    'multi part RESULT files 44 over 54919168 changed 44 dirty 45060 kB written-before 0 kB last 201326592 refused 0 left 1835008 kept 44 sync 0 in 2114 ms'
	pcase "a part line cut short" void 'multi part RESULT files 44 over 54919168'
	pcase "no part line beside another shape's" fail 'multi warm VOID remount failed'
	mr='margin 442856244 free 492978176 reserve 100243865 X 267321344 first 267321344 ok'
	ok2='2 before, 2 read back, same'
	cr="multi cluster RESULT $mr second 134021120 ENOSPC written-before-second 0 kB"
	pr="multi pfs RESULT $mr second 133955584 ENOSPC written-before-second 0 kB"
	mcase "both shapes refusing the second write and reading back" pass \
	    "$cr" "multi cluster hashes $ok2" "$pr" "multi pfs hashes $ok2"
	mcase "a cluster admitting both writes" fail \
	    "multi cluster RESULT $mr second 267321344 ok written-before-second 0 kB" \
	    "multi cluster hashes $ok2" "$pr" "multi pfs hashes $ok2"
	mcase "a refused write whose files read back otherwise" fail \
	    "$cr" "multi cluster hashes 2 before, 1 read back, differ" \
	    "$pr" "multi pfs hashes $ok2"
	mcase "a shape with no result" fail "$cr" "multi cluster hashes $ok2"
	mcase "a shape with no hash line" fail "$cr" "$pr" "multi pfs hashes $ok2"
	mcase "an arm that printed no line" void ""
	mcase "a void line beside a full result" void \
	    "multi cluster VOID min_ratio did not take" "$cr" "multi cluster hashes $ok2" \
	    "$pr" "multi pfs hashes $ok2"
	mcase "a result line cut short" void \
	    "multi cluster RESULT margin 442856244 free 492978176 reserve 100243865 X 267321344 first 267321344 ok" \
	    "multi cluster hashes $ok2" "$pr" "multi pfs hashes $ok2"
	mcase "a refusal after writeback ran during the first write" void \
	    "multi cluster RESULT $mr second 173211648 ENOSPC written-before-second 50944 kB" \
	    "multi cluster hashes $ok2" "$pr" "multi pfs hashes $ok2"
	mcase "a margin the fill did not reach" void \
	    "multi cluster VOID margin 520000000 after 30 fill steps, outside 410000000 to 452000000" \
	    "$pr" "multi pfs hashes $ok2"
	mcase "a refused first write" void \
	    "multi cluster RESULT margin 442856244 free 492978176 reserve 100243865 X 267321344 first 65536 ENOSPC second 0 ENOSPC written-before-second 0 kB" \
	    "multi cluster hashes $ok2" "$pr" "multi pfs hashes $ok2"
	# The small files' check, on lines of the two shapes as runs printed
	# them: the changed module's, and the 13,613 the module before it
	# accepted and lost.
	sw='multi warm RESULT files 16000 over 54919168 accepted 3726 refused 12274 kept 3726 unreadable 0 sync 0 written-in-loop 118400 kB in 2114 ms rest same'
	sm='multi map RESULT files 16000 over 54984704 accepted 6272 refused 9728 kept 6272 unreadable 0 sync 0 written-in-loop 200192 kB in 1871 ms rest same'
	sg='multi grow RESULT files 8000 over 54853632 accepted 1840 refused 6160 kept 1840 unreadable 0 sync 0 written-in-loop 117760 kB in 3302 ms rest same'
	scase "every shape refused in part and kept whole" pass "$sw" "$sm" "$sg"
	scase "rewrites accepted and none kept" fail \
	    'multi warm RESULT files 16000 over 54919168 accepted 13613 refused 2387 kept 0 unreadable 0 sync 1 written-in-loop 53632 kB in 1630 ms rest same' "$sm" "$sg"
	scase "grown files accepted whole and none kept" fail "$sw" "$sm" \
	    'multi grow RESULT files 8000 over 54853632 accepted 8000 refused 0 kept 0 unreadable 0 sync 1 written-in-loop 0 kB in 1630 ms rest same'
	scase "every rewrite kept and a sync that failed" fail \
	    'multi warm RESULT files 16000 over 54919168 accepted 3726 refused 12274 kept 3726 unreadable 0 sync 1 written-in-loop 118400 kB in 2114 ms rest same' "$sm" "$sg"
	scase "a file that does not read back" fail "$sw" \
	    'multi map RESULT files 16000 over 54984704 accepted 6272 refused 9728 kept 6272 unreadable 3 sync 0 written-in-loop 200192 kB in 1871 ms rest same' "$sg"
	scase "more accepted than kept behind a sync that answered 0" fail "$sw" \
	    'multi map RESULT files 16000 over 54984704 accepted 6272 refused 9728 kept 6100 unreadable 0 sync 0 written-in-loop 200192 kB in 1871 ms rest same' "$sg"
	scase "every rewrite kept and other bytes of the files changed" fail "$sw" \
	    'multi map RESULT files 16000 over 54984704 accepted 6272 refused 9728 kept 6272 unreadable 0 sync 0 written-in-loop 200192 kB in 1871 ms rest differ' "$sg"
	scase "a shape with no result" fail "$sw" "$sm"
	scase "no rewrite refused" void "$sw" \
	    'multi map RESULT files 16000 over 54984704 accepted 16000 refused 0 kept 16000 unreadable 0 sync 0 written-in-loop 0 kB in 1502 ms rest same' "$sg"
	scase "no rewrite accepted" void "$sw" \
	    'multi map RESULT files 16000 over 54984704 accepted 0 refused 16000 kept 0 unreadable 0 sync 0 written-in-loop 0 kB in 1502 ms rest same' "$sg"
	scase "a volume the guest never showed" void 'multi setup VOID no disk with serial h2share-d'
	scase "a fill that missed the line" void \
	    'multi warm VOID 16000 files, 0 holding the byte already, 90000000 bytes above twice the reserve after 30 fill steps' "$sm" "$sg"
	scase "a result line cut short" void \
	    'multi warm RESULT files 16000 over 54919168 accepted 3726 refused' "$sm" "$sg"
	scase "no line at all, which the shared-reserve check voids" pass ""
	[ "$nread" -gt 0 ] || {
		echo "enospc: FAIL: the selftest checked no reading at all" >&2
		exit 1; }
	echo "enospc: selftest, $nread reading(s), $sfail failure(s)"
	[ "$sfail" -eq 0 ]
	exit $?
fi

# H2_REPEAT=n runs the whole thing n times and tallies the outcomes.
# Every defect this reproducer has found was intermittent, one fill in
# eight or in thirty-three, so a single run is the wrong instrument for
# a rate and answers only about itself. A wedged
# guest also costs the NEXT run, which is COULD-NOT-RUN rather than a
# result, so each iteration resets the guest rather than inheriting
# whatever the last one left. Nothing is summed that was not counted:
# the tally asserts it saw as many outcomes as it ran.
repeat=${H2_REPEAT:-1}
case $repeat in
''|*[!0-9]*) echo "enospc: COULD-NOT-RUN: H2_REPEAT is not a number" >&2; exit 2 ;;
esac
if [ "$repeat" -gt 1 ]; then
	GUEST=${H2_GUEST:-artix-s6-kde}
	VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
	pass=0; failed=0; cnr=0; seen=0; i=1
	# Each run's whole output is kept. The first version reused one
	# temporary file, so every question the tally did not already answer
	# cost another batch to ask: the logs that would have said whether
	# the failing runs were the ones whose unmount was killed had been
	# overwritten by the runs that followed them.
	logdir=${H2_LOGDIR:-$(mktemp -d)} || exit 2
	mkdir -p "$logdir" || exit 2
	# Each iteration re-reads this file, so an edit made while a batch
	# is running changes the runs after it, and a half-written file
	# gives them a syntax error scored as a driver failure. That
	# happened: two runs of a six-run batch were lost to it. The
	# checksum is taken once and re-checked every iteration, so the
	# batch refuses rather than reporting on code nobody chose to run.
	sum0=$(sha256sum < "$0") || exit 2
	while [ "$i" -le "$repeat" ]; do
		$VIRSH destroy "$GUEST" >/dev/null 2>&1
		sleep 6
		$VIRSH start "$GUEST" >/dev/null 2>&1
		sumn=$(sha256sum < "$0")
		[ "$sumn" = "$sum0" ] || {
			echo "enospc: COULD-NOT-RUN: this script changed while the" >&2
			echo "          batch was running, so the runs after the" >&2
			echo "          change would not be the run that started" >&2
			exit 2; }
		log=$logdir/run-$i.log
		H2_REPEAT=1 sh "$0" > "$log" 2>&1
		st=$?
		seen=$((seen + 1))
		case $st in
		0) pass=$((pass + 1)); verdict=pass ;;
		2) cnr=$((cnr + 1)); verdict=could-not-run ;;
		*) failed=$((failed + 1)); verdict=fail ;;
		esac
		echo "run $i: $verdict"
		# The readings that separate the two open defects from each
		# other, printed per run so the tally is not the only record.
		command sed -n "s/^  \(locks after sync [0-9]*\)$/      \1/p;\
		    s/^  \(files written [0-9]*\)$/      \1/p;\
		    s/^  \(built from .*\)$/      \1/p;\
		    s/^  \(files intact .*\)$/      \1/p;\
		    s/^  \(blocks available after sync [0-9]*\)$/      \1/p;\
		    s/^  \(blocks free after sync [0-9]*\)$/      \1/p;\
		    s/^  \(allocated .* sync .*\)$/      \1/p;\
		    s/^  \(refusal .*\)$/      \1/p;\
		    s/^  \(data blocks rewritten .*\)$/      \1/p;\
		    s/^  \(block folios refused .*\)$/      \1/p;\
		    s/^  \(fsync of the last file returned .*\)$/      \1/p;\
		    s/^  \(syncfs returned .*\)$/      \1/p;\
		    s/^  \(write of 128K on the full volume .*\)$/      \1/p;\
		    s/^  \(mmap on the full volume .*\)$/      \1/p;\
		    s/^  \(probe .*\)$/      \1/p;\
		    s/^  \(user write after the sync .*\)$/      \1/p;\
		    s/^  \(root write after the sync .*\)$/      \1/p;\
		    s/^  \(after-sync .*\)$/      \1/p;\
		    s/^  \(exact-sum admissions [0-9]*\)$/      \1/p;\
		    s/^  \(last exact-sum .*\)$/      \1/p;\
		    s/^  \(cycles [0-9]*\)$/      \1/p;\
		    s/^  \(drop-with-lock warns [0-9]*\)$/      \1/p;\
		    s/^  \(oops [0-9]*\)$/      \1/p;\
		    s/^  \(kernel warnings .*\)$/      \1/p;\
		    s/^  \(module faults .*\)$/      \1/p;\
		    s/^  \(faulted in .*\)$/      \1/p;\
		    s/^  \(still mounted [0-9]*\)$/      \1/p;\
		    s/^  \(umount [0-9]*\)$/      \1/p;\
		    s/^  \(umount left at .*\)$/      \1/p;\
		    s/^  \(module refs .*\)$/      \1/p;\
		    s/^  \(outstanding .*\)$/      \1/p;\
		    s/^  \(busy inodes [0-9]*\)$/      \1/p;\
		    s/^  \(rmmod [0-9]*\)$/      \1/p;\
		    s/^  \(shutdown-reason .*\)$/      \1/p" "$log"
		command grep "^  FAIL" "$log" | command sed "s/^  /      /"
		i=$((i + 1))
	done
	echo "enospc: $seen run(s), $pass pass, $failed fail, $cnr could-not-run"
	echo "enospc: the runs are kept in $logdir"
	[ "$seen" -eq "$repeat" ] || {
		echo "enospc: FAIL: ran $repeat but tallied $seen" >&2; exit 1; }
	# A failure outranks a run that could not judge, and a batch with
	# none of either passes; could-not-run alone is 2, never a failure.
	[ "$failed" -eq 0 ] || exit 1
	[ "$cnr" -eq 0 ] || exit 2
	exit 0
fi

# The control runs on every run, not when someone remembers it. It costs
# a fraction of a second, and a reading that has silently stopped
# matching is the failure mode this whole script has actually had.
sh "$0" --selftest > /dev/null 2>&1 || {
	echo "enospc: COULD-NOT-RUN: a reading no longer matches the line" >&2
	echo "          it reads, so this run could report clean by not" >&2
	echo "          seeing. Run: sh script/test-enospc.sh --selftest" >&2
	exit 2; }

FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
IMG=$FIXDIR/enospc.img
SIZE=${H2_ENOSPC_SIZE:-2G}
LABEL=ENOSPC
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
# A tree below the floor cannot build the module, which is a fact about
# the tree: the default KDIR is the host's kernel and the host is not
# the guest. Read from where the floor is enforced, as test-fixtures.sh
# reads it, so that a push from such a host reports this gate as not
# run rather than as failed.
[ -f "$KDIR/Makefile" ] || {
	echo "enospc: COULD-NOT-RUN: KDIR=$KDIR is not a kernel build tree" >&2
	exit 2; }
floor=$(sed -n 's/^#define LINUX_HAMMER2_FLOOR[[:space:]]*KERNEL_VERSION(\([0-9]*\), \([0-9]*\), .*/\1.\2/p' src/sys/fs/hammer2/hammer2_os.h)
kver=$(make -s -C "$KDIR" kernelversion 2>/dev/null)
[ -n "$floor" ] && [ -n "$kver" ] || {
	echo "enospc: COULD-NOT-RUN: could not read the floor or the KDIR release" >&2
	exit 2; }
if [ "$(printf '%s\n%s\n' "$floor" "$kver" | sort -V | head -1)" != "$floor" ]; then
	echo "enospc: COULD-NOT-RUN: KDIR=$KDIR is $kver, below the $floor floor;" >&2
	echo "        point KDIR at the guest's kernel tree" >&2
	exit 2
fi
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2")}

[ -x "$NEWFS" ] || { echo "enospc: COULD-NOT-RUN: no newfs_hammer2 at $NEWFS" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "enospc: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
command -v ssh >/dev/null 2>&1 || { echo "enospc: COULD-NOT-RUN: no ssh" >&2; exit 2; }

# H2_LOCKDEBUG=1 builds the module with hammer2_dbg_held_chains() live and
# summarizes what it printed. It exists so a run can ask which chain locks
# the sync task holds without a hand-edited copy of this script, which is
# how the question was asked five times while chasing this defect and how
# one of those runs ended up executing in the wrong directory.
lockdebug=${H2_LOCKDEBUG:-0}
if [ "$lockdebug" = 1 ]; then
	make -s clean >/dev/null 2>&1
	HAMMER2_LOCKDEBUG=1 make KDIR="$KDIR" >/dev/null 2>&1 || {
		echo "enospc: FAIL: no build with HAMMER2_LOCKDEBUG"; exit 1; }
else
	make KDIR="$KDIR" >/dev/null 2>&1 || {
		echo "enospc: FAIL: the module does not build against $KDIR"; exit 1; }
fi
KO=${H2_KO:-src/sys/fs/hammer2/hammer2.ko}	# H2_KO: a module built elsewhere, the control
# What the module was built from, printed with the readings: a sighting
# on a run that cannot be tied to a source state cannot be dated against
# a fix, and one was not.
built=$(git rev-parse --short HEAD 2>/dev/null || echo unknown)
[ -z "$(git status --porcelain -- src 2>/dev/null)" ] || built="$built-dirty"; [ -z "${H2_KO:-}" ] || built="given $H2_KO"
[ -f "$KO" ] || { echo "enospc: FAIL: $KO was not produced"; exit 1; }

rm -f "$IMG"
truncate -s "$SIZE" "$IMG" || exit 2
"$NEWFS" -L "$LABEL" "$IMG" >/dev/null 2>&1 || {
	echo "enospc: COULD-NOT-RUN: newfs_hammer2 failed" >&2; exit 2; }
# The shared reserve's six volumes, read by test/hammer2-reserve-share.sh
# after the fill: two for a cluster mastered on both, one for two PFS,
# three for the small files. Fixed at 2 GiB whatever H2_ENOSPC_SIZE says,
# since its margins are.
for v in a b c d e f; do
	rm -f "$FIXDIR/enospc-share-$v.img"
	truncate -s 2G "$FIXDIR/enospc-share-$v.img" &&
	    "$NEWFS" -L ROOT "$FIXDIR/enospc-share-$v.img" >/dev/null 2>&1 || {
		echo "enospc: COULD-NOT-RUN: newfs_hammer2 failed on a shared-reserve volume" >&2; exit 2; }
done

# A guest that answers ssh is usable whatever the domain says. One that is
# listed running and does not answer is either booting, which a batch
# reset or another script leaves it doing, or shutting down; waiting tells
# them apart, because the first answers within the wait and the second
# turns to shut off inside it and can then be started. Only a guest that
# stays listed running and silent for the whole wait is given up on.
started=no
# A guest this script started is shut down on every exit, not only the last
# line: a COULD-NOT-RUN after the start left it running for the next script
# to refuse.
# The disks are detached on every exit too, so an early one does not leave
# them on a guest this script did not start.
trap 'for d in vdb vdc vdd vde vdf vdg vdh; do $VIRSH detach-disk "$GUEST" $d >/dev/null 2>&1; done
	[ "$started" = yes ] && $VIRSH shutdown "$GUEST" >/dev/null 2>&1' EXIT
# The wait is five minutes, which is what a boot takes and also what a guest
# that is up but wedged costs a caller who meant only to check the tree: the
# pre-push hook runs this gate, so that wait is paid on every push, and two
# such gates push the push itself past the life of the connection. H2_GUEST_WAIT
# is the number of five-second rounds to wait and defaults to sixty, so a caller
# that has already established the guest is silent spends seconds, not minutes.
# It bounds waiting, never the check.
guest_wait=${H2_GUEST_WAIT:-60}
case $guest_wait in
''|*[!0-9]*) echo "enospc: COULD-NOT-RUN: H2_GUEST_WAIT is not a number" >&2; exit 2 ;;
esac
i=0
while [ "$i" -lt "$guest_wait" ]; do
	ssh -o ConnectTimeout=4 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null && break
	state=$($VIRSH domstate "$GUEST" 2>/dev/null) || { echo "enospc: COULD-NOT-RUN: no guest $GUEST" >&2; exit 2; }
	if [ "$state" != "running" ]; then
		[ "${H2_FIXTURE_START:-0}" = 1 ] || {
			echo "enospc: COULD-NOT-RUN: $GUEST is $state; set H2_FIXTURE_START=1 to start it" >&2; exit 2; }
		$VIRSH start "$GUEST" >/dev/null 2>&1 || { echo "enospc: COULD-NOT-RUN: $GUEST would not start" >&2; exit 2; }
		started=yes
	fi
	sleep 5
	i=$((i + 1))
done
[ "$i" -lt "$guest_wait" ] || {
	echo "enospc: COULD-NOT-RUN: $GUEST did not answer ssh in $((guest_wait * 5))s; it is listed $state, host load $(cut -d" " -f1-3 /proc/loadavg)" >&2
	# What the silent guest is doing, read from outside before the trap
	# shuts it down: the instruction pointer of every vCPU, its disk I/O
	# over three seconds, and whether the guest agent still answers.
	# Twice a guest listed running never answered, and both times the
	# only reading left was the host's load.
	if [ "$state" = running ]; then
		$VIRSH qemu-monitor-command "$GUEST" --hmp 'info registers -a' 2>/dev/null |
		    command grep -o 'RIP=[0-9a-f]*' | tr '\n' ' ' | sed 's/^/          vcpu /' >&2; echo >&2
		b0=$($VIRSH domblkstat "$GUEST" vda 2>/dev/null | awk '/rd_req|wr_req/{s+=$3} END{print s+0}')
		sleep 3
		b1=$($VIRSH domblkstat "$GUEST" vda 2>/dev/null | awk '/rd_req|wr_req/{s+=$3} END{print s+0}')
		echo "          vda requests in 3 s: $((b1 - b0))" >&2
		if $VIRSH qemu-agent-command "$GUEST" '{"execute":"guest-ping"}' >/dev/null 2>&1; then
			echo "          guest agent answers" >&2
		else
			echo "          guest agent silent" >&2
		fi
	fi
	exit 2; }

guest_rel=$(ssh "$GUEST_SSH" 'uname -r' 2>/dev/null)
ko_rel=$(modinfo -F vermagic "$KO" 2>/dev/null | awk '{print $1}')
if [ "$guest_rel" != "$ko_rel" ]; then
	echo "enospc: COULD-NOT-RUN: the module is for $ko_rel and $GUEST runs $guest_rel" >&2
	exit 2
fi
# The lockdep readings below are the instrument's control, and a kernel
# built without lockdep has no /proc/lockdep_stats: h2release-7.3 read
# as two failures after a full fill. Status 1 is the file absent; any
# other nonzero is ssh's and says nothing about the kernel.
ssh "$GUEST_SSH" 'test -e /proc/lockdep_stats' 2>/dev/null; s=$?
if [ "$s" != 0 ]; then
	if [ "$s" = 1 ]; then
		echo "enospc: COULD-NOT-RUN: $guest_rel has no lockdep; boot h2debug-7.4" >&2
	else
		echo "enospc: COULD-NOT-RUN: could not ask $GUEST for lockdep, ssh status $s" >&2
	fi
	exit 2
fi

$VIRSH attach-disk "$GUEST" "$IMG" vdb --targetbus virtio --serial h2enospc >/dev/null 2>&1 || {
	echo "enospc: COULD-NOT-RUN: could not attach $IMG" >&2; exit 2; }
for v in c:a d:b e:c f:d g:e h:f; do
	$VIRSH attach-disk "$GUEST" "$FIXDIR/enospc-share-${v#*:}.img" "vd${v%:*}" --targetbus virtio --serial "h2share-${v#*:}" >/dev/null 2>&1 || {
		echo "enospc: COULD-NOT-RUN: could not attach a shared-reserve volume as vd${v%:*}" >&2; exit 2; }
done
scp -q -o ConnectTimeout=5 test/hammer2-reserve-share.sh "$GUEST_SSH:/tmp/h2share.sh" >/dev/null 2>&1 || {
	echo "enospc: COULD-NOT-RUN: could not copy the shared-reserve script to the guest" >&2; exit 2; }
# A hot-added disk appears in the guest when its probe finishes, which on
# the KASAN build came after the mount below had already looked for it,
# and the guest names the four in the order their probes finish, not the
# order they were attached: on KASAN vdb was a shared-reserve volume. So
# each is attached with a serial and found by it.
i=0
until ssh "$GUEST_SSH" 'for s in h2enospc h2share-a h2share-b h2share-c h2share-d h2share-e h2share-f; do test -b /dev/disk/by-id/virtio-$s || exit 1; done' 2>/dev/null; do
	i=$((i + 1))
	[ "$i" -lt 30 ] || {
		echo "enospc: COULD-NOT-RUN: $GUEST did not show the seven attached disks in 60 s" >&2; exit 2; }
	sleep 2
done
# The mapped-write probe: a shared writable mapping written and synced
# on the full volume, from test/hammer2-mmap-exercise.c, so what a
# writer that never calls write(2) is told is a reading. Static, since
# the guest's libc is not this machine's.
cc -static -O2 -o /tmp/h2mmaptest.$$ test/hammer2-mmap-exercise.c 2>/dev/null || {
	echo "enospc: COULD-NOT-RUN: the mmap exerciser did not compile" >&2; exit 2; }
scp -q -o ConnectTimeout=5 "$KO" "$GUEST_SSH:/tmp/h2.ko" >/dev/null 2>&1
scp -q -o ConnectTimeout=5 script/kmsg-stream.sh "$GUEST_SSH:/tmp/kmsg-stream.sh" >/dev/null 2>&1
scp -q -o ConnectTimeout=5 /tmp/h2mmaptest.$$ "$GUEST_SSH:/tmp/h2mmaptest" >/dev/null 2>&1
rm -f /tmp/h2mmaptest.$$

# The seek exerciser, from test/hammer2-seek.c, on the same terms: built
# here, copied statically. SEEK_DATA and SEEK_HOLE are the one read-path
# facility whose failure is a wrong ANSWER rather than a refusal. A
# filesystem with no ->llseek of its own is answered by
# generic_file_llseek(), which treats the whole file as data, so
# SEEK_HOLE reports end-of-file for a file that is mostly hole and a
# sparse file copied with cp --sparse=always or archived with tar -S
# comes out dense and looks correct. It runs on this gate's read-write
# volume because it has to write the file whose holes it asks about,
# which the read-only fixture gate cannot host.
cc -static -O2 -o /tmp/h2seekt.$$ test/hammer2-seek.c 2>/dev/null || {
	echo "enospc: COULD-NOT-RUN: the seek exerciser did not compile" >&2; exit 2; }
scp -q -o ConnectTimeout=5 /tmp/h2seekt.$$ "$GUEST_SSH:/tmp/h2seek" >/dev/null 2>&1
rm -f /tmp/h2seekt.$$

# The dedup exerciser, from test/hammer2-dedup.c, on the same terms.
# Deduplication is on by default (hammer2_dedup_enable is 1) and the write
# path asks hammer2_dedup_lookup() before allocating every data block, so a
# second copy of a block should point at the first one's media rather than
# take fresh media. Nothing had ever written a duplicate block here, and
# throughput.sh draws fresh data every pass precisely so a run cannot read
# as a dedup hit. It measures free blocks from statfs, which needs no debug
# hook, and it runs on this gate's read-write volume.
cc -static -O2 -o /tmp/h2dedupt.$$ test/hammer2-dedup.c 2>/dev/null || {
	echo "enospc: COULD-NOT-RUN: the dedup exerciser did not compile" >&2; exit 2; }
scp -q -o ConnectTimeout=5 /tmp/h2dedupt.$$ "$GUEST_SSH:/tmp/h2dedup" >/dev/null 2>&1
rm -f /tmp/h2dedupt.$$

# The fallocate exerciser, from test/hammer2-fallocate.c, on the same
# terms.  ->fallocate is the operation the readiness audit called the
# largest real gap: an installer and a package manager both expect it, and
# before it landed every call fell through to the kernel's default and
# returned EOPNOTSUPP.  It writes the file it punches and needs the room to
# write it, so it runs here and not on the filled volume, and it takes the
# filesystem's own block size from statvfs so the punch it makes is one
# whole block on whatever it is pointed at.  On this gate's volume that is
# the port; the reference-control table names tmpfs and btrfs for the
# refusal each reports against the port's answer.
cc -static -O2 -o /tmp/h2falloct.$$ test/hammer2-fallocate.c 2>/dev/null || {
	echo "enospc: COULD-NOT-RUN: the fallocate exerciser did not compile" >&2; exit 2; }
scp -q -o ConnectTimeout=5 /tmp/h2falloct.$$ "$GUEST_SSH:/tmp/h2falloc" >/dev/null 2>&1
rm -f /tmp/h2falloct.$$

# The fiemap and freeze exerciser, from test/hammer2-fiemap.c.  Its two
# subjects had their counts published and no instrument in the tree
# running them, which is the failure mode this wiring exists to close:
# `test-inventory.sh` knows a file is NAMED, never that anything runs it.
cc -static -O2 -o /tmp/h2fiemapt.$$ test/hammer2-fiemap.c 2>/dev/null || {
	echo "enospc: COULD-NOT-RUN: the fiemap exerciser did not compile" >&2; exit 2; }
scp -q -o ConnectTimeout=5 /tmp/h2fiemapt.$$ "$GUEST_SSH:/tmp/h2fiemap" >/dev/null 2>&1
rm -f /tmp/h2fiemapt.$$

# The file-handle exerciser, from test/hammer2-fh.c, on the same terms.
# name_to_handle_at(2) is ->encode_fh and open_by_handle_at(2) is
# ->fh_to_dentry and, for a directory, the reconnect path that calls
# ->get_parent, so this drives the whole export_operations table with no
# nfsd.  It writes, unlinks and renames its own files in a subdirectory it
# makes and removes, so it needs the room the fill takes away and it leaves
# the volume as it found it.
cc -static -O2 -o /tmp/h2fht.$$ test/hammer2-fh.c 2>/dev/null || {
	echo "enospc: COULD-NOT-RUN: the file-handle exerciser did not compile" >&2; exit 2; }
scp -q -o ConnectTimeout=5 /tmp/h2fht.$$ "$GUEST_SSH:/tmp/h2fh" >/dev/null 2>&1
rm -f /tmp/h2fht.$$

# The unmount is given a bound, because the defect this script exists for
# hangs it: without one the ssh never returns and the run reads as a
# machine that went away rather than as the failure it is.
ssh "$GUEST_SSH" "echo ${H2_ENOSPC_FILES:-8000} > /tmp/h2cap; echo 'dyndbg=+p ${H2_ENOSPC_MODARGS:-}' > /tmp/h2modargs; rm -f /tmp/h2user${H2_ENOSPC_USER:+; touch /tmp/h2user}" 2>/dev/null
out=$(ssh "$GUEST_SSH" '
	rmmod hammer2 2>/dev/null
	# The ring wraps before a fill run ends, so the report is streamed
	# out of /dev/kmsg from before the module is loaded rather than read
	# back with dmesg afterwards. Everything derived from it is printed
	# BEFORE the unmount, because a bad unmount is where the evidence is
	# lost. The capture itself runs on across the unmount.
	# A capture this script started is stopped on EVERY way out of the
	# block, not only at the end. The early exits below (insmod, mount)
	# returned without it, and the orphan kept writing to /tmp/kmsg.log
	# at its own file offset after the next run truncated the file: the
	# next run read a file holding NULs and two replays of the ring, the
	# marker grep took it for binary, and the run reported COULD-NOT-RUN.
	# A capture from an earlier run of this script is stopped first, by
	# the file it writes, since nothing else on the guest writes there.
	for p in $(pgrep -x cat); do
		[ "$(readlink /proc/$p/fd/1 2>/dev/null)" = /tmp/kmsg.log ] &&
		    kill "$p" 2>/dev/null
	done
	sh /tmp/kmsg-stream.sh --stop
	trap "kill \$kpid 2>/dev/null" EXIT
	: > /tmp/kmsg.log
	# The reader is kmsg-stream.sh. A bare cat of /dev/kmsg stops at the
	# first record the ring overwrote before it was read, and nothing in
	# the capture said so; this one says so in the stream, and its --end
	# below prints whether the stream is whole. It writes each line as it
	# arrives, since a line the kernel prints during the unmount must not
	# sit in a buffer when this script greps for it, and it starts at a
	# marker of its own, so the counts no longer read the earlier runs
	# a fresh read of the ring replays.
	sh /tmp/kmsg-stream.sh --start > /tmp/kmsg.log 2>&1 &
	kpid=$!
	sh /tmp/kmsg-stream.sh --started /tmp/kmsg.log
	kl() { sh /tmp/kmsg-stream.sh --read /tmp/kmsg.log; }	# every read waits for the reader first
	echo "kmsg capture unbuffered"
	# A boundary this run writes itself. A fresh read of /dev/kmsg replays
	# the whole retained ring, so the capture opens on every earlier run in
	# this boot, and the taint line the counts below once anchored on is
	# printed once per boot and not again by a later insmod: on every run
	# after the first the anchor matched nothing and the counts silently
	# ran from the start of the ring. A token unique to this run cannot be
	# replayed from another.
	mark="h2enospc-run-$$-$(date +%s%N)"
	echo "$mark" > /dev/kmsg
	echo "$mark" > /tmp/h2mark
	insmod /tmp/h2.ko $(cat /tmp/h2modargs) || { echo "SETUP insmod failed"; exit 0; }
	echo "module io_buf_only $(cat /sys/module/hammer2/parameters/io_buf_only)"
	mkdir -p /mnt/h2enospc
	dv=$(readlink -f /dev/disk/by-id/virtio-h2enospc); dn=${dv##*/}
	[ -b "$dv" ] || { echo "SETUP no device with serial h2enospc"; exit 0; }
	mount -t hammer2 $dv@ENOSPC /mnt/h2enospc ||
	    { echo "SETUP mount failed"; exit 0; }
	echo "locks after mount $(sed -n "s/^ *debug_locks: *//p" /proc/lockdep_stats)"
	# The seek exerciser, on the volume with room. It has to write the
	# file whose holes it asks about, so it cannot run on the filled
	# volume below and cannot run on a fixture image, which this tree
	# attaches read-only because the fixture is the claim. Seeking on a
	# full volume would test nothing: the file could not be created.
	# Its own file is removed on every path, so it leaves the volume as
	# it found it and the fill below measures the same thing it did
	# before.
	# The exerciser prints its own counts, prefixed, so this side does
	# no quoting: a quote inside this single-quoted ssh command ends the
	# string early and hands the rest of the block to the host. The
	# lines go out as they are and the host counts them.
	$as /tmp/h2seek /mnt/h2enospc/.h2seek 2>&1 | sed -n /seek-/p
	$as rm -f /mnt/h2enospc/.h2seek >/dev/null 2>&1
	# The dedup exerciser, before the fill: it writes two files and needs
	# the room to write them, and the fill is what takes the room away.
	# It unlinks what it made, so the fill below measures what it did.
	$as /tmp/h2dedup /mnt/h2enospc 2>&1 | sed -n /dedup-/p
	# The fallocate exerciser, also before the fill: it writes a 1 MiB
	# file and punches a block out of it, which needs the room the fill
	# takes away.  It unlinks its file, so the fill below measures what
	# it did.
	$as /tmp/h2falloc /mnt/h2enospc 2>&1 | sed -n /falloc-/p
	# The fiemap and freeze exerciser, from test/hammer2-fiemap.c, on the
	# same terms.  ->fiemap and ->freeze_fs/->unfreeze_fs both landed
	# together and neither had a gate until this line: the counts were in
	# the changelog and the readiness audit with nothing to reproduce
	# them.  It opens a hole in a file it writes, reads the map back,
	# freezes the volume across a write from a child and thaws from the
	# parent, so it needs the room the fill takes away and it unlinks its
	# file before the fill measures what it did.
	$as /tmp/h2fiemap /mnt/h2enospc 2>&1 | sed -n /fiemap-/p
	# The file-handle exerciser, from test/hammer2-fh.c, on the same
	# terms.  name_to_handle_at(2) calls ->encode_fh and
	# open_by_handle_at(2) calls ->fh_to_dentry and, for a directory, the
	# reconnect path that calls ->get_parent, so this is the whole
	# export_operations table driven with no nfsd.  It cannot run as
	# `nobody`: open_by_handle_at(2) requires CAP_DAC_READ_SEARCH, so it
	# is run as root whatever $as is, and it needs the room the fill
	# takes away.  It makes a directory, puts its files in it and removes
	# the directory at the end, so the fill measures what it did.
	/tmp/h2fh /mnt/h2enospc/.h2fh 2>&1 | sed -n /fh-/p
	rm -rf /mnt/h2enospc/.h2fh >/dev/null 2>&1
	# A read-only remount with the folios of a mapping dirty. A write fault
	# dirties a folio through filemap_page_mkwrite(), whose call of
	# file_update_time() puts the inode on the sync queue through
	# ->update_time, so the PFS sync in the remount writes it; a fault that
	# read the time unchanged would not, and sync_filesystem() in the
	# remount covers that one. The probe reads the first path, so it guards the
	# queueing and not the sync_filesystem() call, which no run here has
	# shown to be needed.
	# The file is made and synced first, so its inode is clean and on no
	# queue when the mapping dirties it; made by truncate alone, it would
	# be queued and the sync in the remount would write its folios, a pass
	# that tests nothing. The reading is the completed writes of the
	# device after the remount, across a window in which the flusher, told to
	# expire and wake every second, writes whatever is still dirty.
	# The window is first read with no remount, on a second file
	# dirtied the same way: the flusher must write it there, or a zero
	# below says only that the window cannot see a write.
	truncate -s 128K /mnt/h2enospc/romap /mnt/h2enospc/romapc; sync
	exp=$(cat /proc/sys/vm/dirty_expire_centisecs)
	wbi=$(cat /proc/sys/vm/dirty_writeback_centisecs)
	/tmp/h2mmaptest /mnt/h2enospc/romapc nosync 2>&1 | tail -1
	w1=$(awk "{print \$5}" /sys/block/$dn/stat)
	echo 100 > /proc/sys/vm/dirty_expire_centisecs
	echo 100 > /proc/sys/vm/dirty_writeback_centisecs
	sleep 5
	w2=$(awk "{print \$5}" /sys/block/$dn/stat)
	echo $exp > /proc/sys/vm/dirty_expire_centisecs
	echo $wbi > /proc/sys/vm/dirty_writeback_centisecs
	echo "romap control writes with no remount $((w2 - w1))"
	/tmp/h2mmaptest /mnt/h2enospc/romap nosync 2>&1 | tail -1
	mount -o remount,ro /mnt/h2enospc; echo "romap remount ro exit $?"
	w1=$(awk "{print \$5}" /sys/block/$dn/stat)
	echo 100 > /proc/sys/vm/dirty_expire_centisecs
	echo 100 > /proc/sys/vm/dirty_writeback_centisecs
	sleep 5
	w2=$(awk "{print \$5}" /sys/block/$dn/stat)
	echo $exp > /proc/sys/vm/dirty_expire_centisecs
	echo $wbi > /proc/sys/vm/dirty_writeback_centisecs
	echo "romap writes after the remount $((w2 - w1))"
	mount -o remount,rw /mnt/h2enospc; echo "romap remount rw exit $?"
	rm -f /mnt/h2enospc/romap /mnt/h2enospc/romapc
	# The population this script claims is "the volume filled", and a
	# bare break on a failed dd cannot tell ENOSPC from a wedged mount,
	# a read-only remount or an I/O error. Every check below would then
	# describe a volume that never filled. Keep the reason dd gave and
	# read the free space afterwards, and let the host assert both.
	# The file for the mapped-write probe, made and sized while there is room,
	# so that after the fill the write fault is the first thing asked.
	truncate -s 128K /mnt/h2enospc/mapped
	# The file for the write(2) control beside it, made now for the same
	# reason: after the fill, write(2) into it meets only the write path.
	: > /mnt/h2enospc/written
	# The reserve refuses a user at twice the free space it refuses root
	# at. Under H2_ENOSPC_USER the fill and both probes run as nobody,
	# and the reading that separates the two thresholds is taken in
	# every mode below: one root write after the refusal.
	as=
	if [ -f /tmp/h2user ]; then
		as="setpriv --reuid=65534 --regid=65534 --clear-groups"
		chown 65534:65534 /mnt/h2enospc/mapped /mnt/h2enospc/written
	fi
	# World-writable in every mode, for the user write after the sync.
	chmod 1777 /mnt/h2enospc
	i=0
	why=
	# Every file the fill wrote is hashed as written, off the volume, so
	# that what the volume holds afterwards can be compared with what
	# write(2) accepted. DragonFly re-dirties a buffer whose write failed
	# and keeps it for another attempt; whether this port keeps or drops
	# such data is a reading, taken below after the page cache is dropped.
	: > /tmp/fill.sums
	# The cap is the control for the content check below: a fill stopped
	# well short of full must read back whole, or the check is what is
	# broken. The host writes it to /tmp/h2cap before this block runs; an
	# unreadable cap means the full fill, which is the default.
	cap=$(cat /tmp/h2cap 2>/dev/null || echo 8000)
	while [ $i -lt $cap ]; do
		why=$($as dd if=/dev/urandom of=/mnt/h2enospc/fill.$i bs=1M \
		    count=4 status=none 2>&1) || break
		sha256sum /mnt/h2enospc/fill.$i >> /tmp/fill.sums
		i=$((i + 1))
	done
	# A fill in 4 MiB pieces stops with up to 4 MiB above the threshold,
	# room for a 128 KiB probe on some runs and not on others. Finish it
	# in 64 KiB pieces, one folio each, so what is left is under the
	# size of either probe below and both are asked the same question.
	if [ $i -lt $cap ]; then
		while $as dd if=/dev/urandom of=/mnt/h2enospc/fill.$i bs=64K \
		    count=1 status=none 2>/dev/null; do
			sha256sum /mnt/h2enospc/fill.$i >> /tmp/fill.sums
			i=$((i + 1))
		done
	fi
	echo "files written $i"
	echo "fill stopped because ${why:-no error reported}"
	echo "blocks available $(stat -f -c %a /mnt/h2enospc)"
	echo "locks after fill $(sed -n "s/^ *debug_locks: *//p" /proc/lockdep_stats)"
	# What the callers of fsync(2) and syncfs(2) are told about a volume
	# that has just refused a write. Measurements, not checks: the sync
	# path discards its errors under XXX comments in every tree this
	# port carries from, and this records what reaches userspace.
	# The refused write may have failed at open, leaving no file, so
	# the fsync goes to the last file that exists, and the error text
	# is kept, because an exit status of 1 from a missing path and one
	# from a failed fsync read the same.
	last=/mnt/h2enospc/fill.$i
	[ -e "$last" ] || last=/mnt/h2enospc/fill.$((i - 1))
	msg=$(sync "$last" 2>&1)
	echo "fsync of the last file returned $? ${msg:+: $msg}"
	msg=$(sync -f /mnt/h2enospc 2>&1)
	echo "syncfs returned $? ${msg:+: $msg}"
	# A writer through a mapping never calls write(2), so the reserve
	# check in the write entry never sees it. What it is told, and when,
	# is the reading: a refusal at the fault arrives before any byte is
	# accepted, a failure at msync after all of them were.
	# The control is write(2) of the same size at the same moment, into
	# a file that exists, so the create path cannot be what answers.
	np=$(kl | wc -l)
	msg=$($as dd if=/dev/urandom of=/mnt/h2enospc/written bs=128K count=1 \
	    conv=notrunc status=none 2>&1); st=$?
	echo "write of 128K on the full volume exit $st : ${msg:-accepted}"
	$as /tmp/h2mmaptest /mnt/h2enospc/mapped existing > /tmp/h2mmap.out 2>&1; st=$?
	echo "mmap on the full volume exit $st : $(tail -1 /tmp/h2mmap.out)"
	# What the two probes were judged by: a refusal of the write charges
	# 128K plus the dirty count, and each write fault prints its folio
	# size, the dirty count it was judged on, the free count and its
	# verdict, admit or refuse.
	kl | tail -n +$((np + 1)) | command grep -e "enospace refuses" -e "hammer2: fault " | sed "s/^.*hammer2: /probe /"
	# What the freemap handed out, read around the sync that commits
	# the fill, beside what the write entry saw when it refused: the
	# difference between the two allocation readings is what the sync
	# took, and the refusal line says what the count promised it.
	echo "allocated before sync $(cat /sys/module/hammer2/parameters/alloc_data_bytes) data $(cat /sys/module/hammer2/parameters/alloc_meta_bytes) meta"
	sync
	echo "allocated after sync $(cat /sys/module/hammer2/parameters/alloc_data_bytes) data $(cat /sys/module/hammer2/parameters/alloc_meta_bytes) meta"
	# The counts from here to the unmount are vouched for as they are read;
	# the --end after the unmount covers the rest.
	sh /tmp/kmsg-stream.sh --end /tmp/kmsg.log
	echo "data blocks rewritten $(cat /sys/module/hammer2/parameters/data_rewrites), filled $(kl | command grep -c "filled around")"
	echo "block folios refused $(kl | command grep -c "no block folio"), free pages by order $(command grep Normal /proc/buddyinfo | sed "s/.*zone *Normal *//")"
	kl | command grep "enospace refuses" | tail -3 | sed "s/^.*hammer2: enospace /refusal /"
	echo "locks after sync $(sed -n "s/^ *debug_locks: *//p" /proc/lockdep_stats)"
	# The free space read before the sync includes what dirty pages will
	# take; the refusal counts them, statfs does not. After the sync the
	# accepted data is allocated and the reading means what it says.
	echo "blocks available after sync $(stat -f -c %a /mnt/h2enospc)"
	# The count the reserve is subtracted from, for the run where the
	# flush found the map short of what the count said: whether the
	# count or the map ran out first is read from this line beside the
	# print the allocator itself puts in the kernel log.
	echo "blocks free after sync $(stat -f -c %f /mnt/h2enospc)"
	# The two thresholds, read after the sync because the refusal counts
	# dirty pages and the sync turns them into allocated blocks: what is
	# free now is under the threshold the fill stopped at plus one 64 KiB
	# step, so the user, refused with the whole reserve still free, is
	# refused again in either mode, and root, refused with half of it,
	# is accepted after a user fill and refused after its own. Taken
	# before the sync, writeback between two writes moves the dirty
	# count by more than the gap between the thresholds. Fresh names
	# rather than the one the refused write left: fs.protected_regular
	# has the VFS refuse root the open of a file another user owns in
	# a sticky world-writable directory, EACCES, read once as the
	# reserve refusing root.
	n0=$(kl | wc -l)
	msg=$(setpriv --reuid=65534 --regid=65534 --clear-groups \
	    dd if=/dev/urandom of=/mnt/h2enospc/user.after bs=64K count=1 \
	    status=none 2>&1); st=$?
	echo "user write after the sync exit $st : ${msg:-accepted}"
	msg=$(dd if=/dev/urandom of=/mnt/h2enospc/root.after bs=64K count=1 \
	    status=none 2>&1); st=$?
	echo "root write after the sync exit $st : ${msg:-accepted}"
	# What the two writes were judged by: a refusal names the bytes it
	# charged, dirty pages included, and an admission on the exact dirty
	# sum names both counts.  The admissions of the whole run are counted.
	sleep 1
	kl | tail -n +$((n0 + 1)) | command grep "enospace refuses" | sed "s/^.*hammer2: enospace /after-sync refusal /"
	kl | tail -n +$((n0 + 1)) | command grep "enospace admits" | sed "s/^.*hammer2: enospace /after-sync /"
	echo "exact-sum admissions $(kl | command grep -c "enospace admits")"
	kl | command grep "enospace admits" | tail -1 | sed "s/^.*hammer2: enospace /last exact-sum /"
	# An accepted file joins the content check, flushed first so the
	# check reads it from the media like the rest.
	for f in user.after root.after; do
		[ -s /mnt/h2enospc/$f ] && sha256sum /mnt/h2enospc/$f >> /tmp/fill.sums
	done
	sync
	# What the volume holds of what write(2) accepted: the page cache is
	# dropped so every byte re-read comes from the media, then each file
	# is checked against its hash. The counts are printed together, so a
	# check that read nothing cannot pass as one that found nothing wrong.
	echo 3 > /proc/sys/vm/drop_caches
	cd / && sha256sum -c /tmp/fill.sums > /tmp/fill.check 2>/dev/null
	echo "files intact $(grep -c ": OK$" /tmp/fill.check) of $(wc -l < /tmp/fill.sums), damaged $(grep -c ": FAILED" /tmp/fill.check)"
	# A damaged file is named with its size and the order it was
	# written in, so one failure of several hundred says whether it was
	# the last file the fill accepted or one long since flushed.
	sed -n "s/: FAILED\$//p" /tmp/fill.check | while read -r f; do
		echo "damaged $f $(stat -c %s "$f" 2>/dev/null || echo missing)"
	done
	# Half the files removed from the full volume, by whoever filled it.
	# A removal is let into the half of the reserve no write enters, so
	# none is refused, and what is left reads back whole from the media.
	awk "NR % 2 && /fill/ { print \$2 }" /tmp/fill.sums > /tmp/fill.gone
	awk "!(NR % 2 && /fill/)" /tmp/fill.sums > /tmp/fill.left
	rmn=0; rmmsg=
	while read -r f; do
		msg=$($as rm "$f" 2>&1) && rmn=$((rmn + 1)) || rmmsg=$msg
	done < /tmp/fill.gone
	msg=$(sync -f /mnt/h2enospc 2>&1); st=$?
	echo 3 > /proc/sys/vm/drop_caches
	sha256sum -c /tmp/fill.left > /tmp/fill.check 2>/dev/null
	echo "removed $rmn of $(wc -l < /tmp/fill.gone), syncfs $st, left intact $(grep -c ": OK$" /tmp/fill.check) of $(wc -l < /tmp/fill.left) : ${rmmsg:-none refused}"
	# The capture is NOT stopped here. Reading the log does not require
	# stopping it, and stopping it closed the window before the unmount,
	# so every message the unmount produces was invisible: the counters
	# the driver prints from ->kill_sb, a busy-inode warning, an
	# out-of-memory kill, a lockdep report during teardown. Everything
	# derived from the log below is still printed BEFORE the unmount,
	# which is the reason this ordering exists; the capture simply runs
	# on until the unmount is over.

	# A count of REPORTS, one banner line each. Counting every line that
	# says DEADLOCK or circular counts a single report three times over,
	# which is how one report came to be recorded as three.
	echo "cycles $(kl | command grep -c "possible circular locking dependency")"

	# lockdep disables itself for several reasons and only one of them is
	# a cycle: an unlock imbalance, a held lock freed, and the three
	# resource ceilings (MAX_LOCKDEP_KEYS, MAX_LOCKDEP_CHAINS,
	# MAX_LOCK_DEPTH) all read as debug_locks 0 at the same site. The
	# reason is what tells them apart, so it is reported rather than
	# assumed.
	echo "shutdown-reason $(kl | command grep -m1 -o "BUG: MAX_[A-Z_]* too low!\|possible circular locking dependency\|bad unlock balance\|held lock freed" || echo none-found)"
	# A run that cannot name what shut lockdep down is refused rather than
	# scored, and a refusal that cannot say why costs a full fill and
	# teaches nothing. Print what the log holds whenever the four banners
	# above did not match, so the next reader starts from the evidence
	# instead of another reproduction. The kernel killing a process out
	# from under this script reads as a driver failure otherwise, so it is
	# counted whether or not anything else went wrong.
	echo "oom kills $(kl | command grep -c "Out of memory: Killed\|oom-kill:" || true)"
	echo "drop-with-lock warns $(kl | command grep -c "holds its lock" || true)"
	if [ "$(sed -n "s/^ *debug_locks: *//p" /proc/lockdep_stats)" = 0 ] &&
	   ! kl | command grep -q "BUG: MAX_[A-Z_]* too low!\|possible circular locking dependency\|bad unlock balance\|held lock freed"; then
		echo "=== unattributed begins"
		# head succeeds on empty input, so the emptiness is tested rather
		# than left to a || that could never fire.
		u=$(kl | command grep -o "WARNING:.*\|BUG:.*\|INFO: task.*\|Out of memory:.*\|oom-kill:.*\|turning off the locking correctness validator.*" | head -20)
		if [ -n "$u" ]; then
			printf "%s\n" "$u"
		else
			echo "the log holds no kernel fault line at all"
		fi
		echo "=== unattributed ends"
	fi

	# The instrument prints through hprintf, so its lines carry the
	# module name; summarize them by site rather than repeating each.
	if kl | command grep -q "sync_pmp entry"; then
		echo "lockdebug lines $(kl | command grep -c "sync_pmp entry")"
		kl | command grep -o "sync_pmp entry: chain type [0-9]* key [0-9a-f]* .*" \
		    | sort | uniq -c | sort -rn | head -4
	else
		echo "lockdebug lines 0"
	fi

	echo "=== first report begins"
	# Follow whichever banner fired, not the cycle alone: a run whose
	# fault is a different one printed an empty section and read as a run
	# with nothing to show.
	kl | command sed -n "/$(kl | command grep -m1 -o "BUG: MAX_[A-Z_]* too low!\|possible circular locking dependency\|bad unlock balance\|held lock freed" || echo possible circular locking dependency)/,+220p" |
	    command sed "s/^[0-9,;]*;//"
	echo "=== first report ends"

	# An unmount that does not finish writes no report of its own, and a
	# deadlock and a loop making no progress leave the same exit status
	# behind. Sample the unmount twice: cumulative CPU that moves between
	# the samples is a loop, and cumulative CPU that stands still in D
	# state is a lock nobody will release. sysrq-w asks the kernel for the
	# stack of every blocked task, which lands in the kmsg stream this
	# script already captures. Nothing below may report by staying silent:
	# a stack that cannot be read and a dump that never arrived each say
	# so. Note there is not a single quote anywhere in this block, which
	# is itself one quoted string.
	# This script streams /dev/kmsg into /tmp, which is tmpfs and so is
	# RAM, while filling a 2 GiB volume. Report what is left and what the
	# capture cost, because a guest killed for memory by its own harness
	# reads as a driver that hung the unmount.
	echo "mem available $(sed -n "s/^MemAvailable: *//p" /proc/meminfo)"
	echo "kmsg capture $(kl | wc -c) bytes"
	ustart=$(cut -d. -f1 /proc/uptime)
	umount /mnt/h2enospc & upid=$!
	for at in 15 30; do
		sleep 15
		if [ ! -d /proc/$upid ]; then
			echo "umount left at or before ${at}s"
			break
		fi
		set -- $(cat /proc/$upid/stat)
		echo "umount at ${at}s state ${3} cpu $((${14} + ${15}))"
		if [ -r /proc/$upid/stack ]; then
			command sed "s/^/  umount stack /" /proc/$upid/stack
		else
			echo "  umount stack is not readable"
		fi
	done
	if [ -d /proc/$upid ]; then
		echo w > /proc/sysrq-trigger 2>/dev/null
		sleep 5
		if kl | command grep -q "Show Blocked State"; then
			echo "=== blocked tasks begin"
			kl | command sed -n "/Show Blocked State/,$p" |
			    command sed "s/^[0-9,;]*;//" | head -80
			echo "=== blocked tasks end"
		else
			echo "blocked-task dump did not appear, so sysrq-w is off"
		fi
		kill -9 $upid 2>/dev/null
		echo "umount 137"
	else
		wait $upid; echo "umount $?"
	fi
	# Printed on every run, so a run that does not hang still reports how
	# close it came rather than nothing at all.
	echo "umount took $(( $(cut -d. -f1 /proc/uptime) - ustart ))s"
	# The shared reserve, on its own volumes, before the counts below so
	# they cover it: test/hammer2-reserve-share.sh, judged on the host.
	sh /tmp/h2share.sh 2>&1 | command grep "^multi \|^/tmp/h2share.sh: "
	# Every count below reads after this end marker, so a fault the
	# unmount printed is in the capture before anything counts it.
	sh /tmp/kmsg-stream.sh --end /tmp/kmsg.log
	# The oom count above is read before the unmount and so cannot see a
	# kill during it, which is where the unmount has been dying. Read it
	# again here, and show the end of the log whenever the unmount did not
	# return cleanly, since a process killed by something this script does
	# not name reads as a driver that hung.
	echo "oom kills after umount $(kl | command grep -c "Out of memory: Killed\|oom-kill:\|Killed process" || true)"
	# Whether the unmount was signalled and whether the filesystem went
	# away are different questions, and rmmod failing answers neither.
	# The failures downstream of an oops all describe the wreckage:
	# the module will not unload because the superblock survives
	# because the unmount died. Name the fault itself.
	echo "oops $(kl | command grep -c "Oops: " || true)"
	# Every WARN prints a cut-here line, whatever printed it. The
	# readings above name the faults this script was written for, and
	# the warning from the compaction daemon that the file mapping does not
	# implement folio migration sat in 39 of 62 kept logs, counted by
	# none of them. One count for the class, with the first line.
	# Scoped to after the run marker this run wrote itself. The capture
	# holds the ring from before the run, and the guest kernel warns for
	# itself there, a DMA allocation in the USB host controller at boot,
	# PID 1, untainted. A missing marker is COULD-NOT-RUN rather than a
	# count from the start: counting the ring would fold every earlier
	# run in this boot into this one. A KASAN report prints no cut-here
	# line, so it is counted by its own; a UBSAN report prints one before
	# its UBSAN line (lib/ubsan.c, ubsan_prologue()) and is counted by it,
	# its own line shown below. On the sanitizer kernel this capture, not a
	# dmesg of the ring afterwards, is what holds the whole run.
	anchor=$(kl | command grep -an "$(cat /tmp/h2mark)" | tail -1 | cut -d: -f1)
	w=$(kl | tail -n +"${anchor:-0}" | command grep -c "cut here\|page allocation failure\|BUG: KASAN: " || true)
	if [ -n "$anchor" ]; then
		echo "kernel warnings $w after the run marker $(kl | tail -n +"$anchor" | command grep -m1 -o "WARNING: .*\|BUG: KASAN: .*\|UBSAN: .*" | cut -c1-90)"
	else
		w=0
		echo "kernel warnings COULD-NOT-RUN the run marker is not in the capture, so nothing can be attributed to this run"
	fi
	# The count above matches "cut here", which hprintf never prints and
	# hpanic prints only in the WARN_ONCE build. A checksum failure on
	# media is the fault this script is most likely to be the first to
	# see, and it would have sat in the capture unseen: the f9 fixture
	# deliberately corrupts one block and printing it names that block
	# with hammer2_chain_testcheck: failed, and nothing here counted
	# that string, so a real one on a filled volume would have read as
	# a clean run. Counted separately, by the fault lines the module
	# prints, and asserted below with the rest.
	if [ -n "$anchor" ]; then
		m=$(kl | tail -n +"$anchor" | command grep -c "hammer2_chain_testcheck[^ ]*: failed\|device in error, see the message above" || true)
		echo "module faults $m after the run marker $(kl | tail -n +"$anchor" | command grep -m1 -o "hammer2_chain_testcheck[^ ]*: failed.*\|device in error, see the message above" | cut -c1-90)"
	else
		m=0
		echo "module faults COULD-NOT-RUN the run marker is not in the capture, so nothing can be attributed to this run"
	fi
	if [ "$w" -gt 0 ]; then
		echo "=== first warning begins"
		kl | tail -n +"${anchor:-1}" | command sed -n "/cut here\|BUG: KASAN: /,+60p" | command sed "s/^[0-9,;]*;//" | command grep -v "^ SUBSYSTEM=\|^ DEVICE=\|Modules linked in" | head -60
		echo "=== first warning ends"
	fi
	# Scoped to the oops. Taking the first match in the whole log reads
	# a RIP and an RCX out of whatever unrelated warning came first,
	# and it did: a healthy run reported a faulting address belonging
	# to a page-allocator warning it had printed hours of writing
	# earlier.
	kl | command sed -n "/Oops: /,\$p" > /tmp/oops.log
	echo "faulted in $(command grep -m1 -o "RIP: [0-9]*:[a-zA-Z0-9_]*+0x[0-9a-f]*" /tmp/oops.log || echo nowhere)"
	echo "faulted on $(kl | command grep -m1 -o "page fault for address: [0-9a-f]*" || echo nothing)"
	# Debug builds only: which PFS the teardown released, and which the
	# oops faulted on, in the same units so they can be compared.
	echo "faulting rcx $(command grep -m1 -o "RCX: [0-9a-f]*" /tmp/oops.log || echo none)"
	kl | command grep -o "freeing pmp [0-9a-fx]*\|pfsfree_scan which [0-9] syncing pmp [0-9a-fx]*" \
	    | tail -12
	# Which chain carries the dead pointer. The oops reports the
	# address and the instruction and nothing about the chain.
	echo "chains on a freed pmp $(kl | command grep -c "holds freed pmp" || true)"
	kl | command grep -o "[a-z]* chain [0-9a-f]*/[0-9]* holds freed pmp, flags [0-9a-f]*" \
	    | sort | uniq -c | head -6
	echo "still mounted $(command grep -c h2enospc /proc/mounts || true)"
	echo "module refs $(cat /sys/module/hammer2/refcnt 2>/dev/null || echo unreadable)"
	# What the module still holds, printed by the driver at unmount
	# because the check that reads these counters runs at unload and an
	# unload that is refused never reaches it.
	# The driver prints this at the END of ->kill_sb. No line on a run
	# whose module will not unload therefore says that function did not
	# get that far, which is what a fault inside it looks like; it does
	# not say the counters were clean, and it does not say the
	# superblock was never touched. The backtrace below says which.
	o=$(kl | command grep -o "after unmount: .*" | tail -1)
	if [ -n "$o" ]; then
		echo "outstanding $o"
	else
		echo "outstanding no line, so kill_sb did not reach its end"
	fi
	echo "busy inodes $(kl | command grep -c "Busy inodes after unmount\|VFS: Busy" || true)"
	echo "=== log tail begins"
	# Wide enough for a whole backtrace. At 25 lines this window cut
	# the head off the one oops that explains the failure and left the
	# register dump with nothing above it, on a guest since reset.
	kl | tail -150 | command sed "s/^[0-9,;]*;//"
	echo "=== log tail ends"
	# The counts above follow the --end after the unmount, and a stuck one can
	# still print after it; a read among them that waited out its 30 s is
	# refused here, before the unload prints.
	sh /tmp/kmsg-stream.sh --end /tmp/kmsg.log
	# The unload is where the module warns of an object left allocated
	# that no unmount saw, one a refused mount left among them, so the
	# reports from the marker on are counted after it returns.
	echo "<6>h2unload-start" > /dev/kmsg
	timeout 30 rmmod hammer2; echo "rmmod $?"
	echo "unload warnings $(kl | command sed -n "/h2unload-start/,\$p" | command grep -c "cut here\|page allocation failure\|BUG: KASAN: \|Oops: " || true) marker $(kl | command grep -c h2unload-start || true)"
	sh /tmp/kmsg-stream.sh --end /tmp/kmsg.log
	kill $kpid 2>/dev/null
' 2>&1)
echo "  built from $built"
printf '%s\n' "$out" | sed 's/^/  /'
for d in vdb vdc vdd vde vdf vdg vdh; do $VIRSH detach-disk "$GUEST" $d >/dev/null 2>&1; done
[ "$started" = yes ] && $VIRSH shutdown "$GUEST" >/dev/null 2>&1

# A guest left wedged by a previous run of this very script cannot load
# the module, and that is COULD-NOT-RUN rather than five failures
# describing a filesystem that was never mounted. The defect this script
# reproduced killed the unmount, so a guest left holding the module is a
# plausible state after a failing run and has to be told apart from the
# defect itself.
if printf '%s\n' "$out" | command grep -q '^SETUP '; then
	printf '%s\n' "$out" | sed -n 's/^SETUP /enospc: COULD-NOT-RUN: /p' >&2
	echo "          $GUEST may still hold the module from an earlier run;" >&2
	echo "          it needs a hard reset; a run that faults leaves it so" >&2
	exit 2
fi
# Every count the guest printed was read from the stream of its kernel log,
# and the stream's end marker is written after the last of them. A stream
# that says it lost records is a run this script cannot read, refused before
# any check can fail on what survived. A run with no stream line did not
# reach its end, which the checks below read as failures of their own; one
# that would pass without it is refused at the end.
st=$(printf '%s\n' "$out" | sed -n 's/^stream //p' | command grep -vx whole | head -1)
[ -z "$st" ] || {
	echo "enospc: COULD-NOT-READ: the guest's kernel log stream lost records: $st" >&2
	exit 2; }

fail=0
n=$(printf '%s\n' "$out" | sed -n 's/^files written //p')
[ -n "$n" ] && [ "$n" -gt 0 ] 2>/dev/null || {
	echo "  FAIL  nothing was written, so the volume never filled"; fail=$((fail + 1)); }
# The volume must actually be full. Without this a run that stopped
# writing for any other reason reads exactly like the one this script
# exists to produce. Under H2_ENOSPC_FILES the fill stops short on
# purpose, as the control for the content check: every file written to
# a volume with room in it must read back whole from the media, or the
# check itself is what is broken, and nothing it says about a full
# volume means anything.
if [ "$n" = "${H2_ENOSPC_FILES:-8000}" ]; then
	echo "  control: the fill was capped at $n files, the volume is not full"
	printf '%s\n' "$out" | command grep -q "^files intact $n of $n, damaged 0$" ||
		{ echo "  FAIL  a volume with room in it did not read back what it accepted:"
		  printf '%s\n' "$out" | sed -n 's/^files intact /        /p'
		  fail=$((fail + 1)); }
else
printf '%s\n' "$out" | command grep -qi 'fill stopped because.*no space left' ||
	{ echo "  FAIL  the fill did not stop on ENOSPC:"
	  printf '%s\n' "$out" | sed -n 's/^fill stopped because /        /p'
	  fail=$((fail + 1)); }
# statfs subtracts the whole reserve from what it reports free, and the
# write path refuses root under half of it, so a refused fill reports
# nothing free once what it accepted has been allocated by the sync. The
# reading before the sync still shows the space the dirty pages take.
printf '%s\n' "$out" | command grep -q '^blocks available after sync 0$' ||
	{ echo "  FAIL  the volume reports free space after the sync, so the refusal came early:"
	  printf '%s\n' "$out" | sed -n 's/^blocks available/        blocks available/p'
	  fail=$((fail + 1)); }
# A writer through a mapping is judged by the reserve check write(2) is,
# one write fault per folio it dirties, and a refusal is the SIGBUS that
# kills the exerciser, 135 from the shell. Before the check was carried
# the mapping accepted every byte on a volume where write(2) was refused.
# The fault charges its folio, a page here, against the cheap dirty
# count, which leaves out fewer than WB_STAT_BATCH pages per CPU, the
# mapping's own among them, so within 128K of the threshold a mapped
# 128K is admitted where write(2) of 128K is refused: one of 42 kept
# runs did. Each fault prints its verdict with its numbers, so the
# check is that every verdict is the reserve's on those numbers, the
# exit is the last verdict's, and a completed store's admissions sum to
# its 128K. A fault that asked nothing prints nothing, so a mapped
# write with no verdict, or with folios no verdict covers, fails.
if printf '%s\n' "$out" | command grep -q '^write of 128K on the full volume exit [1-9]'; then
	fv=$(printf '%s\n' "$out" | fault_verdicts "${H2_ENOSPC_USER:+1}")
	[ -z "$fv" ] || {
		printf '%s\n' "$fv" | sed '1s/^/  FAIL  /; 2,$s/^/        /'
		fail=$((fail + 1)); }
else
	echo "  FAIL  write(2) of 128K was accepted after the fill, so the volume was not full:"
	printf '%s\n' "$out" | sed -n 's/^write of 128K on the full volume/        &/p'
	fail=$((fail + 1))
fi
# A read-only remount writes nothing after it: the folios a mapping
# dirtied before it are written by the remount, not by the flusher once
# the mount reads read-only.
printf '%s\n' "$out" | command grep -q '^romap control writes with no remount [1-9]' &&
printf '%s\n' "$out" | command grep -q '^romap remount ro exit 0$' &&
printf '%s\n' "$out" | command grep -q '^romap writes after the remount 0$' ||
	{ echo "  FAIL  the device was written after a read-only remount, the remount failed, or the window saw no write with no remount:"
	  printf '%s\n' "$out" | sed -n 's/^\(romap\|mmap nosync\)/        &/p'
	  fail=$((fail + 1)); }
# The two thresholds, read after the sync. A user is refused in either
# mode. Root is accepted after a user fill, which stopped with the
# whole reserve free, and refused after its own, which stopped at half.
# A run where root reads the same in both modes has one threshold.
printf '%s\n' "$out" | command grep -q '^user write after the sync exit [1-9]' ||
	{ echo "  FAIL  a user was accepted on the full volume after the sync:"
	  printf '%s\n' "$out" | sed -n 's/^user write after the sync/        &/p'
	  fail=$((fail + 1)); }
if [ -n "${H2_ENOSPC_USER:-}" ]; then
	printf '%s\n' "$out" | command grep -q '^root write after the sync exit 0 ' ||
		{ echo "  FAIL  root was refused where a user was, so the two thresholds read the same:"
		  printf '%s\n' "$out" | sed -n 's/^root write after the sync/        &/p'
		  fail=$((fail + 1)); }
else
	printf '%s\n' "$out" | command grep -q '^root write after the sync exit [1-9]' ||
		{ echo "  FAIL  root was accepted after its own fill and the sync:"
		  printf '%s\n' "$out" | sed -n 's/^root write after the sync/        &/p'
		  fail=$((fail + 1)); }
fi
# What write(2) accepted is on the media. The reserve the write path
# keeps exists so the flush that commits a fill can complete; before it
# was carried, two files of five hundred read back whole.
# The total is the fill plus the root write after it where that was
# accepted, so it is read from the line and must not be under the fill.
t=$(printf '%s\n' "$out" | sed -n 's/^files intact [0-9]* of \([0-9]*\), damaged.*/\1/p')
[ -n "$t" ] && [ "$t" -ge "$n" ] 2>/dev/null &&
    printf '%s\n' "$out" | command grep -q "^files intact $t of $t, damaged 0$" ||
	{ echo "  FAIL  the volume did not keep what it accepted:"
	  printf '%s\n' "$out" | sed -n 's/^files intact /        /p'
	  fail=$((fail + 1)); }
fi

# A full volume takes removals. Files root filled it with could not be
# removed by anybody while the reserve stopped a removal where it stops
# root's writes.
r=$(printf '%s\n' "$out" | sed -n 's/^removed \([0-9]* of [0-9]*\), syncfs 0, left intact \([0-9]* of [0-9]*\) : .*/\1 \2/p')
set -- $r
[ $# = 6 ] && [ "$1" -gt 0 ] && [ "$1" = "$3" ] && [ "$4" -gt 0 ] && [ "$4" = "$6" ] ||
	{ echo "  FAIL  the full volume refused a removal, or did not keep the files beside the ones removed:"
	  printf '%s\n' "$out" | sed -n 's/^removed /        &/p'
	  fail=$((fail + 1)); }

# lockdep has to be alive going into the sync or its silence afterwards
# would mean nothing. This is the control for the instrument, not a
# property of the driver.
printf '%s\n' "$out" | grep -q '^locks after fill 1$' ||
	{ echo "  FAIL  lockdep was already off after the fill"; fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q '^locks after sync 1$' ||
	{ echo "  FAIL  lockdep disabled itself during the sync on a full volume"
	  fail=$((fail + 1)); }
# debug_locks reads 0 for a cycle and for four other faults alike, so a
# shutdown this script cannot attribute is not evidence of the cycle it
# was written for. Nothing is counted against the defect until the banner
# names it. An oops is a reason and is in the log: the fault taints the
# kernel with lockdep marked unreliable, and the run fails on the oops
# below, where stopping here reported a faulting module as a run that
# could not judge.
if printf '%s\n' "$out" | command grep -q '^locks after sync 0$' &&
   printf '%s\n' "$out" | command grep -q '^shutdown-reason none-found$' &&
   printf '%s\n' "$out" | command grep -q '^oops 0$'; then
	echo "enospc: COULD-NOT-RUN: lockdep shut down during the sync and the" >&2
	echo "          reason was not in the captured log, so the cycle is" >&2
	echo "          neither confirmed nor ruled out for this run" >&2
	exit 2
fi

# The unmount is judged by whether the filesystem went away, not by the
# exit status of a process: on these runs the unmount completes and the
# process is then killed by something outside this script, which read as
# an unmount that never finished for as long as the status was the only
# thing being asked.
# An oops is the finding; everything below it is what the oops caused.
# SEEK_DATA and SEEK_HOLE, asked on the live volume. A wrong answer here
# is silent in the other direction from a refusal: the generic path
# reports the whole file as data, so a sparse file copies out dense and
# looks correct. Zero checks is a run that proved nothing and is failed
# for that reason rather than read as a pass.
sc=$(printf '%s\n' "$out" | sed -n 's/^seek-checks //p')
sf=$(printf '%s\n' "$out" | sed -n 's/^seek-failures //p')
if [ -z "$sc" ] || [ "${sc:-0}" -eq 0 ]; then
	echo "  FAIL  the seek exerciser printed no check, so it ran and"
	echo "        proved nothing"
	fail=$((fail + 1))
elif [ "${sf:-0}" -ne 0 ]; then
	echo "  FAIL  the seek exerciser answered wrongly on a live mount:"
	printf '%s\n' "$out" | sed -n 's/^seek-fail /        /p' | head -6
	fail=$((fail + 1))
else
	echo "  ok    seek $sc check(s) on a live mount, 0 failed"
fi
# Built with the option, so every media-only reading must have run; the
# exerciser's own detection skipping one leaves its count short by that
# check and otherwise reads as a pass. The note's text lives in
# test/hammer2-seek.c, and the selftest checks the two still agree.
if [ "$lockdebug" = 1 ] && printf '%s\n' "$out" | command grep -q "^seek-note .*$H2_SEEK_NOTE"; then
	echo "  FAIL  the seek exerciser found no HAMMER2_LOCKDEBUG module in a"
	echo "        run built with it, so its media-only readings did not run"
	fail=$((fail + 1))
fi

# Dedup, on the same terms: a count printed by the exerciser, checked for
# being non-zero before it is believed.  The failure this catches is a
# feature advertised in README.md's opening paragraph and never run.
dc=$(printf '%s\n' "$out" | sed -n 's/^dedup-checks //p')
df=$(printf '%s\n' "$out" | sed -n 's/^dedup-failures //p')
if [ -z "$dc" ] || [ "${dc:-0}" -eq 0 ]; then
	echo "  FAIL  the dedup exerciser printed no check, so it ran and"
	echo "        proved nothing"
	fail=$((fail + 1))
elif [ "${df:-0}" -ne 0 ]; then
	echo "  FAIL  deduplication did not share a duplicate block:"
	printf '%s\n' "$out" | sed -n 's/^dedup-fail /        /p' | head -6
	fail=$((fail + 1))
else
	echo "  ok    dedup $dc check(s) on a live mount, 0 failed"
fi

# ->fallocate, on the same terms as seek and dedup above.  The failure this
# catches is the one the readiness audit named as the largest real gap: the
# operation was absent, so every call returned EOPNOTSUPP and an installer
# or a package manager could not use a HAMMER2 root.  A filesystem that
# refuses a mode reports falloc-skip and is counted, so a run where every
# mode was refused fails on the zero check rather than reading as clean.
fc=$(printf '%s\n' "$out" | sed -n 's/^falloc-checks //p')
ff=$(printf '%s\n' "$out" | sed -n 's/^falloc-failures //p')
if [ -z "$fc" ] || [ "${fc:-0}" -eq 0 ]; then
	echo "  FAIL  the fallocate exerciser printed no check, so it ran and"
	echo "        proved nothing"
	fail=$((fail + 1))
elif [ "${ff:-0}" -ne 0 ]; then
	echo "  FAIL  the fallocate exerciser answered wrongly on a live mount:"
	printf '%s\n' "$out" | sed -n 's/^falloc-fail /        /p' | head -6
	fail=$((fail + 1))
else
	echo "  ok    fallocate $fc check(s) on a live mount, 0 failed"
fi

# ->fiemap and the freeze vops, on the same terms.  The failure this
# catches is a published count with no instrument behind it: both landed
# with 11 checks recorded in the changelog and the readiness audit and
# nothing in this repository ran the file that produced it.  It reads
# the map back and checks the hole it opened is a gap in it, so a stub
# that reports the whole file as one extent fails here, and it freezes
# the volume across a write from a child so a vop that wedges is a
# failure rather than a hang with no report.
#
# THE CHECK COUNT IS PINNED, and the reason is measured rather than
# assumed.  A filesystem that refuses FIEMAP and refuses FIFREEZE prints
# fiemap-checks 1 and fiemap-failures 0, because the assertion that the
# file is really sparse runs before the call is made: a non-zero count
# and zero failures is exactly what a volume that answered NOTHING looks
# like.  Run against tmpfs on the host, which refuses FIEMAP with
# EOPNOTSUPP, that is the whole of its output.  So the answering volume's
# count is the check: nineteen on this port, and every refusal path loses
# at least the four freeze checks, because the freeze block is skipped
# whole when FIFREEZE is refused.
mc=$(printf '%s\n' "$out" | sed -n 's/^fiemap-checks //p')
mf=$(printf '%s\n' "$out" | sed -n 's/^fiemap-failures //p')
ms=$(printf '%s\n' "$out" | sed -n 's/^fiemap-skipped //p')
if [ -z "$mc" ] || [ "${mc:-0}" -eq 0 ]; then
	echo "  FAIL  the fiemap exerciser printed no check, so it ran and"
	echo "        proved nothing"
	fail=$((fail + 1))
elif [ "${mf:-0}" -ne 0 ]; then
	echo "  FAIL  the fiemap exerciser answered wrongly on a live mount:"
	printf '%s\n' "$out" | sed -n 's/^fiemap-fail /        /p' | head -6
	fail=$((fail + 1))
elif [ "${ms:-0}" -ne 0 ]; then
	echo "  FAIL  the filesystem refused an operation under test, so this"
	echo "        run is about what it answers and it did not answer:"
	printf '%s\n' "$out" | sed -n 's/^fiemap-skip /        /p' | head -4
	fail=$((fail + 1))
elif [ "$mc" -ne 19 ]; then
	echo "  FAIL  the fiemap exerciser ran $mc check(s) where the"
	echo "        answering volume runs 19, so either it stopped early or"
	echo "        a check moved and the count in the docs did not"
	fail=$((fail + 1))
else
	echo "  ok    fiemap $mc check(s) on a live mount, 0 failed"
fi

# The file-handle surface, on the same terms.  The failure this catches is
# a handle that opens the WRONG object: a check that a handle reopens a
# file is satisfied by a decoder that ignores the inode number, so the
# exerciser pairs it with a control (two files whose contents differ) and
# a forged handle that must be refused.  Zero checks is a run that proved
# nothing; the count is pinned because a decoder that refuses everything
# answers the positive checks with failures and the negative one with a
# pass, and the total is what shows a check stopped running.
hc=$(printf '%s\n' "$out" | sed -n 's/^fh-checks //p')
hf=$(printf '%s\n' "$out" | sed -n 's/^fh-failures //p')
if [ -z "$hc" ] || [ "${hc:-0}" -eq 0 ]; then
	echo "  FAIL  the file-handle exerciser printed no check, so it ran"
	echo "        and proved nothing"
	fail=$((fail + 1))
elif [ "${hf:-0}" -ne 0 ]; then
	echo "  FAIL  the file-handle surface answered wrongly on a live mount:"
	printf '%s\n' "$out" | sed -n 's/^fh-fail /        /p' | head -6
	fail=$((fail + 1))
elif [ "$hc" -ne 9 ]; then
	echo "  FAIL  the file-handle exerciser ran $hc check(s) where the"
	echo "        answering volume runs 9, so either it stopped early or"
	echo "        a check moved and the count in the docs did not"
	fail=$((fail + 1))
else
	echo "  ok    file handles $hc check(s) on a live mount, 0 failed"
fi
# One more reading from the same program, outside its count because it
# needs failslab, which the KASAN guest kernel has and the others do not:
# a decode whose inode allocation fails answers ENOMEM.  A module that
# returns the errno as a pointer kills the program inside the call, after
# its counts are printed, so no line at all is the failure.
hd=$(printf '%s\n' "$out" | sed -n 's/^fh-decode-enomem //p')
case $hd in
ok)	echo "  ok    a handle decode that cannot allocate its inode answers ENOMEM" ;;
skip*)	echo "  note  the failed handle decode was not driven: ${hd#skip }" ;;
*)	echo "  FAIL  a handle decode that cannot allocate its inode: ${hd:-the exerciser printed nothing, so it died in the call}"
	fail=$((fail + 1)) ;;
esac

# The reserve shared across PFS: two on one volume, which 1.0.107 fixed,
# and a cluster mastered on two volumes, which 1.0.108 fixed. In each the
# second of two writes that together cross root's margin must be refused
# while the first's pages are still dirty, and both files must read back
# from the media as written. A reading that cannot judge is held until the
# end, where it makes an otherwise clean run COULD-NOT-RUN.
# A check that stopped partway judged nothing after the stop; what it
# printed before stands, and the rest is held void.
mv=$(printf '%s\n' "$out" | multi_verdicts) ||
    mv="$mv
VOID the shared-reserve check stopped before judging every shape"
mvoid=$(printf '%s\n' "$mv" | sed -n 's/^VOID //p')
mfail=$(printf '%s\n' "$mv" | command grep -v '^VOID ' | command grep .)
if [ -n "$mfail" ]; then
	printf '%s\n' "$mfail" | sed 's/^/  FAIL  /'
	printf '%s\n' "$out" | sed -n 's/^multi /        /p'
	fail=$((fail + 1))
elif [ -z "$mvoid" ]; then
	echo "  ok    the shared reserve refused the second write in both shapes, files read back"
fi

# The small files near the reserve, from the same script: what a write
# into a cached page, a store through a mapping and a write that grows a
# cached file were told, against what the media kept. Judged, and held
# when void, as the check above.
smv=$(printf '%s\n' "$out" | small_verdicts) ||
    smv="$smv
VOID the small files' check stopped before judging every rewrite"
smvoid=$(printf '%s\n' "$smv" | sed -n 's/^VOID //p')
smfail=$(printf '%s\n' "$smv" | command grep -v '^VOID ' | command grep .)
if [ -n "$smfail" ]; then
	printf '%s\n' "$smfail" | sed 's/^/  FAIL  /'
	printf '%s\n' "$out" | sed -n -e 's/^multi warm /        warm /p' -e 's/^multi map /        map /p' -e 's/^multi grow /        grow /p'
	fail=$((fail + 1))
elif [ -z "$smvoid" ]; then
	echo "  ok    a byte into each small file near the reserve was refused or kept, by write, by mapping and by growth: $(printf '%s\n' "$out" |
	    sed -n 's/^multi \([a-z]*\) RESULT files [0-9]* over [0-9]* \(accepted [0-9]* refused [0-9]* kept [0-9]*\) .*/\1 \2/p' | paste -sd, - | sed 's/,/, /g')"
fi

# A byte in each of 44 larger folios, then a file until the refusal: judged,
# and held when void, as the checks above.
pav=$(printf '%s\n' "$out" | part_verdicts) ||
    pav="$pav
VOID the larger folio's check stopped before judging"
pavoid=$(printf '%s\n' "$pav" | sed -n 's/^VOID //p')
pafail=$(printf '%s\n' "$pav" | command grep -v '^VOID ' | command grep .)
if [ -n "$pafail" ]; then
	printf '%s\n' "$pafail" | sed 's/^/  FAIL  /'
	printf '%s\n' "$out" | sed -n 's/^multi part /        part /p'
	fail=$((fail + 1))
elif [ -z "$pavoid" ]; then
	echo "  ok    a volume with room for blocks changed in larger folios was filled to root's line: $(printf '%s\n' "$out" |
	    sed -n 's/^multi part RESULT .* \(left -*[0-9]*\) .*/\1/p') bytes"
fi

# The run marker scopes the two fault counts to this run. A capture that
# holds everything back to boot cannot attribute anything to this run, so
# the two counts below would be readings of other runs and the exit
# status would say nothing. That is COULD-NOT-RUN, never a pass.
if printf '%s\n' "$out" | command grep -q '^kernel warnings COULD-NOT-RUN\|^module faults COULD-NOT-RUN'; then
	printf '%s\n' "$out" | sed -n 's/^\(kernel warnings\|module faults\) COULD-NOT-RUN/        \1: could not run/p' >&2
	echo "enospc: COULD-NOT-RUN: the run marker is not in the capture, so the" >&2
	echo "        fault counts cannot be attributed to this run" >&2
	exit 2
fi
printf '%s\n' "$out" | command grep -q '^kernel warnings 0' ||
	{ echo "  FAIL  the kernel warned during the run:"
	  printf '%s\n' "$out" | sed -n 's/^kernel warnings/        &/p'
	  fail=$((fail + 1)); }
printf '%s\n' "$out" | command grep -q '^unload warnings 0 marker 1$' ||
	{ echo "  FAIL  the unload warned, or its count read no marker:"
	  printf '%s\n' "$out" | sed -n 's/^unload warnings/        &/p'
	  fail=$((fail + 1)); }
printf '%s\n' "$out" | command grep -q '^oops 0$' ||
	{ echo "  FAIL  the kernel faulted during this run:"
	  printf '%s\n' "$out" | sed -n 's/^oops /        oops count /p'
	  printf '%s\n' "$out" | sed -n 's/^faulted in /        at /p'
	  fail=$((fail + 1)); }
printf '%s\n' "$out" | command grep -q '^module faults 0' ||
	{ echo "  FAIL  the module reported a media fault during this run:"
	  printf '%s\n' "$out" | sed -n 's/^module faults/        &/p'
	  fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q '^still mounted 0$' ||
	{ echo "  FAIL  the filesystem is still mounted after the unmount"
	  fail=$((fail + 1)); }
printf '%s\n' "$out" | grep -q '^umount 0$' ||
	{ echo "  note  the unmount process did not exit 0:"
	  printf '%s\n' "$out" | sed -n 's/^umount \([0-9]*\)$/        status \1/p'
	  printf '%s\n' "$out" | sed -n 's/^still mounted /        still mounted /p'; }
printf '%s\n' "$out" | grep -q '^rmmod 0$' ||
	{ echo "  FAIL  the module could not be removed, so it still holds"
	  echo "        references after the filesystem unmounted:"
	  printf '%s\n' "$out" | sed -n 's/^module refs /        refcnt /p'
	  fail=$((fail + 1)); }

make -s clean >/dev/null 2>&1
# The image of a failed run is kept beside the next run's, since the
# freemap it holds is the reading a loss is diagnosed from on the host.
[ "$fail" -eq 0 ] || cp "$IMG" "$IMG.failed"
[ -z "$mfail" ] || for v in a b c; do cp "$FIXDIR/enospc-share-$v.img" "$FIXDIR/enospc-share-$v.img.failed"; done
[ -z "$smfail$pafail" ] || for v in d e f; do cp "$FIXDIR/enospc-share-$v.img" "$FIXDIR/enospc-share-$v.img.failed"; done
[ "$fail" -gt 0 ] || printf '%s\n' "$out" | command grep -qx 'stream whole' || {
	echo "enospc: COULD-NOT-READ: the guest's kernel log stream lost records: no stream line" >&2
	exit 2; }
[ "$fail" -gt 0 ] || [ -z "$mvoid$smvoid$pavoid" ] || {
	printf '%s\n' "$mvoid" "$smvoid" "$pavoid" | command grep . | sed 's/^/enospc: COULD-NOT-RUN: /' >&2
	exit 2; }
echo "enospc: filled $SIZE, $fail failure(s)"
[ "$fail" -eq 0 ]

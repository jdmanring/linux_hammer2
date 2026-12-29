#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# The cluster's synchronization thread, run where it can be read. Two
# volumes go on the Linux guest. The first run is a lone SLAVE PFS, whose
# thread has nothing to copy: it must start at pfs-create, pass every five
# seconds, and stop at once when the volume is unmounted a moment after a
# pass, because a wakeup that does not reach the sleeper costs the five
# seconds left in its sleep. The second is a MASTER on one volume holding
# a set of files written before a SLAVE with the same cluster id exists on
# the other, so the only way the files reach the slave is the thread. The
# master is then changed while both stay mounted: files removed, a
# directory removed, files rewritten at new sizes, files added and one
# renamed, which is the thread's destroy, replace and insert paths after
# its first copy. Both volumes are checked on the host by fsck_hammer2,
# and the cluster's PFS on each is fingerprinted from `hammer2 -v show`:
# every directory entry's name, inode and type, every inode's size and
# type, and every data block's key and check code. The two must match, and
# each must hold the 40 files the changes leave.
#
# A fake pass to guard against: a thread that never starts passes every
# leak and warning check, so the thread, its passes and its copies are
# each counted rather than assumed.
#
# The fourth phase interrupts one. A stop is read only at the top of the
# thread body and between the deferred directories, so what a stop during
# synchronization costs is the rest of the pass it landed in. The window
# is the pass's own length, and what makes a pass long is a copy the thread
# must carry: a directory written while the slave is mounted reaches the
# slave through the frontend and leaves the thread passes of under a
# millisecond, so a second directory is written with the slave unmounted
# and the thread copies all of it on the remount. The unmount is issued
# once a pass bracket is open and the copy has begun, and the remount must
# finish it. The checks below the bracket check mean nothing without it,
# since an unmount after the pass closed reads as a clean stop that tested
# nothing.
#
# A second one: the warning check reads dmesg for sanitizer reports, and a
# module built against a kernel without KASAN emits none however broken it
# is, so that reading would pass in silence on the wrong kernel. The
# kernel tree's config says what to expect and the built module's imports
# say what it has, and the two are compared, which fails in both
# directions rather than only on an absent report.
#
# The snapshot pass added its own readings: the source and target
# snapshots listed as PFSes while a pass runs, the mutation phase reading
# the slave's media against the snapshot's state rather than the live
# master's, the verify rounds, the idle window after the resume settles,
# which waits for two idle lines after the last idle stamp rather than a
# fixed number of seconds, and the two root tids once idle. H2_CRASH=1
# cuts the guest's power inside the backlog copy and reads both media as
# the cut left them before the restart. H2_SYNC_SNAPSHOT=0 is the negative
# control: the live pass, which must list no snapshot and must write the
# master's state of the mutated set. The run's own report is kept beside
# the klog it copies off, under one stamp, in the fixtures directory.
#
# Exit 2 without the guest, the tools or a kernel tree. H2_FIXTURE_SHARE=1
# starts the guest beside another running domain, as test-fixtures.sh
# does; otherwise another domain is a reason not to.
set -u
# --selftest: every reading of this script is a count of kernel-log lines,
# and a pattern that stops matching its print reads 0 on every run while
# the equality checks pass, as one of test-enospc.sh's readings did, a
# banner spelled from memory. Each print a reading counts is declared once
# below as a sample line, copied from a kept klog where a run has printed
# it, and a sample marked f must match, whole, a format string of a
# kprintf, hprintf or hprintf_each under src/sys/fs/hammer2 outside a comment, with each
# conversion read as the text it prints, so a word after a conversion is
# checked as well as one before it (a kernel line or this script's own
# echo is checked where it comes from; a reading keyed on a function's
# name checks the print is in that function). Each pattern is then
# counted over every sample and a few ordinary lines, against a count
# written for it here: its own sampled print and no other, unless it is
# meant to take in several. A print no sample holds is not seen by that
# count. Then the population, both ways: every pattern the rest of this
# file reads, through klog, grep, an awk pattern or a sed range, quoted
# or not, is either counted here or listed as reading something other
# than the kernel log, and nothing is counted here that the run no longer
# reads. Last, the report's branches that a zero or a missing value
# steers are driven with literal values. Exit 0 pass, 1 fail, 2 with no
# source tree. H2_SRC names another tree, which is how the controls run.
if [ "${1:-}" = "--selftest" ]; then
	src=${H2_SRC:-$(dirname "$0")/../src}/sys/fs/hammer2
	ls "$src"/*.c >/dev/null 2>&1 || {
		echo "cluster: COULD-NOT-RUN: no source tree at $src" >&2; exit 2; }
	t=$(mktemp -d) || exit 2
	trap 'rm -rf "$t"' EXIT
	sfail=0 nsamp=0 npat=0
	# This file without the selftest and without comment lines, so a
	# pattern is looked for where the run uses it.
	command sed '/^if \[ "${1:-}" = "--selftest" \]; then$/,/^fi$/d' "$0" |
	    command grep -v '^[[:space:]]*#' > "$t/rest"
	[ -s "$t/rest" ] || {
		echo "cluster: FAIL: the selftest could not separate itself" >&2
		exit 1; }
	: > "$t/all"; : > "$t/sel"; : > "$t/nk"
	bad() { echo "  FAIL  $*"; sfail=$((sfail + 1)); }
	# Every format string in the tree as an anchored-later ERE, one per
	# line: #if 0 blocks dropped (an #else in one is kept), comments
	# removed (newlines held as \001 so a // comment ends where it did),
	# adjacent literals joined, each conversion turned into the text it
	# prints. A format with no three-letter word of its own matches too
	# much to vouch for a line and is left out.
	awk '/^#[ \t]*if[ \t]+0[ \t]*(\/[*\/].*)?$/ && !d { d = 1; next }
	    d && /^#[ \t]*if/ { d++; next } d && /^#[ \t]*endif/ { d--; next }
	    d == 1 && /^#[ \t]*(else|elif)/ { d = 0; next } !d' "$src"/*.c |
	    command sed 's/\x01//g' | tr '\n' '\001' |
	    command sed -E 's:/\*([^*]|\*+[^*/])*\*+/::g; s://[^\x01]*::g' | tr '\001' ' ' |
	    command grep -oE '(printf(_each)?|pr_[a-z_]+)\(("([^"\\]|\\.)*"[[:space:]]*)+' |
	    awk '{
		s = $0; sub(/^(printf(_each)?|pr_[a-z_]+)\(/, "", s); gsub(/"[[:space:]]*"/, "", s)
		sub(/^"/, "", s); sub(/"[[:space:]]*$/, "", s)
		r = ""; lit = ""
		for (i = 1; i <= length(s); i++) {
			c = substr(s, i, 1)
			if (c == "\\") {
				i++; c = substr(s, i, 1)
				if (c == "n") continue
				if (c == "t") c = "\t"
			} else if (c == "%" && match(substr(s, i), /^%[-+ #0]*[0-9*]*(\.[0-9*]+)?(hh|h|ll|l|z|j|t)?[a-zA-Z%]/)) {
				v = substr(s, i + RLENGTH - 1, 1); i += RLENGTH - 1
				if (v == "d" || v == "i") r = r "-?[0-9]+"
				else if (v == "u") r = r "[0-9]+"
				else if (v == "x" || v == "p") r = r "[0-9a-f]+"
				else if (v == "X") r = r "[0-9A-F]+"
				else if (v == "s") r = r "[^ ]*"
				else if (v == "%") { r = r "%"; lit = lit "%" }
				else r = r ".*"
				lit = lit " "
				continue
			}
			lit = lit c
			if (index("[.()*+?{}|$/", c)) r = r "[" c "]"
			else if (c == "^" || c == "\\") r = r "\\" c
			else r = r c
		}
		if (lit ~ /[A-Za-z][A-Za-z][A-Za-z]/) print r
	    }' > "$t/fmt"
	[ "$(wc -l < "$t/fmt")" -ge 100 ] ||
	    bad "the tree yields $(wc -l < "$t/fmt") format string(s); the extraction has stopped seeing them"
	# sample <origin> <line>: origin f[|<argument word>...] for a print of
	# the module, k for the kernel's own line, h for this script's echo to
	# /dev/kmsg, p for its printf there with each number read as a %s.
	# hprintf's "hammer2: <function>: " lead is allowed before the format.
	sample() {
		nsamp=$((nsamp + 1))
		printf '%s\n' "$2" >> "$t/all"
		case $1 in
		f|f\|*)
			# An argument word must be a string literal in the tree;
			# in the line it stands as one word, as a %s reads.
			l=${2#*] }; o=$1
			while [ "$o" != "${o#*|}" ]; do
				o=${o#*|}; w=${o%%|*}
				command grep -qF "\"$w\"" "$src"/*.c ||
				    bad "no argument \"$w\" in $src for \"${2#*] }\""
				case $l in *"$w"*) l=${l%%"$w"*}ARG${l#*"$w"} ;; esac
			done
			L=$l awk 'BEGIN { l = ENVIRON["L"]; p = "^(hammer2: [a-z0-9_]+(\\([^)]*\\))?: )?" }
			    l ~ (p $0 "$") { f = 1; exit } END { exit !f }' "$t/fmt" ||
			    bad "no format string in $src prints \"${2#*] }\"" ;;
		h)
			command grep -qF "echo \"${2#*] }\" > /dev/kmsg" "$t/rest" ||
			    bad "this script no longer echoes \"${2#*] }\"" ;;
		p)	# this script's printf to the kernel log, each number a %s
			f=$(printf '%s\n' "${2#*] }" | command sed 's/ [0-9][0-9]*/ %s/g')
			command grep -qF "printf \"$f\\n\"" "$t/rest" ||
			    bad "this script no longer prints \"$f\" to the kernel log" ;;
		k) ;;
		*) bad "sample with no origin: $2" ;;
		esac
	}
	# pat <kind> <pattern> <count>: g grep, E grep -E, s grep on the line
	# without its stamp, a awk; count is how many samples it must match.
	pat() {
		npat=$((npat + 1))
		printf '%s\n' "$2" >> "$t/sel"
		case $1 in
		g) n=$(command grep -c -- "$2" "$t/all") ;;
		E) n=$(command grep -c -E -- "$2" "$t/all") ;;
		s) n=$(command sed 's/^\[[^]]*\] //' "$t/all" | command grep -c -- "$2") ;;
		a) n=$(RE=$2 awk 'BEGIN { re = ENVIRON["RE"] } $0 ~ re { n++ } END { print n + 0 }' "$t/all") ;;
		*) n=x ;;
		esac
		[ "$n" = "$3" ] || bad "'$2' matches $n sample line(s), $3 expected"
	}
	nk() { printf '%s\n' "$1" >> "$t/nk"; }	# a pattern that reads no kernel log
	# Ordinary lines no pattern may match, from a healthy run's klog.
	sample k '[   27.989326] hammer2: loading out-of-tree module taints kernel.'
	sample k '[   28.108847] hammer2: hammer2_pfsfree: freeing pmp ffff8e4d59600000'
	sample k '[  118.888555] hammer2: h2_bulkfree_sync: range 0000000014400c00-0000000200000000'
	# The prints, each from a kept klog unless marked.
	sample 'f' '[   44.396232] hammer2_sync_slaves: error 524288'
	sample 'f' '[   74.858182] sync_slaves pfs CL clindex 0'
	sample 'f' '[   74.858321] sync_slaves error 0 defer 0000000000000000'
	sample 'f' '[  311.165932] syncsnap: collapse of 0000000000005200/9 on demand at 1'
	sample 'f' '[  795.434272] sync_interflush: clindex 1 mode 2 chain 1 error 00000000'
	sample 'f' '[  795.653465] sync_flush: clindex 1 15580 kept chain(s) left modified'
	sample 'f' '[   80.080920] syncsnap: begin clindex 0'
	sample 'f' '[   23.697866] syncsnap: stale CL.h2sync-src deleted'; sample k '[  104.117474] syncsnap: delete CL.h2sync-src error 28'
	sample 'f|taken' '[   80.134010] syncsnap: target CL.h2sync-tgt taken'
	sample 'f|kept' '[ 1079.518307] syncsnap: target CL.h2sync-tgt kept'
	# Built from the format: no kept run has printed it.
	sample 'f' '[   80.134010] syncsnap: target CL.h2sync-tgt error 28'
	sample 'f|equal' '[  132.270550] syncsnap: snapshot CL.h2sync-tgt blockset equal'
	sample 'f|stale' '[  158.884609] syncsnap: snapshot CL.h2sync-tgt blockset stale'
	sample 'f' '[   80.137678] syncsnap: pass clindex 0 src 1 tid 0000000000000757'
	sample 'f' '[   80.265529] START_SCAN IP=cfe0d9759ca98001 chain=0000000000000000 (ffffffffffffffff) end ffffffffffffffff beg 0000000000000000'
	sample 'f' '[   80.322416] filekeys n<0 0  n==0 0  n>0 7  acted 315 failed 0 last 0 kept 0 sweep 0 iters 316 exit 1 replaced 0 destroyed 0 rescan 0 feed_ms 126 first_ms 0 merge_ms 56 fifo 512'
	sample 'f' '[   80.327580] syncthr: update inode 00000000d397a5d8 (0x0000000000000533)'
	sample 'f' '[   81.949975] syncsnap: root stamp without a rescan'
	sample 'f' '[   68.138483] syncsnap: root stamp failed on demand'
	sample 'f' '[   82.013652] syncsnap: verify clindex 0 round 1 acted 626 failed 0 kept 0 error 0'
	sample 'f' '[ 1635.085431] syncsnap: verify clindex 1 round 1 acted 42174 failed 1 kept 0 error 0'
	sample 'f|keys over' '[   82.013657] syncsnap: carried round clindex 0 round 2: keys over'
	sample 'f' '[  109.043185] syncsnap: narrowed clindex 0 round 2 keys 7'
	sample 'f' '[   82.223111] syncsnap: verified clindex 0 rounds 2'
	sample 'f' '[  431.890130] syncsnap: newer clindex 1 rounds 1 kept 24 acted 13'
	sample 'f' '[   44.391628] syncsnap: unverified clindex 0 rounds 1 acted 616 failed 0 error 524288'; sample 'f' '[  201.943514] syncsnap: unverified clindex 1 rounds 2 acted 0 failed 0 error 0'; sample 'f' '[  200.600687] hammer2: sync clindex 1: a change reached one of master and slave alone, comparing every inode'
	sample 'f' '[ 1054.337312] syncsnap: interrupted clindex 1 rounds 1 acted 43516'
	sample 'f' '[ 1129.577815] syncsnap: detached clindex 1 rounds 2 acted 0'
	sample 'f' '[   82.253859] syncsnap: end clindex 0'
	sample 'f' '[   87.760589] syncsnap: idle clindex 0 master 0000000000000752 slave 0000000000000160'
	# Built from the format: no kept run has printed either yet.
	sample 'f|eligible' '[  120.100000] syncsnap: prune clindex 1 eligible veto 0000 gen 000000000000005d last 0000000000000049'
	sample 'f|unpruned' '[  190.100000] syncsnap: prune clindex 1 unpruned veto 0030 gen 0000000000000061 last 000000000000005d'
	# Built from the format: lever 2's skip, which no kept run has printed.
	sample 'f' '[  300.000000] syncsnap: pruning clindex 1 below 000000000000005d'
	sample 'f|snapshot' '[  322.000000] syncsnap: ranges clindex 1 snapshot fed 196 skipped 196 total 196'
	sample 'f|live' '[  330.000000] syncsnap: ranges clindex 1 live fed 0 skipped 0 total 196'
	sample 'f' '[  322.100000] syncsnap: range 8000000000000000/62 against 8000000000000000/63, scan ended'
	sample 'f' '[  160.200000] syncsnap: hook 3 clindex 1'
	sample 'f' '[  130.000000] syncsnap: stale slot flushed for CL.h2sync-tgt status 00000000'
	sample 'f' '[  160.300000] syncsnap: veto writer 1 held'
	# Built from kernel/params.c's format: sync_prune set.
	sample k '[   27.990000] Setting dangerous option sync_prune - tainting kernel'
	sample 'f' '[  180.300000] syncsnap: veto writer 1 released'
	sample h '[  160.100000] h2probe: veto hook begin'
	sample h '[  200.100000] h2probe: veto hook end'
	sample 'f' '[   87.760594] syncsnap: idlestamp clindex 0 tid 0000000000000752'
	sample 'f' '[  390.497355] syncsnap: kept absent 000000000001b7e0/1 tid 00000000000c4241 cut 0000000000000009 focus e47f9043743c8001'
	sample 'f' '[  436.972415] destroy focus 0000000000000000/-1 local 0000000000020000/3 last 0000000000010000'
	sample 'f' '[26306.449813] destroy rec 000000006c06e41c/00000000ecff1376 slave 1 4.952c5ca9c9858001'
	sample 'f' '[  395.018300] didbreak'; sample 'f' '[  410.170126] filekeys n<0 4432  n==0 12714  n>0 24086  acted 227359 failed 440 last 2048 kept 440 sweep 0 iters 257 exit 6 replaced 20 destroyed 8027 rescan 57 feed_ms 8 first_ms 0 merge_ms 8 fifo 512'
	# Built from the format: no kept run has printed either.
	sample 'f' '[  432.000000] syncsnap: newer inode 0000000000000534'
	sample 'f' '[  433.000000] syncsnap: reinsert 0000000000000534/1 under newer inode 0000000000000532'
	sample 'f|deleted' '[ 1050.934917] syncsnap: scan parent 0000000000008000/15 deleted, scan ended'
	sample 'f' '[ 1054.347917] syncsnap: unmount deleted CL.h2sync-src error 0'
	sample 'f' '[ 1286.780555] syncsnap: narrow alter destroyed 0000000000002b74 error 0'
	sample 'f' '[   49.829250] syncthr: rescan all clindex 1'
	sample 'f' '[  144.678985] syncsnap: root scan capped, resume 000000000000b414 end 0'
	# Built from the format: a cap with neither cursor holding a key.
	sample 'f' '[  144.700000] syncsnap: root scan capped, resume ffffffffffffffff end 1'
	sample 'f' '[  886.179769] hammer2: hammer2_unmount_scrap: scrapping unflushed indirect 8000000000000000/62 flags 00046102'
	# Built from the format: the lead hprintf prints under HAMMER2_INVARIANTS,
	# which no kept run has printed.
	sample 'f' '[  886.179769] hammer2: hammer2_unmount_scrap(umount|1234): scrapping unflushed indirect 8000000000000000/62 flags 00046102'
	# Built from the format: no kept run has printed it yet.
	sample 'f' '[  886.200000] hammer2: hammer2_unmount_helper: unmount scrapped 5130 chain(s): 5110 inode 20 indirect 0 data 0 other, inode keys 0000000000006600-0000000000007cff'
	grep -q 'hprintf_each("unmount scrapped %d chain' "$src"/hammer2_vfsops.c ||
	    bad "no unlimited \"unmount scrapped\" summary in $src/hammer2_vfsops.c"
	sample k '[   40.907752] WARNING: possible circular locking dependency detected'
	sample k '[43173.515795] WARNING: drivers/gpu/drm/drm_atomic_helper.c:1927 at drm_atomic_helper_wait_for_vblanks.part.0+0x22e/0x270, CPU#4: kworker/4:2/6661'
	sample k '[25202.064358] WARNING: possible recursive locking detected'
	sample k '[25486.472663] BUG: KASAN: vmalloc-out-of-bounds in hammer2_chain_drop+0x147e/0x1ac0 [hammer2]'
	sample k '[25208.475637] Oops: general protection fault, probably for non-canonical address 0xdffffc0000000000: 0000 [#1] SMP KASAN NOPTI'
	sample k '[  953.750790] UBSAN: shift-out-of-bounds in hammer2_bulkfree.c:1222:10'
	# N8d's lines, built from their formats: no kept run has printed them.
	sample 'f' '[  300.100000] syncsnap: pruned verification clindex 1 keeps CL.h2sync-tgt, 2 since taken'
	sample 'f' '[  300.200000] syncsnap: audit clean clindex 1 after 11 pruned verifications, kept newer 1'
	sample 'f' '[  300.600000] syncsnap: prune off clindex 1: disabled'
	sample 'f' '[  300.700000] syncsnap: prune alter destroyed 0000000000001234 in 0000000000001000-0000000000001fff error 0 cached 2'
	sample 'f' '[  300.750000] syncsnap: prune alter raised 0000000000001234 in 0000000000001000-0000000000001fff tid 000000000000a046 error 0 cached 2'
	sample 'f' '[  300.800000] syncsnap: prune alter found no inode in 0000000000001000-0000000000001fff error 0 cached 3'
	# pr_warn and pr_info, which the format list does not read.
	sample k '[  300.300000] hammer2: syncsnap: audit void clindex 1 acted 0 kept absent 1: the frontend wrote the slave'
	sample k '[  300.400000] hammer2: syncsnap: audit unread clindex 1 failed 1 error 0'
	sample k '[  300.500000] hammer2: syncsnap: prune missed clindex 1 acted 1 kept absent 0 after 2 pruned verifications; pruning disabled'
	sample k '[  300.900000] hammer2: sync audit held 20000 ms'
	sample k '[  301.000000] hammer2: sync audit hold ended'
	sample k '[  299.500000] hammer2: sync audit early held 20000 ms'
	sample k '[  299.600000] hammer2: sync audit early hold ended'; sample k '[  299.700000] hammer2: sync scan held 2000 ms'
	for f in 'pr_info("hammer2: syncsnap: audit void clindex %d acted %d kept absent %d: the frontend wrote the slave' \
	    'pr_info("hammer2: syncsnap: audit unread clindex %d failed %d error %d' \
	    'pr_warn("hammer2: syncsnap: prune missed clindex %d acted %d kept absent %d after %d pruned verifications; pruning disabled' \
	    'HAMMER2_DEBUG_HOLD(hammer2_sync_audit_hold_ms, "sync audit")'; do
		command grep -qF "$f" "$src"/hammer2_synchro.c || bad "no $f in $src/hammer2_synchro.c"
	done
	# The early hold's call wraps after its first argument.
	command grep -qF 'HAMMER2_DEBUG_HOLD(hammer2_sync_audit_early_ms,' "$src"/hammer2_synchro.c &&
	    command grep -qF '"sync audit early");' "$src"/hammer2_synchro.c ||
	    bad "no early audit hold in $src/hammer2_synchro.c"
	command grep -qF 'pr_info("hammer2: %s held %u ms' "$src"/hammer2_vfsops.c && command grep -qF 'pr_info("hammer2: %s hold ended' "$src"/hammer2_vfsops.c ||
	    bad "no debug hold's two lines in $src/hammer2_vfsops.c"
	sample k '[  311.000000] hammer2: sync live defer held 20000 ms'
	sample k '[  331.000000] hammer2: sync live defer hold ended'
	sample 'f' '[  331.100000] syncthr: inum 0000000000000405 held, deferral left for the next pass'
	sample h '[  310.000000] h2probe: live hold begin'
	command grep -qF 'HAMMER2_DEBUG_HOLD(hammer2_sync_live_defer_hold_ms, "sync live defer");' "$src"/hammer2_synchro.c ||
	    bad "no live deferral hold in $src/hammer2_synchro.c"
	sample h '[  299.000000] h2probe: audit begin'
	sample h '[  301.100000] h2probe: audit end'
	sample h '[  302.000000] h2probe: audit newer-act write'
	sample h '[  301.900000] h2probe: sync_prune off'
	sample h '[  307.000000] h2probe: sync_prune on'
	sample h '[  489.031291] h2probe: bigdir write start'
	sample h '[  757.721149] h2probe: bigdir write end'
	sample p '[   80.400000] h2mem: 3512345 123456'
	# The patterns, with how many of the lines above each must match.
	pat g 'hammer2_sync_slaves: error' 1
	pat g 'sync_slaves pfs CL' 1
	pat g 'syncsnap: collapse of .* on demand' 1
	pat g 'syncsnap: stale CL.h2sync-src deleted' 1; pat g 'syncsnap: stale CL.h2sync-src deleted$' 1; pat g 'syncsnap: delete CL.h2sync-src error 28' 1
	pat g 'syncsnap: target .* taken' 1
	pat g 'syncsnap: target .* kept' 1
	pat g 'syncsnap: target .* error' 1
	pat g 'syncsnap: snapshot .* blockset equal' 1
	pat g 'syncsnap: snapshot .* blockset stale' 1
	pat E 'syncsnap: snapshot [^ ]*\.h2sync-tgt blockset (equal|stale)' 2
	pat g 'syncsnap: pass clindex' 1
	pat g 'syncsnap: prune clindex' 2
	pat g 'syncsnap: prune clindex .* eligible ' 1
	pat g 'syncsnap: pruning clindex' 1
	pat a 'syncsnap: ranges clindex' 2
	pat a 'syncsnap: ranges clindex .* snapshot ' 1
	pat a 'syncsnap: ranges clindex .* live ' 1
	pat g 'syncsnap: hook ' 1
	pat g 'Setting dangerous option sync_prune' 1
	pat g 'syncsnap: stale slot flushed' 1
	pat g 'syncsnap: hook 5 clindex' 0
	pat g 'syncsnap: veto writer .* held' 1
	pat g 'syncsnap: veto writer .* released' 1
	pat g 'h2probe: veto hook begin' 1
	pat g 'h2probe: veto hook end' 1
	pat g 'filekeys' 2
	pat s '^filekeys' 2
	pat g 'syncthr: update inode' 1
	pat g 'root stamp failed on demand' 1
	pat g 'h2mem: ' 1
	pat a '\] h2mem: [0-9]+ [0-9]+$' 1
	pat g 'syncsnap: verified' 1
	pat g 'syncsnap: verified clindex' 1
	pat g 'syncsnap: newer clindex' 1
	pat g 'syncsnap: unverified' 2; pat g 'syncsnap: unverified .* acted 0 failed 0 error 0$' 1; pat g 'comparing every inode' 1
	pat g 'syncsnap: unverified clindex' 2
	pat g 'syncsnap: interrupted' 1
	pat g 'syncsnap: interrupted clindex' 1
	pat g 'syncsnap: detached clindex' 1
	pat g 'syncsnap: end clindex' 1
	pat g 'syncsnap: idle clindex' 1
	pat g 'syncsnap: idlestamp' 1
	pat g 'syncsnap: kept absent' 1
	pat g 'destroy rec' 1
	pat g 'syncsnap: newer inode' 1
	pat g 'syncsnap: reinsert' 1
	pat g 'syncsnap: scan parent .* deleted' 1
	pat g 'syncsnap: unmount deleted CL.h2sync-src error 0' 1
	pat g 'syncsnap: narrow alter destroyed [0-9a-f]* error 0$' 1
	pat g 'syncthr: rescan all' 1
	pat a 'syncthr: rescan all clindex' 1
	pat g 'unmount scrapped [0-9]* chain' 1
	pat g 'WARNING.*drivers/gpu/drm/' 1
	pat g 'drivers/gpu/drm/' 1
	pat E 'WARNING|BUG:|UBSAN:|KASAN|Oops|circular locking|possible recursive' 6
	pat g 'didbreak\|iters [0-9]* exit 6 ' 2
	# A display filter for the crash run's last lines: begin, stale, three
	# target lines, pass, verify, verified, unverified, newer clindex,
	# newer inode, end.
	pat E 'syncsnap: (begin|stale|target|pass|verify|verified|unverified|newer|end)' 15
	pat g 'h2probe: bigdir write start' 1
	pat a 'syncsnap: pruned verification clindex' 1
	pat g 'syncsnap: pruned verification clindex' 1
	pat a 'syncsnap: audit clean clindex' 1
	pat a 'syncsnap: audit void clindex' 1
	pat a 'syncsnap: audit unread clindex' 1
	pat a 'syncsnap: prune missed clindex' 1
	pat g 'syncsnap: prune missed clindex' 1
	pat a 'syncsnap: prune off clindex [0-9]*: disabled' 1
	pat g 'syncsnap: prune off clindex' 1
	pat a 'syncsnap: prune alter destroyed' 1
	pat a 'syncsnap: prune alter raised' 1
	pat a 'syncsnap: prune alter (destroyed|raised)' 2
	pat a 'syncsnap: prune clindex [0-9]* eligible' 1
	pat a 'syncsnap: prune alter found no inode' 1
	pat a 'syncsnap: (audit (clean|void|unread)|prune missed) clindex' 4
	pat g 'hammer2: sync audit held' 1
	pat g 'hammer2: sync audit hold ended' 1
	pat g 'hammer2: sync audit early held' 1
	pat g 'hammer2: sync audit early hold ended' 1; pat g 'sync scan held' 1
	pat g 'hammer2: sync live defer held' 1
	pat g 'hammer2: sync live defer hold ended' 1
	pat a 'hammer2: sync live defer hold ended' 1
	pat a 'h2probe: live hold begin' 1
	pat a 'deferral left for the next pass' 1
	pat a 'h2probe: audit begin' 1
	pat a 'h2probe: audit end' 1
	pat a 'h2probe: audit newer-act write' 1
	pat a 'h2probe: sync_prune off' 1
	pat a 'h2probe: sync_prune on' 1
	pat a 'syncsnap: (verified|newer|unverified|interrupted|detached) clindex' 6
	pat g 'h2probe: bigdir write end' 1
	pat a 'START_SCAN' 1
	pat a 'root stamp without a rescan' 1
	pat a 'sync_slaves error' 1
	pat a 'syncsnap: begin' 1
	pat a 'syncsnap: end' 1
	pat a 'root scan capped, resume .* end 0 *$' 1
	pat a 'syncsnap: begin clindex' 1
	pat a 'syncsnap: pass clindex' 1
	pat a 'syncsnap: target' 3
	pat a 'syncsnap: verify clindex' 2
	pat a 'syncsnap: verify clindex .* round 1 ' 2
	pat a 'syncsnap: verify clindex 1 round 1 ' 1
	pat a 'syncsnap: carried round clindex' 1
	pat a 'syncsnap: narrowed clindex' 1
	pat a 'syncsnap: (verified|newer|unverified|interrupted|detached) clindex' 6
	pat a 'syncsnap: (begin|verified|newer|unverified|interrupted|detached|idle) clindex|h2probe: bigdir write end' 9
	pat a 'syncsnap: end clindex' 1
	pat a 'sync_interflush: clindex' 1
	pat a 'kept chain.s. left modified' 1
	pat a 'syncsnap: idle clindex' 1
	pat a 'syncsnap: idlestamp' 1
	pat a 'syncsnap: kept absent ' 1
	pat a 'syncsnap: scan parent .* deleted' 1
	pat a '^\[[^]]*\] filekeys ' 2
	pat a 'destroy focus 0000000000000000\/-1 local .* last ' 1
	# Resets the kept-absent reading: filekeys, START_SCAN, the two
	# sync_slaves lines with a space after the name, pass, update inode.
	pat a 'filekeys |START_SCAN|sync_slaves |syncsnap: pass |syncthr: update inode' 7
	# What else this file greps or matches, none of it the kernel log.
	nk '"$1"'; nk '"^$1( |$)"'; nk '"$GUEST"'	# the helpers' own argument, the guest's name
	nk "'^<'"; nk "'^>'"; nk "'^[<>]'"; nk "' FILE\$'"	# diff and file(1) output
	nk "'__asan'"; nk "'__ubsan'"; nk "'CONFIG_KASAN=y'"	# nm and the kernel config
	nk "'^cluster-umount ok'"; nk "'^rmmod ok'"; nk "'^crash-armed'"; nk '"COULD-NOT-RUN"'	# this run's own output
	nk "'^stream '"; nk 'whole'	# kmsg-stream.sh --end's verdict, in this run's output
	nk "'^h2nod'"; nk "'^h2nod-CL'"; nk "'^h2nod-LONE'"; nk "'^hammer2'"; nk "' type hammer2'"; nk '" type hammer2"'	# ps, lsmod, mount
	nk "'h2sync-src'"; nk "'h2sync-tgt'"; nk 'CLflags'	# pfs-list
	nk "'blockref ('"; nk "'^data '"; nk "'^dirent \"q[0-9]*\" '"; nk "'^dirent \"b[0-9]*\" '"; nk "'([0-9]* inode, [0-9]* indirect, [0-9]* data, [0-9]* dirent)'"	# show and fsck
	nk "'filename \"CL\"'"; nk "'filename \"CL.h2sync-src\"'"; nk "'filename \"CL.h2sync-tgt\"'"; nk "'filename \"m[0-9]\"\$'"; nk "'filename \"new[0-9]\"\$'"
	nk '/^ *data\.[0-9]/'; nk '/^ *dirent\.[0-9]/'; nk '/^ *(indirect|empty)\.[0-9]/'; nk '/^ *inode\.[0-9]/'
	nk '/^ *} \(inode\.[0-9]*, "CL"\)/'; nk '/filename "CL"$/'; nk '/filename "[^"]*\.h2sync-(src|tgt)"$/'; nk '/xxh=/'; nk '/mod=/'
	nk '/^MemAvailable:/'; nk '/^Slab:/'; nk '/debug_locks:/'	# /proc/meminfo and lockdep_stats
	nk '/filename "CL\.h2sync-tgt"$/'; nk '/^ *} \(inode\.[0-9]*, "CL\.h2sync-tgt"\)/'; nk '/^ *[a-z]+\.[0-9]+ +[0-9a-f]+ /'	# show, the target's held space
	# The clear's marker is spelled in two pieces: test-inventory.sh allows
	# it named only at the host's read, and this line reads nothing.
	nk 'hammer2'; nk 'kmemleak-''cleared'; nk '.'	# kmemleak's report, this run's output, a count of domains
	nk "'FAIL'"	# the selftest's own output, read by the guard below
	# The population. Each read is extracted in the quoting it has in the
	# rest of the file, an unquoted one included, klog's argument
	# normalized to the PFS it names.
	{
		command grep -oE "(^|[[:space:](])klog +('[^']+'|\"[^\"]+\"|[^'\"[:space:]][^[:space:])\"';|]*)" "$t/rest" |
		    command sed -E "s/^[[:space:](]*klog +//; s/^['\"](.*)['\"]\$/\\1/; s/\\\$1/CL/"
		command grep -oE "grep( +-[a-zA-Z0-9]+| +-[mABC] +[0-9]+| +--)* +('[^']+'|\"[^\"]+\"|[^-'\"[:space:]][^[:space:])|;]*)" "$t/rest" |
		    command sed -E "s/^grep( +-[a-zA-Z0-9]+| +-[mABC] +[0-9]+| +--)* +//" | while IFS= read -r q; do
			case $q in \'*) q=${q#?}; q=${q%?}; command grep -qxF -- "$q" "$t/sel" && { echo "$q"; continue; }; q="'$q'" ;; esac
			echo "$q"; done
		command grep -oE "(^|[{};'&|(])[[:space:]]*!?/([^/\\]|\\\\.)+/[[:space:]]*(\\{|&&)|&&[[:space:]]*/([^/\\]|\\\\.)+/" "$t/rest" |
		    command sed -E "s/^[{};'&|([:space:]]*!?//; s/[[:space:]]*(\\{|&&)\$//; s/^&&[[:space:]]*//" |
		    while IFS= read -r q; do
			r=${q#/}; r=${r%/}; command grep -qxF -- "$r" "$t/sel" && echo "$r" || echo "$q"; done
		command grep -oE "sed -n '/[^/]+/,/[^/]+/p'" "$t/rest" |
		    command sed -E "s|^sed -n '/([^/]+)/,/([^/]+)/p'|\\1\\n\\2|"
	} | sort -u > "$t/read"
	[ "$(wc -l < "$t/read")" -ge 40 ] || bad "the population is $(wc -l < "$t/read") read(s); the extraction has stopped seeing them"
	while IFS= read -r q; do
		command grep -qxF -- "$q" "$t/sel" || command grep -qxF -- "$q" "$t/nk" ||
		    bad "the run reads $q and nothing here counts or lists it"
	done < "$t/read"
	sort -u "$t/sel" "$t/nk" | while IFS= read -r q; do
		command grep -qxF -- "$q" "$t/read" || echo "$q"; done > "$t/gone"
	while IFS= read -r q; do bad "counted or listed here, read nowhere in the run: $q"; done < "$t/gone"
	# The report's branches, driven with literal values through the
	# functions the report calls.
	W=$t/w; mkdir "$W"
	eval "$(command sed -n '/^val() {/p; /^memline() {/,/^}/p; /^keptabsent() {/,/^}/p; /^markvoid() {/,/^}/p' "$0")"
	command -v memline >/dev/null && command -v keptabsent >/dev/null && command -v markvoid >/dev/null ||
	    bad "the report's memline, keptabsent and markvoid functions are not found"
	fail=0; checks=0
	check() { checks=$((checks + 1)); [ "$2" = 0 ] || fail=$((fail + 1)); }
	for v in 5 0 missing x; do
		if [ $v = missing ]; then : > "$W/out"; else
			printf 'change-1-mem-samples %s\nchange-1-mem-window-samples 9\nchange-1-mem-baseline-kb 1 2\nchange-1-mem-avail-min-slab-max-kb 3 4\n' $v > "$W/out"; fi
		l=$(memline 1)
		case $v:$l in
		5:*baseline*"samples=5 inside the pass of 9 taken"*) ;; 0:*"void, samples=0 inside the pass of 9 taken"|missing:*void*|x:*void*) ;;
		*) bad "memline with samples $v printed: $l" ;;
		esac
	done
	for v in missing:missing 0:missing 3:0 3:2 3:missing; do
		: > "$W/out"
		[ "${v%:*}" = missing ] || echo "kept-absent ${v%:*}" >> "$W/out"
		[ "${v#*:}" = missing ] || echo "kept-absent-skips ${v#*:}" >> "$W/out"
		fail=0; checks=0; l=$(keptabsent; echo "checks=$checks fail=$fail")
		case $v:$l in
		missing:missing:*"did not run: none"*checks=0*|0:missing:*"did not run: 0"*checks=0*) ;;
		3:0:*checks=1\ fail=0) ;;
		3:2:*checks=1\ fail=1|3:missing:*checks=1\ fail=1) ;;
		*) bad "keptabsent with $v gave: $l" ;;
		esac
	done
	# The marked-set void: short of the depth, at it, past it, a value
	# that is not a number, and no line at all; then at the depth with
	# the backlog begun after an unverified pass, and with no line saying
	# which. Only the two that reach the depth after a verified pass may
	# print nothing.
	for v in 1001:1:short 11000:1:at 11012:1:past x:1:short missing:1:short 11012:0:unverified 11012:missing:unverified; do
		d=${v%%:*} p=${v#*:}; p=${p%:*}
		: > "$W/out"
		[ "$d" = missing ] || echo "interrupt-stop-copied $d wanted 11000 after 3 s" > "$W/out"
		[ "$p" = missing ] || echo "prebacklog-verified $p after 4 s" >> "$W/out"
		l=$(markvoid)
		case ${v##*:}:$l in
		short:*"before the pass reached the marked set") ;;
		unverified:*"after a pass that did not verify"*) ;;
		at:|past:) ;;
		*) bad "markvoid with $d and prebacklog $p gave: ${l:-nothing}" ;;
		esac
	done
	# The memory samples inside a pass, over a log with the guest's kl
	# replaced: samples on both sides of the pass and none in it read 0;
	# a lower MemAvailable and a higher Slab outside the pass are not
	# the reading; a begin that no end closes gives its samples up to
	# the begin that one does; an end with no begin before it, a pass
	# that began ahead of the line the reading starts at, is passed
	# over; and a pass that never ends reads 0.
	eval "$(command sed -n '/^memin() {/,/^}/p' "$0")"
	command -v memin >/dev/null || bad "the guest's memin function is not found"
	B='[   80.000000] syncsnap: begin clindex 0'; E='[   82.000000] syncsnap: end clindex 0'
	m() { printf '[   %s] h2mem: %s %s\n' "$1" "$2" "$3"; }
	kl() { cat "$t/pair"; }
	for v in none inside aborted orphan noend; do
		case $v in
		none) { m 79.8 900 10; echo "$B"; echo "$E"; m 82.2 800 20; } > "$t/pair"; w="0 0 0" ;;
		inside) { m 79.8 100 999; echo "$B"; m 80.2 700 30; m 80.4 600 20; echo "$E"; m 82.2 50 9999; } > "$t/pair"; w="2 600 30" ;;
		aborted) { echo "$B"; m 80.2 100 999; echo "$B"; m 80.4 500 40; echo "$E"; } > "$t/pair"; w="1 500 40" ;;
		orphan) { m 79.6 100 999; echo "$E"; echo "$B"; m 80.4 500 40; echo "$E"; } > "$t/pair"; w="1 500 40" ;;
		noend) { echo "$B"; m 80.2 700 30; } > "$t/pair"; w="0 0 0" ;;
		esac
		l=$(memin 0)
		[ "$l" = "$w" ] || bad "memin over a log with samples $v gave: ${l:-nothing}, $w expected"
	done
	# The target pairing: two targets taken, one with its print and one
	# without, and an errored target's print between, which a count of
	# prints against targets taken would have passed.
	l=$(command grep -m1 '^	echo "snap-target-prints ' "$0")
	printf '%s\n' 'syncsnap: snapshot CL.h2sync-tgt blockset equal' \
	    'syncsnap: target CL.h2sync-tgt taken' 'syncsnap: snapshot CL.h2sync-tgt blockset stale' \
	    'syncsnap: target CL.h2sync-tgt error 5' 'syncsnap: target CL.h2sync-tgt taken' > "$t/pair"
	kl() { cat "$t/pair"; }	# the guest's kl reads its klog through kmsg-stream.sh
	l=$(eval "${l#	}")
	[ "$l" = "snap-target-prints 1" ] || bad "the target pairing over taken, errored and unprinted targets gave: ${l:-nothing}"
	# cluster-wire.sh carries the same program, which this case is the
	# only run of, so the two are compared character for character.
	l=$(command grep -m1 '^	echo "snap-target-prints ' "$0" | command sed -n "s/.*awk '\\([^']*\\)'.*/\\1/p")
	w=$(command grep -m1 '^echo "snap-target-prints ' "$(dirname "$0")/cluster-wire.sh" 2>/dev/null | command sed -n "s/.*awk '\\([^']*\\)'.*/\\1/p")
	[ -n "$l" ] && [ "$l" = "$w" ] || bad "cluster-wire.sh's target pairing is not this file's: ${w:-not found}"
	echo "cluster: selftest, $nsamp sample(s), $npat pattern(s), $(wc -l < "$t/read") read(s), $sfail failure(s)"
	[ "$sfail" -eq 0 ]
	exit $?
fi
# Every run checks its own patterns first, before the build or a guest:
# a pattern that no longer matches its print would read clean by not
# seeing. The prints are checked against this tree's src/, also under
# H2_KO, and never against an H2_SRC left in the environment; the
# selftest's last line goes into the report.
selftest=$(H2_SRC= bash "$0" --selftest 2>&1)
case $? in
0) selftest=$(printf '%s\n' "$selftest" | tail -n 1) ;;
2)	echo "cluster: COULD-NOT-RUN: no source tree beside this script to check" >&2
	echo "          its readings against; run it from the repository." >&2
	exit 2 ;;
*)	printf '%s\n' "$selftest" | command grep 'FAIL' >&2
	echo "cluster: COULD-NOT-RUN: a reading no longer matches the line it" >&2
	echo "          reads, so this run could report clean by not seeing." >&2
	echo "          Run: bash $0 --selftest" >&2
	exit 2 ;;
esac
FIXDIR=${H2_FIXTURE_DIR:-$HOME/Projects/systems/linux_hammer2-data/fixtures}
GUEST=${H2_GUEST:-artix-s6-kde}
GUEST_SSH=${H2_GUEST_SSH:-root@192.168.122.16}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
KDIR=${KDIR:-/lib/modules/$(uname -r)/build}
NEWFS=${H2_NEWFS:-$(command -v newfs_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/newfs_hammer2")}
HAMMER2=${H2_HAMMER2:-$(command -v hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/hammer2")}
FSCK=${H2_FSCK:-$(command -v fsck_hammer2 2>/dev/null || echo "$HOME/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2")}
# H2_PASS_TREE=N replaces the phases with one question: what one
# snapshot-form pass costs over a tree of N files when one file changed,
# read against the thread's cadence of 5.12 s, which a commit acknowledged
# by a pass would wait out (doc/CLUSTER_PROTOCOL_DESIGN.md, candidate 5).
# The tree is written through the cluster, whose frontend writes both
# elements, in H2_TREE_FANOUT directories by H2_TREE_WRITERS shells as
# million-tree.sh writes it; then H2_PASS_CHANGES times one file is
# rewritten on the master alone and the slave returned, and the thread's
# next pass is read from its begin, pass, verdict and end lines.
TREE=${H2_PASS_TREE:-0}
TREE_FAN=${H2_TREE_FANOUT:-1000}
TREE_WRITERS=${H2_TREE_WRITERS:-4}
PASS_CHANGES=${H2_PASS_CHANGES:-3}
if [ "$TREE" = 0 ]; then IMGSIZE=2G; RUNSECS=600; else IMGSIZE=8G; RUNSECS=14400; fi
# A KASAN kernel takes the default shape past 600 s: 709 s from the bigdir
# write to the last unmount in cluster-run-20261028-135130, which passed
# under a longer H2_RUN_TIMEOUT, and a run without one read a write still
# advancing as a hang. The bound follows the tree rather than each caller.
grep -qx 'CONFIG_KASAN=y' "$KDIR/.config" 2>/dev/null && RUNSECS=$((RUNSECS * 4))
# Phase 3c waits out up to 2K + 6 passes, about 5 s each on the default
# shape, which took a debug run's noaudit control past 600 s (611 s, the
# guest's last unmount done, in N8d's trial 2).
case ${H2_AUDIT:-0}:${H2_PRUNE_K:-12} in
0:*|*:*[!0-9]*) ;;
*) RUNSECS=$((RUNSECS + (2 * ${H2_PRUNE_K:-12} + 6) * 10)) ;;
esac
# Phase 3d waits up to 120 s for the hold, 60 s for the create and 120 s
# for the stamps to meet.
[ "${H2_LIVE_HOLD:-0}" = 0 ] || RUNSECS=$((RUNSECS + 300)); [ "${H2_FAULT:-0}${H2_FAULT2:-0}" = 00 ] || RUNSECS=$((RUNSECS + 120))
RUN="timeout ${H2_RUN_TIMEOUT:-$RUNSECS} ssh -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
# Release the volumes and detach them, safely.
#
# `virsh detach-disk --live` reaches a running guest as an ACPI eject:
# acpiphp_disable_and_eject_slot -> virtblk_remove -> del_gendisk ->
# blk_report_disk_dead -> sync_filesystem flushes every filesystem still
# mounted on that device, and a hammer2 flush of the ejected volume finds an
# empty base and hpanics the device into error.  Measured 2026-10-13, twice,
# both times because a detach ran while the guest still had the volume
# mounted: once from an ssh drop falling through to the checks, once from the
# guard added for it, which suppressed the false failures but detached in the
# same arm.
#
# So a RUNNING guest is asked to unmount and rmmod first, and the detach runs
# only when it reports no hammer2 mount left.  A guest that will not release
# them is not ejected under: this returns 1 and the caller says so, leaving
# the disks for a later run to clear once the guest is cleaned.  A STOPPED
# guest has nothing live to eject and is detached unconditionally.
#
# Every detach in this script goes through here, including the pre-flight,
# which is where a volume left behind by an unclean earlier run is cleared.
H2_MOUNTS="/mnt/h2c /mnt/h2s /mnt/h2m"
detach_disks() {
	if [ "$($VIRSH domstate "$GUEST" 2>/dev/null)" = running ]; then
		timeout 45 ssh -o ConnectTimeout=5 -o BatchMode=yes "$GUEST_SSH" \
		    'for m in '"$H2_MOUNTS"'; do umount -f "$m" 2>/dev/null; done
		     rmmod hammer2 2>/dev/null; true' >/dev/null 2>&1
		held=$(timeout 20 ssh -o ConnectTimeout=5 -o BatchMode=yes "$GUEST_SSH" \
		    'mount 2>/dev/null | grep -c " type hammer2"' 2>/dev/null | tr -d ' ')
		if [ "${held:-1}" != 0 ]; then
			echo "  note  $GUEST still holds ${held:-?} hammer2 mount(s), so its disks are not detached: a live detach would eject a volume it is still using and hpanic it" >&2
			return 1
		fi
	fi
	for d in vdb vdc; do
		$VIRSH detach-disk "$GUEST" $d --live >/dev/null 2>&1
		$VIRSH detach-disk "$GUEST" $d --config >/dev/null 2>&1
	done
	return 0
}
# Phase 4's interruption copies this many files into one directory on the
# master, which is what makes the pass long enough to interrupt: 37 ms empty,
# 418 ms at 20000 entries, measured on the KASAN guest. The check below needs
# the drain to outlast the unmount's own bookkeeping, which it does by an
# order of magnitude at this size.
NBIG=${H2_NBIG:-20000}
# Phase 4's backlog, written with the slave unmounted so the thread carries
# it: this is what makes a pass long enough for the unmount to land inside.
# A pass over the frontend-written bigdir runs 0.2 to 0.8 ms, measured, which
# a 10 ms poll cannot hit.
NBIG2=${H2_NBIG2:-20000}
# How deep into the pass, in copies past the phase-4a baseline, the unmount
# that stops the thread is issued. The copy depth at the stop is the one
# variable that separated the runs that lost inodes from those that
# converged (copied 4, 44, 88, 488 converged; 549 lost 422), and 0 stops at
# the first open bracket as before. Declared host-side because the launch
# line forwards it to the guest half, which runs under set -u.
STOP_DEPTH=${H2_STOP_DEPTH:-0}
STOP_DEPTH_MS=${H2_STOP_DEPTH_MS:-240000}
# H2_STOP_ROUND=2 issues the stop once the pass's first round has ended,
# on its verify line, which prints whatever the round acted on, so the
# teardown lands in its second round, in place of the copy depth: the
# default depth sits inside the first round (11000 updates past the
# mutation where seq27's debug control ended its first round at 20024),
# and which round a stop lands in followed the speed of the cluster
# unmount. A second round copies only what the first failed to verify;
# after a first round that verified clean it still compares the whole set
# but defers nothing, so it never reads the stop, the teardown waits for
# it, and the pass ends verified with no interrupted line (the record,
# "A stop in the sync pass's second round", 2026-11-09). Whether the first
# round fails is inferred to be timing: one KASAN module read "failed 1"
# in seq25 and "failed 0" in seq28. H2_COLLAPSE=1 makes the round its
# scan ends in fail.
STOP_ROUND=${H2_STOP_ROUND:-0}
# Phase 2b, the refused copy: how many allocations the freemap refuses
# inside the thread's first pass (0 leaves the phase out). Needs
# H2_LOCKDEBUG=1, which builds the knob. H2_KO names a module built elsewhere to load instead of building one,
# which is how a run against the tree before a fix is made.
FAULT=${H2_FAULT:-0}
LOCKDEBUG=${H2_LOCKDEBUG:-0}
# H2_SYNC_SEEKVOTE=1: phase 2's MASTER, with its SLAVE made stale on one
# block, seeks by the MASTER's walk alone and answers as the forced scan.
# Needs H2_LOCKDEBUG=1 (or an H2_KO built with it).
SEEKVOTE=${H2_SYNC_SEEKVOTE:-0}
case $SEEKVOTE in 0|1) ;; *) echo "cluster: COULD-NOT-RUN: H2_SYNC_SEEKVOTE is 0 or 1" >&2; exit 2 ;; esac
if [ "$SEEKVOTE" = 1 ] && [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; then
	echo "cluster: COULD-NOT-RUN: H2_SYNC_SEEKVOTE needs H2_LOCKDEBUG=1 (or an H2_KO built with it)" >&2; exit 2
fi
# H2_SYNC_SRCDEL=1: root deletes the pass's source snapshot by name,
# `hammer2 pfs-delete CL.h2sync-src` on the master's device, while the
# backlog pass reads it. The pass holds that snapshot's PFS, so the delete
# must be refused and the snapshot still listed. The module before the hold
# frees the PFS under the pass's scan, and the run then reads a kernel
# report or ends with the guest.
SRCDEL=${H2_SYNC_SRCDEL:-0}
case $SRCDEL in 0|1) ;; *) echo "cluster: COULD-NOT-RUN: H2_SYNC_SRCDEL is 0 or 1" >&2; exit 2 ;; esac
# Two arms of the tree run, each 0 or 1 and each needing H2_LOCKDEBUG=1's
# knob. H2_FORCE_RESCAN=1 starts the first change's pass as if the rescan
# set had overflowed, so it compares every inode; the set holds 64 entries
# and nothing else here fills it. H2_FAIL_STAMP=1 fails the second change's
# PFS-root stamp, whose pass must then not read verified. H2_COLLAPSE=1 or
# 2, with the same knob build and outside the tree run, collapses the
# indirect parent of one insert of phase 4's backlog copy into its own
# parent while the insert has it unlocked, after (1) or before (2) the
# insert, as the flusher can; the scan must then end failed with its guard's
# line and the copy still complete. The tree run's cluster mount writes both
# elements, so its passes insert nothing.
FORCE_RESCAN=${H2_FORCE_RESCAN:-0}
FAIL_STAMP=${H2_FAIL_STAMP:-0}
# H2_SYNC_NARROW=1 sets the debug build's sync_assert_cn before the tree
# arm's changes: the cluster PFS stays unmounted for every timed pass, so
# nothing but the thread writes the slave between its rounds, the condition
# a remote element's registration establishes on the wire, and a pass under
# sync_walks 1 may narrow its verify rounds to the root keys the round
# before acted on (doc/SYNC_DESIGN.md, 1b). Each change then reads its
# narrowed rounds and scans beside the rounds' count.
NARROW=${H2_SYNC_NARROW:-0}
# H2_NARROW_ALTER=1, with H2_SYNC_NARROW=1, is the narrowing's control:
# the debug build's sync_narrow_alter makes the first narrowed round of
# change 1 do what a slot detach and a write through the gates it opens
# would do, raising the PFS's detach count and destroying one slave inode
# outside the round's keys, so the narrowed round cannot see it. The pass
# must end detached and the slave be one inode short of the master right
# after it. H2_NARROW_ALTER=control is the same against an H2_KO built
# without the verdict's reading of the count, and the pass must then
# verify the slave one inode short; either way the next change's pass,
# which compares every root key, puts it back.
NARROW_ALTER=${H2_NARROW_ALTER:-0}
COLLAPSE=${H2_COLLAPSE:-0}
# H2_COLLAPSE_LATE=1 writes that knob only once the copy has gone the stop
# depth past the mutation, so the round it fails is one that has copied the
# marked set; with H2_STOP_ROUND=2 the stop then lands in the second round
# after a first that copied the set, the shape whose teardown scrapped the
# copy in two KASAN runs on 2026-11-09, without waiting on timing.
COLLAPSE_LATE=${H2_COLLAPSE_LATE:-0}
# H2_INTERFLUSH=1 or 2, in the default shape with the knob build and
# H2_STOP_ROUND=2, runs the flush a mounted PFS's sync runs on its root
# between the end of phase 4's round 1, which kept chains, and that round's
# own flush, where an unmount's sync landed in the KASAN run that scrapped
# 42280 chains on 2026-11-12. The stop round keeps the cluster mounted
# until round 1 has ended: the knob waits for a mounted PFS, and a pass
# ending in the teardown has none, so the stop in round 1 left it unspent
# (2026-11-12). 1 re-flags the kept chains' paths inside the pass-end
# flush's transaction, as the module does, and must scrap nothing; 2
# re-flags them before the interposed flush, as the module did, in place
# of its re-flag inside the transaction, and is the control: its pass-end
# flush must leave the copy modified and its teardown scrap it. Either way
# the knob must be spent, and it needs H2_DEBUG with 0x8000, whose
# completed line bounds the pass the census is read from.
INTERFLUSH=${H2_INTERFLUSH:-0}
# H2_VETO_HOOK=1 to 7, in the default shape with the knob build: lever 2's
# leg controls (doc/SYNC_DESIGN.md, the amendment's item 10), one hook
# armed after phase 3, when a verified pass has left a generation adopted.
# 1 holds a create before its inode's modify and must move no leg; 2 holds
# it after, and its reading is printed, not judged; 3 to 6 make the queue,
# count, latch and slot legs fire on the pass that spends them; 7 attaches
# the source slot again, and the guard must drop the generation. Each
# check fails against a build with that leg or the guard removed.
VETO_HOOK=${H2_VETO_HOOK:-0}
# The module's debug mask. 0x8000 prints a pass's bracket and an inode's
# marking; 0x0001 adds the carried prints in hammer2_sync_insert(),
# _replace() and _destroy(), one line per chain the thread writes, which
# is the only count of the copy itself. That bit is off by default because
# a large phase prints tens of thousands of lines.
H2DEBUG=${H2_DEBUG:-0x8000}
# The module's sync_snapshot parameter: 1 reads each pass from a snapshot
# of the master element, 0 is the carried live-to-live pass. The default
# follows the module's own, so a run that sets neither reads what a user
# gets; H2_SYNC_SNAPSHOT=0 is the negative control for the snapshot phase.
H2SNAP=${H2_SYNC_SNAPSHOT:-1}
# The module's sync_walks parameter: 1 replaces the root rescan a snapshot
# pass makes after its deferral drain (doc/SYNC_DESIGN.md, 1a), 0 is the
# carried rescan. alt sets 1 for the tree arm's odd changes and 0 for its
# even ones, so both read one tree in one boot. H2_PASS_SHAPE is the tree
# arm's change: one file (one), one file in each of 8 directories (few),
# one file in each of 100 directories (spread), one file removed (delete)
# or moved to the next directory (rename), or 4000 files, more than the
# 1001 deferrals that stop a root scan in each of the three verify rounds
# (bulk). frozen is lever 2's pruned-pass shape (doc/SYNC_DESIGN.md, the
# amendment's item 5): the slave element stays attached and its thread
# alive, the thread is frozen (sync_freeze) across a one-file change made
# through the cluster PFS with the frontend kept off the slave
# (sync_slave_nofront) and across that PFS's unmount, and the pass after
# the unfreeze is timed. A generation is adopted first, by rewriting one
# file with its own bytes until a pass reads eligible and verifies.
# H2_NOFRONT=0 is its control: the frontend writes the slave, so the timed
# pass copies nothing.
# H2_PRUNE=1 loads the module with sync_prune=1, lever 2's skip (the
# amendment's items 7 and 8): an eligible snapshot pass skips each subtree
# of the snapshot no flush has touched since the last verified pass, and
# every pass prints the range records returned while it ran.
# H2_PRUNE=cycle, in the frozen tree run only, sets sync_prune once and
# then gives each change one of three arms before the thread is thawed,
# both parameters being read at each pass's start: change 1, 4, ... runs
# unpruned with the narrowed root walk (sync_prune 0, sync_walks 1), 2, 5,
# ... pruned (1, 1), 3, 6, ... carried (0, 0), so a pruned pass follows an
# unpruned pass that verified, and the three are timed in one boot over
# one tree (step 7b's rates).
# H2_FROZEN_CHANGE is the frozen shape's change, named as H2_PASS_SHAPE
# names the others': one (the default), few, spread, delete, rename or
# bulk.
WALKS=${H2_SYNC_WALKS:-1}
SHAPE=${H2_PASS_SHAPE:-one}
NOFRONT=${H2_NOFRONT:-1}
PRUNE=${H2_PRUNE:-0}
FCHANGE=${H2_FROZEN_CHANGE:-one}
case $PRUNE in 0|1|cycle) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_PRUNE is 0, 1 or cycle" >&2; exit 2 ;;
esac
if [ "$PRUNE" = cycle ] && { [ "$SHAPE" != frozen ] || [ "$TREE" = 0 ] || [ "$WALKS" != 1 ] || [ -n "${H2_PRUNE_K:-}" ] || [ "${H2_AUDIT:-0}" != 0 ]; }; then
	echo "cluster: COULD-NOT-RUN: H2_PRUNE=cycle needs H2_PASS_TREE, H2_PASS_SHAPE=frozen, sync_walks 1 and no H2_PRUNE_K or H2_AUDIT" >&2; exit 2
fi
# What sync_prune reads once set: cycle writes 1 before its first change.
PV=$PRUNE; [ "$PRUNE" = cycle ] && PV=1
case $FCHANGE in one|few|spread|delete|rename|bulk) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_FROZEN_CHANGE is one, few, spread, delete, rename or bulk" >&2; exit 2 ;;
esac
# H2_PRUNE_K sets sync_prune_k under H2_PRUNE=1, the pruned verifications
# a kept target outlives before a pass is audited (N8d); unset leaves the
# module's default. H2_AUDIT=clean, alter, raise, void, early or space runs
# phase 3c,
# below.
PRUNEK=${H2_PRUNE_K:-}
AUDIT=${H2_AUDIT:-0}
# H2_ALTER_HELD=1 under H2_AUDIT=alter has the alter destroy an inode the
# frontend holds in memory (sync_prune_alter_held), the state the live
# pass's sweep leaves; the snapshot passes after it must still verify.
ALTERHELD=${H2_ALTER_HELD:-0}
case $ALTERHELD:$AUDIT in 0:*|1:alter) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_ALTER_HELD is 0, or 1 under H2_AUDIT=alter" >&2; exit 2 ;;
esac
case $PRUNEK in '') ;; *[!0-9]*|0)
	echo "cluster: COULD-NOT-RUN: H2_PRUNE_K is a count of one or more" >&2; exit 2 ;;
esac
[ -z "$PRUNEK" ] || [ "$PRUNE" = 1 ] || { echo "cluster: COULD-NOT-RUN: H2_PRUNE_K needs H2_PRUNE=1" >&2; exit 2; }
case $AUDIT in 0|clean|alter|raise|void|early|space) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_AUDIT is clean, alter, raise, void, early or space" >&2; exit 2 ;;
esac
[ "$AUDIT" != space ] || [ "${PRUNEK:-0}" -ge 2 ] || { echo "cluster: COULD-NOT-RUN: H2_AUDIT=space needs H2_PRUNE_K of 2 or more" >&2; exit 2; }
# H2_AUDIT_CHURN=n under H2_AUDIT=space gives every pass of the phase a
# load that rewrites and deletes (step 7b.2): n files written before the
# frontend leaves the slave, then before each pass every one of them
# rewritten with new bytes, the n/10 oldest removed and n/10 created, so
# the kept target holds what such a load leaves it.
AUDITCHURN=${H2_AUDIT_CHURN:-0}
case $AUDITCHURN in *[!0-9]*|'')
	echo "cluster: COULD-NOT-RUN: H2_AUDIT_CHURN is a count of files" >&2; exit 2 ;;
esac
[ "$AUDITCHURN" = 0 ] || { [ "$AUDIT" = space ] && [ "$AUDITCHURN" -ge 10 ]; } || {
	echo "cluster: COULD-NOT-RUN: H2_AUDIT_CHURN needs H2_AUDIT=space and 10 files or more" >&2; exit 2; }
if [ "$FCHANGE" != one ] && [ "$SHAPE" != frozen ]; then
	echo "cluster: COULD-NOT-RUN: H2_FROZEN_CHANGE needs H2_PASS_SHAPE=frozen" >&2; exit 2
fi
# H2_LIVE_HOLD=1: the idle stamp's live pass replaces set/ and holds its
# slave chain locked 20 s ahead of the deferral (sync_live_defer_inum,
# sync_live_defer_hold_ms), and a create in set/ through CL is made inside
# the hold. The create holds set/'s inode lock while its XOP waits for the
# slave's chain; the module before the deferral stopped waiting for a held
# inode hangs both, and the run reads the hang.
LIVEHOLD=${H2_LIVE_HOLD:-0}
case $LIVEHOLD in 0|1) ;; *) echo "cluster: COULD-NOT-RUN: H2_LIVE_HOLD is 0 or 1" >&2; exit 2 ;; esac
if [ "$LIVEHOLD" = 1 ] && { [ "$TREE" != 0 ] || [ "$H2SNAP" != 1 ] || [ "${H2_CRASH:-0}" != 0 ] || [ $(( H2DEBUG & 0x8000 )) = 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_LIVE_HOLD needs the default shape with snapshot passes, H2_DEBUG's 0x8000 and H2_LOCKDEBUG=1 (or an H2_KO built with it)" >&2; exit 2
fi
# The change a tree run writes: the shape's own, or the frozen shape's.
CHG=$SHAPE; [ "$SHAPE" = frozen ] && CHG=$FCHANGE
case $WALKS in 0|1|alt) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_SYNC_WALKS is 0, 1 or alt" >&2; exit 2 ;;
esac
case $SHAPE in one|few|spread|delete|rename|bulk|frozen) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_PASS_SHAPE is one, few, spread, delete, rename, bulk or frozen" >&2; exit 2 ;;
esac
case $NOFRONT in 0|1) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_NOFRONT is 0 or 1" >&2; exit 2 ;;
esac
if [ "$SHAPE" = frozen ] && { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; then
	echo "cluster: COULD-NOT-RUN: H2_PASS_SHAPE=frozen needs H2_LOCKDEBUG=1 (or an H2_KO built with it)" >&2; exit 2
fi
if { [ "$WALKS" = alt ] || [ "$SHAPE" != one ]; } && [ "$TREE" = 0 ]; then
	echo "cluster: COULD-NOT-RUN: H2_SYNC_WALKS=alt and H2_PASS_SHAPE need H2_PASS_TREE" >&2; exit 2
fi
# Every change but bulk writes file f<change> of directory d<change>, or
# of 8 or 100 directories, and rename moves it into d<change + 1>, so each
# must already exist: a smaller tree turns a rewrite into a new file.
if [ "$TREE" != 0 ] && [ "$CHG" != bulk ] && [ $(( TREE % TREE_FAN )) = 0 ] &&
    { [ $(( TREE / TREE_FAN )) -le "$PASS_CHANGES" ] || [ "$TREE_FAN" -le $(( PASS_CHANGES + 1 )) ]; }; then
	echo "cluster: COULD-NOT-RUN: H2_PASS_SHAPE=$SHAPE ($CHG) over $PASS_CHANGES change(s) needs more than $PASS_CHANGES file(s) a directory and more than $(( PASS_CHANGES + 1 )) directories" >&2; exit 2
fi
if [ "$TREE" != 0 ] && { { [ "$CHG" = spread ] && [ "$TREE_FAN" -lt 100 ]; } ||
    { [ "$CHG" = few ] && [ "$TREE_FAN" -lt 8 ]; } ||
    { [ "$CHG" = bulk ] && [ $(( TREE / TREE_FAN )) -lt $(( (4000 + TREE_FAN - 1) / TREE_FAN )) ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_PASS_SHAPE=few needs 8 directories, spread 100 and bulk 4000 files" >&2; exit 2
fi
# The tree arm times the snapshot pass by its begin and end lines, which
# only that pass prints, under bit 0x8000.
if [ "$TREE" != 0 ] && { [ "$H2SNAP" != 1 ] || [ $(( H2DEBUG & 0x8000 )) = 0 ] || [ $(( TREE % TREE_FAN )) != 0 ]; }; then
	echo "cluster: COULD-NOT-RUN: H2_PASS_TREE needs H2_SYNC_SNAPSHOT=1, H2_DEBUG with 0x8000 and a count H2_TREE_FANOUT divides" >&2
	exit 2
fi
case $FORCE_RESCAN$FAIL_STAMP in 00|01|10|11) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_FORCE_RESCAN and H2_FAIL_STAMP are 0 or 1" >&2; exit 2 ;;
esac
case $NARROW_ALTER in 0|1|control) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_NARROW_ALTER is 1 or control" >&2; exit 2 ;;
esac
if [ "$NARROW_ALTER" != 0 ] && { [ "$NARROW" != 1 ] || [ "$WALKS" = 0 ] || [ "$SHAPE" != one ] || [ "$PASS_CHANGES" -lt 2 ] || { [ "$NARROW_ALTER" = control ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_NARROW_ALTER needs H2_SYNC_NARROW=1, sync_walks 1 or alt, H2_PASS_SHAPE=one, two changes, and under control an H2_KO" >&2
	exit 2
fi
case $NARROW in 0|1) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_SYNC_NARROW is 0 or 1" >&2; exit 2 ;;
esac
if [ "$NARROW" = 1 ] && { [ "$TREE" = 0 ] || [ "$WALKS" = 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_SYNC_NARROW needs H2_PASS_TREE, sync_walks 1 or alt, and H2_LOCKDEBUG=1 (or an H2_KO built with it)" >&2
	exit 2
fi
case $COLLAPSE in 0|1|2) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_COLLAPSE is 0, 1 or 2" >&2; exit 2 ;;
esac
case $COLLAPSE_LATE in 0) ;; 1) [ "$COLLAPSE" != 0 ] || {
	echo "cluster: COULD-NOT-RUN: H2_COLLAPSE_LATE=1 needs H2_COLLAPSE=1 or 2" >&2; exit 2; } ;; *)
	echo "cluster: COULD-NOT-RUN: H2_COLLAPSE_LATE is 0 or 1" >&2; exit 2 ;;
esac
case $VETO_HOOK in 0|1|2|3|4|5|6|7) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_VETO_HOOK is 0 to 7" >&2; exit 2 ;;
esac
if [ "$VETO_HOOK" != 0 ] && { [ "$TREE" != 0 ] || [ $(( H2DEBUG & 0x8000 )) = 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_VETO_HOOK needs the default shape (H2_PASS_TREE unset), H2_DEBUG with 0x8000, and H2_LOCKDEBUG=1 or an H2_KO built with it" >&2
	exit 2
fi
# H2_HOOK_BULK files are written before phase 3b under H2_PRUNE=1 on the
# default shape (4000 unless set; 0 skips them), so the PFS root's index
# holds indirect blocks below the generation the hooked pass trusts. The
# default shape's small index holds none, and without them the skip never
# fires: n8b.sh at a4f7712c fed 0 range records in hook1, hook2 and
# syncprune. A run whose two passes after the hook are fed none is void.
# The phase keeps the frontend off the slave through sync_slave_nofront,
# so it needs a module built with H2_LOCKDEBUG=1, and defaults to 0
# without one.
HOOKBULK=${H2_HOOK_BULK:-}
if [ -z "$HOOKBULK" ]; then
	HOOKBULK=0
	[ "$PRUNE" = 1 ] && [ "$TREE" = 0 ] && [ "${H2_CRASH:-0}" = 0 ] &&
	    { [ "$LOCKDEBUG" = 1 ] || [ -n "${H2_KO:-}" ]; } && HOOKBULK=4000
fi
case $HOOKBULK in *[!0-9]*|'')
	echo "cluster: COULD-NOT-RUN: H2_HOOK_BULK is a count" >&2; exit 2 ;;
esac
if [ "$HOOKBULK" != 0 ] && { [ "$PRUNE" != 1 ] || [ "$TREE" != 0 ] || [ "${H2_CRASH:-0}" != 0 ] || [ $(( H2DEBUG & 0x8000 )) = 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_HOOK_BULK needs H2_PRUNE=1, the default shape, no H2_CRASH, H2_DEBUG with 0x8000, and H2_LOCKDEBUG=1 or an H2_KO built with it" >&2
	exit 2
fi
if [ "$AUDIT" != 0 ] && { [ -z "$PRUNEK" ] || [ "$TREE" != 0 ] || [ "$SHAPE" != one ] || [ "${H2_CRASH:-0}" != 0 ] || [ $(( H2DEBUG & 0x8000 )) = 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_AUDIT needs H2_PRUNE=1 and H2_PRUNE_K, the default shape, no H2_CRASH, H2_DEBUG with 0x8000, and H2_LOCKDEBUG=1 or an H2_KO built with it" >&2
	exit 2
fi
case $INTERFLUSH in 0|1|2) ;; *)
	echo "cluster: COULD-NOT-RUN: H2_INTERFLUSH is 0, 1 or 2" >&2; exit 2 ;;
esac
if [ "$INTERFLUSH" != 0 ] && { [ "$TREE" != 0 ] || [ "$STOP_ROUND" != 2 ] || [ $(( H2DEBUG & 0x8000 )) = 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_INTERFLUSH needs the default shape (H2_PASS_TREE unset), H2_STOP_ROUND=2, H2_DEBUG with 0x8000, and H2_LOCKDEBUG=1 or an H2_KO built with it" >&2
	exit 2
fi
if [ "$COLLAPSE" != 0 ] && { [ "$TREE" != 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_COLLAPSE needs the default shape, not H2_PASS_TREE, and H2_LOCKDEBUG=1 (or an H2_KO built with it)" >&2
	exit 2
fi
if [ "$FORCE_RESCAN$FAIL_STAMP" != 00 ] && { [ "$TREE" = 0 ] || { [ "$LOCKDEBUG" != 1 ] && [ -z "${H2_KO:-}" ]; } || { [ "$FAIL_STAMP" = 1 ] && [ "$PASS_CHANGES" -lt 2 ]; }; }; then
	echo "cluster: COULD-NOT-RUN: H2_FORCE_RESCAN and H2_FAIL_STAMP need H2_PASS_TREE, H2_LOCKDEBUG=1 (or an H2_KO built with it), and H2_FAIL_STAMP two changes" >&2
	exit 2
fi
MASTER=$FIXDIR/cluster-master.img
SLAVE=$FIXDIR/cluster-slave.img
W=$(mktemp -d) || exit 2
trap 'rm -rf "$W"' EXIT

command -v virsh >/dev/null 2>&1 || { echo "cluster: COULD-NOT-RUN: no virsh" >&2; exit 2; }
[ -x "$NEWFS" ] || { echo "cluster: COULD-NOT-RUN: no newfs_hammer2 (H2_NEWFS)" >&2; exit 2; }
[ -x "$FSCK" ] || { echo "cluster: COULD-NOT-RUN: no fsck_hammer2 (H2_FSCK)" >&2; exit 2; }
[ -x "$HAMMER2" ] || { echo "cluster: COULD-NOT-RUN: no hammer2 (H2_HAMMER2)" >&2; exit 2; }
[ -d "$FIXDIR" ] || { echo "cluster: COULD-NOT-RUN: no $FIXDIR" >&2; exit 2; }
[ -d "$KDIR" ] || { echo "cluster: COULD-NOT-RUN: no kernel tree at $KDIR" >&2; exit 2; }
state=$($VIRSH domstate "$GUEST" 2>/dev/null) || {
	echo "cluster: COULD-NOT-RUN: no guest $GUEST" >&2; exit 2; }
names=$($VIRSH list --name 2>/dev/null) || {
	echo "cluster: COULD-NOT-RUN: virsh list failed, so other guests cannot be counted" >&2; exit 2; }
other=$(printf '%s\n' "$names" | grep -v -x -e "$GUEST" -e '' | grep -c . || true)
if [ "$other" -gt 0 ] && [ "${H2_FIXTURE_SHARE:-0}" != 1 ]; then
	echo "cluster: COULD-NOT-RUN: $other other guest(s) running; H2_FIXTURE_SHARE=1 to share" >&2
	exit 2
fi

# The run's own report is kept beside the klog it copies off at the end,
# under one stamp, so the numbers a record cites live where the images do.
# MEASURED 2026-10-19: the reports of twenty-five runs, written to /tmp by
# the launcher's redirect, were lost to a host reboot; the klogs, kept here
# by the script itself, were not. A fifo and tee keep the launcher's
# redirect working as before.
STAMP=$(date +%Y%m%d-%H%M%S)
mkfifo "$W/report" || exit 2
tee "$FIXDIR/cluster-run-$STAMP.log" < "$W/report" &
exec > "$W/report" 2>&1
echo "  kept  this report beside the images as cluster-run-$STAMP.log"
# The build the run read, named in its report: two pass timing runs
# began before the commit of the source they built and kept no hash, so
# their identity rested on the session's order. The harness is copied
# beside the report, since the frozen script/.run-*.sh copies are reused.
# A module given by H2_KO is named by its own hash, since HEAD is not its
# source; a dirty tree by the tree id of its src/, and a built module by
# its own hash once built. The tree id of src/ as it stands is
# written from a scratch index, so it covers untracked files and does not
# depend on the host's diff configuration.
srcdiff=$(t=$(mktemp) && GIT_INDEX_FILE=$t git read-tree HEAD 2>/dev/null && GIT_INDEX_FILE=$t git add -A -- src 2>/dev/null && GIT_INDEX_FILE=$t git write-tree 2>/dev/null; rm -f "$t")
srcdiff=$(git rev-parse --short=16 "$srcdiff:src" 2>/dev/null)
[ -n "$srcdiff" ] && [ "$srcdiff" = "$(git rev-parse --short=16 HEAD:src 2>/dev/null)" ]; dirty=$?
if [ -n "${H2_KO:-}" ]; then
	ko="$H2_KO sha256=$(sha256sum < "$H2_KO" 2>/dev/null | cut -c1-16)"
else
	ko=built
fi
echo "  raw   build head=$(git rev-parse --short=7 HEAD 2>/dev/null) src-dirty=$dirty srctree=$srcdiff ko=$ko harness=$(sha256sum < "$0" | cut -c1-16)"
echo "  raw   ${selftest#cluster: }, the prints read from this tree's src/"
cp "$0" "$FIXDIR/cluster-run-$STAMP.sh"

if [ -n "${H2_KO:-}" ]; then
	[ -f "$H2_KO" ] || { echo "cluster: COULD-NOT-RUN: no module at H2_KO=$H2_KO" >&2; exit 2; }
	KO=$H2_KO
else
	make -s clean >/dev/null 2>&1
	if [ "$LOCKDEBUG" = 1 ]; then
		HAMMER2_LOCKDEBUG=1 make -s KDIR="$KDIR" >/dev/null 2>&1
	else
		make -s KDIR="$KDIR" >/dev/null 2>&1
	fi || { echo "cluster: COULD-NOT-RUN: module did not build against $KDIR" >&2; exit 2; }
	KO=src/sys/fs/hammer2/hammer2.ko
	echo "  raw   built ko sha256=$(sha256sum < "$KO" | cut -c1-16)"
fi

# What the kernel tree configures against what the module actually carries.
# grep -c prints its count and exits 1 on no match, so the count is kept and
# the status discarded.
command -v nm >/dev/null 2>&1 || {
	echo "cluster: COULD-NOT-RUN: no nm, so the module's instrumentation cannot be read" >&2; exit 2; }
# An unreadable .config read as no KASAN and no kmemleak, and skipped both
# readings.
[ -r "$KDIR/.config" ] || {
	echo "cluster: COULD-NOT-RUN: $KDIR/.config is not readable, so what the tree configures is unknown" >&2; exit 2; }
want_asan=$(sed -n 's/^CONFIG_KASAN=//p' "$KDIR/.config")
have_asan=$(nm -u "$KO" 2>/dev/null | grep -c '__asan' || true)
have_ubsan=$(nm -u "$KO" 2>/dev/null | grep -c '__ubsan' || true)
# The release tree builds without kmemleak, and the tree arm's timing is
# read there; a refused scan is a note only where the tree says it is not
# set, and fails wherever the tree configures it or says nothing.
want_kmemleak=$(sed -n 's/^CONFIG_DEBUG_KMEMLEAK=//p; s/^# CONFIG_DEBUG_KMEMLEAK is not set$/n/p' "$KDIR/.config")

# The volumes are detached before they are recreated: a running guest's
# qemu holds an image open, and a file replaced under it is a file it no
# longer reads. This is where a volume left behind by an unclean earlier run
# is cleared, so it is also the detach most likely to run against a guest
# that still has one mounted, and it goes through the guarded helper.
detach_disks || {
	echo "cluster: COULD-NOT-RUN: $GUEST still holds a hammer2 volume, so the volumes cannot be recreated under it; unmount and rmmod on the guest first" >&2
	exit 2; }
rm -f "$MASTER" "$SLAVE"
for img in "$MASTER" "$SLAVE"; do
	truncate -s $IMGSIZE "$img" && "$NEWFS" -L ROOT "$img" >/dev/null 2>&1 || {
		echo "cluster: COULD-NOT-RUN: newfs_hammer2 failed on $img" >&2; exit 2; }
done
# Under H2_CRASH=1 the guest is destroyed and restarted mid-run, and a disk
# attached live alone does not survive that, so both forms are given.
if [ "$state" = running ] && [ "${H2_CRASH:-0}" = 1 ]; then how=--persistent
elif [ "$state" = running ]; then how=--live; else how=--config; fi
err=$($VIRSH attach-disk "$GUEST" "$MASTER" vdb --targetbus virtio $how 2>&1) &&
err=$($VIRSH attach-disk "$GUEST" "$SLAVE" vdc --targetbus virtio $how 2>&1) || {
	echo "cluster: COULD-NOT-RUN: could not attach the volumes: $err" >&2; exit 2; }
if [ "$state" != running ]; then
	$VIRSH start "$GUEST" >/dev/null 2>&1 || { echo "cluster: COULD-NOT-RUN: $GUEST did not start" >&2; exit 2; }
fi
n=0
until ssh -o ConnectTimeout=3 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null; do
	sleep 5; n=$((n + 1))
	[ $n -gt 60 ] && { echo "cluster: COULD-NOT-RUN: $GUEST did not answer ssh in 5 minutes" >&2; exit 2; }
done
# One lockdep report turns lockdep off until the next boot, and a run
# on that boot reads "no report" with nothing checking.
dl=$(ssh -o BatchMode=yes "$GUEST_SSH" "awk '/debug_locks:/ {print \$2}' /proc/lockdep_stats 2>/dev/null")
[ "$dl" = 0 ] && {
	echo "cluster: COULD-NOT-RUN: lockdep is off on $GUEST since an earlier report; boot it again" >&2; exit 2; }

cat > "$W/tail.sh" <<'TAIL'
# The shared tail of the guest half and, under H2_CRASH=1, of its second half
# after the restart: the settle wait on the resumed thread and the readings
# that close a run. Sourced by both, so one definition serves two scripts.
# The settle bound is H2_RESUME_SECS, 900 by default since the resumed thread
# copies the backlog's remainder at the thread's own rate (measured about
# 15 ms a file on the debug kernel).
settle_wait() {
	c0=$(passes CL)
	# The resume has to be given until the thread stops making progress, not a
	# fixed pass count. MEASURED 2026-10-14: a pass handles ONE deferred inode when
	# its local scan is empty (filekeys iters 2 exit 1, acted +1), and the failing
	# run's log shows 58 such passes in 70 ms walking inodes 0x438 down to 0x400,
	# each stamping one. Two passes therefore drains two inodes of a backlog that
	# can be hundreds, and the run then measured a race rather than convergence.
	# The wait below is for the update-inode count to stop advancing across a
	# settle window, bounded, and the observed convergence time is printed.
	# The quiet window alone is not settling: a pass that copies nothing prints
	# no update, so a kernel slow enough that the resumed thread's first pass
	# over the tree outlasts the window read "settled 10 s after 0 updates" and
	# 0 passes. MEASURED 2026-10-18 on h2kasan-rc5, where a pass over 40000
	# inodes takes longer than the window. The wait ends on a quiet window
	# only once two passes have completed, so the two-pass check below reads
	# a wait and not a race, and a thread that never ran cannot read settled.
	u0=$(klog 'syncthr: update inode')
	n=0; last=-1; still=0
	while [ $n -lt ${H2_RESUME_SECS:-900} ]; do
		u=$(klog 'syncthr: update inode')
		if [ "$u" = "$last" ]; then
			still=$(( still + 1 ))
		else
			still=0
			last=$u
		fi
		# And only between passes: a verify round prints no update, so on
		# the KASAN kernel a round over 20000 entries outlasted the window
		# and the target was listed, and the idle window read, while the
		# pass that would delete it was still open. A pass is open while
		# its line has no verdict.
		[ "$still" -ge 10 ] && [ $(( $(passes CL) - c0 )) -ge 2 ] &&
		    [ "$(klog 'syncsnap: pass clindex')" = "$(( $(klog 'syncsnap: verified clindex') + $(klog 'syncsnap: newer clindex') + $(klog 'syncsnap: unverified clindex') + $(klog 'syncsnap: interrupted clindex') ))" ] && break
		sleep 1; n=$((n + 1))
	done
	echo "resume-converge-seconds $n"
	echo "resume-updates $(( $(klog 'syncthr: update inode') - u0 ))"
	echo "resume-settled $still"
	echo "resume-seconds $n"
	echo "resume-passes $(( $(passes CL) - c0 ))"
	echo "resume-errors $(klog 'hammer2_sync_slaves: error')"
	echo "resume-tgt-kept $(klog 'syncsnap: target .* kept')"
	echo "resume-tgt-listed $(hammer2 -s /mnt/h2s pfs-list 2>/dev/null | grep -c 'h2sync-tgt')"
	echo "resume-tgt-held $(kl | awk '/syncsnap: verified clindex/ { k = 0 } /syncsnap: pruned verification clindex/ { k = 1 } END { print k + 0 }')"
	echo "mark-files $(ls /mnt/h2c/mark | wc -l)"
}
finish() {
	# The snapshot pass's own records, read once the resume has settled. The
	# idle window runs until two idle lines follow the last idle stamp,
	# bounded at 60 s: an idle master must cost idle passes and no snapshot
	# pass, and the last idle line carries both root tids, which must agree
	# for hammer2_cluster_check() to serve the slave; how many live passes it
	# took to get there is the idlestamp count, printed and not asserted. The
	# stamp is the live pass over the root, one level, and a fixed window of
	# 12 s begun before it read one idle line and the tids it had not yet
	# written: MEASURED 2026-10-19 on the KASAN kernel, 9.3 s for the stamp
	# over 20107 root entries after the resume, 0.4 s at most on the debug
	# kernel.
	p1=$(klog 'syncsnap: pass clindex'); l1=$(kl | wc -l); n=0
	idles() { kl | tail -n +$((l1 + 1)) | awk '/syncsnap: idlestamp/ { n = 0 } /syncsnap: idle clindex/ { n++ } END { print n + 0 }'; }
	until [ "$(idles)" -ge 2 ] || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done
	echo "idle-window-seconds $n"
	echo "idle-window-passes $(( $(klog 'syncsnap: pass clindex') - p1 ))"
	echo "idle-window-idles $(idles)"
	echo "snap-passes $(klog 'syncsnap: pass clindex')"
	echo "snap-idle $(klog 'syncsnap: idle clindex')"
	echo "snap-idlestamp $(klog 'syncsnap: idlestamp')"
	echo "snap-verified $(klog 'syncsnap: verified')"
	echo "snap-prune $(klog 'syncsnap: prune clindex')"
	echo "snap-prune-eligible $(klog 'syncsnap: prune clindex .* eligible ')"
	echo "snap-prune-off $(klog 'syncsnap: prune off clindex')"
	# Eligible passes begun while this harness held sync_prune at 0
	# between its two markers, which print no pruning line by design.
	echo "snap-prune-paramoff $(kl | awk '
		/h2probe: sync_prune off/ { w = 1; next }
		/h2probe: sync_prune on/ { w = 0; next }
		/syncsnap: begin clindex/ { e = 0; pr = 0; next }
		/syncsnap: prune clindex [0-9]* eligible/ { e = 1; ww = w; next }
		/syncsnap: pruning clindex/ { pr = 1; next }
		/syncsnap: end clindex/ { if (e && !pr && ww) n++; e = 0; next }
		END { print n + 0 }')"
	# The captures after hook 5's, how many carry the latch, and the first
	# that does: the latch holds from there to the device's next mount,
	# which this run does not reach.
	[ "$H2_VETO_HOOK" = 5 ] && echo "veto-latch $(kl | awk '
		/syncsnap: hook 5 clindex/ { h = 1; next }
		h && /syncsnap: prune clindex/ {
			n++; v = ""
			for (i = 1; i <= NF; i++) if ($i == "veto") v = $(i + 1)
			d = index("0123456789abcdef", substr(v, 3, 1)) - 1
			if (d >= 4 && int(d / 4) % 2) { k++; if (!f) f = n }
		}
		END { print n + 0, k + 0, f + 0 }')"
	echo "snap-unverified $(klog 'syncsnap: unverified')"; echo "snap-owed $(klog 'syncsnap: unverified .* acted 0 failed 0 error 0$')"; echo "snap-missed $(klog 'comparing every inode')"
	echo "snap-newer $(klog 'syncsnap: newer clindex')"
	echo "snap-interrupted $(klog 'syncsnap: interrupted')"
	echo "snap-target-taken $(klog 'syncsnap: target .* taken')"
	echo "snap-target-kept $(klog 'syncsnap: target .* kept')"
	echo "snap-target-errors $(klog 'syncsnap: target .* error')"
	echo "snap-blockset-equal $(klog 'syncsnap: snapshot .* blockset equal')"
	echo "snap-blockset-stale $(klog 'syncsnap: snapshot .* blockset stale')"
	# taken targets, each with the print its own snapshot made: an outcome
	# line closes the print before it, so an errored target's print
	# cannot stand in for a taken one's
	echo "snap-target-prints $(kl | awk '/syncsnap: snapshot [^ ]*\.h2sync-tgt blockset (equal|stale)/ { p = 1 } /syncsnap: target/ { if ($NF == "taken" && p) n++; p = 0 } END { print n + 0 }')"
	echo "snap-verify-rounds $(kl | grep 'syncsnap: verified' | sed 's/.*rounds //' | sort -n | tail -1)"
	# A pruned verification keeps the target (N8d), so the slave's device
	# holds one at the end when the last verification was pruned: the
	# state the last of the two lines leaves.
	echo "snap-tgt-held $(kl | awk '/syncsnap: verified clindex/ { k = 0 } /syncsnap: pruned verification clindex/ { k = 1 } END { print k + 0 }')"
	echo "prune-kept-verifications $(klog 'syncsnap: pruned verification clindex')"
	echo "prune-missed $(klog 'syncsnap: prune missed clindex')"
	echo "snap-last-idle $(kl | grep 'syncsnap: idle clindex' | tail -1 | sed 's/.*master //')"
	# Lever 2's scope over the whole run (the amendment's item 8): the
	# ranges lines every pass prints, the records fed to live and idle
	# stamp passes and to snapshot passes, the largest module-wide total
	# a line carried; then the passes that set a threshold.
	echo "ranges-run $(kl | awk '
		/syncsnap: ranges clindex .* live / { for (i = 1; i < NF; i++) if ($i == "fed") lf += $(i + 1) }
		/syncsnap: ranges clindex .* snapshot / { for (i = 1; i < NF; i++) if ($i == "fed") sf += $(i + 1) }
		/syncsnap: ranges clindex/ { n++; for (i = 1; i < NF; i++) if ($i == "total" && $(i + 1) + 0 > m) m = $(i + 1) + 0 }
		END { print n + 0, lf + 0, sf + 0, m + 0 }')"
	echo "pruning-lines $(klog 'syncsnap: pruning clindex')"
	# 1a over the whole run: the root's stamps taken alone, and the scans
	# begun past key 0 that run to the last key, which only a resumed
	# segment does; a narrowed scan (1b) ends at its own key and is
	# counted fourth, and a START_SCAN without its end and beg fields
	# third, as neither.
	echo "walks-run $(kl | awk '/root stamp without a rescan/ { s++ } /START_SCAN/ { if ($(NF - 1) != "beg" || $(NF - 3) != "end") m++; else if ($(NF - 2) !~ /^f+$/) n++; else if ($NF ~ /^0+$/) f++; else r++ } END { print s + 0, r + 0, m + 0, n + 0 }')"
	# The passes asked to compare every inode, whose capped root scans
	# resume; under H2_CRASH=1 the restarted thread's first pass is one.
	echo "rescan-all-run $(klog 'syncthr: rescan all')"
	# The first such pass's root scans: the caps that left a key to
	# compare, and the segments begun past key 0 that run to the last key.
	# A pass that resumes each capped scan prints as many of the second as
	# of the first; the carried rescan starts each again from key 0.
	echo "restart-walks $(kl | awk '
		/syncsnap: begin/ { w = 0; c = 0; r = 0 }
		/syncthr: rescan all/ { w = 1 }
		w && /root scan capped, resume .* end 0 *$/ { c++ }
		w && /START_SCAN/ && $(NF - 1) == "beg" && $(NF - 3) == "end" && $(NF - 2) ~ /^f+$/ && $NF !~ /^0+$/ { r++ }
		w && /syncsnap: end/ { print c, r; p = 1; exit }
		END { if (!p) print "none none" }')"
	# The master device's free blocks at the end and after two bulkfree
	# scans (a delete frees nothing until the second, script/bulkfree.sh),
	# beside the count at the first mount: every snapshot pass creates and
	# deletes a PFS root, garbage until a scan, and the run that keeps the
	# live pass (H2_SYNC_SNAPSHOT=0) over the same work is the control the
	# difference is read against. The scans run with the thread up, which
	# is the interaction the thread's try-lock on hammer2_mntlk is for.
	echo "space-end $(stat -f -c %f /mnt/h2m)"
	for bf in 1 2; do hammer2 -s /mnt/h2m bulkfree /mnt/h2m > /tmp/h2bf.$bf 2>&1; echo "space-bulkfree-rc-$bf $?"; sync; done
	echo "space-after-bulkfree $(stat -f -c %f /mnt/h2m)"
	# Each status read: the line was printed whatever the three returned.
	u=0; for m in /mnt/h2c /mnt/h2s /mnt/h2m; do timeout 60 umount $m || u=$?; done
	[ $u = 0 ] && echo "cluster-umount ok" || echo "cluster-umount failed $u"
	echo "cluster-threads-after $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod' /tmp/h2ps; true; } || echo unread)"
	# The per-chain scrap print is rate-limited, so its lines cap a count at
	# the burst: two KASAN runs on 2026-11-09 printed ten each for thousands
	# scrapped, with no "suppressed" line, which prints only on a later call.
	# Every teardown prints one unlimited summary, which is the count; a run
	# with no summary line read nothing and cannot pass as zero.
	echo "scrapped $(kl | grep -o 'unmount scrapped [0-9]* chain' | awk '{s += $3} END {print s + 0}')"
	echo "scrap-summaries $(kl | grep -c 'unmount scrapped [0-9]* chain')"
	echo "kept-left-modified $(klog 'kept chain.s. left modified')"
	# The census of the pass the knob interposed in: the first
	# completed line of its clindex after the sync_interflush line ends
	# that pass's flush (or its "no element chain" line, when it had none
	# to flush), and the next sync_flush line of that clindex is
	# its census or the next pass's start. The knob spends only on a pass
	# that kept chains, so a 0 here is a census over a non-empty set.
	echo "interflush-left $(kl | awk '
		c == "" && /sync_interflush: clindex/ {
			for (i = 1; i < NF; i++) if ($i == "clindex") c = $(i + 1); next }
		c == "" || !index($0, "sync_flush: clindex " c " ") { next }
		!seen { if ($0 ~ / completed / || index($0, " no element chain")) seen = 1; next }
		{ if ($0 ~ /kept chain.s. left modified/) { for (i = 1; i < NF; i++) if ($i == "clindex") v = $(i + 2) } else v = 0; exit }
		END { if (v != "") print v; else if (seen) print 0 }')"
	# Before rmmod, so the report's %pS resolves the module's own symbols. The
	# scan used to follow rmmod, where those symbols print as addresses and only
	# a process named hammer2 could match, and to run without the wait the
	# scanner's age rule needs (kmemleak.c MSECS_MIN_AGE, 5000 ms).
	sleep 6
	if echo scan > /sys/kernel/debug/kmemleak 2>/dev/null && echo scan > /sys/kernel/debug/kmemleak; then
		echo "kmemleak $(grep -c hammer2 /sys/kernel/debug/kmemleak)"
	else
		echo "kmemleak unusable"
	fi
	# hammer2's range as /proc/modules gives it before rmmod, its core text's
	# base and its total size, so the scan after the unload counts its frames
	# and not another module's; init text, freed after the load, is outside
	# it. The size is added to the base's low half alone, since a base above
	# INT64_MAX is past some shells' arithmetic, and a base printed as zero
	# (kptr_restrict) or a size that carries leaves the range unread.
	mrange=$(awk '$1 == "hammer2" { printf "%s %d\n", $6, $2 }' /proc/modules)
	mb=${mrange% *}; ms=${mrange#* }; me=
	case $mb in
	0x00000000*|*[!0-9a-fx]*) ;;
	0x????????????????)
		ml=$((0x${mb#0x????????} + ms))
		[ "$ms" -gt 0 ] && [ "$ml" -le 4294967295 ] && me=$(printf '%s%08x' "${mb%????????}" "$ml") ;;
	esac
	echo "kmemleak-unloaded-range ${mb:-none} ${me:-none}"
	timeout 120 rmmod hammer2 && echo "rmmod ok"
	# Scanned again after the unload, whose frames now print as addresses: an
	# object a module global held and the unload never freed is a leak only
	# from here. Each reading scans twice, since a scan greys an object whose
	# checksum changed since the last one (mm/kmemleak.c, kmemleak_scan) and a
	# new object's starts at ~0, so a leak is reported at its second scan.
	# The scans wait out kmemleak's minimum age, 5 s, so an object the unload
	# itself left is old enough to be reported.
	sleep 6
	if [ -z "$me" ]; then
		echo "kmemleak-unloaded unread"
	elif echo scan > /sys/kernel/debug/kmemleak 2>/dev/null && echo scan > /sys/kernel/debug/kmemleak; then
		h2n=$(awk -v b="$mb" -v e="$me" '{ a = $1 "" } a ~ /^0x/ && a >= b && a < e' /sys/kernel/debug/kmemleak | wc -l)
		echo "kmemleak-unloaded $h2n"
		[ "$h2n" = 0 ] || sed 's/^/kmemleak-unloaded-report /' /sys/kernel/debug/kmemleak | head -200
	fi
	# The guest's virtual GPU times out waiting for a vblank under a heavy
	# write (drm_vblank.c and drm_atomic_helper.c WARNINGs, two in one run on
	# 2026-10-18), which is the guest's and not the port's. Those lines name
	# drivers/gpu/drm/ and are counted apart, so they neither hide a report of
	# the port's nor fail the run on their own. Counted after the unload,
	# which is where the module warns of an object left allocated at exit.
	echo "kernel-warnings $(kl | grep -E 'WARNING|BUG:|UBSAN:|KASAN|Oops|circular locking|possible recursive' | grep -vc 'drivers/gpu/drm/')"
	echo "gpu-warnings $(kl | grep -c 'WARNING.*drivers/gpu/drm/')"
	# After the last read of the run, so a read that waited out its 30 s,
	# the teardown's counts above among them, is refused.
	sh /tmp/kmsg-stream.sh --end $K
	sync
	kill $KPID 2>/dev/null
}
TAIL

cat > "$W/guest.sh" <<'GUEST'
set -u
# A guest left dirty by an earlier run that stopped early makes every check
# below read nothing: the module is already loaded, so insmod fails, and the
# mounts are already there, so the PFSes are not the ones this run creates.
# Refuse and name what is left, rather than reporting a run that never ran.
if lsmod 2>/dev/null | grep -q '^hammer2'; then
	echo "cluster: COULD-NOT-RUN: the guest still has the hammer2 module loaded; unmount its volumes and rmmod it first" >&2
	exit 2
fi
if mount 2>/dev/null | grep -q ' type hammer2'; then
	echo "cluster: COULD-NOT-RUN: the guest still has a hammer2 volume mounted; unmount it first" >&2
	exit 2
fi
rmmod hammer2 2>/dev/null
# The kernel's ring is 128 KiB on the KASAN build and a pass prints a line per
# inode it copies, so a run that copies a large set overflows it and every
# count taken from dmesg afterwards is short by whatever scrolled off. A
# follower writes the same lines to a file as they arrive, and every count
# below reads that file. The follower is killed last, after rmmod has stopped
# the module's lines, so nothing written after the last count is lost. It is
# kmsg-stream.sh, since dmesg -w resumes past lost records without a word;
# finish's --end says whether the stream is whole.
K=/tmp/h2cluster.klog
# A follower from a run that exited early is still writing, and two of them
# write the ring twice into one file, which doubles every count below and
# turns the deltas negative: measured 2026-10-16, three strays from three
# refused runs and a klog holding the ring four times over. Any earlier one
# is stopped first, and this one goes when the shell does.
pkill -x dmesg 2>/dev/null; sh /tmp/kmsg-stream.sh --stop; sleep 0.2
sh /tmp/kmsg-stream.sh --start > $K 2>&1 &
KPID=$!
sh /tmp/kmsg-stream.sh --started $K
trap 'kill $KPID 2>/dev/null' EXIT
echo "mounts-before $(( $(mount 2>/dev/null | grep -c ' type hammer2') ))"
w0=$H2WALKS; [ "$w0" = alt ] && w0=1
# sync_prune is written only under H2_PRUNE=1 or cycle, after the load and
# before any mount (cycle writes it again per change, after this line's
# count): it is an unsafe parameter, and any set taints, a 0 included,
# by its sysfs file as by a load argument (kernel/params.c,
# param_attr_store and param_check_unsafe).  The load line keeps the form
# test-inventory.sh reads beside the kmemleak clear.  A module without the
# parameter has no file to write, and the sync-prune check then fails.
{ echo scan > /sys/kernel/debug/kmemleak && echo scan > /sys/kernel/debug/kmemleak && echo clear > /sys/kernel/debug/kmemleak; } 2>/dev/null; echo "kmemleak-cleared"	# an earlier run's leaks are its own
insmod /tmp/hammer2.ko debug=$H2DEBUG sync_snapshot=$H2SNAP sync_walks=$w0 || { echo "insmod failed"; exit 1; }
case $H2PRUNE in 1|cycle) echo 1 > /sys/module/hammer2/parameters/sync_prune || echo "sync-prune write failed" ;; esac
if [ "$H2PRUNE" = 1 ] && [ -n "$H2PRUNEK" ]; then echo "$H2PRUNEK" > /sys/module/hammer2/parameters/sync_prune_k || echo "sync-prune-k write failed"; fi
echo "sync-snapshot $(cat /sys/module/hammer2/parameters/sync_snapshot)"
echo "sync-walks $(cat /sys/module/hammer2/parameters/sync_walks 2>/dev/null || echo absent)"
echo "sync-prune $(cat /sys/module/hammer2/parameters/sync_prune 2>/dev/null || echo absent)"
echo "sync-prune-k $(cat /sys/module/hammer2/parameters/sync_prune_k 2>/dev/null || echo absent)"
mkdir -p /mnt/h2m /mnt/h2s /mnt/h2c /mnt/h2l
kl() { sh /tmp/kmsg-stream.sh --read $K; }	# every read waits for the reader first
klog() { kl | grep -c "$1"; }
echo "prune-taint $(klog 'Setting dangerous option sync_prune')"
# A mount the guest cannot drop leaves its volume held, and the next unmount
# then blocks instead of returning. Counted on every phase so a wedged guest
# is visible in the probe output rather than only in the final failure.
mounts() { mount 2>/dev/null | grep -c ' type hammer2'; }
# A pass is a scan line, or an idle line the snapshot pass prints in place
# of one when the master has not changed; an idle pass that stamps the root
# prints both and is counted once. MEASURED 2026-10-18: the resume wait read
# 0 passes in 300 s from the scan lines alone against a thread that had
# converged and was passing idle every five seconds.
passes() { echo $(( $(klog "sync_slaves pfs $1") + $(klog 'syncsnap: idle clindex') - $(klog 'syncsnap: idlestamp') )); }
. /tmp/h2cluster-tail.sh

# 7. H2_PASS_TREE=N, in place of every phase below: one snapshot-form pass
# over a tree of N files with one file changed, timed. The change reaches
# the slave only through the thread in phase 4b's shape: both mounts down,
# the master written alone, the slave's device returned to the unmounted
# cluster pmp, whose new thread's first pass carries it. A new thread's cut
# is 0, which decides only whether a key the slave holds and the snapshot
# lacks is kept, and here there is none. bracket() reads the first pass
# that ends after line $1 of the log: the milliseconds from its begin to
# its pass line (the stale delete, the snapshot and the target with its
# sync), from there to its verdict (the verify rounds), and from the
# verdict to its end (the snapshot's delete), then the verdict, the rounds
# and the largest root scan's iteration count. A begin that a busy lock or
# a refused snapshot closes without an end is passed over, so the reading
# is the last begin before the first end.
bracket() {
	kl | tail -n +$(($1 + 1)) | awk '
	{ t = $0; sub(/^\[ */, "", t); sub(/\].*/, "", t) }
	/syncsnap: begin clindex/ { b = t; p = ""; v = ""; w = "none"; r = 0; mx = 0; next }
	b == "" { next }
	/syncsnap: pass clindex/ && p == "" { p = t }
	/^\[[^]]*\] filekeys / { for (i = 1; i < NF; i++) if ($i == "iters" && $(i + 1) + 0 > mx) mx = $(i + 1) + 0 }
	/syncsnap: (verified|newer|unverified|interrupted|detached) clindex/ && v == "" {
		v = t; w = $0; sub(/.*syncsnap: /, "", w); sub(/ .*/, "", w)
		r = $0; sub(/.* rounds /, "", r); sub(/ .*/, "", r) }
	/syncsnap: end clindex/ {
		if (p == "") p = t; if (v == "") v = t
		printf "%d %d %d %d %s %s %d\n", (p - b) * 1000, (v - p) * 1000, (t - v) * 1000, (t - b) * 1000, w, r, mx
		found = 1; exit }
	END { if (!found) print "none" }'
}
# memin() reads the memory samples inside the pass bracket() reads. The
# sampler writes each sample to the kernel log, so a sample is inside the
# pass when its line lies between the pass's begin and its end, and no
# clock is compared with another. It prints how many, the lowest
# MemAvailable and the highest Slab; a pass with no end, or with no
# sample inside it, prints 0 0 0, which the report reads as void.
memin() {
	kl | tail -n +$(($1 + 1)) | awk '
	/syncsnap: begin clindex/ { b = 1; n = 0; lo = 0; hi = 0; next }
	!b { next }
	/\] h2mem: [0-9]+ [0-9]+$/ { a = $(NF - 1) + 0; if (n == 0 || a < lo) lo = a; if ($NF + 0 > hi) hi = $NF + 0; n++ }
	/syncsnap: end clindex/ { found = 1; exit }
	END { if (found) print n + 0, lo + 0, hi + 0; else print "0 0 0" }'
}
if [ "$TREE" != 0 ]; then
	: > /tmp/h2cluster.mem	# every change's memory samples, copied off beside the klog
	mount -t hammer2 /dev/vdb@ROOT /mnt/h2m || { echo "mount failed"; exit 1; }
	echo "space-start $(stat -f -c %f /mnt/h2m)"
	hammer2 -s /mnt/h2m pfs-create CL >/dev/null 2>&1 || { echo "master pfs-create failed"; exit 1; }
	clid=$(hammer2 -s /mnt/h2m pfs-list | awk '$3=="CL"{print $2}')
	mount -t hammer2 /dev/vdb@CL /mnt/h2c || exit 1
	# The snapshot ioctl takes NOSYNC alone from its caller's flags. The
	# sync thread's PMPSYNC, beside it in hammer2_pfs_snapshot()'s flags,
	# copies the source root's mode onto the snapshot, so a root at 0700
	# snapshotted with that bit set reads 0700 where the ioctl's own
	# snapshot reads a new PFS's 0755. Before the slave exists, so no
	# thread runs, and the mode is put back.
	if [ -s /tmp/h2ioctl ]; then
		chmod 755 /tmp/h2ioctl; chmod 0700 /mnt/h2c
		r=$(/tmp/h2ioctl -s /mnt/h2c CLflags 0x40000000 | awk '$1 == "snapshot" { print $2 }')
		m=none; mkdir -p /mnt/h2f
		if mount -t hammer2 /dev/vdb@CLflags /mnt/h2f; then m=$(stat -c %a /mnt/h2f); umount /mnt/h2f; fi
		hammer2 -s /mnt/h2m pfs-delete CLflags >/dev/null 2>&1
		chmod 0755 /mnt/h2c
		echo "snapflags ${r:-none} $m $(hammer2 -s /mnt/h2m pfs-list | grep -c CLflags)"
	else
		echo "snapflags absent"
	fi
	mount -t hammer2 /dev/vdc@ROOT /mnt/h2s || exit 1
	hammer2 -s /mnt/h2s -t SLAVE -u "$clid" pfs-create CL >/dev/null 2>&1 || { echo "slave pfs-create failed"; exit 1; }
	echo "cluster-thread $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
	# The tree, one shell per writer, each taking the directories congruent
	# to its number, as million-tree.sh does. Each file is past the 512 bytes
	# an inode embeds, so its content has a data block the fingerprint
	# compares by xxh; embedded, only its size would be compared.
	t0=$(date +%s)
	mkdir /mnt/h2c/t
	w=0; wp=
	while [ $w -lt $TREE_WRITERS ]; do
		( d=$w
		while [ $d -lt $TREE_FAN ]; do
			mkdir /mnt/h2c/t/d$d; f=0
			while [ $f -lt $(( TREE / TREE_FAN )) ]; do printf '%s.%s %0600d\n' $d $f 0 > /mnt/h2c/t/d$d/f$f; f=$((f + 1)); done
			d=$((d + TREE_WRITERS))
		done ) &
		wp="$wp $!"; w=$((w + 1))
	done
	# Only the writers: a bare wait also waits on the stream reader at KPID.
	wait $wp
	sync
	echo "tree-write-seconds $(( $(date +%s) - t0 ))"
	echo "tree-files $(find /mnt/h2c/t -type f | wc -l)"
	# Settled once two idle lines follow the last idle stamp, as finish()
	# reads the idle window, bounded by H2_TREE_SECS.
	l1=$(kl | wc -l); n=0
	idles() { kl | tail -n +$((l1 + 1)) | awk '/syncsnap: idlestamp/ { n = 0 } /syncsnap: idle clindex/ { n++ } END { print n + 0 }'; }
	until [ "$(idles)" -ge 2 ] || [ $n -ge "$TREE_SECS" ]; do sleep 1; n=$((n + 1)); done
	echo "tree-settle-seconds $n"
	echo "tree-settle-idles $(idles)"
	echo "tree-snap-passes $(klog 'syncsnap: end clindex')"
	echo "kept-absent $(klog 'syncsnap: kept absent')"
	# A sweep destroy whose source last key sorts at or above the
	# destroyed local key is the same skip seen from the other side: the
	# source had not ended below that key, so the key was passed over, not
	# swept. Equal is the shape measured, the source holding the key.
	echo "kept-absent-skips $(kl | awk '
	/filekeys |START_SCAN|sync_slaves |syncsnap: pass |syncthr: update inode/ { pf = "" }
	/syncsnap: kept absent / {
		l = $0; sub(/.*kept absent /, "", l); sub(/\/.*/, "", l)
		f = $0; sub(/.* focus /, "", f)
		if (pf != "" && f != pf && ("x" l) < ("x" pf)) s++
		pf = f }
	/destroy focus 0000000000000000\/-1 local .* last / {
		l = $0; sub(/.* local /, "", l); sub(/\/.*/, "", l)
		a = $0; sub(/.* last /, "", a)
		if (("x" a) >= ("x" l)) s++ }
	END { print s + 0 }')"
	if [ "$H2_NARROW" = 1 ]; then
		[ -e /sys/module/hammer2/parameters/sync_assert_cn ] || {
			echo "cluster: COULD-NOT-RUN: no sync_assert_cn knob; the module needs H2_LOCKDEBUG=1" >&2; exit 2; }
		echo 1 > /sys/module/hammer2/parameters/sync_assert_cn
	fi
	echo "assert-cn $(cat /sys/module/hammer2/parameters/sync_assert_cn 2>/dev/null || echo absent)"
	if [ "$SHAPE" = frozen ]; then
		for k in sync_freeze sync_slave_nofront; do
			[ -e /sys/module/hammer2/parameters/$k ] || {
				echo "cluster: COULD-NOT-RUN: no $k knob; the module needs H2_LOCKDEBUG=1" >&2; exit 2; }
		done
		# A generation stands once a pass reads eligible and verifies;
		# the first verified pass with no leg set adopts, the next
		# reads it. The file is rewritten with the bytes it holds.
		g=0; gp=none; gw=none
		while [ $g -lt 8 ]; do
			g=$((g + 1)); lg=$(kl | wc -l); eg=$(klog 'syncsnap: end clindex')
			printf '%s.%s %0600d\n' 0 0 0 > /mnt/h2c/t/d0/f0
			sync
			n=0; until [ "$(klog 'syncsnap: end clindex')" -gt "$eg" ] || [ $n -ge 120 ]; do sleep 1; n=$((n + 1)); done
			gp=$(kl | tail -n +$((lg + 1)) | awk '/syncsnap: prune clindex/ { p = $0; sub(/.*syncsnap: prune clindex [0-9]* /, "", p); gsub(/ /, "_", p); print p; f = 1; exit } END { if (!f) print "none" }')
			gw=$(bracket $lg | awk '{ print $5 }')
			case "$gp" in eligible_*) [ "$gw" = verified ] && break ;; esac
		done
		echo "frozen-gen $g ${gp:-none} ${gw:-none}"
	fi
	c=1
	while [ $c -le "$PASS_CHANGES" ]; do
		if [ "$SHAPE" = frozen ]; then
		# Both device mounts stay up: a device's teardown would unfreeze
		# the thread, which the count before the unfreeze reads.
		[ $c = 1 ] || mount -t hammer2 /dev/vdb@CL /mnt/h2c || { echo "cluster remount failed"; exit 1; }
		fz0=$(cat /sys/module/hammer2/parameters/sync_freeze)
		b0=$(klog 'syncsnap: begin clindex')
		echo 1 > /sys/module/hammer2/parameters/sync_freeze
		fz1=$(cat /sys/module/hammer2/parameters/sync_freeze)
		nt=$(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod' /tmp/h2ps; true; } || echo unread)
		echo "$H2_NOFRONT" > /sys/module/hammer2/parameters/sync_slave_nofront
		case $FCHANGE in
		one) printf '%s.%s %0600d\n' $c $c $c > /mnt/h2c/t/d$c/f$c ;;
		few) d=0; while [ $d -lt 8 ]; do printf '%s.%s %0600d\n' $c $d $c > /mnt/h2c/t/d$d/f$c; d=$((d + 1)); done ;;
		spread) d=0; while [ $d -lt 100 ]; do printf '%s.%s %0600d\n' $c $d $c > /mnt/h2c/t/d$d/f$c; d=$((d + 1)); done ;;
		delete) rm /mnt/h2c/t/d$c/f$c ;;
		rename) mv /mnt/h2c/t/d$c/f$c /mnt/h2c/t/d$((c + 1))/r$c ;;
		bulk) d=0; while [ $d -lt $TREE_FAN ]; do
			f=0; while [ $f -lt $(( (4000 + TREE_FAN - 1) / TREE_FAN )) ]; do
				printf '%s.%s %0600d\n' $c $f $c > /mnt/h2c/t/d$d/f$f; f=$((f + 1)); done
			d=$((d + 1)); done ;;
		esac
		sync
		timeout 600 umount /mnt/h2c
		echo "change-$c-frozen $fz0 $fz1 $(cat /sys/module/hammer2/parameters/sync_freeze) $nt $(( $(klog 'syncsnap: begin clindex') - b0 )) $(cat /sys/module/hammer2/parameters/sync_slave_nofront)"
		else
		timeout 600 umount /mnt/h2c; timeout 600 umount /mnt/h2s
		echo "change-$c-threads-down $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
		mount -t hammer2 /dev/vdb@CL /mnt/h2c || { echo "master-alone mount failed"; exit 1; }
		# The same length as the file it replaces, so only the block's xxh
		# tells the two apart.
		case $SHAPE in
		one) printf '%s.%s %0600d\n' $c $c $c > /mnt/h2c/t/d$c/f$c ;;
		few) d=0; while [ $d -lt 8 ]; do printf '%s.%s %0600d\n' $c $d $c > /mnt/h2c/t/d$d/f$c; d=$((d + 1)); done ;;
		spread) d=0; while [ $d -lt 100 ]; do printf '%s.%s %0600d\n' $c $d $c > /mnt/h2c/t/d$d/f$c; d=$((d + 1)); done ;;
		delete) rm /mnt/h2c/t/d$c/f$c ;;
		rename) mv /mnt/h2c/t/d$c/f$c /mnt/h2c/t/d$((c + 1))/r$c ;;
		bulk) d=0; while [ $d -lt $TREE_FAN ]; do
			f=0; while [ $f -lt $(( (4000 + TREE_FAN - 1) / TREE_FAN )) ]; do
				printf '%s.%s %0600d\n' $c $f $c > /mnt/h2c/t/d$d/f$f; f=$((f + 1)); done
			d=$((d + 1)); done ;;
		esac
		sync
		timeout 600 umount /mnt/h2c
		fi
		l0=$(kl | wc -l); e0=$(klog 'syncsnap: end clindex')
		# N3.5's memory reading: the FIFO's peak across the pass. The
		# sampler starts here, before the slave's remount below starts
		# the pass, so the baseline is the idle state immediately
		# before it, and it runs until the pass's end line. That
		# window is not the pass: it was 6 to 8 s around passes of 0.8
		# and 2.4 s at 100,000 files. So each sample goes to the kernel
		# log, five a second, and memin() takes the minimum and maximum
		# over the ones between the pass's begin and end lines. None
		# inside voids the reading.
		mem0=$(awk '/^MemAvailable:/{a=$2} /^Slab:/{s=$2} END{print a, s}' /proc/meminfo)
		( while true; do awk '/^MemAvailable:/{a=$2} /^Slab:/{s=$2} END{printf "h2mem: %s %s\n", a, s}' /proc/meminfo > /dev/kmsg; sleep 0.2; done ) 2>/dev/null &
		mempid=$!
		# The arms are set before the slave's device returns, so the knob
		# is read at the first pass of the thread it starts.
		if [ "$H2WALKS" = alt ]; then
			echo $((c % 2)) > /sys/module/hammer2/parameters/sync_walks
		fi
		if [ "$H2PRUNE" = cycle ]; then
			case $((c % 3)) in
			1) echo 0 > /sys/module/hammer2/parameters/sync_prune; echo 1 > /sys/module/hammer2/parameters/sync_walks ;;
			2) echo 1 > /sys/module/hammer2/parameters/sync_prune; echo 1 > /sys/module/hammer2/parameters/sync_walks ;;
			0) echo 0 > /sys/module/hammer2/parameters/sync_prune; echo 0 > /sys/module/hammer2/parameters/sync_walks ;;
			esac
			echo "change-$c-prune-set $(cat /sys/module/hammer2/parameters/sync_prune)"
		fi
		echo "change-$c-walks-set $(cat /sys/module/hammer2/parameters/sync_walks)"
		knob=
		[ $c = 1 ] && [ "$H2_FORCE_RESCAN" = 1 ] && knob=sync_force_rescan
		[ $c = 2 ] && [ "$H2_FAIL_STAMP" = 1 ] && knob=sync_fail_stamp
		[ $c = 1 ] && [ "$H2_NARROW_ALTER" != 0 ] && knob=sync_narrow_alter
		if [ -n "$knob" ]; then
			[ -e /sys/module/hammer2/parameters/$knob ] || {
				echo "cluster: COULD-NOT-RUN: no $knob knob; the module needs H2_LOCKDEBUG=1" >&2; exit 2; }
			echo 1 > /sys/module/hammer2/parameters/$knob
		fi
		if [ "$SHAPE" = frozen ]; then
			echo 0 > /sys/module/hammer2/parameters/sync_freeze
		else
			mount -t hammer2 /dev/vdc@ROOT /mnt/h2s || exit 1
		fi
		n=0
		until [ "$(klog 'syncsnap: end clindex')" -gt "$e0" ] || [ $n -ge "$TREE_SECS" ]; do sleep 1; n=$((n + 1)); done
		kill "$mempid" 2>/dev/null
		wait "$mempid" 2>/dev/null || true
		echo "change-$c-wait-seconds $n"
		echo "change-$c-mem-baseline-kb $mem0"
		# Slab grows as the scan allocates chains, so its reading is the
		# maximum; MemAvailable's is the minimum. Both are of the
		# samples inside the pass, and the window's count stands beside
		# theirs so a pass the sampler missed is told from a sampler
		# that never ran.
		mi=$(memin $l0)
		echo "change-$c-mem-samples ${mi%% *}"
		echo "change-$c-mem-avail-min-slab-max-kb ${mi#* }"
		echo "change-$c-mem-window-samples $(kl | tail -n +$((l0 + 1)) | grep -c 'h2mem: ')"
		{ echo "change $c baseline $mem0"; kl | tail -n +$((l0 + 1)) | grep 'h2mem: '; } >> /tmp/h2cluster.mem
		echo "change-$c-pass $(bracket $l0)"
		if [ "$SHAPE" = frozen ]; then
			echo "change-$c-prune $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: prune clindex/ { p = $0; sub(/.*syncsnap: prune clindex [0-9]* /, "", p); gsub(/ /, "_", p); print p; f = 1; exit } END { if (!f) print "none" }')"
			echo "change-$c-acted $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: verify clindex .* round 1 / { a = $0; sub(/.* acted /, "", a); sub(/ .*/, "", a); print a; f = 1; exit } END { if (!f) print "none" }')"
			echo "change-$c-stale-slot $(kl | tail -n +$((l0 + 1)) | grep -c 'syncsnap: stale slot flushed')"
			# Lever 2's skip in the timed pass: its pruning line, and the
			# records its rounds were fed and its slave cursor skipped.
			echo "change-$c-pruning $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: end clindex/ { exit } /syncsnap: pruning clindex/ { n++ } END { print n + 0 }')"
			echo "change-$c-ranges $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: end clindex/ { exit } /syncsnap: ranges clindex .* snapshot / { for (i = 1; i < NF; i++) { if ($i == "fed") f += $(i + 1); if ($i == "skipped") s += $(i + 1) } } END { print f + 0, s + 0 }')"
			echo 0 > /sys/module/hammer2/parameters/sync_slave_nofront
		fi
		[ -n "$knob" ] && echo "change-$c-knob-left $(cat /sys/module/hammer2/parameters/$knob)"
		echo "change-$c-rescan-all $(kl | tail -n +$((l0 + 1)) | grep -c 'syncthr: rescan all')"
		echo "change-$c-root-scans $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: verify clindex .* round 1 / { exit } /sync_slaves error/ { n++ } END { print n + 0 }')"
		echo "change-$c-stamp-failed $(kl | tail -n +$((l0 + 1)) | grep -c 'root stamp failed on demand')"
		# Root walks of the pass, every round: scans from key 0, scans
		# resumed elsewhere after the deferral cap, and stamps with no
		# rescan (1a); then each root scan's iterations, whose sum against
		# the root's key count is the walk count a resumed scan splits.
		# A narrowed round's scans run from a key to that key, so a scan
		# whose end is not the last key is one of them (1b) and counted
		# apart from 1a's resumed segments.
		echo "change-$c-root-walks $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: end clindex/ { exit } /START_SCAN/ { if ($(NF - 1) != "beg" || $(NF - 3) != "end") m++; else if ($(NF - 2) !~ /^f+$/) n++; else if ($NF ~ /^0+$/) f++; else r++ } /root stamp without a rescan/ { s++ } END { print f + 0, r + 0, s + 0, m + 0, n + 0 }')"
		echo "change-$c-narrowed $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: end clindex/ { exit } /syncsnap: narrowed clindex/ { n++; k += $NF } /syncsnap: carried round clindex/ { sub(/.*: /, ""); gsub(/ /, "_"); c = c $0 "," } END { print n + 0, (c == "" ? "-" : c), k + 0 }')"
		echo "change-$c-detached $(kl | tail -n +$((l0 + 1)) | grep -c 'syncsnap: detached clindex')"
		if [ "$H2_NARROW_ALTER" != 0 ]; then
			# The slave's inodes against the master's on media, before the
			# next change's pass can put one back.
			sync; echo 3 > /proc/sys/vm/drop_caches
			# CL's own inodes: a device also holds the pass's snapshots,
			# the target among them when a pass does not verify, so the
			# count is taken inside CL's block of the show, by the mode
			# line an inode prints and a dirent does not.
			cli='/filename "CL"$/ && !on && !past { on = 1; next } on && /^ *} \(inode\.[0-9]*, "CL"\)/ { on = 0; past = 1 } on && $1 == "mode" { n++ } END { print n + 0 }'
			echo "change-$c-inodes $(hammer2 -v show /dev/vdb 2>/dev/null | awk "$cli") $(hammer2 -v show /dev/vdc 2>/dev/null | awk "$cli")"
			echo "change-$c-altered $(kl | tail -n +$((l0 + 1)) | grep -c 'syncsnap: narrow alter destroyed [0-9a-f]* error 0$')"
		fi
		echo "change-$c-root-iters $(kl | tail -n +$((l0 + 1)) | awk '/syncsnap: end clindex/ { exit } /^\[[^]]*\] filekeys / { for (i = 1; i < NF; i++) if ($i == "iters") printf "%s ", $(i + 1) } END { print "" }')"
		c=$((c + 1))
	done
	echo "tree-errors $(klog 'hammer2_sync_slaves: error')"
	mount -t hammer2 /dev/vdb@CL /mnt/h2c || { echo "resume mount failed"; exit 1; }
	finish
	exit 0
fi

# 1. A lone SLAVE: start, pass, stop.
timeout 30 mount -t hammer2 /dev/vdb@ROOT /mnt/h2m || { echo "mount failed"; exit 1; }
echo "space-start $(stat -f -c %f /mnt/h2m)"
hammer2 -s /mnt/h2m -t SLAVE pfs-create LONE >/dev/null 2>&1
echo "lone-thread $(ps -eo stat,comm | awk '$2=="h2nod-LONE"{print $1}')"
sleep 12
echo "lone-passes $(passes LONE)"
c=$(passes LONE); n=0
while [ "$(passes LONE)" = "$c" ] && [ $n -lt 80 ]; do sleep 0.1; n=$((n + 1)); done
# The unmount's kernel stack, read once it has run a second, says where a
# slow one waited: a stop the thread never woke for waits in
# hammer2_thr_wait(), and a device slow to flush its cache waits in the
# block layer (p7-notes/seq43-lone.out: 1683 ms in blkdev_issue_flush()
# with the thread idle in its sleep).
t0=$(date +%s%N); umount /mnt/h2m & up=$!; ls=
while kill -0 $up 2>/dev/null; do
	[ -z "$ls" ] && [ $(( ($(date +%s%N) - t0) / 1000000 )) -ge 1000 ] &&
	    ls=$(awk '{print $2}' /proc/$up/stack 2>/dev/null | tr '\n' ' ')
	sleep 0.02
done
t1=$(date +%s%N); wait $up
echo "lone-umount-ms $(( (t1 - t0) / 1000000 ))"
echo "lone-umount-stack ${ls:-none}"
echo "lone-threads-after $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-LONE' /tmp/h2ps; true; } || echo unread)"
# The remount starts LONE's thread again, and pfs-delete stops it through
# hammer2_pfsdealloc(); the PFS goes so the two volumes differ only by CL.
mount -t hammer2 /dev/vdb@ROOT /mnt/h2m || exit 1
sleep 1
echo "lone-thread-remount $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-LONE' /tmp/h2ps; true; } || echo unread)"
hammer2 -s /mnt/h2m pfs-delete LONE >/dev/null 2>&1; echo "lone-delete-rc $?"
echo "lone-threads-deleted $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-LONE' /tmp/h2ps; true; } || echo unread)"
umount /mnt/h2m

# 2. A MASTER with a set, then a SLAVE in the same cluster on the other volume.
mount -t hammer2 /dev/vdb@ROOT /mnt/h2m || exit 1
hammer2 -s /mnt/h2m pfs-create CL >/dev/null 2>&1 || { echo "master pfs-create failed"; exit 1; }
clid=$(hammer2 -s /mnt/h2m pfs-list | awk '$3=="CL"{print $2}')
mount -t hammer2 /dev/vdb@CL /mnt/h2c || exit 1
mkdir -p /mnt/h2c/set/sub
i=0; while [ $i -lt 40 ]; do head -c $(( (i * 7919) % 300000 + 1 )) /dev/urandom > /mnt/h2c/set/f$i; i=$((i + 1)); done
i=0; while [ $i -lt 15 ]; do head -c $(( i * 4099 + 17 )) /dev/urandom > /mnt/h2c/set/sub/g$i; i=$((i + 1)); done
sync
mount -t hammer2 /dev/vdc@ROOT /mnt/h2s || exit 1
# 2b. A copy that fails part-way through the pass, H2_FAULT=N (default 0,
# phase absent). The thread's first pass after the SLAVE is created is the
# one copy this harness drives through the sync thread: once the slave's
# element has joined the master's pmp the frontend writes every later file
# to it directly, whether or not the slave's ROOT is mounted, which two runs
# of this phase placed after phase 3 measured (0 updates after phase 2,
# with the slave unmounted for the write and without). So the freemap
# allocator is told to refuse the next N allocations inside that pass, in
# the hold after its snapshot (sync_scan_hold_ms): set ahead of the pass, 16
# refusals went to three passes' snapshots and none reached a copy. A live
# pass has none and is armed ahead of the pfs-create. Needs H2_LOCKDEBUG=1.
#
# What is read: `fault-failed` is the module's own count of actions that
# returned non-zero, and a zero there means the window never reached a copy,
# so the convergence read at the end was never in question and the phase
# fails rather than passes. If the window has not closed when the wait ends
# the knob is disarmed here, or its refusals land on whatever allocates
# next. Whether the failed keys are copied by a later pass is the end-of-run
# fingerprint. The fail-open this phase is for: before 2026-10-16 the scan
# discarded each key's error and stamped the inode root's modify_tid
# regardless, so a refused copy compared equal on every later pass and was
# never retried; that reads here as `fault-failed` above zero and the slave
# short by those keys at the end, with no pass reporting an error.
fcount() { kl | grep 'filekeys' | tail -1 | sed -n 's/.* failed \([0-9]*\) .*/\1/p'; }; PP=/sys/module/hammer2/parameters
farm() { if [ -n "${2:-}" ]; then n=0; while [ "$(klog 'sync scan held')" = "$h0" ] && [ $n -lt 100 ]; do sleep 0.1; n=$((n + 1)); done; echo "$2-armed-tenths $n"; fi; echo 1 > $PP/fail_alloc_seen; echo "$1" > $PP/fail_alloc_count; echo 1 > $PP/fail_alloc_after; echo 0 > $PP/sync_scan_hold_ms; }
if [ "${H2_FAULT:-0}" != 0 ]; then
	[ -e /sys/module/hammer2/parameters/fail_alloc_count ] || {
		echo "cluster: COULD-NOT-RUN: H2_FAULT needs the fail_alloc_count knob, which only a module built with H2_LOCKDEBUG=1 has" >&2; exit 2; }
	echo "h2probe: fault phase begin" > /dev/kmsg
	h0=$(klog 'sync scan held')
	if [ "$H2SNAP" = 1 ]; then echo 2000 > $PP/sync_scan_hold_ms; else farm "$H2_FAULT"; fi
fi
hammer2 -s /mnt/h2s -t SLAVE -u "$clid" pfs-create CL >/dev/null 2>&1 || { echo "slave pfs-create failed"; exit 1; }
echo "cluster-thread $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
if [ "${H2_FAULT:-0}" != 0 ]; then
	[ "$H2SNAP" != 1 ] || farm "$H2_FAULT" fault; n=0
	while [ "$(cat /sys/module/hammer2/parameters/fail_alloc_after)" != 0 ] && [ $n -lt 600 ]; do sleep 0.1; n=$((n + 1)); done
	echo "fault-window-tenths $n"
	echo "fault-count-left $(cat /sys/module/hammer2/parameters/fail_alloc_count)"
	echo 0 > /sys/module/hammer2/parameters/fail_alloc_after
	echo 0 > /sys/module/hammer2/parameters/fail_alloc_count
fi
sleep 30
echo "cluster-passes $(passes CL)"
echo "cluster-updates $(klog 'syncthr: update inode')"
# H2SEEKVOTE=1 (H2_SYNC_SEEKVOTE): a MASTER with a SLAVE behind it seeks by
# the MASTER's walk alone, since a slave never decides a key. A file of
# eight blocks reaches both elements through the frontend, then block 3 is
# rewritten on the MASTER only (write_except 1), so the slave's copy is
# stale at an older modify_tid, which each volume's media is read for. A
# slave that voted would send the call to the scan, and one that wrote the
# walk's answer would make it differ from the scan's.
if [ "${H2SEEKVOTE:-0}" = 1 ]; then
	P=/sys/module/hammer2/parameters
	for k in seek_scanall seek_walked seek_fellback write_except; do
		[ -e $P/$k ] || { echo "cluster: COULD-NOT-RUN: no $k knob; the module needs H2_LOCKDEBUG=1" >&2; exit 2; }
	done
	dd if=/dev/urandom of=/mnt/h2c/sv bs=64k count=8 2>/dev/null; sync
	echo 1 > $P/write_except
	dd if=/dev/urandom of=/mnt/h2c/sv bs=64k seek=3 count=1 conv=notrunc 2>/dev/null; sync
	echo -1 > $P/write_except
	ino=$(stat -c %i /mnt/h2c/sv)
	svmods() {	# prefix: block 3's modify_tid on each volume's media
		for v in m:vdb s:vdc; do
			hammer2 -v show /dev/${v#*:} 2>/dev/null | awk -v p="$1" -v t=${v%%:*} -v n="$(printf '0x%016x' "$ino")" '
			/^ *inode\.[0-9]/ { mode = "inode"; next }
			mode == "inode" && $1 == "inum" { inum = $2 }
			/^ *data\.[0-9]/ { mode = "data"; key = $3; next }
			mode == "data" && /mod=/ { m = $0; sub(/.*mod=/, "", m); sub(/ .*/, "", m); if (inum == n && key ~ /^0000000000030000\//) print p, t, m; mode = "" }'
		done
	}
	svmods seekvote-mod
	w0=$(cat $P/seek_walked); b0=$(cat $P/seek_fellback)
	xfs_io -r -c "seek -a -r 0" -c "fiemap -v" /mnt/h2c/sv > /tmp/sv.walk 2>&1
	w1=$(cat $P/seek_walked); b1=$(cat $P/seek_fellback)
	echo 1 > $P/seek_scanall
	xfs_io -r -c "seek -a -r 0" -c "fiemap -v" /mnt/h2c/sv > /tmp/sv.scan 2>&1
	echo 0 > $P/seek_scanall
	# Again after the seek: a sync pass in between would leave the slave
	# current, and the check below passing on nothing stale.
	svmods seekvote-mod-after
	echo "seekvote-slave lines $(wc -l < /tmp/sv.walk) differ $(cmp -s /tmp/sv.walk /tmp/sv.scan && echo 0 || echo 1) walked $((w1 - w0)) fellback $((b1 - b0))"
	diff /tmp/sv.walk /tmp/sv.scan | head -5 | sed 's/^/seekvote-diff /'
	# A partial write into the stale block. Its pages are dropped and the
	# block is read cold, which leaves page-sized folios, and 4 KiB of it
	# is rewritten. The writeback fills the block once from the page cache
	# and every element writes it (hammer2_strategy_fill()), so both
	# volumes hold the master's block with the 4 KiB spliced in, under one
	# tid. Each element once assembled its own from its own chain, and the
	# slave kept its stale 60 KiB under the master's new tid, which the
	# sync pass, reading tids alone, left. Each volume's tid and data check
	# for block 3 are read from its media before and after, the block is
	# read back cold against the splice built here from the cold read, and
	# the fill counter must move; a slave current before the write voids
	# the reading.
	svsums() {	# prefix: block 3's modify_tid and xxh on each volume's media
		for v in m:vdb s:vdc; do
			hammer2 -v show /dev/${v#*:} 2>/dev/null | awk -v p="$1" -v t=${v%%:*} -v n="$(printf '0x%016x' "$ino")" '
			/^ *inode\.[0-9]/ { mode = "inode"; next }
			mode == "inode" && $1 == "inum" { inum = $2 }
			/^ *data\.[0-9]/ { mode = "data"; key = $3; m = ""; next }
			mode == "data" && /mod=/ { m = $0; sub(/.*mod=/, "", m); sub(/ .*/, "", m) }
			mode == "data" && /xxh=/ { x = $0; sub(/.*xxh=/, "", x); sub(/ .*/, "", x); if (inum == n && key ~ /^0000000000030000\//) print p, t, m, x; mode = "" }'
		done
	}
	sync
	echo 3 > /proc/sys/vm/drop_caches
	svsums seekvote-partial-before
	dd if=/mnt/h2c/sv of=/tmp/sv.b3 bs=64k skip=3 count=1 2>/dev/null
	dd if=/dev/urandom of=/tmp/sv.4k bs=4k count=1 2>/dev/null
	cp /tmp/sv.b3 /tmp/sv.want
	dd if=/tmp/sv.4k of=/tmp/sv.want bs=4k seek=1 conv=notrunc 2>/dev/null
	f0=$(cat $P/xop_fills 2>/dev/null || echo absent)
	dd if=/tmp/sv.4k of=/mnt/h2c/sv bs=4k seek=$((3 * 16 + 1)) count=1 conv=notrunc 2>/dev/null; s=$?
	sync
	f1=$(cat $P/xop_fills 2>/dev/null || echo absent)
	svsums seekvote-partial-after
	echo 3 > /proc/sys/vm/drop_caches
	dd if=/mnt/h2c/sv bs=64k skip=3 count=1 2>/dev/null | cmp -s - /tmp/sv.want; b=$?
	echo "seekvote-partial write $s fills $f0 $f1 back $b"
	# The sync thread must leave the healed slave alone: one pass, by its
	# line count, then the media read again.
	p0=$(passes CL); n=0
	while [ "$(passes CL)" = "$p0" ] && [ $n -lt 120 ]; do sleep 1; n=$((n + 1)); done
	echo "seekvote-partial-passes $(( $(passes CL) - p0 )) in $n s"
	sync; svsums seekvote-partial-pass
	rm -f /mnt/h2c/sv; sync
fi
if [ "${H2_FAULT:-0}" != 0 ]; then
	# Until the copies settle, the same settle the resume uses.
	n=0; last=-1; still=0
	while [ $n -lt ${H2_RESUME_SECS:-900} ]; do
		u=$(klog 'syncthr: update inode')
		if [ "$u" = "$last" ]; then still=$(( still + 1 )); else still=0; last=$u; fi
		[ "$still" -ge 15 ] && break
		sleep 1; n=$((n + 1))
	done
	f=$(fcount)
	echo "fault-failed ${f:-0}"
	echo "fault-settle-seconds $n"
	echo "fault-errors $(klog 'hammer2_sync_slaves: error')"
	echo "h2probe: fault phase end" > /dev/kmsg
fi

# 2c. The slave goes stale behind the master's back, so the thread's REPLACE
# and DESTROY arms run. A first pass is all inserts, and every later write
# reaches the slave element by the frontend (2b above), so nothing else in
# this harness drives those two arms through hammer2_sync_slaves(). Five
# files are written while clustered so the slave holds them, then the cluster
# comes down, the MASTER is mounted alone (its own device only: /mnt/h2s must
# be unmounted too, or the slave's device stays known and its element stays
# in the pmp), the five are deleted and five others rewritten, and the slave's
# device comes back. Its element joining the pmp starts the thread, whose
# first pass then finds five keys the master lacks (destroy) and five whose
# modify_tid differs (replace). H2_FAULT2=N refuses the first N allocations
# that pass's scan makes, armed as 2b's are, so the refusals land in those
# two arms and in its five inserts; the window and settle are 2b's.
# The counts are deltas of the module's own per-arm counters on the filekeys
# line; a zero delta means the arm never ran and the phase fails.
fieldc() { kl | grep 'filekeys' | tail -1 | sed -n "s/.* $1 \([0-9]*\).*/\1/p"; }
i=0; while [ $i -lt 5 ]; do head -c $(( i * 3001 + 500 )) /dev/urandom > /mnt/h2c/set/d$i; i=$((i + 1)); done
sync
n=0; last=-1; still=0
while [ $n -lt 120 ]; do
	u=$(klog 'syncthr: update inode')
	if [ "$u" = "$last" ]; then still=$(( still + 1 )); else still=0; last=$u; fi
	[ "$still" -ge 10 ] && break
	sleep 1; n=$((n + 1))
done
r0=$(fieldc replaced); d0=$(fieldc destroyed); f0=$(fieldc failed); a0=$(fieldc acted)
rs0=$(fieldc rescan)
timeout 60 umount /mnt/h2c; timeout 60 umount /mnt/h2s
echo "diverge-threads-down $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
mount -t hammer2 /dev/vdb@CL /mnt/h2c || { echo "master-alone mount failed"; exit 1; }
rm -f /mnt/h2c/set/d0 /mnt/h2c/set/d1 /mnt/h2c/set/d2 /mnt/h2c/set/d3 /mnt/h2c/set/d4
i=30; while [ $i -lt 35 ]; do head -c $(( i * 2003 + 777 )) /dev/urandom > /mnt/h2c/set/f$i; head -c 3000 /dev/urandom > /mnt/h2c/set/new$i; i=$((i + 1)); done
sync
timeout 60 umount /mnt/h2c
if [ "${H2_FAULT2:-0}" != 0 ]; then
	[ -e /sys/module/hammer2/parameters/fail_alloc_count ] || {
		echo "cluster: COULD-NOT-RUN: H2_FAULT2 needs the fail_alloc_count knob, which only a module built with H2_LOCKDEBUG=1 has" >&2; exit 2; }
	echo "h2probe: diverge fault begin" > /dev/kmsg
	h0=$(klog 'sync scan held'); sd0=$(klog 'syncsnap: stale CL.h2sync-src deleted$'); rd0=$(klog 'syncsnap: delete CL.h2sync-src error 28')
	if [ "$H2SNAP" = 1 ]; then echo 2000 > $PP/sync_scan_hold_ms; else farm "$H2_FAULT2"; fi
fi
p0=$(passes CL)
mount -t hammer2 /dev/vdc@ROOT /mnt/h2s || exit 1
echo "diverge-threads-up $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
if [ "${H2_FAULT2:-0}" != 0 ]; then
	[ "$H2SNAP" != 1 ] || farm "$H2_FAULT2" diverge; n=0
	while [ "$(cat /sys/module/hammer2/parameters/fail_alloc_after)" != 0 ] && [ $n -lt 600 ]; do sleep 0.1; n=$((n + 1)); done
	echo "diverge-window-tenths $n"
	echo "diverge-count-left $(cat /sys/module/hammer2/parameters/fail_alloc_count)"
	echo 0 > /sys/module/hammer2/parameters/fail_alloc_after
	echo 0 > /sys/module/hammer2/parameters/fail_alloc_count
fi
n=0; last=-1; still=0
while [ $n -lt ${H2_RESUME_SECS:-900} ]; do
	u=$(fieldc acted)
	if [ "$u" = "$last" ]; then still=$(( still + 1 )); else still=0; last=$u; fi
	[ "$still" -ge 15 ] && [ $(( $(passes CL) - p0 )) -ge 2 ] && break
	sleep 1; n=$((n + 1))
done
echo "diverge-settle-seconds $n"
echo "diverge-passes $(( $(passes CL) - p0 ))"
echo "diverge-replaced $(( $(fieldc replaced) - ${r0:-0} ))"
echo "diverge-destroyed $(( $(fieldc destroyed) - ${d0:-0} ))"
echo "diverge-failed $(( $(fieldc failed) - ${f0:-0} ))"
echo "diverge-acted $(( $(fieldc acted) - ${a0:-0} ))"
echo "diverge-rescanned $(( $(fieldc rescan) - ${rs0:-0} ))"
echo "diverge-errors $(klog 'hammer2_sync_slaves: error')"; echo "diverge-snapdel $(( $(klog 'syncsnap: delete CL.h2sync-src error 28') - ${rd0:-0} )) $(( $(klog 'syncsnap: stale CL.h2sync-src deleted$') - ${sd0:-0} ))"
[ "${H2_FAULT2:-0}" != 0 ] && echo "h2probe: diverge fault end" > /dev/kmsg
mount -t hammer2 /dev/vdb@CL /mnt/h2c || exit 1

# 3. Change the master with the slave's copy in place.
rm -f /mnt/h2c/set/f0 /mnt/h2c/set/f1 /mnt/h2c/set/f2 /mnt/h2c/set/f3 /mnt/h2c/set/f4
rm -f /mnt/h2c/set/f5 /mnt/h2c/set/f6 /mnt/h2c/set/f7 /mnt/h2c/set/f8 /mnt/h2c/set/f9
rm -f /mnt/h2c/set/sub/g*; rmdir /mnt/h2c/set/sub
i=10; while [ $i -lt 15 ]; do head -c $(( i * 5003 + 70000 )) /dev/urandom > /mnt/h2c/set/f$i; i=$((i + 1)); done
i=0; while [ $i -lt 5 ]; do head -c $(( i * 12007 + 9000 )) /dev/urandom > /mnt/h2c/set/n$i; i=$((i + 1)); done
mv /mnt/h2c/set/f20 /mnt/h2c/set/renamed20
sync
c=$(passes CL)
sleep 30
echo "change-passes $(( $(passes CL) - c ))"
echo "change-files $(find /mnt/h2c/set -type f | wc -l)"
echo "pass-errors $(klog 'hammer2_sync_slaves: error')"

# 3b. Lever 2's leg controls, H2_VETO_HOOK=n. Phase 3's passes left a
# generation adopted. The hook is armed, a change gives the next pass a
# snapshot to take, and the pass that spends it prints the hook line ahead
# of its capture; a second change gives one pass after it. The two writers
# are held 20 s in a create under hook/, and the change is made in the
# root while the hold lasts, with its sync in the background, since the
# held inode can keep that sync waiting.
# Under HOOKBULK (H2_PRUNE=1 on the default shape) the phase runs with or
# without a hook. Its files go into hookbulk/ first, and a pass begun after
# them must read eligible and verify, so the generation it adopts
# postdates them and the passes after the hook have subtrees to skip. The
# pass after the hooked one is waited out, both devices are synced, and
# each device's copy of CL is read by `hammer2 -v show`: the slave must
# hold the change vh0 and the held writer's w0 as the master does, which
# is the pass after each hook still copying the key with the skip on.
if [ "$H2_VETO_HOOK" != 0 ] || [ "$HOOKBULK" != 0 ]; then
	[ "$H2_VETO_HOOK" = 0 ] || [ -e /sys/module/hammer2/parameters/sync_veto_hook ] || {
		echo "cluster: COULD-NOT-RUN: no sync_veto_hook knob; the module needs H2_LOCKDEBUG=1" >&2; exit 2; }
	mkdir /mnt/h2c/hook; sync
	if [ "$HOOKBULK" != 0 ]; then
		# The slave's element is joined, so the frontend would write
		# every file below to it and the media check would read the
		# frontend's copy. With the frontend kept off the slave, only
		# the pass writes it, as in the frozen shape.
		[ -e /sys/module/hammer2/parameters/sync_slave_nofront ] || {
			echo "cluster: COULD-NOT-RUN: no sync_slave_nofront knob; H2_HOOK_BULK needs H2_LOCKDEBUG=1" >&2; exit 2; }
		echo 1 > /sys/module/hammer2/parameters/sync_slave_nofront
		echo "hook-bulk-nofront $(cat /sys/module/hammer2/parameters/sync_slave_nofront)"
		mkdir /mnt/h2c/hookbulk
		seq -f '/mnt/h2c/hookbulk/b%g' 1 "$HOOKBULK" | xargs touch
		sync
		g=0; bg=none
		while [ $g -lt 8 ]; do
			g=$((g + 1)); lg=$(kl | wc -l); eg=$(klog 'syncsnap: end clindex')
			printf 'tick\n' > /mnt/h2c/hookbulk/tick; sync
			n=0; until [ "$(klog 'syncsnap: end clindex')" -gt "$eg" ] || [ $n -ge 120 ]; do sleep 1; n=$((n + 1)); done
			# Only a pass begun after the files counts.
			bg=$(kl | tail -n +$((lg + 1)) | awk '
				/syncsnap: begin clindex/ { b = 1; p = "none"; w = "none"; next }
				!b { next }
				/syncsnap: prune clindex/ && p == "none" { p = $0; sub(/.*syncsnap: prune clindex [0-9]* /, "", p); sub(/ .*/, "", p) }
				/syncsnap: (verified|newer|unverified|interrupted|detached) clindex/ && w == "none" { w = $0; sub(/.*syncsnap: /, "", w); sub(/ .*/, "", w) }
				/syncsnap: end clindex/ { last = p "_" w; b = 0; if (last == "eligible_verified") exit }
				END { print (last == "" ? "none" : last) }')
			[ "$bg" = eligible_verified ] && break
		done
		echo "hook-bulk-gen $g $bg"
		# The idle stamp next. A snapshot pass stamps the slave's root
		# with the snapshot's tid, so the first quiet cadence after the
		# generation runs the live pass to bring it to the live one
		# (doc/SYNC_DESIGN.md, "The idle stamp pass stays"). A hook armed
		# before it met that pass inside its hold: the thread then waited
		# the held writer out and began no snapshot pass inside the hold.
		# An idle line reading the two roots equal is the stamp done.
		li=$(kl | wc -l); n=0
		until kl | tail -n +$((li + 1)) | awk '/syncsnap: idle clindex/ { for (i = 1; i <= NF; i++) { if ($i == "master") m = $(i + 1); if ($i == "slave") v = $(i + 1) } if (m == v) { f = 1; exit } } END { exit !f }' || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done
		echo "hook-bulk-idle $n"
	fi
	pr0=$(klog 'syncsnap: prune clindex')
	echo "h2probe: veto hook begin" > /dev/kmsg
	[ "$H2_VETO_HOOK" = 0 ] || echo "$H2_VETO_HOOK" > /sys/module/hammer2/parameters/sync_veto_hook
	case $H2_VETO_HOOK in
	0)
		head -c 5003 /dev/urandom > /mnt/h2c/vh0; sync ;;
	1|2)
		touch /mnt/h2c/hook/w0 & wpid=$!
		n=0; until [ "$(klog 'syncsnap: veto writer .* held')" -ge 1 ] || [ $n -ge 100 ]; do sleep 0.1; n=$((n + 1)); done
		head -c 5003 /dev/urandom > /mnt/h2c/vh0; sync & spid=$!
		wait $wpid; wait $spid ;;
	*)
		head -c 5003 /dev/urandom > /mnt/h2c/vh0; sync
		n=0; until [ "$(klog 'syncsnap: hook ')" -ge 1 ] || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done ;;
	esac
	n=0; until [ $(( $(klog 'syncsnap: prune clindex') - pr0 )) -ge 1 ] || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done
	pr1=$(klog 'syncsnap: prune clindex')
	head -c 7001 /dev/urandom > /mnt/h2c/vh1; sync
	n=0; until [ $(( $(klog 'syncsnap: prune clindex') - pr1 )) -ge 1 ] || [ $n -ge 60 ]; do sleep 1; n=$((n + 1)); done
	if [ "$HOOKBULK" != 0 ]; then
		# The pass that printed the prune line after pr1 ends before the
		# marker, so its ranges line is inside it and its copy on the slave.
		n=0; until [ "$(kl | awk -v k=$((pr1 + 1)) '/syncsnap: prune clindex/ { if (++p == k) on = 1; next } on && /syncsnap: end clindex/ { e = 1; exit } END { print e + 0 }')" = 1 ] || [ $n -ge 120 ]; do sleep 1; n=$((n + 1)); done
		echo "hook-bulk-next-end-seconds $n"
	fi
	echo "h2probe: veto hook end" > /dev/kmsg
	echo "veto-hook-left $(cat /sys/module/hammer2/parameters/sync_veto_hook 2>/dev/null)"
	echo "veto-hook-lines $(klog 'syncsnap: hook ')"
	# The last prune line before the phase, the hook line, the first
	# prune line after it and the one after that, how many prune lines
	# fell inside a writer's hold and how many passes began inside it,
	# and the seconds from the hold's release to the first prune line
	# after it, about how long a pass begun inside the hold waited there.
	kl | awk '
		{ l = $0; sub(/^\[[^]]*\] /, "", l) }
		/h2probe: veto hook begin/ { b = 1; next }
		/h2probe: veto hook end/ { e = 1; next }
		!b && /syncsnap: prune clindex/ { before = l; next }
		!b || e { next }
		/syncsnap: hook / { hk = l; next }
		hk != "" && p == "" && /syncsnap: snapshot .* blockset stale/ { hst++; next }
		/syncsnap: veto writer .* held/ { hold = 1; next }
		/syncsnap: veto writer .* released/ { hold = 0; rel = t(); next }
		hold && /syncsnap: begin clindex/ { begun++; next }
		/syncsnap: prune clindex/ {
			if (hold) held++
			else if (begun && !held && rel != "" && after == "") after = t() - rel
			if (hk != "" && p == "") p = l
			else if (p != "" && nx == "") nx = l
		}
		END {
			print "veto-hook-before " (before == "" ? "none" : before)
			print "veto-hook-line " (hk == "" ? "none" : hk)
			print "veto-hook-prune " (p == "" ? "none" : p)
			print "veto-hook-next " (nx == "" ? "none" : nx)
			print "veto-hook-held " held + 0
			print "veto-hook-begun " begun + 0
			print "veto-hook-stale " hst + 0
			print "veto-hook-after-release " (after == "" ? "none" : sprintf("%.3f", after))
		}
		function t() { s = $0; sub(/^\[ */, "", s); sub(/\].*/, "", s); return s + 0 }'
	if [ "$HOOKBULK" != 0 ]; then
		# Range records fed and skipped, and pruning lines, between the
		# markers: the hooked pass and the one after it.
		kl | awk '
			/h2probe: veto hook begin/ { b = 1; next }
			/h2probe: veto hook end/ { exit }
			!b { next }
			/syncsnap: pruning clindex/ { pn++ }
			/syncsnap: ranges clindex .* snapshot / { n++; for (i = 1; i < NF; i++) { if ($i == "fed") f += $(i + 1); if ($i == "skipped") s += $(i + 1) } }
			END { print "hook-bulk-ranges " f + 0, s + 0, n + 0; print "hook-bulk-pruning " pn + 0 }'
		# Each device's copy of CL as its media holds it after a sync:
		# the bulk's entries (the reading is current only if the slave
		# holds them), w0's and vh0's inode numbers, vh0's data blocks.
		sync
		for d in vdb vdc; do
			hammer2 -v show /dev/$d 2>/dev/null | awk '
			/filename "CL"$/ && !on && !past { on = 1; next }
			on && /^ *} \(inode\.[0-9]*, "CL"\)/ { on = 0; past = 1; next }
			!on { next }
			/^ *inode\.[0-9]/ { mode = "inode"; next }
			/^ *dirent\.[0-9]/ { mode = "dirent"; name = ""; next }
			/^ *data\.[0-9]/ { mode = "data"; key = $3; next }
			/^ *(indirect|empty)\.[0-9]/ { mode = ""; next }
			mode == "dirent" && $1 == "filename" { name = $2 }
			mode == "dirent" && $1 == "inum" { print "dirent", name, $2 }
			mode == "inode" && $1 == "inum" { inum = $2 }
			mode == "data" && /xxh=/ { sub(/.*xxh=/, ""); print "data", inum, key, $1 }' > /tmp/h2hb.$d
			nb=$(grep -c '^dirent "b[0-9]*" ' /tmp/h2hb.$d)
			iw=$(awk '$1 == "dirent" && $2 == "\"w0\"" { print $3 }' /tmp/h2hb.$d)
			iv=$(awk '$1 == "dirent" && $2 == "\"vh0\"" { print $3 }' /tmp/h2hb.$d)
			dv=$(awk -v i="$iv" '$1 == "data" && $2 == i { printf "%s%s:%s", c, $3, $4; c = "," }' /tmp/h2hb.$d)
			echo "hook-bulk-media-$d $(wc -l < /tmp/h2hb.$d) $nb ${iw:-none} ${iv:-none} ${dv:-none}"
		done
		echo 0 > /sys/module/hammer2/parameters/sync_slave_nofront
	fi
	# What the phase wrote goes, so the run's counts of the master's
	# files read as without it.
	rm -f /mnt/h2c/vh0 /mnt/h2c/vh1 /mnt/h2c/hook/w0; rmdir /mnt/h2c/hook
	[ "$HOOKBULK" = 0 ] || rm -rf /mnt/h2c/hookbulk
	sync
fi

# 3c. Lever 2's audit (N8d; doc/SYNC_DESIGN.md, "Backstops and S5"),
# H2_AUDIT under H2_PRUNE=1 and H2_PRUNE_K. With the frontend kept off the
# slave, one file a pass is written in CL's root and the pass waited out,
# until a pass prints its audit's verdict and one more pass has ended, at
# most 2K + 6 passes. alter arms sync_prune_alter first, so the next
# pruned verification destroys one slave inode its range record covers,
# which only the audit can see, and only a verdict after that counts;
# raise does the same with sync_prune_alter_raise, so the inode is
# modified at a fresh tid and kept as newer, which the audit must read
# clean;
# void arms sync_audit_hold_ms and, inside the first hold, creates one
# file through CL with the frontend let onto the slave; early does the same
# inside sync_audit_early_ms's hold, which a pass due an audit takes after
# its snapshot and before its first pruned round. The target is
# listed when the verdict's pass has ended, and under alter the slave's CL
# is read for the destroyed inode at the phase's end. space reads the
# kept target's held space once K - 1 pruned verifications have kept it,
# before the audit's pass: the bytes of every block the target's subtree
# references and CL's does not, from the slave's media after a sync,
# beside the volume's allocator size, a twentieth of which is the
# reserve (hammer2_vfsops.c, free_reserved).
if [ "$H2AUDIT" != 0 ]; then
	[ -e /sys/module/hammer2/parameters/sync_prune_alter ] || {
		echo "cluster: COULD-NOT-RUN: no sync_prune_alter knob; H2_AUDIT needs H2_LOCKDEBUG=1" >&2; exit 2; }
	# the churn's files, written while the frontend still reaches the
	# slave, so each starts on both elements
	cl=1; ch=$((H2AUDITCHURN + 1))
	if [ "$H2AUDITCHURN" != 0 ]; then
		mkdir -p /mnt/h2c/churn
		f=1; while [ $f -le "$H2AUDITCHURN" ]; do printf '0.%s %0600d\n' $f 0 > /mnt/h2c/churn/c$f; f=$((f + 1)); done
		sync
	fi
	echo "audit-churn $H2AUDITCHURN $(ls /mnt/h2c/churn 2>/dev/null | grep -c .)"
	echo 1 > /sys/module/hammer2/parameters/sync_slave_nofront
	echo "h2probe: audit begin" > /dev/kmsg
	case $H2AUDIT in
	alter)
		if [ "$H2ALTERHELD" = 1 ]; then
			[ -e /sys/module/hammer2/parameters/sync_prune_alter_held ] || {
				echo "cluster: COULD-NOT-RUN: no sync_prune_alter_held knob in this module" >&2; exit 2; }
			echo 1 > /sys/module/hammer2/parameters/sync_prune_alter_held
		fi
		echo "audit-alter-held $(cat /sys/module/hammer2/parameters/sync_prune_alter_held 2>/dev/null || echo none)"
		echo 1 > /sys/module/hammer2/parameters/sync_prune_alter ;;
	raise)
		[ -e /sys/module/hammer2/parameters/sync_prune_alter_raise ] || {
			echo "cluster: COULD-NOT-RUN: no sync_prune_alter_raise knob in this module" >&2; exit 2; }
		echo 1 > /sys/module/hammer2/parameters/sync_prune_alter_raise
		echo 1 > /sys/module/hammer2/parameters/sync_prune_alter ;;
	void) echo 20000 > /sys/module/hammer2/parameters/sync_audit_hold_ms ;;
	early)
		[ -e /sys/module/hammer2/parameters/sync_audit_early_ms ] || {
			echo "cluster: COULD-NOT-RUN: no sync_audit_early_ms knob in this module" >&2; exit 2; }
		echo 1 > /sys/module/hammer2/parameters/sync_prune_alter ;;
	esac
	# The early hold is armed once the alter has destroyed, so that it is
	# taken by the audit that reads the destroy. Armed with the phase, it
	# was taken by an audit due before any pruned verification that fed a
	# range record, which is the alter's only site (probe 1 at 7b8cf873).
	ad0=$(klog 'syncsnap: prune alter destroyed'); ea=0
	# whether the verdict has printed, and the passes ended since
	ascan() { kl | awk -v a="$H2AUDIT" '
		/h2probe: audit begin/ { b = 1; next }
		!b { next }
		/syncsnap: prune alter (destroyed|raised)/ { d = 1; next }
		/syncsnap: (audit (clean|void|unread)|prune missed) clindex/ { if ((a != "alter" && a != "raise" && a != "early") || d) v = 1; next }
		/syncsnap: pruned verification clindex/ { k = $0; sub(/ since taken.*/, "", k); sub(/.* /, "", k); if (k + 0 > m) m = k + 0 }
		v && /syncsnap: end clindex/ { e++ }
		END { print v + 0, e + 0, m + 0 }'; }
	i=0; lv=none; tc=none; tin=none; sp=none
	while [ $i -lt $(( 2 * H2PRUNEK + 6 )) ]; do
		i=$((i + 1)); e0=$(klog 'syncsnap: end clindex')
		if [ "$H2AUDITCHURN" != 0 ]; then
			f=$cl; while [ $f -lt $ch ]; do printf '%s.%s %0600d\n' $i $f $i > /mnt/h2c/churn/c$f; f=$((f + 1)); done
			f=0; while [ $f -lt $((H2AUDITCHURN / 10)) ]; do rm -f /mnt/h2c/churn/c$cl; cl=$((cl + 1)); f=$((f + 1)); done
			f=0; while [ $f -lt $((H2AUDITCHURN / 10)) ]; do printf '%s.%s %0600d\n' $i $ch $i > /mnt/h2c/churn/c$ch; ch=$((ch + 1)); f=$((f + 1)); done
		fi
		head -c 4001 /dev/urandom > /mnt/h2c/au$i; sync
		n=0
		until [ "$(klog 'syncsnap: end clindex')" -gt "$e0" ] || [ $n -ge 240 ]; do
			if [ "$H2AUDIT" = early ] && [ "$ea" = 0 ] &&
			    [ "$(klog 'syncsnap: prune alter destroyed')" -gt "$ad0" ]; then
				echo 20000 > /sys/module/hammer2/parameters/sync_audit_early_ms; ea=1
			fi
			# the hold the create is made inside has begun
			held=0
			if [ "$tc" = none ]; then
				case $H2AUDIT in
				void) held=$(klog 'hammer2: sync audit held') ;;
				early) held=$(klog 'hammer2: sync audit early held') ;;
				esac
			fi
			if [ "$held" -ge 1 ]; then
				echo 0 > /sys/module/hammer2/parameters/sync_audit_hold_ms
				echo 0 > /sys/module/hammer2/parameters/sync_audit_early_ms 2>/dev/null
				# The frontend stays on the slave from here: a new
				# inode's chain is inserted on each element by a later
				# modifying XOP (hammer2_inode_chain_ins()), which
				# sync_slave_nofront would skip on the slave, leaving
				# the inode holding a chain the slave's tree never got.
				echo 0 > /sys/module/hammer2/parameters/sync_slave_nofront
				if [ "$H2AUDIT" = early ]; then
					# A modifying XOP to the slave between the snapshot
					# and the first pruned round; the difference the
					# audit reads is the alter's, made by the thread and
					# not the frontend. An unlink's dirent is a key a
					# pruned round copies back, so its pass still
					# reaches the audit once a round acts on nothing;
					# a create's key is one the slave keeps above the
					# cut, which no pruned round clears (trial 4); a
					# file deep in a directory changes the directory,
					# which a pruned round compares (trial 5); and a
					# deleted top-level entry's inode was still on the
					# slave when the audit round read it (trial 7).
					rm /mnt/h2c/au1; tc=$?
				else
					touch /mnt/h2c/auvoid; tc=$?
				fi
				case $H2AUDIT in
				void) tin=$(( 1 - $(klog 'hammer2: sync audit hold ended') )) ;;
				early) tin=$(( 1 - $(klog 'hammer2: sync audit early hold ended') )) ;;
				esac
			fi
			sleep 0.5; n=$((n + 1))
		done
		set -- $(ascan)
		if [ "$H2AUDIT" = space ] && [ "$sp" = none ] && [ "${3:-0}" -ge $((H2PRUNEK - 1)) ]; then
			sync
			sp="${3:-0} $(hammer2 -v show /dev/vdc 2>/dev/null | awk '
				/filename "CL"$/ && !c && !t { c = 1; next }
				c && /^ *} \(inode\.[0-9]*, "CL"\)/ { c = 0; next }
				/filename "CL\.h2sync-tgt"$/ && !c && !t { t = 1; next }
				t && /^ *} \(inode\.[0-9]*, "CL\.h2sync-tgt"\)/ { t = 0; next }
				(c || t) && /^ *[a-z]+\.[0-9]+ +[0-9a-f]+ / { if (c) inc[$2] = 1; else ing[$2] = 1 }
				END {
					for (o in ing) {
						if (o in inc) continue
						r = ((index("0123456789abcdef", substr(o, 15, 1)) - 1) * 16 + index("0123456789abcdef", substr(o, 16, 1)) - 1) % 64
						if (r > 0) { b += 2 ^ r; n++ }
					}
					printf "%.0f %d\n", b, n
				}')"
		fi
		[ "$lv" = none ] && [ "${2:-0}" -ge 1 ] && lv=$(hammer2 -s /mnt/h2s pfs-list 2>/dev/null | grep -c 'h2sync-tgt')
		[ "${2:-0}" -ge 2 ] && break
	done
	echo 0 > /sys/module/hammer2/parameters/sync_prune_alter
	echo 0 > /sys/module/hammer2/parameters/sync_prune_alter_raise 2>/dev/null
	echo 0 > /sys/module/hammer2/parameters/sync_prune_alter_held 2>/dev/null
	echo 0 > /sys/module/hammer2/parameters/sync_audit_hold_ms
	echo 0 > /sys/module/hammer2/parameters/sync_audit_early_ms 2>/dev/null
	echo "h2probe: audit end" > /dev/kmsg
	if [ "$H2AUDIT" = raise ]; then
		# The rounds after a newer keep (96139e98): with pruning off a
		# pass compares the raised inode, keeps it newer, and copies a
		# file written for it in the same round; that round must not end
		# the pass, whose next round acts on nothing and verifies. A
		# pruned pass skips the inode's range and never reaches this.
		# The write goes in at once, the phase having ended on a pass's
		# end: with the master idle the next pass would be the idle
		# stamp's live pass, which has no newer keep and copies the
		# master's inode over the raised one (trial 6, 228 s).
		echo "h2probe: sync_prune off" > /dev/kmsg
		echo 0 > /sys/module/hammer2/parameters/sync_prune
		echo "h2probe: audit newer-act write" > /dev/kmsg
		head -c 4001 /dev/urandom > /mnt/h2c/aunewer; sync
		n=0; e0=$(klog 'syncsnap: end clindex')
		until [ "$(klog 'syncsnap: end clindex')" -gt "$e0" ] || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
		echo 1 > /sys/module/hammer2/parameters/sync_prune
		echo "h2probe: sync_prune on" > /dev/kmsg
		rk=$(kl | awk '/syncsnap: prune alter raised/ { k = $0; sub(/.* raised /, "", k); sub(/ .*/, "", k) } END { print k }')
		# the first pass begun after the write: whether it kept the
		# raised inode newer, its verdict, its rounds, and the acts
		# its verdict line reports where it prints them
		echo "audit-newer-act $(kl | awk -v k="${rk:-none}" '
			/h2probe: audit newer-act write/ { w = 1; next }
			!w { next }
			/syncsnap: begin clindex/ { if (p) exit; p = 1; next }
			!p { next }
			index($0, "syncsnap: kept newer " k "/") { kn = 1 }
			/syncsnap: (verified|newer|unverified|interrupted|detached) clindex/ {
				for (j = 1; j < NF; j++) {
					if ($j == "syncsnap:") v = $(j + 1)
					if ($j == "rounds") r = $(j + 1)
					if ($j == "acted") a = $(j + 1)
				}
			}
			/syncsnap: end clindex/ { exit }
			END { print kn + 0, (v == "" ? "none" : v), (r == "" ? "none" : r), (a == "" ? "none" : a) }')"
	fi
	echo "audit-passes $i"
	echo "audit-tgt-listed $lv"
	echo "audit-void-touch $tc $tin"
	# pruned verifications the target had outlived, its held bytes and blocks
	echo "audit-space $sp"
	echo "audit-allocator $(hammer2 volhdr /dev/vdc 2>/dev/null | awk '$1 == "allocator_size" { print $2; exit }')"
	echo "audit-missed-param $(cat /sys/module/hammer2/parameters/sync_prune_missed)"
	kl | awk '
		/h2probe: audit begin/ { b = 1; next }
		/h2probe: audit end/ { exit }
		!b { next }
		/hammer2: sync audit early hold ended/ { eh = 1 }
		eh && ev == "" && /syncsnap: audit clean clindex/ { ev = "clean" }
		eh && ev == "" && /syncsnap: audit void clindex/ { ev = "void" }
		eh && ev == "" && /syncsnap: audit unread clindex/ { ev = "unread" }
		eh && ev == "" && /syncsnap: prune missed clindex/ { ev = "missed" }
		eh && ev == "" && /syncsnap: end clindex/ { ev = "none" }
		/syncsnap: pruned verification clindex/ { pv++; next }
		/syncsnap: prune alter destroyed/ { dk = $0; sub(/.* destroyed /, "", dk); sub(/ .*/, "", dk); de = $0; sub(/.* error /, "", de); sub(/ .*/, "", de); next }
		/syncsnap: prune alter raised/ { rk = $0; sub(/.* raised /, "", rk); sub(/ .*/, "", rk); re = $0; sub(/.* error /, "", re); sub(/ .*/, "", re); next }
		(rk != "" || dk != "") && /syncsnap: prune clindex [0-9]* eligible/ { rel++ }
		rk != "" && rn == "" && /syncsnap: audit clean clindex/ { rn = $0; sub(/.*, kept newer /, "", rn); sub(/ .*/, "", rn) }
		/syncsnap: prune alter found no inode/ { dn++; next }
		/syncsnap: audit clean clindex/ { c++; if (cl == "") cl = after(); next }
		/syncsnap: audit void clindex/ { vo++; next }
		/syncsnap: audit unread clindex/ { u++; next }
		/syncsnap: prune missed clindex/ { m++; if (ml == "") ml = after(); next }
		m && /syncsnap: prune off clindex [0-9]*: disabled/ { off++ }
		END {
			print "audit-counts " pv + 0, c + 0, vo + 0, u + 0, m + 0, off + 0, dn + 0
			print "audit-after " (cl == "" ? "none" : cl), (ml == "" ? "none" : ml)
			print "audit-destroyed " (dk == "" ? "none" : dk), (de == "" ? "none" : de), rel + 0
			# the raised inode, its error, the newer keeps of the first clean
			# audit after it, and the passes after it the capture let prune
			print "audit-raised " (rk == "" ? "none" : rk), (re == "" ? "none" : re), (rn == "" ? "none" : rn), rel + 0
			# the verdict printed in the pass the early hold was in, none if that pass ended first
			print "audit-early-verdict " (ev == "" ? "none" : ev)
		}
		function after(  j) { for (j = 1; j < NF; j++) if ($j == "after") return $(j + 1); return "none" }'
	if [ "$H2AUDIT" = alter ]; then
		# The destroyed inode's number, and how many inodes of that number
		# the slave's CL holds on its media after a sync.
		sync
		dk=$(kl | awk '/syncsnap: prune alter destroyed/ { k = $0; sub(/.* destroyed /, "", k); sub(/ .*/, "", k) } END { print k }')
		echo "audit-restored $(hammer2 -v show /dev/vdc 2>/dev/null | awk -v k="$dk" '
			BEGIN { sub(/^0*/, "", k) }
			/filename "CL"$/ && !on && !past { on = 1; next }
			on && /^ *} \(inode\.[0-9]*, "CL"\)/ { on = 0; past = 1; next }
			!on { next }
			/^ *inode\.[0-9]/ { mode = "inode"; next }
			/^ *dirent\.[0-9]/ { mode = ""; next }
			/^ *data\.[0-9]/ { mode = ""; next }
			/^ *(indirect|empty)\.[0-9]/ { mode = ""; next }
			mode == "inode" && $1 == "inum" { v = tolower($2); sub(/^0x/, "", v); sub(/^0*/, "", v); if (k != "" && v == k) n++ }
			END { print n + 0 }')"
	fi
	echo 0 > /sys/module/hammer2/parameters/sync_slave_nofront
	rm -f /mnt/h2c/au[0-9]* /mnt/h2c/auvoid /mnt/h2c/aunewer
	rm -rf /mnt/h2c/churn
	sync
fi

# 3d. The live deferral's wait for a held inode (H2_LIVE_HOLD=1). The knob
# names set/, so the idle stamp's live pass after the change below replaces
# it and holds its slave chain before the deferral. The create is started
# inside the hold and waits on that chain from its own XOP while it holds
# set/'s inode lock. Once the hold ends the pass must not wait for that
# lock: it leaves the inode for the next pass, the create completes, and a
# later live pass stamps the slave's root equal to the master's.
if [ "${H2LIVEHOLD:-0}" = 1 ]; then
	[ -e /sys/module/hammer2/parameters/sync_live_defer_hold_ms ] || {
		echo "cluster: COULD-NOT-RUN: no sync_live_defer_hold_ms knob in this module" >&2; exit 2; }
	echo "h2probe: live hold begin" > /dev/kmsg
	lh0=$(klog 'hammer2: sync live defer held'); le0=$(klog 'hammer2: sync live defer hold ended')
	stat -c %i /mnt/h2c/set > /sys/module/hammer2/parameters/sync_live_defer_inum
	echo 20000 > /sys/module/hammer2/parameters/sync_live_defer_hold_ms
	head -c 3001 /dev/urandom > /mnt/h2c/lhchange; sync
	n=0
	until [ "$(klog 'hammer2: sync live defer held')" -gt "$lh0" ] || [ $n -ge 240 ]; do sleep 0.5; n=$((n + 1)); done
	echo "livehold-reached $(( $(klog 'hammer2: sync live defer held') - lh0 ))"
	rm -f /tmp/h2lh.done
	if [ "$(klog 'hammer2: sync live defer held')" -gt "$lh0" ]; then
		sleep 1
		lin=$(( $(klog 'hammer2: sync live defer hold ended') == le0 ))
		( touch /mnt/h2c/set/lhcreate; echo "$?" > /tmp/h2lh.done ) &
		echo "livehold-create-inside $lin"
		n=0; until [ -s /tmp/h2lh.done ] || [ $n -ge 120 ]; do sleep 0.5; n=$((n + 1)); done
		# status, whether the hold had ended when the create returned,
		# and the half-seconds waited for it after the hold began
		echo "livehold-create $(cat /tmp/h2lh.done 2>/dev/null || echo none) $(( $(klog 'hammer2: sync live defer hold ended') > le0 )) $n"
		n=0
		until [ "$(kl | awk '/h2probe: live hold begin/ { b = 1; next } b && /hammer2: sync live defer hold ended/ { h = 1 } h && /syncsnap: idle clindex/ && $(NF - 2) == $NF { e = 1 } END { print e + 0 }')" = 1 ] || [ $n -ge 240 ]; do
			sleep 0.5; n=$((n + 1))
		done
		echo "livehold-after $(kl | awk '
			/h2probe: live hold begin/ { b = 1; next }
			!b { next }
			/hammer2: sync live defer hold ended/ { h = 1 }
			/deferral left for the next pass/ { l++ }
			h && /syncsnap: idle clindex/ && $(NF - 2) == $NF { e = 1 }
			END { print l + 0, e + 0 }')"
	fi
	echo 0 > /sys/module/hammer2/parameters/sync_live_defer_hold_ms
	echo 0 > /sys/module/hammer2/parameters/sync_live_defer_inum
	rm -f /mnt/h2c/set/lhcreate /mnt/h2c/lhchange
	sync
fi

# 4. Interrupt a synchronization pass and resume it. A stop is read at the
# top of the thread body and between the deferred directories (hammer2_admin.c
# hammer2_thr_break, called once from hammer2_synchro.c), so a stop arriving
# during a pass waits for the current scan to finish: what the interruption
# costs is the rest of the pass it landed in, and the window is the pass's own
# length.
#
# The window is sized by how much the thread has to copy, not by how many
# entries a directory holds. bigdir's 20000 files are written while the slave
# is mounted, and the frontend writes them to the slave element itself
# (hammer2_xop_start_except() queues every element), so the thread has almost
# nothing to do for them: measured, passes after that write run 0.2 to 0.8 ms,
# and a 10 ms poll cannot land inside one.
#
# MEASURED 2026-10-13, and it changes which mount this phase stops. The thread
# belongs to the pmp hammer2_pfsalloc() matched by CLUSTER ID, which is the one
# created at the MASTER's mount (/mnt/h2c, /dev/vdb@CL); the slave's CL element
# joins THAT pmp, and unmounting the slave's ROOT (/mnt/h2s) tears down a
# different pmp and stops nothing (probed: h2nod-CL stays 1). Unmounting
# /mnt/h2c stops it (probed: 1 to 0), so that is the stop below.
#
# A pass does NOT bracket itself: "sync_slaves pfs CL" prints once per pass and
# "sync_slaves error" prints inside the inner loop, once per scan attempt, so a
# pass with deferrals emits one open and many closes (probed mid-copy: P=5
# C=11). The wait below reads the OPEN count alone.
#
# The stop is read at the thread's loop top and between deferred directories,
# never inside a scan (the comment above says so and the probe confirms it), so
# a pass in flight completes after the stop and didbreak does not fire for a
# mid-pass stop. What this phase measures is the stop reaching the pmp and the
# thread going, then the remount resuming it.
#
# The slave is never read through a mount of its cluster PFS, because
# mounting a SLAVE label fails with root-inode EIO (the pre-existing refusal
# the allocation-fault entry records), and reading through the ROOT mount
# sees the ROOT PFS, not the cluster. The copy is read from what is readable:
# the thread's own update lines, one per inode it copies (phase 2 measured
# 58 for 55 files and their directories), and both volumes' media at the end.
u0=$(klog 'syncthr: update inode')
echo "interrupt-base $u0"
# The write leaves no line of its own in the kernel log, so it is marked
# there, and a destroying pass can be placed inside or outside it.
mkdir /mnt/h2c/bigdir
# MEASURED 2026-10-15: the destroying pass is HERE, in the bigdir write, and
# never in the phase-4 window the unmount below is aimed at. The destroy line
# was located against the two probes in all thirty-one kept runs: every one of
# the 300-plus destroys lies between `bigdir write start` and `bigdir write
# end`, and NONE lies between `bigdir2 write start` and the end of the run, so
# an arm asked to catch the sweep can only do it here. The stop below this
# point is a different question (does an interrupted pass resume), and the two
# were conflated until now.
#
# The sweep runs when the element's scan ends early while the local scan still
# has chains (`chain && merror == ENOENT`), which is what the 20000-file write
# provokes: the element is written by the frontend, and the thread's own scan
# of it ends before its local chains are exhausted. That is why the destroy
# count tracks the write and not the interruption.
echo "h2probe: bigdir write start" > /dev/kmsg
i=0; while [ $i -lt $NBIG ]; do head -c 4096 /dev/urandom > /mnt/h2c/bigdir/p$i; i=$((i + 1)); done
sync
echo "h2probe: bigdir write end" > /dev/kmsg
sh /tmp/kmsg-stream.sh --end $K	# the range ends at the probe line, which must be read first
# Destroys the thread made while the write ran, and in all. Both read 0
# unless H2_DEBUG carries 0x0001, which is what prints a destroy.
echo "write-destroys $(kl | sed -n '/h2probe: bigdir write start/,/h2probe: bigdir write end/p' | grep -c 'destroy rec')"
# 4b. A backlog the thread must copy: the one pass of the run long enough to
# mutate the master inside (3b), to interrupt (4c) and, under H2_CRASH=1, to
# crash (6). MEASURED 2026-10-18: with the cluster mounted the slave's device
# keeps a mount count from the cluster (hammer2_vfsops.c, the mount's and
# hammer2_pfsalloc()'s increments), so `umount /mnt/h2s` alone leaves the
# slave element in the cluster, the frontend writes the backlog to it, and the
# thread's pass after the remount is a root scan of 40042 inodes that acts on
# nothing (iters 40042, acted 0, 4.8 s; 70 inserts over the whole run, 64 in
# the step-2 run): the interruption of every run up to then landed inside
# such a scan. Phase 2c's topology is what makes the element leave: both
# mounts down, the master written alone, the slave's device returned to an
# UNMOUNTED cluster pmp, whose thread then copies at its own rate; `umount
# /mnt/h2s` in that state is a device teardown, which freezes the thread
# between deferrals: a real stop.
#
# The backlog starts from a slave a pass verified. A pass that kept a key ends
# newer and leaves its target, and the thread restarted below then finds the
# target and compares every inode once; the depth below counts update lines,
# and that pass's re-stamps read as the backlog's copy. MEASURED 2026-12-07:
# the write's last pass ended newer keeping 152 keys, 151 of them older than
# its snapshot, and the backlog's pass ran rescan-all: its 11012 counted
# updates named inodes 0x400 to 0x330a, all made by the first write (whose
# keys reach 0x5263), so the stop came short of the marked set unseen.
# One read a poll: read twice, a pass once ended newer in between (KASAN,
# 1.0.145).  And a poll after the write's sync must have found the two roots
# equal: a pass that verified ahead of the writer's last files is followed by
# one the unmount cuts, which leaves its target all the same (2 of 586 kept runs).
# Under sync_prune a verification is pruned and keeps its target (N8d), so
# the restarted thread finds it and compares every inode just the same:
# pruning is off for the wait, the verification it waits for is of a pass
# begun after that, which is whole and deletes the target, and pruning is
# back on once both mounts are down and no thread runs. The interrupted
# pass follows a thread restart, which adopts no generation, so it would
# not have pruned either way. MEASURED 2026-12-17: an audit arm's backlog
# began after a pruned verification and the marked set was void
# (trial4-audit-clean-984a17e8.out).
pb0=0
if [ "$H2PRUNE" = 1 ]; then
	echo "h2probe: sync_prune off" > /dev/kmsg
	echo 0 > /sys/module/hammer2/parameters/sync_prune || echo "sync-prune write failed"
	pb0=$(kl | grep -c 'syncsnap: begin clindex')
fi
i=0; until pt=$(kl | grep -E 'syncsnap: (begin|verified|newer|unverified|interrupted|detached|idle) clindex|h2probe: bigdir write end'); pv=$(printf '%s\n' "$pt" | grep -v 'syncsnap: idle clindex' | grep -v 'h2probe: bigdir write end' | tail -1); case $pv in *'syncsnap: verified'*) [ "$(printf '%s\n' "$pt" | grep -c 'syncsnap: begin')" -gt "$pb0" ] && printf '%s\n' "$pt" | awk '/h2probe: bigdir write end/ { m = 1 } { e = m && /syncsnap: idle clindex/ && $(NF - 2) == $NF } END { exit !e }';; *) false;; esac || [ $i -ge 120 ]; do sleep 1; i=$((i + 1)); done
echo "prebacklog-verified $(printf '%s\n' "$pv" | grep -c 'syncsnap: verified') after $i s"
u1=$(klog 'syncthr: update inode')
timeout 60 umount /mnt/h2c; timeout 60 umount /mnt/h2s
echo "backlog-threads-down $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
if [ "$H2PRUNE" = 1 ]; then echo 1 > /sys/module/hammer2/parameters/sync_prune || echo "sync-prune write failed"; echo "h2probe: sync_prune on" > /dev/kmsg; fi
mount -t hammer2 /dev/vdb@CL /mnt/h2c || { echo "backlog master-alone mount failed"; exit 1; }
echo "h2probe: bigdir2 write start" > /dev/kmsg
mkdir /mnt/h2c/bigdir2
# The marked set the mutation below works on is created between the two
# halves of the backlog: inode numbers are given in creation order and the
# root scan walks them in that order, so the pass reaches the marked set
# after the first half, long after the mutation, and the stop below lands
# in the second half, after the pass has read the marked set.
i=0; while [ $i -lt $(( NBIG2 / 2 )) ]; do head -c 4096 /dev/urandom > /mnt/h2c/bigdir2/q$i; i=$((i + 1)); done
mkdir /mnt/h2c/mark
i=0; while [ $i -lt 20 ]; do head -c $(( 700 + i * 37 )) /dev/urandom > /mnt/h2c/mark/m$i; i=$((i + 1)); done
i=$(( NBIG2 / 2 )); while [ $i -lt $NBIG2 ]; do head -c 4096 /dev/urandom > /mnt/h2c/bigdir2/q$i; i=$((i + 1)); done
sync
echo "h2probe: bigdir2 write end" > /dev/kmsg
timeout 60 umount /mnt/h2c
verdicts() { echo $(( $(klog 'syncsnap: verified') + $(klog 'syncsnap: newer clindex') + $(klog 'syncsnap: unverified') )); }
copied() { kl | grep -c 'syncthr: update inode'; }
p0=$(passes CL); v0=$(verdicts); ins0=$(fieldc 'n>0'); k0=$(fieldc kept); ri0=$(klog 'syncsnap: reinsert'); nd0=$(klog 'syncsnap: newer inode'); r10=$(klog 'syncsnap: verify clindex 1 round 1 '); ir0=$(klog 'syncsnap: interrupted clindex'); db0=$(klog 'didbreak\|iters [0-9]* exit 6 ')
# Set before the slave's device returns, so the knob is read by the copy;
# under H2_COLLAPSE_LATE=1 it is written in the stop's wait instead.
if [ "$H2_COLLAPSE" != 0 ]; then
	[ -e /sys/module/hammer2/parameters/sync_collapse_parent ] || {
		echo "cluster: COULD-NOT-RUN: no sync_collapse_parent knob; the module needs H2_LOCKDEBUG=1" >&2; exit 2; }
	[ "$H2_COLLAPSE_LATE" = 1 ] || echo "$H2_COLLAPSE" > /sys/module/hammer2/parameters/sync_collapse_parent
fi
if [ "$H2_INTERFLUSH" != 0 ]; then
	[ -e /sys/module/hammer2/parameters/sync_interflush ] || {
		echo "cluster: COULD-NOT-RUN: no sync_interflush knob; the module needs H2_LOCKDEBUG=1" >&2; exit 2; }
	if0=$(klog 'sync_interflush: clindex')
	echo "$H2_INTERFLUSH" > /sys/module/hammer2/parameters/sync_interflush
fi
mount -t hammer2 /dev/vdc@ROOT /mnt/h2s || exit 1
echo "backlog-threads-up $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
# The copy has begun once its update lines pass the baseline by more than a
# root stamp or two: each inode the thread inserts and recurses into is
# stamped and printed, so here the count is the copy's own, unlike the
# frontend-written directory above.
n=0
while [ $n -lt 1200 ]; do
	[ "$(copied)" -gt "$(( u1 + 5 ))" ] && break
	sleep 0.1; n=$((n + 1))
done
echo "interrupt-begun $([ "$(copied)" -gt "$(( u1 + 5 ))" ]; echo $?)"
echo "interrupt-bracket-open $([ $(( $(klog 'sync_slaves pfs CL') - p0 )) -ge 1 ]; echo $?)"
# The source snapshot is a PFS on the master's device while the pass runs
# and the target one a PFS on the slave's, each listed through its device's
# ROOT mount: the mechanism read as a PFS, not inferred. H2_SYNC_SNAPSHOT=0
# must read 0 and 0 here.
echo "pass-src-listed $(hammer2 -s /mnt/h2m pfs-list 2>/dev/null | grep -c 'h2sync-src')"
echo "pass-tgt-listed $(hammer2 -s /mnt/h2s pfs-list 2>/dev/null | grep -c 'h2sync-tgt')"
# H2SRCDEL=1 (H2_SYNC_SRCDEL): the delete of the source snapshot by name,
# inside the pass. In the pass means no verdict has printed since the
# slave's device came up, read after the delete returns.
if [ "${H2SRCDEL:-0}" = 1 ]; then
	hammer2 -s /mnt/h2m pfs-delete CL.h2sync-src > /tmp/h2srcdel.out 2>&1; echo "srcdel-rc $?"
	echo "srcdel-in-pass $([ "$(verdicts)" = "$v0" ]; echo $?)"
	echo "srcdel-listed $(hammer2 -s /mnt/h2m pfs-list 2>/dev/null | grep -c 'h2sync-src')"
	echo "srcdel-said $(head -1 /tmp/h2srcdel.out)"
fi
# 6. Crash recovery, under H2_CRASH=1 from the host. The copy is left running
# and the host cuts the guest's power once the copy has gone H2_CRASH_DEPTH
# updates past its start, which no command on the guest can do; the session
# ends with the guest. What the cut left on both media is read by the host
# while the guest is down and by the guest's second half after the restart.
# Nothing is synced first: the pass's copies are in memory until its end,
# and that is the state a cut must leave.
if [ "${H2_CRASH:-0}" = 1 ]; then
	n=0
	while [ $n -lt 6000 ]; do
		[ $(( $(copied) - u1 )) -ge "${H2_CRASH_DEPTH:-2000}" ] && break
		[ "$(verdicts)" != "$v0" ] && break
		sleep 0.05; n=$((n + 1))
	done
	echo "crash-copied $(( $(copied) - u1 ))"
	echo "crash-in-pass $([ "$(verdicts)" = "$v0" ]; echo $?)"
	echo "crash-last-target $(kl | awk '/syncsnap: target/ { v = $NF } END { print v }')"
	# The cut pass's own target line: a pass whose target an earlier pass
	# left valid prints none, so the last line above can be another pass's.
	# Its pass lines before the cut go into the report, since the guest's
	# log dies with it.
	echo "crash-cut-target $(kl | awk '/syncsnap: begin/ { v = "none" } /syncsnap: target/ { v = $NF } END { print v }')"
	kl | grep -E 'syncsnap: (begin|stale|target|pass|verify|verified|unverified|newer|end)' | tail -n 12 | sed 's/^/crash-klog /'
	# This half ends at the cut: its end marker follows its last read, which
	# waits for the reader, so a verdict not yet written cannot read as a
	# cut inside the pass and a read that waited out its 30 s is refused.
	sh /tmp/kmsg-stream.sh --end $K
	echo "crash-armed"
	sleep 600
	exit 0
fi
# 3b. Source mutation during convergence, and a media flush during it. The
# cluster is mounted while the pass runs, which brings the frontend to both
# elements: ten of the marked files are deleted and ten new ones written,
# then the media flushed twice. The snapshot the pass reads predates all of
# it. The ten new files are on the slave (the frontend put them there) and
# not in the snapshot, so the pass keeps them as newer and ends `newer`; the
# ten deleted are in the snapshot and not on the slave, and what the pass
# does with those is the `reinserts` and `newer-inodes` readings below. The
# negative control is H2_SYNC_SNAPSHOT=0: the live pass sees the mutation
# and keeps nothing.
timeout 30 mount -t hammer2 /dev/vdb@CL /mnt/h2c; mrc=$?
echo "mutate-mount-rc $mrc"
sh /tmp/kmsg-stream.sh --end $K	# a verdict not yet read would read as in the pass
echo "mutate-in-pass $([ "$(verdicts)" = "$v0" ]; echo $?)"
rm -f /mnt/h2c/mark/m0 /mnt/h2c/mark/m1 /mnt/h2c/mark/m2 /mnt/h2c/mark/m3 /mnt/h2c/mark/m4 /mnt/h2c/mark/m5 /mnt/h2c/mark/m6 /mnt/h2c/mark/m7 /mnt/h2c/mark/m8 /mnt/h2c/mark/m9
i=0; while [ $i -lt 10 ]; do head -c $(( 900 + i * 41 )) /dev/urandom > /mnt/h2c/mark/new$i; i=$((i + 1)); done
sync; sleep 1; sync
echo "mutate-updates $(( $(copied) - u1 ))"
# 4c. The stop: once the copy has gone H2_STOP_DEPTH updates from its start,
# half the backlog and a thousand more by default, so the marked set has been
# read, or the pass has ended, the cluster is unmounted (the thread survives
# that, measured) and then the slave's device, whose count reaches zero now
# and tears it down. The stop landed inside the pass if no verdict has
# printed since the device came up. MEASURED 2026-10-18: a depth forwarded
# as 0 stopped the pass 0 updates after the mutation, before it reached the
# marked set, and the mutation's readings were of the next snapshot.
STOP_DEPTH=${H2_STOP_DEPTH:-0}
[ "$STOP_DEPTH" = 0 ] && STOP_DEPTH=$(( NBIG2 / 2 + 1000 ))
# The bound is wall time: counting 50 ms polls made the 240000 default
# 12000 s, which only a run whose pass never copies reaches.
t0=$(date +%s)
armed_at=
while [ $(( ($(date +%s) - t0) * 1000 )) -lt "${H2_STOP_DEPTH_MS:-240000}" ]; do
	if [ "$H2_COLLAPSE_LATE" = 1 ] && [ -z "$armed_at" ] && [ $(( $(copied) - u1 )) -ge "$STOP_DEPTH" ]; then
		echo "$H2_COLLAPSE" > /sys/module/hammer2/parameters/sync_collapse_parent
		armed_at=$(( $(copied) - u1 ))
	fi
	if [ "$H2_STOP_ROUND" = 2 ]; then
		[ "$(klog 'syncsnap: verify clindex 1 round 1 ')" -gt "$r10" ] && break
	else
		[ $(( $(copied) - u1 )) -ge "$STOP_DEPTH" ] && break
	fi
	[ "$(verdicts)" != "$v0" ] && break
	sleep 0.05
done
echo "interrupt-stop-copied $(( $(copied) - u1 )) wanted $STOP_DEPTH after $(( $(date +%s) - t0 )) s"
[ "$H2_COLLAPSE_LATE" = 1 ] && echo "collapse-late-armed-at ${armed_at:-never}"
[ "$H2_INTERFLUSH" != 0 ] && echo "interflush $(cat /sys/module/hammer2/parameters/sync_interflush) $(( $(klog 'sync_interflush: clindex') - if0 ))"
sh /tmp/kmsg-stream.sh --end $K	# a verdict not yet read would read as in the pass
echo "interrupt-in-pass $([ "$(verdicts)" = "$v0" ]; echo $?)"
echo "interrupt-threads-before $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
timeout 60 umount /mnt/h2c
t0=$(date +%s%N); timeout 180 umount /mnt/h2s; urc=$?; t1=$(date +%s%N)
echo "interrupt-umount-rc $urc"
echo "interrupt-umount-ms $(( (t1 - t0) / 1000000 ))"
sh /tmp/kmsg-stream.sh --end $K	# the counts below include the teardown's lines
echo "interrupt-copied $(( $(copied) - u1 ))"
echo "interrupt-threads $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
# didbreak is the stop read between deferrals, exit 6 the root's scan stopped
# between two of its pieces; a stop lands on whichever the thread meets first.
echo "interrupt-didbreak $(( $(klog 'didbreak\|iters [0-9]* exit 6 ') - db0 ))"
echo "interrupt-rounds $(kl | awk -v n="$ir0" '/syncsnap: interrupted clindex/ { if (++c > n) v = $(NF - 2) } END { print v + 0 }')"
# whether the interrupted pass compared every inode: a target a pruned
# verification kept on media is found by name at the mount, and that
# pass rescans all (N8d)
echo "interrupt-rescan-all $(kl | awk -v n="$ir0" '/syncsnap: begin clindex/ { r = 0 } /syncthr: rescan all clindex/ { r = 1 } /syncsnap: interrupted clindex/ { if (++c > n) v = r } END { print v + 0 }')"
echo "interrupt-src-cleaned $(klog 'syncsnap: unmount deleted CL.h2sync-src error 0')"
# The target the interrupted pass meant to keep is on the slave's media, read
# on the device the teardown closed.
echo "interrupt-tgt-on-media $(hammer2 -v show /dev/vdc 2>/dev/null | grep -c 'filename "CL.h2sync-tgt"')"
# What the interrupted pass wrote of the marked set, read on the slave's media:
# the pass reached it after the mutation, from a snapshot taken before it.
# The frontend's writes could not land on the slave, which held no such
# directory then, so the slave's marked set is the snapshot's state (the
# ten deleted files present, the ten new ones absent) under
# H2_SYNC_SNAPSHOT=1, and the live master's under 0, which read the master
# as it was when the pass reached the set. Both inode and dirent lines carry
# the filename, so a present file reads as 2.
echo "interrupt-mark-old $(hammer2 -v show /dev/vdc 2>/dev/null | grep -c 'filename "m[0-9]"$')"
echo "interrupt-mark-new $(hammer2 -v show /dev/vdc 2>/dev/null | grep -c 'filename "new[0-9]"$')"
echo "mutate-kept $(( $(fieldc kept) - ${k0:-0} ))"
# The filekeys line is NOT one cumulative record: `acted`, `failed`, `last`
# and `kept` are file-scope atomics accumulated over the run, but `sweep` and
# `iters` are locals of hammer2_sync_slaves() reset on entry, so each line
# carries ONE pass's values and `tail -1` reports the LAST pass's sweep.
# MEASURED 2026-10-15: the destroying pass printed `sweep 127` on its own
# line and the last line `sweep 0`, and reading the tail put a sweep count
# of 0 into five records as a finding. Both readings are printed.
maxsweep() {	# the filekeys line on stdin carrying the largest `sweep`, or empty
	sed -n 's/^\[[^]]*\] //p' | grep '^filekeys' | \
		awk 'BEGIN { m = -1 }
		     { for (i = 1; i <= NF; i++) if ($i == "sweep") s = $(i + 1) + 0
		       if (s > m) { m = s; line = $0 } }
		     END { if (line) print line }'
}
echo "interrupt-actions $(kl | grep 'filekeys' | tail -1 | sed 's/^\[[^]]*\] //')"
echo "interrupt-sweep-max $(kl | maxsweep)"
# 5. Resume: the slave's device returns, its thread starts, finds the target
# by name and copies the rest; the cluster is mounted on top for the run's
# end, which is the same mount-during-a-pass the mutation made.
mount -t hammer2 /dev/vdc@ROOT /mnt/h2s; drc=$?
echo "resume-device-rc $drc"
timeout 30 mount -t hammer2 /dev/vdb@CL /mnt/h2c; rrc=$?
echo "resume-remount-rc $rrc"
echo "resume-mounts $(mount 2>/dev/null | grep -c ' type hammer2')"
echo "resume-thread $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
settle_wait
echo "backlog-inserts $(( $(fieldc 'n>0') - ${ins0:-0} ))"
echo "collapse-done $(klog 'syncsnap: collapse of .* on demand')"
echo "collapse-guard $(klog 'syncsnap: scan parent .* deleted')"
# The failures of the round the first such scan ended in, which must not
# verify: the next verify line after it.
echo "collapse-round-failed $(kl | awk '/syncsnap: scan parent .* deleted/ { g = 1 } g && /syncsnap: verify clindex/ { sub(/.* failed /, ""); print $1 + 0; exit }')"
[ "$H2_COLLAPSE" != 0 ] && echo "collapse-knob-left $(cat /sys/module/hammer2/parameters/sync_collapse_parent)"
echo "mutate-reinserts $(( $(klog 'syncsnap: reinsert') - ${ri0:-0} ))"
echo "mutate-newer-inodes $(( $(klog 'syncsnap: newer inode') - ${nd0:-0} ))"
finish
GUEST

cat > "$W/guestb.sh" <<'GUESTB'
set -u
# The second half of a crash run: the guest has restarted and holds nothing,
# and the kernel log before the cut is gone with it; the readings before the
# cut are the first half's own lines.
K=/tmp/h2cluster.klog
pkill -x dmesg 2>/dev/null; sh /tmp/kmsg-stream.sh --stop; sleep 0.2
sh /tmp/kmsg-stream.sh --start > $K 2>&1 &
KPID=$!
sh /tmp/kmsg-stream.sh --started $K
trap 'kill $KPID 2>/dev/null' EXIT
w0=$H2WALKS; [ "$w0" = alt ] && w0=1
{ echo scan > /sys/kernel/debug/kmemleak && echo scan > /sys/kernel/debug/kmemleak && echo clear > /sys/kernel/debug/kmemleak; } 2>/dev/null; echo "kmemleak-cleared"	# an earlier run's leaks are its own
insmod /tmp/hammer2.ko debug=$H2DEBUG sync_snapshot=$H2SNAP sync_walks=$w0 || { echo "insmod failed"; exit 1; }
if [ "$H2PRUNE" = 1 ]; then echo 1 > /sys/module/hammer2/parameters/sync_prune || echo "sync-prune write failed"; fi
if [ "$H2PRUNE" = 1 ] && [ -n "$H2PRUNEK" ]; then echo "$H2PRUNEK" > /sys/module/hammer2/parameters/sync_prune_k || echo "sync-prune-k write failed"; fi
kl() { sh /tmp/kmsg-stream.sh --read $K; }	# every read waits for the reader first
klog() { kl | grep -c "$1"; }
passes() { echo $(( $(klog "sync_slaves pfs $1") + $(klog 'syncsnap: idle clindex') - $(klog 'syncsnap: idlestamp') )); }
. /tmp/h2cluster-tail.sh
mkdir -p /mnt/h2m /mnt/h2s /mnt/h2c
mount -t hammer2 /dev/vdb@ROOT /mnt/h2m || { echo "recover master mount failed"; exit 1; }
mount -t hammer2 /dev/vdc@ROOT /mnt/h2s || { echo "recover slave mount failed"; exit 1; }
echo "recover-threads $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
# The first pass deletes the source snapshot the cut left on the master and
# finds the target the interrupted pass left on the slave, by name.
n=0
while [ $n -lt 600 ]; do
	[ "$(klog 'syncsnap: pass clindex')" -ge 1 ] && break
	sleep 0.5; n=$((n + 1))
done
echo "recover-stale $(klog 'syncsnap: stale CL.h2sync-src deleted')"
echo "recover-tgt-kept $(klog 'syncsnap: target .* kept')"
echo "recover-tgt-listed $(hammer2 -s /mnt/h2s pfs-list 2>/dev/null | grep -c 'h2sync-tgt')"
timeout 30 mount -t hammer2 /dev/vdb@CL /mnt/h2c; rrc=$?
echo "resume-remount-rc $rrc"
echo "resume-thread $(ps -eo comm= > /tmp/h2ps && test -s /tmp/h2ps && { grep -c '^h2nod-CL' /tmp/h2ps; true; } || echo unread)"
settle_wait
finish
GUESTB

fingerprint() {	# image
	# The synchronization thread's snapshots are PFS roots named
	# <pfs>.h2sync-src and .h2sync-tgt beside CL under the super-root,
	# listed after CL's subtree, so the walk reads to the end rather than
	# stopping at CL's close, and counts them into snaps.<image>. One left
	# after a clean unmount was found by the volume count on 2026-10-18.
	"$HAMMER2" -v show "$1" 2>/dev/null | awk -v snapout="$W/snaps.$(basename "$1")" '
	/filename "[^"]*\.h2sync-(src|tgt)"$/ { snaps++ }
	END { print snaps + 0 > snapout }
	/filename "CL"$/ && !on && !past { on = 1; next }
	on && /^ *} \(inode\.[0-9]*, "CL"\)/ { on = 0; past = 1; next }
	!on { next }
	/^ *inode\.[0-9]/ { mode = "inode"; next }
	/^ *dirent\.[0-9]/ { mode = "dirent"; name = ""; next }
	/^ *data\.[0-9]/ { mode = "data"; key = $3; next }
	/^ *(indirect|empty)\.[0-9]/ { mode = ""; next }
	mode == "dirent" && $1 == "filename" { name = $2 }
	mode == "dirent" && $1 == "inum" { dinum = $2 }
	mode == "dirent" && $1 == "type" { print "dirent", name, dinum, $2 }
	mode == "inode" && $1 == "inum" { inum = $2 }
	mode == "inode" && $1 == "type" { itype = $2 }
	mode == "inode" && $1 == "size" { print "inode", inum, itype, $2 }
	mode == "data" && /xxh=/ { sub(/.*xxh=/, ""); print "data", inum, key, $1 }
	' | LC_ALL=C sort
}

# The guest half loads /tmp/hammer2.ko by name, so a module given under
# another name through H2_KO is copied to that name.
# The ioctl exerciser, for the tree arm's snapshot-flags reading, built
# here and statically as test-fixtures.sh builds it; an empty file stands
# in when it does not build, which the reading reports as absent.
cc -static -O2 -I"$(dirname "$0")/../src/sys/fs/hammer2" -o "$W/h2ioctl" \
    "$(dirname "$0")/../test/hammer2-ioctl-exercise.c" >/dev/null 2>&1 || : > "$W/h2ioctl"
scp -q "$KO" "$GUEST_SSH:/tmp/hammer2.ko" && scp -q "$W/guest.sh" "$W/tail.sh" "$W/h2ioctl" "$(dirname "$0")/kmsg-stream.sh" "$GUEST_SSH:/tmp/" || { echo "cluster: COULD-NOT-RUN: copy to $GUEST failed" >&2; exit 2; }
GUEST_ENV="H2SRCDEL=$SRCDEL H2LIVEHOLD=$LIVEHOLD H2SEEKVOTE=$SEEKVOTE NBIG=$NBIG NBIG2=$NBIG2 H2_FAULT=$FAULT H2_FAULT2=${H2_FAULT2:-0} H2DEBUG=$H2DEBUG H2SNAP=$H2SNAP H2WALKS=$WALKS SHAPE=$SHAPE H2_STOP_DEPTH=$STOP_DEPTH H2_STOP_DEPTH_MS=$STOP_DEPTH_MS H2_STOP_ROUND=$STOP_ROUND H2_CRASH=${H2_CRASH:-0} H2_CRASH_DEPTH=${H2_CRASH_DEPTH:-2000} H2_RESUME_SECS=${H2_RESUME_SECS:-900} H2_FORCE_RESCAN=$FORCE_RESCAN H2_FAIL_STAMP=$FAIL_STAMP H2_NARROW=$NARROW H2_NARROW_ALTER=$NARROW_ALTER H2_COLLAPSE=$COLLAPSE H2_COLLAPSE_LATE=$COLLAPSE_LATE H2_INTERFLUSH=$INTERFLUSH H2_VETO_HOOK=$VETO_HOOK HOOKBULK=$HOOKBULK H2_NOFRONT=$NOFRONT H2PRUNE=$PRUNE H2PRUNEK=$PRUNEK H2AUDIT=$AUDIT H2AUDITCHURN=$AUDITCHURN H2ALTERHELD=$ALTERHELD FCHANGE=$FCHANGE TREE=$TREE TREE_FAN=$TREE_FAN TREE_WRITERS=$TREE_WRITERS PASS_CHANGES=$PASS_CHANGES TREE_SECS=${H2_TREE_SECS:-3600}"
if [ "${H2_CRASH:-0}" = 1 ]; then
	# 6. The crash. The guest half runs to its armed line, the guest is
	# destroyed under it (a power cut, so the session ends with it), both
	# media are read by fsck here while the guest is down, the guest is
	# restarted and its second half run. The fake pass this guards: a cut
	# that landed after the pass had ended tests nothing, so the armed line
	# carries whether the pass was still open.
	# The session and this shell both write $W/out: the session's file
	# position is its own, so it is opened for append, or the message ssh
	# prints when the guest dies under it lands over the line appended here.
	: > "$W/out"
	$RUN "$GUEST_SSH" "$GUEST_ENV sh -c 'mv /tmp/guest.sh /tmp/h2cluster.sh; mv /tmp/tail.sh /tmp/h2cluster-tail.sh; . /tmp/h2cluster.sh'" >> "$W/out" 2>&1 &
	apid=$!
	n=0
	until grep -q '^crash-armed' "$W/out" 2>/dev/null || [ $n -ge 2400 ]; do sleep 1; n=$((n + 1)); done
	if grep -q '^crash-armed' "$W/out" 2>/dev/null; then
		$VIRSH destroy "$GUEST" >/dev/null 2>&1; echo "crash-destroyed $?" >> "$W/out"
	else
		echo "crash-destroyed 9" >> "$W/out"
	fi
	wait $apid; arc=$?
	echo "crash-session-rc $arc" >> "$W/out"
	for img in "$MASTER" "$SLAVE"; do
		b=$(basename "$img"); "$FSCK" "$img" > "$W/crashfsck.$b" 2>&1; echo "crash-fsck-$b $?" >> "$W/out"
	done
	# What the cut left on the slave's media, read here before any pass of
	# the restarted thread can take a target of its own: the recovery's
	# "kept" line is a claim about this count, not about a listing taken
	# after that pass.
	echo "crash-tgt-on-media $("$HAMMER2" -v show "$SLAVE" 2>/dev/null | grep -c 'filename "CL.h2sync-tgt"')" >> "$W/out"
	# And what it left on the master's, with the master's own PFS root as
	# the control a count of zero needs, since a show that fails reads as
	# none. The thread's sync after a taken target writes each device's
	# header and waits for it, so both names are on the media before such
	# a pass when it succeeds (the header write is skipped on a flush
	# error, a writeback error or a device in error, can itself fail,
	# and the sync's return is not read); a kept target leaves the
	# source's name to the next sync of a PFS mounted from the master's
	# device, its syncer's every thirty seconds or a caller's, so a cut
	# inside such a pass can leave the target by name and no source, the
	# first pass then having nothing stale to delete, which is how
	# cluster-run-20261025-193845 read with no target line printed. The
	# cut pass's own target line says which since: a pass that runs on a
	# target an earlier pass left valid prints none and takes no sync.
	if m=$("$HAMMER2" -v show "$MASTER" 2>/dev/null); then
		echo "crash-master-pfs $(printf '%s\n' "$m" | grep -c 'filename "CL"')" >> "$W/out"
		echo "crash-src-on-media $(printf '%s\n' "$m" | grep -c 'filename "CL.h2sync-src"')" >> "$W/out"
	else
		echo "crash-master-pfs none" >> "$W/out"
	fi
	# How much of the pass the cut left on the slave's media. The thread
	# flushes once per pass, after its scan, and the volume header follows
	# with a mounted PFS's sync, so the slave's media holds all of a pass or
	# none of it; a count between the two would be a copy written piecemeal.
	echo "crash-backlog-on-media $(fingerprint "$SLAVE" | grep -c '^dirent "q[0-9]*" ')" >> "$W/out"
	$VIRSH start "$GUEST" >/dev/null 2>&1 || { echo "cluster: COULD-NOT-RUN: $GUEST did not restart after the cut" >&2; detach_disks; exit 2; }
	n=0
	until ssh -o ConnectTimeout=3 -o BatchMode=yes "$GUEST_SSH" true 2>/dev/null; do
		sleep 5; n=$((n + 1))
		[ $n -gt 60 ] && { echo "cluster: COULD-NOT-RUN: $GUEST did not answer ssh in 5 minutes after the cut" >&2; detach_disks; exit 2; }
	done
	echo "crash-restart-seconds $((n * 5))" >> "$W/out"
	scp -q "$KO" "$GUEST_SSH:/tmp/hammer2.ko" && scp -q "$W/guestb.sh" "$W/tail.sh" "$(dirname "$0")/kmsg-stream.sh" "$GUEST_SSH:/tmp/" || { echo "cluster: COULD-NOT-RUN: copy to $GUEST failed after the cut" >&2; detach_disks; exit 2; }
	$RUN "$GUEST_SSH" "$GUEST_ENV sh -c 'mv /tmp/guestb.sh /tmp/h2cluster-b.sh; mv /tmp/tail.sh /tmp/h2cluster-tail.sh; . /tmp/h2cluster-b.sh'" >> "$W/out" 2>&1
	rc=$?
else
	$RUN "$GUEST_SSH" "$GUEST_ENV sh -c 'mv /tmp/guest.sh /tmp/h2cluster.sh; mv /tmp/tail.sh /tmp/h2cluster-tail.sh; . /tmp/h2cluster.sh'" > "$W/out" 2>&1
	rc=$?
fi
# What the guest half actually returned, before anything is inferred from
# the readings below.  Measured 2026-10-13: a run whose ssh session dropped
# mid-flight left $W/out with the phases it had reached and none of the
# ones after, and the fifteen checks reading those empty values each
# reported a FAIL against the subject.  An ssh drop is not the subject
# failing and must not be read as one.
gout=$(wc -l < "$W/out" 2>/dev/null | tr -d ' ')
# Exit 2 is the guest half refusing its own setup and it names why on
# stderr, so it is surfaced and reported as COULD-NOT-RUN.  A non-zero that
# is neither 2 nor 124 is the guest half or its session ending without
# finishing, which is also COULD-NOT-RUN and not a failure of the subject.
# The disks are released only after the guest has stopped touching them: a
# detach under a live run reaches the guest as an ACPI eject whose flush
# finds an empty base and hpanics the device into error (measured
# 2026-10-13, trace acpiphp_disable_and_eject_slot -> virtblk_remove ->
# del_gendisk -> blk_report_disk_dead -> sync_filesystem -> hammer2_sync_fs
# -> hammer2_base_delete).  sync-empty-base.sh has guarded exit 2 since
# 2026-10-12; this script guarded only the hang.
if [ "$rc" = 2 ] || command grep -q "COULD-NOT-RUN" "$W/out" 2>/dev/null; then
	command grep -m1 "COULD-NOT-RUN" "$W/out" 2>/dev/null >&2 ||
		echo "cluster: COULD-NOT-RUN: the guest half exited 2 without a reason" >&2
	detach_disks
	exit 2
fi
if [ "$rc" != 0 ] && [ "$rc" != 124 ]; then
	scp -q "$GUEST_SSH:/tmp/h2cluster.klog" "$FIXDIR/cluster-drop-$(date +%Y%m%d-%H%M%S).klog" 2>/dev/null
	# The guest's output is kept beside the klog: it is what says how far the
	# run reached, and on 2026-10-13 it was discarded, leaving only a line
	# count and no way to see where the guest half stopped.
	cp "$W/out" "$FIXDIR/cluster-drop-$(date +%Y%m%d-%H%M%S).out" 2>/dev/null
	printf '%s\n' "--- guest output ($gout line(s)) ---" >&2
	sed 's/^/  guest: /' "$W/out" >&2 2>/dev/null
	detach_disks
	echo "cluster: COULD-NOT-RUN: the guest session ended rc=$rc after $gout line(s) of output, so the run did not finish; its kernel log is kept beside the images as cluster-drop-*.klog" >&2
	exit 2
fi
# A hung guest keeps running after timeout kills the client, holding the
# module, the mounts and the disks, and $W dies with the trap, so the run's
# trace is copied off the guest before anything else: a hang is the failure
# shape a concurrency defect takes, and discarding it wastes the run that
# would say most. The disks are released the same way the clean path does,
# or the next run finds its targets taken.
if [ "$rc" = 124 ]; then
	scp -q "$GUEST_SSH:/tmp/h2cluster.klog" "$FIXDIR/cluster-hang-$(date +%Y%m%d-%H%M%S).klog" 2>/dev/null
	detach_disks
	echo "  FAIL  the guest run hung past ${H2_RUN_TIMEOUT:-$RUNSECS}s; its kernel log is kept beside the images as cluster-hang-*.klog"
	exit 1
fi
# The guest's kernel log carries the pass's own records -- the filekeys
# counters, the destroy keys under H2_DEBUG&0x4000, the update lines -- and it
# lives only on the guest, which detach_disks below tears down. A run that
# finished but left the slave short is the one whose destroy keys answer whether
# the destroy made the shortfall, so the log is copied off before the disks are
# released, not only on the hang path. MEASURED 2026-10-14: a run that lost 40
# inodes (n<0 40, slave short by 40) kept no klog because it exited normally,
# which discarded exactly the evidence the run produced.
scp -q "$GUEST_SSH:/tmp/h2cluster.klog" "$FIXDIR/cluster-run-$STAMP.klog" 2>/dev/null \
	&& echo "  kept  the guest kernel log beside the images as cluster-run-*.klog"
[ "$TREE" != 0 ] && scp -q "$GUEST_SSH:/tmp/h2cluster.mem" "$FIXDIR/cluster-run-$STAMP.mem" 2>/dev/null \
	&& echo "  kept  the guest's memory samples beside the images as cluster-run-*.mem"
detach_disks
# Every count the checks below read comes from the stream of the guest's
# kernel log. The klog is a prefix of the record sequence, so a count holds
# every record before the newest line the reader had written when it read.
# Every read goes through kmsg-stream.sh --read, which writes a marker and
# waits for the reader to write it, so a count holds every record written
# before it was read. A read whose marker did not arrive in 30 s leaves a
# lag file the next --end refuses, and each guest half's last --end
# follows its last read. A stream that is not whole is a run this script cannot read, refused
# before any check can fail on what survived; so is a guest that finished
# without saying.
sw=$(sed -n 's/^stream //p' "$W/out" | command grep -vx whole | head -1)
[ -z "$sw" ] && command grep -q '^stream ' "$W/out" || {
	echo "cluster: COULD-NOT-READ: the guest's kernel log stream lost records: ${sw:-no stream line}" >&2
	exit 2; }
echo "  ok    the guest's kernel log stream is whole: $(command grep -c '^stream ' "$W/out") stream line(s), each whole"

val() { sed -n "s/^$1 //p" "$W/out" | head -1; }
nval() { grep -c -E "^$1( |$)" "$W/out"; }	# how many lines carry the name, with or without a value
fail=0; checks=0; cnr=
check() {	# check <name> <condition-result 0/1> <reading>
	checks=$((checks + 1))
	if [ "$2" = 0 ]; then echo "  ok    $1: $3"; else echo "  FAIL  $1: $3"; fail=$((fail + 1)); fi
}
# The two report lines a zero or a missing value steers, functions so
# --selftest can drive each branch with literal values.
# A pass with no sample between its begin and end lines leaves "0 0",
# which is no reading; say so in the line a reader quotes.
memline() {	# memline <change>
	if [ "$(val change-$1-mem-samples)" -gt 0 ] 2>/dev/null; then
		echo "  raw   change $1 memory kB: baseline (MemAvailable Slab)=$(val change-$1-mem-baseline-kb) samples=$(val change-$1-mem-samples) inside the pass of $(val change-$1-mem-window-samples) taken, MemAvailable-min Slab-max=$(val change-$1-mem-avail-min-slab-max-kb)"
	else
		echo "  raw   change $1 memory kB: void, samples=$(val change-$1-mem-samples) inside the pass of $(val change-$1-mem-window-samples) taken"
	fi
}
# No kept-absent line is a read, not a pass: the arm did not run.
keptabsent() {
	a=$(val kept-absent)
	if [ "${a:-0}" -gt 0 ] 2>/dev/null; then
		b=$(val kept-absent-skips); [ "${b:-1}" = 0 ]; check "no kept-absent line or sweep destroy shows a source key passed over" $? "${b:-none} in $a kept-absent line(s)"
	else
		echo "  read  the kept-absent arm did not run: ${a:-none} line(s)"
	fi
}
# The marked-set checks read what the interrupted pass wrote of the set,
# which needs the pass to have reached it. The default stop depth is chosen
# so it has, but the stop loop also leaves on a verdict change or its time
# bound, and H2_STOP_ROUND=2 stops on round 1's verify line instead:
# seq29's four runs stopped 1001 updates past the mutation of 11000 wanted,
# before the set, where mark-old 0 reads no copy rather than a lost one
# (2026-11-11). Short of the depth, in any shape, the reading is void, and
# this prints why; a stop at or past the depth prints nothing.
markvoid() {
	mc=$(val interrupt-stop-copied | awk '{print $1}'); mw=$(val interrupt-stop-copied | awk '{print $3}')
	if ! [ "${mc:-0}" -ge "${mw:-1}" ] 2>/dev/null; then
		echo "the stop came ${mc:-no} update(s) past the mutation of ${mw:-no} wanted, before the pass reached the marked set"
	elif [ "$(val prebacklog-verified | awk '{print $1}')" != 1 ]; then
		echo "the backlog began after a pass that did not verify ($(val prebacklog-verified)), so its pass compared every inode and the depth counts its re-stamps"
	elif [ "$(val interrupt-rescan-all)" = 1 ]; then
		echo "the interrupted pass rescanned every inode, the mount having found a target a pruned verification kept, so the depth counts its re-stamps"
	fi
}
if [ "$TREE" != 0 ]; then
# The tree arm's reading is each changed pass's time against the cadence,
# printed rather than checked: a pass past 5120 ms is the finding the arm
# exists for, not a harness failure. What is checked is that the reading
# is of the shape it claims: the whole tree written, the thread idle on it
# before the change, the slave element gone while the master was written,
# and a pass that verified.
echo "  raw   tree files=$(val tree-files) write-s=$(val tree-write-seconds) settle-s=$(val tree-settle-seconds) idles=$(val tree-settle-idles) snapshot-passes=$(val tree-snap-passes)"
a=$(val cluster-thread); [ "${a:-0}" = 1 ]; check "the SLAVE in a cluster starts one thread" $? "${a:-0}"
set -- $(val snapflags)
if [ "${1:-absent}" = absent ]; then
	cnr="${cnr:+$cnr; }the ioctl exerciser did not build or copy, so the snapshot flags were not read"
else
	[ "$1" = 0 ] && [ "${2:-x}" = 755 ] && [ "${3:-x}" = 0 ]
	check "the snapshot ioctl takes only NOSYNC from its caller's flags" $? "ioctl ${1:-none}, snapshot root mode ${2:-none} (700 is the source's, copied under the thread's flag), ${3:-none} left after its delete"
fi
a=$(val tree-files); [ "${a:-0}" = "$TREE" ]; check "the tree holds its $TREE files" $? "${a:-none} in $(val tree-write-seconds) s by $TREE_WRITERS writer(s)"
a=$(val tree-settle-idles); [ "${a:-0}" -ge 2 ] 2>/dev/null; check "the thread is idle on the tree before the change" $? "${a:-none} idle pass(es) after $(val tree-settle-seconds) s"
if [ "$SHAPE" = frozen ]; then
	set -- $(val frozen-gen)
	case "${2:-none} ${3:-none}" in eligible_*" verified") ;; *)
		cnr="${cnr:+$cnr; }no generation stood before the freeze: ${2:-none} ${3:-none} after ${1:-none} rewrite(s)" ;;
	esac
	echo "  raw   frozen: a generation after ${1:-none} rewrite(s), ${2:-none}, ${3:-none}"
fi
c=1
while [ $c -le "$PASS_CHANGES" ]; do
	memline $c
	if [ "$SHAPE" = frozen ]; then
		# Every sync thread frozen before the write and still frozen
		# after the cluster's unmount, no pass begun in between, the
		# knob as asked; then the timed pass's own prune line.
		set -- $(val change-$c-frozen)
		[ "${1:-x}" = 0 ] && [ "${4:-0}" -ge 1 ] 2>/dev/null && [ "${2:-x}" = "$4" ] && [ "${3:-x}" = "$4" ] && [ "${5:-x}" = 0 ] && [ "${6:-x}" = "$NOFRONT" ]
		check "change $c: every thread is frozen across the change and the unmount, no pass begun" $? "frozen ${1:-none} before, ${2:-none} after the freeze, ${3:-none} before the unfreeze, of ${4:-none} thread(s); ${5:-none} pass(es) begun; nofront ${6:-none}"
		p=$(val change-$c-prune); a=$(val change-$c-acted)
		echo "  raw   change $c: prune ${p:-none}, round 1 acted ${a:-none}, stale slot flushed $(val change-$c-stale-slot)"
		if [ "$NOFRONT" = 1 ]; then
			case "$p" in eligible_*) [ "${a:-0}" -ge 1 ] 2>/dev/null ;; *) false ;; esac
			check "change $c: the timed pass is eligible and carries the change" $? "prune ${p:-none}, round 1 acted ${a:-none}"
		else
			[ "${a:-x}" = 0 ]; check "control: with the frontend writing the slave, the timed pass copies nothing" $? "prune ${p:-none}, round 1 acted ${a:-none}"
		fi
		# Lever 2's skip in the timed pass. Under sync_prune the eligible
		# pass sets its threshold; a change of one file or a few leaves
		# most of the snapshot below it, so the source feeds records and
		# the slave skips them, and a one-file change's largest root scan
		# stays under a tenth of the tree, where an unpruned one walks it
		# whole. spread and bulk touch most of the root index and are read.
		np=$(val change-$c-pruning); set -- $(val change-$c-ranges)
		rf=${1:-}; rs=${2:-}; ls=$(val change-$c-pass | awk '{ print $7 }')
		echo "  raw   change $c: ${np:-none} pruning line(s), ${rf:-none} range record(s) fed, ${rs:-none} skipped, largest scan ${ls:-none} iterations"
		# Under cycle the arm is the change's own, as the guest set it.
		pa=$PRUNE
		if [ "$PRUNE" = cycle ]; then
			pa=$(val change-$c-prune-set); w=$(val change-$c-walks-set)
			case $((c % 3)):${pa:-x}:${w:-x} in 1:0:1|2:1:1|0:0:0) true ;; *) false ;; esac
			check "change $c: the cycle's arm is set before the thaw" $? "sync_prune ${pa:-none}, sync_walks ${w:-none} for change $c"
		fi
		if [ "$pa" = 1 ]; then
			[ "${np:-x}" = 1 ]; check "change $c: the eligible pass prunes" $? "${np:-none} pruning line(s), prune ${p:-none}"
			case $FCHANGE in one|few|delete|rename)
				[ "${rf:-0}" -ge 1 ] 2>/dev/null && [ "${rs:-0}" -ge 1 ] 2>/dev/null
				check "change $c: the source feeds range records and the slave skips them" $? "${rf:-none} fed, ${rs:-none} skipped" ;;
			esac
			case $FCHANGE in one|delete|rename)
				[ "${ls:-x}" -le $(( TREE / 10 )) ] 2>/dev/null
				check "change $c: the pruned root scan stays under a tenth of the tree" $? "${ls:-none} iterations against $TREE files" ;;
			esac
		else
			[ "${np:-x}" = 0 ] && [ "${rf:-x}" = 0 ]; check "change $c: without sync_prune the pass skips nothing" $? "${np:-none} pruning line(s), ${rf:-none} fed"
		fi
	else
	a=$(val change-$c-threads-down); [ "${a:-1}" = 0 ]; check "change $c: the slave element leaves while the master is written" $? "${a:-none} thread(s)"
	fi
	set -- $(val change-$c-pass)
	if [ $c = 2 ] && [ "$FAIL_STAMP" = 1 ]; then
		a=$(val change-$c-stamp-failed); [ "${a:-0}" = 1 ]; check "change 2: the PFS root's stamp fails once on demand" $? "${a:-none} failure(s), knob left at $(val change-$c-knob-left)"
		[ "${5:-none}" = unverified ]; check "change 2: a pass whose root stamp failed does not verify" $? "${5:-none} after $(val change-$c-wait-seconds) s"
	elif [ $c = 1 ] && [ "$NARROW_ALTER" != 0 ]; then
		# The control: the narrowed round passes over the destroyed
		# inode, and only the detach count read at the verdict stops the
		# pass verifying it.
		a=$(val change-$c-altered); set -- $(val change-$c-pass); v=${5:-none}
		set -- $(val change-$c-inodes)
		if [ "$NARROW_ALTER" = 1 ]; then
			[ "${a:-0}" = 1 ] && [ "$v" = detached ] && [ "$(val change-$c-detached)" = 1 ] && [ $(( ${1:-0} - ${2:-0} )) = 1 ]; check "control: a detach and a write between the rounds end the narrowed pass detached" $? "altered ${a:-none}, verdict $v, detached lines $(val change-$c-detached), inodes master ${1:-none} slave ${2:-none}"
		else
			[ "${a:-0}" = 1 ] && [ "$v" = verified ] && [ $(( ${1:-0} - ${2:-0} )) = 1 ]; check "control: without the verdict's count the narrowed pass verifies a slave one inode short" $? "altered ${a:-none}, verdict $v, inodes master ${1:-none} slave ${2:-none}"
		fi
		set -- $(val change-$c-pass)
	elif [ "$SHAPE" = delete ] || [ "$SHAPE" = rename ]; then
		# The slave's device returns as a new thread, whose cut is 0, so a
		# key the slave holds and the snapshot lacks (the removed file, the
		# moved file's old entry) is kept as newer rather than destroyed:
		# the pass waits for the next snapshot, under either sync_walks.
		# The thread after the resume, with a cut, destroys them, and the
		# fingerprint at the end reads the slave against the master.
		[ "${5:-none}" = newer ]; check "change $c: the thread's next pass keeps what the master removed, its cut 0" $? "${5:-none} after $(val change-$c-wait-seconds) s"
	else
		[ "${5:-none}" = verified ]; check "change $c: the thread's next pass verifies" $? "${5:-none} after $(val change-$c-wait-seconds) s"
	fi
	if [ $c = 1 ] && [ "$FORCE_RESCAN" = 1 ]; then
		a=$(val change-$c-rescan-all); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "change 1: the pass is asked to compare every inode" $? "${a:-none} rescan-all line(s), knob left at $(val change-$c-knob-left)"
		echo "  read  change 1: $(val change-$c-root-scans) root scan(s) in the round that compared every inode"
	fi
	echo "  read  change $c: ${4:-none} ms against 5120 (snapshot and target ${1:-none}, verify ${2:-none} in ${6:-none} round(s), delete ${3:-none}), largest scan ${7:-none} iterations"
	# 1a's own reading: a pass under sync_walks 0 takes no stamp alone
	# and resumes no scan, and one under 1 takes one or the other, the
	# pass the knob asks to compare every inode as well. A run that never
	# took 1a's path proves nothing about it, whatever it verified.
	# Under 1 each round makes one scan from key 0, its resumed segments
	# and stamp replacing the rescans, so the count from key 0 is the
	# rounds'; a build that resumed and then rescanned from 0 as well
	# fails there. An unread setting fails rather than skipping both.
	rounds=${6:-}
	w=$(val change-$c-walks-set)
	set -- $(val change-$c-root-walks)
	echo "  read  change $c: sync_walks ${w:-none}, root walks ${1:-none} from key 0, ${2:-none} resumed, ${3:-none} stamp(s) alone, ${4:-none} unparsed, ${5:-none} narrowed; scan iterations $(val change-$c-root-iters)"
	[ "${4:-1}" = 0 ]; check "change $c: every root scan's start key is read" $? "${4:-none} START_SCAN line(s) without beg"
	# 1b: a narrowed round makes no scan from key 0, so the count from key
	# 0 is the rounds less the narrowed ones. Without H2_SYNC_NARROW no
	# round narrows, and the carried setting never does.
	nscans=${5:-}
	set -- $(val change-$c-narrowed)
	nrounds=${1:-}; why=${2:-}; nkeys=${3:-}
	[ "$NARROW" = 1 ] || [ "${nrounds:-1}" = 0 ]; check "change $c: no round narrows without C_N asserted" $? "${nrounds:-none} narrowed round(s), carried for ${why:-nothing}"
	# A narrowed round scans each key it names once: fewer scans than keys
	# is a key the round never compared.
	[ -n "$nscans" ] && [ "$nscans" = "${nkeys:-x}" ]; check "change $c: the narrowed rounds scan every key they name" $? "${nscans:-none} narrowed scan(s), ${nkeys:-none} key(s) named in ${nrounds:-none} round(s)"
	if [ $c = 1 ] && [ "$NARROW_ALTER" = 1 ]; then dw=1; else dw=0; fi
	[ "$(val change-$c-detached)" = $dw ]; check "change $c: $dw pass(es) end detached" $? "$(val change-$c-detached)"
	set -- $(val change-$c-root-walks)
	if [ "$w" = 0 ]; then
		[ "${2:-1}" = 0 ] && [ "${3:-1}" = 0 ] && [ "${nrounds:-1}" = 0 ]; check "change $c: the carried pass takes no stamp alone, resumes no scan and narrows no round" $? "${2:-none} resumed, ${3:-none} alone, ${nrounds:-none} narrowed"
	elif [ "$SHAPE" = frozen ] && [ "$NOFRONT" = 0 ]; then
		# The control's passes act on nothing, the frontend having
		# written the slave, so round 1 ends the pass and nothing is
		# replaced; read, not judged.
		echo "  read  change $c: the control's pass, ${1:-none} from key 0, ${2:-none} resumed, ${3:-none} alone"
	elif [ "$w" = 1 ]; then
		[ $(( ${2:-0} + ${3:-0} )) -ge 1 ] && [ "${1:-x}" = "$(( ${rounds:-0} - ${nrounds:-0} ))" ]; check "change $c: the pass replaces the root rescan, one scan from key 0 a round not narrowed" $? "${1:-none} from key 0 in ${rounds:-none} round(s), ${nrounds:-none} narrowed, ${2:-none} resumed, ${3:-none} alone"
		# The design's reading: a one-file change's rounds after the
		# first are narrowed, each scan a key round 1 acted on, and a
		# change of more root keys than the set holds keeps the carried
		# round and says why: spread by the set's size, bulk by the cap
		# that stops its first round, which narrow_ok tests first. A pass
		# asked to compare every inode narrows no round (rescan all).
		if [ "$NARROW" = 1 ] && { [ "$SHAPE" = one ] || [ "$SHAPE" = few ]; } && [ "${rounds:-0}" -ge 2 ] 2>/dev/null && ! { [ $c = 1 ] && [ "$FORCE_RESCAN" = 1 ]; }; then
			if [ "$SHAPE" = few ]; then kmin=8; else kmin=1; fi
			[ "${nrounds:-0}" = $(( rounds - 1 )) ] && [ "${nscans:-0}" -ge $(( kmin * (rounds - 1) )) ]; check "change $c: every round after the first is narrowed" $? "${nrounds:-none} of $(( rounds - 1 )), ${nscans:-none} narrowed scan(s), carried for ${why:-nothing}"
		elif [ "$NARROW" = 1 ] && { [ "$SHAPE" = spread ] || [ "$SHAPE" = bulk ]; } && [ "${rounds:-0}" -ge 2 ] 2>/dev/null && ! { [ $c = 1 ] && [ "$FORCE_RESCAN" = 1 ]; }; then
			# spread's round 1 runs whole and overflows the set; bulk's is
			# stopped by the deferral cap, which is tested first
			if [ "$SHAPE" = spread ]; then wy=keys_over; else wy=root_unclean; fi
			[ "${nrounds:-1}" = 0 ] && case "$why" in $wy,*) true ;; *) false ;; esac; check "change $c: a change past the key set keeps the carried round, for $wy" $? "${nrounds:-none} narrowed, carried for ${why:-nothing}"
		fi
	elif [ "$w" != 1 ]; then
		false; check "change $c: the module's sync_walks is read before the change" $? "${w:-nothing} read"
	fi
	c=$((c + 1))
done
a=$(val tree-errors); [ "${a:-1}" = 0 ]; check "no pass reports an error" $? "${a:-none}"
keptabsent
grep -q '^cluster-umount ok' "$W/out"; check "the cluster unmounts" $? "$(grep -c '^cluster-umount ok' "$W/out") of 1"
a=$(val cluster-threads-after); [ "${a:-1}" = 0 ]; check "the cluster's unmount leaves no synchronization thread" $? "${a:-none}"
else
t=$(val lone-thread)
case "$t" in I*|S*) r=0 ;; *) r=1 ;; esac; check "lone SLAVE's thread exists and sleeps idle" $r "state '${t:-none}'"
p=$(val lone-passes); [ "${p:-0}" -ge 2 ] 2>/dev/null; check "it passes every five seconds" $? "${p:-0} passes in 12 s"
ms=$(val lone-umount-ms); st=$(val lone-umount-stack)
# A slow unmount whose stack at 1 s is the device's cache flush, and not a
# wait on the thread, read the device and not the stop; any other stack,
# or none, fails.
if [ "${ms:-0}" -ge 1000 ] 2>/dev/null && case "$st" in
    *hammer2_thr_wait*) false ;; *hammer2_bio_wait*|*submit_bio_wait*) true ;; *) false ;; esac; then
	cnr="${cnr:+$cnr; }the lone unmount waited ${ms} ms on the device's flush ($st), so it read nothing about the thread's stop"
else
	[ "${ms:-99999}" -lt 3500 ] 2>/dev/null; check "unmount right after a pass stops it at once" $? "${ms:-none} ms; a lost wakeup costs about 5000$([ "${ms:-0}" -ge 3500 ] 2>/dev/null && echo "; stack at 1 s: ${st:-none}")"
fi
a=$(val lone-threads-after); [ "${a:-1}" = 0 ]; check "no thread is left" $? "${a:-none}"
a=$(val lone-thread-remount); [ "${a:-0}" = 1 ]; check "a remount starts the thread again" $? "${a:-none}"
a=$(val lone-delete-rc); [ "${a:-1}" = 0 ]; check "pfs-delete removes the SLAVE" $? "exit ${a:-none}"
a=$(val lone-threads-deleted); [ "${a:-1}" = 0 ]; check "pfs-delete stops its thread" $? "${a:-none} left"
c=$(val cluster-thread); [ "${c:-0}" = 1 ]; check "the SLAVE in a cluster starts one thread" $? "${c:-0}"
u=$(val cluster-updates); [ "${u:-0}" -ge 55 ] 2>/dev/null; check "the thread copies the set" $? "${u:-0} inode updates for 55 files and their directories"
if [ "$SEEKVOTE" = 1 ]; then
	mm=$(sed -n 's/^seekvote-mod m //p' "$W/out" | head -1); ms=$(sed -n 's/^seekvote-mod s //p' "$W/out" | head -1)
	[ -n "$mm" ] && [ -n "$ms" ] && [ "$mm" != "$ms" ]
	check "the two elements hold block 3 at different tids, by each volume's media" $? "master ${mm:-absent} slave ${ms:-absent}"
	sa=$(sed -n 's/^seekvote-mod-after s //p' "$W/out" | head -1)
	[ -n "$sa" ] && [ "$sa" = "$ms" ]
	check "the slave's block 3 is still at its old tid after the seek, so the seek ran against a stale slave" $? "before ${ms:-absent} after ${sa:-absent}"
	a=$(val seekvote-slave); set -- $a
	[ "${2:-0}" -gt 0 ] 2>/dev/null && [ "$4" = 0 ] && [ "${6:-0}" -gt 0 ] 2>/dev/null && [ "$8" = 0 ]
	check "a MASTER with a stale SLAVE seeks by its own walk and answers as the scan" $? "${a:-no line}"
	sed -n 's/^seekvote-diff /        /p' "$W/out"
	# The partial write: one tid and one content on both volumes, read
	# back as the splice, the fill counted (the guest's svsums).
	bm=$(sed -n 's/^seekvote-partial-before m //p' "$W/out" | head -1); bs=$(sed -n 's/^seekvote-partial-before s //p' "$W/out" | head -1)
	am=$(sed -n 's/^seekvote-partial-after m //p' "$W/out" | head -1); as=$(sed -n 's/^seekvote-partial-after s //p' "$W/out" | head -1)
	set -- $bm; bmt=$1; set -- $bs; bst=$1
	set -- $am; amt=$1; amx=$2; set -- $as; ast=$1; asx=$2
	set -- $(val seekvote-partial); pw=$2; pf0=$4; pf1=$5; pb=$7
	pp=$(sed -n 's/^seekvote-partial-pass m //p' "$W/out" | head -1); ps=$(sed -n 's/^seekvote-partial-pass s //p' "$W/out" | head -1)
	set -- $(val seekvote-partial-passes); np=$1
	moved() { case $1$2 in *[!0-9]*|'') return 1 ;; esac; [ "$2" -gt "$1" ]; }	# old new, absent on a module without the fill
	ok=1; void=
	if [ -z "$bmt" ] || [ -z "$bst" ] || [ "$bmt" = "$bst" ]; then void="the slave was not stale before the write"
	elif [ -z "$amt" ] || [ -z "$ast" ]; then void="a volume's block 3 was not read after the write"
	elif [ "$amt" = "$ast" ] && [ "$amx" != "$asx" ]; then r="the defect: one tid, two contents"
	elif [ "$amt" != "$ast" ]; then r="the tids still differ"
	elif [ "$pb" != 0 ]; then r="one tid, one content, but the block read back is not the splice"
	elif ! moved "$pf0" "$pf1"; then r="one tid, one content, but the fill was not counted ($pf0 to $pf1)"
	elif [ "${np:-0}" -lt 1 ] 2>/dev/null || [ -z "$np" ]; then r="one tid, one content, but no sync pass ran before the second read (${np:-no line})"
	elif [ "$pp" != "$am" ] || [ "$ps" != "$as" ]; then r="one tid, one content, but a sync pass changed the block: ${pp:-absent} / ${ps:-absent} after it"
	else r="one tid, one content, read back as the splice, and unchanged by $np sync pass(es)"; ok=0; fi
	if [ -n "$void" ]; then
		cnr="${cnr:+$cnr; }S1's partial write read nothing: $void (before ${bm:-absent} / ${bs:-absent})"
	else
		check "S1 a partial write into a block the SLAVE holds stale leaves both volumes the master's block with the write spliced in, under one tid, and a sync pass leaves it" $ok "write ${pw:-none}, before ${bm:-absent} / ${bs:-absent}, after ${am:-absent} / ${as:-absent}, after a pass ${pp:-absent} / ${ps:-absent}: $r"
	fi
fi
p=$(val change-passes); [ "${p:-0}" -ge 2 ] 2>/dev/null; check "the thread keeps passing after the master changes" $? "${p:-0} passes in 30 s"
p=$(val change-files); [ "${p:-0}" = 40 ]; check "the changes leave 40 files on the master" $? "${p:-none}"
p=$(val pass-errors); [ "${p:-1}" = 0 ]; check "no pass reports an error" $? "${p:-none}"
# Phase 3b. The window must have reached a copy, or the convergence read at
# the end was never in question: a zero here is the phase not driving its
# condition, and fails. The window must also have closed inside the pass's
# actions rather than in its flush, which a pass error would show, since a
# refused flush retries by a different path from the one this phase is for.
if [ "$FAULT" != 0 ]; then
	f=$(val fault-failed); [ "${f:-0}" -gt 0 ] 2>/dev/null; check "the refused allocations failed copies inside the first pass" $? "${f:-none} action(s) returned non-zero of $FAULT refusals, window closed in $(val fault-window-tenths) tenths with $(val fault-count-left) left"
	# A refused copy is not a pass error: the key is withheld from the stamp
	# and retried, and the pass returns as a completed scan does. The
	# pre-fix module faulted here instead (measured 2026-10-16: a
	# null-ptr-deref in hammer2_chain_lookup from hammer2_sync_slaves,
	# h2nod-CL dead), and the first fixed build leaked the scan's ENOENT
	# as `error 64` once the stamp no longer absorbed it.
	e=$(val fault-errors); [ "${e:-1}" = 0 ]; check "the refused copies leave no pass error" $? "${e:-none}"
fi
# Phase 2c: both arms must have run, or the phase measured nothing. Five
# keys were deleted and five rewritten behind the slave's back; the per-arm
# counters are the module's own and count file keys and the directories
# above them, so the floor is five and the reading is printed.
a=$(val diverge-destroyed); [ "${a:-0}" -ge 5 ]; check "the stale slave's extra keys are destroyed by the thread" $? "${a:-none} destroyed for 5 deleted"
a=$(val diverge-replaced); [ "${a:-0}" -ge 5 ]; check "the stale slave's changed keys are replaced by the thread" $? "${a:-none} replaced for 5 rewritten"
# On a snapshot pass the thread's first pass after the slave's return has no
# previous snapshot cut, so the rewritten files' stale tail blocks are kept
# rather than destroyed and their inodes go on the rescan set; the next pass
# must scan them again although the flush left their tids equal to the
# master's. The floor is one; the ceiling catches a set stuck at "every
# inode", which would also converge but rescan the whole tree every pass.
if [ "$H2SNAP" = 1 ]; then
	a=$(val diverge-rescanned); if [ "${H2_FAULT2:-0}" != 0 ]; then echo "  read  ${a:-none} rescan(s) after the refused pass, which keeps no tail where its replace was refused"; else [ "${a:-0}" -ge 1 ] && [ "${a:-0}" -le 64 ]; check "inodes whose keys were kept are scanned again on the next pass" $? "${a:-none} rescan(s) for the kept tails of 5 rewritten files"; fi
fi
a=$(val diverge-threads-down); [ "${a:-1}" = 0 ]; check "the cluster down leaves no thread" $? "${a:-none}"
a=$(val diverge-threads-up); [ "${a:-0}" = 1 ]; check "the slave's return starts the thread again" $? "${a:-none}"
if [ "${H2_FAULT2:-0}" != 0 ]; then
	f=$(val diverge-failed); [ "${f:-0}" -gt 0 ]; check "refused allocations failed actions in the replace or destroy pass" $? "${f:-none} of $H2_FAULT2 refusals, window closed in $(val diverge-window-tenths) tenths with $(val diverge-count-left) left"
	e=$(val diverge-errors); [ "${e:-1}" = 0 ]; check "the refused replace or destroy leaves no pass error" $? "${e:-none}"; set -- $(val diverge-snapdel); [ "${1:-0}" = 0 ] || [ "${2:-0}" -ge 1 ]; check "a snapshot whose delete the media refused is deleted from the media by a later pass" $? "${1:-none} refused, ${2:-none} deleted since"
fi
grep -q '^cluster-umount ok' "$W/out"; check "the cluster unmounts" $? "$(grep -c '^cluster-umount ok' "$W/out") of 1"
a=$(val cluster-threads-after); [ "${a:-1}" = 0 ]; check "the cluster's unmount leaves no synchronization thread" $? "${a:-none}"
if [ "${H2_CRASH:-0}" = 0 ]; then
# Phase 4b/4c: the backlog must be the thread's copy, the stop must land
# inside that copy, and the device teardown must stop the thread mid-pass.
# Without the first, every check below tested a root scan, which is what
# runs 8 to 11 measured. The raw fields are printed before their checks
# because several decide one verdict and the guest's output file is removed
# at exit.
echo "  raw   phase4 begun=$(val interrupt-begun) bracket=$(val interrupt-bracket-open) src-listed=$(val pass-src-listed) tgt-listed=$(val pass-tgt-listed) mutate-rc=$(val mutate-mount-rc) mutate-in-pass=$(val mutate-in-pass) stop-copied=$(val interrupt-stop-copied) in-pass=$(val interrupt-in-pass) copied=$(val interrupt-copied) umount-ms=$(val interrupt-umount-ms) threads=$(val interrupt-threads-before)-$(val interrupt-threads) didbreak=$(val interrupt-didbreak) rounds=$(val interrupt-rounds) src-cleaned=$(val interrupt-src-cleaned) tgt-on-media=$(val interrupt-tgt-on-media) resume-dev=$(val resume-device-rc) resume-rc=$(val resume-remount-rc) tgt-kept=$(val resume-tgt-kept) tgt-left=$(val resume-tgt-listed) inserts=$(val backlog-inserts) kept=$(val mutate-kept) mark-old=$(val interrupt-mark-old) mark-new=$(val interrupt-mark-new) reinserts=$(val mutate-reinserts) newer-inodes=$(val mutate-newer-inodes) passes=$(val resume-passes) updates=$(val resume-updates) settled=$(val resume-settled) conv-s=$(val resume-converge-seconds)"
echo "  raw   phase4 actions=$(val interrupt-actions) sweep-max=$(val interrupt-sweep-max)"
a=$(val backlog-threads-down); [ "${a:-1}" = 0 ]; check "both mounts down leave no thread, so the slave element has left" $? "${a:-none}"
a=$(val backlog-threads-up); [ "${a:-0}" = 1 ]; check "the slave's device returning starts the thread on the unmounted cluster" $? "${a:-none}"
b=$(val interrupt-begun); [ "$b" = 0 ]; check "the thread's copy of the backlog had begun" $? "rc ${b:-none}"
i=$(val backlog-inserts); [ "${i:-0}" -ge "$NBIG2" ] 2>/dev/null; check "the backlog is the thread's copy, not the frontend's" $? "${i:-none} file-key inserts for $NBIG2 files; the step-2 runs read 64 to 70 over a whole run"
if [ "$COLLAPSE" != 0 ]; then
	a=$(val collapse-done); [ "${a:-0}" = 1 ]; check "an insert's parent is collapsed once on demand" $? "${a:-none} collapse(s), knob left at $(val collapse-knob-left)"
	if [ "$COLLAPSE_LATE" = 1 ]; then
		a=$(val collapse-late-armed-at); [ "${a:-never}" != never ]; check "the knob is armed only once the copy has gone the stop depth" $? "armed at ${a:-no line} of $(val interrupt-stop-copied | awk '{print $3}') wanted"
	fi
	a=$(val collapse-guard); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "the scan ends on its deleted parent" $? "${a:-none} line(s)"
	a=$(val collapse-round-failed); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "the round that scan ended in does not verify" $? "${a:-none} failure(s) in that round"
else
	echo "  read  the scan's parent found deleted $(val collapse-guard) time(s) with no knob"
fi
m=$(val mutate-mount-rc); [ "${m:-1}" = 0 ] && [ "$(val mutate-in-pass)" = 0 ]; check "the master is mutated while the pass runs" $? "mount rc ${m:-none}, in-pass rc $(val mutate-in-pass)"
# in-pass is the host's reading at the stop; the pass can still end before
# the teardown reaches it, and only the kernel's interrupted line says the
# teardown met it (seq27's control stopped after a round that verified
# clean, and its second round, deferring nothing, ran to its end inside
# the unmount). That line prints only from the snapshot pass, so the live
# pass (H2_SYNC_SNAPSHOT=0) is read by in-pass alone.
c=$(val interrupt-stop-copied | awk '{print $1}'); r=$(val interrupt-rounds); [ "${c:-0}" -ge 1 ] 2>/dev/null && [ "$(val interrupt-in-pass)" = 0 ] && { [ "$H2SNAP" != 1 ] || [ "${r:-0}" -ge 1 ] 2>/dev/null; }; check "the stop lands inside the copy" $? "${c:-none} updates past the mutation of $(val interrupt-stop-copied | awk '{print $3}') wanted, in-pass rc $(val interrupt-in-pass)$([ "$H2SNAP" = 1 ] && echo ", interrupted in round ${r:-none}")"
ms=$(val interrupt-umount-ms); [ "${ms:-0}" -gt 0 ] 2>/dev/null; check "the device teardown waits for the pass to reach a stop point" $? "${ms:-0} ms"
d=$(val interrupt-didbreak); [ "${d:-0}" -ge 1 ] 2>/dev/null; check "the thread reads the stop between deferrals or pieces" $? "${d:-none} line(s)"
tb=$(val interrupt-threads-before); a=$(val interrupt-threads); [ "${tb:-0}" = 1 ] && [ "${a:-1}" = 0 ]; check "the device teardown stops the thread" $? "threads ${tb:-none} to ${a:-none}"
mvoid=$(markvoid)	# empty unless the stop came short of the depth
echo "  read  the backlog began after a verified pass: $(val prebacklog-verified)"
if [ "$H2SNAP" = 1 ]; then
	a=$(val pass-src-listed); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "the source snapshot is a listed PFS on the master's device while the pass runs" $? "${a:-none} .h2sync-src listed"
	a=$(val pass-tgt-listed); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "the target snapshot is a listed PFS on the slave's device while the pass runs" $? "${a:-none} .h2sync-tgt listed"
	if [ "$SRCDEL" = 1 ]; then
		a=$(val srcdel-in-pass); b=$(val pass-src-listed)
		[ "${a:-1}" = 0 ] && [ "${b:-0}" -ge 1 ] 2>/dev/null; check "source delete: tried by name inside the pass, with the snapshot listed" $? "in the pass ${a:-none} (0 is yes), listed before ${b:-none}"
		a=$(val srcdel-rc); b=$(val srcdel-listed)
		[ "${a:-0}" != 0 ] && [ "${b:-0}" -ge 1 ] 2>/dev/null; check "source delete: refused while the pass reads the snapshot, which stays listed" $? "pfs-delete exit ${a:-none}, listed after ${b:-none}: $(val srcdel-said)"
	fi
	[ "${H2_CRASH:-0}" = 1 ] || { a=$(val interrupt-src-cleaned); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "the interrupted pass's source snapshot is deleted by the teardown" $? "${a:-none}" ; }
	[ "${H2_CRASH:-0}" = 1 ] || { a=$(val interrupt-tgt-on-media); [ "${a:-0}" = 1 ]; check "the interrupted pass's target snapshot survives on the slave's media" $? "${a:-none} .h2sync-tgt root(s) on /dev/vdc" ; }
	a=$(val resume-tgt-kept); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "the resumed thread finds the kept target by name" $? "${a:-none} kept"
	a=$(val resume-tgt-listed); h=$(val resume-tgt-held); [ "${a:-1}" = "${h:-0}" ]; check "the target is deleted once the resumed pass verifies, and stands again only where a pruned verification after it keeps one" $? "${a:-none} listed after the settle, ${h:-none} kept by the last verification"
	[ "${H2_CRASH:-0}" = 1 ] || [ -z "$mvoid" ] || cnr="${cnr:+$cnr; }the marked set: $mvoid"
	[ "${H2_CRASH:-0}" = 1 ] || [ -n "$mvoid" ] || { o=$(val interrupt-mark-old); w=$(val interrupt-mark-new); [ "${o:-0}" -ge 10 ] 2>/dev/null && [ "${w:-1}" = 0 ]; check "the interrupted pass wrote the snapshot's state of the marked set, not the live master's" $? "${o:-none} line(s) of the ten deleted files on the slave's media, ${w:-none} of the ten written; kept $(val mutate-kept)" ; }
else
	a=$(val pass-src-listed); b=$(val pass-tgt-listed); [ "${a:-1}" = 0 ] && [ "${b:-1}" = 0 ]; check "the live pass takes no snapshot" $? "${a:-none} src, ${b:-none} tgt listed"
	[ "${H2_CRASH:-0}" = 1 ] || [ -z "$mvoid" ] || cnr="${cnr:+$cnr; }the marked set: $mvoid"
	[ "${H2_CRASH:-0}" = 1 ] || [ -n "$mvoid" ] || { o=$(val interrupt-mark-old); w=$(val interrupt-mark-new); [ "${o:-1}" = 0 ] && [ "${w:-0}" -ge 10 ] 2>/dev/null; check "the live pass wrote the master's state of the marked set as it found it" $? "${o:-none} line(s) of the ten deleted files on the slave's media, ${w:-none} of the ten written" ; }
fi
f=$(val mark-files); [ "${f:-0}" = 20 ]; check "the marked set ends at 20 files on the master" $? "${f:-none}"
a=$(val resume-device-rc); [ "${a:-1}" = 0 ]; check "the slave's device returns" $? "rc ${a:-none}"
else
	echo "  raw   crash copied=$(val crash-copied) in-pass=$(val crash-in-pass) destroyed=$(val crash-destroyed) session-rc=$(val crash-session-rc) fsck=$(val crash-fsck-cluster-master.img)/$(val crash-fsck-cluster-slave.img) tgt-media=$(val crash-tgt-on-media) backlog-media=$(val crash-backlog-on-media) restart-s=$(val crash-restart-seconds) threads=$(val recover-threads) last-tgt=$(val crash-last-target) cut-tgt=$(val crash-cut-target) master-pfs=$(val crash-master-pfs) src-media=$(val crash-src-on-media) stale=$(val recover-stale) tgt-kept=$(val recover-tgt-kept) tgt-listed=$(val recover-tgt-listed) cluster-rc=$(val resume-remount-rc)"
	c=$(val crash-copied); [ "${c:-0}" -ge 1 ] 2>/dev/null && [ "$(val crash-in-pass)" = 0 ]; check "the power is cut inside the copy" $? "${c:-none} updates into the pass, in-pass rc $(val crash-in-pass)"
	a=$(val crash-destroyed); [ "${a:-9}" = 0 ]; check "the guest is destroyed at the armed line" $? "virsh destroy rc ${a:-none}, session rc $(val crash-session-rc)"
	a=$(val crash-fsck-cluster-master.img); b=$(val crash-fsck-cluster-slave.img); [ "${a:-1}" = 0 ] && [ "${b:-1}" = 0 ]; check "both media are consistent as the cut left them" $? "fsck_hammer2 exit ${a:-none} and ${b:-none} before recovery"
	n=$(val crash-backlog-on-media); [ "${n:-x}" = 0 ] || [ "${n:-x}" = "$NBIG2" ]; check "the cut leaves the slave's media at a whole pass's state" $? "${n:-none} of $NBIG2 backlog files on the slave's media at the cut; the pass's copies reach the media in one flush after its scan"
	a=$(val recover-threads); [ "${a:-0}" = 1 ]; check "the two devices returning start the thread" $? "${a:-none}"
	sed -n 's/^crash-klog /  raw   before the cut: /p' "$W/out"
	t=$(val crash-cut-target); p=$(val crash-master-pfs); m=$(val crash-src-on-media); a=$(val recover-stale)
	# A pass with no target line of its own ran on a target an earlier
	# pass left, and took no sync after its snapshot, as a kept one.
	case $t in
	taken) [ "${p:-0}" -ge 1 ] && [ "${m:-0}" -ge 1 ] && [ "${a:-0}" -ge 1 ] ;;
	kept|none) [ "${p:-0}" -ge 1 ] && { { [ "${m:-0}" -ge 1 ] && [ "${a:-0}" -ge 1 ]; } || { [ "${m:-x}" = 0 ] && [ "${a:-x}" = 0 ]; }; } ;;
	*) false ;;
	esac 2>/dev/null
	check "the source snapshot the cut left is deleted by the first pass: there after a taken target, and after a kept one or none deleted exactly when its name was there" $? "target ${t:-none} at the cut, ${m:-none} source(s) on the master's media beside ${p:-none} PFS root(s) read, ${a:-none} stale delete(s)"
	# Three readings make one claim: the target is on the slave's media as
	# the cut left it (read host-side while the guest was down), the first
	# pass finds it by name rather than taking one, and one is listed after
	# that pass, since a second beside it would be the create walking past
	# the name (hammer2_pfs_find_byname()).
	m=$(val crash-tgt-on-media); a=$(val recover-tgt-kept); l=$(val recover-tgt-listed); [ "${m:-0}" -ge 1 ] 2>/dev/null && [ "${a:-0}" -ge 1 ] 2>/dev/null && [ "${l:-0}" = 1 ]; check "the target snapshot the cut left is found by name" $? "${m:-none} on the media at the cut, ${a:-none} kept, ${l:-none} listed before the cluster mount"
fi
# The stop is read at the thread's loop top and between deferred directories,
# never inside a scan, so a pass in flight completes and didbreak cannot fire
# for a stop issued mid-pass. Requiring it would be a check no correct run can
# satisfy; the boundary the design allows is the thread count above.
a=$(val resume-thread); [ "${a:-0}" = 1 ]; check "the remount starts its thread again" $? "${a:-none}"
p=$(val resume-passes); [ "${p:-0}" -ge 2 ] 2>/dev/null; check "the resumed thread completes two passes" $? "${p:-0} in $(val resume-seconds) s"
# The resume must be given until the thread stops advancing, not a fixed pass
# count. A pass whose local scan is empty handles one inode, so a backlog of
# hundreds needs hundreds of passes and a two-pass wait measured a race. The
# settle counter is 10 consecutive seconds with no new update-inode line; the
# bound is H2_RESUME_SECS, 900 s by default, and a run that hits it did not
# converge.
s=$(val resume-settled); [ "${s:-0}" -ge 10 ] 2>/dev/null; check "the resumed thread stops advancing rather than being cut off" $? "settled ${s:-none} s after $(( $(val resume-updates) )) updates in $(val resume-converge-seconds) s"
fi
# The snapshot pass: every pass that took a snapshot verified against it,
# the target snapshot was on the slave's device while the pass was
# interrupted, an idle master costs idle passes and no snapshot, and once
# idle the two root tids agree. Each is a count the live pass cannot
# produce, so a thread that never took a snapshot fails here.
if [ "$H2SNAP" = 1 ]; then
	a=$(val snap-verified); p=$(val snap-passes); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "a snapshot pass verified against its own snapshot" $? "${a:-none} verified of ${p:-none} snapshot pass(es), at most $(val snap-verify-rounds) round(s)"
	# Lever 2's line, one a pass that took its source snapshot: what the
	# cut read and whether the pass could have pruned.  Nothing prunes yet.
	a=$(val snap-prune); [ "${a:-0}" -ge 1 ] 2>/dev/null; check "a snapshot pass printed what lever 2 read at its cut" $? "${a:-none} prune line(s), $(val snap-prune-eligible) eligible"
	# A pass raced by a frontend write keeps the newer key and waits for the
	# next snapshot; that is printed as `newer` and is not a pass that ran
	# out of rounds. A change one copy failed owes two whole compares, and the
	# first is unverified with 0 acted, failed and in error: one a change.
	# H2_FAIL_STAMP's pass is unverified by design and is read above, so
	# it is subtracted here and no other is.
	a=$(val snap-unverified); fs=
	[ -n "$a" ] && [ "$FAIL_STAMP" = 1 ] && { a=$((a - 1)); fs=", the one H2_FAIL_STAMP fails not counted"; }
	o=$(val snap-owed); [ "${o:-0}" -gt 0 ] && [ "$o" -le "$(val snap-missed)" ] && { a=$((a - o)); fs="$fs, $o owed another whole compare not counted"; }; [ "${a:-1}" = 0 ]; check "no snapshot pass ran out of verify rounds" $? "${a:-none} unverified, $(val snap-newer) waited for the next snapshot behind a frontend write, $(val snap-interrupted) stopped by an unmount$fs"
	a=$(val snap-target-errors); [ "${a:-1}" = 0 ]; check "every target snapshot was taken or kept" $? "${a:-none} error(s)"
	a=$(val idle-window-idles); b=$(val idle-window-passes)
	if [ "$SHAPE" = delete ] || [ "$SHAPE" = rename ]; then
		# The kept keys are destroyed by a snapshot pass once the resumed
		# thread has a cut, which can fall inside the window; read, since
		# the window was not built for a backlog of kept keys.
		echo "  read  an idle master costs no snapshot, read only under H2_PASS_SHAPE=$SHAPE: ${a:-none} idle pass(es), ${b:-none} snapshot pass(es) in $(val idle-window-seconds) s after the resume settled"
	else
		[ "${a:-0}" -ge 2 ] 2>/dev/null && [ "${b:-1}" = 0 ]; check "an idle master costs no snapshot" $? "${a:-none} idle pass(es), ${b:-none} snapshot pass(es) in $(val idle-window-seconds) s after the resume settled"
	fi
	l=$(val snap-last-idle); mt=$(printf '%s\n' "$l" | awk '{print $1}'); st=$(printf '%s\n' "$l" | awk '{print $3}')
	[ -n "$mt" ] && [ "$mt" = "$st" ]; check "the slave root's tid agrees with the master's once idle" $? "master ${mt:-none} slave ${st:-none}, after $(val snap-idlestamp) idle stamp(s)"
fi
# The parameters the module was loaded with, and 1a over the whole run:
# with the snapshot pass and sync_walks 1 the root's rescan is replaced at
# least once, and with either off it never is, which under
# H2_SYNC_SNAPSHOT=0 holds by construction, since only the snapshot pass
# sets the list's walks. A crash run's klog is its restarted guest's,
# whose first pass compares every inode and is read on its own below.
a=$(val sync-snapshot); b=$(val sync-walks); w0=$WALKS; [ "$w0" = alt ] && w0=1
pv=$(val sync-prune); pk=$(val sync-prune-k)
[ "${a:-x}" = "$H2SNAP" ] && [ "${b:-x}" = "$w0" ] && { [ "${pv:-x}" = "$PV" ] || { [ "$PV" = 0 ] && [ "${pv:-x}" = absent ]; }; } && { [ -z "$PRUNEK" ] || [ "${pk:-x}" = "$PRUNEK" ]; }
check "the module runs with the parameters asked for" $? "sync_snapshot ${a:-none} of $H2SNAP, sync_walks ${b:-none} of $w0, sync_prune ${pv:-none} of $PRUNE, sync_prune_k ${pk:-none} of ${PRUNEK:-the default}"
# Lever 2's scope (the amendment's item 8): every pass prints the range
# records returned while it ran, and only a snapshot pass under sync_prune
# may move the count. A module from before the skip prints none and has no
# sync_prune, and is read. Under sync_prune every eligible pass sets its
# threshold; without it, or without the snapshot pass, nothing is fed.
# A pass that prints eligible and then pruning off (prune missed, or a
# rescan of every inode) runs unpruned and is not counted.
set -- $(val ranges-run); pl=$(val pruning-lines); el=$(val snap-prune-eligible); po=$(val snap-prune-off); pa=$(val snap-prune-paramoff)
if [ "${pv:-absent}" = absent ]; then
	echo "  raw   lever 2's skip: a module without sync_prune, ${1:-none} ranges line(s)"
else
	[ "${1:-0}" -ge 1 ] 2>/dev/null && [ "${2:-x}" = 0 ]; check "no live or idle stamp pass returns a range record" $? "${2:-none} fed to live passes, ${3:-none} to snapshot passes, over ${1:-none} ranges line(s)"
	if [ "$PRUNE" = cycle ]; then
		# Two arms in three run with sync_prune at 0, so the run's eligible
		# count is not the pruned count; each timed pass is judged above.
		echo "  read  lever 2's skip under cycle: ${pl:-none} pruning line(s), ${el:-none} eligible, ${3:-none} range record(s) fed to snapshot passes"
	elif [ "$PRUNE" = 1 ] && [ "$H2SNAP" = 1 ]; then
		[ "${pl:-x}" = "$(( ${el:-0} - ${po:-0} - ${pa:-0} ))" ]; check "every eligible pass prunes" $? "${pl:-none} pruning line(s), ${el:-none} eligible, ${po:-none} of them with pruning off, ${pa:-none} begun while the harness held sync_prune at 0"
		echo "  read  lever 2's skip over the run: ${3:-none} range record(s) fed to snapshot passes, module total ${4:-none}"
	else
		[ "${3:-x}" = 0 ] && [ "${4:-x}" = 0 ] && [ "${pl:-x}" = 0 ]; check "without sync_prune and the snapshot pass no pass returns a range record" $? "${3:-none} fed to snapshot passes, total ${4:-none}, ${pl:-none} pruning line(s)"
	fi
fi
set -- $(val walks-run)
echo "  read  1a over the run: ${1:-none} stamp(s) alone, ${2:-none} resumed segment(s), ${3:-none} START_SCAN line(s) without end and beg, ${4:-none} narrowed scan(s)"
if [ "$SHAPE" = frozen ] && [ "$NOFRONT" = 0 ]; then
	[ "${3:-1}" = 0 ]; check "every root scan's start key is read" $? "${3:-none} without end and beg; the control's passes act on nothing, so none replaces a rescan"
elif [ "$H2SNAP" = 1 ] && [ "$w0" = 1 ] && [ "${H2_CRASH:-0}" = 1 ]; then
	# The restarted thread's first pass finds the target the cut left and
	# compares every inode; its root scan, capped by the set the cut left
	# behind, resumes each segment rather than starting again from key 0
	# (1a under rescan_now, doc/SYNC_DESIGN.md). The lines print under
	# debug 0x8000 only.
	a=$(val rescan-all-run)
	rw=$(val restart-walks); rwc=${rw%% *}; rwr=${rw##* }
	if [ $(( H2DEBUG & 0x8000 )) = 0 ]; then
		cnr="${cnr:+$cnr; }the restarted pass's rescan is unread without debug 0x8000"
	else
		[ "${3:-1}" = 0 ] && [ "${a:-0}" -ge 1 ] 2>/dev/null && [ "${rwc:-0}" -ge 1 ] 2>/dev/null && [ "${rwr:-x}" = "${rwc:-y}" ]; check "the restarted pass compares every inode and resumes each capped root scan" $? "${a:-none} rescan-all line(s); its root scan capped ${rwc:-none} time(s) short of the end, ${rwr:-none} segment(s) resumed"
	fi
elif [ "$H2SNAP" = 1 ] && [ "$w0" = 1 ]; then
	[ "${3:-1}" = 0 ] && [ $(( ${1:-0} + ${2:-0} )) -ge 1 ]; check "a snapshot pass replaces its root rescan" $? "${1:-none} alone, ${2:-none} resumed"
else
	[ "${3:-1}" = 0 ] && [ "${1:-1}" = 0 ] && [ "${2:-1}" = 0 ]; check "no pass replaces its root rescan, the snapshot pass or sync_walks off" $? "${1:-none} alone, ${2:-none} resumed"
fi
if [ "$TREE" = 0 ]; then
if [ $(( H2DEBUG & 1 )) = 1 ]; then
	w=$(val write-destroys); [ "${w:-1}" = 0 ]; check "no pass destroys on the slave while the master is being written" $? "${w:-none} destroy(s) inside the write"
fi
e=$(val resume-errors); [ "${e:-1}" = 0 ]; check "no pass reports an error across the interruption" $? "${e:-none}"
fi
echo "  raw   space start=$(val space-start) end=$(val space-end) after-bulkfree=$(val space-after-bulkfree) bulkfree-rc=$(val space-bulkfree-rc-1)/$(val space-bulkfree-rc-2) free blocks of the master's device, snapshot passes $(val snap-passes)"
if [ "$INTERFLUSH" != 0 ]; then
	# Read before the guest's unmount of the cluster, so a spend after
	# the resume cannot pass it.
	ikn=$(val interflush | awk '{print $1}'); iln=$(val interflush | awk '{print $2}')
	[ "${ikn:-x}" = 0 ] && [ "${iln:-0}" -ge 1 ] 2>/dev/null; check "the interposed flush runs, mode $INTERFLUSH" $? "knob left ${ikn:-none}, ${iln:-no} sync_interflush line(s)"
fi
# A pass-end flush that leaves a kept chain modified fails its pass rather
# than letting the pass verify the copy in memory; only the control's
# order leaves one. Under the knob the census read is the interposed
# pass's own, over the chains it kept.
if [ "$VETO_HOOK" != 0 ]; then
	hb=$(val veto-hook-before); hp=$(val veto-hook-prune)
	# The veto mask's bit, read from a prune line.
	vbit() { v=$(printf '%s\n' "$1" | sed -n 's/.* veto \([0-9a-f][0-9a-f]*\) .*/\1/p'); [ -n "$v" ] && [ $(( 0x$v & $2 )) != 0 ]; }
	unpruned() { case $1 in *" unpruned veto "*) return 0 ;; esac; return 1; }
	# Without a generation before the hook a leg's absence reads unpruned
	# too, so nothing below could fail.
	case $hb in *" last 0000000000000000"|none|"")
		cnr="${cnr:+$cnr; }no generation stood before hook $VETO_HOOK: ${hb:-none}" ;; esac
	[ "$(val veto-hook-left)" = 0 ] && [ "$(val veto-hook-lines)" = 1 ]; check "sync_veto_hook $VETO_HOOK is spent once" $? "knob left $(val veto-hook-left), $(val veto-hook-lines) hook line(s): $(val veto-hook-line)"
	# Hook 1's writer is held across the capture, so the capture must
	# fall inside the hold; hook 2's needs only a pass begun inside it,
	# since that pass's sync may wait the hold out.
	case $VETO_HOOK in
	1)	h=$(val veto-hook-held)
		[ "${h:-0}" -ge 1 ] 2>/dev/null || cnr="${cnr:+$cnr; }no capture inside the writer's hold" ;;
	2)	h=$(val veto-hook-begun)
		[ "${h:-0}" -ge 1 ] 2>/dev/null || cnr="${cnr:+$cnr; }no pass began inside the writer's hold" ;;
	esac
	case $VETO_HOOK in
	1)	case $hp in *" eligible veto 0000 "*) r=0 ;; *) r=1 ;; esac
		check "a writer held before its inode's modify moves no leg" $r "$hp" ;;
	3)	vbit "$hp" 0x10 && unpruned "$hp"; check "the queue leg refuses a capture with an inode queued after the sync" $? "$hp" ;;
	4)	vbit "$hp" 0x20 && unpruned "$hp"; check "the count leg refuses a capture with a chain left modified" $? "$hp" ;;
	5)	ln=$(val veto-latch | awk '{print $1}'); lk=$(val veto-latch | awk '{print $2}'); lf=$(val veto-latch | awk '{print $3}')
		[ "${lf:-0}" -ge 1 ] 2>/dev/null && [ "$lf" -le 2 ] && [ $(( ln - lf + 1 )) = "$lk" ]
		check "the latch refuses from the hook's flush to the run's end" $? "${ln:-no} capture(s) from the hook, ${lk:-no} latched, the first ${lf:-none}" ;;
	6)	vbit "$hp" 0x80 && unpruned "$hp" && [ "$(val veto-hook-stale)" = 1 ]
		check "the slot leg refuses a copy of a slot no flush refreshed" $? "$hp, $(val veto-hook-stale) stale copy print(s) in its capture" ;;
	7)	case $hp in *" last 0000000000000000") r=0 ;; *) r=1 ;; esac
		check "the guard drops the generation when the source slot is attached again" $r "$hp" ;;
	esac
	echo "  raw   veto hook $VETO_HOOK: before $hb; hooked $hp; next $(val veto-hook-next); inside a hold $(val veto-hook-held) capture(s), $(val veto-hook-begun) pass(es) begun, first prune line $(val veto-hook-after-release) s after the release"
fi
# sync_prune is an unsafe parameter until the periodic unpruned round
# exists: setting it taints the kernel, and leaving it unset must not.
[ "$(val prune-taint)" = "$PV" ]; check "sync_prune taints the kernel when set, and only then" $? "H2_PRUNE $PRUNE, $(val prune-taint) taint line(s)"
# Phase 3d (H2_LIVE_HOLD=1): the live deferral does not wait for an inode
# the frontend holds with the slave's chain locked. Premises: the hold
# was reached, and the create was started inside it.
if [ "$LIVEHOLD" = 1 ]; then
	a=$(val livehold-reached); b=$(val livehold-create-inside)
	if ! [ "${a:-0}" -ge 1 ] 2>/dev/null; then
		cnr="${cnr:+$cnr; }live hold: no live pass reached set/'s deferral (${a:-none} hold line(s))"
	elif [ "${b:-0}" != 1 ]; then
		cnr="${cnr:+$cnr; }live hold: the create was not started inside the hold (${b:-none})"
	else
		set -- $(val livehold-create); lrc=${1:-none}; lend=${2:-none}; lw=${3:-none}
		[ "$lrc" = 0 ] && [ "$lend" = 1 ]; check "live hold: a create in the held directory completes once the hold ends" $? "status $lrc, hold ended at its return $lend, $lw half-second(s) after the hold began"
		set -- $(val livehold-after); ll=${1:-none}; lc=${2:-none}
		[ "${ll:-0}" -ge 1 ] 2>/dev/null; check "live hold: the pass leaves the held inode for the next pass and does not wait for it" $? "$ll deferral(s) left"
		[ "$lc" = 1 ]; check "live hold: a later live pass stamps the slave's root equal to the master's" $? "converged $lc"
	fi
fi
# Phase 3c, the audit (H2_AUDIT). clean: the K-th pass after the target
# was taken audits once its pruned rounds verify, finds nothing, and
# deletes the target. alter: the inode destroyed on the slave inside a
# pruned range is the audit's difference, which disables pruning for the
# passes after it, and the audited pass's own unpruned rounds put the
# inode back. raise: the inode modified on the slave at a fresh tid is
# kept as newer by the audit round, which reads clean and disables
# nothing. void: a create through CL inside the audit's hold voids the
# audit and disables nothing. early: the same create after the pass's
# snapshot and before its first pruned round voids it too, the window
# opening at the snapshot.
if [ "$AUDIT" != 0 ]; then
	set -- $(val audit-counts); apv=${1:-x}; ac=${2:-x}; avo=${3:-x}; au=${4:-x}; am=${5:-x}; aoff=${6:-x}; adn=${7:-x}
	set -- $(val audit-after); acl=${1:-none}; aml=${2:-none}
	set -- $(val audit-destroyed); adk=${1:-none}; ade=${2:-none}; adel=${3:-none}
	aheld=$(val audit-alter-held)
	set -- $(val audit-void-touch); atc=${1:-none}; atin=${2:-none}
	aev=$(val audit-early-verdict)
	set -- $(val audit-newer-act); ank=${1:-none}; anv=${2:-none}; anr=${3:-none}; ana=${4:-none}
	set -- $(val audit-raised); ark=${1:-none}; are=${2:-none}; arn=${3:-none}; arel=${4:-none}
	alv=$(val audit-tgt-listed); amp=$(val audit-missed-param); ar=$(val audit-restored)
	ad="$(val audit-passes) pass(es), $apv pruned verification(s) kept, clean $ac after ${acl}, void $avo, unread $au, missed $am after ${aml}, disabled after it $aoff, sync_prune_missed ${amp:-unread}, target listed at the verdict ${alv:-unread}"
	case $AUDIT in
	clean)
		if ! [ "$apv" -ge 1 ] 2>/dev/null; then
			# A phase the capture vetoed throughout prunes nothing and
			# so audits nothing, which is not the audit's reading.
			cnr="${cnr:+$cnr; }no pass of the audit phase pruned: $apv pruned verification(s)"
		else
		[ "$ac" -ge 1 ] 2>/dev/null && [ "$avo" = 0 ] && [ "$au" = 0 ] && [ "$am" = 0 ] && [ "${amp:-x}" = 0 ] && [ "$acl" = $((PRUNEK - 1)) ] && [ "${alv:-x}" = 0 ]
		check "audit: the pass after K - 1 pruned verifications audits, finds nothing the pruned rounds skipped, and deletes the target" $? "$ad"
		fi ;;
	alter)
		if [ "$ALTERHELD" = 1 ] && [ "${aheld:-none}" != 1 ]; then
			cnr="${cnr:+$cnr; }the alter was not set to take a held inode (sync_prune_alter_held ${aheld:-unread})"
		elif [ "$adn" != 0 ] || [ "$adk" = none ] || [ "$ade" != 0 ]; then
			cnr="${cnr:+$cnr; }the alter destroyed nothing: inode ${adk}, error ${ade}, $adn range(s) with none"
		elif ! [ "$adel" -ge 1 ] 2>/dev/null; then
			# as for raise: a pass vetoed after the destroy reads as
			# the noaudit control does
			cnr="${cnr:+$cnr; }no pass after the destroy was eligible to prune: inode ${adk}, eligible ${adel}"
		else
			[ "$am" -ge 1 ] 2>/dev/null && [ "${amp:-x}" = 1 ] && [ "$aoff" -ge 1 ] 2>/dev/null && [ "${alv:-x}" = 0 ] && [ "${ar:-x}" = 1 ]
			check "audit: an inode destroyed on the slave inside a pruned range is the audit's difference, pruning is disabled after it, and the inode is back" $? "$ad; inode $adk on the slave's CL ${ar:-unread} time(s)"
		fi ;;
	raise)
		if [ "$ark" = none ] || [ "$are" != 0 ]; then
			cnr="${cnr:+$cnr; }the alter raised nothing: inode ${ark}, error ${are}"
		elif ! [ "$arel" -ge 1 ] 2>/dev/null; then
			# A pass the capture vetoes neither prunes nor audits, which
			# would read as a raise the rounds never got past.
			cnr="${cnr:+$cnr; }no pass after the raise was eligible to prune: inode ${ark}, eligible ${arel}"
		else
			[ "$ac" -ge 1 ] 2>/dev/null && [ "$am" = 0 ] && [ "$avo" = 0 ] && [ "${amp:-x}" = 0 ] && [ "$arn" -ge 1 ] 2>/dev/null
			check "audit: an inode the slave holds newer than the snapshot inside a pruned range is kept, and the audit reads it clean and disables nothing" $? "$ad; inode $ark raised, the first clean audit after it kept $arn newer, $arel eligible pass(es) after it"
		fi
		# The unpruned pass after the phase: its round 1 kept the raised
		# inode newer and acted, which a verdict of verified in 2 rounds
		# or more, or newer with acts, shows; verified in 1 round means
		# round 1 acted on nothing, and the round loop was not exercised.
		an="unpruned pass after the phase: kept the raised inode newer ${ank}, verdict ${anv}, rounds ${anr}, acted ${ana}"
		if [ "$ank" != 1 ]; then
			cnr="${cnr:+$cnr; }the $an"
		elif [ "$anv" = verified ] && [ "$anr" -ge 2 ] 2>/dev/null; then
			check "audit: a round that keeps a key newer and acts does not end the pass, which verifies in a later round" 0 "$an"
		elif [ "$anv" = newer ] && [ "$ana" -ge 1 ] 2>/dev/null; then
			check "audit: a round that keeps a key newer and acts does not end the pass, which verifies in a later round" 1 "$an"
		else
			cnr="${cnr:+$cnr; }the $an"
		fi ;;
	space)
		# A reading, not a pass or fail: the held space against a
		# quarter of the reserve, which R3's rule for sync_prune_k's
		# default reads at K 4, 12 and 48.
		set -- $(val audit-space); al=$(val audit-allocator); chn=$(val audit-churn)
		if [ "${1:-none}" = none ] || [ -z "$al" ]; then
			cnr="${cnr:+$cnr; }space: the held space was not read (audit-space ${1:-none}, allocator ${al:-unread})"
		elif [ "$AUDITCHURN" != 0 ] && [ "${chn:-none}" != "$AUDITCHURN $AUDITCHURN" ]; then
			cnr="${cnr:+$cnr; }space: the churn's $AUDITCHURN files were not written before the phase (audit-churn ${chn:-none})"
		else
			echo "  raw   space K $PRUNEK churn $AUDITCHURN: target kept by $1 pruned verification(s) holds $2 byte(s) in $3 block(s); allocator $al, a quarter of the reserve $(( al / 80 )) byte(s)"
			[ "$ac" -ge 1 ] 2>/dev/null && [ "$am" = 0 ] && [ "$avo" = 0 ] && [ "$au" = 0 ]
			check "space: the target outlives K - 1 pruned verifications and the audit after them finds nothing" $? "$ad; held $2 byte(s) after $1"
		fi ;;
	void|early)
		if [ "$atc" != 0 ] || [ "$atin" != 1 ]; then
			cnr="${cnr:+$cnr; }the write was not made inside the $AUDIT hold: status ${atc}, inside ${atin}"
		elif [ "$AUDIT" = early ] && { [ "$adk" = none ] || [ "$ade" != 0 ]; }; then
			cnr="${cnr:+$cnr; }the alter destroyed nothing ahead of the early hold: inode ${adk}, error ${ade}"
		elif [ "$AUDIT" = early ] && [ "${aev:-none}" != void ] && [ "${aev:-none}" != missed ]; then
			# clean: the audit read no difference, so the alter's
			# inode was not in its range; none: the pass ended
			# without its audit. Neither reaches the window.
			cnr="${cnr:+$cnr; }the pass the unlink was made in did not audit a difference: verdict ${aev:-unread}, alter inode ${adk}"
		else
			[ "$avo" -ge 1 ] 2>/dev/null && [ "$am" = 0 ] && [ "${amp:-x}" = 0 ]
			s=$?	# before the branch below, whose test would replace it
			if [ "$AUDIT" = early ]; then
				check "audit: an unlink through the cluster PFS after the pass's snapshot and before its first pruned round voids the audit of a difference it did not make, which disables nothing" $s "$ad; alter inode $adk, verdict of the unlink's pass $aev"
			else
				check "audit: a create through the cluster PFS inside the audit's window voids the audit, which disables nothing" $s "$ad"
			fi
		fi ;;
	esac
fi
# Phase 3b under HOOKBULK: the skip fired in the two passes after the hook
# (else the reading is void), and the slave's media holds what the
# master's does of the phase's files. The master's reading is the reader's
# premise; the slave short of it fails, a reader that is not current
# included, since that direction is investigated and not passed.
if [ "$HOOKBULK" != 0 ]; then
	[ "$(val hook-bulk-nofront)" = 1 ] || cnr="${cnr:+$cnr; }the frontend was not kept off the slave for the phase (sync_slave_nofront $(val hook-bulk-nofront))"
	set -- $(val hook-bulk-gen)
	[ "${2:-none}" = eligible_verified ] || cnr="${cnr:+$cnr; }no pass begun after the bulk read eligible and verified (${2:-none} after ${1:-no} tries)"
	[ "$(val hook-bulk-idle)" -lt 60 ] 2>/dev/null || cnr="${cnr:+$cnr; }no idle line read the two roots equal within 60 s of the generation, before the hook ($(val hook-bulk-idle))"
	set -- $(val hook-bulk-ranges); hf=${1:-0}; hs=${2:-0}; hn=${3:-0}
	[ "$hf" -ge 1 ] 2>/dev/null || cnr="${cnr:+$cnr; }the skip did not fire in the passes after the hook: fed ${1:-none}, skipped ${2:-none}, ${3:-no} ranges line(s), $(val hook-bulk-pruning) pruning line(s)"
	set -- $(val hook-bulk-media-vdb); mb=${2:-0}; mw=${3:-none}; mv=${4:-none}; md=${5:-none}
	set -- $(val hook-bulk-media-vdc); sb=${2:-0}; sw=${3:-none}; sv=${4:-none}; sd=${5:-none}
	ww=none; [ "$VETO_HOOK" = 1 ] || [ "$VETO_HOOK" = 2 ] && ww=any
	if [ "$mb" != "$HOOKBULK" ] || [ "$mv" = none ] || [ "$md" = none ] || { [ "$ww" = any ] && [ "$mw" = none ]; }; then
		cnr="${cnr:+$cnr; }the master's media does not hold the phase's files: $mb of $HOOKBULK bulk, w0 $mw, vh0 $mv $md"
	fi
	[ "$sb" = "$mb" ] && [ "$sw" = "$mw" ] && [ "$sv" = "$mv" ] && [ "$sd" = "$md" ]
	check "with the skip on, the slave holds the hooked pass's change and the held writer's file as the master does" $? "master: $mb bulk, w0 $mw, vh0 $mv $md; slave: $sb bulk, w0 $sw, vh0 $sv $sd"
	echo "  raw   hook bulk: tries and generation pass $(val hook-bulk-gen), roots equal after $(val hook-bulk-idle) s; passes after the hook fed $hf skipped $hs over $hn ranges line(s), $(val hook-bulk-pruning) pruning line(s); next pass ended $(val hook-bulk-next-end-seconds) s after its prune line"
fi
m=$(val kept-left-modified); b=$(val interflush-left)
if [ "$INTERFLUSH" = 2 ]; then
	[ "${b:-0}" -ge 1 ] 2>/dev/null; check "the pass-end flush fails the pass that left its copy unwritten" $? "${b:-no census} chain(s) in the interposed pass, ${m:-no} line(s) in the run"
elif [ "$INTERFLUSH" = 1 ]; then
	[ "${b:-1}" = 0 ] && [ "${m:-1}" = 0 ]; check "no pass-end flush leaves a kept chain modified, the interposed pass's included" $? "${b:-no census} chain(s) in the interposed pass, ${m:-no reading} line(s) in the run"
else
	[ "${m:-1}" = 0 ]; check "no pass-end flush leaves a kept chain modified" $? "${m:-no reading} line(s)"
fi
s=$(val scrapped); n=$(val scrap-summaries); [ "${s:-1}" = 0 ] && [ "${n:-0}" -ge 1 ] 2>/dev/null; check "nothing the thread copied is scrapped unwritten" $? "${s:-none} chains scrapped, ${n:-no} teardown summaries"
grep -q '^rmmod ok' "$W/out"; check "the module unloads" $? "$(grep -c '^rmmod ok' "$W/out") of 1"
if [ "$want_asan" = y ]; then
	[ "${have_asan:-0}" -gt 0 ] 2>/dev/null
	check "the module carries the instrumentation its kernel tree configures" $? "${have_asan:-0} __asan and ${have_ubsan:-0} __ubsan import(s), so a KASAN report can be emitted"
else
	[ "${have_asan:-0}" = 0 ] 2>/dev/null
	check "the module carries no instrumentation, its kernel tree configuring none" $? "${have_asan:-0} __asan import(s); the KASAN and UBSAN patterns below cannot report on this kernel, and say nothing here"
fi
k=$(val kernel-warnings); [ "${k:-1}" = 0 ]; check "no kernel warning, lockdep, KASAN or UBSAN report" $? "${k:-none}"
g=$(val gpu-warnings); [ "${g:-0}" = 0 ] || echo "  note  the guest's GPU warned $g time(s) (drivers/gpu/drm/), counted apart from the port's"
# A scan that refused is not an empty report. An earlier control run can
# switch kmemleak off, after which it reports nothing and stays off until a
# reboot, so a refusal fails here rather than reading as a clean scan. A
# kernel built without kmemleak has no file to write and fails the same
# way, which is right for the two kernels this runs on, both built with
# it. No value at all means the guest stopped before this point.
c=$(grep -o kmemleak-cleared "$W/out" | wc -l); l=$(val kmemleak); m=$(nval kmemleak); u=$(val kmemleak-unloaded); n=$(nval kmemleak-unloaded); r=$(nval kmemleak-unloaded-range)	# counted by occurrence, so a second marker glued to a line or beside the first on one line is a second clear
case "$l" in
0) [ "$c" = $((1 + ${H2_CRASH:-0})) ] && [ "$m" = 1 ] && [ "$n" = 1 ] && [ "$r" = 1 ] && [ "${u:-1}" = 0 ]; check "kmemleak reports nothing of hammer2's" $? "cleared $c time(s), $l printed $m time(s), after the unload ${u:-unread}, printed $n time(s) after $r range line(s)" ;;
unusable) if [ "$want_kmemleak" = n ]; then echo "  note  the kernel tree configures no kmemleak, so this run takes no leak reading"; else check "kmemleak is usable, so a leak would be reported" 1 "the scan refused; an earlier control run switched it off and only a reboot turns it back on"; fi ;;
"") check "kmemleak was read before the unload" 1 "no reading before the unload, $n after it with $r range line(s)" ;;
*) check "kmemleak reports nothing of hammer2's" 1 "$l" ;;
esac

for img in "$MASTER" "$SLAVE"; do
	# The status is captured before anything else runs. Written as
	# check "... $(basename "$img")" $? "exit $?" the substitution in the
	# same command replaced the status with its own, so both fsck checks
	# read 0 and passed whatever fsck did.
	b=$(basename "$img")
	"$FSCK" "$img" > "$W/fsck.$b" 2>&1
	s=$?
	check "fsck_hammer2 $b" $s "exit $s"
	COLUMNS=4096 "$FSCK" -b "$img" < /dev/null > "$W/fsck-best.$b" 2>&1
done
# The totals come from the best zone alone, fsck -b, whose last running total
# is that zone's. The walk above covers all four headers, and an older one
# still holds the tree a pass's snapshot was in. MEASURED 2026-10-27: a tree
# run with no write after its last pass left zone 3 at twice the inodes of
# the best zone, which matched the slave.
#
# fsck cuts each running total to the width of a terminal on its stdout,
# stderr or stdin, else to $COLUMNS, else to 80, so stdin is taken off a
# terminal for $COLUMNS to count. At 80 a million-file tree's totals lost their closing
# parenthesis, and a pattern matching complete totals anywhere in the file
# took the last one that still fit, 100092 inodes of 1001005, and passed on
# a tenth of the walk. The width is set wide, and the last total is taken
# whole or not at all, so a cut one reads as no total and fails.
last() { tr '\r' '\n' < "$1" | grep 'blockref (' | tail -1 | grep -o '([0-9]* inode, [0-9]* indirect, [0-9]* data, [0-9]* dirent)'; }
m=$(last "$W/fsck-best.cluster-master.img" | sed 's/ [0-9]* indirect,//')
v=$(last "$W/fsck-best.cluster-slave.img" | sed 's/ [0-9]* indirect,//')
[ -n "$m" ] && [ "$m" = "$v" ]; check "the slave holds what the master holds" $? "master $m, slave $v; indirect blocks are left out, the slave's being built in insertion order"

# The fingerprint of the cluster's PFS, from the line naming it to the
# line closing it. Inode check codes are left out: they cover timestamps
# and transaction ids, which a slave does not share with its master.
fingerprint "$MASTER" > "$W/fp.master"
fingerprint "$SLAVE" > "$W/fp.slave"
nm=$(grep -c ' FILE$' "$W/fp.master"); ns=$(grep -c ' FILE$' "$W/fp.slave")
nd=$(grep -c '^data ' "$W/fp.master")
# The interruption phase leaves its large directory on both volumes, so the
# fingerprint's expected count is the set's 40, bigdir's NBIG, bigdir2's NBIG2 and
# the marked set's 20 (20 made, 10 deleted and 10 new during the pass).
want_files=$((40 + NBIG + NBIG2 + 20)); [ "$TREE" = 0 ] || want_files=$TREE
[ "$CHG" = delete ] && want_files=$((TREE - PASS_CHANGES))
[ "$nm" = "$want_files" ] && [ "$nd" -gt 0 ]; check "the master's PFS holds the $want_files files, by its own media" $? "$nm file entries, $nd data blocks"
cmp -s "$W/fp.master" "$W/fp.slave"; check "the slave's PFS matches the master's entry for entry and block for block" $? "$ns file entries; $(diff "$W/fp.master" "$W/fp.slave" | grep -c '^[<>]') lines differ of $(wc -l < "$W/fp.master")"
# A snapshot copies its element's root from pfs_iroot_blocksets[], a slot
# a flush must refresh; one that copied a slot older than the root's last
# flush names blocks the element has since replaced. Read on every
# snapshot the thread takes: one when the snapshot pass is on, and every
# target taken with its own print, so a print that stopped matching cannot
# pass and neither a source print nor an errored target's can stand in for
# a taken target's.
be=$(val snap-blockset-equal); bs=$(val snap-blockset-stale); bw=0; [ "$H2SNAP" = 1 ] && bw=1
# H2_VETO_HOOK=6 makes one copy stale on purpose, inside its capture;
# that one is its check's, and any other still fails this one.
[ "$VETO_HOOK" = 6 ] && [ -n "$bs" ] && bs=$(( bs - $(val veto-hook-stale) ))
tt=$(val snap-target-taken); tp=$(val snap-target-prints)
[ "${bs:-1}" = 0 ] && [ $(( ${be:-0} + ${bs:-0} )) -ge $bw ] && [ "${tp:-0}" = "${tt:-1}" ]; check "every snapshot copies its element's root as last flushed" $? "equal ${be:-unread}, stale ${bs:-unread}, targets taken ${tt:-unread}, ${tp:-unread} of them with their own print"
# The thread's per-pass snapshot must be gone from both devices after a clean
# unmount; one left is a PFS root the fingerprint's walk counts. MEASURED
# 2026-10-18: the final unmount held hammer2_mntlk while the thread's delete
# tried for it, and CL.h2sync-src stayed on the master, read first as the
# volume holding twice the inodes of its PFS.
sm=$(cat "$W/snaps.$(basename "$MASTER")" 2>/dev/null); ss=$(cat "$W/snaps.$(basename "$SLAVE")" 2>/dev/null)
th=$(val snap-tgt-held)
[ "${sm:-1}" = 0 ] && [ "${ss:-1}" = "${th:-0}" ]; check "no synchronization snapshot is left on either device but a target the last, pruned, verification keeps" $? "master ${sm:-unread}, slave ${ss:-unread} .h2sync-* PFS root(s), ${th:-unread} kept by the last verification"
# A fingerprint difference is only attributable while the run's images exist:
# they are recreated at the start of every run, so the next run destroys the
# evidence this one produced. MEASURED 2026-10-15: a run differed by 4 lines
# with nothing scrapped and its images were overwritten before the media could
# be read, which left the direction of the shortfall unread. A run that differs
# keeps both images beside its kernel log.
ndiff=$(diff "$W/fp.master" "$W/fp.slave" | grep -c '^[<>]')
if [ "${ndiff:-0}" != 0 ]; then
	stamp=$(date +%Y%m%d-%H%M%S)
	cp "$MASTER" "$FIXDIR/cluster-diff-master-$stamp.img" 2>/dev/null
	cp "$SLAVE" "$FIXDIR/cluster-diff-slave-$stamp.img" 2>/dev/null
	diff "$W/fp.master" "$W/fp.slave" > "$FIXDIR/cluster-diff-fp-$stamp.txt" 2>/dev/null
	# The direction is the first thing a differing run is read for, and the two
	# counts are not in the check's message. `diff master slave` marks a line
	# only the MASTER holds with `<` and one only the SLAVE holds with `>`, so
	# the two counts say which side is short without opening the media.
	# MEASURED 2026-10-15: a differing run's direction had to be inferred from
	# the inode totals because the counts were not printed and its images were
	# gone by then.
	monly=$(diff "$W/fp.master" "$W/fp.slave" | grep -c '^<')
	snly=$(diff "$W/fp.master" "$W/fp.slave" | grep -c '^>')
	echo "  diff  $monly line(s) only on the master, $snly only on the slave, of $(wc -l < "$W/fp.master")"
	echo "  kept  the differing run's images and fingerprint beside the kernel log as cluster-diff-*-$stamp.*"
fi

echo "cluster: $checks check(s), $fail failed"
# A reading that did not run is said beside a failure too, which would
# otherwise hide it (trial 5's early arm: a failed count hid its void).
[ "$fail" = 0 ] || { [ -z "$cnr" ] || echo "  void  $cnr"; exit 1; }
# A failure above is a finding whether or not a reading was exercised;
# with none, a reading that exercised nothing is no pass.
[ -z "$cnr" ] || { echo "cluster: COULD-NOT-RUN: $cnr" >&2; exit 2; }
exit 0

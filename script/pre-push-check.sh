#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Run locally what CI runs, before the push rather than after it.
#
# This exists because CI was being used as a compiler: one push per
# question, each answer arriving as a failure notification on someone
# else's phone. Twenty-six such runs between 2026-08-29 and 2026-09-03,
# and two more on 2026-09-04 when a pin move was pushed without running
# the gate selftests, which CI runs as a step of its own.
#
# It sits under script/ so a clone gets it, since .git/hooks is never
# versioned, and is deliberately not named test-*.sh: the gates are
# run individually on purpose and CI enumerates them by that glob, so a
# runner named like one would be picked up as a gate itself and would
# also invite reading one exit status for many questions. This is local
# hygiene, not a gate. Install it with
#
#     ln -sf ../../script/pre-push-check.sh .git/hooks/pre-push
#
# H2_SKIP_PREPUSH=1 git push  skips it, for a push that is deliberately
# ahead of a green tree. Exit 2 from a gate is COULD-NOT-RUN and is a
# warning here exactly as it is in CI, never a pass and never a failure.
#
# A budget bounds the whole run, because a gate that outlives the window
# the remote keeps an idle connection open kills the push before it sends
# anything, with no gate having failed. No gate run here waits on a guest
# (the fleet gates are skipped, below); the build, the gates and their
# selftests took 176 s together on 2026-11-01, under the budget on a
# healthy tree.
# H2_PREPUSH_BUDGET=<seconds> raises it for a run that means to wait.
set -u

[ "${H2_SKIP_PREPUSH:-0}" = "1" ] && exit 0

root=$(git rev-parse --show-toplevel) || exit 1
cd "$root" || exit 1

rc=0
warned=0

budget=${H2_PREPUSH_BUDGET:-400}
case $budget in
''|*[!0-9]*) echo "pre-push: H2_PREPUSH_BUDGET is not a number" >&2; exit 1 ;;
esac
began=$(date +%s)

# Run one gate under the remaining budget. Past it the gate is reported
# rather than run, so a wedged guest cannot hold the push open: the state
# of the tree is not the question at that point, only the machine's.
run_gate() {
	gate=$1
	shift
	now=$(date +%s)
	left=$((budget - (now - began)))
	if [ "$left" -le 0 ]; then
		warned=$((warned + 1))
		printf 'pre-push: COULD-NOT-RUN %s\n' "$gate" >&2
		printf '          the %ss budget elapsed, so this gate was not run;\n' "$budget" >&2
		printf '          run it by hand, or raise H2_PREPUSH_BUDGET\n' >&2
		return 0
	fi
	out=$(timeout "$left" bash "$gate" "$@" 2>&1)
	s=$?
	if [ "$s" -eq 124 ]; then
		warned=$((warned + 1))
		printf 'pre-push: COULD-NOT-RUN %s\n' "$gate" >&2
		printf '          it did not finish in the %ss left of the budget\n' "$left" >&2
		return 0
	fi
	case "$s" in
	0) ;;
	2)
		warned=$((warned + 1))
		printf 'pre-push: COULD-NOT-RUN %s\n' "$gate" >&2
		why=$(printf '%s\n' "$out" | command grep -i 'COULD-NOT-RUN' |
		    command sed 's/^[^:]*: *COULD-NOT-RUN: *//' | head -3)
		if [ -n "$why" ]; then
			printf '%s\n' "$why" | command sed 's/^/          /' >&2
		else
			echo "          the gate gave no reason" >&2
		fi
		;;
	*)
		rc=1
		printf 'pre-push: FAILED %s\n' "$gate" >&2
		printf '%s\n' "$out" | tail -12 >&2
		keep=".git/pre-push-failed-$(basename "$gate" .sh).log"
		printf '%s\n' "$out" > "$keep"
		printf 'pre-push: full output kept in %s\n' "$keep" >&2
		;;
	esac
	return 0
}

# The style gate needs the checker the baseline was produced with, or it
# reports COULD-NOT-RUN rather than attributing a moved deviation set to
# this code. That is right of the gate and wrong for a pre-push check:
# without it a real style regression warns instead of blocking. CI solves
# this by fetching the pinned checker; do the same, once, and cache it by
# the sha the baseline records so the cache cannot go stale silently.
if [ -z "${CHECKPATCH:-}" ]; then
	bsha=$(sed -n 's/^# sha256 //p' doc/checkpatch-baseline.txt | head -1)
	bref=$(sed -n '1s/.*linux \(v[0-9][^ ]*\).*/\1/p' doc/checkpatch-baseline.txt)
	cache=${XDG_CACHE_HOME:-$HOME/.cache}/linux_hammer2
	cp_cached=$cache/checkpatch-$bsha.pl
	if [ -n "$bsha" ] && [ ! -f "$cp_cached" ] && [ -n "$bref" ]; then
		mkdir -p "$cache"
		curl -sSfL -o "$cp_cached.tmp" \
		    "https://raw.githubusercontent.com/torvalds/linux/$bref/scripts/checkpatch.pl" \
		    2>/dev/null &&
		    [ "$(sha256sum "$cp_cached.tmp" | cut -d' ' -f1)" = "$bsha" ] &&
		    mv "$cp_cached.tmp" "$cp_cached"
		rm -f "$cp_cached.tmp"
	fi
	if [ -f "$cp_cached" ]; then
		CHECKPATCH=$cp_cached
		export CHECKPATCH
	else
		echo "pre-push: no checker matching the baseline; the style gate" >&2
		echo "          will report COULD-NOT-RUN and prove nothing" >&2
	fi
fi

# The kernel tree the fleet gates build against. Without one they fall back
# to the host's headers, which on this machine is below the floor, so the
# two gates that actually build the module and boot it reported
# COULD-NOT-RUN on every push and were covered only by a hand run. KDIR is
# only set when the caller has not set it and the tree of record is where
# the testing document says it is, so a machine without it behaves as
# before rather than failing for a new reason.
# The guest carries three builds of that kernel and the gates refuse a
# module whose vermagic is not the one running, so the tree is chosen by
# asking the guest which it booted: a guest on the KASAN build reported
# both fleet gates COULD-NOT-RUN on two pushes while the rc5 tree sat
# first in the list, and a guest on the release build met the same
# fallthrough. A guest that does not answer in three seconds
# leaves the list to decide, as before.
# The trees are named by KERNEL_REF, read where it is pinned.
ref=$(sed -n 's/^KERNEL_REF=//p' script/test-syntax.sh)
if [ -z "${KDIR:-}" ]; then
	rel=$(timeout 3 ssh -o ConnectTimeout=2 -o BatchMode=yes \
		"${H2_GUEST_SSH:-root@192.168.122.16}" uname -r 2>/dev/null)
	case "$rel" in
	*-kasan-tls) d="$HOME/Projects/systems/kernels/linux-$ref-kasan-tls"
		[ -d "$d" ] && { KDIR=$d; export KDIR; } ;;
	*-release-tls) d="$HOME/Projects/systems/kernels/linux-$ref-release-tls"
		[ -d "$d" ] && { KDIR=$d; export KDIR; } ;;
	*-tls) d="$HOME/Projects/systems/kernels/linux-$ref-tls"
		[ -d "$d" ] && { KDIR=$d; export KDIR; } ;;
	*-kasan) d="$HOME/Projects/systems/kernels/linux-$ref-kasan"
		[ -d "$d" ] && { KDIR=$d; export KDIR; } ;;
	*-release) d="$HOME/Projects/systems/kernels/linux-$ref-release"
		[ -d "$d" ] && { KDIR=$d; export KDIR; } ;;
	esac
fi
if [ -z "${KDIR:-}" ]; then
	for d in "$HOME/Projects/systems/kernels/linux-$ref"; do
		[ -d "$d" ] && { KDIR=$d; export KDIR; break; }
	done
fi

# The reason a COULD-NOT-RUN gate gives is kept: it was being dropped, so
# a harness defect that stopped a gate from running read exactly like a
# machine that was not available.
# A push checks the tree on this machine and needs no guest. The two fleet
# gates, test-enospc.sh and test-fixtures.sh, boot a guest, and a guest
# that was off or still held the module made them report COULD-NOT-RUN
# after their ssh wait on every push, holding the push past its caller's
# limit; they are run by hand before a push whose change they read, and
# their selftests below need no guest and still run here. They were also
# the only build of the module a push made, so the build is a step of its
# own, before any gate: build-check.sh against the tree chosen above,
# warning-clean or the push is refused. A clean build took 12 s on the
# maintainer's machine on 2026-11-01.
# The tree chosen above is the guest's, which is a -tls build today, and
# a module built only there can call into the handshake upcall where a
# kernel without it cannot link: f0a6443 shipped that way, green, and a
# hostile audit found it by building against the plain tree. So the plain
# tree of record is built too, when it is a different tree, and first, so
# the build left behind is the chosen tree's.
plain=$HOME/Projects/systems/kernels/linux-$ref
if [ -n "${KDIR:-}" ] && [ "$KDIR" != "$plain" ] && [ -f "$plain/Makefile" ]; then
	run_gate script/build-check.sh "$plain"
fi
if [ -n "${KDIR:-}" ]; then
	run_gate script/build-check.sh "$KDIR"
else
	warned=$((warned + 1))
	echo "pre-push: COULD-NOT-RUN script/build-check.sh" >&2
	echo "          no kernel of record tree was found to build against" >&2
fi

for g in script/test-*.sh; do
	case "$g" in
	*/test-enospc.sh|*/test-fixtures.sh) continue ;;
	esac
	run_gate "$g"
done

# The compile database is untracked, so no gate reads it, and clangd answers
# a symbol query about a file missing from it with no callers rather than an
# error: three files carried in one commit sat outside it for two hours and
# a caller search returned nothing where grep found three. The generator
# reads the .cmd files a module build leaves, and build-check.sh above is
# the build on this machine, so the database is remade here, where it can
# be no older than the module it describes. It is generated from a build
# with HAMMER2_LOCKDEBUG, a strict superset of the plain one (the guards
# have no #ifndef arm): from the plain build the index cannot see the
# 1,300 lines of debug knobs and holds, and a knob's caller reads as none.
if [ -n "${KDIR:-}" ] && ls src/sys/fs/hammer2/.*.cmd >/dev/null 2>&1; then
	{ make -s -j8 HAMMER2_LOCKDEBUG=1 >/dev/null 2>&1 &&
	    make -s compile_commands.json; } || \
		echo "pre-push: compile_commands.json was not regenerated" >&2
fi

# Anchored on the implementation and not on the name, the way CI does it:
# matching the bare flag picks up a gate that only MENTIONS --selftest in
# a comment. Every script, not only the gates: a fleet harness's selftest
# needs no guest, and one under script/test-*.sh alone went unrun. This
# file names the anchor in the line below, so it is the one excluded.
nself=0
for g in $(command grep -l '"${1:-}" = "--selftest"' script/*.sh); do
	[ "$g" = script/pre-push-check.sh ] && continue
	w0=$warned
	run_gate "$g" --selftest
	[ "$warned" = "$w0" ] && nself=$((nself + 1))
done

if [ "$rc" != 0 ]; then
	echo "pre-push: refusing the push. CI would report this." >&2
	echo "          H2_SKIP_PREPUSH=1 git push overrides deliberately." >&2
	exit 1
fi

printf 'pre-push: gates and %d selftest(s) pass, %d could not run\n' "$nself" "$warned" >&2
exit 0

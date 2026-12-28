#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# The changelog is the only place a version number is bound to
# a commit, and nothing read it until 2026-08-25.
#
# Two checks, different in kind.
#
# The first is a gate and fails. Every hash pinned in the table must resolve
# here, and its subject must still be the one the row describes. A rebase, a
# rewrite or a typo makes a row point at something else, and a row naming the
# wrong commit is worse than no row because it reads as checked.
#
# The second is a prompt and never fails: how many commits touching src/ or
# script/ have landed since the newest pinned hash. Nonzero is not a defect,
# it is the question "does one of these deserve a row", asked where somebody
# will read it. Forcing a row per commit would make the table meaningless,
# since a row is a judgment. Scoped to src/ and script/ so documentation
# commits do not nag.
#
# Exit 2 is COULD-NOT-RUN. Exit 1 is a failed assertion.
set -u
cd "$(dirname "$0")/.." || exit 2
command -v git >/dev/null 2>&1 || { echo "history: COULD-NOT-RUN: no git"; exit 2; }
git rev-parse --git-dir >/dev/null 2>&1 || { echo "history: COULD-NOT-RUN: not a repository"; exit 2; }

DOC=CHANGELOG.md
[ -f "$DOC" ] || { echo "history: COULD-NOT-RUN: no $DOC"; exit 2; }

rows=0; bad=0; newest=""; newest_depth=0; newest_ver=""
# A row is `| <version> | <date> | <text (`hash`)> | <verifier> |`. The hash
# is the last backticked 7-to-40 hex token on the line, because the text
# also backticks symbol names.
while IFS= read -r line; do
	# Three components is the discriminator. A released version is X.Y.Z
	# and pins a commit; a milestone is X.Y and pins nothing, having not
	# happened. Both open a table row with a number, so a two-component
	# match reports ten milestones as rows missing a hash.
	ver=$(printf '%s' "$line" | sed -n 's/^| \([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\) |.*/\1/p')
	[ -n "$ver" ] || continue
	h=$(printf '%s' "$line" | grep -o '`[0-9a-f]\{7,40\}`' | tail -1 | tr -d '`')
	if [ -z "$h" ]; then
		echo "  FAIL $ver: the row pins no commit hash"
		bad=$((bad+1)); rows=$((rows+1)); continue
	fi
	if ! git cat-file -e "$h^{commit}" 2>/dev/null; then
		echo "  FAIL $ver: $h does not resolve in this repository"
		bad=$((bad+1)); rows=$((rows+1)); continue
	fi
	# Resolving is not enough. A commit discarded by a reset stays in the
	# object store on the machine that wrote it and is absent everywhere
	# else, so a row pinning one passes here and fails in CI on the same
	# tree. That happened once, on a message rewritten to satisfy the
	# push hook. Reachability from HEAD is the property a reader of the
	# row actually needs, and it is what a fresh clone will see.
	if ! git merge-base --is-ancestor "$h" HEAD 2>/dev/null; then
		echo "  FAIL $ver: $h is not reachable from HEAD"
		bad=$((bad+1)); rows=$((rows+1)); continue
	fi
	subj=$(git log --format=%s -1 "$h")
	echo "  ok   $ver -> $h  $subj"
	vers="${vers:-}$ver
"
	# Newest by the graph, not by table order. A row inserted out of order,
	# or a table sorted descending later, would make the prompt below
	# measure from the wrong commit and report zero.
	d=$(git rev-list --count "$h")
	if [ "$d" -gt "${newest_depth:-0}" ]; then
		newest="$h"; newest_depth="$d"; newest_ver="$ver"
	fi
	rows=$((rows+1))
done < "$DOC"

# Assert the population. A parser that stops matching reports zero rows, and
# zero rows here is indistinguishable from a table with no defects.
[ "$rows" -gt 0 ] || {
	echo "history: FAIL: parsed no version rows from $DOC. Either the table" >&2
	echo "  lost its rows or this matcher stopped matching; an empty" >&2
	echo "  population passing is what this check exists to prevent." >&2
	exit 1; }

# The version numbers are a hand-maintained sequence. Every row above can
# resolve and match its subject while carrying its neighbour's number, which
# makes the older of the two unreachable by name in the one table a reader
# looks a version up in. Two rows were numbered 0.1.13 in a single edit before
# this check existed.
dups=$(printf '%s' "${vers:-}" | LC_ALL=C sort | uniq -d)
if [ -n "$dups" ]; then
	for v in $dups; do
		echo "  FAIL $v: more than one row carries this version"
		bad=$((bad+1))
	done
fi

# The table says newest first. A row put under its elder is read as the elder's
# predecessor, and 1.0.6 and 1.0.182 each stood there with every check above met.
for v in $(printf '%s' "${vers:-}" | awk -F. 'NF == 3 {
	if (n++ && ($1 > a || $1 == a && ($2 > b || $2 == b && $3 > c))) print
	a = $1 + 0; b = $2 + 0; c = $3 + 0 }'); do
	echo "  FAIL $v: its row stands under an older version's"
	bad=$((bad+1))
done

# Every commit hash a tracked document names must sit on HEAD's history,
# not only the ones the changelog pins. A replay that rewrites messages
# keeps every tree and moves every hash, and the verification record
# cited eight commits of such a replay for three weeks (`3fff7f1` where
# `30c92ab` is the commit on main, and seven more) with nothing reading
# them: each resolved on the machine that wrote it and in a fresh clone
# resolves to nothing. A token is 7 to 40 hex digits, digits alone
# included, since a hash can be all digits (`434bca4` pins a row); a token
# that is no commit object here, a decimal count, a module's sha256 or
# another repository's head (DragonFly's and Kusumi's are cited by hash),
# is left alone. That is the floor, and a fresh clone is its common case:
# a clone holds only what HEAD reaches, so there a moved hash reads as
# foreign and this check can fire only where the old objects still are,
# the machine that wrote them. The population is the tracked `.md` and
# `doc/*.txt`, less the two rewrite maps, whose left columns are moved
# hashes by design. The control rides the path the cited tokens take: a
# commit of HEAD's tree is written into a throwaway object directory and
# read beside the repository's through the alternates mechanism, its full
# id and a twelve-digit abbreviation are written on a line beside a
# digit-only token, that line is read with the documents by the one
# extraction, and its tokens go through the same classification,
# membership test and report in the same call as theirs, whose output
# must hold the control's FAIL line before that line is taken out and
# the rest counted; HEAD's own hash must not read as off. A reader over
# every ref would pass the control, since it is on no ref, and that is
# the control's floor, and a count rewritten by hand would pass it too,
# as would a filter keeping the sorted cited set by position, before
# the membership test or inside it, which the one control's random id
# passes or fails in proportion to where it sorts; the report is
# asserted to hold one FAIL per hash off the history, counted through
# the same membership test, so a filter inside it shrinks both. Which
# files the population holds is asserted, not controlled:
# it must hold a `.md` and a `doc/*.txt`, since the baseline, a
# `doc/*.txt`, named a moved hash while this check read the `.md` alone,
# and what the listing holds and it leaves out must be the two rewrite
# maps under doc/history by name; the file set narrowed in the listing's
# pathspec, inside the extraction or at its call is outside what a
# control on no ref can see.
hobj=$(mktemp -d) || exit 2
reach=$(mktemp) || { rm -rf "$hobj"; exit 2; }
objs=$(CDPATH= cd -P "$(git rev-parse --git-path objects)" && pwd)
GIT_OBJECT_DIRECTORY=$hobj GIT_ALTERNATE_OBJECT_DIRECTORIES=$objs
export GIT_OBJECT_DIRECTORY GIT_ALTERNATE_OBJECT_DIRECTORIES
hctl=$(GIT_AUTHOR_NAME=control GIT_AUTHOR_EMAIL=control@invalid GIT_COMMITTER_NAME=control \
	GIT_COMMITTER_EMAIL=control@invalid git commit-tree "HEAD^{tree}" </dev/null 2>/dev/null)
git rev-list HEAD > "$reach"
docs=$(git ls-files -- '*.md' 'doc/*.txt' | grep -v -e '-rewrite-commit-map\.txt$')
# what the listing holds and the population does not, by name: the two maps
printf '%s\n' "$docs" > "$hobj/docs"
hleft=$(git ls-files -- '*.md' 'doc/*.txt' | grep -v -x -F -f "$hobj/docs")
# A hash after a `-` or a `{` is part of a kept output's file name
# (`prepush-6a5b0476.out`).  The file keeps its name through a rewrite, so the
# hash in it is not a citation and is left out; the control holds one.
hist_tokens() {	# files as arguments; every hex token of 7 to 40 digits, once
	sed -E 's/[-{][0-9a-f]{7,40}\b/ /g' "$@" | grep -o -E '\b[0-9a-f]{7,40}\b' | LC_ALL=C sort -u
}
hist_commits() {	# tokens on stdin; the commit objects among them, as full ids, once
	git cat-file --batch-check 2>/dev/null | awk '$2 == "commit" { print $1 }' | LC_ALL=C sort -u
}
hist_off() {	# tokens on stdin; the commit objects among them not on HEAD's history
	hist_commits | grep -v -x -F -f "$reach"
}
hist_report() {	# two lines per oid in $1, the first a FAIL
	for h in $1; do
		echo "  FAIL $(git rev-parse --short=7 "$h") is a commit no branch at HEAD reaches: $(git log -1 --format=%s "$h")"
		echo "       cited in $(printf '%s\n' "$docs" | xargs grep -l -E "\b$(git rev-parse --short=7 "$h")" | tr '\n' ' ')"
	done
}
hist_done() { unset GIT_OBJECT_DIRECTORY GIT_ALTERNATE_OBJECT_DIRECTORIES; rm -rf "$hobj" "$reach"; }
[ -n "$hctl" ] || { echo "history: COULD-NOT-RUN: no control commit could be written"; hist_done; exit 2; }
[ -z "$(git rev-parse HEAD | hist_off)" ] || {
	echo "  FAIL control: HEAD read as off its own history." >&2
	hist_done; exit 1; }
hc12=$(git rev-parse --short=12 "$hctl")
printf 'control: %s cited beside 1234567 and %s here, run-abcdef7.out\n' "$hctl" "$hc12" > "$hobj/ctl.txt"
got=$(hist_tokens "$hobj/ctl.txt" | tr '\n' ' ')
case " $got " in
*" abcdef7 "*) echo "  FAIL control: a hash in a kept output's file name was read as cited." >&2; hist_done; exit 1 ;;
esac
for t in "$hctl" "$hc12" 1234567; do
	case " $got " in
	*" $t "*) ;;
	*) echo "  FAIL control: the extraction read '${got:-nothing}' from a line naming $t among three tokens," >&2
	   echo "  so this check cannot see a cited hash." >&2
	   hist_done; exit 1 ;;
	esac
done
[ "$(printf '%s\n' "$hleft" | grep -c .)" = 2 ] && [ "$(printf '%s\n' "$hleft" | grep -c -x -E 'doc/history/[0-9-]+-rewrite-commit-map\.txt')" = 2 ] || {
	echo "history: FAIL: the population leaves out '$(printf '%s' "$hleft" | tr '\n' ' ')', not the two rewrite maps under doc/history alone" >&2
	hist_done; exit 1; }
for p in '\.md$' '^doc/.*\.txt$'; do
	printf '%s\n' "$docs" | grep -q -e "$p" || {
		echo "history: FAIL: the population holds no file matching $p; the baseline is a doc/*.txt" >&2
		hist_done; exit 1; }
done
cited=$(hist_tokens $docs "$hobj/ctl.txt" | hist_commits)
ncited=$(($(printf '%s\n' "$cited" | grep -c .) - 1))
[ "$ncited" -gt 0 ] || {
	echo "history: FAIL: no tracked document names a commit of this repository," >&2
	echo "  so the reachability check above the changelog read nothing." >&2
	hist_done; exit 1; }
out=$(hist_report "$(printf '%s\n' "$cited" | hist_off)")
hcl="  FAIL $(git rev-parse --short=7 "$hctl") is a commit no branch at HEAD reaches: "
case "$out" in
*"$hcl"*) ;;
*) echo "  FAIL control: a commit on no branch, cited beside the documents, was not reported," >&2
   echo "  so this check cannot see a hash off the history." >&2
   hist_done; exit 1 ;;
esac
printf '%s\n' "$out" | awk -v l="$hcl" '$0 == l { skip = 1; next } skip { skip = 0; next } { print }'
[ "$(printf '%s\n' "$out" | grep -c '^  FAIL ')" = "$(printf '%s\n' "$cited" | hist_off | grep -c .)" ] || {
	echo "  FAIL control: the report holds $(printf '%s\n' "$out" | grep -c '^  FAIL ') FAIL line(s) for $(printf '%s\n' "$cited" | hist_off | grep -c .) hash(es) off the history." >&2
	hist_done; exit 1; }
b0=$bad; bad=$((bad + $(printf '%s\n' "$out" | grep -c '^  FAIL ')))
[ "$bad" -gt "$b0" ] || {
	echo "  FAIL control: the control's FAIL line was printed and not counted (still $bad)." >&2
	hist_done; exit 1; }
bad=$((bad - 1))
hist_done
echo "history: $ncited commit hash(es) named across tracked documents"

# The newest row is what the tree IS. A document stating the tree's current
# version and naming an older one describes the state before the milestone it
# sits above, and no gate read prose for truth: four such documents were found
# in two days (0.2.116, `8d2495a`, 0.2.130, and the roadmap and status opening
# after 0.9.25). This reads the subset that names a version in the form a state
# sentence uses, which is the part a grep can settle.
#
# CHANGELOG.md and doc/history/ are excluded deliberately: a row and a
# measurement record describe the version as it stood when they were written,
# which is their job. Only documents stating what the tree is now are read,
# and the exclusion is asserted below so a wrong glob cannot empty the check.
extract_ver() {
	grep -o -E '(tree|driver|port) (is|are) at [0-9]+\.[0-9]+\.[0-9]+' |
		sed -n 's/.* at //p'
}
state_files=$(git ls-files '*.md' | grep -v -e '^CHANGELOG\.md$' -e '^doc/history/')
[ -n "$state_files" ] || {
	echo "history: FAIL: no current-state document to read. Either every" >&2
	echo "  document was excluded or the glob stopped matching, and a check" >&2
	echo "  over an empty population passes without reading anything." >&2
	exit 1; }

# The control. A matcher that never fires reports clean on every document, so
# one stale sentence is fed through the same extractor every run and must come
# back. It sits where the subject executes: the same function over the same
# form of sentence the check above reads.
ctl=$(printf 'the tree is at 0.0.0\n' | extract_ver)
[ "$ctl" = "0.0.0" ] || {
	echo "  FAIL control: the extractor read '${ctl:-<empty>}' from a version" >&2
	echo "  sentence naming 0.0.0, so this check cannot see a stale one." >&2
	exit 1; }

found=0
for f in $state_files; do
	[ -f "$f" ] || continue
	for v in $(extract_ver < "$f" | LC_ALL=C sort -u); do
		found=$((found+1))
		if [ "$v" != "$newest_ver" ]; then
			echo "  FAIL $f: says the tree is at $v, and $newest_ver is the newest row"
			bad=$((bad+1))
		fi
	done
done
[ "$found" -gt 0 ] || {
	echo "history: FAIL: no document states the tree's version. The state" >&2
	echo "  sentence moved or was reworded, and a check that reads nothing" >&2
	echo "  must not be read as a check that found nothing wrong." >&2
	exit 1; }
echo "history: $found state sentence(s) name the newest row's version ($newest_ver)"

echo "history: $rows row(s), $bad bad"
[ "$bad" = 0 ] || exit 1

# The prompt. Never fails; see the header.
since=$(git rev-list --count "$newest"..HEAD -- src script 2>/dev/null || echo "?")
if [ "$since" = 0 ]; then
	echo "history: no deliverable commit since the newest row ($newest)"
else
	echo "history: $since commit(s) touching src/ or script/ since the newest"
	echo "  row ($newest). Not a failure - decide whether any deserves a row."
	git log --oneline "$newest"..HEAD -- src script | sed 's/^/    /'
fi

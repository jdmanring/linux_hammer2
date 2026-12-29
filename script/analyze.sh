#!/bin/bash
# SPDX-License-Identifier: BSD-3-Clause
# clang's static analyzer over the port's own files, with the syntax
# gate's kernel flag set, so a path-sensitive reader sees what two
# compilers and sparse cannot: a store never read, a shift past the
# type, a null reaching a string function. Not a gate: the carried core
# carries upstream's dead stores and this must not ask for them to be
# edited, so the reading is a candidate list to triage against the
# origin tree, and the triage is what the verification record keeps.
#
#   KDIR=~/Projects/systems/kernels/linux-7.4 bash script/analyze.sh [file...]
#
# Exit 2 without a kernel tree or clang. The first run, 2026-09-26, is in
# doc/history/verification-record.md with each candidate's disposition.
set -u
ROOT=$(git rev-parse --show-toplevel) || exit 2
cd "$ROOT" || exit 2
K=${KDIR:-/lib/modules/$(uname -r)/build}
[ -f "$K/Makefile" ] || { echo "analyze: COULD-NOT-RUN: KDIR=$K is not a build tree" >&2; exit 2; }
command -v clang >/dev/null || { echo "analyze: COULD-NOT-RUN: no clang" >&2; exit 2; }
# The version pinned as KERNEL_REF, the one place it is written.
ref=$(sed -n 's/^KERNEL_REF=//p' "$ROOT/script/test-syntax.sh")
[ "$(sed -n 's/^VERSION = //p' "$K/Makefile").$(sed -n 's/^PATCHLEVEL = //p' "$K/Makefile")" = "$ref" ] ||
	{ echo "analyze: COULD-NOT-RUN: KDIR is not $ref, the kernel of record" >&2; exit 2; }
RES=$(clang -print-resource-dir)/include
DIALECT=$(sed -n 's/^CONFIG_CC_MS_EXTENSIONS=//p' "$K/.config" | tr -d '"')
FLAGS=(--analyze -Xanalyzer -analyzer-output=text --target=x86_64-linux-gnu -std=gnu11 $DIALECT
	-Wno-gnu -Wno-microsoft-anon-tag -nostdinc -isystem "$RES"
	-I "$K/arch/x86/include" -I "$K/arch/x86/include/generated" -I "$K/include"
	-I "$K/arch/x86/include/uapi" -I "$K/arch/x86/include/generated/uapi" -I "$K/include/uapi"
	-I "$K/include/generated/uapi"
	-include "$K/include/linux/compiler-version.h" -include "$K/include/linux/kconfig.h"
	-include "$K/include/linux/compiler_types.h"
	-D__KERNEL__ -DMODULE -DKBUILD_MODNAME='"hammer2"' -DCC_USING_FENTRY
	-mcmodel=kernel -mno-red-zone -mno-sse -mno-mmx -fno-PIE -fno-strict-aliasing
	-Xanalyzer -analyzer-checker=core,unix,deadcode -Wno-everything
	-I src/sys/fs/hammer2 -I src/sys)
run() { clang "${FLAGS[@]}" -DKBUILD_BASENAME="\"$(basename "$1" .c)\"" "$1" 2>&1 |
	grep -E 'warning:|error:' | grep -v '/include/.*warning:' | sort -u; }
# The control: a planted null dereference must be reported, or a clean
# list below says only that the analyzer ran.
ctl=$(mktemp --suffix=.c); printf 'int f(void){int *p=0;return *p;}\n' > "$ctl"
if run "$ctl" | grep -q 'null pointer'; then echo "  ok    control: a planted null dereference is reported"
else echo "  FAIL  control: the planted null dereference was not reported"; rm -f "$ctl"; exit 1; fi
rm -f "$ctl"
[ $# -gt 0 ] || set -- src/sys/fs/hammer2/hammer2_io.c src/sys/fs/hammer2/hammer2_vnops.c \
	src/sys/fs/hammer2/hammer2_strategy.c src/sys/fs/hammer2/hammer2_vfsops.c \
	src/sys/fs/hammer2/hammer2_ondisk.c src/sys/fs/hammer2/hammer2_ioctl.c \
	src/sys/fs/hammer2/hammer2_export.c
# A file clang cannot open or compile is not analyzed, and its errors are
# not candidates: given bare file names, each printed "no such file" as
# two candidates and the run exited 0.
for f in "$@"; do
	[ -r "$f" ] || { echo "analyze: COULD-NOT-RUN: cannot read $f" >&2; exit 2; }
done
n=0; unread=0
for f in "$@"; do
	out=$(run "$f"); e=$(printf '%s\n' "$out" | grep -c 'error:' || true)
	[ "$e" -eq 0 ] || { unread=$((unread + 1)); echo "  $f: COULD-NOT-RUN, $e compile error(s)"; printf '%s\n' "$out" | grep 'error:' | sed 's/^/        /'; continue; }
	c=$(printf '%s' "$out" | grep -c . || true); n=$((n + c))
	echo "  $f: $c candidate(s)"; [ -n "$out" ] && printf '%s\n' "$out" | sed 's/^/        /'
done
echo "analyze: $n candidate(s) over $(( $# - unread )) file(s); triage each against the origin tree"
[ "$unread" -eq 0 ] || { echo "analyze: COULD-NOT-RUN: $unread file(s) did not compile" >&2; exit 2; }

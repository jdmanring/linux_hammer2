#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# What a guest that stopped answering shows, read from outside it.
# guest-dmesg.sh reads a hung Linux guest through its agent. The DragonFly
# guest has no agent, and with debug.debugger_on_panic set a panic there
# stops in the debugger on the console and writes nothing to its disk: the
# guest only stops answering ssh, and its log afterwards ends at the last
# line before. What it printed is on its screen, and where each CPU stands
# is in the monitor. Both are read here before the guest is reset.
#
#   script/guest-console.sh <domain> <prefix>
#
# Writes <prefix>.png, the screen, and <prefix>.regs,
# every CPU's registers. Exits 2 when the screen could not be taken.
set -u
DOM=${1:?domain}
P=${2:?prefix}
VIRSH="virsh --connect ${H2_LIBVIRT_URI:-qemu:///system}"
echo "state $($VIRSH domstate --reason "$DOM" 2>&1)"
$VIRSH qemu-monitor-command --hmp "$DOM" 'info registers -a' > "$P.regs" 2>&1 &&
	echo "registers of $(grep -c '^RIP=' "$P.regs") CPU(s) in $P.regs" ||
	echo "no registers: $(head -1 "$P.regs")"
$VIRSH screenshot "$DOM" --file "$P.png" >/dev/null 2>&1 && [ -s "$P.png" ] || {
	echo "guest-console: COULD-NOT-RUN: no screen from $DOM" >&2; exit 2; }
echo "screen in $P.png"

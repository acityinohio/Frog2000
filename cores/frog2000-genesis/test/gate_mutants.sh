#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate_mutants.sh [WORD]: one mistake for each thing that test/gate.sh compares, each in a copy of the core:
# gate.sh must find it, and nothing without one.  WORD: only those with this in their name.  The mistakes that are hard
# to find stand in the lists of the parts.  JOBS=N: so many games at once.  Half a minute for each.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); ONLY=${1:-}; bad=0
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
. "$HERE/../common.sh"
try() { # NAME FILE SED-COMMAND WHAT-IS-SAID
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	d=$T/cores/frog2000-genesis; rm -rf "$T/cores"; mkdir -p "$d"
	cp -r "$HERE"/*.c "$HERE"/*.h "$HERE"/*.py "$HERE"/*.S "$HERE/build.sh" "$HERE/layout" "$HERE/test" "$d"
	cp -r "$HERE/../common.sh" "$HERE/../frog2000-snes" "$T/cores"
	sed -i "$3" "$d/$2"
	if [ "$4" ] && cmp -s "$d/$2" "$HERE/$2"; then echo "$1: THE MISTAKE WAS NOT MADE"; bad=1; return; fi
	r=0; FROG2000=$FROG2000 OUT=$T/out PICTURES=${PICTURES:-300} sh "$d/test/gate.sh" > "$T/log" 2>&1 || r=1
	if [ -z "$4" ]; then
		[ $r = 0 ] && echo "without a mistake: nothing is wrong" || { echo "$1: fails without a mistake, too"; tail -n 5 "$T/log"; exit 1; }
	elif [ $r = 1 ] && grep -q "^  WRONG: $4" "$T/log"; then echo "$1: found"
	else echo "$1: NOT FOUND"; tail -n 3 "$T/log"; bad=1; fi
}
try no-mistake machine.c '' ''
try painter-forgets-the-display painter.c 's/^\t0x24, 0x40, 0x38,/\t0x24, 0x00, 0x38,/' 'another picture.* the fast core'
try asm-lowest-bit-of-a-modulator sound_mips.S 's/^\tand\tO2, O1, EVEN$/\tmove\tO2, O1/' 'another picture.* the fast core'
try unseen-picture-changes-the-memory libretro.c 's/^\tmd_blind = .*/&\n\tif (md_blind) md.ram[9] ^= 1;/' 'another sound or memory'
try state-a-clock-too-late libretro.c 's/^\tmemcpy(&md, (const uint8_t \*)from + sizeof(h), h.size - sizeof(h));/&\n\tmd.clock ^= 1;/' 'goes on in another way'
exit $bad

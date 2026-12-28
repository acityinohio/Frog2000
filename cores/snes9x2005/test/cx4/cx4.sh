#!/bin/sh
# SPDX-License-Identifier: MIT
# cx4.sh SOURCE ROM [mut | old]: the Cx4 commands of a patched tree (SOURCE = $OUT/trees/snes9x2005/source) against the programs that are in
# the cartridge itself (ROM = an uncompressed Mega Man X2 or X3 without a copier header; use both), which hg51b.h runs.  Every number must be equal.
# old: the former code (-DC4_OLD), to see what was wrong.  mut: the faults of mutants.txt, each must be found.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); SRC=$1; ROM=$2; M=${3:-}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir "$T/s"
B() { # $1 = directory with c4.c c4emu.c c4prog.h, rest = flags
	d=$1; shift; for p in cmp fuzz; do ${CC:-gcc} -w -O1 -fwrapv "$@" -I"$HERE/host" -I"$HERE" -I"$d" -I"$SRC" -I"$SRC/../libretro-common/include" -o "$T/$p" "$HERE/$p.c" -lm || return 1; done; }
ln -s "$HERE/copyright" "$T/copyright"; cp "$SRC/c4.c" "$SRC/c4emu.c" "$SRC/c4prog.h" "$T/s/"
if [ "$M" = old ]; then B "$T/s" -DC4_OLD; "$T/cmp" "$ROM" || true; exit 0; fi
python3 -I "$HERE/gen_tab.py" "$SRC/c4prog.h"
B "$T/s"; R=0
if [ "$M" = mut ]; then
	n=0; while IFS='	' read -r name what; do case $name in ''|'#'*) continue;; esac
		cp "$SRC/c4prog.h" "$T/s/"; sed -i "$what" "$T/s/c4prog.h"; n=$((n + 1))
		if cmp -s "$SRC/c4prog.h" "$T/s/c4prog.h"; then echo "mutant $name: the text is not there"; R=1; continue; fi
		if ! B "$T/s"; then echo "mutant $name: does not compile"; R=1; continue; fi
		if timeout 60 "$T/cmp" "$ROM" -1 20000 >/dev/null 2>&1 && timeout 60 "$T/fuzz" "$ROM" 300 >/dev/null 2>&1; then echo "mutant $name: NOT FOUND"; R=1; else echo "mutant $name: found"; fi
	done < "$HERE/mutants.txt"
	[ $R = 0 ] && echo "cx4 mut: PASS ($n)" || echo "cx4 mut: FAIL"; exit $R
fi
"$T/cmp" "$ROM" || R=1; "$T/fuzz" "$ROM" "${N:-1000}" || R=1
[ $R = 0 ] && echo "cx4: PASS" || echo "cx4: FAIL"; exit $R

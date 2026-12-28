#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cmpshipped.sh MINE.a SHIPPED.a
#   Is MINE.a (BASELINE=1 build) the frog2k frontend's PicoDrive archive?
#   Compares the member lists, then every member's code and data:
#   disassembly with relocations (symbolic, so it is independent of string
#   offsets) and the contents of every non-debug section, with build paths
#   masked.  Prints one line per differing member; exits 1 if any differs.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
A=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
B=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
# work files in the SMALL stream's scratch ($OUT/small), not the system /tmp
SM=${FROG2000_OUT:-$FROG2000/build/out}/small; mkdir -p "$SM"
W=$(mktemp -d "$SM/cmpshipped.XXXXXX"); trap 'rm -rf "$W"' EXIT
mkdir "$W/a" "$W/b"
(cd "$W/a" && ${X}ar x "$A"); (cd "$W/b" && ${X}ar x "$B")
${X}ar t "$A" | sort > "$W/la"; ${X}ar t "$B" | sort > "$W/lb"
if ! cmp -s "$W/la" "$W/lb"; then
	echo "member lists differ:"; diff "$W/la" "$W/lb" || true; exit 1
fi
dump() { # object -> normalised text
	${X}objdump -dr --no-show-raw-insn "$1" | sed -e '1,3d' -e 's#/[^ ]*/\(src\|picodrive\)/#<T>/#g'
	${X}objdump -s -R "$1" 2>/dev/null | true
	for s in $(${X}readelf -SW "$1" | awk '$2 ~ /^\.(rodata|data|sdata|bss|sbss)/ {print $2}'); do
		${X}objdump -s -j "$s" "$1" | sed '1,3d'
	done | sed 's#/[^ ]*/\(src\|picodrive\)/#<T>/#g'
}
n=0; bad=0; same_bytes=0
for m in $(cat "$W/la"); do
	n=$((n + 1))
	if cmp -s "$W/a/$m" "$W/b/$m"; then same_bytes=$((same_bytes + 1)); continue; fi
	dump "$W/a/$m" > "$W/da"; dump "$W/b/$m" > "$W/db"
	if ! cmp -s "$W/da" "$W/db"; then
		echo "DIFF $m ($(diff "$W/da" "$W/db" | grep -c '^[<>]') lines)"; bad=$((bad + 1))
	fi
done
echo "members=$n byte-identical=$same_bytes code+data-differ=$bad"
[ $bad = 0 ]

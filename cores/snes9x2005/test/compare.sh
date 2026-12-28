#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/compare.sh A B
#   Compares two hash tables written by test/hashes.sh (A and B are names,
#   resolved as $OUT/snes/hashes/<name>.txt, or paths).  Fails (exit 1) on
#   any difference: a ROM present in only one table, a FAIL row, a
#   different video hash, audio hash or audio frame count, or tables taken
#   over different windows.  Prints every difference and a summary line.
#   Also fails when the tables hold fewer than MIN_ROWS ROMs (default 1), so
#   two empty tables (a vanished ROM directory) cannot PASS.
#   KNOWN="KEY VIDEOHASH": the one intended difference (README, patch 0027):
#   row KEY may differ from A when B's video hash is exactly VIDEOHASH and
#   its audio columns equal A's; it is printed as KNOWN and not counted.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
[ $# = 2 ] || { echo "usage: compare.sh A B" >&2; exit 2; }
res() { if [ -f "$1" ]; then echo "$1"; else echo "$OUT/snes/hashes/$1.txt"; fi; }
TA=$(res "$1"); TB=$(res "$2")
for t in "$TA" "$TB"; do [ -f "$t" ] || { echo "no table $t" >&2; exit 2; }; done
wa=$(grep '^# window' "$TA" || true); wb=$(grep '^# window' "$TB" || true)
if [ "$wa" != "$wb" ]; then
	echo "DIFFERENT WINDOWS: '$wa' vs '$wb'"; exit 1
fi
awk -v A="$1" -v B="$2" -v MIN="${MIN_ROWS:-1}" -v KN="${KNOWN:-}" '
	BEGIN { split(KN, kn, " ") }
	FNR == 1 { file++ }
	/^#/ { next }
	file == 1 { a[$1] = $2 " " $3 " " $4 " " $5; next }
	{ b[$1] = $2 " " $3 " " $4 " " $5 }
	END {
		bad = 0; n = 0
		for (k in a) {
			n++
			if (!(k in b)) { print "ONLY-IN-" A ": " k; bad++; continue }
			split(a[k], x, " "); split(b[k], y, " ")
			if (k == kn[1] && a[k] != b[k] && y[1] == kn[2] && x[2] == y[2] && x[3] == y[3] && x[4] == "ok" && y[4] == "ok") {
				print "KNOWN " k " " x[1] " -> " y[1]; continue
			}
			if (a[k] != b[k] || a[k] !~ / ok$/) {
				print "DIFF " k "\n   " A ": " a[k] "\n   " B ": " b[k]; bad++
			}
		}
		for (k in b) if (!(k in a)) { print "ONLY-IN-" B ": " k; bad++; n++ }
		if (n < MIN + 0) { print "TOO FEW ROMS: " n " < MIN_ROWS=" MIN; bad++ }
		printf "compare %s %s: %d ROMs, %d differences -> %s\n", A, B, n, bad, bad ? "FAIL" : "PASS"
		exit bad ? 1 : 0
	}' "$TA" "$TB"

#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/compare.sh A B         compare two test/hashes.sh runs
# test/compare.sh --cpus A    compare A's hc15xx rows with its 24Kc rows
#
#   A, B: a hashes.tsv, a directory holding one, or a NAME
#   ($OUT/gba/hashes/NAME/hashes.tsv).  Rows are matched on (rom, cpu) (or on
#   rom for --cpus); columns 3-8 (args, video_hash, audio_hash, final_frame,
#   result, status) must all be equal.  Columns 9-12 (tc_forbidden, icoh,
#   icoh_forbidden, counts) are not compared here: test/gate.sh checks them
#   (forbidden opcodes 0, no new icoh writer class; the counts are only
#   printed).  Prints one line per row and a summary; exit status 0 iff
#   every row of A has an identical row in B and B has no extra row.
#   This is gate (b)+(c) of docs/design.md §7.2 when B is the baseline
#   (gpsp_multicore-base).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
OUT=${FROG2000_OUT:-$FROG2000/build/out}
resolve() {
	if [ -f "$1" ]; then echo "$1"
	elif [ -f "$1/hashes.tsv" ]; then echo "$1/hashes.tsv"
	elif [ -f "$OUT/gba/hashes/$1/hashes.tsv" ]; then echo "$OUT/gba/hashes/$1/hashes.tsv"
	else echo "no hashes for $1" >&2; exit 2
	fi
}
if [ "$1" = --cpus ]; then
	A=$(resolve "$2")
	gawk -F'\t' 'BEGIN { PROCINFO["sorted_in"]="@ind_str_asc" }
		NR>1 {k=$1; v=$3"|"$4"|"$5"|"$6"|"$7"|"$8
		if ($2=="hc15xx") h[k]=v; else if ($2=="24Kc") s[k]=v }
		END { bad=0; n=0
			for (k in h) { n++
				if (!(k in s)) { printf "MISSING %s (no 24Kc row)\n", k; bad++; continue }
				if (h[k]==s[k]) printf "same    %s\n", k
				else { printf "DIFF    %s\n  hc15xx %s\n  24Kc   %s\n", k, h[k], s[k]; bad++ } }
			printf "%d roms, %d differ between hc15xx and 24Kc\n", n, bad; exit bad>0 }' "$A"
	exit
fi
A=$(resolve "$1"); B=$(resolve "$2")
exec gawk -F'\t' -v an="$A" -v bn="$B" '
	BEGIN { PROCINFO["sorted_in"]="@ind_str_asc" }
	FNR==1 { next }
	{ k=$1" "$2; v=$3"|"$4"|"$5"|"$6"|"$7"|"$8 }
	FILENAME==an { a[k]=v; next }
	{ b[k]=v }
	END { bad=0; n=0
		for (k in a) { n++
			if (!(k in b)) { printf "MISSING %s\n", k; bad++; continue }
			if (a[k]==b[k]) { printf "same    %s\n", k; continue }
			split(a[k], x, "|"); split(b[k], y, "|"); f=""
			split("args video audio final_frame result status", nm, " ")
			for (i=1; i<=6; i++) if (x[i]!=y[i]) f=f" "nm[i]
			printf "DIFF    %s:%s\n  A %s\n  B %s\n", k, f, a[k], b[k]; bad++ }
		for (k in b) if (!(k in a)) { printf "MISSING %s (only in B)\n", k; bad++ }
		printf "%d rows, %d differ (A=%s B=%s)\n", n, bad, an, bn; exit bad>0 }' "$A" "$B"

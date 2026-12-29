#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/lockstep.sh REF TEST [FRAMES] [KEY_REGEX]
#   Instruction-level lockstep of two -DCPU_TRACE frogbench builds (names
#   under $OUT/bench/qemu/frogbench-NAME, e.g. snes9x2005-trace-ref and
#   snes9x2005-trace) on every ROM of $OUT/snes/roms.list (optionally
#   filtered by KEY_REGEX), FRAMES frames each (default 600).
#   Per ROM:
#     1. both run with SNES_TRACE (per-frame 65816/SA-1 digests, SPC700
#        chunk digests, per-frame video/audio hashes);
#     2. if they differ, both are rerun with the detailed record window on
#        the first differing frame (SNES_TRACE_FRAMES=F, stopping after it)
#        and/or SPC700 chunk, and trace_compare.py reports the first
#        divergent record: frame, instruction index, field, context.
#   Writes $OUT/snes/lockstep/REF--TEST/<key>.txt and summary.txt (one line
#   per ROM: key, PASS/DIFF/FAIL, frames and, for PASS, the 65816, SA-1 and
#   SPC700 instructions and bus events compared; for DIFF the first
#   divergence); exits 1 if any ROM is not PASS.
#   Coverage check (as compare.sh's MIN_ROWS): exits 1 unless summary.txt
#   has a row for every ROM selected from the list and at least MIN_ROWS
#   rows.  MIN_ROWS defaults to the number of ROMs selected; the release
#   gates pass the expected count (README: MIN_ROWS=169 for roms.list;
#   gengate.sh lock sets the generated-ROM count), so a shortened list
#   (a vanished ROM directory, ALLOW_MISSING=1, an edited generator list)
#   cannot PASS.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=$1; B=$2; N=${3:-600}; RX=${4:-.}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
for b in "$A" "$B"; do
	[ -x "$OUT/bench/qemu/frogbench-$b" ] || { echo "no $OUT/bench/qemu/frogbench-$b" >&2; exit 2; }
done
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
D=$OUT/snes/lockstep/$A--$B; rm -rf "$D"; mkdir -p "$D/t"
grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" > "$D/selected.list" || true
NSEL=$(wc -l < "$D/selected.list"); MIN=${MIN_ROWS:-$NSEL}
[ "$NSEL" -gt 0 ] || { echo "lockstep.sh: no ROM selected from $OUT/snes/roms.list" >&2; exit 1; }
export QEMU D N
export BA=$OUT/bench/qemu/frogbench-$A BB=$OUT/bench/qemu/frogbench-$B
export CMP="$HERE/test/trace_compare.py"
xargs -P"${JOBS:-3}" -L1 sh -c '
	key=$0 rom=$1 k=$(echo "$0" | tr / _) t=$D/t/$(echo "$0" | tr / _)
	run() { # BIN TAG [env...]
		bin=$1 tag=$2; shift 2
		env "$@" SNES_TRACE=$t.$tag.dig "$QEMU" -cpu 24Kc "$bin" "$rom" --warmup=0 --frames=$N \
			> $t.$tag.out 2> $t.$tag.err
	}
	run "$BA" a & pa=$!; run "$BB" b; sb=$?; wait $pa; sa=$?
	if [ $sa != 0 ] || [ $sb != 0 ]; then
		echo "$key FAIL exit=$sa/$sb" > $D/$k.res; exit 0
	fi
	if python3 -I "$CMP" $t.a.dig $t.b.dig --json > $D/$k.txt 2>&1; then
		cov=$(awk "/^F / { for (i = 2; i <= NF; i++) { split(\$i, x, \"=\"); n[x[1]] += x[2] } }
			END { printf \"cpu_insns=%d sa1_insns=%d ints=%d bus_events=%d apu_insns=%d\",
			n[\"cpu_insns\"], n[\"sa1_insns\"], n[\"cpu_ints\"], n[\"events\"], n[\"apu_insns\"] }" $t.a.dig)
		echo "$key PASS frames=$N $cov" > $D/$k.res; rm -f $t.*; exit 0
	fi
	j=$(tail -1 $D/$k.txt)
	f=$(echo "$j" | python3 -I -c "import json,sys; d=json.load(sys.stdin)[\"digest\"]; print(d.get(\"cpu_frame\",\"\"))")
	ap=$(echo "$j" | python3 -I -c "import json,sys; d=json.load(sys.stdin)[\"digest\"]; print(\"%d-%d %d\" % (d[\"apu_first\"], d[\"apu_first\"]+d[\"apu_insns\"]-1, d[\"apu_frame\"]+1) if \"apu_chunk\" in d else \"\")")
	stop=; envs=
	[ -n "$f" ] && { envs="SNES_TRACE_FRAMES=$f"; stop=$f; }
	if [ -n "$ap" ]; then
		envs="$envs SNES_TRACE_APU=${ap% *}"
		[ -z "$stop" ] || [ "${ap#* }" -gt "$stop" ] && stop=${ap#* }
	fi
	if [ -n "$envs" ]; then
		run "$BA" a $envs SNES_TRACE_STOP=$stop & pa=$!; run "$BB" b $envs SNES_TRACE_STOP=$stop; wait $pa
	fi
	python3 -I "$CMP" $t.a.dig $t.b.dig > $D/$k.txt 2>&1 || true
	echo "$key DIFF $(grep -E "DIVERGES|first difference" $D/$k.txt | head -3 | tr "\n" ";")" > $D/$k.res
	rm -f $t.a.dig.cpu $t.b.dig.cpu $t.a.dig.apu $t.b.dig.apu
' < "$D/selected.list"
cat "$D"/*.res 2>/dev/null | LC_ALL=C sort > "$D/summary.txt" || true; rm -f "$D"/*.res
rc=0
# KNOWN="KEY FRAME": the one intended difference (README, patch 0027): row KEY
# may differ in the picture only, first in that frame; everything else counts
kl=; [ -z "${KNOWN:-}" ] || kl="${KNOWN% *} DIFF video: first difference in frame ${KNOWN##* };"
sed 's/[ \t]*$//' "$D/summary.txt" | grep -v ' PASS ' > "$D/t/notpass" || true
if [ -n "$kl" ] && grep -qxF "$kl" "$D/t/notpass"; then echo "KNOWN $kl"; grep -vxF "$kl" "$D/t/notpass" > "$D/t/np2" || true; mv "$D/t/np2" "$D/t/notpass"; fi
[ ! -s "$D/t/notpass" ] || rc=1
rows=$(wc -l < "$D/summary.txt")
miss=$(cut -d' ' -f1 "$D/summary.txt" | LC_ALL=C sort -u > "$D/t/keys"
	cut -d' ' -f1 "$D/selected.list" | LC_ALL=C sort -u | LC_ALL=C comm -23 - "$D/t/keys")
if [ -n "$miss" ]; then
	echo "MISSING ROWS: $(echo "$miss" | wc -l) of $NSEL selected ROMs have no result:" $miss; rc=1
fi
if [ "$rows" -lt "$MIN" ] || [ "$rows" -lt "$NSEL" ]; then
	echo "TOO FEW ROMS: $rows rows, $NSEL selected, MIN_ROWS=$MIN"; rc=1
fi
echo "lockstep $A $B: $rows of $NSEL selected ROMs (MIN_ROWS=$MIN) -> $([ $rc = 0 ] && echo PASS || echo FAIL)"
awk '{c[$2]++; for (i = 3; i <= NF; i++) if (split($i, x, "=") == 2 && x[1] ~ /insns$/) t[x[1]] += x[2] }
	END {for (k in c) printf "%s=%d ", k, c[k]; for (k in t) printf "total_%s=%.0f ", k, t[k]; print ""}' "$D/summary.txt"
echo "$D/summary.txt"
exit $rc

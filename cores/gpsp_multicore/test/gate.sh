#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate.sh NAME [BASE]
#   Output gate for a gpSP multicore build (docs/design.md §7.2 gates (b), (c), (d),
#   plus cache maintenance):
#     1. test/hashes.sh NAME: frogbench + gbadrv over the homebrew, every
#        jsmolka gba-tests ROM and the Frog2000 gate ROMs (smc, smcstress,
#        smcfill, staletag, drcfuzz-arm, drcfuzz-thumb, memib), on the hc15xx model
#        and on 24Kc, through the
#        deterministic qemu-mipsel-gate;
#     2. the same ROM files as the reference (roms.sha256);
#     3. every row equal to the reference (columns 3-8: args, video_hash,
#        audio_hash, final_frame, result, status).  Reference: the recorded
#        test/baseline/gpsp_multicore-base.tsv (reproducible on any day and
#        host: test/selftest.sh checks that a fresh base run equals it), or,
#        when BASE is given, $OUT/gba/hashes/BASE/hashes.tsv from an earlier
#        hashes.sh BASE run;
#     4. hc15xx rows equal to 24Kc rows (a difference means the build relies
#        on an instruction the HC15xx lacks or decodes differently, or on
#        its fault behind ext and ins, which the hc15xx model has);
#     5. G3(d): no forbidden opcode in the translation caches (tc_forbidden
#        0; an ext or ins behind which the console's processor could mix up
#        a register counts too) nor in any cacheflushed range (icoh_forbidden 0); "-" (a run
#        that crashed) passes here, step 3 already compares its status;
#     6. cache maintenance: every icoh violation class (JIT code executed
#        after a write without a cacheflush, WRITER>EXEC) of an hc15xx row
#        must also occur in the reference row of the same ROM.  The
#        baseline has known classes (stubs written at init and never
#        flushed; the memop patcher rewriting a jal in place, self-healing:
#        compared as "jit-patcher" whatever code it patched, since which
#        cache it hits depends on code layout); a new class means generated
#        code that the device may execute stale.  Counts are not compared
#        (printed by test/hashes.sh in column 10);
#     7. test/r2audit.sh on the archive and the device frogbench;
#   and prints the flush counters that differ from the reference
#   (information for G8's "flush count drop").
#   Exit status 0 iff all of 1-7 pass.
#   Builds without the 360-frame splash (G1: -DFROGOS_NO_SPLASH in
#   $OUT/cores/NAME.flags) intentionally show every frame 360 frames
#   earlier: step 3 is then test/compare-splash.sh OLD NAME (OLD = BASE,
#   default gpsp_multicore-base, which must be built: BASELINE=1 build.sh):
#   splash-aware equality of every frame after the splash point and of the
#   whole audio stream, on every ROM (hc15xx).  Steps 2 and 4-7 are the same.
#   Builds with the G9 sample-ring fix (-DFROGOS_SOUND_RING in NAME.flags,
#   patches/0007) intentionally differ from the base in audio only: where
#   the base produced no samples while sound was off they produce silence.
#   Step 3 is then: (3a) test/g9check.sh gpsp_multicore-base G9REF (default
#   gpsp_multicore-g9ref = the base core + 0007 alone, which must be built;
#   see test/g9check.sh): identical video on every frame of every ROM, the
#   base's audio stream with only silence inserted, samples at the output
#   rate; (3b) NAME against G9REF: AUDIO=strict test/compare-splash.sh
#   G9REF NAME for a G1 build (identical audio streams, not just a prefix) (BASE, when given, replaces G9REF here), else
#   test/g9check.sh gpsp_multicore-base NAME.  A build whose sound is not
#   the base's on purpose (-DFROGOS_DIRECT_SOUND, patches/0012) has
#   gpsp_multicore-dsref (g9ref + 0012, DSREF=1 build.sh) in the place of
#   G9REF in (3b), and (3b') says that dsref is still g9ref in every
#   picture and in the length of the sound; what 0012 does to the sound is
#   test/targeted.sh's (dsound); (3c) no run that completed
#   has an empty audio stream (audio_hash 14650fb0739d0383, every CPU).
#   Finally prints the G2 counters (frogcore_stats) of every hc15xx row
#   ($OUT/gba/hashes/NAME/stats.tsv).
#   A second gate on the same NAME while one runs is refused.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
NAME=$1; BASE=${2:-}
mkdir -p "$OUT/gba/hashes"
H=$OUT/gba/hashes/$NAME
exec 8>"$H.lock"
flock -n 8 || { echo "gate.sh: another gate or hashes.sh run is using $H" >&2; exit 2; }
HASHES_LOCKED=$H "$HERE/hashes.sh" "$NAME" > /dev/null
TSV=$H/hashes.tsv
if [ -n "$BASE" ]; then
	REF=$OUT/gba/hashes/$BASE/hashes.tsv; RS=$OUT/gba/hashes/$BASE/roms.sha256
	[ -f "$REF" ] || { echo "gate.sh: no $REF (run test/hashes.sh $BASE)" >&2; exit 2; }
else
	REF=$HERE/baseline/gpsp_multicore-base.tsv; RS=$HERE/baseline/gpsp_multicore-base.roms.sha256
fi
rc=0; tmp=$(mktemp); trap 'rm -f "$tmp"' EXIT
echo "== $NAME: ROM files vs $RS"
if cmp -s "$H/roms.sha256" "$RS"; then
	echo "same $(wc -l < "$RS") ROM files"
else
	diff "$RS" "$H/roms.sha256" || true; echo "ROM set differs from the reference"; rc=1
fi
G9=0; grep -q -e '-DFROGOS_SOUND_RING\b' "$OUT/cores/$NAME.flags" 2>/dev/null && G9=1
NOSPLASH=0; grep -q -e '-DFROGOS_NO_SPLASH\b' "$OUT/cores/$NAME.flags" 2>/dev/null && NOSPLASH=1
if [ $G9 = 1 ]; then
	G9REF=${G9REF:-gpsp_multicore-g9ref}
	echo "== G9 (3a): $G9REF vs gpsp_multicore-base: test/g9check.sh, every ROM"
	G9CHECK_WAIT=1 "$HERE/g9check.sh" gpsp_multicore-base "$G9REF" > "$tmp" 2>&1 || rc=1
	tail -n 1 "$tmp"; grep 'FAIL$' "$tmp" || true
	if [ $NOSPLASH = 1 ]; then
		OLD=${BASE:-$G9REF}
		if [ -z "$BASE" ] && grep -q -e '-DFROGOS_DIRECT_SOUND\b' "$OUT/cores/$NAME.flags"; then
			OLD=gpsp_multicore-dsref
			echo "== 0012 (3b'): $OLD vs $G9REF: the pictures and the length of the sound"
			SHIFT=0 AUDIO=length "$HERE/compare-splash.sh" "$G9REF" "$OLD" > "$tmp" 2>&1 || rc=1
			cat "$tmp"
		fi
		echo "== G9 (3b): $NAME (no splash) vs $OLD: test/compare-splash.sh, every ROM"
		AUDIO=strict "$HERE/compare-splash.sh" "$OLD" "$NAME" > "$tmp" 2>&1 || rc=1
		cat "$tmp"
	else
		echo "== G9 (3b): $NAME vs gpsp_multicore-base: test/g9check.sh, every ROM"
		G9CHECK_WAIT=1 "$HERE/g9check.sh" gpsp_multicore-base "$NAME" > "$tmp" 2>&1 || rc=1
		cat "$tmp"
	fi
	echo "== G9 (3c): $NAME: no completed run without audio"
	awk -F'\t' 'NR>1 && $8 == "ok" && ($5 == "14650fb0739d0383" || $5 == "-") {
			print "NOAUDIO " $1 " " $2; n++ }
		END { printf "%d completed rows with an empty audio stream\n", n; exit n>0 }' "$TSV" || rc=1
elif [ $NOSPLASH = 1 ]; then
	OLD=${BASE:-gpsp_multicore-base}
	echo "== $NAME (no splash) vs $OLD: test/compare-splash.sh, every ROM"
	"$HERE/compare-splash.sh" "$OLD" "$NAME" > "$tmp" 2>&1 || rc=1
	cat "$tmp"
else
	echo "== $NAME vs $REF"
	"$HERE/compare.sh" "$NAME" "$REF" > "$tmp" || rc=1
	grep -v '^same' "$tmp" || true
fi
echo "== $NAME: hc15xx vs 24Kc"
"$HERE/compare.sh" --cpus "$NAME" > "$tmp" || rc=1
grep -v '^same' "$tmp" || true
echo "== $NAME: forbidden opcodes, ext/ins with a mix-up behind them (translation caches), forbidden opcodes (cacheflushed ranges)"
awk -F'\t' 'NR>1 && (($9!="0" && $9!="-") || ($11!="0" && $11!="-")) {
		print "FORBIDDEN " $1 " " $2 " tc_forbidden=" $9 " icoh_forbidden=" $11; n++ }
	END { printf "%d rows with forbidden opcodes\n", n; exit n>0 }' "$TSV" || rc=1
echo "== $NAME: JIT code executed without a cacheflush (icoh classes vs reference)"
gawk -F'\t' '
	function classes(s, out,   n, i, a, c) { delete out; if (s == "-" || s == "none") return
		n = split(s, a, ";"); for (i = 1; i <= n; i++) { c = a[i]; sub(/:[0-9]+$/, "", c)
			sub(/^jit-patcher>.*/, "jit-patcher", c); out[c] = 1 } }
	FNR == 1 { next }
	FILENAME == ARGV[1] { if ($2 == "hc15xx") ref[$1] = $10; next }
	$2 == "hc15xx" { rows++
		if (!($1 in ref)) { printf "NOREF   %s\n", $1; bad++; next }
		if ($10 == "-" && ref[$1] != "-") { printf "NOICOH  %s (run crashed?)\n", $1; bad++; next }
		classes($10, c); classes(ref[$1], r); nw = ""
		for (k in c) if (!(k in r)) nw = nw " " k
		if (nw != "") { printf "NEW     %s:%s\n        (reference: %s)\n", $1, nw, ref[$1]; bad++ } }
	END { printf "%d hc15xx rows, %d with new unflushed-code writers\n", rows, bad; exit bad > 0 }' \
	"$REF" "$TSV" || rc=1
echo "== $NAME: flush counters that differ from the reference (hc15xx)"
gawk -F'\t' 'FNR == 1 { next } FILENAME == ARGV[1] { if ($2 == "hc15xx") r[$1] = $12; next }
	$2 == "hc15xx" && ($1 in r) && r[$1] != $12 { printf "  %-36s %s\n  %-36s %s (reference)\n", $1, $12, "", r[$1]; n++ }
	END { printf "%d rows with other counts\n", n }' "$REF" "$TSV"
echo "== $NAME: r2audit"
case $NAME in gpsp_multicore) BN=gpsp_multicore-frog2000 ;; *) BN=$NAME ;; esac
set -- "$OUT/cores/$NAME.a"
[ -f "$OUT/bench/device/frogbench-$BN" ] && set -- "$@" "$OUT/bench/device/frogbench-$BN"
"$HERE/r2audit.sh" "$@" || rc=1
echo "== $NAME: G2 counters (frogcore_stats, hc15xx)"
awk -F'\t' 'NR>1 && $2 == "hc15xx" { printf "  %-36s %s\n", $1, $3 }' "$H/stats.tsv"
[ $rc = 0 ] && echo "GATE PASS $NAME" || echo "GATE FAIL $NAME"
exit $rc

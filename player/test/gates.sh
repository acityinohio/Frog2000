#!/bin/sh
# SPDX-License-Identifier: MIT
#
# player/test/gates.sh [--no-clean] [--mutants] [--jobs=N]: every player gate, in order.
#   1. clean the player outputs ($OUT/player: binaries, qemu builds, the test
#      libfrog, results, mutants); the core archives and $OUT/lib are inputs
#   2. build all 6 players, device (static PIE, audit.sh) and qemu FROG_HOST
#      (player/build.sh fails on any compiler or linker warning)
#   3. chord.c host unit tests (test/chord_test.c), pausemenu.c cursor and hint unit
#      tests (test/pausemenu_test.c), statepic.c (test/statepic_test.c)
#   4. the host helper (test/tools.c) and the headless frogbench of every
#      core (test/build-frogbench.sh)
#   5. the qemu-user scenarios on all 6 cores (test/run.py), then
#      render-skip reaching the core on the 3 cores that honour
#      GET_AUDIO_VIDEO_ENABLE (test/av_enable_test.py)
#   6. the diff report against the frontend's main.c (test/diffcheck.py)
#   7. with --mutants: the mutations (test/mutations.sh, superfx_test.py's)
# Sequential (one large compile at a time); logs in $OUT/player/gates/.
#   --jobs=N  the scenarios of N cores at once.  The path of the card's stand-in is
#             compiled into a player, so each core then has a folder of its own with
#             its own qemu player, $OUT/player/side/CORE.
# Exit 0 when no gate failed; a skipped one is named and counted.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
PLAYER=$(cd "$HERE/.." && pwd)
FROG2000=$(cd "$PLAYER/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
export OUT
D=$OUT/player
G=$D/gates
CORES="gambatte quicknes picodrive snes gpsp_multicore pce_fast"
status=0 skipped=0

gate() { # gate NAME RC (77: the test says SKIP and what is missing)
	case $2 in
	0) echo "GATE PASS  $1" ;;
	77) echo "GATE SKIP  $1"; skipped=$((skipped + 1)) ;;
	*) echo "GATE FAIL  $1"; status=1 ;;
	esac
}

# --side CORE, for --jobs only: the scenarios of one core in a folder of its own
if [ "${1:-}" = --side ]; then
	s=$D/side/$2
	rm -rf "$s"
	mkdir -p "$s/player/test"
	ln -s "$OUT/cores" "$OUT/bench" "$s/"
	cp -a "$OUT/lib" "$s/"
	cp "$D/test/tools" "$D/test/frogbench-$2" "$s/player/test/"
	if OUT=$s PLAYER_QEMU_ONLY=1 sh "$PLAYER/build.sh" "$2"; then
		OUT=$s python3 "$HERE/run.py" --quiet --core "$2"
		echo "rc=$?"
	else
		echo "FAIL $2: no player in its own folder"
	fi > "$G/run-$2.log" 2>&1
	exit 0
fi

CLEAN=1 MUT= JOBS_RUN=1
for a in "$@"; do
	case $a in
	--no-clean) CLEAN=0 ;;
	--mutants) MUT=--mutants ;;
	--jobs=[1-9]) JOBS_RUN=${a#--jobs=} ;;
	*) echo "gates.sh: unknown option $a" >&2; exit 2 ;;
	esac
done
if [ "$CLEAN" = 1 ]; then
	rm -rf "$D/qemu" "$D/fx" "$D/test" "$D/mut" "$D/side" "$D"/build-* "$D"/frog2000-*
fi
mkdir -p "$G" "$D/test"

# 2. builds
rc=0
for c in $CORES; do
	if sh "$PLAYER/build.sh" "$c" > "$G/build-$c.log" 2>&1; then
		grep -E '^ok |device ->|qemu ->' "$G/build-$c.log"
	else
		tail -n 20 "$G/build-$c.log"; rc=1
	fi
done
gate "build: 6 players, device (audit clean) + qemu, no warnings" $rc

LIBH=$D/fx/lib/host
# 3. chord unit tests
rc=0
gcc -std=c11 -Wall -Wextra -Werror -O2 -I"$PLAYER" $(cat "$LIBH/frog.cflags") \
	"$HERE/chord_test.c" "$PLAYER/chord.c" -o "$D/test/chord_test" &&
	"$D/test/chord_test" > "$G/chord_test.log" 2>&1 || rc=1
tail -n 1 "$G/chord_test.log"
gate "chord.c unit tests (window edges, synth press, masks, random model)" $rc

# 3b. pause menu cursor unit tests
rc=0
gcc -std=c11 -Wall -Wextra -Werror -O2 -I"$PLAYER" $(cat "$LIBH/frog.cflags") \
	"$HERE/pausemenu_test.c" "$PLAYER/pausemenu.c" "$LIBH/libfrog.a" -lm \
	-o "$D/test/pausemenu_test" &&
	"$D/test/pausemenu_test" > "$G/pausemenu_test.log" 2>&1 || rc=1
tail -n 1 "$G/pausemenu_test.log"
gate "pausemenu.c unit tests (cursor over enabled rows, disabled row never selected, hint line, preview)" $rc

# 3c. the save state's picture
rc=0
gcc -std=c11 -Wall -Wextra -Werror -O2 -I"$PLAYER" $(cat "$LIBH/frog.cflags") \
	"$HERE/statepic_test.c" "$PLAYER/statepic.c" -o "$D/test/statepic_test" &&
	"$D/test/statepic_test" > "$G/statepic_test.log" 2>&1 || rc=1
tail -n 1 "$G/statepic_test.log"
gate "statepic.c unit tests (area average, blank test, tag)" $rc

# 4. helpers
rc=0
gcc -std=c11 -Wall -Wextra -Werror -O2 $(cat "$LIBH/frog.cflags") -I"$PLAYER" \
	"$HERE/tools.c" "$PLAYER/badge.c" "$PLAYER/pausemenu.c" "$PLAYER/statepic.c" "$LIBH/libfrog.a" -lm \
	-o "$D/test/tools" || rc=1
for c in $CORES; do
	sh "$HERE/build-frogbench.sh" "$c" >> "$G/frogbench.log" 2>&1 || rc=1
done
gate "test helpers: tools, headless frogbench x6" $rc

# 5. qemu-user scenarios
if [ "$JOBS_RUN" = 1 ]; then
	python3 "$HERE/run.py" --quiet > "$G/run.log" 2>&1
	rc=$?
else
	rm -f "$G"/run-*.log
	# shellcheck disable=SC2086
	printf '%s\n' $CORES | xargs -n 1 -P "$JOBS_RUN" sh "$HERE/gates.sh" --side
	# every core has to say how it ended: 77 only when all of them were skipped
	rc=77
	for c in $CORES; do
		cat "$G/run-$c.log"
		case $(tail -n 1 "$G/run-$c.log") in
		rc=0) [ $rc = 1 ] || rc=0 ;;
		rc=77) ;;
		*) rc=1 ;;
		esac
	done > "$G/run.log"
fi
grep -E '^(FAIL|SKIP|info)|checks' "$G/run.log"
gate "qemu-user scenarios, 6 cores" $rc

# 5b. render-skip reaches the core (AUDIO_VIDEO_ENABLE answer), 3 cores
python3 "$HERE/av_enable_test.py" > "$G/av_enable.log" 2>&1
rc=$?
cat "$G/av_enable.log"
gate "AV_ENABLE: skipped frames make no video callback (quicknes, picodrive, snes, pce_fast)" $rc

# 5c. the crash latch of the core before ours: only when somebody built that core, no player of the card has it
if [ -f "$OUT/cores/snes9x2005.a" ]; then
	python3 -B "$HERE/superfx_test.py" $MUT > "$G/superfx.log" 2>&1
	rc=$?
	grep -E '^ *FAIL|SURVIVED|checks' "$G/superfx.log"
	gate "Super FX of snes9x2005: translator refused memory or flush, crash latch, L+R${MUT:+, 12 mutants}" $rc
fi

# 5d. audio rate control under speed changes (snes)
python3 "$HERE/ratectl.py" > "$G/ratectl.log" 2>&1
rc=$?
grep -E '^FAIL|ratectl' "$G/ratectl.log" | tail -n 3
gate "audio rate control: full, step, slow96, slow83then, jitter, slow83, repair, startfail (ms bounds)" $rc

# 6. diff report
python3 "$HERE/diffcheck.py" > "$G/diffcheck.log" 2>&1
rc=$?
grep -E '^FAIL|diffcheck:' "$G/diffcheck.log"
gate "diff against main.c: 6.2 removals, GE/ALSA/pacer unchanged but for additions" $rc

# 7. mutations
if [ -n "$MUT" ]; then
	sh "$HERE/mutations.sh" > "$G/mutations.log" 2>&1
	rc=$?
	cat "$G/mutations.log"
	gate "mutations caught" $rc
fi

[ $status -eq 0 ] && r=PASS || r=FAIL
[ $skipped -eq 0 ] || r="$r ($skipped skipped)"
echo "player gates: $r"
exit $status

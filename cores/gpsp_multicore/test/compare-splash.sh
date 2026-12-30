#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/compare-splash.sh OLD NEW [W] [N]
#   Splash-aware output comparison for G1 (docs/design.md §7.2): OLD shows
#   multicore's 360-frame splash, NEW does not, so NEW's frame f is OLD's
#   frame f+360 once the game runs.  Per ROM:
#     1. f0 = first frame where OLD and NEW differ (per-frame traces of the
#        first DETECT frames, default 400): where OLD's splash starts.
#     2. OLD runs W+360+N frames hashing frames >= W+360; NEW runs W+N frames
#        hashing frames >= W, with the joypad script shifted by 360 from f0
#        (gbadrv --input-shift=360@f0), so both see the same input at the
#        same game frame.  W must be > f0.
#     3. video: the hashes of those frames must be equal; if not, the first
#        differing frame pair (NEW f, OLD f+360) is printed from the traces.
#        audio: the whole sample streams of both runs must agree, the shorter
#        being a prefix of the longer (AUDIO=strict: the streams must be
#        identical, the same length; test/gate.sh uses this for G9 builds,
#        whose streams are never empty; AUDIO=length: only as long, for a
#        NEW whose sound differs on purpose).  Per-frame audio cannot be compared:
#        libretro.c's audio_run reads a fractional samples-per-frame count
#        through an accumulator that also advances during splash frames
#        (which produce no samples), so the same sample stream is cut into
#        frames at a different phase.
#     A run that crashes (gbadrv killed, e.g. the baseline DRC on
#     gba-tests nes.gba) is reported as crash(old=RC@FRAMES,new=RC@FRAMES);
#     it counts as the same result ("same-crash") only if both crash, and
#     either before their traces diverge (nes.gba crashes inside OLD's splash)
#     or at the same game frame with equal traces (NEW f = OLD f+SHIFT).
#   OLD, NEW: archive names in $OUT/cores (e.g. gpsp_multicore-base and
#   gpsp_multicore).  W default 600, N default 1800 (the power-on jobs'
#   window).  CPU (default hc15xx), SHIFT (default 360; 0 when OLD and NEW
#   both have the splash: f0 is then 0), SHIFT_DELAY
#   (default 0: the joypad shift starts at frame f0 + SHIFT_DELAY), ROMS
#   (default: the homebrew, every gba-tests ROM and the Frog2000 gate ROMs of
#   test/roms), DETECT, CS_TIMEOUT (default 7200: seconds per qemu run; a
#   run that hangs, e.g. a DRC bug looping in translated code, ends as
#   rc 124 and counts as a crash).  Every run goes through qemu-mipsel-gate (guest
#   clock 0, empty environment: see test/hashes.sh) in its own empty
#   system/save directory, so no .sav or BIOS leaks between runs.
#   A NEW built with -DFROGOS_BIOS_READ (patch 0009) must pass gba-tests
#   bios.gba, which OLD does not: its last picture must be the one of
#   memory.gba, "All tests passed" (ROMS must hold both).  Of the Frog2000
#   gate ROMs memib.gba reads the BIOS too; there that address is replaced.
#   Writes $OUT/gba/splash/OLD-vs-NEW/{result.tsv,ROM.old,ROM.new} (per-frame
#   traces); exit 0 iff all equal.
#
#   Caveat: the splash is not a pure pause.  During each splash frame the
#   core still runs one execute_cycles slice of guest code with no timer,
#   DMA, video or IRQ events (update_gba returns early, MC/main.c:400-425),
#   so a game that spins on a counter can reach a different state; such ROMs
#   show up here as differences, not as a tool failure.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$HERE/test
. "$HERE/../common.sh"
OLD=$1; NEW=$2; W=${3:-600}; N=${4:-1800}
CPU=${CPU:-hc15xx}; SHIFT=${SHIFT:-360}; DETECT=${DETECT:-400}; SHIFT_DELAY=${SHIFT_DELAY:-0}
TMO=${CS_TIMEOUT:-7200}
QG=${QEMU_GATE:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate}
GBAROMS=${GBAROMS:-$FROG2000/build/roms/gba}
GBATESTS=${GBATESTS:-$FROG2000/build/ext/gba-tests}
GATEROMS=${GATEROMS:-$OUT/gba/roms}
"$T/roms/build.sh" "$GATEROMS" > /dev/null
ROMS=${ROMS:-$(ls "$GBAROMS"/*.gba "$GBATESTS"/*/*.gba "$GATEROMS"/*.gba)}
DO=$("$T/build-driver.sh" "$OLD"); DN=$("$T/build-driver.sh" "$NEW")
O=$OUT/gba/splash/$OLD-vs-$NEW
mkdir -p "$OUT/gba/splash"
exec 8>"$O.lock"
flock -n 8 || { echo "compare-splash.sh: another run is using $O" >&2; exit 2; }
rm -rf "$O"; mkdir -p "$O"
# q DRIVER ROM ARGS...: one gbadrv run, deterministic qemu, fresh empty
# system and save directory (also its cwd); exit status of the run.
q() {
	qd=$(mktemp -d "$O/.run.XXXXXX"); qrc=0
	(cd "$qd" && timeout "$TMO" "$QG" -cpu "$CPU" "$@" --system="$qd" --save="$qd") || qrc=$?
	rm -rf "$qd"; return $qrc
}
BR=0; grep -q -e '-DFROGOS_BIOS_READ\b' "$OUT/cores/$NEW.flags" 2>/dev/null && BR=1
printf 'rom\tf0\tW\tN\tvideo\taudio_stream\tfirst_video_diff\n' > "$O/result.tsv"
bad=0
for r in $ROMS; do
	k=$(basename "$r" .gba)
	if [ "$k" = memib ] && [ $BR = 1 ]; then
		# one of its 22 addresses is in the BIOS, where patch 0009 gives
		# another word on purpose (test/targeted.sh checks which): open bus
		# instead, so that everything else in it is still compared
		python3 -I - "$r" "$O/memib.gba" <<-'E' || exit 2
			import sys
			d = open(sys.argv[1], 'rb').read(); a = bytes.fromhex('0001000000010001')
			if d.count(a) != 1: sys.exit('compare-splash.sh: memib.gba: no BIOS address')
			open(sys.argv[2], 'wb').write(d.replace(a, a[4:] * 2))
		E
		r=$O/memib.gba
	fi
	rdo=0; rdn=0
	if [ "$SHIFT" = 0 ]; then f0=0; else
	q "$DO" "$r" --warmup=0 --frames="$DETECT" --trace="$O/$k.det-old" >/dev/null 2>&1 || rdo=$?
	q "$DN" "$r" --warmup=0 --frames="$DETECT" --trace="$O/$k.det-new" >/dev/null 2>&1 || rdn=$?
	# first frame present in both traces whose video differs
	f0=$(awk 'NR==FNR { o[$1]=$2; next } ($1 in o) && o[$1] != $2 { print $1; exit }' \
		"$O/$k.det-old" "$O/$k.det-new")
	fi
	if [ -z "$f0" ]; then
		lo=$(wc -l < "$O/$k.det-old"); ln=$(wc -l < "$O/$k.det-new")
		if [ "$rdo" != 0 ] && [ "$rdn" != 0 ]; then
			# both crash before they diverge (e.g. inside OLD's splash):
			# the same result as far as this test can tell
			v="same-crash(old=$rdo@$lo,new=$rdn@$ln)"
		elif [ "$rdo" != 0 ] || [ "$rdn" != 0 ]; then
			v="crash(old=$rdo@$lo,new=$rdn@$ln)"; bad=$((bad + 1))
		else
			v=no-divergence; bad=$((bad + 1))	# NEW still has the splash?
		fi
		printf '%s\t-\t%s\t%s\t%s\t-\t-\n' "$k" "$W" "$N" "$v" >> "$O/result.tsv"
		echo "$k: no divergence in the first $DETECT frames: $v"; continue
	fi
	[ "$SHIFT" = 0 ] || [ "$W" -gt "$f0" ] || { echo "$k: W=$W must exceed f0=$f0" >&2; exit 2; }
	WO=$((W + SHIFT))
	rco=0; rcn=0
	q "$DO" "$r" --warmup="$WO" --frames="$N" --hash-from="$WO" \
		--trace="$O/$k.old" --audio-raw="$O/$k.old.raw" >"$O/$k.old.out" 2>/dev/null || rco=$?
	q "$DN" "$r" --warmup="$W" --frames="$N" --hash-from="$W" \
		--input-shift="$SHIFT@$((f0 + SHIFT_DELAY))" --trace="$O/$k.new" \
		--audio-raw="$O/$k.new.raw" >"$O/$k.new.out" 2>/dev/null || rcn=$?
	ho=$(sed -n 's/^hash=v2 //p' "$O/$k.old.out"); hn=$(sed -n 's/^hash=v2 //p' "$O/$k.new.out")
	rm -f "$O/$k.old.out" "$O/$k.new.out"
	vo=${ho%% *}; vn=${hn%% *}
	# first frame pair (f >= W) whose video differs, from the traces
	first=$(awk -v s="$SHIFT" -v w="$W" 'NR==FNR { o[$1]=$2; next }
		$1 >= w && ($1+s) in o && o[$1+s] != $2 { print "new " $1 " / old " $1+s; exit }' \
		"$O/$k.old" "$O/$k.new")
	v=equal
	if [ "$rco" != 0 ] || [ "$rcn" != 0 ]; then
		lo=$(($(wc -l < "$O/$k.old") - SHIFT)); ln=$(wc -l < "$O/$k.new")
		if [ "$rco" != 0 ] && [ "$rcn" != 0 ] && [ "$lo" = "$ln" ] && [ -z "$first" ]; then
			v="same-crash(rc=$rco,frame=$ln)"
		else
			v="crash(old=$rco@$lo,new=$rcn@$ln)"
		fi
	elif [ -z "$vo" ] || [ "$vo" != "$vn" ]; then
		v=DIFF
	fi
	# audio: identical streams up to the shorter one's end (cmp reports EOF)
	so=$(($(stat -c %s "$O/$k.old.raw") / 4)); sn=$(($(stat -c %s "$O/$k.new.raw") / 4))
	c=$(cmp "$O/$k.old.raw" "$O/$k.new.raw" 2>&1) && a="equal($so)" || case $c in
		*EOF*) a="prefix(old=$so,new=$sn)" ;;
		*differ*) b=$(echo "$c" | sed -n 's/.*byte \([0-9]*\).*/\1/p'); a="DIFF@sample$(((b - 1) / 4))" ;;
		*) a="cmp-error" ;;
	esac
	# patch 0009 changes the picture of one ROM on purpose: gba-tests bios.gba
	# reads the BIOS and stops at test 001 without it (checked after the loop)
	if [ "$k" = bios ] && [ $BR = 1 ]; then v2=equal; [ "$v" = equal ] || [ "$v" = DIFF ] || v2=$v; else v2=$v; fi
	if [ "${AUDIO:-}" = length ]; then
		[ "$so" = "$sn" ] || a="length(old=$so,new=$sn)"
		case $v2$a in *length*) bad=$((bad + 1)) ;; equal*|same-crash*) ;; *) bad=$((bad + 1)) ;; esac
	elif [ "${AUDIO:-}" = strict ]; then
		case $v2$a in equalequal*|same-crash*equal*) ;; *) bad=$((bad + 1)) ;; esac
	else
		case $v2$a in equalequal*|equalprefix*|same-crash*equal*|same-crash*prefix*) ;; *) bad=$((bad + 1)) ;; esac
	fi
	rm -f "$O/$k.old.raw" "$O/$k.new.raw"
	printf '%s\t%s\t%s\t%s\t%s\t%s\t%s\n' "$k" "$f0" "$W" "$N" "$v" "$a" "${first:--}" >> "$O/result.tsv"
	echo "$k: f0=$f0 video=$v audio=$a first_video_diff=${first:--}"
done
rm -f "$O"/*.det-old "$O"/*.det-new
if [ $BR = 1 ] && [ -f "$O/bios.new" ]; then
	# the last picture must be "All tests passed", the one of memory.gba
	p=$(awk 'END { print $2 }' "$O/bios.new"); q=$(awk 'END { print $2 }' "$O/memory.new" 2>/dev/null) || q=
	if [ -n "$p" ] && [ "$p" = "$q" ]; then echo "bios: all its tests pass (the picture of memory.gba)"
	else echo "bios: the last picture is not the one of memory.gba, \"All tests passed\""; bad=$((bad + 1)); fi
fi
echo "$O/result.tsv: $bad ROM(s) differ"
[ "$bad" = 0 ]

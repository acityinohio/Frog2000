#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/gate.sh [NEW [BASE]]
#   The Frog2000 PicoDrive gates (docs/design.md §7.3), under qemu-user.  NEW and BASE
#   name archives in $OUT/cores (default picodrive and picodrive-base, built
#   by ../build.sh and BASELINE=1 ../build.sh).  Both run with
#   picodrive_sound_rate=32000, the Frog2000 player's answer (docs/design.md §6.9), and
#   frogbench's input script and environment (test/pdtest.c).
#
#   V  video: the hash of every presented frame is identical, NEW vs BASE,
#      over FRAMES frames (default 1500) of every ROM.
#   A  audio: NEW's output is mono (L=R) and correlates >= 0.99 with BASE's
#      stereo output downmixed to mono (test/audiocmp.py), over the whole
#      run and in the worst 1 s window, at the same level (RMS gain within
#      5%: correlation alone is blind to level).
#   E  AV-enable: NEW answering GET_AUDIO_VIDEO_ENABLE with video off on a
#      fixed pattern (AVPATTERNS, default "rrs rss srr rsrss": every 3rd
#      frame, 2 of every 3, every 3rd at another phase, 3 of every 5) vs NEW
#      answering "render" on every frame: every rendered
#      frame has the same video hash, every skipped one is a dupe
#      (video_cb(NULL)), the audio is byte-identical, and the savestate is
#      identical after every frame, rendered or skipped (pdtest's state
#      hash on every frame; test/statediff.py names the differing bytes at
#      the first skipped frame that differs).
#   N  NEW without the AV call answered (frogbench's environment) renders
#      every frame, identical to the "render every frame" answer.
#   Note: PicoDrive's retro_serialize is not free of side effects (the
#   audio after a save differs from a run without saves, upstream as well),
#   so gate E compares two runs that both serialise after every frame, and
#   V, A and N use runs that never serialise.
#
#   ROMs: ROMS="a.bin b.md" or every .bin/.gen/.md/.smd in ROMDIR (default
#   the frogbench SD card's genesis directory) and in EXTDIR (default
#   $FROG2000_EXT/md/roms: public test/demo ROMs fetched outside the repo,
#   e.g. SGDK's prebuilt samples, MIT, which add stereo-panned FM/PSG/PCM
#   music, shadow/highlight, H-int scaling and line scroll), plus the
#   generated cartridges (own 68000 code, no third-party data; SYNTH=0 drops
#   them, except fmpan, which is always added):
#     fmpan   test/mkfmrom.py: hard-panned FM, DAC and PSG (the homebrew
#             bench ROMs only use centre-panned FM, where a pan-blind mono
#             mix would pass unnoticed);
#     fmclip  test/mkfmclip.py: six FM channels at full level, the stereo
#             mix saturates;
#     videdge test/mkvidedge.py: mid-frame H40<->H32 and V30->V28 switches,
#             windows, S/H, raster palette, BG-colour DMA, interlace (the
#             renderer leaves output pixels unwritten: gate E's hard case);
#     static  test/mkstaticrom.py: frames without VDP writes (line reuse);
#     colscroll test/mkcolscroll.py: 2-cell column vscroll with fine
#             hscroll on H32/H40/window/interlace lines (DrawLayer's VSRAM
#             scratch store, held in the savestate: gate E's state check);
#     spritesync test/mkspritesync.py: VDP writes on nearly every line, and
#             between them the sprites change in every way there is (0005);
#     mastersys.sms, gamegear.gg  test/mksmsrom.py: every picture mode of
#             the Master System, line interrupts, sprites, the paged ROM,
#             PSG tones; on the Game Gear with each tone on its own side.
#   And the free Master System games that tools/pr-speed.py has fetched
#   (tools/pr-roms.tsv, PR_ROMS, default build/ext/pr-roms), when they are
#   there (SMS=0 leaves them out).
#   JOBS ROMs (default 2) run at once.
#   CPU: QEMU/QEMU_CPU; default the HC15xx model ($OUT/qemu-hc15xx, built by
#   tools/qemu-hc15xx/build.sh: MIPS32r1 + ext/ins, the other r2
#   instructions trap) when it is built, else $WORK's qemu-user as 24Kc.
#   Work files: $OUT/small/pdgate/.  Prints one line per check and
#   "GATES PASS" / "GATES FAIL"; exit status 0 only when all pass.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-picodrive}
BASE=${2:-picodrive-base}
FRAMES=${FRAMES:-1500}
AVPATTERNS=${AVPATTERNS:-rrs rss srr rsrss}
if [ -z "${QEMU:-}" ] && [ -x "$OUT/qemu-hc15xx/inst/bin/qemu-mipsel" ]; then
	QEMU=$OUT/qemu-hc15xx/inst/bin/qemu-mipsel; QEMU_CPU=${QEMU_CPU:-hc15xx}
fi
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
QEMU_CPU=${QEMU_CPU:-24Kc}
ROMDIR=${ROMDIR:-$FROG2000/build/roms/genesis}
EXTDIR=${EXTDIR:-${FROG2000_EXT:-$FROG2000/build/ext}/md/roms}
JOBS=${JOBS:-2}
W=$OUT/small/pdgate
mkdir -p "$W"
PY="python3 -I"
OPT="--opt picodrive_sound_rate=32000"

fail=0
res() { # STATUS TEXT
	echo "$1 $2"
	[ "$1" = PASS ] || fail=1
}
run() { # NAME ROM TAG [pdtest args...]  (run_*: sh has no locals)
	run_n=$1; run_r=$2; run_t=$3; shift 3
	rm -f "$W/$run_t.vlog" "$W/$run_t.raw" "$W/$run_t.out"   # never compare stale files
	"$QEMU" -cpu "$QEMU_CPU" "$OUT/small/pdtest-$run_n" "$run_r" --frames="$FRAMES" $OPT \
		--vlog="$W/$run_t.vlog" --audio="$W/$run_t.raw" "$@" > "$W/$run_t.out" 2>"$W/$run_t.err" || {
		res FAIL "$(basename "$run_r"): pdtest failed: $run_n $*: $(tail -1 "$W/$run_t.err")"; return 1; }
}
# first frame whose video line ("F video HASH", "F dupe", "F none") differs
# between two vlogs, state lines aside ("-" if none)
firstdiff() {
	grep -v ' state ' "$1" > "$2.fd1" || true   # named after NEW's log: ROMs run side by side
	grep -v ' state ' "$2" > "$2.fd2" || true
	awk 'NR == FNR { a[FNR] = $0; n = FNR; next }
		!found && a[FNR] != $0 { split($0, x, " "); d = x[1]; found = 1 }
		END { if (!found && FNR != n) { d = "length"; found = 1 }
		      print found ? d : "-" }' "$2.fd1" "$2.fd2"
}

# gate_one ROM: every check on one ROM (run by the dispatcher below, JOBS
# ROMs at once; each ROM's lines go to $W/<rom>.res).
gate_one() {
	r=$1
	b=$(basename "$r"); b=${b%.*}
	run "$BASE" "$r" "$b.base"
	run "$NEW" "$r" "$b.new"
	run "$NEW" "$r" "$b.avall0" --avall
	run "$NEW" "$r" "$b.avall" --avall --state-every=1

	# V: every frame's video hash
	nb=$(grep -c ' video ' "$W/$b.base.vlog" || true)
	nn=$(grep -c ' video ' "$W/$b.new.vlog" || true)
	d=$(firstdiff "$W/$b.base.vlog" "$W/$b.new.vlog")
	hb=$(sed -n 's/.*video_hash=\([0-9a-f]*\).*/\1/p' "$W/$b.base.out")
	hn=$(sed -n 's/.*video_hash=\([0-9a-f]*\).*/\1/p' "$W/$b.new.out")
	if [ "$d" = - ] && [ "$nb" = "$FRAMES" ] && [ "$nn" = "$FRAMES" ] && [ "$hb" = "$hn" ]; then
		res PASS "V $b: $nn/$FRAMES frames identical, video_hash=$hn"
	else
		res FAIL "V $b: rendered base=$nb new=$nn first differing frame=$d hash base=$hb new=$hn"
	fi

	# A: mono, corr >= 0.99 against the base downmix
	if a=$($PY "$HERE/test/audiocmp.py" "$W/$b.base.raw" "$W/$b.new.raw" --min-corr=0.99); then
		res PASS "A $b: $a"
	else
		res FAIL "A $b: $a"
	fi

	# N: no AV answer == "render every frame" answer (neither run
	# serialises: PicoDrive's retro_serialize has side effects on later
	# audio, upstream too, so E compares two runs that both serialise
	# after every frame)
	if cmp -s "$W/$b.new.raw" "$W/$b.avall0.raw" &&
	   [ "$(firstdiff "$W/$b.new.vlog" "$W/$b.avall0.vlog")" = - ]; then
		res PASS "N $b: unanswered AV call renders every frame (= --avall)"
	else
		res FAIL "N $b: unanswered AV call differs from --avall"
	fi

	# E: skip patterns vs render-all
	for p in $AVPATTERNS; do
		t=$b.av-$p
		# video and audio from runs without saves; states from a second
		# pair of runs that save after every frame
		run "$NEW" "$r" "$t.nost" --avpattern="$p"
		run "$NEW" "$r" "$t" --avpattern="$p" --state-every=1
		v=$(paste -d' ' "$W/$b.avall0.vlog" "$W/$t.nost.vlog" | awk -v pat="$p" '
			function skipped(f) { return substr(pat, f % length(pat) + 1, 1) == "s" }
			skipped($1) && $5 != "dupe" { bad++ }
			!skipped($1) && ($2 != "video" || $5 != "video" || $3 != $6) { bad++ }
			END { print bad + 0 }')
		# frame lines "F video H" / "F dupe"; state lines "F state H M" (M:
		# hash with Pico.m.dirtyPal masked).  avall first, so in the pasted
		# line the skip run's fields start at $4 (frame) or $5 (state).
		paste -d' ' "$W/$b.avall.vlog" "$W/$t.vlog" | awk -v pat="$p" -v out="$W/$t.chk" '
			function skipped(f) { return substr(pat, f % length(pat) + 1, 1) == "s" }
			$2 == "video" {
				if (skipped($1)) { ns++; if ($5 != "dupe") bad++ }
				else { nr++; if ($5 != "video" || $3 != $6) bad++ }
			}
			$2 == "state" {
				if (!skipped($1)) { if ($3 != $7) rsd++ }
				else {
					if ($4 != $8) smd++
					if ($3 != $7) { sd++; if (first == "") first = $1 }
				}
			}
			END { printf "rendered=%d skipped=%d video_bad=%d state_diff_rendered=%d state_diff_skipped=%d state_diff_skipped_masked=%d first_skipped_state_diff=%s\n",
				nr, ns, bad + 0, rsd + 0, sd + 0, smd + 0, first == "" ? "-" : first > out }'
		c=$(cat "$W/$t.chk")
		ok=1
		case $c in *" video_bad=0 "*) ;; *) ok=0 ;; esac
		case $c in *" state_diff_rendered=0 "*) ;; *) ok=0 ;; esac
		case $c in *" state_diff_skipped=0 "*) ;; *) ok=0 ;; esac
		[ "$v" = 0 ] || { ok=0; c="$c unsaved_video_bad=$v"; }
		cmp -s "$W/$b.avall0.raw" "$W/$t.nost.raw" || { ok=0; c="$c audio=DIFFERS"; }
		cmp -s "$W/$b.avall.raw" "$W/$t.raw" || { ok=0; c="$c audio_with_saves=DIFFERS"; }
		f=$(echo "$c" | sed -n 's/.*first_skipped_state_diff=\([0-9-]*\).*/\1/p')
		if [ "$f" != - ]; then
			# diagnostics: which savestate bytes differ (a FAIL either way)
			rm -f "$W/$t.sa" "$W/$t.sb"
			"$QEMU" -cpu "$QEMU_CPU" "$OUT/small/pdtest-$NEW" "$r" --frames=$((f + 1)) $OPT --avall \
				--state-dump="$f:$W/$t.sa" >/dev/null 2>&1 || true
			"$QEMU" -cpu "$QEMU_CPU" "$OUT/small/pdtest-$NEW" "$r" --frames=$((f + 1)) $OPT --avpattern="$p" \
				--state-dump="$f:$W/$t.sb" >/dev/null 2>&1 || true
			s=$($PY "$HERE/test/statediff.py" "$W/$t.sa" "$W/$t.sb" | tail -1) || true
			ok=0; c="$c frame $f: $s"
		fi
		if [ $ok = 1 ]; then res PASS "E $b pattern=$p: $c audio=identical"
		else res FAIL "E $b pattern=$p: $c"; fi
	done
	return $fail
}

if [ "${GATE_ONE:-}" ]; then
	gate_one "$GATE_ONE" > "$W/$(basename "${GATE_ONE%.*}").res" 2>&1
	exit $?
fi

"$HERE/test/link.sh" "$NEW" >/dev/null
"$HERE/test/link.sh" "$BASE" >/dev/null
$PY "$HERE/test/mkfmrom.py" "$W/fmpan.bin" >/dev/null
if [ -z "${ROMS:-}" ]; then
	ROMS=$(for d in "$ROMDIR" "$EXTDIR"; do [ -d "$d" ] && find "$d" -maxdepth 1 -type f \( -name '*.bin' -o -name '*.gen' -o -name '*.md' -o -name '*.smd' \); done | sort)
	if [ "${SYNTH:-1}" = 1 ]; then
		$PY "$HERE/test/mkfmclip.py" "$W/fmclip.bin" >/dev/null
		$PY "$HERE/test/mkvidedge.py" "$W/videdge.bin" >/dev/null
		$PY "$HERE/test/mkstaticrom.py" "$W/static.bin" >/dev/null
		$PY "$HERE/test/mkcolscroll.py" "$W/colscroll.bin" >/dev/null
		$PY "$HERE/test/mkspritesync.py" "$W/spritesync.bin" >/dev/null
		$PY "$HERE/test/mksmsrom.py" "$W/mastersys.sms" >/dev/null
		$PY "$HERE/test/mksmsrom.py" "$W/gamegear.gg" >/dev/null
		ROMS="$ROMS $W/fmclip.bin $W/videdge.bin $W/static.bin $W/colscroll.bin $W/spritesync.bin $W/mastersys.sms $W/gamegear.gg"
	fi
	d=${PR_ROMS:-$FROG2000/build/ext/pr-roms}
	if [ "${SMS:-1}" = 1 ] && [ -d "$d" ]; then
		ROMS="$ROMS $(find "$d" -maxdepth 1 -type f \( -name '*.sms' -o -name '*.gg' \) | sort)"
	fi
fi
case " $ROMS " in *" $W/fmpan.bin "*) ;; *) ROMS="$ROMS $W/fmpan.bin" ;; esac
echo "gate: NEW=$NEW BASE=$BASE frames=$FRAMES rate=32000 qemu=$QEMU -cpu $QEMU_CPU roms=$(echo $ROMS | wc -w)"
for r in $ROMS; do rm -f "$W/$(basename "${r%.*}").res"; done
# shellcheck disable=SC2086
printf '%s\n' $ROMS | NEW=$NEW BASE=$BASE FRAMES=$FRAMES AVPATTERNS="$AVPATTERNS" QEMU=$QEMU QEMU_CPU=$QEMU_CPU \
	xargs -P "$JOBS" -I{} env GATE_ONE={} "$0" "$NEW" "$BASE" || true
for r in $ROMS; do
	f=$W/$(basename "${r%.*}").res
	if [ -s "$f" ]; then cat "$f"; else res FAIL "$(basename "$r"): no result"; fi
	grep -q '^FAIL' "$f" 2>/dev/null && fail=1
done
if [ $fail = 0 ]; then echo "GATES PASS"; else echo "GATES FAIL"; fi
exit $fail

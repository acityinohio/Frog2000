#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gambatte/test/gates.sh: the Gambatte gates (docs/design.md §7, §7.3)
# under qemu-user, on every GB/GBC ROM we have.
#
#   gates.sh [NEW [REF [MODE]]]
#     NEW   archive name under $OUT/cores (default gambatte)
#     REF   reference archive (default gambatte-base)
#     MODE  mono   video hash identical (frogbench, warmup 300 + 1200 frames)
#                  and the mono gate: NEW's audio equals (L+R)/2 of REF's
#                  stereo audio within +-1 LSB per sample, NEW L == R, same
#                  length (gbdump --audio over 1500 frames, monocmp);
#           exact  video hash and audio hash identical (frogbench), plus
#                  identical gbdump audio streams: for changes on top of the
#                  mono build (REF = a mono build).
#     Default MODE: mono if REF is gambatte-base, else exact.
#   Each ROM runs with the option sets in OPTSETS (default "none frog2000"):
#   "none" (GET_VARIABLE answers nothing: frogbench's and the research
#   numbers' setting), "frog2000" (docs/design.md §6.9 fixed options) and, on request,
#   "cc" (frog2000 + gambatte_audio_resampler=cc: the cosine resampler path
#   stays stereo in every Frog2000 build, so it is always compared exactly).
#   Env: FRAMES (1200), WARMUP (300), JOBS (4), ROMS (NEWLINE-separated
#   list of files, since paths may contain spaces; default: the bench
#   GB/GBC ROMs + every .gb/.gbc under $EXT), FB (1; 0 skips the two
#   frogbench runs per job: the video gate then rests on gbdump's
#   hash_v2 video hash over all WARMUP+FRAMES frames; mono mode only),
#   TAG (suffix for the results file, e.g. to keep several ROM sets).
# Needs the frogbench binaries $OUT/bench/qemu/frogbench-<bench name> of
# both archives (build.sh links them).  Results: $OUT/small/gates-NEW-vs-REF.txt
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-gambatte}; REF=${2:-gambatte-base}
MODE=${3:-}; [ -n "$MODE" ] || { [ "$REF" = gambatte-base ] && MODE=mono || MODE=exact; }
FRAMES=${FRAMES:-1200}; WARMUP=${WARMUP:-300}; JOBS=${JOBS:-4}
OPTSETS=${OPTSETS:-none frog2000}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
BENCHROMS=$FROG2000/build/roms
EXT=${EXT:-$FROG2000/build/ext}
SM=$OUT/small; mkdir -p "$SM"
bname() { case $1 in gambatte) echo gambatte-frog2000 ;; *) echo "$1" ;; esac; }
FBN=$OUT/bench/qemu/frogbench-$(bname "$NEW"); FBR=$OUT/bench/qemu/frogbench-$(bname "$REF")
[ -x "$FBN" ] && [ -x "$FBR" ] || { echo "missing $FBN or $FBR (run build.sh)" >&2; exit 1; }

# Host comparison tool and the qemu dump drivers.
gcc -O2 -std=c11 -Wall -Wextra -o "$SM/monocmp.tmp$$" "$HERE/test/monocmp.c" && mv -f "$SM/monocmp.tmp$$" "$SM/monocmp"
mkdump() { # archive name (private temporaries + rename: gates may run concurrently)
	build_lrc
	t=$SM/gbdump-$1.tmp$$
	${X}gcc $(core_flags O2) -std=c11 -Wall -Wextra -I"$LRINC" -c "$HERE/test/gbdump.c" -o "$t.o"
	${X}g++ $(core_flags O2) -static -no-pie -Wl,--gc-sections -o "$t" \
		"$t.o" "$OUT/cores/$1.a" "$OUT/cores/lrc.a" -lm 2>&1 |
		grep -v 'linking abicalls files with non-abicalls' || true
	test -x "$t"; mv -f "$t" "$SM/gbdump-$1"; rm -f "$t.o"
}
mkdump "$NEW"; mkdump "$REF"

if [ -z "${ROMS:-}" ]; then
	ROMS=$(ls "$BENCHROMS"/gb/* "$BENCHROMS"/gbc/*; find "$EXT" \( -iname '*.gb' -o -iname '*.gbc' \) | sort)
fi
FB=${FB:-1}; [ "$FB" = 1 ] || [ "$MODE" = mono ] || { echo "FB=0 needs MODE=mono" >&2; exit 2; }
W=$SM/gates-$NEW-vs-$REF${TAG:+-$TAG}; rm -rf "${W:?}.d"; mkdir -p "$W.d"
# one job per ROM x option set; ROM paths may contain spaces.
i=0
printf '%s\n' "$ROMS" | while IFS= read -r rom; do
	[ -n "$rom" ] || continue
	[ -f "$rom" ] || { echo "gates.sh: no such ROM: $rom (ROMS is newline-separated)" >&2; exit 1; }
	for os in $OPTSETS; do i=$((i + 1)); printf '%s\t%s\t%s\n' "$i" "$os" "$rom"; done
done > "$W.d/jobs" || exit 1

cat > "$W.d/job.sh" <<'J'
#!/bin/sh
# job.sh N OPTSET ROM  (env: QEMU FBN FBR DN DR FRAMES WARMUP MODE MONOCMP D)
set -u
n=$1; os=$2; rom=$3
set --
m=$MODE
case $os in frog2000|cc) set -- --opt gambatte_gb_colorization=disabled \
	--opt "gambatte_gbc_color_correction=GBC only" --opt gambatte_gb_bootloader=disabled ;; esac
[ "$os" = cc ] && { set -- "$@" --opt gambatte_audio_resampler=cc; m=exact; }
if [ "$FB" = 1 ]; then
	hn=$("$QEMU" -cpu 24Kc "$FBN" "$rom" --warmup="$WARMUP" --frames="$FRAMES" "$@" 2>/dev/null | sed -n 's/^hash=v2 //p')
	hr=$("$QEMU" -cpu 24Kc "$FBR" "$rom" --warmup="$WARMUP" --frames="$FRAMES" "$@" 2>/dev/null | sed -n 's/^hash=v2 //p')
	vn=${hn%% *}; vr=${hr%% *}
else
	hn=-; hr=-; vn=nofb; vr=nofb
fi
total=$((WARMUP + FRAMES))
"$QEMU" -cpu 24Kc "$DN" "$rom" --frames="$total" --audio="$D/$n.new.raw" "$@" > "$D/$n.new.out" 2>/dev/null
"$QEMU" -cpu 24Kc "$DR" "$rom" --frames="$total" --audio="$D/$n.ref.raw" "$@" > "$D/$n.ref.out" 2>/dev/null
dvn=$(sed -n 's/^hash=v2 video_hash=\([0-9a-f]*\).*/\1/p' "$D/$n.new.out")
dvr=$(sed -n 's/^hash=v2 video_hash=\([0-9a-f]*\).*/\1/p' "$D/$n.ref.out")
v=FAIL; [ -n "$vn" ] && [ "$vn" = "$vr" ] && [ -n "$dvn" ] && [ "$dvn" = "$dvr" ] && v=ok
[ "$FB" = 1 ] || { vn=gbdump:$dvn; vr=gbdump:$dvr; }
if [ "$m" = mono ]; then
	a=$("$MONOCMP" "$D/$n.ref.raw" "$D/$n.new.raw" | tr '\n' ' ')
	case $a in *PASS*) as=ok ;; *) as=FAIL ;; esac
else
	an=${hn#* }; ar=${hr#* }
	as=FAIL; [ -n "$an" ] && [ "$an" = "$ar" ] && cmp -s "$D/$n.ref.raw" "$D/$n.new.raw" && as=ok
	a="frogbench $an vs $ar; gbdump streams $(cmp -s "$D/$n.ref.raw" "$D/$n.new.raw" && echo equal || echo differ)"
fi
rm -f "$D/$n.new.raw" "$D/$n.ref.raw"
printf '%s video=%s audio=%s opts=%s rom=%s | %s %s | %s\n' "$n" "$v" "$as" "$os" "${rom##*/}" "$vn" "$vr" "$a"
J
chmod +x "$W.d/job.sh"
export QEMU FBN FBR FRAMES WARMUP MODE FB
export DN=$SM/gbdump-$NEW DR=$SM/gbdump-$REF MONOCMP=$SM/monocmp D=$W.d
tr '\n' '\0' < "$W.d/jobs" | xargs -0 -P "$JOBS" -I{} sh -c 'IFS="	"; set -- $1; exec "$D/job.sh" "$1" "$2" "$3"' _ {} |
	sort -n > "$W.txt"
n=$(wc -l < "$W.txt")
vf=$(grep -c 'video=FAIL' "$W.txt" || true); af=$(grep -c 'audio=FAIL' "$W.txt" || true)
echo "gates $NEW vs $REF mode=$MODE frames=$WARMUP+$FRAMES: $n runs, video FAIL $vf, audio FAIL $af ($W.txt)"
[ "$vf" = 0 ] && [ "$af" = 0 ]

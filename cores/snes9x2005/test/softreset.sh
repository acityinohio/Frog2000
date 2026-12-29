#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/softreset.sh [ARCHIVE]   (default snes9x2005)
# test/softreset.sh mut [NAME...]
#   A reset of the sound chip leaves the volumes alone (patch 0040).  The nine variants of
#   test/softreset.py, 60 frames each:
#     1 2 3 4 7   the sound of variant 0, which has no reset, sample by sample
#     5           silence after the reset, sound before it
#     0 6 8       the sound of the original core: without a reset nothing has changed
#     old state   7, saved by the core without 0040 (it holds the wrong volume) while the voice sounds: goes on with
#                 the sound of this core
#     state       8, saved and loaded: goes on as if it had not been
#   Runs tools/pr-run.c with $OUT/cores/ARCHIVE.a, the original and the core without 0040; the last two are built
#   once.  Some seconds, and half a minute for the two builds.
#   mut: the shipped core with each patch of test/resetmut/, and the core without 0040 (-DFROGOS_NO_KEEP_VOLUMES), must
#   all fail.
#   Exit 0: good; 1: a difference, or a mutant that nothing caught; 2: could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
DEFS0=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
mkdir -p "$OUT/snes"
D=$(mktemp -d "$OUT/snes/softreset.XXXXXX"); trap 'rm -rf "$D"' EXIT

if [ "${1:-}" = mut ]; then
	shift; rc=0
	[ $# -ge 1 ] || set -- none $(cd "$HERE/test/resetmut" && ls *.patch | sed 's/\.patch$//')
	for m in "$@"; do
		V=resetmut-$m x= p=$HERE/test/resetmut/$m.patch
		[ "$m" != none ] || { x=-DFROGOS_NO_KEEP_VOLUMES p=; }
		VARIANT=$V DEFS="$DEFS0 $x" EXTRA_PATCHES=$p ORDER= NOBENCH=1 sh "$HERE/build.sh" > "$D/log" 2>&1 ||
			{ tail -5 "$D/log" >&2; echo "MUT $m BUILD FAILED"; rc=1; continue; }
		s=0; sh "$0" "snes9x2005-$V" > "$D/log" 2>&1 || s=$?
		case $s in
		1) echo "MUT $m KILLED:" $(sed -n 's/^\(.*\) BAD.*/\1;/p' "$D/log") ;;
		0) echo "MUT $m SURVIVED"; rc=1 ;;
		*) echo "MUT $m ERROR: $(tail -1 "$D/log")"; rc=1 ;;
		esac
		rm -rf "$TREES/snes9x2005-$V" "$OUT/cores/snes9x2005-$V".*
	done
	exit $rc
fi

A=${1:-snes9x2005}
[ -f "$OUT/cores/$A.a" ] || { echo "no $OUT/cores/$A.a" >&2; exit 2; }
[ -x "$QEMU" ] || { echo "no $QEMU (tools/fetch.sh --qemu)" >&2; exit 2; }
[ -f "$OUT/cores/lrc.a" ] || build_lrc
[ -f "$OUT/cores/snes9x2005-base.a" ] || BASELINE=1 NOBENCH=1 sh "$HERE/build.sh" > "$D/log" 2>&1 || { tail -5 "$D/log" >&2; exit 2; }
O=$OUT/cores/snes9x2005-loudref.a
if [ ! -f "$O" ] || [ -n "$(find "$HERE/patches" "$HERE/build.sh" -newer "$O")" ]; then
	VARIANT=loudref DEFS="$DEFS0 -DFROGOS_NO_KEEP_VOLUMES" ORDER= NOBENCH=1 sh "$HERE/build.sh" > "$D/log" 2>&1 ||
		{ tail -5 "$D/log" >&2; exit 2; }
fi
for f in tools/pr-run.c lib/src/frog_coreopts.c; do
	${X}gcc -O2 -w -DPR_CORE='"snes9x2005"' -I"$LRINC" -I"$FROG2000/lib/include" -c "$FROG2000/$f" -o "$D/$(basename "$f").o" || exit 2
done
for a in "$A" snes9x2005-base snes9x2005-loudref; do
	${X}g++ -static -no-pie -Wl,--gc-sections -Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime -o "$D/$a" \
		"$D"/*.c.o "$OUT/cores/$a.a" "$OUT/cores/lrc.a" -lm 2> "$D/ld.log" || { cat "$D/ld.log" >&2; exit 2; }
done
for v in 0 1 2 3 4 5 6 7 8; do python3 -B -I "$HERE/test/softreset.py" "$D/$v.sfc" --variant $v || exit 2; done
python3 -I - "$QEMU" "$D" "$A" <<'E'
import struct
import subprocess
import sys

qemu, d, new = sys.argv[1:]
FRAMES, MIDDLE = 60, 40


def stop(why):
    print("softreset:", why, file=sys.stderr)
    sys.exit(2)


def run(core, variant, *more):
    """the sound of each frame, and the state"""
    p = subprocess.run([qemu, "-cpu", "24Kc", d + "/" + core, "%s/%d.sfc" % (d, variant), *more],
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=300)
    sound, state, i = [], None, 0
    while i + 16 <= len(p.stdout):
        _, kind, _, n = struct.unpack_from("<4I", p.stdout, i)
        body = p.stdout[i + 16:i + 16 + n]
        i += 16 + n
        if kind == ord("F"):
            sound.append(b"")
        elif kind == ord("A"):
            sound[-1] += body
        elif kind == ord("S"):
            state = body
    if p.returncode or i != len(p.stdout):
        stop("%s does not run variant %d" % (core, variant))
    return sound, state


def loud(sound):
    return max((abs(x) for x, in struct.iter_unpack("<h", b"".join(sound))), default=0)


def say(name, wrong):
    print(name, "BAD: " + wrong if wrong else "ok")
    return bool(wrong)


ALL = "--frames=%d" % FRAMES, "--save=%d" % MIDDLE
try:
    got = {v: run(new, v, *ALL) for v in range(9)}
    if len(got[0][0]) != FRAMES or loud(got[0][0][MIDDLE:]) < 1000:
        stop("variant 0 has no sound")
    bad = 0
    for v in (0, 6, 8):
        bad += say("variant %d" % v, got[v][0] != run("snes9x2005-base", v, ALL[0])[0] and "not the sound of the original")
    for v in (1, 2, 3, 4, 7):
        bad += say("variant %d" % v, got[v][0] != got[0][0] and
                   "not the sound without a reset (largest sample %d, not %d)" % (loud(got[v][0]), loud(got[0][0])))
    bad += say("variant 5", loud(got[5][0]) < 1000 and "no sound before the reset" or
               loud(got[5][0][MIDDLE:]) > 0 and "the voice goes on after the reset")
    for name, v, core in ("old state", 7, "snes9x2005-loudref"), ("state", 8, new):
        with open(d + "/state", "wb") as f:
            f.write(run(core, v, *ALL)[1])
        rest = run(new, v, "--frames=%d" % (FRAMES - MIDDLE), "--load=%s/state" % d)[0]
        bad += say(name, rest != got[v][0][MIDDLE:] and
                   "goes on with another sound (largest sample %d, not %d)" % (loud(rest), loud(got[v][0][MIDDLE:])))
except (OSError, subprocess.TimeoutExpired, TypeError) as e:
    stop(e)
print("softreset: %d bad" % bad)
sys.exit(bad > 0)
E

#!/bin/sh
# SPDX-License-Identifier: MIT
#
# bench/build.sh: the Frog2000 benchmark suite (docs/design.md §8).
#
# Outputs:
#   $OUT/bench/device/frogbench-run    device: static PIE (rcrt1, nommu_new
#                                      allocator via --wrap, libfrog.a,
#                                      libhcge.a), checked with
#                                      tools/audit.sh
#   $OUT/bench/device/audiotest        device: the sound driver's exerciser
#                                      for the QEMU gates s18/s19
#                                      (audiotest.c; plain C, no libfrog:
#                                      it must fit the boot image's
#                                      initramfs slot in place of the
#                                      launcher)
#   $OUT/bench/device/soundpick        device: the Sound picker (sound
#                                      configurations; soundpick.c, tool
#                                      job), linked as frogbench-run
#   $OUT/bench/qemu/frogbench-run      MIPS -DFROG_HOST, static, for
#                                      qemu-mipsel: libfrog's stand-ins for
#                                      the pad, ADC, backlight and screen,
#                                      FROG_SD=$OUT/bench/fx/sd and
#                                      FROG_TMP_DIR=$OUT/bench/fx/tmp (the
#                                      tests' fixture tree)
#   $OUT/bench/{device,qemu}/frogbench-<core>-frog2000 for gambatte, quicknes,
#                                      genesis, snes, gpsp_multicore, pce_fast:
#                                      the Frog2000 frogbench (link-frogbench.sh)
#                                      on $OUT/cores/<core>.a, else
#                                      <core>-base.a, else a private baseline
#                                      build (player/priv-core.sh)
#   $OUT/bench/{device,qemu}/frogbench-snes-ref1, frogbench-genesis-ref1
#                                      the Frog2000 frogbench on
#                                      $OUT/cores/snes-ref1.a and
#                                      genesis-ref1.a, the simple versions
#                                      of our two cores in C (the judges
#                                      for the fast ones; not on the card),
#                                      when present; the same with
#                                      snes9x2005-ref6.a, for the Super NES
#                                      core before ours
#   $OUT/bench/device/<baseline>       the five baseline binaries copied from
#                                      $BASELINE_DIR (default
#                                      build/baseline);
#                                      a missing one is rebuilt: the
#                                      baseline frogbench.c
#                                      (baseline/frogbench.c) on the core's
#                                      baseline archive (marked .rebuilt);
#                                      baseline/README.md has the recipe that
#                                      reproduces them exactly
#   $OUT/bench/build-info.txt          archive and sha256 of every binary
#
# Environment: OUT (or FROG2000_OUT), TC, FROG2000_WORK, BASELINE_DIR.
# Idempotent; outputs are built in a temporary directory (or as .tmp files)
# and moved into place.  Fails on any compiler or linker warning in our
# sources.
set -eu
unset CDPATH   # cd must not print or pick another directory (HERE below)

HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
REPO=$FROG2000
LIB=$FROG2000/lib
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
LGCC=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
WORK=${FROG2000_WORK:-$FROG2000/build/in}
FRONT=$WORK/frog2k-linux-frontend
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
BASELINE_DIR=${BASELINE_DIR:-$FROG2000/build/baseline}
BASELINES=${BENCH_BASELINES-"frogbench-snes9x2005-pic-O2 frogbench-gpsp-multicore-shipped frogbench-picodrive-pic-O3 \
frogbench-quicknes-pic-O2 frogbench-gambatte-pic-O2"}   # BENCH_BASELINES= : none
CORES="gambatte quicknes genesis snes gpsp_multicore pce_fast"
FROG2000_OUT=$OUT
export OUT FROG2000_OUT TC FROG2000_WORK="$WORK"

[ -x "${X}gcc" ] || { echo "bench/build.sh: no MIPS toolchain at $TC" >&2; exit 1; }

D=$OUT/bench
FX=$D/fx
mkdir -p "$D/device" "$D/qemu" "$FX/sd" "$FX/tmp"

# ---- libfrog: build when missing or older than its sources ----
stale() { # ARCHIVE: missing or older than a libfrog source
	[ ! -f "$1" ] ||
	[ -n "$(find "$LIB/src" "$LIB/include" "$LIB/build.sh" "$LIB/tools" -newer "$1" 2>/dev/null | head -n 1)" ]
}
if stale "$OUT/lib/libfrog.a" || [ ! -f "$OUT/lib/libhcge.a" ] || [ ! -f "$OUT/lib/frog.cflags" ]; then
	( flock 9; JOBS=2 "$LIB/build.sh" ) 9>"$D/.libfrog.lock"
fi
if stale "$FX/lib/mipshost/libfrog.a" || [ ! -f "$FX/lib/mipshost/frog.cflags" ]; then
	mkdir -p "$FX/lib"
	JOBS=2 "$LIB/build.sh" --test-archives "$FX/lib" "$FX/sd" "$FX/tmp" > "$D/libtest.log" 2>&1 ||
		{ cat "$D/libtest.log" >&2; exit 1; }
fi

T=$(mktemp -d "$D/build.XXXXXX")
trap 'rm -rf "$T"' EXIT

# cc CC FLAGS SRC OBJ: compile; any compiler output fails the build.
cc() {
	# shellcheck disable=SC2086
	$1 $2 -c "$3" -o "$4" 2> "$4.log" || { cat "$4.log" >&2; exit 1; }
	if [ -s "$4.log" ]; then
		cat "$4.log" >&2
		echo "bench/build.sh: compiler output for $3 (warnings are errors)" >&2
		exit 1
	fi
}
# link_check LOG: fail on linker output other than the toolchain's abicalls note.
link_check() {
	if grep -v 'linking abicalls files with non-abicalls' "$1" | grep -q .; then
		cat "$1" >&2
		echo "bench/build.sh: linker warnings" >&2
		exit 1
	fi
}

WARN="-std=c11 -Wall -Wextra"

# ---- frogbench-run, device ----
cc "${X}gcc" "$(cat "$OUT/lib/frog.cflags") $WARN" "$HERE/frogbench-run.c" "$T/frogbench-run.o"
${X}g++ -O2 -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 \
	-c "$FRONT/src/nommu_new.cpp" -o "$T/nommu_new.o"
${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections \
	"$S/rcrt1.o" "$S/crti.o" "$LGCC/crtbeginS.o" "$T/frogbench-run.o" "$T/nommu_new.o" \
	"$OUT/lib/libfrog.a" "$OUT/lib/libhcge.a" -lm \
	-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free \
	"$LGCC/crtendS.o" "$S/crtn.o" -o "$T/frogbench-run" 2> "$T/link.log" ||
	{ cat "$T/link.log" >&2; exit 1; }
link_check "$T/link.log"
"$FROG2000/tools/audit.sh" "$T/frogbench-run"
mv -f "$T/frogbench-run" "$D/device/frogbench-run"
echo "bench/build.sh: device -> $D/device/frogbench-run ($(wc -c < "$D/device/frogbench-run") bytes)"

# ---- audiotest, device: the sound driver's exerciser (QEMU gates s18/s19) ----
# Plain C on libc alone (the placeholder launcher's recipe), stripped: the
# gates put it into the boot image in place of the launcher, and the
# initramfs slot has no room for a libfrog/libstdc++ link (1.2 MB).
cc "${X}gcc" "-Os -D_GNU_SOURCE -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -ffunction-sections -fdata-sections $WARN" \
	"$HERE/audiotest.c" "$T/audiotest.o"
${X}gcc -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections \
	"$S/rcrt1.o" "$S/crti.o" "$LGCC/crtbeginS.o" "$T/audiotest.o" -lc \
	"$LGCC/crtendS.o" "$S/crtn.o" -o "$T/audiotest" 2> "$T/alink.log" ||
	{ cat "$T/alink.log" >&2; exit 1; }
link_check "$T/alink.log"
"${X}strip" --strip-all "$T/audiotest"
"$FROG2000/tools/audit.sh" "$T/audiotest"
[ "$(wc -c < "$T/audiotest")" -le 131072 ] ||
	{ echo "bench/build.sh: audiotest is over 128 KiB: it will not fit the gates' boot image" >&2; exit 1; }
mv -f "$T/audiotest" "$D/device/audiotest"
echo "bench/build.sh: device -> $D/device/audiotest ($(wc -c < "$D/device/audiotest") bytes)"

# ---- soundpick, device (round 5: off the card, QEMU tests only; bench/dev/) ----
cc "${X}gcc" "$(cat "$OUT/lib/frog.cflags") $WARN" "$HERE/dev/soundpick.c" "$T/soundpick.o"
${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections \
	"$S/rcrt1.o" "$S/crti.o" "$LGCC/crtbeginS.o" "$T/soundpick.o" "$T/nommu_new.o" \
	"$OUT/lib/libfrog.a" "$OUT/lib/libhcge.a" -lm \
	-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free \
	"$LGCC/crtendS.o" "$S/crtn.o" -o "$T/soundpick" 2> "$T/slink.log" ||
	{ cat "$T/slink.log" >&2; exit 1; }
link_check "$T/slink.log"
"$FROG2000/tools/audit.sh" "$T/soundpick"
mv -f "$T/soundpick" "$D/device/soundpick"
echo "bench/build.sh: device -> $D/device/soundpick ($(wc -c < "$D/device/soundpick") bytes)"

# ---- frogbench-run, qemu (MIPS FROG_HOST) ----
DEV_NOINC=$(sed 's/ -I[^ ]*//g' "$OUT/lib/frog.cflags")
cc "${X}gcc" "$DEV_NOINC $(cat "$FX/lib/mipshost/frog.cflags") $WARN" "$HERE/frogbench-run.c" \
	"$T/frogbench-run-q.o"
${X}gcc -static -no-pie -Wl,--gc-sections -o "$T/frogbench-run-q" "$T/frogbench-run-q.o" \
	"$FX/lib/mipshost/libfrog.a" -lm 2> "$T/qlink.log" || { cat "$T/qlink.log" >&2; exit 1; }
link_check "$T/qlink.log"
mv -f "$T/frogbench-run-q" "$D/qemu/frogbench-run"
echo "bench/build.sh: qemu -> $D/qemu/frogbench-run (FROG_SD=$FX/sd)"

# ---- frogbench-<core>-frog2000 ----
archive_for() { # CORE -> archive path
	if [ -f "$OUT/cores/$1.a" ]; then
		echo "$OUT/cores/$1.a"
	elif [ -f "$OUT/cores/$1-base.a" ]; then
		echo "$OUT/cores/$1-base.a"
	else
		sh "$FROG2000/player/priv-core.sh" "$1" >&2
		echo "$OUT/ui-priv/cores/$1-base.a"
	fi
}
base_archive_for() { # CORE -> baseline archive path
	if [ -f "$OUT/cores/$1-base.a" ]; then
		echo "$OUT/cores/$1-base.a"
	else
		sh "$FROG2000/player/priv-core.sh" "$1" >&2
		echo "$OUT/ui-priv/cores/$1-base.a"
	fi
}
lock_for() { # CORE -> the lock the core's own build.sh holds around its links
	case $1 in
	picodrive|quicknes|pce_fast) echo "$OUT/cores/.lrc-link.lock" ;;
	*) echo "$OUT/cores/.$1-link.lock" ;;
	esac
}
sha() { sha256sum "$1" | cut -c1-16; }
INFO=$T/build-info.txt
: > "$INFO"
for core in $CORES; do
	A=$(archive_for "$core")
	[ -f "$A" ] || { echo "bench/build.sh: no archive for $core" >&2; exit 1; }
	flock "$(lock_for "$core")" "$HERE/link-frogbench.sh" "$A" "$core-frog2000" > "$T/link-$core.log" 2>&1 ||
		{ cat "$T/link-$core.log" >&2; exit 1; }
	tail -n 1 "$T/link-$core.log"
	echo "frogbench-$core-frog2000 archive=$A archive_sha=$(sha "$A") device_sha=$(sha "$D/device/frogbench-$core-frog2000")" >> "$INFO"
done

# ---- the references (tests here; not on the card) ----
# frogbench-snes-ref1: the Frog2000 frogbench on snes-ref1.a, our Super NES
# core with its simple processor, picture and sound in C.  It must print the
# hashes of the fast one and loads the same save states (test/run.py real):
#   VARIANT=ref1 CPU=c PICTURE=c SOUND=c NOBENCH=1 sh cores/frog2000-snes/build.sh
# frogbench-genesis-ref1: likewise for our core for Genesis, Master System and
# Game Gear:
#   VARIANT=ref1 CPU=c Z80=c PICTURE=c SOUND=c NOBENCH=1 sh cores/frog2000-genesis/build.sh
# frogbench-snes9x2005-ref6: the same for the Super NES core before ours,
# unoptimised.  Each is linked when its archive exists.
for r in snes-ref1 genesis-ref1 snes9x2005-ref6; do
	A=$OUT/cores/$r.a
	[ -f "$A" ] || continue
	flock "$(lock_for "${r%-ref*}")" "$HERE/link-frogbench.sh" "$A" "$r" \
		> "$T/link-$r.log" 2>&1 || { cat "$T/link-$r.log" >&2; exit 1; }
	tail -n 1 "$T/link-$r.log"
	echo "frogbench-$r archive=$A archive_sha=$(sha "$A") device_sha=$(sha "$D/device/frogbench-$r")" >> "$INFO"
done

# ---- baselines ----
core_of_baseline() {
	case $1 in
	frogbench-snes9x2005-*) echo snes9x2005 ;;
	frogbench-gpsp-multicore-*) echo gpsp_multicore ;;
	frogbench-picodrive-*) echo picodrive ;;
	frogbench-quicknes-*) echo quicknes ;;
	frogbench-gambatte-*) echo gambatte ;;
	esac
}
for b in $BASELINES; do
	if [ -f "$BASELINE_DIR/$b" ]; then
		cp -f "$BASELINE_DIR/$b" "$D/device/$b.tmp"
		"$FROG2000/tools/audit.sh" "$D/device/$b.tmp" > "$T/audit-$b.log" ||
			{ cat "$T/audit-$b.log" >&2; exit 1; }
		mv -f "$D/device/$b.tmp" "$D/device/$b"
		rm -f "$D/device/$b.rebuilt"
		echo "$b copied from $BASELINE_DIR sha=$(sha "$D/device/$b")" >> "$INFO"
	else
		core=$(core_of_baseline "$b")
		A=$(base_archive_for "$core")
		echo "bench/build.sh: $b missing in $BASELINE_DIR: rebuilding from $A" >&2
		FROGBENCH_SRC=$HERE/baseline/frogbench.c flock "$(lock_for "$core")" \
			"$HERE/link-frogbench.sh" "$A" "${b#frogbench-}" > "$T/link-$b.log" 2>&1 ||
			{ cat "$T/link-$b.log" >&2; exit 1; }
		echo "rebuilt: baseline frogbench.c on $A" > "$D/device/$b.rebuilt"
		echo "$b rebuilt from $A sha=$(sha "$D/device/$b")" >> "$INFO"
	fi
	echo "bench/build.sh: baseline $b"
done

echo "frogbench-run device_sha=$(sha "$D/device/frogbench-run") qemu_sha=$(sha "$D/qemu/frogbench-run")" >> "$INFO"
mv -f "$INFO" "$D/build-info.txt"
echo "bench/build.sh: done ($D/build-info.txt)"

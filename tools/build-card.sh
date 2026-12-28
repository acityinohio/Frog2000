#!/bin/bash
# SPDX-License-Identifier: MIT
#
# tools/build-card.sh [--dev] [--no-fetch] [--clean] [STEP...]
#
# Builds everything and packs the SD card: build/out/Frog2000-sdcard.zip.
# With --dev the development card, build/out/Frog2000-dev-sdcard.zip: the
# launcher shows Benchmark and /bench is on the card.  Nothing else differs.
#
# Run tools/fetch.sh first, or let this script do it (--no-fetch: do not).
# Steps, in this order; name some to run only those:
#     titles    title databases (tools/artpack, downloads once)
#     lib       the shared library
#     cores     the six emulator cores
#     launcher  the menu
#     players   one player for each core
#     bench     benchmark programs (only with --dev)
#     layout    puts the Super NES core where it was measured in the caches, checks it
#     images    the boot image and the fallback image
#     card      card tree, checks, zip
# Environment: JOBS (default: number of processors, at most 4), FROG2000_OUT
# (default build/out), FROG2000_WORK (default build/in), BENCH_BASELINES
# (names of frog2k's own benchmark programs to build and add, bench/build.sh;
# default none: they take ten minutes and the job list does not use them).
set -euo pipefail
FROG2000=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
export FROG2000_OUT=${FROG2000_OUT:-$FROG2000/build/out}
export FROG2000_WORK=${FROG2000_WORK:-$FROG2000/build/in}
n=$(nproc 2>/dev/null || echo 2)
export JOBS=${JOBS:-$((n > 4 ? 4 : n))}
dev=() fetch=1 clean=0 steps=()
for a in "$@"; do
	case $a in
	--dev) dev=(--dev) ;;
	--no-fetch) fetch=0 ;;
	--clean) clean=1 ;;
	-h|--help) sed -n '3,/^set -euo/p' "$0" | sed '$d'; exit 0 ;;
	titles|lib|cores|launcher|players|bench|layout|images|card) steps+=("$a") ;;
	*) echo "build-card.sh: unknown option or step $a" >&2; exit 2 ;;
	esac
done
((${#steps[@]})) || steps=(titles lib cores launcher players ${dev:+bench} layout images card)
O=$FROG2000_OUT L=$O/log
cd "$FROG2000"
((clean == 0)) || rm -rf "$O"
((fetch == 0)) || sh tools/fetch.sh
[[ -d $FROG2000_WORK ]] || { echo "build-card.sh: no $FROG2000_WORK (tools/fetch.sh)" >&2; exit 1; }
FROG2000_WORK=$(cd "$FROG2000_WORK" && pwd)
export TC=${TC:-$FROG2000_WORK/toolchain/mipsel-unknown-linux-uclibc}
export FROG2K=${FROG2K:-$FROG2000_WORK/frog2k-linux} KSHARED=${KSHARED:-$FROG2000_WORK/linux-7.1.4}
export KSRC=${KSRC:-$KSHARED}
mkdir -p "$L"
run() { # LOG COMMAND...
	local log=$L/$1.log
	shift
	printf '%s  %s\n' "$(date +%T)" "$*"
	"$@" >"$log" 2>&1 || { tail -25 "$log" >&2; echo "build-card.sh: failed, see $log" >&2; exit 1; }
}
CORES="gambatte quicknes picodrive gpsp_multicore pce_fast snes9x2005"
SNES_MD5=7da591c8d8752bcbc25cd3152a808ec7
for s in "${steps[@]}"; do
	case $s in
	titles) run titles env OUT="$O" tools/artpack/build.sh --no-art ;;
	lib) run lib env OUT="$O" lib/build.sh ;;
	cores)
		nobench=1
		((${#dev[@]} == 0)) || nobench=0
		for c in $CORES; do run "core-$c" env -u OUT NOBENCH=$nobench sh "cores/$c/build.sh"; done
		run lrc env -u OUT FROG2000="$FROG2000" HERE="$FROG2000/cores" sh -c '. "$HERE/common.sh"; build_lrc'
		# The layout was trained for exactly this archive.  After a change to
		# the core: cores/snes9x2005/README.md "Known limits and rules".
		[[ $(md5sum <"$O/cores/snes9x2005.a" | cut -c1-32) == "$SNES_MD5" ]] ||
			echo "build-card.sh: note: snes9x2005.a is not the archive its cache layout was made for" ;;
	launcher) run launcher env OUT="$O" launcher/build.sh ;;
	players) for c in $CORES; do run "player-$c" env OUT="$O" player/build.sh "$c"; done ;;
	bench) run bench env OUT="$O" BENCH_BASELINES="${BENCH_BASELINES-}" bench/build.sh ;;
	layout)
		rm -rf "$O/pad"
		run pad env OUT="$O" MEMSET=6208 sh test/pad-player.sh test/layout/snes9x2005.ref player/build.sh snes9x2005 "$O/pad"
		tail -1 "$L/pad.log"
		run layout-gate sh test/layout-gate.sh
		tail -1 "$L/layout-gate.log" ;;
	images)
		run image env OUT="$O" os/build.sh "${dev[@]}"
		run image-fallback env OUT="$O" os/build.sh --fallback "${dev[@]}" ;;
	card)
		run card env OUT="$O" BENCH_BASELINES="${BENCH_BASELINES-}" tools/mksd.sh "${dev[@]}"
		grep -a '\.zip' "$L/card.log" | tail -1 ;;
	esac
done

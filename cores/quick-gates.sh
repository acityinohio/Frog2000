#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/quick-gates.sh [CORE...]: those gates of the cores that are quick and need no games
# but the free ones of "tools/fetch.sh --tests".  About 15 minutes for all on 4 processors.
#
#   For each core it builds the original and the one we ship, and then compares them:
#     gambatte    test/gates.sh (picture, sound), test/stgate.sh (states)
#     quicknes    test/gate.sh (picture, sound; FRAMES, default 300, on some 290 programs), test/states.sh
#     pce_fast    test/gate.sh (picture, sound, memory, states)
#   Our own cores have no original.  Their simple version is compared with known answers, and the fast one, on the
#   console's processor, with the simple one:
#     snes        cores/frog2000-snes/test: run.sh, then each part with fewer random programs than its test has
#                 alone, and gate.sh with the free games.  About 10 minutes on 2 processors
#     genesis     cores/frog2000-genesis/test: run.sh (each part, and life.sh: states, reset, other games), layout.sh
#                 (the order in memory) and gate.sh with the free games.  About 8 minutes on 2 processors
#   Without a name: these five.  What is not here: the gate of gpsp_multicore, which takes half an hour and
#   needs tools/qemu-hc15xx, and longer runs of the tests of snes and genesis (the READMEs of the cores have them).
#   Only by name, the cores before ours, which are on no card:
#     snes9x2005  test/gates.sh with the gates that make their own programs: dispatch cpuship audit m7 oddrom latelines
#                 hdmaport softreset genhash states
#     picodrive   test/gate.sh (picture, sound, pictures left out, states)
#
# Needs "tools/fetch.sh --tests", tools/pr-qemu.sh for pce_fast, snes and genesis, and qemu-mipsel: $QEMU, else the one of
# "tools/fetch.sh --qemu".  JOBS (default: all processors) runs at once.  A line for each gate, the logs
# in $OUT/gates.  Exit 0 only when all passed.  .github/workflows/check.yml runs this.
set -eu
FROG2000=$(cd "$(dirname "$0")/.." && pwd)
export FROG2000_OUT="${FROG2000_OUT:-$FROG2000/build/out}" JOBS="${JOBS:-$(nproc)}"
export QEMU="${QEMU:-${FROG2000_WORK:-$FROG2000/build/in}/qemu-user/inst/bin/qemu-mipsel}"
command -v "$QEMU" > /dev/null || { echo "quick-gates.sh: no $QEMU (tools/fetch.sh --qemu, or set QEMU)" >&2; exit 2; }
[ -d "$FROG2000/build/roms/gb" ] || { echo "quick-gates.sh: no free games (tools/fetch.sh --tests)" >&2; exit 2; }
[ $# -gt 0 ] || set -- snes genesis gambatte quicknes pce_fast	# the longest first
L=$FROG2000_OUT/gates
mkdir -p "$L"
bad=0

# Two cores at a time, each with half of the processors; the lines of a core come when it is done.
if [ $# -gt 1 ] && [ "$JOBS" -ge 4 ]; then
	# shellcheck disable=SC2016
	printf '%s\n' "$@" | JOBS=$((JOBS / 2)) xargs -n 1 -P 2 sh -c 'x=$(sh "$0" "$1" 2>&1); r=$?; echo "$x" | grep -v "^quick gates:"; exit $r' "$0" || bad=1
	[ $bad = 0 ] && echo "quick gates: PASS" || echo "quick gates: FAIL"
	exit $bad
fi

try() { # NAME COMMAND...
	n=$1 began=$(date +%s)
	shift
	if "$@" > "$L/$n.log" 2>&1; then r=PASS; else r=FAIL bad=1; fi
	echo "$r $n ($(($(date +%s) - began)) s)"
	[ $r = PASS ] || { grep -m 9 WRONG "$L/$n.log" || true; tail -n 25 "$L/$n.log"; }
}
both() { # CORE: the original and the one we ship
	# at once: most of it is waiting for one large file each
	try "$1-build" sh -c 'BASELINE=1 sh "$1" & sh "$1"; r=$?; wait $! && exit $r' - "$FROG2000/cores/$1/build.sh"
}
# The qemu for our own cores: with its programs above 0x80000000, as on the console.  Below that the 65816 in assembly
# leaves nearly every access to memory to the C code, and most of it would not be tested.
high=${FROG2000_WORK:-$FROG2000/build/in}/qemu-pr/inst/bin/qemu-mipsel
ours() { # [VARIABLE=VALUE...] COMMAND...: a test of cores/frog2000-snes or cores/frog2000-genesis, for try
	# -R: the checks that the compiler puts into the programs do not start with the random addresses of some kernels
	setarch -R env QEMU="$high" OUT="$L/frog2000-$c" "$@" || return 1
	# These tests end with 0 when they leave out what needs something that is not there, and say so.  Here all is there
	# but the core before ours, large files that nobody fetches (the lists of SingleStepTests), and tools/qemu-hc15xx.
	left=$(grep ": skipped" "$L/$n.log" | grep -v "^beside snes9x2005: \|: skipped, not given$\|: skipped, tools/qemu-hc15xx is not built$") || return 0
	echo "  WRONG: left out, and it should not be: $left"
	return 1
}

for c in "$@"; do
	t=$FROG2000/cores/$c/test
	case $c in
	gambatte)
		both $c
		try $c-gates sh "$t/gates.sh" $c $c-base mono
		try $c-states sh "$t/stgate.sh" ;;
	quicknes)
		both $c
		try $c-gate env FRAMES="${FRAMES:-300}" sh "$t/gate.sh"
		try $c-states sh "$t/states.sh" ;;
	picodrive)
		both $c
		try $c-gate sh "$t/gate.sh" ;;
	pce_fast)
		try $c-gate sh "$t/gate.sh" ;;
	snes)
		t=$FROG2000/cores/frog2000-snes/test
		[ -x "$high" ] || { echo "quick-gates.sh: no $high (tools/pr-qemu.sh)" >&2; exit 2; }
		try $c-build sh "$t/../build.sh"
		try $c-run ours SA1=20 sh "$t/run.sh"
		try $c-65816 ours sh "$t/cpu_mips.sh" 20000
		try $c-painter ours sh "$t/painter.sh" 20
		try $c-sound ours sh "$t/both.sh" 300
		try $c-programs ours sh "$t/programs.sh" 7 1 5001 7001 9001 41001
		try $c-chip ours CHIP=1 sh "$t/programs.sh" 15
		try $c-fx ours sh "$t/fx.sh" 10
		try $c-cx4 ours sh "$t/cx4.sh" 200
		try $c-rare ours sh "$t/rare.sh"
		try $c-games ours MIPS_FRAMES=300 sh "$t/gate.sh" "$FROG2000"/build/roms/snes/* ;;
	genesis)
		t=$FROG2000/cores/frog2000-genesis/test
		[ -x "$high" ] || { echo "quick-gates.sh: no $high (tools/pr-qemu.sh)" >&2; exit 2; }
		try $c-build sh "$t/../build.sh"
		try $c-run ours sh "$t/run.sh"
		try $c-layout ours sh "$t/layout.sh"
		try $c-games ours sh "$t/gate.sh" ;;
	snes9x2005)
		both $c
		# the original with one repair (README "Builds used by the gates"), for genhash and hdmaport
		try $c-portref env VARIANT=portref BASE_PATCHES=1 DEFS= EXTRA_PATCHES="$t/hdmaport-ref.patch" ORDER= sh "$t/../build.sh"
		for g in dispatch cpuship audit m7 oddrom latelines hdmaport softreset genhash states; do
			# states: without the test programs that nothing fetches
			try $c-$g env ALLOW_MISSING=1 sh "$t/gates.sh" $g
		done ;;
	*) echo "quick-gates.sh: no quick gate for $c" >&2; exit 2 ;;
	esac
done
[ $bad = 0 ] && echo "quick gates: PASS" || echo "quick gates: FAIL"
exit $bad

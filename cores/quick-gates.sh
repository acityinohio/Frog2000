#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/quick-gates.sh [CORE...]: those gates of the cores that are quick and need no games
# but the free ones of "tools/fetch.sh --tests".  About 15 minutes for all on 4 processors.
#
#   For each core it builds the original and the one we ship, and then compares them:
#     gambatte    test/gates.sh (picture, sound), test/stgate.sh (states)
#     quicknes    test/gate.sh (picture, sound; FRAMES, default 300, on some 290 programs), test/states.sh
#     picodrive   test/gate.sh (picture, sound, pictures left out, states)
#     pce_fast    test/gate.sh (picture, sound, memory, states)
#     snes9x2005  test/gates.sh with the gates that make their own programs: dispatch cpuship audit
#                 m7 oddrom latelines hdmaport softreset genhash states
#   Without a name: these five.  What is not here: the gate of gpsp_multicore, which takes half an hour and
#   needs tools/qemu-hc15xx, and the long gates of the Super NES (the READMEs of the cores have them).
#
# Needs "tools/fetch.sh --tests", tools/pr-qemu.sh for pce_fast, and qemu-mipsel: $QEMU, else the one of
# "tools/fetch.sh --qemu".  JOBS (default: all processors) runs at once.  A line for each gate, the logs
# in $OUT/gates.  Exit 0 only when all passed.  .github/workflows/check.yml runs this.
set -eu
FROG2000=$(cd "$(dirname "$0")/.." && pwd)
export FROG2000_OUT="${FROG2000_OUT:-$FROG2000/build/out}" JOBS="${JOBS:-$(nproc)}"
export QEMU="${QEMU:-${FROG2000_WORK:-$FROG2000/build/in}/qemu-user/inst/bin/qemu-mipsel}"
command -v "$QEMU" > /dev/null || { echo "quick-gates.sh: no $QEMU (tools/fetch.sh --qemu, or set QEMU)" >&2; exit 2; }
[ -d "$FROG2000/build/roms/gb" ] || { echo "quick-gates.sh: no free games (tools/fetch.sh --tests)" >&2; exit 2; }
[ $# -gt 0 ] || set -- picodrive gambatte quicknes snes9x2005 pce_fast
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
	[ $r = PASS ] || tail -n 25 "$L/$n.log"
}
both() { # CORE: the original and the one we ship
	# at once: most of it is waiting for one large file each
	try "$1-build" sh -c 'BASELINE=1 sh "$1" & sh "$1"; r=$?; wait $! && exit $r' - "$FROG2000/cores/$1/build.sh"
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

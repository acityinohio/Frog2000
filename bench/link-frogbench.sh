#!/bin/sh
# SPDX-License-Identifier: MIT
#
# link-frogbench.sh ARCHIVE [NAME]
#   Links the Frog2000 frogbench (bench/frogbench.c: the baseline
#   frogbench.c, bench/baseline/frogbench.c, plus --save=DIR, --frog2000 and the core_stats line, docs/design.md §8)
#   with libfrog against a core archive and $OUT/cores/lrc.a.
#   ARCHIVE is an archive name in $OUT/cores (gambatte, gambatte-base, ...,
#   built by cores/<core>/build.sh) or a path to a .a file.
#   The frog_coreopts.h core id used by --frog2000 is the "core=" field of the
#   archive's .info (next to the .a), else the core name the archive's name
#   starts with.
#   Outputs:
#     $OUT/bench/qemu/frogbench-NAME     static, for qemu-user validation
#     $OUT/bench/device/frogbench-NAME   static PIE for the SF2000 (rcrt1,
#                                        nommu_new allocator via --wrap),
#                                        checked with audit.sh
#   NAME defaults to ARCHIVE-frog2000 (for a path: its basename without .a).
#   Environment:
#     FROGBENCH_SRC=FILE  compile FILE instead (e.g. baseline/frogbench.c,
#                         for baseline-equivalent rebuilds)
#     LIBFROG=FILE        libfrog archive (default $OUT/lib/libfrog.a; built
#                         with lib/build.sh when missing)
#     ORDER_FILE=FILE     ld section-ordering file for both links
#                         (-Wl,--section-ordering-file=FILE).  Unset: the
#                         archive's own ordering file, ARCHIVE with .a
#                         replaced by .order, when it exists (the core's
#                         I-cache layout, e.g. $OUT/cores/snes.order;
#                         cores/frog2000-snes/README.md, "The order in
#                         memory").
#                         Empty: no ordering file.
#     EXTRA_LDFLAGS=...   further flags for both final links (g++ driver
#                         syntax, split on blanks), placed after the
#                         ordering file, e.g. "-Wl,--print-memory-usage"
#     PINS=FILE           layout pins for the device link (layout/pinlayout.py,
#                         README-bench.txt "Layout pinning").  Unset: our
#                         frogbench.c uses layout/NAME.pins when it exists
#                         (e.g. layout/picodrive-frog2000.pins); other sources
#                         and names are not pinned.  Empty: not pinned.
#                         Only the device binary changes (pad bytes); the
#                         qemu binary never has pads.
set -eu
unset CDPATH   # cd must not print or pick another directory (HERE below)
CORE=$1
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
. "$FROG2000/cores/common.sh"
case $CORE in
*/*) A=$CORE; BASE=$(basename "$CORE" .a) ;;
*) A=$OUT/cores/$CORE.a; BASE=$CORE ;;
esac
NAME=${2:-$BASE-frog2000}
[ -f "$A" ] || { echo "no $A: run cores/<core>/build.sh first" >&2; exit 1; }
SRC=${FROGBENCH_SRC:-$HERE/frogbench.c}
[ -f "$SRC" ] || { echo "no $SRC" >&2; exit 1; }

# frog_coreopts.h core id of the archive
INFO=${A%.a}.info
CID=
[ -f "$INFO" ] && CID=$(sed -n '1s/^core=\([^ ]*\).*/\1/p' "$INFO")
if [ -z "$CID" ]; then
	case $BASE in
	gambatte*) CID=gambatte ;;
	quicknes*) CID=quicknes ;;
	picodrive*) CID=picodrive ;;
	snes9x2005*) CID=snes9x2005 ;;   # before snes*
	snes*) CID=snes ;;
	genesis*) CID=genesis ;;
	pce_fast*) CID=pce_fast ;;
	gpsp_multicore*|gpsp-multicore*) CID=gpsp_multicore ;;
	esac
fi

LIBFROG=${LIBFROG:-$OUT/lib/libfrog.a}
if [ ! -f "$LIBFROG" ]; then
	mkdir -p "$OUT/bench"
	( flock 9; [ -f "$LIBFROG" ] || JOBS=2 OUT=$OUT "$FROG2000/lib/build.sh" >&2 ) 9>"$OUT/bench/.libfrog.lock"
	[ -f "$LIBFROG" ] || { echo "no $LIBFROG" >&2; exit 1; }
fi

# the section-ordering file (it only moves input sections: same code)
if [ -n "${ORDER_FILE+set}" ]; then ORD=$ORDER_FILE; else ORD=${A%.a}.order; [ -f "$ORD" ] || ORD=; fi
if [ -n "$ORD" ]; then
	[ -f "$ORD" ] || { echo "link-frogbench.sh: no ordering file $ORD" >&2; exit 1; }
	ORD=$(cd "$(dirname "$ORD")" && pwd)/$(basename "$ORD")
fi
OF=${ORD:+-Wl,--section-ordering-file=$ORD}
XLD=${EXTRA_LDFLAGS:-}

build_lrc
# objects in the bench stream's own scratch, removed after a good link
T=$OUT/bench/link/$NAME; rm -rf "$T"; mkdir -p "$T" "$OUT/bench/qemu" "$OUT/bench/device"
F="$(core_flags O2)"
if [ "$SRC" = "$HERE/frogbench.c" ]; then
	# our file: -Wall -Wextra, and any warning fails the link
	${X}gcc $F -std=c11 -Wall -Wextra -I"$LRINC" -I"$FROG2000/lib/include" \
		-DFROGBENCH_CORE_ID="\"$CID\"" -c "$SRC" -o "$T/frogbench.o" 2> "$T/cc.log" ||
		{ cat "$T/cc.log" >&2; exit 1; }
	if [ -s "$T/cc.log" ]; then cat "$T/cc.log" >&2; echo "link-frogbench.sh: warnings in $SRC" >&2; exit 1; fi
	# a core's failed operator new: exit 5 (player/oom.cpp)
	${X}g++ $F -std=c++17 -Wall -Wextra -c "$FROG2000/player/oom.cpp" -o "$T/oom.o"
	# device counters and CP0 report (round 4 perf P1.2): device link only
	# (no merged string sections: they would join frogbench.o's and move its pinned anchors)
	${X}gcc $F -fno-merge-constants -std=c11 -Wall -Wextra -c "$HERE/perfctr.c" -o "$T/perfctr.o" 2> "$T/cc.log" ||
		{ cat "$T/cc.log" >&2; exit 1; }
	if [ -s "$T/cc.log" ]; then cat "$T/cc.log" >&2; echo "link-frogbench.sh: warnings in perfctr.c" >&2; exit 1; fi
else
	${X}gcc $F -std=c11 -I"$LRINC" -I"$FROG2000/lib/include" -DFROGBENCH_CORE_ID="\"$CID\"" \
		-c "$SRC" -o "$T/frogbench.o"
fi
OOM=; [ -f "$T/oom.o" ] && OOM=$T/oom.o
PCO=; [ -f "$T/perfctr.o" ] && PCO=$T/perfctr.o
rm -f "$OUT/bench/qemu/frogbench-$NAME.tmp"
# shellcheck disable=SC2086
${X}g++ $F -static -no-pie -Wl,--gc-sections ${OF:+"$OF"} $XLD -o "$OUT/bench/qemu/frogbench-$NAME.tmp" \
	"$T/frogbench.o" ${OOM:+"$OOM"} "$A" "$OUT/cores/lrc.a" "$LIBFROG" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
test -x "$OUT/bench/qemu/frogbench-$NAME.tmp"
mv -f "$OUT/bench/qemu/frogbench-$NAME.tmp" "$OUT/bench/qemu/frogbench-$NAME"
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
L=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
${X}g++ -O2 -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 \
	-c "$FRONT/src/nommu_new.cpp" -o "$T/nommu_new.o"
# layout pins (README-bench.txt "Layout pinning"): pad objects before
# frogbench.o (fb), before the core (core) and before the toolchain
# libraries (sys), sized by layout/pinlayout.py until every anchor of the
# pins file sits where the reference build had it, modulo the cache way.
# The first link has no pads: when it already meets the pins, the binary
# is byte-identical to an unpinned link.
if [ -n "${PINS+set}" ]; then PIN=$PINS
elif [ "$SRC" = "$HERE/frogbench.c" ] && [ -f "$HERE/layout/$NAME.pins" ]; then PIN=$HERE/layout/$NAME.pins
else PIN=; fi
[ -z "$PIN" ] || [ -f "$PIN" ] || { echo "link-frogbench.sh: no pins file $PIN" >&2; exit 1; }
POF=$OF
if [ -n "$PIN" ]; then
	PL="python3 $HERE/layout/pinlayout.py"
	$PL init "$PIN" > "$T/pads.json"
	if [ -n "$ORD" ]; then
		# the ordered sections lead .text: the core pad must lead them
		awk 'p == 0 && /^\.text[ \t]*:[ \t]*\{/ { print; print "  *(.text.frogpad_core)"; p = 1; next }
		     { print } END { exit !p }' "$ORD" > "$T/pinned.order" ||
			{ echo "link-frogbench.sh: no '.text : {' in $ORD" >&2; exit 1; }
		POF=-Wl,--section-ordering-file=$T/pinned.order
	fi
fi
link_device() { # [PAD_FB PAD_CORE PAD_SYS]: the device link
	if [ $# = 3 ]; then DOF=$POF; else DOF=$OF; fi
	# shellcheck disable=SC2086
	${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections ${DOF:+"$DOF"} $XLD \
		-o "$OUT/bench/device/frogbench-$NAME.tmp" "$S/rcrt1.o" "$S/crti.o" "$L/crtbeginS.o" \
		${1:+"$1"} "$T/frogbench.o" ${OOM:+"$OOM"} "$T/nommu_new.o" ${2:+"$2"} "$A" "$OUT/cores/lrc.a" "$LIBFROG" -lm \
		-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free \
		${PCO:+"$PCO"} "$L/crtendS.o" "$S/crtn.o" ${3:+"$3"}
}
link_device
if [ -n "$PIN" ]; then
	i=1 other=
	while :; do
		st=0; $PL solve "$OUT/bench/device/frogbench-$NAME.tmp" "${other:-$PIN}" "$T/pads.json" 2> "$T/solve.log" || st=$?
		[ $st = 0 ] && break
		if [ $st = 1 ] && [ $i -ge 12 ] && [ -z "$other" ]; then
			# ld goes back and forth between its two places for the
			# writable segment (pinlayout.py dataseg_fix): once more
			# with the other choice than the pins file's
			other=$T/other.pins
			if grep -q '^dataseg' "$PIN"; then grep -v '^dataseg' "$PIN" > "$other"
			else { echo 'dataseg rounded'; cat "$PIN"; } > "$other"; fi
			$PL init "$other" > "$T/pads.json"; i=1
			for p in fb core sys; do rm -f "$T/pad_$p.o"; done
			link_device; continue
		fi
		if [ $st != 1 ] || [ $i -ge 12 ]; then
			cat "$T/solve.log" >&2
			echo "link-frogbench.sh: layout pins $PIN not met after $i links (PINS= links unpinned)" >&2
			rm -f "$OUT/bench/device/frogbench-$NAME.tmp"; exit 1
		fi
		for p in fb core sys; do
			$PL pads "$T/pads.json" $p > "$T/pad_$p.S"
			${X}gcc -c -march=mips32 -mabi=32 -msoft-float -mabicalls -fPIC "$T/pad_$p.S" -o "$T/pad_$p.o"
		done
		link_device "$T/pad_fb.o" "$T/pad_core.o" "$T/pad_sys.o"
		i=$((i + 1))
	done
	echo "link-frogbench.sh: $PIN met in $i links${other:+ (second try, the other place of the writable segment)}, pad bytes $(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(sum(sum(v.values()) for v in d.values()))' "$T/pads.json")"
fi
mv -f "$OUT/bench/device/frogbench-$NAME.tmp" "$OUT/bench/device/frogbench-$NAME"
"$FROG2000/tools/audit.sh" "$OUT/bench/device/frogbench-$NAME"
rm -rf "$T"
echo "frogbench-$NAME: $(stat -c %s "$OUT/bench/device/frogbench-$NAME") bytes (core_id=${CID:-none}, src=$SRC${ORD:+, order=$ORD}${PIN:+, pins=$PIN}${XLD:+, ldflags=$XLD})"

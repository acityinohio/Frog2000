#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/snes9x2005/gen/gsu/run.sh STEP [OUTDIR]
# Makes the Super FX core and runs its lockstep harness.
#
#   gen     python3 gen_gsu.py -> OUTDIR/{gsu_core.S,gsu_cg.c,entry_handler.inc,...}
#   check   gen --compact against what patches/0002-gsu-generated.patch adds
#   harness build OUTDIR/{gsuh,gsuht,rc,rct}: the main lockstep harness and the
#           review harness, each plain and with torture.S (every C call trashes
#           all caller-saved registers incl. $gp and $at)
#   quick   harness + one short run of each (a few minutes under qemu-user)
#   long    harness + the stage-3 long configuration for one seed each
#   mut     every generator mutation (and the unmutated control) through the
#           three harnesses' short configuration; a mutation is caught if a
#           harness exits non-zero
# Env: WORK, TC (toolchain), QEMU (qemu-mipsel), SNES9X (pristine snes9x2005),
#      GENFLAGS (extra gen_gsu.py flags, e.g. --compact for the shipped core),
#      MUTS_EXTRA (more mutations for mut, e.g. "gn_mask gn_r14w gn_r15" with --compact).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../../.." && pwd)}
STEP=${1:?usage: run.sh gen|check|harness|quick|long|mut [OUTDIR]}
OUT=${2:-./gsu-out}
H=$(cd "$(dirname "$0")" && pwd)
WORK=${WORK:-$FROG2000/build/in}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
SNES9X=${SNES9X:-$WORK/deps/snes9x2005}
X=$TC/bin/mipsel-unknown-linux-uclibc-
CF="-O2 -EL -march=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -fomit-frame-pointer -ffast-math -fno-strict-aliasing -I$SNES9X/source -I$SNES9X/libretro-common/include -I$SNES9X/libretro"
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)

gen() { # gen DIR [--mut=NAME]
	mkdir -p "$1"
	python3 "$H/gen_gsu.py" --src "$SNES9X/source/fxinst.c" --out "$1" ${2:-} ${GENFLAGS:-} \
		--prof "$H/prof_sfx1.txt" "$H/prof_sfx2.txt"
}
link() { # link GENDIR OUTBIN main|rc [torture]
	b=$(mktemp -d "$OUT/bld.XXXXXX")
	[ -f "$OUT/ref_fxinst.o" ] || ${X}gcc $CF -c "$SNES9X/source/fxinst.c" -o "$OUT/ref_fxinst.o"
	[ -f "$OUT/ref_fxemu.o" ] || ${X}gcc $CF -c "$SNES9X/source/fxemu.c" -o "$OUT/ref_fxemu.o"
	${X}gcc $CF -DGSU_ASM -c "$1/gsu_core.S" -o "$b/gsu_core.o"
	${X}gcc $CF -DGSU_CG -c "$1/gsu_cg.c" -o "$b/gsu_cg.o"
	td=; tl=; to=
	if [ "${4:-}" = torture ]; then
		td=-DTORTURE; tl=-Wl,--wrap=fx_computeScreenPointers
		${X}gcc -EL -march=mips32 -mabi=32 -c "$H/harness/torture.S" -o "$b/torture.o"; to=$b/torture.o
	fi
	if [ "$3" = rc ]; then ${X}gcc $CF -std=gnu11 -Wall $td -c "$H/harness/rc.c" -o "$b/h.o"
	else ${X}gcc $CF -std=gnu11 $td -I"$1" -c "$H/harness/main.c" -o "$b/h.o"; fi
	${X}gcc $CF -static $tl -o "$2" "$b/h.o" "$b/gsu_core.o" "$b/gsu_cg.o" "$OUT/ref_fxinst.o" "$OUT/ref_fxemu.o" $to
	rm -rf "$b"
}
harness() {
	gen "$OUT/gen"
	link "$OUT/gen" "$OUT/gsuh" main; link "$OUT/gen" "$OUT/gsuht" main torture
	link "$OUT/gen" "$OUT/rc" rc;     link "$OUT/gen" "$OUT/rct" rc torture
}
q() { echo "+ $*"; "$QEMU" -cpu 24Kc "$@"; }

case $STEP in
gen) gen "$OUT" ;;
check)
	GENFLAGS=--compact gen "$OUT/genc" > /dev/null
	for f in gsu_core.S gsu_cg.c; do
		awk -v f="+++ b/source/$f" 'index($0, "+++ ") == 1 { on = index($0, f) == 1; next } index($0, "diff ") == 1 || index($0, "--- ") == 1 { on = 0 }
			on && /^\+/ { print substr($0, 2) }' "$H/../../patches/0002-gsu-generated.patch" > "$OUT/genc/$f.patch"
		cmp "$OUT/genc/$f" "$OUT/genc/$f.patch" && echo "same: $f"
	done ;;
harness) harness ;;
quick)
	harness
	q "$OUT/gsuh" --seed 7 --directed 8 --smc 20000 --steps 20000 --plot 3000 --sessions 2000 --quiet
	q "$OUT/gsuht" --seed 7 --directed 8 --smc 20000 --steps 20000 --plot 3000 --sessions 2000 --quiet
	q "$OUT/rc" --seed 7 --directed --struct 300 --smc 300 --plot 100 --chain 200
	q "$OUT/rct" --seed 7 --directed --struct 100 --smc 100 --plot 50 --chain 100 ;;
long)
	harness
	q "$OUT/gsuh" --seed 21 --directed 64 --smc 200000 --steps 2000000 --targeted 20 --plot 100000 --sessions 20000
	q "$OUT/rc" --seed 1001 --directed --struct 5000 --smc 5000 --plot 2000 --chain 4000 --maxfail 6
	q "$OUT/rct" --seed 2001 --directed --struct 1000 --smc 1000 --plot 500 --chain 1000 --maxfail 6
	q "$OUT/gsuht" --seed 31 --directed 16 --smc 50000 --steps 200000 --targeted 2 --plot 20000 --sessions 2000 ;;
mut)
	[ -f "$OUT/ref_fxinst.o" ] || harness
	for m in none adc_nocarry bge_inv r14_norefill loop_r13 stw_swap merge_vs plot_p3 plot_dither \
	         plot_opaque rpix_dreg cmode_obj mult_u sm_early sms_early lmult_c cmode_nospill plot_noalign \
	         ${MUTS_EXTRA:-}; do
		mm=$m; [ $m = none ] && mm=
		d=$OUT/mut/$m; gen "$d" "--mut=$mm" >/dev/null
		link "$d" "$d/gsuh" main; link "$d" "$d/rc" rc; link "$d" "$d/rct" rc torture
		r="$m:"
		"$QEMU" -cpu 24Kc "$d/gsuh" --seed 7 --directed 8 --smc 20000 --steps 20000 --plot 3000 --sessions 2000 --quiet --maxfail 3 > "$d/gsuh.txt" 2>&1 && r="$r gsuh=pass" || r="$r gsuh=CAUGHT"
		"$QEMU" -cpu 24Kc "$d/rc" --seed 7 --directed --struct 300 --smc 300 --plot 100 --chain 200 --maxfail 3 > "$d/rc.txt" 2>&1 && r="$r rc=pass" || r="$r rc=CAUGHT"
		"$QEMU" -cpu 24Kc "$d/rct" --seed 7 --directed --struct 100 --smc 100 --plot 50 --chain 100 --maxfail 3 > "$d/rct.txt" 2>&1 && r="$r rct=pass" || r="$r rct=CAUGHT"
		echo "$r"
	done | tee "$OUT/mut-summary.txt" ;;
*) echo "unknown step $STEP" >&2; exit 2 ;;
esac

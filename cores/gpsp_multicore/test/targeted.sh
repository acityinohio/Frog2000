#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/targeted.sh [NAME]
#   Targeted checks for cases no gate ROM (test/roms) covers.  Each builds
#   a ROM from test/targeted/*.S (as test/roms/build.sh does, into
#   $OUT/gba/targeted), checks NAME (default gpsp_multicore) with it, and
#   builds and checks the mutations (VARIANT=tmut-<name>, the Frog2000
#   series + test/targeted/<mutation>.patch, default FROG2000_DEFS), which
#   must fail.  REUSE=1 skips a mutant build whose archive is newer than
#   its patch.  ONLY=<rom> does one ROM.  Exit 0 iff every check holds.
#     rtcfold   G6: ARM literal loads from the RTC GPIO words of the ROM
#               buffer are not folded (mutation g6-foldrtc).  Reference:
#               the baseline core, splash-aware (test/compare-splash.sh,
#               hc15xx; NAME must equal gpsp_multicore-base).
#     biosread  0009: what a read of the BIOS gives a program outside it
#               (mutations bios-*).  Reference: a GBA; the ROM draws a green
#               block for each right answer (test/romresult.py).  The
#               baseline core fails it.
#     cartend   0011: what a read behind the end of the cartridge gives
#               (mutations cart-*).  Green blocks, as biosread; the baseline
#               core fails it.
#     cart1mib  0011: a 1 MiB cartridge is still repeated (cart-1mib).
#     dsound    0012: the level of sampled sound, and tones that start with
#               volume 0 (mutations ds-*).  Green blocks, and
#               test/soundlevel.py on what it plays; the baseline core
#               fails both.
#     flags     0013: the flags are right where gpSP makes them with ext or
#               made them with ins, also with the fault of the console's
#               processor behind these, which the hc15xx model has (mutations
#               flags-*).  Green blocks.  The baseline core has no ext and no
#               ins and is right too, behind its splash (N=540).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
NAME=${1:-gpsp_multicore}
D=$OUT/gba/targeted; mkdir -p "$D"
W=${W:-10}; N=${N:-120}
QG=${QEMU_GATE:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate}
rc=0
rom() { # NAME: test/targeted/NAME.S -> $D/NAME.gba
	T=$(mktemp -d "$D/.build.XXXXXX")
	clang --target=armv4t-none-eabi -mcpu=arm7tdmi -c "$HERE/targeted/$1.S" -o "$T/$1.o"
	ld.lld -T "$HERE/roms/gba.ld" -o "$T/$1.elf" "$T/$1.o"
	llvm-objcopy -O binary "$T/$1.elf" "$T/$1.bin"
	python3 -I "$HERE/roms/mkrom.py" "$T/$1.bin" "$D/$1.gba"; rm -rf "$T"
}
mutant() { # NAME: the core with test/targeted/NAME.patch, unless REUSE=1 and it is there
	a=$OUT/cores/gpsp_multicore-tmut-$1.a
	if [ "${REUSE:-0}" = 1 ] && [ "$a" -nt "$HERE/targeted/$1.patch" ]; then return 0; fi
	# no frogbench: tools/audit.sh would refuse the ones that have the processor's fault
	NOBENCH=1 VARIANT=tmut-$1 XPATCHES="$HERE/targeted/$1.patch" "$HERE/../build.sh" > "$D/$1.build.log" 2>&1
}
equal() { # ROM NAME: as the baseline core; the log is $D/ROM.NAME.log
	ROMS="$D/$1.gba" "$HERE/compare-splash.sh" gpsp_multicore-base "$2" "$W" "$N" > "$D/$1.$2.log" 2>&1
}
green() { # ROM NAME: every block of the last frame is green
	drv=$("$HERE/build-driver.sh" "$2")
	R=$D/run-$1-$2; rm -rf "$R" "$D/$1.$2.ppm"; mkdir -p "$R"
	"$QG" -cpu hc15xx "$drv" "$D/$1.gba" --warmup=0 --frames="${3:-$N}" --system="$R" --save="$R" \
		--ppm="$D/$1.$2.ppm" --audio-raw="$R/sound.raw" > "$D/$1.$2.run" 2>&1 || true
	if [ -f "$D/$1.$2.ppm" ]; then python3 -I "$HERE/romresult.py" "$D/$1.$2.ppm"; else echo "no picture"; fi > "$D/$1.$2.log"
	grep -q '^[0-9/]* pass$' "$D/$1.$2.log"
}
heard() { # ROM NAME: as green, and test/soundlevel.py finds nothing wrong in its sound
	h=0; green "$1" "$2" 540 || h=1
	b=$(cat "$D/$1.$2.log")
	s=$(python3 -I "$HERE/soundlevel.py" "$D/run-$1-$2/sound.raw" 2>&1 | tail -n 1)
	echo "$b; sound $s" > "$D/$1.$2.log"
	case $s in *pass) return $h ;; *) return 1 ;; esac
}
for t in rtcfold:equal:g6-foldrtc biosread:green:bios-irq,bios-swi,bios-handler,bios-div,bios-start \
	cartend:green:cart-mirror,cart-page,cart-view cart1mib:green:cart-1mib \
	dsound:heard:ds-brackets,ds-step,ds-right,ds-square1,ds-square2,ds-noise \
	flags:green:flags-order,flags-odd,flags-swap,flags-rrx,flags-rrxbit; do
	rom=${t%%:*}; how=${t#*:}; muts=${how#*:}; how=${how%%:*}
	case ${ONLY:-$rom} in "$rom") ;; *) continue ;; esac
	rom "$rom"
	if $how "$rom" "$NAME"; then
		echo "$rom: $NAME passes ($(tail -n 1 "$D/$rom.$NAME.log"))"
	else
		echo "$rom: $NAME FAILS ($(tail -n 1 "$D/$rom.$NAME.log"); $D/$rom.$NAME.log)"; rc=1
	fi
	for mut in $(echo "$muts" | tr , ' '); do
		mutant "$mut" || { echo "$rom: mutant build failed ($D/$mut.build.log)"; rc=1; continue; }
		if $how "$rom" "gpsp_multicore-tmut-$mut"; then
			echo "$rom: mutation $mut SURVIVED"; rc=1
		else
			echo "$rom: mutation $mut caught ($(tail -n 1 "$D/$rom.gpsp_multicore-tmut-$mut.log"))"
		fi
	done
done
[ $rc = 0 ] && echo "TARGETED PASS $NAME" || echo "TARGETED FAIL $NAME"
exit $rc

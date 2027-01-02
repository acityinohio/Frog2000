#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sound_fast.sh DIR [CASES [SEED]]: builds and runs test/sound_fast.c: the fast sound part and the simple one side by
# side.  First sound_fast.c alone, for this computer, with the compiler's checks; then with sound_mips.S, for the processor
# of the console, if there is a compiler for it (CROSS, the beginning of the names of its programs) and a program that runs
# what it makes (QEMU).  If they are not in build/in and not given, the last line says that this was left out.
# ONLY=c or ONLY=asm: one of the two.  CHECK: what the compiler checks, nothing if it is empty.
# WARN: what the compiler warns of.  If something does not build, the script ends with 3.
# COVER=1: also lists the lines of sound_fast.c and the instructions of sound_mips.S that no case came to.
set -eu
D=$(cd "$1" && pwd); shift
IN=${HERE:-$D}/../../build/in
CROSS=${CROSS:-$IN/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-}
QEMU=${QEMU:-$IN/qemu-pr/inst/bin/qemu-mipsel}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=${CC:-gcc}; F="-std=gnu11 -g ${WARN--Wall -Wextra -Werror}"; C="-O1 ${CHECK--fsanitize=address,undefined -fno-sanitize-recover=all}"
# as the core is built: cores/common.sh, but without what only gcc's middle part wants to know
M="-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -fno-strict-aliasing -DSOUND_ASM -I$D"
names=""
for n in nes nes_sound nes_sounds cart_sound apu_power apu_reset apu_to apu_read apu_write apu_dmc_byte apu_irq_at apu_dma_at \
	apu_rebase apu_fits; do names="$names -D$n=simple_$n"; done
b() { "$@" || exit 3; }
# shellcheck disable=SC2086
if [ "${ONLY:-c}" = c ]; then
	b $CC $F $C $names -c -o "$T/simple.o" "$D/apu.c"
	b $CC $F $C -o "$T/t" "$D/test/sound_fast.c" "$T/simple.o"
	"$T/t" "$@"
	if [ "${COVER:-0}" = 1 ]; then
		(cd "$T" && $CC $F -O0 --coverage -c -o t.o "$D/test/sound_fast.c" && $CC --coverage -o cover t.o simple.o $C &&
			./cover "$@" > /dev/null && gcov t.o > /dev/null)
		sed -n 's/^ *#####: *//p' "$T/sound_fast.c.gcov"
		echo "$(grep -c '^ *[0-9#]' "$T/sound_fast.c.gcov") lines of sound_fast.c, $(grep -c '#####' "$T/sound_fast.c.gcov" || true) of them never"
	fi
fi
# shellcheck disable=SC2086
if [ "${ONLY:-asm}" = asm ]; then
	if [ -x "${CROSS}gcc" ] && [ -x "$QEMU" ]; then
		b "${CROSS}gcc" $F $M $names -c -o "$T/simple.o" "$D/apu.c"
		b "${CROSS}gcc" $F $M -c -o "$T/fast.o" "$D/test/sound_fast.c"
		b "${CROSS}gcc" $M -c -o "$T/mips.o" "$D/sound_mips.S"
		b "${CROSS}gcc" -static -no-pie -Wl,-Ttext-segment=0x81000000 -o "$T/m" "$T/fast.o" "$T/mips.o" "$T/simple.o"
		"$QEMU" -cpu 24Kc "$T/m" "$@"
		if [ "${COVER:-0}" = 1 ]; then		# qemu writes down each instruction when it comes to it first
			"$QEMU" -cpu 24Kc -d in_asm -D "$T/log" "$T/m" "$@" > /dev/null
			grep -o '^0x[0-9a-f]*' "$T/log" | cut -c3- | sort -u > "$T/run"
			"${CROSS}nm" -S "$T/m" | awk '$4 ~ /^sound_(late|filter)$/ { print "0x" $1, "0x" $2 }' | while read -r at long; do
				"${CROSS}objdump" -d --no-show-raw-insn --start-address="$at" --stop-address=$((at + long)) "$T/m"
			done > "$T/all"
			awk 'NR == FNR { run[$1] = 1; next }
				/^[0-9a-f]+ <.*>:$/ { name = $2; next }
				/^[0-9a-f]+:/ { a = $1; sub(/:/, "", a); n++; if (!(a in run)) { print name, $0; m++ } }
				END { print n + 0 " instructions of sound_mips.S, " m + 0 " of them never" }' "$T/run" "$T/all"
		fi
	else
		echo "sound_mips.S was NOT tested: no compiler or no qemu for it"
	fi
fi

#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/rare.sh [ROUNDS]: the chips that only one to three games have, OBC1, S-RTC, S-DD1 and SPC7110.
#
#   each chip over the bus: rare.c, with pictures and dates of our own from rare.py (sdd1_pack.py, spc7110_pack.py)
#   four small programs that use the chips all the time, 200 pictures: the fast core on the console's processor gives every
#   picture, the sound, the memories and a state like the simple one on this computer.  Needs the toolchain and qemu
#   ($QEMU, else that of tools/pr-qemu.sh); without them it is skipped, and said so
#
# The programs stay in build/frog2000-snes/rare, for test/gate.sh.  No game was tried: nobody here has one with such a chip.
# ROUNDS: how many pictures and dates, 3 if not given.  PART=host: only the first part.
# NEWCORE=DIR: another folder than cores/frog2000-snes (rare_mutants.sh).  CFLAGS: instead of the checks of the compiler.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); SRC=${NEWCORE:-$HERE}
R=${OUT:-$TOP/build/frog2000-snes}/rare; mkdir -p "$R"		# common.sh has its own OUT
bad=0
python3 "$HERE/test/rare.py" "$R/data" "${1:-3}"
SIMPLE="machine.c cart.c ppu_ports.c ppu.c apu.c dsp.c chips/obc1.c chips/srtc.c chips/sdd1.c chips/spc7110.c chips/clocks.c"
# shellcheck disable=SC2086
(cd "$SRC" && ${CC:-gcc} ${CFLAGS:--O1 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all} -I. -o "$R/rare" test/rare.c ${SIMPLE#machine.c } -lm)
"$R/rare" "$R/data" || bad=1
[ "${PART:-}" != host ] || exit $bad
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
. "$TOP/cores/common.sh"
if [ ! -x "$QEMU" ] || [ ! -f "$LRINC/libretro.h" ] || ! command -v "${X}gcc" > /dev/null; then
	echo "rare chips on the console's processor: skipped, no qemu ($QEMU), no toolchain or no libretro.h"; exit $bad
fi
python3 "$HERE/test/rare.py" --programs "$R"
I="-I. -I$R -I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
RUN="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c libretro.c"
rm -f "$R/simple" "$R/fast"
python3 "$SRC/cpu_mips.py" "$R/cpu_mips_regs.h" > "$R/cpu_mips.S"
# shellcheck disable=SC2086
(cd "$SRC" && gcc -O2 -w '-DPR_CORE="snes"' $I $W -o "$R/simple" $RUN $SIMPLE -lm) &
# shellcheck disable=SC2046,SC2086
(cd "$SRC" && "${X}gcc" $(core_flags O2) -w '-DPR_CORE="snes"' -DCPU_ASM -DPAINTER -DPAINTER_ASM -DFAST_SOUND -DSOUND_ASM -static -no-pie $I $W \
	-o "$R/fast" $RUN $(echo "$SIMPLE" | sed 's/ ppu\.c apu\.c dsp\.c/ round.c painter.c sound.c painter_mips.S sound_mips.S spc_mips.S/') "$R/cpu_mips.S" -lm)
wait
for p in obc1 srtc sdd1 spc7110; do
	timeout 60 "$R/simple" "$R/$p.sfc" --frames=200 --save=199 > "$R/$p.simple" 2>&1 || true
	timeout 100 setarch -R "$QEMU" -cpu 24Kc "$R/fast" "$R/$p.sfc" --frames=200 --save=199 > "$R/$p.fast" 2>&1 || true
	if [ "$(wc -c < "$R/$p.simple")" -lt 1000000 ]; then echo "  WRONG program $p: the simple core does not run it"; bad=1
	elif cmp "$R/$p.simple" "$R/$p.fast"; then echo "program $p: the same on the console's processor"
	else echo "  WRONG program $p: not the same"; bad=1; fi
	rm -f "$R/$p.simple" "$R/$p.fast"
done
exit $bad

#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpugen.sh [NAME] [cpugen args...]
#   Builds and runs test/cpugen.c, the differential step/loop harness of the
#   generated 65816 core, against the sources of $TREES/snes9x2005-NAME
#   (NAME - : the default build's tree; default NAME=gen-trace: a tree with patches 0003 and 0004, as built by
#   VARIANT=gen-trace DEFS="-DGSU_ASM -DCPU_TRACE -DCPU_GEN" ./build.sh).
#   Target toolchain, the core's flags plus -DCPU_TRACE; static; qemu-user.
#   Reference: the tree's cpuops.c, getset.c, globals.c and cpuexec.c's
#   S9xMainLoop_* and S9xMainLoop_Orig (0004's renamed dispatcher, the
#   generated loop's overclock fallback), extracted verbatim into refloop.c.  Generated: the tree's
#   cpu_gen.c, compiled with -DCPU_GEN_STEP and with -DCPU_GEN.
#   ASM=1: the generated core is instead the tree's cpu_gen_asm.c, compiled
#   once with -DCPU_GEN_ASM -DCPU_GEN_ASM_STEP (cpu_gen_step() and
#   S9xMainLoop()); ASM=torture adds -DGEN_ASM_TORTURE (every C call from the
#   asm trashes the caller-saved registers, $gp and $at).  ASM modes also
#   check that the object is position independent the static-PIE way (no
#   allocated R_MIPS_32/26 or HI16 other than _gp_disp's: qemu-user cannot
#   run the device's static PIE, so this is checked on the object).
#   ASM=ship: the loop harness on the SHIPPED form of the generated core: no
#   CPU_TRACE anywhere, so the dispatch tails are the ones that ship (the
#   traced forms used by every other mode and by lockstep have their own).  No
#   step mode (-n 0); the bus log then holds the I/O, HBlank, APU and SA-1
#   events, and the final registers and all memory are compared.
#   Output: $OUT/snes/cpugen/NAME[-asm|-torture]/{cpugen,log.txt};
#   exit status of cpugen.
#   Default args: -s 1 -n 40 -l 60.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
NAME=${1:-gen-trace}; [ $# -ge 1 ] && shift
T=$TREES/snes9x2005-$NAME; [ "$NAME" != - ] || { T=$TREES/snes9x2005; NAME=default; }
GENC=${GENC:-$T/source/cpu_gen_asm.c}	# the generated core to test (a mutant)
[ -f "$T/source/cpu_gen.c" ] || { echo "no $T/source/cpu_gen.c (build VARIANT=$NAME first)" >&2; exit 2; }
ASM=${ASM:-}
case "$ASM" in ""|0) ASM=; SUF=;; 1) SUF=-asm;; torture) SUF=-torture;; ship) SUF=-ship;; *) echo "ASM=$ASM?" >&2; exit 2;; esac
D=$OUT/snes/cpugen/$NAME$SUF; rm -rf "$D"; mkdir -p "$D"
F="$(core_flags O2) -DSF2000_NOMMU -DLAGFIX -fno-builtin -DCPU_TRACE -DLOAD_FROM_MEMORY -DNDEBUG"
[ "$ASM" != ship ] || F=$(echo "$F" | sed 's/ -DCPU_TRACE//')
I="-I$T/source -I$T -I$T/libretro-common/include"
python3 - "$T/source/cpuexec.c" "$D/refloop.c" <<'EOF'
import re, sys
s = open(sys.argv[1]).read()
inc = ''.join(re.findall(r'^#include [^\n]*\n', s, re.M))
# from 0004's renamed dispatcher (S9xMainLoop_Orig under -DCPU_GEN, the
# generated loop's fallback) to the end of S9xMainLoop_NoSA1_NoSFX
i = s.index('#if defined(CPU_GEN) || defined(CPU_GEN_ASM) /* Frog2000 0004')
j = s.index('void S9xMainLoop_NoSA1_NoSFX()\n')
j = s.index('\n}\n', s.index('} while(!finishedFrame);', j)) + 3
body = s[i:j]
assert body.count('void S9xMainLoop_') == 5 and 'void S9xMainLoop_Orig(void)' in body
protos = ''.join(re.findall(r'^void S9xMainLoop_\w+\(void\);\n', s, re.M))
assert protos.count('\n') == 4
open(sys.argv[2], 'w').write('/* cpuexec.c S9xMainLoop* (extracted by test/cpugen.sh) */\n' + inc + protos + body)
EOF
cd "$D"
for f in cpuops getset globals; do
	${X}gcc $F $I -c "$T/source/$f.c" -o $f.o 2> $f.err || { cat $f.err >&2; exit 1; }
done
${X}gcc $F $I -std=gnu11 -Wall -Wextra -c "$HERE/test/cpugen.c" -o cpugen.o
if [ -n "$ASM" ]; then
	[ -f "$T/source/cpu_gen_asm.c" ] || { echo "no $T/source/cpu_gen_asm.c" >&2; exit 2; }
	TORT=; [ "$ASM" = torture ] && TORT=-DGEN_ASM_TORTURE
	${X}gcc $F $I -DCPU_GEN_ASM -c refloop.c -o refloop.o
	STEP=-DCPU_GEN_ASM_STEP; [ "$ASM" != ship ] || STEP=
	${X}gcc $F $I -std=gnu11 -Wall -Wextra -Werror -DCPU_GEN_ASM $STEP $TORT \
		-I"$T/source" -c "$GENC" -o gen_asm.o
	GEN="gen_asm.o"
	if [ "$ASM" = ship ]; then
		echo 'void cpu_gen_step(void); void cpu_gen_step(void) { }' > stub.c; ${X}gcc $F -c stub.c; GEN="gen_asm.o stub.o"
		[ $# -ge 1 ] || set -- -s 1 -l 400
		set -- -n 0 "$@"
	fi
	${X}readelf -rW gen_asm.o | awk '/^Relocation section/ { sec = $3 }
		/R_MIPS_/ && sec != "\x27.rel.pdr\x27" && ($3 == "R_MIPS_32" || $3 == "R_MIPS_26" ||
		($3 == "R_MIPS_HI16" && $5 != "_gp_disp")) { print "not PIC: " sec " " $3 " " $5; bad = 1 }
		END { exit bad }' >&2 || { echo "cpugen.sh: gen_asm.o is not position independent" >&2; exit 1; }
else
	${X}gcc $F $I -DCPU_GEN -c refloop.c -o refloop.o
	${X}gcc $F $I -DCPU_GEN_STEP -c "$T/source/cpu_gen.c" -o gen_step.o
	${X}gcc $F $I -DCPU_GEN -c "$T/source/cpu_gen.c" -o gen_loop.o
	GEN="gen_step.o gen_loop.o"
fi
${X}gcc $F -static -no-pie -o cpugen cpugen.o refloop.o $GEN cpuops.o getset.o globals.o -lm
[ $# -ge 1 ] || set -- -s 1 -n 40 -l 60
echo "cpugen: $D/cpugen; running $*" >&2
set +e
"$QEMU" -cpu 24Kc ./cpugen "$@" > log.txt 2>&1
rc=$?
tail -20 log.txt
exit $rc

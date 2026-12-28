#!/bin/sh
# SPDX-License-Identifier: MIT
#
# verify_adv.sh: the verifier's adversarial checks (verify_adv.c), natively
# with ASan/UBSan (library sources compiled in) and under qemu-mipsel
# against a mipshost archive.  Fixtures: verify_fixtures.py.
#   OUT=... verify_adv.sh            work dir: $OUT/lib/verify/adv
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
WORK=${FROG2000_WORK:-$FROG2000/build/in}
OUT=${OUT:-$FROG2000/build/out}
QEMU=${QEMU_MIPSEL:-$WORK/qemu-user/inst/bin/qemu-mipsel}
W=$OUT/lib/verify/adv
rm -rf "$W"
mkdir -p "$W/tmp" "$W/fixn" "$W/fixm"
python3 -I "$HERE/verify_fixtures.py" "$W/fixn" "$W/sd" > /dev/null
python3 -I "$HERE/verify_fixtures.py" "$W/fixm" "$W/sd" > /dev/null
OUT=$W "$LIB/build.sh" --test-archives "$W/arch" "$W/sd" "$W/tmp" > "$W/build.log"
GEN=$OUT/lib/gen/frog_fonts.c
[ -f "$GEN" ] || GEN=$(ls "$OUT"/lib/verify/clean/lib/gen/frog_fonts.c)
WRAP="-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free"
gcc -O1 -g -std=c11 -Wall -Wextra -fsanitize=address,undefined -fsanitize-recover=all \
	-DFROG_HOST -DFROG_SD="\"$W/sd\"" -DFROG_TMP_DIR="\"$W/tmp\"" \
	-I"$LIB/include" -I"$LIB/src" -I"$LIB/third_party/stb" \
	"$HERE/verify_adv.c" "$LIB"/src/*.c "$GEN" $WRAP -lm -o "$W/adv-asan" 2> "$W/cc-native.log"
DEV="-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -fomit-frame-pointer -fno-strict-aliasing"
${X}gcc $DEV -std=c11 -Wall -Wextra -DFROG_HOST -include "$W/arch/mipshost/frog_host_config.h" \
	-I"$LIB/include" -static -no-pie "$HERE/verify_adv.c" "$W/arch/mipshost/libfrog.a" $WRAP -lm \
	-o "$W/adv-mips" 2> "$W/cc-mips.log"
echo "== native (ASan/UBSan)"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=0 UBSAN_OPTIONS=print_stacktrace=1 "$W/adv-asan" "$W/fixn" 2>&1 | tee "$W/native.log"
echo "== qemu-mipsel -cpu 24Kc"
"$QEMU" -cpu 24Kc "$W/adv-mips" "$W/fixm" 2>&1 | tee "$W/mips.log"

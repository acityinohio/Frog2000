#!/bin/sh
# SPDX-License-Identifier: MIT
#
# bench/baseline/buildcore.sh CORE VARIANT
#   Builds frogbench (baseline/frogbench.c, the pre-Frog2000 host) linked
#   against CORE compiled with the flag set VARIANT.  This is the recipe of
#   the benchmark baselines (README.md here): the repository-root
#   buildcore.sh of the harness before Frog2000, with only its paths changed.
#   Output: $B/out/frogbench-CORE-VARIANT (qemu-user) and, for pic-*,
#   $B/out/device/frogbench-CORE-VARIANT (device static PIE).
#
# Paths (environment):
#   BASELINE_ROOT  B: where out/, trees/ and wrap/ go (default:
#                  build/baseline; give bench/build.sh and tools/mksd.sh
#                  BASELINE_DIR=$B/out/device)
#   FROG2000_WORK    WORK: holds frog2k-linux-frontend/ and deps/ (default as
#                  in cores/common.sh); FROG2000_DEPS overrides deps/
#   FROGBENCH_C    the frogbench source (default baseline/frogbench.c); the
#                  snes9x2005 baseline was linked with an older revision,
#                  see README.md
#
# Variants:
#   pic-Os / pic-O2 / pic-O3   current frontend ABI (static PIE, -fPIC -mabicalls)
#   nopic-Os / nopic-O2 / nopic-O3  fixed-address non-PIC (-fno-pic -mno-abicalls)
#   Extra flags can be appended with EXTRA="...".
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
CORE=$1; VARIANT=$2
SUFFIX=
# ORDER=FILE links with an ld --section-ordering-file (hot-code layout, see
# tools/mkorder.py); TAG=NAME appends -NAME to the output names.
LDORDER=; [ -n "${ORDER:-}" ] && LDORDER="-Wl,--section-ordering-file=$(cd "$(dirname "$ORDER")" && pwd)/$(basename "$ORDER")"
OUTNAME=$CORE-$VARIANT$SUFFIX${TAG:+-$TAG}
# PGO=gen:DIR builds an instrumented binary that writes .gcda profiles to DIR
# (on the device, e.g. /mnt/sd/BENCH/pgo); PGO=use:DIR builds with them.
# Both use the same tree path so profile names match; untrained functions
# are compiled as without feedback (-fprofile-partial-training).
PGOCF=; PGOLD=
case ${PGO:-} in
gen:*) PGOCF="-fprofile-generate=${PGO#gen:} -fprofile-update=single -fno-profile-values"; PGOLD=-fprofile-generate
	OUTNAME=$OUTNAME-pgogen ;;
use:*) PGOCF="-fprofile-use=${PGO#use:} -fprofile-partial-training -Wno-missing-profile -Wno-coverage-mismatch"
	OUTNAME=$OUTNAME-pgo ;;
"") ;;
*) echo "PGO must be gen:DIR or use:DIR" >&2; exit 2 ;;
esac
unset CDPATH
HERE=$(cd "$(dirname "$0")" && pwd)            # bench/baseline
B=${BASELINE_ROOT:-$FROG2000/build/baseline}; mkdir -p "$B"; B=$(cd "$B" && pwd)
WORK=${FROG2000_WORK:-$FROG2000/build/in}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
FRONT=$WORK/frog2k-linux-frontend
DEPS=${FROG2000_DEPS:-$WORK/deps}
OUT=$B/out
mkdir -p "$DEPS" "$OUT" "$B/trees"

case $VARIANT in
pic-*)   ABI="-G0 -mabicalls -fPIC"; LINK="-static -no-pie"; OPT=${VARIANT#pic-} ;;
nopic-*) ABI="-G0 -mno-abicalls -fno-pic"; LINK="-static -no-pie"; OPT=${VARIANT#nopic-} ;;
*) echo "unknown variant $VARIANT" >&2; exit 2 ;;
esac
PGOTREE=; [ -n "$PGOCF" ] && PGOTREE=-pgo
BASE="-$OPT -EL -march=mips32 -mtune=${TUNE:-mips32} -mabi=32 -msoft-float $ABI \
 -fomit-frame-pointer -ffast-math -fno-strict-aliasing -ffunction-sections -fdata-sections ${EXTRA:-}"
BASE0=$BASE; BASE="$BASE $PGOCF"

# Compiler wrappers append the variant flags *last*, so core Makefiles that
# add their own -O level cannot silently override the variant under test.
mkdir -p "$B/wrap"
for t in gcc g++; do
	cat > "$B/wrap/$t" <<W
#!/bin/sh
exec ${X}$t "\$@" \$LATE_FLAGS
W
	chmod +x "$B/wrap/$t"
done
export LATE_FLAGS="$BASE0"  # libretro-common: never instrumented

clone() { # dir url rev (a no-op when the checkout is already at the pin)
	if [ -d "$DEPS/$1/.git" ] &&
	   [ "$(git -C "$DEPS/$1" rev-parse HEAD 2>/dev/null)" = "$(git -C "$DEPS/$1" rev-parse "$3^{commit}" 2>/dev/null)" ]; then
		return 0
	fi
	[ -d "$DEPS/$1/.git" ] || { git clone -q --filter=blob:none "$2" "$DEPS/$1"; }
	git -C "$DEPS/$1" checkout -q --detach "$3"
}

# libretro-common support archive (same source list as the frontend), built
# with the variant's flags.
clone libretro-common https://github.com/libretro/libretro-common.git 9e2af2c23ff2595f096e2f591ea49a9bcb65401d
LRC=$B/trees/lrc-$VARIANT${EXTRA:+-x$(printf %s "$EXTRA" | md5sum | cut -c1-6)}
if [ ! -f "$LRC/lrc.a" ]; then
	rm -rf "$LRC"; mkdir -p "$LRC"
	for src in compat/compat_posix_string.c compat/compat_snprintf.c compat/compat_strcasestr.c \
		compat/compat_strl.c compat/fopen_utf8.c encodings/encoding_crc32.c encodings/encoding_utf.c \
		file/file_path.c file/file_path_io.c streams/file_stream.c streams/file_stream_transforms.c \
		string/stdstring.c time/rtime.c vfs/vfs_implementation.c formats/png/rpng.c \
		encodings/encoding_deflate.c streams/trans_stream.c streams/trans_stream_deflate.c \
		streams/trans_stream_pipe.c; do
		"$B/wrap/gcc" -std=gnu11 -D_GNU_SOURCE -I"$DEPS/libretro-common/include" \
			-c "$DEPS/libretro-common/$src" -o "$LRC/$(echo "$src" | tr / _).o"
	done
	${X}ar rcs "$LRC/lrc.a" "$LRC"/*.o
fi

TREE=$B/trees/$CORE-$VARIANT$SUFFIX${EXTRA:+-x$(printf %s "$EXTRA" | md5sum | cut -c1-6)}$PGOTREE
# Profile names are mangled from object paths; strip the tree prefix so they
# do not depend on where the tree lives.
LATE_FLAGS="$BASE"; [ -n "$PGOCF" ] && LATE_FLAGS="$LATE_FLAGS -fprofile-prefix-path=$(cd "$B" && pwd -P)/trees/${TREE##*/}"
case $CORE in
snes9x2005)
	clone snes9x2005 https://github.com/libretro/snes9x2005.git b60356971fc9caae02cd0853676dced886a08be7
	rm -rf "$TREE"; cp -r "$DEPS/snes9x2005" "$TREE"
	for p in "$FRONT"/patches/snes9x2005/*.patch; do patch -s -d "$TREE" -p1 < "$p"; done
	CFLAGS="$BASE -DSF2000_NOMMU" make -s -C "$TREE" platform=unix STATIC_LINKING=1 \
		CC="$B/wrap/gcc" CXX="$B/wrap/g++" AR="${X}ar" fpic= TARGET="$TREE/core.a" -j4 >/dev/null
	INC=$TREE/libretro-common/include; [ -d "$INC" ] || INC=$TREE/source ;;
gambatte)
	clone gambatte https://github.com/libretro/gambatte-libretro.git 9b3b5e3cc18ec92f460d37dd551eaf90c55bfcea
	rm -rf "$TREE"; cp -r "$DEPS/gambatte" "$TREE"
	for p in "$FRONT"/patches/gambatte/*.patch; do patch -s -d "$TREE" -p1 < "$p"; done
	CFLAGS="$BASE" CXXFLAGS="$BASE -fno-exceptions -fno-rtti" make -s -C "$TREE" -f Makefile.libretro \
		platform=unix STATIC_LINKING=1 VIDEO_RGB565=1 HAVE_NETWORK=0 \
		CC="$B/wrap/gcc" CXX="$B/wrap/g++" AR="${X}ar" TARGET="$TREE/core.a" -j4 >/dev/null ;;
fceumm)
	clone fceumm https://github.com/libretro/libretro-fceumm.git b5e3566515c27dc66c9c20572171673126532e06
	rm -rf "$TREE"; cp -r "$DEPS/fceumm" "$TREE"
	for p in "$FRONT"/patches/fceumm/*.patch; do [ -f "$p" ] && patch -s -d "$TREE" -p1 < "$p"; done
	CFLAGS="$BASE -DFRONTEND_SUPPORTS_RGB565" make -s -C "$TREE" -f Makefile.libretro platform=unix \
		STATIC_LINKING=1 WANT_32BPP=0 HAVE_NTSC=0 HAVE_HDPACK=0 \
		CC="$B/wrap/gcc" CXX="$B/wrap/g++" AR="${X}ar" TARGET="$TREE/core.a" -j4 >/dev/null ;;
quicknes)
	clone quicknes https://github.com/libretro/QuickNES_Core.git 7848e1ac22b1c69d056ae4cb57710651ff1dd169
	git -C "$DEPS/quicknes" submodule update -q --init --recursive
	rm -rf "$TREE"; cp -r "$DEPS/quicknes" "$TREE"
	for p in "$FRONT"/patches/quicknes/*.patch; do patch -s -d "$TREE" -p1 < "$p"; done
	F="$BASE -DSF2000 -DNO_UNALIGNED_ACCESS -DFRONTEND_SUPPORTS_RGB565"
	CFLAGS="$F" CXXFLAGS="$F -fno-exceptions -fno-rtti" make -s -C "$TREE" platform=unix STATIC_LINKING=1 \
		CC="$B/wrap/gcc" CXX="$B/wrap/g++" AR="${X}ar" TARGET="$TREE/core.a" -j4 >/dev/null ;;
picodrive)
	clone picodrive https://github.com/libretro/picodrive.git f0d4a0118a9733a1f10bce5a4ac772c474f9300d
	git -C "$DEPS/picodrive" submodule update -q --init --recursive
	rm -rf "$TREE"; cp -r "$DEPS/picodrive" "$TREE"
	patch -s -d "$TREE" -p1 < "$FRONT/patches/mufrog/picodrive-no-chd.patch"
	F="$BASE -D_GNU_SOURCE -include$TC/mipsel-unknown-linux-uclibc/sysroot/usr/include/wchar.h -include$FRONT/src/mufrog_picodrive_config.h -DDR_MP3_NO_STDIO"
	CFLAGS="$F" make -s -C "$TREE" -f Makefile.libretro platform=unix STATIC_LINKING=1 STATIC_LINKING_LINK=1 NO_CD_MEDIA=1 \
		CC="$B/wrap/gcc" CXX="$B/wrap/g++" AR="${X}ar" TARGET="$TREE/core.a" -j4 >/dev/null ;;
gpsp)
	clone gpsp https://github.com/libretro/gpsp.git 5b6e751f4abf368509146cd143c949c1946ac1ae
	rm -rf "$TREE"; cp -r "$DEPS/gpsp" "$TREE"
	for p in "$FRONT"/patches/gpsp/*.patch; do patch -s -d "$TREE" -p1 < "$p"; done
	# Same defines as the frontend's GPSP_CFLAGS; ABI/optimisation from the variant.
	GDEF="-fsigned-char -fwrapv -fno-unwind-tables -fno-asynchronous-unwind-tables \
	 -DMMAP_JIT_CACHE -DROM_BUFFER_SIZE=32 -DHAVE_STRINGS_H -DHAVE_STDINT_H -DHAVE_INTTYPES_H \
	 -D__LIBRETRO__ -DINLINE=inline -DHAVE_DYNAREC -DMIPS_ARCH -DGPSP_DYNAREC_SAFE_SMC_PATCH \
	 -DGPSP_DYNAREC_SAFE_FALLBACK -DGPSP_ROM_BUFFER_MMAP -DROM_TRANSLATION_CACHE_SIZE=524288 \
	 -DRAM_TRANSLATION_CACHE_SIZE=131072 -DTRANSLATOR_WORKSPACE_SIZE=9216 -DFRONTEND_SUPPORTS_RGB565"
	# Translator first, with the frontend's no-computed-jump flags appended
	# last (the NOMMU device build forbids jump tables in translate_block_arm).
	LATE_FLAGS="$BASE -fno-expensive-optimizations -fno-jump-tables -fno-tree-switch-conversion" \
	make -s -C "$TREE" cpu_threaded.o platform=rs90 STATIC_LINKING=1 CC="$B/wrap/gcc" \
		CXX="$B/wrap/g++" AR="${X}ar" CFLAGS="$BASE $GDEF" OPTIMIZE="-DNDEBUG" >/dev/null
	make -s -C "$TREE" platform=rs90 STATIC_LINKING=1 CC="$B/wrap/gcc" CXX="$B/wrap/g++" \
		AR="${X}ar" CFLAGS="$BASE $GDEF" OPTIMIZE="-DNDEBUG" TARGET="$TREE/core.a" -j4 >/dev/null
	if ${X}objdump -dr --disassemble=translate_block_arm "$TREE/cpu_threaded.o" | \
		grep -Eq '[[:space:]]jr[[:space:]]+(a[0-3]|v[01]|t[0-9]|s[0-8]|gp|sp|fp)'; then
		echo "gpSP: computed jump remains in NOMMU ARM translator" >&2; exit 1
	fi ;;
snes9x2002)
	clone snes9x2002 https://github.com/libretro/snes9x2002.git 39e0d8c6daf4b1b1302eeecfee8309570aeb6a82
	rm -rf "$TREE"; cp -r "$DEPS/snes9x2002" "$TREE"
	CFLAGS="$BASE" make -s -C "$TREE" platform=unix STATIC_LINKING=1 \
		CC="$B/wrap/gcc" CXX="$B/wrap/g++" AR="${X}ar" fpic= TARGET="$TREE/core.a" -j4 >/dev/null
	"$B/wrap/gcc" -I"$TREE/libretro/libretro-common/include" -c \
		"$TREE/libretro/libretro-common/streams/memory_stream.c" -o "$TREE/memstream.o"
	${X}ar rs "$TREE/core.a" "$TREE/memstream.o" ;;
*) echo "unknown core $CORE" >&2; exit 2 ;;
esac

LRINC=$(dirname "$(find "$TREE" -name libretro.h | head -1)")
${X}gcc $BASE -std=c11 -I"$LRINC" -c "${FROGBENCH_C:-$HERE/frogbench.c}" -o "$TREE/frogbench.o"
${X}g++ $BASE $LINK -Wl,--gc-sections $LDORDER -o "$OUT/frogbench-$OUTNAME" \
	"$TREE/frogbench.o" "$TREE/core.a" "$LRC/lrc.a" -lm 2>&1 | grep -v 'linking abicalls files with non-abicalls' || true
test -x "$OUT/frogbench-$OUTNAME"
${X}size "$OUT/frogbench-$OUTNAME" | tail -1

# Device build: the same objects linked exactly like the frontend's cores
# (static PIE relocated by the SF2000 NOMMU loader, rcrt1 start files, the
# frontend's mmap-backed allocator via --wrap).  PIC variants only.
case $VARIANT in pic-*)
	SYSROOT=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
	GCCLIB=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
	mkdir -p "$OUT/device"
	${X}g++ -Os -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 \
		-c "$FRONT/src/nommu_new.cpp" -o "$TREE/nommu_new.o"
	${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections $LDORDER $PGOLD \
		-o "$OUT/device/frogbench-$OUTNAME" \
		"$SYSROOT/rcrt1.o" "$SYSROOT/crti.o" "$GCCLIB/crtbeginS.o" \
		"$TREE/frogbench.o" "$TREE/nommu_new.o" "$TREE/core.a" "$LRC/lrc.a" -lm \
		-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free \
		"$GCCLIB/crtendS.o" "$SYSROOT/crtn.o"
	file "$OUT/device/frogbench-$OUTNAME" | sed 's/^.*: /device: /' ;;
esac

# SPDX-License-Identifier: MIT
#
# cores/common.sh: shared settings for the per-core build scripts.
# Sourced (POSIX sh) by cores/<core>/build.sh, which must set HERE to
# its own directory first:
#
#   HERE=$(cd "$(dirname "$0")" && pwd); . "$HERE/../common.sh"
#
# Contract for every cores/<core>/build.sh, for a core of our own
# cores/frog2000-<core>/build.sh:
#   - builds $OUT/cores/<core>.a: the core, patched or our own, as a static archive that
#     exports the plain libretro API (retro_*), compiled with core_flags below;
#   - writes $OUT/cores/<core>.info: "core=<id> abi=<state layout version>
#     rate=<audio Hz> opt=<-O level> patches=<list>";
#   - never modifies $WORK or $DEPS checkouts: it copies sources into
#     $TREES/<core> and patches the copy;
#   - is idempotent and needs no network once $DEPS holds the pinned clones.
# The same archive is linked into the player (frog2000-<core>) and into
# frogbench (frogbench-<core>-frog2000), so the benchmark measures exactly the
# shipped core.
set -eu
# A CDPATH in the caller's environment makes cd print the directory it
# chose (and may choose another one), which $(cd DIR && pwd) captures: every
# path below would be wrong.  Nothing here wants CDPATH.
unset CDPATH
# FROG2000: the root of the source tree.  HERE is
# cores/<core> for the core build scripts; scripts elsewhere set
# FROG2000 before sourcing.  A caller that does neither (HERE elsewhere, or a
# stale FROG2000 inherited from the environment) used to get FROG2000 two levels
# above HERE, and nothing there was found.  So: when
# FROG2000 is not the directory holding cores/common.sh, take the nearest
# ancestor of HERE (else of the current directory) that holds it.  The
# check below uses FROG2000/tools/audit.sh (the device ELF audit every build
# runs), which only a real source tree has.
FROG2000=${FROG2000:-$(cd "${HERE:-.}/../.." 2>/dev/null && pwd)}   # .../frog2000
if [ ! -f "$FROG2000/cores/common.sh" ]; then
	FROG2000=$(cd "${HERE:-.}" && pwd)
	while [ ! -f "$FROG2000/cores/common.sh" ] && [ "$FROG2000" != / ]; do
		FROG2000=$(dirname "$FROG2000")
	done
fi
[ -f "$FROG2000/cores/common.sh" ] || { echo "common.sh: no Frog2000 source tree above ${HERE:-$PWD}" >&2; exit 1; }
FROG2000=$(cd "$FROG2000" && pwd)
REPO=$FROG2000
[ -f "$FROG2000/tools/audit.sh" ] || { echo "common.sh: bad FROG2000=$FROG2000 (no tools/audit.sh)" >&2; exit 1; }
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
WORK=${FROG2000_WORK:-$FROG2000/build/in}
FRONT=$WORK/frog2k-linux-frontend
DEPS=${FROG2000_DEPS:-$WORK/deps}
OUT=${FROG2000_OUT:-$FROG2000/build/out}
TREES=$OUT/trees
mkdir -p "$OUT/cores" "$TREES" "$DEPS"

# Static-PIE ABI of every SF2000 userspace binary.
ABI="-G0 -mabicalls -fPIC"
# core_flags OPT -> the base flag set (the set the frogbench device runs
# measured: bench/baseline/buildcore.sh; variant/core defines are
# added by each build.sh).
core_flags() {
	echo "-$1 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float $ABI \
-fomit-frame-pointer -ffast-math -fno-strict-aliasing -ffunction-sections -fdata-sections"
}

# Compiler wrappers that append $LATE_FLAGS last, so a core Makefile's own
# -O level cannot override ours.
WRAP=$OUT/wrap
mkdir -p "$WRAP"
for t in gcc g++; do
	cat > "$WRAP/$t.tmp$$" <<W
#!/bin/sh
exec ${X}$t "\$@" \$LATE_FLAGS
W
	chmod +x "$WRAP/$t.tmp$$"; mv -f "$WRAP/$t.tmp$$" "$WRAP/$t"
done

# clone DIR URL REV: pinned upstream checkout in $DEPS (blobless).
# Serialised with flock because several streams build at once, and a no-op
# when the checkout is already at the pin (no index write).
clone() {
	if [ -d "$DEPS/$1/.git" ] &&
	   [ "$(git -C "$DEPS/$1" rev-parse HEAD 2>/dev/null)" = "$(git -C "$DEPS/$1" rev-parse "$3^{commit}" 2>/dev/null)" ]; then
		return 0
	fi
	(
		flock 9
		[ -d "$DEPS/$1/.git" ] || git clone -q --filter=blob:none "$2" "$DEPS/$1"
		git -C "$DEPS/$1" checkout -q --detach "$3"
	) 9>"$DEPS/.frog2000-clone.lock"
}

# fresh_tree NAME SRC: $TREES/NAME as a clean copy of SRC.
fresh_tree() {
	rm -rf "$TREES/$1"; cp -r "$2" "$TREES/$1"; echo "$TREES/$1"
}

# build_lrc: $OUT/cores/lrc.a, the libretro-common subset the cores expect
# from their frontend (same source list as frogbench's buildcore.sh, now
# bench/baseline/buildcore.sh, plus memory_stream.c), -O2.
build_lrc() {
	[ -f "$OUT/cores/lrc.a" ] && return 0
	clone libretro-common https://github.com/libretro/libretro-common.git 9e2af2c23ff2595f096e2f591ea49a9bcb65401d
	# private build dir + atomic rename: several streams may build it at once
	d=$(mktemp -d "$TREES/lrc.XXXXXX")
	for src in compat/compat_posix_string.c compat/compat_snprintf.c compat/compat_strcasestr.c \
		compat/compat_strl.c compat/fopen_utf8.c encodings/encoding_crc32.c encodings/encoding_utf.c \
		file/file_path.c file/file_path_io.c streams/file_stream.c streams/file_stream_transforms.c \
		string/stdstring.c time/rtime.c vfs/vfs_implementation.c formats/png/rpng.c \
		encodings/encoding_deflate.c streams/trans_stream.c streams/trans_stream_deflate.c \
		streams/trans_stream_pipe.c streams/memory_stream.c; do
		LATE_FLAGS="$(core_flags O2)" "$WRAP/gcc" -std=gnu11 -D_GNU_SOURCE \
			-I"$DEPS/libretro-common/include" -c "$DEPS/libretro-common/$src" \
			-o "$d/$(echo "$src" | tr / _).o"
	done
	${X}ar rcs "$d/lrc.a" "$d"/*.o && mv -f "$d/lrc.a" "$OUT/cores/lrc.a.$$" &&
		mv -f "$OUT/cores/lrc.a.$$" "$OUT/cores/lrc.a"
	rm -rf "$d"
}

LRINC=$DEPS/libretro-common/include

#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/fetch.sh [--qemu] [--tests] [--check]
#
# Gets every outside source Frog2000 is built from, each at one exact commit
# or with its sha256 checked (tools/pins.sh), into build/in (or
# $FROG2000_WORK).  Nothing is installed and nothing outside that directory
# is written; no root.  What is there already is not fetched again.  In the archive of
# tools/source-bundle.sh everything is there but the compiler (its BUILD.txt).
#
#   toolchain/              the MIPS compiler of frog2k-linux (a release file)
#   frog2k-linux/           kernel patches, device tree, loader, panel bring-up
#   linux-7.1.4/            the kernel, cut down and patched by frog2k-linux
#   frog2k-linux-frontend/  the frontend our player began as, core patches
#   deps/                   the four emulators of others, Snes9x 2005 and PicoDrive to compare our own two with,
#                           libretro-common
# The title databases come later, from tools/artpack/build.sh.
#
#   --qemu    also the console's emulator (frog2k-qemu with our patches) and
#             qemu-user, built into build/in/qemu-system and build/in/qemu-user:
#             for test/ only, about 3.5 GB and 20 minutes
#   --tests   also free test ROMs into build/ext, and the free games of
#             bench/homebrew-roms into build/roms
#   --check   only: do the build scripts name the same commits as pins.sh, and
#             does every game have an address?
#
# Needs these hosts: github.com, with release-assets.githubusercontent.com for
# its release files; for the titles and --tests also raw.githubusercontent.com, for --qemu
# gitlab.com (QEMU's build gets one library there, at a fixed commit), for some
# tests pypi.org and files.pythonhosted.org.  The files that have their home
# somewhere else are tried there first, then at a release of this project
# (INPUTS_URL in tools/pins.sh).
#
# The host needs: git curl make gcc g++ python3 with Pillow, patch, dtc,
# flex, bison, bc, xz, ccache, mtools, zip, unzip, flock (Debian: git curl
# build-essential python3-pil device-tree-compiler flex bison bc xz-utils
# ccache mtools dosfstools zip unzip; --qemu: ninja-build pkg-config
# rsync libglib2.0-dev libpixman-1-dev libpng-dev python3-venv; --tests:
# python3-numpy).
set -eu
FROG2000=$(cd "$(dirname "$0")/.." && pwd)
IN=${FROG2000_WORK:-$FROG2000/build/in}
. "$FROG2000/tools/pins.sh"
qemu=0 tests=0 check=0
for a in "$@"; do
	case $a in
	--qemu) qemu=1 ;;
	--tests) tests=1 ;;
	--check) check=1 ;;
	-h|--help) sed -n '3,/^set -eu/p' "$0" | sed '$d'; exit 0 ;;
	*) echo "fetch.sh: unknown option $a" >&2; exit 2 ;;
	esac
done
say() { echo "fetch.sh: $*"; }
# The free games of the benchmark and the system tests: SHA256SUMS says which
# file goes where in build/roms, tools/pr-roms.tsv where a file with that sum is.
GAMES=$FROG2000/bench/homebrew-roms/SHA256SUMS
address() { awk -F '\t' -v s="$1" '$3 == s { print $4; exit }' "$FROG2000/tools/pr-roms.tsv"; }

if [ $check = 1 ]; then
	bad=0
	has() { # COMMIT FILE
		grep -q "$1" "$FROG2000/$2" || { say "$2 does not name $1"; bad=1; }
	}
	pin() { echo "$PINS" | awk -v d="$1" '$1 == d { print $3 }'; }
	for c in gambatte quicknes snes9x2005 picodrive gpsp_multicore pce_fast; do has "$(pin deps/$c)" "cores/$c/build.sh"; done
	has "$(pin deps/libretro-common)" cores/common.sh
	has "$(pin deps/libretro-common)" cores/frog2000-snes/build.sh
	has "$(pin deps/libretro-common)" cores/frog2000-genesis/build.sh
	has "$LRC_CORES_REV" cores/picodrive/build.sh
	has "$LRC_CORES_REV" cores/gpsp_multicore/build.sh
	while read -r sum name; do
		[ -n "$(address "$sum")" ] || { say "tools/pr-roms.tsv has no address for $name"; bad=1; }
	done < "$GAMES"
	[ $bad = 0 ] && say "the build scripts and pins.sh agree, every game has an address"
	exit $bad
fi

miss=
for t in git curl make gcc g++ python3 patch dtc flex bison bc xz ccache mcopy zip unzip flock sha256sum; do
	command -v $t > /dev/null 2>&1 || miss="$miss $t"
done
python3 -c 'import PIL' 2> /dev/null || miss="$miss python3-PIL"
[ $qemu = 0 ] || for t in ninja pkg-config rsync; do command -v $t > /dev/null 2>&1 || miss="$miss $t"; done
# Without libpng QEMU builds all the same, but it cannot take a screenshot, and most system tests take one.
[ $qemu = 0 ] || pkg-config --exists libpng 2> /dev/null || miss="$miss libpng"
[ $tests = 0 ] || python3 -c 'import numpy' 2> /dev/null || miss="$miss python3-numpy"
[ -z "$miss" ] || { say "missing on this machine:$miss"; exit 1; }
mkdir -p "$IN"; IN=$(cd "$IN" && pwd)

fetch_pins() { # LIST BASE
	echo "$1" | while read -r dir url rev; do
		[ -n "$dir" ] || continue
		say "$dir ${rev%"${rev#????????????}"}"
		checkout "$2/$dir" "$url" "$rev" || exit 1
	done
}

# ---- toolchain ----
case $(uname -m) in
x86_64|amd64) arch=x86_64 name=$TOOLCHAIN_NAME_x86_64 sum=$TOOLCHAIN_SHA256_x86_64 ;;
aarch64|arm64) arch=arm64 name=$TOOLCHAIN_NAME_arm64 sum=$TOOLCHAIN_SHA256_arm64 ;;
*) say "no toolchain for $(uname -m)"; exit 1 ;;
esac
T=$IN/toolchain/mipsel-unknown-linux-uclibc
if [ ! -x "$T/bin/mipsel-unknown-linux-uclibc-gcc" ]; then
	say "toolchain $TOOLCHAIN_VERSION ($arch)"
	download "$TOOLCHAIN_BASE/$name" "$sum" "$IN/download/$name"
	mkdir -p "$IN/toolchain"
	tar -xJf "$IN/download/$name" -C "$IN/toolchain"
fi
"$T/bin/mipsel-unknown-linux-uclibc-gcc" -dumpversion > /dev/null

# ---- sources ----
fetch_pins "$PINS" "$IN"
if [ -f "$IN/commits/deps/libretro-common-$LRC_CORES_REV.commit" ]; then      # from source-bundle.sh's archive
	restore "$IN/deps/libretro-common-$LRC_CORES_REV" "$LRC_CORES_REV"
	git -C "$IN/deps/libretro-common" fetch -q --update-shallow "$IN/deps/libretro-common-$LRC_CORES_REV" HEAD
fi
# the blobs of the second state of libretro-common, so that builds need no network
git -C "$IN/deps/libretro-common" archive --format=tar "$LRC_CORES_REV" include > /dev/null

# ---- the kernel: source, configuration, device tree, by frog2k-linux's own rules ----
K=$IN/linux-$LINUX_VERSION F=$IN/frog2k-linux
# source-bundle.sh's archive has the kernel patched already: make must not begin with it anew (-o).
# tree_sum below looks at the files themselves.
have=
[ ! -d "$IN/commits" ] || [ ! -f "$K/.patched" ] || have=1
if [ ! -f "$K/.patched" ] || [ ! -f "$F/build/linux-sf2000-full/.config" ] || [ ! -f "$F/build/sf2000.dtb" ]; then
	say "linux $LINUX_VERSION"
	make -s ${have:+-o "$K/.patched"} -C "$F" ROOTFS=full LINUX_SRC="$K" LINUX_SLIM_WORK="$IN/linux-slim.tmp" \
		TOOLCHAIN_DIR="$T" FROG_TOOLCHAIN_PREFIX="$IN/toolchain/none" CCACHE_DIR="$IN/ccache" \
		"$K/.patched" build/linux-sf2000-full/.stamp-config build/sf2000.dtb > "$IN/linux.log" 2>&1 ||
		{ tail -20 "$IN/linux.log" >&2; exit 1; }
fi
got=$(tree_sum "$K")
[ "$got" = "$LINUX_TREE_SUM" ] ||
	{ say "$K is not the kernel source Frog2000 was made with (sum $got, want $LINUX_TREE_SUM)"; exit 1; }

# ---- tests ----
if [ $tests = 1 ]; then
	fetch_pins "$PINS_TESTS" "$FROG2000/build/ext"
	say "free games"
	while read -r sum name; do
		url=$(address "$sum")
		[ -n "$url" ] || { say "tools/pr-roms.tsv has no address for $name"; exit 1; }
		download "$url" "$sum" "$FROG2000/build/roms/$name"
	done < "$GAMES"
fi
if [ $qemu = 1 ]; then
	fetch_pins "$PINS_QEMU" "$IN"
	Q=qemu-$QEMU_VERSION
	download "$QEMU_URL" "$QEMU_SHA256" "$IN/download/$Q.tar.xz"
	mkdir -p "$IN/frog2k-qemu/.cache"
	ln -sf "$IN/download/$Q.tar.xz" "$IN/frog2k-qemu/.cache/$Q.tar.xz"
	say "qemu-system-mipsel with the SF2000 board"
	[ -x "$IN/qemu-system/$Q/build/qemu-system-mipsel" ] ||
		make -C "$IN/frog2k-qemu" QEMU_WORK="$IN/qemu-system" build > "$IN/qemu-system.log" 2>&1 ||
		{ tail -20 "$IN/qemu-system.log" >&2; exit 1; }
	sh "$FROG2000/tools/qemu-sf2000/build.sh" build
	if [ ! -x "$IN/qemu-user/inst/bin/qemu-mipsel" ]; then
		say "qemu-mipsel"
		mkdir -p "$IN/qemu-user"
		tar -xJf "$IN/download/$Q.tar.xz" -C "$IN/qemu-user"
		(cd "$IN/qemu-user/$Q" && ./configure --target-list=mipsel-linux-user --prefix="$IN/qemu-user/inst" \
			--enable-plugins --disable-docs --disable-werror &&
			make -j"$(nproc)" && make install) > "$IN/qemu-user.log" 2>&1 ||
			{ tail -20 "$IN/qemu-user.log" >&2; exit 1; }
	fi
	sh "$FROG2000/tools/plugins/build.sh"
	sh "$FROG2000/tools/qemu-hc15xx/build.sh"
fi
say "done: $IN"

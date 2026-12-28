#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/source-bundle.sh [OUTPUT.tar.xz]
#
# The complete source code that belongs to a built card, in one archive:
# default build/out/Frog2000-source.tar.xz.  The GPL (kernel, Gambatte,
# QuickNES, gpSP), the LGPL (uClibc-ng, the GE library, Nes_Emu) and
# PicoDrive's licence ask for it: put it next to the card in every release,
# built from the same state of this repository.  Contents:
#
#   frog2000/               this repository, as committed (as it stands, with
#                           a warning, when there are changes or no git)
#   in/                     every source tools/fetch.sh got, at its commit
#   in/linux-7.1.4/         the kernel source as built, before os/patches
#   kernel-config/          the configurations of the two kernels
#   toolchain/              source of the C library in every program, and the
#                           build scripts and patches of the toolchain
#   MANIFEST.txt            what is what, with commits
# frog2000/tools/fetch.sh gets the same commits as git repositories, which is
# what the build scripts work from; the copies here stand in for the day an
# address is gone.
set -eu
FROG2000=$(cd "$(dirname "$0")/.." && pwd)
IN=${FROG2000_WORK:-$FROG2000/build/in}
OUT=${FROG2000_OUT:-$FROG2000/build/out}
. "$FROG2000/tools/pins.sh"
case ${1:-} in -h|--help) sed -n '3,/^set -eu/p' "$0" | sed '$d'; exit 0 ;; esac
Z=${1:-$OUT/Frog2000-source.tar.xz}
mkdir -p "$OUT" "$(dirname "$Z")"
B=$(mktemp -d "$OUT/bundle.XXXXXX")
trap 'rm -rf "$B"' EXIT
N=$B/Frog2000-source
mkdir -p "$N/frog2000" "$N/in/deps" "$N/kernel-config" "$N/toolchain"
say() { echo "source-bundle.sh: $*"; }

rev=unknown
if [ "$(git -C "$FROG2000" rev-parse --show-toplevel 2>/dev/null)" = "$FROG2000" ] &&
	[ -z "$(git -C "$FROG2000" status --porcelain)" ]; then
	rev=$(git -C "$FROG2000" rev-parse HEAD)
	git -C "$FROG2000" archive --format=tar HEAD | tar -x -C "$N/frog2000"
else
	say "warning: the source tree is not a clean git checkout; packing it as it stands"
	tar -c -C "$FROG2000" --exclude=./build --exclude=./.git --exclude=__pycache__ . | tar -x -C "$N/frog2000"
fi
echo "Frog2000 $rev" > "$N/MANIFEST.txt"

echo "$PINS" | while read -r dir url want; do
	[ -n "$dir" ] || continue
	[ "$(git -C "$IN/$dir" rev-parse HEAD 2>/dev/null)" = "$want" ] ||
		{ say "$IN/$dir is not at $want (tools/fetch.sh)"; exit 1; }
	mkdir -p "$N/in/$dir"
	git -C "$IN/$dir" archive --format=tar "$want" | tar -x -C "$N/in/$dir"
	# submodules (PicoDrive)
	git -C "$IN/$dir" submodule foreach --quiet --recursive 'echo "$displaypath"' 2>/dev/null |
		while read -r sm; do
			mkdir -p "$N/in/$dir/$sm"
			git -C "$IN/$dir/$sm" archive --format=tar HEAD | tar -x -C "$N/in/$dir/$sm"
		done
	echo "in/$dir $url $want" >> "$N/MANIFEST.txt"
done
mkdir -p "$N/in/deps/libretro-common-$LRC_CORES_REV"
git -C "$IN/deps/libretro-common" archive --format=tar "$LRC_CORES_REV" include |
	tar -x -C "$N/in/deps/libretro-common-$LRC_CORES_REV"
echo "in/deps/libretro-common-$LRC_CORES_REV the headers PicoDrive and gpSP are built with" >> "$N/MANIFEST.txt"

[ "$(tree_sum "$IN/linux-$LINUX_VERSION")" = "$LINUX_TREE_SUM" ] ||
	{ say "$IN/linux-$LINUX_VERSION is not the kernel source (tools/fetch.sh)"; exit 1; }
tar -c -C "$IN" --exclude='*.orig' --exclude='*.rej' "linux-$LINUX_VERSION" | tar -x -C "$N/in"
echo "in/linux-$LINUX_VERSION tag v$LINUX_VERSION ($LINUX_TAG_COMMIT), cut down and patched by frog2k-linux; os/build.sh adds frog2000/os/patches. Untouched: $LINUX_URL sha256 $LINUX_SHA256" >> "$N/MANIFEST.txt"
found=0
for c in "$OUT"/kernel-main/.config "$OUT"/kernel-fallback/.config; do
	[ -f "$c" ] || continue
	# without the folders of this computer; os/build.sh sets the path anew
	sed 's|^CONFIG_INITRAMFS_SOURCE=.*|CONFIG_INITRAMFS_SOURCE="frog2000-initramfs.cpio.gz"|' "$c" \
		> "$N/kernel-config/$(basename "$(dirname "$c")").config"; found=1
done
[ $found = 1 ] || say "warning: no kernel configuration in $OUT (tools/build-card.sh images first)"
echo "kernel-config/ the .config of each kernel (os/build.sh)" >> "$N/MANIFEST.txt"

download "$UCLIBC_URL" "$UCLIBC_SHA256" "$IN/download/uClibc-ng-$UCLIBC_VERSION.tar.xz"
cp "$IN/download/uClibc-ng-$UCLIBC_VERSION.tar.xz" "$N/toolchain/"
checkout "$IN/frog-toolchain" "$TOOLCHAIN_REPO" "$TOOLCHAIN_REV"
git -C "$IN/frog-toolchain" archive --format=tar --prefix=frog-toolchain/ "$TOOLCHAIN_REV" | tar -x -C "$N/toolchain"
{ echo "toolchain/uClibc-ng-$UCLIBC_VERSION.tar.xz $UCLIBC_URL"
  echo "toolchain/frog-toolchain $TOOLCHAIN_REPO $TOOLCHAIN_REV (its Makefile names the GCC and binutils releases)"; } >> "$N/MANIFEST.txt"

if grep -rlF -e "$OUT/" -e "$IN/" "$N/kernel-config" "$N/MANIFEST.txt"; then
	say "error: these files name folders of this computer"; exit 1
fi
say "packing $(du -sh "$N" | cut -f1)"
tar -c -C "$B" --sort=name --owner=0 --group=0 --numeric-owner Frog2000-source | xz -T0 -6 > "$Z.part"
mv "$Z.part" "$Z"
say "$Z ($(wc -c < "$Z") bytes, sha256 $(sha256sum "$Z" | cut -c1-64))"

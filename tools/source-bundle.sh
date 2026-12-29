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
#   in/commits/             the commit of each source, so that tools/fetch.sh can
#                           make the repository again that the build works from
#   in/titles/              the lists of names the title databases are made of
#   MANIFEST.txt            what is what, with commits
#   BUILD.txt               how to build the card from it, without a network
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
mkdir -p "$N/frog2000" "$N/in/deps" "$N/in/commits/deps" "$N/in/titles" "$N/kernel-config" "$N/toolchain"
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

pack() { # REPOSITORY COMMIT NAME: its files into in/NAME, the commit and its list of files into in/commits
	mkdir -p "$N/in/$3" "$(dirname "$N/in/commits/$3")"
	# through an empty repository beside it, so that no .gitattributes changes line ends or leaves files out
	git -C "$1" archive --format=tar "$2" > /dev/null    # (gets what is missing)
	rm -rf "$B/git"; git init -q --bare "$B/git"
	(cd "$1" && cd "$(git rev-parse --git-path objects)" && pwd) > "$B/git/objects/info/alternates"
	echo '* -text -ident -filter -working-tree-encoding -export-ignore -export-subst' > "$B/git/info/attributes"
	git -C "$B/git" archive --format=tar "$(git -C "$1" rev-parse "$2")" | tar -x -C "$N/in/$3"
	git -C "$1" cat-file commit "$2" > "$N/in/commits/$3.commit"
	git -C "$1" ls-tree -r "$2" > "$N/in/commits/$3.files"
}

echo "$PINS" | while read -r dir url want; do
	[ -n "$dir" ] || continue
	[ "$(git -C "$IN/$dir" rev-parse HEAD 2>/dev/null)" = "$want" ] ||
		{ say "$IN/$dir is not at $want (tools/fetch.sh)"; exit 1; }
	pack "$IN/$dir" "$want" "$dir"
	# submodules (PicoDrive)
	git -C "$IN/$dir" submodule foreach --quiet --recursive 'echo "$displaypath"' 2>/dev/null |
		while read -r sm; do
			pack "$IN/$dir/$sm" HEAD "$dir/$sm"
		done
	echo "in/$dir $url $want" >> "$N/MANIFEST.txt"
done
pack "$IN/deps/libretro-common" "$LRC_CORES_REV" "deps/libretro-common-$LRC_CORES_REV"
echo "in/deps/libretro-common-$LRC_CORES_REV its include/ has the headers PicoDrive and gpSP are built with" >> "$N/MANIFEST.txt"

[ "$(tree_sum "$IN/linux-$LINUX_VERSION")" = "$LINUX_TREE_SUM" ] ||
	{ say "$IN/linux-$LINUX_VERSION is not the kernel source (tools/fetch.sh)"; exit 1; }
tar -c -C "$IN" --exclude='*.orig' --exclude='*.rej' "linux-$LINUX_VERSION" | tar -x -C "$N/in"
echo "in/linux-$LINUX_VERSION tag v$LINUX_VERSION ($LINUX_TAG_COMMIT), cut down and patched by frog2k-linux; os/build.sh adds frog2000/os/patches. Untouched: $LINUX_URL sha256 $LINUX_SHA256" >> "$N/MANIFEST.txt"
T=$OUT/artpack/src/dat
[ -d "$T" ] || { say "no $T (tools/build-card.sh titles first)"; exit 1; }
cp -R "$T/." "$N/in/titles/"
echo "in/titles/ No-Intro lists of the libretro-database project, at the commit (its first digits) that is the folder's name; CC BY-SA 4.0" >> "$N/MANIFEST.txt"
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

cat > "$N/BUILD.txt" <<EOF
How to build the card from this archive, without a network
==========================================================

On 64-bit Linux with the packages that frog2000/AGENTS.md names under "Get and build".

One thing is not in here: the compiler as a finished program. toolchain/ has the
scripts that build it, and they name the releases of GCC and binutils they use.
Get the file for your computer once,

  x86-64  $TOOLCHAIN_BASE/$TOOLCHAIN_NAME_x86_64
          sha256 $TOOLCHAIN_SHA256_x86_64
  arm64   $TOOLCHAIN_BASE/$TOOLCHAIN_NAME_arm64
          sha256 $TOOLCHAIN_SHA256_arm64

and put it into the folder in/download (make that folder). Then, in this folder:

  mkdir -p frog2000/build && ln -s ../../in frog2000/build/in
  cd frog2000
  tools/fetch.sh
  tools/build-card.sh --no-fetch

fetch.sh fetches nothing then: it unpacks the compiler, checks that every source is
exactly the commit that MANIFEST.txt names, and prepares the kernel.
The card is frog2000/build/out/Frog2000-sdcard.zip.
EOF

if grep -rlF -e "$OUT/" -e "$IN/" "$N/kernel-config" "$N/MANIFEST.txt" "$N/BUILD.txt"; then
	say "error: these files name folders of this computer"; exit 1
fi
say "packing $(du -sh "$N" | cut -f1)"
tar -c -C "$B" --sort=name --owner=0 --group=0 --numeric-owner Frog2000-source | xz -T0 -6 > "$Z.part"
mv "$Z.part" "$Z"
say "$Z ($(wc -c < "$Z") bytes, sha256 $(sha256sum "$Z" | cut -c1-64))"

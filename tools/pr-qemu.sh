#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/pr-qemu.sh: qemu-mipsel with plugins for tools/pr-speed.py, into build/in/qemu-pr:
# one download of 130 MB and some minutes.
#
# It is not the one of "tools/fetch.sh --qemu".  On the console every address is above
# 0x80000000, and qemu lets no MIPS program get up there.  So a core could tell the test from
# the console by one bit of any address, and behave well only here.  Two lines of qemu
# are changed: a program may use all 32 bits, and stack and heap begin at 0x90000000.
#
# Debian: ninja-build pkg-config libglib2.0-dev python3-venv, besides those of fetch.sh.
set -eu
FROG2000=$(cd "$(dirname "$0")/.." && pwd)
IN=${FROG2000_WORK:-$FROG2000/build/in}
. "$FROG2000/tools/pins.sh"
Q=qemu-$QEMU_VERSION
D=$IN/qemu-pr
[ ! -x "$D/inst/bin/qemu-mipsel" ] || exit 0
mkdir -p "$IN/download" "$D"
download "$QEMU_URL" "$QEMU_SHA256" "$IN/download/$Q.tar.xz"
rm -rf "${D:?}/$Q"
tar -xJf "$IN/download/$Q.tar.xz" -C "$D"
change() {	# FILE FROM TO: exactly one line
	[ "$(grep -cF -- "$2" "$D/$Q/$1")" = 1 ] || { echo "pr-qemu.sh: $1 is not as expected" >&2; exit 1; }
	sed -i "s|$2|$3|" "$D/$Q/$1"
}
change target/mips/cpu-param.h 'VIRT_ADDR_SPACE_BITS 31' 'VIRT_ADDR_SPACE_BITS 32'
change linux-user/mips/target_mman.h 'TARGET_PAGE_ALIGN((1ull << TARGET_VIRT_ADDR_SPACE_BITS) / 3)' '0x90000000ull'
(cd "$D/$Q" && ./configure --target-list=mipsel-linux-user --prefix="$D/inst" \
	--enable-plugins --disable-docs --disable-werror &&
	make -j"${JOBS:-$(nproc)}" && make install) > "$IN/qemu-pr.log" 2>&1 ||
	{ tail -20 "$IN/qemu-pr.log" >&2; exit 1; }
rm -rf "${D:?}/$Q"
echo "pr-qemu.sh: $D/inst/bin/qemu-mipsel"

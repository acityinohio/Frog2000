#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/genesis-new/build.sh: the new core for Genesis, Master System and Game Gear, for the console's processor (issue 40).
# It is not on the card and nothing calls this script yet; the core that is on the card is cores/picodrive.
#
# Contract (cores/common.sh): $OUT/cores/genesis-new.a, .info and .flags.  To try it in the player on a computer:
#
#   PLAYER_OUT=DIR PLAYER_QEMU_ONLY=1 sh player/build.sh picodrive build/out/cores/genesis-new.a
#
# DEFS="-D..." adds defines, NAME=... gives the archive another name.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"
NAME=${NAME:-genesis-new}
[ -f "$LRINC/libretro.h" ] || clone libretro-common https://github.com/libretro/libretro-common.git \
	9e2af2c23ff2595f096e2f591ea49a9bcb65401d
T=$(mktemp -d "$TREES/$NAME.XXXXXX")
trap 'rm -rf "$T"' EXIT
F="$(core_flags O2) ${DEFS:-}"
for f in "$HERE"/*.c; do
	f=$(basename "$f" .c)
	[ "$f" != run ] || continue
	# shellcheck disable=SC2086
	"${X}gcc" $F -std=gnu11 -Wall -Wextra -Werror -I"$HERE" -I"$LRINC" -c "$HERE/$f.c" -o "$T/$f.o"
done
"${X}ar" rcs "$T/core.a" "$T"/*.o
mv -f "$T/core.a" "$OUT/cores/$NAME.a"
ABI=$(sed -n 's/^#define STATE_VERSION \([0-9]*\)u.*/\1/p' "$HERE/libretro.c")
# 1000 and up: a state of the core on the card is never taken for one of this core
printf 'core=genesis-new abi=%s rate=53267 opt=-O2 patches=none defs=%s\n' "$((1000 + ABI))" "$(echo "${DEFS:-}" | tr ' ' ',')" \
	> "$OUT/cores/$NAME.info"
printf '%s\n' "$F" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"

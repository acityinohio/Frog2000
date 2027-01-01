#!/bin/sh
# SPDX-License-Identifier: MIT
# test/whole.sh DIR [ROUNDS]: builds test/whole.c with all parts of the core in DIR, with the compiler's checks, and runs it
set -eu
D=$1 T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
LRINC=${LRINC:-$D/../../build/in/deps/libretro-common/include}
set -- "${2:-150}"
# shellcheck disable=SC2086
for f in libretro machine cart boards cartsound colours ppu apu test/whole; do
	echo "$D/$f.c"
done | xargs -P 2 -n 1 sh -c '"${CC:-gcc}" -std=gnu11 -g -O2 -w -fsanitize=address,undefined -fno-sanitize-recover=all \
	-I"$1" -I"$2" -c "$4" -o "$3/$(basename "$4" .c).o"' sh "$D" "$LRINC" "$T"
"${CC:-gcc}" -fsanitize=address,undefined -o "$T/whole" "$T"/*.o -lm
"$T/whole" "$1"

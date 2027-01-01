#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sound_fast.sh DIR: builds and runs test/sound_fast.c: the fast sound part and the simple one side by side.
set -eu
D=$1; shift
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=${CC:-gcc}; F="-std=gnu11 -g -O1 -Wall -Wextra -Werror ${CHECK--fsanitize=address,undefined -fno-sanitize-recover=all}"
names=""
for n in nes nes_sound nes_sounds cart_sound apu_power apu_reset apu_to apu_read apu_write apu_dmc_byte apu_irq_at apu_dma_at \
	apu_rebase apu_fits; do names="$names -D$n=simple_$n"; done
# shellcheck disable=SC2086
$CC $F $names -c -o "$T/simple.o" "$D/apu.c"
# shellcheck disable=SC2086
$CC $F -o "$T/t" "$D/test/sound_fast.c" "$T/simple.o"
"$T/t" "$@"

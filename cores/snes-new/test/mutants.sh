#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutants.sh: small mistakes in a copy of the source; test/machine.c must find each of them.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=${CC:-gcc}
try() {		# NAME FILE SED-COMMAND
	d=$T/$1; mkdir -p "$d/test"
	cp "$HERE"/*.c "$HERE"/*.h "$d"; cp "$HERE/test/machine.c" "$d/test"
	sed -i "$3" "$d/$2"
	if cmp -s "$d/$2" "$HERE/$2"; then echo "$1: the mistake was not made"; return 1; fi
	$CC -O1 -w -o "$d/t" "$d/test/machine.c" "$d/cart.c" "$d/ppu_ports.c" "$d/apu_none.c" || { echo "$1: does not build"; return 1; }
	if timeout 20 "$d/t" > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
	echo "$1: found ($(grep -c WRONG "$d/log" || true))"
}
bad=0
try none-of-the-lines-is-short machine.c 's/sn.length = 1;/sn.length = 0;/' || bad=1
try irq-one-dot-late machine.c 's/14 + 4 \* sn.htime/18 + 4 * sn.htime/' || bad=1
try nmi-flag-stays machine.c 's/^\t\tsn.nmi_flag = 0;$/\t\t;/' || bad=1
try nmi-not-again machine.c '/case 0x4200:/,/break/s/nmi_line(was);/;/' || bad=1
try dma-at-once machine.c 's/sn.dma_wait = v ? 2 : 0/sn.dma_wait = 0/' || bad=1
try dma-without-lining-up machine.c 's/8 - (sn.clock & 7)/8 \& (sn.clock \& 7)/' || bad=1
try hdma-repeats-always machine.c 's/d->transfer = d->lines >> 7/d->transfer = 1/' || bad=1
try hdma-reads-one-byte-more machine.c 's/if (!d->lines \&\& last)/if (0 \&\& last)/' || bad=1
try hdma-also-in-line-225 machine.c 's/t == H_HDMA \&\& !sn.vblank/t == H_HDMA/' || bad=1
try division-one-step-short machine.c 's/sn.math_left = 16/sn.math_left = 15/' || bad=1
try fast-in-the-lower-banks machine.c 's/i >= 1024 \&\& (a/(a/' || bad=1
try vram-always-open ppu_ports.c 's/return sn.vblank || sn.reg\[0x00\] \& 0x80/return 1/' || bad=1
try vram-reads-ahead ppu_ports.c 's/vram_fetch();\t\t.*/vram_step(); vram_fetch(); sn.vram_addr--;/' || bad=1
try sprites-byte-by-byte ppu_ports.c 's/sn.oam\[a - 1\] = sn.oam_low;/;/' || bad=1
try small-chip-not-again cart.c 's/if (size > part) {/if (size > part \&\& 0) {/' || bad=1
exit $bad

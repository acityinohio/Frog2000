#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutants.sh: small mistakes in a copy of the source; test/machine.c must find each of them, and
# test/sound.c those in the sound side.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=${CC:-gcc}
try() {		# NAME FILE SED-COMMAND
	d=$T/$1; mkdir -p "$d/test"
	cp "$HERE"/*.c "$HERE"/*.h "$d"; cp "$HERE/test/machine.c" "$HERE/test/sound.c" "$d/test"
	sed -i "$3" "$d/$2"
	if cmp -s "$d/$2" "$HERE/$2"; then echo "$1: the mistake was not made"; return 1; fi
	case $2 in apu.c|dsp.c) src="$d/test/sound.c" ;; *) src="$d/test/machine.c $d/cart.c $d/ppu_ports.c $d/apu.c $d/dsp.c" ;; esac
	$CC -O1 -w -o "$d/t" $src -lm || { echo "$1: does not build"; return 1; }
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
try start-program-stops-at-a-page apu.c 's/0xab, 0x01,/0x00, 0x00,/' || bad=1
try start-program-says-it-too-early apu.c 's/0xf8, 0xf5,.*/0xc4, 0xf4,/; s/0xc4, 0xf4,\t\t.*understood.*/0xf8, 0xf5,/' || bad=1
try timer-reading-leaves-it apu.c 's/sn.apu.timer\[r - 0xd\] = 0;/;/' || bad=1
try timer-goes-on-when-off apu.c 's/if (!(sn.apu.control \& 1 << i))/if (0)/' || bad=1
try timer-begins-again-always apu.c 's/if (v \& ~sn.apu.control \& 1 << i)/if (v \& 1 << i)/' || bad=1
try writes-twice-after-a-stop apu.c 's/if (cycle < sn.apu.cycle)\t/if (cycle < sn.apu.cycle \&\& kind != WRITE)\t/' || bad=1
try nothing-under-the-ports apu.c 's/sn.apu.ram\[a\] = v;/if (a < 0xf0 || a > 0xff) sn.apu.ram[a] = v;/' || bad=1
try pal-as-ntsc apu.c 's/cart.pal ? 2128137 : 2147727/2147727/' || bad=1
try shift-13-as-12 dsp.c 's/shift > 12 ? (s >> 3) \* 2048 : //' || bad=1
try filter-2-rounds-otherwise dsp.c 's/(old \* -3 >> 5)/-(old * 3 >> 5)/' || bad=1
try sample-not-cut dsp.c 's/sext15(clamp16(s))/sext15(s)/' || bad=1
try weights-cut-too-early dsp.c 's/t = (int16_t)t;/t = clamp16(t);/' || bad=1
try four-samples-late dsp.c 's/v->start < 2)/v->start < 1)/' || bad=1
try end-without-a-loop-goes-on dsp.c 's/if (!(head \& 2)) {/if (0) {/' || bad=1
try endx-at-the-end dsp.c 's/if (!v->part \&\& head \& 1)/if (v->part == 3 \&\& head \& 1)/' || bad=1
try kon-every-sample dsp.c 's/if (sn.dsp.half ^= 1)/sn.dsp.half = 1; if (1)/' || bad=1
try kon-adds-up dsp.c 's/sn.dsp.kon = v;/sn.dsp.kon |= v;/' || bad=1
try release-by-rate dsp.c 's/level > 8 ? level - 8 : 0/level - (((level - 1) >> 8) + 1)/' || bad=1
try attack-to-7ff dsp.c 's/level >= 0x7e0/level >= 0x7ff/' || bad=1
try decay-one-level-lower dsp.c 's/>> 5) + 1) \* 0x100/>> 5)) * 0x100/' || bad=1
try gain-never-bends dsp.c 's/v->bent < 0x600 ? 32 : 8/32/' || bad=1
try noise-wrong-bit dsp.c 's/(noise ^ noise >> 1) \& 1/(noise ^ noise >> 2) \& 1/' || bad=1
try pitch-not-cut dsp.c 's/if (step > 0x3fff)/if (0)/' || bad=1
try voice-0-is-shaken-too dsp.c 's/if (n \&\& sn.dsp.reg\[PMON\] \& bit)/if (sn.dsp.reg[PMON] \& bit)/; s/sn.dsp.v\[n - 1\]/sn.dsp.v[(n - 1) \& 7]/' || bad=1
try filter-the-wrong-way-round dsp.c 's/(sn.dsp.fir_at + 1 + i) \& 7/(sn.dsp.fir_at - i) \& 7/' || bad=1
try echo-always-writes dsp.c 's/if (!(sn.dsp.reg\[FLG\] \& 0x20))/if (1)/' || bad=1
try echo-length-at-once dsp.c 's/if (!sn.dsp.echo_at)\t/if (1)\t/' || bad=1
try echo-comes-back-twice dsp.c 's/\[EFB\] >> 7/[EFB] >> 6/' || bad=1
try voices-turn-over dsp.c 's/sn.dsp.sum\[k\] = clamp16(sn.dsp.sum\[k\] + t)/sn.dsp.sum[k] = (int16_t)(sn.dsp.sum[k] + t)/' || bad=1
exit $bad

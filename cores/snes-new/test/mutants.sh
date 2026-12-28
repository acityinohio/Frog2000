#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutants.sh [WORD]: small mistakes in a copy of the source; test/machine.c must find each of them, test/sound.c
# those in the sound side and test/picture.c those in the picture.  WORD: only mistakes with this in their name.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=${CC:-gcc}; ONLY=${1:-}; P=$(nproc); n=0; all=0
one() {		# NAME FILE SED-COMMAND
	d=$T/$1; mkdir -p "$d/test"
	cp "$HERE"/*.c "$HERE"/*.h "$d"; cp "$HERE"/test/*.c "$d/test"
	sed -i "$3" "$d/$2"
	if cmp -s "$d/$2" "$HERE/$2"; then echo "$1: the mistake was not made"; return 1; fi
	rest="$d/cart.c $d/ppu_ports.c $d/ppu.c $d/apu.c $d/dsp.c"
	case $2 in apu.c|dsp.c) src="$d/test/sound.c" ;; ppu.c) src="$d/test/picture.c $rest" ;; *) src="$d/test/machine.c $rest" ;; esac
	$CC -O1 -w -o "$d/t" $src -lm || { echo "$1: does not build"; return 1; }
	if timeout 20 "$d/t" > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
	echo "$1: found ($(grep -c WRONG "$d/log" || true))"
}
try() {		# the same; as many at a time as there are processors
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
try none-of-the-lines-is-short machine.c 's/sn.length = 1;/sn.length = 0;/'
try irq-one-dot-late machine.c 's/14 + 4 \* sn.htime/18 + 4 * sn.htime/'
try nmi-flag-stays machine.c 's/^\t\tsn.nmi_flag = 0;$/\t\t;/'
try nmi-not-again machine.c '/case 0x4200:/,/break/s/nmi_line(was);/;/'
try dma-at-once machine.c 's/sn.dma_wait = v ? 2 : 0/sn.dma_wait = 0/'
try dma-without-lining-up machine.c 's/8 - (sn.clock & 7)/8 \& (sn.clock \& 7)/'
try hdma-repeats-always machine.c 's/d->transfer = d->lines >> 7/d->transfer = 1/'
try hdma-reads-one-byte-more machine.c 's/if (!d->lines \&\& last)/if (0 \&\& last)/'
try hdma-also-in-line-225 machine.c 's/t == H_HDMA \&\& !sn.vblank/t == H_HDMA/'
try division-one-step-short machine.c 's/sn.math_left = 16/sn.math_left = 15/'
try fast-in-the-lower-banks machine.c 's/i >= 1024 \&\& (a/(a/'
try vram-always-open ppu_ports.c 's/return sn.vblank || sn.reg\[0x00\] \& 0x80/return 1/'
try vram-reads-ahead ppu_ports.c 's/vram_fetch();\t\t.*/vram_step(); vram_fetch(); sn.vram_addr--;/'
try sprites-byte-by-byte ppu_ports.c 's/sn.oam\[a - 1\] = sn.oam_low;/;/'
try small-chip-not-again cart.c 's/if (size > part) {/if (size > part \&\& 0) {/'
try start-program-stops-at-a-page apu.c 's/0xab, 0x01,/0x00, 0x00,/'
try start-program-says-it-too-early apu.c 's/0xf8, 0xf5,.*/0xc4, 0xf4,/; s/0xc4, 0xf4,\t\t.*understood.*/0xf8, 0xf5,/'
try timer-reading-leaves-it apu.c 's/sn.apu.timer\[r - 0xd\] = 0;/;/'
try timer-goes-on-when-off apu.c 's/if (!(sn.apu.control \& 1 << i))/if (0)/'
try timer-begins-again-always apu.c 's/if (v \& ~sn.apu.control \& 1 << i)/if (v \& 1 << i)/'
try writes-twice-after-a-stop apu.c 's/if (cycle < sn.apu.cycle)\t/if (cycle < sn.apu.cycle \&\& kind != WRITE)\t/'
try nothing-under-the-ports apu.c 's/sn.apu.ram\[a\] = v;/if (a < 0xf0 || a > 0xff) sn.apu.ram[a] = v;/'
try pal-as-ntsc apu.c 's/cart.pal ? 2128137 : 2147727/2147727/'
try shift-13-as-12 dsp.c 's/shift > 12 ? (s >> 3) \* 2048 : //'
try filter-2-rounds-otherwise dsp.c 's/(old \* -3 >> 5)/-(old * 3 >> 5)/'
try sample-not-cut dsp.c 's/sext15(clamp16(s))/sext15(s)/'
try weights-cut-too-early dsp.c 's/t = (int16_t)t;/t = clamp16(t);/'
try four-samples-late dsp.c 's/v->start < 2)/v->start < 1)/'
try end-without-a-loop-goes-on dsp.c 's/if (!(head \& 2)) {/if (0) {/'
try endx-at-the-end dsp.c 's/if (!v->part \&\& head \& 1)/if (v->part == 3 \&\& head \& 1)/'
try kon-every-sample dsp.c 's/if (sn.dsp.half ^= 1)/sn.dsp.half = 1; if (1)/'
try kon-adds-up dsp.c 's/sn.dsp.kon = v;/sn.dsp.kon |= v;/'
try release-by-rate dsp.c 's/level > 8 ? level - 8 : 0/level - (((level - 1) >> 8) + 1)/'
try attack-to-7ff dsp.c 's/level >= 0x7e0/level >= 0x7ff/'
try decay-one-level-lower dsp.c 's/>> 5) + 1) \* 0x100/>> 5)) * 0x100/'
try gain-never-bends dsp.c 's/v->bent < 0x600 ? 32 : 8/32/'
try noise-wrong-bit dsp.c 's/(noise ^ noise >> 1) \& 1/(noise ^ noise >> 2) \& 1/'
try pitch-not-cut dsp.c 's/if (step > 0x3fff)/if (0)/'
try voice-0-is-shaken-too dsp.c 's/if (n \&\& sn.dsp.reg\[PMON\] \& bit)/if (sn.dsp.reg[PMON] \& bit)/; s/sn.dsp.v\[n - 1\]/sn.dsp.v[(n - 1) \& 7]/'
try filter-the-wrong-way-round dsp.c 's/(sn.dsp.fir_at + 1 + i) \& 7/(sn.dsp.fir_at - i) \& 7/'
try echo-always-writes dsp.c 's/if (!(sn.dsp.reg\[FLG\] \& 0x20))/if (1)/'
try echo-length-at-once dsp.c 's/if (!sn.dsp.echo_at)\t/if (1)\t/'
try echo-comes-back-twice dsp.c 's/\[EFB\] >> 7/[EFB] >> 6/'
try voices-turn-over dsp.c 's/sn.dsp.sum\[k\] = clamp16(sn.dsp.sum\[k\] + t)/sn.dsp.sum[k] = (int16_t)(sn.dsp.sum[k] + t)/'
try pic-second-tile-row-is-the-next-number ppu.c 's/(y >> 3) \* 16) & 0x3ff/(y >> 3)) \& 0x3ff/'
try pic-mode-0-shares-its-palettes ppu.c 's/(mode ? 0 : (unsigned)n \* 32)/0/'
try pic-direct-colour-without-the-map ppu.c 's/d.colour = direct(c, pal);/d.colour = direct(c, 0);/'
try pic-line-1-is-row-0 ppu.c 's/mosaic ? sn.mosaic_from : sn.v;$/(mosaic ? sn.mosaic_from : sn.v) - 1u;/'
try pic-tall-map-in-the-wrong-part ppu.c 's/a += sc & 1 ? 0x800 : 0x400;/a += 0x800;/'
try pic-turned-as-if-8-wide ppu.c 's/x ^= w - 1;/x ^= 7;/'
try pic-turned-as-if-8-high ppu.c 's/y ^= h - 1;/y ^= 7;/'
try pic-bg3-never-in-front ppu.c 's/d.front = 13;/;/'
try pic-bg3-always-in-front ppu.c 's/ \&\& sn.reg\[0x05\] & 8)/)/'
try pic-order-of-mode-0 ppu.c 's/{ 2, 5 }, { 1, 4 } };/{ 1, 5 }, { 2, 4 } };/'
try pic-order-of-the-other-modes ppu.c 's/{ { 5, 11 }, { 2, 8 } }/{ { 5, 8 }, { 2, 11 } }/'
try pic-sprites-1-and-2-changed ppu.c 's/{ 3, 6, 9, 12 }/{ 3, 9, 6, 12 }/'
try pic-first-column-has-an-offset ppu.c 's/if (!column)/if (0)/'
try pic-offset-one-column-late ppu.c 's/bx = (column - 1) \* 8/bx = column * 8/'
try pic-offset-with-the-fine-scroll ppu.c 's/(ex & 0x3f8)/(ex \& 0x3ff)/'
try pic-offset-added-to-the-scroll ppu.c 's/\*at_y = y + (ey & 0x3ff);/*at_y += ey \& 0x3ff;/'
try pic-offset-of-bg2-for-both ppu.c 's/valid = 0x2000u << n/valid = 0x6000u/'
try pic-mode-4-only-sideways ppu.c 's/if (mode == 4) {/if (0) {/'
try pic-mosaic-at-the-new-size-at-once ppu.c 's/>= sn.mosaic_size) {/>= (sn.reg[0x06] >> 4) + 1) {/'
try pic-mosaic-for-all ppu.c 's/mosaic = sn.reg\[0x06\] >> n & 1;/mosaic = (sn.reg[0x06] \& 15) != 0;/'
try pic-mosaic-moves-with-the-scroll ppu.c 's/mosaic ? i - i % size : i, y = line, at_x = x + sn.scroll\[n \* 2\]/i, y = line, at_x = mosaic ? (i + sn.scroll[n * 2]) - (i + sn.scroll[n * 2]) % size : i + sn.scroll[n * 2]/'
try pic-no-mosaic-of-one-dot ppu.c 's/= mosaic ? bg\[n\]\[0\]\[i\] : bg_pixel/= bg_pixel/'
try pic-half-dots-changed ppu.c 's/bg\[n\]\[0\]\[i\] = bg_pixel(n, at_x \* 2, at_y);/bg[n][0][i] = bg_pixel(n, at_x * 2 + 1, at_y);/'
try pic-interlace-in-every-mode ppu.c 's/laced = hires \&\& sn/laced = sn/'
try pic-interlace-one-row-off ppu.c 's/y = y \* 2 + (mosaic/y = y * 2 - 1 + (mosaic/'
try pic-interlace-writes-both-rows ppu.c 's/if (!laced || i == sn.field) {/if (1) {/'
try pic-mode-7-keeps-the-lowest-bits ppu.c 's/return v & ~63;/return v;/'
try pic-mode-7-difference-not-cut ppu.c 's/return v < 0 ? v | 0x1c00 : v & ~0x1c00;/return v;/'
try pic-mode-7-nothing-beyond-the-map ppu.c 's/& ~1023 \&\& flip & 0x80/\& ~1023/'
try pic-mode-7-tile-0-beyond-the-map ppu.c 's/if (flip & 0x40)/if (1)/'
try pic-mode-7-not-turned ppu.c 's/x ^= 255;/;/'
try pic-mode-7-bg2-mosaic-like-bg1 ppu.c 's/mosaic_x = sn.reg\[0x06\] >> n & 1/mosaic_x = mosaic_y/'
try pic-mode-7-second-layer-has-8-bits ppu.c 's/c \&= 127;/;/'
try pic-sprites-one-line-late ppu.c 's/row = (sn.v - 1u - sn.oam/row = (sn.v - 2u - sn.oam/'
try pic-33-sprites ppu.c 's/if (in == 32) {/if (in == 33) {/; s/range\[32\]/range[33]/'
try pic-35-tiles ppu.c 's/tiles++ == 34/tiles++ == 35/'
try pic-too-many-tiles-from-the-front ppu.c 's/while (in--) {/for (int all = in, j = 0; j < all; j++) { in = j;/'
try pic-tiles-outside-count ppu.c 's/if (x != -256 \&\& (left <= -8 || left >= 256))/if (0)/'
try pic-minus-256-does-not-count ppu.c 's/x != -256 \&\& //g'
try pic-sprite-carry-to-the-next-row ppu.c 's/((tile + (row >> 3) \* 16) & 0xf0) | ((tile + col) & 15)/((tile + (row >> 3) * 16 + col) \& 0xff)/'
try pic-second-sprite-table-too-near ppu.c 's/((sel >> 3 & 3u) + 1) << 12/((sel >> 3 \& 3u)) << 12/'
try pic-tall-sprite-turned-as-one ppu.c 's/row ^= (unsigned)w - 1;/row ^= (unsigned)high[sel >> 5][more >> 1 \& 1] - 1;/'
try pic-first-sprite-is-always-0 ppu.c 's/sn.reg\[0x03\] & 0x80 ? /0 ? /'
try pic-size-6-is-square ppu.c 's/{ 32, 64 }, { 32, 32 } };/{ 16, 32 }, { 32, 32 } };/'
try pic-small-sprites-same-rows ppu.c 's/row = row \* 2 + sn.field;/row = row * 2;/'
try pic-window-without-its-last-dot ppu.c 's/x <= sn.reg\[0x27\]/x < sn.reg[0x27]/'
try pic-window-2-without-its-last-dot ppu.c 's/x <= sn.reg\[0x29\]/x < sn.reg[0x29]/'
try pic-windows-xnor-is-xor ppu.c 's/default: return !(one ^ two)/default: return (one ^ two)/'
try pic-one-window-uses-the-logic ppu.c 's/return select & 2 ? one : 0;/return select \& 2 ? one ^ (logic == 3) : 0;/'
try pic-window-of-the-main-screen-for-both ppu.c 's/sn.reg\[which ? 0x2e : 0x2f\]/sn.reg[0x2e]/'
try pic-cut-before-it-is-halved ppu.c 's/^\t\tif (half)$/\t\tif (p > 31) p = 31;\n\t\tif (half)/'
try pic-fixed-colour-halved ppu.c 's/ \&\& !(w & 2 \&\& !s.front);/;/'
try pic-black-is-halved ppu.c 's/halved = add & 0x40 \&\& !black/halved = add \& 0x40/'
try pic-all-sprites-take-part ppu.c 's/ \&\& !(layer == OBJ \&\& !m.math)//'
try pic-inside-and-outside-changed ppu.c 's/(v == 1 \&\& !inside) || (v == 2 \&\& inside)/(v == 1 \&\& inside) || (v == 2 \&\& !inside)/'
try pic-math-inside-and-outside-changed ppu.c 's/== 1 \&\& inside)/== 1 \&\& !inside)/; s/== 2 \&\& !inside)/== 2 \&\& inside)/'
try pic-fixed-colour-in-fine-pictures ppu.c 's/s.colour = hires ? palette(0) : sn.fixed;/s.colour = sn.fixed;/'
try pic-second-screen-plain-in-fine-pictures ppu.c 's/to\[x \* 2\] = did ? math(c, fixed ? sn.fixed : before, halved) : c;/to[x * 2] = c;/'
try pic-dark-lines-keep-the-brightness ppu.c 's/sn.reg\[0x00\] & 0x80 ? 0 : sn.reg\[0x00\] & 15;/sn.reg[0x00] \& 15;/; s/if (sn.reg\[0x00\] & 0x80)/if (0)/'
wait
if [ -e "$T/bad" ]; then echo "mutants: not all of $all were found"; exit 1; fi
echo "mutants: all $all found"

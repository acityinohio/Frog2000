#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutants.sh [WORD [GAME...]]: small mistakes in a copy of the source; test/machine.c must find each of them,
# test/sound.c those in the sound side, test/picture.c those in the picture and test/interface.c those named lr-...
# WORD: only mistakes with this in their name.  With some games (twoship, SNES_13 and hilda are enough: they show
# sprites and play music in the first two seconds) test/gate.sh has to find those
# named gate-..., too; "" as WORD means all.  test/cpu_mips.sh must find those in the 65816 in assembly, named asm-...,
# test/painter.sh those in the fast painter, named pnt-..., test/both.sh those in the fast sound, named snd-..., and
# test/programs.sh those in the shortcuts past loops that wait and the like, named prg-... (200 programs).
# test/chips.c must find those in the connection of a special chip, named chip-..., and test/programs.sh with a chip those
# in the fast processor beside a chip, named chp-..., and test/sa1.sh those beside the SA-1, which runs ahead, named
# sa1-... (60 programs).  Those in the DSP-1, named dsp1-..., stand in test/dsp1.sh.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=${CC:-gcc}; ONLY=${1:-}; P=$(nproc); n=0; all=0
[ $# = 0 ] || shift
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
one() {		# NAME FILE SED-COMMAND
	d=$T/$1; mkdir -p "$d/test"
	cp "$HERE"/*.c "$HERE"/*.h "$d"; cp "$HERE"/test/*.c "$d/test"
	cp "$HERE"/*.py "$HERE"/*.S "$d"
	sed -i "$3" "$d/$2"
	if cmp -s "$d/$2" "$HERE/$2"; then echo "$1: the mistake was not made"; return 1; fi
	case $1 in asm-*)
		if NEWCORE=$d OUT=$d JOBS=1 timeout 300 sh "$HERE/test/cpu_mips.sh" 60000 > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
		if ! grep -q "WRONG\|Segmentation" "$d/log"; then echo "$1: does not run"; return 1; fi
		echo "$1: found ($(grep -m 1 "WRONG\|Segmentation" "$d/log" | cut -c1-80))"
		return 0 ;;
	esac
	case $1 in pnt-*)
		case $1 in pnt-asm-*) part=mips many=100 ;; *) part=host many=100 ;; esac
		if NEWCORE=$d OUT=$d JOBS=1 PART=$part WERROR= timeout 300 sh "$HERE/test/painter.sh" $many > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
		if ! grep -q "WRONG\|Segmentation" "$d/log"; then echo "$1: does not run"; return 1; fi
		echo "$1: found ($(grep -m 1 "WRONG\|Segmentation" "$d/log" | cut -c1-80))"
		return 0 ;;
	esac
	case $1 in snd-*)
		if NEWCORE=$d OUT=$d JOBS=1 PART=host WERROR= timeout 250 sh "$HERE/test/both.sh" 8000 > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
		if ! grep -q "WRONG\|Segmentation" "$d/log"; then grep -q "error:" "$d/log" && { echo "$1: does not build"; return 1; }; fi
		why=$(grep -m 1 "WRONG\|Segmentation" "$d/log" | cut -c1-80) || true; echo "$1: found (${why:-it does not end})"
		return 0 ;;
	esac
	case $1 in prg-*|chp-*)
		case $1 in chp-*) c=1 s=$T/simple-chip ;; *) c="" s=$T/simple ;; esac
		case $1 in *-ends-the-picture) from=5001 ;; *-4212) from=7001 ;; *) from=1 ;; esac
		if CHIP=$c NEWCORE=$d OUT=$d JOBS=1 FIRST=1 SIMPLE=$s timeout 600 sh "$HERE/test/programs.sh" 200 $from > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
		if ! grep -q "WRONG" "$d/log"; then echo "$1: does not run"; return 1; fi
		echo "$1: found ($(grep -m 1 "WRONG" "$d/log" | cut -c1-80))"
		return 0 ;;
	esac
	case $1 in sa1-*)
		cp -r "$HERE/chips" "$d"
		if NEWCORE=$d OUT=$d JOBS=1 FIRST=1 PART=programs timeout 400 sh "$HERE/test/sa1.sh" 60 > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
		if ! grep -q "WRONG" "$d/log"; then echo "$1: does not run"; return 1; fi
		echo "$1: found ($(grep -m 1 "WRONG" "$d/log" | cut -c1-80))"
		return 0 ;;
	esac
	case $1 in chip-*)
		$CC -O1 -w -DNAMES -o "$d/names" "$d/test/chips.c" "$d/cart.c" &&
			$CC -O1 -w -DCHIP_TEST -I"$LRINC" -o "$d/t" "$d/test/chips.c" "$d/test/chip.c" "$d/cart.c" "$d/ppu_ports.c" "$d/ppu.c" "$d/apu.c" "$d/dsp.c" -lm ||
			{ echo "$1: does not build"; return 1; }
		if { timeout 60 "$d/names" && timeout 60 "$d/t"; } > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
		echo "$1: found ($(grep -c WRONG "$d/log" || true))"
		return 0 ;;
	esac
	rest="$d/cart.c $d/ppu_ports.c $d/ppu.c $d/apu.c $d/dsp.c"
	case $1,$2 in lr-*) src="-I$LRINC $d/test/interface.c $d/machine.c $rest" ;; *,apu.c|*,dsp.c) src="$d/test/sound.c" ;; *,ppu.c) src="$d/test/picture.c $rest" ;; *) src="$d/test/machine.c $rest" ;; esac
	$CC -O1 -w -o "$d/t" $src -lm || { echo "$1: does not build"; return 1; }
	if timeout 60 "$d/t" > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
	echo "$1: found ($(grep -c WRONG "$d/log" || true))"
}
try() {		# the same; as many at a time as there are processors
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
try none-of-the-lines-is-short machine.c 's/sn.length = 1;/sn.length = 0;/'
try controllers-count-from-the-end-of-a-step machine.c 's/ = 4224 - behind;/ = 4224;/'
try a-third-controller machine.c 's/^\tv = (uint8_t)(\*s >> 15);/\tv = 2 | (uint8_t)(*s >> 15);/'
try small-battery-memory-does-not-repeat machine.c 's/page_mask\[i\] = (uint16_t)(cart.sram_size - 1);/;/'
try small-battery-memory-only-for-the-processor machine.c 's/^\t\t\tp\[a \& page_mask\[a >> 13\]\] = v;/\t\t\tp[a \& 0x1fff] = v;/'
try irq-one-dot-late machine.c 's/14 + 4 \* sn.htime/18 + 4 * sn.htime/'
try nmi-flag-stays machine.c 's/^\t\tsn.nmi_flag = 0;$/\t\t;/'
try nmi-not-again machine.c '/case 0x4200:/,/break/s/nmi_line(was);/;/'
try dma-at-once machine.c 's/sn.dma_wait = v ? 2 : 0/sn.dma_wait = 0/'
try dma-without-lining-up machine.c 's/8 - (sn.clock & 7)/8 \& (sn.clock \& 7)/'
try hdma-repeats-always machine.c 's/d->transfer = d->lines >> 7/d->transfer = 1/'
try hdma-reads-one-byte-more machine.c 's/if (!d->lines \&\& last)/if (0 \&\& last)/'
try hdma-also-in-line-225 machine.c 's/t == H_HDMA \&\& !sn.vblank/t == H_HDMA/; s/^\tif (!sn.vblank) {$/\t{/'
try dma-waits-for-no-hdma machine.c 's/^\tif (!(sn.hdma_init_due ? sn.hdmaen : hdma_active()))/\tif (!sn.dma_on \&\& !(sn.hdma_init_due ? sn.hdmaen : hdma_active()))/'
try lines-below-the-picture machine.c 's/ \&\& sn.v < 240 / /'
try division-one-step-short machine.c 's/sn.math_left = 16/sn.math_left = 15/'
try fast-in-the-lower-banks machine.c 's/i >= 1024 \&\& i \& 0x204/i \& 0x204/'
try vram-always-open ppu_ports.c 's/return sn.vblank || sn.reg\[0x00\] \& 0x80/return 1/'
try vram-reads-ahead ppu_ports.c 's/vram_fetch();\t\t.*/vram_step(); vram_fetch(); sn.vram_addr--;/'
try sprites-byte-by-byte ppu_ports.c 's/sn.oam\[a - 1\] = sn.oam_low;/;/'
try exhirom-battery-as-hirom cart.c 's/cart.map == HIROM ? 0x20 : 0x80/0x20/'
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
try pic-interlace-writes-both-rows ppu.c 's/if (!laced || snes_alone || i == sn.field) {/if (1) {/'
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
if [ -f "$LRINC/libretro.h" ]; then
try half-a-sample-of-the-picture-before dsp.c 's/^		snes_sound\[snes_sounds\]\[0\] = sn.dsp.half_out;/		;/'
try chip-another-name cart.c 's/case 0x3: return named("sa1");/case 0x3: return named("sdd1");/'
try chip-the-second-name cart.c 's/h\[-1\] == 0x10 ? named/h[-1] ? named/'
try chip-only-with-a-large-digit cart.c 's/ || h\[0x16\] >> 4)/)/'
try chip-cannot-run-and-runs cart.c 's/if (chip \&\& !chip->begin())/if (chip \&\& !chip->begin() \&\& 0)/'
try chip-gives-no-place cart.c 's/if (p != AS_USUAL)/if (p \&\& p != AS_USUAL)/'
try chip-program-does-not-repeat cart.c 's/{ return cart.rom + mirror(offset, cart.size); }/{ return cart.rom + offset; }/'
try chip-map-one-page-short machine.c 's/map_pages(first >> 13, last >> 13);/map_pages(first >> 13, (last >> 13) - 1);/'
try chip-map-stays-ready machine.c '/^void snes_map_part/,/^}/s/^	memset.*//'
try chip-map-is-never-ready machine.c '/^void snes_map_view/,/^}/s/^	if (!view_made.*/	if (0) {/'
try chip-moment-is-forgotten machine.c '/^static void plan/,/^}/s/if (sn.chip_waits) {/if (0) {/'
try chip-moment-without-what-is-behind machine.c 's/ - sn.clock) + behind;/ - sn.clock);/; s/(sn.clock - (uint32_t)behind - sn.chip_at)/(sn.clock - sn.chip_at)/'
try chip-moment-not-at-the-end-of-a-line machine.c 's/^		chip_happens();$/		if (sn.h) chip_happens();/'
try chip-moment-comes-again machine.c 's/^		sn.chip_waits = 0;$/		;/'
try chip-never-means-later machine.c '/^void snes_chip_never/,/^}/s/sn.chip_waits = 0;/;/'
try chip-is-behind-at-the-end-of-a-picture machine.c 's/^		chip->run(sn.clock);/		;/'
try chip-reset-is-power-on machine.c 's/^void snes_reset(void) { start(1); }/void snes_reset(void) { start(0); }/'
try chip-has-no-vector machine.c 's/return other < 0 ? v : /return 1 ? v : /'
try chip-has-no-interrupt machine.c 's/return sn.irq_flag | sn.chip_irq;/return sn.irq_flag;/'
try chip-interrupt-of-the-timer machine.c 's/sn.irq_flag = 0;/sn.irq_flag = sn.chip_irq = 0;/'
try chip-nobody-answers-with-0 machine.c 's/^	if ((other = chip_read(a)) >= 0)$/	if ((other = chip_read(a)) >= -1)/'
try chip-gives-dma-nothing machine.c 's/(other = chip->dma((unsigned)(d - sn.dma), a, n)) != NULL/0/'
try chip-gives-dma-the-wrong-way machine.c 's/^		by = 1;/		;/'
try chip-gives-hdma-nothing machine.c 's/(other = chip->dma(i, at\[i\], (unsigned)n)) != NULL/0/'
try chip-is-not-read-by-dma machine.c 's/v = (other = chip_read(a)) < 0 ? sn.mdr : (uint8_t)other;/v = sn.mdr;/'
try chip-is-not-written-by-dma machine.c '/^static void copy_byte/,/^}/s/chip_write(a, v);/;/'
try chip-has-no-table-for-hdma machine.c 's/!cpu_register(a) \&\& (other = chip_read(a)) >= 0)/0)/'
try chip-is-not-written cart.c 's/chip->place(a, write)/chip->place(a, 0)/'
try chip-not-in-the-state libretro.c 's/^	memcpy((uint8_t \*)to + h.size - chip_size(), sn.chip, chip_size());/	memset((uint8_t *)to + h.size - chip_size(), 0, chip_size());/'
try chip-not-out-of-the-state libretro.c 's/^	memcpy(sn.chip, .*/	;/'
try chip-hears-nothing-of-a-state libretro.c 's/^		chip->loaded();/		;/'
try chip-takes-every-state machine.c 's/ \&\& !(chip \&\& chip->fits \&\& !chip->fits(chip_state))//'
try chip-clock-that-is-not-there libretro.c 's/chip \&\& !cart.no_clock ?/chip ?/'
try chip-hdma-looks-like-dma machine.c '/^static void hdma_line/,/^}/{s/^	sn.dma_on \&= (uint8_t)~on;.*/	;/;s/^		pass(8);$/&\n	sn.dma_on \&= (uint8_t)~on;/}'
try chip-clock-at-the-beginning libretro.c 's/sn.chip + chip->clock_at/sn.chip/'
try lr-no-copy-of-the-file libretro.c 's/^\tmemcpy(rom, g->data, g->size);/\trom = (uint8_t *)g->data;/; s/^\tfree(rom);/\t;/'
try lr-starts-with-any-chip libretro.c 's/(cart.chip \&\& !chip \&\& cart.chip != 5 + 1)/0/'
try lr-refuses-the-clock libretro.c 's/ \&\& cart.chip != 5 + 1)/)/'
try lr-buttons-the-other-way-round libretro.c 's/m |= 0x8000u >> id/m |= 0x10u << id/'
try lr-second-controller-as-the-first libretro.c 's/pressed(port,/pressed(0,/'
try lr-red-and-blue-changed libretro.c 's/\[\*from \& 31\]/[*from >> 1 >> 9 \& 31]/; s/\[\*from >> 10 \& 31\]/[*from \& 31]/'
try lr-brightness-n-of-16 libretro.c 's/(b + 1) \/ 16/b \/ 16/'
try lr-always-224-lines libretro.c 's/ \& 4 ? 239 : 224/ \& 0 ? 239 : 224/'
try lr-half-of-the-rows libretro.c 's/laced ? lines \* 2 : lines/lines/'
try lr-half-of-the-dots libretro.c 's/snes_wide ? 512 : 256/256/'
try lr-half-of-the-picture-before libretro.c 's/snes_newest\[y\]/y * 2/'
try lr-lines-after-the-picture-are-not-drawn ppu.c 's/snes_blind \&\& !sn.frame_done/snes_blind/'
try lr-shows-what-nobody-wants libretro.c 's/^\tif (!snes_blind)$/\tif (1)/'
try lr-a-skipped-picture-changes-flags ppu.c 's/^\t\tobj_line();\t\t\t.*/\t\t;/'
try lr-a-skipped-picture-is-drawn-half ppu.c 's/^\t\tsnes_wide |=/\t\tsn.reg[0x33] |= 0; snes_wide =/; s/^\tif (blind)$/\tif ((sn.wram[0x1ffff] += blind), blind)/'
try lr-asks-for-the-buttons-only-with-a-picture libretro.c 's/^\tpoll();/\tif (seen \& 1) poll();/'
try lr-sound-once libretro.c 's/^\t\tat += (unsigned)n;/\t\tbreak;/'
try lr-saves-less-than-all libretro.c 's/memcpy((uint8_t \*)to + sizeof(h), \&sn, h.size - chip_size() - sizeof(h));/memcpy((uint8_t *)to + sizeof(h), \&sn, h.size - sizeof(h) - cart.sram_size);/'
try lr-loads-less-than-all libretro.c 's/memcpy(\&sn, (const uint8_t \*)from + sizeof(h), h.size - chip_size() - sizeof(h));/memcpy(\&sn, (const uint8_t *)from + sizeof(h), h.size - sizeof(h) - cart.sram_size);/'
try lr-forgets-the-map libretro.c 's/^\tsnes_map();/\t;/'
try lr-any-game libretro.c 's/h.game != game || //'
try lr-any-version libretro.c 's/h.version != STATE_VERSION || //'
try lr-any-magic libretro.c 's/h.magic != STATE_MAGIC || //'
try lr-any-size libretro.c 's/h.size != retro_serialize_size() ||/0 ||/'
try lr-short-states libretro.c 's/n < h.size || !snes_fits/!snes_fits/'
try lr-writes-over-the-end libretro.c 's/if (!rom || n < h.size)/if (!rom)/'
try lr-takes-every-state machine.c 's/^\treturn !bad \&\& /\treturn /'
try lr-sound-side-may-be-anywhere machine.c 's/if (clock - seen > 100000)/if (0)/'
try lr-reset-empties-the-battery machine.c 's/^void snes_reset(void) { start(1); }/void snes_reset(void) { snes_power(); }/'
try lr-battery-by-the-kind-of-cartridge cart.c 's/^\tif (h\[0x18\])/\tif (h[0x18] \&\& (h[0x16] \& 15))/'
try lr-battery-without-an-upper-end cart.c 's/h\[0x18\] < 7 ? 1024u << h\[0x18\] : SRAM_MOST/1024u << (h[0x18] \& 7)/'
try lr-battery-begins-full machine.c 's/^\tstart(0);$/\tmemset(sn.sram, 0xff, sizeof(sn.sram)); start(0);/'
try lr-pal-as-ntsc libretro.c 's/cart.pal ? 21281370.0 \/ (312 \* 1364) : //'
for f in 's/IN(v, 0, 312);//' 's/IN(h, 0, 1368);//' 's/IN(irq_h, .*//' 's/IN(wmadd, .*//' 's/IN(cg_addr, .*//' 's/IN(oam_addr, .*//' \
	's/IN(mosaic_size, .*//' 's/IN(apu.cycle, .*//' 's/IN(dsp.fir_at, .*//' 's/IN(dsp.echo_at, .*//' 's/IN(dsp.v\[i\].at, .*//' 's/IN(dsp.v\[i\].part, .*//'; do
	try "lr-not-looked-at-$(echo "$f" | tr -dc 'a-z_0-9.' | cut -c1-14)" machine.c "$f"
done
else echo "mistakes in the interface: skipped, no libretro.h in $LRINC"; fi
Q=painter.c M=painter_mips.S
try pnt-registers-only-once-in-a-picture $Q 's/^	if (v != now\[r\])$/	if (0)/'
try pnt-colours-only-once-in-a-picture $Q 's/^	if (painter_waits)$/	if (0)/'
try pnt-memory-changes-under-lines-that-wait $Q '/^void painter_vram/,/^}/s/ppu_finish();/;/'
try pnt-sprites-change-under-lines-that-wait $Q '/^void painter_oam/,/^}/s/ppu_finish();/;/'
try pnt-a-tile-stays-as-it-was $Q 's/W.s4\[c \* 2\] = W.s4\[c \* 2 + 1\] = 0;/W.s4[c * 2] = 0;/'
try pnt-mode-7-memory-stays-as-it-was $Q 's/W.m7old\[c\] = 1;/;/'
try pnt-map-stays-as-it-was $Q 's/^		layer_gen = ++gen;$/		;/'
try pnt-pairs-stay-as-they-were $Q 's/^		pair_ok\[k\] = 0;$/		;/'
try pnt-list-too-short $Q 's/^	if (logged > done)$/	if (0)/'
try pnt-old-brightness $Q 's/key = k == PLAIN ? R\[0\] \& 15 :/key = k == PLAIN ? 0 :/'
try pnt-old-fixed-colour $Q 's/(R\[0\] \& 15) << 17 | math_key;/(R[0] \& 15) << 17;/'
try pnt-direct-colours-stay $Q 's/^	direct_ok \&= .*/	;/'
try pnt-edge-of-the-screen $Q 's/: ~0u << 4 \* fine;/: ~0u;/'
try pnt-mask-of-a-turned-tile $Q 's/i->mask = e \& 0x4000 ? turned(m) : m;/i->mask = m;/'
try pnt-items-stay-when-the-window-moves $Q 's/ || li->vis_gen != win_gen ||$/ ||/'
try pnt-items-stay-in-a-window $Q 's/ || (li->fine != (hofs \& 7) \&\& !v->all)) {/) {/'
try pnt-map-has-no-second-half $Q 's/mc \& 32 ? other \* 2 : 0/0/'
try pnt-tile-number-too-large $Q 's/^			t \&= 1023;$/			;/'
try pnt-windows-without-the-last-dot $Q 's/^		if (x + 7 > r)$/		if (x + 7 >= r)/; s/~0u >> 4 \* (x + 7 - r)/~0u >> 4 * (x + 7 - r) >> 4/'
try pnt-sprite-over-the-lower-edge $Q 's/for (; y > -h; y -= 256) {/for (int once = 1; once--; ) {/'
try pnt-sprites-hide-by-priority $Q 's/^			if (s->pri > least)$/			if (0)/'
try pnt-33-sprites $Q 's/if (sum <= 32 \&\& all <= 34)/if (sum <= 33 \&\& all <= 34)/'
try pnt-35-tiles $Q 's/if (sum <= 32 \&\& all <= 34)/if (sum <= 32 \&\& all <= 35)/'
try pnt-tiles-of-all-sprites-count $Q 's/n = 0;$/n = -96;/; s/j++) {	\/\* only the tiles.*/j++) { if (j >= nzone[l >> 3]) break;/'
try pnt-flags-of-lines-that-nobody-sees $Q 's/^			sn.obj_over |= over/			if (!blind) sn.obj_over |= over/'
try pnt-flags-in-the-dark $Q 's/^			if (!blind)$/			sn.obj_over |= over[l - 1]; if (!blind)/'
try pnt-half-of-a-tall-sprite $Q 's/^				in ^= s->w - 1u;/				in ^= s->h - 1u;/'
try pnt-block-over-a-zone $Q 's/n > 8 - (y \& 7))$/n > 8)/'
try pnt-mosaic-stays-the-same $Q 's/same\[layer\].y == y \&\& //'
try pnt-mosaic-does-not-scroll $Q 's/same\[layer\].vofs == vofs \&\& //'
try pnt-offsets-stay-the-same $Q 's/same\[layer\].bg3x == R\[SCROLL + 4\]/1/'
try pnt-mosaic-of-one-line-too-late $Q 's/ \&\& mosaic_line\[line\] == line \&\& mode/ \&\& mode/'
try pnt-no-mosaic-of-one-dot $Q 's/ == line \&\& mode != 5)/ == line)/'
try pnt-mode-7-over-sprites $Q 's/whole7 = spr\[zone\[z\]\[i\]\].pri != 0;/;/'
try pnt-mode-7-has-no-end $Q 's/^	if (R\[0x1a\] \& 0x80 \&\& !mode7_inside(t)) {/	if (0) {/'
try pnt-mode-7-begins-one-dot-late $Q 's/first = (step - 1 - at) \/ step;/first = (step - at) \/ step;/'
try pnt-mode-7-ends-one-dot-early $Q 's/(0x40000 - at + step - 1) \/ step/(0x40000 - at) \/ step/'
try pnt-mode-7-dots-of-other-words $Q 's/(b \& 0xff) << 16/(b \& 0xff00) << 8/'
try pnt-mode-7-is-never-over-something $Q 's/^		if (c || !over)$/		if (1)/'
try pnt-mode-7-window $Q 's/m = ~vis\[sub\]\[0\].w\[i\]; m;/m = 0; m;/'
try pnt-math-with-nothing $Q 's/^	if (!two \&\& !fix \&\& !(op \& 0x40 \&\& !(cgw \& 2)))/	if (!two \&\& !fix)/'
try pnt-black-is-halved $Q 's/^					s\[r \* 128\] \&= ~h;.*/					;/'
try pnt-window-of-the-math-one-dot-off $Q 's/black >> 4 \& 1) \* 0xffdf0000/black >> 8 \& 1) * 0xffdf0000/'
try pnt-red-runs-into-green $Q 's/(x >> 1 \& BOTH(0x7bcfu))/(x >> 1 \& BOTH(0x7fffu))/'
try pnt-minus-is-plus $Q 's/minus = k->op >> 1, half/minus = 0, half/'
try pnt-green-without-its-sixth-bit $Q 's/ | (c >> 5 \& BOTH(0x20u))//'
try pnt-scrolling-of-a-line-is-forgotten $Q 's/^		w->scroll\[i - SCROLL\] = (uint16_t)v;/		;/'
try pnt-rotation-of-a-line-is-forgotten $Q 's/^		w->m7\[i - MATRIX\] = (uint16_t)v;/		;/'
try pnt-back-colour-of-a-line-is-forgotten $Q 's/^		w->back = (uint16_t)v;/		;/'
try pnt-own-values-one-line-late $Q 's/^		if (done != mark\[l + r\]) {/		if (r > 1 \&\& done != mark[l + r]) {/'
try pnt-only-one-touched-register $Q 's/painter_touched\[k\] = t \& (t - 1)/painter_touched[k] = 0/'
try pnt-same-lines-of-a-mosaic-with-sprites $Q 's/ || (sprites \&\& crowd\[line - 1\]))/)/; s/!(sprites \&\& crowd\[line - 1 + n\]) \&\& //'
try pnt-same-lines-of-a-mosaic-that-scrolls $Q 's/ \&\& own_of\[n\] == own_of\[0\] / /; s/while (n < most \&\& own_of\[n\] == own_of\[0\] \&\& /while (n < most \&\& /; s/ \&\& own_of\[n\] == own_of\[0\] \&\& / \&\& /'
try pnt-same-lines-of-the-next-mosaic $Q 's/ \&\& mosaic_line\[line + n\] == mosaic_line\[line\])/)/'
try pnt-interlace-over-the-older-half $Q 's/^		if (where\[row + !f\] == is) {/		if (0) {/'
try pnt-wide-lines-by-halves $Q 's/b = w \& 1 ? from\[x \* 2 + 1\] : a;/b = a;/'
try pnt-shows-without-looking $Q 's/^		if (y == rows)$/		if (y)/'
try pnt-first-sprite-stays $Q 's/^	if (sn.reg\[0x03\] \& 0x80 || now\[FIRST\])/	if (0)/'
try pnt-columns-for-the-other-layer painter.c '/^static void bent_items/,/^}/s/0x2000u << layer/0x2000u/'
try pnt-columns-keep-the-old-ones painter.c '/^static void columns_now/,/^}/s/w->gen == layer_gen \&\& w->bg3x/w->bg3x/'
try pnt-columns-of-mode-4-only-down painter.c '/^static void columns_now/,/^}/s/ey = ex \& 0x8000 ? ex : 0;/ey = ex;/'
try pnt-columns-of-mode-4-only-sideways painter.c '/^static void columns_now/,/^}/s/ex = ex \& 0x8000 ? 0 : ex;/;/'
try pnt-columns-of-mode-2-one-value painter.c '/^static void columns_now/,/^}/s/by + 8, small/by, small/'
try pnt-columns-with-8-dots-of-bg3 painter.c '/^static void columns_now/,/^}/s/R\[5\] \& 0x40 ? 16 : 8/8/'
try pnt-columns-beside-another-line painter.c '/^static void bent_items/,/^}/s/ - bgy) \& 1023)/ - bgy) \& 1016)/'
try pnt-columns-no-second-row-of-tiles painter.c '/^static void bent_items/,/^}/s/bgy = (bgy + n) \& 1023, p++/p++/'
try pnt-columns-window-only-at-the-edges painter.c '/^static void bent_items/,/^}/s/(!v->all || !(x \& 31))/(!(x \& 31))/'
try pnt-columns-stick-out-at-the-edges painter.c '/^static void bent_items/,/^}/s/(!v->all || !(x \& 31))/(!v->all)/'
try pnt-columns-lines-that-differ painter.c 's/while (same < n \&\& same < 8 \&\& own_of\[same\] == own_of\[0\])/while (same < n \&\& same < 8)/'
try pnt-columns-stay-for-another-block painter.c 's/^	blocks++;$/	blocks |= 1;/'
try pnt-half-the-screens-change-places painter.c '/^static void half_items/,/^}/s/ ^ !sub ? 4 : 0/ ^ sub ? 4 : 0/'
try pnt-half-turned-tile-the-same-dots painter.c '/^static void half_items/,/^}/s/odd = (e >> 14 \& 1) ^ !sub/odd = !sub/'
try pnt-half-only-one-tile painter.c '/^static void half_items/,/^}/s/((t + 1) \& 1023)/(t \& 1023)/'
try pnt-half-empty-if-the-first-is painter.c '/^static void half_items/,/^}/s/s == 3 \&\& s1 == 3/s == 3/'
try pnt-half-interlace-each-line painter.c '/^static void half_items/,/^}/s/z += step << laced/z += step/'
try pnt-half-interlace-the-other-half painter.c '/^static void draw_bent/,/^}/s/line \* 2 + field/line * 2/'
try pnt-half-upside-down painter.c '/^static void half_items/,/^}/s/step = ~0u;/;/'
try pnt-half-low-tiles painter.c '/^static void half_items/,/^}/s/R\[5\] >> (4 + layer) \& 1 ? 16 : 8, laced/8, laced/'
try pnt-half-math-is-left-out painter.c 's/if (with | dark)$/if (dark)/'
try pnt-half-dark-is-left-out painter.c 's/if (with | dark)$/if (with)/'
if [ -x "${QEMU:-$HERE/../../build/in/qemu-pr/inst/bin/qemu-mipsel}" ]; then
try pnt-asm-tile-with-holes-is-full $Q 's/state = !all ? 3 : hole ? 1 : 2;/state = !all ? 3 : 2;/'
try pnt-asm-one-colour-of-the-pairs $Q 's/^			o\[(i \& 15) \* 16 + j\] = .*/			;/'
try pnt-asm-pair-turned $M 's/turned	C0 12/turned	C0 8/'
try pnt-asm-odd-place $M 's/swl	C1, 7(DST)/swl	C1, 6(DST)/'
try pnt-asm-dot-in-a-hole $M '0,/beqz	T0, 1f/s//b	1f/'
try pnt-asm-mask-of-256-colours $M 's/^	and	T2, T2, C1$/	nop/'
try pnt-asm-upside-down $M 's/li	STEP, -8$/li	STEP, 8/'
try pnt-asm-mode-7-row $M 's/ins	$9, $3, 3, 3/ins	$9, $3, 3, 2/'
try pnt-asm-mode-7-holes $M 's/^	beqz	$9, 2f$/	b	3f\n3:/'
try pnt-asm-more-than-31 $M 's/^	or	U, U, Q$/	nop/'
try pnt-asm-half-of-only-one $M 's/^	subu	$18, $18, U		.*/	li	$18, -1/'
try pnt-asm-dim-second-dot $M 's/^	srl	U, M, 16$/	move	U, M/'
try pnt-asm-half-full-if-the-first-is painter.c '/^static void half_items/,/^}/s/s = s == 2 \&\& s1 == 2;/s = s == 2;/'
fi
# the fast sound
S=sound.c
try snd-old-byte-is-not-noted $S 's/^	notes\[noted\].was = sn.apu.ram\[a\];/	return;/'
try snd-note-one-cycle-off $S 's/(int32_t)(notes\[i\].cycle - now) >= 0/(int32_t)(notes[i].cycle - now) > 24/'
try snd-notes-without-an-end $S '/^static void note(/,/^}/s/dsp_to(cycle + 1);/;/'
try snd-chip-catches-up-one-cycle-short $S 's/^		dsp_port(end, (uint8_t)v);/		dsp_port(end - 1, (uint8_t)v);/'
try snd-echo-is-read-too-early $S 's/^	if (port >= 16) {$/	if (port >= 16) { return sn.apu.ram[a];/'
try snd-program-in-the-echo $S 's/size \* 4, ECHO | CODE)/size * 4, ECHO)/'
try snd-program-that-ends-in-the-echo $S 's/^		mark(esa \* 256 + 65520, 1, CODE);.*/		;/'
try snd-table-of-samples-changes $S 's/^	mark(entry, 4, TABLE);/	mark(entry, 4, 0);/'
try snd-echo-over-the-samples $S 's/dsp_block(careful ? 1 : many)/dsp_block(many)/'
try snd-echo-over-the-table $S 's/^	if (careful \& TABLE \&\& !everywhere) {.*/	if (0) {/'
try snd-voice-runs-out-of-its-marks $S 's/ > AHEAD - REACH) {/ > 65535) {/'
try snd-loop-of-a-sample-is-not-marked $S 's/^	mark(again, REACH, HEARD);/	;/'
try snd-old-marks-are-enough $S 's/seen\[n\].begins == begins \&\& //'
try snd-old-marks-after-a-new-start $S 's/^	memset(seen, 255, sizeof(seen));/	;/'
try snd-echo-moves $S 's/reg == ESA || reg == EDL/reg == EDL/'
try snd-echo-begins-to-write $S 's/ || (reg == FLG \&\& (was ^ v) \& 0x20)//'
try snd-loop-with-other-flags $S 's/ \&\& nz == loop\[2\])/)/'
try snd-loop-with-another-y $S 's/w = a | x << 8 | y << 16 | (p | c) << 24;/w = a | x << 8 | (p | c) << 24;/'
try snd-loop-that-writes $S 's/dirty |= ram\[a_\] ^ v_;/;/'
try snd-loop-past-a-timer $S 's/^	if ((int32_t)(counted - since) > 0)$/	if (0)/'
try snd-loop-past-the-next-timer $S 's/ \&\& quiet - at < much)/ \&\& 0)/'
try snd-loop-past-the-other-side $S 's/much = asked \&\& /much = 0 \&\& /'
try snd-loop-that-writes-over-the-echo $S 's/^		changed = 1;			\/\* also if it is.*/		;/'
try snd-loop-in-broken-rounds $S 's/^				much -= much % round;$/				;/'
try snd-loop-with-a-loop-in-it $S 's/ (++loop_tries < 8)/ (++loop_tries < 8 \&\& (loop_clock = at))/'
try snd-envelope-one-sample-late $S 's/(int)(every\[rate\] - tick) + 1 : 1/(int)(every[rate] - tick) + 1 : 2/'
try snd-release-goes-on-too-long $S 's/m = (level - 1) >> 3;/m = (level + 7) >> 3;/'
try snd-sample-ends-before-the-envelope $S 's/^		if (!less \&\& !(waits -= i - from))/		if (!less \&\& !(waits -= i - from) \&\& !ends)/'
try snd-end-of-a-sample-is-not-said $S '/^static int decode_fast/,/^}/s/^		sn.dsp.reg\[ENDX\] |= .*/		;/'
try snd-shift-13 $S 's/^		two = (two >> 3 \& 0x11110000) \* 15;/		;/'
try snd-shaken-by-silence $S 's/voice_block(n, many, sn.dsp.reg\[PMON\] \& 2 << n)/voice_block(n, many, 0)/'
try snd-shaken-too-far $S 's/^					if (go > 0x3fff)	.*/					if (0)/'
try snd-noise-one-sample-late $S 's/^			noises\[i\] = sn.dsp.noise;/			noises[i \& 63] = i ? noises[i - 1] : sn.dsp.noise;/'
try snd-keys-too-late $S 's/^		many = 2 - (sn.dsp.half ^ 1);/		many = many > 4 ? 4 : many;/'
try snd-koff-is-forgotten $S 's/^		soon |= sn.dsp.reg\[KOFF\].*/		;/'
try snd-filter-only-at-the-end $S 's/all = wet_left || wet_right || (writes \&\& back);/all = wet_left || wet_right;/'
try snd-one-sum-for-the-echo $S 's/^		echo_in = 2;.*/		;/'
try snd-two-sums-too-late $S 's/ \&\& (v->level || v->phase != RELEASE)) {/ \&\& v->level) {/'
try snd-filter-of-two-is-one $S 's/if (taps < 2) {/if (taps < 3) {/'
try snd-loud-when-it-is-mute $S 's/^	if (sn.dsp.reg\[FLG\] \& 0x40)$/	if (0)/'
try snd-echo-moves-too-late $S 's/^		ring = sn.dsp.reg\[ESA\] \* 256u;/		;/'
try snd-echo-keeps-its-length $S 's/^			size = (sn.dsp.reg\[EDL\] \& 15u) << 9;/			;/'
try snd-filter-forgets $S 's/^		first = many - 8;/		first = many - 7;/'
try snd-voices-turn-over $S 's/^				sum\[1\] = (int16_t)clamp16(sum\[1\] + t);/				sum[1] = (int16_t)(sum[1] + t);/'
try snd-time-stands-still $S 's/(sn.dsp.tick + (unsigned)many) % 30720/(sn.dsp.tick + (unsigned)many - (many > 63)) % 30720/'
try snd-timer-one-cycle-early $S 's/uint32_t round = (1u << bits) - 2;/uint32_t round = (1u << bits) - 1;/'
try snd-timer-of-256 $S 's/sn.apu.div\[i\] ? sn.apu.div\[i\] : 256/sn.apu.div[i] ? sn.apu.div[i] : 255/'
try snd-timer-keeps-its-number $S 's/^			if (port >= 13) {$/			if (0) {/; s/^	if (port >= 13) {$/	if (0) {/'
try snd-store-does-not-read-the-timer $S 's/port < 2 || port - 13 < 3 ||/port < 2 ||/'
try snd-heard-before-it-is-said $S 's/\.cycle - target) < 0) {/.cycle - target) <= 0) {/'
try snd-more-than-there-is-room-for $S '/^static int say(/,/^}/s/^		return 0;/		said_first++;/'
try snd-asks-before-it-is-written $S 's/^		if ((int32_t)(end - target) > 0)$/		if ((int32_t)(end - target) > 1)/'
try snd-does-not-fit-but-writes $S '/^static void run(/,/^}/s/^				why = NEXT_IS_RARE;/				return;/'
try snd-two-ports-at-different-times $S 's/if (!page \&\& o_ >= 0xef \&\& /if (0 \&\& /'
try snd-written-under-its-hands $S '/^void apu_write(/,/^}/s/^		run_ahead();/		;/'
try snd-does-not-notice-a-write $S '/^void apu_write(/,/^}/s/^	quiet = target;/	;/'
try snd-loop-does-not-notice-a-write $S '/^void apu_write(/,/^}/s/^	changed = 1;/	;/'
try snd-kon-twice-is-once $S 's/ \&\& reg != KON \&\& !own(reg)/ \&\& !own(reg)/'
try snd-endx-is-not-its-own $S 's/ || reg == ENDX; }/; }/'
try snd-instruction-is-cut-off $S 's/^	if (target - sn.apu.clock < 12 \&\& /	if (target - sn.apu.clock < 4 \&\& /'
try snd-one-instruction-too-short $S 's/^	 2,  8,  4,  7,  3,  4,  3,  6,  2,  4,/	 2,  8,  4,  7,  4,  4,  3,  6,  2,  4,/'
try snd-half-carry $S 's/^	p = (p \& ~(uint32_t)(SH | SV)) | (((A) ^ b_ ^ r) \& 0x10) >> 1/	p = (p \& ~(uint32_t)(SH | SV)) | (((A) ^ r) \& 0x10) >> 1/'
try snd-later-all-at-the-begin $S '/^static int later_fits/,/^}/s/if (later\[i\].cycle - heard <= looks(later\[i\].reg, 0))/if (1)/'
try snd-later-all-at-the-end $S '/^static int later_fits/,/^}/s/if (later\[i\].cycle - heard <= looks(later\[i\].reg, 0))/if (0)/'
try snd-later-in-the-middle $S '/^static int later_fits/,/^}/s/^			return 0;/			;/'
try snd-later-one-cycle-off $S 's/{ 28, 29, 28, 29, 31, 31, AT_ONCE/{ 29, 30, 29, 29, 31, 31, AT_ONCE/'
try snd-later-the-same-is-nothing $S 's/(later_first == later_end \&\& sn.dsp.reg\[reg\] == v/(sn.dsp.reg[reg] == v/'
try snd-later-reads-the-old-one $S 's/^	} else if (port == 3 \&\& (own(sn.apu.dsp_at \& 0x7f) || later_first != later_end)) {/	} else if (port == 3 \&\& own(sn.apu.dsp_at \& 0x7f)) {/'
try snd-later-more-than-there-is-room-for $S '/^static void dsp_port/,/^}/s/^			dsp_to(clock);/			later_first = later_end = 0;/'
try snd-later-sample-is-not-marked $S '/^static void dsp_port/,/^}/s/if ((reg \& 15) == SRCN)/if (0)/'
try snd-new-table-is-not-marked $S 's/^			mark_table();/			;/'
try snd-new-table-is-not-for-who-waits $S 's/if ((later\[i\].reg \& 15) == SRCN)/if (0)/'
try snd-new-table-counts-too-early $S 's/what \& (HEARD | TABLE) \&\&/what \& HEARD \&\&/'
try snd-byte-in-the-echo-counts-too-early $S 's/what \& ECHO || (what \& RING \&\& sn.apu.ram\[a\] != v)/what \& ECHO/'
try snd-carry-of-not-the-bit $S 's/CARRY(0x2a, 1, c |= v ^ 1)/CARRY(0x2a, 1, c |= v)/'
try snd-carry-one-cycle-off $S 's/GET(v, at, AFTER)/GET(v, at, 1 - AFTER)/'
try snd-division-of-eight-bits $S '/^		case 0x9e:/,/NEXT/s/i < 9/i < 8/'
try snd-pointer-of-a-store-too-early $S 's/op == 0xc7 ? 3 : 2/2/'
try snd-pointer-of-the-other-store-too-early $S 's/op == 0xd7 ? 4 : 2/2/'
try snd-pointer-asks-a-port-twice $S 's/if (o_ != 0xf8 \&\& (int32_t)(NOW - target) > 0)/if (0)/'
try snd-pointer-in-the-echo $S 's/^	PLACE(page | .*, ECHO);/	;/'
try snd-memory-cells-are-below-them $S 's/return sn.apu.aux\[port - 8\];/return sn.apu.ram[a];/'
try snd-counts-at-a-port-too-early $S 's/GET(v, at, 4);/GET(v, at, 5);/'
try snd-long-time-without-a-look apu.c 's/if (d < 41000) {/if (d < 82000) {/'
if [ -x "${QEMU:-$HERE/../../build/in/qemu-pr/inst/bin/qemu-mipsel}" ]; then
G=cpu_mips.py H=cpu_mips.h R=cpu_raw.h
try asm-carry-from-the-wrong-bit $G "s/'srl CF,v0,%d' % (8 if b else 16)/'srl CF,v0,%d' % (7 if b else 16)/"
try asm-overflow-of-the-sum-only $G "s/, 'and VF,VF,at'//"
try asm-no-cycle-for-another-page $G "s/^    return \['andi at,%s,255' % base, .*/    return []/"
try asm-16-bits-never-in-two-pages $G "s/^SPLIT = .*/SPLIT = []/"
try asm-stack-below-0 $G "s/^    return \['andi at,SP,0x1fe0', rare(m, 'beqz at', slot)\]/    return []/"
try asm-stack-above-1fff $G "s/^    return \['addiu at,SP,%d' % n, .*/    return []/"
try asm-pointer-at-the-end-of-wram $G 's/^SLOW_D = 0x1eff/SLOW_D = 0x1fff/'
try asm-low-byte-first-after-a-change $G "s/'wd16' if down else //"
try asm-interrupts-allowed-and-nobody-looks $G "s/^    L('ori v0,v0,8')/    L('li v0,8')/"
try asm-decimal-mode-goes-on $G "s/^    L('ori v0,v0,8')/    L('andi v0,v0,4')/"
try asm-long-branch-stays-in-its-half $G "s/'subu CY,CY,C3', 'addiu CY,CY,-6'\] + JF, 0/'addu PC,a1,a0', 'subu CY,CY,C3', 'addiu CY,CY,-6'], 0/"
try asm-jump-out-of-a-half $G "s/('bgez v0,far_%d' % m.g, /('beq zero,ST,far_%d' % m.g, /"
try asm-direct-page-costs-nothing-more $G "s/^    L('sw at,@PEN(ST)')/    L('sw zero,@PEN(ST)')/"
try asm-speed-stays-after-a-jump $G "s/^    L('beq at,a2,1f')/    L('beq at,at,1f')/"
try asm-speed-stays-after-420d $H 's/touches(a \& 0xffff, n, 0x420d, 0x420d)/0/'
try asm-last-byte-of-the-pointer $H 's/case 0x17: return (uint8_t)((a - st.y) >> 16);/case 0x17: return (uint8_t)(a >> 16);/'
try asm-last-byte-is-the-first $H 's/return pc\[2\];/return pc[1];/'
try asm-battery-does-not-repeat $H 's/page_mask\[i\] == 0x1fff \&\& //'
try asm-stops-too-late $H 's/^#define LONGEST 85/#define LONGEST 30/; s/quiet(\(.*\)) - LONGEST/quiet(\1) - 30/'
try asm-does-not-see-hdma $H 's/if (sn.hdmaen \&\& hdma_active())$/if (0)/'
try asm-does-not-see-irq $H 's/if (irq \&\& sn.irq_h >= 0/if (irq \&\& sn.irq_h >= 3000/'
try asm-irq-one-line-late $H 's/ ? 0 : sn.vtime + late;/ ? 0 : sn.vtime + 1;/'
try asm-forgets-the-refresh $H 's/ - 40 \* (lines + (h >= 532) - (sn.h >= sn.refresh))//'
try asm-multiplies-later $H 's/return !sn.math_left \&\& nothing_waits_but_math();/return nothing_waits_but_math();/'
try asm-ports-take-no-time $H 's/^			left -= (int32_t)(rd_page/			left -= 0 * (int32_t)(rd_page/'
try asm-block-one-byte-short $H 's/least(c->a + 1, left/least(c->a, left/; s/if (c->a == 0xffff)/if (!c->a)/'
try asm-block-over-the-end-of-a-page $H 's/up ? 8192 - (c->x \& 8191) : (c->x \& 8191) + 1/8192/'
try asm-block-in-too-little-time $H 's/ + (dst \& 15) + 12);/ + (dst \& 15) + 6);/'
try asm-waits-some-clocks-too-long $H 's/catch_up(n - n % 6);/catch_up(n - n % 6 + 2);/'
# the shortcuts of cpu_mips.h, round.c and sound.c past loops that wait, and what is done at once
top=$HERE/../..
gcc -O2 -w '-DPR_CORE="snes-new"' -I"$HERE" -I"$LRINC" -I"$top/lib/include" -Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime -o "$T/simple" \
	"$top/tools/pr-run.c" "$top/lib/src/frog_coreopts.c" "$HERE/libretro.c" "$HERE/machine.c" "$HERE/cart.c" "$HERE/ppu_ports.c" "$HERE/ppu.c" "$HERE/apu.c" "$HERE/dsp.c" -lm
gcc -O2 -w '-DPR_CORE="snes-new"' -DCHIP_TEST -I"$HERE" -I"$LRINC" -I"$top/lib/include" -Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime -o "$T/simple-chip" \
	"$top/tools/pr-run.c" "$top/lib/src/frog_coreopts.c" "$HERE/test/chip.c" "$HERE/libretro.c" "$HERE/machine.c" "$HERE/cart.c" "$HERE/ppu_ports.c" "$HERE/ppu.c" "$HERE/apu.c" "$HERE/dsp.c" -lm
try chp-moment-nobody-plans $H 's/^	if (sn.chip_waits \&\& the_chip) {/	if (0) {/'
try chp-moment-without-the-refresh $H 's/n = least(n, in - 8 - 40 \* (.*/n = least(n, in - 8);/'
try chp-hdma-between-and-the-chip $H 's/ || (sn.chip_waits \&\& (int32_t)(sn.chip_at - sn.clock) < 2 \* 1364)//'
try chp-asked-and-nobody-looks $H 's/if (changed | chip_asked)/if (changed)/'
try chp-interrupt-waits-until-later $H '/^static int nothing_waits_but_math/,/^}/s/irq_waits()/sn.irq_flag/'
try chp-interrupt-does-not-end-wai $H 's/if (sn.cpu.waiting \&\& !irq_waits()/if (sn.cpu.waiting \&\& !sn.irq_flag/'
try chp-new-map-and-it-goes-on $H 's/nothing_waits() \&\& !new_map ? quiet/nothing_waits() ? quiet/'
try chp-map-stays-ready machine.c '/^void snes_map_part/,/^}/s/^	memset.*//'
try chp-map-with-the-old-speed machine.c 's/^			memset(view_made.*//'
try chp-silent-one-round-too-long $H 's/^\(		n = n < round ? 0 : (int32_t)chip->silent.*\) - 1;/\1 + 60;/'
try chp-silent-only-the-first-byte $H 's/the_chip \&\& chip_said.n < n;/the_chip \&\& chip_said.n < 1;/'
try chp-silent-only-one-of-the-places round.c 's/while (k < dry->n \&\& dry->used\[k\].a != a)/while (k < dry->n)/; s/dry->used\[dry->n++\] = dry->said\[i\];/dry->used[0] = dry->said[i], dry->n = 1;/'
try chp-silent-for-ever $H 's/^		n = n < round ? 0 : (int32_t)chip->silent.*/		;/'
try chp-silent-and-the-sound-runs-ahead $H 's/apu_silent((uint32_t)least(most, n))/apu_silent(100000)/'
try chp-silent-over-the-moment $H 's/^		left = (nothing_waits() ? quiet(allowed) : 0) - LONGEST;/		left = (nothing_waits() ? quiet_but(allowed, 0) : 0) - LONGEST;/'
try chp-silent-and-the-sound-ends-it-before $H 's/(cpu_rounds.sound || (cpu_rounds.open \&\& hdma_active()))/(cpu_rounds.open \&\& hdma_active())/'
try chp-round-with-a-moment-for-interrupts round.c 's/^		if ((now.p ^ c->p) \& FI).*/		if (0)/'
try chp-round-chip-takes-no-time round.c 's/^			cycle(a \& 0x400000 .*/			;/'
try prg-one-round-too-many $H 's/return most < round ? 0 : most - most % round;/return most < round ? 0 : most - most % round + round;/'
try prg-rounds-without-the-refresh $H 's/most = least(most, n - 40 \* (.*/most = least(most, n);/'
try prg-the-port-has-changed-already $H 's/if (sound ? got\[0\] != sn.apu.out\[a \& 3\] :/if (sound ? 0 :/'
try prg-the-blank-has-changed-already $H 's/blank ? (got\[0\] ^ .*0xc1 :/blank ? 0 :/'
try prg-the-blank-stays-too-long $H '/^static int32_t blank_stays/,/^}/s/until(sn.v, H_BLANK)/until(sn.v + 1, H_OVER)/'
try prg-the-blank-and-the-controllers $H '/^static int32_t blank_stays/,/^}/s/sn.joy_end - 40/4264/'
try prg-the-blank-and-the-controllers-begin $H '/^static int32_t blank_stays/,/^}/s/else if (sn.nmitimen .*/else if (0)/'
try prg-the-blank-begins-a-line-later $H '/^static int32_t blank_stays/,/^}/s/until(sn.v, H_OVER) :/until(sn.v + 1, H_OVER) :/'
try asm-direct-page-and-x-another-last-byte $H 's/case 0x14: case 0x15: case 0x16: return pc\[1\]/case 0x14: return pc[1]/'
try prg-the-flag-of-the-picture-is-gone-already $H 's/!the_chip \&\& got\[0\] \& 0x80)/0)/'
try prg-the-flag-of-the-timer-beside-it $H 's/n == 2 \&\& ((!sound \&\& !blank \&\& !the_chip) || /n == 2 \&\& (/'
try prg-late-interrupt-of-the-last-line $H 's/v = late \&\& !sn.v .* ? 0 : /v = /'
try prg-wai-with-the-time-of-before $H '/^static int idle_wai/,/^}/s/^	left = .*/	;/'
try prg-interrupt-waits-behind-plp $H '/^static void cpu_c/,/^}/s/^	before();/	catch_up(left - (int32_t)st.cy);/'
try prg-number-and-other-registers $R 's/r != m || ((m >> top \& 1) << 1 | !m) != flags :/0 :/'
try prg-number-any-comparison $R 's/r != v || ((d >> top \& 1) << 1 | !d | (v >= n) << 2) != is :/0 :/'
try prg-round-does-not-look-at-the-flags round.c 's/now.db == c->db \&\& now.p == c->p/now.db == c->db/'
try prg-round-does-not-look-at-x round.c 's/ \&\& now.x == c->x / /'
try prg-round-may-write round.c 's/if (p \&\& p\[a \& at->mask\[a >> 13\]\] == v)/if (p)/'
try prg-round-may-ask-where-the-beam-is round.c "s/o == 0x4210 \&\& !sn.nmi_flag/(o \& ~3u) == 0x4210/"
try prg-round-idle-cycles-are-free round.c 's/^#define BUS_IDLE() .*/#define BUS_IDLE() ((void)0)/'
try prg-round-with-the-ports-of-before $H 's/^	apu_read(0);$/	;/'
try prg-wai-costs-nothing-more round.c 's/took += 12;/;/'
try prg-wai-until-the-sound-changes-late $H 's/catch_up(rounds(round, SOUND | THE_CHIP));/catch_up(rounds(round, THE_CHIP));/'
try prg-spin-takes-less-time $R 's/return clocks + (length + 2) \* st->spd;/return clocks + (length + 1) * st->spd;/'
try prg-spin-any-value $R 's/^	} else if (r != v || ((v >> .*/	} else if (0)/'
try prg-spin-any-comparison $R 's/ | (r >= v) << 2) != is)$/ | (r >= v) << 2) == 99)/'
try prg-spin-does-not-look-at-the-branch $R 's/st->cf : flags \& 1) != (o >> 5 \& 1))/st->cf : flags \& 1) == 2)/'
try prg-spin-bit-without-overflow $R 's/ || (v >> (top - 1) \& 1) != st->vf >> 31//'
try prg-product-too-early $H 's/while (count < sn.math_left) {/while (count + 5 < sn.math_left) {/'
try prg-product-at-the-wrong-cycle $H 's/count + 4 < sn.math_left/count + 6 < sn.math_left/'
try prg-product-exchange-takes-longer $H 's/^	case 0xeb:$/&\n		n[k++] = 6;/'
try prg-product-width-takes-longer $H 's/^			count += 3;$/			count += 5;/'
try prg-hdma-one-cycle-early $H 's/^		over += n\[i++\];/		over += n[i]; i += over < to;/'
try prg-hdma-lines-up-otherwise $H 's/bus_free(i < count ? n\[i\] : st.spd);/bus_free(6);/'
try prg-hdma-any-instruction $H 's/ || !(count = cycles(\(.*\))))$/ || !(count = cycles(\1), count = count ? count : (n[0] = n[1] = 8, 2)))/'
try prg-hdma-after-a-store-is-before-it $H 's/else if (i > acts)/else if (0)/'
try prg-hdma-before-a-port-is-after-it $H 's/^			writes = 1;/			;/'
try prg-hdma-and-a-load-of-another-width $H 's/wide = !(modes \& 2);/wide = 1;/'
try prg-hdma-and-a-shorter-pointer $H '/^	case 0xa7: case 0xb7:/,/^	}/s/^		n\[k++\] = 8;/		;/'
try prg-port-takes-longer $H '/^static int sound_port/,/^}/s/6/8/'
try prg-hdma-ends-the-picture $H 's/sn.v + 2 >= 225/sn.v + 2 >= (int)vblank_line()/'
try prg-hdma-between-and-an-interrupt $H 's/^	    (sn.nmitimen \& 0x30 \&\& .* || !(on = hdma_active())/	    !(on = hdma_active())/'
# loops that wait while HDMA comes in every line: hdma_waits()
L='/^static int hdma_waits/,/^}/'
try chp-lines-over-the-moment $H "$L"'s/^\(	if (sn.chip_waits\))/\1 \&\& 0)/'
try chp-lines-and-the-chip-has-an-answer $H "$L"'s/most = least(most, (int32_t)\(chip->silent(.*)\));/\1;/'
try chp-lines-and-nobody-asks-the-chip $H "$L"'s/^	if (chip_said.n)/	if (0)/'
try prg-lines-and-the-sound-has-an-answer $H "$L"'s/^	if (r->sound \&\& .*/	if (0)/'
try prg-lines-over-the-end-of-the-picture $H "$L"'s/vblank_line() - 3 - sn.v/vblank_line() + 2 - sn.v/'
try prg-lines-over-an-interrupt $H "$L"'s/sn.vtime - 3 - sn.v/sn.vtime + 2 - sn.v/'
try prg-lines-with-an-interrupt-in-each $H "$L"'s/^		if (!(sn.nmitimen \& 0x20) || /		if (/'
try prg-lines-hdma-to-any-port $H 's/\[3\] > 0x32 :/[3] > 0x3f :/'
try prg-lines-hdma-has-another-cycle $H "$L"'s/bus_free(r->cycle\[i\]);/bus_free(r->cycle[0]);/'
try prg-lines-a-cycle-less-in-each $H "$L"'s/for (; i < r->n; i++)/while (++i < r->n)/'
try prg-lines-more-than-whole-rounds $H "$L"'s/catch_up(n - n % round);/catch_up(n);/'
try prg-lines-the-bus-is-as-ever $H "$L"'s/^		if (r->open) {/		if (0) {/'
try prg-lines-a-byte-of-hdma-before-an-idle-cycle $H "$L"'s/ \&\& i + 1 + r->idles >= r->open)/ \&\& i + 1 == r->open)/'
try prg-lines-late-interrupt-of-the-last-one $H "$L"'s/ || (!sn.v \&\& sn.irq_h > 1350)//'
try prg-lines-with-long-rounds $H "$L"'s/ || round > 700//'
try prg-lines-until-the-bus-or-the-sound $H "$L"'s/ || (r->sound != 0) + (r->open != 0) + (chip_said.n != 0) > 1//'
try sa1-lines-hdma-finds-what-is-done-in-advance $H "$L"'s/ || (chip_said.n \&\& !snes_hdma_apart(lines))//'
try prg-lines-the-round-with-hdma-is-short $H "$L"'s/ < n + round + 640 + (blank ? round : 0))/ < n + 8)/'
try prg-lines-and-the-next-instruction-is-too-long $H "$L"'s/^	if (!may_go_on())/	if (0)/'
try prg-lines-the-sound-counts-from-the-old-question $H "$L"'s/^		apu_read(0);.*/		;/'
try prg-lines-the-next-answer-of-4212 $H "$L"'s/after\[cpu_reg_read(0x4212) >> 6 \& 1\]/after[0]/'
try chp-lines-and-no-round-more-with-4212 $H "$L"'s/ + 640 + (blank ? round : 0))/ + 640)/'
try chp-lines-the-chip-beside-4212 round.c 's/ || said->n || / || /'
try prg-lines-the-sound-beside-4212 round.c 's/ || cpu_rounds.sound || (i / || (i /'
try prg-two-questions-in-a-round-with-4212 round.c '/o == 0x4212 \&\& blank/,/^\t}/s/other |= .*/;/'
try prg-what-the-bus-says-in-4212 round.c 's/return !heeds \&\& /return /'
try prg-the-bits-that-AND-leaves-in-4212 round.c 's/ == 0x29 \&\& !(code(bank, (uint16_t)(o + 4)) \& 0x3e)/ == 0x29/'
try prg-the-bits-that-BIT-finds-in-4212 round.c 's/case 0x2c: return !(a \& 0x3e);/case 0x2c: return 1;/'
try prg-the-blank-that-begins-late-4212 $H 's/^\tif (sn.v == end \&\& sn.h <= H_NMI)\t/\tif (sn.vblank \&\& sn.v == end \&\& sn.h <= H_NMI)\t/'
try prg-a-loop-that-asks-4210-taken-for-4212 round.c 's/ \&\& !sn.nmi_flag \&\& blank < 0)/ \&\& !sn.nmi_flag)/'
try prg-ways-from-in-to-out-of-4212 round.c 's/(i \&\& (n != round || memcmp(.*)))/(i \&\& n < 0)/'
try prg-registers-that-count-4212 round.c 's/(i != 0 \&\& i != 2 \&\& !as_before(\&now, \&after\[to\[i\]\]))/0/'
try chp-move-without-the-look-at-interrupts $H '/^static int block_move/,/^}/s/^		bus_idle();/		pass(6);/'
try chp-move-at-the-clock-of-before $H '/^static int block_move/,/^}/s/^		catch_up((int32_t)(3 .*/		;/'
try sa1-rounds-ended-by-a-byte-of-hdma $H 's/ || (cpu_rounds.open \&\& hdma_active())//'
try prg-speed-of-the-pages-stays machine.c 's/^			cpu_clocks();/			;/'
try prg-hdma-does-not-wait-for-its-clock machine.c '/the usual one: a line with HDMA/,/hdma_line(on);/s/pass((int32_t)(8 - (sn.clock \& 7)));/;/'
try prg-hdma-at-once-to-one-port machine.c 's/ppu_write((unsigned)d->port + o\[k\], from\[i\]\[k\]);/ppu_write(d->port, from[i][k]);/'
try prg-copy-at-once-over-an-event machine.c 's/room = (int)(sn.next - sn.h - 1) \/ 8,/room = 4000,/'
try prg-copy-at-once-forgets-the-last-byte machine.c 's/^	sn.mdr = p\[-by\];/	;/'
try prg-copy-at-once-begins-with-the-first-port machine.c 's/o\[(k + i) \& 3\], \*p)/o[i \& 3], *p)/'
try prg-copy-of-words-at-any-step ppu_ports.c 's/if (sn.reg\[0x15\] != 0x80 || !free_to_use())/if (!free_to_use())/'
try prg-copy-of-words-while-the-picture-is-on ppu_ports.c 's/if (sn.reg\[0x15\] != 0x80 || !free_to_use())/if (sn.reg[0x15] != 0x80)/'
try prg-hdma-on-and-nobody-plans machine.c '/case 0x420c:/,/break/s/plan();/;/'
try prg-hdma-on-in-its-very-cycle machine.c 's/^		if (!sn.hdmaen \&\& !sn.vblank \&\& sn.h >= H_HDMA .*/		if (0)/'
try prg-ports-are-silent-too-long sound.c 's/(end - now - 1) \* 665 >> 5/(end - now + 90) * 665 >> 5/'
try prg-ports-are-silent-although-something-was-said sound.c 's/end = said\[said_first % 32\].cycle;/;/'
try prg-ports-are-silent-and-nobody-listens sound.c 's/^		listening = 1;/		listening = 0;/'
else echo "mistakes in the 65816 in assembly: skipped, no qemu"; fi
wait
if [ $# -gt 0 ]; then
	gate() {	# NAME FILE SED-COMMAND
		case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
		d=$T/$1; all=$((all + 1)); mkdir -p "$d"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.py "$HERE"/*.S "$d"; sed -i "$3" "$d/$2"
		if cmp -s "$d/$2" "$HERE/$2"; then echo "$1: the mistake was not made"; touch "$T/bad"; return 0; fi
		if NEWCORE=$d OUT=$d FRAMES=120 sh "$HERE/test/gate.sh" $games > "$d/log" 2>&1; then echo "$1: NOT FOUND"; touch "$T/bad"
		elif ! grep -q WRONG "$d/log"; then echo "$1: does not run"; touch "$T/bad"
		else echo "$1: found ($(grep WRONG "$d/log" | head -1 | cut -c9-90))"; fi
	}
	games=$*
	gate gate-sprites-one-dot-further ppu.c 's/int x = sn.oam\[k \* 4\]/int x = 1 + sn.oam[k * 4]/'
	gate gate-a-bit-of-green-less libretro.c 's/<< 5 |/<< 5 \& 0x780 |/'
	gate gate-louder dsp.c 's/reg\[MVOLL + 16 \* k\] >> 7)/reg[MVOLL + 16 * k] >> 6)/'
	gate gate-picture-memory-one-bit ppu_ports.c 's/sn.vram\[a\] = v;/sn.vram[a] = v ^ (sn.vram_addr == 0x100);/'
	gate gate-a-state-forgets-something machine.c 's/^void snes_frame(void)$/static unsigned mine;\n&/; s/^\t\tstep();$/\t\tstep();\n\tsn.wram[0x1ffff] = (uint8_t)++mine;/'
	gate gate-a-skipped-picture-costs-something machine.c 's/^\t\tstep();$/\t\tstep();\n\tif (snes_blind) sn.wram[0x1ffff]++;/'
	gate gate-no-refresh machine.c 's/n += 40;/n += 0;/; s/sn.clock += 40;/;/'
	gate gate-one-cycle-less cpu.h 's/if (write || !X8 || (l \& 0xff) + o > 0xff)/if ((l \& 0xff) + o > 0xff)/'
	# the sound processor would run past the end of the picture: the fast sound beside the simple one, both on this computer
	past() {
		set -- gate-fast-sound-past-the-picture; case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
		d=$T/$1; all=$((all + 1)); mkdir -p "$d"; cp "$HERE"/*.c "$HERE"/*.h "$d"; sed -i 's/ && !sn.frame_done ? / ? /' "$d/machine.c"
		if cmp -s "$d/machine.c" "$HERE/machine.c"; then echo "$1: the mistake was not made"; touch "$T/bad"; return 0; fi
		top=$HERE/../..; h="$top/tools/pr-run.c $top/lib/src/frog_coreopts.c"
		h="-O2 -w -DPR_CORE=\"snes-new\" -I$d -I$LRINC -I$top/lib/include -Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime $h"
		c="$d/libretro.c $d/machine.c $d/cart.c $d/ppu_ports.c $d/ppu.c"
		gcc $h -o "$d/simple" $c "$d/apu.c" "$d/dsp.c" -lm && gcc $h -DFAST_SOUND -o "$d/fast" $c "$d/sound.c" -lm || { echo "$1: does not build"; touch "$T/bad"; return 0; }
		for g in $games; do
			for v in simple fast; do "$d/$v" "$g" --frames=300 --save=299 2> /dev/null | md5sum > "$d/$v.sum"; done
			cmp -s "$d/simple.sum" "$d/fast.sum" || { echo "$1: found (another state: $(basename "$g"))"; return 0; }
		done
		echo "$1: NOT FOUND"; touch "$T/bad"
	}
	past
	gate gate-battery-only-8-kib cart.c 's/(bank & 15) << 15 | o)/(bank \& 15) << 15 | (o \& 0x1fff))/'
fi
MUTANTS=1 sh "$HERE/test/dsp1.sh" "$ONLY" || touch "$T/bad"
if [ -e "$T/bad" ]; then echo "mutants: not all of $all were found"; exit 1; fi
echo "mutants: all $all found"

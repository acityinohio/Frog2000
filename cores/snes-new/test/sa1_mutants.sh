#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sa1_mutants.sh [WORD...]: small mistakes in a copy of chips/; test/sa1.sh must find each of them.  Those named fast-...
# are in what only the fast core does; random programs on the console's processor must find them (60 of them, or 240 more),
# and that needs the toolchain and qemu; without them they are left out.  WORD: only mistakes with one of these in their
# name.  HOST=1: without those.  JOBS=N: so many at a time.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
ONLY=$*; P=${JOBS:-$(nproc)}; n=0; all=0
one() {		# NAME SED-COMMAND, or NAME OLD NEW: a text that stands there once, \n and \t in it as in C
	d=$T/$1 file=sa1.c part=host; mkdir -p "$d/test"
	case $1 in wait-hdma-*) file=../machine.c ;; fast-chip-*) part=programs ;;
	fast-loop-*) file=../cpu_raw.h part=programs ;; fast-*) file=sa1_mips.h part=programs ;; esac
	cp "$HERE"/*.[ch] "$d"; cp -r "$HERE/chips" "$d"; cp "$HERE/test/sa1.c" "$d/test"
	if [ $# = 2 ]; then sed -i "$2" "$d/chips/$file"
	else
		python3 -c '
import sys
name, old, new = sys.argv[1], *(a.replace("\\n", "\n").replace("\\t", "\t") for a in sys.argv[2:])
text = open(name).read()
if text.count(old) == 1: open(name, "w").write(text.replace(old, new))
' "$d/chips/$file" "$2" "$3"
	fi
	if cmp -s "$d/chips/$file" "$HERE/chips/$file"; then echo "$1: the mistake was not made"; return 1; fi
	for from in 1 61; do			# some cases are rare in the programs: 240 more then
		ok=0 many=60 most=400
		[ $from = 1 ] || many=240 most=1200
		NEWCORE=$d OUT=$d PART=$part JOBS=1 FIRST=1 SIMPLE=$T/none/sa1/simple OBJ=$T/none/sa1/o CFLAGS="-O1 -w" \
			timeout $most sh "$HERE/test/sa1.sh" $many $from > "$d/log" 2>&1 || ok=$?
		[ $ok = 0 ] && [ $part = programs ] || break
	done
	if grep -q "error:\|does not build" "$d/log"; then echo "$1: does not build"; return 1; fi
	if [ $ok = 0 ]; then echo "$1: NOT FOUND"; return 1; fi
	if [ $ok = 124 ]; then echo "$1: it took too long"; return 1; fi
	echo "$1: found ($( (grep -m 1 WRONG "$d/log" || echo "  it stops with $ok") | sed 's/^ *WRONG //; s/^ *//' | cut -c1-90))"
	rm -rf "$d"
}
try() {		# the same; as many at a time as there are processors
	w=
	for w in $ONLY; do case $1 in *"$w"*) w=; break ;; esac; done
	[ -z "$w" ] || return 0
	case $1 in fast*) [ -z "${HOST:-}" ] || return 0; [ -z "$skipped" ] || { left=$((left + 1)); return 0; } ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
OUT=$T/none sh "$HERE/test/sa1.sh" 4 > "$T/log" 2>&1 || { cat "$T/log"; echo "without a mistake there is one already"; exit 1; }
skipped=$(grep "skipped, no qemu" "$T/log" || true); left=0

# memory
try upper-banks-choose-without-bit-7 's/return (r & 0x80 ? r & 7/return (1 ? r \& 7/'
try rom-banks-swapped 's/(bank >> 6 & 2) + (bank >> 5 & 1)\]*);$/&/; s/0x2220 + (bank >> 6 & 2) + (bank >> 5 & 1)/0x2220 + (bank >> 5 \& 3)/'
try no-rom-shows-itself 's/a & 0x8000) ? a : (a & 0x7fff) | 0x8000/a \& 0x8000) ? a : a/'
try protected-area-one-step-larger 's/>= 256u << (REG(0x2228) & 15); }/>= 512u << (REG(0x2228) \& 15); }/'
try protection-always 'return may & 0x80 || ' 'return '
try internal-memory-unprotected 's/if (may >> (o >> 8) & 1)/if (may)/'
try pixels-highest-first 's/>> 4 \* (at & 1) & 15;/>> 4 * (~at \& 1) \& 15;/'
try pixel-write-both 's/& ~mask) | ((unsigned)v/\& 0) | ((unsigned)v/'
try window-without-its-number 's/(REG(0x2225) & 0x7f) << 13/(REG(0x2225) \& 0x07) << 13/'
try window-of-the-console 's/ ? bw_read((uint32_t)(REG(0x2224) & 31)/ ? bw_read((uint32_t)(REG(0x2225) \& 31)/'
# time
try bwram-as-fast-as-rom 's/SLOW = 15,/SLOW = 8,/'
try idle-cycle 's/IDLE = 6,/IDLE = 8,/'
try step-units 's/STEP_UNITS = 240/STEP_UNITS = 237/'
try visible-too-early 's/(visible(until) - s1.step) & STEPS;/(visible(until + 256) - s1.step) \& STEPS;/'
try visible-late-after-a-write 's/< 2 \* SEEN ? step : step & /< 0 ? step : step \& /'
try visible-late-after-an-answer 's/ + 2 \* SEEN) & STEPS;/ + 1) \& STEPS;/'
try visible-always-in-small-steps 's/< 2 \* SEEN ? step : step & ~(SEEN - 1u);/< 2 * SEEN ? step : step;/'
try timer-one-line-less 's/cart.pal ? 312u : 262u/cart.pal ? 312u : 261u/'
try timer-linear 's/REG(0x2210) & 0x80 ? 512u : 341u/341u/'
try timer-h-alone 's/^\tif (REG(0x2210) & 2) {$/\tif (1) {/'
try timer-v-alone 's/^\tif (!(REG(0x2210) & 1))$/\tif (0)/'
try timer-restart 's/case 0x2211: s1.timer = 0;/case 0x2211:/'
try counters-not-kept 'case 0x2304: return (uint8_t)s1.v;' 'case 0x2304: timer_now(); return (uint8_t)(s1.timer / timer_line());'
try dma-is-over-at-once 's/STEP_UNITS \/ 32) + 1;/STEP_UNITS \/ 32) * 0 + 1;/'
try dma-rom-to-bwram-fast 's/from == 0 && !to_bwram ? 1 : 2/from == 0 ? 1 : 2/'
try dma-rom-to-iram-slow 's/from == 0 && !to_bwram ? 1 : 2/2/'
# interrupts
try irq-again-and-again 's/case 0x220b: s1.to_sa1 &= (uint8_t)~v; break;/case 0x220b: break;/'
try nmi-without-220a 's/REG(0x220a) & SA1_NMI)$/1)/'
try nmi-level 's/ && !(s1.to_sa1 & SA1_NMI) && REG(0x220a)/ \&\& REG(0x220a)/'
try snes-irq-without-2201 's/return s1.to_snes & REG(0x2201)/return s1.to_snes/'
try snes-flag-stays 's/case 0x2202: s1.to_snes &= (uint8_t)~v; break;/case 0x2202: break;/'
try vector-of-the-console-always 's/(a & ~1u) == 0xffea && REG(0x2209) & 0x10/(a \& ~1u) == 0xffea/'
try nmi-vector-from-irq 's/REG(0x220c + (a & 1))/REG(0x220e + (a \& 1))/'
try own-irq-vector-in-rom 's/vector_from = nmi ? 5 : 7;/vector_from = nmi ? 5 : 0;/'
try cop-vector-from-registers 's/^\tvector_from = 0;$/\t;/'
try reset-while-it-waits 's/STOP_RESET | STOP_WAIT) || s1.cpu.stopped/STOP_RESET) || s1.cpu.stopped/'
try message 's/(REG(0x2200) & 15));$/0);/'
try line-asks-at-once 's/LOOK = 32,/LOOK = 8,/'
try line-stays-when-taken-back 's/^\task();$/\tif (!sn.chip_irq) ask();/'
# arithmetic and bits
try product-without-a-sign 's/a = (int16_t)reg16(0x2251)/a = (int32_t)reg16(0x2251)/'
try quotient-of-a-negative 's/a < 0 ? 0u - q : q/q/'
try divisor-with-a-sign 's/by = (uint16_t)b;/by = (uint32_t)(b < 0 ? -b : b);/'
try sum-32-bits 's/s1.sum_high = (uint8_t)(sum >> 32);/s1.sum_high = 0;/'
try overflow-goes-off 's/? 0x80 : s1.over;/? 0x80 : 0;/'
try numbers-stay 's/^\tREG(0x2253) = REG(0x2254) = 0;$/\t;/'
try bits-16-is-0 's/((REG(0x2258) - 1u) & 15) + 1/(REG(0x2258) \& 15)/'
try bits-go-on-always 's/^\t\tif (REG(0x2258) & 0x80)$/\t\tif (1)/'
try bits-from-an-odd-place 's/^\t\ts1.rom_bit &= ~15u;$/\t\t;/'
# DMA and conversions
try dma-begins-too-early 's/r == (control & 4 ? 0x2237 : 0x2236)/r == 0x2236/'
try dma-one-more 's/for (unsigned i = 0; i < n; i++, src++, dst++)/for (unsigned i = 0; i <= n; i++, src++, dst++)/'
try dma-to-its-own-side 's/if (from == 3 || from == (to_bwram ? 1 : 2))/if (from == 3)/'
try planes 's/8 \* (plane & 6)/4 * (plane \& 6)/'
try tiles-one-half 's/half \* size);/0 * size);/'
try tile-lines-too-close 's/at += wide \* bits)/at += wide)/'
try tile-made-once 's/if (o \/ size != s1.tile)/if (0)/'
try conversion-does-not-end 's/if (r == 0x2231 && v & 0x80)/if (0)/'
try conversion-2-in-the-other-half 's/s1.row = (s1.row + 1) & 15;/s1.row = (s1.row + 1) \& 7;/'
try pieces-behind-the-window 's/size = 0x8000 - o;/size = 0x10000 - o;/'
try pieces-backwards 's/ || (sn.dma_on >> channel & 1 && sn.dma\[channel\].param & 0x18))/)/'
try pieces-of-tiles 's/if (s1.converts || n > size/if (n > size/'
# what a wait is worth
try wait-ends-too-late 's/^\t\t\treturn (s1.step << STEP) - sn.clock;$/\t\t\treturn ((s1.step + 1) << STEP) - sn.clock;/'
try wait-looks-not-far-enough 's/ || most < clocks || / || /'
try wait-forgets-hdma 's/ || most < clocks || !snes_hdma_apart(.*))$/ || most < clocks)/'
try wait-looks-at-hdma-of-this-line 's/!snes_hdma_apart(224 - (int)sn.v)/!snes_hdma_apart(1)/'
try wait-hdma-to-any-port 's/if (d->param \& 0x80 || d->port + offset.* > 0x32)$/if (d->param \& 0x80)/'
try wait-hdma-to-memory 's/if (d->param \& 0x80 || d->port + offset/if (d->port + offset/'
try wait-hdma-its-table 's/if (size == 1 ? !hdma_from(.*, 1) : !hdma_from(bank | table, 3, 1) || /if (size != 1 \&\& /'
try wait-hdma-its-table-if-indirect 's/ : !hdma_from(bank | table, 3, 1) || / : /'
try wait-hdma-the-end-of-its-table 's/!hdma_from(bank | table, bytes + 1, 1)/!hdma_from(bank | table, 0, 1)/'
try wait-hdma-indirect 's/ || !hdma_from(ibank | from, bytes, 1))/)/'
try wait-hdma-indirect-one-byte 's/!hdma_from(ibank | from, bytes, 1)/!hdma_from(ibank | from, 0, 1)/'
try wait-hdma-every-entry-in-each-line 's/(transfer + ((entry - 1) \& 0x80 ? n - 1 : 0))/(transfer + n - 1)/'
try wait-hdma-a-counter-of-0 's/(entry - 1) \& 0x80 ? n - 1/entry > 0x80 ? n - 1/'
try wait-hdma-four-bytes-in-each-line 's/ : 0)) \* unit\[d->param \& 7\];$/ : 0));/'
try wait-hdma-one-line-of-each-entry '/^int snes_hdma_apart/,/^}/s/transfer = 1;/transfer = 0;/'
try wait-hdma-later-entries 's/if ((left -= (int)n) < 0 || /if (1 || /'
try wait-hdma-over-the-end-of-the-table 's/if ((left -= (int)n) < 0 || !(entry = table_at(bank, table)))/entry = table_at(bank, table); if ((left -= (int)n) < 0)/'
try wait-hdma-below-the-picture 's/if ((left -= (int)n) < 0 || /if ((left -= (int)n) < -99 || /'
try wait-hdma-an-address-in-each-table 's/^\t\t\tif (size == 3)$/\t\t\tif (1)/'
try wait-gives-new-bytes 's/^\tif (now.ahead.on)$/\tif (0)/'
try wait-forgets-the-interrupt 's/ahead.irq = s1.step % LOOK == 0 && may_ask() && asks();/ahead.irq = 0;/'
try wait-interrupt-between 's/ahead.irq = s1.step % LOOK == 0 && may_ask()/ahead.irq = may_ask()/'
try wait-ahead-for-anything 'return known(these, n) ? ' 'return 1 ? '
try wait-ahead-with-another-value ' || now.far.is[i] != these[n].is' ''
try wait-ahead-only-the-first-byte 's/^\twhile (n--) {$/\twhile (n-- > 1) {/'
try wait-for-another-byte '\tif (!same())\n\t\treturn 0;\n' ''
# the last look at the interrupts, reserved values, foreign states
try interrupt-before-the-next-instruction 's/^\t\t\tif (s1.seen || s1.cpu.waiting) {$/\t\t\tif (1) {/'
try interrupt-late-after-wai 's/if (s1.seen || s1.cpu.waiting) {/if (s1.seen) {/'
try interrupt-sei 's/ || op == 0x78 || / || /'
try interrupt-sep 's/ || op == 0xe2 || / || /'
try interrupt-plp 's/ || op == 0x28);/);/'
try reserved-tiles 's/(REG(0x2231) \& 3) == 3 ? 2 : 8u/(REG(0x2231) \& 3) == 4 ? 2 : 8u/'
try foreign-timer 's/s.reg\[0x10\] \& 0x80 ? 512u/1 ? 512u/'
# the same again, by exact text
# who sees and may write what
try console-3800 '0x40f800) == 0x3000) {\n\t\tp = IRAM' '0x40f000) == 0x3000) {\n\t\tp = IRAM'
try console-reads-3800 '0x40f800) == 0x3000)\n\t\treturn IRAM[' '0x40f000) == 0x3000)\n\t\treturn IRAM['
try chip-writes-3800 ' o < 0x3800)))' ' o < 0x6000)))'
try chip-reads-3800 ' o < 0x3800))\n' ' o < 0x6000))\n'
try chip-0800 ' if (o < 0x800' ' if (o < 0x2000'
try console-writes-bank-50 'a < 0x500000 : o' 'a < 0x600000 : o'
try 8-MB '4 & 3)) & 7) <' '4 & 3)) & 3) <'
try 8-MB-lorom '0x80 ? r & 7 :' '0x80 ? r & 3 :'
try protection-in-a-mirror '(at & 0x3ffff)' 'at'
try pixels-always-written '), REG(0x2227)' '), 0x80'
try protected-size-3-bits '256u << (REG(0x2228) & 15); }' '256u << (REG(0x2228) & 7); }'
try window-of-pixels-reads-bytes-writes-bytes '0x80)\n\t\t\tpixel_write' '0x80 && REG(0x223f) & 0x80)\n\t\t\tpixel_write'
# time, timer, counters
try bwram-writes-are-fast '0xfffff, v, REG(0x2227));\n\t\tnow.spent += SLOW' '0xfffff, v, REG(0x2227));\n\t\tnow.spent += BYTE'
try window-writes-are-fast '0x3ffff, v, REG(0x2227));\n\t\tnow.spent += SLOW' '0x3ffff, v, REG(0x2227));\n\t\tnow.spent += BYTE'
try bank-40-reads-are-fast 'SLOW;\n\t\treturn now.bus = bank' 'BYTE;\n\t\treturn now.bus = bank'
try clock-comes-round '(visible(until) - s1.step) & STEPS' 'visible(until) - s1.step'
try timer-line-that-is-none '\t\tif (at >= all)\n\t\t\treturn INT32_MAX;' ''
try timer-dot-that-is-none '\tif (h >= line)\n\t\treturn INT32_MAX;' ''
try counters-dot-is-half 'line() / DOT);' 'line() / DOT / 2);'
try 2303-is-0 '(uint8_t)(s1.h >> 8)' '0'
try 2305-is-0 '(uint8_t)(s1.v >> 8)' '0'
# own_write() without its s1.timer %= timer_all() is not here: whoever reads the timer goes through timer_now(), which does the same
try dma-bwram-to-iram-fast '(from == 0 && ' '('
try dma-iram-to-bwram-fast 'from == 0 && !to_bwram' '(from == 0 && !to_bwram) || from == 2'
try wait-2200.6-stops-timer '\tif (sleeps())\n' '\tif (REG(0x2200) & STOP_WAIT) {\n\t\ts1.left = 0;\n\t\treturn;\n\t}\n\tif (sleeps())\n'
# flags, interrupts, the reset button
try 2209-takes-the-flag-back '|= v & SNES_IRQ' '= (s1.to_snes & SNES_TILES) | (v & SNES_IRQ)'
try 2200-takes-the-flags-back '|= v & (SA1_IRQ | SA1_NMI' '= (s1.to_sa1 & (SA1_TIMER | SA1_DMA)) | (v & (SA1_IRQ | SA1_NMI)'
try no-irq-after-dma 'SA1_TIMER | SA1_DMA' 'SA1_TIMER'
try nmi-flag-is-an-irq 'MER | SA1_DMA)' 'MER | SA1_DMA | SA1_NMI)'
try wai-sleeps-through-nmi 's1.nmi && !irq_line' 'irq_line'
try nmi-then-the-irq-seen-before '\t\t\ts1.nmi = s1.seen = 0;' '\t\t\ts1.nmi = 0;'
try reset-then-the-irq-seen-before 'reg16(0x2203);\n\ts1.nmi = s1.seen = 0;' 'reg16(0x2203);\n\ts1.nmi = 0;'
try nmi-stays-through-a-reset 'reg16(0x2203);\n\ts1.nmi = s1.seen = 0;' 'reg16(0x2203);\n\ts1.seen = 0;'
try rti-and-one-more 's1.seen = rti && !(s1.cpu.p & FI);' ';'
try rti-into-sei 's1.seen = rti && !(s1.cpu.p & FI);' 's1.seen = rti;'
try reset-button-does-not-reset '\tif (!reset)\n\t' '\tif (reset)\n\t\treturn;\n'
try reset-button-clears-iram 'if (!reset)\n\t\tmemset' 'memset'
# arithmetic, reader of bits
try sum-below-0-is-over '4_t)(int8_t)s1' '4_t)s1'
try dividend-stays '\t\tREG(0x2251) = REG(0x2252) = 0;\n' ''
try product-adds-to-230b '0 ? 0xff : 0);' '0 ? 0xff : 0);\n\t\ts1.over = 0;'
try 225b-leaves-2258 '\n\t\tREG(0x2258) = 0;' ''
try no-rom-in-its-own-bank ' (a & 0x7fff) ' ' bank & 0x40 ? (a & 0x7fff) | 0x8000 : a '
# conversions, DMA, registers of the other side
try conversion-2-without-the-switch ' 0xb0) == 0xa0' ' 0x30) == 0x20'
try conversion-1-only-8-wide '31) >> 2 & 7);' '31) >> 2 & 3);'
try dma-in-a-mirror '[dst & 0x7ff] ' '[dst & 0x3ff] '
try chip-writes-2201-2208 'f (r < 0x2209 ' 'f (r < 0x2201 '
try chip-writes-2226 '0x2226 || r == 0x2228' '0x2228'
try chip-writes-2228 '0x2228 || r == 0x2229' '0x2229'
try chip-writes-2220-2223 '&& r < 0x2225)' '&& r < 0x2220) || r == 0x2224'
try console-writes-2225 '0x2225 || o == 0x2227' '0x2227'
try console-writes-2227 '== 0x2227 || o ' ''
try console-writes-2230 '>= 0x2231 && o' '>= 0x2230 && o'
try console-writes-2238 '&& o <= 0x2237' '&& o <= 0x2239'
try console-writes-220a '> 0x2208 && o < 0x2220' '== 0x2209 || (o > 0x220a && o < 0x2220)'
# pieces, waits, states
try piece-over-the-end-of-bwram 'sram_size || (a & (cart.sram_size - 1)) + n > cart.sram_size' 'sram_size'
try piece-without-catching-up '\t\tmeet();\n\t\treturn bw_piece' '\t\treturn bw_piece'
try wait-with-timer-irq-of-the-console ' sn.nmitimen & 0x30 ||' ''
try wait-while-it-converts '(n > 4 || s1.converts)' '(n > 4)'
try fits-row ' && s.row < 16' ''
try fits-left 'left <= 0 && s.left > -1000 && s.dma_left' 'dma_left'
try fits-dma 's.dma_left >= 0 && s.dma_left <= 2 * 65536 * 8' '1'
try no-bwram-dma 'else if (bwram(dst))' 'else'
try no-bwram-open ' p ? *p : open' ' *p'
try dma-goes-on-from-old-row 's1.row = 0;\n\t\tif (control' 'if (control'
try vector-without-catching-up 'vector(uint32_t a)\n{\n\trun(sn.clock);\n' 'vector(uint32_t a)\n{\n'
try timer-flag-only-if-allowed ' |= SA1_TIMER;' ' |= SA1_TIMER & REG(0x220a);'
try tiles-flag-only-if-allowed '|= SNES_TILES;' '|= SNES_TILES & REG(0x2201);'
try nmi-with-each-220a 'if (!was && s1' 'if (s1'
try starts-in-native-mode '\tc->e = 1;\n' ''
try dma-dst-iram-goes-on-into-the-state 'AM[dst & 0x7ff' 'AM[(reg16(0x2235) & 0x7ff) + i'
try console-ends-conversion-1-only 'v & 0x80)\n\t\ts1' 'v & 0x80 && !(v & 0x7f))\n\t\ts1'
try conversion-1-in-a-mirror '- reg24(0x2232)) & 0x3ffff' '& 0xffff) - (reg24(0x2232) & 0xffff)'
try overflow-only-upwards '!= (int64_t)((uint64_t)sum << 24) >> 24' '> 0x7fffffffffll'
try messages-3-bits 'x2200) & 15));' 'x2200) & 11));'
try 220b-clears-all 'to_sa1 &= (uint8_t)~v' 'to_sa1 = 0'
try irq-masked-by-nmi-bit '2209) & 0x10)\n' '2209) & 0x50)\n'
try window-of-the-console-3-bits-dma '\t\ta = (uint32_t)(REG(0x2224) & 31' '\t\ta = (uint32_t)(REG(0x2224) & 7'
try pixels-in-a-row-of-128 'pixel_read(a & 0xfffff)' 'pixel_read(a & 0x1ffff)'
try pixels-written-in-a-row-of-128 ' & 0xfffff, v)' ' & 0x1ffff, v)'
try state-forgets-the-nmi '0;\n#ifdef CPU_ASM\n\tmemset(IRAM + sizeof(s1.iram), 0, 0x2000 - sizeof(s1.iram));\n\tmemcpy' 's1.nmi = 0;\n#ifdef CPU_ASM\n\tmemset(IRAM + sizeof(s1.iram), 0, 0x2000 - sizeof(s1.iram));\n\tmemcpy'
try chip-reads-2300 '\tcase 0x2301: ' '\tcase 0x2300: return (uint8_t)(s1.to_snes | (REG(0x2209) & 0x5f));\n\tcase 0x2301: '
try dma-one-more-to-bwram ' i = 0; i < n; i++, src' ' i = 0; i < n + (to_bwram && n); i++, src'
try dma-one-more-from-bwram ' i = 0; i < n; i++, src' ' i = 0; i < n + (from == 1 && n); i++, src'
try timer-counts-without-the-latest-time 'case 0x2302:\n\t\ttimer_now();' 'case 0x2302:'
try timer-another-line-for-the-time-before '\tif ((r & ~7u) == 0x2210)\n\t\ttimer_now();\n' ''
try timer-not-in-the-state '\trun(until);\n\ttimer_now();' '\trun(until);'
try timer-time-from-before-the-state 'ahead.on = 0;\n\tnow.untold = 0;\n#ifdef CPU_ASM\n\tmemset(IRAM + sizeof(s1.iram), 0, 0x2000 - sizeof(s1.iram));\n\tmemcpy' 'ahead.on = 0;\n#ifdef CPU_ASM\n\tmemset(IRAM + sizeof(s1.iram), 0, 0x2000 - sizeof(s1.iram));\n\tmemcpy'
try console-writes-without-2229 'allowed = REG(0x2229) >> (o >> 8 & 7) & 1;' 'allowed = 1;'
try console-writes-without-2226 'allowed = p && bw_may(at, REG(0x2226));' 'allowed = p != NULL;'
try window-of-the-console-3-bits-write ' : (uint32_t)(REG(0x2224) & 31' ' : (uint32_t)(REG(0x2224) & 7'
# only in the fast core
try fast-chip-tiles-end-a-wait '/^static void tile_make/,/^}/s/^\t\tlook(0);$/\t\t;/'
try fast-chip-idle-goes-on-after-a-write '\tif (now.idle.round && (!memory || !rests() || waits_for(p))) {' '\tif (0) {'
try fast-idle-one-round-less '(n - 1) / (uint32_t)now.idle.round' 'n / (uint32_t)now.idle.round'
try fast-idle-at-the-branch 'now.st.pc == now.idle.at ? 0 : now.idle.first, all;' '0, all;'
try fast-chip-idle-timer 'now.idle.round && !s1.dma_left && n < t - now.idle.round' 'now.idle.round'
try fast-chip-waits-with-an-interrupt '(always || asks() || !waits_on())' '(always || !waits_on())'
try fast-chip-waits-with-a-timer 'return now.idle.round && !s1.dma_left && !(REG(0x2210) & 3);' 'return now.idle.round != 0;'
try fast-chip-again 's/^\t\tnow.again = 1;$/\t\t;/'
try fast-chip-window 'case 0x2225: fast_window(); break;' 'case 0x2225: break;'
try fast-chip-window-protection 'case 0x2228: fast_window(); fast_map(0x400000, 0x5fffff); break;' 'case 0x2228: break;'
try fast-chip-gives-a-block-while-it-works '\tmeet();\n\tif (!rests())\n' '\tmeet();\n\tif (0)\n'
try fast-chip-banks 's/^\tfast_map(0xc00000 + (k << 20), 0xcfffff + (k << 20));$/\t;/'
try fast-chip-banks-below 's/^\tfast_map(k, k + 0x1fffff);$/\t;/'
try fast-chip-state '\tmemcpy(s1.iram, IRAM, sizeof(s1.iram));\n' ''
try fast-registers-not-home '\t\traw_get(&now.st, &s1.cpu);\n' ''
try fast-irq-flag '(now.live ? (int)now.st.ifl : s1.cpu.p) & FI' 's1.cpu.p & FI'
try fast-decimal '!now.st.pcb || now.st.ifl & FD || REG' '!now.st.pcb || REG'
try fast-222a ' || REG(0x222a) != 0xff) && !leaves_home' ') && !leaves_home'
try fast-loop-not-looked-at '} else if (r != v || ((v >> top & 1) << 1 | !v) != flags)' '} else if (0)'
try fast-wait-time '(int32_t)now.st.c2 - IDLE;' '(int32_t)now.st.c2;'
try fast-loop-in-a-slow-direct-page '(length == 2 ? st->pen : 0)' '0'
try fast-wait-16-bits 'p[0] | (wide ? (uint32_t)p[1] << 8 : 0)' 'p[0]'
try fast-move-time 's/(src \& 15) + (dst \& 15) + 12;/(src \& 15) + (dst \& 15) + 8;/'
try fast-move-too-many 'least(now.st.cy / units, a) + 1' 'least(now.st.cy / units + 1, a) + 1'
try fast-move-bank '\tnow.st.db = (uint32_t)op[1] << 16;\n' ''
try fast-move-page '\tn = least(n, up ? 8192u - (now.st.y' '\tif (0) n = least(n, up ? 8192u - (now.st.y'
try fast-move-end 'now.st.pc += 3;' 'now.st.pc += 2;'
try fast-open-bus-pointer '(uint8_t)((a - now.st.db - now.st.y) >> 8)' '(uint8_t)((a - now.st.db) >> 8)'
try fast-product-without-time 's/none | BYTE;$/none;/'
try fast-product-too-early 's/^\t\tif (a \& 2)$/\t\tif (1)/'
try fast-result-of-the-other-byte 'now.none[to + 1] = (uint8_t)(v >> 8);' 'now.none[to + 1] = (uint8_t)v;'
try fast-page-below-the-protection 's/(at \& 0x3ffff) < 256u << (REG(0x2228) \& 15)/0/'
try fast-pixels-as-bytes 's/return bank \& 0x20 ? 0 : fast_bwram/return fast_bwram/'
try fast-window-of-pixels 's/o == 0x6000 \&\& !(REG(0x2225) \& 0x80) ?/o == 0x6000 ?/'
try fast-stops-one-too-late '\t\tnow.due = now.spent;\n' ''
try fast-window-piece-3-bits 'x2225) & 31) <' 'x2225) & 7) <'
try fast-protection-in-a-mirror '(at & 0x3ffff)' 'at'
try fast-wait-other-bank 'h == 3 ? now.st.db' 'h == 3 ? 0'
try fast-move-with-8-bit-index ' || m & 1 || ' ' || '
try fast-chip-2227-not-in-80 'fast_map(0x800000, 0xbfffff); now.again' 'now.again'
try fast-chip-dma-irq-in-a-wait 'SA1_DMA;\n\t\tnow.idle.round = 0;' 'SA1_DMA;'
try fast-chip-state-without-iram '\tmemcpy(IRAM, s1.iram, sizeof(s1.iram));\n' ''
try fast-open-bus-direct-page ' case 0x14: case 0x15: case 0x16: return pc[1]' ' return pc[1]'
try fast-open-bus-dp-long 't8_t)(a >> 16)' 't8_t)(a >> 8)'
try fast-open-bus-dp-indirect '(uint8_t)((a - now.st.db) >> 8)' '(uint8_t)(a >> 16)'
try fast-open-bus-long 'f: return pc[3' 'f: return pc[2'
try fast-result-in-bank-60 '(a & 0x40ffff) - 0x2306' '(a & 0xffff) - 0x2306'
try fast-emulation-mode 'e | (c->p & FD)' 'p & FD'
try fast-loop-in-the-bwram '(length + 2) * st->spd' '(length + 2) * 8'
try fast-move-code-in-bwram '3 * now.st.spd' '3 * BYTE'
try fast-bank-moves-under-the-program '\thome();\n\tfor' '\tfor'
try fast-chip-2200-registers-stay '0x2200:\n\t\thome();\n' '0x2200:\n'
try fast-chip-timer-irq-in-a-wait 'SA1_TIMER;\n\t\tnow.idle.round = 0;' 'SA1_TIMER;'
try fast-move-over-its-own-code 'dst || !((dst ^ now.st.pc) >> 13)' 'dst'
try fast-chip-state-with-the-old-map ';\n\tfast_map(0, 0xffffff);\n' ';\n'
try fast-chip-state-while-it-waits '(SEEN - 1u);\n\tnow.live = 0;\n\tnow.idle.round = now.ahead.on = 0;' '(SEEN - 1u);\n\tnow.live = now.ahead.on = 0;'
try fast-chip-wait-for-one-byte ' < now.idle.size' ' < 1'
try fast-chip-wait-without-its-place 'return !now.idle.place || (uintptr_t)(p - now.idle.place) < now.idle.size;' 'return 0;'
try fast-chip-rest-while-ahead 'return waits_on() && !now.ahead.on;' 'return waits_on();'
try fast-chip-piece-without-rest '\tif (!rests())\n\t\treturn NULL;\n' ''
try fast-chip-write-behind-the-chip '\tif (!memory || !rests() || waits_for(p))\n\t\trun(sn.clock);\n' '\tif (!memory)\n\t\trun(sn.clock);\n'
try fast-chip-register-behind-the-chip '\tif (!memory || !rests() || waits_for(p))\n\t\trun(sn.clock);\n' '\tif (!rests() || waits_for(p))\n\t\trun(sn.clock);\n'
try fast-chip-tile-behind-the-chip 's/^\t\trun(sn.clock);\t.* a chip that only waits may.*$/\t\t;/'
try fast-chip-far-without-a-look 'if (now.far.place[i] && *now.far.place[i] != now.far.is[i])' 'if (0)'
try fast-chip-far-over-the-interrupt '\t\tif (may_ask() && asks() && more > LOOK - s1.step % LOOK)\n\t\t\tmore = LOOK - s1.step % LOOK;\n' ''
try fast-chip-far-with-a-timer 'if (!(REG(0x2210) & 3 || s1.dma_left || s1.nmi || irq_line()))\n\t\t\tnow.far' 'if (1)\n\t\t\tnow.far'
try fast-chip-far-one-step-more 'now.far.steps = more - next;' 'now.far.steps = more;'
try fast-chip-far-in-long-steps 'steps = next_seen();\n\tnow.far' 'steps = SEEN;\n\tnow.far'
try fast-far-after-a-register '\t\tnow.far.steps = 0;\n' ''
try fast-window-under-the-program 'now.again = now.lost = 1;' ';'
try fast-window-only-below '\t\tp[0] = p[1024] = rd;\n' '\t\tp[0] = rd;\n'
try fast-window-to-write-as-before '\t\tp[2048] = p[3072] = wr;\n' ''
try fast-3000-at-the-end 'IRAM[(a & 0x7ff) + 1];' 'IRAM[(a + 1) & 0x3ff];'
try fast-3000-one-byte '\t\tif (n == 2)\n\t\t\tIRAM[(a & 0x7ff) + 1] = (uint8_t)(v >> 8);\n' ''
try fast-3000-without-time '\t\tnow.none[to + 1] = IRAM[(a & 0x7ff) + 1];\n\t\treturn (uint32_t)(uintptr_t)now.none | BYTE;' '\t\tnow.none[to + 1] = IRAM[(a & 0x7ff) + 1];\n\t\treturn (uint32_t)(uintptr_t)now.none;'
try fast-quick-with-an-interrupt ' || irq_line())\n\t\treturn 0;\n\tnow.again' ')\n\t\treturn 0;\n\tnow.again'
try fast-quick-with-an-nmi 's1.nmi | s1.dma_left | (REG' 's1.dma_left | (REG'
try fast-quick-with-a-dma 's1.nmi | s1.dma_left | (REG' 's1.nmi | (REG'
try fast-quick-with-a-timer ' | (REG(0x2210) & 3) | ' ' | '
try fast-quick-while-it-is-stopped ' | (REG(0x2200) & (STOP_RESET | STOP_WAIT))' ''
wait
[ -e "$T/bad" ] && { echo "not all of the $all mistakes were found"; exit 1; }
echo "all $all mistakes were found$([ $left = 0 ] || echo "; $left in the fast core left out, no qemu or no toolchain")"

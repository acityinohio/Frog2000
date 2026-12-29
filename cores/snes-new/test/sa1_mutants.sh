#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sa1_mutants.sh [WORD]: small mistakes in a copy of chips/; test/sa1.sh must find each of them.  Those named fast-...
# are in what only the fast core does; random programs on the console's processor must find them (60 of them), and that
# needs the toolchain and qemu; without them they are left out.  WORD: only mistakes with this in their name.
# HOST=1: without those.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
ONLY=${1:-}; P=$(nproc); n=0; all=0
one() {		# NAME SED-COMMAND
	d=$T/$1 file=sa1.c part=host; mkdir -p "$d/test"
	case $1 in fast-chip-*) part=programs ;; fast-*) file=sa1_mips.h part=programs ;; esac
	cp "$HERE"/*.[ch] "$d"; cp -r "$HERE/chips" "$d"; cp "$HERE/test/sa1.c" "$d/test"
	sed -i "$2" "$d/chips/$file"
	if cmp -s "$d/chips/$file" "$HERE/chips/$file"; then echo "$1: the mistake was not made"; return 1; fi
	ok=0
	NEWCORE=$d OUT=$d PART=$part JOBS=1 FIRST=1 SIMPLE=$T/none/sa1/simple OBJ=$T/none/sa1/o CFLAGS="-O1 -w" \
		timeout 200 sh "$HERE/test/sa1.sh" 60 > "$d/log" 2>&1 || ok=$?
	if grep -q "error:\|does not build" "$d/log"; then echo "$1: does not build"; return 1; fi
	if [ $ok = 0 ]; then echo "$1: NOT FOUND"; return 1; fi
	echo "$1: found ($( (grep -m 1 WRONG "$d/log" || echo "  it stops with $ok") | sed 's/^ *WRONG //; s/^ *//' | cut -c1-90))"
	rm -rf "$d"
}
try() {		# the same; as many at a time as there are processors
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	case $1 in fast*) [ -z "${HOST:-}" ] || return 0; [ -x "$QEMU" ] || { echo "$1: left out, no qemu"; return 0; } ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
OUT=$T/none sh "$HERE/test/sa1.sh" 4 > "$T/log" 2>&1 || { cat "$T/log"; echo "without a mistake there is one already"; exit 1; }

# memory
try upper-banks-choose-without-bit-7 's/return (r & 0x80 ? r & 7/return (1 ? r \& 7/'
try rom-banks-swapped 's/(bank >> 6 & 2) + (bank >> 5 & 1)\]*);$/&/; s/0x2220 + (bank >> 6 & 2) + (bank >> 5 & 1)/0x2220 + (bank >> 5 \& 3)/'
try no-rom-shows-itself 's/a & 0x8000) ? a : (a & 0x7fff) | 0x8000/a \& 0x8000) ? a : a/'
try protected-area-one-step-larger 's/>= 256u << (REG(0x2228) & 15)))$/>= 512u << (REG(0x2228) \& 15)))/'
try protection-always 's/p && (may & 0x80 ||/p \&\& (0 ||/'
try internal-memory-unprotected 's/if (may >> (o >> 8) & 1)/if (may)/'
try pixels-highest-first 's/>> 4 \* (at & 1) & 15;/>> 4 * (~at \& 1) \& 15;/'
try pixel-write-both 's/& ~mask) | ((unsigned)v/\& 0) | ((unsigned)v/'
try window-without-its-number 's/(REG(0x2225) & 0x7f) << 13/(REG(0x2225) \& 0x07) << 13/'
try window-of-the-console 's/return bw_read((uint32_t)(REG(0x2224) & 31)/return bw_read((uint32_t)(REG(0x2225) \& 31)/'
# time
try bwram-as-fast-as-rom 's/SLOW = 15,/SLOW = 8,/'
try idle-cycle 's/IDLE = 6,/IDLE = 8,/'
try step-units 's/STEP_UNITS = 1920/STEP_UNITS = 1900/'
try visible-too-early 's/((until >> STEP) - s1.step) & STEPS;/(((until + 256) >> STEP) - s1.step) \& STEPS;/'
try timer-one-line-less 's/cart.pal ? 312u : 262u/cart.pal ? 312u : 261u/'
try timer-linear 's/REG(0x2210) & 0x80 ? 512u : 341u/341u/'
try timer-h-alone 's/^\tif (REG(0x2210) & 2) {$/\tif (1) {/'
try timer-v-alone 's/^\tif (!(REG(0x2210) & 1))$/\tif (0)/'
try timer-restart 's/case 0x2211: s1.timer = 0;/case 0x2211:/'
try counters-not-kept 's/case 0x2304: return (uint8_t)s1.v;/case 0x2304: return (uint8_t)(s1.timer \/ timer_line());/'
try dma-is-over-at-once 's/STEP_UNITS \/ 256) + 1;/STEP_UNITS \/ 256) * 0 + 1;/'
try dma-rom-to-iram-slow 's/from == 0 && !to_bwram ? 1 : 2/from == 0 ? 1 : 2/'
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
try line-asks-at-once 's/LOOK = 4,/LOOK = 1,/'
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
try wait-ends-too-late 's/^\t\t\tmost = (s1.step << STEP) - sn.clock;$/\t\t\tmost = ((s1.step + 1) << STEP) - sn.clock;/'
try wait-looks-not-far-enough 's/ || most < clocks || hdma_matters()/ || hdma_matters()/'
try wait-forgets-hdma 's/ || most < clocks || hdma_matters())/ || most < clocks)/'
try wait-forgets-the-table 's/^\t\tif (bank != 0x7e && bank != 0x7f && bank < 0xc0/\t\tif (0/'
try wait-forgets-indirect 's/^\t\tif (d->param & 0x40 && d->ibank/\t\tif (0 \&\& d->ibank/'
try wait-gives-new-bytes 's/^\t\t\tif (ahead.these\[i\].a == a)$/\t\t\tif (0)/'
try wait-forgets-the-interrupt 's/ahead.irq = s1.step % LOOK == 0 && may_ask() && asks();/ahead.irq = 0;/'
try wait-interrupt-between 's/ahead.irq = s1.step % LOOK == 0 && may_ask()/ahead.irq = may_ask()/'
try wait-for-another-byte 's/if (s1.converts || !same(these, n))$/if (s1.converts)/'
# the last look at the interrupts, reserved values, foreign states
try interrupt-before-the-next-instruction 's/^\t\t\tif (s1.seen || s1.cpu.waiting) {$/\t\t\tif (1) {/'
try interrupt-late-after-wai 's/if (s1.seen || s1.cpu.waiting) {/if (s1.seen) {/'
try interrupt-sei 's/ || op == 0x78 || / || /'
try interrupt-sep 's/ || op == 0xe2 || / || /'
try interrupt-plp 's/ || op == 0x28);/);/'
try reserved-tiles 's/(REG(0x2231) \& 3) == 3 ? 2 : 8u/(REG(0x2231) \& 3) == 4 ? 2 : 8u/'
try wait-goes-on-under-hdma 's/if (d->param \& 0x80 || d->port > 0x3c)/if (0)/'
try foreign-timer 's/s.reg\[0x10\] \& 0x80 ? 512u/1 ? 512u/'
# only in the fast core
try fast-chip-tiles-end-a-wait '/^static void tile_make/,/^}/s/^\t\tlook(0);$/\t\t;/'
try fast-chip-idle-goes-on-after-a-write 's/^\tif (idle.round) {$/\tif (0) {/'
try fast-chip-idle-one-round-less 's/all = (int32_t)((uint32_t)(n - 1) \/ (uint32_t)idle.round)/all = (int32_t)((uint32_t)n \/ (uint32_t)idle.round)/'
try fast-chip-idle-at-the-branch 's/s1.cpu.pc == idle.at ? 0 : idle.first, all;/0, all;/'
try fast-chip-idle-timer 's/if (idle.round \&\& !s1.dma_left \&\& n < t - idle.round)/if (idle.round)/'
try fast-chip-waits-with-an-interrupt 's/waits_on() \&\& !asks()/waits_on()/'
try fast-chip-waits-with-a-timer 's/return idle.round \&\& !s1.dma_left \&\& !(REG(0x2210) \& 3);/return idle.round != 0;/'
try fast-chip-again 's/REG(0x222a) != 0xff/&/; s/^\t\tagain = 1;$/\t\t;/'
try fast-chip-window 's/case 0x2225: fast_map(0x006000, 0xbf7fff); break;/case 0x2225: break;/'
try fast-chip-window-protection 's/case 0x2228: fast_map(0x006000, 0xbf7fff); fast_map(0x400000, 0x5fffff); break;/case 0x2228: break;/'
try fast-chip-banks 's/^\tfast_map(0xc00000 + (k << 20), 0xcfffff + (k << 20));$/\t;/'
try fast-chip-banks-below 's/^\tfast_map(k, k + 0x1fffff);$/\t;/'
try fast-chip-state 's/^\t\tmemcpy(s1.iram, IRAM, sizeof(s1.iram));$/\t\t;/'
try fast-registers-not-home 's/^\t\traw_get(\&st, \&s1.cpu);$/\t\t;/'
try fast-irq-flag 's/(live ? (int)st.ifl : s1.cpu.p) \& FI/s1.cpu.p \& FI/'
try fast-decimal 's/!st.pcb || st.ifl \& FD || /!st.pcb || /'
try fast-222a 's/st.ifl \& FD || REG(0x222a) != 0xff || looks/st.ifl \& FD || looks/'
try fast-wait-not-looked-for 's/if (p != (c->p \& (FN | FV | FZ | FC)) ||/if (/'
try fast-wait-time 's/idle.first + (int32_t)(2 \* units) + IDLE;/idle.first + (int32_t)(2 * units);/'
try fast-wait-slow-direct-page 's/(length == 2 \&\& c->d \& 0xff ? IDLE : 0)/0/'
try fast-wait-16-bits 's/^\t\tidle.first += (int32_t)(e \& 15);$/\t\t;/'
try fast-move-time 's/(src \& 15) + (dst \& 15) + 12;/(src \& 15) + (dst \& 15) + 8;/'
try fast-move-too-many 's/+ units - 1) \/ units/+ 3 * units) \/ units/'
try fast-move-bank 's/^\tc->db = op\[1\];$/\t;/'
try fast-move-page 's/^\tn = least(n, up ? 8192u - (c->y/\tif (0) n = least(n, up ? 8192u - (c->y/'
try fast-move-end 's/^\t\tc->pc = (uint16_t)(c->pc + 3);$/\t\tc->pc = (uint16_t)(c->pc + 2);/'
try fast-open-bus-pointer 's/return (uint8_t)((a - st.db - st.y) >> 8);/return (uint8_t)((a - st.db) >> 8);/'
try fast-product-without-time 's/none | BYTE;$/none;/'
try fast-product-too-early 's/^\t\tif (a \& 2)$/\t\tif (1)/'
try fast-result-of-the-other-byte 's/none\[to + 1\] = (uint8_t)(s1.sum >> 8);/none[to + 1] = (uint8_t)s1.sum;/'
try fast-page-below-the-protection 's/(at \& 0x3ffff) < 256u << (REG(0x2228) \& 15)/0/'
try fast-pixels-as-bytes 's/return bank \& 0x20 ? 0 : fast_bwram/return fast_bwram/'
try fast-window-of-pixels 's/o == 0x6000 \&\& !(REG(0x2225) \& 0x80) ?/o == 0x6000 ?/'
try fast-stops-one-too-late 's/^\t\tdue = spent;$/\t\t;/'
wait
[ -e "$T/bad" ] && { echo "not all of the $all mistakes were found"; exit 1; }
echo "all $all mistakes were found"

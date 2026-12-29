#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/rare_mutants.sh [WORD]: small mistakes in a copy of chips/; the first part of test/rare.sh must find each of them.
# WORD: only mistakes with this in their name.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
ONLY=${1:-}; P=$(nproc); n=0; all=0
one() {		# NAME FILE SED-COMMAND
	d=$T/$1; mkdir -p "$d/test"
	cp "$HERE"/*.c "$HERE"/*.h "$d"; cp -r "$HERE/chips" "$d"; cp "$HERE/test/rare.c" "$d/test"
	sed -i "$3" "$d/chips/$2"
	if [ "$1" = none ]; then
		NEWCORE=$d OUT=$d PART=host CFLAGS="-O1 -w" sh "$HERE/test/rare.sh" 2 > "$d/log" 2>&1 && return 0
		cat "$d/log"; echo "without a mistake there is one already"; exit 1
	fi
	if cmp -s "$d/chips/$2" "$HERE/chips/$2"; then echo "$1: the mistake was not made"; return 1; fi
	if NEWCORE=$d OUT=$d PART=host CFLAGS="-O1 -w" timeout 60 sh "$HERE/test/rare.sh" 2 > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
	if grep -q "error:" "$d/log"; then echo "$1: does not build"; return 1; fi
	echo "$1: found ($(grep -m 1 "WRONG" "$d/log" | sed 's/^ *WRONG //; s/:[^:]*$//' | cut -c1-90 || true))"
	rm -rf "$d"
}
try() {		# the same; as many at a time as there are processors
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
one none obc1.c ""
try obc1-other-table obc1.c 's/ram\[TABLE\] & 1 ? 0x1800 : 0x1c00), \*high/ram[TABLE] \& 1 ? 0x1c00 : 0x1800), *high/'
try obc1-bits-of-the-neighbour obc1.c 's/at = n % 4 \* 2;/at = (3 - n % 4) * 2;/'
try obc1-whole-byte obc1.c 's/\*high = (uint8_t)((\*high & ~(3u << at)) |/*high = (uint8_t)(/; s/(v & 3u) << at);/((v \& 3u) << at));/'
try obc1-read-is-old obc1.c 's/^\tram\[PORTS + 4\] = .*/\t;/'
try obc1-number-of-256 obc1.c 's/ram\[SPRITE\] & 127, port/ram[SPRITE], port/'
try obc1-memory-in-bank-70 obc1.c 's/^\tif ((a & 0x7fffff) >= 0x700000.*/\tif (0)/'
try obc1-small-memory obc1.c 's/^\t\tcart.sram_size = 0x2000;/\t\t;/; s/^\t\treturn write ? NULL : sn.sram;/\t\treturn sn.sram;/'
try srtc-year-2100-is-a-leap-year clocks.c 's/return !(year ? year % 4 : .*/return !(year % 4);/'
try srtc-year-2000-is-none clocks.c 's/return !(year ? year % 4 : .*/return !(year ? year % 4 : 1);/'
try srtc-days-of-august clocks.c 's/(month + (month > 7))/(month + (month > 8))/'
try srtc-day-of-the-week clocks.c 's/return (uint8_t)((n + 6) % 7);/return (uint8_t)((n + 5) % 7);/'
try srtc-day-of-the-week-in-january clocks.c 's/^\t\tyear--;/\t\t;/'
try srtc-century clocks.c 's/^\t\td\[11\] = .*/\t\t;/'
try srtc-time-changes-while-it-is-read clocks.c 's/^\tv = c->seen\[c->at++\];/\tv = c->now[c->at++];/'
try srtc-twelve-digits clocks.c 's/if (c->at >= 13)/if (c->at >= 12)/'
try srtc-13-does-not-end-it clocks.c 's/if (v == 13)/if (v == 13 \&\& c->phase != READS)/'
try srtc-file-is-behind clocks.c 's/^\tEARLY = 1/\tEARLY = 0/'
try srtc-file-changes-too-often clocks.c 's/^\tif (!--c->left)/\tif (1)/'
try srtc-file-is-not-read clocks.c 's/^\t\tc->now\[i\] = c->kept\[i\] & 15;/\t\t;/'
try srtc-reset-stops-the-time srtc.c 's/^\tCLOCK->until = 0;/\t;/'
try srtc-upper-bits srtc.c 's/(sn.mdr & 0xf0) |/0xf0 |/'
try srtc-state-without-a-check clocks.c 's/return c->at < 16;/return 1;/'
try rtc4513-second-is-lost clocks.c 's/^\t\t\tc->owed = 1;.*/\t\t\t;/'
try rtc4513-held-seconds-count clocks.c 's/if (c->now\[13\] & HOLD)$/if (0)/'
try rtc4513-does-not-stop clocks.c 's/^\tif (c->now\[15\] & (STOP | RESET))$/\tif (c->now[15] \& RESET)/'
try rtc4513-reset-keeps-the-seconds clocks.c '/at == 15 && v & RESET/,/c->rest = 0;/s/c->now\[0\] = 0;/;/'
try rtc4513-reset-bit-stays clocks.c 's/&= (uint8_t)~(TEST | RESET);/\&= (uint8_t)~TEST;/'
try rtc4513-half-a-minute clocks.c 's/(c->now\[1\] & 7) >= 3;/(c->now[1] \& 7) > 3;/'
try rtc4513-noon clocks.c 's/^\t\td\[5\] ^= PM;/\t\t;/'
try rtc4513-new-day-at-noon clocks.c 's/^\t\tif (d\[5\] & PM)/\t\tif (!(d[5] \& PM))/'
try rtc4513-twelve-first clocks.c 's/up(&d\[4\], &d\[5\], 3, 1, 12);/up(\&d[4], \&d[5], 3, 0, 11);/'
try rtc4513-calendar-is-never-off clocks.c 's/^\tif (!(d\[13\] & CALENDAR))/\tif (0)/'
try rtc4513-no-sign-of-a-change clocks.c 's/^\tc->late = CHANGED;/\t;/'
try rtc4513-sign-of-a-change-stays clocks.c 's/^\t\t\tc->late = 0;/\t\t\t;/'
try rtc4513-no-new-file-for-the-same clocks.c 's/^\tif (at > 13 \&\& v == .*/\tif (0)/'
try rtc4513-stopped-file-is-behind clocks.c 's/ || !e_runs(c->now))$/)/'
try rtc4513-asked-often clocks.c 's/ || c->rest + clocks >= SECOND))/))/'
try rtc4513-file-with-nonsense clocks.c 's/^\treturn among(d\[0\], d\[1\] \& 7, 0, 59)/\treturn among(d[0], 0, 0, 9)/'
try rtc4513-new-file-at-the-start clocks.c 's/{ 0, LOST, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 15/{ 0, LOST, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, HOLD, 15/'
try srtc-file-with-nonsense clocks.c 's/^\treturn among(d\[0\], d\[1\], 0, 59)/\treturn among(d[0], 0, 0, 9)/'
try srtc-reset-in-the-middle srtc.c 's/^\t\tsrtc_write(CLOCK, 13);/\t\t;/'
try rtc4513-lost-cannot-be-taken-back clocks.c 's/v = (uint8_t)((v & 7) | (v & c->now\[1\] & LOST));/v = (uint8_t)((v \& 7) | (c->now[1] \& LOST));/'
try rtc4513-flag-stays clocks.c 's/< PART \/ 2;/< SECOND;/'
try rtc4513-flag-does-not-wait clocks.c 's/^\t\treturn c->flag;/\t\treturn c->flag \&\& c->rest < PART;/'
try rtc4513-flag-is-not-taken-back-by-reading clocks.c '/v | (irq_f(c)/,/^\t}/s/c->flag = 0;/;/'
try rtc4513-mask clocks.c 's/^\tif (e & MASK)/\tif (0)/'
try rtc4513-every-minute clocks.c 's/(often > 1 && d\[0\] |/(often > 2 \&\& d[0] |/'
try rtc4513-every-hour clocks.c 's/(often > 2 && d\[2\] |/(often > 3 \&\& d[2] |/'
try rtc4513-file-changes-with-hold clocks.c 's/^\tif (v & ADJUST || (was ^ v) .*/\tif (1)/'
try rtc4513-hold-in-the-file clocks.c 's/^\tc->kept\[13\] &= .*/\t;/'
try sdd1-state sdd1.c 's/s == 24 || s == 32 ? 24 : s + 1/s == 23 || s == 24 || s == 32 ? 24 : s + 1/; s/!s ? 25 : s == 23 ||/!s ? 25 : s == 22 ? 24 :/'
try sdd1-first-wrong-guess sdd1.c 's/{ 1, 2, 4, 8, 12, 16, 18, 22 }/{ 1, 2, 4, 8, 12, 16, 18, 21 }/'
try sdd1-usual-bit-changes sdd1.c 's/(s < 2 ? !usual : usual)/(s < 1 ? !usual : usual)/'
try sdd1-row-length sdd1.c 's/s < 17 ? (s - 1) \/ 4 : (s - 9) \/ 2)/s < 17 ? (s - 1) \/ 4 : s < 19 ? 3 : (s - 9) \/ 2)/'
try sdd1-place sdd1.c 's/far\[4\] = { 0x380, 0x300, 0x180, 0x300 }/far[4] = { 0x380, 0x300, 0x300, 0x300 }/'
try sdd1-one-plane-kind sdd1.c 's/planes\[4\] = { 2, 8, 4, 0 }/planes[4] = { 2, 4, 8, 0 }/'
try sdd1-both-planes-learn-together sdd1.c 's/b = bit(&r, u.place\[1\]/b = bit(\&r, u.place[0]/'
try sdd1-tile-of-16-rows sdd1.c 's/if (++u.line == 8)/if (++u.line == 16)/'
try sdd1-odd-byte-is-lost sdd1.c 's/^\t\t\tu.waits = 1;/\t\t\t;/'
try sdd1-one-bit-is-enough sdd1.c 's/if (!(REG\[0\] & 1 << channel) ||/if (/'
try sdd1-other-bit-is-enough sdd1.c 's/if (!(REG\[1\] & sn.dma_on & 1 << channel))/if (!(sn.dma_on \& 1 << channel))/'
try sdd1-hdma-too sdd1.c 's/if (!(REG\[1\] & sn.dma_on & 1 << channel))/if (!(REG[1] \& 1 << channel))/'
try sdd1-wram-too sdd1.c 's/ || (a < 0xc00000 && (a & 0x408000) != 0x8000))/)/'
try sdd1-4801-stays sdd1.c 's/^\t\tREG\[1\] &= .*/\t\t;/'
try sdd1-no-new-start sdd1.c 's/^\tif (!u.on || u.channel != channel.*/\tif (!u.on) {/; s/^\tu.on = u.count != 0;/\t;/; s/^\t\tu.on = 0;$/\t\t;/'
try sdd1-counting-down sdd1.c 's/d->param & 0x10 ? a - n : a + n/a + n/'
try sdd1-fixed-address sdd1.c 's/d->param & 8 ? a : d->param/d->param/'
try sdd1-the-rom-is-in-order sdd1.c 's/^\tu.address = rom_at(address);/\tu.address = address \& 0x3fffff;/'
try sdd1-pieces-of-8-kib sdd1.c 's/^\tu.address = (u.address | 0x1fff) + 1;/\tu.address = (u.address | 0x1fff) + 0x2001;/'
try sdd1-map-is-not-told sdd1.c 's/^\t\tsnes_map_part(.*/\t\t;/'
try sdd1-the-neighbour-window sdd1.c 's/REG\[4 + (a >> 20 & 3)\]/REG[4 + (a >> 20 \& 2)]/'
try sdd1-no-memory-at-6000 sdd1.c 's/^\t\treturn sn.sram;/\t\treturn AS_USUAL;/'
try spc7110-table spc7110.c 's/S(60, 50, 52)/S(60, 50, 43)/'
try spc7110-usual-bit-changes spc7110.c 's/(part > 80)/(part > 87)/g'
try spc7110-mode-1-takes-the-last-dot spc7110.c 's/a = dots >> 2 & 3/a = dots \& 3/'
try spc7110-colours spc7110.c 's/^\tif (c != a && c != b && !--place)/\tif (c != a \&\& !--place)/'
try spc7110-alike spc7110.c 's/a == c ? 3 : 4/4/'
try spc7110-planes-3-and-4 spc7110.c 's/c->later\[n + 1\] = .*/c->later[n] = (uint8_t)(planes >> 24);/'
try spc7110-mode-2-last-place spc7110.c 's/k < 13 ? 25 : 27/k < 13 ? 26 : 27/'
try spc7110-left-out-bytes spc7110.c 's/^\t\tout <<= c->mode;/\t\t;/'
try spc7110-directory spc7110.c 's/4u \* c->reg\[0x04\]/4u * (c->reg[0x04] \& 127)/'
try spc7110-smaller-cartridge spc7110.c 's/^\t\tsize -= PROGRAM;/\t\t;/'
try spc7110-data-of-a-smaller-cartridge spc7110.c 's/(a < size ? a : a % size)/(a < size ? a : 0)/'
try spc7110-bank-58 spc7110.c 's/(a & 0xf70000) == 0x500000/(a \& 0xff0000) == 0x500000/'
try spc7110-bank-51 spc7110.c 's/(a & 0xf70000) == 0x500000/(a \& 0xf00000) == 0x500000/'
try spc7110-mode-3 spc7110.c 's/^\tif (c->mode > 2)/\tif (0)/'
try spc7110-status-stays spc7110.c 's/^\t\tc->ready ^= 1;/\t\t;/'
try spc7110-481a-without-sign spc7110.c 's/data(three(c, 0x11) + offset(c));/data(three(c, 0x11) + word(c, 0x14));/'
try spc7110-division-by-0-with-sign spc7110.c 's/if (c->reg\[0x2e\] & 1 && b) {/if (c->reg[0x2e] \& 1 \&\& !b) { q = ~0u;\n\t} else if (c->reg[0x2e] \& 1) {/'
try spc7110-counter spc7110.c 's/^\tput(c, 0x09, word(c, 0x09) - 1, 2);/\t;/'
try spc7110-status spc7110.c 's/c->active && c->ready ? 0x80 : 0/0/'
try spc7110-bank-50 spc7110.c 's/(a & 0xf70000) == 0x500000/a == 0x500000/'
try spc7110-step-has-a-sign spc7110.c 's/c->steps & STEP ? wide(word(c, 0x16), c->steps & STEP_SIGNED)/c->steps \& STEP ? wide(word(c, 0x16), 1)/'
try spc7110-offset-has-no-sign spc7110.c 's/wide(word(c, 0x14), c->steps & OFFSET_SIGNED)/wide(word(c, 0x14), 0)/'
try spc7110-offset-counts-too spc7110.c 's/^\tif (c->steps & STEP_OFFSET)/\tif (0)/'
try spc7110-481a-adds-always spc7110.c 's/if ((c->steps & ADD) == ADD_AFTER)/if (1)/'
try spc7110-481a-adds-never spc7110.c 's/if ((c->steps & ADD) == ADD_AFTER)/if (0)/'
try spc7110-4814-adds-16-bits spc7110.c 's/if (add == ADD_8)/if (0)/; s/else if (add == ADD_16)/else if (add)/'
try spc7110-4818-at-once spc7110.c 's/^\t\tc->wants = 1;/\t\tc->steps = v;/'
try spc7110-data-begins-at-0 spc7110.c 's/return cart.rom\[PROGRAM + (a/return cart.rom[(a/'
try spc7110-multiply-without-sign spc7110.c 's/c->reg\[0x2e\] & 1 ? (uint32_t)((int32_t)/0 ? (uint32_t)((int32_t)/'
try spc7110-rest-without-sign spc7110.c 's/r = a >> 31 ? 0 - p % by : p % by;/r = p % by;/'
try spc7110-rest-by-0 spc7110.c 's/q = 0, r = a;/q = 0, r = 0;/'
try spc7110-482e-clears-nothing spc7110.c 's/^\t\tmemset(c->reg + 0x20, 0, 14);/\t\t;/'
try spc7110-bank-10-is-data spc7110.c 's/^\t\t\twindow = 0;/\t\t\t;/'
try spc7110-window spc7110.c 's/& 7u) << 20;/\& 3u) << 20;/; s/PROGRAM : 0) + at % size/0 : 0) + at % size/'
try spc7110-upper-halves-are-not-told spc7110.c 's/^\t\t\tif (i > 0x31)/\t\t\tif (0)/'
try spc7110-window-is-not-told spc7110.c 's/^\t\t\tsnes_map_part(0xc00000 + part, .*/\t\t\t;/'
try spc7110-memory-is-always-there spc7110.c 's/cart.sram_size && C->reg\[0x30\] & 0x80/cart.sram_size/'
try spc7110-memory-only-in-bank-00 spc7110.c 's/map_part(0, 0x3f, /map_part(0, 0, /'
try spc7110-not-from-bank-80-on spc7110.c 's/^\t\tsnes_map_part((first | 0x80).*/\t\t;/'
try spc7110-windows-after-power-on spc7110.c 's/^\tc->reg\[0x32\] = 1;/\t;/'
try spc7110-clock-stays-chosen spc7110.c 's/^\t\trtc4513_select(&c->rtc, 0);/\t\t;/'
try spc7110-reset-stops-the-time spc7110.c 's/^\tc->rtc.until = 0;/\t;/'
try spc7110-clock-in-each-cartridge spc7110.c 's/^\tcart.no_clock = .*/\t;/'
try spc7110-state-colours spc7110.c 's/^\treturn colours == .*/\treturn c->range >= 127 \&\& c->have > 24 \&\& c->have <= 32 \&\& c->n < 32;/'
try spc7110-state-places spc7110.c 's/^\t\tif (c->place\[i\] >= 2 \* 53)/\t\tif (c->place[i] > 2 * 53)/'
try spc7110-state-numbers spc7110.c 's/ && c->range >= 127 .*/;/'
wait
[ ! -e "$T/bad" ] || { echo "NOT all of the $all mistakes were found"; exit 1; }
echo "all $all mistakes were found"

#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/fx_mutants.sh [WORD]: small mistakes in a copy of the Super FX; test/fx.sh must find each of them.  fxs-...: in the
# simple version and what both have (chips/fx.c), fxf-...: in the fast one (chips/fx_fast.h), fxm-...: in its loop in
# assembly (chips/fx_mips.S; these need qemu).  WORD: only mistakes with this in their name.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
ONLY=${1:-}; P=$(nproc); n=0; all=0
mkdir -p "$T/src/chips" "$T/src/test"		# so that the files may change in the meantime
cp "$HERE"/*.h "$T/src"; cp "$HERE"/chips/fx* "$T/src/chips"; cp "$HERE"/test/fx.c "$T/src/test"
one() {		# NAME FILE SED-COMMAND
	d=$T/$1; cp -r "$T/src" "$d"
	sed -i "$3" "$d/chips/$2"
	if cmp -s "$d/chips/$2" "$T/src/chips/$2"; then echo "$1: the mistake was not made"; return 1; fi
	case $1 in fxm-*) part=mips many=${MIPS_MANY:-1500} ;; *) part=host many=${MANY:-3000} ;; esac
	if NEWCORE=$d OUT=$d JOBS=1 PART=$part WERROR= timeout 200 sh "$HERE/test/fx.sh" "$many" > "$d/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
	what=$(grep -m 1 "WRONG\|the two versions differ\|, fast [0-9]\|ERROR\|runtime error\|Segmentation" "$d/log" "$d"/fx/log.* -h | head -1 | cut -c1-110) || true
	if [ -z "$what" ] && grep -q "does not build" "$d/log"; then echo "$1: does not build"; return 1; fi
	echo "$1: found (${what:-it does not end})"
	rm -rf "$d"
}
try() {		# the same; as many at a time as there are processors
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
S=fx.c
try fxs-line-of-15 $S 's/(outside ? fx.paid : 16) \* (a_byte() - 1)/(outside ? fx.paid : 15) * (a_byte() - 1)/'
try fxs-four-cycles-at-21-mhz $S 's/fx.clsr \& 1 ? 5 : 3/fx.clsr \& 1 ? 4 : 3/'
try fxs-nothing-is-given-back $S 's/^		give_back();$/		;/'
try fxs-code-does-not-wait-for-the-rom $S 's/^	if (outside)			\/\* the next.*/	if (0)/'
try fxs-words-at-odd-places $S 's/\*ram(bank | (a ^ 1u)) = /*ram(bank | (a + 1u)) = /'
try fxs-load-is-not-the-last-place $S '/^static uint16_t load/,/^}/s/^	fx.last = a;$/	;/'
try fxs-store-is-never-busy $S 's/^	ram_free = now + a_byte() \* (word ? 2 : 1);/	ram_free = now;/'
try fxs-160-dots-as-128 $S 's/case 4: tile = (x >> 3) \* 20/case 4: tile = (x >> 3) * 16/'
try fxs-sprites-in-one-screen $S 's/tile = (y >> 7) << 9 | (x >> 7) << 8/tile = (y >> 7) << 8 | (x >> 7) << 8/'
try fxs-row-with-gaps-is-not-read $S 's/(fx.drawn == 255 ? 1 : 2)/1/'
try fxs-dots-stay-for-ever $S 's/^	fx.dots\[0\] = fx.dots\[1\] = 0;$/	;/'
try fxs-dither-in-256-colours $S 's/fx.por \& DITHER \&\& n != 8/fx.por \& DITHER/'
try fxs-frozen-colour-is-clear $S 's/n == 4 || fx.por \& FREEZE ? 15/n == 4 ? 15/'
try fxs-high-half $S 's/(v \& 0xf0) | v >> 4/(v \& 0xf0) | (v \& 15)/'
try fxs-bge-is-blt $S 's/^	case 0x06: return fx.sign == fx.over;/	case 0x06: return fx.sign != fx.over;/'
try fxs-overflow $S 's/(~(a ^ b) \& (a ^ v)) >> 15/((a ^ b) \& (a ^ v)) >> 15/'
try fxs-cmp-writes $S 's/, alt != 3);/, 1);/'
try fxs-branch-ends-a-prefix $S 's/^			prefix = 1;			\/\* the only.*/			;/'
try fxs-cache-always-empties $S 's/^			if (fx.cbr != (fx.r\[15\] \& 0xfff0)) {/			{/'
try fxs-carry-of-rol $S 's/^			fx.carry = s >> 15;/			fx.carry = s >> 7 \& 1;/'
try fxs-ldb-is-one-shorter $S 's/^			now += alt \& 1;/			;/'
try fxs-lm-is-one-shorter $S 's/^			now++;$/			;/'
try fxs-merge-asks-for-less $S 's/(v \& 0xe0e0) != 0/(v \& 0xe0c0) != 0/'
try fxs-multiplication-is-always-fast $S 's/^		if (!(fx.cfgr \& 0x20))$/		if (0)/'
try fxs-umult-with-a-sign $S 's/(uint16_t)((s \& 255) \* (v \& 255))/(uint16_t)((s \& 255) * (int8_t)v)/'
try fxs-link-one-further $S 's/(fx.r\[15\] + n);$/(fx.r[15] + n + 1);/'
try fxs-div2-of-minus-one $S 's/alt \& 1 \&\& s == 0xffff ? 0 : //'
try fxs-lmult-forgets-r4 $S 's/^				fx.r\[4\] = (uint16_t)p;/				;/'
try fxs-lob-sign-of-the-word $S 's/fx.sign = s >> 7 \& 1;/fx.sign = s >> 15;/'
try fxs-moves-overflow $S 's/fx.over = v >> 7 \& 1;/fx.over = v >> 15;/'
try fxs-ramb-does-not-wait $S 's/^			now = later(now, ram_free);$/			;/'
try fxs-romb-does-not-wait $S 's/^			now = later(now, rom_free);$/			;/'
try fxs-getbh-is-getbl $S 's/v << 8 | (s \& 255)/v | (s \& 0xff00)/'
try fxs-cached-code-needs-the-rom $S 's/^		if (!inside(a) || !(fx.lines.*/		if (1)/'
try fxs-interrupt-is-not-masked $S 's/fx.irq \&\& !(fx.cfgr \& 0x80)/fx.irq/'
try fxs-3031-does-not-clear $S 's/^		fx.irq = 0;$/		;/'
try fxs-stop-one-clock-late $S 's/(int32_t)(until - fx.clock) >= 0)/(int32_t)(until - fx.clock) > 0)/'
try fxs-memories-stay-in-the-map $S 's/^		snes_map_view(closed() \/ RAN);/		;/'
try fxs-other-vectors $S 's/(a \& 15) == 10 ? 8/(a \& 15) == 10 ? 12/'
try fxs-ports-while-it-runs $S 's/^	if (fx.go \&\& (o < 0x30/	if (0 \&\& (o < 0x30/'
try fxs-register-at-its-lower-byte $S 's/^			fx.latch = v;$/			fx.latch = v; fx.r[o >> 1] = v;/'
try fxs-3030-leaves-the-cache $S '/^	case 0x30:$/,/break/s/;/;/; s/^		cache_at(0);$/		;/'
try fxs-memory-back-at-once $S 's/^		fx.clock += fx.ahead;/		;/'
try fxs-given-up-and-goes-on $S 's/^		fx.ended = fx.waiting = 0;.*/		;/'
try fxs-far-past-the-line $S 's/^	if (!fx.taken)$/	if (1)/'
try fxs-silent-too-long $S 's/^	return !fx.go || fx.waiting || until > (int32_t)clocks ? clocks/	return 1 ? clocks/'
try fxs-silent-with-3031 $S 's/ || (o == 0x31 \&\& these->is \& 0x80))/)/'
try fxs-ram-of-star-fox-2 $S 's/memcmp(h, "STAR FOX 2", 10) ? 0x8000 : 0x10000/0x8000/'
try fxs-any-state $S 's/ \&\& s->rom_busy < 1000//'
try fxs-pages-of-the-ram $S 's/return ram((bank \& 1) << 16 | o)/return ram(o)/'
F=fx_fast.h
try fxf-an-old-line $F 's/^	memset(x.line, 0, sizeof(x.line));$/	;/'
try fxf-an-old-pair $F 's/^	x.epoch += 8;/	;/'
try fxf-written-cache-is-as-usual $F 's/^	x.strange = 1;$/	;/'
try fxf-pair-of-another-kind $F 's/x.both\[i\].key != key || x.both\[i\].tag != tag/x.both[i].key != key || (x.both[i].tag ^ tag) > 7/'
try fxf-bank-goes-on-in-the-next $F 's/ \&\& (from \& 0x7ff0) != 0x7ff0) {/) {/'
try fxf-prefix-of-inc-stays $F '/if (x4 < 15) {/,/what = op/s/goto nothing;/;/'
try fxf-r15-is-old $F 's/source = from == 15 || x4 == 15;.*/source = 0;/'
try fxf-number-of-r15 $F 's/^		source = 0;			\/\* that is a number.*/		source = 1;/; s/(what == DO_addi || /(/'
try fxf-one-byte-less-is-given-back $F '/^static int jump/,/^}/s/(15 - (a \& 15)) \* MORE/(14 - (a \& 15)) * MORE/'
try fxf-line-before-stays-short $F 's/^		x.line\[last\] = made_at.*/		;/'
try fxf-line-is-always-followed $F 's/n < 31 \&\& is_there(a + 16) ? m->full : m->e/m->full/'
try fxf-line-does-not-wait $F '/^static void line_at/,/^}/s/^		WAIT(x.rom_at);/		;/'
try fxf-clear-one-too-many $F 's/most > fx.r\[12\] - 2u ? fx.r\[12\] - 2u : most/most > fx.r[12] - 1u ? fx.r[12] - 1u : most/'
try fxf-clear-ends-too-early $F 's/x.ram_at - 2 \* x.m + 3 \* U)/x.ram_at - 2 * x.m + 2 * U)/'
try fxf-clear-past-the-slice $F 's/i = clear(is->b \/ 2, first, -8 \* U, 2 \* x.m);/i = clear(is->b \/ 2, first, 800 * U, 2 * x.m);/'
try fxf-clear-forgets-the-place $F 's/^	fx.last = (uint16_t)(a - 2);/	;/'
try fxf-pair-that-is-not-there $F 's/n < LONGEST_ONE \&\& is_there(a); a++/n < LONGEST_ONE; a++/'
try fxf-dots-of-sprites $F 's/fx.por \& OBJ || (fx.scmr \& HEIGHT) == HEIGHT ? 0/(fx.scmr \& HEIGHT) == HEIGHT ? 0/'
try fxf-paid-is-forgotten $F 's/^		x.paid = !x.near .*/		x.paid = 0;/'
try fxf-r14-behind-a-jump $F '/^static int land/,/^}/s/^	ask();/	;/'
try fxf-slice-ends-behind-a-jump $F 's/^	if (TIME + (int32_t)n \* U >= 0)	.*/	if (0)/'
try fxf-state-with-a-prefix $F 's/^	return fx.from | fx.to | fx.alt | fx.with || /	return /'
try fxf-state-in-an-odd-place $F 's/ || fx.pipe != there(fx.at) ||/ ||/'
try fxf-mode-change-keeps-the-dots $F 's/^		if ((fx.por ^ R(is->a)) \& OBJ \&\& fx.drawn)/		if (0)/'
try fxf-cmode-is-not-seen $F '/case DO_cmode:/,/return 0;/s/^		pixels();/		;/'
try fxf-ramb-is-not-seen $F '/case DO_ramb:/,/return 0;/s/^		x.mem = .*/		;/'
try fxf-crosses-into-the-cache $F 's/^	if (!usual_)//; s/(!x.near \&\& near) || //'
try fxf-jump-to-the-next $F 's/^	if (!x.near \&\& x.to == ((a + 1) \& 0xffff)) {.*/	if (0) {/'
try fxf-loop-from-zero $F 's/^		if (fx.r\[12\] != 1)$/		if (fx.r[12] > 1)/'
try fxf-merge-zero $F 's/v \& 0x8080 ? 0x20000 : !(v \& 0xf0f0)/v \& 0x8080 ? 0x8000 : !(v \& 0xf0f0)/'
if [ -x "${QEMU:-$HERE/../../build/in/qemu-pr/inst/bin/qemu-mipsel}" ]; then
M=fx_mips.S
try fxm-carry-of-a-sum $M 's/^	srl	CY, VR, 16$/	srl	CY, VR, 15/'
try fxm-no-carry-in $M 's/^	addu	VR, VR, CY$/	nop/'
try fxm-overflow-of-the-sum-only $M '/^.Ldo_bvs:/,/taken_if/s/^	and	AT, AT, T1$/	nop/'
try fxm-stores-do-not-wait $M '/^.Lstore:/,/^.Lstore_odd/s/^	until	RAM_AT$//'
try fxm-line-of-12-bytes $M 's/^	sw	BIAS, FX_CACHE + 12(T4)$/	nop/'
try fxm-16-bytes-too-dear $M '/^.Lfill:/,/^.Lfilled:/s/^	addiu	END, END, 16 \* U$/	nop/'
try fxm-one-byte-less-is-given-back $M 's/^	xori	T3, T3, 15			.*/	xori	T3, T3, 14/'
try fxm-an-old-pair $M 's/^	bne	T5, AT, \\else$/	bne	T5, T5, \\else/'
try fxm-another-row $M 's/^	beq	T3, T4, .Lplot_here$/	b	.Lplot_here/'
try fxm-row-without-its-gaps $M '/^.Lrow_part:/,/row_part 0/s/^	nor	T5, T5, \$0$/	move	T5, $0/'
try fxm-sprites-in-one-screen $M '/^.Lrow_obj:/,/^.Lplot_nothing/s/^	sll	T1, T1, 9$/	sll	T1, T1, 8/'
try fxm-other-colour-of-the-pairs $M 's/^	movn	T2, T4, T3			.*/	movz	T2, T4, T3/'
try fxm-colour-zero-is-drawn $M 's/^	ori	T3, T2, 256$/	ori	T3, T2, 257/'
try fxm-word-at-an-odd-place $M 's/^	 sb	T0, -1(T2)$/	 sb	T0, 1(T2)/'
try fxm-ldb-one-cycle-short $M '/^.Ldo_ldb:/,/^\/\*/s/^	addiu	END, END, -U$/	nop/'
try fxm-rom-byte-is-for-nothing $M '/^.Lask:/,/next/s/^	subu	END, END, T1$/	nop/'
try fxm-buffer-does-not-wait $M '/^.Ldo_getb:/,/^.Ldo_getbs:/s/^	until	ROM_AT$//'
try fxm-getbs-without-a-sign $M '/^.Ldo_getbs:/,/next/s/^	lb	T0, FX_BUFFER(FX)$/	lbu	T0, FX_BUFFER(FX)/'
try fxm-crossing-is-for-nothing $M '/^.Lcross_far:/,/^.Lcross_c:/s/^	subu	END, END, T3$/	nop/'
try fxm-the-last-loop-leaves-r12 $M '/^.Lloop_over:/,/^.Lloop_c:/s/^	sh	\$0, 2 \* 12(FX)$/	nop/'
try fxm-multiplication-is-always-fast $M '/^.macro times/,/^.endm/s/^	andi	T3, T3, 0x20 .*/	li	T3, 0x20/'
try fxm-fraction-is-always-slow $M '/^.Lfraction:/,/result/s/^	andi	T3, T3, 0x20 .*/	li	T3, 0/'
try fxm-what-is-real-in-a-crossing $M '/^.macro real/,/^.endm/s/^	addu	T1, T1, T2$/	nop/'
try fxm-r14-at-another-time $M '/^.Ldo_asked:/,/b	.Lask/s/^	addu	END, END, T0$/	nop/'
try fxm-romb-of-256-banks $M '/^.Ldo_romb:/,/next/s/^	andi	T0, T0, 0x7f$/	andi	T0, T0, 0x3f/'
try fxm-getc-as-it-is $M '/^.Ldo_getc:/,/^.Ldo_color:/s/^	andi	T0, T0, 4 | 8$/	andi	T0, T0, 8/'
try fxm-line-before-stays-short $M '/^.Lfilled_e:/,/^.Lfill_c:/s/^	 sw	T4, X_LINE(T8)$/	 nop/'
try fxm-line-31-goes-on $M 's/^	sltiu	AT, T3, 31 \* 16$/	li	AT, 1/'
try fxm-slice-ends-behind-a-jump $M '/^.macro jump_to/,/^.endm/s/^	bgez	AT, \\else$/	bltz	$0, \\else/'
try fxm-bytes-behind-the-cache $M '/^.Lenter:/,/^.Lgo_to:/s/^	andi	T0, T0, 0xfe00$/	andi	T0, T0, 0xfc00/'
try fxm-div2-of-minus-one $M 's/^	movz	RES, \$0, T0			.*/	nop/'
try fxm-merge-carry $M 's/^	andi	CY, T3, 0xe0$/	andi	CY, T3, 0xc0/'
try fxm-ror-loses-the-carry $M 's/^	ins	RES, CY, 15, 1$/	nop/'
else echo "mistakes in the assembly: skipped, no qemu"; fi
wait
if [ -e "$T/bad" ]; then echo "mutants of the Super FX: not all of $all were found"; exit 1; fi
echo "mutants of the Super FX: all $all found"

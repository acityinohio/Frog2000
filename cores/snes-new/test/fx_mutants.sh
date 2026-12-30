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
run() {		# DIR NAME: test/fx.sh with the copy in DIR
	case $2 in fxm-*) part=mips many=${MIPS_MANY:-1500} ;; *) part=host many=${MANY:-3000} ;; esac
	NEWCORE=$1 OUT=$1 JOBS=${3:-1} PART=$part WERROR= timeout ${4:-400} sh "$HERE/test/fx.sh" "$many" > "$1/log" 2>&1
}
one() {		# NAME FILE SED-COMMAND
	d=$T/$1; cp -r "$T/src" "$d"
	sed -i "$3" "$d/chips/$2"
	if cmp -s "$d/chips/$2" "$T/src/chips/$2"; then echo "$1: the mistake was not made"; return 1; fi
	how=0; run "$d" "$1" || how=$?
	if [ $how = 0 ]; then echo "$1: NOT FOUND"; return 1; fi
	what=$(grep -m 1 "WRONG\|the two versions differ\|, fast [0-9]\|ERROR\|runtime error\|Segmentation" "$d/log" "$d"/fx/log.* -h | head -1 | cut -c1-110) || true
	if [ $how = 124 ]; then echo "$1: took too long, so nothing was found"; return 1; fi
	if [ -z "$what" ]; then echo "$1: it was not the mistake that was found:"; tail -n 3 "$d/log"; return 1; fi
	echo "$1: found ($what)"
	rm -rf "$d"
}
try() {		# the same; as many at a time as there are processors
	case $1 in *"$ONLY"*) ;; *) return 0 ;; esac
	{ one "$@" || touch "$T/bad"; } &
	all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$P" ]; then wait; n=0; fi
}
QEMU=${QEMU:-$HERE/../../build/in/qemu-pr/inst/bin/qemu-mipsel}
for part in fxs-none fxm-none; do		# without a mistake nothing may be found
	case $part in fxm-*) [ -x "$QEMU" ] || continue ;; esac
	run "$T/src" $part "$P" 900 || { cat "$T/src/log"; echo "the Super FX without a mistake: test/fx.sh does not pass, so it can find none"; exit 1; }
	rm -rf "$T/src/fx" "$T/src/log"
done
S=fx.c
try fxs-line-of-15 $S 's/^		fx.paid = (uint8_t)(16 - place);/		fx.paid = (uint8_t)(15 - place);/'
try fxs-line-without-its-beginning $S 's/^			now += (int32_t)place \* a_byte();.*/			;/'
try fxs-rest-of-the-line-is-for-nothing $S 's/^		now += fx.paid;			.*/		;/'
try fxs-rest-from-outside-comes-all-the-same $S '/^static void leave/,/^}/s/^		now -= early();/		now += fx.paid;/'
try fxs-line-is-there-too-late $S 's/^				fx.cache\[line << 4 | k\] = code(.*/				;/'
try fxs-four-cycles-at-21-mhz $S 's/fx.clsr \& 1 ? 5 : 3/fx.clsr \& 1 ? 4 : 3/'
try fxs-stop-gives-nothing-back $S '/STOP \*\//,/CACHE \*\//s/^			give_back();$/			;/'
try fxs-cache-gives-nothing-back $S 's/^				give_back();$/				;/'
try fxs-code-does-not-wait-for-the-rom $S 's/^		hold(in_ram() ? ram_free : rom_free);/		;/'
try fxs-code-does-not-wait-for-r14 $S 's/^	if (fx.paid \&\& !in_ram()).*/	if (0)/'
try fxs-code-in-the-ram-does-not-wait $S 's/^	if (fx.paid \&\& in_ram())/	if (0)/'
try fxs-memories-are-free-too-soon $S 's/^static int32_t so_far(void) { return now - early(); }/static int32_t so_far(void) { return now; }/'
try fxs-words-at-odd-places $S 's/\*ram(bank | (a ^ 1u)) = /*ram(bank | (a + 1u)) = /'
try fxs-load-is-not-the-last-place $S '/^static uint16_t load/,/^}/s/^	fx.last = a;$/	;/'
try fxs-store-is-never-busy $S 's/^	ram_free = so_far() + cycles;/	ram_free = so_far();/'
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
try fxs-lm-is-one-shorter $S '/\/\* LM \*\//,/set(n, v)/s/^			now++;$/			;/'
try fxs-lms-is-one-shorter $S '/\/\* LMS \*\//,/set(n, v)/s/^			now++;$/			;/'
try fxs-ljmp-asks-for-its-byte-again $S 's/^				fx.late = 1;/				;/'
try fxs-ljmp-leaves-nothing-behind $S '/JMP LJMP/,/fx.late = 1/s/^				leave();/				;/'
try fxs-cmode-leaves-the-dots $S 's/^			if ((fx.por ^ s) \& OBJ)$/			if (0)/'
try fxs-merge-asks-for-less $S 's/(v \& 0xe0e0) != 0/(v \& 0xe0c0) != 0/'
try fxs-multiplication-is-always-fast $S 's/^		if (!(fx.cfgr \& 0x20))$/		if (0)/'
try fxs-umult-with-a-sign $S 's/(uint16_t)((s \& 255) \* (v \& 255))/(uint16_t)((s \& 255) * (int8_t)v)/'
try fxs-link-one-further $S 's/(fx.r\[15\] + n);$/(fx.r[15] + n + 1);/'
try fxs-div2-of-minus-one $S 's/alt \& 1 \&\& s == 0xffff ? 0 : //'
try fxs-lmult-forgets-r4 $S 's/^				fx.r\[4\] = (uint16_t)p;/				;/'
try fxs-lob-sign-of-the-word $S 's/fx.sign = s >> 7 \& 1;/fx.sign = s >> 15;/'
try fxs-moves-overflow $S 's/fx.over = v >> 7 \& 1;/fx.over = v >> 15;/'
try fxs-ramb-does-not-wait $S 's/^			hold(ram_free);$/			;/'
try fxs-romb-does-not-wait $S 's/^			hold(rom_free);$/			;/'
try fxs-getbh-is-getbl $S 's/v << 8 | (s \& 255)/v | (s \& 0xff00)/'
try fxs-cached-code-needs-the-rom $S 's/^		if (i ? i < fx.paid || !is_there(a) : .*/		if (1)/'
try fxs-stop-is-one-byte $S 's/(!op || (op >> 4 == 0 \&\& n >= 5)/((op >> 4 == 0 \&\& n >= 5)/'
try fxs-cmode-needs-no-ram $S 's/^	    (op == 0x4e \&\& fx.alt \& 1 \&\& fx.drawn.*/	    0)/'
try fxs-r14-of-long-ago $S 's/(ahead + fx.rom_busy \* a_cycle > 0 ? RON : 0)/RON/'
try fxs-store-of-long-ago $S 's/(ahead + fx.ram_busy \* a_cycle > 0 ? RAN : 0)/RAN/'
try fxs-waiting-chip-has-no-clock $S 's/^		fx.clock = until;		.*/		;/'
try fxs-work-of-the-waiting-is-in-the-future $S 's/^	int32_t ahead = fx.ahead ? (int32_t)fx.ahead : /	int32_t ahead = /'
try fxs-waits-for-one-memory-and-keeps-the-other $S 's/^	if (used() \& ~scmr) {/	if (used() \& ~scmr \&\& (fx.ahead || !fx.waiting)) {/'
try fxs-waits-from-now-on $S 's/^	if (used() \& ~scmr) {/	if (fx.waiting ? fx.ahead || blocked() : used() \& ~scmr) {/'
try fxs-byte-of-before-the-program $S 's/^		fx.pipe = there(fx.at);			.*/		;/'
try fxs-stops-in-a-line-that-is-not-there $S 's/(inside(fx.at) ? !fx.lines : !(fx.at \& 15))/(!inside(fx.at) \&\& !(fx.at \& 15))/'
try fxs-end-anywhere-in-the-cache $S 's/ANYWHERE = 32768/ANYWHERE = 8192/'
try fxs-no-end-without-a-jump $S 's/ || now >= cycles + ANYWHERE))$/))/'
try fxs-interrupt-is-not-masked $S 's/fx.irq \&\& !(fx.cfgr \& 0x80)/fx.irq/'
try fxs-3031-does-not-clear $S 's/^		fx.irq = 0;$/		;/'
try fxs-stop-one-clock-late $S 's/(int32_t)(until - fx.clock) >= 0)/(int32_t)(until - fx.clock) > 0)/'
try fxs-stop-in-this-cycle-is-not-read $S '/^static int read/,/^}/s/^	run(sn.clock);.*/	;/'
try fxs-stop-in-this-cycle-is-not-written $S '/^static void write/,/^}/s/^	run(sn.clock);.*/	;/'
try fxs-memories-stay-in-the-map $S 's/^		snes_map_view(closed() \/ RAN);/		;/'
try fxs-other-vectors $S 's/(a \& 15) == 10 ? 8/(a \& 15) == 10 ? 12/'
try fxs-ports-while-it-runs $S 's/^	if (fx.go \&\& (o < 0x30/	if (0 \&\& (o < 0x30/'
try fxs-register-at-its-lower-byte $S 's/^			fx.latch = v;$/			fx.latch = v; fx.r[o >> 1] = v;/'
try fxs-3030-leaves-the-cache $S '/^	case 0x30:$/,/break/s/;/;/; s/^		cache_at(0);$/		;/'
try fxs-memory-back-at-once $S 's/^		fx.clock += fx.ahead;/		;/'
try fxs-given-up-and-goes-on $S 's/^		fx.ended = fx.waiting = 0;.*/		;/'
try fxs-far-past-the-line $S 's/^	if (!fx.taken)$/	if (1)/'
try fxs-silent-too-long $S 's/^	return still || until > (int32_t)clocks ? clocks/	return 1 ? clocks/'
try fxs-silent-with-another-byte $S 's/ || read(these->a) != these->is)$/)/'
try fxs-silent-with-3031 $S 's/ || (o == 0x31 \&\& fx.irq)//'
try fxs-ram-of-star-fox-2 $S 's/memcmp(h, "STAR FOX 2", 10) ? 0x8000 : 0x10000/0x8000/'
try fxs-any-state $S 's/ \&\& s->rom_busy < 100//'
try fxs-its-own-state-is-refused $S 's/s->ram_busy < 100/s->ram_busy < 60/'
try fxs-state-of-any-line $S 's/ \&\& s->taken <= 313//'
try fxs-state-paid-for-anywhere $S 's/(!s->paid || s->paid == 16 - (s->at \& 15))/s->paid <= 16/'
try fxs-pages-of-the-ram $S 's/return ram((bank \& 1) << 16 | o)/return ram(o)/'
F=fx_fast.h
try fxf-an-old-line $F 's/^	memset(x.line, 0, sizeof(x.line));$/	;/'
try fxf-an-old-pair $F 's/^	x.epoch += 8;/	;/'
try fxf-written-cache-is-as-usual $F 's/^	x.strange = 1;$/	;/'
try fxf-pair-of-another-kind $F 's/x.both\[i\].key != key || x.both\[i\].tag != tag/x.both[i].key != key || (x.both[i].tag ^ tag) > 7/'
try fxf-bank-goes-on-in-the-next $F 's/ \&\& (from \& 0x7ff0) != 0x7ff0) {/) {/'
try fxf-prefix-of-inc-stays $F '/if (x4 < 15) {/,/what = op/s/goto nothing;/;/'
try fxf-r15-is-old $F 's/source = from == 15 || x4 == 15;.*/source = 0;/'
try fxf-number-of-r15 $F 's/^	if (from != 15 \&\& (what == DO_addi/	if ((what == DO_addi/'
try fxf-one-byte-less-is-given-back $F '/^static void last_here/,/^}/s/(left() - 1) \*/(left() - 2) */'
try fxf-rest-of-the-line-is-for-nothing $F 's/(left() - 1) \* (in ? -U : MORE)/(left() - 1) * (in ? 0 : MORE)/'
try fxf-byte-behind-a-jump-is-for-nothing $F '/^static void last_here/,/^}/s/^			x.end -= MORE;/			;/'
try fxf-memories-are-free-too-soon $F 's/^#define SO_FAR (TIME - left() \* MORE)/#define SO_FAR TIME/'
try fxf-line-is-always-followed $F 's/n < 31 \&\& is_there((uint16_t)(a + 16)) ? m->full : m->e/m->full/'
try fxf-line-is-paid-for-already $F '/^static int enter/,/^}/s/^		go_to(a, line_at(a));/		line_at(a), go_to(a, 0);/'
try fxf-filled-line-crosses-for-nothing $F '/case DO_cross:/,/return 0;/s/^				filled = line_at(a);/				line_at(a), filled = 0;/'
try fxf-crossing-leaves-before-a-jump $F 's/ || v == DO_nop || v == DO_branch ||$/ || v == DO_branch ||/'
try fxf-crossing-leaves-before-a-branch $F 's/ || v == DO_nop || v == DO_branch ||$/ || v == DO_nop ||/'
try fxf-crossing-before-the-end-of-the-slice $F '/case DO_cross:/,/return 0;/s/TIME + 128 \* U >= 0/0/'
try fxf-jump-behind-one-just-before-the-end $F 's/TIME + 160 \* U < 0/TIME < 0/'
try fxf-crossing-to-a-line-that-is-not-there $F 's/if (!(near \&\& next \&\& fx.lines >> (a >> 4 \& 31) \& 1 \&\& !x.fill) \&\&/if (!(near \&\& next) \&\&/'
try fxf-slice-ends-in-r15 $F "s/what == DO_then15 \&\& (TIME + 320 \* U >= 0 ||/what == DO_then15 \&\& (/"
try fxf-cache-behind-a-jump-keeps-the-old-byte $F 's/^	if (kind == CACHE_BEHIND \&\& x.strange \&\& inside.*/	if (0)/'
try fxf-no-end-without-a-jump $F 's/ || now >= cycles + ANYWHERE)))$/)))/'
try fxf-goes-on-just-before-the-end $F 's/^	} while (not_here() || now >= cycles + ANYWHERE \/ 8);/	} while (not_here());/'
try fxf-line-does-not-wait $F '/^static int line_at/,/^}/s/^		WAIT(x.rom_at);/		;/'
try fxf-clear-one-too-many $F 's/most > fx.r\[12\] - 2u ? fx.r\[12\] - 2u : most/most > fx.r[12] ? fx.r[12] : most/'
try fxf-clear-past-the-slice $F 's/i = clear(is->b \/ 2, first, -8 \* U, 2 \* x.m);/i = clear(is->b \/ 2, first, 800 * U, 2 * x.m);/'
try fxf-pair-that-is-not-there $F 's/n < LONGEST_ONE \&\& is_there(a); a++/n < LONGEST_ONE; a++/'
try fxf-dots-of-sprites $F 's/fx.por \& OBJ || (fx.scmr \& HEIGHT) == HEIGHT ? 0/(fx.scmr \& HEIGHT) == HEIGHT ? 0/'
try fxf-paid-is-forgotten $F 's/^	put(a, (unsigned)left());/	put(a, 0);/'
try fxf-r14-behind-a-jump $F '/^static int land/,/^}/s/^	ask();/	;/'
try fxf-slice-ends-behind-a-jump $F 's/^	if (TIME + (int32_t)n \* U >= 0)	.*/	if (0)/'
try fxf-state-with-a-prefix $F 's/^	return fx.from | fx.to | fx.alt | fx.with | fx.late || /	return fx.late || /'
try fxf-state-behind-ljmp $F 's/ | fx.with | fx.late || / | fx.with || /'
try fxf-state-in-an-odd-place $F 's/ || fx.pipe != there(fx.at);/;/'
try fxf-mode-change-keeps-the-dots $F 's/^		if ((fx.por ^ R(is->a)) \& OBJ \&\& fx.drawn)/		if (0)/'
try fxf-cmode-is-not-seen $F '/case DO_cmode:/,/return 0;/s/^		pixels();/		;/'
try fxf-ramb-is-not-seen $F '/case DO_ramb:/,/return 0;/s/^		x.mem = .*/		;/'
try fxf-jump-to-the-next $F 's/^	if (x.to == ((a + 1) \& 0xffff)) {.*/	if (0) {/'
try fxf-loop-from-zero $F 's/^		if (fx.r\[12\] != 1)$/		if (fx.r[12] > 1)/'
try fxf-merge-zero $F 's/v \& 0x8080 ? 0x20000 : !(v \& 0xf0f0)/v \& 0x8080 ? 0x8000 : !(v \& 0xf0f0)/'
if [ -x "$QEMU" ]; then
M=fx_mips.S
try fxm-carry-of-a-sum $M 's/^	srl	CY, VR, 16$/	srl	CY, VR, 15/'
try fxm-no-carry-in $M 's/^	addu	VR, VR, CY$/	nop/'
try fxm-overflow-of-the-sum-only $M '/^.Ldo_bvs:/,/taken_if/s/^	and	AT, AT, T1$/	nop/'
try fxm-stores-do-not-wait $M '/^.Lstore:/,/^.Lstore_it/s/^	until	RAM_AT$//'
try fxm-stores-do-not-wait-in-a-new-line $M '/^.Lstore_early:/,/^.Lstore_odd/s/^	until	RAM_AT$//'
try fxm-stb-does-not-wait $M '/^.Ldo_stb:/,/^.Lstb_it/s/^	until	RAM_AT$//'
try fxm-line-without-its-beginning $M '/^.Lfill:/,/^.Lfilled:/s/^	subu	END, END, AT$/	nop/'
try fxm-rest-of-the-line-is-for-nothing $M 's/^	 subu	END, END, T3			.* into the cache.*/	 nop/'
try fxm-line-of-12-bytes $M 's/^	sw	BIAS, FX_CACHE + 12(T4)$/	nop/'
try fxm-16-bytes-too-dear $M '/^.Lfill:/,/^.Lfilled:/s/^	addiu	END, END, 16 \* U$/	nop/'
try fxm-one-byte-less-is-given-back $M '/^.Lpaid/,/^.Lfar/s/^	addiu	T3, T3, -U			.*/	addiu	T3, T3, -2 * U/'
try fxm-memories-are-free-too-soon $M '/^.macro early to/,/^.endm/s/^	mul	.to, .to, AT$/	move	\\to, $0/'
try fxm-paid-bytes-below-zero $M '/^.macro early to/,/^.endm/s/^	movn	.to, \$0, AT$/	nop/'
try fxm-paid-bytes-below-zero-behind-a-jump $M '/^.Lpaid/,/^.Lfar/s/^	movn	T3, \$0, AT$/	nop/'
try fxm-line-of-another-bank $M '/^.Lfill:/,/^.Lfilled:/s/^	bnez	AT, .Lfill_c$/	nop/'
try fxm-an-old-pair $M 's/^	bne	T5, AT, \\else$/	bne	T5, T5, \\else/'
try fxm-another-row $M 's/^	beq	T3, T4, .Lplot_here$/	b	.Lplot_here/'
try fxm-row-without-its-gaps $M '/^.Lrow_part:/,/row_part 0/s/^	nor	T5, T5, \$0$/	move	T5, $0/'
try fxm-sprites-in-one-screen $M '/^.Lrow_obj:/,/^.Lplot_nothing/s/^	sll	T1, T1, 9$/	sll	T1, T1, 8/'
try fxm-other-colour-of-the-pairs $M 's/^	movn	T2, T4, T3			.*/	movz	T2, T4, T3/'
try fxm-colour-zero-is-drawn $M 's/^	ori	T3, T2, 256$/	ori	T3, T2, 257/'
try fxm-word-at-an-odd-place $M 's/^	 sb	T0, -1(T2)$/	 sb	T0, 1(T2)/'
try fxm-ldb-one-cycle-short $M '/^.Ldo_ldb:/,/^\/\*/s/^	addiu	END, END, -U$/	nop/'
try fxm-rom-byte-is-for-nothing $M '/^.Lask_early:/,/^	next/s/^	subu	END, END, T1			.*/	nop/'
try fxm-rom-byte-comes-at-once $M '/^.Lask:/,/^.Lask_early:/s/^	 addu	ROM_AT, ROM_AT, T1$/	 nop/'
try fxm-buffer-does-not-wait $M '/^.Ldo_getb:/,/^.Ldo_getbs:/s/^	wait_for ROM_AT$//'
try fxm-getbs-without-a-sign $M '/^.Ldo_getbs:/,/next/s/^	lb	T0, FX_BUFFER(FX)$/	lbu	T0, FX_BUFFER(FX)/'
try fxm-crossing-is-for-nothing $M '/^.Lcross_far:/,/^.Lcross_c:/s/^	subu	END, END, T3$/	nop/'
try fxm-crossing-before-the-end-of-the-slice $M '/^.Lcross_far:/,/^.Lcross_c:/s/^	bgez	T2, .Lcross_c$/	nop/'
try fxm-goes-on-in-an-unpaid-line $M '/^.Ldo_crossed:/,/^.Lcrossed_far/s/^	beqz	AT, .Lenter$/	nop/'
try fxm-the-last-loop-leaves-r12 $M '/^.Lloop_over:/,/^.Lloop_c:/s/^	sh	\$0, 2 \* 12(FX)$/	nop/'
try fxm-multiplication-is-always-fast $M '/^.macro times/,/^.endm/s/^	andi	T3, T3, 0x20	.*/	li	T3, 0x20/'
try fxm-fraction-is-always-slow $M '/^.Lfraction:/,/result/s/^	andi	T3, T3, 0x20	.*/	li	T3, 0/'
try fxm-what-is-real-in-a-crossing $M '/^	sll	T2, T1, 4$/,/^	subu	T1, BASE, T1$/s/^	addu	T1, T1, T2$/	nop/'
try fxm-r14-at-another-time $M '/^.Ldo_asked:/,/b	.Lask/s/^	addu	END, END, T0$/	nop/'
try fxm-romb-of-256-banks $M '/^.Ldo_romb:/,/next/s/^	andi	T0, T0, 0x7f$/	andi	T0, T0, 0x3f/'
try fxm-getc-as-it-is $M '/^.Ldo_getc:/,/^.Ldo_color:/s/^	andi	T0, T0, 4 | 8$/	andi	T0, T0, 8/'
try fxm-line-31-goes-on $M 's/^	sltiu	AT, T3, 31 \* 16$/	li	AT, 1/'
try fxm-slice-ends-behind-a-jump $M '/^.macro jump_to/,/^.endm/s/^	bgez	AT, \\else$/	bgtz	AT, \\else/'
try fxm-bytes-behind-the-cache $M '/^.Lenter:/,/^.Lgo_to:/s/^	andi	T0, T0, 0xfe00$/	andi	T0, T0, 0xfc00/'
try fxm-div2-of-minus-one $M 's/^	movz	RES, \$0, T0			.*/	nop/'
try fxm-merge-carry $M 's/^	andi	CY, T3, 0xe0$/	andi	CY, T3, 0xc0/'
try fxm-ror-loses-the-carry $M 's/^	ins	RES, CY, 15, 1$/	nop/'
else echo "mistakes in the assembly: skipped, no qemu"; fi
wait
[ $all != 0 ] || { echo "mutants of the Super FX: no mistake was tried"; exit 1; }
if [ -e "$T/bad" ]; then echo "mutants of the Super FX: not all of $all were found"; exit 1; fi
echo "mutants of the Super FX: all $all found"

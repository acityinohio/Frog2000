/* SPDX-License-Identifier: MIT
 *
 * sound_fast.c: the fast sound part (../sound_fast.c) and the simple one (../apu.c) side by side, on work that chance makes.
 * sound_fast.sh builds it, for this computer and for the processor of the console, and says what of the code was run.
 *
 * A case is a life of up to 6 pictures, now and then of 90, in one of the three regions, with a chip in the cartridge or
 * without, from power on or from any state that apu_fits() lets through.  Each picture is work of one style: music, all
 * registers by chance, levels written one after the other, samples, writes just beside the signals of the frame counter
 * and of the DMA unit, very short periods, or nothing.  The DMA unit and the processor are played here by the rules of
 * nes.h.
 * Compared are: whatever a program can see, at each clock at which it looks (4015, both interrupts, when and what the DMA
 * unit is to bring, and when the next ones will come), all samples, and in two thirds of the pictures the whole nes.apu
 * as it is saved, after which one in four goes on from the saved state.  In the others nobody saves, which must make no
 * difference.
 *
 *   sound_fast [CASES [SEED]]	SEED: of the first case, hexadecimal; WRONG says which case it was
 */
#include <stdio.h>
#include <stdlib.h>
#include "../sound_fast.c"

nes_t nes;
cart_t cart;

/* the simple version: the same names with simple_ in front, sound_fast.sh */
extern nes_t simple_nes;
extern int16_t simple_nes_sound[SOUND_MOST];
extern unsigned simple_nes_sounds;
void simple_apu_power(void), simple_apu_reset(void), simple_apu_to(int32_t), simple_apu_write(unsigned, uint8_t, int32_t);
uint8_t simple_apu_read(int32_t);
void simple_apu_dmc_byte(uint8_t, int32_t), simple_apu_rebase(int32_t);
int32_t simple_apu_irq_at(void), simple_apu_dma_at(void);
bool simple_apu_fits(const apu_t *);
nes_t simple_nes;

static uint32_t dice = 1;
static unsigned roll(unsigned n) { dice = dice * 1664525u + 1013904223u; return (dice >> 8) % n; }
static bool one_in(unsigned n) { return !roll(n); }

/* a chip in the cartridge: each clock has another level */
static uint32_t chip_at[2];
static int chip_loud;				/* 0: it rests */
bool cart_sound_rests(void) { return !chip_loud; }
static int32_t chip_level(uint32_t c) { return chip_loud * (int32_t)((c * 2654435761u >> 16 & 1023) + (c >> 9 & 1 ? 1000 : -1000)); }
static int32_t chip_sum(unsigned who, unsigned clocks)
{
	int32_t sum = 0;

	while (clocks--)
		sum += chip_level(chip_at[who]++);
	return sum;
}
int32_t cart_sound(unsigned clocks) { return chip_sum(0, clocks); }
int32_t simple_cart_sound(unsigned clocks) { return chip_sum(1, clocks); }

static unsigned wrong, checks, pictures, saved;
static const char *doing = "";
static uint32_t case_dice;
static void bad(const char *what, long got, long want, int32_t clock)
{
	if (wrong++ < 20)
		printf("WRONG %s, case %08x, picture %u, clock %d: %s: %ld (%lx), the simple version has %ld (%lx)\n", doing,
		       (unsigned)case_dice, pictures, (int)clock, what, got, (unsigned long)got, want, (unsigned long)want);
}
static void same(const char *what, long got, long want, int32_t clock)
{
	checks++;
	if (got != want)
		bad(what, got, want, clock);
}

static void same_state(int32_t clock)
{
	const apu_t *a = &nes.apu, *b = &simple_nes.apu;

	checks++;
	if (!memcmp(a, b, sizeof(*a)))
		return;
#define ONE(f) do { if (a->f != b->f) bad(#f, a->f, b->f, clock); } while (0)
#define MANY_OF(f) for (unsigned i = 0; i < sizeof(a->f) / sizeof(*a->f); i++) if (a->f[i] != b->f[i]) \
	bad(#f, a->f[i], b->f[i], (int32_t)i)
	MANY_OF(reg); ONE(now); MANY_OF(timer); MANY_OF(period); MANY_OF(step); MANY_OF(length); MANY_OF(volume); MANY_OF(divider);
	MANY_OF(start); MANY_OF(sweep); MANY_OF(sweep_new); ONE(noise); ONE(seq_from); ONE(seq_step); ONE(seq_mode); ONE(seq_irq);
	ONE(dmc_irq); ONE(seq_reset); ONE(seq_again); ONE(seq_clear); ONE(dmc_at); ONE(dmc_left); ONE(dmc_timer); ONE(dmc_level);
	ONE(dmc_shift); ONE(dmc_bits); ONE(dmc_silent); ONE(dmc_buffer); ONE(dmc_full); ONE(dmc_want); ONE(dmc_when); ONE(dmc_until);
	ONE(phase); MANY_OF(sum); MANY_OF(filter); MANY_OF(window); ONE(window_at);
	if (!wrong)
		bad("some byte of the state", 0, 1, clock);
}

static void same_seen(int32_t clock)		/* behind apu_to(clock) */
{
	const apu_t *a = &nes.apu, *b = &simple_nes.apu;

	same("seq_irq", a->seq_irq, b->seq_irq, clock);
	same("seq_clear", a->seq_clear, b->seq_clear, clock);
	same("dmc_irq", a->dmc_irq, b->dmc_irq, clock);
	same("dmc_want", a->dmc_want, b->dmc_want, clock);
	same("dmc_when", a->dmc_when, b->dmc_when, clock);
	same("dmc_at", a->dmc_at, b->dmc_at, clock);
	same("dmc_full", a->dmc_full, b->dmc_full, clock);
	same("apu_irq_at()", apu_irq_at(), simple_apu_irq_at(), clock);
	same("apu_dma_at()", apu_dma_at(), simple_apu_dma_at(), clock);
}
static void both_to(int32_t clock)
{
	apu_to(clock);
	simple_apu_to(clock);
	same_seen(clock);
}

/* ---- a program ---- */
static int32_t clk;

/* the DMA unit, up to this clock: it brings a byte 2 clocks or more behind the first at which it tries */
static void dma_to(int32_t clock)
{
	int32_t at, from;

	while ((at = simple_apu_dma_at()) <= clock) {
		from = at > clk ? at : clk;
		if (one_in(3)) {			/* the processor knows it early, and nobody has told the sound */
			uint8_t v = (uint8_t)roll(256);

			at = from + 2 + (int32_t)(one_in(20) ? roll(600) : 0);
			at += (at + nes.cpu.odd) & 1;
			if (apu_dmc_soon(&v, at)) {
				simple_apu_dmc_byte(v, at);
				clk = at + 1;
				if (one_in(2))
					both_to(clk);
				continue;
			}
		}
		both_to(from);
		if (!simple_nes.apu.dmc_want || simple_nes.apu.dmc_when > from) {
			clk = from + 1;
			both_to(clk);
			continue;
		}
		if (simple_nes.apu.dmc_want == 3) {
			nes.apu.dmc_want = simple_nes.apu.dmc_want = 0;
			nes.apu.dmc_when = simple_nes.apu.dmc_when = NEVER;
			clk = from + 1;
		} else {
			uint8_t v = (uint8_t)(one_in(4) ? roll(2) * 255 : roll(256));

			from += 2 + (int32_t)(one_in(20) ? roll(600) : 0);
			from += (from + nes.cpu.odd) & 1;
			apu_dmc_byte(v, from);
			simple_apu_dmc_byte(v, from);
			clk = from + 1;
		}
		both_to(clk);
	}
}
static void w(unsigned reg, unsigned v)
{
	dma_to(clk);
	apu_write(reg, (uint8_t)v, clk);
	simple_apu_write(reg, (uint8_t)v, clk);
	clk++;
	if (one_in(3) || reg == 0x15 || reg == 0x10 || reg == 0x17)
		both_to(clk);
}
static void r(void)
{
	dma_to(clk);
	nes.cpu.bus = simple_nes.cpu.bus = (uint8_t)roll(256);
	same("4015", apu_read(clk), simple_apu_read(clk), clk);
	clk++;
	if (one_in(2)) both_to(clk);
}

enum { IDLE, MUSIC, WILD, LEVELS, SAMPLES_, EDGES, SHORT, STYLES };
static const char *const styles[STYLES] = { "nothing", "music", "chance", "levels", "samples", "beside signals", "short periods" };

static unsigned some_period(void)
{
	static const unsigned p[] = { 0, 1, 2, 3, 5, 7, 8, 9, 12, 13, 14, 20, 26, 27, 28, 40, 100, 253, 500, 0x3ff, 0x400, 0x7ff };
	return one_in(3) ? roll(0x800) : one_in(3) ? p[roll(22)] : 60 + roll(600);
}
static void note_on(unsigned style)		/* some registers, as a program would set them */
{
	unsigned i = roll(4), t = style == SHORT ? roll(34) : some_period();

	switch (i) {
	case 0: case 1:
		w(4 * i, roll(4) << 6 | (one_in(2) ? 0x30 : one_in(2) ? 0x10 : one_in(2) ? 0x20 : 0) | roll(16));
		if (one_in(2)) w(4 * i + 1, one_in(2) ? 8 : roll(256));
		w(4 * i + 2, t & 255);
		if (!one_in(4)) w(4 * i + 3, (one_in(2) ? 1u : roll(32)) << 3 | t >> 8);
		break;
	case 2:
		w(8, one_in(2) ? 0x80 | roll(128) : one_in(2) ? 0xff : roll(256));
		w(10, t & 255);
		if (!one_in(4)) w(11, (one_in(2) ? 1u : roll(32)) << 3 | t >> 8);
		break;
	case 3:
		w(12, (one_in(2) ? 0x30 : roll(4) << 4) | roll(16));
		w(14, (one_in(4) ? 0x80 : 0) | (style == SHORT ? roll(5) : roll(16)));
		if (!one_in(4)) w(15, (one_in(2) ? 1 : roll(32)) << 3);
		break;
	}
}
static void sample_on(void)
{
	w(0x10, (one_in(3) ? 0x40 : 0) | (one_in(4) ? 0x80 : 0) | (one_in(2) ? 15 : roll(16)));
	if (one_in(2)) w(0x11, roll(256));
	w(0x12, roll(256));
	w(0x13, one_in(3) ? 0 : one_in(2) ? roll(4) : roll(256));
	if (one_in(3)) w(0x15, 0x0f);
	w(0x15, 0x1f);
}
/* a length is counted to 0, and just there the next one is written; then the program looks */
static void length_ends(int32_t length)
{
	const apu_t *a = &simple_nes.apu;
	unsigned i = roll(4);

	w(4 * i, roll(16));
	w(0x15, 0x0f);
	w(4 * i + 3, 0x18 | roll(8));
	while (a->length[i]) {
		const typeof(**turns[0]) *t;
		int32_t at;

		simple_apu_to(clk);
		t = &turns[nes.region == PAL][a->seq_mode != 0][a->seq_step];
		at = a->seq_from + t->at;
		if (at < clk || at + 4 > length)
			return;
		dma_to(at);
		if (clk > at)
			continue;
		clk = at + 1;
		if (!(t->what & HALF) || a->length[i] != 1)
			continue;
		clk = at - one_in(4) + one_in(4);
		w(4 * i + 3, 0x18 | roll(8));
		r();
		return;
	}
}
enum { LONGEST = 72000 };
static bool is_long;				/* this life has many pictures: for what only counts up slowly */
static void picture(unsigned style, int32_t length, bool quiet)
{
	clk = (int32_t)roll(4);
	if (one_in(2))
		both_to(0);
	while (clk < length) {
		unsigned n = 1 + roll(style == MUSIC ? 5 : 3);

		if (cart.sound && one_in(10)) {		/* the program writes to the chip, which is right up to this clock */
			both_to(clk);
			chip_to(clk);
			chip_loud = one_in(2) ? 0 : 1 + (int)roll(30);
		}
		switch (style) {
		case IDLE:
			clk += 1 + (int32_t)roll((unsigned)length);
			if (clk >= length)
				clk = length;
			else if (one_in(3))
				r();
			else
				both_to(clk);
			break;
		case MUSIC: case SHORT:
			clk += (int32_t)roll(one_in(2) ? 4000 : 15000);
			while (n-- && clk < length) note_on(style);
			if (one_in(6) && clk < length) r();
			if (one_in(10) && clk < length) w(0x15, one_in(2) ? 0x0f : roll(32));
			if (one_in(10) && clk < length) w(0x17, one_in(2) ? 0xc0 : roll(4) << 6);
			break;
		case WILD:
			clk += (int32_t)roll(one_in(3) ? 3000 : 60);
			if (clk < length) {
				static const uint8_t regs[22] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 21, 23 };
				if (one_in(8)) r(); else w(regs[roll(22)], one_in(3) ? roll(2) * 255 : roll(256));
			}
			break;
		case LEVELS:
			clk += 20 + (int32_t)roll(300);
			if (clk < length) w(0x11, one_in(2) ? roll(128) : (unsigned)(clk & 63) + 32);
			if (one_in(100) && clk < length) note_on(style);
			break;
		case SAMPLES_:
			clk += (int32_t)roll(5000);
			if (clk < length) {
				if (one_in(2)) sample_on();
				else if (one_in(2)) r();
				else if (one_in(3)) w(0x15, roll(2) * 16 + 15);
				else if (one_in(2)) w(0x10, roll(16));
				else note_on(MUSIC);
			}
			break;
		case EDGES:
			{	/* the clocks around a signal of the frame counter, or around one of the DMA unit */
				int32_t at = simple_nes.apu.seq_from + turns[nes.region == PAL][simple_nes.apu.seq_mode != 0]
					[simple_nes.apu.seq_step].at;

				simple_apu_to(clk);
				if (simple_apu_dma_at() < at && one_in(2))
					at = simple_apu_dma_at();
				if (one_in(2)) at += (int32_t)roll(9) - 5;
				if (at < clk) at = clk + (int32_t)roll(8000);
				if (at >= length) { clk = length; break; }
				dma_to(at);
				if (clk < at) clk = at;
				if (one_in(3)) r();
				if (one_in(10) && clk < length) length_ends(length);
				while (n-- && clk < length) {
					if (one_in(4)) r();
					else if (one_in(3)) note_on(MUSIC);
					else if (one_in(3)) w(0x17, roll(4) << 6);
					else if (one_in(3)) w(0x15, roll(32));
					else if (one_in(3)) sample_on();
					else if (one_in(3)) w(roll(4) * 4 + 3, 0x18 | roll(8));		/* a length of 2 */
					else w(roll(4) * 4 + (one_in(2) ? 3 : 0), roll(256));
				}
			}
			break;
		}
	}
	if (clk > length)				/* nothing was done there yet */
		clk = simple_nes.apu.now > length ? simple_nes.apu.now : length;
	if (clk >= length && one_in(3)) {		/* beside the end: what is asked there works in the next picture */
		static const uint8_t regs[] = { 0, 3, 6, 7, 0x0b, 0x0f, 0x10, 0x11, 0x15, 0x17, 0x17, 0x17 };

		clk = length + 1 - (int32_t)roll(6);
		if (clk < nes.apu.now || clk < simple_nes.apu.now) clk = simple_nes.apu.now;
		for (unsigned n = 1 + roll(3); n; n--)
			if (one_in(2)) r();
			else w(regs[roll(sizeof(regs))], roll(256));
	}
	dma_to(length > clk ? length : clk);
	if (clk < length) clk = length;
	if (clk > LONGEST) {				/* then the test is wrong: there is no room for the sound of it */
		bad("the picture is too long", clk, LONGEST, clk);
		return;
	}
	both_to(clk);
	apu_rebase(clk);
	simple_apu_rebase(clk);
	if (apu_soon.next != NEVER && apu_soon.next > 100000)	/* each picture would bring it nearer, and then it would happen */
		bad("never is not never any more", apu_soon.next, NEVER, clk);
	nes.cpu.odd = (nes.cpu.odd + clk) & 1;
	simple_nes.cpu.odd = nes.cpu.odd;
	if (!one_in(3)) {				/* it must make no difference whether somebody saves */
		apu_saving();
		same_state(clk);
		same("a state that fits", apu_fits(&nes.apu), 1, clk);
		saved++;
		if (one_in(is_long ? 60 : 4))		/* loading makes all times anew: so in a long life seldom */
			apu_loaded();
	}
	same_seen(0);
	same("samples", nes_sounds, simple_nes_sounds, clk);
	checks += nes_sounds;
	for (unsigned i = 0; i < nes_sounds && i < simple_nes_sounds; i++)
		if (nes_sound[i][0] != simple_nes_sound[i] || nes_sound[i][1] != simple_nes_sound[i]) {
			bad("sample", nes_sound[i][0], simple_nes_sound[i], (int32_t)i);
			break;
		}
	if (!quiet || one_in(2))			/* else nobody takes them */
		nes_sounds = simple_nes_sounds = 0;
	pictures++;
}

/* any state that could be loaded: each byte by chance, but so that most of them fit */
static int32_t near_to(int32_t most) { return one_in(4) ? most : one_in(4) ? 0 : (int32_t)roll((unsigned)most + 1); }
static void any_state(void)
{
	apu_t *a = &nes.apu;
	int32_t rate = clock_rate(), clocks;

	do {
		for (unsigned i = 0; i < sizeof(*a); i++)
			((uint8_t *)a)[i] = (uint8_t)roll(256);
		a->now = 0;
		for (unsigned i = 0; i < 4; i++) {
			a->timer[i] = (uint16_t)(1 + roll(one_in(2) ? 30 : i == TRIANGLE ? 2048 : 4096));
			a->length[i] = (uint8_t)(one_in(3) ? 0 : roll(256));
			a->volume[i] &= 15;
			a->divider[i] = (uint8_t)roll(one_in(4) ? 256 : 16);	/* bytes that are larger than they can become fit, too */
			a->start[i] = (uint8_t)roll(one_in(4) ? 256 : 2);
		}
		if (one_in(3))
			R[0x0a] = (uint8_t)roll(40), R[0x0b] = 0;
		for (unsigned i = 0; i < 2; i++) {
			a->period[i] = (uint16_t)(one_in(3) ? roll(20) : roll(0x800));
			a->step[i] &= 7;
			a->sweep[i] = (uint8_t)roll(one_in(4) ? 256 : 8);
			a->sweep_new[i] = (uint8_t)roll(one_in(4) ? 256 : 2);
		}
		a->step[TRIANGLE] &= 31;
		a->noise = (uint16_t)(1 + roll(0x7fff));
		a->seq_mode &= 0x80;
		a->seq_step = (uint8_t)roll(5);
		a->seq_from = (a->seq_step ? -1 - turns[nes.region == PAL][a->seq_mode != 0][a->seq_step - 1].at : 1) - (int32_t)roll(
			one_in(2) ? 7460 : 8);		/* behind its last turn, and not yet behind the next one */
		a->seq_irq = (uint8_t)roll(one_in(4) ? 256 : 2);
		a->dmc_irq = (uint8_t)roll(one_in(4) ? 256 : 2);
		a->seq_reset = one_in(3) ? 1 + (int32_t)roll(7) : NEVER;
		a->seq_again = (uint8_t)(one_in(8) ? roll(256) : a->seq_reset != NEVER && one_in(2));
		a->seq_clear = (uint8_t)(one_in(8) ? roll(256) : one_in(4));
		a->dmc_left &= one_in(4) ? 0xffff : one_in(4) ? 1 : 0xfff;
		a->dmc_timer = (uint16_t)(1 + roll(429));
		a->dmc_level &= 127;
		a->dmc_bits = (uint8_t)(1 + roll(8));
		a->dmc_silent = (uint8_t)roll(one_in(4) ? 256 : 2);
		a->dmc_want = (uint8_t)(one_in(2) ? 0 : roll(4));
		a->dmc_full = (uint8_t)(a->dmc_want && !one_in(4) ? 0 : roll(one_in(4) ? 256 : 2));
		a->dmc_when = a->dmc_want ? (int32_t)roll(8) : NEVER;
		a->dmc_until = (int32_t)roll(8);
		a->phase = (int32_t)roll((unsigned)rate);
		clocks = a->phase / WINDOWS;
		memset(a->sum, 0, sizeof(a->sum));
		a->sum[SUM_PULSES] = near_to(30 * clocks);
		a->sum[SUM_OTHERS] = near_to(63902 * clocks);
		if (cart.sound || one_in(10))
			a->sum[SUM_CARTRIDGE] = (int32_t)roll(1 << 20) - (1 << 19);
		a->filter[0] = ((int32_t)roll(190001) - 95000) * (1 << 13);
		a->filter[1] = ((int32_t)roll(190001) - 95000) * (1 << 14);
		a->window_at &= 31;
		if (one_in(2))					/* as it is in most games */
			for (unsigned i = 0; i < 32; i++)
				a->window[i] = (int16_t)(a->window[i] & 0x3fff);
	} while (!simple_apu_fits(a));
}

static void begin(unsigned region, unsigned odd)
{
	memset(&nes, 0, sizeof(nes));
	memset(&cart, 0, sizeof(cart));
	chip_at[0] = chip_at[1] = 0;
	nes.region = (uint8_t)region;
	nes.cpu.odd = (uint8_t)odd;
	simple_nes = nes;
	cart.sound = one_in(4);
	chip_loud = one_in(3) ? 0 : 1 + (int)roll(30);
	doing = "after power on";
	apu_power();
	simple_apu_power();
	apu_saving();
	same_state(0);
	if (one_in(3)) {
		doing = "after a state was loaded";
		any_state();
		simple_nes.apu = nes.apu;
		apu_loaded();
		if (one_in(2)) {
			apu_saving();
			same_state(0);
		}
		same_seen(0);
	}
}

static void one_case(uint32_t seed)
{
	static const int32_t lengths_[3] = { 29780, 33247, 35464 };
	unsigned style, n;

	dice = case_dice = seed;
	roll(1);
	is_long = one_in(100);
	n = 1 + roll(is_long ? 90 : 6);
	begin(one_in(3) ? 1 + roll(2) : 0, roll(2));
	while (n-- && !wrong) {
		style = is_long && !one_in(4) ? IDLE : roll(STYLES);
		doing = styles[style];
		picture(style, one_in(40) ? 38000 + (int32_t)roll(30000) : one_in(is_long ? 30 : 6) ? 1 + (int32_t)roll(one_in(2) ? 60 : one_in(4) ? 55000 : 30000) :
			lengths_[nes.region] + (int32_t)roll(3), one_in(8));
		if (one_in(is_long ? 30 : 8)) {
			apu_reset();
			simple_apu_reset();
			if (one_in(2)) {
				apu_saving();
				same_state(0);
			}
		}
	}
}

int main(int count, char **word)
{
	unsigned n = count > 1 ? (unsigned)atoi(word[1]) : 300, from = count > 2 ? (unsigned)strtoul(word[2], NULL, 16) : 1;

	for (unsigned i = 0; i < n && !wrong; i++)
		one_case(from + i * 7919);
	printf("sound_fast: %u cases, %u pictures, %u states, %u checks, %u wrong\n", n, pictures, saved, checks, wrong);
	return wrong != 0;
}

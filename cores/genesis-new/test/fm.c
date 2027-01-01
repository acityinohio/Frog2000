/* SPDX-License-Identifier: MIT
 *
 * fm.c: checks ../fm.c, the FM sound chip.  Returns 1 if anything is wrong.  fm_mutants.txt has mistakes that it must
 * find.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -o fm fm.c -lm && ./fm
 *
 * Written from: ../facts/fm.md.  The numbers in brackets are the facts there; the expected values are typed from them
 * or worked out from them by hand, not taken from what the program printed.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open is marked "open" below: such a check only keeps it as the head of ../fm.c says.
 */
#include <stdio.h>
#include "../fm.c"

md_t md;
cart_t cart;

static unsigned checks, failed, before, failed_before;

static void check(const char *what, long got, long want)
{
	checks++;
	if (got == want)
		return;
	if (++failed <= 40)
		printf("  WRONG %s: %ld (0x%lx), expected %ld (0x%lx)\n", what, got, (unsigned long)got, want,
		       (unsigned long)want);
}
static void done(const char *what)
{
	printf("%-52s %5u checks, %u wrong\n", what, checks - before, failed - failed_before);
	before = checks;
	failed_before = failed;
}

/* ---- the chip under test ---- */
static int32_t out[2];

static void start(void)
{
	memset(&md, 0xa5, sizeof(md));
	md.sound_clock = 0xfffff000;	/* so that the clock runs over soon */
	fm_power();
}
static void run(unsigned n)
{
	while (n--) {
		fm_sample(out);
		md.sound_clock += MCLK_FM;
	}
}
static void w(unsigned half, unsigned r, unsigned v)
{
	fm_write(half * 2, (uint8_t)r, md.sound_clock);
	fm_write(half * 2 + 1, (uint8_t)v, md.sound_clock);
}
/* a register of an operator: S1 to S4 are 0 to 3, the columns are S1, S3, S2, S4 (101) */
static void wo(unsigned channel, unsigned s, unsigned r, unsigned v)
{
	static const uint8_t at[4] = { 0, 8, 4, 12 };

	w(channel / 3, r + at[s] + channel % 3, v);
}
static void pitch(unsigned channel, unsigned block, unsigned f)
{
	w(channel / 3, 0xa4 + channel % 3, block << 3 | f >> 8);
	w(channel / 3, 0xa0 + channel % 3, f & 0xff);
}
static void keys(unsigned channel, unsigned s)
{
	w(0, 0x28, s << 4 | (channel < 3 ? channel : channel + 1));
}
/* all four on at once and at their loudest, for good: AR 31, DR 0, SR 0, SL 0, TL 0, RR 15, MUL 1 */
static void loud(unsigned channel)
{
	for (unsigned s = 0; s < 4; s++) {
		wo(channel, s, 0x30, 1);
		wo(channel, s, 0x50, 31);
		wo(channel, s, 0x80, 15);
	}
	keys(channel, 15);
}
#define OP(c, s) (&md.fm.channel[c].op[s])
/* how far a phase goes in one sample */
static unsigned moves(unsigned channel, unsigned s)
{
	unsigned p = OP(channel, s)->phase;

	run(1);
	return (OP(channel, s)->phase - p) & 0xfffff;
}

/* ---- an operator by the formulas (103), calculated in another way than in fm.c: no tables, no complement ---- */
static int by_formula(int phase, int attenuation)
{
	double turn = 2 * 3.14159265358979323846, s;
	int i = phase & 511, loss, v;

	i = i > 255 ? 511 - i : i;
	s = sin((i + 0.5) / 1024 * turn);
	loss = (int)floor(-log(s) / log(2) * 256 + 0.5) + 4 * attenuation;
	v = 1024 + (int)floor((pow(2, (255 - loss % 256) / 256.0) - 1) * 1024 + 0.5);
	v = (int)floor(4 * v / pow(2, loss / 256));
	return phase & 512 ? -v : v;
}
/* at the top of the sine */
static int top(int attenuation) { return by_formula(255, attenuation); }

/* ---- groups ---- */
static void formulas(void)
{
	long a = 0, b = 0, a2 = 0, b2 = 0;

	start();
	for (int i = 0; i < 256; i++) {
		a += log_sine[i];
		b += power[i];
		a2 += (i + 1) * log_sine[i];
		b2 += (i + 1) * power[i];
	}
	/* the sums were calculated with 50 digits from the formulas (103) */
	check("sine: sum", a, 65406);
	check("sine: sum with weights", a2, 3262750);
	check("power: sum", b, 115543);
	check("power: sum with weights", b2, 20387486);
	check("sine: first", log_sine[0], 2137);
	check("sine: last", log_sine[255], 0);
	check("power: last", power[255], 1018);
	/* what Nemesis saw at the chip (103) */
	check("the loudest", wave(255, 0), 0x1fe8);
	check("the lowest", wave(512 + 255, 0), -0x1fe8);
	check("attenuation 0x201", wave(255, 0x201), 0x1f);
	check("attenuation 0x1fc", wave(255, 0x1fc), 0x21);
	for (int p = 0; p < 1024; p += 7)
		for (int l = 0; l < 1024; l += 31)
			check("wave", wave((unsigned)p, (unsigned)l), by_formula(p, l));
	check("silent at 0x3ff", wave(255, 0x3ff), 0);
	done("sine and power (103)");
}

/* (45), KC 0 to 23, typed from Yamaha's table; 24 to 28 by the formula (46) */
static const uint8_t amount[29][3] = {
	{ 0, 1, 2 }, { 0, 1, 2 }, { 0, 1, 2 }, { 0, 1, 2 }, { 1, 2, 2 }, { 1, 2, 3 }, { 1, 2, 3 }, { 1, 2, 3 },
	{ 1, 2, 4 }, { 1, 3, 4 }, { 1, 3, 4 }, { 1, 3, 5 }, { 2, 4, 5 }, { 2, 4, 6 }, { 2, 4, 6 }, { 2, 5, 7 },
	{ 2, 5, 8 }, { 3, 6, 8 }, { 3, 6, 9 }, { 3, 7, 10 },
	{ 4, 8, 11 }, { 4, 8, 12 }, { 4, 9, 13 }, { 5, 10, 14 },
	{ 5, 11, 16 }, { 6, 12, 17 }, { 6, 13, 19 }, { 7, 14, 20 }, { 8, 16, 22 }
};

static void frequencies(void)
{
	static const uint16_t f_of[4] = { 600, 1000, 1100, 1300 };	/* one of each range (44) */
	static const struct { unsigned f, n; } edge[] = {		/* (44) */
		{ 895, 0 }, { 896, 1 }, { 1023, 1 }, { 1024, 2 }, { 1151, 2 }, { 1152, 3 }, { 2047, 3 }, { 0, 0 }
	};

	start();
	loud(0);
	pitch(0, 4, 1038);		/* section 13 */
	check("440 Hz", moves(0, 0), 8304);
	wo(0, 0, 0x30, 0);
	check("MUL 0", moves(0, 0), 4152);
	wo(0, 0, 0x30, 0x31);
	check("DT 3", moves(0, 0), 8313);
	wo(0, 0, 0x30, 0x71);
	check("DT 7", moves(0, 0), 8295);
	wo(0, 0, 0x30, 0x41);
	check("DT 4", moves(0, 0), 8304);
	wo(0, 0, 0x30, 0xb1);
	check("bit 7 of $30 is not used", moves(0, 0), 8313);
	for (unsigned m = 1; m < 16; m++) {
		wo(0, 0, 0x30, m);
		check("MUL", moves(0, 0), 8304 * m);
	}
	wo(0, 0, 0x30, 1);
	for (unsigned b = 0; b < 8; b++) {
		pitch(0, b, 1023);
		check("block", moves(0, 0), 1023l * (1 << b) / 2);	/* (106): the half is cut */
	}
	for (unsigned kc = 0; kc < 32; kc++)
		for (unsigned dt = 1; dt < 8; dt++) {
			unsigned base = (unsigned)f_of[kc & 3] << (kc >> 2) >> 1, by;

			if (dt == 4)
				continue;
			by = amount[kc < 28 ? kc : 28][(dt & 3) - 1];		/* 29 to 31: open */
			pitch(0, kc >> 2, f_of[kc & 3]);
			wo(0, 0, 0x30, dt << 4 | 1);
			check("detune", moves(0, 0), dt < 4 ? base + by : base - by);
		}
	for (unsigned i = 0; i < 8; i++)
		for (unsigned dt = 1; dt < 4; dt++) {
			pitch(0, 4, edge[i].f);
			wo(0, 0, 0x30, dt << 4 | 1);
			check("key code by F", moves(0, 0), edge[i].f * 8 + amount[16 + edge[i].n][dt - 1]);
		}
	/* (106): below 0 it goes round in 17 bits, before MUL; the product has 20 */
	pitch(0, 0, 0);
	wo(0, 0, 0x30, 0x61);
	check("detune under 0", moves(0, 0), 0x1ffff);
	wo(0, 0, 0x30, 0x60);
	check("detune under 0, MUL 0", moves(0, 0), 0xffff);
	wo(0, 0, 0x30, 0x6f);
	check("detune under 0, MUL 15", moves(0, 0), 0x1ffffl * 15 - 0x100000);
	pitch(0, 7, 2047);
	wo(0, 0, 0x30, 0x31);
	check("the highest of all", moves(0, 0), 2047 * 64 + 22);
	/* the sound program of Sega, section 13: block 4, F 617 */
	start();
	loud(0);
	w(0, 0xb0, 7);
	pitch(0, 4, 617);
	{
		unsigned up = 0;
		int32_t last = 0;

		for (unsigned i = 0; i < 53267; i++) {
			run(1);
			up += last < 0 && out[0] >= 0;
			last = out[0];
		}
		check("Sega's note: 250.7 Hz", up, 250);
	}
	done("phase, detune, MUL (39-46, 106)");
}

static void registers(void)
{
	start();
	for (unsigned c = 0; c < 6; c++) {
		loud(c);
		for (unsigned s = 0; s < 4; s++)
			wo(c, s, 0x30, 1 + c + s * 2);
		pitch(c, 1, 100 + c);
	}
	run(1);
	for (unsigned c = 0; c < 6; c++)
		for (unsigned s = 0; s < 4; s++)
			check("which operator", OP(c, s)->phase, (100 + c) * (1 + c + s * 2));	/* (101) */
	/* (108): $A4 waits, and one $A0 takes it */
	start();
	loud(1);
	w(0, 0xa5, 0x1e);
	w(0, 0xa1, 0xff);
	check("$A4, $A0", moves(1, 0), 0x6ff << 3 >> 1);
	w(0, 0xa5, 0x24);
	check("$A4 alone does nothing", moves(1, 0), 0x6ff << 3 >> 1);
	w(0, 0xa2, 0x00);
	check("nor with $A0 of another channel", moves(1, 0), 0x6ff << 3 >> 1);
	w(0, 0xa1, 0xff);
	check("but with its own", moves(1, 0), 0x4ff << 4 >> 1);
	w(0, 0xa1, 0x00);
	check("$A0 again takes the same $A4", moves(1, 0), 0x400 << 4 >> 1);
	w(0, 0xac, 0x08);
	w(0, 0xa1, 0x00);
	check("$AC is another place", moves(1, 0), 0x400 << 4 >> 1);
	w(1, 0xa4, 0x04);
	w(0, 0xa1, 0x00);
	check("one place for both halves (open)", moves(1, 0), 0x400 >> 1);
	w(0, 0xa5, 0xe4);
	w(0, 0xa1, 0);
	check("bits 7 and 6 of $A4", moves(1, 0), 0x400 << 4 >> 1);
	/* (98): one place for the number, and the half goes with it */
	start();
	loud(0);
	loud(3);
	fm_write(0, 0xa4, 0);
	fm_write(3, 0x0c, 0);
	fm_write(0, 0xa0, 0);
	fm_write(3, 0x00, 0);
	run(1);
	check("number at $4000, data at $4003", OP(0, 0)->phase, 0x400);
	check("the upper half stays", OP(3, 0)->phase, 0);
	fm_write(2, 0xa4, 0);
	fm_write(1, 0x0c, 0);
	fm_write(2, 0xa0, 0);
	fm_write(1, 0x02, 0);
	run(1);
	check("number at $4002, data at $4001", OP(3, 0)->phase, 0x402);
	fm_write(1, 0x04, 0);
	check("the number stays (9)", moves(3, 0), 0x404);
	/* registers that do not exist (22, 27) */
	{
		static fm_t was;

		start();
		for (unsigned r = 0x10; r < 0x100; r++)
			w(r & 1, r, r * 7);
		was = md.fm;
		for (unsigned half = 0; half < 2; half++)
			for (unsigned r = 0x20; r < 0x100; r++)
				if (r == 0x20 || r == 0x23 || r == 0x29 || (r > 0x2c && r < 0x30) ||
				    (r >= 0x30 && r % 4 == 3) || r >= 0xb8 ||
				    (half && (r < 0x30 || (r >= 0xa8 && r < 0xb0))))
					w(half, r, 0x5a);
		w(0, 0x28, 0xf3);
		w(0, 0x28, 0xf7);
		was.address = md.fm.address;
		was.busy = md.fm.busy;
		check("registers that do not exist", memcmp(&was, &md.fm, sizeof(was)), 0);
	}
	done("ports and registers (22, 98, 101, 108)");
}

/* pairs "ab": Sa changes the phase of Sb; behind the bar who is heard (29) */
static const char *const algorithm[8] = {
	"12 23 34|4", "13 23 34|4", "14 23 34|4", "12 24 34|4", "12 34|24", "12 13 14|234", "12|234", "|1234"
};
static int wired(unsigned a, unsigned from, unsigned to)
{
	char pair[3] = { (char)('1' + from), (char)('1' + to), 0 };
	const char *p = strstr(algorithm[a], pair);

	return p && p < strchr(algorithm[a], '|');
}
static int heard(unsigned a, unsigned s) { return strchr(strchr(algorithm[a], '|'), (int)('1' + s)) != NULL; }

static void connections(void)
{
	static md_t base, other;

	for (unsigned a = 0; a < 8; a++)
		for (unsigned s = 0; s < 4; s++) {
			int hit[4] = { 0 };

			/* two chips that differ in the phase of one operator.  F is 0, so nothing moves by itself */
			start();
			loud(4);
			w(1, 0xb1, a);
			run(4);
			base = md;
			md.fm.channel[4].op[s].phase = 0x30 << 10;
			other = md;
			for (unsigned t = 0; t < 4; t++) {
				int was[4], is[4], sound;
				int32_t first;

				memcpy(was, hit, sizeof(hit));
				/* (105): S1 for S2 and S4, S3 for S4 are of this sample, the others of the last */
				memset(hit, 0, sizeof(hit));
				hit[s] = 1;
				hit[2] |= (wired(a, 0, 2) && was[0]) || (wired(a, 1, 2) && was[1]);
				hit[1] |= wired(a, 0, 1) && hit[0];
				hit[3] |= (wired(a, 0, 3) && hit[0]) || (wired(a, 2, 3) && hit[2]) ||
					(wired(a, 1, 3) && was[1]);
				md = base;
				run(1);
				base = md;
				first = out[0];
				md = other;
				run(1);
				other = md;
				sound = 0;
				for (unsigned i = 0; i < 4; i++) {
					is[i] = base.fm.channel[4].op[i].out != other.fm.channel[4].op[i].out;
					check("who changes whom, and when", is[i], hit[i]);
					sound |= hit[i] && heard(a, i);
				}
				check("who is heard", first != out[0], sound);
			}
		}
	/* who is heard, once more: all are silent but one */
	for (unsigned a = 0; a < 8; a++)
		for (unsigned s = 0; s < 4; s++) {
			start();
			loud(4);
			w(1, 0xb1, a);
			for (unsigned i = 0; i < 4; i++)
				wo(4, i, 0x40, i == s ? 0 : 127);
			run(1);
			OP(4, s)->phase = 255 << 10;
			run(1);
			check("who is heard alone", out[0], heard(a, s) ? 8160 : 0);
		}
	/* how far (104): half of the output, in 1/1024 of a turn; two are added first */
	for (int v = -8168; v < 8192; v += 243) {
		start();
		loud(0);
		w(0, 0xb0, 1);
		run(1);
		OP(0, 0)->out = (int16_t)v;
		OP(0, 1)->out = (int16_t)(v / 3);
		OP(0, 2)->phase = 100 << 10;
		run(1);
		check("by how much", OP(0, 2)->out, by_formula(100 + (int)floor((v + v / 3) / 2.0), 0));
	}
	/* feedback (32): so many 1/32 of a turn if S1 gave 8192 twice; and it is the sum of the last two (104) */
	for (unsigned fb = 0; fb < 8; fb++) {
		static const int shift[8] = { 0, 1, 2, 4, 8, 16, 32, 64 };

		for (int k = -1; k < 2; k++) {
			start();
			loud(0);
			w(0, 0xb0, fb << 3 | 7);
			run(1);
			OP(0, 0)->phase = 40 << 10;
			OP(0, 0)->out = (int16_t)(8000 * k);
			md.fm.channel[0].before = (int16_t)(8384 * k);
			run(1);
			check("feedback", OP(0, 0)->out, by_formula(40 + k * shift[fb] * 32, 0));
			check("feedback: the one before", md.fm.channel[0].before, 8000 * k);
			for (unsigned s = 1; s < 4; s++)
				check("no feedback", OP(0, s)->out, by_formula(0, 0));
		}
	}
	done("algorithms, order, feedback (29, 32, 104, 105)");
}

/* the two tables of Nemesis (113, 114), as he gives them: rates of a row are four */
static const uint8_t shift_of[16] = { 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0 };
static const char *const pattern[7][4] = {
	{ "00000000", "00000000", "01010101", "01010101" },	/* 0 to 3 */
	{ "01010101", "01010101", "01110111", "01110111" },	/* 4 to 7 */
	{ "01010101", "01011101", "01110111", "01111111" },	/* 8 to 47 */
	{ "11111111", "11121112", "12121212", "12221222" },	/* 48 to 51 */
	{ "22222222", "22242224", "24242424", "24442444" },
	{ "44444444", "44484448", "48484848", "48884888" },
	{ "88888888", "88888888", "88888888", "88888888" }
};
static unsigned moved(unsigned rate, unsigned tick)
{
	unsigned row = rate / 4, s = shift_of[row];

	if (tick % (1u << s))
		return 0;
	return (unsigned)pattern[row < 2 ? row : row < 12 ? 2 : row - 9][rate & 3][tick >> s & 7] - '0';
}

/* channel 0 with key code kc, S1 sounding */
static void with_code(unsigned kc)
{
	static const uint16_t f[4] = { 600, 1000, 1100, 1300 };		/* (44) */

	start();
	loud(0);
	pitch(0, kc >> 2, f[kc & 3]);
}

static void rates(void)
{
	/* every rate, in the sustain phase: KS 3, so rate = 2 x SR + KC (62, 63) */
	for (unsigned r = 2; r < 64; r++) {
		unsigned sr = r / 2 < 31 ? r / 2 : 31, kc = r - sr * 2, s = shift_of[r / 4];

		with_code(kc);
		wo(0, 0, 0x50, 0xc0 | 31);
		run(1);
		wo(0, 0, 0x70, sr);
		for (unsigned i = 0; i < 40; i++) {	/* the ticks where it moves, and some beside */
			unsigned tick = (i / 2 << s) + (i & 1 ? (1u << s) / 2 + 1 : 0);

			md.fm.ticks = (uint16_t)tick;
			md.fm.third = 0;
			OP(0, 0)->level = 100;
			run(1);
			check("table 1 and 2", OP(0, 0)->level - 100, moved(r, tick));
			check("the counter of all", md.fm.ticks, tick);
			OP(0, 0)->level = 100;
			run(2);
			check("only in the third sample (112)", OP(0, 0)->level, 100);
			check("the counter goes on (112)", md.fm.ticks, tick + 1);
		}
	}
	/* (62, 63): R and Rks to a rate.  Seen by the shift and the first two turns */
	for (unsigned ks = 0; ks < 4; ks++)
		for (unsigned kc = 0; kc < 32; kc += 3)
			for (unsigned r = 0; r < 32; r += 3) {
				unsigned rate = r ? 2 * r + kc / (8 >> ks) : 0, all = 0, want = 0;

				rate = rate < 63 ? rate : 63;
				with_code(kc);
				wo(0, 0, 0x50, ks << 6 | 31);
				run(1);
				wo(0, 0, 0x70, r);
				for (unsigned t = 0; t < 8; t++) {
					unsigned tick = t << shift_of[rate / 4];

					md.fm.ticks = (uint16_t)tick;
					md.fm.third = 0;
					OP(0, 0)->level = 0;
					run(1);
					all = all * 9 + OP(0, 0)->level;
					want = want * 9 + (rate < 2 ? 0 : moved(rate, tick));
				}
				check("rate from R, KS and KC", all, want);
			}
	/* the time of Nemesis' slowest decay, with one tick in 3 samples (113): 2 x 2048 ticks for a step */
	with_code(0);
	wo(0, 0, 0x70, 1);
	run(4096 * 3 * 4 + 1);
	check("rate 2", OP(0, 0)->level, 4);
	/* the fastest: 8 in a tick, so 128 ticks are all (113) */
	with_code(0);
	wo(0, 0, 0x70, 31);
	run(127 * 3 + 1);
	check("rate 62", OP(0, 0)->level, 0x3ff);
	with_code(0);
	wo(0, 0, 0x70, 31);
	run(126 * 3 + 1);
	check("rate 62, one tick less", OP(0, 0)->level, 127 * 8);
	done("rates (62, 63, 112-114)");
}

static void phases(void)
{
	/* (115), worked out by hand: each step takes a sixteenth of level + 1, rounded up */
	static const uint16_t at48[] = {
		959, 899, 842, 789, 739, 692, 648, 607, 569, 533, 499, 467, 437, 409, 383, 359, 336
	};
	static const uint16_t at60[] = { 511, 255, 127, 63, 31, 15, 7, 3, 1, 0 };
	fm_op_t *o = OP(0, 0);

	with_code(0);
	keys(0, 0);
	wo(0, 0, 0x50, 24);
	run(3);
	o->level = 0x3ff;
	keys(0, 15);
	for (unsigned i = 0; i < 17; i++) {
		run(1);
		check("attack at rate 48", o->level, at48[i]);
		run(2);
	}
	keys(0, 0);
	run(3);
	wo(0, 0, 0x50, 30);
	wo(0, 0, 0x60, 31);
	wo(0, 0, 0x80, 0xff);
	o->level = 0x3ff;
	keys(0, 15);
	for (unsigned i = 0; i < 10; i++) {
		check("still attack", i ? o->state : FM_ATTACK, FM_ATTACK);
		run(1);
		check("attack at rate 60: 10 steps", o->level, at60[i]);
		run(2);
	}
	run(1);
	check("then decay", o->level, 8);
	/* (116) */
	keys(0, 0);
	run(1);
	o->level = 0x3ff;
	wo(0, 0, 0x50, 31);
	wo(0, 0, 0x60, 0);
	md.fm.third = 1;
	keys(0, 15);
	run(1);
	check("rate 62: at once, also between two ticks", o->level, 0);
	keys(0, 0);
	run(1);
	o->level = 0x3ff;
	wo(0, 0, 0x50, 30);
	keys(0, 15);
	run(4);
	wo(0, 0, 0x50, 31);
	o->level = 200;
	run(30);
	check("rate 62 on the way: it stops", o->level, 200);
	wo(0, 0, 0x50, 30);
	run(3);
	check("and goes on", o->level, 200 - (201 * 8 + 15) / 16);
	/* AR 0 (59) */
	start();
	loud(0);
	wo(0, 0, 0x50, 0);
	run(300);
	check("AR 0: silent", o->level, 0x3ff);

	/* decay to SL (58, 117) */
	for (unsigned sl = 0; sl < 16; sl++) {
		unsigned want = sl < 15 ? sl * 32 : 0x3e0;	/* (119) */

		with_code(0);
		wo(0, 0, 0x60, 31);
		wo(0, 0, 0x70, 0);
		wo(0, 0, 0x80, sl << 4 | 15);
		run(500);
		check("SL", o->level, want);
		check("sustain", o->state, FM_SUSTAIN);
		wo(0, 0, 0x80, 0xff);
		run(30);
		check("SL no longer counts (117)", o->level, want);
	}
	with_code(0);
	wo(0, 0, 0x60, 31);
	wo(0, 0, 0x80, 0x1f);
	md.fm.third = 1;
	run(1);
	o->level = 30;
	run(6);
	check("behind SL, not clamped (117)", o->level, 38);
	wo(0, 0, 0x70, 31);
	run(3);
	check("sustain rate from there on", o->level, 46);
	wo(0, 0, 0x70, 0);
	run(30);
	check("SR 0 (59)", o->level, 46);
	wo(0, 0, 0x70, 24);
	run(3);
	check("a new rate counts at once (117)", o->level, 47);
	run(3 * 1100);
	check("the end", o->level, 0x3ff);
	check("still sustain", o->state, FM_SUSTAIN);
	/* DR 0 (59) */
	with_code(0);
	wo(0, 0, 0x80, 0x1f);
	wo(0, 0, 0x70, 31);
	run(100);
	check("DR 0", o->level, 0);
	check("DR 0: still decay", o->state, FM_DECAY);

	/* release (62): 2 x RR + 1 */
	with_code(0);
	wo(0, 0, 0x80, 0x0b);
	run(1);
	keys(0, 0);
	md.fm.third = 1;
	md.fm.ticks = 0;
	run(3 * 100);
	check("release: rate 46, 6 of 8", o->level, 75);
	check("release", o->state, FM_RELEASE);

	/* TL and KS are no part of the envelope, but of what is heard (60) */
	for (unsigned tl = 0; tl < 128; tl += 9)
		for (unsigned l = 0; l < 0x400; l += 73) {
			with_code(0);
			pitch(0, 0, 0);
			wo(0, 0, 0x40, tl | (l & 64 ? 128 : 0));
			run(1);
			o->phase = 255 << 10;
			o->level = (uint16_t)l;
			run(1);
			check("TL", o->out, top((int)(l + tl * 8) < 0x3ff ? (int)(l + tl * 8) : 0x3ff));
		}
	done("envelope (56-60, 115-119)");
}

static void key_rules(void)
{
	fm_op_t *o = OP(3, 1);

	for (unsigned c = 0; c < 6; c++)
		for (unsigned s = 0; s < 16; s++) {
			start();
			keys(c, s);
			run(1);
			for (unsigned i = 0; i < 24; i++)
				check("which key (26, 102)", md.fm.channel[i / 4].op[i % 4].state != FM_RELEASE,
				      i / 4 == c && (s >> i % 4 & 1));
		}
	start();
	loud(3);
	pitch(3, 4, 1000);
	wo(3, 1, 0x50, 26);
	wo(3, 1, 0x60, 20);
	wo(3, 1, 0x80, 0xf7);
	check("silent before (O13)", o->level, 0x3ff);
	run(1);
	check("the phase starts at 0 (118)", o->phase, 8000);
	run(99);
	check("and goes on", o->phase, 800000);
	keys(3, 15);
	{
		unsigned l = o->level;

		run(1);
		check("on again without off: nothing (102)", o->phase, 808000);
		check("on again without off: envelope", o->level - l <= 8 && o->state != FM_ATTACK, 1);
	}
	keys(3, 0);
	keys(3, 15);
	run(1);
	check("off and on in one sample: nothing (118)", o->phase, 816000);
	keys(3, 0);
	run(1);
	check("off: release at once", o->state, FM_RELEASE);
	check("off: the phase goes on", o->phase, 824000);
	run(30);
	{
		unsigned l;

		md.fm.third = 1;
		run(0);
		l = o->level;
		check("somewhere on the way", l > 0 && l < 0x300, 1);
		keys(3, 15);
		run(1);
		check("the attack starts from there (118)", o->level, l);
		check("attack", o->state, FM_ATTACK);
		check("the phase starts again", o->phase, 8000);
		keys(3, 0);
		run(1);
		check("off in the attack", o->state, FM_RELEASE);
		check("off in the attack: from there (67)", o->level, l);
	}
	done("keys (26-28, 67, 102, 118)");
}

/* SSG-EG */
static void shapes(void)
{
	/* the volume early and late in each of three runs, 32 steps a tick: < falls, > rises, S silent, L loud (O18) */
	static const char *const shape[8] = { "<<<", "<SS", "<><", "<LL", ">>>", ">LL", "><>", ">SS" };
	fm_op_t *o = OP(0, 0);

	for (unsigned n = 0; n < 8; n++) {
		start();
		loud(0);
		wo(0, 0, 0x60, 31);
		wo(0, 0, 0x80, 0xff);
		wo(0, 0, 0x90, 8 | n);
		for (unsigned t = 0; t < 48 * 3; t++) {
			unsigned at = t % 48;
			char is = shape[n][t / 48];
			int level = 32 * (at == 6 ? 3 : 14);

			o->phase = 255 << 10;
			run(1);
			if (at != 6 && at != 40)
				continue;
			check("shape", o->out,
			      is == 'S' ? 0 : is == 'L' ? 0x1fe8 : top(is == '<' ? level : 512 - level));
		}
	}
	/* the end of a run (122): one sample at 0x200, then again */
	start();
	loud(0);
	wo(0, 0, 0x60, 31);
	wo(0, 0, 0x80, 0xff);
	wo(0, 0, 0x90, 8);
	pitch(0, 1, 7);
	run(45);
	check("before the end", o->level, 480);
	run(1);
	check("the end", o->level, 0x200);
	check("the phase until then", o->phase, 46 * 7);
	o->phase = 255 << 10;
	run(1);
	check("again: loud at once", o->level, 0);
	check("again: the phase starts at 0 (122)", o->out, by_formula(0, 0));
	run(1);
	check("again: the phase goes on", o->phase, 14);
	/* with a slow attack: the phase stands as long as it is over 0x200; it starts from there (O18) */
	wo(0, 0, 0x50, 24);
	run(3 * 16 - 2);
	check("the end, attack 48", o->level, 0x200);
	run(1);
	check("attack from there", o->state, FM_ATTACK);
	check("attack from there: not clamped", o->level, 0x200);
	check("the phase stands", o->phase, 7);
	run(1);
	check("the phase stands still", o->phase, 7);
	run(1);
	check("the attack as always, not 4 times (120)", o->level, 0x200 - 33);
	/* alternate with a slow attack: over and over (122) */
	start();
	loud(0);
	wo(0, 0, 0x50, 0);
	wo(0, 0, 0x90, 8 | 2);
	pitch(0, 1, 7);
	for (unsigned i = 1; i < 6; i++) {
		run(1);
		check("turned in every sample", o->turned, i & 1);
		check("the phase goes on", o->phase, i * 7);
	}
	/* release (120, 121, 122): 4 times as fast, 0x21 and then silence; not upside down */
	for (unsigned n = 0; n < 8; n++) {
		start();
		loud(0);
		wo(0, 0, 0x80, 0x0b);
		wo(0, 0, 0x90, 8 | n);
		run(1);
		keys(0, 0);
		run(1);
		o->level = 0x1f8;
		md.fm.third = 0;
		md.fm.ticks = 1;	/* a tick with a step at rate 46 (114) */
		o->phase = 255 << 10;
		run(1);
		check("release: 4 a step", o->level, 0x1fc);
		check("release: 0x21", o->out, 0x21);
		run(3);
		check("release: 0x200", o->level, 0x200);
		run(1);
		check("release: then silent", o->level, 0x3ff);
		check("release: then 0", o->out, 0);
	}
	/* key off while upside down (123) */
	start();
	loud(0);
	wo(0, 0, 0x60, 0);
	wo(0, 0, 0x80, 0xff);
	wo(0, 0, 0x90, 8 | 4);
	run(1);
	o->level = 0x120;
	md.fm.third = 1;
	o->phase = 255 << 10;
	run(1);
	check("upside down", o->out, top(0xe0));
	keys(0, 0);
	run(0);
	md.fm.third = 1;
	run(1);
	check("off: the same is heard", o->out, top(0xe0));
	check("off: the level is that", o->level, 0xe0);
	keys(0, 15);
	o->turned = 1;
	wo(0, 0, 0x90, 8 | 6);
	run(1);
	check("on: not turned", o->turned, 0);
	/* 0x250 upside down is 0x3b0 (121) */
	wo(0, 0, 0x90, 8 | 5);
	o->level = 0x250;
	o->phase = 255 << 10;
	md.fm.third = 1;
	run(1);
	check("0x250 upside down", o->out, top(0x3b0));
	wo(0, 0, 0x60, 31);
	run(9);
	check("held: it does not go on (122)", o->level, 0x250);
	/* bit 3 off: nothing of all this (69) */
	wo(0, 0, 0x90, 7);
	run(3);
	check("off: goes on", o->level, 0x258);
	o->level = 0x100;
	md.fm.third = 1;
	o->phase = 255 << 10;
	run(1);
	check("off: not upside down", o->out, top(0x100));
	done("SSG-EG (69, 120-123)");
}

/* n x sine, rounded, by hand with 50 digits (125) */
static const uint8_t quarter[8][8] = {
	{ 0 }, { 0, 0, 0, 1, 1, 1, 1, 1 }, { 0, 0, 1, 1, 2, 2, 2, 2 }, { 0, 1, 1, 2, 2, 3, 3, 3 },
	{ 0, 1, 2, 2, 3, 4, 4, 4 }, { 0, 1, 3, 4, 5, 5, 6, 6 }, { 0, 3, 5, 7, 9, 11, 12, 12 },
	{ 0, 5, 10, 15, 19, 22, 23, 24 }
};

static void slow_waves(void)
{
	static const double hertz[8] = { 3.98, 5.56, 6.02, 6.37, 6.88, 9.63, 48.1, 72.2 };	/* (72) */
	static const double cents[8] = { 0, 3.4, 6.7, 10, 14, 20, 40, 80 };			/* (75) */
	fm_op_t *o = OP(2, 0);

	for (unsigned s = 0; s < 8; s++) {
		unsigned n = (unsigned)(8e6 / 144 / hertz[s] / 128 + 0.5), wrong = 0;

		start();
		run(5);
		check("off: it stands", md.fm.lfo_step, 0);
		w(0, 0x22, 8 | s);
		for (unsigned i = 1; i <= n * 200; i++) {
			run(1);
			wrong += md.fm.lfo_step != i / n % 128;
		}
		check("speed", wrong, 0);
		w(0, 0x22, s);
		run(1);
		check("off: back to 0", md.fm.lfo_step, 0);
		w(0, 0x22, 8 | s);
		run(n - 1);
		check("on again: from the start", md.fm.lfo_step, 0);
		run(1);
		check("on again: first step", md.fm.lfo_step, 1);
	}
	/* volume (76, 124): 126 at step 0, 0 at 63 and 64; AMS takes 0, 1/8, 1/2, all */
	start();
	loud(2);
	w(0, 0xb2, 7);
	wo(2, 0, 0x60, 0x80);
	wo(2, 0, 0x40, 10);
	w(0, 0x22, 8);
	run(1);
	for (unsigned ams = 0; ams < 4; ams++)
		for (int i = 0; i < 128; i++) {
			static const int part[4] = { 0, 8, 2, 1 }, most[4] = { 0, 15, 63, 126 };
			int a = i < 64 ? 126 - 2 * i : 2 * (i - 64);

			w(0, 0xb6, 0xc0 | ams << 4);
			md.fm.lfo_step = (uint8_t)i;
			o->phase = OP(2, 1)->phase = 255 << 10;
			run(1);
			check("volume", o->out, top(80 + (ams ? a / part[ams] : 0)));
			check("only with the bit in $60 (79)", OP(2, 1)->out, top(0));
			if (i == 0)
				check("the range (75)", o->out, top(80 + most[ams]));
		}
	w(0, 0x22, 0);
	w(0, 0xb6, 0xf0);
	run(1);
	o->phase = 255 << 10;
	run(1);
	check("off: at its quietest (124)", o->out, top(80 + 126));
	/* pitch (125).  In block 2 the step is F in halves */
	start();
	loud(2);
	w(0, 0x22, 8);
	for (unsigned pms = 0; pms < 8; pms++) {
		w(0, 0xb6, 0xc0 | pms);
		for (unsigned bit = 0; bit < 11; bit++) {
			pitch(2, 2, 1u << bit);
			for (unsigned i = 0; i < 128; i += 3) {
				unsigned p = i / 4, q = p % 16 < 8 ? p % 16 : 15 - p % 16;
				int by = quarter[pms][q] * 4 / (1 << (10 - bit));

				md.fm.lfo_step = (uint8_t)i;
				check("pitch", moves(2, 0), (2 << bit) + (p < 16 ? by : -by));
			}
		}
		if (pms) {		/* Yamaha's cents (75, 77), to 4 of a hundred */
			double c = 1200 * log2(1 + quarter[pms][7] / 512.0) / cents[pms];

			check("cents", c > 0.96 && c < 1.04, 1);
		}
	}
	/* each bit is cut by itself.  PMS 3: 3 x 4 is 12, 6, 3, 1, 0, 0, 0 */
	w(0, 0xb6, 0xc3);
	md.fm.lfo_step = 30;
	pitch(2, 2, 0x3f0);
	check("each bit by itself", moves(2, 0), 0x7e0 + 10);
	w(0, 0xb6, 0xc7);
	/* PMS 7: 24 x 4 is 96, 48, 24, 12, 6, 3, 1, sum 190 */
	md.fm.lfo_step = 30;
	pitch(2, 2, 0x3ff);
	check("all bits but the highest", moves(2, 0), 0x7fe + 94);
	md.fm.lfo_step = 30;
	pitch(2, 2, 0x7ff);
	check("over the top: round (125)", moves(2, 0), (0xffe + 190) & 0xfff);
	md.fm.lfo_step = 30;
	pitch(2, 4, 1020);		/* it becomes more than 1024 */
	wo(2, 0, 0x30, 0x31);
	check("KC is that of the written F (107)", moves(2, 0) - (2040 + 94) * 4, 8);
	w(0, 0x22, 0);
	run(1);
	check("off: no change", moves(2, 0), 1020 * 8 + 8);
	done("LFO (72-79, 107, 124, 125)");
}

static void third_channel(void)
{
	for (unsigned mode = 0; mode < 4; mode++)
		for (unsigned c = 2; c < 6; c += 3) {
			static const unsigned f[4] = { 111, 222, 333, 444 };	/* of S1 to S4 */
			unsigned half = c / 3;

			start();
			loud(c);
			w(0, 0x27, mode << 6);
			/* (109): S1 has $A9 and $AD, S2 $AA and $AE, S3 $A8 and $AC, S4 $A2 and $A6 */
			w(half, 0xad, 1 << 3 | f[0] >> 8);
			w(half, 0xa9, f[0] & 0xff);
			w(half, 0xae, 1 << 3 | f[1] >> 8);
			w(half, 0xaa, f[1] & 0xff);
			w(half, 0xac, 1 << 3 | f[2] >> 8);
			w(half, 0xa8, f[2] & 0xff);
			w(half, 0xa6, 1 << 3 | f[3] >> 8);
			w(half, 0xa2, f[3] & 0xff);
			run(1);
			for (unsigned s = 0; s < 4; s++)
				check("four frequencies (48, 49, 109)", OP(c, s)->phase, mode && c == 2 ? f[s] : f[3]);
		}
	/* its own key code for detune and rates (107) */
	start();
	loud(2);
	w(0, 0x27, 0x40);
	w(0, 0xad, 5 << 3);
	w(0, 0xa9, 0);
	pitch(2, 2, 0);
	wo(2, 0, 0x30, 0x31);
	wo(2, 3, 0x30, 0x31);
	run(1);
	check("detune of S1, KC 20", OP(2, 0)->phase, 11);
	check("detune of S4, KC 8", OP(2, 3)->phase, 4);
	wo(2, 0, 0x50, 0xc0 | 31);
	wo(2, 0, 0x70, 14);			/* 28 + 20 = 48: one in each tick; with KC 8 it is 36 */
	OP(2, 0)->level = 0;
	run(30);
	check("rate of S1", OP(2, 0)->level, 10);

	/* CSM (110, 111): timer A, 24 samples */
	for (unsigned mode = 0; mode < 4; mode++) {
		unsigned wrong = 0, starts = 0;

		start();
		loud(2);
		loud(1);
		keys(2, 0);
		keys(1, 0);
		w(0, 0x24, 1000 >> 2);
		w(0, 0x25, 1000 & 3);
		w(0, 0x27, mode << 6 | 1);	/* the flag is not enabled (open) */
		for (unsigned i = 0; i < 100; i++) {
			int want = mode == 2 && i && i % 24 == 0;

			run(1);
			for (unsigned s = 0; s < 4; s++)
				wrong += (OP(2, s)->state != FM_RELEASE) != want;
			wrong += OP(1, 0)->state != FM_RELEASE;
			starts += OP(2, 0)->state != FM_RELEASE;
		}
		check("CSM: on for one sample after each overflow", wrong, 0);
		check("CSM: how often", starts, mode == 2 ? 4 : 0);
	}
	/* the shortest time: the note stands (111) */
	start();
	loud(2);
	pitch(2, 1, 3);
	keys(2, 0);
	w(0, 0x24, 0xff);
	w(0, 0x25, 3);
	w(0, 0x27, 0x81);
	w(0, 0xad, 1 << 3);
	w(0, 0xa9, 3);
	run(41);
	check("CSM: stays on", OP(2, 0)->phase, 40 * 3);
	keys(2, 15);
	run(1);
	check("CSM and $28 together: no new start", OP(2, 0)->phase, 41 * 3);
	w(0, 0x27, 0x01);
	run(1);
	check("CSM off, $28 on: still on", OP(2, 0)->phase, 42 * 3);
	keys(2, 0);
	run(1);
	check("both off", OP(2, 0)->state, FM_RELEASE);
	w(0, 0x27, 0x81);
	run(1);
	check("CSM on", OP(2, 0)->state != FM_RELEASE, 1);
	w(0, 0x27, 0x41);
	run(1);
	check("CSM off: the key goes, too", OP(2, 0)->state, FM_RELEASE);
	done("channel 3, CSM (48-53, 107, 109-111)");
}

static unsigned flags(void) { return fm_read(0, md.sound_clock) & 3; }

static void timer_rules(void)
{
	static const unsigned na[] = { 0, 1, 512, 1020, 1023 };

	for (unsigned i = 0; i < 5; i++) {
		unsigned n = 1024 - na[i];		/* samples (127) */

		start();
		w(0, 0x24, na[i] >> 2);
		w(0, 0x25, na[i] & 3);
		w(0, 0x27, 5);
		run(n - 1);
		check("A: not yet", flags(), 0);
		run(1);
		check("A: now", flags(), 1);
		w(0, 0x27, 0x15);
		check("A: reset", flags(), 0);
		run(n - 1);
		check("A: the second time, not yet", flags(), 0);
		run(1);
		check("A: the second time", flags(), 1);
		run(3 * n);
		check("A: stays until the reset", flags(), 1);
		w(0, 0x27, 0x25);
		check("A: the reset of B does nothing", flags(), 1);
	}
	for (unsigned nb = 0; nb < 256; nb += 51) {
		unsigned n = (256 - nb) * 16;

		start();
		w(0, 0x26, nb);
		w(0, 0x27, 0x0a);
		run(n - 1);
		check("B: not yet", flags(), 0);
		run(1);
		check("B: now", flags(), 2);
		w(0, 0x27, 0x1a);
		check("B: the reset of A does nothing", flags(), 2);
		w(0, 0x27, 0x2a);
		check("B: reset", flags(), 0);
		run(n - 1);
		check("B: the second time, not yet", flags(), 0);
		run(1);
		check("B: the second time", flags(), 2);
	}
	/* (87) */
	start();
	w(0, 0x24, 0xff);
	w(0, 0x26, 0xff);
	w(0, 0x27, 3);
	run(64);
	check("not enabled: no flag", flags(), 0);
	w(0, 0x27, 0x0f);
	run(16);
	check("both", flags(), 3);
	w(0, 0x27, 0);
	run(40);
	check("both stopped: the flags stay", flags(), 3);
	w(0, 0x27, 0x30);
	check("both reset", flags(), 0);
	/* (87): stopped it stands; the start of the counter: open */
	w(0, 0x24, 0);
	w(0, 0x25, 0);
	w(0, 0x27, 5);
	run(1000);
	w(0, 0x27, 4);
	run(100);
	check("stopped", flags(), 0);
	w(0, 0x27, 5);
	run(1023);
	check("on again: from the start (open)", flags(), 0);
	run(1);
	check("on again: from the start, end (open)", flags(), 1);
	w(0, 0x27, 0x15);
	run(500);
	w(0, 0x24, 0x80);			/* 512 */
	w(0, 0x27, 0x15);
	run(523);
	check("a new number waits (open)", flags(), 0);
	run(1);
	check("until the overflow", flags(), 1);
	w(0, 0x27, 0x15);
	run(511);
	check("then it counts, not yet", flags(), 0);
	run(1);
	check("then it counts", flags(), 1);
	done("timers (84-87, 127)");
}

static void status(void)
{
	uint32_t t = 0xffffff00;

	start();
	md.sound_clock = t;
	md.fm.busy = t;
	for (unsigned p = 0; p < 4; p++)
		check("free", fm_read(p, t), 0);
	fm_write(0, 0x30, t);
	fm_write(2, 0x30, t);
	check("a number does not make it busy (99)", fm_read(0, t), 0);
	for (unsigned p = 1; p < 4; p += 2) {
		fm_write(p, 0, t);
		for (unsigned q = 0; q < 4; q++) {
			check("busy (99)", fm_read(q, t), 0x80);
			check("busy: 32 x 6 clocks", fm_read(q, t + 1343), 0x80);
			check("busy: and no more", fm_read(q, t + 1344), 0);
		}
		t += 5000;
	}
	/* a clock that is kept must not get old: md.h.  2^31 clocks are 40 s */
	start();
	w(0, 0x30, 0);
	for (unsigned i = 0; i < 9; i++) {
		for (unsigned k = 0; k < 500000; k += 1000) {
			md.sound_clock += 999 * MCLK_FM;	/* nothing else depends on the clock */
			run(1);
		}
		check("busy long ago", fm_read(0, md.sound_clock), 0);
	}
	done("busy and status (99)");
}

/* what the fast Z80 (z80_mips.py) knows of the status without asking: a write of an address changes nothing; one of
 * data makes it busy for exactly 1344 clocks from its own clock; only the registers 24-27 touch the flags or the time
 * until which they stay (fm_same, asked once more with the clock that came out if that is only the end of busy) */
static void known_reads(void)
{
	static const uint8_t timers[4] = { 0x5a, 0x02, 0xc4, 0x3f };
	unsigned r = 7, address = 0x100, all = 1, later = 1;

	start();
	for (unsigned i = 0; i < 4; i++)
		w(0, 0x24 + i, timers[i]);
	for (unsigned i = 0; i < 60000; i++) {
		uint32_t now = md.sound_clock + i % MCLK_FM, free = md.fm.busy, until = fm_same(now), end;
		unsigned port, v, was = fm_read(0, now) & 3;

		if (!md_past(now, free) && until == free)
			until = fm_same(until);
		r = r * 1103515245 + 12345;
		port = r >> 16 & 3;
		v = r >> 18 & 0xff;
		if (!(port & 1)) {
			v = r >> 26 & 3 ? v : 0x20 | (v & 15);
			address = port << 7 | v;
		} else if (address - 0x24 < 4) {
			v = address == 0x27 ? v | 5 : v;	/* timer A goes on */
		}
		fm_write(port, (uint8_t)v, now);
		if (port & 1)
			free = now + 1344;
		all &= md.fm.busy == free || (md_past(now, md.fm.busy) && md_past(now, free));
		if (!(port & 1) || address - 0x24 >= 4) {
			all &= fm_read(0, now) == ((md_past(now, free) ? 0 : 0x80) | was);
			end = fm_same(now);
			if (!md_past(now, free) && end == free)
				end = fm_same(end);
			later &= end == until;
		}
		if (r >> 28 == 0)
			run(1 + (r >> 8 & 7));
	}
	check("the status after any write", all, 1);
	check("until when the flags stay", later, 1);
	done("what the fast Z80 knows of the status");
}

static void way_out(void)
{
	start();
	run(3);
	check("silent", out[0] || out[1], 0);
	for (unsigned c = 0; c < 6; c++)
		for (unsigned lr = 0; lr < 4; lr++)
			for (int up = 0; up < 2; up++) {
				start();
				loud(c);
				w(c / 3, 0xb0 + c % 3, 7);
				w(c / 3, 0xb4 + c % 3, lr << 6);
				run(1);
				for (unsigned s = 0; s < 4; s++)
					OP(c, s)->phase = (up ? 255 : 512 + 255) << 10;
				run(1);
				/* (129): four times the loudest, limited to 9 bits; in 14 bits 8160 and -8192 */
				check("left, limited", out[0], lr & 2 ? (up ? 8160 : -8192) : 0);
				check("right, limited", out[1], lr & 1 ? (up ? 8160 : -8192) : 0);
			}
	start();
	loud(0);
	w(0, 0xb0, 7);
	run(1);
	for (unsigned s = 0; s < 4; s++) {
		wo(0, s, 0x40, 64);		/* 0x200: 31 of 8191 */
		OP(0, s)->phase = 255 << 10;
	}
	run(1);
	check("cut before the sum (129)", out[0], 0);
	for (unsigned s = 0; s < 4; s++)
		OP(0, s)->phase = (512 + 255) << 10;
	run(1);
	check("cut before the sum, below 0", out[0], -4 * 32);
	/* all channels, all at the top: they are not limited together (95) */
	start();
	for (unsigned c = 0; c < 6; c++) {
		loud(c);
		w(c / 3, 0xb0 + c % 3, 7);
	}
	run(1);
	for (unsigned c = 0; c < 24; c++)
		md.fm.channel[c / 4].op[c % 4].phase = 255 << 10;
	run(1);
	check("six channels", out[0], 6 * 8160);

	/* the sample channel (80-82, 126) */
	start();
	loud(5);
	w(1, 0xb2, 7);
	pitch(5, 1, 77);
	w(0, 0x2a, 0x80);
	run(2);
	for (unsigned s = 0; s < 4; s++)
		OP(5, s)->phase = 255 << 10;
	run(1);
	check("not on: channel 6", out[0], 8160);
	w(0, 0x2b, 0x80);
	run(1);
	check("on: $80 is the middle", out[0], 0);
	check("channel 6 goes on (O8)", OP(5, 0)->phase, (255 << 10) + 2 * 77);
	for (unsigned v = 0; v < 256; v += 17) {
		w(0, 0x2a, v);
		run(1);
		check("samples", out[0], ((int)v - 128) * 64);
	}
	w(1, 0xb6, 0x40);
	run(1);
	check("L and R count, left", out[0], 0);
	check("L and R count, right", out[1], 127 * 64);
	w(0, 0x2b, 0x7f);
	w(1, 0xb6, 0xc0);
	for (unsigned s = 0; s < 4; s++)
		OP(5, s)->phase = 255 << 10;
	run(1);
	check("off by bit 7", out[0], 8160);
	/* after a reset (O13): the first sound needs no $B4 */
	start();
	loud(0);
	w(0, 0xb0, 7);
	pitch(0, 4, 1000);
	run(20);
	check("L and R are on after a reset", out[0] && out[0] == out[1], 1);
	start();
	w(0, 0x2b, 0x80);
	run(1);
	check("no click when samples begin after a reset", out[0], 0);
	done("way out, sample channel (80-83, 126, 129)");
}

static uint32_t dice;
static uint32_t roll(void)
{
	dice = dice * 1664525 + 1013904223;
	return dice >> 8;
}

/* ---- a second chip ----
 * Worked out anew from the facts, in another way: the registers stay as they were written, everything is calculated
 * from them in every sample, with formulas and typed tables, and the operators come one after the other in the 24
 * places of the chip (96).  It is slow, and it has to agree in every sample with any program. */
static struct {
	uint8_t reg[2][256], key[6];		/* key: bits 0 to 3 for S1 to S4 */
	unsigned number, held, held3, pitch[6], pitch3[3];
	struct { int level, state, turned, on, phase, out[2]; } op[6][4];	/* out: the last, and the one before */
	unsigned samples, lfo_count, lfo_step, a, b, csm, flags;
} two;
#define TWO(c, s) (&two.op[c][s])

/* a register of an operator, "bits" from bit "low" on */
static int two_reg(unsigned c, unsigned s, unsigned r, unsigned low, unsigned bits)
{
	static const uint8_t at[4] = { 0, 8, 4, 12 };			/* (101) */

	return two.reg[c / 3][r + at[s] + c % 3] >> low & ((1 << bits) - 1);
}
static unsigned two_mode(void) { return two.reg[0][0x27] >> 6; }
static unsigned two_pitch(unsigned c, unsigned s)
{
	static const uint8_t at[3] = { 1, 2, 0 };			/* S1 $A9, S2 $AA, S3 $A8 (109) */

	return c == 2 && two_mode() && s < 3 ? two.pitch3[at[s]] : two.pitch[c];
}
static unsigned two_code(unsigned c, unsigned s)			/* (43) */
{
	unsigned p = two_pitch(c, s), f11 = p >> 10 & 1, f10 = p >> 9 & 1, f9 = p >> 8 & 1, f8 = p >> 7 & 1;

	return p >> 11 << 2 | f11 << 1 | (f11 ? f10 | f9 | f8 : f10 & f9 & f8);
}
static unsigned two_rate(unsigned c, unsigned s)			/* (62, 63) */
{
	int state = TWO(c, s)->state, r = state == FM_RELEASE ? two_reg(c, s, 0x80, 0, 4) * 2 + 1 :
		two_reg(c, s, 0x50 + 16 * (unsigned)state, 0, 5);

	r = r ? r * 2 + (int)two_code(c, s) / (1 << (3 - two_reg(c, s, 0x50, 6, 2))) : 0;
	return r > 63 ? 63 : (unsigned)r;
}
static int two_moves(unsigned c, unsigned s)				/* (45, 106, 125) */
{
	unsigned p = two_pitch(c, s), at = two.lfo_step / 4, up = at % 16, pms = two.reg[c / 3][0xb4 + c % 3] & 7;
	int f = p & 0x7ff, by = 0, step, dt = two_reg(c, s, 0x30, 4, 3), mul = two_reg(c, s, 0x30, 0, 4);
	unsigned kc = two_code(c, s);

	for (unsigned bit = 4; bit < 11; bit++)
		by += f >> bit & 1 ? quarter[pms][up < 8 ? up : 15 - up] * 4 / (1 << (10 - bit)) : 0;
	step = (2 * f + (at < 16 ? by : -by) + 4096) % 4096 * (1 << (p >> 11)) / 4;
	by = dt & 3 ? amount[kc < 28 ? kc : 28][(dt & 3) - 1] : 0;
	step = (step + (dt < 4 ? by : -by) + 0x20000) % 0x20000;
	return mul ? step * mul % 0x100000 : step / 2;
}
static int two_turned(unsigned c, unsigned s)				/* (121) */
{
	return two_reg(c, s, 0x90, 3, 1) && TWO(c, s)->state != FM_RELEASE &&
		two_reg(c, s, 0x90, 2, 1) + TWO(c, s)->turned == 1;
}
static void two_attack(unsigned c, unsigned s)				/* (116) */
{
	TWO(c, s)->state = FM_ATTACK;
	if (two_rate(c, s) >= 62)
		TWO(c, s)->level = 0;
}
static void two_next(unsigned c, unsigned s)				/* (117, 119) */
{
	int sl = two_reg(c, s, 0x80, 4, 4);

	if (TWO(c, s)->state == FM_ATTACK && TWO(c, s)->level == 0)
		TWO(c, s)->state = FM_DECAY;
	if (TWO(c, s)->state == FM_DECAY && TWO(c, s)->level >= (sl == 15 ? 0x3e0 : sl * 0x20))
		TWO(c, s)->state = FM_SUSTAIN;
}
static void two_envelope(unsigned c, unsigned s)
{
	int on = two.key[c] >> s & 1, ssg = two_reg(c, s, 0x90, 0, 4), alternate = ssg >> 1 & 1, hold = ssg & 1;

	if (c == 2 && two.csm && two_mode() == 2)			/* (110, 111) */
		on = 1;
	if (on && !TWO(c, s)->on) {					/* (118) */
		TWO(c, s)->phase = TWO(c, s)->turned = 0;
		two_attack(c, s);
		two_next(c, s);
	} else if (!on && TWO(c, s)->on) {				/* (123) */
		if (two_turned(c, s))
			TWO(c, s)->level = (0x200 - TWO(c, s)->level) & 0x3ff;
		TWO(c, s)->state = FM_RELEASE;
	}
	TWO(c, s)->on = on;
	if (ssg & 8 && TWO(c, s)->level >= 0x200) {			/* (122) */
		if (alternate && !(hold && TWO(c, s)->turned))
			TWO(c, s)->turned = !TWO(c, s)->turned;
		if (!alternate && !hold)
			TWO(c, s)->phase = 0;
		if (!hold && (TWO(c, s)->state == FM_DECAY || TWO(c, s)->state == FM_SUSTAIN)) {
			two_attack(c, s);
			two_next(c, s);
		} else if (TWO(c, s)->state != FM_ATTACK && !two_turned(c, s))
			TWO(c, s)->level = 0x3ff;
	}
	if (two.samples % 3 == 0) {					/* (112 to 115, 120) */
		unsigned rate = two_rate(c, s);
		int n = (int)moved(rate, two.samples / 3), level = TWO(c, s)->level;

		if (TWO(c, s)->state == FM_ATTACK)
			level -= rate < 62 ? ((level + 1) * n + 15) / 16 : 0;
		else
			level += ssg & 8 ? level < 0x200 ? 4 * n : 0 : n;
		TWO(c, s)->level = level < 0x3ff ? level : 0x3ff;
		two_next(c, s);
	}
}
static int two_quiet(unsigned c, unsigned s)				/* (79, 121, 124) */
{
	static const int part[4] = { 1000, 8, 2, 1 };
	int at = (int)two.lfo_step, a = at < 64 ? 126 - 2 * at : 2 * (at - 64), level = TWO(c, s)->level;

	if (two_turned(c, s))
		level = (0x200 - level) & 0x3ff;
	level += 8 * two_reg(c, s, 0x40, 0, 7);
	if (two_reg(c, s, 0x60, 7, 1))
		level += a / part[two.reg[c / 3][0xb4 + c % 3] >> 4 & 3];
	return level < 0x3ff ? level : 0x3ff;
}
static int down(int v, int by) { return (int)floor((double)v / by); }

/* the operator in one of the 24 places: what was begun 12 places before is ready (96, 105) */
static void two_place(unsigned place, int quiet)
{
	static const uint8_t column[4] = { 0, 2, 1, 3 };		/* S1, S3, S2, S4; and back the same */
	unsigned c = place % 6, s = column[place / 6], connect = two.reg[c / 3][0xb0 + c % 3], fb = connect >> 3 & 7;
	int by = 0, *out = TWO(c, s)->out;

	for (unsigned from = 0; from < 4; from++) {
		unsigned begun = column[from] * 6 + c;

		if (wired(connect & 7, from, s))		/* begun, but not ready: the one before */
			by += TWO(c, from)->out[begun < place && begun + 12 > place];
	}
	by = s ? down(by, 2) : fb ? down(out[0] + out[1], 1 << (10 - fb)) : 0;		/* (104) */
	out[1] = out[0];
	out[0] = by_formula((TWO(c, s)->phase / 1024 + by) & 1023, quiet);
}
static void two_sample(int32_t sides[2])
{
	static const uint8_t length[8] = { 109, 78, 72, 68, 63, 45, 9, 6 };		/* (73) */
	uint8_t *reg = two.reg[0];

	sides[0] = sides[1] = 0;
	for (unsigned c = 0; c < 6; c++)
		for (unsigned s = 0; s < 4; s++)
			two_envelope(c, s);
	for (unsigned place = 0; place < 24; place++) {
		static const uint8_t column[4] = { 0, 2, 1, 3 };

		two_place(place, two_quiet(place % 6, column[place / 6]));
	}
	for (unsigned c = 0; c < 6; c++) {
		int v = 0;

		for (unsigned s = 0; s < 4; s++) {
			/* (129) */
			v += heard(two.reg[c / 3][0xb0 + c % 3] & 7, s) ? down(TWO(c, s)->out[0], 32) : 0;
			TWO(c, s)->phase = (TWO(c, s)->phase + two_moves(c, s)) % 0x100000;
		}
		v = v > 255 ? 255 : v < -256 ? -256 : v;
		if (c == 5 && reg[0x2b] >= 0x80)
			v = 2 * reg[0x2a] - 256;					/* (126) */
		for (unsigned side = 0; side < 2; side++)
			sides[side] += two.reg[c / 3][0xb4 + c % 3] >> (7 - side) & 1 ? 32 * v : 0;
	}
	two.samples++;
	two.lfo_count++;
	if (two.lfo_count >= length[reg[0x22] & 7]) {
		two.lfo_count = 0;
		two.lfo_step = (two.lfo_step + 1) % 128;
	}
	if (!(reg[0x22] & 8))
		two.lfo_count = two.lfo_step = 0;
	two.csm = reg[0x27] & 1 && ++two.a == 1024;					/* (127) */
	if (two.csm) {
		two.a = reg[0x24] * 4u + (reg[0x25] & 3);
		two.flags |= reg[0x27] >> 2 & 1;
	}
	if (two.samples % 16 == 0 && reg[0x27] & 2 && ++two.b == 256) {
		two.b = reg[0x26];
		two.flags |= reg[0x27] >> 2 & 2;
	}
}
static void two_write(unsigned port, uint8_t v)
{
	unsigned half = two.number >> 8, r = two.number & 255, was = two.reg[half][r];

	if (port % 2 == 0) {
		two.number = v + port / 2 * 256;
		return;
	}
	if (half && r < 0x30)
		return;
	two.reg[half][r] = v;
	if (r == 0x28 && v % 4 < 3)
		two.key[v % 4 + (v & 4 ? 3 : 0)] = v >> 4;
	if (r == 0x27) {
		if (v & ~was & 1)
			two.a = two.reg[0][0x24] * 4u + (two.reg[0][0x25] & 3);
		if (v & ~was & 2)
			two.b = two.reg[0][0x26];
		two.flags &= ~(v >> 4) & 3u;
	}
	if (r >= 0xa0 && r < 0xa3)						/* (108) */
		two.pitch[half * 3 + r - 0xa0] = two.held % 64 * 256 + v;
	if (r >= 0xa4 && r < 0xa7)
		two.held = v;
	if (!half && r >= 0xa8 && r < 0xab)
		two.pitch3[r - 0xa8] = two.held3 % 64 * 256 + v;
	if (!half && r >= 0xac && r < 0xaf)
		two.held3 = v;
}
static void two_power(void)
{
	memset(&two, 0, sizeof(two));
	two.reg[0][0x2a] = 0x80;						/* (O13) */
	for (unsigned c = 0; c < 24; c++) {
		two.reg[c / 12][0xb4 + c / 4 % 3] = 0xc0;			/* open (O13) */
		TWO(c / 4, c % 4)->level = 0x3ff;
		TWO(c / 4, c % 4)->state = FM_RELEASE;
	}
}
static void both(unsigned half, unsigned r, unsigned v)
{
	w(half, r, v);
	two_write(half * 2, (uint8_t)r);
	two_write(half * 2 + 1, (uint8_t)v);
}
static long differences(void)
{
	long n = 0;
	int32_t sides[2];

	run(1);
	two_sample(sides);
	n += out[0] != sides[0] || out[1] != sides[1] || (fm_read(0, md.sound_clock) & 3u) != two.flags;
	for (unsigned c = 0; c < 24; c++) {
		const fm_op_t *o = OP(c / 4, c % 4);

		n += o->level != TWO(c / 4, c % 4)->level || o->state != TWO(c / 4, c % 4)->state ||
			(int)o->phase != TWO(c / 4, c % 4)->phase || o->out != TWO(c / 4, c % 4)->out[0];
	}
	return n;
}

static void second_chip(void)
{
	/* a program: any patches, then a write now and then: keys, $22 to $2B, any register, a port alone */
	for (unsigned program = 0; program < 24; program++) {
		static const unsigned often[3] = { 3, 20, 150 };
		long wrong = 0;

		start();
		two_power();
		dice = program * 7919 + 1;
		for (unsigned r = 0x30; r < 0xb7; r++)
			for (unsigned half = 0; half < 2; half++) {
				unsigned v = roll() % 256;

				if (r < 0xa0 && r >> 4 == 4)
					v %= 40;			/* TL: so that something is heard */
				if (r >> 4 == 5)
					v |= roll() % 2 ? 31 : 16;	/* AR */
				if (r >> 4 == 9 && roll() % 3)
					v = 0;				/* SSG-EG in a third of them */
				both(half, r, v);
			}
		for (unsigned c = 0; c < 6; c++) {
			both(c / 3, 0xa4 + c % 3, roll() % 256);
			both(c / 3, 0xa0 + c % 3, roll() % 256);
		}
		both(0, 0x27, program % 4 == 3 ? 0x85 : roll() % 256);
		both(0, 0x24, 0xf0 + roll() % 16);
		for (unsigned i = 0; i < 4000 && !wrong; i++) {
			if (roll() % often[program % 3] == 0)
				switch (roll() % 5) {
				case 0:
				case 1:
					both(0, 0x28, roll() % 256);
					break;
				case 2:
					both(0, 0x22 + roll() % 10, roll() % 256);
					break;
				case 3:
					both(roll() % 2, 0x30 + roll() % 0x88, roll() % 256);
					break;
				case 4: {
					unsigned port = roll() % 4;
					uint8_t v = (uint8_t)roll();

					fm_write(port, v, md.sound_clock);
					two_write(port, v);
				}
				}
			wrong = differences() ? (long)i + 1 : 0;
		}
		check("in this sample the second chip differs", wrong, 0);
	}
	done("any program, beside a second chip");
}

/* any program: a state is all there is, and nothing leaves its bounds */
static unsigned beyond, sounds;
/* some samples, with writes at any time to any register; keys most often.  what is heard is summed up */
static uint32_t play(unsigned samples)
{
	uint32_t sum = 0;

	for (unsigned i = 0; i < samples; i++) {
		if (roll() % 8 == 0)
			w(0, 0x28, roll());
		if (roll() % 2 == 0)
			w(roll() & 1, 0x20 + roll() % 0x98, roll());
		run(1);
		for (unsigned s = 0; s < 2; s++)
			beyond += out[s] < -6 * 8192 || out[s] > 6 * 8160 || out[s] % 32 != 0;
		for (unsigned c = 0; c < 24; c++) {
			const fm_op_t *o = OP(c / 4, c % 4);

			beyond += o->phase > 0xfffff || o->level > 0x3ff || o->state > FM_RELEASE || o->out > 0x1fe8 ||
				o->out < -0x1fe8;
		}
		sounds += out[0] != 0;
		sum = sum * 31 + (uint32_t)out[0] * 7 + (uint32_t)out[1];
	}
	return sum;
}
static void any_program(void)
{
	static md_t kept;
	uint32_t was, first;

	start();
	dice = 1;
	play(20000);
	kept = md;
	was = dice;
	first = play(20000);
	check("bounds", beyond, 0);
	check("most of the time there is something to hear", sounds > 20000, 1);
	start();
	run(1000);
	md = kept;
	dice = was;
	check("the same again from a state", play(20000) == first, 1);
	start();
	dice = 1;
	play(20000);
	check("the same again from the start", memcmp(&kept.fm, &md.fm, sizeof(md.fm)) == 0 && play(20000) == first, 1);
	done("any program: bounds, states");
}

/* fm_same(): until then each read gives the same, and then another one */
static void same_reads(void)
{
	unsigned r = 1;

	start();
	for (unsigned i = 0; i < 3000; i++) {
		uint32_t now, until, far;
		unsigned was, all = 1;

		r = r * 1103515245 + 12345;
		w(0, 0x24, 0xe0 | (r >> 16 & 31));
		w(0, 0x26, 0xfc | (r >> 21 & 3));
		w(0, 0x27, r >> 24 & 63);
		run(r >> 8 & 63);
		if (r >> 14 & 1)
			w(0, 0x40, 0);
		now = md.sound_clock + (r >> 4) % MCLK_FM;
		was = fm_read(0, now);
		until = fm_same(now);
		far = until - now;
		check("it is still to come", far - 1 < 0x8000 * MCLK_FM, 1);
		if (far > 200 * MCLK_FM)
			far = 200 * MCLK_FM;
		while (md.sound_clock + MCLK_FM - now < far) {
			all &= fm_read(0, md.sound_clock + MCLK_FM - 1) == was;
			run(1);
		}
		all &= fm_read(0, now + far - 1) == was;
		check("the same until then", all, 1);
		if (now + far != until)
			continue;
		if (md.sound_clock + MCLK_FM == until)
			run(1);
		check("and another one then", fm_read(0, until) != was, 1);
	}
	done("how long reads stay the same");
}

int main(void)
{
	formulas();
	frequencies();
	registers();
	connections();
	rates();
	phases();
	key_rules();
	shapes();
	slow_waves();
	third_channel();
	timer_rules();
	status();
	same_reads();
	known_reads();
	way_out();
	second_chip();
	any_program();
	printf("%u checks, %u wrong\n", checks, failed);
	return failed != 0;
}

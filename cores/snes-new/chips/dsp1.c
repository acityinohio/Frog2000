/* SPDX-License-Identifier: MIT
 *
 * chips/dsp1.c: the DSP-1 (also 1A and 1B), which calculates for about 17 games: Super Mario Kart, Pilotwings and others.
 *
 * It is a processor of NEC with a program inside.  That program is not in the game and not ours to give, so its commands are
 * rebuilt here.
 *
 * Sources: Fullsnes, "SNES Cart DSP-n/ST010/ST011": where the chip lies, its two ports, 80 behind a finished command.
 * SnesLab, one page for nearly every command: which numbers go in and come out, and the time of the whole.  How the numbers are
 * scaled and cut stands in neither.  It was measured: a small program of our own sent commands to the present core, which was run
 * and not read, and noted the answers (test/dsp1.py).  After that, with the owner's yes, Nintendo's "SNES Development Manual",
 * book II, section 3, was read for facts: the time after each single number, and what 0E means.  Where its formulas and the
 * measured ones do not agree, the measured ones stand here: see dsp1.md.  No source of an emulator and no program or table of
 * the chip was read.  Whether the chip on a console gives the same in the last digit was not checked.
 *
 * Numbers have 16 bits.  Fractions stand for -1 to 1 (8000 to 7FFF), angles for a full turn (0 to FFFF), and what may become
 * large is a fraction and an exponent.
 */
#include <math.h>
#include <string.h>
#include "../chip.h"

typedef struct {			/* what 02 leaves for 06, 0A and 0E */
	int16_t les;			/* from the eye to the screen */
	int16_t sin_a, cos_a;		/* the direction; the angle from straight down, as it was given */
	int16_t sin_z, cos_z;
	int16_t cos_low, cos_low2;	/* the same, not further than is good; with the correction for the rest */
	int16_t cx, cy, ez;		/* where the middle of the screen is on the ground; the height of the eye */
	int16_t n[3], g[3];		/* from the ground to the eye, length 1; the middle of the screen in space */
} view_t;

typedef struct {
	uint32_t ready;			/* sn.clock when the answer is there */
	uint8_t busy;			/* it is not there yet */
	uint8_t phase;			/* what the chip waits for: COMMAND... */
	uint8_t half;			/* one byte of a number is through */
	uint8_t command, at;		/* which number is next */
	uint8_t unused;
	uint16_t dr;			/* the port */
	int16_t in[8], out[4];
	int16_t m[3][3][3];		/* three matrices */
	view_t view;
} dsp1_t;
#define D ((dsp1_t *)(void *)sn.chip)
enum { COMMAND, IN, OUT };

/* ---------------------------------------------------------------- numbers */

static int16_t sine[256], small[256], inverse_of[128];
static uint16_t root[65];

static void tables(void)
{
	/* Roots as measured.  These are one lower than a rounded root */
	static const uint8_t low[] = { 26, 29, 31, 34, 39, 44, 45, 47, 52, 55, 56, 61, 62 };

	for (int i = 0; i < 256; i++) {
		int v = (int)floor(sin(i * 3.14159265358979 / 128) * 32768 + 1e-6);

		sine[i] = (int16_t)(v < 0 ? -(int)floor(-sin(i * 3.14159265358979 / 128) * 32768 + 1e-6) : v > 32767 ? 32767 : v);
		small[i] = (int16_t)(i * 3.1416);
	}
	for (int i = 0; i < 128; i++) {
		int v = ((1 << 30) / (16384 + 128 * i) + 1) >> 1;

		inverse_of[i] = (int16_t)(v > 32767 ? 32767 : v);
	}
	for (int i = 0; i < 65; i++)
		root[i] = (uint16_t)floor(4096 * sqrt(i) + .5);
	for (unsigned i = 0; i < sizeof(low); i++)
		root[low[i]]--;
}

static int mul(int a, int b) { return a * b >> 15; }
static int cut(int v) { return (int16_t)v; }

static int sin_of(int a)
{
	int b = a < 0 ? -a : a, r;

	if (b == 32768)
		return 0;
	r = sine[b >> 8] + mul(small[b & 255], sine[((b >> 8) + 64) & 255]);
	if (r > 32767)
		r = 32767;
	return a < 0 ? -r : r;
}
static int cos_of(int a)
{
	int b = a < 0 ? -a : a, r;

	if (b == 32768)
		return -32768;
	r = sine[((b >> 8) + 64) & 255] - mul(small[b & 255], sine[b >> 8]);
	return r < -32768 ? -32767 : r;
}

/* shifts a number up as far as its sign allows; how far */
static int up(int *v)
{
	int e = 0;

	if (!*v)
		return 15;
	for (; *v >= -16384 && *v < 16384; e++)
		*v *= 2;
	return e;
}
/* the upper half of a sum of products, twice as large, shifted up; how far.  With a shift of 4 the lower half is lost: this is
 * the mistake of the DSP-1 that the DSP-1B does not have */
static int up_sum(uint32_t sum, int *v)
{
	int32_t t = (int32_t)(sum * 2), h = t;
	int e = 0;

	*v = 0;
	if (!t)
		return 0;
	for (; h >= -(1 << 30) && h < 1 << 30; e++)
		h *= 2;
	*v = e == 4 ? (t >> 16) * 16 : h >> 16;
	return e;
}
/* v * 2^e, not further than 16 bits */
static int scale(int v, int e)
{
	int m = v, by = up(&m);

	if (!v || e - by < -15)
		return 0;
	if (e <= 0)
		return v >> (e < -31 ? 31 : -e);
	if (e > 16)
		return v < 0 ? -32767 : 32767;
	v = (int)((uint32_t)v << e);
	return v < -32768 ? -32767 : v > 32767 ? 32767 : v;
}
/* 1 / (v * 2^before) = fraction * 2^e: from a table, and two steps of Newton */
static int nearer(int x, int a) { return (x + mul(x, -mul(a, x))) * 2; }
static int invert(int v, int before, int *e)
{
	int c = v < 0 ? -v : v, x;

	*e = 47;
	if (!v)
		return 32767;
	if (c > 32767)
		c = 32767;
	*e = 1 - before + up(&c);
	if (c == 16384) {
		*e += v < 0;
		return v < 0 ? -16384 : 32767;
	}
	x = nearer(nearer(inverse_of[(c - 16384) >> 7], c), c);
	return v < 0 ? -x : x;
}

/* ---------------------------------------------------------------- the commands */

static void turn(int angle, int16_t *x, int16_t *y)
{
	int s = sin_of(angle), c = cos_of(angle), a = *x, b = *y;

	*x = (int16_t)(mul(b, s) + mul(a, c));
	*y = (int16_t)(mul(b, c) - mul(a, s));
}

static uint32_t squares(const int16_t *v)
{
	return (uint32_t)(v[0] * v[0]) + (uint32_t)(v[1] * v[1]) + (uint32_t)(v[2] * v[2]);
}
static int root_at(int i) { return i < 16 ? inverse_of[i + 112] : root[i]; }	/* below 16 only after an overflow */
static int length(const int16_t *v)
{
	int c, e = up_sum(squares(v), &c), i;

	if (!c)
		return 0;
	if (e & 1)
		c >>= 1;
	i = c >> 9;
	return (root_at(i) + ((root_at(i + 1) - root_at(i)) * (c & 511) >> 9) - (c > 0)) >> (e >> 1);
}

static void matrix(int16_t m[3][3], const int16_t *in)		/* how much, and the angles around z, y and x */
{
	int h = in[0] >> 1, sz = sin_of(in[1]), cz = cos_of(in[1]), sy = sin_of(in[2]), cy = cos_of(in[2]);
	int sx = sin_of(in[3]), cx = cos_of(in[3]), a = mul(h, cz), b = mul(h, sz), c = mul(h, sx), d = mul(h, cx);

	m[0][0] = (int16_t)mul(a, cy);
	m[0][1] = (int16_t)-mul(b, cy);
	m[0][2] = (int16_t)mul(h, sy);
	m[1][0] = (int16_t)(mul(b, cx) + mul(mul(a, sx), sy));
	m[1][1] = (int16_t)(mul(a, cx) - mul(mul(b, sx), sy));
	m[1][2] = (int16_t)-mul(c, cy);
	m[2][0] = (int16_t)(mul(b, sx) - mul(mul(a, cx), sy));
	m[2][1] = (int16_t)(mul(a, sx) + mul(mul(b, cx), sy));
	m[2][2] = (int16_t)mul(d, cy);
}

/* the angles around z, x and y a moment later, when it turns so fast as seen from inside */
static void gyrate(const int16_t *in, int16_t *out)
{
	int az = in[0], ax = in[1], ay = in[2], u = in[3], f = in[4], l = in[5];
	int s = sin_of(ay), c = cos_of(ay), sx = sin_of(ax), v, e, e_sec, k;
	int sec = invert(cos_of(ax), 0, &e_sec);

	e = up_sum((uint32_t)(u * c) - (uint32_t)(f * s), &v);
	out[0] = (int16_t)(az + scale(mul(sec, v), e_sec - e));
	out[1] = (int16_t)(ax + mul(u, s) + mul(f, c));
	e = up_sum((uint32_t)(u * c) + (uint32_t)(f * s), &v);
	k = up(&sx);
	out[2] = (int16_t)(ay + l + scale(-mul(mul(sec, sx), v), e_sec - e - k));
}

/* 02: the view on a level ground.  The eye looks at a point in front of it, and the screen stands between them */
static void view(const int16_t *in, int16_t *out)
{
	/* The angle from straight down is held below about 80 degrees, a little less the higher the eye is, and for the rest the
	 * middle of the screen is moved.  These are measured, one for each exponent of the height */
	static const int16_t most[16] = { 14516, 14519, 14522, 14526, 14528, 14532, 14535, 14538, 14542, 14544, 14548, 14551,
		14554, 14557, 14560, 14564 };
	view_t *w = &D->view;
	int lfe = in[3], les = in[4], az = in[6] == -32768 ? -32767 : in[6], over = 0, beyond = 0;
	int s = sin_of(in[6]), c = cos_of(in[6]), sa = sin_of(in[5]), ca = cos_of(in[5]), z, k, e, x;

	w->les = in[4];
	w->sin_a = (int16_t)sa;
	w->cos_a = (int16_t)ca;
	w->sin_z = (int16_t)s;
	w->cos_z = (int16_t)c;
	w->n[0] = (int16_t)mul(s, -sa);
	w->n[1] = (int16_t)mul(s, ca);
	w->n[2] = (int16_t)mul(c, 32767);
	for (int i = 0; i < 3; i++)
		w->g[i] = (int16_t)(in[i] + mul(lfe, w->n[i]) - mul(les, w->n[i]));
	w->ez = (int16_t)(in[2] + mul(lfe, w->n[2]));

	z = w->ez;
	k = up(&z);
	if (az >= most[k] || az <= -most[k]) {
		beyond = 1;
		over = az < 0 ? az + most[k] : az - most[k];
		if (over >= 0)
			over--;
		az = az < 0 ? 1 - most[k] : most[k];
	}
	s = sin_of(az);
	c = cos_of(az);
	w->cos_low = (int16_t)c;
	x = invert(c, 0, &e);
	x = mul(scale(mul(z, x), e - k), s);
	w->cx = (int16_t)(in[0] + mul(lfe, w->n[0]) + mul(x, sa));
	w->cy = (int16_t)(in[1] + mul(lfe, w->n[1]) - mul(x, ca));
	out[0] = 0;
	if (beyond) {			/* the tangent x + x^3/3 and the secant 1 + x^2/2 + 5x^4/24, with a quarter of pi as 1 */
		int t = cut(~(over * 4));

		out[0] = (int16_t)-mul(les, cut(mul(t, 25736 + mul(t, mul(t, 5292)))));
		t = mul(t, t);
		c = cut(c + mul(c, mul(t, 10106 + mul(t, 2598))));
	}
	w->cos_low2 = (int16_t)c;
	x = invert(s, 0, &e);
	z = mul(les, c);
	k = up(&z);
	z = mul(z, x);
	z = e > k ? -scale(z, e - k) : scale(-z, e - k);
	out[1] = (int16_t)(z > 32767 ? 32767 : z);
	out[2] = w->cx;
	out[3] = w->cy;
}

/* the ground at line v of the screen: how large a dot of the screen is there, from side to side and in depth */
static void ground(int v, int before, int cos_z, int *side, int *depth)
{
	const view_t *w = &D->view;
	int z = w->ez, k = up(&z), e, e2, x;

	x = mul(invert(cut(mul(v, w->sin_z) + mul(w->les, w->cos_low2)), before, &e), z);
	*side = scale(x, e - k);
	x = mul(x, invert(cos_z, 0, &e2));
	*depth = scale(x, e - k + e2);
}
static void raster(int v, int16_t *out)		/* 0A: the matrix of mode 7 for a line */
{
	const view_t *w = &D->view;
	int side, depth;

	ground(v, 7, w->cos_low2, &side, &depth);
	out[0] = (int16_t)mul(side, w->cos_a);
	out[1] = (int16_t)mul(depth, -w->sin_a);
	out[2] = (int16_t)mul(side, w->sin_a);
	out[3] = (int16_t)mul(depth, w->cos_a);
}
static void target(int h, int v, int16_t *out)	/* 0E: the place on the ground under a dot of the screen */
{
	const view_t *w = &D->view;
	int side, depth;

	ground(v, 8, w->cos_low, &side, &depth);
	h = mul(cut(h * 256), side);
	v = mul(cut(v * 256), depth);
	out[0] = (int16_t)(w->cx + mul(h, w->cos_a) + mul(v, -w->sin_a));
	/* Not as measured: the present core takes the sine away here.  But this is the place that the screen shows there (the
	 * manual), so 06 has to lead back to it, and 0A has to draw it there.  With + both do, for every direction */
	out[1] = (int16_t)(w->cy + mul(h, w->sin_a) + mul(v, w->cos_a));
}

/* 06: where a point in space is on the screen, and how large something is there (0100: as large as it is) */
static void project(const int16_t *in, int16_t *out)
{
	const view_t *w = &D->view;
	int p[3], shift[3], least = 99, e, k, d, m, sum = 0, h, v, beside;

	for (int i = 0; i < 3; i++) {		/* seen from the middle of the screen */
		p[i] = in[i] - w->g[i];
		if (p[i] < -32768 || p[i] > 32767) {
			p[i] >>= 1;
			shift[i] = -1;
		} else
			shift[i] = up(&p[i]);
		if (shift[i] < least)
			least = shift[i];
	}
	for (int i = 0; i < 3; i++) {		/* all three with one exponent, and half as large, so that their sum has room */
		int by = shift[i] - least + 1;

		/* as measured: a shift by 1 takes one more from what is above 0, and one by 12 leaves only the sign */
		p[i] = by > 16 ? 0 : by == 12 ? p[i] >> 15 : (p[i] >> by) - (by == 1 && p[i] > 0);
		sum -= mul(p[i], w->n[i]);
	}
	least--;
	d = w->les + (least < 0 ? sum * (1 << -least) : scale(cut(sum), -least));	/* how far it is from the eye */
	for (k = 0; d < -32768 || d > 32767; k++)
		d >>= 1;
	beside = !d;
	d = invert(d, 0, &e);
	m = w->les;
	e -= k + (m ? up(&m) : 0);
	m = mul(m, d);
	h = mul(p[0], mul(w->cos_a, 32767)) + mul(p[1], mul(w->sin_a, 32767));
	v = mul(p[0], mul(w->cos_z, -w->sin_a)) + mul(p[1], mul(w->cos_z, w->cos_a)) + mul(p[2], mul(-w->sin_z, 32767));
	/* 1 / 0 has the exponent 47.  As measured, that counts as 16 for the place, but not for the size */
	out[0] = (int16_t)scale(mul(h, m), e - least - beside * 31);
	out[1] = (int16_t)scale(mul(v, m), e - least - beside * 31);
	out[2] = (int16_t)scale(m, e - 7);
}

/* So many numbers go in and come out, and so many cycles pass after each of them until the next one can go (the manual).  The
 * tests, 07 and 0F, are not described */
static const struct { uint8_t in, out; uint16_t wait[11]; } kinds[] = {
	/* 00 20 */ { 2, 1, { 12, 4, 4 } },
	/* 01 05 */ { 4, 0, { 13, 4, 4, 137 } },
	/* 02    */ { 7, 4, { 11, 2, 2, 3, 3, 4, 839, 2, 10, 5, 5 } },
	/* 03    */ { 3, 3, { 13, 4, 7, 5, 5, 4 } },
	/* 04 24 */ { 2, 2, { 12, 34, 3, 4 } },
	/* 06    */ { 3, 3, { 12, 4, 596, 3, 2, 4 } },
	/* 08    */ { 3, 2, { 14, 4, 4, 2, 4 } },
	/* 18 38 */ { 4, 1, { 12, 4, 4, 8, 4 } },
	/* 28    */ { 3, 1, { 15, 4, 127, 4 } },
	/* 09 0D */ { 3, 3, { 14, 4, 7, 5, 5, 4 } },
	/* 0A    */ { 1, 4, { 211, 3, 3, 3, 200 } },
	/* 0B    */ { 3, 1, { 15, 4, 7, 4 } },
	/* 0C 2C */ { 3, 2, { 12, 3, 37, 2, 4 } },
	/* 1C 3C */ { 6, 3, { 13, 3, 2, 2, 2, 107, 6, 2, 4 } },
	/* 0E    */ { 2, 2, { 11, 203, 4, 4 } },
	/* 10 30 */ { 2, 2, { 13, 73, 2, 4 } },
	/* 14 34 */ { 6, 3, { 14, 2, 2, 2, 2, 406, 2, 4, 4 } },
	/* 07 0F */ { 1, 1, { 0, 0 } },
};
static const uint8_t kind_of[64] = {
	/* 00 */ 0, 1, 2, 3, 4, 1, 5, 17, 6, 9, 10, 11, 12, 9, 14, 17,
	/* 10 */ 15, 1, 2, 3, 16, 1, 5, 17, 7, 9, 10, 11, 13, 9, 14, 17,
	/* 20 */ 0, 1, 2, 3, 4, 1, 5, 17, 8, 9, 10, 11, 12, 9, 14, 17,
	/* 30 */ 15, 1, 2, 3, 16, 1, 5, 17, 7, 9, 10, 11, 13, 9, 14, 17,
};
#define KIND(c) kinds[kind_of[c]]
#define AFTER_COMMAND 6
#define AFTER_LINES 7			/* 0A is over */

/* All numbers of a command are there.  The first digit says which matrix, or a variant; what has no name in the descriptions
 * does the same as another command (measured) */
static void work(void)
{
	int16_t *in = D->in, *out = D->out;
	unsigned c = D->command, odd = c >> 4 & 1;
	int16_t (*m)[3] = D->m[c >> 4 == 3 ? 0 : c >> 4];
	int e;

	switch (c & 15) {
	case 0x0:
		if (odd) {				/* 1 / a fraction and an exponent */
			out[0] = (int16_t)invert(in[0], in[1], &e);
			out[1] = (int16_t)e;
		} else
			out[0] = (int16_t)(mul(in[0], in[1]) + (c >> 5));
		break;
	case 0x1: case 0x5: matrix(m, in); break;
	case 0x2: view(in, out); break;
	case 0x3:					/* from the object to the world */
		for (int i = 0; i < 3; i++)
			out[i] = (int16_t)(mul(m[0][i], in[0]) + mul(m[1][i], in[1]) + mul(m[2][i], in[2]));
		break;
	case 0x4:
		if (odd) {
			gyrate(in, out);
		} else {
			out[0] = (int16_t)mul(sin_of(in[0]), in[1]);
			out[1] = (int16_t)mul(cos_of(in[0]), in[1]);
		}
		break;
	case 0x6: project(in, out); break;
	case 0x7: case 0xf: out[0] = c >> 4 == 2 ? 0x0100 : 0; break;	/* tests: which DSP-1; memory: no mistake */
	case 0x8:					/* a square, compared with another one, and the length */
		if (c == 0x28) {
			out[0] = (int16_t)length(in);
		} else if (c == 0x08) {
			uint32_t v = squares(in) * 2;

			out[0] = (int16_t)v;
			out[1] = (int16_t)(v >> 16);
		} else
			out[0] = (int16_t)(((int32_t)(squares(in) - (uint32_t)(in[3] * in[3])) >> 15) + (c >> 5));
		break;
	case 0x9: case 0xd:				/* from the world to the object */
		for (int i = 0; i < 3; i++)
			out[i] = (int16_t)(mul(m[i][0], in[0]) + mul(m[i][1], in[1]) + mul(m[i][2], in[2]));
		break;
	case 0xa: raster(in[0], out); break;
	case 0xb:					/* how far in front */
		out[0] = (int16_t)((int32_t)((uint32_t)(m[0][0] * in[0]) + (uint32_t)(m[0][1] * in[1]) + (uint32_t)(m[0][2] * in[2])) >> 15);
		break;
	case 0xc:					/* turned in two or in three dimensions */
		memcpy(out, in + (odd ? 3 : 1), 6);
		turn(in[0], &out[0], &out[1]);
		if (odd) {
			turn(in[1], &out[2], &out[0]);
			turn(in[2], &out[1], &out[2]);
		}
		break;
	case 0xe: target(in[0], in[1], out); break;
	}
}

/* ---------------------------------------------------------------- the ports */

static void takes(unsigned cycles)	/* 7.6 MHz beside 21.477 MHz */
{
	D->ready = sn.clock + cycles * 723u / 256;
	D->busy = 1;
}
static int is_busy(void)
{
	if (D->busy && (int32_t)(sn.clock - D->ready) >= 0)
		D->busy = 0;
	return D->busy;
}
static void rest(void)			/* 80 in the port is no command, so who reads too far starts nothing */
{
	D->phase = COMMAND;
	D->dr = 0x80;
}

/*
 * The 65816 has read or written the whole number in the port.  The chip cannot tell which (Fullsnes) and goes on.  A command is
 * one byte, all else has two.
 */
static void go_on(int written)
{
	unsigned c = D->command, in = KIND(c).in, out = KIND(c).out;

	switch (D->phase) {
	case COMMAND:
		if (D->dr & 0xc0) {
			rest();
			break;
		}
		D->command = D->dr & 63;
		D->phase = IN;
		D->at = 0;
		takes(AFTER_COMMAND);
		break;
	case IN:
		takes(KIND(c).wait[D->at]);
		D->in[D->at++] = (int16_t)D->dr;
		if (D->at < in)
			break;
		work();
		D->at = 0;
		D->phase = OUT;
		D->dr = (uint16_t)D->out[0];
		if (!out)
			rest();
		break;
	case OUT:
		takes(KIND(c).wait[in + D->at]);
		if (++D->at == out) {
			/* 0A goes on with the next line, until something is written instead of the last number is read */
			if ((c & 15) != 0xa || written) {
				if ((c & 15) == 0xa)
					takes(AFTER_LINES);
				rest();
				break;
			}
			D->in[0]++;
			work();
			D->at = 0;
		}
		D->dr = (uint16_t)D->out[D->at];
		break;
	}
}

/* Who does not ask the status first gets the answer at once, though it would not be there yet */
static int data(int written, uint8_t v)
{
	unsigned up8 = D->half * 8u;

	D->busy = 0;
	if (written)
		D->dr = (uint16_t)((D->dr & ~(0xffu << up8)) | (unsigned)v << up8);
	else
		v = (uint8_t)(D->dr >> up8);
	if (D->phase != COMMAND)
		D->half ^= 1;
	if (!D->half)
		go_on(written);
	return v;
}

/*
 * Where the ports lie: Fullsnes, "DSP Mapping" and "SNES I/O Ports".  All again 80 banks higher.  With HiROM and a battery the
 * header does not say whether 20-2F have the chip or the memory: the memory, and the chip is in 00-0F with either board.
 */
enum { NOBODY, DATA, STATUS };
static int port(uint32_t a)
{
	uint32_t bank = a >> 16 & 0x7f, o = a & 0xffff;

	if (cart.map != LOROM)
		return bank < (cart.sram_size ? 0x20 : 0x30) && o >= 0x6000 && o < 0x8000 ? o < 0x7000 ? DATA : STATUS : NOBODY;
	if (cart.size > 0x100000)
		return bank >= 0x60 && bank < 0x70 && o < 0x8000 ? o < 0x4000 ? DATA : STATUS : NOBODY;
	return bank >= (cart.sram_size ? 0x20 : 0x30) && bank < 0x40 && o >= 0x8000 ? o < 0xc000 ? DATA : STATUS : NOBODY;
}
static uint8_t *place(uint32_t a, int write)
{
	(void)write;
	return port(a) ? NULL : AS_USUAL;
}
/* the upper half of SR: ready (7), one of two bytes is through (4), the port is 8 bits wide (2) */
static uint8_t status(void) { return (uint8_t)((is_busy() ? 0 : 0x80) | D->half << 4 | (D->phase == COMMAND) << 2); }
static int read(uint32_t a)
{
	switch (port(a)) {
	case DATA: return data(0, 0);
	case STATUS: return status();
	default: return -1;
	}
}
static void write(uint32_t a, uint8_t v)
{
	if (port(a) == DATA)
		data(1, v);
}
/* Super Mario Kart asks the status some 400 times a picture in a race, most of them while the chip calculates */
static uint32_t silent(const chip_byte_t *these, unsigned n, uint32_t clocks)
{
	uint8_t now = status();
	uint32_t left = D->ready - sn.clock;

	for (; n; n--, these++)
		if (port(these->a) != STATUS || these->is != now)
			return 0;
	return D->busy && left < clocks ? left : clocks;
}
/* once a picture, so that sn.clock does not come round while a command that nobody asked for is still marked as busy */
static void run(uint32_t until)
{
	if (D->busy && (int32_t)(until - D->ready) >= 0)
		D->busy = 0;
}

/* The header does not say which DSP it is.  Three games have another one, each of them a chip of its own (Fullsnes) */
static int begin(void)
{
	if (strstr(cart.title, "DUNGEON MASTER") || strstr(cart.title, "3000") || (!strncmp(cart.title, "SD ", 3) && strstr(cart.title, "GX")))
		return 0;
	tables();
	return 1;
}
static void power(int reset)
{
	(void)reset;			/* its memory stays as it is */
	D->busy = D->half = 0;
	rest();
}
static int fits(const void *state)
{
	const dsp1_t *d = state;

	return d->busy < 2 && d->half < 2 && d->command < 64 &&
		(d->phase == COMMAND ? !d->half : d->phase == IN ? d->at < KIND(d->command).in : d->phase == OUT && d->at < KIND(d->command).out);
}

const chip_t chip_dsp1 = {
	.name = "DSP-1", .state = sizeof(dsp1_t), .begin = begin, .power = power, .read = read, .write = write, .run = run,
	.place = place, .silent = silent, .fits = fits,
};

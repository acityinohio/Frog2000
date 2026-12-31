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
#define FAR __attribute__((noinline))	/* seldom: not in the middle of what is done for every number */
enum { COMMAND, IN, OUT };

/* ---------------------------------------------------------------- numbers */

static int16_t sine[256], inverse_of[128];
static uint16_t root[65];

static void tables(void)
{
	/* Roots as measured.  These are one lower than a rounded root */
	static const uint8_t low[] = { 26, 29, 31, 34, 39, 44, 45, 47, 52, 55, 56, 61, 62 };

	for (int i = 0; i < 256; i++) {
		int v = (int)floor(sin(i * 3.14159265358979 / 128) * 32768 + 1e-6);

		sine[i] = (int16_t)(v < 0 ? -(int)floor(-sin(i * 3.14159265358979 / 128) * 32768 + 1e-6) : v > 32767 ? 32767 : v);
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

/* the sine of an angle; its cosine is given back.  Nearly every command wants both, and they come from the same two numbers */
static int both_of(int a, int *s)
{
	int b = a < 0 ? -a : a, y = sine[b >> 8], x = sine[((b >> 8) + 64) & 255];
	int low = (b & 255) * 205888 >> 16;		/* 3.1416 times that */
	int up = y + mul(low, x), across = x - mul(low, y);

	if (up > 32767)
		up = 32767;
	*s = a < 0 ? -up : up;
	return across < -32768 ? -32767 : across;
}

/* how far a number can go up before its sign is lost; 15 for 0 */
static int room(int v)
{
	int n = __builtin_clz((unsigned)(v < 0 ? ~v : v) << 1 | 1) - 16;

	return n < 0 ? 0 : n;
}
static int up(int *v)
{
	int e = room(*v);

	*v *= 1 << e;
	return e;
}
/* the upper half of a sum of products, twice as large, shifted up; how far.  With a shift of 4 the lower half is lost: this is
 * the mistake of the DSP-1 that the DSP-1B does not have */
static int up_sum(uint32_t sum, int *v)
{
	int32_t t = (int32_t)(sum * 2);
	int e = __builtin_clz((uint32_t)(t < 0 ? ~t : t) << 1 | 1);

	*v = e == 4 ? (t >> 16) * 16 : (int32_t)((uint32_t)t << e) >> 16;
	return e;
}
/* v * 2^e, not further than 16 bits */
static int scale(int v, int e)
{
	int by = room(v);

	if (e > by)
		return v < 0 ? -32767 : v ? 32767 : 0;
	return e > 0 ? v * (1 << e) : by - e > 15 ? 0 : v >> -e;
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
	int s, c = both_of(angle, &s), a = *x, b = *y;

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

	if (e & 1)
		c >>= 1;
	i = c >> 9;
	return (root_at(i) + ((root_at(i + 1) - root_at(i)) * (c & 511) >> 9) - (c > 0)) >> (e >> 1);
}

static void matrix(int16_t m[3][3], const int16_t *in)		/* how much, and the angles around z, y and x */
{
	int sx, sy, sz, cz = both_of(in[1], &sz), cy = both_of(in[2], &sy), cx = both_of(in[3], &sx);
	int h = in[0] >> 1, a = mul(h, cz), b = mul(h, sz), c = mul(h, sx), d = mul(h, cx);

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
	int s, sx, v, e, e_sec, k, c = both_of(ay, &s), sec = invert(both_of(ax, &sx), 0, &e_sec);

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
	int s, sa, c = both_of(in[6], &s), ca = both_of(in[5], &sa), z, k, e, x;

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
	c = both_of(az, &s);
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

/* The commands.  The first digit says which matrix, or a variant; what has no name in the descriptions does the same as another
 * command (measured).  Each is a function of its own, because a game that needs one command needs it many times, and the
 * others would only be in the way in the cache */
#define DOES(name) static void name(unsigned c, const int16_t *in, int16_t *out)
static int16_t (*matrix_of(unsigned c))[3] { return D->m[c >> 4 == 3 ? 0 : c >> 4]; }

DOES(times)
{
	int e;

	if (c & 0x10) {					/* 1 / a fraction and an exponent */
		out[0] = (int16_t)invert(in[0], in[1], &e);
		out[1] = (int16_t)e;
	} else
		out[0] = (int16_t)(mul(in[0], in[1]) + (c >> 5));
}
DOES(set_matrix) { (void)out; matrix(matrix_of(c), in); }
DOES(set_view) { (void)c; view(in, out); }
DOES(to_world)					/* from the object to the world */
{
	int16_t (*m)[3] = matrix_of(c);

	for (int i = 0; i < 3; i++)
		out[i] = (int16_t)(mul(m[0][i], in[0]) + mul(m[1][i], in[1]) + mul(m[2][i], in[2]));
}
DOES(to_object)					/* from the world to the object */
{
	int16_t (*m)[3] = matrix_of(c);

	for (int i = 0; i < 3; i++)
		out[i] = (int16_t)(mul(m[i][0], in[0]) + mul(m[i][1], in[1]) + mul(m[i][2], in[2]));
}
DOES(in_front)					/* how far in front */
{
	int16_t *m = matrix_of(c)[0];

	out[0] = (int16_t)((int32_t)((uint32_t)(m[0] * in[0]) + (uint32_t)(m[1] * in[1]) + (uint32_t)(m[2] * in[2])) >> 15);
}
DOES(on_circle)
{
	int s, x;

	if (c & 0x10) {
		gyrate(in, out);
		return;
	}
	x = both_of(in[0], &s);
	out[0] = (int16_t)mul(s, in[1]);
	out[1] = (int16_t)mul(x, in[1]);
}
DOES(set_point) { (void)c; project(in, out); }
DOES(test) { (void)in; out[0] = c >> 4 == 2 ? 0x0100 : 0; }	/* which DSP-1; memory: no mistake */
DOES(square)						/* a square, compared with another one, and the length */
{
	if (c == 0x28) {
		out[0] = (int16_t)length(in);
	} else if (c == 0x08) {
		uint32_t v = squares(in) * 2;

		out[0] = (int16_t)v;
		out[1] = (int16_t)(v >> 16);
	} else
		out[0] = (int16_t)(((int32_t)(squares(in) - (uint32_t)(in[3] * in[3])) >> 15) + (c >> 5));
}
DOES(line) { (void)c; raster(in[0], out); }
DOES(turned)						/* in two or in three dimensions */
{
	int odd = c >> 4 & 1;

	memcpy(out, in + (odd ? 3 : 1), 6);
	turn(in[0], &out[0], &out[1]);
	if (odd) {
		turn(in[1], &out[2], &out[0]);
		turn(in[2], &out[1], &out[2]);
	}
}
DOES(on_ground) { (void)c; target(in[0], in[1], out); }
#undef DOES
static void (*const work[16])(unsigned c, const int16_t *in, int16_t *out) = {
	times, set_matrix, set_view, to_world, on_circle, set_matrix, set_point, test,
	square, to_object, line, in_front, turned, to_object, on_ground, test,
};

/* So many numbers go in and come out, and so many cycles pass after each of them until the next one can go (the manual).  The
 * tests, 07 and 0F, are not described.  7.6 MHz beside 21.477 MHz: the table has them as clocks of the console */
#define CLOCKS(n) ((n) * 723u / 256)
#define TWELVE(a, b, c, d, e, f, g, h, i, j, k, ...) { CLOCKS(a), CLOCKS(b), CLOCKS(c), CLOCKS(d), CLOCKS(e), CLOCKS(f), \
	CLOCKS(g), CLOCKS(h), CLOCKS(i), CLOCKS(j), CLOCKS(k) }
#define AFTER(...) TWELVE(__VA_ARGS__, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
typedef struct { uint8_t in, out; uint16_t wait[11]; } kind_t;
static const kind_t kinds[] = {
	/* 00 20 */ { 2, 1, AFTER(12, 4, 4) },
	/* 01 05 */ { 4, 0, AFTER(13, 4, 4, 137) },
	/* 02    */ { 7, 4, AFTER(11, 2, 2, 3, 3, 4, 839, 2, 10, 5, 5) },
	/* 03    */ { 3, 3, AFTER(13, 4, 7, 5, 5, 4) },
	/* 04 24 */ { 2, 2, AFTER(12, 34, 3, 4) },
	/* 06    */ { 3, 3, AFTER(12, 4, 596, 3, 2, 4) },
	/* 08    */ { 3, 2, AFTER(14, 4, 4, 2, 4) },
	/* 18 38 */ { 4, 1, AFTER(12, 4, 4, 8, 4) },
	/* 28    */ { 3, 1, AFTER(15, 4, 127, 4) },
	/* 09 0D */ { 3, 3, AFTER(14, 4, 7, 5, 5, 4) },
	/* 0A    */ { 1, 4, AFTER(211, 3, 3, 3, 200) },
	/* 0B    */ { 3, 1, AFTER(15, 4, 7, 4) },
	/* 0C 2C */ { 3, 2, AFTER(12, 3, 37, 2, 4) },
	/* 1C 3C */ { 6, 3, AFTER(13, 3, 2, 2, 2, 107, 6, 2, 4) },
	/* 0E    */ { 2, 2, AFTER(11, 203, 4, 4) },
	/* 10 30 */ { 2, 2, AFTER(13, 73, 2, 4) },
	/* 14 34 */ { 6, 3, AFTER(14, 2, 2, 2, 2, 406, 2, 4, 4) },
	/* 07 0F */ { 1, 1, AFTER(0, 0) },
};
static const uint8_t kind_of[64] = {
	/* 00 */ 0, 1, 2, 3, 4, 1, 5, 17, 6, 9, 10, 11, 12, 9, 14, 17,
	/* 10 */ 15, 1, 2, 3, 16, 1, 5, 17, 7, 9, 10, 11, 13, 9, 14, 17,
	/* 20 */ 0, 1, 2, 3, 4, 1, 5, 17, 8, 9, 10, 11, 12, 9, 14, 17,
	/* 30 */ 15, 1, 2, 3, 16, 1, 5, 17, 7, 9, 10, 11, 13, 9, 14, 17,
};
#define KIND(c) kinds[kind_of[c]]
#define AFTER_COMMAND CLOCKS(6)
#define AFTER_LINES CLOCKS(7)			/* 0A is over */

/* ---------------------------------------------------------------- the ports */

static void takes(unsigned clocks)
{
	D->ready = sn.clock + clocks;
	D->busy = 1;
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
static FAR void begins(void)
{
	if (D->dr & 0xc0) {
		rest();
		return;
	}
	D->command = D->dr & 63;
	D->phase = IN;
	D->at = 0;
	takes(AFTER_COMMAND);
}
static FAR void ends(int written)
{
	/* 0A goes on with the next line, until something is written instead of the last number is read */
	if ((D->command & 15) != 0xa || written) {
		if ((D->command & 15) == 0xa)
			takes(AFTER_LINES);
		rest();
		return;
	}
	D->in[0]++;
	line(0x0a, D->in, D->out);
	D->at = 0;
	D->dr = (uint16_t)D->out[0];
}
static void go_on(int written)
{
	dsp1_t *d = D;
	const kind_t *k = &KIND(d->command);
	unsigned at = d->at, c;

	if (d->phase == IN) {
		takes(k->wait[at]);
		d->in[at++] = (int16_t)d->dr;
		d->at = (uint8_t)at;
		if (at < k->in)
			return;
		c = d->command;
		work[c & 15](c, d->in, d->out);
		d->at = 0;
		d->phase = OUT;
		d->dr = (uint16_t)d->out[0];
		if (!k->out)
			rest();
	} else if (d->phase == OUT) {
		takes(k->wait[k->in + at++]);
		d->at = (uint8_t)at;
		if (at < k->out)
			d->dr = (uint16_t)d->out[at];
		else
			ends(written);
	} else
		begins();
}

/* A byte in the port.  Who does not ask the status first gets the answer at once, though it would not be there yet */
static int data(int written, uint8_t v)
{
	dsp1_t *d = D;
	uint8_t *p = (uint8_t *)&d->dr + d->half;		/* the low one first */

	d->busy = 0;
	if (written)
		*p = v;
	else
		v = *p;
	d->half ^= d->phase != COMMAND;
	if (!d->half)
		go_on(written);
	return v;
}
/* the upper half of SR: ready (7), one of two bytes is through (4), the port is 8 bits wide (2) */
static inline __attribute__((always_inline)) uint8_t status(dsp1_t *d)
{
	if (d->busy && (int32_t)(sn.clock - d->ready) >= 0)
		d->busy = 0;
	return (uint8_t)((d->busy ? 0 : 0x80) | d->half << 4 | (d->phase == COMMAND) << 2);
}

/*
 * Where the ports lie: Fullsnes, "DSP Mapping" and "SNES I/O Ports".  All again 80 banks higher.  With HiROM and a battery the
 * header does not say whether 20-2F have the chip or the memory: the memory, and the chip is in 00-0F with either board.
 */
static const struct where { uint32_t plus, mask, is, status; } places[] = {	/* these bits of an address, and what they are */
	{ 0x000000, 0x60e000, 0x006000, 0x1000 },	/* HiROM with a memory: 00-1F, 6000-7FFF */
	{ 0x100000, 0xc0e000, 0x006000, 0x1000 },	/* HiROM without: 00-2F, that is below 40 with 10 more */
	{ 0x000000, 0x708000, 0x600000, 0x4000 },	/* large LoROM: 60-6F, 0000-7FFF */
	{ 0x000000, 0x608000, 0x208000, 0x4000 },	/* LoROM with a memory: 20-3F, 8000-FFFF */
	{ 0x000000, 0x708000, 0x308000, 0x4000 },	/* LoROM without: 30-3F, 8000-FFFF */
};							/* the upper half of each is the status, the lower one the data */
static struct where ports;				/* in this cartridge */
static void find_ports(void)
{
	ports = places[cart.map != LOROM ? !cart.sram_size : cart.size > 0x100000 ? 2 : 3 + !cart.sram_size];
}
static int is_port(uint32_t a) { return (((a & 0x7fffff) + ports.plus) & ports.mask) == ports.is; }
static uint8_t *place(uint32_t a, int write)
{
	(void)write;
	return is_port(a) ? NULL : AS_USUAL;
}
static int read(uint32_t a) { return !is_port(a) ? -1 : a & ports.status ? status(D) : data(0, 0); }
static void write(uint32_t a, uint8_t v)
{
	if (is_port(a) && !(a & ports.status))
		data(1, v);
}
/* A game may ask the status some 400 times a picture, most of them while the chip calculates */
static uint32_t silent(const chip_byte_t *these, unsigned n, uint32_t clocks)
{
	uint8_t now = status(D);
	uint32_t left = D->ready - sn.clock;

	for (; n; n--, these++)
		if (!is_port(these->a) || !(these->a & ports.status) || these->is != now)
			return 0;
	return D->busy ? left : clocks;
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
	find_ports();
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

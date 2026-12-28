/* SPDX-License-Identifier: MIT
 *
 * frog_follow.c: see frog_follow.h.
 */
#include "frog_follow.h"

#include <string.h>

#define REJ_LINES 10  /* a read further off than this is refused once locked */
#define BLANK_LO 13   /* true lines 333..344 and 0..13 read as 1 [DEV] */
#define BLANK_HI 332

static int64_t ext(struct frog_follow *f, uint32_t c)
{
	return f->last + (int32_t)(c - f->last32);
}

static int64_t period_q8(const struct frog_follow *f)
{
	return ((int64_t)f->tp_q12 * f->c.lines) >> 4;
}

void frog_follow_init(struct frog_follow *f, const struct frog_follow_cfg *c, uint32_t now)
{
	memset(f, 0, sizeof(*f));
	f->c = *c;
	f->tp_q12 = c->tp_q8 << 4;
	f->last32 = now;
	f->last = (int64_t)1 << 40;
	f->t_good = f->last;
	f->ref_k = 16;
	f->st.tp_min_q8 = ~0u;
}

void frog_follow_reset(struct frog_follow *f)
{
	f->w_have = 0;
	memset(f->kept_ok, 0, sizeof(f->kept_ok));
}

void frog_follow_kept(struct frog_follow *f, uint32_t frame, int ok)
{
	f->kept[frame % FROG_FOLLOW_HIST] = frame;
	f->kept_ok[frame % FROG_FOLLOW_HIST] = ok != 0;
}

/* move the reference to the refresh in progress at t (extended ticks) */
static void roll(struct frog_follow *f, int64_t t)
{
	const int64_t p = period_q8(f);
	int64_t d = (t << 8) - f->s_q8;

	while (d >= p) {
		int64_t k = d / p;

		f->s_q8 += k * p;
		f->ref_k += (uint32_t)k;
		d -= k * p;
	}
	while (d < 0) {
		f->s_q8 -= p;
		f->ref_k--;
		d += p;
	}
}

void frog_follow_read(struct frog_follow *f, uint32_t rc, unsigned n)
{
	const int64_t t = ext(f, rc);
	int64_t line_q8, e;
	uint32_t tp;

	f->st.reads++;
	if (n > f->c.lines)
		goto bad;
	if (!f->have) {
		if (n <= 1)
			return; /* in the blanking: no phase in it */
		f->s_q8 = (t << 8) - (((int64_t)n * 2 + 1) * f->tp_q12 >> 5);
		f->have = 1;
		f->good = 1;
		f->since = 0;
		f->t_good = t;
		return;
	}
	roll(f, t);
	line_q8 = (((t << 8) - f->s_q8) << 12) / f->tp_q12;
	if (n <= 1) {
		/* the counter rests at 1 round the blanking */
		if (line_q8 < (BLANK_LO + 4) * 256 || line_q8 > (BLANK_HI - 3) * 256) {
			f->st.blank++;
			return;
		}
		goto bad;
	}
	e = (int64_t)n * 256 + 128 - line_q8;
	if (e > (int64_t)f->c.lines * 128)
		e -= (int64_t)f->c.lines * 256;
	if (e < -(int64_t)f->c.lines * 128)
		e += (int64_t)f->c.lines * 256;
	if (f->good >= 8) {
		if (e > REJ_LINES * 256 || e < -REJ_LINES * 256)
			goto bad;
		if (e < f->st.e_min_q8)
			f->st.e_min_q8 = (int32_t)e;
		if (e > f->st.e_max_q8)
			f->st.e_max_q8 = (int32_t)e;
		f->st.e_sq_q8 += (uint64_t)(e * e) >> 8;
		f->st.e_n++;
	}
	{
		/* the least-squares gains of read number k up to k = 10.  From
		 * then on the read counts for 3/4: it is good to 0.3 lines, the
		 * panel's own wander over 8 frames is about 1 line [console:
		 * err_rms 0.6 to 1.2]. */
		const int64_t k = f->good < 10 ? f->good + 1 : 10;
		const int64_t a = k < 10 ? 512 * (2 * k - 1) / (k * (k + 1)) : 192;
		const int64_t b = 1536 / (k * (k + 1));
		const int64_t gap = ((t - f->t_good) << 12) / f->tp_q12; /* lines */

		f->s_q8 -= (e * a * (int64_t)f->tp_q12) >> 20;
		/* e lines too many after gap lines: the line time is shorter */
		if (gap > 0) {
			tp = (uint32_t)((int64_t)f->tp_q12 - (e * b * (int64_t)f->tp_q12 / gap >> 16));
			/* never more than 1.5 % from the first guess */
			if (tp > f->c.tp_q8 / 1000u * 985u * 16u && tp < f->c.tp_q8 / 1000u * 1015u * 16u)
				f->tp_q12 = tp;
		}
	}
	if (f->good < 255) {
		f->good++;
		if (f->good == 12)
			f->st.locks++;
	}
	if (f->good >= 12) {
		if (f->tp_q12 >> 4 < f->st.tp_min_q8)
			f->st.tp_min_q8 = f->tp_q12 >> 4;
		if (f->tp_q12 >> 4 > f->st.tp_max_q8)
			f->st.tp_max_q8 = f->tp_q12 >> 4;
	}
	f->bad = 0;
	f->since = 0;
	f->t_good = t;
	return;
bad:
	f->st.rej++;
	if (++f->bad >= 3) {
		if (f->good >= 12)
			f->st.losts++;
		f->have = f->good = f->bad = 0; /* acquire again */
	}
}

void frog_follow_tick(struct frog_follow *f, uint32_t now)
{
	f->last = ext(f, now);
	f->last32 = now;
	f->since++;
	if (f->have)
		roll(f, f->last);
}

int frog_follow_ok(const struct frog_follow *f)
{
	return f->have && f->good >= 12 && f->since <= FROG_FOLLOW_HOLD;
}

unsigned frog_follow_read_every(const struct frog_follow *f)
{
	return f->good < 40 || f->bad ? 1 : 8;
}

int frog_follow_blank_at(struct frog_follow *f, uint32_t c)
{
	int64_t line;

	if (!f->have)
		return 0;
	line = ((((ext(f, c) << 8) - f->s_q8) << 4) / f->tp_q12) % f->c.lines;
	if (line < 0)
		line += f->c.lines;
	return line >= BLANK_HI - 2 || line <= BLANK_LO + 2;
}

/* Row 0: the right end (in pixels x 65536, not clipped) of the part that
 * refresh k has already seen of the write whose row 0 starts at w_q8
 * (rev = 1); the left end of that part when rev = 0.  In both directions the
 * seam is a straight line: *step pixels x 65536 per row. */
static int64_t seam0_q16(const struct frog_follow *f, int64_t s_k, int64_t w_q8, int64_t *step)
{
	const int64_t tp = f->tp_q12 >> 4;
	const int64_t d = s_k - w_q8;

	if (f->c.rev) {
		*step = -((int64_t)f->c.tw_q8 << 16) / (tp + f->c.px_q8);
		return ((d + 319 * tp) << 16) / (tp + f->c.px_q8);
	}
	*step = ((int64_t)f->c.tw_q8 << 16) / (tp - (int64_t)f->c.px_q8);
	return -(d << 16) / (tp - (int64_t)f->c.px_q8);
}

static void add(struct frog_follow_page *p, int x, int y, int w, int h, uint32_t frame)
{
	if (p->rects) {
		/* the same columns one strip further down: one rectangle */
		__typeof__(p->r[0]) *q = &p->r[p->rects - 1u];

		if (p->rects > 1 && q->x == x && q->w == w && q->y + q->h == y && q->frame == frame) {
			q->h = (int16_t)(q->h + h);
			return;
		}
	}
	if (p->rects >= FROG_FOLLOW_RECTS)
		return;
	p->r[p->rects].x = (int16_t)x;
	p->r[p->rects].y = (int16_t)y;
	p->r[p->rects].w = (int16_t)w;
	p->r[p->rects].h = (int16_t)h;
	p->r[p->rects].frame = frame;
	p->rects++;
}

void frog_follow_compose(struct frog_follow *f, uint32_t edge, uint32_t write_no, uint32_t newest,
			 int whole, struct frog_follow_page *p)
{
	const int64_t w_q8 = (ext(f, edge) << 8) + (int64_t)FROG_FOLLOW_VSTART * f->c.tw_q8 +
			     (int64_t)f->c.trim * f->c.tw_q8 / 2;
	const int64_t per = period_q8(f);
	int64_t s0;
	uint32_t k0;
	uint32_t area[4] = { 0, 0, 0, 0 };
	int h = f->c.strip, y, i, big = 0;
	int32_t xs, dx, dk;
	int16_t xb[60];
	uint8_t kl[60];

	p->write_no = write_no;
	p->rects = 0;
	p->n = 0;
	p->k0 = 0;
	p->plain = whole || !frog_follow_ok(f);
	if (p->plain) {
		p->g[0] = newest;
		add(p, 0, 0, 320, 240, newest);
		return;
	}
	/* s0: the instant gate line 0 is scanned in the refresh k0, the first
	 * one whose scan ends after row 0 is written */
	s0 = f->s_q8 + (((int64_t)FROG_FOLLOW_GATE0 * f->tp_q12) >> 4);
	/* What a write puts between its own seam and the place of the next
	 * write's seam is overwritten before any refresh shows it (the panel is
	 * a little slower than the stream): the cut goes to the middle of that
	 * strip, which leaves half its width (2 to 2.5 pixels) for the steps of
	 * the cut and for the phase error. */
	s0 += (per - (int64_t)f->c.frame_q8) / 2;
	k0 = f->ref_k;
	while (s0 + 320 * (int64_t)(f->tp_q12 >> 4) <= w_q8) {
		s0 += per;
		k0++;
	}
	while (s0 + 320 * (int64_t)(f->tp_q12 >> 4) - per > w_q8) {
		s0 -= per;
		k0--;
	}
	p->k0 = k0;
	/* one game frame per refresh region: what an earlier page already gave
	 * this refresh, else the newest */
	for (i = 0; i < 4; i++) {
		uint32_t g = newest;
		/* a page shown twice: its regions moved on with the writes */
		const uint32_t shift = f->w_have ? write_no - f->w_no - 1u : 0;
		const uint32_t j = k0 + (uint32_t)i - shift - f->w_k0;

		if (f->w_have && shift < 8u && f->w_n) {
			if (j < f->w_n)
				g = f->w_g[j];
			else if ((int32_t)j < 0)
				g = f->w_g[0];
		}
		if (newest - g >= FROG_FOLLOW_HIST) {
			g = newest - (FROG_FOLLOW_HIST - 1u);
			f->st.stale++;
		}
		p->g[i] = g;
	}
	/* the one seam of every strip, at the middle of its rows (the first is y,
	 * the last y + h - 1), rounded up: pixel x is left of a seam at x + 0.1 */
	{
		int64_t step, per_px;
		int64_t x0 = seam0_q16(f, s0, w_q8, &step);
		int64_t x1 = seam0_q16(f, s0 + per, w_q8, &step);

		per_px = (x1 - x0) >> 4; /* 344 pixels: 32 bits hold x 4096 */
		xs = (int32_t)(x0 >> 4) + (int32_t)((step * (h - 1)) >> 5);
		dx = (int32_t)((step * h) >> 4);
		dk = (int32_t)per_px;
	}
	for (y = 0; y < 240; y += h, xs += dx) {
		int32_t x = xs;
		int k = 0, n = y / h, v;

		while (k < 3 && (f->c.rev ? x <= 0 : x >= 320 * 4096)) {
			k++;
			x += dk;
		}
		v = (int)((x + 4095) >> 12);
		if (v < 0)
			v = 0;
		if (v > 320)
			v = 320;
		xb[n] = (int16_t)v;
		kl[n] = (uint8_t)k;
		area[k] += (uint32_t)(f->c.rev ? v : 320 - v);
		if (k < 3)
			area[k + 1] += (uint32_t)(f->c.rev ? 320 - v : v);
		if (k + 1 < 4 && (f->c.rev ? v < 320 : v > 0)) {
			if (p->n < k + 2)
				p->n = (uint8_t)(k + 2);
		} else if (p->n < k + 1) {
			p->n = (uint8_t)(k + 1);
		}
	}
	/* The base: the newest frame when the page shows it at all (the player
	 * stretches it straight from the core's picture), else the largest
	 * region. */
	for (i = 1; i < 4; i++)
		if (area[i] > area[big])
			big = i;
	for (i = 0; i < 4; i++)
		if (area[i] && p->g[i] == newest)
			big = i;
	for (i = 0; i < 4; i++) {
		const uint32_t g = p->g[i], s = g % FROG_FOLLOW_HIST;

		if (!area[i] || g == newest || (f->kept_ok[s] && f->kept[s] == g))
			continue;
		/* its scaled picture is not there: the whole newest frame */
		f->st.nokept++;
		p->plain = 1;
		p->n = 0;
		p->g[0] = newest;
		add(p, 0, 0, 320, 240, newest);
		return;
	}
	add(p, 0, 0, 320, 240, p->g[big]);
	for (y = 0; y < 240; y += h) {
		const int n = y / h, k = kl[n], v = xb[n];
		const uint32_t base = p->g[big];
		const uint32_t gk = p->g[k], gn = k < 3 ? p->g[k + 1] : gk;

		/* [0, v) belongs to k and [v, 320) to k + 1 when rev, else the
		 * other way round */
		const uint32_t gl = f->c.rev ? gk : gn, gr = f->c.rev ? gn : gk;

		if (v > 0 && gl != base)
			add(p, 0, y, v, h, gl);
		if (v < 320 && gr != base)
			add(p, v, y, 320 - v, h, gr);
	}
}

void frog_follow_commit(struct frog_follow *f, const struct frog_follow_page *p, uint32_t write_no)
{
	const uint32_t late = write_no - p->write_no;
	int i;

	if (f->w_have && write_no - f->w_no > 1u)
		f->st.repeats += write_no - f->w_no - 1u;
	if (late)
		f->st.late++;
	f->st.pages++;
	{
		/* game frames that no refresh shows */
		const uint32_t top = p->g[p->n ? p->n - 1 : 0];

		if (f->w_have && (int32_t)(top - f->w_top) > 1)
			f->st.dropped += top - f->w_top - 1u;
		f->w_top = top;
	}
	f->w_have = 1;
	f->w_no = write_no;
	if (p->plain) {
		/* every region of it holds one frame: any refresh index will do */
		f->st.plain++;
		f->w_k0 = f->ref_k - 2u;
		f->w_n = 0;
		for (i = 0; i < 4; i++)
			f->w_g[i] = p->g[0];
		f->w_n = 4;
		return;
	}
	f->w_k0 = p->k0 + late;
	f->w_n = p->n;
	for (i = 0; i < 4; i++)
		f->w_g[i] = p->g[i];
}

int frog_follow_list(const struct frog_follow_page *p, uint32_t newest, int way, unsigned list,
		     struct frog_follow_list *l)
{
	const int base = p->r[0].frame == newest;

	if (list > (way != FROG_FOLLOW_ONE))
		return 0;
	l->base = !list && base;
	l->keep = way == FROG_FOLLOW_ONE || list;
	l->from = (uint16_t)(list || base);
	l->to = list || way == FROG_FOLLOW_ONE ? p->rects : 1u;
	return 1;
}

unsigned frog_follow_nodes(const struct frog_follow_page *p, const struct frog_follow_list *l, int way,
			   uint32_t dst, const uint32_t src[FROG_FOLLOW_HIST], uint32_t *out)
{
	const uint32_t *start = out;
	unsigned i;

	if (way == FROG_FOLLOW_CLEAR && l->from < l->to) {
		*out++ = 0x81005402u;
		*out++ = 0;
		*out++ = 0;
	}
	for (i = l->from; i < l->to; i++, out += FROG_FOLLOW_NODE_WORDS) {
		const uint32_t x = (uint32_t)p->r[i].x, y = (uint32_t)p->r[i].y, xy = y << 16 | x;
		const int by_address = way == FROG_FOLLOW_CLEAR;

		out[0] = 0x02000307u;
		out[1] = 0x00000002u;
		out[2] = dst;
		out[3] = 0x140u | FROG_FOLLOW_RGB565;
		out[4] = src[p->r[i].frame % FROG_FOLLOW_HIST] + (by_address ? (y * 320u + x) * 2u : 0u);
		out[5] = 0x140u | FROG_FOLLOW_RGB565;
		out[6] = xy;
		out[7] = (uint32_t)p->r[i].h << 16 | (uint32_t)p->r[i].w;
		out[8] = by_address ? 0u : xy;
	}
	return (unsigned)(out - start);
}

int frog_follow_covered(const struct frog_follow_page *p, int x, int y)
{
	unsigned i;

	for (i = 1; i < p->rects; i++)
		if (x >= p->r[i].x && x < p->r[i].x + p->r[i].w && y >= p->r[i].y && y < p->r[i].y + p->r[i].h)
			return 1;
	return 0;
}

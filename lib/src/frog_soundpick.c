/* SPDX-License-Identifier: MIT
 *
 * frog_soundpick.c: the Sound picker (frog_soundpick.h; docs/design.md 6.5).
 */
#define _GNU_SOURCE
#include "frog_soundpick.h"
#include "frog_draw.h"
#include "frog_fb.h"
#include "frog_hw.h"
#include "frog_log.h"
#include "frog_pad.h"
#include "frog_snd.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define W 320
#define H 240
#define FRAME_US 16667u
#define LEAD_MS 120u  /* the clip is kept this far ahead of the speaker */
#define BLOCK 256u    /* clip samples per write (512 bytes) */

/* ---- the picker ---- */

static uint16_t frame[W * H];

struct run {
	const struct frog_soundpick_cfg *cfg;
	struct frog_pcm own, *pcm;
	uint32_t t;            /* clip position */
	int idx, level, playing;
	int dac0_dirty, earlier_heard;
	unsigned heard_ms[FROG_SND_N];
	int heard_lv[FROG_SND_N];
	uint64_t since_us;
	char status[24];
	int health_fd;
};

static void logf_(struct run *r, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void logf_(struct run *r, const char *fmt, ...)
{
	char line[256];
	va_list ap;

	if (!r->cfg->log)
		return;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	r->cfg->log(r->cfg->ctx, line);
}

static uint32_t scan(struct run *r)
{
	return r->cfg->scan ? r->cfg->scan(r->cfg->ctx) : frog_pad_scan();
}

static void show(struct run *r)
{
	if (r->cfg->present)
		(void)r->cfg->present(r->cfg->ctx, frame);
	else
		(void)frog_fb_present(frame);
}

static void status_update(struct run *r)
{
	struct frog_snd_health h;

	if (r->health_fd < 0 || frog_snd_health_read(r->health_fd, &h) || !h.valid) {
		snprintf(r->status, sizeof(r->status), "-");
		return;
	}
	if (h.dac0_dirty)
		r->dac0_dirty = 1;
	if (!r->playing)
		snprintf(r->status, sizeof(r->status), "-");
	else if (!strcmp(h.state, "null"))
		snprintf(r->status, sizeof(r->status), "silent");
	else if (r->idx < FROG_SND_CLASSIC && h.rung >= 2)
		snprintf(r->status, sizeof(r->status), "fell back to Classic");
	else if (h.reinit || h.rungup)
		snprintf(r->status, sizeof(r->status), "repaired");
	else
		snprintf(r->status, sizeof(r->status), "ok");
}

static int earlier_pending(const struct run *r)
{
	return r->idx == FROG_SND_EARLIER && !r->dac0_dirty && !r->earlier_heard;
}

static void draw(struct run *r, const char *msg)
{
	frog_canvas_t c = { frame, W, H, W };
	char line[96];
	int i, y;

	frog_fill(&c, 0, 0, W, H, FROG_C_BG);
	frog_fill(&c, 0, 0, W, 22, FROG_C_HEADER);
	frog_text(&c, 6, 3, "Sound", FROG_C_TEXT, FROG_FONT_8x16);
	snprintf(line, sizeof(line), "%s", r->status);
	frog_text(&c, W - 6 - frog_text_width(line, FROG_FONT_8x16), 3, line,
		  !strcmp(r->status, "ok") ? FROG_C_ACCENT : FROG_C_DIM, FROG_FONT_8x16);
	if (msg) {
		frog_text_fit(&c, 6, 100, msg, FROG_C_WARN, FROG_FONT_8x16, W - 12);
		return;
	}
	/* the candidate: "<  Name  >", its sentence */
	snprintf(line, sizeof(line), "<  %s  >", frog_snd_name(r->idx));
	frog_text(&c, (W - frog_text_width(line, FROG_FONT_12x24)) / 2, 30, line, FROG_C_TEXT,
		  FROG_FONT_12x24);
	if (earlier_pending(r)) {
		frog_text_fit(&c, 6, 58, "Changes one setting until the console", FROG_C_WARN,
			      FROG_FONT_8x16, W - 12);
		frog_text_fit(&c, 6, 74, "is switched off.  A: hear it.", FROG_C_WARN, FROG_FONT_8x16,
			      W - 12);
	} else {
		frog_text_fit(&c, 6, 58, frog_snd_caption(r->idx), FROG_C_DIM, FROG_FONT_8x16, W - 12);
		if (r->dac0_dirty && r->idx != FROG_SND_EARLIER)
			frog_text_fit(&c, 6, 74, "(switch off and on to judge this one)", FROG_C_DIM,
				      FROG_FONT_8x16, W - 12);
		else if (r->idx == FROG_SND_EARLIER)
			/* loudness follows Level; the earlier cards played at
			 * about level 6 (FADE 0xcb; level 6 is 0xdb) */
			frog_text_fit(&c, 6, 74, "They played at about Level 6.", FROG_C_DIM,
				      FROG_FONT_8x16, W - 12);
	}
	/* the five, small, the one shown marked */
	for (i = 0, y = 98; i < FROG_SND_N; i++, y += 17) {
		if (i == r->idx)
			frog_fill(&c, 4, y - 1, W - 8, 17, FROG_C_SEL);
		frog_text(&c, 12, y, frog_snd_name(i), i == r->idx ? FROG_C_TEXT : FROG_C_DIM,
			  FROG_FONT_8x16);
	}
	/* level: six boxes */
	frog_text(&c, 6, 188, "Level", FROG_C_DIM, FROG_FONT_8x16);
	for (i = 0; i < FROG_SND_LEVELS; i++) {
		int x = 60 + i * 22;

		if (i < r->level)
			frog_fill(&c, x, 188, 18, 14, FROG_C_ACCENT);
		else
			frog_rect(&c, x, 188, 18, 14, FROG_C_DIM);
	}
	frog_text(&c, 200, 188, "UP/DOWN", FROG_C_DIM, FROG_FONT_8x16);
	/* the footer: at most 38
	 * characters of 8x16 fit in 308 px */
	frog_fill(&c, 0, H - 22, W, 22, FROG_C_HEADER);
	frog_text_fit(&c, 6, H - 19, "LEFT/RIGHT sound  A keep  B back", FROG_C_TEXT,
		      FROG_FONT_8x16, W - 12);
}

static void heard_account(struct run *r)
{
	uint64_t now = frog_now_us();

	if (r->playing && r->since_us) {
		r->heard_ms[r->idx] += (unsigned)((now - r->since_us) / 1000u);
		r->heard_lv[r->idx] = r->level;
	}
	r->since_us = now;
}

static void stream_stop(struct run *r)
{
	heard_account(r);
	if (r->pcm && r->pcm->fd >= 0)
		(void)frog_pcm_drop(r->pcm);
	r->playing = 0;
}

/* stop, select, open again at the candidate's rate, start on silence */
static int stream_play(struct run *r)
{
	struct frog_snd_health h;
	int floor = 0, rc;
	unsigned rate;

	heard_account(r);
	if (r->pcm->fd >= 0)
		(void)frog_pcm_drop(r->pcm);
	if (r->health_fd >= 0 && !frog_snd_health_read(r->health_fd, &h))
		floor = h.floor;
	rate = frog_snd_rate(r->idx, floor, r->cfg->core_rate ? r->cfg->core_rate : 32000u);
	rc = frog_snd_select(r->idx, r->level);
	if (r->pcm->fd >= 0 && r->pcm->rate != rate)
		frog_pcm_close(r->pcm);
	if (r->pcm->fd < 0)
		rc = frog_pcm_open(r->pcm, rate);
	if (!rc)
		rc = frog_pcm_restart(r->pcm, frog_snd_ms(rate, 20));
	r->playing = rc == 0;
	if (r->idx == FROG_SND_EARLIER && r->playing)
		r->earlier_heard = 1;
	logf_(r, "soundpick play sound=%s level=%d rate=%u rc=%d", frog_snd_key(r->idx), r->level,
	      rate, rc);
	return rc;
}

static void stream_feed(struct run *r)
{
	int16_t buf[BLOCK];
	long d;
	unsigned lead;

	if (!r->playing || r->pcm->fd < 0)
		return;
	lead = frog_snd_ms(r->pcm->rate, LEAD_MS);
	d = frog_pcm_delay(r->pcm);
	if (d < 0)
		d = 0;
	while ((unsigned)d < lead) {
		long w;

		(void)frog_soundpick_clip(buf, BLOCK, r->pcm->rate, r->t);
		w = frog_pcm_write(r->pcm, buf, BLOCK);
		if (w <= 0)
			break;
		r->t += (uint32_t)w;
		d += w;
	}
}

static void plog(struct run *r, int kept, int cfg0, int level0)
{
	char line[FROG_LOG_LINE_MAX], *p = line;
	size_t left = sizeof(line);
	int i, n;

	n = snprintf(p, left, "P v=1 where=%s up=%llu heard=", r->cfg->where ? r->cfg->where : "-",
		     (unsigned long long)(frog_now_us() / 1000000u));
	p += n;
	left -= (size_t)n;
	for (i = 0; i < FROG_SND_N && left > 32; i++) {
		if (!r->heard_ms[i])
			continue;
		n = snprintf(p, left, "%s:%u/%d,", frog_snd_key(i), (r->heard_ms[i] + 500u) / 1000u,
			     r->heard_lv[i]);
		p += n;
		left -= (size_t)n;
	}
	if (p[-1] == ',')
		*--p = 0, left++;
	if (kept)
		snprintf(p, left, " choice=%s/%d was=%s/%d dac0_dirty=%d", frog_snd_key(r->idx),
			 r->level, frog_snd_key(cfg0), level0, r->dac0_dirty);
	else
		snprintf(p, left, " choice=unchanged was=%s/%d dac0_dirty=%d", frog_snd_key(cfg0),
			 level0, r->dac0_dirty);
	logf_(r, "soundpick %s", line);
	if (!r->cfg->no_log)
		(void)frog_log_append(line);
}

int frog_soundpick_run(const struct frog_soundpick_cfg *cfg, struct frog_soundpick_result *res)
{
	struct run r;
	struct frog_snd_choice ch;
	struct frog_snd_health h;
	frog_repeat_t rep;
	char v[16];
	int cfg0, level0, done = 0, kept = 0;
	uint64_t next, start, last_status = 0;
	uint32_t held;

	memset(&r, 0, sizeof(r));
	r.cfg = cfg;
	r.own.fd = -1;
	r.pcm = cfg->pcm ? cfg->pcm : &r.own;
	(void)frog_snd_choice_read(&ch);
	/* the configuration in use: the driver's, else the choice file's */
	r.idx = frog_snd_param_read("sound", v, sizeof(v)) > 0 ? frog_snd_from_key(v) : -1;
	if (r.idx < 0)
		r.idx = ch.cfg;
	if (frog_snd_param_read("level", v, sizeof(v)) > 0 && v[0] >= '1' && v[0] <= '6' && !v[1])
		r.level = v[0] - '0';
	else
		r.level = ch.level;
	cfg0 = r.idx;
	level0 = r.level;
	r.health_fd = frog_snd_health_open();
	if (r.health_fd >= 0 && !frog_snd_health_read(r.health_fd, &h) && h.dac0_dirty)
		r.dac0_dirty = 1;
	logf_(&r, "soundpick start where=%s sound=%s level=%d choice=%s/%d src=%s health=%d",
	      cfg->where ? cfg->where : "-", frog_snd_key(r.idx), r.level, frog_snd_key(ch.cfg),
	      ch.level, ch.src, r.health_fd >= 0);
	if (res) {
		res->cfg = cfg0;
		res->level = level0;
		res->kept = 0;
		res->rate = r.pcm->fd >= 0 ? r.pcm->rate : 0;
	}
	snprintf(r.status, sizeof(r.status), "-");
	if (r.health_fd < 0) {
		draw(&r, "No sound driver on this card: nothing to pick.");
		show(&r);
		for (next = frog_now_us(), start = next; next - start < 2000000u;) {
			next += FRAME_US;
			frog_sleep_until_us(next);
			if (cfg->pet)
				cfg->pet(cfg->ctx);
		}
		logf_(&r, "soundpick end nodriver");
		return -1;
	}
	if (!earlier_pending(&r))
		(void)stream_play(&r);
	held = scan(&r);
	frog_repeat_reset(&rep, held);
	start = next = frog_now_us();
	while (!done) {
		uint32_t pressed;
		uint64_t now;

		stream_feed(&r);
		now = frog_now_us();
		if (now - last_status >= 500000u) {
			status_update(&r);
			last_status = now;
		}
		draw(&r, NULL);
		show(&r);
		if (cfg->pet)
			cfg->pet(cfg->ctx);
		next += FRAME_US;
		frog_sleep_until_us(next);
		if (cfg->max_ms && frog_now_us() - start >= (uint64_t)cfg->max_ms * 1000u)
			break;
		held = scan(&r);
		pressed = frog_repeat_step(&rep, held, frog_now_us());
		if (pressed & FROG_BTN_B) {
			done = 1;
		} else if (pressed & (FROG_BTN_LEFT | FROG_BTN_RIGHT)) {
			r.idx = (r.idx + (pressed & FROG_BTN_RIGHT ? 1 : FROG_SND_N - 1)) % FROG_SND_N;
			if (earlier_pending(&r)) {
				stream_stop(&r); /* nothing is programmed before A */
			} else {
				(void)stream_play(&r);
			}
			last_status = 0;
		} else if (pressed & (FROG_BTN_UP | FROG_BTN_DOWN)) {
			int lv = r.level + (pressed & FROG_BTN_UP ? 1 : -1);

			if (lv >= 1 && lv <= FROG_SND_LEVELS) {
				heard_account(&r);
				r.level = lv;
				(void)frog_snd_level(lv);
				logf_(&r, "soundpick level=%d", lv);
			}
		} else if (pressed & FROG_BTN_A) {
			if (earlier_pending(&r)) {
				logf_(&r, "soundpick earlier confirmed");
				(void)stream_play(&r);
				last_status = 0;
			} else {
				int rc = frog_snd_choice_write(r.idx, r.level);

				logf_(&r, "soundpick keep sound=%s level=%d rc=%d", frog_snd_key(r.idx),
				      r.level, rc);
				kept = rc == 0;
				done = 1;
			}
		}
	}
	stream_stop(&r);
	if (!kept) {
		/* B (or the time limit): everything as it was */
		r.idx = cfg0;
		r.level = level0;
		(void)frog_snd_select(cfg0, level0);
		if (r.pcm->fd >= 0) {
			unsigned rate = frog_snd_rate(cfg0, r.health_fd >= 0 &&
					!frog_snd_health_read(r.health_fd, &h) ? h.floor : 0,
					cfg->core_rate ? cfg->core_rate : 32000u);

			if (rate != r.pcm->rate) {
				frog_pcm_close(r.pcm);
				(void)frog_pcm_open(r.pcm, rate);
			}
		}
	}
	plog(&r, kept, cfg0, level0);
	if (res) {
		res->cfg = r.idx;
		res->level = r.level;
		res->kept = kept;
		res->rate = r.pcm->fd >= 0 ? r.pcm->rate : 0;
	}
	if (r.pcm == &r.own)
		frog_pcm_close(&r.own);
	if (r.health_fd >= 0)
		close(r.health_fd);
	logf_(&r, "soundpick end kept=%d sound=%s level=%d", kept, frog_snd_key(r.idx), r.level);
	return 0;
}

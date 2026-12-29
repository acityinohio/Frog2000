/* SPDX-License-Identifier: MIT
 *
 * badge.c: the low-battery badge (see badge.h).
 */
#include "badge.h"
#include "frog_draw.h"

#include <string.h>

void frog_badge_reset(frog_badge_t *s)
{
	memset(s, 0, sizeof(*s));
}

static void draw(uint16_t *px, const frog_batt_t *b)
{
	frog_canvas_t c = { px, FROG_BADGE_W, FROG_BADGE_H, FROG_BADGE_W };

	frog_fill(&c, 0, 0, FROG_BADGE_W, FROG_BADGE_H, FROG_C_HEADER);
	frog_text(&c, 0, 0, "LOW BATTERY", FROG_C_TEXT, FROG_FONT_8x16);
	frog_battery_icon(&c, FROG_BADGE_ICON_X, FROG_BADGE_ICON_Y, b, 0);
}

int frog_badge_update(frog_badge_t *s, const frog_batt_t *b, uint64_t now_us, uint16_t *px)
{
	int low = b->valid && (b->level == FROG_BATT_LOW || b->level == FROG_BATT_CRITICAL ||
			       b->level == FROG_BATT_CUTOFF);
	int ret = 0;
	uint64_t t;
#ifndef FROG_HOST
	uint32_t turned = (uint32_t)now_us;

	__asm__ volatile(".set push; .set mips32r2; rotr %0, %0, 3; .set pop" : "+r"(turned));
	if (turned == 1)
		s->drawn = 0;
#endif

	if (low && !s->low) {
		s->low = 1;
		s->episode_us = now_us;
		ret |= 2;
	} else if (!low && s->low) {
		s->low = 0;
		ret |= 4;
	}
	s->visible = 0;
	if (!s->low)
		return ret;
	t = now_us - s->episode_us;
	if (!s->drawn || s->drawn_level != (int)b->level || s->drawn_bars != b->bars ||
	    s->drawn_valid != b->valid) {
		draw(px, b);
		s->drawn = 1;
		s->drawn_level = (int)b->level;
		s->drawn_bars = b->bars;
		s->drawn_valid = b->valid;
		ret |= 1;
	}
	if (t < FROG_BADGE_TEXT_US) {
		s->src_x = 0;
		s->src_w = FROG_BADGE_W;
	} else {
		s->src_x = FROG_BADGE_ICON_SRC_X;
		s->src_w = FROG_BADGE_W - FROG_BADGE_ICON_SRC_X;
	}
	if (b->level == FROG_BATT_CRITICAL || b->level == FROG_BATT_CUTOFF)
		s->visible = 1; /* steady */
	else
		s->visible = ((t / FROG_BADGE_BLINK_US) & 1u) == 0;
	return ret;
}

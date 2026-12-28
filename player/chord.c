/* SPDX-License-Identifier: MIT
 *
 * chord.c: the Start+Select chord filter (docs/design.md §6.4); see chord.h.
 */
#include "chord.h"
#include "frog_pad.h"

#include <string.h>

static const uint32_t chord_bits[2] = { FROG_BTN_START, FROG_BTN_SELECT };

void frog_chord_reset(frog_chord_t *c)
{
	memset(c, 0, sizeof(*c));
}

/* One key; returns 1 when the core sees it held on this frame. */
static int key_step(frog_chord_key_t *k, int down)
{
	int out = 0;

	switch (k->mode) {
	case FROG_CHORD_IDLE:
		if (down) {
			k->mode = FROG_CHORD_HOLD;
			k->age = 0;
		}
		break;
	case FROG_CHORD_HOLD:
		k->age++;
		if (k->age >= FROG_CHORD_WINDOW) {
			/* Window closed without a partner: from now on the core sees
			 * the physical signal 3 frames late. */
			k->mode = FROG_CHORD_DELAY;
			out = (k->hist >> 2) & 1u;
		} else if (!down) {
			/* Released inside the window: synthesise a 2-frame press. */
			k->mode = FROG_CHORD_SYNTH_PRESS;
			k->left = FROG_CHORD_SYNTH - 1u;
			out = 1;
		}
		break;
	case FROG_CHORD_DELAY:
		out = (k->hist >> 2) & 1u;
		if (!out && !down && !(k->hist & 3u))
			k->mode = FROG_CHORD_IDLE; /* nothing left in the delay line */
		break;
	case FROG_CHORD_SYNTH_PRESS:
		out = 1;
		if (!k->left || !--k->left)
			k->mode = FROG_CHORD_IDLE;
		break;
	default:
		k->mode = FROG_CHORD_IDLE;
		break;
	}
	k->hist = (uint8_t)(((k->hist << 1) | (down ? 1u : 0u)) & 7u);
	return out;
}

uint32_t frog_chord_step(frog_chord_t *c, uint32_t held, int *open_pause)
{
	const uint32_t both = FROG_BTN_START | FROG_BTN_SELECT;
	uint32_t phys, out;
	unsigned i;

	*open_pause = 0;
	held &= FROG_BTN_ALL;
	c->mask &= held;            /* a released button is no longer masked */
	phys = held & ~c->mask;
	if ((phys & both) == both) {
		/* Rules 2 and 4: both held together opens pause; mask both until
		 * each is released. */
		*open_pause = 1;
		memset(c->key, 0, sizeof(c->key));
		c->mask |= held & both;
		return phys & ~both;
	}
	out = phys & ~both;
	for (i = 0; i < 2; i++)
		if (key_step(&c->key[i], (phys & chord_bits[i]) != 0))
			out |= chord_bits[i];
	return out;
}

void frog_chord_resume(frog_chord_t *c, uint32_t held)
{
	memset(c->key, 0, sizeof(c->key));
	c->mask = held & FROG_BTN_ALL;
}

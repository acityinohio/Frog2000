/* SPDX-License-Identifier: MIT
 *
 * round.c: does a loop of the 65816 only wait?  One round of it is done on a copy of the registers, with cpu.h itself,
 * on a bus that changes nothing.  If every register is as before, and nothing was written that was not there already,
 * the next round will be the same, for as long as what it reads stays the same.
 *
 * Only what cpu_mips.h asks for it; the simple version does without.  No source of an emulator was read for it.
 */
#include <string.h>
#include "snes.h"
#include "round.h"

static const struct pages *at;
static struct dry_chip *dry;
static int32_t took;		/* clocks, without the pause for the memory */
static int other;		/* something that may not be done dry */
static int blank = -1;		/* what 4212 says: its bits 7, 6 and 0; or -1: nobody may ask it, but 4210 */
struct round cpu_rounds;
static uint8_t mdr;
static int trial = -1;		/* cpu_longest(): this instruction; the bus says 255 to all else */
static unsigned accesses;

static void cycle(unsigned clocks) { took += (int32_t)clocks; }
static uint8_t dry_read(uint32_t a)
{
	const uint8_t *p;
	unsigned o = a & 0xffff;

	if (trial >= 0) {			/* there is no map yet */
		took += 8;
		return accesses++ ? 255 : (uint8_t)trial;
	}
	p = at->rd[a >> 13];
	if (p) {
		cycle(at->clocks[a >> 13]);
		return mdr = p[a & at->mask[a >> 13]];
	}
	for (unsigned i = 0; i < 4; i++)
		if (dry->said[i].a == a) {
			unsigned k = 0;

			while (k < dry->n && dry->used[k].a != a)
				k++;
			if (k == dry->n)
				dry->used[dry->n++] = dry->said[i];
			cycle(a & 0x400000 || (a & 0xffff) >= 0x6000 ? at->clocks[a >> 13] : 6);
			return mdr = dry->said[i].is;
		}
	cycle(6);
	if (!(a & 0x400000) && o >= 0x2140 && o < 0x2180) {
		cpu_rounds.sound = 1;
		return mdr = sn.apu.out[o & 3];
	}
	if (!(a & 0x400000) && o == 0x4210 && !sn.nmi_flag && blank < 0)
		return mdr = (uint8_t)((mdr & 0x70) | 2);
	if (!(a & 0x400000) && o == 0x4212 && blank >= 0) {
		other |= cpu_rounds.blank;
		cpu_rounds.blank = 1;
		return mdr = (uint8_t)((mdr & 0x3e) | blank);
	}
	other = 1;
	return mdr;
}
static void dry_write(uint32_t a, uint8_t v)
{
	uint8_t *p;

	if (trial >= 0) {
		took += 8;
		accesses++;
		return;
	}
	p = at->wr[a >> 13];

	if (p && p[a & at->mask[a >> 13]] == v)
		cycle(at->clocks[a >> 13]);
	else
		other = 1;
	mdr = v;
}
#define BUS_R(a) dry_read(a)
#define BUS_W(a, v) dry_write(a, v)
#define BUS_IDLE() cycle(6)
#include "cpu.h"

/* one round, that begins at these registers and leaves them as they are then: its clocks, or 0 if it does more than wait */
static int32_t dry_round(ref_t *now, const struct pages *pages, struct dry_chip *said)
{
	const uint16_t pc = now->pc;
	const uint8_t pb = now->pb, p = now->p;
	int wai = 0;

	at = pages;
	dry = said;
	dry->n = 0;
	took = other = 0;
	cpu_rounds = (struct round){ .n = 0 };
	mdr = sn.mdr;
	for (int i = 0; i < ROUND_MOST && !other; i++) {
		const int32_t before = took;

		if (now->waiting) {		/* an interrupt that is not allowed ends WAI all the same: as in step() */
			if (!(sn.irq_flag | sn.chip_irq))
				return 0;
			now->waiting = 0;
			took += 12;
			wai = 1;
		}
		cpu_rounds.begins[cpu_rounds.n] = at->clocks[((uint32_t)now->pb << 16 | now->pc) >> 13];
		ref_step(now);
		cpu_rounds.step[cpu_rounds.n++] = (uint8_t)(took - before);
		if ((now->p ^ p) & FI)	/* an interrupt can come in one part of the round and not in the other */
			return 0;
		if (now->pc == pc && !now->waiting) {
			if (wai)
				cpu_rounds.n = 0;
			return !other && now->pb == pb && !now->stopped ? took : 0;
		}
	}
	return 0;
}
static int as_before(const ref_t *now, const ref_t *c)
{
	return now->a == c->a && now->x == c->x && now->y == c->y && now->s == c->s && now->d == c->d && now->db == c->db && now->p == c->p && now->e == c->e;
}
int32_t cpu_round(const ref_t *c, const struct pages *pages, struct dry_chip *said)
{
	ref_t now = *c;
	int32_t round = dry_round(&now, pages, said);

	return as_before(&now, c) ? round : 0;
}
int32_t cpu_round_blank(const ref_t *c, const struct pages *pages, struct dry_chip *said, int is, ref_t *after)
{
	static const uint8_t from[] = { 0, 0, 0, 1, 1 }, to[] = { 0, 0, 1, 1, 0 };	/* 1: in the blank */
	struct round first = { .n = 0 };
	int32_t round = 0;
	ref_t behind[2] = { *c };

	for (int i = 0; i < 5; i++) {
		ref_t now = behind[from[i]];
		int32_t n;

		blank = (is & 0x81) | to[i] << 6;
		n = dry_round(&now, pages, said);
		blank = -1;
		if (!n || !cpu_rounds.blank || said->n || cpu_rounds.sound || (i && (n != round || memcmp(&first, &cpu_rounds, sizeof(first)))) ||
		    (i != 0 && i != 2 && !as_before(&now, &behind[to[i]])))
			return 0;
		round = n;
		first = cpu_rounds;
		behind[to[i]] = now;
	}
	*after = behind[0];
	return as_before(c, &behind[0]) || as_before(c, &behind[1]) ? round : 0;
}

void cpu_longest(uint8_t to[256])
{
	for (trial = 0; trial < 256; trial++) {
		int32_t most = 0;

		for (unsigned k = 0; k < 8; k++) {	/* both widths, and branches that are taken; the indices go over a page */
			ref_t c = { 0 };

			c.p = (uint8_t)((k & 3) << 4 | (k & 4 ? FC | FZ | FV | FN : 0));
			c.x = c.y = 255;
			c.d = 0x101;
			c.s = 0x1000;
			took = 0;
			accesses = 0;
			ref_step(&c);
			if (accesses > c.pc)		/* it asks for more than itself: two of them could take 12 */
				took += 8;
			if (took > most)
				most = took;
		}
		to[trial] = (uint8_t)most;
	}
	trial = -1;
}

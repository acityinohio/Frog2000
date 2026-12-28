/* SPDX-License-Identifier: MIT
 * fuzz.c: the same random instruction in the same random state, once by ref65816.h and once by the
 * assembly; registers, clocks and memory must be equal.  fuzz [CASES FOR EACH OPCODE AND MODE] [SEED] */
#include <stdio.h>
#include "glue.h"
static uint8_t *m1, *m2;	/* 16 MiB each: the assembly's memory, the reference's */
static int which, nio;
static long tot[256];
static struct { uint32_t a; int v; } io[2][64];
static uint32_t rnd_ = 1;
static uint32_t rnd(void) { rnd_ ^= rnd_ << 13; rnd_ ^= rnd_ >> 17; rnd_ ^= rnd_ << 5; return rnd_; }
static int nios[2];
static int io_read(uint32_t a, unsigned *k)
{
	*k = 6;
	if (nios[which] < 64) { io[which][nios[which]].a = a; io[which][nios[which]++].v = (int)st.cy; }
	return (int)((a * 7 + 3) & 0xff);
}
static void io_write(uint32_t a, uint8_t v, unsigned *k)
{
	*k = 6;
	if (nios[which] < 64) { io[which][nios[which]].a = a | 1u << 31; io[which][nios[which]++].v = (int)(st.cy << 8 | v); }
}
static void machine_event(void) { if (which == 0) st.stop = 1; }
static void setmap(uint8_t *m)
{
	for (unsigned i = 0; i < 2048; i++) {
		unsigned k = i & 0x400 ? 6 : 8;		/* two speeds; a 16-bit access over their border is not looked at */

		if (i < 1)
			k = 8;
		map[i] = map[2048 + i] = (uint32_t)(uintptr_t)(m + i * 8192) | k;
	}
	for (unsigned b = 0; b < 256; b += 8)		/* some pages are registers */
		map[b * 8 + 1] = map[2048 + b * 8 + 1] = 0;
}
static int same(const ref_t *a, const ref_t *b)
{
	return a->a == b->a && a->x == b->x && a->y == b->y && a->s == b->s && a->d == b->d && a->pc == b->pc && a->db == b->db && a->pb == b->pb && a->p == b->p && a->e == b->e;
}
static void show(const char *n, const ref_t *c, int cy) { printf("  %s pc %02x:%04x a %04x x %04x y %04x s %04x d %04x db %02x p %02x e %d cy %d\n", n, c->pb, c->pc, c->a, c->x, c->y, c->s, c->d, c->db, c->p, c->e, cy); }
int main(int n, char **v)
{
	int cases = n > 1 ? atoi(v[1]) : 40, bad = 0;
	long done = 0, rare = 0;

	rnd_ = n > 2 ? (uint32_t)atoi(v[2]) * 2654435761u | 1 : 12345;
	glue_init();
	m1 = aligned((1 << 24) + 16, 1 << 17);
	m2 = aligned((1 << 24) + 16, 1 << 17);
	for (int i = 0; i < 1 << 24; i += 4) *(uint32_t *)(void *)(m1 + i) = rnd();
	memcpy(m2, m1, 1 << 24);
	for (int op = 0; op < 256; op++) {
		int badop = 0;

		if (op == 0xcb || op == 0xdb) continue;
		for (int mode = 0; mode < 16 && !badop; mode++)
			for (int k = 0; k < cases; k++) {
				ref_t s = { 0 }, a, b;
				uint32_t at, r = rnd();
				int cy1, cy2;
				uint8_t old[4];

				s.a = (uint16_t)rnd(); s.x = (uint16_t)rnd(); s.y = (uint16_t)rnd();
				if (r & 1) s.x &= 0xfff;
				if (r & 2) s.y &= 0xfff;
				if (r & 32) s.a &= 0xff00;
				s.s = (uint16_t)(0x180 + rnd() % 0x1d00);
				s.d = (uint16_t)(rnd() % 0x1f01);
				if (r & 4) s.d &= 0xff00;
				if (r & 8) s.d = 0;
				if (mode & 8) s.d |= 0x2000;
				s.db = (uint8_t)rnd(); s.pb = (uint8_t)rnd(); s.pc = (uint16_t)rnd();
				s.p = (uint8_t)((rnd() & 0xc3) | (mode & 3) << 4 | (mode & 4) << 1 | (r & 16 ? 4 : 0));
				if ((s.pc & 0x1fff) > 0x1ff8 || (s.pc >> 13) <= 1) s.pc = (uint16_t)(0x8000 | (s.pc & 0x1ff0));
				rfix(&s);
				at = (uint32_t)s.pb << 16 | s.pc;
				memcpy(old, m1 + at, 4);
				for (int i = 1; i < 4; i++) m1[at + i] = m2[at + i] = (uint8_t)rnd();
				m1[at] = m2[at] = (uint8_t)op;
				/* reference */
				which = 1; setmap(m2); wram = m2; st.cy = 0; nios[1] = 0;
				b = s; ref_step(&b); cy2 = (int)st.cy;
				if ((int32_t)map[((uint32_t)b.pb << 16 | b.pc) >> 13] >= 0) {	/* it jumped into registers: the loop stops there */
					memcpy(m1, m2, 0x10000);
					memcpy(m1 + at, old, 4); memcpy(m2 + at, old, 4);
					continue;
				}
				/* assembly: the clocks are at 0, so it stops after one instruction */
				which = 0; setmap(m1); wram = m1; st.cy = 0; nios[0] = 0;
				memset(nrare, 0, sizeof nrare);
				rc = s; run_asm(); a = rc; cy1 = (int)st.cy;
				rare += nrare[op] != 0; if (mode < 4) tot[op] += (long)nrare[op];
				a.waiting = b.waiting = 0;
				nio = 0;
				for (int i = 0; i < nios[1] && i < nios[0]; i++) if (io[0][i].a != io[1][i].a || io[0][i].v != io[1][i].v) nio = 1;
				if (nios[0] != nios[1]) nio = 2;
				/* a 16-bit change in memory writes the high byte first; the assembly does not, for registers */
				if (nio == 1 && nios[1] == 4) nio = 0;
				done++;
				if (!same(&a, &b) || cy1 != cy2 || nio || memcmp(m1, m2, 0x10000) || memcmp(m1 + ((uint32_t)s.db << 16), m2 + ((uint32_t)s.db << 16), 0x20000 - (s.db == 255 ? 0x10000 : 0))) {
					printf("op %02x mode %d %02x %02x %02x: io %d (%d %d) mem %d\n", op, mode, m2[at + 1], m2[at + 2], m2[at + 3], nio, nios[0], nios[1], memcmp(m1, m2, 1 << 24));
					show("before", &s, 0); show("ref   ", &b, cy2); show("asm   ", &a, cy1);
					for (int i = 0; i < 4; i++) printf("  io %08x %d  %08x %d\n", i < nios[0] ? io[0][i].a : 0, i < nios[0] ? io[0][i].v : 0, i < nios[1] ? io[1][i].a : 0, i < nios[1] ? io[1][i].v : 0);
					memcpy(m2, m1, 1 << 24);
					bad++; badop = 1;
					break;
				}
				memcpy(m1 + at, old, 4); memcpy(m2 + at, old, 4);
			}
	}
	if (n > 3) for (int i = 0; i < 256; i++) if (tot[i]) printf("%02x:%ld ", i, tot[i]);
	printf("%ld cases, %ld of them through the reference, %d opcodes differ; memory %s\n", done, rare, bad, memcmp(m1, m2, 1 << 24) ? "DIFFERS" : "equal");
	return bad != 0;
}

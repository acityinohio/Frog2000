/* SPDX-License-Identifier: MIT
 * sst.c: runs the reference over the tests of SingleStepTests/65816, converted by sst.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
static uint8_t *mem;
static struct { uint32_t a; int v; } log_[16384];
static int nlog;
static uint8_t br(uint32_t a) { if (nlog < 16384) { log_[nlog].a = a; log_[nlog++].v = mem[a]; } return mem[a]; }
static void bw(uint32_t a, uint8_t v) { mem[a] = v; if (nlog < 16384) { log_[nlog].a = a | 1u << 24; log_[nlog++].v = v; } }
static void bi(void) { if (nlog < 16384) { log_[nlog].a = ~0u; log_[nlog++].v = 0; } }
#define BUS_R(a) br(a)
#define BUS_W(a, v) bw(a, v)
#define BUS_IDLE() bi()
#include "ref65816.h"
static uint32_t g(FILE *f) { uint32_t v; if (fread(&v, 4, 1, f) != 1) exit(3); return v; }
int main(int n, char **v)
{
	int allbad = 0;

	mem = calloc(1, 1 << 24);
	for (int i = 1; i < n; i++) {
		FILE *f = fopen(v[i], "rb");
		uint32_t cnt = g(f);
		int bad = 0, badseq = 0;

		for (uint32_t t = 0; t < cnt; t++) {
			ref_t c, e;
			uint32_t r[2][10], nr, ad[8192], fin, vals[8192], nc, block;
			int ok = 1, seq = 1;

			memset(&c, 0, sizeof c);
			memset(&e, 0, sizeof e);
			for (int k = 0; k < 20; k++) r[k / 10][k % 10] = g(f);
#define L(c, r) c.pc = r[0], c.s = r[1], c.p = r[2], c.a = r[3], c.x = r[4], c.y = r[5], c.db = r[6], c.d = r[7], c.pb = r[8], c.e = r[9]
			L(c, r[0]); L(e, r[1]);
			rfix(&c);
			nr = g(f);
			for (uint32_t k = 0; k < nr; k++) { ad[k] = g(f); mem[ad[k]] = g(f); }
			fin = g(f);
			for (uint32_t k = 0; k < fin; k++) { ad[nr + k] = g(f); vals[k] = g(f); }
			nc = g(f);
			nlog = 0;
			block = c.pc;
			do ref_step(&c); while ((mem[c.pb << 16 | c.pc] == 0x44 || mem[c.pb << 16 | c.pc] == 0x54) && c.pc == block && nlog < (int)nc && nc > 20);
			for (uint32_t k = 0; k < nc; k++) {
				uint32_t a = g(f), x = g(f);
				if ((int)k >= nlog || log_[k].a != a || (a != ~0u && (uint32_t)log_[k].v != x)) seq = 0;
			}
			if ((int)nc != nlog) seq = 0;
			ok = c.pc == e.pc && c.s == e.s && c.p == e.p && c.a == e.a && c.x == e.x && c.y == e.y && c.db == e.db && c.d == e.d && c.pb == e.pb && c.e == e.e;
			for (uint32_t k = 0; k < fin; k++) if (mem[ad[nr + k]] != vals[k]) ok = 0;
			if ((!ok || !seq) && bad + badseq < 1) {
				printf("%s #%u ok %d seq %d: pc %x s %x p %02x a %x x %x y %x db %x d %x pb %x | want pc %x s %x p %02x a %x x %x y %x db %x d %x pb %x\n", v[i], t, ok, seq,
				       c.pc, c.s, c.p, c.a, c.x, c.y, c.db, c.d, c.pb, e.pc, e.s, e.p, e.a, e.x, e.y, e.db, e.d, e.pb);
				for (int k = 0; k < nlog && k < 12; k++) printf(" %x=%x", log_[k].a, log_[k].v);
				printf(" (%d, want %u)\n", nlog, nc);
			}
			bad += !ok; badseq += ok && !seq;
			for (uint32_t k = 0; k < nr + fin; k++) mem[ad[k]] = 0;
			for (int k = 0; k < nlog; k++) if (log_[k].a != ~0u) mem[log_[k].a & 0xffffff] = 0;
		}
		if (bad || badseq) { printf("%s: %d wrong, %d only in the bus order, of %u\n", v[i], bad, badseq, cnt); allbad++; }
		fclose(f);
	}
	printf("%d files, %d with differences\n", n - 1, allbad);
	return allbad != 0;
}

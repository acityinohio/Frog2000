/* SPDX-License-Identifier: MIT
 *
 * test/cpu.c: the processor against the lists of github.com/SingleStepTests/sm83, which test/cpu.py turned into a
 * simple file: for each case the registers and memory before and behind, and the accesses in their order.
 *
 *   cpu FILE
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../gb.h"

static sm83_t cpu;
#define CPU cpu
#include "../cpu.h"

typedef struct { uint16_t a; uint8_t v, kind; } bus_t;		/* kind: 0 idle, 1 read, 2 write */
static uint8_t mem[0x10000];
static bus_t did[16];
static unsigned n_did;

static void note(uint16_t a, uint8_t v, uint8_t kind)
{
	if (n_did < 16)
		did[n_did] = (bus_t){ a, v, kind };
	n_did++;
}
static uint8_t rd(uint16_t a) { note(a, mem[a], 1); return mem[a]; }
static void wr(uint16_t a, uint8_t v) { note(a, v, 2); mem[a] = v; }
static void idle(void) { note(0, 0, 0); }
static void cpu_stop(void) { }

typedef struct {
	uint16_t pc, sp;
	uint8_t a, f, b, c, d, e, h, l, ime, ei, n, op[2];
	uint8_t pad;
	struct { uint16_t a; uint8_t v, pad; } m[16];
} side_t;
typedef struct { side_t before, behind; uint32_t n; bus_t bus[8]; } case_t;

int main(int argc, char **argv)
{
	static case_t t;
	static unsigned wrong_of[0x200];
	unsigned long cases = 0, wrong = 0;
	FILE *f = fopen(argc > 1 ? argv[1] : "", "rb");

	if (!f)
		return fprintf(stderr, "cpu FILE\n"), 2;
	while (fread(&t, sizeof(t), 1, f) == 1) {
		const side_t *s = &t.before, *e = &t.behind;
		int bad = 0;

		for (unsigned i = 0; i < s->n; i++)
			mem[s->m[i].a] = s->m[i].v;
		cpu = (sm83_t){ .sp = s->sp, .pc = s->pc, .ime = s->ime };
		cpu.a = s->a, cpu.f = s->f, cpu.b = s->b, cpu.c = s->c;
		cpu.d = s->d, cpu.e = s->e, cpu.h = s->h, cpu.l = s->l;
		n_did = 0;
		cpu_do(next8());
		bad |= cpu.pc != e->pc || cpu.sp != e->sp || cpu.a != e->a || cpu.f != e->f || cpu.b != e->b ||
			cpu.c != e->c || cpu.d != e->d || cpu.e != e->e || cpu.h != e->h || cpu.l != e->l ||
			cpu.ime != e->ime || cpu.ei != e->ei;
		for (unsigned i = 0; i < e->n; i++)
			bad |= mem[e->m[i].a] != e->m[i].v;
		if (s->op[0] != 0x76 && s->op[0] != 0x10) {	/* HALT, STOP: the list goes on, the rest is the machine's */
			bad |= n_did != t.n;
			for (unsigned i = 0; i < n_did && i < t.n; i++)
				bad |= did[i].kind != t.bus[i].kind ||
					(did[i].kind && (did[i].a != t.bus[i].a || did[i].v != t.bus[i].v));
		}
		cases++;
		if (bad && !wrong_of[s->op[0] | (s->op[0] == 0xcb ? 0x100 | s->op[1] : 0)]++)
			printf("%02x %02x: pc %04x %04x sp %04x %04x af %02x%02x %02x%02x ime %d %d ei %d %d, %u of %u accesses\n",
				s->op[0], s->op[1], cpu.pc, e->pc, cpu.sp, e->sp, cpu.a, cpu.f, e->a, e->f, cpu.ime,
				e->ime, cpu.ei, e->ei, n_did, t.n);
		wrong += bad != 0;
	}
	fclose(f);
	printf("%lu cases, %lu wrong\n", cases, wrong);
	return wrong != 0 || !cases;
}

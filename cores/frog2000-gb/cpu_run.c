/* SPDX-License-Identifier: MIT
 *
 * cpu_run.c: cpu_run() of fast.h in C.  The console has it in assembly (sm83_mips.py); this one is for other computers,
 * and the judge of that one: same registers, same accesses at the same L, same way out.
 *
 * No source of an emulator was read for it.
 */
#include "fast.h"

#define CPU gb.cpu
#include "cpu.h"

/* L lies in fast.left.  Each M-cycle takes its 4 before the access, but the first one of an instruction: fast.h says
 * why.  So the last one of them is missing at the end, and cpu_run() takes it there */
static uint8_t rd(uint16_t a)
{
	const uint8_t *p = fast.rd[a >> 12];

	fast.left -= 4;
	if (p)
		return p[a];
	if (a >= 0xff80 && a != 0xffff)
		return gb.high[a & 0xff];
	fast.same = INT32_MAX;
	return fast_read(a);
}
static void wr(uint16_t a, uint8_t v)
{
	uint8_t *p = fast.wr[a >> 12];

	fast.left -= 4;
	if (p)
		p[a] = v;
	else if (a >= 0xff80 && a != 0xffff)
		gb.high[a & 0xff] = v;
	else
		fast_write(a, v);
}
static void idle(void) { fast.left -= 4; }
static void cpu_stop(void) { fast.stopped = 1; }

void cpu_run(void)
{
	while (fast.left > 0) {
		const uint16_t pc = CPU.pc;
		const uint8_t *p = fast.code[pc >> 12] ? fast.code[pc >> 12] : fast.edge[pc >> 12];
		uint8_t op;

		if (!fast_runs(pc))
			return;
		op = p ? p[pc] : gb.high[pc & 0xff];
		CPU.pc++;
		cpu_do(op);
		if (op == 0xd9 || (CPU.ei && fast.left > 4))
			fast_ime();
		fast.left -= 4;
		if (CPU.halted || CPU.ei || fast.stopped)
			return;
	}
}

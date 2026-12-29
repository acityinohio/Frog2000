/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * cost-by-function.c: a qemu plugin (GPL as qemu's plugin interface): what a frame costs, by function.
 * Only a tool for measuring; no part of the new core.
 *
 *   syms=FILE   the output of nm -n
 *   frame=HEX   the address of pr_frame()
 *   odd=1       count what lies after every second call only, instead of after every first
 *
 * The two caches are those of the console: 16 KiB, 2-way, 16-byte lines, the oldest line goes, a store brings none in
 * (as in tools/pr-cost.c).
 * They run all the time, also where nothing is counted.  Milliseconds as in docs/hardware.md.
 */
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define SETS 512
typedef struct { uint32_t at; char name[60]; uint64_t insns, code, load, store, back; } sym_t;
typedef struct { uint32_t insns, lines; sym_t *sym; uint32_t line[]; } block_t;

static GArray *syms;
static uint32_t frame_at, icache[SETS][2], dcache[SETS][2], last_store;
static uint8_t changed[SETS][2];
static int on, calls, odd;

static int miss(uint32_t set[2], uint32_t line)
{
	if (set[0] == line)
		return 0;
	if (set[1] == line) {
		set[1] = set[0];
		set[0] = line;
		return 0;
	}
	set[1] = set[0];
	set[0] = line;
	return 1;
}

static sym_t *find(uint32_t at)
{
	unsigned lo = 0, hi = syms->len;

	while (hi - lo > 1) {
		unsigned m = (lo + hi) / 2;

		if (g_array_index(syms, sym_t, m).at <= at)
			lo = m;
		else
			hi = m;
	}
	return &g_array_index(syms, sym_t, lo);
}

static void run_block(unsigned vcpu, void *u)
{
	block_t *b = u;

	(void)vcpu;
	for (uint32_t i = 0; i < b->lines; i++) {
		int m = miss(icache[b->line[i] % SETS], b->line[i]);

		if (on)
			b->sym->code += m;
	}
	if (on)
		b->sym->insns += b->insns;
}

static void run_frame(unsigned vcpu, void *u)
{
	(void)vcpu;
	(void)u;
	calls++;
	on = (calls & 1) ^ odd;
}

static void run_mem(unsigned vcpu, qemu_plugin_meminfo_t info, uint64_t at, void *u)
{
	uint32_t line = (uint32_t)at >> 4;
	uint32_t *set = dcache[line % SETS];
	uint8_t *ch = changed[line % SETS], st = qemu_plugin_mem_is_store(info);
	sym_t *s = u;

	(void)vcpu;
	if (set[0] != line && set[1] != line && st) {
		if (on)
			s->store += line != last_store;
		last_store = line;
		return;
	}
	if (set[0] != line) {
		uint8_t c = ch[1];

		ch[1] = ch[0];
		if (miss(set, line)) {
			if (on) {
				s->load++;
				s->back += c;
			}
			c = 0;
		}
		ch[0] = c;
	}
	ch[0] |= st;
}

static void translate(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	block_t *b = g_malloc(sizeof(*b) + 4 * n);
	uint32_t last = ~0u;

	(void)id;
	b->insns = n;
	b->lines = 0;
	b->sym = find(qemu_plugin_tb_vaddr(tb));
	for (size_t i = 0; i < n; i++) {
		uint32_t line = (uint32_t)qemu_plugin_insn_vaddr(qemu_plugin_tb_get_insn(tb, i)) >> 4;

		if (line != last)
			b->line[b->lines++] = last = line;
	}
	if ((uint32_t)qemu_plugin_tb_vaddr(tb) == frame_at)
		qemu_plugin_register_vcpu_tb_exec_cb(tb, run_frame, QEMU_PLUGIN_CB_NO_REGS, NULL);
	qemu_plugin_register_vcpu_tb_exec_cb(tb, run_block, QEMU_PLUGIN_CB_NO_REGS, b);
	for (size_t i = 0; i < n; i++)
		qemu_plugin_register_vcpu_mem_cb(qemu_plugin_tb_get_insn(tb, i), run_mem,
						 QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, b->sym);
}

static double ms(const sym_t *s)
{
	return (1.65 * s->insns + 171 * s->code + 108 * s->load + 41 * s->store + 141 * s->back) / 918000 / MAX(calls / 2, 1);
}

static int slower(const void *a, const void *b)
{
	double x = ms(a), y = ms(b);

	return (x < y) - (x > y);
}

static void done(qemu_plugin_id_t id, void *u)
{
	int k = MAX(calls / 2, 1);

	(void)id;
	(void)u;
	qsort(syms->data, syms->len, sizeof(sym_t), slower);
	for (unsigned i = 0; i < syms->len; i++) {
		sym_t *s = &g_array_index(syms, sym_t, i);
		char line[200];

		if (ms(s) < 0.002)
			break;
		snprintf(line, sizeof(line), "P %-20s %7.3f ms %8lu insns %6lu code %6lu load %6lu store %6lu back\n", s->name, ms(s),
			 (unsigned long)(s->insns / k), (unsigned long)(s->code / k), (unsigned long)(s->load / k),
			 (unsigned long)(s->store / k), (unsigned long)(s->back / k));
		qemu_plugin_outs(line);
	}
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	(void)info;
	syms = g_array_new(0, 1, sizeof(sym_t));
	memset(icache, 255, sizeof(icache));
	memset(dcache, 255, sizeof(dcache));
	for (int i = 0; i < argc; i++) {
		if (!strncmp(argv[i], "frame=", 6))
			frame_at = strtoul(argv[i] + 6, NULL, 16);
		if (!strcmp(argv[i], "odd=1"))
			odd = 1;
		if (!strncmp(argv[i], "syms=", 5)) {
			FILE *f = fopen(argv[i] + 5, "r");
			sym_t s;
			char type;

			if (!f)
				return 1;
			memset(&s, 0, sizeof(s));
			while (fscanf(f, "%x %c %59s", &s.at, &type, s.name) == 3)
				if (type == 't' || type == 'T')
					g_array_append_val(syms, s);
			fclose(f);
		}
	}
	if (!syms->len)
		return 1;
	qemu_plugin_register_vcpu_tb_trans_cb(id, translate);
	qemu_plugin_register_atexit_cb(id, done, NULL);
	return 0;
}

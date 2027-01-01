/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * trace.c: a qemu plugin (GPL as qemu's plugin interface): writes what a program does with its two caches, as 32-bit
 * numbers.  Only a tool for train.sh; no part of the core.
 *
 *   frame=HEX   the address of pr_frame(), which is called before each picture
 *   code=FILE   which code runs, one straight piece after the other: its address / 4 in the lower 23 bits, and behind them how
 *               many instructions, up to 511
 *   data=FILE   which 16 bytes are read (address / 16).  Not those of the stack: where it lies nobody knows before, and not
 *               what is written, for a store brings nothing into the cache
 *   skip=N      pictures before (4); then this one and every 7th after it are written, with FFFFFFFF before each (some games
 *               do other work in every second picture)
 *   pictures=N  so many are written (4)
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

typedef struct { FILE *f; uint32_t last, buf[65536]; size_t n; } out_t;
static out_t code, data;
static uint32_t frame_at;
static long frames, skip = 4, pictures = 4;
static int on;

static void put(out_t *o, uint32_t v)
{
	o->last = o->buf[o->n++] = v;
	if (o->n == 65536) {
		fwrite(o->buf, 4, o->n, o->f);
		o->n = 0;
	}
}
static void picture(unsigned cpu, void *u)
{
	(void)cpu; (void)u;
	frames++;
	on = frames > skip && (frames - skip) % 7 == 1 && frames < skip + 7 * pictures;
	if (on) {
		put(&code, 0xffffffff);
		put(&data, 0xffffffff);
	}
}
static void block(unsigned cpu, void *u)
{
	(void)cpu;
	if (on)
		put(&code, (uint32_t)(uintptr_t)u);
}
static void load(unsigned cpu, qemu_plugin_meminfo_t info, uint64_t at, void *u)
{
	(void)cpu; (void)info; (void)u;
	if (on && (uint32_t)at >> 4 != data.last)
		put(&data, (uint32_t)at >> 4);
}
static void translated(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	uint32_t from = (uint32_t)qemu_plugin_tb_vaddr(tb), n = (uint32_t)qemu_plugin_tb_n_insns(tb);

	(void)id;
	if (from == frame_at)
		qemu_plugin_register_vcpu_tb_exec_cb(tb, picture, QEMU_PLUGIN_CB_NO_REGS, NULL);
	qemu_plugin_register_vcpu_tb_exec_cb(tb, block, QEMU_PLUGIN_CB_NO_REGS,
					     (void *)(uintptr_t)((from >> 2 & 0x7fffff) | (n > 511 ? 511 : n) << 23));
	for (uint32_t i = 0; i < n; i++) {
		struct qemu_plugin_insn *q = qemu_plugin_tb_get_insn(tb, i);
		uint32_t w = 0;

		if (qemu_plugin_insn_data(q, &w, 4) != 4 || (w >> 21 & 31) != 29)	/* not by $29 */
			qemu_plugin_register_vcpu_mem_cb(q, load, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_R, NULL);
	}
}
static void end(qemu_plugin_id_t id, void *u)
{
	(void)id; (void)u;
	fwrite(code.buf, 4, code.n, code.f);
	fwrite(data.buf, 4, data.n, data.f);
	fclose(code.f);
	fclose(data.f);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	(void)info;
	for (int i = 0; i < argc; i++) {
		if (!strncmp(argv[i], "frame=", 6)) frame_at = (uint32_t)strtoul(argv[i] + 6, NULL, 16);
		if (!strncmp(argv[i], "code=", 5)) code.f = fopen(argv[i] + 5, "wb");
		if (!strncmp(argv[i], "data=", 5)) data.f = fopen(argv[i] + 5, "wb");
		if (!strncmp(argv[i], "skip=", 5)) skip = atol(argv[i] + 5);
		if (!strncmp(argv[i], "pictures=", 9)) pictures = atol(argv[i] + 9);
	}
	if (!code.f || !data.f)
		return 1;
	qemu_plugin_register_vcpu_tb_trans_cb(id, translated);
	qemu_plugin_register_atexit_cb(id, end, NULL);
	return 0;
}

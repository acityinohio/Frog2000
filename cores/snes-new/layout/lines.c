/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * lines.c: a qemu plugin (GPL as qemu's plugin interface): writes which 16 bytes of code a program needs, one after the
 * other, as 32-bit numbers (address / 16).  Only a tool for train.sh; no part of the new core.
 *
 *   frame=HEX   the address of pr_frame(), which is called before each picture
 *   out=FILE    where to
 *   tables=HEX,end=HEX   the 65816 runs from a copy behind the end of the program, 256 KiB at a round address: this is where
 *               it was copied from, and the end
 *   skip=N      pictures before (4); then this one and the 7th after it are written, with 0xffffffff before each (some games
 *               do other work in every second picture)
 *   pictures=N  so many are written, each the 7th after the one before (2)
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

static uint32_t frame_at, tables, program_end = 0xffffffff, last, buf[65536];
static long frames, skip = 4, pictures = 2;
static size_t n;
static FILE *out;

static int on(void) { return frames > skip && (frames - skip) % 7 == 1 && frames < skip + 7 * pictures; }
static void put(uint32_t v)
{
	buf[n++] = v;
	if (n == 65536) {
		fwrite(buf, 4, n, out);
		n = 0;
	}
}
static void picture(unsigned cpu, void *u)
{
	(void)cpu; (void)u;
	frames++;
	if (on())
		put(0xffffffff);
}
static void block(unsigned cpu, void *u)		/* u: its first line, and in the lowest 8 bits how many */
{
	uint64_t v = (uintptr_t)u;

	(void)cpu;
	if (!on())
		return;
	for (uint32_t i = 0; i < (v & 255); i++)
		if ((uint32_t)(v >> 8) + i != last)
			put(last = (uint32_t)(v >> 8) + i);
}
static void translated(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	uint32_t from = (uint32_t)qemu_plugin_tb_vaddr(tb), to = from + 4 * (uint32_t)qemu_plugin_tb_n_insns(tb) - 1;

	(void)id;
	if (from >= program_end) {
		to -= from;
		from = tables + (from & 0x3ffff);
		to += from;
	}
	if (from == frame_at)
		qemu_plugin_register_vcpu_tb_exec_cb(tb, picture, QEMU_PLUGIN_CB_NO_REGS, NULL);
	qemu_plugin_register_vcpu_tb_exec_cb(tb, block, QEMU_PLUGIN_CB_NO_REGS,
					     (void *)(uintptr_t)((uint64_t)(from >> 4) << 8 | ((to >> 4) - (from >> 4) + 1)));
}
static void end(qemu_plugin_id_t id, void *u)
{
	(void)id; (void)u;
	fwrite(buf, 4, n, out);
	fclose(out);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	(void)info;
	for (int i = 0; i < argc; i++) {
		if (!strncmp(argv[i], "frame=", 6)) frame_at = (uint32_t)strtoul(argv[i] + 6, NULL, 16);
		if (!strncmp(argv[i], "tables=", 7)) tables = (uint32_t)strtoul(argv[i] + 7, NULL, 16);
		if (!strncmp(argv[i], "end=", 4)) program_end = (uint32_t)strtoul(argv[i] + 4, NULL, 16);
		if (!strncmp(argv[i], "out=", 4)) out = fopen(argv[i] + 4, "wb");
		if (!strncmp(argv[i], "skip=", 5)) skip = atol(argv[i] + 5);
		if (!strncmp(argv[i], "pictures=", 9)) pictures = atol(argv[i] + 9);
	}
	if (!out)
		return 1;
	qemu_plugin_register_vcpu_tb_trans_cb(id, translated);
	qemu_plugin_register_atexit_cb(id, end, NULL);
	return 0;
}

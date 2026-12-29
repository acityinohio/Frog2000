/* SPDX-License-Identifier: MIT */
/* dtrace.c: a qemu plugin that writes down the data accesses of some frames,
 * for dopt.c (tbtrace.c does the same for the code).
 *   frame_pc=HEX  first address of the function that is called once per frame
 *   start=N n=N period=N total=N   frames start to start+n-1, then again after
 *                 each period, up to frame total
 *   out=FILE      uint32 per access: address / 16 * 2, + 1 for a store;
 *                 0xffffffff at the start of each frame
 * Left out: an access to one of the last two different lines.  It hits in a
 * 2-way LRU cache wherever things lie. */
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

static uint32_t frame_pc, last = ~0u, before = ~0u, buf[1 << 20];
static size_t nbuf;
static uint64_t frames, start, n = 1, period = 1, total;
static int on;
static FILE *out;

static void put(uint32_t v)
{
	if (nbuf == 1 << 20) { fwrite(buf, 4, nbuf, out); nbuf = 0; }
	buf[nbuf++] = v;
}

static void on_mem(unsigned cpu, qemu_plugin_meminfo_t info, uint64_t addr, void *u)
{
	uint32_t l = (uint32_t)addr >> 4;

	if (l == last) return;
	if (on && l != before) put(l << 1 | qemu_plugin_mem_is_store(info));
	before = last; last = l;
}

static void on_frame(unsigned cpu, void *u)
{
	on = frames >= start && frames < total && (frames - start) % period < n;
	frames++;
	if (on) { put(~0u); last = before = ~0u; }
}

static void on_block(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	if ((uint32_t)qemu_plugin_tb_vaddr(tb) == frame_pc)
		qemu_plugin_register_vcpu_tb_exec_cb(tb, on_frame, QEMU_PLUGIN_CB_NO_REGS, NULL);
	for (size_t i = 0; i < qemu_plugin_tb_n_insns(tb); i++)
		qemu_plugin_register_vcpu_mem_cb(qemu_plugin_tb_get_insn(tb, i), on_mem,
			QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, NULL);
}

static void on_exit_(qemu_plugin_id_t id, void *u)
{
	fwrite(buf, 4, nbuf, out);
	if (fclose(out)) abort();
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		char *v = strchr(argv[i], '=');
		if (!v) return -1;
		*v++ = 0;
		if (!strcmp(argv[i], "frame_pc")) frame_pc = strtoul(v, NULL, 16);
		else if (!strcmp(argv[i], "start")) start = strtoull(v, NULL, 0);
		else if (!strcmp(argv[i], "n")) n = strtoull(v, NULL, 0);
		else if (!strcmp(argv[i], "period")) period = strtoull(v, NULL, 0);
		else if (!strcmp(argv[i], "total")) total = strtoull(v, NULL, 0);
		else if (!strcmp(argv[i], "out")) out = fopen(v, "wb");
		else return -1;
	}
	if (!out || !frame_pc || !period) return -1;
	qemu_plugin_register_vcpu_tb_trans_cb(id, on_block);
	qemu_plugin_register_atexit_cb(id, on_exit_, NULL);
	return 0;
}

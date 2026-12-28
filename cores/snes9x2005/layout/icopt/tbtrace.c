/* SPDX-License-Identifier: MIT */
/* tbtrace.c: qemu TCG plugin; counts frames by executions of frame_pc and
 * records (pc, ninsns) of every executed TB for frames [start, start+n)
 * into file out (uint32 pairs). args: frame_pc=HEX,start=N,n=N,out=PATH */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
static uint32_t frame_pc; static long start, n, frame, period = 1000000000, total = 1000000000; static FILE *f;
static uint32_t buf[1 << 16]; static int nb;
static void tb_cb(unsigned int v, void *u)
{
	uint32_t pc = (uint32_t)((uintptr_t) u >> 8), k = (uint32_t)((uintptr_t) u & 0xff);
	if (pc == frame_pc) frame++;
	if (frame <= start || frame > start + total || (frame - start - 1) % period >= n) return;
	buf[nb++] = pc; buf[nb++] = k;
	if (nb == (1 << 16)) { fwrite(buf, 4, nb, f); nb = 0; }
}
static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	uint64_t pc = qemu_plugin_tb_vaddr(tb); size_t k = qemu_plugin_tb_n_insns(tb);
	qemu_plugin_register_vcpu_tb_exec_cb(tb, tb_cb, QEMU_PLUGIN_CB_NO_REGS, (void *)(uintptr_t)((pc << 8) | (k & 0xff)));
}
static void at_exit(qemu_plugin_id_t id, void *p) { fwrite(buf, 4, nb, f); fclose(f); }
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		char *e = strchr(argv[i], '='); if (!e) continue; *e++ = 0;
		if (!strcmp(argv[i], "frame_pc")) frame_pc = strtoul(e, 0, 16);
		else if (!strcmp(argv[i], "start")) start = atol(e);
		else if (!strcmp(argv[i], "n")) n = atol(e);
		else if (!strcmp(argv[i], "out")) f = fopen(e, "wb");
		else if (!strcmp(argv[i], "period")) period = atol(e);
		else if (!strcmp(argv[i], "total")) total = atol(e);
	}
	if (!f) return -1;
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}

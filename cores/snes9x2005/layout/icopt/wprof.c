/* SPDX-License-Identifier: MIT */
/* wprof.c: qemu TCG plugin. L1 I/D 16 KiB 2-way 16 B LRU (write-allocate),
 * caches always simulated; counting only in the window of frames
 * (skip, skip+n] where a frame starts at each execution of pc=arm.
 * args: arm=HEX,skip=W,n=N[,pc=1]  output: "tot insns imiss dmiss frames" and
 * with pc=1 per-pc lines "pc exec imiss dmiss" (totals over the window). */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
#define SETS 512
#define LS 4
typedef struct { uint32_t tag[SETS][2]; } C;
static C ic, dc;
typedef struct { uint32_t pc; uint64_t n, im, dm; } P;
static GHashTable *h;
static uint32_t arm; static uint64_t skip, nfr, frames; static int on, perpc;
static uint64_t TI, TIM, TDM;
static inline int acc(C *c, uint32_t a)
{
	uint32_t b = a >> LS, s = b & (SETS - 1);
	uint32_t *t = c->tag[s];
	if (t[0] == b) return 0;
	if (t[1] == b) { t[1] = t[0]; t[0] = b; return 0; }
	t[1] = t[0]; t[0] = b; return 1;
}
static void mem_cb(unsigned int v, qemu_plugin_meminfo_t info, uint64_t va, void *u)
{ int m = acc(&dc, (uint32_t) va); if (on) { ((P *) u)->dm += m; TDM += m; } }
static void insn_cb(unsigned int v, void *u)
{ P *p = u; int m = acc(&ic, p->pc); if (on) { p->n++; p->im += m; TI++; TIM += m; } }
static void arm_cb(unsigned int v, void *u)
{ frames++; on = frames > skip && frames <= skip + nfr; }
static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	for (size_t i = 0; i < n; i++) {
		struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(tb, i);
		uint32_t pc = (uint32_t) qemu_plugin_insn_vaddr(in);
		P *p = g_hash_table_lookup(h, GUINT_TO_POINTER(pc));
		if (!p) { p = g_new0(P, 1); p->pc = pc; g_hash_table_insert(h, GUINT_TO_POINTER(pc), p); }
		if (pc == arm) qemu_plugin_register_vcpu_insn_exec_cb(in, arm_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
		qemu_plugin_register_vcpu_insn_exec_cb(in, insn_cb, QEMU_PLUGIN_CB_NO_REGS, p);
		qemu_plugin_register_vcpu_mem_cb(in, mem_cb, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, p);
	}
}
static void pr(gpointer k, gpointer v, gpointer u)
{
	P *p = v; char b[96];
	if (!p->n && !p->im && !p->dm) return;
	snprintf(b, sizeof b, "%08x %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", p->pc, p->n, p->im, p->dm);
	qemu_plugin_outs(b);
}
static void at_exit(qemu_plugin_id_t id, void *u)
{
	char b[160];
	snprintf(b, sizeof b, "tot %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", TI, TIM, TDM, frames);
	qemu_plugin_outs(b);
	if (perpc) g_hash_table_foreach(h, pr, NULL);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		if (!strncmp(argv[i], "arm=", 4)) arm = strtoul(argv[i] + 4, 0, 16);
		else if (!strncmp(argv[i], "skip=", 5)) skip = strtoull(argv[i] + 5, 0, 10);
		else if (!strncmp(argv[i], "n=", 2)) nfr = strtoull(argv[i] + 2, 0, 10);
		else if (!strncmp(argv[i], "pc=", 3)) perpc = atoi(argv[i] + 3);
	}
	for (int s = 0; s < SETS; s++) ic.tag[s][0] = ic.tag[s][1] = dc.tag[s][0] = dc.tag[s][1] = ~0u;
	h = g_hash_table_new(NULL, NULL);
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}

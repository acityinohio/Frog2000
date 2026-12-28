/* SPDX-License-Identifier: MIT */
/* imulti.c: instruction cache misses of one run for up to 8 layouts of the same code at once (qemu plugin; the console's cache: 16 KiB, 2-way,
 * 16-byte lines, LRU).  ../retrain/wprof4.c gives the same misses and more, but one layout and 25 s a scene; this needs 3 s for all.
 * args: arm=HEX (retro_run),skip=W,n=N,map=FILE,...  FILE: "pc newpc" as ../retrain/remap.py writes it.
 * out, a line a frame: "F n insns misses0 misses1 ..." */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
#define SETS 512
#define MX 8
static uint32_t tag[MX][SETS][2]; static uint64_t im[MX], l[MX], ti, lti, skip, nfr, frames; static uint32_t arm; static GHashTable *rm[MX]; static int nm;
typedef struct { uint32_t ni, off[MX + 1], ln[]; } T;
static void tb_cb(unsigned v, void *u)
{
	T *t = u; ti += t->ni;
	for (int m = 0; m < nm; m++) for (uint32_t i = t->off[m]; i < t->off[m + 1]; i++) {
		uint32_t b = t->ln[i], *g = tag[m][b & (SETS - 1)];
		if (g[0] == b) continue;
		if (g[1] != b) im[m]++;
		g[1] = g[0]; g[0] = b;
	}
}
static void fr_out(void)
{
	char b[300]; int n;
	if (frames > skip && frames <= skip + nfr) { n = snprintf(b, sizeof b, "F %" PRIu64 " %" PRIu64, frames - skip - 1, ti - lti); for (int m = 0; m < nm; m++) n += snprintf(b + n, sizeof b - n, " %" PRIu64, im[m] - l[m]); snprintf(b + n, sizeof b - n, "\n"); qemu_plugin_outs(b); }
	memcpy(l, im, sizeof l); lti = ti;
}
static void arm_cb(unsigned v, void *u) { fr_out(); frames++; }
static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb); T *t = g_malloc0(sizeof *t + 4 * n * nm); uint32_t k = 0; t->ni = n;
	for (int m = 0; m < nm; m++) { uint32_t last = ~0u; t->off[m] = k;
		for (size_t i = 0; i < n; i++) { uint32_t pc = (uint32_t) qemu_plugin_insn_vaddr(qemu_plugin_tb_get_insn(tb, i)); gpointer v; if (rm[m] && g_hash_table_lookup_extended(rm[m], GUINT_TO_POINTER(pc), NULL, &v)) pc = GPOINTER_TO_UINT(v); if (pc >> 4 != last) t->ln[k++] = last = pc >> 4; } }
	t->off[nm] = k;
	if ((uint32_t) qemu_plugin_tb_vaddr(tb) == arm) qemu_plugin_register_vcpu_tb_exec_cb(tb, arm_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
	qemu_plugin_register_vcpu_tb_exec_cb(tb, tb_cb, QEMU_PLUGIN_CB_NO_REGS, t);
}
static void at_exit(qemu_plugin_id_t id, void *u) { fr_out(); }
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		if (!strncmp(argv[i], "arm=", 4)) arm = strtoul(argv[i] + 4, 0, 16);
		else if (!strncmp(argv[i], "skip=", 5)) skip = strtoull(argv[i] + 5, 0, 10);
		else if (!strncmp(argv[i], "n=", 2)) nfr = strtoull(argv[i] + 2, 0, 10);
		else if (!strncmp(argv[i], "map=", 4) && nm < MX) { FILE *f = fopen(argv[i] + 4, "r"); unsigned a, b; if (!f) { fprintf(stderr, "map?\n"); exit(2); } rm[nm] = g_hash_table_new(NULL, NULL); while (fscanf(f, "%x %x", &a, &b) == 2) g_hash_table_insert(rm[nm], GUINT_TO_POINTER(a), GUINT_TO_POINTER(b)); fclose(f); nm++; }
	}
	memset(tag, 0xff, sizeof tag);
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans); qemu_plugin_register_atexit_cb(id, at_exit, NULL); return 0;
}

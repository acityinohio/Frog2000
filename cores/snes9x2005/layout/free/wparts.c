/* SPDX-License-Identifier: MIT */
/* wparts.c (parts.sh): where a frame goes, by part of the core (qemu plugin; the console's caches: 16 KiB, 2-way, 16-byte lines, LRU).
 * Every instruction belongs to a part (map=FILE, "startpc endpc part", hex hex dec).  A line a frame and part:
 *   "G frame part insns imiss imiss_other dload dstore dmiss_other"
 * imiss_other, dmiss_other: misses on a line that was in the cache before and that ANOTHER part had pushed out.
 * args: arm=HEX (retro_run),skip=W,n=N,map=FILE,remap=F,dremap=F,gotmap=F (the last three as ../retrain/wprof4.c) */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
#define SETS 512
#define NG 32
typedef struct { uint32_t tag[SETS][2]; GHashTable *ev; } C;
static C ic, dc;
typedef struct { uint32_t pc, line, g; } P;
static struct { uint32_t a, b, g; } mp[20000]; static int nmp;
static uint64_t cnt[NG][6]; static uint32_t arm; static uint64_t skip, nfr, frames; static int on;
static GHashTable *h, *rm, *drm, *gm; static uint32_t glo = ~0u, ghi;
/* 0 hit, 1 miss, 2 miss on a line another part pushed out */
static inline int acc(C *c, uint32_t b, uint32_t g)
{
	uint32_t *t = c->tag[b & (SETS - 1)];
	if (t[0] == b) return 0;
	if (t[1] == b) { t[1] = t[0]; t[0] = b; return 0; }
	int r = 1; gpointer v;
	if (g_hash_table_lookup_extended(c->ev, GUINT_TO_POINTER(b), NULL, &v) && GPOINTER_TO_UINT(v) != g) r = 2;
	if (t[1] != ~0u) g_hash_table_insert(c->ev, GUINT_TO_POINTER(t[1]), GUINT_TO_POINTER(g));
	t[1] = t[0]; t[0] = b; return r;
}
static uint32_t mapped(uint32_t va)
{
	gpointer v; static uint32_t lo = ~0u, ln;
	if (va >= glo && va < ghi) { if (g_hash_table_lookup_extended(gm, GUINT_TO_POINTER(va & ~3u), NULL, &v)) return GPOINTER_TO_UINT(v) >> 4; }
	else if (rm && g_hash_table_lookup_extended(rm, GUINT_TO_POINTER(va & ~3u), NULL, &v)) return GPOINTER_TO_UINT(v) >> 4;
	uint32_t b = va >> 4;
	if (!drm) return b;
	if (b == lo) return ln;
	lo = b; ln = g_hash_table_lookup_extended(drm, GUINT_TO_POINTER(b), NULL, &v) ? GPOINTER_TO_UINT(v) : b;
	return ln;
}
static void mem_cb(unsigned c, qemu_plugin_meminfo_t info, uint64_t va, void *u)
{
	P *p = u; int r = acc(&dc, mapped((uint32_t) va), p->g);
	if (r && on) { cnt[p->g][qemu_plugin_mem_is_store(info) ? 4 : 3]++; if (r == 2) cnt[p->g][5]++; }
}
static void insn_cb(unsigned c, void *u)
{
	P *p = u; int r = acc(&ic, p->line, p->g);
	if (!on) return;
	cnt[p->g][0]++; if (r) { cnt[p->g][1]++; if (r == 2) cnt[p->g][2]++; }
}
static void fr_out(void)
{
	char b[200];
	if (on) for (int g = 0; g < NG; g++) if (cnt[g][0]) {
		snprintf(b, sizeof b, "G %" PRIu64 " %d %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", frames - skip - 1, g, cnt[g][0], cnt[g][1], cnt[g][2], cnt[g][3], cnt[g][4], cnt[g][5]);
		qemu_plugin_outs(b);
	}
	memset(cnt, 0, sizeof cnt);
}
static void arm_cb(unsigned c, void *u) { fr_out(); frames++; on = frames > skip && frames <= skip + nfr; }
static uint32_t part(uint32_t pc)
{
	int lo = 0, hi = nmp;
	while (lo < hi) { int m = (lo + hi) / 2; if (mp[m].b <= pc) lo = m + 1; else hi = m; }
	return lo < nmp && mp[lo].a <= pc ? mp[lo].g : 0;
}
static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	for (size_t i = 0; i < n; i++) {
		struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(tb, i); uint32_t pc = (uint32_t) qemu_plugin_insn_vaddr(in);
		P *p = g_hash_table_lookup(h, GUINT_TO_POINTER(pc));
		if (!p) { gpointer v; p = g_new0(P, 1); p->pc = pc; p->g = part(pc); p->line = pc >> 4;
			if (rm && g_hash_table_lookup_extended(rm, GUINT_TO_POINTER(pc), NULL, &v)) p->line = GPOINTER_TO_UINT(v) >> 4;
			g_hash_table_insert(h, GUINT_TO_POINTER(pc), p); }
		if (pc == arm) qemu_plugin_register_vcpu_insn_exec_cb(in, arm_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
		qemu_plugin_register_vcpu_insn_exec_cb(in, insn_cb, QEMU_PLUGIN_CB_NO_REGS, p);
		qemu_plugin_register_vcpu_mem_cb(in, mem_cb, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, p);
	}
}
static void at_exit(qemu_plugin_id_t id, void *u) { fr_out(); }
static GHashTable *rd(const char *f, int got)
{
	FILE *i = fopen(f, "r"); unsigned a, b; GHashTable *t = g_hash_table_new(NULL, NULL);
	if (!i) { fprintf(stderr, "%s?\n", f); exit(2); }
	while (fscanf(i, "%x %x", &a, &b) == 2) { g_hash_table_insert(t, GUINT_TO_POINTER(a), GUINT_TO_POINTER(b)); if (got) { if (a < glo) glo = a; if (a + 4 > ghi) ghi = a + 4; } }
	fclose(i); return t;
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		char *a = argv[i];
		if (!strncmp(a, "arm=", 4)) arm = strtoul(a + 4, 0, 16);
		else if (!strncmp(a, "skip=", 5)) skip = strtoull(a + 5, 0, 10);
		else if (!strncmp(a, "n=", 2)) nfr = strtoull(a + 2, 0, 10);
		else if (!strncmp(a, "gotmap=", 7)) gm = rd(a + 7, 1);
		else if (!strncmp(a, "dremap=", 7)) drm = rd(a + 7, 0);
		else if (!strncmp(a, "remap=", 6)) rm = rd(a + 6, 0);
		else if (!strncmp(a, "map=", 4)) { FILE *f = fopen(a + 4, "r"); if (!f) { fprintf(stderr, "map?\n"); exit(2); } while (nmp < 20000 && fscanf(f, "%x %x %u", &mp[nmp].a, &mp[nmp].b, &mp[nmp].g) == 3) nmp++; fclose(f); }
	}
	memset(ic.tag, 0xff, sizeof ic.tag); memset(dc.tag, 0xff, sizeof dc.tag);
	ic.ev = g_hash_table_new(NULL, NULL); dc.ev = g_hash_table_new(NULL, NULL); h = g_hash_table_new(NULL, NULL);
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans); qemu_plugin_register_atexit_cb(id, at_exit, NULL); return 0;
}

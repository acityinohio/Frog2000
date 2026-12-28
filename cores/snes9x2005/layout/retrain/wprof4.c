/* SPDX-License-Identifier: MIT */
/* wprof3.c (r4 perf, SNES lever study): wprof2's 16 KiB 2-way 16 B LRU I/D caches plus
 *  - a fully-associative LRU cache of the same size (1024 lines) for I and D:
 *    2-way miss that hits there = conflict miss, else capacity miss;
 *  - evictor attribution for I: for each 2-way I-miss, the line whose fetch evicted it;
 *  - D-misses by data line.
 * args: arm=HEX,skip=W,n=N[,remap=F,dremap=F,gotmap=F][,perframe=1,mark=HEX]
 * out: "tot insns im imfa dl ds dlfa dsfa frames"
 *      "P pc n im imfa dl ds dlfa dsfa"      per pc
 *      "E missline evictorline count"         I-miss pairs (line = addr>>4)
 *      "D line dl ds dlfa dsfa"               per data line */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <glib.h>
#include <qemu-plugin.h>
QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
#define SETS 512
#define LS 4
#define NL 1024
typedef struct { uint32_t tag[SETS][2]; } C;
static C ic, dc;
/* fully-associative LRU: hash line -> node, doubly linked list */
typedef struct { uint32_t line[NL]; uint16_t prev[NL], next[NL]; uint16_t head, tail; GHashTable *h; uint32_t last; } FA;
static FA fi, fd;
static void fa_init(FA *f)
{
	for (int i = 0; i < NL; i++) { f->line[i] = ~0u - i; f->prev[i] = i ? i - 1 : 0xffff; f->next[i] = i < NL - 1 ? i + 1 : 0xffff; }
	f->head = 0; f->tail = NL - 1; f->h = g_hash_table_new(NULL, NULL); f->last = ~0u;
}
static inline void fa_front(FA *f, unsigned n)
{
	if (f->head == n) return;
	unsigned p = f->prev[n], x = f->next[n];
	f->next[p] = x; if (x != 0xffff) f->prev[x] = p; else f->tail = p;
	f->prev[n] = 0xffff; f->next[n] = f->head; f->prev[f->head] = n; f->head = n;
}
static inline int fa_acc(FA *f, uint32_t b)
{
	if (b == f->last) return 0;
	f->last = b;
	gpointer v;
	if (g_hash_table_lookup_extended(f->h, GUINT_TO_POINTER(b), NULL, &v)) { fa_front(f, GPOINTER_TO_UINT(v)); return 0; }
	unsigned n = f->tail;
	g_hash_table_remove(f->h, GUINT_TO_POINTER(f->line[n]));
	f->line[n] = b; g_hash_table_insert(f->h, GUINT_TO_POINTER(b), GUINT_TO_POINTER(n));
	fa_front(f, n); return 1;
}
typedef struct { uint32_t pc, cpc; uint64_t n, im, imfa, dl, ds, dlfa, dsfa; } P;
typedef struct { uint64_t dl, ds, dlfa, dsfa, n; } DLn;
static GHashTable *h, *ev, *pairs, *dl, *rm, *drm;
static uint32_t arm; static uint64_t skip, nfr, frames; static int on;
static uint64_t TI, TIM, TIMFA, TDL, TDS, TDLFA, TDSFA;
static inline int acc(C *c, uint32_t b, uint32_t *victim)
{
	uint32_t s = b & (SETS - 1); uint32_t *t = c->tag[s];
	if (t[0] == b) return 0;
	if (t[1] == b) { t[1] = t[0]; t[0] = b; return 0; }
	*victim = t[1]; t[1] = t[0]; t[0] = b; return 1;
}
/* wprof4 (r5 spec-cpu): data reads of the text (dispatch tables) follow the pc remap, and gotmap=FILE (word address pairs, hex)
 * puts every GOT word at its device address: the GOT's order differs between links and the static twin. */
static GHashTable *gm; static uint32_t glo = ~0u, ghi;
static void mem_cb(unsigned int v, qemu_plugin_meminfo_t info, uint64_t va, void *u)
{
	int st = qemu_plugin_mem_is_store(info); uint32_t ob = (uint32_t) va >> LS, b = ob, vic; int sp = 0;
	static uint32_t lb = ~0u, lnb; static DLn *ld;
	if ((uint32_t) va >= glo && (uint32_t) va < ghi) { gpointer v; if (g_hash_table_lookup_extended(gm, GUINT_TO_POINTER((uint32_t) va & ~3u), NULL, &v)) { b = GPOINTER_TO_UINT(v) >> LS; sp = 1; } }
	else if (rm) { gpointer v; if (g_hash_table_lookup_extended(rm, GUINT_TO_POINTER((uint32_t) va & ~3u), NULL, &v)) { b = GPOINTER_TO_UINT(v) >> LS; sp = 1; } }
	if (!sp && drm) { if (ob == lb) b = lnb; else { gpointer v; if (g_hash_table_lookup_extended(drm, GUINT_TO_POINTER(ob), NULL, &v)) b = GPOINTER_TO_UINT(v); } }
	int m = acc(&dc, b, &vic), m2 = fa_acc(&fd, b);
	if (on) {
		if (ob != lb || !ld) { ld = g_hash_table_lookup(dl, GUINT_TO_POINTER(ob)); if (!ld) { ld = g_new0(DLn, 1); g_hash_table_insert(dl, GUINT_TO_POINTER(ob), ld); } }
		ld->n++;
	} else ld = NULL;
	if (!sp) { lb = ob; lnb = b; } else lb = ~0u;
	if (on && (m || m2)) {
		P *p = u; DLn *d = ld;
		if (st) { p->ds += m; p->dsfa += m2; TDS += m; TDSFA += m2; d->ds += m; d->dsfa += m2; }
		else { p->dl += m; p->dlfa += m2; TDL += m; TDLFA += m2; d->dl += m; d->dlfa += m2; }
	}
}
static void insn_cb(unsigned int v, void *u)
{
	P *p = u; uint32_t b = p->cpc >> LS, vic = ~0u;
	int m = acc(&ic, b, &vic), m2 = fa_acc(&fi, b);
	if (m) {
		if (on) {
			uint32_t e = GPOINTER_TO_UINT(g_hash_table_lookup(ev, GUINT_TO_POINTER(b)));
			uint64_t *k = g_new(uint64_t, 1); *k = ((uint64_t) b << 32) | e;
			uint64_t *c = g_hash_table_lookup(pairs, k);
			if (c) { (*c)++; g_free(k); } else { c = g_new(uint64_t, 1); *c = 1; g_hash_table_insert(pairs, k, c); }
		}
		g_hash_table_insert(ev, GUINT_TO_POINTER(vic), GUINT_TO_POINTER(b));
	}
	if (on) { p->n++; p->im += m; p->imfa += m2; TI++; TIM += m; TIMFA += m2; }
}
/* perframe=1: "F n insns im dl ds" for every counted frame; mark=PC (the C library's cacheflush): "M n" at each execution */
static int perframe; static uint32_t mark; static uint64_t l0, l1, l2, l3;
static void fr_out(void)
{
	char b[160];
	if (perframe && on && frames) { snprintf(b, sizeof b, "F %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", frames - skip - 1, TI - l0, TIM - l1, TDL - l2, TDS - l3); qemu_plugin_outs(b); }
	l0 = TI; l1 = TIM; l2 = TDL; l3 = TDS;
}
static void mark_cb(unsigned int v, void *u) { char b[64]; if (on) { snprintf(b, sizeof b, "M %" PRIu64 "\n", frames - skip - 1); qemu_plugin_outs(b); } }
static void arm_cb(unsigned int v, void *u)
{ fr_out(); frames++; on = frames > skip && frames <= skip + nfr; }
static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	for (size_t i = 0; i < n; i++) {
		struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(tb, i);
		uint32_t pc = (uint32_t) qemu_plugin_insn_vaddr(in);
		P *p = g_hash_table_lookup(h, GUINT_TO_POINTER(pc));
		if (!p) { p = g_new0(P, 1); p->pc = pc; p->cpc = pc; if (rm) { gpointer v; if (g_hash_table_lookup_extended(rm, GUINT_TO_POINTER(pc), NULL, &v)) p->cpc = GPOINTER_TO_UINT(v); } g_hash_table_insert(h, GUINT_TO_POINTER(pc), p); }
		if (mark && pc == mark) qemu_plugin_register_vcpu_insn_exec_cb(in, mark_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
		if (pc == arm) qemu_plugin_register_vcpu_insn_exec_cb(in, arm_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
		qemu_plugin_register_vcpu_insn_exec_cb(in, insn_cb, QEMU_PLUGIN_CB_NO_REGS, p);
		qemu_plugin_register_vcpu_mem_cb(in, mem_cb, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, p);
	}
}
static void pr(gpointer k, gpointer v, gpointer u)
{
	P *p = v; char b[200];
	if (!p->n) return;
	snprintf(b, sizeof b, "P %08x %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", p->pc, p->n, p->im, p->imfa, p->dl, p->ds, p->dlfa, p->dsfa);
	qemu_plugin_outs(b);
}
static void pre(gpointer k, gpointer v, gpointer u)
{
	uint64_t kk = *(uint64_t *) k; char b[96];
	snprintf(b, sizeof b, "E %x %x %" PRIu64 "\n", (uint32_t) (kk >> 32), (uint32_t) kk, *(uint64_t *) v);
	qemu_plugin_outs(b);
}
static void prd(gpointer k, gpointer v, gpointer u)
{
	DLn *d = v; char b[128];
	snprintf(b, sizeof b, "D %x %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", GPOINTER_TO_UINT(k), d->dl, d->ds, d->dlfa, d->dsfa, d->n);
	qemu_plugin_outs(b);
}
static void at_exit(qemu_plugin_id_t id, void *u)
{
	char b[320];
	fr_out();
	snprintf(b, sizeof b, "tot %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
		TI, TIM, TIMFA, TDL, TDS, TDLFA, TDSFA, frames);
	qemu_plugin_outs(b);
	g_hash_table_foreach(h, pr, NULL);
	g_hash_table_foreach(pairs, pre, NULL);
	g_hash_table_foreach(dl, prd, NULL);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	for (int i = 0; i < argc; i++) {
		if (!strncmp(argv[i], "arm=", 4)) arm = strtoul(argv[i] + 4, 0, 16);
		else if (!strncmp(argv[i], "mark=", 5)) mark = strtoul(argv[i] + 5, 0, 16);
		else if (!strncmp(argv[i], "perframe=", 9)) perframe = atoi(argv[i] + 9);
		else if (!strncmp(argv[i], "skip=", 5)) skip = strtoull(argv[i] + 5, 0, 10);
		else if (!strncmp(argv[i], "n=", 2)) nfr = strtoull(argv[i] + 2, 0, 10);
		else if (!strncmp(argv[i], "gotmap=", 7)) { FILE *f = fopen(argv[i] + 7, "r"); unsigned a, b; gm = g_hash_table_new(NULL, NULL); if (!f) { fprintf(stderr, "gotmap?\n"); exit(2); } while (fscanf(f, "%x %x", &a, &b) == 2) { g_hash_table_insert(gm, GUINT_TO_POINTER(a), GUINT_TO_POINTER(b)); if (a < glo) glo = a; if (a + 4 > ghi) ghi = a + 4; } fclose(f); }
		else if (!strncmp(argv[i], "dremap=", 7)) { FILE *f = fopen(argv[i] + 7, "r"); unsigned a, b; drm = g_hash_table_new(NULL, NULL); if (!f) { fprintf(stderr, "dremap?\n"); exit(2); } while (fscanf(f, "%x %x", &a, &b) == 2) g_hash_table_insert(drm, GUINT_TO_POINTER(a), GUINT_TO_POINTER(b)); fclose(f); }
		else if (!strncmp(argv[i], "remap=", 6)) { FILE *f = fopen(argv[i] + 6, "r"); unsigned a, b; rm = g_hash_table_new(NULL, NULL); if (!f) { fprintf(stderr, "remap?\n"); exit(2); } while (fscanf(f, "%x %x", &a, &b) == 2) g_hash_table_insert(rm, GUINT_TO_POINTER(a), GUINT_TO_POINTER(b)); fclose(f); }
	}
	for (int s = 0; s < SETS; s++) ic.tag[s][0] = ic.tag[s][1] = dc.tag[s][0] = dc.tag[s][1] = ~0u;
	fa_init(&fi); fa_init(&fd);
	h = g_hash_table_new(NULL, NULL); ev = g_hash_table_new(NULL, NULL); dl = g_hash_table_new(NULL, NULL);
	pairs = g_hash_table_new(g_int64_hash, g_int64_equal);
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}

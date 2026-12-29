/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * tools/pr-cost.c: a qemu plugin (GPL as qemu's plugin interface) for tools/pr-speed.py.
 *
 * With frame=HEX (the address of pr_frame in tools/pr-run.c), skip=N, n=N and
 * place=FILE it counts what a frame costs on the console: instructions, and
 * misses of its two caches (16 KiB, 2-way, 16-byte lines, LRU), for up to 16
 * places of the code and data at once, and how much of it multiplies or divides.  FILE has a line for every piece that
 * lies somewhere else in one of the places: "c PLACE START END NEWSTART" for
 * code, "d PLACE START END NEWSTART" for data, numbers in hex, code sorted.
 *     F frame insns multiplications divisions  I-misses...  D-misses of loads...  of stores...  lines written back...
 *
 * As the console does it (docs/hardware.md): a store brings no line into the
 * data cache.  When it misses it goes to memory, and stores one after the other
 * into the same line count once.  When it hits, the line goes to memory later,
 * when a load needs its place: it is written back.
 *
 * With frame=HEX, each=N, nothing about caches, but for a whole game:
 *     W group work       of N frames; a multiplication counts as 3 instructions, a division as 18
 *
 * With seen=FILE it tells which code ran at all.  FILE has the conditional
 * branches to watch: "ADDRESS TAKEN NOT-TAKEN" in hex.
 *     X start end        a piece of code that ran
 *     B address bits     1: was taken, 2: was not taken
 *
 * Both ways it also tells what a program does that is none of its business:
 *     S number           a system call that it made
 *     O page             code that ran and is not in the program's text
 */
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define SETS 512
#define MOST 16
typedef struct { uint32_t lo, hi, to; } piece_t;
typedef struct {
	uint32_t tag[SETS][2], last;		/* last: the line of the last store that missed */
	uint8_t changed[SETS][2];
	uint64_t load, store, back;
} cache_t;
typedef struct { uint32_t insns, mul, div, first[MOST + 1], line[]; } block_t;

static cache_t code[MOST], data[MOST];
static GArray *cp[MOST], *dp[MOST];
static unsigned places = 1;
static uint32_t frame_at, dlo = ~0u, dhi;
static uint64_t insns, muls, divs, old_mul, old_div, frames, skip, count, each;
static struct qemu_plugin_scoreboard *board;
static uint64_t old_i, old_c[MOST], old_l[MOST], old_s[MOST], old_b[MOST];

static inline int miss(cache_t *c, uint32_t line)
{
	uint32_t *t = c->tag[line & (SETS - 1)];

	if (t[0] == line)
		return 0;
	if (t[1] == line) {
		t[1] = t[0];
		t[0] = line;
		return 0;
	}
	t[1] = t[0];
	t[0] = line;
	return 1;
}

static inline void data_access(cache_t *c, uint32_t line, int st)
{
	uint32_t s = line & (SETS - 1), *t = c->tag[s];
	uint8_t *ch = c->changed[s];

	if (t[0] == line) {
		ch[0] |= (uint8_t)st;
		return;
	}
	if (t[1] != line) {
		if (st) {
			c->store += line != c->last;
			c->last = line;
			return;
		}
		c->load++;
		c->back += ch[1];
		t[1] = t[0];
		ch[1] = ch[0];
		t[0] = line;
		ch[0] = 0;
		return;
	}
	st |= ch[1];
	t[1] = t[0];
	ch[1] = ch[0];
	t[0] = line;
	ch[0] = (uint8_t)st;
}

static uint32_t moved(GArray *a, uint32_t at)
{
	unsigned lo = 0, hi = a->len;

	while (lo < hi) {
		unsigned m = (lo + hi) / 2;
		piece_t *p = &g_array_index(a, piece_t, m);

		if (at < p->lo)
			hi = m;
		else if (at >= p->hi)
			lo = m + 1;
		else
			return at - p->lo + p->to;
	}
	return at;
}

static void block_cb(unsigned v, void *u)
{
	block_t *b = u;

	insns += b->insns;
	muls += b->mul;
	divs += b->div;
	for (unsigned k = 0; k < places; k++)
		for (uint32_t i = b->first[k]; i < b->first[k + 1]; i++)
			code[k].load += (unsigned)miss(&code[k], b->line[i]);
}

static void mem_cb(unsigned v, qemu_plugin_meminfo_t info, uint64_t va, void *u)
{
	uint32_t at = (uint32_t)va;
	int st = qemu_plugin_mem_is_store(info), in = at >= dlo && at < dhi;

	for (unsigned k = 0; k < places; k++)
		data_access(&data[k], (in ? moved(dp[k], at) : at) >> 4, st);
}

static void frame_cb(unsigned v, void *u)
{
	char b[1600];

	if (frames > skip && frames <= skip + count) {
		int n = snprintf(b, sizeof(b), "F %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64, frames - skip - 1,
				 insns - old_i, muls - old_mul, divs - old_div);

		for (unsigned k = 0; k < places; k++)
			n += snprintf(b + n, sizeof(b) - (size_t)n, " %" PRIu64, code[k].load - old_c[k]);
		for (unsigned k = 0; k < places; k++)
			n += snprintf(b + n, sizeof(b) - (size_t)n, " %" PRIu64, data[k].load - old_l[k]);
		for (unsigned k = 0; k < places; k++)
			n += snprintf(b + n, sizeof(b) - (size_t)n, " %" PRIu64, data[k].store - old_s[k]);
		for (unsigned k = 0; k < places; k++)
			n += snprintf(b + n, sizeof(b) - (size_t)n, " %" PRIu64, data[k].back - old_b[k]);
		snprintf(b + n, sizeof(b) - (size_t)n, "\n");
		qemu_plugin_outs(b);
	}
	frames++;
	old_i = insns;
	old_mul = muls;
	old_div = divs;
	for (unsigned k = 0; k < places; k++) {
		old_c[k] = code[k].load;
		old_l[k] = data[k].load;
		old_s[k] = data[k].store;
		old_b[k] = data[k].back;
	}
}

static unsigned char calls[8192];
static GHashTable *outside;

static void call_cb(qemu_plugin_id_t id, unsigned v, int64_t num, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
		    uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8)
{
	calls[num >= 0 && num < 8191 ? num : 8191] = 1;
}

static void look_at_place(uint32_t at, uint32_t end)
{
	if (at < qemu_plugin_start_code() || end > qemu_plugin_end_code())
		g_hash_table_add(outside, GUINT_TO_POINTER(at >> 12));
}

static void tell(void)
{
	GHashTableIter it;
	gpointer k;
	char b[40];

	for (unsigned i = 0; i < sizeof(calls); i++)
		if (calls[i]) {
			snprintf(b, sizeof(b), "S %u\n", i);
			qemu_plugin_outs(b);
		}
	g_hash_table_iter_init(&it, outside);
	while (g_hash_table_iter_next(&it, &k, NULL)) {
		snprintf(b, sizeof(b), "O %x\n", GPOINTER_TO_UINT(k));
		qemu_plugin_outs(b);
	}
}

static void cost_exit(qemu_plugin_id_t id, void *u)
{
	tell();
}

/* 1: the instruction multiplies, 2: it divides */
static int kind(struct qemu_plugin_insn *i)
{
	uint32_t w = 0;

	if (qemu_plugin_insn_data(i, &w, 4) != 4)
		return 0;
	if (w >> 26 == 0)
		return (w & 62) == 24 ? 1 : (w & 62) == 26 ? 2 : 0;
	return w >> 26 == 28 && ((w & 63) < 3 || (w & 62) == 4) ? 1 : 0;
}

static void group_cb(unsigned v, void *u)
{
	char b[60];
	uint64_t now = *(uint64_t *)qemu_plugin_scoreboard_find(board, 0);

	if (frames && frames % each == 0) {
		snprintf(b, sizeof(b), "W %" PRIu64 " %" PRIu64 "\n", frames / each - 1, now - old_i);
		qemu_plugin_outs(b);
		old_i = now;
	}
	frames++;
}

static void work_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	uint64_t work = n;

	look_at_place((uint32_t)qemu_plugin_tb_vaddr(tb), (uint32_t)qemu_plugin_tb_vaddr(tb) + 4 * (uint32_t)n);
	for (size_t i = 0; i < n; i++) {
		int k = kind(qemu_plugin_tb_get_insn(tb, i));

		work += k == 1 ? 2 : k == 2 ? 17 : 0;
	}
	if ((uint32_t)qemu_plugin_tb_vaddr(tb) == frame_at)
		qemu_plugin_register_vcpu_tb_exec_cb(tb, group_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
	qemu_plugin_register_vcpu_tb_exec_inline_per_vcpu(tb, QEMU_PLUGIN_INLINE_ADD_U64,
							  qemu_plugin_scoreboard_u64(board), work);
}

static void cost_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	block_t *b = g_malloc(sizeof(*b) + 4 * n * places);
	uint32_t m = 0;

	b->insns = (uint32_t)n;
	b->mul = b->div = 0;
	for (size_t i = 0; i < n; i++) {
		int k = kind(qemu_plugin_tb_get_insn(tb, i));

		b->mul += k == 1;
		b->div += k == 2;
	}
	look_at_place((uint32_t)qemu_plugin_tb_vaddr(tb), (uint32_t)qemu_plugin_tb_vaddr(tb) + 4 * (uint32_t)n);
	for (unsigned k = 0; k < places; k++) {
		uint32_t last = ~0u;

		b->first[k] = m;
		for (size_t i = 0; i < n; i++) {
			uint32_t at = (uint32_t)qemu_plugin_insn_vaddr(qemu_plugin_tb_get_insn(tb, i));
			uint32_t line = moved(cp[k], at) >> 4;

			if (line != last)
				b->line[m++] = last = line;
		}
	}
	b->first[places] = m;
	if ((uint32_t)qemu_plugin_tb_vaddr(tb) == frame_at)
		qemu_plugin_register_vcpu_tb_exec_cb(tb, frame_cb, QEMU_PLUGIN_CB_NO_REGS, NULL);
	qemu_plugin_register_vcpu_tb_exec_cb(tb, block_cb, QEMU_PLUGIN_CB_NO_REGS, b);
	for (size_t i = 0; i < n; i++)
		qemu_plugin_register_vcpu_mem_cb(qemu_plugin_tb_get_insn(tb, i), mem_cb, QEMU_PLUGIN_CB_NO_REGS,
						 QEMU_PLUGIN_MEM_RW, NULL);
}

/* ---- which code ran ---- */
typedef struct { uint32_t at, taken, fall, bits; } branch_t;
static GHashTable *branches, *after, *ran;
static branch_t *open_branch;

static void after_cb(unsigned v, void *u)
{
	uint32_t at = GPOINTER_TO_UINT(u);

	if (open_branch)
		open_branch->bits |= at == open_branch->taken ? 1 : at == open_branch->fall ? 2 : 0;
	open_branch = NULL;
}

static void branch_cb(unsigned v, void *u)
{
	open_branch = u;
}

static void seen_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	uint32_t at = (uint32_t)qemu_plugin_tb_vaddr(tb), end = at + 4 * (uint32_t)n;

	look_at_place(at, end);
	if (GPOINTER_TO_UINT(g_hash_table_lookup(ran, GUINT_TO_POINTER(at))) < end)
		g_hash_table_insert(ran, GUINT_TO_POINTER(at), GUINT_TO_POINTER(end));
	if (g_hash_table_contains(after, GUINT_TO_POINTER(at)))
		qemu_plugin_register_vcpu_tb_exec_cb(tb, after_cb, QEMU_PLUGIN_CB_NO_REGS, GUINT_TO_POINTER(at));
	for (size_t i = 0; i < n; i++) {
		branch_t *b = g_hash_table_lookup(branches, GUINT_TO_POINTER(at + 4 * (uint32_t)i));

		if (b)
			qemu_plugin_register_vcpu_tb_exec_cb(tb, branch_cb, QEMU_PLUGIN_CB_NO_REGS, b);
	}
}

static void seen_exit(qemu_plugin_id_t id, void *u)
{
	GHashTableIter it;
	gpointer k, v;
	char b[80];

	tell();
	g_hash_table_iter_init(&it, ran);
	while (g_hash_table_iter_next(&it, &k, &v)) {
		snprintf(b, sizeof(b), "X %x %x\n", GPOINTER_TO_UINT(k), GPOINTER_TO_UINT(v));
		qemu_plugin_outs(b);
	}
	g_hash_table_iter_init(&it, branches);
	while (g_hash_table_iter_next(&it, &k, &v)) {
		snprintf(b, sizeof(b), "B %x %u\n", GPOINTER_TO_UINT(k), ((branch_t *)v)->bits);
		qemu_plugin_outs(b);
	}
}

static FILE *must(const char *path)
{
	FILE *f = fopen(path, "r");

	if (!f) {
		fprintf(stderr, "pr-cost: cannot read %s\n", path);
		exit(2);
	}
	return f;
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	int seen = 0;

	for (unsigned k = 0; k < MOST; k++) {
		cp[k] = g_array_new(FALSE, FALSE, sizeof(piece_t));
		dp[k] = g_array_new(FALSE, FALSE, sizeof(piece_t));
	}
	outside = g_hash_table_new(NULL, NULL);
	branches = g_hash_table_new(NULL, NULL);
	after = g_hash_table_new(NULL, NULL);
	ran = g_hash_table_new(NULL, NULL);
	for (int i = 0; i < argc; i++) {
		char *a = argv[i], *v = strchr(a, '=');

		if (!v)
			return 1;
		v++;
		if (g_str_has_prefix(a, "frame="))
			frame_at = (uint32_t)strtoul(v, NULL, 16);
		else if (g_str_has_prefix(a, "skip="))
			skip = strtoull(v, NULL, 10);
		else if (g_str_has_prefix(a, "n="))
			count = strtoull(v, NULL, 10);
		else if (g_str_has_prefix(a, "each="))
			each = strtoull(v, NULL, 10);
		else if (g_str_has_prefix(a, "place=")) {
			FILE *f = must(v);
			char what;
			unsigned k;
			piece_t p;

			while (fscanf(f, " %c %u %x %x %x", &what, &k, &p.lo, &p.hi, &p.to) == 5) {
				if (k >= MOST)
					return 1;
				if (k >= places)
					places = k + 1;
				g_array_append_val(*(what == 'c' ? &cp[k] : &dp[k]), p);
				if (what == 'd') {
					dlo = MIN(dlo, p.lo);
					dhi = MAX(dhi, p.hi);
				}
			}
			fclose(f);
		} else if (g_str_has_prefix(a, "seen=")) {
			FILE *f = must(v);
			branch_t b = { 0 }, *c;

			seen = 1;
			while (fscanf(f, " %x %x %x", &b.at, &b.taken, &b.fall) == 3) {
				c = g_new(branch_t, 1);
				*c = b;
				g_hash_table_insert(branches, GUINT_TO_POINTER(b.at), c);
				g_hash_table_add(after, GUINT_TO_POINTER(b.taken));
				g_hash_table_add(after, GUINT_TO_POINTER(b.fall));
			}
			fclose(f);
		} else
			return 1;
	}
	memset(code, 0xff, sizeof(code));
	memset(data, 0xff, sizeof(data));
	for (unsigned k = 0; k < MOST; k++) {
		memset(data[k].changed, 0, sizeof(data[k].changed));
		code[k].load = data[k].load = data[k].store = data[k].back = 0;
	}
	qemu_plugin_register_vcpu_syscall_cb(id, call_cb);
	if (seen) {
		qemu_plugin_register_vcpu_tb_trans_cb(id, seen_trans);
		qemu_plugin_register_atexit_cb(id, seen_exit, NULL);
	} else if (each) {
		board = qemu_plugin_scoreboard_new(sizeof(uint64_t));
		qemu_plugin_register_vcpu_tb_trans_cb(id, work_trans);
		qemu_plugin_register_atexit_cb(id, cost_exit, NULL);
	} else {
		qemu_plugin_register_vcpu_tb_trans_cb(id, cost_trans);
		qemu_plugin_register_atexit_cb(id, cost_exit, NULL);
	}
	return 0;
}

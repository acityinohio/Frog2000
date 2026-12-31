/* SPDX-License-Identifier: MIT
 *
 * icoh: a qemu-user TCG plugin that checks JIT code against the SF2000's
 * cache rules.  qemu-user is coherent for self-modifying code and its
 * cacheflush syscall does nothing, so a dynarec that forgets to flush the
 * caches after writing code runs fine under qemu and fails on the device
 * (the HC15xx has separate write-back L1 caches; Linux's cacheflush(2)
 * writes back the D-cache and invalidates the I-cache for a range).  This
 * plugin models the rule instead:
 *
 *   - every guest store marks the words it touches "written";
 *   - cacheflush(addr, len, cache) clears the mark for every word of the
 *     32-byte lines that overlap [addr, addr+len) (the kernel rounds out
 *     to whole lines);
 *   - when qemu translates an instruction whose word is still marked, the
 *     guest is about to execute code it wrote without flushing it:
 *     a "violation", attributed to the pc of the last store to that word.
 *
 * qemu retranslates every block whose page is written (that is how it stays
 * coherent), so checking at translation time sees every rewrite.
 *
 * It also decodes each flushed range (the code a JIT publishes) and counts
 * words the HC15xx cannot execute (seb, seh, wsbh, rotr, rotrv, rdhwr,
 * synci, other SPECIAL3 except ext/ins, jr.hb/jalr.hb, COP1), deduplicated
 * by (address, word): unlike a frame-end scan of a translation cache, this
 * sees code that lives only between two frame ends.  And it counts each ext
 * and ins there behind which the processor could give the next instruction a
 * wrong register (kind mixup, extins.h), without asking when that one was
 * written: jumps can lead to it from everywhere.  An ext or ins right before
 * or right behind the range counts too, because its neighbour is new.  Not in
 * the program's own code: tools/extins.py reads that.  Made code that nobody
 * flushes is not seen.  (A range that ends where a mapped file ends, in the
 * middle of the mapping, stops qemu with SIGBUS; made code is in no file.)
 *
 * And it counts executions of given addresses (function entry points, so
 * a gate can count calls such as gpSP's full RAM-cache flushes without
 * patching the core; calls from generated code and from asm count too).
 *
 * Arguments: sys=N        cacheflush syscall number (default 4147, MIPS o32)
 *            max=N        detail lines per kind (default 64)
 *            count=NAME:ADDR   (repeatable, up to 16) count executions of
 *                         the instruction at ADDR (0x... hex) as NAME
 * Output (qemu -d plugin -D FILE), at exit:
 *   icoh flushes=N flushed_bytes=N tb_insns=N violations=N writers=N
 *        forbidden_flushed=N
 *   icoh_count NAME=N     one line per count= argument, in argument order
 *   icoh_writer pc=XXXXXXXX count=N exec=XXXXXXXX word=XXXXXXXX
 *       one line per distinct writer pc (sorted), with its first violation
 *   icoh_forbidden KIND addr=XXXXXXXX word=XXXXXXXX   (first max)
 * The guest is assumed to be 32-bit and single-threaded (gpSP is).
 */
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <qemu-plugin.h>

#include "extins.h"

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define CHUNK_SHIFT 16				/* 64 KiB of guest memory */
#define NCHUNK (1u << (32 - CHUNK_SHIFT))
#define WPC (1u << (CHUNK_SHIFT - 2))		/* words per chunk */
#define LINE 32u

typedef struct {
	uint64_t dirty[WPC / 64];
	uint32_t writer[WPC];
} chunk_t;

typedef struct {
	uint64_t count;
	uint32_t exec, word;
} writer_t;

static chunk_t **chunks;
static int64_t sys_cacheflush = 4147;
static unsigned max_lines = 64;
static uint64_t n_flush, n_flush_bytes, n_insns, n_viol, n_forb;
static GHashTable *writers;	/* pc -> writer_t */
static GHashTable *forb_seen;	/* (addr << 32 | word) */
static GString *forb_lines;
static unsigned n_forb_lines;
static GMutex lock;

#define MAX_COUNT 16
static struct { char *name; uint32_t addr; uint64_t n; } counts[MAX_COUNT];
static unsigned n_counts;

static void vcpu_count(unsigned int vcpu, void *udata)
{
	(void)vcpu;
	counts[(uintptr_t)udata].n++;	/* single-threaded guest (see above) */
}

static inline chunk_t *chunk(uint32_t a, bool create)
{
	chunk_t **c = &chunks[a >> CHUNK_SHIFT];
	if (!*c && create)
		*c = g_new0(chunk_t, 1);
	return *c;
}

static void vcpu_store(unsigned int vcpu, qemu_plugin_meminfo_t info,
		       uint64_t vaddr, void *udata)
{
	(void)vcpu;
	uint32_t pc = (uint32_t)(uintptr_t)udata;
	uint32_t a = (uint32_t)vaddr;
	uint32_t n = 1u << qemu_plugin_mem_size_shift(info);
	uint32_t w0 = a >> 2, w1 = (uint32_t)(((uint64_t)a + n - 1) >> 2);
	for (uint32_t w = w0;; w++) {
		chunk_t *c = chunk(w << 2, true);
		uint32_t i = w & (WPC - 1);
		c->dirty[i / 64] |= 1ull << (i % 64);
		c->writer[i] = pc;
		if (w == w1)
			break;
	}
}

/* Forbidden-instruction class of one MIPS32 word on the HC15xx, or NULL. */
static const char *hc15xx_forbidden(uint32_t w)
{
	unsigned op = w >> 26, fn = w & 63, sa = (w >> 6) & 31, rs = (w >> 21) & 31;
	if (op == 0x1f) {
		if (fn == 0x00 || fn == 0x04)
			return NULL;		/* ext, ins */
		if (fn == 0x20)
			return sa == 0x10 ? "seb" : sa == 0x18 ? "seh" :
			       sa == 0x02 ? "wsbh" : "special3";
		return fn == 0x3b ? "rdhwr" : "special3";
	}
	if (op == 0x01 && ((w >> 16) & 31) == 0x1f)
		return "synci";
	if (op == 0x00) {
		if (fn == 0x02 && rs == 1)
			return "rotr";
		if (fn == 0x06 && sa == 1)
			return "rotrv";
		if ((fn == 0x08 || fn == 0x09) && (w & (1u << 10)))
			return "hb";
	}
	if (op == 0x11 || op == 0x31 || op == 0x35 || op == 0x39 || op == 0x3d)
		return "cop1";
	return NULL;
}

static bool word_at(uint32_t a, uint32_t *w)
{
	static GByteArray *buf;
	if (!buf)
		buf = g_byte_array_new();
	g_byte_array_set_size(buf, 0);
	if ((a & 3) || !qemu_plugin_read_memory_vaddr(a, buf, 4) || buf->len < 4)
		return false;
	memcpy(w, buf->data, 4);
	return true;
}

/* Can the instruction behind the word at a get a wrong register? */
static bool mixup(uint32_t a, uint32_t w)
{
	uint32_t before = 0, next, to[2];
	if (!extins_x(w) || (a >= qemu_plugin_start_code() && a < qemu_plugin_end_code()))
		return false;
	word_at(a - 4, &before);
	extins_behind(a, before, to);
	for (int i = 0; i < 2; i++)
		if (!word_at(to[i], &next) || extins_hits(w, next))
			return true;
	return false;
}

static void forbidden(const char *k, uint32_t a, uint32_t w)
{
	uint64_t key = ((uint64_t)a << 32) | w;
	if (g_hash_table_contains(forb_seen, &key))
		return;
	uint64_t *kp = g_new(uint64_t, 1);
	*kp = key;
	g_hash_table_add(forb_seen, kp);
	n_forb++;
	if (n_forb_lines < max_lines) {
		n_forb_lines++;
		g_string_append_printf(forb_lines,
			"icoh_forbidden %s addr=%08" PRIx32 " word=%08" PRIx32 "\n",
			k, a, w);
	}
}

static void scan_flushed(uint32_t lo, uint32_t hi)
{
	GByteArray *buf = g_byte_array_new();
	uint32_t v;
	if (word_at(lo - 4, &v) && mixup(lo - 4, v))
		forbidden("mixup", lo - 4, v);
	if (word_at(hi, &v) && mixup(hi, v))
		forbidden("mixup", hi, v);
	for (uint32_t a = lo; a < hi; a += 4096 - (a & 4095)) {
		uint32_t n = MIN(hi - a, 4096 - (a & 4095));
		g_byte_array_set_size(buf, 0);
		if (!qemu_plugin_read_memory_vaddr(a, buf, n))
			continue;
		for (uint32_t i = 0; i + 4 <= buf->len; i += 4) {
			uint32_t w;
			memcpy(&w, buf->data + i, 4);
			const char *k = mixup(a + i, w) ? "mixup" : hc15xx_forbidden(w);
			if (k)
				forbidden(k, a + i, w);
		}
	}
	g_byte_array_free(buf, true);
}

static void vcpu_syscall(qemu_plugin_id_t id, unsigned int vcpu, int64_t num,
			 uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
			 uint64_t a5, uint64_t a6, uint64_t a7, uint64_t a8)
{
	(void)id; (void)vcpu; (void)a3; (void)a4; (void)a5; (void)a6; (void)a7; (void)a8;
	if (num != sys_cacheflush || !a2)
		return;
	uint64_t lo = (uint32_t)a1 & ~(uint64_t)(LINE - 1);
	uint64_t hi = ((uint64_t)(uint32_t)a1 + (uint32_t)a2 + LINE - 1) & ~(uint64_t)(LINE - 1);
	if (hi > (1ull << 32))
		hi = 1ull << 32;
	g_mutex_lock(&lock);
	n_flush++;
	n_flush_bytes += hi - lo;
	for (uint64_t a = lo; a < hi; a += 4) {
		chunk_t *c = chunk((uint32_t)a, false);
		if (!c) {	/* nothing written in this chunk: skip it */
			a = ((a >> CHUNK_SHIFT) + 1) << CHUNK_SHIFT;
			a -= 4;
			continue;
		}
		uint32_t i = ((uint32_t)a >> 2) & (WPC - 1);
		c->dirty[i / 64] &= ~(1ull << (i % 64));
	}
	scan_flushed((uint32_t)lo, (uint32_t)hi);
	g_mutex_unlock(&lock);
}

static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	(void)id;
	size_t n = qemu_plugin_tb_n_insns(tb);
	g_mutex_lock(&lock);
	for (size_t i = 0; i < n; i++) {
		struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
		uint32_t pc = (uint32_t)qemu_plugin_insn_vaddr(insn);
		qemu_plugin_register_vcpu_mem_cb(insn, vcpu_store, QEMU_PLUGIN_CB_NO_REGS,
						 QEMU_PLUGIN_MEM_W, (void *)(uintptr_t)pc);
		n_insns++;
		for (unsigned k = 0; k < n_counts; k++)
			if (counts[k].addr == pc)
				qemu_plugin_register_vcpu_insn_exec_cb(insn, vcpu_count,
								       QEMU_PLUGIN_CB_NO_REGS,
								       (void *)(uintptr_t)k);
		chunk_t *c = chunk(pc, false);
		uint32_t wi = (pc >> 2) & (WPC - 1);
		if (!c || !(c->dirty[wi / 64] & (1ull << (wi % 64))))
			continue;
		n_viol++;
		uint32_t wpc = c->writer[wi];
		writer_t *wr = g_hash_table_lookup(writers, GUINT_TO_POINTER(wpc));
		if (!wr) {
			wr = g_new0(writer_t, 1);
			wr->exec = pc;
			uint32_t word = 0;
			qemu_plugin_insn_data(insn, &word, sizeof word);
			wr->word = word;
			g_hash_table_insert(writers, GUINT_TO_POINTER(wpc), wr);
		}
		wr->count++;
	}
	g_mutex_unlock(&lock);
}

static gint cmp_u32(gconstpointer a, gconstpointer b)
{
	guint x = GPOINTER_TO_UINT(a), y = GPOINTER_TO_UINT(b);
	return x < y ? -1 : x > y;
}

static void at_exit(qemu_plugin_id_t id, void *p)
{
	(void)id; (void)p;
	g_mutex_lock(&lock);
	GString *s = g_string_new(NULL);
	g_string_append_printf(s, "icoh flushes=%" PRIu64 " flushed_bytes=%" PRIu64
			       " tb_insns=%" PRIu64 " violations=%" PRIu64 " writers=%u"
			       " forbidden_flushed=%" PRIu64 "\n", n_flush, n_flush_bytes,
			       n_insns, n_viol, g_hash_table_size(writers), n_forb);
	for (unsigned k = 0; k < n_counts; k++)
		g_string_append_printf(s, "icoh_count %s=%" PRIu64 "\n", counts[k].name, counts[k].n);
	GList *keys = g_list_sort(g_hash_table_get_keys(writers), cmp_u32);
	for (GList *l = keys; l; l = l->next) {
		writer_t *wr = g_hash_table_lookup(writers, l->data);
		g_string_append_printf(s, "icoh_writer pc=%08x count=%" PRIu64
				       " exec=%08" PRIx32 " word=%08" PRIx32 "\n",
				       GPOINTER_TO_UINT(l->data), wr->count, wr->exec, wr->word);
	}
	g_list_free(keys);
	g_string_append(s, forb_lines->str);
	qemu_plugin_outs(s->str);
	g_string_free(s, true);
	g_mutex_unlock(&lock);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info,
					   int argc, char **argv)
{
	(void)info;
	for (int i = 0; i < argc; i++) {
		char **kv = g_strsplit(argv[i], "=", 2);
		if (kv[0] && kv[1] && !strcmp(kv[0], "sys"))
			sys_cacheflush = g_ascii_strtoll(kv[1], NULL, 0);
		else if (kv[0] && kv[1] && !strcmp(kv[0], "max"))
			max_lines = (unsigned)g_ascii_strtoull(kv[1], NULL, 0);
		else if (kv[0] && kv[1] && !strcmp(kv[0], "count") && strchr(kv[1], ':') &&
			 n_counts < MAX_COUNT) {
			char *colon = strchr(kv[1], ':');
			counts[n_counts].name = g_strndup(kv[1], (gsize)(colon - kv[1]));
			counts[n_counts++].addr = (uint32_t)g_ascii_strtoull(colon + 1, NULL, 0);
		}
		else {
			fprintf(stderr, "icoh: unknown argument %s\n", argv[i]);
			g_strfreev(kv);
			return -1;
		}
		g_strfreev(kv);
	}
	chunks = g_new0(chunk_t *, NCHUNK);
	writers = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
	forb_seen = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	forb_lines = g_string_new(NULL);
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
	qemu_plugin_register_vcpu_syscall_cb(id, vcpu_syscall);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}

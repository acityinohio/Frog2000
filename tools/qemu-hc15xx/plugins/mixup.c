/* SPDX-License-Identifier: MIT
 *
 * mixup: a qemu-user TCG plugin that says where the SF2000's processor could
 * give the instruction right behind an ext or ins a wrong register.  The rule
 * is at the top of tools/extins.py.  The hc15xx model has the fault, but only
 * inside a translation block, and extins.py reads finished programs; this
 * applies the rule to the instructions one after the other as they run, over
 * jumps and calls too, also in code that a program has made.  It finds only
 * what runs.  Any -cpu will do; with 24Kc the program computes the right thing.
 *
 * Output (qemu -d plugin -D FILE), at exit:
 *   mixup instructions=N extins=N places=N
 *       extins: how often an ext or ins ran that has such a register
 *   mixup_at pc=XXXXXXXX word=XXXXXXXX next=XXXXXXXX next_word=XXXXXXXX reg=N since=N load=0|1
 *       one line for each ext or ins that could do harm, the first time; since:
 *       so many instructions before it the register was written, load: by a load
 * A load counts for FAR instructions, as in extins.py.  The guest is assumed to
 * be single-threaded.  A system call loads all registers again, as the kernel
 * does.  3 to 12 times slower than without (gpSP).
 */
#include <glib.h>
#include <inttypes.h>
#include <string.h>

#include <qemu-plugin.h>

#include "extins.h"

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define FAR 128

typedef struct {
	uint32_t pc, word;
	extins_regs reads;
	uint8_t writes, x;		/* a register, or 0; x: the one that the next instruction can get wrong */
	bool load, likely;
} insn_t;

static uint64_t now, n_extins, written[32];
static bool on_its_way[32], by_load[32];
static const insn_t *before;		/* the last instruction, if it is an ext or ins that can do harm now */
static const insn_t *held;		/* the one behind a likely branch: did it run? */
static bool after_likely;
static GHashTable *places;		/* pc << 32 | word */
static GString *lines;

static unsigned writes(uint32_t w)
{
	unsigned op = w >> 26, fn = w & 63, rt = w >> 16 & 31, rd = w >> 11 & 31;

	if (op == 0)
		return fn == 8 || fn == 12 || fn == 13 || fn == 15 || fn == 17 || fn == 19 || (fn >= 24 && fn < 28) || fn >= 0x30 ? 0 : rd;
	if (op == 0x1c)
		return fn == 2 || fn == 0x20 || fn == 0x21 ? rd : 0;
	if (op == 0x1f)
		return fn == 0x20 ? rd : rt;
	if (op == 3 || (op == 1 && (rt & 28) == 16))
		return 31;
	return (op >= 8 && op < 16) || (op >= 0x20 && op < 0x27) || op == 0x30 || op == 0x38 || (op == 16 && !(w >> 21 & 31)) ? rt : 0;
}

static void ran(const insn_t *i)
{
	now++;
	if (before && extins_hits(before->word, i->word)) {
		unsigned x = before->x;
		gint64 key = (gint64)((uint64_t)before->pc << 32 | before->word);
		if (g_hash_table_add(places, g_memdup2(&key, sizeof key)))
			g_string_append_printf(lines, "mixup_at pc=%08x word=%08x next=%08x next_word=%08x reg=%u since=%" PRIu64 " load=%d\n",
					       before->pc, before->word, i->pc, i->word, x, now - 1 - written[x], by_load[x]);
	}
	before = NULL;
	if (i->x) {
		uint64_t since = now - written[i->x];
		n_extins++;
		if (by_load[i->x] ? on_its_way[i->x] && since <= FAR : since <= 2)
			before = i;
	}
	for (uint32_t r = i->reads.value | i->reads.other; r; r &= r - 1)
		on_its_way[__builtin_ctz(r)] = false;
	if ((i->word & 0xfc00003f) == 12)
		for (unsigned r = 1; r < 32; r++) {
			written[r] = now;
			by_load[r] = on_its_way[r] = true;
		}
	if (i->writes && !(on_its_way[i->writes] && (i->reads.keeps >> i->writes & 1) && !i->load)) {
		written[i->writes] = now;
		by_load[i->writes] = on_its_way[i->writes] = i->load;
	}
}

static void starts(unsigned int cpu, void *p)
{
	const insn_t *i = p, *h = held;

	(void)cpu;
	held = NULL;
	if (h && i->pc != h->pc + 4)		/* the branch was taken, so its delay slot ran */
		ran(h);
	if (after_likely)
		held = i;
	else
		ran(i);
	after_likely = i->likely;
}

static void translated(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	(void)id;
	for (size_t k = 0; k < qemu_plugin_tb_n_insns(tb); k++) {
		struct qemu_plugin_insn *q = qemu_plugin_tb_get_insn(tb, k);
		insn_t *i = g_new0(insn_t, 1);		/* kept: qemu may run the block at any time */
		uint32_t op;

		qemu_plugin_insn_data(q, &i->word, 4);
		op = i->word >> 26;
		i->pc = (uint32_t)qemu_plugin_insn_vaddr(q);
		i->reads = extins_reads(i->word);
		i->writes = writes(i->word);
		i->x = extins_x(i->word);
		i->load = (op >= 0x20 && op < 0x27) || op == 0x30;
		i->likely = (op >= 20 && op < 24) || (op == 1 && (i->word >> 17 & 1) && !(i->word >> 18 & 3));
		qemu_plugin_register_vcpu_insn_exec_cb(q, starts, QEMU_PLUGIN_CB_NO_REGS, i);
	}
}

static void at_exit(qemu_plugin_id_t id, void *p)
{
	(void)id, (void)p;
	g_autofree char *head = g_strdup_printf("mixup instructions=%" PRIu64 " extins=%" PRIu64 " places=%u\n",
						now - FAR, n_extins, g_hash_table_size(places));
	qemu_plugin_outs(head);
	qemu_plugin_outs(lines->str);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	(void)info, (void)argc, (void)argv;
	now = FAR;				/* at the start nothing was just written */
	places = g_hash_table_new_full(g_int64_hash, g_int64_equal, g_free, NULL);
	lines = g_string_new("");
	qemu_plugin_register_vcpu_tb_trans_cb(id, translated);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}

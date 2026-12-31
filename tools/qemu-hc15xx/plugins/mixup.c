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
 *   mixup instructions=N extins=N places=N      extins: those that ran and have such a register
 *   mixup_at pc=XXXXXXXX word=XXXXXXXX next=XXXXXXXX next_word=XXXXXXXX reg=N since=N load=0|1
 *       one line for each ext or ins that can do harm, the first time (again if the program has made its code
 *       anew); since: so many instructions before it the register was written
 * A load counts for FAR instructions, as in extins.py.  The guest is assumed to
 * be single-threaded.  About 15 times slower than without.
 */
#include <glib.h>
#include <inttypes.h>
#include <stdbool.h>
#include <string.h>

#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

#define FAR 64

typedef struct {
	uint32_t pc, word;
	uint32_t value, reads, waits;	/* registers: taken as a value; and as an address or to insert into; and all it waits for */
	uint8_t writes, load;
	uint8_t x, t;			/* ext, ins: the register that the next one can get wrong, and the one it writes */
	uint8_t seen;
} insn_t;

static uint64_t now, n_extins, written[32];
static bool on_its_way[32], by_load[32];
static insn_t *before;			/* the last instruction, if it is an ext or ins that can do harm now */
static unsigned n_places;
static GString *lines;

static void decode(insn_t *i)
{
	uint32_t w = i->word;
	unsigned op = w >> 26, fn = w & 63, rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31;
	uint32_t s = 1u << rs, t = 1u << rt, other = 0;
	if (op == 0) {
		i->value = fn < 4 ? t : fn == 12 || fn == 13 || fn == 15 || fn == 16 || fn == 18 ? 0 :
			   fn == 8 || fn == 9 || fn == 17 || fn == 19 ? s : s | t;
		if (!(fn == 8 || fn == 12 || fn == 13 || fn == 15 || fn == 17 || fn == 19 || (fn >= 24 && fn < 28) || fn >= 0x30))
			i->writes = rd;
	} else if (op == 0x1c) {
		bool count = fn == 0x20 || fn == 0x21;		/* clz, clo */
		i->value = count ? s : s | t;
		i->writes = count || fn == 2 ? rd : 0;
	} else if (op == 0x1f && (fn == 0 || fn == 4)) {
		i->value = s;
		other = fn == 4 ? t : 0;
		i->writes = i->t = rt;
		i->x = (rd & 30) | (rt & 1);
		if (i->x == rt)
			i->x = 0;
	} else if (op == 4 || op == 5 || op == 20 || op == 21) {
		i->value = s | t;
	} else if (op == 1 || op == 6 || op == 7 || op == 22 || op == 23) {
		i->value = s;
		i->writes = op == 1 && (rt & 28) == 16 ? 31 : 0;
	} else if (op == 3) {
		i->writes = 31;
	} else if (op >= 8 && op < 16) {
		i->value = op == 15 ? 0 : s;
		i->writes = rt;
	} else if (op >= 0x20) {
		bool store = (op >= 0x28 && op < 0x2f) || op == 0x38;
		i->load = op < 0x28 || op == 0x30;
		i->value = store ? t : 0;
		other = s | (op == 0x22 || op == 0x26 ? t : 0);
		i->writes = i->load || op == 0x38 ? rt : 0;
	}
	i->reads = i->value | other;
	i->waits = i->reads | (op == 0 && (fn == 10 || fn == 11) ? 1u << rd : 0);
}

static void run(unsigned int cpu, void *p)
{
	insn_t *i = p;
	(void)cpu;
	now++;
	if (before && (i->value >> before->x & 1) && !(i->reads >> before->t & 1) && !before->seen) {
		unsigned x = before->x;
		before->seen = 1;
		n_places++;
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
	for (uint32_t r = i->waits; r; r &= r - 1)
		on_its_way[__builtin_ctz(r)] = false;
	if (i->writes) {
		written[i->writes] = now;
		by_load[i->writes] = on_its_way[i->writes] = i->load;
	}
}

static void translated(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	(void)id;
	for (size_t k = 0; k < qemu_plugin_tb_n_insns(tb); k++) {
		struct qemu_plugin_insn *q = qemu_plugin_tb_get_insn(tb, k);
		insn_t *i = g_new0(insn_t, 1);		/* kept: qemu may run the block at any time */
		qemu_plugin_insn_data(q, &i->word, 4);
		i->pc = qemu_plugin_insn_vaddr(q);
		decode(i);
		qemu_plugin_register_vcpu_insn_exec_cb(q, run, QEMU_PLUGIN_CB_NO_REGS, i);
	}
}

static void at_exit(qemu_plugin_id_t id, void *p)
{
	(void)id, (void)p;
	g_string_prepend(lines, "\n");
	g_autofree char *head = g_strdup_printf("mixup instructions=%" PRIu64 " extins=%" PRIu64 " places=%u", now, n_extins, n_places);
	qemu_plugin_outs(head);
	qemu_plugin_outs(lines->str);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	(void)info, (void)argc, (void)argv;
	for (int r = 0; r < 32; r++)
		by_load[r] = false, written[r] = 0;
	now = FAR;
	lines = g_string_new("");
	qemu_plugin_register_vcpu_tb_trans_cb(id, translated);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}

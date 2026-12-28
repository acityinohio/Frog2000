/* SPDX-License-Identifier: MIT
 *
 * probe: checks a qemu-user MIPS CPU model instruction by instruction.
 *
 *   probe MODEL      MODEL = hc15xx | 24Kc | 4Km
 *
 * Runs each leaf in insns.S under a SIGILL handler and compares "trapped" or
 * the returned value with what MODEL must do.  hc15xx (the SF2000's CPU):
 * EXT/INS execute, SEB/SEH/WSBH/RDHWR/SYNCI raise SIGILL, ROTR/ROTRV give the
 * SRL/SRLV result, R1 instructions work.  Exit status 0 iff every row matches.
 */
#define _GNU_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t (*probe_fn)(uint32_t, uint32_t);
uint32_t p_ext(uint32_t, uint32_t), p_ins(uint32_t, uint32_t), p_rotr(uint32_t, uint32_t),
	p_rotrv(uint32_t, uint32_t), p_seb(uint32_t, uint32_t), p_seh(uint32_t, uint32_t),
	p_wsbh(uint32_t, uint32_t), p_rdhwr29(uint32_t, uint32_t), p_rdhwr1(uint32_t, uint32_t),
	p_synci(uint32_t, uint32_t), p_jrhb(uint32_t, uint32_t), p_clz(uint32_t, uint32_t),
	p_movn(uint32_t, uint32_t), p_mul(uint32_t, uint32_t), p_madd(uint32_t, uint32_t),
	p_srl(uint32_t, uint32_t);

static sigjmp_buf g_jb;
static volatile sig_atomic_t g_sig;

static void on_sig(int sig)
{
	g_sig = sig;
	siglongjmp(g_jb, 1);
}

/* Expected outcome per model: TRAP, ANY (executes, value not checked), or a value. */
enum { TRAP = -1, ANY = -2, INFO = -3 };
struct row {
	const char *name;
	probe_fn fn;
	uint32_t a0, a1;
	int64_t hc15xx, k24kc, k4km;
};

static uint32_t g_buf[8];

int main(int argc, char **argv)
{
	/* static: must survive siglongjmp unchanged (-Wclobbered) */
	static const char *model;
	static int m, bad;
	static unsigned i;
	model = argc > 1 ? argv[1] : "hc15xx";
	m = !strcmp(model, "hc15xx") ? 0 : !strcmp(model, "24Kc") ? 1 : !strcmp(model, "4Km") ? 2 : -1;
	if (m < 0) {
		fprintf(stderr, "usage: %s hc15xx|24Kc|4Km\n", argv[0]);
		return 2;
	}
	const uint32_t x = 0x12345678;
	const struct row rows[] = {
		{ "ext",      p_ext,     x, 0,     0x67,       0x67,       TRAP },
		{ "ins",      p_ins,     x, 0xabc, 0x123abc78, 0x123abc78, TRAP },
		{ "rotr",     p_rotr,    x, 0,     0x00123456, 0x78123456, 0x00123456 },
		{ "rotrv",    p_rotrv,   x, 12,    0x00012345, 0x67812345, 0x00012345 },
		{ "seb",      p_seb,     0x12345687, 0, TRAP,  0xffffff87, TRAP },
		{ "seh",      p_seh,     0x12348765, 0, TRAP,  0xffff8765, TRAP },
		{ "wsbh",     p_wsbh,    x, 0,     TRAP,       0x34127856, TRAP },
		/* stock qemu-user lets every model execute rdhwr (kernel emulation) */
		{ "rdhwr$29", p_rdhwr29, 0, 0,     TRAP,       ANY,        ANY },
		{ "rdhwr$1",  p_rdhwr1,  0, 0,     TRAP,       ANY,        ANY },
		{ "synci",    p_synci,   (uint32_t)(uintptr_t)g_buf, 0, TRAP, 0, TRAP },
		{ "jr.hb",    p_jrhb,    0, 0,     INFO,       INFO,       INFO },
		{ "clz",      p_clz,     0x00010000, 0, 15,    15,         15 },
		{ "movn",     p_movn,    0x55, 1,  0x55,       0x55,       0x55 },
		{ "mul",      p_mul,     7, (uint32_t)-3, (uint32_t)-21, (uint32_t)-21, (uint32_t)-21 },
		{ "madd",     p_madd,    1000, 1000, 1000005,  1000005,    1000005 },
		{ "srl",      p_srl,     x, 0,     0x00123456, 0x00123456, 0x00123456 },
	};
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_sig;
	sa.sa_flags = SA_NODEFER;
	sigaction(SIGILL, &sa, NULL);
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);

	printf("model=%s\n", model);
	for (i = 0; i < sizeof rows / sizeof rows[0]; i++) {
		const struct row *r = &rows[i];
		int64_t want = m == 0 ? r->hc15xx : m == 1 ? r->k24kc : r->k4km;
		volatile uint32_t v = 0;
		g_sig = 0;
		if (!sigsetjmp(g_jb, 1))
			v = r->fn(r->a0, r->a1);
		char got[32], exp[32];
		if (g_sig)
			snprintf(got, sizeof got, "%s", g_sig == SIGILL ? "SIGILL" : strsignal(g_sig));
		else
			snprintf(got, sizeof got, "0x%08x", (unsigned)v);
		int ok;
		if (want == INFO) {
			snprintf(exp, sizeof exp, "(info)");
			ok = 1;
		} else if (want == TRAP) {
			snprintf(exp, sizeof exp, "SIGILL");
			ok = g_sig == SIGILL;
		} else if (want == ANY) {
			snprintf(exp, sizeof exp, "executes");
			ok = !g_sig;
		} else {
			snprintf(exp, sizeof exp, "0x%08x", (unsigned)want);
			ok = !g_sig && v == (uint32_t)want;
		}
		bad += !ok;
		printf("%-4s %-9s got %-10s want %s\n", ok ? "ok" : "FAIL", r->name, got, exp);
	}
	printf("%s: %d mismatches\n", model, bad);
	return bad != 0;
}

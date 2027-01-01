/* SPDX-License-Identifier: MIT
 *
 * perfctr.c: CP0 report, hardware performance counters and a store-stream
 * self-timing for the Frog2000 frogbench, DEVICE LINK ONLY.
 *
 * link-frogbench.sh compiles this file into the device frogbench only;
 * frogbench.c reaches it through weak references (frog_perf_*), which are
 * NULL in the qemu-user twin, so the twin never executes a CP0 instruction
 * and its per-frame instruction count is the same as without this file.
 * Frog2000 programs run in kernel mode (os/patches/0004: "ERL and KSU stay
 * clear"), so mfc0/mtc0 work.  OPT-IN:
 * nothing here runs unless FROGBENCH_PERF=1 is in the environment or --cfgmirror is given, because no register dump of this
 * CPU exists and a trap would cost every benchmark job of a run.  When it
 * runs, the first use of every kind of instruction it executes (each CP0
 * register read or written, the counters, the Count register and one
 * "pref 30") is made under a SIGILL/SIGSEGV/SIGBUS guard, and nothing else
 * runs when one of them traps.  (Whether a trap reaches the guard as a
 * signal on this kernel-mode NOMMU system is itself [INF].)
 *
 * Output (stdout, before the usual result lines; no ROM data):
 *   cp0 prid=.. config0=.. config1=.. [config2=.. config3=..] config7=.. r22=..
 *       Config2/3 only when the previous Config's M bit says they exist.
 *   pcsweep kernel=K expect=N c0=v0,...,v31 c1=v0,...,v31
 *       Both counters (when Config1.PC says there are counters) counting
 *       event e (PerfCtl Event field, all modes) over one calibration
 *       kernel: alu (N instructions, no misses), dmiss (N = 4096 D-cache
 *       line misses: 64 KiB read at 16-byte stride, twice the cache),
 *       imiss (N = 1536 I-cache line misses per call: 24 KiB of straight
 *       code).  The event numbers of this SoC's CPU are not documented; the
 *       sweep identifies cycles, instructions, I- and D-misses on the next
 *       card (24K manual: 0 cycles, 1 instructions, c1 event 9 I-misses,
 *       event 11 D-misses).
 *   pref30 lines=4096 reps=16 plain_ticks=.. pref_ticks=.. gain_pct=..
 *       Count-register ticks for a 64 KiB full-line store stream, best of
 *       3 runs each, without and with "pref 30" (PrepareForStore) per
 *       16-byte line: whether the hint is honoured and what it saves.
 *   perf_window frames=N count_per_frame=..   (Count register ticks)
 *   perf_pair pair=P frames=N ev0=E ev1=E c0_per_frame=.. c1_per_frame=..
 *       The counters are 32 bits, so frogbench calls frog_perf_frame()
 *       after each timed frame (outside retro_run and outside the frame's
 *       time): it reads and restarts them, alternating two event pairs,
 *       even frames FROGBENCH_PCEV's first pair (default "0:1", cycles and
 *       instructions), odd frames its second (default "11:9", D- and
 *       I-misses), e.g. FROGBENCH_PCEV=0:1,11:9.
 *   cfg_mirror ...  (only with --cfgmirror)
 *       Applies the original system's Config value
 *       (Config & 0xf1ff7ff8) | 0x06230003 around the timed window only, and restores the
 *       original value after it, at exit and on a fatal signal.  Refused
 *       (and said so) when K0 is not already 3, so cacheability of the
 *       running code never changes, and skipped when the value is already
 *       stock's.  It never runs in the player.
 * Default: off.  FROGBENCH_PERF=1 in the environment, or --cfgmirror,
 * turns it on.
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#ifdef PERFCTR_SIM
/* test build only (bench/test/perfctr_sim.sh): a simulated CP0 */
uint32_t perfctr_sim_mfc0(int reg, int sel);
void perfctr_sim_mtc0(int reg, int sel, uint32_t v);
#define MFC0(reg, sel) perfctr_sim_mfc0(reg, sel)
#define MTC0(reg, sel, v) perfctr_sim_mtc0(reg, sel, (uint32_t)(v))
#else
#define EHB ".word 0x000000c0\n\tssnop\n\tssnop\n\tssnop\n\t"
#define MFC0(reg, sel) ({ uint32_t v_; __asm__ volatile(".set push\n\t.set mips32\n\t" \
	"mfc0 %0, $" #reg ", " #sel "\n\t.set pop" : "=r"(v_)); v_; })
#define MTC0(reg, sel, v) __asm__ volatile(".set push\n\t.set mips32\n\t" \
	"mtc0 %0, $" #reg ", " #sel "\n\t" EHB ".set pop" :: "r"((uint32_t)(v)) : "memory")
#endif

/* All mutable state in one 4096-byte, 4-aligned .bss object and nothing in
 * .data, .data.rel.ro or merged sections: the device link's layout pins
 * (link-frogbench.sh, layout/pinlayout.py) keep every anchor in place only
 * when what this object adds after the core's .bss anchor is a whole number
 * of 4 KiB pages; otherwise ld's DATA_SEGMENT_ALIGN can choose its other
 * form and move the data segment (seen on PicoDrive, an earlier core). */
struct pcstate {
	volatile int ok;            /* CP0 readable */
	int nctr;                   /* performance counters (0, 1 or 2 used) */
	unsigned ev[2][2];
	uint32_t acc[2][2][2];      /* [pair][counter][lo, hi] */
	uint32_t count[2];          /* Count ticks [lo, hi] */
	unsigned frames[2], nframes;
	uint32_t cnt_last;
	int active;                 /* inside the timed window */
	unsigned pair;              /* frames counted so far in the window */
	int mirror;                 /* 1: requested; 2: applied */
	uint32_t cfg_orig, cfg_stock;
	volatile sig_atomic_t restored;
	uint32_t prid, c0;
	sigjmp_buf *jb;
	volatile uint32_t sink;
	/* the guarded first-use probe's readings */
	volatile int step;          /* the probe step reached (a trap: where) */
	uint32_t c1, c2, c3, c7, r22, status;
};
static union { struct pcstate s; uint32_t page[1024]; } g_u;
_Static_assert(sizeof g_u == 4096, "perfctr state must be one 4 KiB page");
_Static_assert(_Alignof(struct pcstate) == 4, "perfctr state must be 4-aligned");
/* the probe's "pref 30" line: the page's last 256 bytes, apart from the state */
_Static_assert(sizeof(struct pcstate) <= 3840, "perfctr state overlaps the probe line");
#define PROBE_LINE ((uint32_t *)(((uintptr_t)&g_u.page[960] + 31u) & ~(uintptr_t)31u))
#define g_ok g_u.s.ok
#define g_nctr g_u.s.nctr
#define g_ev g_u.s.ev
#define g_frames g_u.s.frames
#define g_nframes g_u.s.nframes
#define g_cnt_last g_u.s.cnt_last
#define g_mirror g_u.s.mirror
#define g_cfg_orig g_u.s.cfg_orig
#define g_cfg_stock g_u.s.cfg_stock
#define g_restored g_u.s.restored
#define g_prid g_u.s.prid
#define g_c0 g_u.s.c0
#define g_sink g_u.s.sink

static void add64(uint32_t *a, uint32_t v)
{
	uint32_t lo = a[0] + v;
	a[1] += lo < a[0];
	a[0] = lo;
}
static double get64(const uint32_t *a) { return a[1] * 4294967296.0 + a[0]; }

static void probe_trap(int sig) { siglongjmp(*g_u.s.jb, sig); }

static uint32_t ctl_word(unsigned ev) { return (ev & 0x3f) << 5 | 0xf; /* EXL K S U, no IE */ }

static void ctr_set(unsigned e0, unsigned e1)
{
	MTC0(25, 0, 0);
	if (g_nctr > 1) MTC0(25, 2, 0);
	MTC0(25, 1, 0);
	if (g_nctr > 1) MTC0(25, 3, 0);
	MTC0(25, 0, ctl_word(e0));
	if (g_nctr > 1) MTC0(25, 2, ctl_word(e1));
}

static void ctr_stop(uint32_t *c0, uint32_t *c1)
{
	MTC0(25, 0, 0);
	if (g_nctr > 1) MTC0(25, 2, 0);
	*c0 = MFC0(25, 1);
	*c1 = g_nctr > 1 ? MFC0(25, 3) : 0;
}

/* Every kind of instruction this file executes, once, in the order the
 * report and the timing use them; run under the trap guard.  g_ok only
 * when all of them went through. */
static void __attribute__((noinline)) probe(void)
{
	uint32_t a, b, *line = PROBE_LINE;

	g_u.s.step = 1;
	g_prid = MFC0(15, 0);
	g_u.s.step = 2;
	g_c0 = MFC0(16, 0);
	g_u.s.step = 3;
	if (g_c0 >> 31) {
		g_u.s.c1 = MFC0(16, 1);
		g_u.s.step = 4;
		if (g_u.s.c1 >> 31) {
			g_u.s.c2 = MFC0(16, 2);
			g_u.s.step = 5;
			if (g_u.s.c2 >> 31)
				g_u.s.c3 = MFC0(16, 3);
		}
	}
	g_u.s.step = 6;
	g_u.s.c7 = MFC0(16, 7);
	g_u.s.step = 7;
	g_u.s.r22 = MFC0(22, 0);
	g_u.s.step = 8;
	g_u.s.status = MFC0(12, 0);
	g_u.s.step = 9;
	(void)MFC0(9, 0);
	g_u.s.step = 10;
	g_nctr = 0;
	if (g_u.s.c1 & 0x10) {
		MTC0(25, 0, 0);
		g_nctr = MFC0(25, 0) >> 31 ? 2 : 1;
		g_u.s.step = 11;
		ctr_set(0, 1);
		ctr_stop(&a, &b);
		(void)a;
		(void)b;
	}
	g_u.s.step = 12;
	/* PrepareForStore may leave the line undefined: all of it is written */
	__asm__ volatile("pref 30, 0(%0)" :: "r"(line) : "memory");
	for (int i = 0; i < 8; i++)
		line[i] = 0;
	g_u.s.step = 13;
	g_ok = 1;
}

/* calibration kernels */
static void k_alu(void)
{
	/* 2000 iterations of 8 instructions (+ 1 li): 16001 instructions */
	__asm__ volatile(".set push\n\t.set noreorder\n\t"
		"li $8, 2000\n"
		"1:\taddiu $9, $9, 1\n\taddiu $10, $10, 1\n\taddiu $11, $11, 1\n\t"
		"addiu $12, $12, 1\n\taddiu $13, $13, 1\n\taddiu $8, $8, -1\n\t"
		"bnez $8, 1b\n\tnop\n\t.set pop" ::: "$8", "$9", "$10", "$11", "$12", "$13");
}

static void k_dmiss(const uint32_t *b)
{
	uint32_t s = 0;
	for (unsigned i = 0; i < 65536 / 4; i += 4)
		s += b[i];
	g_sink = s;
}

static void __attribute__((noinline)) k_imiss(void)
{
	/* 24 KiB of straight-line code: larger than the 16 KiB I-cache, so
	 * every one of its 1536 lines misses on every call (LRU, in order) */
	__asm__ volatile(".set push\n\t.set noreorder\n\t.rept 6144\n\tnop\n\t.endr\n\t.set pop");
}

static void sweep(const uint32_t *buf)
{
	/* (no pointer tables: a .data.rel.ro section here would move the
	 * pinned data anchors of the device link, link-frogbench.sh) */
	static const unsigned expect[3] = { 16001, 4096, 1536 };

	for (int k = 0; k < 3; k++) {
		uint32_t c[2][32];
		for (unsigned e = 0; e < 32; e++) {
			/* warm the code path and (for alu) the cache first */
			if (k == 0) k_alu(); else if (k == 1) k_dmiss(buf); else k_imiss();
			ctr_set(e, e);
			if (k == 0) k_alu(); else if (k == 1) k_dmiss(buf); else k_imiss();
			ctr_stop(&c[0][e], &c[1][e]);
		}
		printf("pcsweep kernel=%s expect=%u c0=", k == 0 ? "alu" : k == 1 ? "dmiss" : "imiss", expect[k]);
		for (unsigned e = 0; e < 32; e++) printf("%s%u", e ? "," : "", (unsigned)c[0][e]);
		printf(" c1=");
		for (unsigned e = 0; e < 32; e++) printf("%s%u", e ? "," : "", (unsigned)c[1][e]);
		printf("\n");
	}
}

static uint32_t stream(uint32_t *b, int pref)
{
	uint32_t t0 = MFC0(9, 0);
	for (int r = 0; r < 16; r++) {
		uint32_t *p = b, *e = b + 65536 / 4;
		if (pref) {
			for (; p < e; p += 4) {
				__asm__ volatile("pref 30, 0(%0)" :: "r"(p) : "memory");
				p[0] = r; p[1] = r; p[2] = r; p[3] = r;
			}
		} else {
			for (; p < e; p += 4) {
				p[0] = r; p[1] = r; p[2] = r; p[3] = r;
			}
		}
	}
	__asm__ volatile("sync" ::: "memory");
	return MFC0(9, 0) - t0;
}

static void restore_cfg(void)
{
	if (g_mirror == 2 && !g_restored) {
		__asm__ volatile("sync" ::: "memory");
		MTC0(16, 0, g_cfg_orig);
		g_restored = 1;
	}
}

static void fatal(int sig)
{
	restore_cfg();
	signal(sig, SIG_DFL);
	raise(sig);
}

void frog_perf_start(int cfgmirror)
{
	const char *env = getenv("FROGBENCH_PERF");
	/* opt-in: FROGBENCH_PERF=1 or --cfgmirror */
	if (!cfgmirror && !(env && !strcmp(env, "1")))
		return;
	struct sigaction sa, oill, osegv, obus;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = probe_trap;
	sigaction(SIGILL, &sa, &oill);
	sigaction(SIGSEGV, &sa, &osegv);
	sigaction(SIGBUS, &sa, &obus);
	sigjmp_buf jb;
	g_u.s.jb = &jb;
	if (sigsetjmp(jb, 1) == 0)
		probe();
	g_u.s.jb = NULL;
	sigaction(SIGILL, &oill, NULL);
	sigaction(SIGSEGV, &osegv, NULL);
	sigaction(SIGBUS, &obus, NULL);
	uint32_t prid = g_prid, c0 = g_c0, c1 = g_u.s.c1;
	if (!g_ok) {
		g_nctr = 0;
		printf("cp0 unavailable (trap at probe step %d of 12)\n", (int)g_u.s.step);
		return;
	}
	printf("cp0 prid=0x%08x config0=0x%08x", (unsigned)prid, (unsigned)c0);
	if (c0 >> 31) {
		printf(" config1=0x%08x", (unsigned)c1);
		if (c1 >> 31) {
			printf(" config2=0x%08x", (unsigned)g_u.s.c2);
			if (g_u.s.c2 >> 31)
				printf(" config3=0x%08x", (unsigned)g_u.s.c3);
		}
	}
	printf(" config7=0x%08x r22=0x%08x status=0x%08x\n", (unsigned)g_u.s.c7,
	       (unsigned)g_u.s.r22, (unsigned)g_u.s.status);
	g_ev[0][0] = 0; g_ev[0][1] = 1; g_ev[1][0] = 11; g_ev[1][1] = 9;
	const char *ev = getenv("FROGBENCH_PCEV");
	if (ev) {
		unsigned v[4];
		if (sscanf(ev, "%u:%u,%u:%u", &v[0], &v[1], &v[2], &v[3]) == 4) {
			g_ev[0][0] = v[0]; g_ev[0][1] = v[1]; g_ev[1][0] = v[2]; g_ev[1][1] = v[3];
		}
	}
	uint32_t *buf = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf != MAP_FAILED) {
		memset(buf, 0, 65536);
		if (g_nctr)
			sweep(buf);
		uint32_t best[2] = { ~0u, ~0u };
		for (int r = 0; r < 3; r++)
			for (int p = 0; p < 2; p++) {
				uint32_t t = stream(buf, p);
				if (t < best[p]) best[p] = t;
			}
		printf("pref30 lines=4096 reps=16 plain_ticks=%u pref_ticks=%u gain_pct=%.1f\n",
		       (unsigned)best[0], (unsigned)best[1],
		       best[0] ? 100.0 * ((double)best[0] - best[1]) / best[0] : 0.0);
		munmap(buf, 65536);
	}
	if (cfgmirror) {
		g_cfg_orig = c0;
		g_cfg_stock = (c0 & 0xf1ff7ff8u) | 0x06230003u;
		if ((c0 & 7) != 3)
			printf("cfg_mirror refused config0=0x%08x: K0=%u, not 3 (cacheability would change)\n",
			       (unsigned)c0, (unsigned)(c0 & 7));
		else if (g_cfg_stock == c0)
			printf("cfg_mirror skipped config0=0x%08x: already stock's value\n", (unsigned)c0);
		else
			g_mirror = 1;
	}
}

static void frame_read(int pair)
{
	uint32_t a, b;
	ctr_stop(&a, &b);
	add64(g_u.s.acc[pair][0], a);
	add64(g_u.s.acc[pair][1], b);
	g_frames[pair]++;
}

void frog_perf_window(int begin)
{
	if (!g_ok)
		return;
	if (begin) {
		if (g_mirror == 1) {
			struct sigaction sa;
			memset(&sa, 0, sizeof sa);
			sa.sa_handler = fatal;
			int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTERM, SIGINT };
			for (unsigned i = 0; i < sizeof sigs / sizeof *sigs; i++)
				sigaction(sigs[i], &sa, NULL);
			atexit(restore_cfg);
			__asm__ volatile("sync" ::: "memory");
			MTC0(16, 0, g_cfg_stock);
			g_mirror = 2;
		}
		g_u.s.pair = 0;
		g_u.s.active = 1;
		g_cnt_last = MFC0(9, 0);
		if (g_nctr)
			ctr_set(g_ev[0][0], g_ev[0][1]);
	} else {
		if (g_nctr && g_u.s.active) {
			/* the interval since the last frame's read holds no frame */
			uint32_t a, b;
			ctr_stop(&a, &b);
		}
		g_u.s.active = 0;
		restore_cfg();
	}
}

/* once per timed frame, after its time is taken: the counters are 32 bits
 * (a frame is ~15 M cycles), so they are read and restarted per frame,
 * alternating the two event pairs (even frames pair 0, odd frames pair 1) */
void frog_perf_frame(void)
{
	if (!g_ok || !g_u.s.active)
		return;
	uint32_t c = MFC0(9, 0);
	add64(g_u.s.count, c - g_cnt_last);
	g_cnt_last = c;
	g_nframes++;
	if (!g_nctr)
		return;
	frame_read(g_u.s.pair & 1);
	g_u.s.pair++;
	ctr_set(g_ev[g_u.s.pair & 1][0], g_ev[g_u.s.pair & 1][1]);
}

void frog_perf_report(void)
{
	if (!g_ok)
		return;
	printf("perf_window frames=%u count_per_frame=%.1f%s\n", g_nframes,
	       g_nframes ? get64(g_u.s.count) / g_nframes : 0.0, g_nctr ? "" : " (no counters)");
	for (int h = 0; h < 2 && g_nctr; h++) {
		double n = g_frames[h] ? g_frames[h] : 1;
		printf("perf_pair pair=%d frames=%u ev0=%u ev1=%u c0_per_frame=%.1f c1_per_frame=%.1f\n",
		       h, g_frames[h], g_ev[h][0], g_ev[h][1], get64(g_u.s.acc[h][0]) / n, get64(g_u.s.acc[h][1]) / n);
	}
	if (g_mirror)
		printf("cfg_mirror applied config0=0x%08x stock=0x%08x restored=%d\n",
		       (unsigned)g_cfg_orig, (unsigned)g_cfg_stock, (int)g_restored);
}

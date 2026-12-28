/* Differential lockstep harness: Snes9x 2005's original GSU (fx_run, pristine
 * fxinst.c/fxemu.c) against the generated asm core (gsu_run) and the
 * computed-goto C twin (gsu_run_cg).
 *
 *   gsuh [--seed S] [--steps N] [--sessions M] [--quiet]
 *
 * (i)  lockstep: every core executes one instruction per call (n=1; 1 call in 16
 *      uses n=0) from identical state; after every step every GSU field is
 *      compared (registers, SFR incl. materialised flags, raw lazy flags, pipe,
 *      ROM buffer, banks and bank pointers, Sreg/Dreg identity, vCounter,
 *      vLastRamAdr, colour/plot registers, cache registers, screen pointers),
 *      plus the RAM bytes the step may have written; full RAM compare and a
 *      fresh random state + fresh random program every 64 steps.
 * (ii) sessions: from a random state each core runs n = 1, 2, 3, 7, 100 or
 *      ~0 (only for programs the reference shows to reach STOP) and the final
 *      states, return values and complete RAM are compared.
 * (iii) --targeted R: every (table state k = 0..17) x (opcode 0..255) entry of the
 *      generated cores is forced R times from a random state of exactly that
 *      prefix state (SFR ALT1/ALT2/B, Sreg, Dreg), then stepped 3 instructions.
 * (iv) --plot N: N lockstep steps of PLOT/RPIX/COLOR/CMODE/GETC-heavy programs
 *      from random screen settings (SCMR depth/height, OBJ mode, SCBR, POR,
 *      colour, plot-table entries), comparing all GSU RAM byte for byte after
 *      every step, plus N/50 budgeted sessions of such programs.
 * (v)  --smc N: N lockstep steps of self-modifying programs that run from GSU RAM
 *      (program bank 0x70/0x71 = RAM bank) and store with SM/SMS/STW/STB/SBK into
 *      the bytes around R15 -- in particular into the byte already prefetched in
 *      the pipe, which must not change.
 * (vi) --directed R: fixed edge-case programs (SMC through SM/SMS/STW into the
 *      prefetched byte, FMULT/LMULT with Dreg = R4, ...), each from R random
 *      backgrounds, stepped in lockstep and also run as one session.
 * Each core has its own RAM copy; the GSU struct is swapped in and out of the
 * global with RAM pointers rebased, so the cores never see each other's data.
 * After every step whose opcode is 0x4c (PLOT/RPIX) all RAM is compared.
 * Invariant check: GSU.vCarry is 0 or 1 after every reference step (the asm
 * core relies on it, see gen_gsu.py).  1 in 32 screen setups uses an odd
 * screen base (the cores' halfword PLOT must then defer to Snes9x's routine).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include "fxemu.h"
#include "fxinst.h"

extern FxRegs_s GSU;
uint32_t gsu_run(uint32_t);
uint32_t gsu_run_cg(uint32_t);
typedef uint32_t (*runfn)(uint32_t);
static const char *const cname[3] = { "snes9x", "asm", "cg" };
static runfn core[3] = { fx_run, gsu_run, gsu_run_cg };

#include "entry_handler.inc"   /* gsu_entry_handler[18*256], GSU_NHANDLERS */

#define NRAMB 2
#define NROMB 4
#define RAMSZ (NRAMB * 0x10000)
#define SLACK (0x10000)
static uint8_t regs[0x300];
static uint8_t *rom;
static uint32_t romsz;
static uint8_t *ram[3];
static FxRegs_s st[3], st0;
static uint32_t rng = 1;
static uint32_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
static int quiet;
static long maxfail = 5;

static uint8_t *rebase1(uint8_t *p, uint8_t *from, uint8_t *to)
{
	if (p >= from && p < from + RAMSZ + SLACK) return p - from + to;
	return p;
}
static void rebase(FxRegs_s *s, uint8_t *from, uint8_t *to)
{
	int i;
	s->pvRam = rebase1(s->pvRam, from, to);
	s->pvScreenBase = rebase1(s->pvScreenBase, from, to);
	for (i = 0; i < 32; i++) s->apvScreen[i] = rebase1(s->apvScreen[i], from, to);
	s->pvRamBank = rebase1(s->pvRamBank, from, to);
	s->pvRomBank = rebase1(s->pvRomBank, from, to);
	s->pvPrgBank = rebase1(s->pvPrgBank, from, to);
	for (i = 0; i < 4; i++) s->apvRamBank[i] = rebase1(s->apvRamBank[i], from, to);
	for (i = 0; i < 256; i++) s->apvRomBank[i] = rebase1(s->apvRomBank[i], from, to);
}

static uint32_t matsfr(const FxRegs_s *s)
{
	uint32_t v = s->vStatusReg & ~(FLG_Z | FLG_S | FLG_OV | FLG_CY);
	if ((uint16_t)s->vZero == 0) v |= FLG_Z;
	if (s->vSign & 0x8000) v |= FLG_S;
	if (s->vOverflow >= 0x8000 || s->vOverflow < -0x8000) v |= FLG_OV;
	if (s->vCarry) v |= FLG_CY;
	return v;
}

/* program bytes biased towards prefixes, R14/R15, branches, LOOP, bank ops */
static int stopw = 2;  /* STOP weight per 1000 */
static void gen_code(uint8_t *bank, uint32_t pc, int len)
{
	int i = 0;
	while (i < len) {
		uint32_t r = rnd() % 1000, n = rnd() & 15;
		uint8_t b[3]; int k = 1;
		if ((rnd() & 3) == 0) n = 14 + (rnd() & 1);
		if (r < 90) b[0] = 0x3d + rnd() % 3;                 /* ALT1/2/3 */
		else if (r < 160) b[0] = 0x20 | n;                     /* WITH */
		else if (r < 230) b[0] = 0x10 | n;                     /* TO / MOVE */
		else if (r < 300) b[0] = 0xb0 | n;                     /* FROM / MOVES */
		else if (r < 380) { b[0] = 0x05 + rnd() % 11; b[1] = (rnd() & 1) ? (uint8_t)(rnd() % 17 - 8) : (uint8_t)rnd(); k = 2; }
		else if (r < 400) b[0] = 0x3c;                         /* LOOP */
		else if (r < 400 + stopw) b[0] = 0x00;                 /* STOP */
		else if (r < 430) { b[0] = 0x3e; b[1] = 0xdf; k = 2; } /* RAMB */
		else if (r < 450) { b[0] = 0x3f; b[1] = 0xdf; k = 2; } /* ROMB */
		else if (r < 460) { b[0] = 0x3d; b[1] = 0x98 + rnd() % 6; k = 2; } /* LJMP */
		else if (r < 480) { b[0] = 0xfe; b[1] = rnd(); b[2] = rnd() & 1 ? 0xff : rnd(); k = 3; } /* IWT R14 */
		else if (r < 500) b[0] = 0xef;                         /* GETB family */
		else if (r < 530) b[0] = 0x4c;                         /* PLOT / RPIX */
		else if (r < 545) b[0] = 0x4e;                         /* COLOR / CMODE */
		else if (r < 550) b[0] = 0xdf;                         /* GETC / RAMB / ROMB */
		else b[0] = rnd();
		if (b[0] == 0x00 && r >= 400 + stopw) b[0] = 0x01;     /* uniform bytes never STOP */
		for (int j = 0; j < k && i < len; j++, i++) bank[(pc + i) & 0xffff] = b[j];
	}
}

/* PLOT-centric programs */
static void gen_plot_code(uint8_t *bank, uint32_t pc, int len)
{
	int i = 0;
	while (i < len) {
		uint32_t r = rnd() % 1000;
		uint8_t b[4]; int k = 1;
		if (r < 250) b[0] = 0x4c;                                         /* PLOT */
		else if (r < 300) { b[0] = 0x3d; b[1] = 0x4c; k = 2; }            /* RPIX */
		else if (r < 330) { b[0] = 0x3e; b[1] = 0x4c; k = 2; }            /* ALT2 PLOT */
		else if (r < 350) { b[0] = 0x3f; b[1] = 0x4c; k = 2; }            /* ALT3 RPIX */
		else if (r < 430) b[0] = 0x4e;                                    /* COLOR */
		else if (r < 460) { b[0] = 0xb0 | (rnd() & 15); b[1] = 0x4e; k = 2; } /* FROM Rn; COLOR */
		else if (r < 490) { b[0] = 0x3d; b[1] = 0x4e; k = 2; }            /* CMODE */
		else if (r < 510) { b[0] = 0xb0 | (rnd() & 15); b[1] = 0x3d; b[2] = 0x4e; k = 3; } /* FROM Rn; CMODE */
		else if (r < 540) b[0] = 0xdf;                                    /* GETC */
		else if (r < 600) { b[0] = 0xa1 + (rnd() & 1); b[1] = rnd(); k = 2; } /* IBT R1/R2 */
		else if (r < 660) b[0] = 0xd1 + (rnd() & 1);                      /* INC R1/R2 */
		else if (r < 680) b[0] = 0xe1 + (rnd() & 1);                      /* DEC R1/R2 */
		else if (r < 720) { b[0] = 0xa0; b[1] = rnd(); k = 2; }           /* IBT R0 */
		else if (r < 740) { b[0] = 0xf0; b[1] = rnd(); b[2] = rnd(); k = 3; } /* IWT R0 */
		else if (r < 780) b[0] = 0x20 | (rnd() & 15);                     /* WITH */
		else if (r < 820) b[0] = 0x10 | (rnd() & 15);                     /* TO / MOVE */
		else if (r < 860) b[0] = 0x3d + rnd() % 3;                        /* ALT1/2/3 */
		else if (r < 880) { b[0] = 0xfe; b[1] = rnd(); b[2] = rnd(); k = 3; } /* IWT R14 */
		else if (r < 882) b[0] = 0x00;                                    /* STOP */
		else b[0] = rnd();
		for (int j = 0; j < k && i < len; j++, i++) bank[(pc + i) & 0xffff] = b[j];
	}
}

static const int32_t ovv[] = { 0, 0x8000, 0x7fff, -0x8000, -0x8001, 0x800000, (int32_t)0xc0c00000, 0x10000, -1 };
static uint32_t rreg(void)
{
	switch (rnd() & 3) {
	case 0: return rnd() & 0xffff;
	case 1: return rnd();
	case 2: return 0xfff0 + (rnd() & 15) + ((rnd() & 1) ? 0x10000 : 0);
	default: return rnd() & 0x1ff;
	}
}

/* screen setup as fx_readRegisterSpaceForUse does it from SCMR/SCBR/POR */
static long odd_tables, odd_bases, odd_base_plots, carry_bad;
static void plotsetup(FxRegs_s *s)
{
	static const uint32_t avHeight[] = { 128, 160, 192, 256 };
	static const uint32_t avMult[] = { 16, 32, 32, 64 };
	uint32_t i = rnd() & 3;
	GSU = *s;
	GSU.vMode = rnd() & 3;
	GSU.vScreenHeight = GSU.vScreenRealHeight = avHeight[i];
	GSU.vScreenSize = (i == 3) ? 32768 : GSU.vScreenHeight * 4 * avMult[GSU.vMode];
	if (GSU.vPlotOptionReg & 0x10) GSU.vScreenHeight = 256;
	GSU.pvScreenBase = GSU.pvRam + ((rnd() & 0xff) << 10);
	if (GSU.pvScreenBase + GSU.vScreenSize > GSU.pvRam + GSU.nRamBanks * 65536)
		GSU.pvScreenBase = GSU.pvRam + GSU.nRamBanks * 65536 - GSU.vScreenSize;
	GSU.pfPlot = fx_apfPlotTable[GSU.vMode];
	GSU.pfRpix = fx_apfPlotTable[GSU.vMode + 5];
	fx_apfOpcodeTable[0x04c] = fx_apfOpcodeTable[0x24c] = GSU.pfPlot;
	fx_apfOpcodeTable[0x14c] = fx_apfOpcodeTable[0x34c] = GSU.pfRpix;
	if ((rnd() & 15) == 0) {   /* entries Snes9x never installs: per-entry selection + generic fallback */
		odd_tables++;
		fx_apfOpcodeTable[0x04c] = fx_apfPlotTable[rnd() % 5];
		fx_apfOpcodeTable[0x24c] = fx_apfPlotTable[rnd() % 5];
		fx_apfOpcodeTable[0x14c] = fx_apfPlotTable[5 + rnd() % 5];
		fx_apfOpcodeTable[0x34c] = fx_apfPlotTable[5 + rnd() % 5];
	}
	if ((rnd() & 31) == 0) { odd_bases++; GSU.pvScreenBase += 1; }   /* odd screen base */
	fx_computeScreenPointers();
	*s = GSU;
}
static int plotsel(void (*f)(void), int base)
{
	if (f == fx_apfPlotTable[base + 1]) return 0;
	if (f == fx_apfPlotTable[base]) return 1;
	if (f == fx_apfPlotTable[base + 3]) return 2;
	return 3;
}

static void random_state(FxRegs_s *s)
{
	int i;
	for (i = 0; i < 16; i++) s->avReg[i] = rreg();
	if (rnd() & 1) s->avReg[15] = rnd() & 0xffff;
	s->vStatusReg = (rnd() & 0x9fdf & ~0x0020) | FLG_G;
	if (rnd() & 1) s->vStatusReg &= ~(FLG_ALT1 | FLG_ALT2 | FLG_B);
	if (rnd() & 1) s->pvSreg = s->pvDreg = &GSU.avReg[0];
	else {
		s->pvSreg = &GSU.avReg[(rnd() & 3) ? rnd() & 15 : 14 + (rnd() & 1)];
		s->pvDreg = &GSU.avReg[(rnd() & 3) ? rnd() & 15 : 14 + (rnd() & 1)];
	}
	s->vPipe = rnd();
	s->vRomBuffer = rnd();
	s->vSign = (rnd() & 1) ? rnd() : rnd() & 0x1ffff;
	s->vZero = (rnd() & 1) ? rnd() : rnd() & 0x10001;
	s->vCarry = rnd() & 1;
	s->vOverflow = (rnd() & 1) ? ovv[rnd() % 9] : (int32_t)rnd();
	switch (rnd() & 3) {
	case 0: s->vPrgBankReg = rnd() & 0x3f; break;
	case 1: s->vPrgBankReg = 0x40 + (rnd() & 0x3f); break;
	case 2: s->vPrgBankReg = 0x70 + (rnd() & 3); break;
	default: s->vPrgBankReg = rnd() & 0xff; break;
	}
	s->vRomBankReg = (rnd() & 1) ? rnd() & 0x7f : 0x70 + (rnd() & 3);
	s->vRamBankReg = rnd() & 3;
	s->pvPrgBank = s->apvRomBank[s->vPrgBankReg];
	s->pvRomBank = s->apvRomBank[s->vRomBankReg];
	s->pvRamBank = s->apvRamBank[s->vRamBankReg];
	s->vCacheBaseReg = (rnd() & 1) ? rnd() & 0xfff0 : rnd();
	s->bCacheActive = rnd() & 1;
	s->vLastRamAdr = (rnd() & 1) ? rnd() & 0xffff : rnd();
	s->vColorReg = rnd() & ((rnd() & 1) ? 0xff : 0xffffffff);
	s->vPlotOptionReg = (rnd() & 7) ? rnd() & 0x1f : rnd();
	s->vInstCount = (rnd() & 7) ? 0 : rnd();
	regs[GSU_CFGR] = rnd();
	plotsetup(s);
	/* program at the start address */
	gen_code(s->pvPrgBank, s->avReg[15], 96);
}

static long fails, cfails[3];
static int resync;
static void dump(const char *what, int c, const FxRegs_s *a, const FxRegs_s *b, uint32_t ra, uint32_t rb)
{
	int i;
	printf("DIVERGE %s: %s vs %s\n", what, cname[0], cname[c]);
	for (i = 0; i < 16; i++)
		if (a->avReg[i] != b->avReg[i]) printf("  R%d %08x %08x\n", i, a->avReg[i], b->avReg[i]);
#define F(x) if (a->x != b->x) printf("  " #x " %08lx %08lx\n", (unsigned long)a->x, (unsigned long)b->x);
	F(vStatusReg) F(vSign) F(vZero) F(vCarry) F(vOverflow) F(vPipe) F(vRomBuffer) F(vCounter) F(vInstCount)
	F(vPrgBankReg) F(vRomBankReg) F(vRamBankReg) F(vCacheBaseReg) F(bCacheActive) F(vLastRamAdr)
	F(vColorReg) F(vPlotOptionReg) F(vScreenHeight)
#undef F
	if (a->pvSreg != b->pvSreg) printf("  Sreg R%d R%d\n", (int)(a->pvSreg - GSU.avReg), (int)(b->pvSreg - GSU.avReg));
	if (a->pvDreg != b->pvDreg) printf("  Dreg R%d R%d\n", (int)(a->pvDreg - GSU.avReg), (int)(b->pvDreg - GSU.avReg));
	if (a->pvPrgBank != b->pvPrgBank) printf("  pvPrgBank differs\n");
	if (a->pvRomBank != b->pvRomBank) printf("  pvRomBank differs\n");
	if (a->pvRamBank != b->pvRamBank) printf("  pvRamBank differs\n");
	if (matsfr(a) != matsfr(b)) printf("  materialised SFR %04x %04x\n", matsfr(a), matsfr(b));
	if (ra != rb) printf("  return %u %u\n", ra, rb);
	fails++; cfails[c]++; resync = 1;
}

/* compare core c's state (rebased to ram[0]) against the reference */
static int cmpstate(const char *what, int c, uint32_t ra, uint32_t rb)
{
	FxRegs_s a = st[0], b = st[c];
	rebase(&b, ram[c], ram[0]);
	/* padding bytes are not state */
	memset((uint8_t *)&a + 106, 0, 2); memset((uint8_t *)&b + 106, 0, 2);
	memset((uint8_t *)&a + offsetof(FxRegs_s, bCacheActive) + 1, 0, 3);
	memset((uint8_t *)&b + offsetof(FxRegs_s, bCacheActive) + 1, 0, 3);
	if (memcmp(&a, &b, sizeof a) || matsfr(&a) != matsfr(&b) || ra != rb) {
		dump(what, c, &a, &b, ra, rb);
		return 1;
	}
	return 0;
}
static int cmpram(const char *what, int c)
{
	const uint32_t *x = (const uint32_t *)ram[0], *y = (const uint32_t *)ram[c];
	for (uint32_t i = 0; i < (RAMSZ + SLACK) / 4; i++)
		if (x[i] != y[i]) {
			printf("DIVERGE %s: RAM word %05x %08x %08x (%s)\n", what, i * 4, x[i], y[i], cname[c]);
			fails++; cfails[c]++; resync = 1;
			return 1;
		}
	return 0;
}
static uint32_t ramhash(int c)
{
	const uint32_t *x = (const uint32_t *)ram[c];
	uint32_t h = 2166136261u;
	for (uint32_t i = 0; i < (RAMSZ + SLACK) / 4; i++) h = (h ^ x[i]) * 16777619u;
	return h;
}

static uint32_t run(int c, uint32_t n)
{
	uint32_t r;
	GSU = st[c];
	r = core[c](n);
	st[c] = GSU;
	return r;
}
static void setall(const FxRegs_s *s)
{
	st[0] = *s;
	for (int c = 1; c < 3; c++) { st[c] = *s; rebase(&st[c], ram[0], ram[c]); }
}
static void copyram(void) { memcpy(ram[1], ram[0], RAMSZ + SLACK); memcpy(ram[2], ram[0], RAMSZ + SLACK); }

static uint8_t cov_ent[1024];
static long fb_exec, fb_exec_m;
static long cov_h[GSU_NHANDLERS + 1];
static long cov_k[18 * 256];
static long cov_plot[4][4];          /* [alt of 0x4c][selector] */
static long cov_plot_mode[4][4];     /* [alt][vMode] executed with the standard table */
static int statek(const FxRegs_s *s)
{
	uint32_t alt = (s->vStatusReg >> 8) & 3, b = (s->vStatusReg >> 12) & 1;
	if (s->pvSreg == &GSU.avReg[15]) return 17;
	if (!alt && !b && s->pvSreg == &GSU.avReg[0] && s->pvDreg == &GSU.avReg[0]) return 0;
	return 1 + alt + 4 * b + 8 * (s->pvDreg >= &GSU.avReg[14]);
}

static long executed;
/* one lockstep step of all cores from identical state; compares state and the
 * RAM bytes the step may have written (all RAM after PLOT/RPIX or if fullram) */
static void step(const char *tag, long idx, uint32_t n, int fullram)
{
	uint32_t r[3];
	int k = statek(&st[0]);
	uint32_t ent = (st[0].vStatusReg & 0x300) | st[0].vPipe;
	int ran = (st[0].vStatusReg & FLG_G) && n;
	int sel = -1;
	if ((ent & 0xff) == 0x4c) sel = plotsel(fx_apfOpcodeTable[ent], (ent & 0x100) ? 5 : 0);
	for (int c = 0; c < 3; c++) r[c] = run(c, n);
	if (st[0].vCarry > 1) {
		if (carry_bad++ < 5) printf("INVARIANT %s %ld: reference vCarry = %08x after op %03x\n", tag, idx, st[0].vCarry, ent);
		fails++;
	}
	if (ran && (ent & 0x1ff) == 0x4c && (((uintptr_t)st[0].pvScreenBase) & 1)) odd_base_plots++;
	if (ran) {
		int h = gsu_entry_handler[k * 256 + (ent & 255)];
		cov_ent[ent] = 1; cov_h[h]++; cov_k[k * 256 + (ent & 255)]++; executed++;
		if (!h) { fb_exec++; if (k == 17) fb_exec_m++; }
		if (sel >= 0 && k != 17) {
			cov_plot[ent >> 8][sel]++;
			if (sel < 3) cov_plot_mode[ent >> 8][st[0].vMode]++;
		}
	}
	char what[96]; snprintf(what, sizeof what, "%s %ld (op %03x state %d n %u)", tag, idx, ent, k, n);
	for (int c = 1; c < 3; c++) {
		if (cmpstate(what, c, r[0], r[c])) continue;
		if (fullram || (ran && (ent & 0xff) == 0x4c)) { cmpram(what, c); continue; }
		uint32_t a = st[0].vLastRamAdr & 0xffff;
		for (int d = -1; d <= 1; d++) {
			uint32_t o = (st[0].pvRamBank - ram[0]) + ((a + d) & 0xffff);
			if (ram[0][o] != ram[c][o]) { printf("DIVERGE %s: RAM byte %05x %02x %02x (%s)\n", what, o, ram[0][o], ram[c][o], cname[c]); fails++; cfails[c]++; resync = 1; }
		}
	}
}

/* force prefix state k (as the generated cores number them) onto s */
static void force_state(FxRegs_s *s, int k)
{
	uint32_t sfr = s->vStatusReg & ~(FLG_ALT1 | FLG_ALT2 | FLG_B);
	if (k == 0) { s->pvSreg = s->pvDreg = &GSU.avReg[0]; s->vStatusReg = sfr; return; }
	if (k == 17) {
		s->vStatusReg = sfr | (rnd() & (FLG_ALT1 | FLG_ALT2 | FLG_B));
		s->pvSreg = &GSU.avReg[15]; s->pvDreg = &GSU.avReg[rnd() & 15];
		return;
	}
	uint32_t m = k - 1, alt = m & 3, b = (m >> 2) & 1, ds = (m >> 3) & 1;
	s->vStatusReg = sfr | (alt << 8) | (b << 12);
	s->pvDreg = &GSU.avReg[ds ? 14 + (rnd() & 1) : rnd() % 14];
	s->pvSreg = &GSU.avReg[rnd() % 15];
	if (b && (rnd() & 1)) s->pvSreg = s->pvDreg == &GSU.avReg[15] ? &GSU.avReg[14] : s->pvDreg; /* WITH-like */
	if (!alt && !b && s->pvSreg == &GSU.avReg[0] && s->pvDreg == &GSU.avReg[0]) s->pvSreg = &GSU.avReg[1 + rnd() % 14];
}

static void newstate(FxRegs_s *cur, int plotprog, int len)
{
	for (uint32_t b = 0; b < RAMSZ; b += 4096) gen_code(ram[0] + b, rnd(), 64);
	*cur = st0; random_state(cur);
	if (plotprog) gen_plot_code(cur->pvPrgBank, cur->avReg[15], len);
	else if (len > 96) gen_code(cur->pvPrgBank, cur->avReg[15], len);
}

/* ---- self-modifying code: the program runs from a GSU RAM bank and stores into
 * the bytes around R15.  "next" is the address of the instruction after the
 * storing one: its byte is already in the pipe when the store executes. */
static uint8_t smc_byte(void)
{
	static const uint8_t ok[] = { 0x01, 0x00, 0xd0, 0xd1, 0xe0, 0x4f, 0x03, 0x4c, 0x3d, 0x3e, 0x3f, 0x21, 0x2e, 0x13,
		0x1f, 0xb2, 0xbf, 0x05, 0x0a, 0x50, 0x9f, 0xfe, 0xf0, 0xa0, 0x7f, 0x3c, 0x96 };
	return (rnd() & 3) ? ok[rnd() % sizeof ok] : (uint8_t)rnd();
}
static int smc_d(void) { static const int d[] = { -1, 0, 0, 1, 1, -2, 2, 3 }; return d[rnd() & 7]; }
static void put(uint8_t *bank, uint32_t *pc, uint8_t b) { bank[*pc & 0xffff] = b; (*pc)++; }
static void gen_smc_code(uint8_t *bank, uint32_t pc, int len)
{
	uint32_t end = pc + len;
	while (pc < end) {
		uint32_t r = rnd() % 100, t;
		if (r < 22) {            /* IWT R0,#v ; ALT2 ; SM (t),R0 */
			put(bank, &pc, 0xf0); put(bank, &pc, smc_byte()); put(bank, &pc, smc_byte());
			put(bank, &pc, 0x3e);
			t = pc + 3 + smc_d();
			put(bank, &pc, 0xf0); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
		} else if (r < 36) {     /* IWT Rn,#v ; ALT2 ; SMS (t),Rn  -- t = yy * 2 reaches 0..0x1fe */
			uint32_t n = (rnd() & 1) ? 0 : 1 + rnd() % 13;
			put(bank, &pc, 0xf0 | n); put(bank, &pc, smc_byte()); put(bank, &pc, smc_byte());
			put(bank, &pc, 0x3e);
			t = (pc + 2 + smc_d()) & 0xffff;
			put(bank, &pc, 0xa0 | n); put(bank, &pc, (uint8_t)((t < 0x200 ? t : rnd()) >> 1));
		} else if (r < 52) {     /* IWT R3,#t ; IWT R0,#v ; [ALT1] STW/STB (R3) */
			int alt = rnd() & 1;
			t = pc + 7 + alt + smc_d();
			put(bank, &pc, 0xf3); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
			put(bank, &pc, 0xf0); put(bank, &pc, smc_byte()); put(bank, &pc, smc_byte());
			if (alt) put(bank, &pc, 0x3d);
			put(bank, &pc, 0x33);
		} else if (r < 62) {     /* IWT R3,#t ; LDW (R3) ; IWT R0,#v ; SBK */
			t = pc + 8 + smc_d();
			put(bank, &pc, 0xf3); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
			put(bank, &pc, 0x43);
			put(bank, &pc, 0xf0); put(bank, &pc, smc_byte()); put(bank, &pc, smc_byte());
			put(bank, &pc, 0x90);
		} else if (r < 70) {     /* IWT R5,#v ; [prefix] ALT2 ; SM (t),R5 with a WITH/FROM/TO prefix chain */
			put(bank, &pc, 0xf5); put(bank, &pc, smc_byte()); put(bank, &pc, smc_byte());
			if (rnd() & 1) put(bank, &pc, (uint8_t)(0xb0 | (rnd() & 15)));
			if (rnd() & 1) put(bank, &pc, (uint8_t)(0x10 | (rnd() & 15)));
			put(bank, &pc, 0x3e);
			t = pc + 3 + smc_d();
			put(bank, &pc, 0xf5); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
		} else if (r < 80) {     /* loop whose body rewrites the next iteration's bytes */
			put(bank, &pc, 0xac); put(bank, &pc, (uint8_t)(2 + rnd() % 3));
			uint32_t head = pc + 3;
			put(bank, &pc, 0xfd); put(bank, &pc, (uint8_t)head); put(bank, &pc, (uint8_t)(head >> 8));
			put(bank, &pc, 0xd0);
			put(bank, &pc, 0x3e);
			t = pc + 3 + (rnd() & 1);
			put(bank, &pc, 0xf0); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
			put(bank, &pc, 0x01); put(bank, &pc, 0x3c);
		} else if (r < 92) put(bank, &pc, smc_byte());
		else put(bank, &pc, 0x01);
	}
}
/* state for SMC: program bank = RAM bank 0x70/0x71, stores go to the same bank */
static void smc_state(FxRegs_s *cur)
{
	uint32_t b = rnd() & 1;
	cur->vPrgBankReg = 0x70 + b; cur->pvPrgBank = cur->apvRomBank[0x70 + b];
	cur->vRamBankReg = b; cur->pvRamBank = cur->apvRamBank[b];
	cur->avReg[15] = (rnd() & 1) ? 1 + rnd() % 0x180 : rnd() & 0xffff;   /* SMS reaches only 0..0x1ff */
	cur->vStatusReg &= ~0x20;
	cur->vStatusReg |= FLG_G;
	gen_smc_code(cur->pvPrgBank, cur->avReg[15] - 1, 600);
	cur->vPipe = cur->pvPrgBank[(cur->avReg[15] - 1) & 0xffff];
}

/* ---- directed edge cases: code is placed at R15-1 (the pipe holds its first byte) */
struct dcase { const char *name, *code; int smc; void (*setup)(FxRegs_s *); };
static void su_none(FxRegs_s *s) { (void)s; }
static void su_mul(FxRegs_s *s) { s->avReg[0] = 0x8123; s->avReg[4] = 0x7ffe; s->avReg[6] = 0x9abc; }
static void su_mul2(FxRegs_s *s) { s->avReg[0] = 0x7fff; s->avReg[4] = 0x0001; s->avReg[6] = 0x8001; }
static void su_dregr4(FxRegs_s *s)
{
	s->pvSreg = &GSU.avReg[0]; s->pvDreg = &GSU.avReg[4]; s->vStatusReg |= FLG_ALT1;
	s->avReg[0] = 0xffff; s->avReg[6] = 0x8000;
}
static const struct dcase dcases[] = {
	/* program in GSU RAM; SM/SMS/STW/SBK rewrite the byte that is already in the pipe */
	{ "smc: SM rewrites the next opcode", "f0 d0 13 3e f0 07 01 01 00", 1, su_none },
	{ "smc: SMS rewrites the next opcode", "f0 d0 13 3e a0 83 01 00", 1, su_none },
	{ "smc: STW (R3) rewrites the next opcode", "f3 07 01 f0 d0 13 33 01 00", 1, su_none },
	{ "smc: STB (R3) rewrites the next opcode", "f3 08 01 f0 d0 13 3d 33 01 00", 1, su_none },
	{ "smc: SBK rewrites the next opcode", "f3 08 01 43 f0 d0 13 90 01 00", 1, su_none },
	{ "smc: SM odd address into the pipe byte", "f0 d0 13 3e f0 06 01 01 00", 1, su_none },
	{ "smc: SM R15 into the next two bytes", "3e ff 07 01 01 01 00", 1, su_none },
	{ "smc: SMS R0 into the bytes after a branch", "f0 d0 05 3e a0 84 05 01 01 01 00", 1, su_none },
	{ "lmult Dreg=R4 (TO R4)", "14 3d 9f 00", 0, su_mul },
	{ "lmult Dreg=R4 (WITH R4)", "24 3d 9f 00", 0, su_mul },
	{ "lmult Dreg=R4 (state)", "9f 00", 0, su_dregr4 },
	{ "lmult Dreg=R4 other product", "14 3d 9f 14 3d 9f 00", 0, su_mul2 },
	{ "fmult Dreg=R4 / R6", "14 9f b6 16 9f 00", 0, su_mul },
	{ "lmult Sreg=R4 Dreg=R6", "b4 16 3d 9f 00", 0, su_mul },
};
static long directed(long reps, FxRegs_s *cur)
{
	long f0 = fails, nst = 0;
	for (size_t i = 0; i < sizeof dcases / sizeof dcases[0]; i++)
		for (long rep = 0; rep < reps && fails < maxfail; rep++) {
			newstate(cur, 0, 0);
			cur->vStatusReg = (cur->vStatusReg & ~(0x1300 | 0x20)) | FLG_G;
			cur->pvSreg = cur->pvDreg = &GSU.avReg[0];
			if (dcases[i].smc) {
				cur->vPrgBankReg = 0x70; cur->pvPrgBank = cur->apvRomBank[0x70];
				cur->vRamBankReg = 0; cur->pvRamBank = cur->apvRamBank[0];
				cur->avReg[15] = 0x0101;
			} else cur->avReg[15] = 0x1000 + (rnd() & 0x7ff);
			dcases[i].setup(cur);
			uint32_t a = (cur->avReg[15] - 1) & 0xffff;
			const char *p = dcases[i].code; unsigned v; int nn, first = 1;
			while (sscanf(p, "%x%n", &v, &nn) == 1) {
				if (first) { cur->vPipe = (uint8_t)v; first = 0; }
				cur->pvPrgBank[a] = (uint8_t)v; a = (a + 1) & 0xffff; p += nn;
			}
			cur->pvPrgBank[a] = 0x00; cur->pvPrgBank[(a + 1) & 0xffff] = 0x01;
			/* (a) lockstep, full RAM compare after every step */
			copyram(); setall(cur);
			char what[96];
			for (int j = 0; j < 64 && !resync && (st[0].vStatusReg & FLG_G); j++) {
				snprintf(what, sizeof what, "directed '%s' rep %ld step", dcases[i].name, rep);
				step(what, j, 1, 1); nst++;
			}
			resync = 0;
			/* (b) one session */
			uint32_t r[3];
			copyram(); setall(cur);
			for (int c = 0; c < 3; c++) r[c] = run(c, 1000);
			snprintf(what, sizeof what, "directed '%s' rep %ld session", dcases[i].name, rep);
			for (int c = 1; c < 3; c++) if (!cmpstate(what, c, r[0], r[c])) cmpram(what, c);
			resync = 0;
		}
	printf("directed: %zu cases x %ld backgrounds, %ld lockstep steps, divergences %ld\n",
	       sizeof dcases / sizeof dcases[0], reps, nst, fails - f0);
	return nst;
}

int main(int argc, char **argv)
{
	long steps = 200000, sessions = 20000, targeted = 0, plotsteps = 0, smcsteps = 0, dreps = 0;
	uint32_t seed = 1;
	FxInit_s info;
	int i;
	for (i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--seed")) seed = strtoul(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--steps")) steps = atol(argv[++i]);
		else if (!strcmp(argv[i], "--sessions")) sessions = atol(argv[++i]);
		else if (!strcmp(argv[i], "--targeted")) targeted = atol(argv[++i]);
		else if (!strcmp(argv[i], "--plot")) plotsteps = atol(argv[++i]);
		else if (!strcmp(argv[i], "--smc")) smcsteps = atol(argv[++i]);
		else if (!strcmp(argv[i], "--directed")) dreps = atol(argv[++i]);
		else if (!strcmp(argv[i], "--quiet")) quiet = 1;
		else if (!strcmp(argv[i], "--maxfail")) maxfail = atol(argv[++i]);
	}
	rng = seed ? seed : 1;
	romsz = 0x200000 + NROMB * 2 * 0x10000;
	rom = malloc(romsz);
	for (i = 0; i < 3; i++) ram[i] = malloc(RAMSZ + SLACK);
	for (uint32_t b = 0; b < romsz; b += 0x10000) gen_code(rom + b, 0, 0x10000);
	for (uint32_t b = 0; b < RAMSZ + SLACK; b += 0x10000) gen_code(ram[0] + b, 0, 0x10000);
	info.pvRegisters = regs; info.nRamBanks = NRAMB; info.pvRam = ram[0]; info.nRomBanks = NROMB; info.pvRom = rom;
	FxReset(&info);
	st0 = GSU;
#ifdef TORTURE
	/* every non-PLOT opcode-table entry (the cores' C fallback) and
	 * fx_computeScreenPointers (CMODE) trash all caller-saved registers */
	{
		extern void (*torture_orig[1024])(void);
		extern void (*torture_tramp[1024])(void);
		for (i = 0; i < 1024; i++) {
			if ((i & 0xff) == 0x4c) continue;
			torture_orig[i] = fx_apfOpcodeTable[i];
			fx_apfOpcodeTable[i] = torture_tramp[i];
		}
		printf("torture: non-PLOT opcode-table entries and fx_computeScreenPointers trash caller-saved registers\n");
	}
#endif
	FxRegs_s cur;
	long lf1, lf2;

	/* (vi) directed edge cases */
	if (dreps) directed(dreps, &cur);

	/* (v) self-modifying code in lockstep */
	if (smcsteps) {
		long t0 = executed, f1 = cfails[1], f2 = cfails[2], hits = 0;
		for (long s = 0; s < smcsteps && fails < maxfail; s++) {
			if ((s % 256) == 0 || resync) {
				if (s && !resync) for (int c = 1; c < 3; c++) cmpram("smc restart", c);
				resync = 0;
				newstate(&cur, 0, 0);
				smc_state(&cur);
				copyram(); setall(&cur);
			}
			/* count stores that hit the prefetched byte: after a non-jump instruction the pipe
			 * holds the byte at R15 - 1; a store writes vLastRamAdr and its neighbour */
			uint32_t e0 = (st[0].vStatusReg & 0x300) | st[0].vPipe, o = e0 & 0xff, alt = e0 >> 8;
			int isst = (alt == 2 && (o >= 0xf0 || (o >= 0xa0 && o <= 0xaf))) || (alt <= 1 && o >= 0x30 && o <= 0x3b) || o == 0x90;
			step("smc step", s, 1, 0);
			if (isst && st[0].pvRamBank == st[0].pvPrgBank &&
			    ((st[0].vLastRamAdr - (st[0].avReg[15] - 1) + 1) & 0xffff) <= 2) hits++;
			if (!(st[0].vStatusReg & FLG_G))
				for (int c = 0; c < 3; c++) st[c].vStatusReg |= FLG_G;
		}
		printf("smc lockstep: %ld steps executed (code in GSU RAM, stores around R15; %ld steps stored next to the pipe byte), divergences asm %ld cg %ld\n",
		       executed - t0, hits, cfails[1] - f1, cfails[2] - f2);
	}

	/* (i) lockstep single steps */
	long nstep = 0;
	for (long s = 0; s < steps && fails < maxfail; s++) {
		if ((s & 63) == 0 || resync) {
			if (s && !resync) for (int c = 1; c < 3; c++) cmpram("lockstep restart", c);
			resync = 0;
			newstate(&cur, 0, 0);
			copyram(); setall(&cur);
		}
		step("lockstep step", s, (rnd() & 15) ? 1 : 0, 0);
		nstep++;
		/* keep going after STOP: restart G with the state as it is */
		if (!(st[0].vStatusReg & FLG_G) && (rnd() & 1))
			for (int c = 0; c < 3; c++) st[c].vStatusReg |= FLG_G;
	}
	if (steps) {
		int ce = 0, ch = 0;
		for (i = 0; i < 1024; i++) ce += cov_ent[i];
		for (i = 1; i <= GSU_NHANDLERS; i++) ch += cov_h[i] != 0;
		printf("lockstep: %ld steps (%ld executed an instruction), %d/1024 Snes9x table entries and %d/%d generated handlers covered, divergences asm %ld cg %ld, seed %u\n",
		       nstep, executed, ce, ch, GSU_NHANDLERS, cfails[1], cfails[2], seed);
		printf("lockstep: %ld executed steps went through the C fallback (%ld of them in state M = Sreg R15)\n", fb_exec, fb_exec_m);
		if (!quiet) {
			printf("handlers not covered:");
			int shown = 0;
			for (i = 1; i <= GSU_NHANDLERS; i++) if (!cov_h[i]) { printf(" %d", i); shown++; }
			printf(" (%d)\n", shown);
		}
	}

	/* (iii) targeted: every table entry of the generated cores, R times each */
	if (targeted) {
		long t0 = executed, f1 = cfails[1], f2 = cfails[2], fbt = fb_exec, nent = 0;
		static long before[18 * 256];
		memcpy(before, cov_k, sizeof before);
		for (int k = 0; k < 18 && fails < maxfail; k++)
			for (int op = 0; op < 256 && fails < maxfail; op++) {
				for (long r = 0; r < targeted && fails < maxfail; r++) {
					newstate(&cur, (op == 0x4c || op == 0x4e || op == 0xdf) && (rnd() & 1), 96);
					force_state(&cur, k);
					cur.vPipe = op;
					if (statek(&cur) != k) { printf("internal: force_state %d -> %d\n", k, statek(&cur)); return 2; }
					copyram(); setall(&cur);
					for (int j = 0; j < 3 && !resync && (st[0].vStatusReg & FLG_G); j++)
						step("targeted", (long)k * 256 + op, 1, 0);
					resync = 0;
				}
				for (int c = 1; c < 3; c++) cmpram("targeted entry end", c);
				nent += cov_k[k * 256 + op] - before[k * 256 + op] >= targeted;
			}
		printf("targeted: %ld reps x 4608 (state, opcode) entries, %ld/4608 entries executed >= %ld times as the first step, "
		       "%ld steps executed (%ld via the C fallback), divergences asm %ld cg %ld\n",
		       targeted, nent, targeted, executed - t0, fb_exec - fbt, cfails[1] - f1, cfails[2] - f2);
	}

	/* (iv) PLOT-centric: all RAM compared after every step */
	if (plotsteps) {
		long t0 = executed, f1 = cfails[1], f2 = cfails[2];
		long sel0[4][4]; memcpy(sel0, cov_plot, sizeof sel0);
		for (long s = 0; s < plotsteps && fails < maxfail; s++) {
			if ((s % 200) == 0 || resync) {
				resync = 0;
				newstate(&cur, 1, 4096);
				copyram(); setall(&cur);
			}
			step("plot step", s, 1, 1);
			if (!(st[0].vStatusReg & FLG_G))
				for (int c = 0; c < 3; c++) st[c].vStatusReg |= FLG_G;
		}
		printf("plot lockstep: %ld steps executed with all RAM compared after each, divergences asm %ld cg %ld\n",
		       executed - t0, cfails[1] - f1, cfails[2] - f2);
		f1 = cfails[1]; f2 = cfails[2];
		long ps = 0, pins = 0;
		static const uint32_t pb[] = { 10, 100, 1000, 5000 };
		for (long t = 0; t < plotsteps / 50 && fails < 2 * maxfail; t++) {
			uint32_t n = pb[rnd() & 3], r[3];
			newstate(&cur, 1, 16384);
			copyram(); setall(&cur);
			for (int c = 0; c < 3; c++) r[c] = run(c, n);
			pins += n - (st[0].vCounter + 1);
			char what[64]; snprintf(what, sizeof what, "plot session %ld (n=%u)", t, n);
			for (int c = 1; c < 3; c++) if (!cmpstate(what, c, r[0], r[c])) cmpram(what, c);
			ps++;
		}
		printf("plot sessions: %ld run (%ld GSU instructions), divergences asm %ld cg %ld\n", ps, pins, cfails[1] - f1, cfails[2] - f2);
		printf("plot/rpix executions by entry and routine (4bit/2bit/8bit/other), all modes:\n");
		static const char *en[4] = { "PLOT(04c)", "RPIX(14c)", "PLOT(24c)", "RPIX(34c)" };
		for (int a = 0; a < 4; a++)
			printf("  %s: %ld %ld %ld %ld\n", en[a], cov_plot[a][0], cov_plot[a][1], cov_plot[a][2], cov_plot[a][3]);
		printf("  by vMode 0..3 (standard routines): PLOT %ld %ld %ld %ld  RPIX %ld %ld %ld %ld\n",
		       cov_plot_mode[0][0] + cov_plot_mode[2][0], cov_plot_mode[0][1] + cov_plot_mode[2][1],
		       cov_plot_mode[0][2] + cov_plot_mode[2][2], cov_plot_mode[0][3] + cov_plot_mode[2][3],
		       cov_plot_mode[1][0] + cov_plot_mode[3][0], cov_plot_mode[1][1] + cov_plot_mode[3][1],
		       cov_plot_mode[1][2] + cov_plot_mode[3][2], cov_plot_mode[1][3] + cov_plot_mode[3][3]);
		(void)sel0;
	}

	/* (ii) budgeted sessions */
	static const uint32_t budgets[] = { 1, 2, 3, 7, 100, 0xffffffffu };
	long sess = 0, skipped = 0, stops = 0, totins = 0;
	stopw = 25;
	lf1 = cfails[1]; lf2 = cfails[2];
	for (long t = 0; t < sessions && fails < 2 * maxfail; t++) {
		uint32_t n = budgets[rnd() % 6], r[3];
		newstate(&cur, 0, 2048);
		copyram();
		if (n == 0xffffffffu) {     /* only programs the reference shows to stop */
			uint8_t *save = malloc(RAMSZ + SLACK);
			memcpy(save, ram[0], RAMSZ + SLACK);
			setall(&cur);
			run(0, 300000);
			int stopped = !(st[0].vStatusReg & FLG_G);
			memcpy(ram[0], save, RAMSZ + SLACK);
			free(save);
			if (!stopped) { skipped++; continue; }
			copyram();
		}
		setall(&cur);
		for (int c = 0; c < 3; c++) r[c] = run(c, n);
		if (!(st[0].vStatusReg & FLG_G)) stops++;
		totins += (n == 0xffffffffu) ? 0 : (long)(n - (st[0].vCounter + 1));
		char what[64]; snprintf(what, sizeof what, "session %ld (n=%u)", t, n);
		for (int c = 1; c < 3; c++) {
			if (cmpstate(what, c, r[0], r[c])) continue;
			if (cmpram(what, c)) continue;
			if (ramhash(0) != ramhash(c)) { printf("DIVERGE %s: RAM hash (%s)\n", what, cname[c]); fails++; cfails[c]++; }
		}
		sess++;
	}
	if (sessions)
		printf("sessions: %ld run (%ld ended in STOP, %ld unbounded skipped as non-stopping), divergences asm %ld cg %ld\n",
		       sess, stops, skipped, cfails[1] - lf1, cfails[2] - lf2);
	printf("odd plot tables installed: %ld; odd screen bases: %ld setups, %ld PLOT steps on them\n", odd_tables, odd_bases, odd_base_plots);
	printf("vCarry invariant (0/1 after every reference step): %ld violations\n", carry_bad);
	printf("%s\n", fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}

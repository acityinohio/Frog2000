/* Origin: written for the stage-2 review (review-correctness/rc.c); adopted into the regression
 * suite unchanged except for this note.  Build: harness/build.sh GENDIR OUT rc [torture]. */
/* rc.c -- independent adversarial correctness harness for the generated GSU cores
 * (gsu_run = asm, gsu_run_cg = C twin) against Snes9x 2005's pristine fx_run.
 *
 * Differs from harness/main.c on purpose:
 *  - different RNG (PCG32) and different state distributions, incl. Snes9x-
 *    realistic session-start states (16-bit registers, flags materialised from
 *    SFR, POR = 0 after STOP, vPipe = 1, Sreg/Dreg persisted);
 *  - structured programs: prefix chains (ALT/FROM/TO/WITH incl. R14/R15) in front
 *    of complete instructions with correct operand lengths, small loops;
 *  - self-modifying code: program in a GSU RAM bank, STW/STB/SBK/SM/SMS aimed at
 *    the bytes around R15, inside LOOPs;
 *  - Star Fox-like PLOT span loops in every depth/height/POR;
 *  - random 32-bit budgets (incl. 0x7fffffff, 0x80000000, 0xfffffffe, ~0);
 *  - chained sessions through a copy of FxEmulate (register-space round trip,
 *    fx_readRegisterSpaceForUse patching the plot entries, screen pointers),
 *    comparing GSU state, all RAM and the 0x300-byte register space;
 *  - directed edge-case programs.
 * On a mismatch it bisects the budget n to find the first divergent instruction.
 *
 *   rc --seed S [--struct N] [--smc N] [--plot N] [--chain N] [--directed] [--maxfail K]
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
static const char *const cname[3] = { "ref", "asm", "cg" };
static runfn core[3] = { fx_run, gsu_run, gsu_run_cg };

#define NRAMB 2
#define NROMB 4
#define RAMSZ (NRAMB * 0x10000)
#define SLACK (0x10000)
#define CAP 400000u
static uint8_t regs[3][0x300];
static uint8_t *rom;
static uint32_t romsz;
static uint8_t *ram[3], *ramsave, *regsave;
static FxRegs_s st[3], st0;
static long fails, cfails[3], maxfail = 6, checks;

static uint64_t pcg = 0x853c49e6748fea9bULL;
static uint32_t rnd(void)
{
	uint64_t o = pcg;
	pcg = o * 6364136223846793005ULL + 1442695040888963407ULL;
	uint32_t xs = (uint32_t)(((o >> 18) ^ o) >> 27), r = (uint32_t)(o >> 59);
	return (xs >> r) | (xs << ((32 - r) & 31));
}

/* ------------------------------------------------------------------ state plumbing */
static uint8_t *rb1(uint8_t *p, uint8_t *from, uint8_t *to)
{
	if (p >= from && p < from + RAMSZ + SLACK) return p - from + to;
	return p;
}
static void rebase(FxRegs_s *s, int fc, int tc)
{
	uint8_t *from = ram[fc], *to = ram[tc];
	s->pvRam = rb1(s->pvRam, from, to);
	s->pvScreenBase = rb1(s->pvScreenBase, from, to);
	for (int i = 0; i < 32; i++) s->apvScreen[i] = rb1(s->apvScreen[i], from, to);
	s->pvRamBank = rb1(s->pvRamBank, from, to);
	s->pvRomBank = rb1(s->pvRomBank, from, to);
	s->pvPrgBank = rb1(s->pvPrgBank, from, to);
	for (int i = 0; i < 4; i++) s->apvRamBank[i] = rb1(s->apvRamBank[i], from, to);
	for (int i = 0; i < 256; i++) s->apvRomBank[i] = rb1(s->apvRomBank[i], from, to);
	if (s->pvRegisters == regs[fc]) s->pvRegisters = regs[tc];
}
static void setall(const FxRegs_s *s)
{
	st[0] = *s;
	for (int c = 1; c < 3; c++) { st[c] = *s; rebase(&st[c], 0, c); }
}
static void copyram(void)
{
	for (int c = 1; c < 3; c++) { memcpy(ram[c], ram[0], RAMSZ + SLACK); memcpy(regs[c], regs[0], 0x300); }
}
static void savestart(void) { memcpy(ramsave, ram[0], RAMSZ + SLACK); memcpy(regsave, regs[0], 0x300); }
static void loadstart(void)
{
	for (int c = 0; c < 3; c++) { memcpy(ram[c], ramsave, RAMSZ + SLACK); memcpy(regs[c], regsave, 0x300); }
}
static uint32_t __attribute__((unused)) matsfr(const FxRegs_s *s)
{
	uint32_t v = s->vStatusReg & ~(FLG_Z | FLG_S | FLG_OV | FLG_CY);
	if ((uint16_t)s->vZero == 0) v |= FLG_Z;
	if (s->vSign & 0x8000) v |= FLG_S;
	if (s->vOverflow >= 0x8000 || s->vOverflow < -0x8000) v |= FLG_OV;
	if (s->vCarry) v |= FLG_CY;
	return v;
}
/* first differing field description, or NULL */
static const char *diffstate(int c, uint32_t ra, uint32_t rb, char *buf, size_t n)
{
	FxRegs_s a = st[0], b = st[c];
	rebase(&b, c, 0);
	memset((uint8_t *)&a + 106, 0, 2); memset((uint8_t *)&b + 106, 0, 2);
	memset((uint8_t *)&a + offsetof(FxRegs_s, bCacheActive) + 1, 0, 3);
	memset((uint8_t *)&b + offsetof(FxRegs_s, bCacheActive) + 1, 0, 3);
	if (ra != rb) { snprintf(buf, n, "return %u vs %u", ra, rb); return buf; }
	if (!memcmp(&a, &b, sizeof a)) {
		if (memcmp(regs[0], regs[c], 0x300)) {
			for (int i = 0; i < 0x300; i++)
				if (regs[0][i] != regs[c][i]) { snprintf(buf, n, "regspace[%03x] %02x vs %02x", i, regs[0][i], regs[c][i]); return buf; }
		}
		for (uint32_t i = 0; i < RAMSZ + SLACK; i++)
			if (ram[0][i] != ram[c][i]) { snprintf(buf, n, "RAM[%05x] %02x vs %02x", i, ram[0][i], ram[c][i]); return buf; }
		return NULL;
	}
	for (int i = 0; i < 16; i++)
		if (a.avReg[i] != b.avReg[i]) { snprintf(buf, n, "R%d %08x vs %08x", i, a.avReg[i], b.avReg[i]); return buf; }
#define F(x) if ((uint32_t)a.x != (uint32_t)b.x) { snprintf(buf, n, #x " %08x vs %08x", (uint32_t)a.x, (uint32_t)b.x); return buf; }
	F(vStatusReg) F(vSign) F(vZero) F(vCarry) F(vOverflow) F(vPipe) F(vRomBuffer) F(vCounter) F(vInstCount)
	F(vPrgBankReg) F(vRomBankReg) F(vRamBankReg) F(vCacheBaseReg) F(bCacheActive) F(vLastRamAdr)
	F(vColorReg) F(vPlotOptionReg) F(vScreenHeight) F(vPrevMode) F(vPrevScreenHeight) F(vSCBRDirty)
#undef F
	if (a.pvSreg != b.pvSreg) { snprintf(buf, n, "Sreg R%d vs R%d", (int)(a.pvSreg - GSU.avReg), (int)(b.pvSreg - GSU.avReg)); return buf; }
	if (a.pvDreg != b.pvDreg) { snprintf(buf, n, "Dreg R%d vs R%d", (int)(a.pvDreg - GSU.avReg), (int)(b.pvDreg - GSU.avReg)); return buf; }
	snprintf(buf, n, "other FxRegs_s bytes (pointers/screen tables)");
	return buf;
}
/* fx_run's loop with an instruction counter: only used to count, never as the reference */
static unsigned long long counted;
static uint32_t count_run(const FxRegs_s *s, uint32_t n)
{
	unsigned long long k = 0;
	loadstart(); setall(s);
	GSU = st[0];
	GSU.vCounter = n;
	READR14;
	while (TF(G) && (GSU.vCounter-- > 0)) { FX_STEP; k++; }
	counted += k;
	return (uint32_t)k;
}
static uint32_t run1(int c, uint32_t n)
{
	GSU = st[c];
	uint32_t r = core[c](n);
	st[c] = GSU;
	return r;
}

/* ------------------------------------------------------------------ FxEmulate copy (fxemu.c) */
static void readRegisterSpaceForUse(void)
{
	static const uint32_t avHeight[] = { 128, 160, 192, 256 };
	static const uint32_t avMult[] = { 16, 32, 32, 64 };
	int32_t i;
	uint8_t *p = GSU.pvRegisters;
	for (i = 0; i < 15; i++, p += 2) GSU.avReg[i] = (uint32_t)(p[0] | (p[1] << 8));
	p = GSU.pvRegisters;
	GSU.vStatusReg = (uint32_t)(p[GSU_SFR] | (p[GSU_SFR + 1] << 8));
	GSU.vPrgBankReg = (uint32_t)p[GSU_PBR];
	GSU.vRomBankReg = (uint32_t)p[GSU_ROMBR];
	GSU.vRamBankReg = ((uint32_t)p[GSU_RAMBR]) & (FX_RAM_BANKS - 1);
	GSU.vCacheBaseReg = (uint32_t)(p[GSU_CBR] | (p[GSU_CBR + 1] << 8));
	GSU.vZero = !(GSU.vStatusReg & FLG_Z);
	GSU.vSign = (GSU.vStatusReg & FLG_S) << 12;
	GSU.vOverflow = (GSU.vStatusReg & FLG_OV) << 16;
	GSU.vCarry = (GSU.vStatusReg & FLG_CY) >> 2;
	GSU.pvRamBank = GSU.apvRamBank[GSU.vRamBankReg & 0x3];
	GSU.pvRomBank = GSU.apvRomBank[GSU.vRomBankReg];
	GSU.pvPrgBank = GSU.apvRomBank[GSU.vPrgBankReg];
	GSU.pvScreenBase = &GSU.pvRam[USEX8(p[GSU_SCBR]) << 10];
	i = (int32_t)(!!(p[GSU_SCMR] & 0x04));
	i |= ((int32_t)(!!(p[GSU_SCMR] & 0x20))) << 1;
	GSU.vScreenHeight = GSU.vScreenRealHeight = avHeight[i];
	GSU.vMode = p[GSU_SCMR] & 0x03;
	if (i == 3) GSU.vScreenSize = 32768;
	else GSU.vScreenSize = GSU.vScreenHeight * 4 * avMult[GSU.vMode];
	if (GSU.vPlotOptionReg & 0x10) GSU.vScreenHeight = 256;
	if (GSU.pvScreenBase + GSU.vScreenSize > GSU.pvRam + (GSU.nRamBanks * 65536))
		GSU.pvScreenBase = GSU.pvRam + (GSU.nRamBanks * 65536) - GSU.vScreenSize;
	GSU.pfPlot = fx_apfPlotTable[GSU.vMode];
	GSU.pfRpix = fx_apfPlotTable[GSU.vMode + 5];
	fx_apfOpcodeTable[0x04c] = GSU.pfPlot;
	fx_apfOpcodeTable[0x14c] = GSU.pfRpix;
	fx_apfOpcodeTable[0x24c] = GSU.pfPlot;
	fx_apfOpcodeTable[0x34c] = GSU.pfRpix;
	if (GSU.vMode != GSU.vPrevMode || GSU.vPrevScreenHeight != GSU.vScreenHeight || GSU.vSCBRDirty)
		fx_computeScreenPointers();
}
static void writeRegisterSpaceAfterUse(void)
{
	uint8_t *p = GSU.pvRegisters;
	for (int i = 0; i < 15; i++, p += 2) { p[0] = (uint8_t)GSU.avReg[i]; p[1] = (uint8_t)(GSU.avReg[i] >> 8); }
	if (USEX16(GSU.vZero) == 0) GSU.vStatusReg |= FLG_Z; else GSU.vStatusReg &= ~FLG_Z;
	if (GSU.vSign & 0x8000) GSU.vStatusReg |= FLG_S; else GSU.vStatusReg &= ~FLG_S;
	if (GSU.vOverflow >= 0x8000 || GSU.vOverflow < -0x8000) GSU.vStatusReg |= FLG_OV; else GSU.vStatusReg &= ~FLG_OV;
	if (GSU.vCarry) GSU.vStatusReg |= FLG_CY; else GSU.vStatusReg &= ~FLG_CY;
	p = GSU.pvRegisters;
	p[GSU_SFR] = (uint8_t)GSU.vStatusReg; p[GSU_SFR + 1] = (uint8_t)(GSU.vStatusReg >> 8);
	p[GSU_PBR] = (uint8_t)GSU.vPrgBankReg;
	p[GSU_ROMBR] = (uint8_t)GSU.vRomBankReg;
	p[GSU_RAMBR] = (uint8_t)GSU.vRamBankReg;
	p[GSU_CBR] = (uint8_t)GSU.vCacheBaseReg; p[GSU_CBR + 1] = (uint8_t)(GSU.vCacheBaseReg >> 8);
}
/* FxEmulate without fx_checkStartAddress (the caller only starts valid sessions) */
static uint32_t fxemulate(int c, uint32_t n)
{
	GSU = st[c];
	GSU.avReg[15] = (uint32_t)(GSU.pvRegisters[30] | (GSU.pvRegisters[31] << 8));
	readRegisterSpaceForUse();
	GSU.vStatusReg &= ~FLG_IRQ;
	uint32_t r = core[c](n);
	GSU.pvRegisters[30] = (uint8_t)GSU.avReg[15]; GSU.pvRegisters[31] = (uint8_t)(GSU.avReg[15] >> 8);
	writeRegisterSpaceAfterUse();
	st[c] = GSU;
	return r;
}

/* ------------------------------------------------------------------ program generators */
static void put(uint8_t *bank, uint32_t *pc, uint8_t b) { bank[*pc & 0xffff] = b; (*pc)++; }
static uint32_t pickreg(void)
{
	uint32_t r = rnd() % 22;
	static const uint8_t extra[] = { 14, 15, 14, 15, 4, 6 };
	return r < 16 ? r : extra[r - 16];
}
static const uint8_t hot[] = { 0x4c, 0x4e, 0xdf, 0xef, 0x9f, 0x96, 0x70, 0x3c, 0x02, 0x98, 0x9d, 0x90, 0x91, 0x94,
	0x95, 0x97, 0x04, 0x03, 0x4d, 0x4f, 0x9e, 0xc0, 0x01, 0x8f, 0x80, 0x6f, 0x60, 0x5f, 0x50, 0x7f, 0xcf, 0xd0, 0xee, 0xde };
static int isprefix(uint8_t op) { return (op >= 0x10 && op <= 0x2f) || (op >= 0x3d && op <= 0x3f) || (op >= 0xb0 && op <= 0xbf); }
static void gen_op(uint8_t *bank, uint32_t *pc, int allowstop)
{
	uint8_t op;
	if (rnd() % 3 == 0) op = hot[rnd() % sizeof hot];
	else do op = (uint8_t)rnd(); while (isprefix(op) || (op == 0 && !allowstop));
	put(bank, pc, op);
	if (op >= 0x05 && op <= 0x0f) put(bank, pc, (rnd() & 3) ? (uint8_t)(rnd() % 20 - 4) : (uint8_t)rnd());
	else if (op >= 0xa0 && op <= 0xaf) put(bank, pc, (uint8_t)rnd());
	else if (op >= 0xf0) { put(bank, pc, (uint8_t)rnd()); put(bank, pc, (uint8_t)((rnd() & 1) ? rnd() : 0xff)); }
}
static void gen_prefixes(uint8_t *bank, uint32_t *pc)
{
	int k = 1 + rnd() % 3;
	for (int i = 0; i < k; i++) {
		uint32_t r = rnd() % 100;
		if (r < 30) put(bank, pc, 0x3d + rnd() % 3);
		else if (r < 55) put(bank, pc, 0xb0 | pickreg());
		else if (r < 80) put(bank, pc, 0x10 | pickreg());
		else put(bank, pc, 0x20 | pickreg());
	}
}
/* structured program: prefix chains + complete instructions + small loops */
static void gen_struct(uint8_t *bank, uint32_t pc, int len, int stopp)
{
	uint32_t end = pc + len;
	while (pc < end) {
		uint32_t r = rnd() % 100;
		if (r < 35) { gen_prefixes(bank, &pc); gen_op(bank, &pc, 0); }
		else if (r < 90) gen_op(bank, &pc, 0);
		else if (r < 96) {                       /* IBT R12,#k ; IWT R13,#head ; body ; LOOP */
			put(bank, &pc, 0xac); put(bank, &pc, (uint8_t)(1 + rnd() % 5));
			uint32_t head = pc + 3;
			put(bank, &pc, 0xfd); put(bank, &pc, (uint8_t)head); put(bank, &pc, (uint8_t)(head >> 8));
			int b = 1 + rnd() % 4;
			for (int i = 0; i < b; i++) { if (rnd() & 1) gen_prefixes(bank, &pc); gen_op(bank, &pc, 0); }
			put(bank, &pc, 0x3c);
		} else if ((int)r < 96 + stopp) put(bank, &pc, 0x00);
		else gen_op(bank, &pc, 0);
	}
	put(bank, &pc, 0x00); put(bank, &pc, 0x01);
}
/* self-modifying code: stores aimed at the bytes around R15 (program runs from GSU RAM) */
static uint8_t opbyte(void)
{
	static const uint8_t ok[] = { 0x01, 0x00, 0xd0, 0xd1, 0xe0, 0x4f, 0x03, 0x4c, 0x3d, 0x3e, 0x21, 0x13, 0xb2, 0x05, 0x50, 0x9f, 0xff, 0x7f };
	return (rnd() & 3) ? ok[rnd() % sizeof ok] : (uint8_t)rnd();
}
static void gen_smc(uint8_t *bank, uint32_t pc, int len)
{
	uint32_t end = pc + len;
	while (pc < end) {
		uint32_t r = rnd() % 100;
		int d = (int)(rnd() % 7) - 2;
		if (r < 20) {             /* IWT R3,#T ; IWT R0,#v ; [ALT1] STW/STB (R3)  -- T near the store */
			uint32_t at = pc + 6;  /* address of the STW/STB opcode if no ALT1 */
			int alt = rnd() & 1;
			if (alt) at++;
			uint32_t t = at + 1 + d;
			put(bank, &pc, 0xf3); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
			put(bank, &pc, 0xf0); put(bank, &pc, opbyte()); put(bank, &pc, opbyte());
			if (alt) put(bank, &pc, 0x3d);
			put(bank, &pc, 0x33);
		} else if (r < 40) {      /* IWT R0,#v ; ALT2 ; SM (T),R0 */
			put(bank, &pc, 0xf0); put(bank, &pc, opbyte()); put(bank, &pc, opbyte());
			put(bank, &pc, 0x3e);
			uint32_t at = pc, t = at + 3 + d;
			put(bank, &pc, 0xf0); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
		} else if (r < 52) {      /* IWT R0,#v ; ALT2 ; SMS (yy),R0  -- only reaches code below 0x200 */
			put(bank, &pc, 0xf0); put(bank, &pc, opbyte()); put(bank, &pc, opbyte());
			put(bank, &pc, 0x3e);
			uint32_t at = pc, t = (at + 2 + d) & 0xffff;
			put(bank, &pc, 0xa0); put(bank, &pc, (uint8_t)((t < 0x200 ? t : rnd()) >> 1));
		} else if (r < 62) {      /* IWT R3,#T ; LDW (R3) ; IWT R0,#v ; SBK */
			uint32_t at = pc + 7, t = at + 1 + d;
			put(bank, &pc, 0xf3); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
			put(bank, &pc, 0x43);
			put(bank, &pc, 0xf0); put(bank, &pc, opbyte()); put(bank, &pc, opbyte());
			put(bank, &pc, 0x90);
		} else if (r < 72) {      /* loop whose body rewrites its own next iteration */
			put(bank, &pc, 0xac); put(bank, &pc, (uint8_t)(2 + rnd() % 3));
			uint32_t head = pc + 3;
			put(bank, &pc, 0xfd); put(bank, &pc, (uint8_t)head); put(bank, &pc, (uint8_t)(head >> 8));
			put(bank, &pc, 0xd0);                      /* INC R0 */
			put(bank, &pc, 0x3e);
			uint32_t t = pc + 3 + (rnd() & 1);          /* the byte after SM, or the LOOP */
			put(bank, &pc, 0xf0); put(bank, &pc, (uint8_t)t); put(bank, &pc, (uint8_t)(t >> 8));
			put(bank, &pc, 0x01); put(bank, &pc, 0x3c);
		} else if (r < 80) { if (rnd() & 1) gen_prefixes(bank, &pc); gen_op(bank, &pc, 0); }
		else if (r < 84) put(bank, &pc, 0x00);
		else put(bank, &pc, 0x01);
	}
	put(bank, &pc, 0x00); put(bank, &pc, 0x01);
}
/* Star Fox-like span fills */
static void gen_plotloop(uint8_t *bank, uint32_t pc, int nspans)
{
	for (int s = 0; s < nspans; s++) {
		if (rnd() % 3 == 0) { put(bank, &pc, 0xf0); put(bank, &pc, (uint8_t)rnd()); put(bank, &pc, (uint8_t)((rnd() & 1) ? 0 : rnd()));
			put(bank, &pc, 0x3d); put(bank, &pc, 0x4e); }                      /* CMODE */
		put(bank, &pc, 0xf0); put(bank, &pc, (uint8_t)rnd()); put(bank, &pc, 0);
		put(bank, &pc, 0x4e);                                                 /* COLOR */
		put(bank, &pc, 0xa1); put(bank, &pc, (uint8_t)rnd());                 /* IBT R1 */
		put(bank, &pc, 0xa2); put(bank, &pc, (uint8_t)rnd());                 /* IBT R2 */
		if (rnd() & 1) { put(bank, &pc, 0xf1); put(bank, &pc, (uint8_t)rnd()); put(bank, &pc, (uint8_t)(rnd() & 1)); } /* IWT R1 */
		put(bank, &pc, 0xfc); put(bank, &pc, (uint8_t)(1 + rnd() % 40)); put(bank, &pc, 0);  /* IWT R12 */
		uint32_t head = pc + 3;
		put(bank, &pc, 0xfd); put(bank, &pc, (uint8_t)head); put(bank, &pc, (uint8_t)(head >> 8));
		uint32_t r = rnd() % 8;
		if (r == 0) put(bank, &pc, 0xdf);                                     /* GETC */
		if (r == 1) { put(bank, &pc, 0x3d); put(bank, &pc, 0x4c); }           /* RPIX */
		if (r == 2) put(bank, &pc, 0xd2);                                     /* INC R2 */
		if (r == 3) { put(bank, &pc, 0x3e); put(bank, &pc, 0x4c); }           /* ALT2 PLOT */
		if (r == 4) { put(bank, &pc, 0x10 | pickreg()); put(bank, &pc, 0x4c); } /* TO Rn ; PLOT */
		put(bank, &pc, 0x4c);
		if (r == 5) { put(bank, &pc, 0x3f); put(bank, &pc, 0x4c); }           /* ALT3 RPIX */
		put(bank, &pc, 0x3c);
		put(bank, &pc, 0x01);
	}
	put(bank, &pc, 0x00); put(bank, &pc, 0x01);
}

/* ------------------------------------------------------------------ states */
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
	fx_computeScreenPointers();
	*s = GSU;
}
static uint32_t r16(void)
{
	static const uint16_t sp[] = { 0, 1, 0xffff, 0x8000, 0x7fff, 0xfffe, 0x00ff, 0xff00, 0x0080, 0x007f };
	return (rnd() & 3) ? rnd() & 0xffff : sp[rnd() % 10];
}
/* the state FxEmulate hands to fx_run: 16-bit registers, flags from SFR */
static void realistic_state(FxRegs_s *s, int smc)
{
	*s = st0;
	for (int i = 0; i < 16; i++) s->avReg[i] = r16();
	uint32_t sfr = (rnd() & 0x001e) | FLG_G;
	if ((rnd() & 3) == 0) sfr |= rnd() & 0x1300;            /* persisted prefix after a budget exit */
	s->vStatusReg = sfr;
	s->vZero = !(sfr & FLG_Z); s->vSign = (sfr & FLG_S) << 12; s->vOverflow = (sfr & FLG_OV) << 16; s->vCarry = (sfr & FLG_CY) >> 2;
	if ((rnd() & 3) == 0) { s->pvSreg = &GSU.avReg[pickreg()]; s->pvDreg = &GSU.avReg[pickreg()]; }
	else s->pvSreg = s->pvDreg = &GSU.avReg[0];
	s->vPipe = (rnd() & 3) ? 0x01 : (uint8_t)rnd();
	s->vRomBuffer = (uint8_t)rnd();
	if (smc) s->vPrgBankReg = 0x70 + (rnd() & 1);
	else switch (rnd() % 3) {
		case 0: s->vPrgBankReg = rnd() & 0x3f; break;
		case 1: s->vPrgBankReg = 0x40 + (rnd() & 0x3f); break;
		default: s->vPrgBankReg = 0x70 + (rnd() & 1); break;
	}
	s->vRomBankReg = rnd() & 0x7f;
	s->vRamBankReg = smc ? (s->vPrgBankReg & 1) : (rnd() & 3);
	s->pvPrgBank = s->apvRomBank[s->vPrgBankReg];
	s->pvRomBank = s->apvRomBank[s->vRomBankReg];
	s->pvRamBank = s->apvRamBank[s->vRamBankReg];
	s->vCacheBaseReg = rnd() & 0xfff0;
	s->bCacheActive = rnd() & 1;
	s->vLastRamAdr = rnd() & 0xffff;
	s->vColorReg = rnd() & 0xff;
	s->vPlotOptionReg = (rnd() & 1) ? 0 : (rnd() & 1) ? (rnd() & 0x1f) : r16();
	s->vInstCount = (rnd() & 3) ? 0 : rnd();
	regs[0][GSU_CFGR] = (uint8_t)rnd();
	plotsetup(s);
	if ((rnd() & 7) == 0) {   /* screen over the program (SMC + PLOT) */
		GSU = *s;
		GSU.pvScreenBase = s->pvPrgBank + ((s->avReg[15] & 0xfc00));
		if (GSU.pvScreenBase + 0x10000 > GSU.pvRam + RAMSZ + SLACK) GSU.pvScreenBase = GSU.pvRam;
		if (GSU.pvScreenBase < GSU.pvRam || GSU.pvScreenBase >= GSU.pvRam + RAMSZ) GSU.pvScreenBase = GSU.pvRam;
		fx_computeScreenPointers();
		*s = GSU;
	}
}
static void fill_banks(void)
{
	for (uint32_t b = 0; b < romsz; b += 0x10000) gen_struct(rom + b, 0, 0xfff0, 2);
	for (uint32_t b = 0; b < RAMSZ + SLACK; b += 0x10000) gen_struct(ram[0] + b, 0, 0xfff0, 2);
}

/* ------------------------------------------------------------------ check one start state */
static const char *curtag;
static long curidx;
static void report_first_divergence(const FxRegs_s *s, uint32_t nmax, int c)
{
	/* bisect over n: smallest budget whose result differs (cores restart from s each probe) */
	uint32_t lo = 0, hi = nmax;
	char buf[160];
	while (hi - lo > 1) {
		uint32_t mid = lo + (hi - lo) / 2, ra, rb;
		loadstart(); setall(s);
		ra = run1(0, mid); rb = run1(c, mid);
		if (diffstate(c, ra, rb, buf, sizeof buf)) hi = mid; else lo = mid;
	}
	loadstart(); setall(s);
	run1(0, lo);
	const FxRegs_s *p = &st[0];
	uint32_t alt = (p->vStatusReg >> 8) & 3, b = (p->vStatusReg >> 12) & 1;
	printf("   first divergent budget n=%u: instruction #%u op=%02x alt=%u B=%u sreg=R%d dreg=R%d at %02x:%04x (R15 after fetch)\n",
	       hi, hi, p->vPipe, alt, b, (int)(p->pvSreg - GSU.avReg), (int)(p->pvDreg - GSU.avReg), p->vPrgBankReg, p->avReg[15] & 0xffff);
	loadstart(); setall(s);
	uint32_t ra = run1(0, hi), rb = run1(c, hi);
	printf("   at n=%u: %s\n", hi, diffstate(c, ra, rb, buf, sizeof buf) ? buf : "(no diff?)");
}
/* run all cores from s with budget n (RAM/regspace from the saved start image), compare */
static int check(const FxRegs_s *s, uint32_t n)
{
	uint32_t r[3];
	char buf[160];
	int bad = 0;
	loadstart(); setall(s);
	for (int c = 0; c < 3; c++) r[c] = run1(c, n);
	checks++;
	char dbuf[3][160]; int dc[3] = { 0, 0, 0 };
	for (int c = 1; c < 3; c++) if (diffstate(c, r[0], r[c], dbuf[c], sizeof dbuf[c])) dc[c] = 1;
	for (int c = 1; c < 3; c++) {
		if (!dc[c]) continue;
		bad = 1; fails++; cfails[c]++;
		printf("MISMATCH %s %ld (%s, n=%u): %s\n", curtag, curidx, cname[c], n, dbuf[c]);
		uint32_t nm = n;
		if (n > CAP) {    /* budget just past the reference's STOP */
			loadstart(); setall(s); run1(0, CAP);
			nm = (st[0].vStatusReg & FLG_G) ? CAP : CAP - st[0].vCounter + 1;
		}
		report_first_divergence(s, nm, c);
	}
	(void)buf;
	return bad;
}
static uint32_t pick_budget(const FxRegs_s *s)
{
	static const uint32_t big[] = { 0x7fffffffu, 0x80000000u, 0xfffffffeu, 0xffffffffu, 0x10000u, 0xffffffffu };
	uint32_t r = rnd() % 10;
	if (r < 3) return 1 + rnd() % 64;
	if (r < 5) return 64 + rnd() % 4000;
	/* large: only for programs the reference stops within CAP */
	loadstart(); setall(s);
	run1(0, CAP);
	if (st[0].vStatusReg & FLG_G) return CAP;
	return big[rnd() % 6];
}

static void drive(const char *tag, long nprog, int kind)
{
	long f0 = fails;
	unsigned long long ins = 0;
	curtag = tag;
	for (long t = 0; t < nprog && fails < maxfail; t++) {
		FxRegs_s s;
		curidx = t;
		if ((t & 255) == 0) fill_banks();
		realistic_state(&s, kind == 1);
		if (kind != 1 && (rnd() & 3) == 0) {   /* harness-style 32-bit values */
			for (int i = 0; i < 16; i++) if (rnd() & 1) s.avReg[i] = rnd();
			s.vSign = rnd(); s.vZero = (rnd() & 1) ? rnd() : rnd() & 0x10000; s.vOverflow = (int32_t)rnd();
		}
		if (kind == 0) gen_struct(s.pvPrgBank, s.avReg[15], 256 + rnd() % 768, 1);
		else if (kind == 1) {
			s.avReg[15] = (rnd() & 1) ? rnd() % 0x180 : r16() & 0xfff0;
			gen_smc(s.pvPrgBank, s.avReg[15], 128 + rnd() % 384);
		} else gen_plotloop(s.pvPrgBank, s.avReg[15], 1 + rnd() % 12);
		savestart();
		uint32_t n = pick_budget(&s);
		ins += count_run(&s, n);
		check(&s, n);
		if ((rnd() & 3) == 0) check(&s, 1 + rnd() % 300);   /* a second, short budget on the same start */
	}
	printf("%s: %ld programs, ~%llu GSU instructions in the first checks, mismatches %ld\n", tag, nprog, ins, fails - f0);
}

/* chained sessions through FxEmulate, Snes9x style: SNES side writes R15/SCMR/SCBR/RAMBR/POR-free state */
static void chain(long nsess)
{
	long f0 = fails;
	unsigned long long ins = 0;
	char buf[160];
	curtag = "chain";
	fill_banks();
	FxRegs_s s = st0;
	s.pvRegisters = regs[0];
	memset(regs[0], 0, 0x300);
	setall(&s); copyram();
	for (long t = 0; t < nsess && fails < maxfail; t++) {
		/* SNES writes: start PC, bank, SCMR (RON|RAN + mode/height), SCBR, RAMBR, CFGR, some registers */
		uint8_t pbr = (rnd() % 3 == 0) ? 0x70 + (rnd() & 1) : rnd() & 0x5f;
		uint16_t pc = (uint16_t)(rnd() & 0xfff0);
		uint8_t scmr = 0x18 | (rnd() & 0x03) | (rnd() & 0x24), scbr = (uint8_t)rnd(), rambr = rnd() & 1, cfgr = (uint8_t)rnd();
		uint16_t r[15]; int setr = rnd() & 1;
		for (int i = 0; i < 15; i++) r[i] = (uint16_t)r16();
		int budget = (rnd() & 3) == 0 ? ((rnd() & 1) ? 350 : 700) : -1;
		/* the program: fresh code at the start address in the reference image, copied to all */
		uint8_t *bank = st[0].apvRomBank[pbr];
		int kind = rnd() % 3;
		if (kind == 0) gen_struct(bank, pc, 200 + rnd() % 400, 1);
		else if (kind == 1) gen_plotloop(bank, pc, 1 + rnd() % 8);
		else gen_smc(bank, pc, 200);
		for (int c = 0; c < 3; c++) {
			uint8_t *p = regs[c];
			if (c > 0) { memcpy(ram[c], ram[0], RAMSZ + SLACK); }
			p[GSU_PBR] = pbr; p[30] = (uint8_t)pc; p[31] = (uint8_t)(pc >> 8);
			p[GSU_SCMR] = scmr; p[GSU_SCBR] = scbr; p[GSU_RAMBR] = rambr; p[GSU_CFGR] = cfgr;
			if (setr) for (int i = 0; i < 15; i++) { p[2 * i] = (uint8_t)r[i]; p[2 * i + 1] = (uint8_t)(r[i] >> 8); }
			p[GSU_SFR] |= FLG_G;
			st[c].vSCBRDirty = 1;     /* Snes9x: write to 0x3038 -> fx_dirtySCBR() */
		}
		uint32_t n = 0xffffffffu, rr[3];
		if (budget > 0) n = (uint32_t)budget;
		else {   /* only programs the reference stops: probe on a copy */
			FxRegs_s keep = st[0]; uint8_t keepr[0x300];
			memcpy(ramsave, ram[0], RAMSZ + SLACK); memcpy(keepr, regs[0], 0x300);
			fxemulate(0, CAP);
			int stopped = !(st[0].vStatusReg & FLG_G);
			memcpy(ram[0], ramsave, RAMSZ + SLACK); memcpy(regs[0], keepr, 0x300); st[0] = keep;
			if (!stopped) n = CAP;
		}
		/* keep a copy of the session start for bisecting */
		FxRegs_s start[3]; uint8_t sregs[3][0x300];
		for (int c = 0; c < 3; c++) { start[c] = st[c]; memcpy(sregs[c], regs[c], 0x300); }
		memcpy(ramsave, ram[0], RAMSZ + SLACK);
		{   /* count on a copy */
			FxRegs_s keep = st[0]; uint8_t keepr[0x300]; memcpy(keepr, regs[0], 0x300);
			runfn r0 = core[0]; static unsigned long long k; k = 0;
			GSU = st[0]; GSU.avReg[15] = (uint32_t)(GSU.pvRegisters[30] | (GSU.pvRegisters[31] << 8));
			readRegisterSpaceForUse(); GSU.vStatusReg &= ~FLG_IRQ; GSU.vCounter = n; READR14;
			while (TF(G) && (GSU.vCounter-- > 0)) { FX_STEP; k++; }
			ins += k; (void)r0;
			memcpy(ram[0], ramsave, RAMSZ + SLACK); memcpy(regs[0], keepr, 0x300); st[0] = keep;
		}
		for (int c = 0; c < 3; c++) rr[c] = fxemulate(c, n);
		checks++;
		for (int c = 1; c < 3; c++) {
			const char *d = diffstate(c, rr[0], rr[c], buf, sizeof buf);
			if (!d) continue;
			fails++; cfails[c]++;
			printf("MISMATCH chain session %ld (%s, n=%u, pbr=%02x pc=%04x scmr=%02x): %s\n", t, cname[c], n, pbr, pc, scmr, d);
			/* resync everything to the reference */
			for (int k = 1; k < 3; k++) { st[k] = st[0]; rebase(&st[k], 0, k); memcpy(ram[k], ram[0], RAMSZ + SLACK); memcpy(regs[k], regs[0], 0x300); }
			break;
		}
		(void)start; (void)sregs;
		/* GSU stopped or ran out: SNES side clears G for the next session if still set */
		for (int c = 0; c < 3; c++) if (rnd() & 1) regs[c][GSU_SFR] &= ~FLG_G;
	}
	printf("chain: %ld FxEmulate sessions, ~%llu GSU instructions, mismatches %ld\n", nsess, ins, fails - f0);
}

/* ------------------------------------------------------------------ directed edge cases */
struct dcase { const char *name; const char *code; void (*setup)(FxRegs_s *); uint32_t n; };
static void su_none(FxRegs_s *s) { (void)s; }
static void su_r0_ffff(FxRegs_s *s) { s->avReg[0] = 0xffff; }
static void su_r0_1(FxRegs_s *s) { s->avReg[0] = 1; }
static void su_r0_fffe(FxRegs_s *s) { s->avReg[0] = 0xfffe; }
static void su_carry(FxRegs_s *s) { s->vCarry = 1; s->avReg[0] = 0x8001; s->avReg[3] = 0xffff; }
static void su_mul(FxRegs_s *s) { s->avReg[0] = 0x8123; s->avReg[4] = 0x7ffe; s->avReg[6] = 0x9abc; }
static void su_ljmp(FxRegs_s *s) { s->avReg[8] = 0x1f3; s->avReg[9] = 0x8000; s->avReg[0] = 0xffff; }
static void su_bank(FxRegs_s *s) { s->avReg[3] = 0xffffffff; }
static void su_hi(FxRegs_s *s) { s->avReg[1] = 0xffff; s->avReg[0] = 0xa55a; s->avReg[15] = 0xfff0; }
static void su_romb(FxRegs_s *s) { s->vRomBuffer = 0x80; }
static void su_merge(FxRegs_s *s) { s->avReg[7] = 0xe1ff; s->avReg[8] = 0x80ff; }
static void su_r15hi(FxRegs_s *s) { s->avReg[15] = 0x1fff5; }
static void su_cfgr(FxRegs_s *s) { s->pvRegisters[GSU_CFGR] = 0x80; }
static void su_cfgr0(FxRegs_s *s) { s->pvRegisters[GSU_CFGR] = 0x00; }
static void su_instc(FxRegs_s *s) { s->vInstCount = 12345; }
static void su_wrap(FxRegs_s *s) { s->avReg[15] = 0xfffe; }
static void su_back(FxRegs_s *s) { s->avReg[15] = 0x0001; }
static void su_loop0(FxRegs_s *s) { s->avReg[12] = 0; s->avReg[13] = 0x4321; }
static void su_loop1(FxRegs_s *s) { s->avReg[12] = 0x10001; s->avReg[13] = 0x4321; }
static void su_plot(FxRegs_s *s) { s->avReg[1] = 0xfd; s->avReg[2] = 0x87; s->vColorReg = 0xa5; s->vPlotOptionReg = 0x02; }
static void su_plot8(FxRegs_s *s) { s->avReg[1] = 0x37; s->avReg[2] = 0xb1; s->vColorReg = 0xf0; s->vPlotOptionReg = 0x10;
	GSU = *s; GSU.vMode = 3; fx_apfOpcodeTable[0x04c] = fx_apfOpcodeTable[0x24c] = fx_apfPlotTable[3];
	fx_apfOpcodeTable[0x14c] = fx_apfOpcodeTable[0x34c] = fx_apfPlotTable[8]; fx_computeScreenPointers(); *s = GSU; }
static void su_por(FxRegs_s *s) { s->vPlotOptionReg = 0x0c; s->vColorReg = 0x3c; s->vRomBuffer = 0xa7; s->avReg[0] = 0x1e2; }
static void su_dregr4(FxRegs_s *s) { s->pvDreg = &GSU.avReg[4]; s->vStatusReg |= FLG_ALT1; s->avReg[0] = 0xffff; s->avReg[6] = 0x8000; }
static void su_sbk(FxRegs_s *s) { s->avReg[1] = 0x1235; s->avReg[0] = 0xbeef; }
static void su_m(FxRegs_s *s) { s->pvSreg = &GSU.avReg[15]; s->pvDreg = &GSU.avReg[14]; s->vStatusReg |= FLG_B | FLG_ALT2; }
static void su_smc(FxRegs_s *s)
{
	s->vPrgBankReg = 0x70; s->pvPrgBank = s->apvRomBank[0x70];
	s->vRamBankReg = 0; s->pvRamBank = s->apvRamBank[0];
	s->avReg[15] = 0x0101;
}
static const struct dcase dcases[] = {
	/* program in GSU RAM at 70:0100; SM/SMS/STW rewrite the byte that is already in the pipe */
	{ "smc: SM rewrites the next opcode", "f0 d0 13 3e f0 07 01 01 00", su_smc, ~0u },
	{ "smc: SMS rewrites the next opcode", "f0 d0 13 3e a0 83 01 00", su_smc, ~0u },
	{ "smc: STW (R3) rewrites the next opcode", "f3 07 01 f0 d0 13 33 01 00", su_smc, ~0u },
	{ "div2 -1", "3d 96 00", su_r0_ffff, ~0u },
	{ "div2 1", "3d 96 00", su_r0_1, ~0u },
	{ "div2 -2", "3d 96 00", su_r0_fffe, ~0u },
	{ "asr/lsr/rol/ror chain", "96 04 03 97 97 04 3d 96 00", su_carry, ~0u },
	{ "adc/sbc/cmp edges", "53 3d 53 63 3d 63 3f 63 3e 5f 3f 5f 3e 6f 00", su_carry, ~0u },
	{ "fmult/lmult Dreg=R4", "14 3d 9f 00", su_mul, ~0u },
	{ "with R4 alt1 lmult", "24 3d 9f 00", su_mul, ~0u },
	{ "from R6 to R6 fmult", "b6 16 9f 00", su_mul, ~0u },
	{ "lmult Dreg=R4 state", "9f 00", su_dregr4, ~0u },
	{ "ljmp", "b9 3d 98 00", su_ljmp, 3 },
	{ "ramb/romb hi bits", "b3 3e df b3 3f df 00", su_bank, ~0u },
	{ "lms/sms max", "3d ae ff 3e af ff 3d a4 ff 00", su_none, ~0u },
	{ "lm/sm 0xffff", "3d fe ff ff 3e ff ff ff 3d f4 ff ff 00", su_none, ~0u },
	{ "stw/ldw 0xffff + to r14", "31 1e 41 3d 31 00", su_hi, ~0u },
	{ "getbs/getbh/getbl negative", "3f ef 3d ef 3e ef ef 00", su_romb, ~0u },
	{ "merge", "70 00", su_merge, ~0u },
	{ "cache r15>0xffff", "02 00", su_r15hi, ~0u },
	{ "stop cfgr 80", "3d 21 00", su_cfgr, ~0u },
	{ "stop cfgr 00", "3f 2e 00", su_cfgr0, ~0u },
	{ "n=0", "01 01 00", su_none, 0 },
	{ "budget exit + stale vInstCount", "01 01 01 01 00", su_instc, 3 },
	{ "iwt across 0xffff", "f3 34 12 00", su_wrap, ~0u },
	{ "bra backwards past 0", "05 f0", su_back, 2 },
	{ "loop r12=0", "3c", su_loop0, 1 },
	{ "loop r12=0x10001", "3c 00", su_loop1, ~0u },
	{ "to r15 + add (alu jump)", "1f 51", su_none, 2 },
	{ "with r15 + op (M)", "2f 51 00", su_none, ~0u },
	{ "from r15 + to r14 + op (M)", "bf 1e 51 00", su_none, ~0u },
	{ "move r15", "23 1f", su_none, 2 },
	{ "moves r14", "2e b3 00", su_none, ~0u },
	{ "alt1 with r14 alt2 op", "3d 2e 3e 53 00", su_none, ~0u },
	{ "plot dither 4bit at 0xfd,0x87 x3", "4c 4c 4c 3d 4c 00", su_plot, ~0u },
	{ "plot 8bit por10", "4c 4c 3d 4c 3e 4c 3f 4c 00", su_plot8, ~0u },
	{ "cmode obj then plot", "f0 12 00 3d 4e 4c f0 00 00 3d 4e 4c 00", su_plot, ~0u },
	{ "color/getc por 0c", "4e df 3d df 00", su_por, ~0u },
	{ "ldb + sbk odd", "3d 41 90 00", su_sbk, ~0u },
	{ "link + jmp r11", "93 01 01 9b 00", su_none, ~0u },
	{ "stop in alt3+B", "3f 23 00", su_none, ~0u },
	{ "M state start, exits", "01 51 3d 51 00", su_m, 1 },
	{ "M state start, run", "01 51 3d 51 00", su_m, ~0u },
};
static void directed(void)
{
	long f0 = fails;
	curtag = "directed";
	for (size_t i = 0; i < sizeof dcases / sizeof dcases[0]; i++)
		for (int rep = 0; rep < 64 && fails < maxfail; rep++) {
			FxRegs_s s;
			curidx = (long)i * 1000 + rep;
			realistic_state(&s, 0);
			if (rep & 1) for (int k = 0; k < 16; k++) s.avReg[k] = rnd();
			s.vStatusReg = (s.vStatusReg & ~0x1300) | FLG_G;
			s.pvSreg = s.pvDreg = &GSU.avReg[0];
			s.pvRegisters = regs[0];
			s.avReg[15] = 0x1000 + (rnd() & 0x7ff);
			dcases[i].setup(&s);
			uint32_t pc = s.avReg[15] & 0xffff, a = pc - 1;
			/* pipe holds the first opcode: code starts at R15-1 */
			const char *p = dcases[i].code;
			unsigned v; int nn;
			s.vPipe = 0;
			int first = 1;
			while (sscanf(p, "%x%n", &v, &nn) == 1) {
				if (first) { s.vPipe = (uint8_t)v; first = 0; }
				s.pvPrgBank[a & 0xffff] = (uint8_t)v; a++; p += nn;
			}
			s.pvPrgBank[a & 0xffff] = 0x00;
			savestart();
			uint32_t n = dcases[i].n;
			if (n == ~0u) { loadstart(); setall(&s); run1(0, CAP); if (st[0].vStatusReg & FLG_G) n = 64; }
			if (check(&s, n)) printf("   directed case: %s\n", dcases[i].name);
		}
	printf("directed: %zu cases x 64 backgrounds, mismatches %ld\n", sizeof dcases / sizeof dcases[0], fails - f0);
}

#ifdef TORTURE
extern void (*torture_orig[1024])(void);
extern void (*torture_tramp[1024])(void);
static void torture_install(void)
{
	for (int i = 0; i < 1024; i++) {
		if ((i & 0xff) == 0x4c) continue;      /* PLOT/RPIX entries: compared by the cores' selectors */
		torture_orig[i] = fx_apfOpcodeTable[i];
		fx_apfOpcodeTable[i] = torture_tramp[i];
	}
	printf("torture: all non-PLOT opcode-table entries and fx_computeScreenPointers trash caller-saved registers\n");
}
#endif
int main(int argc, char **argv)
{
	long nstruct = 0, nsmc = 0, nplot = 0, nchain = 0;
	int dir = 0;
	uint64_t seed = 1;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--seed")) seed = strtoull(argv[++i], 0, 0);
		else if (!strcmp(argv[i], "--struct")) nstruct = atol(argv[++i]);
		else if (!strcmp(argv[i], "--smc")) nsmc = atol(argv[++i]);
		else if (!strcmp(argv[i], "--plot")) nplot = atol(argv[++i]);
		else if (!strcmp(argv[i], "--chain")) nchain = atol(argv[++i]);
		else if (!strcmp(argv[i], "--directed")) dir = 1;
		else if (!strcmp(argv[i], "--maxfail")) maxfail = atol(argv[++i]);
	}
	pcg = seed * 0x9e3779b97f4a7c15ULL + 0x1234567;
	rnd(); rnd();
	romsz = 0x200000 + NROMB * 2 * 0x10000;
	rom = malloc(romsz);
	for (int i = 0; i < 3; i++) ram[i] = calloc(RAMSZ + SLACK, 1);
	ramsave = malloc(RAMSZ + SLACK); regsave = malloc(0x300);
	FxInit_s info;
	info.pvRegisters = regs[0]; info.nRamBanks = NRAMB; info.pvRam = ram[0]; info.nRomBanks = NROMB; info.pvRom = rom;
	FxReset(&info);
	st0 = GSU;
#ifdef TORTURE
	torture_install();
#endif
	fill_banks();
	if (dir) directed();
	if (nstruct) drive("struct", nstruct, 0);
	if (nsmc) drive("smc", nsmc, 1);
	if (nplot) drive("plotloop", nplot, 2);
	if (nchain) chain(nchain);
	printf("checks %ld, mismatches asm %ld cg %ld, seed %llu: %s\n", checks, cfails[1], cfails[2],
	       (unsigned long long)seed, fails ? "FAIL" : "PASS");
	return fails ? 1 : 0;
}

/* SPDX-License-Identifier: MIT
 *
 * strict.c: a checker inside Snes9x 2005 for OUR test programs (Frog2000).
 * test/strict/strict.sh builds it in (hooks.patch) and runs it.
 *
 * An emulator forgives a program much that a Super NES does not.  This file
 * watches every access of a program and reports what the public hardware
 * descriptions forbid (Fullsnes, SNESdev and SnesLab wikis).  It changes the
 * emulation in three places only: the Super FX takes its time (strict_gsu_ops
 * instructions a line, from the line after the start, so that the main CPU
 * really runs beside it), the status of a DSP-1 says "busy" for some reads
 * after every transfer, and the SA-1 stays still while it is held in reset.
 * It also works out every instruction of the Super FX a second time by itself,
 * because the pictures of the programs are only as right as this core is.
 *
 * Names of the rules (all of them are in strict.txt): a capital letter is
 * something that a description forbids; a small letter is something that the
 * descriptions leave open, so that two correct cores may differ there; x is
 * something that is allowed but that this core itself gets wrong.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "cpuexec.h"
#include "dma.h"
#include "dsp1.h"
#include "sa1.h"
#include "fxemu.h"
#include "fxinst.h"
#include "strict.h"

extern FxRegs_s GSU;

/* --- the report ----------------------------------------------------------- */

typedef struct { const char *rule, *who, *text; uint32_t pc, addr, n; int frame, line; } hit_t;
#define NHIT 4096
static hit_t hits[NHIT];
static int nhits;

static void report_all(void)
{
   int i;
   for (i = 0; i < nhits; i++)
      fprintf(stderr, "strict\t%s\t%s\t%06x\t%06x\t%u\t%d.%d\t%s\n", hits[i].rule, hits[i].who,
              (unsigned) hits[i].pc, (unsigned) hits[i].addr, (unsigned) hits[i].n,
              hits[i].frame, hits[i].line, hits[i].text);
   fprintf(stderr, "strict\tend\t%d\n", nhits);
}

static uint32_t cpu_pc(void)  { return ICPU.ShiftedPB + (uint32_t) (CPU.PCAtOpcodeStart - CPU.PCBase); }
static uint32_t sa1_pc(void)  { return SA1.ShiftedPB + (uint32_t) (SA1.PCAtOpcodeStart - SA1.PCBase); }

static void hit(const char *rule, const char *who, uint32_t pc, uint32_t addr, const char *text)
{
   int i;
   for (i = 0; i < nhits; i++)
      if (hits[i].pc == pc && hits[i].rule == rule && hits[i].who == who && hits[i].text == text)
      {
         hits[i].n++;
         return;
      }
   if (nhits == NHIT)
      return;
   hits[nhits].rule = rule; hits[nhits].who = who; hits[nhits].text = text;
   hits[nhits].pc = pc; hits[nhits].addr = addr; hits[nhits].n = 1;
   hits[nhits].frame = (int) ICPU.Frame; hits[nhits].line = (int) CPU.V_Counter;
   nhits++;
}
#define CPUHIT(rule, a, text) hit(rule, "cpu", cpu_pc(), a, text)
#define SA1HIT(rule, a, text) hit(rule, "sa1", sa1_pc(), a, text)

/* --- what was written since power-on --------------------------------------- */

static uint8_t wram_set[0x20000];     /* a byte of work RAM: 1 = written */
static uint8_t sram_set[0x20000];     /* a byte of the cartridge's RAM: one bit per bit */
static uint8_t iram_set[0x800];
static uint8_t ppu_set[0x40];         /* $2100..$213F */
static uint8_t gsu_set[0x100];        /* $3000..$30FF, by the main CPU */

enum { IN_OTHER, IN_ROM, IN_SRAM, IN_WRAM, IN_IRAM };
static int where(const uint8_t *p, uint32_t *off)
{
   if (p >= Memory.ROM && p < Memory.ROM + MAX_ROM_SIZE)   { *off = p - Memory.ROM;  return IN_ROM; }
   if (p >= Memory.SRAM && p < Memory.SRAM + 0x20000)      { *off = p - Memory.SRAM; return IN_SRAM; }
   if (p >= Memory.RAM && p < Memory.RAM + 0x20000)        { *off = p - Memory.RAM;  return IN_WRAM; }
   if (Settings.SA1 && p >= Memory.FillRAM + 0x3000 && p < Memory.FillRAM + 0x3800)
                                                           { *off = p - Memory.FillRAM - 0x3000; return IN_IRAM; }
   return IN_OTHER;
}
static int where_addr(uint32_t a, uint32_t *off)
{
   uint8_t *m = Memory.Map[(a >> MEMMAP_SHIFT) & MEMMAP_MASK];
   if (m >= (uint8_t *) MAP_LAST)
      return where(m + (a & 0xffff), off);
   if ((intptr_t) m == MAP_BWRAM)
   {
      *off = Memory.BWRAM - Memory.SRAM + (a & 0x7fff) - 0x6000;
      return IN_SRAM;
   }
   if ((intptr_t) m == MAP_SA1RAM)
   {
      *off = a & 0xffff;
      return IN_SRAM;
   }
   return IN_OTHER;
}
static int system_bank(uint32_t a) { return !(a & 0x400000); }

/* --- Super FX: what the main CPU may touch ---------------------------------- */

#define FX_REG(n) Memory.FillRAM[0x3000 + (n)]
#define FX_GO  (Settings.SuperFX && (FX_REG(GSU_SFR) & FLG_G))
#define FX_RON (FX_REG(GSU_SCMR) & 0x10)
#define FX_RAN (FX_REG(GSU_SCMR) & 0x08)

static int fx_romb_set, fx_ramb_set, fx_stored, fx_r14_ok, fx_por_set, fx_colr_set, fx_dots, fx_load_ok;
static uint32_t dot_at[0x20000], dot_now = 1;   /* a byte of RAM with a dot since the last RPIX: dot_now */
static uint32_t fx_bytes, fx_r14_at, fx_store_at;
static uint32_t fx_op, fx_alt, fx_r14_before;
static uint8_t fxc_mem[512], fxc_valid[32], fxc_bank[32];
static uint32_t fxc_base;
int strict_gsu_ops = 100;

#define FX_PC ((GSU.vPrgBankReg << 16) | ((R15 - 1) & 0xffff))
#define FXHIT(rule, a, text) hit(rule, "gsu", FX_PC, a, text)

static void fxc_empty(void) { memset(fxc_valid, 0, sizeof fxc_valid); }

static void fx_memory(const uint8_t *p, uint32_t a, const char *who)
{
   uint32_t off;
   int w = where(p, &off);
   if (w == IN_ROM && FX_GO && FX_RON)
      hit("G1", who, cpu_pc(), a, "the cartridge's ROM while the Super FX has it (GO and RON)");
   if (Settings.SuperFX && w == IN_SRAM && !gsu_set[GSU_SCMR])
      hit("g20", who, cpu_pc(), a, "the cartridge's RAM before SCMR was ever written");
   if (Settings.SuperFX && w == IN_SRAM && FX_RAN)
   {
      if (FX_GO)
         hit("G2", who, cpu_pc(), a, "the cartridge's RAM while the Super FX has it (GO and RAN)");
      else
         hit("g2", who, cpu_pc(), a, "the cartridge's RAM with RAN still set, the Super FX at rest");
   }
}

static void fx_register(uint32_t a, int write, uint8_t v)
{
   uint32_t r = a & 0xffff;
   if (r < 0x3000 || r > 0x34ff)
      return;
   if (r > 0x32ff || (r >= 0x3040 && r < 0x3100) || (r >= 0x3020 && r < 0x3030))
   {
      CPUHIT("g3", a, "a mirror of the Super FX registers");
      return;
   }
   if (FX_GO && !(r == 0x3030 || r == 0x3031 || (r == 0x303a && write) || (r == 0x303b && !write)))
      CPUHIT("G4", a, "a register other than SFR, SCMR, VCR while the Super FX works");
   if (!write)
   {
      if (r == 0x3033 || (r >= 0x3037 && r <= 0x303a))
         CPUHIT("G3", a, "read of a write-only register");
      return;
   }
   if (r == 0x3036 || r == 0x303b || r == 0x303c || r == 0x303e || r == 0x303f)
      CPUHIT("G3", a, "write to a register that is read-only for the main CPU");
   if (r < 0x3100)
      gsu_set[r & 0xff] = 1;
   if (r == 0x301c || r == 0x301d)
      fx_r14_ok = 0;
   if (r >= 0x3100)
   {
      uint32_t c = (r - 0x3100 + fxc_base) & 511;
      fxc_mem[c] = v;
      if ((c & 15) == 15) { fxc_valid[c >> 4] = 1; fxc_bank[c >> 4] = FX_REG(GSU_PBR); }
   }
   if (r == 0x303a && FX_GO && ((v ^ FX_REG(GSU_SCMR)) & ~0x18))
      CPUHIT("G16", a, "another screen mode while the Super FX works");
   if (r == 0x3030 && !(v & FLG_G))
   {
      if (FX_GO)
         CPUHIT("g21", a, "the Super FX stopped from outside");
      fxc_base = 0;
      fxc_empty();
   }
   if (r == 0x3030 && (v & FLG_G) && !FX_GO)
      CPUHIT("g22", a, "started by the GO bit instead of R15");
   if (r == 0x301f)
   {
      static const uint8_t need[] = { GSU_PBR, GSU_CFGR, GSU_CLSR, GSU_SCMR };
      int i;
      for (i = 0; i < 4; i++)
         if (!gsu_set[need[i]])
            CPUHIT("g20", 0x3000 + need[i], "started with a register that was never written");
      if ((FX_REG(GSU_CFGR) & 0x20) && (FX_REG(GSU_CLSR) & 1))
         CPUHIT("G15", a, "fast multiplication and 21 MHz together");
      fx_por_set = fx_colr_set = 0;
   }
}

void strict_gsu_dots(const uint8_t *a, uint8_t bit, int planes)
{
   int i;
   uint32_t off;
   for (i = 0; i < planes; i++)
   {
      const uint8_t *p = a + (i >> 1) * 16 + (i & 1);
      if (where(p, &off) == IN_SRAM)
      {
         sram_set[off] |= bit;
         dot_at[off] = dot_now;
      }
   }
   fx_dots = 1;
}

static void fx_ram(uint32_t adr, int store, int bytes)
{
   uint32_t off, i;
   if (!fx_ramb_set)
      FXHIT("G5", 0x700000 | adr, "RAM before the Super FX itself set the bank (RAMB)");
   if ((GSU.vRamBankReg & 0xff) > 1)
      FXHIT("G6", GSU.vRamBankReg << 16, "a RAM bank that does not exist");
   for (i = 0; i < (uint32_t) bytes; i++)
      if (where(&GSU.pvRamBank[USEX16(adr ^ i)], &off) == IN_SRAM)
      {
         if (!store && fx_dots && dot_at[off] == dot_now)
            FXHIT("g8", 0x700000 | off, "RAM read where a dot may still wait in the pixel cache (no RPIX)");
         if (store)
            sram_set[off] = 0xff;
         else if (sram_set[off] != 0xff)
            FXHIT("n3", 0x700000 | off, "RAM that nobody wrote since power-on");
      }
   if (store)
      fx_stored = 1;
   else
      fx_load_ok = 1;
}

void strict_gsu_fetch(void)
{
   uint32_t pc = USEX16(R15), off = (pc - fxc_base) & 0xffff, l = off >> 4, b = GSU.vPrgBankReg;
   fx_bytes++;
   if (off >= 512)
      return;
   if (!fxc_valid[l])
   {
      uint32_t i;
      for (i = 0; i < 16; i++)
         fxc_mem[l * 16 + i] = GSU.pvPrgBank[USEX16(fxc_base + l * 16 + i)];
      fxc_valid[l] = 1;
      fxc_bank[l] = b;
   }
   else if (fxc_bank[l] != b || fxc_mem[off] != GSU.vPipe)
      hit("G11", "gsu", (b << 16) | pc, (fxc_bank[l] << 16) | pc,
          "old program still in the code cache (bank or RAM changed, cache not emptied)");
}

/* --- Super FX: does this core compute what the description says? --------------- */

/* The programs are compared by the pictures of this core.  Where the core
 * itself departs from the description, a program that is right gives a picture
 * that is not.  So here is a second Super FX, written from the opcode tables of
 * Fullsnes ("SNES Cart GSU-n CPU"): before each instruction it takes over the
 * registers, works the instruction out by itself, and compares afterwards.  A
 * flag that the core leaves wrong counts when a later instruction uses it. */
typedef struct {
   uint32_t r[16], s, z, c, v, sreg, dreg, alt, colr, por, ramb, romb, pbr;
   uint32_t uses, sets;                      /* flags: S 1, Z 2, C 4, V 8 */
   int mem, pix;                             /* bytes written to RAM; a dot */
   uint32_t adr, val, px, py;
} model_t;
static model_t want;
static uint32_t flag_bad, model_b;           /* flags that the core left wrong; after WITH */

static uint32_t core_flags(void)
{
   return (GSU.vSign & 0x8000 ? 1 : 0) | (USEX16(GSU.vZero) ? 0 : 2) | (GSU.vCarry & 1 ? 4 : 0)
        | (GSU.vOverflow >= 0x8000 || GSU.vOverflow < -0x8000 ? 8 : 0);
}

static uint32_t model_ram(uint32_t a)  { return GSU.pvRamBank[a & 0xffff]; }
static uint32_t model_word(uint32_t a) { return model_ram(a) | model_ram(a ^ 1) << 8; }

/* The dot (x, y): where its line of the tile begins, counted from the start of the RAM. */
static uint32_t dot_address(uint32_t x, uint32_t y, int *planes)
{
   uint32_t m = FX_REG(GSU_SCMR), ht = (m >> 2 & 1) | (m >> 4 & 2), tile;
   *planes = (m & 3) == 0 ? 2 : (m & 3) == 3 ? 8 : 4;
   if (ht == 3 || (want.por & 0x10))
      tile = (y >> 7) * 0x200 + (x >> 7) * 0x100 + (y >> 3 & 15) * 16 + (x >> 3 & 15);
   else
      tile = (x >> 3) * (ht == 0 ? 16 : ht == 1 ? 20 : 24) + (y >> 3);
   return tile * 8 * *planes + FX_REG(GSU_SCBR) * 0x400 + (y & 7) * 2;
}
static uint32_t dot_read(uint32_t x, uint32_t y)
{
   int i, n;
   uint32_t a = dot_address(x, y, &n), c = 0;
   for (i = 0; i < n; i++)
      c |= (uint32_t) (GSU.pvRam[(a + (i >> 1) * 16 + (i & 1)) & 0x1ffff] >> (7 - (x & 7)) & 1) << i;
   return c;
}

static void model_sz(uint32_t v)       { want.s = v >> 15 & 1; want.z = !(v & 0xffff); want.sets |= 3; }
static void model_c(uint32_t v)        { want.c = v & 1; want.sets |= 4; }
static void model_v(uint32_t v)        { want.v = v & 1; want.sets |= 8; }
static void model_dest(uint32_t v)     { want.r[want.dreg] = v & 0xffff; }
static uint32_t model_add(uint32_t a, uint32_t b, uint32_t c)
{
   uint32_t v = a + b + c;
   model_c(v >> 16);
   model_v((~(a ^ b) & (a ^ v)) >> 15);
   model_sz(v);
   return v;
}

static void model_run(uint32_t op)
{
   uint32_t *r = want.r, n = op & 15, alt, rs, rn, v, imm, i;
   int n1;
   for (i = 0; i < 16; i++)
      r[i] = USEX16(GSU.avReg[i]);
   i = core_flags();
   want.s = i & 1; want.z = i >> 1 & 1; want.c = i >> 2 & 1; want.v = i >> 3 & 1;
   want.sreg = (uint32_t) (GSU.pvSreg - GSU.avReg); want.dreg = (uint32_t) (GSU.pvDreg - GSU.avReg);
   want.alt = alt = GSU.vStatusReg >> 8 & 3;
   want.colr = GSU.vColorReg & 0xff; want.por = GSU.vPlotOptionReg & 0x1f;
   want.ramb = GSU.vRamBankReg; want.romb = GSU.vRomBankReg; want.pbr = GSU.vPrgBankReg;
   want.mem = want.pix = 0;
   want.uses = want.sets = 0;
   rs = r[want.sreg]; rn = r[n];            /* R15 is the address of the next opcode */
   imm = GSU.vPipe | (uint32_t) GSU.pvPrgBank[USEX16(R15 + 1)] << 8;

   if (op >= 0x05 && op <= 0x0f)             /* the branches change nothing else */
   {
      static const uint8_t uses[] = { 0, 9, 9, 2, 2, 1, 1, 4, 4, 8, 8 };
      int yes = 1;
      switch (op)
      {
      case 0x06: yes = want.s == want.v; break;
      case 0x07: yes = want.s != want.v; break;
      case 0x08: yes = !want.z; break;
      case 0x09: yes = want.z; break;
      case 0x0a: yes = !want.s; break;
      case 0x0b: yes = want.s; break;
      case 0x0c: yes = !want.c; break;
      case 0x0d: yes = want.c; break;
      case 0x0e: yes = !want.v; break;
      case 0x0f: yes = want.v; break;
      }
      want.uses = uses[op - 5];
      r[15] += yes ? 1 + (uint32_t) (int32_t) (int8_t) imm : 2;
      return;
   }
   r[15]++;
   if (op >= 0x3d && op <= 0x3f)
   {
      want.alt |= op - 0x3c;
      return;
   }
   if (op >= 0x20 && op <= 0x2f)
   {
      want.sreg = want.dreg = n;
      model_b = 1;
      return;
   }
   if (((op & 0xf0) == 0x10 || (op & 0xf0) == 0xb0) && !model_b)
   {
      if ((op & 0xf0) == 0x10)
         want.dreg = n;
      else
         want.sreg = n;
      return;
   }
   model_b = 0;

   /* From here on: opcodes that do something, and reset the prefixes. */
   switch (op >> 4)
   {
   case 0x0:
      if (op == 0x03)      { model_c(rs); v = rs >> 1; model_sz(v); model_dest(v); }
      else if (op == 0x04) { want.uses = 4; v = rs << 1 | want.c; model_c(rs >> 15); model_sz(v); model_dest(v); }
      break;
   case 0x1: r[n] = rs; break;                                       /* MOVE */
   case 0x3:
      if (n == 12)
      {
         r[12] = (r[12] - 1) & 0xffff;
         model_sz(r[12]);
         if (r[12])
            r[15] = r[13];
         break;
      }
      want.mem = (alt & 1) ? 1 : 2; want.adr = r[n]; want.val = rs;
      break;
   case 0x4:
      if (n < 12)
         model_dest((alt & 1) ? model_ram(r[n]) : model_word(r[n]));
      else if (n == 12 && (alt & 1))
      {
         v = dot_read(r[1] & 0xff, r[2] & 0xff);
         model_sz(v); model_dest(v);
      }
      else if (n == 12)
      {
         uint32_t c = want.colr, test;
         dot_address(0, 0, &n1);
         if ((want.por & 2) && n1 != 8 && ((r[1] ^ r[2]) & 1))
            c >>= 4;
         test = n1 == 8 && !(want.por & 8) ? 0xff : n1 == 2 ? 3 : 15;
         want.px = r[1] & 0xff; want.py = r[2] & 0xff;
         want.pix = 1;
         want.val = (want.por & 1) || (c & test) ? c & ((1u << n1) - 1) : dot_read(want.px, want.py);
         r[1] = (r[1] + 1) & 0xffff;
      }
      else if (n == 13) { v = (rs >> 8 | rs << 8) & 0xffff; model_sz(v); model_dest(v); }
      else if (n == 14 && (alt & 1)) want.por = rs & 0x1f;
      else if (n == 14) goto color;
      else { v = rs ^ 0xffff; model_sz(v); model_dest(v); }
      break;
   case 0x5: case 0x6:
      v = (alt & 2) && !(op >= 0x60 && alt == 3) ? n : rn;
      if (op < 0x60)
      {
         want.uses = (alt & 1) ? 4 : 0;
         model_dest(model_add(rs, v, (alt & 1) ? want.c : 0));
      }
      else
      {
         want.uses = alt == 1 ? 4 : 0;
         v = model_add(rs, v ^ 0xffff, alt == 1 ? want.c : 1);
         if (alt != 3)
            model_dest(v);
      }
      break;
   case 0x7:
      if (n == 0)
      {
         v = (r[7] & 0xff00) | r[8] >> 8;
         model_sz(v); model_v((v & 0xc0c0) != 0); model_c((v & 0xe0e0) != 0);
         want.s = (v & 0x8080) != 0; want.z = (v & 0xf0f0) != 0;
         model_dest(v);
         break;
      }
      v = (alt & 2) ? n : rn;
      v = rs & ((alt & 1) ? v ^ 0xffff : v);
      model_sz(v); model_dest(v);
      break;
   case 0x8:
      v = (alt & 2) ? n : rn;
      v = (alt & 1) ? (rs & 0xff) * (v & 0xff)
                    : (uint32_t) ((int32_t) (int8_t) rs * ((alt & 2) ? (int32_t) n : (int32_t) (int8_t) v));
      model_sz(v); model_dest(v);
      break;
   case 0x9:
      if (n == 0) { want.mem = 2; want.adr = USEX16(GSU.vLastRamAdr); want.val = rs; }
      else if (n < 5) r[11] = (r[15] - 1 + n) & 0xffff;
      else if (n == 5) { v = (uint32_t) (int32_t) (int8_t) rs & 0xffff; model_sz(v); model_dest(v); }
      else if (n == 6)
      {
         model_c(rs);
         v = (alt & 1) && rs == 0xffff ? 0 : (rs >> 1 | (rs & 0x8000));
         model_sz(v); model_dest(v);
      }
      else if (n == 7) { want.uses = 4; v = rs >> 1 | want.c << 15; model_c(rs); model_sz(v); model_dest(v); }
      else if (n < 14)
      {
         if (alt & 1) { want.pbr = r[n] & 0xff; r[15] = rs; }
         else r[15] = r[n];
      }
      else if (n == 14) { v = rs & 0xff; model_sz(v); want.s = v >> 7; model_dest(v); }
      else
      {
         v = (uint32_t) ((int32_t) (int16_t) rs * (int32_t) (int16_t) r[6]);
         model_c(v >> 15);
         if (alt & 1)
            r[4] = v & 0xffff;
         model_sz(v >> 16); model_dest(v >> 16);
      }
      break;
   case 0xa:
      r[15]++;
      v = (imm & 0xff) << 1;
      if (alt & 1)      r[n] = model_word(v);
      else if (alt & 2) { want.mem = 2; want.adr = v; want.val = r[n]; }
      else              r[n] = (uint32_t) (int32_t) (int8_t) imm & 0xffff;
      break;
   case 0xb: v = rn; model_sz(v); model_v(v >> 7); model_dest(v); break;   /* MOVES */
   case 0xc:
      if (n == 0) { v = rs >> 8; model_sz(v); want.s = v >> 7; model_dest(v); break; }
      v = (alt & 2) ? n : rn;
      v = (alt & 1) ? rs ^ v : rs | v;
      model_sz(v); model_dest(v);
      break;
   case 0xd:
      if (n < 15) { r[n] = (r[n] + 1) & 0xffff; model_sz(r[n]); }
      else if (alt == 2) want.ramb = rs & 1;
      else if (alt == 3) want.romb = rs & 0xff;
      else { rs = GSU.pvRomBank[r[14]]; goto color; }
      break;
   case 0xe:
      if (n < 15) { r[n] = (r[n] - 1) & 0xffff; model_sz(r[n]); break; }
      v = GSU.pvRomBank[r[14]];
      model_dest(alt == 0 ? v : alt == 1 ? v << 8 | (rs & 0xff) : alt == 2 ? (rs & 0xff00) | v
                 : (uint32_t) (int32_t) (int8_t) v);
      break;
   case 0xf:
      r[15] += 2;
      if (alt & 1)      r[n] = model_word(imm);
      else if (alt & 2) { want.mem = 2; want.adr = imm; want.val = r[n]; }
      else              r[n] = imm;
      break;
   color:
      if (want.por & 4)
         rs = (rs & 0xf0) | (rs >> 4 & 15);
      want.colr = (want.por & 8) ? (want.colr & 0xf0) | (rs & 15) : rs & 0xff;
      break;
   }
   want.sreg = want.dreg = want.alt = 0;
}

static void model_compare(uint32_t op)
{
   uint32_t i, w = want.s | want.z << 1 | want.c << 2 | want.v << 3;
   if (flag_bad & want.uses)
      FXHIT("x1", op, "a flag is used that this core left other than the description");
   flag_bad = (flag_bad & ~want.sets) | ((core_flags() ^ w) & want.sets);
   if (op == 0x00)
   {
      flag_bad = 0;
      return;
   }
   for (i = 0; i < 16; i++)
      if (USEX16(GSU.avReg[i]) != (want.r[i] & 0xffff))
      {
         FXHIT("x1", op << 8 | i, "a register gets another value than in the description");
         break;
      }
   if (want.mem && (model_ram(want.adr) != (want.val & 0xff)
                    || (want.mem == 2 && model_ram(want.adr ^ 1) != want.val >> 8)))
      FXHIT("x1", want.adr, "RAM gets another value than in the description");
   if (want.pix && dot_read(want.px, want.py) != want.val)
      FXHIT("x1", want.py << 8 | want.px, "a dot gets another colour than in the description");
   if (want.sreg != (uint32_t) (GSU.pvSreg - GSU.avReg) || want.dreg != (uint32_t) (GSU.pvDreg - GSU.avReg)
       || want.alt != (GSU.vStatusReg >> 8 & 3))
      FXHIT("x1", op, "a prefix works otherwise than in the description");
   if (want.colr != (GSU.vColorReg & 0xff) || want.por != (GSU.vPlotOptionReg & 0x1f)
       || want.ramb != GSU.vRamBankReg || want.romb != GSU.vRomBankReg || want.pbr != GSU.vPrgBankReg)
      FXHIT("x1", op, "colour, plot options or bank other than in the description");
}

void strict_gsu_begin(uint32_t op)
{
   uint32_t alt = (GSU.vStatusReg >> 8) & 3, n = op & 15, d = (uint32_t) (GSU.pvDreg - GSU.avReg);
   uint32_t b = GSU.vPrgBankReg;
   fx_op = op; fx_alt = alt; fx_r14_before = R14;
   model_run(op);

   if ((b >= 0x60 && b < 0x70) || b > 0x71)
      FXHIT("G6", b << 16, "program in a bank without memory");
   if (op >= 0x30 && op <= 0x3b)
      fx_ram(USEX16(GSU.avReg[n]), 1, (alt & 1) ? 1 : 2);
   else if (op >= 0x40 && op <= 0x4b)
      fx_ram(USEX16(GSU.avReg[n]), 0, (alt & 1) ? 1 : 2);
   else if (op == 0x90)
   {
      if (!fx_load_ok)
         FXHIT("g14", 0, "SBK without a load since the last dot");
      fx_ram(USEX16(GSU.vLastRamAdr), 1, 2);
   }
   else if (op >= 0xa0 && op <= 0xaf && alt)
      fx_ram((uint32_t) GSU.vPipe << 1, !(alt & 1), 2);
   else if (op >= 0xf0 && alt)
      fx_ram(GSU.vPipe | ((uint32_t) GSU.pvPrgBank[USEX16(R15 + 1)] << 8), !(alt & 1), 2);
   else if (op == 0xef || (op == 0xdf && alt < 2))
   {
      if (!fx_romb_set)
         FXHIT("G5", R14, "ROM read before the Super FX itself set the bank (ROMB)");
      else if (!fx_r14_ok)
         FXHIT("G13", R14, "ROM read without R14 set by the Super FX after ROMB");
      if (GSU.vRomBankReg >= 0x60)
         FXHIT("G6", GSU.vRomBankReg << 16, "a ROM bank that does not exist");
      if (op == 0xdf)
      {
         if (!fx_por_set)
            FXHIT("g17", 0, "GETC without CMODE since the start");
         fx_colr_set = 1;
      }
   }
   else if (op == 0xdf && alt == 2)
      fx_ramb_set = 1;
   else if (op == 0xdf)
   {
      fx_romb_set = 1;
      fx_r14_ok = 0;
   }
   else if (op == 0x4c)
   {
      if (!fx_por_set)
         FXHIT("g17", 0, "PLOT or RPIX without CMODE since the start");
      if (!fx_ramb_set)
         FXHIT("G5", 0x700000, "PLOT before the Super FX itself set the bank (RAMB)");
      if (!gsu_set[GSU_SCBR])
         FXHIT("g20", 0x3038, "PLOT with a screen base that was never written");
      if (alt & 1)
      {
         fx_dots = 0;
         dot_now++;
      }
      else if (!fx_colr_set)
         FXHIT("g18", 0, "PLOT without COLOR or GETC since the start");
      fx_load_ok = 0;
   }
   else if (op == 0x4e)
   {
      if (alt & 1)
         fx_por_set = 1;
      else
      {
         if (!fx_por_set)
            FXHIT("g17", 0, "COLOR without CMODE since the start");
         fx_colr_set = 1;
      }
   }
   else if (op == 0x9f && d == 4)
      FXHIT((alt & 1) ? "g12" : "G12", 0, "FMULT or LMULT with R4 as the destination");
   else if (op == 0x02)
   {
      if (fx_bytes - fx_r14_at <= ((FX_REG(GSU_CLSR) & 1) ? 7u : 4u))
         FXHIT("G10", 0, "CACHE too soon after R14 changed");
      if (fxc_base != (R15 & 0xfff0))
      {
         fxc_base = R15 & 0xfff0;
         fxc_empty();
      }
   }
   else if (op == 0x00)
   {
      if (GSU.vPipe != 0x01)
         FXHIT("G7", GSU.vPipe, "the byte after STOP is not a NOP");
      if (fx_dots)
         FXHIT("G8", 0, "STOP with dots in the pixel cache (no RPIX)");
      if (fx_bytes - fx_store_at <= 2)
         FXHIT("G9", 0, "STOP less than two cycles after a RAM write");
      fx_dots = 0;
   }
   else if (op >= 0x98 && op <= 0x9d && (alt & 1))
   {
      fxc_base = *GSU.pvSreg & 0xfff0;
      fxc_empty();
   }
}

void strict_gsu_end(void)
{
   uint32_t op = fx_op, n = op & 15;
   int set = R14 != fx_r14_before;
   model_compare(op);
   if (n == 14 && ((op >= 0xa0 && op <= 0xaf) || op >= 0xf0) && !(fx_alt == 2))
      set = 1;
   if (op == 0xde || op == 0xee)
      set = 1;
   if (fx_stored)
      fx_store_at = fx_bytes;
   fx_stored = 0;
   if (set)
   {
      fx_r14_ok = 1;
      fx_r14_at = fx_bytes;
   }
}

/* --- SA-1 -------------------------------------------------------------------- */

static uint32_t sa1_ops, sa1_math_at;

static int sa1_reg_side(uint32_t r)   /* 1 main CPU, 2 SA-1, 3 both, 0 nothing there */
{
   if (r >= 0x2200 && r <= 0x2208) return 1;
   if (r >= 0x2209 && r <= 0x2215) return 2;
   if (r >= 0x2220 && r <= 0x2224) return 1;
   if (r == 0x2225 || r == 0x2227 || r == 0x222a) return 2;
   if (r == 0x2226 || r == 0x2228 || r == 0x2229) return 1;
   if (r == 0x2230 || r == 0x2238 || r == 0x2239 || r == 0x223f) return 2;
   if (r >= 0x2231 && r <= 0x2237) return 3;
   if (r >= 0x2240 && r <= 0x2254) return 2;
   if (r >= 0x2258 && r <= 0x225b) return 2;
   if (r == 0x2300 || r == 0x230e) return 1;
   if (r >= 0x2301 && r <= 0x230d) return 2;
   return 0;
}

static void sa1_common(const char *who, uint32_t pc, int side, uint32_t a, int write, int w, uint32_t off)
{
   uint32_t r = a & 0xffff;
   if (system_bank(a) && r >= 0x2200 && r < 0x2400)
   {
      int s = sa1_reg_side(r);
      if (!(s & side))
         hit("S3", who, pc, a, s ? "a register of the other CPU" : "no register there");
      else if (write != (r < 0x2300))
         hit("S3", who, pc, a, write ? "write to a read-only register" : "read of a write-only register");
      return;
   }
   if (w == IN_IRAM)
   {
      uint8_t open = Memory.FillRAM[side == 1 ? 0x2229 : 0x222a];
      if (write && !(open & (1 << (off >> 8))))
         hit("S1", who, pc, a, "write to protected I-RAM");
      else if (write)
         iram_set[off] = 1;
      else if (!iram_set[off])
         hit("n4", who, pc, a, "I-RAM that nobody wrote since power-on");
   }
   if (w == IN_SRAM)
   {
      if (write && !(Memory.FillRAM[side == 1 ? 0x2226 : 0x2227] & 0x80))
         hit("S2", who, pc, a, "write to protected BW-RAM");
      else
      {
         if (write && off < (256u << (Memory.FillRAM[0x2228] & 15)))
            hit("s2", who, pc, a, "write in the area that $2228 protects");
         if (write)
            sram_set[off & 0x1ffff] = 0xff;
         else if (sram_set[off & 0x1ffff] != 0xff)
            hit("n3", who, pc, a, "RAM that nobody wrote since power-on");
      }
   }
}

static int sa1_where(uint8_t *m, uint32_t a, uint32_t *off)
{
   uint32_t bits = SA1.VirtualBitmapFormat == 2 ? 2 : 1;
   if (m >= (uint8_t *) MAP_LAST)
      return where(m + (a & 0xffff), off);
   switch ((intptr_t) m)
   {
   case MAP_LOROM_SRAM:
   case MAP_SA1RAM:        *off = a & 0xffff; return IN_SRAM;
   case MAP_BWRAM:         *off = SA1.BWRAM - Memory.SRAM + (a & 0x7fff) - 0x6000; return IN_SRAM;
   case MAP_BWRAM_BITMAP:  *off = ((a - 0x600000) >> bits) & 0xffff; return IN_SRAM;
   case MAP_BWRAM_BITMAP2: *off = SA1.BWRAM - Memory.SRAM + ((((a & 0xffff) - 0x6000) >> bits) & 0xffff); return IN_SRAM;
   }
   return IN_OTHER;
}

static void sa1_access(uint32_t a, int write)
{
   uint32_t off = 0, r = a & 0xffff;
   int w = sa1_where((write ? SA1.WriteMap : SA1.Map)[(a >> MEMMAP_SHIFT) & MEMMAP_MASK], a, &off);
   if ((w == IN_OTHER || w == IN_WRAM) && !(system_bank(a) && r >= 0x2200 && r < 0x2400))
      SA1HIT("S5", a, "nothing there for the SA-1");
   if (w == IN_ROM && write)
      SA1HIT("S5", a, "write to ROM");
   sa1_common("sa1", sa1_pc(), 2, a, write, w, off);
   if (write && system_bank(a) && r == 0x2254)
      sa1_math_at = sa1_ops;
   if (!write && system_bank(a) && r >= 0x2306 && r <= 0x230b && sa1_ops - sa1_math_at == 1)
      SA1HIT("S4", a, "the result of the arithmetic before it is ready");
}
void strict_sa1_insn(void)                      { sa1_ops++; }
void strict_sa1_read(uint32_t a)                { sa1_access(a, 0); }
void strict_sa1_write(uint32_t a, uint8_t v)    { (void) v; sa1_access(a, 1); }

/* --- DSP-1 --------------------------------------------------------------------- */

static int dsp_busy, dsp_ready, dsp_half;

static int dsp_status_port(uint32_t a) { return !((a & 0xf000) == 0x6000 || (a & 0x7fff) < 0x4000); }
static void dsp_bank(uint32_t a)
{
   uint32_t b = (a >> 16) & 0x7f;
   int ok;
   if (Memory.HiROM)                             ok = b < 0x20;
   else if (Memory.CalculatedSize > 0x100000)    ok = b >= 0x60 && b < 0x70;
   else                                          ok = b >= (Memory.SRAMSize ? 0x20u : 0x30u) && b < 0x40;
   if (!ok)
      CPUHIT("D1", a, "the DSP-1 is not in this bank on such a cartridge");
}
static void dsp_done(void) { dsp_ready = 0; dsp_busy = 3; dsp_half = 0; }

uint8_t strict_dsp_read(uint32_t a, uint8_t v)
{
   dsp_bank(a);
   if (dsp_status_port(a))
   {
      if (dsp_busy)
      {
         dsp_busy--;
         return v & 0x7f;
      }
      dsp_ready = 1;
      return v | 0x80;
   }
   if (!dsp_half)
   {
      if (!dsp_ready)
         CPUHIT("D2", a, "read of the data port without a status that says ready");
      dsp_half = 1;
   }
   else
      dsp_done();
   return v;
}
void strict_dsp_write(uint32_t a)
{
   dsp_bank(a);
   if (dsp_status_port(a))
   {
      CPUHIT("D3", a, "write to the status port");
      return;
   }
   if (dsp_half)
   {
      dsp_done();
      return;
   }
   if (!dsp_ready)
      CPUHIT("D2", a, "write to the data port without a status that says ready");
   if (DSP1.waiting4command && DSP1.out_count == 0)
      dsp_done();
   else
      dsp_half = 1;
}

/* --- picture memory --------------------------------------------------------------- */

static int in_dma;
static int32_t line_length(void) { return Settings.H_Max; }

static int picture_on(void)
{
   return ppu_set[0] && !(Memory.FillRAM[0x2100] & 0x80) && CPU.V_Counter < PPU.ScreenHeight + FIRST_VISIBLE_LINE;
}

static const char *picture_port(uint32_t r, int write)
{
   if (r == 0x2118 || r == 0x2119)     return write ? "P1" : NULL;
   if (r == 0x2139 || r == 0x213a)     return write ? NULL : "P1";
   if (r == 0x2104)                    return write ? "P2" : NULL;
   if (r == 0x2138)                    return write ? NULL : "P2";
   if (r == 0x2122)                    return write ? "P3" : NULL;
   if (r == 0x213b)                    return write ? NULL : "P3";
   return NULL;
}
static const char *picture_text(const char *p)
{
   return p[1] == '1' ? "VRAM while the picture is on" : p[1] == '2' ? "OAM while the picture is on"
                                                       : "CGRAM while the picture is on";
}

void strict_ppu(uint32_t a, int write, uint8_t v)
{
   uint32_t r = a & 0xffff;
   const char *p;
   (void) v;
   if (r < 0x2100 || r > 0x2183 || in_dma)
      return;
   if (r < 0x2140 && write)
      ppu_set[r & 0x3f] = 1;
   if (r == 0x2180)
   {
      uint32_t w = PPU.WRAM & 0x1ffff;
      if (write)
         wram_set[w] = 1;
      else if (!wram_set[w])
         CPUHIT("n2", 0x7e0000 + w, "work RAM that nobody wrote since power-on");
   }
   p = picture_port(r, write);
   if (p && picture_on())
   {
      if (CPU.InDMA && p[1] == '3')
         CPUHIT("p3", a, "CGRAM by HDMA: only some cycles of the blank between two lines allow it");
      else
         CPUHIT(p, a, picture_text(p));
   }
}

void strict_dma(int ch, int count, int inc)
{
   SDMA *d = &DMA[ch];
   uint32_t a = ((uint32_t) d->ABank << 16) | d->AAddress, off, i, r = 0x2100 + d->BAddress;
   int span = d->TransferMode == 1 || d->TransferMode == 5 ? 2 : d->TransferMode == 4 ? 4 : 1;
   int32_t end;
   uint8_t *m = Memory.Map[(a >> MEMMAP_SHIFT) & MEMMAP_MASK];
   in_dma = 1;
   for (i = 0; i < 0x40; i++)
      if (!d->TransferDirection && i >= d->BAddress && i < (uint32_t) d->BAddress + span)
         ppu_set[i] = 1;
   if (m >= (uint8_t *) MAP_LAST)
      fx_memory(m + d->AAddress, a, "dma");
   if (!d->TransferDirection && where_addr(a, &off) != IN_OTHER)
      for (i = 0; i < (uint32_t) count; i++)
      {
         uint32_t x = (a & 0xff0000) | ((a + inc * (int32_t) i) & 0xffff);
         int w = where_addr(x, &off);
         if ((w == IN_WRAM && !wram_set[off]) || (w == IN_SRAM && sram_set[off & 0x1ffff] != 0xff)
             || (w == IN_IRAM && !iram_set[off]))
         {
            hit("n5", "dma", cpu_pc(), x, "RAM that nobody wrote since power-on");
            break;
         }
      }
   if (!d->TransferDirection && d->BAddress == 0x80)
      for (i = 0; i < (uint32_t) count; i++)
         wram_set[(PPU.WRAM + i) & 0x1ffff] = 1;
   /* the time: 8 cycles of the master clock for a byte */
   end = ((Settings.PAL ? SNES_MAX_PAL_VCOUNTER : SNES_MAX_NTSC_VCOUNTER) - CPU.V_Counter) * line_length();
   for (i = 0; i < (uint32_t) span; i++)
   {
      const char *p = picture_port(r + i, !d->TransferDirection);
      if (!p)
         continue;
      if (picture_on())
         hit(p, "dma", cpu_pc(), r + i, picture_text(p));
      else if (!(Memory.FillRAM[0x2100] & 0x80) && CPU.Cycles + (count + 3) * SLOW_ONE_CYCLE > end)
         hit("P4", "dma", cpu_pc(), r + i, "longer than what is left of the vertical blank");
      break;
   }
}
void strict_dma_end(void) { in_dma = 0; }

void strict_hdma(int ch, const uint8_t *p, int n)
{
   uint32_t off;
   int i, w = where(p, &off);
   fx_memory(p, ((uint32_t) DMA[ch].IndirectBank << 16) | DMA[ch].IndirectAddress, "hdma");
   if (w == IN_WRAM)
      for (i = 0; i < n; i++)
         if (!wram_set[(off + i) & 0x1ffff])
            hit("n5", "hdma", cpu_pc(), 0x7e0000 + off + i, "RAM that nobody wrote since power-on");
}

void strict_line(void)
{
   static const char *const text = "never written, and the picture depends on it";
   uint32_t tm, i;
   if (!picture_on())
      return;
#define NEED(r) do { if (!ppu_set[(r) & 0x3f]) hit("n1", "ppu", 0x2100 + ((r) & 0x3f), 0x2100 + ((r) & 0x3f), text); } while (0)
   NEED(0x05); NEED(0x2c); NEED(0x2d); NEED(0x2e); NEED(0x2f); NEED(0x30); NEED(0x31); NEED(0x32); NEED(0x33);
   NEED(0x23); NEED(0x24); NEED(0x25);
   tm = Memory.FillRAM[0x212c] | Memory.FillRAM[0x212d];
   if (tm & 0x10) { NEED(0x01); NEED(0x02); NEED(0x03); }
   if (tm & 0x0f)
   {
      NEED(0x06);
      if ((Memory.FillRAM[0x2105] & 7) == 7)
         for (i = 0x1a; i <= 0x20; i++)
            NEED(i);
      else
      {
         for (i = 0; i < 4; i++)
            if (tm & (1 << i)) { NEED(0x07 + i); NEED(0x0d + 2 * i); NEED(0x0e + 2 * i); NEED(0x0b + (i >> 1)); }
      }
   }
   if (Memory.FillRAM[0x2123] | Memory.FillRAM[0x2124] | Memory.FillRAM[0x2125])
      for (i = 0x26; i <= 0x2b; i++)
         NEED(i);
#undef NEED
}

/* --- the main CPU ------------------------------------------------------------------- */

void strict_insn(void)
{
   if (*CPU.PC == 0xdb)
      CPUHIT("C1", 0, "STP: the processor stops here until a reset");
   else if (*CPU.PC == 0x42)
      CPUHIT("c2", 0, "WDM: reserved, does nothing");
   if (Settings.SuperFX)
      fx_memory(CPU.PC, ICPU.ShiftedPB + (uint32_t) (CPU.PC - CPU.PCBase), "cpu");
}

void strict_read(uint32_t a)
{
   uint32_t off, r = a & 0xffff;
   int w = where_addr(a, &off);
   if (Settings.SuperFX && FX_GO && FX_RON && r >= 0xffe0 && !(a & 0xff0000))
   {  /* a vector: the chip shows fixed ones, so the ROM has to have the same */
      static const uint16_t fixed[8] = { 0x100, 0x100, 0x104, 0x100, 0x100, 0x108, 0x100, 0x10c };
      uint8_t *m = Memory.Map[(a >> MEMMAP_SHIFT) & MEMMAP_MASK] + r;
      uint16_t f = fixed[(r >> 1) & 7];
      if (*m != ((r & 1) ? f >> 8 : f & 0xff))
         CPUHIT("G1", a, "a vector in ROM that is not the one the Super FX shows while it works");
   }
   else if (Settings.SuperFX)
   {
      uint8_t *m = Memory.Map[(a >> MEMMAP_SHIFT) & MEMMAP_MASK];
      if (m >= (uint8_t *) MAP_LAST)
         fx_memory(m + r, a, "cpu");
      if (system_bank(a))
         fx_register(a, 0, 0);
   }
   if (Settings.SA1)
      sa1_common("cpu", cpu_pc(), 1, a, 0, w, off);
   else if (w == IN_SRAM && Settings.SuperFX && sram_set[off] != 0xff)
      CPUHIT("n3", a, "RAM that nobody wrote since power-on");
   if (w == IN_WRAM && !wram_set[off])
      CPUHIT("n2", a, "work RAM that nobody wrote since power-on");
   if (system_bank(a) && r >= 0x4218 && r <= 0x421f && (Memory.FillRAM[0x4200] & 1)
       && CPU.V_Counter >= PPU.ScreenHeight + FIRST_VISIBLE_LINE
       && CPU.V_Counter < PPU.ScreenHeight + FIRST_VISIBLE_LINE + 3)
      CPUHIT("J1", a, "the pads while they are being read");
}

void strict_write(uint32_t a, uint8_t v)
{
   uint32_t off;
   int w = where_addr(a, &off);
   if (Settings.SuperFX)
   {
      uint8_t *m = Memory.WriteMap[(a >> MEMMAP_SHIFT) & MEMMAP_MASK];
      if (m >= (uint8_t *) MAP_LAST)
         fx_memory(m + (a & 0xffff), a, "cpu");
      if (system_bank(a))
         fx_register(a, 1, v);
      if (w == IN_SRAM)
         sram_set[off] = 0xff;
   }
   if (Settings.SA1)
      sa1_common("cpu", cpu_pc(), 1, a, 1, w, off);
   if (w == IN_WRAM)
      wram_set[off] = 1;
}

void strict_reset(int hard)
{
   static int first = 1;
   const char *e;
   if (first)
   {
      first = 0;
      if ((e = getenv("STRICT_GSU_OPS")))
         strict_gsu_ops = atoi(e);
      atexit(report_all);
   }
   if (hard)
   {
      memset(wram_set, 0, sizeof wram_set);
      memset(sram_set, 0, sizeof sram_set);
      memset(iram_set, 0, sizeof iram_set);
   }
   memset(ppu_set, 0, sizeof ppu_set);
   memset(gsu_set, 0, sizeof gsu_set);
   fx_romb_set = fx_ramb_set = fx_r14_ok = fx_por_set = fx_colr_set = fx_dots = fx_load_ok = 0;
   fx_bytes = 100; fx_r14_at = fx_store_at = 0;
   fxc_base = 0; fxc_empty();
   sa1_ops = 100; sa1_math_at = 0;
   dsp_busy = dsp_ready = dsp_half = 0;
   in_dma = 0;
}

/* SPDX-License-Identifier: MIT
 *
 * test/spcgen.c CASES SEED [OPCODE]: the assembler replay of patch 0025
 * (spc_asm.S) against the C loops and handlers (spc_catchup.c, spc700.c).
 * Each case: random registers, flags, direct page, stack, wait addresses and
 * counter, timers and cycle length; random code around the PC (operands
 * often in $F0-$FF, displacements often short; with OPCODE, that opcode in
 * most places); a random queue of targets with bias, scanline-end and idle
 * marks.  Both replays run from the same state; IAPU, APU, the 64 KiB of
 * RAM, CPU, ICPU, Settings and the log of the DSP and control accesses must
 * be equal afterwards.  test/spcgen.sh builds and runs it. */
#include "snes9x.h"
#include "cpuexec.h"
#include "memmap.h"
#include "apu.h"
#include "spc700.h"
#include "spc_catchup.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int32_t ref_ring [SPC_RING], ref_rb, ref_nseg, ref_open;
extern spc_seg_t ref_seg [SPC_SEGS + 1];
void ref_sync_segs(void);
void ref_sync_run(void);
uint32_t spc_cov [256];

/* the 64 KiB and what the PC may run into behind them */
static uint8_t buf [0x10000 + 2048], ram0 [0x10000 + 2048], ram1 [0x10000 + 2048];
static uint32_t lg, ln;
static void lput(uint32_t a, uint32_t b)
{
   lg = (lg ^ a) * 0x01000193u;
   lg = (lg ^ b) * 0x01000193u;
   ln++;
}
uint8_t S9xGetAPUDSP(void)
{
   uint8_t v = APU.DSP [IAPU.RAM [0xf2] & 0x7f];
   lput(1, v);
   return v ^ ln;
}
void S9xSetAPUDSP(uint8_t b)
{
   APU.DSP [IAPU.RAM [0xf2] & 0x7f] = b;
   IAPU.RAM [0xf3] = b ^ 0x5a;
   lput(2, b | (IAPU.RAM [0xf2] << 8));
}
void S9xSetAPUControl(uint8_t b)   /* the shape of apu.c's */
{
   int32_t i;
   lput(3, b);
   for (i = 0; i < 3; i++)
   {
      if (b & (1 << i))
      {
         if (!APU.TimerEnabled [i])
         {
            APU.Timer [i] = 0;
            IAPU.RAM [0xfd + i] = 0;
            if ((APU.TimerTarget [i] = IAPU.RAM [0xfa + i]) == 0)
               APU.TimerTarget [i] = 0x100;
         }
         APU.TimerEnabled [i] = true;
      }
      else
         APU.TimerEnabled [i] = false;
   }
   if (b & 0x10)
      IAPU.RAM [0xf4] = IAPU.RAM [0xf5] = 0;
   if (b & 0x20)
      IAPU.RAM [0xf6] = IAPU.RAM [0xf7] = 0;
   if (b & 0x80)
   {
      if (!APU.ShowROM)
      {
         memset(&IAPU.RAM [0xffc0], 0xc5, 64);
         APU.ShowROM = true;
      }
   }
   else if (APU.ShowROM)
   {
      APU.ShowROM = false;
      memcpy(&IAPU.RAM [0xffc0], APU.ExtraRAM, 64);
   }
   IAPU.RAM [0xf1] = b;
}

static uint32_t rs;
static uint32_t rnd(void)
{
   rs ^= rs << 13;
   rs ^= rs >> 17;
   rs ^= rs << 5;
   return rs;
}
#define R(n) (rnd() % (uint32_t) (n))

typedef struct { SIAPU i; SAPU a; SCPUState c; SICPU ic; SSettings s; uint32_t lg, ln; } state;
static state s0, s1, s2;
static void save(state* s)
{
   memset(s, 0, sizeof(*s));
   memcpy(&s->i, &IAPU, sizeof(IAPU)); memcpy(&s->a, &APU, sizeof(APU)); memcpy(&s->c, &CPU, sizeof(CPU));
   memcpy(&s->ic, &ICPU, sizeof(ICPU)); s->ic.UNUSED1 = NULL; memcpy(&s->s, &Settings, sizeof(Settings));
   s->lg = lg; s->ln = ln;
}
static void load(const state* s)
{
   memcpy(&IAPU, &s->i, sizeof(IAPU)); memcpy(&APU, &s->a, sizeof(APU)); memcpy(&CPU, &s->c, sizeof(CPU));
   memcpy(&ICPU, &s->ic, sizeof(ICPU)); memcpy(&Settings, &s->s, sizeof(Settings)); lg = s->lg; ln = s->ln;
}

int main(int argc, char** argv)
{
   const uint32_t cases = argc > 1 ? strtoul(argv [1], NULL, 0) : 20000;
   const int32_t only = argc > 3 ? (int32_t) strtoul(argv [3], NULL, 16) : -1;
   uint32_t c, i, marks = 0, stops = 0, targets = 0;
   rs = argc > 2 ? strtoul(argv [2], NULL, 0) * 2654435761u | 1 : 1;
   for (i = 0; i < sizeof(buf); i++)
      buf [i] = rnd() >> 11;
   for (c = 0; c < cases; c++)
   {
      static const uint8_t one [] = { 21, 21, 21, 13, 15, 20 };
      const uint32_t pc = R(8) ? R(0xff00) : R(0x200);
      const uint32_t dp = R(3) == 0, ports = R(3), idle = R(3);
      int32_t n = 0, bias = R(2000), cyc, top;
      uint32_t k, segs;

      IAPU.RAM = buf;
      /* code: 40 instructions from pc on, and the operand pages */
      for (i = 0; i < 100; i++)
      {
         const uint32_t q = R(16);
         buf [(pc + i) & 0xffff] = q < 6 ? rnd() >> 9 : q < 8 && ports ? 0xf0 + R(16) : q < 9 ? 0 : q < 11 ? 0xf6 + R(10)
            : only >= 0 && q < 15 ? (uint32_t) only : rnd() >> 7;
      }
      for (i = 0; i < 8; i++)
         buf [R(0x200)] = rnd() >> 5;
      if (R(4))   /* a loop on a port or a flag: APUShutdown */
      {
         static const uint8_t br [] = { 0xf0, 0xd0, 0x90, 0xb0, 0x10, 0x30, 0x2e, 0xde, 0x50, 0x70 };
         static const uint8_t rd [] = { 0xe4, 0xeb, 0xf8, 0x64, 0x7e, 0x3e, 0x24, 0x44 };
         const uint32_t b = br [R(sizeof(br))], w = (b & 0xf) == 0xe;
         uint8_t* const p = buf + ((pc + (R(2) ? 0 : R(20))) & 0xffff);
         if (p < buf + 0xfff0)
         {
            p [0] = rd [R(sizeof(rd))];
            p [1] = 0xf4 + R(12);
            p [2] = b;
            p [3] = w ? 0xf4 + R(12) : 0xfc;
            p [4] = w ? 0xfb : p [4];
         }
      }
      IAPU.PC = buf + pc;
      IAPU.Registers.P = (rnd() & 0x1c) | (dp ? 0x20 : 0) | (rnd() & 0xc3);
      IAPU.DirectPage = buf + (dp ? 0x100 : 0);
      IAPU.Registers.YA.W = R(4) ? rnd() >> 3 : R(3) * 0xff;
      IAPU.Registers.X = R(3) ? rnd() >> 4 : 0xf0 + R(16);
      IAPU.Registers.S = R(4) ? rnd() >> 6 : R(4) - 2;
      IAPU._Carry = R(2);
      IAPU._Zero = R(3) ? rnd() >> 8 : R(2);
      IAPU._Overflow = R(2);
      IAPU.Bit = R(8); IAPU.Address = R(0x10000);
      IAPU.WaitAddress1 = R(3) ? IAPU.PC : R(2) ? buf + R(0x10000) : NULL;
      IAPU.WaitAddress2 = R(3) ? IAPU.PC + R(4) : NULL;
      IAPU.WaitCounter = R(4);
      IAPU.OneCycle = one [R(sizeof(one))];
      IAPU.TwoCycles = IAPU.OneCycle * 2;
      for (i = 0; i < 256; i++)
         S9xAPUCycles [i] = S9xAPUCycleLengths [i] * IAPU.OneCycle;
      IAPU.APUExecuting = R(12) != 0;
      for (i = 0; i < 4; i++)
         APU.OutPorts [i] = rnd();
      APU.ShowROM = R(2);
      for (i = 0; i < 3; i++)
      {
         APU.TimerEnabled [i] = R(2);
         APU.TimerTarget [i] = R(3) ? 1 + R(256) : 1 + R(3);
         APU.Timer [i] = R(4) ? R(APU.TimerTarget [i]) : R(300);
      }
      Settings.APUEnabled = true;
      Settings.Shutdown = R(8) != 0;
      Settings.H_Max = R(8) ? 1364 : R(1500);
      ICPU.CPUExecuting = true;
      CPU.Cycles = R(1364); CPU.NextEvent = R(1364);
      /* the queue */
      cyc = R(400);
      APU.Cycles = cyc + bias - R(300);
      segs = R(4) ? R(6) : 0;
      ref_rb = spc_rb = bias;
      ref_open = 0;
      top = cyc;
      for (k = 0; k <= segs; k++)
      {
         uint32_t e = R(5) ? R(24) : 0;
         for (; e; e--)
         {
            ref_ring [n++] = top;
            targets++;
            top += R(6) ? 6 + R(40) : R(400);
         }
         if (k < segs)
         {
            spc_seg_t* const g = &ref_seg [k];
            g->end = n;
            g->kind = idle ? R(3) : R(2);
            g->bias = bias;
            g->last = n > ref_open ? ref_ring [n - 1] + bias : (int32_t) rnd();
            g->arg = g->kind == SPC_SEG_IDLE ? top + bias + R(300) : R(2);
            ref_open = n;
            marks++;
            /* later entries of a new bias, in time after this mark */
            if (g->kind == SPC_SEG_HBLANK)
               top -= Settings.H_Max;
            if (g->kind == SPC_SEG_IDLE)
               top = g->arg - bias;
            i = R(500);
            top += bias - (int32_t) i;
            bias = i;
            ref_rb = spc_rb = bias;
         }
      }
      ref_nseg = spc_nseg = segs;
      if (c < cases / 4)   /* the first quarter: exactly one instruction, any opcode */
      {
         segs = ref_nseg = spc_nseg = 0;
         n = 1;
         ref_ring [0] = APU.Cycles - ref_rb;
         IAPU.APUExecuting = true;
         if (only < 0)
            IAPU.PC [0] = c;
      }
      memcpy(spc_ring, ref_ring, n * sizeof(int32_t));
      memcpy(spc_seg, ref_seg, segs * sizeof(spc_seg_t));
      if (segs == 0 && n == 0)
         continue;
      lg = ln = 0;
      memcpy(ram0, buf, sizeof(buf));
      save(&s0);
      ICPU.UNUSED1 = (uint8_t*) (ref_ring + n);
      if (segs == 0 && !(IAPU.APUExecuting && APU.Cycles <= ref_ring [n - 1] + ref_rb))
         continue;
      if (segs) ref_sync_segs(); else ref_sync_run();
      if (ICPU.UNUSED1 != (uint8_t*) ref_ring) { printf("reference ring\n"); return 2; }
      save(&s1);
      stops += s0.i.APUExecuting && !s1.i.APUExecuting;
      memcpy(ram1, buf, sizeof(buf));
      memcpy(buf, ram0, sizeof(buf));
      load(&s0);
      spc_open = 77;
      ICPU.UNUSED1 = (uint8_t*) (spc_ring + n);
      if (segs) spc_sync_segs(); else spc_sync_run();
      i = ICPU.UNUSED1 == (uint8_t*) spc_ring && spc_nseg == 0 && (!segs || spc_open == 0);
      save(&s2);
      if (!i || memcmp(&s1, &s2, sizeof(s1)) || memcmp(buf, ram1, sizeof(buf)))
      {
         const uint8_t *x = (const uint8_t*) &s1, *y = (const uint8_t*) &s2;
         uint32_t j;
         for (i = 0; i < sizeof(s1) && x [i] == y [i]; i++) ;
         for (j = 0; j < sizeof(buf) && buf [j] == ram1 [j]; j++) ;
         printf("DIFF case %u: state byte %u of %u (APU at %u, CPU %u, log %u), RAM %05x; pc %04x op %02x %02x %02x dp %u segs %u; cycles %d/%d\n",
                (unsigned) c, (unsigned) i, (unsigned) sizeof(s1), (unsigned) offsetof(state, a), (unsigned) offsetof(state, c), (unsigned) offsetof(state, lg), (unsigned) j,
                (unsigned) (s0.i.PC - buf), s0.i.PC [0], s0.i.PC [1], s0.i.PC [2], (unsigned) dp, (unsigned) segs, (int) s1.a.Cycles, (int) s2.a.Cycles);
         if (getenv("SPCGEN_TRACE"))
         {
            /* the reference again, with its instructions printed */
            extern int spc_ref_trace;
            memcpy(buf, ram0, sizeof(buf));
            load(&s0);
            ICPU.UNUSED1 = (uint8_t*) (ref_ring + n);
            ref_nseg = segs;
            spc_ref_trace = 1;
            for (i = 0; i <= segs; i++)
               printf("seg %u end %d kind %d bias %d last %d arg %d\n", (unsigned) i, ref_seg [i].end, ref_seg [i].kind, (int) ref_seg [i].bias, (int) ref_seg [i].last, (int) ref_seg [i].arg);
            if (segs) ref_sync_segs(); else ref_sync_run();
         }
         return 1;
      }
   }
   {
      uint32_t lo = ~0u, lc = 0, tot = 0;
      for (i = 0; i < 256; i++)
      {
         tot += spc_cov [i];
         if (spc_cov [i] < lo)
         {
            lo = spc_cov [i];
            lc = i;
         }
      }
      printf("spcgen: %u cases, %u instructions, rarest opcode %02x %u times, %u targets, %u marks, %u stops, 0 differences\n",
             (unsigned) cases, (unsigned) tot, (unsigned) lc, (unsigned) lo, (unsigned) targets, (unsigned) marks, (unsigned) stops);
      return only < 0 && cases >= 20000 && lo < 200 ? 2 : 0;
   }
}

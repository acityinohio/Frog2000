/* SPDX-License-Identifier: MIT
 *
 * test/cpugen.c: differential tests of the generated 65816 interpreter
 * (source/cpu_gen.c of patch 0004) against Snes9x 2005's own one, built for
 * the target with the core's flags and run under qemu-user (test/cpugen.sh).
 * Linked with the tree's cpuops.c, getset.c, globals.c (all -DCPU_TRACE),
 * cpu_gen.c twice (-DCPU_GEN_STEP: cpu_gen_step(); -DCPU_GEN:
 * S9xMainLoop()) and refloop.c (cpuexec.c's dispatcher, renamed
 * S9xMainLoop_Orig by 0004 under -DCPU_GEN, and its four S9xMainLoop_*,
 * verbatim).
 *
 *   step mode  every table entry (E1 M1X1 M1X0 M0X1 M0X0 x 256 opcodes),
 *              N random machine states each: one instruction through the
 *              original (CPU.PCAtOpcodeStart = CPU.PC; CPU.Cycles +=
 *              CPU.MemSpeed; ICPU.S9xOpcodes[*CPU.PC++]) and through
 *              cpu_gen_step().  States: random registers, lazy flags, P
 *              (decimal mode included), D/S/X/Y near wrap points, operand
 *              bytes (decimal digits in A half the time, in the operand
 *              bytes sometimes), memory map (RAM, ROM, write-protected, I/O,
 *              SRAM, BWRAM, C4, open bus; speeds 6/8/12; DMA flag), word
 *              accesses across 4 KiB blocks, WaitAddress at the branch target / opcode,
 *              WaitCounter, CPU.Flags, BranchSkip, Settings.Shutdown, the
 *              SPC700 running or not, SA-1 WaitByte addresses on the stack /
 *              direct page, overclock settings.
 *   loop mode  random machines run "frames" through the original
 *              S9xMainLoop_{SA1,NoSA1}_{SFX,NoSFX} and through the generated
 *              S9xMainLoop().  Stubs for the HBlank processing, the SA-1, the
 *              SPC700 and the I/O handlers raise NMIs and IRQs, set
 *              SCAN_KEYS, move NextEvent, rebase Cycles, run "DMA" (HBlank
 *              processing inside an instruction), toggle the SPC700 and the
 *              SA-1, change Cycles and WaitAddress the way ppu.c does, and
 *              finish the frame.  (With the overclock option on, the
 *              generated S9xMainLoop() is the original one: its handlers are
 *              specialised for ONE_CYCLE 6 / TWO_CYCLES 12.  Step mode still
 *              runs them with overclocked cycles.)
 * Compared after every step / run: CPU, ICPU, OpenBus, the SA-1, APU and
 * IAPU fields the CPU touches, finishedFrame, the memory, and the ordered
 * event log: every bus access (address, value, CPU.Cycles), every I/O
 * handler call with the CPU state it sees (PC, PCAtOpcodeStart, Cycles,
 * WaitAddress), every SPC700 step, IRQ/NMI entry, HBlank and SA-1 call and,
 * in loop mode, the state before every instruction (FROGOS_TRACE_CPU_INSN).
 * The global OpAddress is not compared: the generated core keeps it in a
 * local (gen_65816.py checks that no handler reads it before writing it).
 *
 * Usage: cpugen [-s SEED] [-n STEPS_PER_ENTRY] [-l LOOP_RUNS] [-q]
 * Exit 0 = no difference.
 */
#include "snes9x.h"
#include "memmap.h"
#include "cpuops.h"
#include "ppu.h"
#include "cpuexec.h"
#include "apu.h"
#include "dma.h"
#include "sa1.h"
#include "spc7110.h"
#include "obc1.h"
#include "seta.h"
#include "dsp1.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- what the harness links against */
void cpu_gen_step(void);                 /* cpu_gen.c, -DCPU_GEN_STEP */
void S9xMainLoop(void);                  /* cpu_gen.c, -DCPU_GEN */
void S9xMainLoop_Orig(void);             /* refloop.c: cpuexec.c's S9xMainLoop */

/* libretro.c / frogos_trace.c / spc700.c / spc7110.c symbols */
bool overclock_cycles = false;
int one_c = 4, slow_one_c = 5, two_c = 6;
int frogos_trace_on = 1;
SPC7110Regs s7r;
void (*S9xApuOpcodes[256])(void);     /* S9xAPUCycles: globals.c */

/* ---- deterministic randomness */
static uint64_t rs = 1;
static uint32_t rnd(void)
{
   rs ^= rs >> 12;
   rs ^= rs << 25;
   rs ^= rs >> 27;
   return (uint32_t) ((rs * 0x2545F4914F6CDD1DULL) >> 32);
}
static uint32_t mix(uint32_t a, uint32_t b)
{
   uint32_t h = a * 0x9e3779b1u ^ (b + 0x7f4a7c15u) * 0x85ebca6bu;
   h ^= h >> 15;
   h *= 0x2c1b3c6du;
   h ^= h >> 12;
   h *= 0x297a2d39u;
   h ^= h >> 15;
   return h;
}

/* ---- memory */
#define ARENA_SIZE 0x100000
#define FILLRAM_OFF 0x10000
#define SRAM_OFF    0x30000
#define BWRAM_OFF   0x50000
#define C4RAM_OFF   0x70000
#define PAGES_OFF   0x90000
#define NPAGES      32
#define STEP_PAGES  16
static uint8_t* arena;
static uint8_t* pages;
static uint8_t* apuram;
static uint8_t* save_arena;      /* snapshot */
static uint8_t* ref_arena;       /* reference result */
static int loop_mode;

static uint32_t off(const void* p)
{
   if (!p)
      return 0xffffffffu;
   return (uint32_t) ((const uint8_t*) p - arena);
}

/* ---- event log */
typedef struct
{
   uint32_t t, a, v, c, x, y;
} ev_t;
#define MAXEV (1u << 20)
static ev_t* logs[2];
static ev_t* evlog;
static uint32_t nev;
static uint32_t nevs[2];

static void ev(uint32_t t, uint32_t a, uint32_t v, uint32_t x, uint32_t y)
{
   if (nev < MAXEV)
   {
      ev_t* e = &evlog[nev];
      e->t = t;
      e->a = a;
      e->v = v;
      e->c = (uint32_t) CPU.Cycles;
      e->x = x;
      e->y = y;
   }
   else if (loop_mode)
      finishedFrame = true;   /* runaway: stop the frame, the compare fails */
   nev++;
}

static uint32_t packed_p(void)
{
   uint32_t p = ICPU.Registers.PL & ~(Zero | Negative | Carry | Overflow);
   p |= ICPU._Carry | ((ICPU._Zero == 0) << 1) | (ICPU._Negative & 0x80) | (ICPU._Overflow << 6);
   return p | (ICPU.Registers.P.W & Emulation);
}

/* frogos_trace.h hooks (the core's getset.c / cpuops.c / spc700.h / cpu_gen.c call them) */
void frogos_trace_bus(uint32_t type, uint32_t address, uint32_t value)
{
   ev(type, address, value, 0, 0);
}
void frogos_trace_cpu_insn(void)
{
   ev(0x01, (ICPU.Registers.PB << 16) | (uint16_t) (CPU.PC - CPU.PCBase),
      *CPU.PC | (ICPU.Registers.DB << 8) | (packed_p() << 16),
      ICPU.Registers.A.W | (ICPU.Registers.X.W << 16), ICPU.Registers.Y.W | (ICPU.Registers.S.W << 16));
   ev(0x05, ICPU.Registers.D.W | (OpenBus << 16) | (CPU.WaitingForInterrupt << 24), CPU.Flags,
      (uint32_t) CPU.NextEvent, off(CPU.WaitAddress));
}
void frogos_trace_cpu_int(int nmi)
{
   ev(0x02, nmi, (uint16_t) (CPU.PC - CPU.PCBase), off(CPU.PCAtOpcodeStart), packed_p());
}
void frogos_trace_apu_insn(void)
{
   ev(0x20, (uint32_t) (IAPU.PC - IAPU.RAM), (uint32_t) APU.Cycles, ICPU.CPUExecuting, 0);
}
void frogos_trace_sa1_insn(void) {}
void frogos_trace_sa1_int(int nmi) { (void) nmi; }
void frogos_trace_apu_io(uint32_t type, uint32_t address, uint32_t value) { (void) type; (void) address; (void) value; }
void frogos_trace_init(void) {}
void frogos_trace_video(const void* screen, unsigned w, unsigned h, size_t pitch) { (void) screen; (void) w; (void) h; (void) pitch; }
void frogos_trace_audio(const int16_t* samples, size_t frames) { (void) samples; (void) frames; }
void frogos_trace_frame_end(void) {}

/* ---- stubs with side effects: deterministic in (seed, call number) */
static uint32_t io_seed, io_n, hb_seed, hb_n, sa1_seed, sa1_n, apu_seed, apu_n;
static int hb_left;

static void hblank(int sfx);

/* Every I/O handler logs what it sees (the generated core must have spilled
 * PC, PCAtOpcodeStart and Cycles) and may then act like ppu.c / dma.c. */
static uint32_t io(uint32_t kind, uint32_t a, uint32_t v)
{
   uint32_t h = mix(io_seed ^ (kind << 24) ^ a, io_n++);
   ev(0x30 + kind, a, v, (uint32_t) (CPU.PC - CPU.PCBase), off(CPU.PCAtOpcodeStart));
   ev(0x3f, off(CPU.WaitAddress), CPU.Flags, (uint32_t) CPU.NextEvent, CPU.InDMA);
   if ((h & 0x700) == 0x100)
      CPU.Cycles += overclock_cycles ? one_c : 6;       /* ppu.c:980 */
   if ((h & 0x3000) == 0x1000)
      CPU.WaitAddress = CPU.PCAtOpcodeStart;            /* ppu.c:959 */
   if ((h & 0x70000) == 0x10000)
      CPU.NextEvent = CPU.Cycles + (h >> 24);           /* S9xReschedule */
   if ((h & 0x700000) == 0x100000)
   {
      CPU.IRQActive |= 1;                               /* S9xSetIRQ */
      CPU.Flags |= IRQ_PENDING_FLAG;
      CPU.IRQCycleCount = (h >> 27) & 1 ? 3 : 0;
   }
   if (loop_mode && (h & 0x7000000) == 0x1000000)
   {
      CPU.InDMA = true;                                 /* S9xDoDMA */
      CPU.Cycles += 8 * ((h >> 28) + 1);
      APU_EXECUTE();
      while (CPU.Cycles > CPU.NextEvent && !finishedFrame)
         hblank(Settings.SuperFX);
      CPU.InDMA = false;
   }
   return h;
}

uint8_t S9xGetPPU(uint16_t a) { return io(0, a, 0) >> 8; }
void S9xSetPPU(uint8_t b, uint16_t a) { io(1, a, b); }
uint8_t S9xGetCPU(uint16_t a) { return io(2, a, 0) >> 8; }
void S9xSetCPU(uint8_t b, uint16_t a) { io(3, a, b); }
uint8_t S9xGetDSP(uint16_t a) { return io(4, a, 0) >> 8; }
void S9xSetDSP(uint8_t b, uint16_t a) { io(5, a, b); }
uint8_t S9xGetC4(uint16_t a) { return io(6, a, 0) >> 8; }
void S9xSetC4(uint8_t b, uint16_t a) { io(7, a, b); }
uint8_t S9xGetSPC7110(uint16_t a) { return io(8, a, 0) >> 8; }
uint8_t S9xGetSPC7110Byte(uint32_t a) { return io(9, a, 0) >> 8; }
uint8_t GetOBC1(uint16_t a) { return io(10, a, 0) >> 8; }
void SetOBC1(uint8_t b, uint16_t a) { io(11, a, b); }
uint8_t S9xGetSetaDSP(uint32_t a) { return io(12, a, 0) >> 8; }
void S9xSetSetaDSP(uint8_t b, uint32_t a) { io(13, a, b); }
uint8_t S9xGetST018(uint32_t a) { return io(14, a, 0) >> 8; }
void S9xSetST018(uint8_t b, uint32_t a) { io(15, a, b); }
uint8_t* Get7110BasePtr(uint32_t a) { (void) a; return arena + SRAM_OFF; }
uint8_t* GetMemPointerOBC1(uint32_t a) { (void) a; return arena + SRAM_OFF; }

/* The SPC700: every opcode is this stub (spc700.c's APUShutdown included). */
static void apu_op(void)
{
   uint32_t h = mix(apu_seed, apu_n++);
   ev(0x42, (uint32_t) (IAPU.PC - IAPU.RAM), (uint32_t) APU.Cycles, ICPU.CPUExecuting, (uint32_t) CPU.NextEvent);
   IAPU.PC++;
   if (IAPU.PC - IAPU.RAM > 0xf000)
      IAPU.PC = IAPU.RAM + (h & 0xfff);
   if (Settings.Shutdown && (h % 5) == 0)
   {
      if (!ICPU.CPUExecuting)
         APU.Cycles = CPU.Cycles = CPU.NextEvent;
      else if ((h % 3) == 0)
         IAPU.APUExecuting = false;
   }
}

/* cpuexec.c's S9xDoHBlankProcessing_* (loop mode only) */
static void hblank(int sfx)
{
   uint32_t h = mix(hb_seed, hb_n++);
   ev(0x40 + sfx, (uint32_t) CPU.NextEvent, h, (uint32_t) (CPU.PC - CPU.PCBase), off(CPU.PCAtOpcodeStart));
   if (h & 1)
   {
      CPU.Cycles -= 1364;
      CPU.NextEvent -= 1364;
      if (IAPU.APUExecuting)
         APU.Cycles -= 1364;
      else
         APU.Cycles = 0;
   }
   CPU.NextEvent += 40 + (h >> 4) % 700;
   if ((h & 0x30) == 0x10)
   {
      CPU.Flags |= NMI_FLAG;
      CPU.NMICycleCount = 1 + ((h >> 8) & 3);
   }
   if ((h & 0xc0) == 0x40)
   {
      CPU.IRQActive |= 1;
      CPU.Flags |= IRQ_PENDING_FLAG;
      CPU.IRQCycleCount = (h >> 10) & 1 ? 3 : 0;
      if (CPU.WaitingForInterrupt)
      {
         CPU.IRQCycleCount = 0;
         CPU.WaitingForInterrupt = false;
         CPU.PC++;
      }
   }
   else if ((h & 0xc0) == 0x80)
   {
      CPU.IRQActive = 0;
      CPU.Flags &= ~IRQ_PENDING_FLAG;
   }
   if ((h & 0x700) == 0x100)
      CPU.Flags |= SCAN_KEYS_FLAG;
   if ((h & 0x3800) == 0x800)
   {
      IAPU.APUExecuting = !IAPU.APUExecuting;
      if (IAPU.APUExecuting)
         APU.Cycles = CPU.Cycles - (h >> 26);
   }
   if (Settings.SA1 && (h & 0xc000) == 0x4000)
      SA1.Executing = !SA1.Executing;
   CPU.V_Counter++;
   if (--hb_left <= 0)
      finishedFrame = true;
}
void S9xDoHBlankProcessing_SFX(void) { hblank(1); }
void S9xDoHBlankProcessing_NoSFX(void) { hblank(0); }

void S9xSA1MainLoop(void)
{
   uint32_t h = mix(sa1_seed, sa1_n++);
   ev(0x41, SA1.Executing, h, (uint32_t) (CPU.PC - CPU.PCBase), off(CPU.PCAtOpcodeStart));
   if ((h & 7) == 0)
      SA1.Executing = false;
   if ((h & 0x38) == 0x8)
   {
      CPU.IRQActive |= 2;
      CPU.Flags |= IRQ_PENDING_FLAG;
   }
}

/* ---- machine state */
static const int special_maps[] = {
   MAP_PPU, MAP_CPU, MAP_DSP, MAP_LOROM_SRAM, MAP_HIROM_SRAM, MAP_NONE, MAP_C4,
   MAP_BWRAM, MAP_SA1RAM, MAP_SPC7110_ROM, MAP_SPC7110_DRAM, MAP_RONLY_SRAM,
   MAP_OBC_RAM, MAP_SETA_DSP, MAP_SETA_RISC
};
/* step mode: the ones whose getset.c footprint is bounded (see snapshots) */
static const int step_maps[] = {
   MAP_PPU, MAP_CPU, MAP_DSP, MAP_LOROM_SRAM, MAP_NONE, MAP_C4, MAP_BWRAM, MAP_OBC_RAM
};

static void setup_map(int npages, int step)
{
   int k;
   static const uint8_t speeds[3] = {6, 8, 12};
   for (k = 0; k < MEMMAP_NUM_BLOCKS; k++)
   {
      uint32_t r = rnd() % 100;
      uint8_t* p = pages + (rnd() % npages) * 0x1000 - ((k & 0xf) << 12);
      Memory.BlockIsRAM[k] = 0;
      if (r < 50)
      {
         Memory.Map[k] = Memory.WriteMap[k] = p;
         Memory.BlockIsRAM[k] = 1;
      }
      else if (r < 68)
      {
         Memory.Map[k] = p;
         Memory.WriteMap[k] = (uint8_t*) MAP_NONE;
      }
      else if (r < 74)
         Memory.Map[k] = Memory.WriteMap[k] = p;
      else
      {
         int t = step ? step_maps[rnd() % (sizeof step_maps / sizeof step_maps[0])]
                      : special_maps[rnd() % (sizeof special_maps / sizeof special_maps[0])];
         Memory.Map[k] = (uint8_t*) (intptr_t) t;
         Memory.WriteMap[k] = (rnd() & 3) ? (uint8_t*) (intptr_t) t : (uint8_t*) (intptr_t) MAP_PPU;
      }
      Memory.MemorySpeed[k] = speeds[rnd() % 3];
   }
   Memory.SRAMMask = step ? 0x1fff : ((rnd() & 1) ? 0x7fff : 0x1fff);
}

typedef struct
{
   SCPUState cpu;
   SICPU icpu;
   SSA1 sa1;
   SAPU apu;
   SIAPU iapu;
   uint8_t openbus;
   bool ff;
} state_t;

static void save_state(state_t* s)
{
   s->cpu = CPU;
   s->icpu = ICPU;
   s->sa1 = SA1;
   s->apu = APU;
   s->iapu = IAPU;
   s->openbus = OpenBus;
   s->ff = finishedFrame;
}
static void load_state(const state_t* s)
{
   CPU = s->cpu;
   ICPU = s->icpu;
   SA1 = s->sa1;
   APU = s->apu;
   IAPU = s->iapu;
   OpenBus = s->openbus;
   finishedFrame = s->ff;
}

/* memory regions a step can touch (step_maps, SRAMMask 0x1fff, 16 pages) */
typedef struct { uint32_t off, len; } region_t;
static const region_t step_regions[] = {
   {PAGES_OFF, STEP_PAGES * 0x1000 + 16},
   {SRAM_OFF, 0x2000},
   {BWRAM_OFF - 0x6000, 0x8000},
   {FILLRAM_OFF + 0x2200, 0x20},
};
#define NREG (sizeof step_regions / sizeof step_regions[0])

static void mem_save(uint8_t* to)
{
   unsigned i;
   if (loop_mode)
      memcpy(to, arena, ARENA_SIZE);
   else
      for (i = 0; i < NREG; i++)
         memcpy(to + step_regions[i].off, arena + step_regions[i].off, step_regions[i].len);
}
static void mem_load(const uint8_t* from)
{
   unsigned i;
   if (loop_mode)
      memcpy(arena, from, ARENA_SIZE);
   else
      for (i = 0; i < NREG; i++)
         memcpy(arena + step_regions[i].off, from + step_regions[i].off, step_regions[i].len);
}
static long mem_diff(const uint8_t* ref)
{
   uint32_t i;
   for (i = 0; i < ARENA_SIZE; i++)
      if (arena[i] != ref[i])
         return (long) i;
   return -1;
}

static void reset_stubs(uint32_t seed, int frames_hb)
{
   io_seed = seed;
   hb_seed = seed * 3 + 1;
   sa1_seed = seed * 5 + 2;
   apu_seed = seed * 7 + 3;
   io_n = hb_n = sa1_n = apu_n = 0;
   hb_left = frames_hb;
}

/* ---- comparison */
static int quiet;
static const char* what;

#define CMPF(s, f) do { if (memcmp(&a->s.f, &b->s.f, sizeof a->s.f)) { \
   printf("  %s.%s differs: ref ", #s, #f); dumpv(&a->s.f, sizeof a->s.f); \
   printf(" gen "); dumpv(&b->s.f, sizeof b->s.f); printf("\n"); bad = 1; } } while (0)

static void dumpv(const void* p, size_t n)
{
   const uint8_t* b = p;
   size_t i;
   if (n == sizeof(void*) && (n != 4 || 1))
   {
      uint8_t* q;
      memcpy(&q, p, sizeof q);
      if (n == sizeof q && (q == NULL || (q >= arena - 0x100000 && q < arena + 2 * ARENA_SIZE)))
      {
         printf("arena%+ld", q ? (long) (q - arena) : 0L);
         if (!q)
            printf("(NULL)");
         return;
      }
   }
   printf("0x");
   for (i = n; i-- > 0;)
      printf("%02x", b[i]);
}

static int cmp_state(const state_t* a, const state_t* b)
{
   int bad = 0;
   CMPF(cpu, Flags); CMPF(cpu, BranchSkip); CMPF(cpu, NMIActive); CMPF(cpu, IRQActive);
   CMPF(cpu, WaitingForInterrupt); CMPF(cpu, InDMA); CMPF(cpu, WhichEvent);
   CMPF(cpu, PC); CMPF(cpu, PCBase); CMPF(cpu, PCAtOpcodeStart); CMPF(cpu, WaitAddress);
   CMPF(cpu, WaitCounter); CMPF(cpu, Cycles); CMPF(cpu, NextEvent); CMPF(cpu, V_Counter);
   CMPF(cpu, MemSpeed); CMPF(cpu, MemSpeedx2); CMPF(cpu, FastROMSpeed); CMPF(cpu, SRAMModified);
   CMPF(cpu, NMICycleCount); CMPF(cpu, IRQCycleCount);
   CMPF(icpu, S9xOpcodes); CMPF(icpu, Registers.PB); CMPF(icpu, Registers.DB);
   CMPF(icpu, Registers.P.W); CMPF(icpu, Registers.A.W); CMPF(icpu, Registers.D.W);
   CMPF(icpu, Registers.S.W); CMPF(icpu, Registers.X.W); CMPF(icpu, Registers.Y.W);
   CMPF(icpu, Registers.PC); CMPF(icpu, _Carry); CMPF(icpu, _Zero); CMPF(icpu, _Negative);
   CMPF(icpu, _Overflow); CMPF(icpu, CPUExecuting); CMPF(icpu, ShiftedPB); CMPF(icpu, ShiftedDB);
   CMPF(sa1, Executing); CMPF(sa1, WaitCounter);
   CMPF(apu, Cycles);
   CMPF(iapu, PC); CMPF(iapu, APUExecuting);
   CMPF(cpu, Flags);
   if (a->openbus != b->openbus)
   {
      printf("  OpenBus differs: ref %02x gen %02x\n", a->openbus, b->openbus);
      bad = 1;
   }
   if (a->ff != b->ff)
   {
      printf("  finishedFrame differs: ref %d gen %d\n", a->ff, b->ff);
      bad = 1;
   }
   return bad;
}

static void print_ev(const char* tag, uint32_t i, const ev_t* e)
{
   printf("  %s #%u t=%02x a=%08x v=%08x cyc=%u x=%08x y=%08x\n", tag, i, e->t, e->a, e->v, e->c, e->x, e->y);
}

static int cmp_logs(void)
{
   uint32_t n = nevs[0] < nevs[1] ? nevs[0] : nevs[1], i, j;
   if (n > MAXEV)
      n = MAXEV;
   for (i = 0; i < n; i++)
      if (memcmp(&logs[0][i], &logs[1][i], sizeof(ev_t)))
         break;
   if (i == n && nevs[0] == nevs[1])
      return 0;
   printf("  event log differs at #%u (ref %u events, gen %u)\n", i, nevs[0], nevs[1]);
   for (j = i > 6 ? i - 6 : 0; j < i + 3; j++)
   {
      if (j < nevs[0] && j < MAXEV)
         print_ev("ref", j, &logs[0][j]);
      if (j < nevs[1] && j < MAXEV && j >= i)
         print_ev("gen", j, &logs[1][j]);
   }
   return 1;
}

/* ---- step mode */
static SOpcodes* const tabs[5] = {S9xOpcodesE1, S9xOpcodesM1X1, S9xOpcodesM1X0, S9xOpcodesM0X1, S9xOpcodesM0X0};
static const char* const tabname[5] = {"E1", "M1X1", "M1X0", "M0X1", "M0X0"};

static uint8_t* host_of(uint32_t addr)   /* readable host byte for a SNES address, or NULL */
{
   uint8_t* p = Memory.Map[(addr >> MEMMAP_SHIFT) & MEMMAP_MASK];
   return p >= (uint8_t*) MAP_LAST ? p + (addr & 0xffff) : NULL;
}

static uint16_t pick16(void)
{
   switch (rnd() % 8)
   {
   case 0: return 0;
   case 1: return 0xffff;
   case 2: return 0x00ff + (rnd() % 3) - 1;
   case 3: return 0x0fff + (rnd() % 3) - 1;
   case 4: return 0x8000 + (rnd() % 3) - 1;
   default: return (uint16_t) rnd();
   }
}

static uint16_t bcd16(void)   /* four random decimal digits (decimal-mode cases) */
{
   uint32_t r = rnd();
   return (uint16_t) ((r % 10) | (r / 10 % 10) << 4 | (r / 100 % 10) << 8 | (r / 1000 % 10) << 12);
}

static void setup_step(int t, int op)
{
   int k;
   uint32_t a;
   uint8_t* pc;
   /* the opcode, somewhere directly mapped (not in the last 4 bytes of the pages) */
   for (;;)
   {
      k = rnd() % MEMMAP_NUM_BLOCKS;
      if (Memory.Map[k] < (uint8_t*) MAP_LAST)
         continue;
      a = (k << 12) | (rnd() & 0xfff);
      if ((rnd() & 3) == 0)
         a = (k << 12) | (0xffc + (rnd() & 3));     /* operands across the block end */
      pc = Memory.Map[k] + (a & 0xffff);
      if (pc + 4 <= pages + STEP_PAGES * 0x1000 + 16 && pc >= pages)
         break;
   }
   pc[0] = (uint8_t) op;
   pc[1] = rnd();
   pc[2] = rnd();
   pc[3] = rnd();
   if ((rnd() & 3) == 0)
      pc[1] = (rnd() & 1) ? 0xff : 0xfe;
   else if ((rnd() & 3) == 0)
   {
      uint16_t b = bcd16();   /* a decimal immediate operand */
      pc[1] = (uint8_t) b;
      pc[2] = b >> 8;
   }

   memset(&CPU, 0, sizeof CPU);
   memset(&ICPU, 0, sizeof ICPU);
   ICPU.Registers.PB = a >> 16;
   ICPU.ShiftedPB = a & 0xff0000;
   S9xSetPCBase(a);
   ICPU.Registers.DB = (rnd() & 1) ? rnd() : (rnd() & 1) ? 0x7e : 0;
   ICPU.ShiftedDB = ICPU.Registers.DB << 16;
   ICPU.Registers.A.W = (rnd() & 1) ? bcd16() : pick16();
   ICPU.Registers.X.W = pick16();
   ICPU.Registers.Y.W = pick16();
   ICPU.Registers.D.W = (rnd() & 3) == 0 ? 0 : pick16();
   ICPU.Registers.S.W = pick16();
   ICPU.Registers.P.W = rnd() & 0xff;
   ICPU._Carry = rnd() & 1;
   ICPU._Zero = (rnd() & 3) ? rnd() : 0;
   ICPU._Negative = rnd();
   ICPU._Overflow = rnd() & 1;
   if (t == 0)
   {
      ICPU.Registers.P.W |= Emulation | MemoryFlag | IndexFlag;
      ICPU.Registers.SH = 1;
   }
   else
   {
      ICPU.Registers.P.W &= ~(MemoryFlag | IndexFlag);
      if (t == 1 || t == 2)
         ICPU.Registers.P.W |= MemoryFlag;
      if (t == 1 || t == 3)
         ICPU.Registers.P.W |= IndexFlag;
   }
   if (CheckIndex() && (rnd() & 7))
   {
      ICPU.Registers.XH = 0;
      ICPU.Registers.YH = 0;
   }
   if ((op == 0xc9 || op == 0xe0 || op == 0xc0) && (rnd() & 3) == 0)
   {
      /* CMP/CPX/CPY #imm with the register's own value (carry and zero of
         equality), or one beside it: random 16-bit operands never meet */
      uint16_t v = op == 0xc9 ? ICPU.Registers.A.W : op == 0xe0 ? ICPU.Registers.X.W : ICPU.Registers.Y.W;
      if ((rnd() & 3) == 0)
         v += (rnd() & 1) ? 1 : -1;
      pc[1] = (uint8_t) v;
      pc[2] = v >> 8;
   }
   ICPU.S9xOpcodes = tabs[t];
   ICPU.CPUExecuting = true;
   OpenBus = rnd();

   CPU.Cycles = rnd() % 200000;
   CPU.NextEvent = CPU.Cycles + (long) (rnd() % 2000) - 100;
   CPU.V_Counter = rnd() % 262;
   CPU.WaitCounter = rnd() % 4;
   CPU.Flags = (rnd() & 1) ? 0 : (rnd() & 1) ? NMI_FLAG : (rnd() & 1) ? IRQ_PENDING_FLAG : NMI_FLAG | IRQ_PENDING_FLAG;
   CPU.BranchSkip = (rnd() & 3) == 0;
   CPU.WaitingForInterrupt = (rnd() & 15) == 0;
   CPU.InDMA = (rnd() & 7) == 0;
   CPU.IRQActive = rnd() & 3;
   CPU.FastROMSpeed = 6;
   switch (rnd() % 4)
   {
   case 0: CPU.WaitAddress = NULL; break;
   case 1: CPU.WaitAddress = pc; break;
   case 2: CPU.WaitAddress = pc + 2; break;
   default:
      /* the branch target of a relative branch (and of the STP/WDM speed hacks) */
      CPU.WaitAddress = CPU.PCBase + ((int32_t) (pc + 2 - CPU.PCBase) + (int8_t) pc[1]) % 0x10000;
      break;
   }
   CPU.PCAtOpcodeStart = (rnd() & 1) ? NULL : pc;
   Settings.Shutdown = (rnd() & 3) != 0;
   Settings.SA1 = rnd() & 1;
   Settings.DisableIRQ = false;

   SA1.Executing = rnd() & 1;
   SA1.WaitCounter = rnd() % 3;
   SA1.S9xOpcodes = (rnd() & 1) ? S9xOpcodesE1 : NULL;
   switch (rnd() % 4)
   {
   case 0: SA1.WaitByteAddress1 = NULL; break;
   case 1: SA1.WaitByteAddress1 = host_of(ICPU.Registers.S.W); break;
   case 2: SA1.WaitByteAddress1 = host_of((ICPU.Registers.S.W - 1) & 0xffff); break;
   default: SA1.WaitByteAddress1 = host_of(ICPU.ShiftedDB + ((pc[2] << 8) | pc[1])); break;
   }
   switch (rnd() % 3)
   {
   case 0: SA1.WaitByteAddress2 = NULL; break;
   case 1: SA1.WaitByteAddress2 = host_of((pc[1] + ICPU.Registers.D.W) & 0xffff); break;
   default: SA1.WaitByteAddress2 = host_of(ICPU.ShiftedDB + ((pc[2] << 8) | pc[1]) + ICPU.Registers.X.W); break;
   }
   IAPU.APUExecuting = rnd() & 1;
   IAPU.RAM = apuram;
   IAPU.PC = apuram + (rnd() % 0xf000);
   APU.Cycles = CPU.NextEvent - (long) (rnd() % 300);
   finishedFrame = false;
}

static int step_case(int t, int op, uint32_t seed)
{
   static state_t s0, sr, sg;
   int bad;
   long d;
   setup_step(t, op);
   save_state(&s0);
   mem_save(save_arena);

   evlog = logs[0];
   nev = 0;
   reset_stubs(seed, 1 << 30);
   CPU.PCAtOpcodeStart = CPU.PC;
   CPU.Cycles += CPU.MemSpeed;
   (*ICPU.S9xOpcodes[*CPU.PC++].S9xOpcode)();
   nevs[0] = nev;
   save_state(&sr);
   mem_save(ref_arena);

   load_state(&s0);
   mem_load(save_arena);
   evlog = logs[1];
   nev = 0;
   reset_stubs(seed, 1 << 30);
   cpu_gen_step();
   nevs[1] = nev;
   save_state(&sg);

   bad = cmp_state(&sr, &sg);
   bad |= cmp_logs();
   d = -1;
   {
      unsigned i;
      for (i = 0; i < NREG && d < 0; i++)
         if (memcmp(arena + step_regions[i].off, ref_arena + step_regions[i].off, step_regions[i].len))
         {
            uint32_t j;
            for (j = 0; j < step_regions[i].len; j++)
               if (arena[step_regions[i].off + j] != ref_arena[step_regions[i].off + j])
               {
                  d = step_regions[i].off + j;
                  break;
               }
         }
   }
   if (d >= 0)
   {
      printf("  memory differs at arena+0x%lx: ref %02x gen %02x\n", d, ref_arena[d], arena[d]);
      bad = 1;
   }
   if (bad)
   {
      printf("STEP DIFF: table %s opcode %02x (%s) seed %u; start PB:PC %02x:%04x bytes %02x %02x %02x %02x "
             "P=%03x A=%04x X=%04x Y=%04x S=%04x D=%04x DB=%02x Cycles=%ld Next=%ld Flags=%x Shutdown=%d\n",
             tabname[t], op, what, seed, s0.icpu.Registers.PB, (unsigned) (s0.cpu.PC - s0.cpu.PCBase),
             s0.cpu.PC[0], s0.cpu.PC[1], s0.cpu.PC[2], s0.cpu.PC[3], s0.icpu.Registers.P.W,
             s0.icpu.Registers.A.W, s0.icpu.Registers.X.W, s0.icpu.Registers.Y.W, s0.icpu.Registers.S.W,
             s0.icpu.Registers.D.W, s0.icpu.Registers.DB, s0.cpu.Cycles, s0.cpu.NextEvent, s0.cpu.Flags,
             Settings.Shutdown);
   }
   /* continue from the generated result (memory identical) */
   load_state(&sg);
   return bad;
}

/* ---- loop mode */
static int loop_run(uint32_t seed)
{
   static state_t s0, sr, sg;
   int bad, hbs, k;
   uint32_t a;
   loop_mode = 1;
   rs = seed * 0x9E3779B97F4A7C15ULL + 1;
   for (k = 0; k < ARENA_SIZE; k += 4)
   {
      uint32_t r = rnd();
      memcpy(arena + k, &r, 4);
   }
   setup_map(NPAGES, 0);
   memset(&CPU, 0, sizeof CPU);
   memset(&ICPU, 0, sizeof ICPU);
   do
   {
      k = rnd() % MEMMAP_NUM_BLOCKS;
   } while (Memory.Map[k] < (uint8_t*) MAP_LAST);
   a = (k << 12) | (rnd() & 0xfff);
   ICPU.Registers.PB = a >> 16;
   ICPU.ShiftedPB = a & 0xff0000;
   S9xSetPCBase(a);
   ICPU.Registers.DB = rnd();
   ICPU.ShiftedDB = ICPU.Registers.DB << 16;
   ICPU.Registers.A.W = rnd();
   ICPU.Registers.X.W = rnd();
   ICPU.Registers.Y.W = rnd();
   ICPU.Registers.D.W = (rnd() & 1) ? 0 : rnd();
   ICPU.Registers.S.W = 0x1ff;
   ICPU.Registers.P.W = (rnd() & 0xff) | ((rnd() & 1) ? Emulation : 0);
   if (CheckEmulation())
      ICPU.Registers.P.W |= MemoryFlag | IndexFlag;
   S9xUnpackStatus();
   S9xFixCycles();
   if (CheckIndex())
   {
      ICPU.Registers.XH = 0;
      ICPU.Registers.YH = 0;
   }
   ICPU.CPUExecuting = true;
   OpenBus = rnd();
   CPU.Cycles = rnd() % 1364;
   CPU.NextEvent = CPU.Cycles + rnd() % 400;
   CPU.Flags = (rnd() & 3) ? 0 : NMI_FLAG;
   CPU.NMICycleCount = 1 + rnd() % 3;
   CPU.FastROMSpeed = 6;
   Settings.Shutdown = (rnd() & 3) != 0;
   Settings.SA1 = rnd() & 1;
   Settings.SuperFX = rnd() & 1;
   Settings.DisableIRQ = (rnd() & 7) == 0;
   overclock_cycles = (rnd() & 3) == 0;
   SA1.Executing = rnd() & 1;
   SA1.S9xOpcodes = (rnd() & 1) ? S9xOpcodesE1 : NULL;
   SA1.WaitByteAddress1 = host_of(0x1fe);
   SA1.WaitByteAddress2 = host_of(rnd() & 0xffff);
   IAPU.APUExecuting = rnd() & 1;
   IAPU.RAM = apuram;
   IAPU.PC = apuram + (rnd() % 0xf000);
   APU.Cycles = CPU.Cycles - (long) (rnd() % 100);
   finishedFrame = false;
   hbs = 20 + rnd() % 300;
   save_state(&s0);
   mem_save(save_arena);

   evlog = logs[0];
   nev = 0;
   reset_stubs(seed, hbs);
   S9xMainLoop_Orig();   /* cpuexec.c's S9xMainLoop: one of the four */
   nevs[0] = nev;
   save_state(&sr);
   mem_save(ref_arena);

   load_state(&s0);
   mem_load(save_arena);
   evlog = logs[1];
   nev = 0;
   reset_stubs(seed, hbs);
   S9xMainLoop();
   nevs[1] = nev;
   save_state(&sg);

   bad = cmp_state(&sr, &sg);
   bad |= cmp_logs();
   {
      long d = mem_diff(ref_arena);
      if (d >= 0)
      {
         printf("  memory differs at arena+0x%lx: ref %02x gen %02x\n", d, ref_arena[d], arena[d]);
         bad = 1;
      }
   }
   if (bad)
      printf("LOOP DIFF: seed %u (SA1=%d SuperFX=%d Shutdown=%d overclock=%d, %u events)\n",
             seed, Settings.SA1, Settings.SuperFX, Settings.Shutdown, overclock_cycles, nevs[0]);
   else if (!quiet)
      printf("loop seed %u: %u events, %u frames ok (SA1=%d SFX=%d Shutdown=%d oc=%d)\n",
             seed, nevs[0], hbs, Settings.SA1, Settings.SuperFX, Settings.Shutdown, overclock_cycles);
   if (nevs[0] >= MAXEV)
      printf("  (event log full: run truncated)\n");
   loop_mode = 0;
   return bad;
}

int main(int argc, char** argv)
{
   uint32_t seed = 1, steps = 20, loops = 50, i;
   int t, op, fails = 0, k;
   uint64_t cases = 0;
   for (k = 1; k < argc; k++)
   {
      if (!strcmp(argv[k], "-s") && k + 1 < argc)
         seed = strtoul(argv[++k], NULL, 0);
      else if (!strcmp(argv[k], "-n") && k + 1 < argc)
         steps = strtoul(argv[++k], NULL, 0);
      else if (!strcmp(argv[k], "-l") && k + 1 < argc)
         loops = strtoul(argv[++k], NULL, 0);
      else if (!strcmp(argv[k], "-q"))
         quiet = 1;
      else
      {
         fprintf(stderr, "usage: cpugen [-s SEED] [-n STEPS_PER_ENTRY] [-l LOOP_RUNS] [-q]\n");
         return 2;
      }
   }
   arena = calloc(1, ARENA_SIZE);
   save_arena = calloc(1, ARENA_SIZE);
   ref_arena = calloc(1, ARENA_SIZE);
   apuram = calloc(1, 0x10100);
   logs[0] = calloc(MAXEV, sizeof(ev_t));
   logs[1] = calloc(MAXEV, sizeof(ev_t));
   if (!arena || !save_arena || !ref_arena || !apuram || !logs[0] || !logs[1])
      return 2;
   pages = arena + PAGES_OFF;
   Memory.FillRAM = arena + FILLRAM_OFF;
   Memory.SRAM = arena + SRAM_OFF;
   Memory.BWRAM = arena + BWRAM_OFF;
   Memory.C4RAM = arena + C4RAM_OFF;
   for (k = 0; k < 256; k++)
   {
      S9xApuOpcodes[k] = apu_op;
      S9xAPUCycles[k] = 1 + (mix(k, 99) % 30);
   }

   /* step mode: epochs of one map / overclock setting */
   rs = seed * 0x9E3779B97F4A7C15ULL + 7;
   for (k = 0; k < ARENA_SIZE; k += 4)
   {
      uint32_t r = rnd();
      memcpy(arena + k, &r, 4);
   }
   for (i = 0; i < steps; i++)
   {
      if (i % 4 == 0)
      {
         setup_map(STEP_PAGES, 1);
         overclock_cycles = (rnd() & 3) == 0;
         one_c = (rnd() & 1) ? 4 : 3;
         two_c = (rnd() & 1) ? 6 : 3;
      }
      for (t = 0; t < 5; t++)
         for (op = 0; op < 256; op++)
         {
            uint32_t cs = mix(seed, (uint32_t) cases);
            what = "";
            cases++;
            if (step_case(t, op, cs))
            {
               if (++fails >= 10)
               {
                  printf("too many differences\n");
                  return 1;
               }
            }
         }
   }
   printf("step: %llu cases (%u per table entry), %d differing\n", (unsigned long long) cases, steps, fails);

   for (i = 0; i < loops; i++)
      if (loop_run(seed * 1000 + i))
      {
         if (++fails >= 10)
            break;
      }
   printf("loop: %u runs, %d differing in total\n", loops, fails);
   return fails ? 1 : 0;
}

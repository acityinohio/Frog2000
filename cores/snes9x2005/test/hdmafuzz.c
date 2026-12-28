/* SPDX-License-Identifier: MIT
 *
 * test/hdmafuzz.c CASES SEED: S9xDoHDMA of patch 0024 against the function it
 * replaced (ref_hdma below, the text of patch 0023's tree), both with the
 * tree's own S9xSetPPU (ppu.c).  The flushes and the APU port hook are
 * stand-ins (and spc_trace_port) that log what they are called with; S9xFlushFixed does what a
 * deferral does (records the colour up to CurrentLine), and logs nothing when
 * it was already done for the line.  After every line PPU, IPPU, CPU, DMA,
 * the HDMA pointers, FillRAM, WRAM, VRAM, the log and the returned channel
 * mask are compared.  test/hdmafuzz.sh builds and runs it. */
#include "ppu.c"
#include "dma.c"
#include <stdio.h>

static uint8_t fill [0x8000 + 64], bus [0x10000 + 1024], wram [0x20000], vram [0x10000], tcd [3][4096];
static uint8_t aram [0x100];
static uint32_t lg [4096], ln;
static void lput(uint32_t a, uint32_t b)
{
   if (ln < 4096)
      lg [ln++] = a * 0x01000193u ^ b;
}
static uint32_t phash(void)
{
   const uint8_t* p = (const uint8_t*) &PPU;
   uint32_t h = 0x811c9dc5u, i;
   for (i = 0; i < sizeof(PPU); i++)
      h = (h ^ p [i]) * 0x01000193u;
   for (i = 0x2100; i < 0x2134; i++)
      h = (h ^ fill [i]) * 0x01000193u;
   return h ^ CPU.Cycles;
}
uint32_t S9xFixedFrom, S9xFlushDefer, S9xFlushSegs;
void S9xUpdateScreen(void) { lput(1, phash()); IPPU.PreviousLine = IPPU.CurrentLine; S9xFixedFrom = 0; S9xFlushSegs = 0; }
void S9xFlushMaterialize(void) { lput(2, phash()); S9xFlushDefer = 0; S9xFixedFrom = 0; S9xFlushSegs = 0; IPPU.PreviousLine = IPPU.CurrentLine; }
void S9xFlushWindow(uint32_t w) { lput(3 + w, phash()); }
void S9xFlushFixed(void)
{
   if (IPPU.PreviousLine == IPPU.CurrentLine)
      return;
   if (IPPU.OBJChanged)
   {
      lput(6, phash());
      S9xFlushDefer = 0;
      S9xUpdateScreen();
      return;
   }
   if (S9xFixedFrom != (uint32_t) IPPU.CurrentLine || S9xFlushDefer != (uint32_t) IPPU.CurrentLine)
      lput(7, phash());
   S9xFixedFrom = S9xFlushDefer = IPPU.CurrentLine;
}
void spc_trace_port(uint32_t a) { lput(8, a ^ CPU.Cycles); }
int frogos_trace_on = 1;
bool overclock_cycles;
int one_c, slow_one_c, two_c;
uint8_t S9xGetByte(uint32_t a) { lput(9, a ^ CPU.Cycles); return bus [a & 0xffff]; }
uint16_t S9xGetWord(uint32_t a) { lput(10, a ^ CPU.Cycles); return bus [a & 0xffff] | (bus [(a + 1) & 0xffff] << 8); }
uint8_t* S9xGetMemPointer(uint32_t a) { return (a >> 20) == 7 ? NULL : bus + (a & 0xffff); }

uint8_t ref_hdma(uint8_t byte)
{
   uint8_t mask;
   SDMA* p = &DMA [0];
   int32_t d = 0;
   CPU.InDMA = true;
   CPU.Cycles += ONE_CYCLE * 3;

   for (mask = 1; mask; mask <<= 1, p++, d++)
   {
      if (byte & mask)
      {
         if (!p->LineCount)
         {
            uint8_t line;
            /* remember, InDMA is set.
             * Get/Set incur no charges! */
            CPU.Cycles += SLOW_ONE_CYCLE;
            line        = S9xGetByte((p->ABank << 16) + p->Address);

            if (line == 0x80)
            {
               p->Repeat = true;
               p->LineCount = 128;
            }
            else
            {
               p->Repeat = !(line & 0x80);
               p->LineCount = line & 0x7f;
            }

            /* Disable H-DMA'ing into V-RAM (register 2118) for Hook
             * XXX: instead of p->BAddress == 0x18, make S9xSetPPU fail
             * XXX: writes to $2118/9 when appropriate
             */
            if (!p->LineCount || p->BAddress == 0x18)
            {
               byte &= ~mask;
               if (HDMAMemPointers [d])   /* patch 0027 (a NULL pointer counted before) */
                  p->IndirectAddress += HDMAMemPointers [d] - HDMABasePointers [d];
               Memory.FillRAM [0x4305 + (d << 4)] = (uint8_t) p->IndirectAddress;
               Memory.FillRAM [0x4306 + (d << 4)] = p->IndirectAddress >> 8;
               continue;
            }

            p->Address++;
            p->FirstLine = true;
            if (p->HDMAIndirectAddressing)
            {
               p->IndirectBank = Memory.FillRAM [0x4307 + (d << 4)];
               /* again, no cycle charges while InDMA is set! */
               CPU.Cycles += SLOW_ONE_CYCLE << 2;
               p->IndirectAddress = S9xGetWord((p->ABank << 16) + p->Address);
               p->Address += 2;
            }
            else
            {
               p->IndirectBank = p->ABank;
               p->IndirectAddress = p->Address;
            }
            HDMABasePointers [d] = HDMAMemPointers [d] = S9xGetMemPointer((p->IndirectBank << 16) + p->IndirectAddress);
         }
         else
            CPU.Cycles += SLOW_ONE_CYCLE;

         if (!HDMAMemPointers [d])
         {
            if (!p->HDMAIndirectAddressing)
            {
               p->IndirectBank = p->ABank;
               p->IndirectAddress = p->Address;
            }

            if (!(HDMABasePointers [d] = HDMAMemPointers [d] = S9xGetMemPointer((p->IndirectBank << 16) + p->IndirectAddress)))
            {
               /* XXX: Instead of this, goto a slow path that first
                * XXX: verifies src!=Address Bus B, then uses
                * XXX: S9xGetByte(). Or make S9xGetByte return OpenBus
                * XXX: (probably?) for Address Bus B while inDMA.
                */
               byte &= ~mask;
               continue;
            }
         }
         if (p->Repeat && !p->FirstLine)
         {
            p->LineCount--;
            continue;
         }

         switch (p->TransferMode)
         {
            case 0:
               CPU.Cycles += SLOW_ONE_CYCLE;
               S9xSetPPU(*HDMAMemPointers [d]++, 0x2100 + p->BAddress);
               break;
            case 5:
               CPU.Cycles += 2 * SLOW_ONE_CYCLE;
               S9xSetPPU(*(HDMAMemPointers [d] + 0), 0x2100 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 1), 0x2101 + p->BAddress);
               HDMAMemPointers [d] += 2;
               /* fall through */
            case 1:
               CPU.Cycles += 2 * SLOW_ONE_CYCLE;
               S9xSetPPU(*(HDMAMemPointers [d] + 0), 0x2100 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 1), 0x2101 + p->BAddress);
               HDMAMemPointers [d] += 2;
               break;
            case 2:
            case 6:
               CPU.Cycles += 2 * SLOW_ONE_CYCLE;
               S9xSetPPU(*(HDMAMemPointers [d] + 0), 0x2100 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 1), 0x2100 + p->BAddress);
               HDMAMemPointers [d] += 2;
               break;
            case 3:
            case 7:
               CPU.Cycles += 4 * SLOW_ONE_CYCLE;
               S9xSetPPU(*(HDMAMemPointers [d] + 0), 0x2100 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 1), 0x2100 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 2), 0x2101 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 3), 0x2101 + p->BAddress);
               HDMAMemPointers [d] += 4;
               break;
            case 4:
               CPU.Cycles += 4 * SLOW_ONE_CYCLE;
               S9xSetPPU(*(HDMAMemPointers [d] + 0), 0x2100 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 1), 0x2101 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 2), 0x2102 + p->BAddress);
               S9xSetPPU(*(HDMAMemPointers [d] + 3), 0x2103 + p->BAddress);
               HDMAMemPointers [d] += 4;
               break;
         }
         if (!p->HDMAIndirectAddressing)
            p->Address += HDMA_ModeByteCounts [p->TransferMode];
         p->IndirectAddress += HDMA_ModeByteCounts [p->TransferMode];
         /* XXX: Check for p->IndirectAddress crossing a mapping boundary,
          * XXX: and invalidate HDMAMemPointers[d]
          */
         p->FirstLine = false;
         p->LineCount--;
      }
   }
   CPU.InDMA = false;
   return byte;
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

typedef struct
{
   SPPU p; InternalPPU ip; SCPUState c; SDMA d [8];
   uint8_t* m [8]; uint8_t* b [8];
   uint8_t f [0x8000];
   uint32_t ff, fd, fs, l [4096], n;
   uint8_t w [0x20000], v [0x10000], t [3][4096];
} state;
static state s0, s1, s2;
static void save(state* s)
{
   s->p = PPU; s->ip = IPPU; s->c = CPU; memcpy(s->d, DMA, sizeof(DMA));
   memcpy(s->m, HDMAMemPointers, sizeof(s->m)); memcpy(s->b, HDMABasePointers, sizeof(s->b));
   memcpy(s->f, fill, 0x8000); s->ff = S9xFixedFrom; s->fd = S9xFlushDefer; s->fs = S9xFlushSegs;
   memset(s->l, 0, sizeof(s->l)); memcpy(s->l, lg, ln * 4); s->n = ln;
   memcpy(s->w, wram, sizeof(wram)); memcpy(s->v, vram, sizeof(vram)); memcpy(s->t, tcd, sizeof(tcd));
}
static void load(const state* s)
{
   PPU = s->p; IPPU = s->ip; CPU = s->c; memcpy(DMA, s->d, sizeof(DMA));
   memcpy(HDMAMemPointers, s->m, sizeof(s->m)); memcpy(HDMABasePointers, s->b, sizeof(s->b));
   memcpy(fill, s->f, 0x8000); S9xFixedFrom = s->ff; S9xFlushDefer = s->fd; S9xFlushSegs = s->fs; ln = 0;
   memcpy(wram, s->w, sizeof(wram)); memcpy(vram, s->v, sizeof(vram)); memcpy(tcd, s->t, sizeof(tcd));
}

int main(int argc, char** argv)
{
   const uint32_t cases = argc > 1 ? strtoul(argv [1], NULL, 0) : 20000;
   static const uint8_t regs [] = { 0x00, 0x05, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x18, 0x1a, 0x1b, 0x1c,
      0x1d, 0x1e, 0x1f, 0x20, 0x21, 0x22, 0x23, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x2c, 0x2e, 0x30, 0x31, 0x32, 0x33, 0x40, 0x80, 0xfd, 0xff };
   uint32_t c, i, lines = 0, wr = 0;
   rs = argc > 2 ? strtoul(argv [2], NULL, 0) * 2654435761u | 1 : 1;
   IAPU.RAM = aram; Memory.FillRAM = fill; Memory.RAM = wram; Memory.VRAM = vram;
   for (i = 0; i < 3; i++)
      IPPU.TileCached [i] = tcd [i];
   IPPU.XB = mul_brightness [0];
   PPU.VMA.Increment = 1;
   for (i = 0; i < sizeof(bus); i++)
      bus [i] = R(3) ? rnd() >> 8 : R(6);
   for (c = 0; c < cases; c++)
   {
      uint32_t live = rnd() & 0xff, n = 1 + R(60);
      const uint32_t pal = R(3);
      for (i = 0; i < 12; i++)
         S9xSetPPU(R(2) ? rnd() >> 8 : R(4), 0x2100 + R(0x34));
      for (i = 0; i < 8; i++)
      {
         SDMA* p = &DMA [i];
         p->ABank = R(40) ? R(0x70) : 0x70 + R(16);
         p->Address = rnd();
         p->BAddress = regs [R(sizeof(regs))];
         p->TransferMode = R(8);
         p->HDMAIndirectAddressing = R(2);
         p->IndirectAddress = rnd();
         p->IndirectBank = rnd();
         p->LineCount = R(4) ? 0 : R(128);
         p->Repeat = R(2);
         p->FirstLine = R(2);
         HDMAMemPointers [i] = HDMABasePointers [i] = R(3) ? bus + (rnd() & 0xffff) : NULL;
         if (!R(4)) /* a write to a DMA register clears one of the two only */
            HDMAMemPointers [i] = NULL;
         if (pal) /* short entries, small values: unchanged bytes are common */
            bus [p->Address] = R(2) ? 1 + R(4) : 0x81 + R(20);
      }
      overclock_cycles = R(4) == 0;
      slow_one_c = 1 + R(8); one_c = 1 + R(8);
      IPPU.PreviousLine = 0; IPPU.CurrentLine = R(20);
      S9xFlushDefer = S9xFixedFrom = S9xFlushSegs = 0;
      for (; n && live; n--)
      {
         uint32_t r0, r1;
         ln = 0;
         save(&s0);
         r0 = ref_hdma(live);
         wr += ln;
         save(&s1);
         load(&s0);
         r1 = S9xDoHDMA(live);
         save(&s2);
         lines++;
         if (r0 != r1 || memcmp(&s1, &s2, sizeof(s1)))
         {
            const uint8_t *x = (const uint8_t*) &s1, *y = (const uint8_t*) &s2;
            for (i = 0; i < sizeof(s1) && x [i] == y [i]; i++) ;
            printf("DIFF case %u line %u: mask %02x/%02x, first byte %u of the state (ippu %u cpu %u dma %u fillram %u flush %u log %u wram %u)\n", (unsigned) c, (unsigned) lines, (unsigned) r0, (unsigned) r1, (unsigned) i,
               (unsigned) offsetof(state, ip), (unsigned) offsetof(state, c), (unsigned) offsetof(state, d), (unsigned) offsetof(state, f), (unsigned) offsetof(state, ff), (unsigned) offsetof(state, l), (unsigned) offsetof(state, w));
            return 1;
         }
         live = r1;
         IPPU.CurrentLine += R(8) != 0;
         if (R(10) == 0)
         {
            /* as every place that sets it: nothing is deferred then */
            IPPU.OBJChanged = true;
            S9xFlushDefer = S9xFixedFrom = 0;
            IPPU.PreviousLine = IPPU.CurrentLine;
         }
         else
            IPPU.OBJChanged = false;
         CPU.Cycles = R(1300);
         if (R(3) == 0)
            PPU.Need16x8Multiply = false;   /* as a read of $2134 leaves it */
         if (HDMAMemPointers [0] > bus + 0x10000 + 512) break;
      }
   }
   printf("hdmafuzz: %u cases, %u lines, %u logged calls, 0 differences\n", (unsigned) cases, (unsigned) lines, (unsigned) wr);
   return 0;
}

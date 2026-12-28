/* SPDX-License-Identifier: MIT
 *
 * test/colfuzz.c CASES SEED: patch 0023's lazy output colours.  Random
 * writes of $2100 (brightness, blanking), $2121 and $2122 through the tree's
 * S9xSetPPU; at random points a range is "rendered": after S9X_COLS_CHECK()
 * every IPPU.ScreenColors entry must be the colour of CGDATA at the current
 * brightness, as the original kept it after every write.  test/colfuzz.sh
 * builds and runs it. */
#include "ppu.c"
#include <stdio.h>

static uint8_t fill [0x8000 + 64];
uint32_t S9xFixedFrom, S9xFlushDefer, S9xFlushSegs;
void S9xUpdateScreen(void) { IPPU.PreviousLine = IPPU.CurrentLine; }
void S9xFlushMaterialize(void) { }
void S9xFlushWindow(uint32_t w) { (void) w; }
void S9xFlushFixed(void) { }
void spc_trace_port(uint32_t a) { (void) a; }
int frogos_trace_on;

int main(int argc, char** argv)
{
   const uint32_t cases = argc > 1 ? strtoul(argv [1], NULL, 0) : 20000;
   uint32_t rs = argc > 2 ? strtoul(argv [2], NULL, 0) * 2654435761u | 1 : 1, c, i, checks = 0, bright = 0;
#define RND(n) (rs ^= rs << 13, rs ^= rs >> 17, rs ^= rs << 5, (rs >> 4) % (uint32_t) (n))
   Memory.FillRAM = fill;
   PPU.ForcedBlanking = true;
   fill [0x2100] = 0x80;
   for (i = 0; i < 256; i++)
      PPU.CGDATA [i] = RND(0x8000);
   S9xFixColourBrightness();
   for (c = 0; c < cases; c++)
   {
      static const uint8_t br [] = { 0x80, 0x0f, 0x8f, 0x00, 0x0f, 0x07 };
      for (i = 1 + RND(6); i; i--)
      {
         uint32_t k = RND(3), n;
         if (k == 0)
         {
            S9xSetPPU(RND(4) ? br [RND(6)] : RND(256), 0x2100);
            bright++;
         }
         else if (k == 1)
            S9xSetPPU(RND(256), 0x2121);
         else
            for (n = 1 + RND(8); n; n--)
               S9xSetPPU(RND(256), 0x2122);
      }
      S9X_COLS_CHECK();
      if (PPU.ForcedBlanking)
         continue;
      checks++;
      for (i = 0; i < 256; i++)
      {
         const uint8_t* const x = mul_brightness [PPU.Brightness];
         const uint32_t d = PPU.CGDATA [i];
         if (IPPU.ScreenColors [i] != (uint16_t) BUILD_PIXEL(x [d & 0x1f], x [(d >> 5) & 0x1f], x [(d >> 10) & 0x1f]))
         {
            printf("DIFF case %u: colour %u is %04x, CGDATA %04x brightness %u\n", (unsigned) c, (unsigned) i,
                   IPPU.ScreenColors [i], (unsigned) d, (unsigned) PPU.Brightness);
            return 1;
         }
      }
   }
   printf("colfuzz: %u cases, %u renders checked, %u brightness writes, 0 differences\n", (unsigned) cases, (unsigned) checks, (unsigned) bright);
   return 0;
}

/* SPDX-License-Identifier: MIT
 *
 * test/s3/sub12_exhaustive.c: COLOR_SUB1_2 of patch 0005 (SWAR) against the
 * GFX.ZERO table of Snes9x 2005's S9xInitGFX, for every C1, C2 of the pixel
 * format (RGB565: 2^32 pairs; RGB555: 2^30).  Host program, no core sources:
 * the table builder and both formulas are restated from gfx.c / gfx.h /
 * pixform.h of the pinned tree with the format constants as parameters.
 * Build: cc -O2 -o sub12 sub12_exhaustive.c; run: ./sub12 (exit 0 = equal).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct fmt
{
   const char* name;
   uint32_t max_red, max_green, max_blue;
   uint32_t red_shift, green_shift2; /* BUILD_PIXEL2 shifts */
   uint32_t hi_mask;                 /* RGB_HI_BITS_MASK */
   uint32_t low_mask;                /* RGB_LOW_BITS_MASK */
   uint32_t limit;                   /* colours are < limit */
};

static uint16_t zero[0x10000];

static void build(const struct fmt* f)
{
   uint32_t r, g, b;
   uint32_t green_hi = (f->max_green + 1) >> 1;
   for (r = 0; r < 0x10000; r++)
      zero[r] = 0xdead; /* never-written entries must never be used */
   for (r = 0; r <= f->max_red; r++)
   {
      uint32_t r2 = (r & 0x10) ? (r & ~0x10u) : 0;
      for (g = 0; g <= f->max_green; g++)
      {
         uint32_t g2 = (g & green_hi) ? (g & ~green_hi) : 0;
         for (b = 0; b <= f->max_blue; b++)
         {
            uint32_t b2 = (b & 0x10) ? (b & ~0x10u) : 0;
            zero[(r << f->red_shift) | (g << f->green_shift2) | b] =
               (uint16_t) ((r2 << f->red_shift) | (g2 << f->green_shift2) | b2);
         }
      }
   }
}

static uint16_t table(const struct fmt* f, uint32_t c1, uint32_t c2)
{
   uint32_t i = ((c1 | (f->hi_mask << 1)) - (c2 & ~f->low_mask)) >> 1;
   if (i >= 0x10000)
   {
      fprintf(stderr, "index out of range\n");
      exit(2);
   }
   return zero[i];
}

static uint16_t swar(const struct fmt* f, uint32_t C1, uint32_t C2)
{
   uint32_t y = (C1 | (f->hi_mask << 1)) - (C2 & ~f->low_mask);
   uint32_t g = y & (f->hi_mask << 1);
   return (uint16_t) (((y & (g - (g >> 5))) >> 1) & ~f->hi_mask);
}

int main(void)
{
   static const struct fmt fmts[] = {
      { "RGB565", 31, 63, 31, 11, 5, 0x8000 | 0x0400 | 0x0010, 0x0800 | 0x0020 | 0x0001, 0x10000 },
      { "RGB555", 31, 31, 31, 10, 5, 0x4000 | 0x0200 | 0x0010, 0x0400 | 0x0020 | 0x0001, 0x8000 },
   };
   unsigned k;
   int bad = 0;
   for (k = 0; k < sizeof(fmts) / sizeof(fmts[0]); k++)
   {
      const struct fmt* f = &fmts[k];
      uint32_t c1, c2;
      uint64_t n = 0, diff = 0;
      build(f);
      for (c1 = 0; c1 < f->limit; c1++)
         for (c2 = 0; c2 < f->limit; c2++)
         {
            uint16_t a = table(f, c1, c2), b = swar(f, c1, c2);
            n++;
            if (a != b && diff++ < 5)
               fprintf(stderr, "%s C1=%04x C2=%04x table=%04x swar=%04x\n", f->name, c1, c2, a, b);
            if (a == 0xdead)
            {
               fprintf(stderr, "%s C1=%04x C2=%04x uses an unset entry\n", f->name, c1, c2);
               return 2;
            }
         }
      printf("%s: %llu pairs, %llu differences\n", f->name, (unsigned long long) n, (unsigned long long) diff);
      bad |= diff != 0;
   }
   return bad;
}

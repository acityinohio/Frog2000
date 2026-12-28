/* SPDX-License-Identifier: MIT
 *
 * Differential test of the Snes9x 2005 tile renderers (source/tile.c):
 * the original renderers (o_*, from a core built without 0005) against the
 * 0005 ones (n_*, the same object with every function symbol renamed), on
 * random state.  Built and run under qemu-mipsel by tilediff.sh; the MIPS
 * build matters, as the original DrawTile16/DrawClippedTile16 use the MIPS
 * inline-asm pixel writers whose depth test (Z1 >= depth) differs from the
 * C fallback (Z1 > depth).
 *
 * Every renderer of tile.c that gfx.c can call is covered: the plain,
 * clipped, colour-math, half-width, x2, x2x2 and large-pixel (mosaic)
 * ones.  Each case draws one tile with random Tile (number, palette,
 * priority, flips), Offset, StartLine (a multiple of 8, as every caller
 * passes), LineCount, StartPixel/Width (clipped renderers) or
 * StartPixel/Pixels (large-pixel renderers), Z1/Z2 (all of 0..255, biased
 * to the depths the renderer uses and to the 0x80 bound of the fast
 * paths), depth and sub-depth buffers, sub screen, fixed colour, bit depth
 * (2/4/8 bpp), palette fields and direct colour, from the same start state
 * for both versions, and compares: main and sub screen, both depth buffers,
 * the tile cache entry and its Buffered flag (each version has its own tile
 * cache), GFX.Z1/Z2.  The tile caches are compared in full after each
 * renderer.  A renderer that never changes a pixel fails the run (the
 * harness would prove nothing).
 *
 * Then the run renderer of 0005, S3DrawTile16Run (when the new object has
 * it), against the DrawBackground loop it replaces: per tile map entry,
 * GFX.Z1 = GFX.Z2 = the depth of its priority, then the original
 * DrawTile16, the next entry Step pixels further; afterwards the caller
 * sets GFX.Z1/Z2 for the last entry, which the run renderer returns.
 * Random runs of 1-32 entries (repeated tile numbers, so that converted,
 * blank and unconverted tiles mix), depths, flips, palettes, direct colour,
 * main or sub screen.  Exit status 0 = no difference.
 *
 *   tilediff [CASES_PER_RENDERER [SEED]]
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "gfx.h"

typedef void (*tile_fn)(uint32_t Tile, int32_t Offset, uint32_t StartLine, uint32_t LineCount);
typedef void (*clip_fn)(uint32_t Tile, int32_t Offset, uint32_t StartPixel, uint32_t Width,
                        uint32_t StartLine, uint32_t LineCount);

#define PAIR(N) \
   void o_##N(uint32_t, int32_t, uint32_t, uint32_t); \
   void n_##N(uint32_t, int32_t, uint32_t, uint32_t);
#define CPAIR(N) \
   void o_##N(uint32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t); \
   void n_##N(uint32_t, int32_t, uint32_t, uint32_t, uint32_t, uint32_t);
/* T: normal, C: clipped, L: large pixel (same signature as clipped);
 * the second argument marks the colour-math renderers (main screen only
 * in the core). */
#define RENDERERS(T, C, L) \
   T(DrawTile16, 0) C(DrawClippedTile16, 0) \
   T(DrawTile16Add, 1) C(DrawClippedTile16Add, 1) \
   T(DrawTile16Add1_2, 1) C(DrawClippedTile16Add1_2, 1) \
   T(DrawTile16Sub, 1) C(DrawClippedTile16Sub, 1) \
   T(DrawTile16Sub1_2, 1) C(DrawClippedTile16Sub1_2, 1) \
   T(DrawTile16FixedAdd1_2, 1) C(DrawClippedTile16FixedAdd1_2, 1) \
   T(DrawTile16FixedSub1_2, 1) C(DrawClippedTile16FixedSub1_2, 1) \
   T(DrawTile16HalfWidth, 0) C(DrawClippedTile16HalfWidth, 0) \
   T(DrawTile16x2, 0) C(DrawClippedTile16x2, 0) \
   T(DrawTile16x2x2, 0) C(DrawClippedTile16x2x2, 0) \
   L(DrawLargePixel16, 0) L(DrawLargePixel16HalfWidth, 0) \
   L(DrawLargePixel16Add, 1) L(DrawLargePixel16Add1_2, 1) \
   L(DrawLargePixel16Sub, 1) L(DrawLargePixel16Sub1_2, 1)
#define PAIR2(N, M) PAIR(N)
#define CPAIR2(N, M) CPAIR(N)
RENDERERS(PAIR2, CPAIR2, CPAIR2)

enum { KT, KC, KL };
static const struct
{
   const char* name;
   int kind, math;
   tile_fn o, n;
   clip_fn co, cn;
} R[] = {
#define TENT(N, M) { #N, KT, M, o_##N, n_##N, 0, 0 },
#define CENT(N, M) { #N, KC, M, 0, 0, o_##N, n_##N },
#define LENT(N, M) { #N, KL, M, 0, 0, o_##N, n_##N },
   RENDERERS(TENT, CENT, LENT)
};
#define NR ((int) (sizeof(R) / sizeof(R[0])))

/* Screen: main screen then sub screen in one block, so that Delta (the sub
 * screen relative to the main one, in pixels) is constant as in the core.
 * The original renderers draw into the A buffers, the 0005 ones into the
 * B buffers.  Each case starts from equal A and B: random contents in a
 * band of rows around the tile (the x2x2 renderers also write the next row
 * through RealPitch, the large-pixel ones up to 16 pixels), and compares
 * that band plus a row either side; the whole buffers are compared every
 * 256 cases and after each renderer, which catches a write anywhere else. */
#define MAXPPL 512
#define ROWS   48
#define BAND   20
#define SCR    (MAXPPL * ROWS)
static uint16_t scrA[2 * SCR], scrB[2 * SCR], scr0[2 * SCR];
static uint8_t zA[SCR], zB[SCR], z0[SCR];
static uint8_t szA[SCR], szB[SCR], sz0[SCR];
static uint8_t vram[0x10000];
static uint8_t cacheA[4096 * 64], cacheB[4096 * 64];
static uint8_t bufdA[4096], bufdB[4096];

static uint32_t rs = 1;
static uint32_t rnd(void)
{
   rs ^= rs << 13;
   rs ^= rs >> 17;
   rs ^= rs << 5;
   return rs;
}
static uint32_t rn(uint32_t n) { return rnd() % n; }

/* The pixel tables of S9xInitGFX (gfx.c, little-endian branch), which
 * ConvertTile uses; the harness does not run S9xInitGFX. */
static void init_tables(void)
{
   uint32_t odd = 1, even = 2, bs;
   for (bs = 0; bs < 4; bs++, odd <<= 2, even <<= 2)
   {
      uint32_t i;
      for (i = 0; i < 16; i++)
      {
         uint32_t ho = 0, he = 0;
         if (i & 8) ho |= odd, he |= even;
         if (i & 4) ho |= odd << 8, he |= even << 8;
         if (i & 2) ho |= odd << 16, he |= even << 16;
         if (i & 1) ho |= odd << 24, he |= even << 24;
         odd_high[bs][i] = odd_low[bs][i] = ho;
         even_high[bs][i] = even_low[bs][i] = he;
      }
   }
}

/* GFX.ZERO as S9xInitGFX builds it (the original COLOR_SUB1_2 reads it;
 * the 0005 one computes it). */
static uint16_t zero_tab[0x10000];
static void init_zero(void)
{
   uint32_t r, g, b;
   for (r = 0; r <= MAX_RED; r++)
   {
      uint32_t r2 = (r & 0x10) ? (r & ~0x10u) : 0;
      for (g = 0; g <= MAX_GREEN; g++)
      {
         uint32_t g2 = (g & GREEN_HI_BIT) ? (g & ~(uint32_t) GREEN_HI_BIT) : 0;
         for (b = 0; b <= MAX_BLUE; b++)
         {
            uint32_t b2 = (b & 0x10) ? (b & ~0x10u) : 0;
            zero_tab[BUILD_PIXEL2(r, g, b)] = (uint16_t) BUILD_PIXEL2(r2, g2, b2);
            zero_tab[BUILD_PIXEL2(r, g, b) & ~ALPHA_BITS_MASK] = (uint16_t) BUILD_PIXEL2(r2, g2, b2);
         }
      }
   }
   GFX.ZERO = zero_tab;
}

/* A depth as the renderers see them: mostly the real ones (0, 1, D+n with
 * D in {0, 32}), sometimes anything. */
static uint8_t rdepth(void)
{
   switch (rn(8))
   {
   case 0: return 0;
   case 1: return 1;
   case 2: return (uint8_t) (0x7c + rn(8)); /* the 0x80 bound */
   case 3: return (uint8_t) rnd();
   default: return (uint8_t) (rn(2) * 32 + rn(18));
   }
}

static uint16_t rcolour(void)
{
   switch (rn(6))
   {
   case 0: return 0;
   case 1: return 0xffff;
   default: return (uint16_t) rnd();
   }
}

static void new_vram(void)
{
   uint32_t i;
   int mode = rn(4);
   for (i = 0; i < sizeof(vram); i++)
   {
      uint8_t b = (uint8_t) rnd();
      if (mode == 1 && rn(2)) b = 0;          /* sparse pixels */
      if (mode == 2 && (i & 0x40)) b = 0;     /* whole blank tiles */
      if (mode == 3 && rn(4)) b &= (uint8_t) rnd();
      vram[i] = b;
   }
   memset(bufdA, 0, sizeof(bufdA));
   memset(bufdB, 0, sizeof(bufdB));
}

static long fails;

static void report(const char* r, const char* what, long c, uint32_t tile, int32_t off,
                   uint32_t sl, uint32_t lc, uint32_t sp, uint32_t w)
{
   if (fails++ < 20)
      printf("DIFF %s case %ld: %s (Tile %04x Offset %d StartLine %u Lines %u StartPixel %u Width %u"
             " Z1 %u Z2 %u PPL %u BitShift %u DCM %d)\n",
             r, c, what, tile, off, sl, lc, sp, w, GFX.Z1, GFX.Z2, GFX.PPL, BG.BitShift,
             (int) BG.DirectColourMode);
}

static void call(int ri, int newer, uint32_t tile, int32_t off, uint32_t sp, uint32_t w,
                 uint32_t sl, uint32_t lc)
{
   if (R[ri].kind == KT)
      (newer ? R[ri].n : R[ri].o)(tile, off, sl, lc);
   else
      (newer ? R[ri].cn : R[ri].co)(tile, off, sp, w, sl, lc);
}

static void use(int b)
{
   GFX.Screen = (uint8_t*) (b ? scrB : scrA);
   GFX.SubScreen = (uint8_t*) ((b ? scrB : scrA) + SCR);
   GFX.ZBuffer = b ? zB : zA;
   GFX.SubZBuffer = b ? szB : szA;
   GFX.DepthDelta = GFX.SubZBuffer - GFX.ZBuffer;
}

/* rows [r0, r1) of the four buffers: A == B? */
static int same_rows(uint32_t ppl, uint32_t r0, uint32_t r1)
{
   size_t o = (size_t) r0 * ppl, n = (size_t) (r1 - r0) * ppl;
   return !memcmp(scrA + o, scrB + o, n * 2) && !memcmp(scrA + SCR + o, scrB + SCR + o, n * 2) &&
          !memcmp(zA + o, zB + o, n) && !memcmp(szA + o, szB + o, n);
}

static int same_all(void)
{
   return !memcmp(scrA, scrB, sizeof(scrA)) && !memcmp(zA, zB, sizeof(zA)) && !memcmp(szA, szB, sizeof(szA));
}

static void sync_all(void)
{
   memcpy(scrB, scrA, sizeof(scrA));
   memcpy(zB, zA, sizeof(zA));
   memcpy(szB, szA, sizeof(szA));
}

/* S3TileRun of the 0005 gfx.h (the harness compiles against the BASE
 * headers, which do not have it); the same layout. */
typedef struct
{
   const uint16_t* t;
   int32_t n;
   int32_t Offset;
   int32_t Step;
   uint32_t StartLine;
   uint32_t LineCount;
   const uint8_t* depths;
   uint32_t Base;
   uint32_t Mask;
} run_t;
extern uint32_t n_S3DrawTile16Run(const run_t* r) __attribute__((weak));

static void common_state(uint32_t k, uint32_t ppl)
{
   static const uint32_t bitshift[3] = { 2, 4, 8 }, tileshift[3] = { 4, 5, 6 };
   uint32_t i;
   BG.BitShift = bitshift[k];
   BG.TileShift = tileshift[k];
   BG.TileAddress = rn(8) << 13;
   BG.NameSelect = rn(4) << 13;
   /* as PaletteShifts/PaletteMasks/StartPalette in gfx.c: the colour
    * index stays below 256 */
   BG.PaletteShift = k == 0 ? 2 : k == 1 ? 4 : 0;
   BG.PaletteMask = k == 2 ? 0 : 7;
   BG.StartPalette = k == 0 ? rn(4) << 5 : k == 1 ? rn(2) << 7 : 0;
   BG.DirectColourMode = rn(8) == 0;
   if (BG.DirectColourMode)
      BG.PaletteMask = 7;
   for (i = 0; i < 256; i++)
      IPPU.ScreenColors[i] = rcolour();
   if (BG.DirectColourMode)
      for (i = 0; i < 8 * 256; i++)
         DirectColourMaps[i >> 8][i & 255] = rcolour();
   GFX.PPL = ppl;
   GFX.RealPitch = ppl * 2;
   GFX.Delta = SCR;
   GFX.FixedColour = rcolour();
}

/* random contents in rows [row, row + BAND), columns [x0, x1), then B = A
 * and the reference copy 0 there */
static void fill_band(uint32_t ppl, uint32_t row, uint32_t x0, uint32_t x1)
{
   size_t bo = (size_t) row * ppl, bn = (size_t) BAND * ppl;
   uint32_t i, x;
   for (i = 0; i < BAND; i++)
      for (x = x0; x < x1; x++)
      {
         uint32_t p = (row + i) * ppl + x;
         scrA[p] = rcolour();
         scrA[SCR + p] = rcolour();
         zA[p] = rdepth();
         szA[p] = rdepth();
      }
   memcpy(scrB + bo, scrA + bo, bn * 2);
   memcpy(scrB + SCR + bo, scrA + SCR + bo, bn * 2);
   memcpy(zB + bo, zA + bo, bn);
   memcpy(szB + bo, szA + bo, bn);
   memcpy(scr0 + bo, scrA + bo, bn * 2);
   memcpy(scr0 + SCR + bo, scrA + SCR + bo, bn * 2);
   memcpy(z0 + bo, zA + bo, bn);
   memcpy(sz0 + bo, szA + bo, bn);
}

static int band_changed(uint32_t ppl, uint32_t row)
{
   size_t bo = (size_t) row * ppl, bn = (size_t) BAND * ppl;
   return memcmp(scr0 + bo, scrA + bo, bn * 2) || memcmp(scr0 + SCR + bo, scrA + SCR + bo, bn * 2) ||
          memcmp(z0 + bo, zA + bo, bn) || memcmp(sz0 + bo, szA + bo, bn);
}

/* S3DrawTile16Run against DrawBackground's loop of original DrawTile16
 * calls (see the top of the file). */
static long run_test(long cases)
{
   long c, drew = 0, tiles = 0, blank = 0;
   for (c = 0; c < cases; c++)
   {
      uint32_t i, k = rn(3), ppl = rn(2) ? 512 : 256;
      int32_t step = rn(8) ? 8 : 4;
      uint32_t nmax = (ppl - 24) / (uint32_t) step, n;
      uint32_t sl = rn(8) * 8, lc = 1 + rn(8 - sl / 8);
      uint32_t span, row, col, x0, x1, ret, last;
      int32_t off;
      uint16_t map[32];
      uint8_t depths[2];
      uint8_t gz1 = rdepth(), gz2 = rdepth();
      int sub = rn(4) == 0;
      run_t r;

      if (nmax > 32)
         nmax = 32;
      n = 1 + rn(rn(4) ? nmax : 4);
      span = n * (uint32_t) step + 8;
      row = 1 + rn(ROWS - BAND - 2);
      col = rn(ppl - span - 8);
      x0 = col >= 8 ? col - 8 : 0;
      x1 = col + span + 8;
      off = (int32_t) (row * ppl + col);
      if (c % 500 == 0)
      {
         new_vram();
         for (i = 0; i < sizeof(vram); i += 64) /* blank tiles, all depths */
            if (rn(3) == 0)
               memset(vram + i, 0, 64);
      }
      common_state(k, ppl);
      BG.NameSelect = 0; /* as DrawBackground sets it */
      depths[0] = rdepth();
      depths[1] = rn(4) ? rdepth() : depths[0];
      for (i = 0; i < n; i++)
      {
         map[i] = (uint16_t) rnd();
         if (rn(2)) /* a few tile numbers, so that tiles repeat */
            map[i] = (uint16_t) ((map[i] & 0xfc00) | rn(24));
      }
      fill_band(ppl, row, x0, x1);

      /* the loop of the original DrawBackground, into A */
      use(0);
      GFX.S = sub ? GFX.SubScreen : GFX.Screen;
      GFX.DB = sub ? GFX.SubZBuffer : GFX.ZBuffer;
      BG.Buffer = cacheA;
      BG.Buffered = bufdA;
      GFX.Z1 = gz1;
      GFX.Z2 = gz2;
      for (i = 0; i < n; i++)
      {
         GFX.Z1 = GFX.Z2 = depths[(map[i] & 0x2000) >> 13];
         o_DrawTile16(map[i], off + (int32_t) i * step, sl, lc);
      }
      gz1 = GFX.Z1;
      gz2 = GFX.Z2;
      drew += band_changed(ppl, row);

      /* the run renderer, into B */
      use(1);
      GFX.S = sub ? GFX.SubScreen : GFX.Screen;
      GFX.DB = sub ? GFX.SubZBuffer : GFX.ZBuffer;
      BG.Buffer = cacheB;
      BG.Buffered = bufdB;
      r.t = map;
      r.n = (int32_t) n;
      r.Offset = off;
      r.Step = step;
      r.StartLine = sl;
      r.LineCount = lc;
      r.depths = depths;
      r.Base = BG.TileAddress >> BG.TileShift;
      r.Mask = 0xffffu >> BG.TileShift;
      ret = n_S3DrawTile16Run(&r);
      GFX.Z1 = GFX.Z2 = depths[(ret & 0x2000) >> 13];

      if (ret != map[n - 1])
         report("S3DrawTile16Run", "returned tile", c, ret, off, sl, lc, n, (uint32_t) step);
      if (!same_rows(ppl, row - 1, row + BAND + 1))
      {
         report("S3DrawTile16Run", "screen/depth", c, map[0], off, sl, lc, n, (uint32_t) step);
         sync_all();
      }
      if (GFX.Z1 != gz1 || GFX.Z2 != gz2)
         report("S3DrawTile16Run", "Z1/Z2", c, map[n - 1], off, sl, lc, n, (uint32_t) step);
      for (i = 0; i < n; i++)
      {
         last = ((BG.TileAddress + ((map[i] & 0x3ffu) << BG.TileShift)) & 0xffff) >> BG.TileShift;
         tiles++;
         blank += bufdA[last] == BLANK_TILE;
         if (bufdA[last] != bufdB[last] || memcmp(cacheA + last * 64, cacheB + last * 64, 64))
            report("S3DrawTile16Run", "tile cache", c, map[i], off, sl, lc, n, (uint32_t) step);
      }
      if ((c & 255) == 255 && !same_all())
      {
         report("S3DrawTile16Run", "write outside the band", c, map[0], off, sl, lc, n, (uint32_t) step);
         sync_all();
      }
   }
   printf("%-28s %ld cases, %ld drew pixels, %ld tiles (%ld blank)\n", "S3DrawTile16Run", cases, drew,
          tiles, blank);
   if (!same_all())
   {
      fails++;
      printf("DIFF S3DrawTile16Run: buffers differ at the end\n");
      sync_all();
   }
   if (memcmp(cacheA, cacheB, sizeof(cacheA)) || memcmp(bufdA, bufdB, sizeof(bufdA)))
   {
      fails++;
      printf("DIFF S3DrawTile16Run: tile caches differ\n");
   }
   if (drew == 0 || blank == 0)
   {
      fails++;
      printf("FAIL S3DrawTile16Run: no case drew pixels or skipped a blank tile (harness)\n");
   }
   return cases;
}

int main(int argc, char** argv)
{
   long cases = argc > 1 ? atol(argv[1]) : 20000;
   int ri;
   long total = 0;
   rs = argc > 2 ? (uint32_t) strtoul(argv[2], 0, 0) : 0x9e3779b9u;
   if (!rs) rs = 1;

   setvbuf(stdout, NULL, _IOLBF, 0);
   init_tables();
   init_zero();
   Memory.VRAM = vram;
   IPPU.DirectColourMapsNeedRebuild = false;
   {
      uint32_t i;
      for (i = 0; i < SCR; i++)
      {
         scrA[i] = rcolour();
         scrA[SCR + i] = rcolour();
         zA[i] = rdepth();
         szA[i] = rdepth();
      }
      sync_all();
   }

   for (ri = 0; ri < NR; ri++)
   {
      long c, drew = 0, fast = 0;
      if (getenv("TILEDIFF_VERBOSE"))
         printf("start %s\n", R[ri].name);
      for (c = 0; c < cases; c++)
      {
         uint32_t k = rn(3), ppl = rn(2) ? 512 : 256;
         uint32_t tile = rnd() & 0xffff, sl = rn(8) * 8, lc = 1 + rn(8 - sl / 8);
         uint32_t sp = rn(8), w = R[ri].kind == KL ? 1 + rn(16) : 1 + rn(8 - sp);
         uint32_t row = 1 + rn(ROWS - BAND - 2), col = rn(ppl - 40);
         uint32_t x0 = col >= 8 ? col - 8 : 0, x1 = col + 40;
         int32_t off = (int32_t) (row * ppl + col);
         uint32_t tn, ta;
         uint8_t gz1, gz2;
         int sub = !R[ri].math && rn(4) == 0;

         if (c % 2000 == 0)
            new_vram();

         /* globals both versions read */
         common_state(k, ppl);
         gz1 = rdepth();
         gz2 = rn(4) ? (uint8_t) (gz1 + rn(3)) : rdepth();
         if (rn(16) == 0) gz1 = 0;

         /* start state: random around the tile, then B = A in the band */
         fill_band(ppl, row, x0, x1);

         ta = (BG.TileAddress + ((tile & 0x3ff) << BG.TileShift));
         if ((tile & 0x1ff) >= 256) ta += BG.NameSelect;
         tn = (ta & 0xffff) >> BG.TileShift;

         /* original, into A */
         use(0);
         GFX.S = sub ? GFX.SubScreen : GFX.Screen;
         GFX.DB = sub ? GFX.SubZBuffer : GFX.ZBuffer;
         BG.Buffer = cacheA;
         BG.Buffered = bufdA;
         GFX.Z1 = gz1;
         GFX.Z2 = gz2;
         call(ri, 0, tile, off, sp, w, sl, lc);
         if (GFX.Z1 != gz1 || GFX.Z2 != gz2)
            report(R[ri].name, "original changed Z1/Z2", c, tile, off, sl, lc, sp, w);
         if (band_changed(ppl, row))
         {
            drew++;
            fast += gz1 > 0 && gz1 < 0x80;
         }

         /* 0005, into B */
         use(1);
         GFX.S = sub ? GFX.SubScreen : GFX.Screen;
         GFX.DB = sub ? GFX.SubZBuffer : GFX.ZBuffer;
         BG.Buffer = cacheB;
         BG.Buffered = bufdB;
         GFX.Z1 = gz1;
         GFX.Z2 = gz2;
         call(ri, 1, tile, off, sp, w, sl, lc);

         if (!same_rows(ppl, row - 1, row + BAND + 1))
         {
            report(R[ri].name, "screen/depth", c, tile, off, sl, lc, sp, w);
            sync_all();
         }
         if (GFX.Z1 != gz1 || GFX.Z2 != gz2)
            report(R[ri].name, "Z1/Z2", c, tile, off, sl, lc, sp, w);
         if (bufdA[tn] != bufdB[tn] || memcmp(cacheA + tn * 64, cacheB + tn * 64, 64))
            report(R[ri].name, "tile cache", c, tile, off, sl, lc, sp, w);
         if ((c & 255) == 255 && !same_all())
         {
            report(R[ri].name, "write outside the band", c, tile, off, sl, lc, sp, w);
            sync_all();
         }
      }
      total += cases;
      printf("%-28s %ld cases, %ld drew pixels (%ld of them with 0 < Z1 < 0x80)\n",
             R[ri].name, cases, drew, fast);
      if (!same_all())
      {
         fails++;
         printf("DIFF %s: buffers differ at the end\n", R[ri].name);
         sync_all();
      }
      if (memcmp(cacheA, cacheB, sizeof(cacheA)) || memcmp(bufdA, bufdB, sizeof(bufdA)))
      {
         fails++;
         printf("DIFF %s: tile caches differ\n", R[ri].name);
      }
      if (drew == 0)
      {
         fails++;
         printf("FAIL %s: no case changed a pixel (harness)\n", R[ri].name);
      }
   }
   if (n_S3DrawTile16Run)
      total += run_test(cases);
   else
      printf("S3DrawTile16Run: not in the new object, not tested\n");
   printf("tilediff: %d renderers%s, %ld cases, %ld differences\n", NR,
          n_S3DrawTile16Run ? " + S3DrawTile16Run" : "", total, fails);
   return fails != 0;
}

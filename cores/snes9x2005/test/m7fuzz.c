/* SPDX-License-Identifier: MIT
 * m7fuzz.c: differential test of the Mode 7 span code (patch 0008,
 * m7_span.S + m7_span_run in gfx.c) against the C span loop M7_LOOPS of
 * the same gfx.c, on random Mode 7 parameters.  m7fuzz.sh extracts
 * COLOR_ADD (gfx.h), CLIP_10_BIT_SIGNED, M7_LOOPS and the M7_ASM block
 * (struct m7span .. m7_span_run) from the patched tree into m7fuzz_ext.h
 * and links m7_span.S.  Each case draws one clip span of one line with
 * both and compares the main-screen colours, the depth buffer and whether
 * GFX.Z1 is assigned.  Usage: m7fuzz CASES SEED; exit 1 on a mismatch. */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define INLINE inline
#define RED_SHIFT_BITS 11
#define GREEN_SHIFT_BITS 6
#define M7 19
static struct { uint32_t Mode7Repeat; } PPU;
#include "m7fuzz_ext.h"

static uint32_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int32_t s13(void) { return ((int32_t) (rnd() << 19)) >> 19; }
static int16_t mat(void)
{
	switch (rnd() % 4) {
	case 0: return (int16_t) rnd();
	case 1: return (int16_t) ((rnd() % 0x400) - 0x200);
	case 2: return (rnd() & 1) ? 0x100 : 0;
	default: return (int16_t) ((rnd() % 0x8000) - 0x4000);
	}
}
static uint8_t VRAM[0x10000];
static uint16_t cols[256];
static uint16_t scr[2][512];	/* [0..255] main, [256..511] sub (GFX.Delta = 256) */
static uint8_t dep[2][512];	/* GFX.DepthDelta = 256 */

int main(int argc, char **argv)
{
	long cases = argc > 1 ? atol(argv[1]) : 100000;
	rs = argc > 2 ? (uint32_t) atol(argv[2]) : 1;
	long bad = 0, px = 0, inr = 0, outr = 0;
	for (long c = 0; c < cases; c++) {
		int add = rnd() & 1;
		uint32_t i;
		for (i = 0; i < sizeof VRAM; i++) VRAM[i] = (uint8_t) rnd();
		for (i = 0; i < 256; i++) cols[i] = (uint16_t) rnd();
		for (i = 0; i < 512; i++) {
			scr[0][i] = (uint16_t) rnd();
			dep[0][i] = (uint8_t) (rnd() % 4 == 0 ? rnd() % 3 : rnd());
		}
		memcpy(scr[1], scr[0], sizeof scr[0]); memcpy(dep[1], dep[0], sizeof dep[0]);
		PPU.Mode7Repeat = rnd() % 4;
		int hflip = rnd() & 1, vflip = rnd() & 1;
		uint32_t Left = rnd() % 257, Right = rnd() % 257;
		if (rnd() % 3 == 0) { Left = 0; Right = 256; }
		if (Right <= Left) { uint32_t t = Left; Left = Right; Right = t; }
		if (Right == Left) Right = Left + 1 > 256 ? 256 : Left + 1;
		if (Right == Left) Left--;
		int32_t HOffset = s13(), VOffset = s13(), CentreX = s13(), CentreY = s13();
		int32_t MatrixA = mat(), MatrixB = mat(), MatrixC = mat(), MatrixD = mat();
		if (rnd() & 1) {	/* a plane mostly in 0..1023 (as games use it) */
			HOffset = (int32_t) (rnd() % 1400) - 256; VOffset = (int32_t) (rnd() % 1400) - 256;
			CentreX = (int32_t) (rnd() % 1024); CentreY = (int32_t) (rnd() % 1024);
			MatrixA = (int32_t) (rnd() % 0x300) - 0x80; MatrixD = (int32_t) (rnd() % 0x300) - 0x80;
			MatrixB = (int32_t) (rnd() % 0x200) - 0x100; MatrixC = (int32_t) (rnd() % 0x200) - 0x100;
		}
		int32_t Line = rnd() % 240, yy;
		const uint32_t M7Mask = (rnd() & 1) ? 0xff : 0x7f;
		const uint8_t M7Depth0 = (uint8_t) (rnd() % 3 == 0 ? rnd() % 4 : rnd());
		const ptrdiff_t M7DepthDelta = 256;
		const int32_t M7Delta = 256;
		const uint32_t M7Fixed = rnd() & 0xffff;
		uint16_t* ScreenColors = cols;
		uint8_t* const VRAM0 = VRAM;
		uint8_t* VRAM1 = VRAM0 + 1;
		int32_t startx, endx, dir, aa, cc, xx, AA, CC, BB, DD;
		yy = vflip ? 255 - Line : Line;
		yy += CLIP_10_BIT_SIGNED(VOffset - CentreY);
		BB = MatrixB * yy + (CentreX << 8);
		DD = MatrixD * yy + (CentreY << 8);
		if (hflip) { startx = Right - 1; endx = Left - 1; dir = -1; aa = -MatrixA; cc = -MatrixC; }
		else { startx = Left; endx = Right; dir = 1; aa = MatrixA; cc = MatrixC; }
		xx = startx + CLIP_10_BIT_SIGNED(HOffset - CentreX);
		AA = MatrixA * xx;
		CC = MatrixC * xx;
		if (rnd() % 3 == 0) {	/* put a range edge exactly on a pixel */
			static const int32_t edge[4] = { 0, -1, 0x3ffff, 0x40000 };
			int32_t k = (int32_t) (rnd() % (Right - Left));
			if (rnd() & 1) BB = edge[rnd() % 4] - (AA + k * aa) + (int32_t) (rnd() % 3) - 1;
			else DD = edge[rnd() % 4] - (CC + k * cc) + (int32_t) (rnd() % 3) - 1;
		}
		/* reference: the C loop */
		uint8_t M7Z1 = 0xee;
		{
			uint16_t* p = scr[0] + Left; uint8_t* d = dep[0] + Left;
			int32_t AA0 = AA, CC0 = CC;
			if (add)
				M7_LOOPS(*(d + M7DepthDelta) ? (*(d + M7DepthDelta) != 1 ? COLOR_ADD(ScreenColors[b & M7Mask], p[M7Delta]) : COLOR_ADD(ScreenColors[b & M7Mask], M7Fixed)) : ScreenColors[b & M7Mask], M7Depth0)
			else
				M7_LOOPS(ScreenColors[b & M7Mask], M7Depth0)
			AA = AA0; CC = CC0;
		}
		uint8_t refz = M7Z1;
		/* the span code, filled as in RENDER_BACKGROUND_MODE7_S */
		M7Z1 = 0xee;
		{
			uint16_t* p = scr[1] + Left; uint8_t* d = dep[1] + Left;
			struct m7span s;
			s.U = (uint32_t) AA + (uint32_t) BB;
			s.V = (uint32_t) CC + (uint32_t) DD;
			s.du = (uint32_t) aa;
			s.dv = (uint32_t) cc;
			s.p = (uint16_t*) p;
			s.d = d;
			s.n = (uint32_t) (Right - Left);
			s.vram = VRAM0;
			s.cols = ScreenColors;
			s.mask = M7Mask;
			s.z = M7Depth0;
			s.xh = startx + HOffset;
			s.dir = dir;
			s.r3y = (yy + CentreY) & 7;
			s.sdelta = M7Delta * 2;
			s.zdelta = (int32_t) M7DepthDelta;
			s.fixed = (uint16_t) M7Fixed;
			if (s.n && m7_span_run(&s, PPU.Mode7Repeat, add))
				M7Z1 = M7Depth0;
		}
		px += Right - Left;
		{	/* pixel statistics: in range or not (Repeat != 0) */
			int32_t U = AA + BB, V = CC + DD; uint32_t k;
			for (k = 0; k < Right - Left; k++, U += aa, V += cc)
				if ((((U >> 8) | (V >> 8)) & ~0x3ff) == 0) inr++; else outr++;
		}
		if (memcmp(scr[0], scr[1], sizeof scr[0]) || memcmp(dep[0], dep[1], sizeof dep[0]) || refz != M7Z1) {
			if (bad++ < 10)
				printf("MISMATCH case %ld add %d rep %u hflip %d L %u R %u U %08x V %08x du %d dv %d z1 %02x/%02x\n",
				       c, add, PPU.Mode7Repeat, hflip, Left, Right, (uint32_t) (AA + BB), (uint32_t) (CC + DD), aa, cc, refz, M7Z1);
		}
	}
	printf("m7fuzz cases=%ld pixels=%ld in_range=%ld out_of_range=%ld mismatches=%ld\n", cases, px, inr, outr, bad);
	return bad != 0;
}

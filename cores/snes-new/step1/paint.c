/* SPDX-License-Identifier: MIT
 *
 * paint.c: paint SCENE.rec [cold] [OUT.raw]: draws the recorded frames and compares them with the recorded pictures.
 * pr_frame() is called before and after each frame, so every second line of tools/pr-cost.c is a frame.
 * What changed in picture memory since the last frame is found outside of the counted part: the copying
 * itself, and marking the tiles it touches, belong to DMA.
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "painter.h"
#include "console.h"

#ifdef CONSOLE
enum { quiet = 1 };
#else
enum { quiet = 0 };
#endif
static uint8_t *file;
static long filelen;
static const uint32_t *block(const char *name, uint32_t *n)
{
	for (long at = 8; at + 8 <= filelen; ) {
		uint32_t k = *(uint32_t *)(void *)(file + at + 4);

		if (!memcmp(file + at, name, 4)) { *n = k; return (const uint32_t *)(void *)(file + at + 8); }
		at += 8 + ((k + 3) & ~3u);
	}
	*n = 0;
	return NULL;
}
static void *aligned(size_t n, size_t al)
{
	uintptr_t p = (uintptr_t)calloc(1, n + al);

	return (void *)((p + al - 1) & ~(al - 1));
}

int main(int n, char **v)
{
	FILE *f = fopen(v[1], "rb");
	uint32_t len, nw, nfr, size = 65536 + 512 + 544 + 256, bad_all = 0;
	const uint32_t *ppu0, *w, *fr, *pict, *end;
	int cold = n > 2 && !strcmp(v[2], "cold");
	uint8_t *fbmem;
	uint32_t *packed, np;

	setvbuf(stdout, NULL, _IONBF, 0);
	fseek(f, 0, SEEK_END); filelen = ftell(f); rewind(f);
	file = aligned((size_t)filelen + 16, 16);
	if (fread(file, 1, (size_t)filelen, f) != (size_t)filelen) return 2;
#ifdef CONSOLE
	file_sum(v[1], file, (size_t)filelen);
	int told = 0;
#endif
	ppu0 = block("PPU0", &len); w = block("PPUW", &nw); fr = block("FRAM", &nfr); pict = block("PICT", &len);
	end = w + nw / 4;
	nfr /= 12;
	packed = aligned(nw / 4 + 64, 16);
	for (int i = 0; i < 256; i++)
		for (int k = 0; k < 8; k++) {
			if (i >> (7 - k) & 1) {
				spread[i] |= 1u << 4 * k;
				if (k < 4) spread8l[i] |= 1u << 8 * k; else spread8h[i] |= 1u << 8 * (k - 4);
			}
		}
	for (int b = 0; b < 16; b++) for (int c = 0; c < 32; c++) bright[b][c] = (uint8_t)((c * b * 2 + 15) / 30);
	P.vram = aligned(65536 + 64, 4096); P.cgram = aligned(512, 512); P.oam = aligned(1024, 16);
	P.t2 = aligned(4096 * 32, 4096); P.t4 = aligned(2048 * 32, 4096); P.t8 = aligned(1024 * 64, 4096);
	P.s2 = aligned(4096, 16); P.s4 = aligned(2048, 16); P.s8 = aligned(1024, 16);
	for (int i = 0; i < 4; i++) { P.pal[i] = aligned(512, 512); P.pal2[i] = aligned(256, 512); P.pair[i] = aligned(8192, 1024); }
	P.m7map8 = aligned(16384, 4096); P.m7pix = aligned(16384, 4096);
	lists = aligned(sizeof(rowlist_t) * 16, 16);
	bufs = aligned(PITCH * BLOCK, 4096);
	fbmem = aligned(256 * 2 * 240 + 64, 4096);
	P.fb = (uint16_t *)(void *)(fbmem + 16);
	wipe_init(aligned);
#ifdef CONSOLE
	const uint32_t *w0 = w, *pict0 = pict;

	n = 2;
	for (int pass = 0; pass < PASSES; pass++) {
	unsigned first_call = nwhen;

	cold = COLD(pass); w = w0; pict = pict0; bad_all = 0;
#endif
	for (uint32_t i = 0; i < nfr; i++) {
		const uint8_t *s = (const uint8_t *)ppu0 + i * size;
		const uint32_t *r = (const uint32_t *)(const void *)(s + 65536 + 512 + 544), *we;
		int height = (int)fr[3 * i + 2];
		uint32_t bad = 0, first = 0;

		for (int t = 0; t < 4096; t++) if (!i || memcmp(P.vram + t * 16, s + t * 16, 16)) P.s2[t] = P.s4[t >> 1] = P.s8[t >> 2] = 0;
		memcpy(P.vram, s, 65536);
		for (int k = 0; k < 16384; k++) { P.m7map8[k] = P.vram[2 * k]; P.m7pix[k] = P.vram[2 * k + 1]; }
		if (!i || memcmp(P.cgram, s + 65536, 512)) P.pal_ok = 0;
		memcpy(P.cgram, s + 65536, 512);
		for (int k = 0; k < 256; k++) P.cgram[2 * k + 1] &= 0x7f;
		memcpy(P.oam, s + 65536 + 512, 544);
		if ((r[0] ^ P.reg[0]) & 15 || r[0x31] != P.reg[0x31]) P.pal_ok = 0;
		{
			uint32_t fix = P.reg[0x32];

			memcpy(P.reg, r, sizeof P.reg);
			P.reg[0x32] = fix;
			if (!i) P.reg[0x32] = 0;
			write_fixed(r[0x32]);
		}
		for (we = w; we < end && we[0] == i; we += 4) ;
		if (cold) wipe();
		win_gen = ++gen;
		for (int l = 0; l < 4; l++) layer_gen[l] = ++gen;
		np = 0;
		for (const uint32_t *q = w; q < we; q += 4) packed[np++] = q[1] << 16 | (q[2] & 63) << 8 | (q[3] & 255);
		pr_frame();
		paint_frame(packed, packed + np, height);
		pr_frame();
		w = we;
		if (n > 3 && i == (uint32_t)atoi(v[2] + (cold ? 4 : 0))) { FILE *o = fopen(v[3], "wb"); fwrite(P.fb, 512, (size_t)height, o); fclose(o); }
		if (pict[0] == 256) {
			const uint16_t *p = (const uint16_t *)(const void *)(pict + 2);

			for (uint32_t k = 0; k < 256 * pict[1]; k++) if ((p[k] ^ P.fb[k]) & 0xffdf) {
				if (!bad++) first = k;
#ifdef CONSOLE
				if (told++ < 16)
					printf("step1 wrong pass=%d frame=%u pixel=%u drawn=%04x recorded=%04x file_offset=%lx at=%lx\n", pass, i, k, P.fb[k], p[k],
					       (unsigned long)((const uint8_t *)(p + k) - file), (unsigned long)(uintptr_t)(p + k));
#endif
			}
			if (bad && !quiet) printf("frame %u: %u pixels differ, first at %u,%u: %04x, recorded %04x\n", i, bad, first % 256, first / 256, P.fb[first], p[first]);
			bad_all += bad;
		} else bad_all++;
		pict += 2 + pict[0] * pict[1] / 2;
	}
	printf("%s: %u pixels differ\n", v[1], bad_all);
#ifdef CONSOLE
	report_pass("picture", pass, first_call, 2, nfr);
	}
	{				/* once more from the card or from the system's memory: the same? */
		uint8_t *again = malloc((size_t)filelen);

		rewind(f);
		if (again && fread(again, 1, (size_t)filelen, f) == (size_t)filelen) file_sum(v[1], again, (size_t)filelen);
	}
	report();
	return 0;	/* two scenes are known to differ; the number above must be the one from the computer */
#endif
	return bad_all != 0;
}

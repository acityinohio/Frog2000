/* SPDX-License-Identifier: MIT
 * cmp ROM [CMD (-1 = all) [CASES]]: every Cx4 command of the core against the game's own Cx4 program in the interpreter (hg51b.h) */
#include <signal.h>
#include <setjmp.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include "memmap.h"
#include "c4.c"
#include "c4emu.c"
#include "hg51b.h"
static uint8_t rom[1 << 22]; static uint8_t fill[0x8000], M[2][0x2000]; static uint32_t romn;
static uint8_t zero[65536];
static uint8_t *S9xGetMemPointer(uint32_t a) { a &= 0xffffff; if ((a & 0xffff) < 0x8000) return (a & 0xe000) == 0x6000 ? Memory.C4RAM + (a & 0x1fff) : zero; a = ((a >> 1) & 0x3f8000) | (a & 0x7fff); return a + 65536 < sizeof rom ? rom + a : zero; }
static uint8_t bus(uint32_t a) { return *S9xGetMemPointer(a); }
static sigjmp_buf J; static void fpe(int s) { (void)s; siglongjmp(J, 1); }
static uint32_t rs = 12345; static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int rr(int lo, int hi) { return lo + (int)(rnd() % (unsigned)(hi - lo + 1)); }
static void w3(int r, uint32_t v) { uint8_t *p = M[0] + 0x1f80 + r * 3; p[0] = v; p[1] = v >> 8; p[2] = v >> 16; }
static uint32_t g3(int k, int r) { uint8_t *p = M[k] + 0x1f80 + r * 3; return p[0] | p[1] << 8 | p[2] << 16; }
static hg_t H; static int trap, lle;
static void go(int page, int cmd) { /* M[0] = input; after: M[0] core, M[1] program */
	memcpy(M[1], M[0], 0x2000); trap = 0; Memory.C4RAM = M[1]; H.st[0] = 0; lle = hg_run(&H, M[1], rom + 0x10000, page, cmd);
	Memory.C4RAM = M[0]; M[0][0x1f4d] = page; if (sigsetjmp(J, 1)) trap = 1; else S9xSetC4(cmd, 0x7f4f);
}
typedef struct { const char *n; long c, d, d1; int mx; char ex[160]; } st_t; static st_t T[16]; static int nT;
static void cnt(int i, const char *n, int a, int b, int mod, const char *fmt, int x, int y, int z) {
	int d = abs(a - b); st_t *t = T + i; if (mod && d > mod / 2) d = mod - d; if (i >= nT) nT = i + 1; t->n = n; t->c++; if (d) t->d++; if (d > 1) t->d1++;
	if (d > t->mx) { t->mx = d; int k = snprintf(t->ex, sizeof t->ex, fmt, x, y, z); snprintf(t->ex + k, sizeof t->ex - k, " core %d chip %d", a, b); } }
static long traps, bad, fails; static void rep(const char *h) { printf("%s", h); if (traps) printf("  DIVISION TRAPS %ld", traps); if (bad) printf("  interpreter stops %ld", bad); puts("");
	for (int i = 0; i < nT; i++) printf("   %-14s %8ld cases  different %5.1f%%  by more than 1 %5.1f%%  most %d  %s\n", T[i].n, T[i].c, 100.0 * T[i].d / T[i].c, 100.0 * T[i].d1 / T[i].c, T[i].mx, T[i].ex);
	for (int i = 0; i < nT; i++) fails += T[i].d; fails += traps + bad;
	memset(T, 0, sizeof T); nT = 0; traps = bad = 0; }
static int s16(uint32_t v) { return (int16_t)v; } static int s24(uint32_t v) { return (int32_t)(v << 8) >> 8; }
static int ok(void) { if (trap) traps++; if (lle) bad++; return !trap && !lle; }
static void clr(void) { for (int i = 0; i < 16; i++) w3(i, 0); }
#define FOR16 for (int i = 0; i < NC / 10; i++)
static int NC = 200000;
int main(int ac, char **av) {
	FILE *f = fopen(av[1], "rb"); romn = fread(rom, 1, sizeof rom, f); fclose(f); (void)romn; memset(fill, 0, sizeof fill); hg_tables(); hg_bus = bus; signal(SIGFPE, fpe); int only = ac > 2 ? strtol(av[2], 0, 16) : -1; if (ac > 3) NC = atoi(av[3]);
#define C(x) if (only < 0 || only == (x))
	C(0x1f) { for (int x = -300; x <= 300; x += 3) for (int y = -300; y <= 300; y += 3) { clr(); w3(0, x & 0xffff); w3(1, y & 0xffff); go(2, 0x1f); if (ok()) cnt(0, "angle", g3(0, 2), g3(1, 2), 0, "(%d,%d)", x, y, 0); } rep("1f angle of a vector, +-300");
		for (int i = 0; i < NC; i++) { int x = rr(-32768, 32767), y = rr(-32768, 32767); clr(); w3(0, x & 0xffff); w3(1, y & 0xffff); go(2, 0x1f); if (ok()) cnt(0, "angle", g3(0, 2), g3(1, 2), 0, "(%d,%d)", x, y, 0); } rep("1f full range"); }
	C(0x0d) { for (int p = 0; p < 2; p++) { for (int i = 0; i < NC; i++) { int x = p ? rr(-32768, 32767) : rr(-400, 400), y = p ? rr(-32768, 32767) : rr(-400, 400), d = p ? rr(0, 32767) : rr(0, 0x800); clr(); w3(0, x & 0xffff); w3(1, y & 0xffff); w3(2, d); go(2, 0x0d); if (ok()) { cnt(0, "x", s16(g3(0, 3)), s16(g3(1, 3)), 0, "(%d,%d)->%d", x, y, d); cnt(1, "y", s16(g3(0, 4)), s16(g3(1, 4)), 0, "(%d,%d)->%d", x, y, d); } } rep(p ? "0d full range" : "0d set length, +-400, length 0..800h"); }
		FOR16 { int k = i & 3, d = rnd() & 0xffffff; clr(); w3(k & 1, (k & 2 ? -16 : 16) & 0xffff); w3(2, d); go(2, 0x0d); if (ok()) { cnt(0, "x", s24(g3(0, 3)), s24(g3(1, 3)), 0, "axis %d ->%d", k, d, 0); cnt(1, "y", s24(g3(0, 4)), s24(g3(1, 4)), 0, "axis %d ->%d", k, d, 0); } } rep("0d vectors of length 16, any length");
		clr(); w3(2, 0x400); go(2, 0x0d); printf("   zero vector: trap %d core %d,%d chip %d,%d (%d)\n", trap, s16(g3(0, 3)), s16(g3(0, 4)), s16(g3(1, 3)), s16(g3(1, 4)), lle); fails += trap || g3(0, 3) != g3(1, 3) || g3(0, 4) != g3(1, 4); }
	C(0x15) for (int p = 0; p < 2; p++) { for (int i = 0; i < NC; i++) { int x = p ? rr(-32768, 32767) : rr(-500, 500), y = p ? rr(-32768, 32767) : rr(-500, 500); clr(); w3(0, x & 0xffff); w3(1, y & 0xffff); go(2, 0x15); if (ok()) cnt(0, "length", READ_WORD(M[0] + 0x1f80), g3(1, 0) & 0xffff, 0, "(%d,%d)", x, y, 0); } rep(p ? "15 full range" : "15 length, +-500"); }
	for (int c = 0x10; c <= 0x13; c += 3) C(c) for (int p = 0; p < 2; p++) { for (int i = 0; i < NC; i++) { int a = rr(0, 511), r = p ? rr(-32768, 32767) : rr(0, 0x1000); clr(); w3(0, a); w3(1, r & 0xffff); go(2, c); if (ok()) { cnt(0, "x", s24(g3(0, 2)), s24(g3(1, 2)), 0, "angle %d r %d", a, r, 0); cnt(1, "y", s24(g3(0, 3)), s24(g3(1, 3)), 0, "angle %d r %d", a, r, 0); } } char b[40]; snprintf(b, 40, "%02x polar, r %s", c, p ? "full" : "0..1000h"); rep(b); }
	C(0x05) for (int p = 0; p < 2; p++) { for (int i = 0; i < NC; i++) { int a = p ? rr(-32768, 32767) : rr(0, 0x800), r = p ? rr(-32768, 32767) : rr(1, 0x800); clr(); w3(0, (a & 0xffff) << 8); w3(1, r & 0xffff); go(2, 5); if (ok()) cnt(0, "quotient", READ_WORD(M[0] + 0x1f80), g3(1, 0) & 0xffff, 0, "%d / %d", a, r, 0); } rep(p ? "05 full" : "05 quotient, 0..800h"); }
	C(0x25) { for (int i = 0; i < NC; i++) { uint32_t a = rnd() & 0xffffff, b = rnd() & 0xffffff; clr(); w3(0, a); w3(1, b); go(2, 0x25); if (ok()) { cnt(0, "low", g3(0, 0), g3(1, 0), 0, "%x*%x", a, b, 0); cnt(1, "high", g3(0, 1), g3(1, 1), 0, "%x*%x", a, b, 0); } } rep("25 multiply"); }
	C(0x2d) for (int p = 0; p < 2; p++) { for (int i = 0; i < NC; i++) { int v[3]; clr(); for (int k = 0; k < 3; k++) { v[k] = rr(-100, 100); WRITE_WORD(M[0] + 0x1f81 + k * 3, v[k]); } for (int k = 0; k < 3; k++) M[0][0x1f89 + k] = rr(0, 127); w3(5, 0); WRITE_WORD(M[0] + 0x1f90, p ? rr(0, 0x7fff) : rr(0, 0x200)); go(2, 0x2d); if (ok()) { cnt(0, "x", s16(g3(0, 0)), s16(g3(1, 0)), 0, "(%d,%d,%d)", v[0], v[1], v[2]); cnt(1, "y", s16(g3(0, 1)), s16(g3(1, 1)), 0, "(%d,%d,%d)", v[0], v[1], v[2]); } } rep(p ? "2d full scale" : "2d transform a point, scale 0..200h"); }
	C(0x22) { for (int i = 0; i < NC / 40; i++) { int a = rr(0, 511), b = rr(0, 511), y0 = rr(0, 0x300), x0 = rr(0, 0x300); clr(); w3(0, x0); w3(1, y0); w3(2, x0 + rr(-20, 276)); w3(3, y0 + rr(-20, 244)); w3(4, a); w3(5, b); WRITE_WORD(M[0] + 0x1f93, rr(0, 64)); M[0][0x1f92] = 0; memset(M[0] + 0x800, 0, 512); go(2, 0x22); if (ok()) for (int j = 0; j < 225; j++) { int l0 = M[0][0x800 + j], r0 = M[0][0x900 + j], l1 = M[1][0x800 + j], r1 = M[1][0x900 + j]; if (l0 > r0 && l1 > r1) l0 = l1, r0 = r1; cnt(0, "left", l0, l1, 0, "a %d b %d line %d", a, b, j); cnt(1, "right", r0, r1, 0, "a %d b %d line %d", a, b, j); } } rep("22 trapezoid (window lines)"); }
	return fails != 0;
}

/* SPDX-License-Identifier: MIT
 * fuzz ROM N: the commands that work on the Cx4's memory, with random pictures and settings, core against the game's own program.  Line and part lists come from the cartridge. */
#define main main_cmp
#include "cmp.c"
#undef main
static long n, bad1, badb, tr, st; static int show;
static void cmpr(int lo, int hi, int skiplo, int skiphi, const char *t) { int d = 0, f = -1; if (trap) tr++; if (lle) st++; n++; if (trap || lle) return;
	for (int i = lo; i < hi; i++) if ((i < skiplo || i >= skiphi) && M[0][i] != M[1][i]) { if (f < 0) f = i; d++; }
	if (d) { bad1++; badb += d; if (show-- > 0) { printf("   %s #%ld: %d bytes, first %03x core %02x chip %02x  regs", t, n, d, f, M[0][f], M[1][f]); for (int i = 0; i < 16; i++) printf(" %x", g3(1, i)); puts(""); } } }
static void done(const char *t) { printf("%-34s %7ld calls  different %ld (%ld bytes)  traps %ld  interpreter stops %ld\n", t, n, bad1, badb, tr, st); fails += bad1 || tr; n = bad1 = badb = tr = st = 0; show = 2; }
static void noise(int lo, int hi) { for (int i = lo; i < hi; i++) M[0][i] = rnd() >> 7; }
#define FOR(k) for (int i = 0; i < (k); i++)
int main(int ac, char **av) {
	FILE *f = fopen(av[1], "rb"); fread(rom, 1, sizeof rom, f); fclose(f); hg_tables(); hg_bus = bus; signal(SIGFPE, fpe); int N = ac > 2 ? atoi(av[2]) : 2000; show = 2;
	for (int p = 0; p < 2; p++) { FOR(N) { memset(M[0], 0, 0x2000); noise(0, 0xc00); noise(0x1f80, 0x1fb0); w3(0, rr(1, 0xc0)); w3(1, rr(0, 255)); w3(2, rr(0, 255)); w3(3, p ? rnd() & 0xff : rr(0, 255) | rr(0, 0x3f) << 8 & 0xff00); w3(3, (rnd() & 0xff) | (p ? rr(0, 0xffff) : rr(0x40, 0x800)) << 8); w3(4, p ? rnd() & 0xffffff : rr(0, 0x400));
			if (!p) for (int k = 0; k < 0xb00 / 16; k++) for (int j = 0; j < 3; j++) { int v = rr(-200, 200); WRITE_WORD(M[0] + k * 16 + 1 + j * 4, v); } M[0][0xb00] = rr(1, 0x40); for (int k = 0xb02; k < 0xc00; k++) M[0][k] &= 0x3f;
			go(5, 0); cmpr(0, 0xc00, 0, 0, "05"); } done(p ? "05 lines, any numbers" : "05 lines"); }
	/* wireframe: the list of models is at $28:E000 (3-byte pointer, count) in Mega Man X2; X3 has none */
	if (!memcmp(rom + 0x7fc0, "MEGAMAN X2", 10) || !memcmp(rom + 0x7fc0, "ROCKMAN X2", 10)) { long out = 0; FOR(N) { memset(M[0], 0, 0x2000); noise(0, 0xc00); int k = rr(0, 7); const uint8_t *e = S9xGetMemPointer(0x28e000 + k * 4); uint32_t li = e[0] | e[1] << 8 | e[2] << 16; w3(0, li); if (e[1] >= 0x80 && (i & 2)) { memcpy(rom + 0x100000, S9xGetMemPointer(li), 256 * 5); for (int q = 0; q < 256; q++) if (!(rnd() % 6) || !q) rom[0x100000 + q * 5] = rom[0x100001 + q * 5] = 0xff; w3(0, 0x208000); } if (e[1] < 0x80) continue; M[0][0x295] = e[3] ? e[3] : 1; w3(2, rnd() & 0xffffff); w3(5, rr(0, 0x9000)); M[0][0x286] = rr(0, 95); M[0][0x289] = rr(0, 95); w3(12, (rnd() & 0xff) << 8); go(8, i & 1); if (memcmp(M[0] + 0x280, M[1] + 0x280, 24)) { out++; continue; } cmpr(0, 0xc00, 0, 0, "08"); }
		/* a line far outside the 96 x 96 picture can hit the program's own work bytes at 0x280 and change what it does next (even its line count): not copied */
		printf("%-34s %7ld calls\n", "08 with overwritten work bytes", out); if (out * 50 > N) fails++; done("08 wireframe"); }
	FOR(N) { static const int S[4] = {16, 32, 48, 64}; int w = S[rnd() % 3], h = S[rnd() % 3], sv = rnd() & 1; memset(M[0], 0, 0x2000); noise(0, 0xc00); if (sv) h = 64, w = S[rnd() & 3]; w3(0, rr(0, 511) & (rnd() & 3 ? 511 : 0x180)); w3(1, rr(0, w)); w3(2, rr(0, h)); w3(3, w); w3(4, h); w3(5, rr(1, 0x4000)); w3(6, rr(1, 0x4000)); if (!(rnd() & 3)) w3(5, 0x1000), w3(6, 0x1000); int hh = sv ? 48 : h, r0 = rr(0, hh / 8 - 1) * 8; w3(7, r0 | rr(1, (hh - r0) / 8) << 11); go(sv ? 7 : 3, 0); cmpr(0, 0xc00, 0, 0, sv ? "07" : "03"); } done("03, 07 rotation, strips");
	FOR(N) { memset(M[0], 0, 0x2000); noise(0, 0xc00); int w = rr(1, 8) * 8, h = rr(1, 8) * 8; w3(0, rr(0, w)); w3(1, rr(0, h)); w3(2, rr(0, 0x800)); w3(3, w); w3(4, h); w3(5, rr(0, 0x800)); go(0xb, 0); cmpr(0, 0xc00, 0, 0, "0b"); } done("0b spread");
	for (int p = 0; p < 2; p++) { FOR(N) { memset(M[0], 0, 0x2000); noise(0, 0xc00); for (int k = 0xb00; k < 0xc00; k++) M[0][k] = p ? rnd() : rr(0xe0, 0x130); w3(0, rnd() & 0xff); w3(1, rnd() & 0x7f); go(0xc, 0); cmpr(0, 0xc00, 0, 0, "0c"); } done(p ? "0c wave, any heights" : "0c wave"); }
	/* sprites: random part lists in the cartridge image itself */
	for (int k = 0x100000; k < 0x108000; k++) rom[k] = rnd() >> 5;
	FOR(N * 5) { memset(M[0], 0, 0x2000); noise(0, 0x220); M[0][0x620] = rr(0, 40); WRITE_WORD(M[0] + 0x621, rnd()); WRITE_WORD(M[0] + 0x623, rnd()); int o = rr(0, 100); M[0][0x625] = rnd(); M[0][0x626] = o; WRITE_WORD(M[0] + 0x627, o * 4); M[0][0x629] = o / 4; int gx = READ_WORD(M[0] + 0x621), gy = READ_WORD(M[0] + 0x623);
		for (int k = 0; k < 60; k++) { uint8_t *q = M[0] + 0x220 + k * 16; for (int j = 0; j < 16; j++) q[j] = rnd() >> 6; WRITE_WORD(q, gx + rr(-300, 300)); WRITE_WORD(q + 2, gy + rr(-300, 300)); uint32_t a = rr(0x8000, 0xf000) & ~255; q[7] = 0; q[8] = a >> 8; q[9] = 0x20; rom[0x100000 + (a & 0x7fff)] = rr(1, 12); }
		go(0, 0); cmpr(0, 0xc00, 0, 0, "00"); } done("00 sprites");
	FOR(N) { memset(M[0], 0, 0x2000); noise(0, 0xc00); w3(0, rnd() & 0xffffff); go(0xe, i & 1 ? 0x40 : 0x54); if (i & 1) cmpr(0x1f80, 0x1f82, 0, 0, "0e:40"); else cmpr(0x1f83, 0x1f89, 0, 0, "0e:54"); } done("0e sum, square");
	memset(M[0], 0, 0x2000); go(0xe, 0x5c); cmpr(0, 48, 0, 0, "0e:5c"); go(0xe, 0x89); cmpr(0x1f80, 0x1f83, 0, 0, "0e:89"); for (int i = 0; i < 16; i++) { go(0xe, i * 4); cmpr(0x1f80, 0x1f81, 0, 0, "0e:imm"); } done("0e constants, checksum");
	return fails != 0; }

/* SPDX-License-Identifier: MIT
 * A small interpreter of the Cx4's processor (Hitachi HG51B, public register and instruction documentation), test reference only.
 * It runs the programs that are in the game cartridge itself.  Data ROM: computed from its documented formulas.
 * Little-endian 24-bit registers; C4RAM is the core's 8 KB at $6000..$7FFF: data RAM 0..0xBFF, registers R0..R15 at 0x1F80. */
#include <stdint.h>
#include <stdio.h>
#include <math.h>
typedef struct { uint32_t a, p, mdr, rom, ram, mar, dpr, r[16]; int64_t mul; int n, z, c, v, busy; uint8_t bus; unsigned pb, pc, sp, st[8]; uint8_t *m; long steps; int err; } hg_t;
static uint32_t hg_rom[1024];
static uint8_t (*hg_bus)(uint32_t);
static const uint32_t hg_k[16] = {0,0xffffff,0xff00,0xff0000,0xffff,0xffff00,0x800000,0x7fffff,0x8000,0x7fff,0xff7fff,0xffff7f,0x10000,0xfeffff,0x100,0xfeff};
#define M24 0xffffffu
static int32_t sx24(uint32_t x) { return (int32_t)(x << 8) >> 8; }
static void hg_tables(void) {
	const double P = 3.14159265358979323846;
	for (int i = 0; i < 256; i++) hg_rom[i] = i ? 0x800000 / i : M24;
	for (int i = 0; i < 256; i++) hg_rom[256 + i] = (uint32_t)(sqrt(i) * 0x100000) & M24;
	for (int i = 0; i < 128; i++) {
		hg_rom[0x200 + i] = (uint32_t)(sin(i * P / 256) * 0x1000000) & M24;
		hg_rom[0x280 + i] = (uint32_t)(asin(i / 128.0) * 0x1000000 / P) & M24; /* half turn = 0x1000000: checked against the angle program */
		hg_rom[0x300 + i] = (uint32_t)(tan(i * P / 256) * 0x10000 + 1e-6) & M24;
		double c = cos(i * P / 256) * 0x1000000; hg_rom[0x380 + i] = c > M24 ? M24 : (uint32_t)c;
	}
}
static uint32_t hg_get(hg_t *h, unsigned g) {
	g &= 0x7f;
	if (g >= 0x60) return h->r[g & 15];
	if (g >= 0x50) return hg_k[g & 15];
	switch (g) {
	case 0x00: return h->a; case 0x01: return (uint32_t)(h->mul >> 24) & M24; case 0x02: return (uint32_t)h->mul & M24;
	case 0x03: return h->mdr; case 0x08: return h->rom; case 0x0c: return h->ram; case 0x13: return h->mar; case 0x1c: return h->dpr;
	case 0x20: return h->pc; case 0x28: return h->p; case 0x2e: case 0x2f: h->busy = 1; h->bus = hg_bus(h->mar); return 0;
	}
	h->err = 1; return 0;
}
static void hg_put(hg_t *h, unsigned g, uint32_t v) {
	g &= 0x7f; v &= M24;
	if (g >= 0x60) { h->r[g & 15] = v; return; }
	switch (g) {
	case 0x00: h->a = v; return; case 0x01: h->mul = (h->mul & M24) | ((int64_t)v << 24); return; case 0x02: h->mul = (h->mul & ~(int64_t)M24) | v; return;
	case 0x03: h->mdr = v; return; case 0x08: h->rom = v; return; case 0x0c: h->ram = v; return; case 0x13: h->mar = v; return; case 0x1c: h->dpr = v; return;
	case 0x20: h->pc = v & 255; return; case 0x28: h->p = v & 0x7fff; return;
	case 0x2e: case 0x2f: return;
	}
	if (g >= 0x50) return;
	h->err = 2;
}
static uint32_t hg_nz(hg_t *h, uint32_t v) { v &= M24; h->n = v >> 23; h->z = !v; return v; }
static uint32_t hg_add(hg_t *h, uint32_t x, uint32_t y) { uint32_t z = x + y; h->c = z > M24; h->v = (~(x ^ y) & (x ^ z)) >> 23 & 1; return hg_nz(h, z); }
static uint32_t hg_sub(hg_t *h, uint32_t x, uint32_t y) { uint32_t z = x - y; h->c = x >= y; h->v = ((x ^ y) & (x ^ z)) >> 23 & 1; return hg_nz(h, z); }
static void hg_jump(hg_t *h, unsigned op, int call) { if (call) { for (int i = 7; i; i--) h->st[i] = h->st[i - 1]; h->st[0] = h->pb << 8 | h->pc; h->sp++; } if (op & 0x200) h->pb = h->p; h->pc = op & 255; }
static uint8_t *hg_dram(hg_t *h, uint32_t a) { static uint8_t none; a &= 0xfff; return a < 0xc00 ? h->m + a : (none = 0, &none); }
/* run program page:pc; prog = pointer to the cartridge image of the program base.  0 = stopped by itself */
static int hg_run(hg_t *h, uint8_t *m, const uint8_t *prog, unsigned page, unsigned pc) {
	static const unsigned char sh[4] = {0, 1, 8, 16};
	h->m = m; h->pb = page; h->pc = pc; h->sp = 0; h->err = 0; h->steps = 0; h->busy = 0;
	for (int i = 0; i < 16; i++) h->r[i] = m[0x1f80 + i * 3] | m[0x1f81 + i * 3] << 8 | m[0x1f82 + i * 3] << 16;
	for (;;) {
		const uint8_t *q = prog + h->pb * 512 + h->pc * 2; unsigned op = q[0] | q[1] << 8, imm = op & 255, k; uint32_t x, y; int f;
		h->pc = (h->pc + 1) & 255; if (!h->pc) h->pb++;
		if (h->busy && ++h->busy == 3) { h->mdr = h->bus; h->busy = 0; } /* the byte is there one instruction later (all programs wait for it) */
		if (++h->steps > 20000000 || h->err) return -1;
		switch (op >> 10) {
		case 0x00: case 0x07: case 0x11: break;                               /* nop, wait for the bus */
		case 0x02: hg_jump(h, op, 0); break;
		case 0x03: if (h->z) hg_jump(h, op, 0); break;
		case 0x04: if (h->c) hg_jump(h, op, 0); break;
		case 0x05: if (h->n) hg_jump(h, op, 0); break;
		case 0x06: if (h->v) hg_jump(h, op, 0); break;
		case 0x09: k = op >> 8 & 3; f = k == 0 ? h->v : k == 1 ? h->c : k == 2 ? h->z : h->n; if (f == (int)(op & 1)) h->pc = (h->pc + 1) & 255; break;
		case 0x0a: hg_jump(h, op, 1); break;
		case 0x0b: if (h->z) hg_jump(h, op, 1); break;
		case 0x0c: if (h->c) hg_jump(h, op, 1); break;
		case 0x0d: if (h->n) hg_jump(h, op, 1); break;
		case 0x0e: if (h->v) hg_jump(h, op, 1); break;
		case 0x0f: h->pb = h->st[0] >> 8; h->pc = h->st[0] & 255; for (int i = 0; i < 7; i++) h->st[i] = h->st[i + 1]; h->sp--; break;
		case 0x10: h->mar = (h->mar + 1) & M24; break;
		case 0x12: case 0x13: case 0x14: case 0x15:
			x = (h->a << sh[op >> 8 & 3]) & M24; y = op & 0x400 ? imm : hg_get(h, imm);
			if (op & 0x1000) hg_sub(h, x, y); else hg_sub(h, y, x); break;
		case 0x16: k = op >> 8 & 3; if (k == 1) h->a = hg_nz(h, (int8_t)h->a); else if (k == 2) h->a = hg_nz(h, (int16_t)h->a); else return -2; break;
		case 0x18: case 0x19: x = op & 0x400 ? imm : hg_get(h, imm); k = op >> 8 & 3; if (k == 0) h->a = x; else if (k == 1) h->mdr = x; else if (k == 2) h->mar = x; else h->p = x & 0x7fff; break;
		case 0x1a: case 0x1b: k = op >> 8 & 3; if (k == 3) return -3; x = op & 0x400 ? h->dpr + imm : h->a; h->ram = (h->ram & ~(255u << k * 8)) | (uint32_t)*hg_dram(h, x) << k * 8; break;
		case 0x1c: h->rom = hg_rom[h->a & 0x3ff]; break;
		case 0x1d: h->rom = hg_rom[op & 0x3ff]; break;
		case 0x1f: if (op & 0x100) h->p = (h->p & 255) | (imm & 0x7f) << 8; else h->p = (h->p & 0x7f00) | imm; break;
		case 0x20: case 0x21: case 0x22: case 0x23: case 0x24: case 0x25:
			x = (h->a << sh[op >> 8 & 3]) & M24; y = op & 0x400 ? imm : hg_get(h, imm); k = op >> 11 & 3;
			h->a = k == 0 ? hg_add(h, x, y) : k == 1 ? hg_sub(h, y, x) : hg_sub(h, x, y); break;
		case 0x26: case 0x27: h->mul = ((int64_t)sx24(h->a) * sx24(op & 0x400 ? imm : hg_get(h, imm))) & 0xffffffffffffll; break;
		case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x2f:
			x = (h->a << sh[op >> 8 & 3]) & M24; y = op & 0x400 ? imm : hg_get(h, imm); k = op >> 11 & 3;
			h->a = hg_nz(h, k == 0 ? ~(x ^ y) : k == 1 ? x ^ y : k == 2 ? x & y : x | y); break;
		case 0x30: case 0x31: case 0x32: case 0x33: case 0x34: case 0x35: case 0x36: case 0x37:
			k = (op & 0x400 ? imm : hg_get(h, imm)) & 31; if (k > 24) k = 0; x = h->a;
			switch (op >> 11 & 3) { case 0: x = x >> k; break; case 1: x = (uint32_t)(sx24(x) >> k); break; case 2: x = x >> k | x << (24 - k); break; case 3: x = k < 24 ? x << k : 0; }
			h->a = hg_nz(h, x); break;
		case 0x38: k = op >> 8 & 3; if (k > 1) return -4; hg_put(h, imm, k ? h->mdr : h->a); if ((imm & 0x7e) == 0x2e) return -5; break;
		case 0x3a: case 0x3b: k = op >> 8 & 3; if (k == 3) return -3; x = op & 0x400 ? h->dpr + imm : h->a; *hg_dram(h, x) = h->ram >> k * 8; break;
		case 0x3c: x = h->a; h->a = hg_get(h, imm); hg_put(h, imm, x); break;
		case 0x3e: h->a = h->p = h->ram = h->dpr = 0; break;
		case 0x3f:
			for (int i = 0; i < 16; i++) { m[0x1f80 + i * 3] = h->r[i]; m[0x1f81 + i * 3] = h->r[i] >> 8; m[0x1f82 + i * 3] = h->r[i] >> 16; }
			return h->err ? -1 : 0;
		default: fprintf(stderr, "hg51b: op %04x at %02x:%02x\n", op, h->pb, h->pc); return -6;
		}
	}
}

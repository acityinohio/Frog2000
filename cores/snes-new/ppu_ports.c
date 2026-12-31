/* SPDX-License-Identifier: MIT
 *
 * ppu_ports.c: the ports of the picture chip: its memories, the counters, the multiplication.
 * Drawing is the next piece; until then the registers are only kept.
 *
 * Sources: Fullsnes ("SNES Memory OAM / VRAM / CGRAM Access", "SNES PPU Timers and Status", "SNES Maths",
 * "SNES Unpredictable Things"), Super Famicom Development Wiki ("Registers", "Timing").
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "snes.h"

static int free_to_use(void)	/* may the processor use the memory of the picture chip now? */
{
	return sn.vblank || sn.reg[0x00] & 0x80;
}

/* the word that the address means, after the translation for pictures drawn point by point */
static unsigned vram_at(void)
{
	unsigned a = sn.vram_addr, n = sn.reg[0x15] >> 2 & 3;

	if (n) {
		unsigned bits = 7 + n, mask = (1u << bits) - 1, low = a & mask;

		a = (a & ~mask) | ((low << 3 | low >> (bits - 3)) & mask);
	}
	return (a & 0x7fff) * 2;
}
static void vram_step(void)
{
	static const uint8_t step[4] = { 1, 32, 128, 128 };

	sn.vram_addr = (uint16_t)(sn.vram_addr + step[sn.reg[0x15] & 3]);
}
static void vram_fetch(void)
{
	unsigned a = vram_at();

	if (free_to_use())
		sn.vram_ahead = (uint16_t)(sn.vram[a] | sn.vram[a + 1] << 8);
}

/* only what is there when the next line comes counts */
static void touched(unsigned r)
{
#ifdef PAINTER
	painter_touched[r >> 5] |= 1u << (r & 31);
#else
	(void)r;
#endif
}
static void oam_restart(void)
{
	sn.oam_addr = (uint16_t)(sn.oam_reload << 1);
	touched(0x04);
}
static unsigned oam_at(void)
{
	return sn.oam_addr & 0x200 ? 0x200 | (sn.oam_addr & 0x1f) : sn.oam_addr & 0x1ff;
}

/* 2100 as it was, while a picture is drawn: the address of the sprites comes back when the blank ends */
void ppu_vblank(void)
{
	if (!(sn.reg[0x00] & 0x80))
		oam_restart();
}

void ppu_latch(void)
{
	if (!(sn.wrio & 0x80))
		return;
	sn.hv_h = (uint16_t)snes_dot();
	sn.hv_v = sn.v;
	sn.hv_latched = 1;
}

void ppu_power(void)
{
	sn.reg[0x00] = 0x80;
	sn.reg[0x05] = 0x0f;
	sn.reg[0x15] = 0x0f;
	sn.m7[0] = sn.m7[1] = -1;
	sn.hv_h = sn.hv_v = 0x1ff;
#ifdef PAINTER
	painter_new();
#endif
}

/* What is behind these three ports changes.  They stand apart so that ppu_write() needs no room on the stack: it runs some
 * thousand times in a picture, and mostly nothing changes.  Lines that wait want the old value. */
static __attribute__((noinline)) void new_oam(uint8_t *o, uint32_t low, uint8_t v)	/* low: above 255 if there is only one byte */
{
#ifdef PAINTER
	if (painter_sees)
		ppu_finish();
	painter_sprites = 1;
#endif
	if (low < 256)
		o[-1] = (uint8_t)low;
	*o = v;
}
static __attribute__((noinline)) void new_vram(unsigned a, uint8_t v)
{
#ifdef PAINTER
	if (painter_sees)
		ppu_finish();
	painter_dirty[a >> 11] |= 1u << (a >> 6 & 31);
#endif
	sn.vram[a] = v;
}
void ppu_write(unsigned r, uint8_t v)
{
	uint8_t was;
	unsigned a;

	if (r >= 0x34)
		return;
	was = sn.reg[r];
	sn.reg[r] = v;
	if (r == 0x04) {
		uint8_t *o;
		uint32_t low = sn.oam_low;

		a = oam_at();
		o = sn.oam + a;
		sn.oam_addr = (uint16_t)((sn.oam_addr + 1) & 0x3ff);
		if (sn.reg[0x03] & 0x80)
			touched(0x04);
		if (!(a & 1))
			sn.oam_low = v;
		if (a >= 0x200)
			low = 256;
		else if (!(a & 1))
			return;
		else if (o[-1] == low)
			low = 256;
		if (*o != v || low < 256)	/* half of them are the same in each picture */
			new_oam(o, low, v);
		return;
	}
	if (r >> 1 == 0x18 >> 1) {
		a = vram_at() + (r & 1);
		if ((r & 1) == sn.reg[0x15] >> 7)
			vram_step();
		if (sn.vram[a] != v && free_to_use())
			new_vram(a, v);
		return;
	}
	if (r == 0x22) {
		uint8_t *c;

		a = sn.cg_addr;
		sn.cg_addr = (a + 1) & 0x1ff;
		if (!(a & 1)) {
			sn.cg_low = v;
			return;
		}
		c = sn.cgram + a - 1;
		v &= 0x7f;
		if (c[0] == sn.cg_low && c[1] == v)
			return;
		c[0] = sn.cg_low;
		c[1] = v;
#ifdef PAINTER
		painter_colour(a >> 1, (uint16_t)(v << 8 | sn.cg_low));
#endif
		return;
	}
	if (r >= 0x23 && r != 0x32) {
		if (was != v)
			touched(r);
		return;
	}
	switch (r) {
	case 0x02:
		sn.oam_reload = (uint16_t)((sn.oam_reload & 0x100) | v);
		oam_restart();
		return;
	case 0x03:
		sn.oam_reload = (uint16_t)((sn.oam_reload & 0xff) | (v & 1) << 8);
		oam_restart();
		return;
	case 0x15:
		return;
	case 0x16:
		sn.vram_addr = (uint16_t)((sn.vram_addr & 0xff00) | v);
		vram_fetch();
		return;
	case 0x17:
		sn.vram_addr = (uint16_t)((sn.vram_addr & 0xff) | v << 8);
		vram_fetch();
		return;
	case 0x21:
		sn.cg_addr = (uint16_t)(v << 1);
		return;
	case 0x0d: case 0x0e:	/* BG1 and mode 7 share two registers, each with its own memory of the byte before */
		sn.m7[6 + r - 0x0d] = (int16_t)((int16_t)(uint16_t)((v << 8 | sn.m7_old) << 3) >> 3);
		sn.m7_old = v;
		/* fall through */
	case 0x0f: case 0x10: case 0x11: case 0x12: case 0x13: case 0x14:
		a = r - 0x0d;
		if (a & 1)
			sn.scroll[a] = (uint16_t)(v << 8 | sn.scroll_old);
		else
			sn.scroll[a] = (uint16_t)(v << 8 | (sn.scroll_old & 0xf8) | (sn.scroll[a] >> 8 & 7));
		sn.scroll_old = v;
		break;
	case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x1f: case 0x20:
		a = (unsigned)(v << 8 | sn.m7_old);
		sn.m7[r - 0x1b] = r < 0x1f ? (int16_t)a : (int16_t)((int16_t)(uint16_t)(a << 3) >> 3);
		sn.m7_old = v;
		break;
	case 0x32:
		a = sn.fixed;
		for (int i = 0; i < 3; i++)
			if (v & 0x20 << i)
				sn.fixed = (uint16_t)((sn.fixed & ~(31 << 5 * i)) | (v & 31) << 5 * i);
		if (a == sn.fixed)
			return;
		break;
	case 0x00:
		if (was & 0x80 && !(v & 0x80) && sn.v == (sn.reg[0x33] & 4 ? 240 : 225))
			oam_restart();
		/* fall through */
	default:
		if (was == v)
			return;
	}
	touched(r);
}

unsigned ppu_bytes(unsigned r, const uint8_t *from, unsigned n)
{
	if (r == 0x04) {
		unsigned a = sn.oam_addr;

		if (a + n < 0x201)		/* the first byte of a word waits for the other one */
			n &= ~1u;
		if (a & 1 || a + n > 0x220 || !n)
			return 0;
		if (sn.reg[0x03] & 0x80)
			touched(0x04);
		if (memcmp(sn.oam + a, from, n)) {
#ifdef PAINTER
			if (painter_sees)
				ppu_finish();
			painter_sprites = 1;
#endif
			memcpy(sn.oam + a, from, n);
		}
		sn.oam_addr = (uint16_t)(a + n);
		sn.oam_low = from[(n - 1) & ~1u];
	} else if (r == 0x22) {
		if (sn.cg_addr & 1)
			return 0;
		n &= ~1u;
		for (unsigned i = 0; i < n; i += 2) {
			uint8_t *c = sn.cgram + sn.cg_addr, high = from[i + 1] & 0x7f;

			sn.cg_addr = (sn.cg_addr + 2) & 0x1ff;
			if (c[0] == from[i] && c[1] == high)
				continue;
			c[0] = from[i];
			c[1] = high;
#ifdef PAINTER
			painter_colour((unsigned)(c - sn.cgram) >> 1, (uint16_t)(high << 8 | from[i]));
#endif
		}
		if (n)
			sn.cg_low = from[n - 2];
	} else
		return 0;
	if (n)
		sn.reg[r] = from[n - 1];
	return n;
}
unsigned ppu_words(const uint8_t *from, unsigned n)
{
	unsigned a = (sn.vram_addr & 0x7fffu) * 2;

	if (sn.reg[0x15] != 0x80 || !free_to_use())
		return 0;
	n &= ~1u;
	if (n > 0x10000 - a)
		n = 0x10000 - a;
	if (!n)
		return 0;
#ifdef PAINTER
	/* 64 bytes at a time: many programs send again what is there already, and what stays the same need not be drawn again */
	for (unsigned i = 0, size; i < n; i += size) {
		unsigned to = a + i;

		size = 64 - (to & 63) < n - i ? 64 - (to & 63) : n - i;
		if (!memcmp(sn.vram + to, from + i, size))
			continue;
		if (painter_sees)
			ppu_finish();
		painter_dirty[to >> 11] |= 1u << (to >> 6 & 31);
		memcpy(sn.vram + to, from + i, size);
	}
#else
	memcpy(sn.vram + a, from, n);
#endif
	sn.vram_addr = (uint16_t)(sn.vram_addr + n / 2);
	sn.reg[0x18] = from[n - 2];
	sn.reg[0x19] = from[n - 1];
	return n;
}

static uint8_t counter(unsigned which, uint16_t value)	/* 213C-D: low byte, then the ninth bit */
{
	uint8_t v = sn.hv_flip & 1 << which ? (uint8_t)((sn.bus2 & 0xfe) | value >> 8) : (uint8_t)value;

	sn.hv_flip ^= (uint8_t)(1 << which);
	return sn.bus2 = v;
}

int ppu_read(unsigned r)
{
	int32_t product;

	switch (r) {
	case 0x34: case 0x35: case 0x36:
		product = sn.m7[0] * (int8_t)((uint16_t)sn.m7[1] >> 8);
		return sn.bus1 = (uint8_t)((uint32_t)product >> 8 * (r - 0x34));
	case 0x37:
		ppu_latch();
		return -1;
	case 0x38:
		sn.bus1 = sn.oam[oam_at()];
		sn.oam_addr = (sn.oam_addr + 1) & 0x3ff;
		touched(0x04);
		return sn.bus1;
	case 0x39: case 0x3a:
		sn.bus1 = (uint8_t)(r & 1 ? sn.vram_ahead : sn.vram_ahead >> 8);
		if ((r == 0x3a) == sn.reg[0x15] >> 7) {
			vram_fetch();		/* first from the old address, then the step */
			vram_step();
		}
		return sn.bus1;
	case 0x3b:
		sn.bus2 = sn.cg_addr & 1 ? (uint8_t)((sn.bus2 & 0x80) | sn.cgram[sn.cg_addr]) : sn.cgram[sn.cg_addr];
		sn.cg_addr = (sn.cg_addr + 1) & 0x1ff;
		return sn.bus2;
	case 0x3c:
		return counter(0, sn.hv_h);
	case 0x3d:
		return counter(1, sn.hv_v);
	case 0x3e:
		ppu_finish();
		return sn.bus1 = (uint8_t)(sn.obj_over | (sn.bus1 & 0x10) | 1);
	case 0x3f:
		sn.bus2 = (uint8_t)(sn.field << 7 | sn.hv_latched << 6 | (sn.bus2 & 0x20) | cart.pal << 4 | 3);
		sn.hv_latched = 0;
		sn.hv_flip = 0;
		return sn.bus2;
	default:	/* 04-06, 08-0A, 14-1A, 24-2A give what the first chip said last */
		return (r & 15) >= 4 && (r & 15) <= 10 && (r & 15) != 7 && r < 0x30 ? sn.bus1 : -1;
	}
}

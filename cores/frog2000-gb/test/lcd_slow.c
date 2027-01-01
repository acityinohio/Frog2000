/* SPDX-License-Identifier: MIT
 *
 * test/lcd_slow.c: the picture chip of the simple version behind what fast.h asks of the fast one.  So machine_fast.c
 * can be compared with machine.c alone: whatever differs then is the machine's fault.
 * LCD: the file to take, if it is not lcd.c.
 */
#ifndef LCD
#define LCD "../lcd.c"
#endif
#define lcd_step simple_step
#define lcd_read simple_read
#define lcd_write simple_write
#include LCD
#undef lcd_step
#undef lcd_read
#undef lcd_write
#include "../fast.h"

static uint32_t at;
struct lcd_now lcd_now;

static void looks(void)			/* as they are in this dot, and nobody knows for how long */
{
	lcd_now.until = at + 1;
	lcd_now.stat = simple_read(0xff41);
	lcd_now.ly = simple_read(0xff44);
}
void lcd_to(uint32_t now)
{
	while (at != now) {
		at++;
		simple_step(1);
	}
	looks();
}
void lcd_step(unsigned dots) { lcd_to(at + dots); }
uint8_t lcd_read(uint16_t a)
{
	lcd_to(gb.clock);
	return simple_read(a);
}
void lcd_write(uint16_t a, uint8_t v)
{
	const int reg = a >= 0xff40 && a < 0xff4c;

	lcd_to(gb.clock - (reg ? gb_dots() : 0));
	simple_write(a, v);
	at = gb.clock;
	looks();
}

/* the next begin of line n; something that comes with it is there by dot 16 */
static uint32_t line_begins(unsigned n)
{
	const unsigned d = gb.lcd.dot, l = gb.lcd.line;

	return l == n && d < 16 ? at + 1 : at + (n > l ? n - l : n + LINES - l) * DOTS_LINE - d;
}
/* So many dots until one of these bits of gb.iflag is set (0: until gb_hblank() is called), or most of them: by going
 * there and back.  now and last are of lcd.c; where it has drawn it draws again */
static unsigned dots_to(unsigned bits, unsigned most)
{
	const __typeof__(now) then = now;
	const __typeof__(gb.lcd) lcd = gb.lcd;
	const uint8_t due = gb.hdma_due, iflag = gb.iflag, last_ = last, goes_on = last_goes_on;
	unsigned n = 0;

	gb.iflag = 0;
	while (n < most && (bits ? !(gb.iflag & bits) : now.rest < 3)) {
		simple_step(1);
		n++;
	}
	now = then;
	last = last_;
	last_goes_on = goes_on;
	gb.lcd = lcd;
	gb.hdma_due = due;
	gb.iflag = iflag;
	return n;
}
/* As late as may be: a machine that forgets to ask again is found only so */
uint32_t lcd_next(unsigned want)
{
	const unsigned d = gb.lcd.dot, sources = gb.lcd.stat & 0x78;
	uint32_t t = at + 0x8000, u = t;

	if (!(gb.lcd.lcdc & 0x80))
		return t;
	if (want & INT_VBLANK)
		t = line_begins(LINES_SHOWN);
	if (want & INT_STAT && sources == 0x40 && gb.lcd.lyc < LINES)
		u = line_begins(gb.lcd.lyc ? gb.lcd.lyc : LINES - 1);	/* LY is 0 in most of line 153 */
	else if (want & INT_STAT && sources & 0x38)
		u = gb.lcd.line < LINES_SHOWN ? at + dots_to(INT_STAT, DOTS_LINE - d) : d < 16 ? at + 1 : at + DOTS_LINE - d;
	u = gb_past(u, t) ? t : u;
	return gb_past(u, at + 0x8000) ? at + 0x8000 : u;
}
uint32_t lcd_hblank(void)
{
	const unsigned d = gb.lcd.dot, l = gb.lcd.line;

	if (!(gb.lcd.lcdc & 0x80))
		return at + 0x8000;
	if (l >= LINES_SHOWN)
		return at + (LINES - l) * DOTS_LINE - d + 248;
	if (d >= 230 && now.rest < 3)
		return at + dots_to(0, DOTS_LINE);
	if (d >= 230)
		return at + DOTS_LINE - d + (l == LINES_SHOWN - 1 ? 10 * DOTS_LINE : 0) + 248;
	return at + 248 - d;
}
uint32_t lcd_open(void)
{
	const unsigned d = gb.lcd.dot, l = gb.lcd.line;

	if (!(gb.lcd.lcdc & 0x80))
		return at + 0x8000;
	if (l >= LINES_SHOWN)
		return at + (LINES - l) * DOTS_LINE - d + 60;
	return gb.lcd.mode == 0 && d >= 256 ? at + DOTS_LINE - d + 60 : at;
}
/* it has to know each M-cycle of a DMA for the sprites, but in the vertical blank: if it ends there */
int lcd_dma(void)
{
	return !(gb.lcd.lcdc & 0x80) ||
		(gb.lcd.line >= LINES_SHOWN && (unsigned)(LINES - gb.lcd.line) * DOTS_LINE - gb.lcd.dot > 170u * gb_dots());
}
void lcd_done(void) { }
void lcd_loaded(void)
{
	at = gb.clock;
	looks();
}

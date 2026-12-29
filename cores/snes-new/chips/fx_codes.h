/* SPDX-License-Identifier: MIT
 *
 * chips/fx_codes.h: what fx_fast.h and fx_mips.S both have to know
 */

/* What a byte of the program can be the beginning of: the names of the things that one() can do.
 * From then on it matters where they stand; from bra on they jump; from landed on they are not from the program */
#define CODES(X) X(slow) X(nop) X(add) X(adc) X(addi) X(adci) X(sub) X(sbc) X(subi) X(cmp) X(and) X(bic) X(andi) X(bici) \
	X(or) X(xor) X(ori) X(xori) X(merge) X(mult) X(umult) X(multi) X(umulti) X(fmult) X(lmult) X(inc) X(dec) X(move) X(moves) \
	X(lsr) X(rol) X(asr) X(div2) X(ror) X(swap) X(not) X(sex) X(lob) X(hib) X(stw) X(stb) X(sbk) X(ldw) X(ldb) \
	X(lms) X(sms) X(imm) X(getb) X(getbh) X(getbl) X(getbs) X(getc) X(color) X(cmode) X(plot) X(rpix) X(clear) X(romb) X(ramb) \
	X(inc14) X(dec14) X(move14) X(imm14) \
	X(then) X(into14) X(then14) X(link) X(cache) X(stop) X(then15) X(branch) \
	X(bra) X(bge) X(blt) X(bne) X(beq) X(bpl) X(bmi) X(bcc) X(bcs) X(bvc) X(bvs) X(loop) X(jump) X(jmp) X(jmp15) \
	X(landed) X(landed_more) X(line_end) X(cross) X(crossed) X(asked) X(enter) X(here) X(row)

/* The byte behind a jump is done, too.  A simple one; it is in the next 16 bytes and it is simple there; in the next 16,
 * which may not be there; one that needs what comes after it */
#define NOP_BEHIND 0
#define SIMPLE_BEHIND 1
#define CACHE_BEHIND 2
#define SIMPLE_AWAY 3
#define BEYOND 4
#define OTHER_BEHIND 5

/* places in struct slice */
#define X_PC 0
#define X_BASE 4
#define X_END 8
#define X_BIAS 12
#define X_RES 16
#define X_CY 20
#define X_VA 24
#define X_VB 28
#define X_VR 32
#define X_ROM_AT 36
#define X_RAM_AT 40
#define X_M 44
#define X_DATA 48
#define X_DATA_MASK 52
#define X_MEM 56
#define X_MEM_MASK 60
#define X_NEAR 64
#define X_TO 68
#define X_DITHER 72
#define X_SOLID 76
#define X_SPREAD 80
#define X_DEEP 84
#define X_LINE 88
#define X_LANDING 216
#define X_ASKED 304
#define X_MADE 392
#define X_PROGRAM_FROM 396
#define X_PROGRAM_MASK 400
#define X_DEPTH 404
#define X_SHAPE 408
#define X_SCREEN 412
#define X_RAM 416
#define X_RAM_MASK 420
#define X_PROGRAM 424
#define X_PLACES 428
#define X_ASKER 432
#define X_PAID 436
#define X_BANKS 440
#define X_STRANGE 444
#define X_EPOCH 448
#define X_BOTH 452
/* and in fx_t */
#define FX_ROMBR 47
#define FX_COLR 51
#define FX_POR 52
#define FX_CFGR 53
#define FX_BUFFER 56
#define FX_DRAWN 57
#define FX_WHERE 58
#define FX_DOTS 60
#define FX_LAST 68
#define FX_CBR 70
#define FX_LINES 72
#define FX_CACHE 76

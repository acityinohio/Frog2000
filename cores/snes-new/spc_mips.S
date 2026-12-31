/* SPDX-License-Identifier: MIT
 *
 * spc_mips.S: whole() of sound.c for the console's processor: the SPC700, whole instructions.  It does the same, and
 * test/both.c compares both with the simple one of spc.h.  What it does not know goes to exact(), too.
 *
 * Before it are apu_read(), apu_write() and apu_silent().  While a game loads its sounds, the 65816 and the SPC700 answer each
 * other more than a thousand times in a picture, and each time the code of both has to be in the cache.  So a turn stays in
 * here: C is only called for what is rare.
 *
 * It is small, so that it stays in the cache beside the sound chip: 16 bytes are a line, and each instruction begins with one.
 * A table (spc.ops) says where, with the cycles of the instruction in the lower four bits.
 */
	.set	noreorder
	.set	noat
	.set	nomacro
	.set	mips32r2		/* only for ext */

/* these stay */
#define O	$16			/* the instruction: an address of the console */
#define A	$17
#define X	$18
#define Y	$19
#define NZ	$20			/* Z: the lower 8 bits are 0; N: bit 7 or 15 */
#define C	$21
#define LEFT	$22			/* cycles behind this instruction */
#define DP	$23			/* the page: memory, or 100h further */
#define RAM	$30
#define SPC	$28			/* the block spc of sound.c */
#define PLACE	$8
#define OPS	$9
#define HV	$10			/* of the last sum, a ^ b ^ sum: H is bit 4, V is bit 7 beside bit 8 */
#define S	$11
#define DIRTY	$12			/* not 0: a byte of the memory is another one now */
#define HIGH	$13			/* up to here an instruction needs no look at place[] */
#define PLAIN	$14			/* bytes of a page below this one can be read, and here written, without a look */
#define TO_PLAIN $5
/* these only for one instruction, or until the next call: also $1, $3, $24 and $25 */
#define OP	$15
#define V	$2
#define W	$4
#define AT	$6			/* where the byte is: an address of the console */
#define ARG	$7			/* first the byte behind the instruction; then where in the page or in the memory */

/* the block spc */
#define TARGET		0
#define CHANGED		4
#define ASKED		8
#define LIMIT		12
#define LOW		16
#define HIGH_		20
#define BASE		24
#define PLAIN_		28
#define TO_PLAIN_	32
#define LOOP_AT		36
#define LOOP_PAGE	40
#define LOOP_REGS	44
#define LOOP_FLAGS	48
#define LOOP_CLOCK	52
#define LOOP_TRIES	56
#define REGS		60		/* O A X Y NZ C LEFT DP HV S */
#define OTHER_FLAGS	100
#define RAM_		104
#define PLACE_		108
#define OPS_		112
#define LENGTHS		116
#define GET		120
#define GET_TO_CHANGE	124
#define PUT		128
#define GET_PAIR	132
#define PUT_PAIR	136
#define SAFE		140
#define AGAIN		144
#define NOTES		148
#define NOTED_AT	152
#define WROTE		156
#define NOTED		160
#define QUIET		164
#define ASKS		168
#define LISTENING	172
#define TOLD_END	176
#define SAID_FIRST	244
#define SAID_END	248
#define NEWEST		252
#define SAID		256		/* cycle, port, byte */
#define WANTED		512
#define STILL		516
#define CLOCKS		520
#define FAR		524
#define LIVE		528
#define BACK		532
#define BACK_TOO	536
#define WHERE		540
#define NOW		544
#define END		548
#define RUN_AHEAD	552
#define ALL_TIME	556
#define WRITTEN		560
#define RAW		564
#define NEXT		568
#define TOLD_FIRST	572
#define SEE_FAR		576
#define TABLE_		580		/* $28 as C has it: it is the same in the whole core, and all leave it so (layout/near.py) */
#define BY_CLOCKS	584
#define TOLD		180		/* cycle, port, byte */
#define TOLD_SIZE	64
#define SAID_SIZE	256
/* what lies before the memory in apu_t */
#define IN_F4		(-21 - 0xf4)
#define DSP_AT		-12
#define IN		-21
#define OUT		-17
#define CLOCK		-42
#define REST		-46
#define SEEN		-50
#define SN_CLOCK	-382		/* in sn */

/* see place[] */
#define NOT_WRITTEN	0x6f
#define NOT_NOTED	0x4d		/* what more than note() has to be done for: PORTS, ECHO, TABLE, LAST */
#define ONLY_NOTED	0x22		/* and what it is enough for: HEARD, RING */

#define FRAME		112

/* The code of the ports comes first, beside the one it needs most: while a game loads its sounds, a byte takes two times
 * apu_write(), two or three apu_read(), one apu_silent() and some ten instructions of the SPC700, a thousand times a picture,
 * and each time in between the rest of the machine pushes a part of it out of the cache.  In sound.c is the same in C. */
	.section .text.sound_spc, "ax", @progbits

.macro begins name block		/* \block: the block; $8: the memory of the SPC700 */
	.globl	\name
	.p2align 4
	.ent	\name
\name:
	lw	\block, %got(spc)($28)
	lw	$8, RAM_(\block)
.endm

/* uint8_t apu_read(unsigned port) */
	begins	apu_read, $3
	lw	$9, SN_CLOCK($8)
	lw	$1, STILL($3)
	addu	$10, $8, $4
	subu	$1, $9, $1
	bgez	$1, anew
	sw	$9, WANTED($3)
	jr	$31
	lbu	$2, OUT($10)
anew:	sw	$28, TABLE_($3)
	move	SPC, $3
	sw	$31, BACK(SPC)
	bal	time
	sw	$10, WHERE(SPC)
	lw	$1, ASKS(SPC)		/* so far it says nothing; or so far: */
	lw	$3, QUIET(SPC)
	subu	$1, $2, $1
	blez	$1, hear
	subu	$3, $2, $3
	blez	$3, hear
	nop
	bal	run_on
	nop
	lw	$2, TARGET(SPC)
/* what was said before target */
hear:	lw	$3, SAID_FIRST(SPC)
	lw	$4, SAID_END(SPC)
1:	beq	$3, $4, 3f
	andi	$5, $3, SAID_SIZE - 1
	addu	$5, $5, SPC
	lw	$6, SAID($5)
	subu	$7, $6, $2
	bgez	$7, 2f
	lbu	$1, SAID+4($5)
	lbu	$9, SAID+5($5)
	addu	$1, $1, $8
	sb	$9, OUT($1)
	b	1b
	addiu	$3, $3, 8
3:	lw	$6, ASKS(SPC)
	lw	$7, QUIET(SPC)
	subu	$1, $7, $6
	bgtzl	$1, 2f
	move	$6, $7
2:	sw	$3, SAID_FIRST(SPC)
/* So many cycles nothing changes: clocks_until(), but quicker, for no less than 20 clocks are a cycle */
	subu	$6, $6, $2
	sll	$7, $6, 2
	addu	$7, $7, $6
	lw	$9, WANTED(SPC)
	sll	$7, $7, 2
	addu	$9, $9, $7
	sw	$9, STILL(SPC)
	lw	$31, BACK(SPC)
	lw	$10, WHERE(SPC)
	lw	$28, TABLE_(SPC)
	jr	$31
	lbu	$2, OUT($10)
	.end	apu_read

/* void apu_write(unsigned port, uint8_t v): the SPC700 gets to know of it when it asks a port after this cycle */
	begins	apu_write, $7
	lw	$9, SN_CLOCK($8)
	lw	$3, TOLD_END($7)
	lw	$6, TOLD_FIRST($7)
	sw	$9, WANTED($7)
	subu	$6, $3, $6
	xori	$6, $6, TOLD_SIZE
	beqz	$6, 2f
	andi	$6, $3, TOLD_SIZE - 1
	addu	$6, $6, $7
	addiu	$3, $3, 8
	sw	$3, TOLD_END($7)
	sw	$9, TOLD($6)		/* which cycle that is, time will say */
	lw	$1, QUIET($7)
	lw	$3, ASKS($7)
	sb	$4, TOLD+4($6)
	subu	$1, $1, $3
	bgtz	$1, 1f			/* what is known goes on longer than until it asks: that is not so any more */
	sb	$5, TOLD+5($6)
	jr	$31
1:	sw	$3, QUIET($7)		/* (if it is not longer, this changes nothing) */
	jr	$31
	sw	$9, STILL($7)
2:	lw	$25, WRITTEN($7)
	jr	$25
	nop
	.end	apu_write

/* time_passes(): up to $9, which is wanted; $2: target.  $4, $5 and $8 to $11 stay.  A division takes some 30 cycles, and here
 * would be up to five for each byte that is loaded: so all of them are multiplications with 2^n / x, rounded up; they give the
 * same for all numbers that fit into 32 bits, or for those that can come */
	.p2align 4
time:	lw	$12, SEEN($8)
	lw	$6, RAW(SPC)
	lw	$7, TOLD_END(SPC)
	subu	$1, $9, $12
	srl	$13, $1, 15		/* what follows must fit into 32 bits */
	bnez	$13, all_time
	lw	$2, TARGET(SPC)
	lw	$3, REST($8)
	lui	$14, 1
	lw	$13, BY_CLOCKS(SPC)
	bne	$6, $7, 5f
	ori	$14, $14, 0x9000	/* 102400 */
1:	beqz	$1, 2f
	mul	$1, $1, $14
	addu	$1, $1, $3
	multu	$1, $13
	lw	$3, CLOCKS(SPC)
	sw	$9, SEEN($8)
	mfhi	$14
	srl	$14, $14, 21
	mul	$3, $14, $3
	addu	$2, $2, $14
	subu	$3, $1, $3
	sw	$3, REST($8)
2:	jr	$31
	sw	$2, TARGET(SPC)
/* It has written something: in which cycle? */
5:	andi	$15, $6, TOLD_SIZE - 1
	addu	$15, $15, SPC
	lw	$24, TOLD($15)
	addiu	$6, $6, 8
	subu	$24, $24, $12
	mul	$24, $24, $14
	addu	$24, $24, $3
	multu	$24, $13
	mfhi	$24
	srl	$24, $24, 21
	addu	$24, $24, $2
	bne	$6, $7, 5b
	sw	$24, TOLD($15)
	lw	$15, NEXT(SPC)		/* does the SPC700 ask no port before it can see all of it? */
	sw	$7, RAW(SPC)
	subu	$15, $15, $24
	blez	$15, 1b			/* else tell() */
	lw	$6, TOLD_FIRST(SPC)
	sw	$7, TOLD_FIRST(SPC)
7:	andi	$15, $6, TOLD_SIZE - 1
	addu	$15, $15, SPC
	lbu	$24, TOLD+4($15)
	addiu	$6, $6, 8
	lbu	$15, TOLD+5($15)
	addu	$24, $24, $8
	bne	$6, $7, 7b
	sb	$15, IN($24)
	li	$24, 1
	b	1b
	sw	$24, CHANGED(SPC)

/* uint32_t apu_silent(uint32_t clocks) */
	begins	apu_silent, $3
	sw	$28, TABLE_($3)
	move	SPC, $3
	sw	$31, BACK(SPC)
	bal	time
	lw	$9, WANTED(SPC)
	lui	$1, 0xc30c
	ori	$1, $1, 0x30c4		/* 2^36 / 21 */
	multu	$4, $1
	lw	$3, SAID_FIRST(SPC)
	lw	$4, SAID_END(SPC)
	mfhi	$10
	lw	$1, FAR(SPC)
	srl	$10, $10, 4
	bne	$3, $4, said
	addu	$10, $2, $10		/* up to there */
	subu	$5, $10, $1
	bgtz	$5, too_far
ends:	lw	$1, ASKS(SPC)
	lw	$5, QUIET(SPC)
	subu	$1, $10, $1
	blez	$1, silent
	subu	$5, $10, $5
	blez	$5, silent
	sw	$2, NOW(SPC)
	sw	$10, END(SPC)
	li	$1, 1
	sw	$1, LISTENING(SPC)
	bal	run_on
	sw	$10, TARGET(SPC)
	lw	$2, NOW(SPC)
	lw	$10, END(SPC)
	lw	$3, SAID_FIRST(SPC)
	lw	$4, SAID_END(SPC)
	sw	$0, LISTENING(SPC)
	beq	$3, $4, silent
	sw	$2, TARGET(SPC)
said:	andi	$5, $3, SAID_SIZE - 1
	addu	$5, $5, SPC
	lw	$6, SAID($5)
	subu	$1, $6, $10
	bltzl	$1, silent
	move	$10, $6
/* clocks_until() */
silent:	subu	$10, $10, $2
	bltz	$10, 2f
	sltiu	$1, $10, 1998		/* then it fits into 32 bits.  More than that hardly ever is, and less is not wrong */
	bnez	$1, 1f
	lw	$3, CLOCKS(SPC)
	li	$10, 1997
1:	addiu	$10, $10, 1
	mul	$10, $10, $3
	lw	$1, REST($8)
	lui	$3, 0x0a3d
	ori	$3, $3, 0x70a4		/* 2^32 / 25, and 102400 is 25 * 4096 */
	subu	$10, $10, $1
	addiu	$10, $10, -1
	srl	$10, $10, 12
	multu	$10, $3
	lw	$9, WANTED(SPC)
	lw	$31, BACK(SPC)
	mfhi	$2
	addu	$9, $9, $2
	sw	$9, STILL(SPC)
	jr	$31
	lw	$28, TABLE_(SPC)
2:	lw	$31, BACK(SPC)
	move	$2, $0
	jr	$31
	lw	$28, TABLE_(SPC)
too_far:				/* the picture may be over before that */
	subu	$5, $1, $2
	slti	$5, $5, 100
	sw	$10, END(SPC)
	beqz	$5, ends
	move	$10, $1
	sw	$2, NOW(SPC)
	bal	to_c			/* how long does it go on, seen from here? */
	lw	$25, SEE_FAR(SPC)
	lw	$2, NOW(SPC)
	lw	$10, END(SPC)
	lw	$1, FAR(SPC)
	subu	$5, $10, $1
	blez	$5, ends
	nop
	b	ends
	move	$10, $1
	.end	apu_silent

/* run_ahead(), and $8 is there again.  If nothing is in the way, the SPC700 goes on from here, and needs nothing of sound.c */
	.p2align 4
run_on:	lw	$1, LIVE(SPC)
	lw	$3, FAR(SPC)
	beqz	$1, slow
	sw	$31, BACK_TOO(SPC)
	bal	enter
	sw	$3, LIMIT(SPC)
	lw	$31, BACK_TOO(SPC)
	li	$1, 2
	bne	$2, $1, 1f
	lw	$8, RAM_(SPC)
	jr	$31
	nop
1:	lw	$1, CLOCK($8)		/* it does not wait for the 65816: is it there, all the same?  FAR may be before that */
	lw	$2, TARGET(SPC)
	subu	$2, $2, $1
	bgtz	$2, slow
	nop
	sw	$1, ASKS(SPC)
	jr	$31
	sw	$1, NEXT(SPC)
slow:	lw	$25, RUN_AHEAD(SPC)
to_c:	addiu	$29, $29, -32
	sw	$31, 24($29)
	jalr	$25
	sw	SPC, 28($29)
	lw	$31, 24($29)
	lw	SPC, 28($29)
	addiu	$29, $29, 32
	jr	$31
	lw	$8, RAM_(SPC)
all_time:
	addiu	$29, $29, -48
	lw	$25, ALL_TIME(SPC)
	sw	$4, 16($29)
	sw	$5, 20($29)
	sw	$9, 24($29)
	sw	$10, 28($29)
	sw	$11, 32($29)
	sw	$31, 36($29)
	jalr	$25
	sw	SPC, 40($29)
	lw	SPC, 40($29)
	lw	$31, 36($29)
	lw	$11, 32($29)
	lw	$10, 28($29)
	lw	$9, 24($29)
	lw	$5, 20($29)
	lw	$4, 16($29)
	lw	$8, RAM_(SPC)
	jr	$31
	addiu	$29, $29, 48

	.globl	sound_spc
	.p2align 4
	.ent	sound_spc
/* int sound_spc(struct spc *): from O on, as whole().  0: the next instruction ends after the limit; 1: it is rare; 2: it waits */
sound_spc:
	move	$1, $28
	b	1f
	move	SPC, $4
enter:	move	$1, SPC
1:	addiu	$29, $29, -FRAME
	sw	$1, 96($29)		/* what $28 is behind it */
	sw	$31, 92($29)
	sw	$30, 88($29)
	sw	$23, 84($29)
	sw	$22, 80($29)
	sw	$21, 76($29)
	sw	$20, 72($29)
	sw	$19, 68($29)
	sw	$18, 64($29)
	sw	$17, 60($29)
	sw	$16, 56($29)
	sw	SPC, 52($29)
	lw	RAM, RAM_(SPC)
	lw	LEFT, LIMIT(SPC)
	lw	$1, CLOCK(RAM)
	lw	O, REGS(SPC)
	lw	A, REGS+4(SPC)
	lw	X, REGS+8(SPC)
	lw	Y, REGS+12(SPC)
	lw	NZ, REGS+16(SPC)
	lw	C, REGS+20(SPC)
	subu	LEFT, LEFT, $1
	lw	DP, REGS+28(SPC)
	lw	HV, REGS+32(SPC)
	lw	S, REGS+36(SPC)
	lw	PLACE, PLACE_(SPC)
	lw	OPS, OPS_(SPC)
	lw	HIGH, HIGH_(SPC)
	lw	PLAIN, PLAIN_(SPC)
	lw	$1, LOW(SPC)
	lw	TO_PLAIN, TO_PLAIN_(SPC)
	sltu	$1, O, $1
	beqz	$1, next
	move	DIRTY, $0
	b	unsafe
	nop

/* V to the byte AT, which is ARG in the page, or in the memory; then the next instruction.  O is behind this one already */
	.p2align 4
to_page:
	sltu	$1, ARG, TO_PLAIN
	bnez	$1, store
	lbu	$1, 0(AT)
	subu	ARG, AT, RAM
to_memory:
	srl	$3, ARG, 4
	addu	$3, $3, PLACE
	lbu	$3, 0($3)
	andi	$3, $3, NOT_WRITTEN
	bnez	$3, to_warned
	lbu	$1, 0(AT)
store:	xor	$1, $1, V
	or	DIRTY, DIRTY, $1
	sb	V, 0(AT)
next:	sltu	$1, O, HIGH
	beqz	$1, unsafe
	lbu	OP, 0(O)
	lbu	ARG, 1(O)
	sll	$1, OP, 2
	addu	$1, $1, OPS
	lw	$25, 0($1)
	andi	$1, $25, 15
	subu	LEFT, LEFT, $1
	bltz	LEFT, over
	subu	$25, $25, $1
	jr	$25
	addu	AT, DP, ARG

/* a branch that is taken: O is behind it, and the byte before says how far */
	.p2align 4
jump:	lb	$3, -1(O)
	bgez	$3, next
	addu	O, O, $3
	lw	$1, LOW(SPC)
	sltu	$1, O, $1
	bnez	$1, unsafe
back:	lw	$1, CHANGED(SPC)
	or	$1, $1, DIRTY
	beqz	$1, clean
	li	$1, 7			/* the next time it comes here is the first one */
	sw	$0, CHANGED(SPC)
	sw	$0, ASKED(SPC)
	sw	$0, LOOP_AT(SPC)
	sw	$1, LOOP_TRIES(SPC)
	b	next
	move	DIRTY, $0
/* Backwards, and nothing was written since the last time: is everything else as it was, too?  See whole() */
clean:	sll	$3, X, 8
	sll	$24, Y, 16
	or	$3, $3, A
	or	$3, $3, $24
	sll	$24, S, 24
	or	$3, $3, $24
	sll	$24, HV, 1
	or	$24, $24, C
	sll	$24, $24, 16
	or	$24, $24, NZ
	lw	$1, LOOP_AT(SPC)
	bne	$1, O, other
	lw	$1, LOOP_REGS(SPC)
	bne	$1, $3, other
	lw	$1, LOOP_FLAGS(SPC)
	bne	$1, $24, other
	lw	$1, LOOP_PAGE(SPC)
	bne	$1, DP, other
	lw	$25, AGAIN(SPC)
	move	V, LEFT
	bal	call
	move	$1, $0
	move	LEFT, V
	sw	$0, CHANGED(SPC)
	b	3f
	lw	$1, LIMIT(SPC)
other:	lw	$1, LOOP_TRIES(SPC)
	addiu	$1, $1, 1
	sw	$1, LOOP_TRIES(SPC)
	sltiu	$1, $1, 8		/* a loop with loops and calls in it: this place may come again */
	bnez	$1, next
	lw	$1, LIMIT(SPC)
	sw	O, LOOP_AT(SPC)
	sw	$3, LOOP_REGS(SPC)
	sw	$24, LOOP_FLAGS(SPC)
	sw	DP, LOOP_PAGE(SPC)
3:	subu	$1, $1, LEFT
	sw	$1, LOOP_CLOCK(SPC)
	sw	$0, LOOP_TRIES(SPC)
	b	next
	sw	$0, ASKED(SPC)

/* a call: ARG is where to, W where it comes back to (both as the console has it), and so many cycles ($25) come after the
 * second byte that it writes */
	.p2align 4
do_call:
	subu	W, W, RAM
	srl	$1, W, 16		/* in the start-up program, or at the end of the memory */
	bnez	$1, rare
	addu	$24, RAM, S
	beqz	TO_PLAIN, call_slow
	srl	V, W, 8
	beqz	S, call_slow		/* the second byte goes round */
	lbu	$1, 0x100($24)
	sb	V, 0x100($24)
	xor	$1, $1, V
	or	DIRTY, DIRTY, $1
	lbu	$1, 0xff($24)
	sb	W, 0xff($24)
	xor	$1, $1, W
	andi	$1, $1, 255
	or	DIRTY, DIRTY, $1
	addiu	S, S, -2
	andi	S, S, 255
/* a jump to ARG */
go:	addu	$3, RAM, ARG
	sltu	$24, O, $3		/* forwards */
go_on:	lw	$1, LOW(SPC)
	sltu	$1, $3, $1
	bnez	$1, unsafe_there
	sltu	$1, $3, HIGH
	beqz	$1, unsafe_there
	move	O, $3
	beqz	$24, back
	nop
	b	next
	nop

/* ---------------------------------------------------------------- what place[] warns of */

/* A byte that is read: AT.  The branch here may be for nothing: look again.  So many cycles come after this one */
get0:	b	get
	move	$1, $0
get1:	b	get
	li	$1, 1
get2:	b	get
	li	$1, 2
get4:	b	get
	li	$1, 4
get:	subu	$3, AT, RAM
	andi	$3, $3, 0xffff
	addu	AT, RAM, $3
	srl	$24, $3, 4
	addu	$24, $24, PLACE
	lb	$24, 0($24)
	bgez	$24, get_it
	addiu	$3, $3, -0xf4
	sltiu	$24, $3, 4
	beqz	$24, 2f
	lw	$24, LIMIT(SPC)		/* a port: may the 65816 still write to it? */
	lw	$25, TARGET(SPC)
	subu	$24, $24, LEFT
	subu	$24, $24, $1
	subu	$25, $24, $25
	bgtz	$25, wait
seen:	lw	$3, TOLD_FIRST(SPC)
	lw	$25, TOLD_END(SPC)
	bne	$3, $25, 1f		/* it has written something */
	li	$1, 1
got_port:
	sw	$1, ASKED(SPC)
	jr	$31
	lbu	V, IN_F4(AT)
/* What can this one see already?  $24: the cycle after the one that reads */
1:	andi	$1, $3, TOLD_SIZE - 1
	addu	$1, $1, SPC
	lw	V, TOLD($1)
	subu	V, $24, V
	blez	V, got_port
	li	$1, 1
	andi	$1, $3, TOLD_SIZE - 1
	addu	$1, $1, SPC
	lbu	V, TOLD+4($1)
	lbu	$1, TOLD+5($1)
	addu	V, V, RAM
	sb	$1, IN(V)
	addiu	$3, $3, 8
	sw	$3, TOLD_FIRST(SPC)
	li	$1, 1
	bne	$3, $25, 1b
	sw	$1, CHANGED(SPC)
	b	got_port
	nop
get_it:	jr	$31
	lbu	V, 0(AT)
2:	lw	$25, GET(SPC)
	sw	$31, 16($29)
	bal	call
	nop
get_end:
	lw	$31, 16($29)
	bltz	V, refused
	nop
	jr	$31
	nop
refused:
	b	leave
	subu	V, $0, V
wait:	andi	$1, $1, 2		/* only fa and the likes of 09 write 2 or 3 cycles after they have read */
	bnez	$1, 1f
	sw	$24, NEXT(SPC)
	addiu	$24, $24, 3		/* see only_reads() */
1:
wait_exactly:
	sw	$24, ASKS(SPC)
	b	leave
	li	V, 2
/* the same, if the instruction will write there, too: after this it can */
get1_to_change:
	b	get_to_change
	li	$1, 1
get4_to_change:
	li	$1, 4
get_to_change:
	subu	$3, AT, RAM
	andi	$3, $3, 0xffff
	addu	AT, RAM, $3
	srl	$24, $3, 4
	addu	$24, $24, PLACE
	lb	$24, 0($24)
	bgez	$24, get_it
	addiu	$3, $3, -0xf4
	sltiu	$24, $3, 4
	beqz	$24, 1f
	lw	$24, SAID_END(SPC)
	lw	$25, SAID_FIRST(SPC)
	subu	$24, $24, $25
	xori	$24, $24, SAID_SIZE	/* no room */
	beqz	$24, 1f
	lw	$24, LIMIT(SPC)
	lw	$25, TARGET(SPC)
	subu	$24, $24, LEFT
	subu	$24, $24, $1
	subu	$25, $24, $25
	blez	$25, seen
	nop
	b	wait_exactly
	sw	$24, NEXT(SPC)
1:	lw	$25, GET_TO_CHANGE(SPC)
	sw	$31, 16($29)
	bal	call
	nop
	b	get_end
	nop

/* two bytes of the page as an address -> ARG; V: 16 + so many cycles after the first one */
pointer:
	addiu	$1, ARG, 1
	sltu	$1, $1, PLAIN
	beqz	$1, 1f
	lbu	$3, 1(AT)
	lbu	ARG, 0(AT)
	sll	$3, $3, 8
	jr	$31
	or	ARG, ARG, $3
1:	andi	$1, V, 15
	sw	$31, 16($29)
	bal	two
	nop
	lw	$31, 16($29)
	sll	$3, $3, 8
	jr	$31
	or	ARG, V, $3
/* two bytes of the page -> V and $3; it comes back one instruction later */
pair1:	b	pair
	li	V, 1
pair2:	li	V, 2
pair:	sw	$31, 16($29)
	bal	two
	move	$1, V
	lw	$31, 16($29)
	addiu	$31, $31, 4
	jr	$31
	nop
/* the two bytes, $1 cycles from the end of the instruction */
two:	subu	$3, AT, RAM
	addiu	$3, $3, -0xf4
	sltiu	$3, $3, 3
	beqz	$3, 1f
	lw	$24, LIMIT(SPC)		/* two ports */
	lw	$25, TARGET(SPC)
	subu	$24, $24, LEFT
	subu	$25, $24, $25
	bgtz	$25, 2f
	lw	$25, TOLD_END(SPC)
	lw	$3, TOLD_FIRST(SPC)
	bne	$3, $25, 1f
	li	$3, 1
	sw	$3, ASKED(SPC)
	lbu	V, IN_F4(AT)
	jr	$31
	lbu	$3, IN_F4+1(AT)
1:	lw	$25, GET_PAIR(SPC)
	sw	$31, 104($29)
	bal	call
	nop
	lw	$31, 104($29)
	bltz	V, refused
	srl	$3, V, 8
	jr	$31
	andi	V, V, 255
2:	subu	$24, $24, $1
	b	wait_exactly
	sw	$24, NEXT(SPC)

/* V to the byte AT.  Only the last thing that an instruction does can fail */
to_warned:
	bal	put
	move	$1, $0
	b	next
	nop
put:	subu	$3, AT, RAM
	andi	$3, $3, 0xffff
	addu	AT, RAM, $3
	srl	$24, $3, 4
	addu	$24, $24, PLACE
	lb	$24, 0($24)
	lbu	$25, 0(AT)
	bltz	$24, 2f
	xor	$25, $25, V
	beqz	$25, 1f			/* the same byte, and no port: nothing happens */
	andi	$24, $24, NOT_WRITTEN
	bnez	$24, 4f
	andi	$24, $24, NOT_NOTED
1:	or	DIRTY, DIRTY, $25
	jr	$31
	sb	V, 0(AT)
2:	andi	$24, $24, NOT_NOTED - 1
	bnez	$24, 3f
	addiu	$24, $3, -0xf4
	sltiu	$24, $24, 4
	bnez	$24, say
	li	$24, 0xf2		/* which register of the sound chip */
	bne	$3, $24, 5f
	li	$24, 0xf3
	lbu	$24, DSP_AT(RAM)
	sb	V, DSP_AT(RAM)
	xor	$24, $24, V
	or	DIRTY, DIRTY, $24
/* and the memory behind these two */
6:	lbu	$24, 0xf(PLACE)
	beqz	$25, 1b
	andi	$24, $24, ONLY_NOTED
	bnez	$24, 7f
	nop
	b	1b
	nop
/* A port: say(), as in sound.c */
say:	addu	$24, SPC, $3
	lbu	$24, NEWEST-0xf4($24)
	beq	$24, V, 6b
	lw	$24, SAID_END(SPC)
	lw	$25, SAID_FIRST(SPC)
	subu	$25, $24, $25
	addiu	$25, $25, -SAID_SIZE
	beqz	$25, 3f			/* there is no room */
	addu	$25, SPC, $3
	sb	V, NEWEST-0xf4($25)
	addiu	$25, $24, 8
	sw	$25, SAID_END(SPC)
	andi	$24, $24, SAID_SIZE - 1
	addu	$24, $24, SPC
	addiu	$3, $3, -0xf4
	sb	$3, SAID+4($24)
	sb	V, SAID+5($24)
	lw	$25, LIMIT(SPC)
	subu	$25, $25, LEFT
	subu	$25, $25, $1
	addiu	$25, $25, -1		/* the cycle */
	sw	$25, SAID($24)
	lw	$24, LISTENING(SPC)
	li	DIRTY, 1		/* to be sure: if a round says something else, the memory there tells, too */
	beqz	$24, 9f
	lw	$24, TARGET(SPC)
	subu	$24, $25, $24
	bgez	$24, 9f
	subu	$3, AT, RAM
	sw	$25, TARGET(SPC)	/* from then on it may write */
9:	lbu	$25, 0(AT)
	subu	$3, AT, RAM
	b	6b
	xor	$25, $25, V
/* A voice may still read what is there: note(), as in sound.c */
4:	beqz	$24, 7f
	xori	$24, $24, 64		/* only LAST: it matters if that bit goes */
	bnez	$24, 3f
	andi	$25, $25, 1
	beqz	$25, 7f
	andi	$25, V, 1
	beqz	$25, 3f
	nop
7:	lw	$25, NOTED(SPC)
	sltiu	$24, $25, 1024
	beqz	$24, 3f
	sll	$24, $25, 1
	addu	$24, $24, $25
	sll	$24, $24, 2
	addiu	$25, $25, 1
	sw	$25, NOTED(SPC)
	lw	$25, NOTES(SPC)
	addu	$24, $24, $25		/* the note */
	sh	$3, 0($24)
	ext	$3, $3, 4, 8
	lw	$25, NOTED_AT(SPC)
	sll	$3, $3, 1
	addu	$3, $3, $25
	lhu	$25, 0($3)
	sh	$25, 2($24)
	lbu	$25, 0(AT)
	sb	$25, 4($24)
	lw	$25, LIMIT(SPC)
	subu	$25, $25, LEFT
	subu	$25, $25, $1
	addiu	$25, $25, -1		/* the cycle */
	sw	$25, 8($24)
	lw	$25, NOTED(SPC)
	sh	$25, 0($3)
	b	1b
	li	$25, 1
/* The register of the sound chip that was chosen: is the same in it already?  Most games write all of them again and again.  Not
 * for the ones that the chip writes itself, nor for KON: see dsp_port() */
5:	bne	$3, $24, 3f
	lbu	$3, DSP_AT(RAM)
	andi	$24, $3, 14
	xori	$24, $24, 8
	beqz	$24, 3f
	andi	$24, $3, 0xcf
	addiu	$24, $24, -0x4c
	beqz	$24, 3f
	lw	$24, WROTE(SPC)
	addu	$3, $3, $24
	lbu	$3, 0($3)
	beq	$3, V, 6b
	li	$3, 0xf3
3:	lw	$25, PUT(SPC)
	sw	$31, 16($29)
	bal	call
	nop
	lw	$31, 16($29)
	beqz	V, undo
	nop
	jr	$31
	nop
undo:	lw	$3, LENGTHS(SPC)
	addu	$3, $3, OP
	lbu	$3, 0($3)
	b	rare
	subu	O, O, $3

/* a function of sound.c ($25): what it gets is where AT is in the memory, the cycle, $1 before the end of the instruction,
 * and V */
call:	sw	$31, 20($29)
	sw	AT, 24($29)
	sw	ARG, 28($29)
	sw	W, 32($29)
	sw	OP, 36($29)
	sw	HV, 40($29)
	sw	S, 44($29)
	sw	DIRTY, 48($29)
	lw	$5, LIMIT(SPC)
	subu	$4, AT, RAM
	move	$6, V
	subu	$5, $5, LEFT
	jalr	$25
	subu	$5, $5, $1
	lw	SPC, 52($29)
	lw	$31, 20($29)
	lw	AT, 24($29)
	lw	ARG, 28($29)
	lw	W, 32($29)
	lw	OP, 36($29)
	lw	HV, 40($29)
	lw	S, 44($29)
	lw	DIRTY, 48($29)
	lw	PLACE, PLACE_(SPC)
	lw	OPS, OPS_(SPC)
	lw	HIGH, HIGH_(SPC)
	lw	PLAIN, PLAIN_(SPC)
	jr	$31
	lw	TO_PLAIN, TO_PLAIN_(SPC)

call_slow:
	addiu	AT, $24, 0x100
	sw	$25, 100($29)
	bal	put
	addiu	$1, $25, 1
	addiu	S, S, -1
	andi	S, S, 255
	addiu	AT, S, 0x100
	addu	AT, RAM, AT
	lw	$1, 100($29)
	bal	put
	andi	V, W, 255
	addiu	S, S, -1
	b	go
	andi	S, S, 255

/* O is not where an instruction needs no look: is it so elsewhere? */
unsafe:	lw	$1, BASE(SPC)
	b	1f
	subu	W, O, $1
unsafe_there:
	move	W, ARG
1:	andi	W, W, 0xffff
	addu	AT, RAM, W
	bal	call
	lw	$25, SAFE(SPC)
	bnez	V, next
	move	O, V
	addu	O, RAM, W
	b	out
	li	V, 1

over:	addu	LEFT, LEFT, $1
	b	out
	move	V, $0
	.p2align 4
seldom:					/* what is not here */
rare:	li	V, 1
leave:	sll	$1, OP, 2
	addu	$1, $1, OPS
	lw	$1, 0($1)
	andi	$1, $1, 15
	addu	LEFT, LEFT, $1
out:	lw	$1, LIMIT(SPC)
	subu	$1, $1, LEFT
	sw	$1, CLOCK(RAM)
	lw	$1, CHANGED(SPC)
	sw	O, REGS(SPC)
	sw	A, REGS+4(SPC)
	or	$1, $1, DIRTY
	sw	X, REGS+8(SPC)
	sw	Y, REGS+12(SPC)
	sw	NZ, REGS+16(SPC)
	sw	C, REGS+20(SPC)
	sw	DP, REGS+28(SPC)
	sw	HV, REGS+32(SPC)
	sw	S, REGS+36(SPC)
	sw	$1, CHANGED(SPC)
	lw	$31, 92($29)
	lw	$30, 88($29)
	lw	$23, 84($29)
	lw	$22, 80($29)
	lw	$21, 76($29)
	lw	$20, 72($29)
	lw	$19, 68($29)
	lw	$18, 64($29)
	lw	$17, 60($29)
	lw	$16, 56($29)
	lw	$28, 96($29)
	jr	$31
	addiu	$29, $29, FRAME

/* ---------------------------------------------------------------- the instructions */

.macro op code
	.p2align 4
op_\code:
.endm
/* V: the byte AT, which is ARG in the page */
.macro get_page how
	subu	$1, ARG, PLAIN
	bgezal	$1, \how
	lbu	V, 0(AT)
.endm
/* V: the byte ARG of the memory */
.macro get_memory how
	srl	$3, ARG, 4
	addu	$3, $3, PLACE
	lb	$3, 0($3)
	addu	AT, RAM, ARG
	bltzal	$3, \how
	lbu	V, 0(AT)
.endm
.macro word				/* ARG: the two bytes behind the instruction */
	lbu	$1, 2(O)
	sll	$1, $1, 8
	or	ARG, ARG, $1
.endm
.macro page_x				/* X further, in the page */
	addu	ARG, ARG, X
	andi	ARG, ARG, 255
	addu	AT, DP, ARG
.endm

/* where the byte is that goes to A, for the lower half of the instruction: V */
.macro get_04
	get_page get0
.endm
.macro get_05
	word
	get_memory get0
.endm
.macro get_06
	addu	AT, DP, X
	subu	$1, X, PLAIN
	bgezal	$1, get0
	lbu	V, 0(AT)
.endm
.macro get_07
	page_x
	bal	pointer
	li	V, 18
	get_memory get0
.endm
.macro get_08
	move	V, ARG
.endm
.macro get_14
	page_x
	get_page get0
.endm
.macro get_15				/* past the end of the memory place[] always warns */
	word
	addu	ARG, ARG, X
	get_memory get0
.endm
.macro get_16
	word
	addu	ARG, ARG, Y
	get_memory get0
.endm
.macro get_17
	bal	pointer
	li	V, 18
	addu	ARG, ARG, Y
	get_memory get0
.endm
.macro with_a how, length, or, and, eor, cmp, adc, sbc, load
	op	\or
	\how
	or	A, A, V
	addiu	O, O, \length
	b	next
	move	NZ, A
	op	\and
	\how
	and	A, A, V
	addiu	O, O, \length
	b	next
	move	NZ, A
	op	\eor
	\how
	xor	A, A, V
	addiu	O, O, \length
	b	next
	move	NZ, A
	op	\cmp
	\how
	b	compare_a
	addiu	O, O, \length
	op	\adc
	\how
	b	add_a
	addiu	O, O, \length
	op	\sbc
	\how
	b	subtract_a
	addiu	O, O, \length
	op	\load
	\how
	addiu	O, O, \length
	move	A, V
	b	next
	move	NZ, V
.endm
	with_a	get_04, 2, 04, 24, 44, 64, 84, a4, e4
	with_a	get_05, 3, 05, 25, 45, 65, 85, a5, e5
	with_a	get_06, 1, 06, 26, 46, 66, 86, a6, e6
	with_a	get_07, 2, 07, 27, 47, 67, 87, a7, e7
	with_a	get_08, 2, 08, 28, 48, 68, 88, a8, e8
	with_a	get_14, 2, 14, 34, 54, 74, 94, b4, f4
	with_a	get_15, 3, 15, 35, 55, 75, 95, b5, f5
	with_a	get_16, 3, 16, 36, 56, 76, 96, b6, f6
	with_a	get_17, 2, 17, 37, 57, 77, 97, b7, f7

	.p2align 4
subtract_a:
	xori	V, V, 255
add_a:	addu	$3, A, V
	addu	$3, $3, C
	xor	HV, A, V
	xor	HV, HV, $3
	srl	C, $3, 8
	andi	A, $3, 255
	b	next
	move	NZ, A
compare_a:
	sltu	C, A, V
	xori	C, C, 1
	subu	NZ, A, V
	b	next
	andi	NZ, NZ, 255
compare:				/* V with W */
	sltu	C, V, W
	xori	C, C, 1
	subu	NZ, V, W
	b	next
	andi	NZ, NZ, 255
/* W to the byte V of the page */
subtract_to:
	xori	W, W, 255
add_to:	addu	$3, V, W
	addu	$3, $3, C
	xor	HV, V, W
	xor	HV, HV, $3
	srl	C, $3, 8
	andi	V, $3, 255
	b	to_page
	move	NZ, V

/* A into memory */
	op c4
	move	V, A
	b	to_page
	addiu	O, O, 2
	op c5
	word
	move	V, A
	addiu	O, O, 3
	b	to_memory
	addu	AT, RAM, ARG
	op c6
	addu	AT, DP, X
	move	ARG, X
	move	V, A
	b	to_page
	addiu	O, O, 1
	op c7
	page_x
	bal	pointer
	li	V, 19
	move	V, A
	addiu	O, O, 2
	b	to_memory
	addu	AT, RAM, ARG
	op d4
	page_x
	move	V, A
	b	to_page
	addiu	O, O, 2
	op d5
	word
	addu	ARG, ARG, X
	move	V, A
	addiu	O, O, 3
	b	to_memory
	addu	AT, RAM, ARG
	op d6
	word
	addu	ARG, ARG, Y
	move	V, A
	addiu	O, O, 3
	b	to_memory
	addu	AT, RAM, ARG
	op d7
	bal	pointer
	li	V, 20
	addu	ARG, ARG, Y
	move	V, A
	addiu	O, O, 2
	b	to_memory
	addu	AT, RAM, ARG

/* X and Y */
.macro load code, reg, length, how:vararg
	op	\code
	\how
	addiu	O, O, \length
	move	\reg, V
	b	next
	move	NZ, V
.endm
.macro get_page_y
	addu	ARG, ARG, Y
	andi	ARG, ARG, 255
	addu	AT, DP, ARG
	get_page get0
.endm
	load	cd, X, 2, get_08
	load	8d, Y, 2, get_08
	load	f8, X, 2, get_04
	load	eb, Y, 2, get_04
	load	f9, X, 2, get_page_y
	load	fb, Y, 2, get_14
	load	e9, X, 3, get_05
	load	ec, Y, 3, get_05
	op d8
	move	V, X
	b	to_page
	addiu	O, O, 2
	op cb
	move	V, Y
	b	to_page
	addiu	O, O, 2
	op d9
	addu	ARG, ARG, Y
	andi	ARG, ARG, 255
	addu	AT, DP, ARG
	move	V, X
	b	to_page
	addiu	O, O, 2
	op db
	page_x
	move	V, Y
	b	to_page
	addiu	O, O, 2
	op c9
	word
	move	V, X
	addiu	O, O, 3
	b	to_memory
	addu	AT, RAM, ARG
	op cc
	word
	move	V, Y
	addiu	O, O, 3
	b	to_memory
	addu	AT, RAM, ARG
.macro compare_with code, reg, length, how
	op	\code
	\how
	move	W, V
	move	V, \reg
	b	compare
	addiu	O, O, \length
.endm
	compare_with c8, X, 2, get_08
	compare_with 3e, X, 2, get_04
	compare_with 1e, X, 3, get_05
	compare_with ad, Y, 2, get_08
	compare_with 7e, Y, 2, get_04
	compare_with 5e, Y, 3, get_05

/* a number, or a byte of the page, into the page */
	op 8f
	move	V, ARG
	lbu	ARG, 2(O)
	addiu	O, O, 3
	b	to_page
	addu	AT, DP, ARG
	op fa
	sltu	$1, ARG, PLAIN		/* only one of them may be rare: what was read cannot be read again */
	lbu	ARG, 2(O)
	sltiu	$3, ARG, 0xf0		/* a write there cannot fail */
	or	$3, $3, $1
	beqz	$3, 2f
	nop
	bnez	$1, 1f
	lbu	V, 0(AT)
	bal	get2
	nop
1:	addiu	O, O, 3
	b	to_page
	addu	AT, DP, ARG
2:	b	rare
	nop
	op af
	sltu	$1, X, TO_PLAIN
	beqz	$1, 2b
	addu	AT, DP, X
	lbu	$1, 0(AT)
	addiu	X, X, 1
	andi	X, X, 255
	move	V, A
	b	store
	addiu	O, O, 1
	op bf
	addu	AT, DP, X
	subu	$1, X, PLAIN
	bgezal	$1, get1
	lbu	V, 0(AT)
	addiu	X, X, 1
	andi	X, X, 255
	addiu	O, O, 1
	move	A, V
	b	next
	move	NZ, V

/* a byte of the page with a second one or with a number */
.macro second_09				/* W: the second one, V: the first */
	bal	two_of_the_page
	nop
	get_page \how
.endm
.macro on_page number, bytes, or, and, eor, cmp, adc, sbc
	on_page_ \or, \number, get1_to_change
	or	V, V, W
	addiu	O, O, \bytes
	b	to_page
	move	NZ, V
	on_page_ \and, \number, get1_to_change
	and	V, V, W
	addiu	O, O, \bytes
	b	to_page
	move	NZ, V
	on_page_ \eor, \number, get1_to_change
	xor	V, V, W
	addiu	O, O, \bytes
	b	to_page
	move	NZ, V
	on_page_ \cmp, \number, get1
	b	compare
	addiu	O, O, \bytes
	on_page_ \adc, \number, get1_to_change
	b	add_to
	addiu	O, O, \bytes
	on_page_ \sbc, \number, get1_to_change
	b	subtract_to
	addiu	O, O, \bytes
.endm
.macro on_page_ code, number, how
	op	\code
	bal	second_\number
	nop
	get_page \how
.endm
	on_page	09, 3, 09, 29, 49, 69, 89, a9
	on_page	18, 3, 18, 38, 58, 78, 98, b8
	on_page	19, 1, 19, 39, 59, 79, 99, b9
	.p2align 4
second_18:
	move	W, ARG
	lbu	ARG, 2(O)
	jr	$31
	addu	AT, DP, ARG
second_09:
	sltu	$1, ARG, PLAIN		/* not both may be rare, as in fa */
	lbu	ARG, 2(O)
	sltu	$3, ARG, PLAIN
	or	$3, $3, $1
	beqz	$3, rare
	nop
	bnez	$1, 1f
	lbu	W, 0(AT)
	sw	$31, 100($29)
	bal	get
	li	$1, 3
	move	W, V
	lw	$31, 100($29)
1:	jr	$31
	addu	AT, DP, ARG
second_19:
	sltu	$1, X, PLAIN
	beqz	$1, rare
	sltu	$1, Y, PLAIN
	beqz	$1, rare
	addu	AT, DP, Y
	lbu	W, 0(AT)
	move	ARG, X
	jr	$31
	addu	AT, DP, X

/* ASL ROL LSR ROR DEC INC */
.macro shifts to, length, how, asl, rol, lsr, ror, dec, inc
	op	\asl
	\how
	sll	V, V, 1
	srl	C, V, 8
	andi	V, V, 255
	addiu	O, O, \length
	b	\to
	move	NZ, V
	op	\rol
	\how
	sll	V, V, 1
	or	V, V, C
	srl	C, V, 8
	andi	V, V, 255
	addiu	O, O, \length
	b	\to
	move	NZ, V
	op	\lsr
	\how
	andi	C, V, 1
	srl	V, V, 1
	addiu	O, O, \length
	b	\to
	move	NZ, V
	op	\ror
	\how
	sll	$1, C, 8
	or	V, V, $1
	andi	C, V, 1
	srl	V, V, 1
	addiu	O, O, \length
	b	\to
	move	NZ, V
	op	\dec
	\how
	addiu	V, V, -1
	andi	V, V, 255
	addiu	O, O, \length
	b	\to
	move	NZ, V
	op	\inc
	\how
	addiu	V, V, 1
	andi	V, V, 255
	addiu	O, O, \length
	b	\to
	move	NZ, V
.endm
.macro change_page
	get_page get1_to_change
.endm
.macro change_page_x
	page_x
	get_page get1_to_change
.endm
.macro change_memory
	word
	get_memory get1_to_change
.endm
	shifts	to_page, 2, change_page, 0b, 2b, 4b, 6b, 8b, ab
	shifts	to_page, 2, change_page_x, 1b, 3b, 5b, 7b, 9b, bb
	shifts	to_memory, 3, change_memory, 0c, 2c, 4c, 6c, 8c, ac
	op 1c
	sll	A, A, 1
	srl	C, A, 8
	andi	A, A, 255
	addiu	O, O, 1
	b	next
	move	NZ, A
	op 3c
	sll	A, A, 1
	or	A, A, C
	srl	C, A, 8
	andi	A, A, 255
	addiu	O, O, 1
	b	next
	move	NZ, A
	op 5c
	andi	C, A, 1
	srl	A, A, 1
	addiu	O, O, 1
	b	next
	move	NZ, A
	op 7c
	sll	$1, C, 8
	or	A, A, $1
	andi	C, A, 1
	srl	A, A, 1
	addiu	O, O, 1
	b	next
	move	NZ, A
.macro count code, reg, by
	op	\code
	addiu	\reg, \reg, \by
	andi	\reg, \reg, 255
	addiu	O, O, 1
	b	next
	move	NZ, \reg
.endm
	count	9c, A, -1
	count	bc, A, 1
	count	1d, X, -1
	count	3d, X, 1
	count	dc, Y, -1
	count	fc, Y, 1

/* one bit */
.macro bits bit, set, clear, if_set, if_clear
	op	\set
	get_page get1_to_change
	ori	V, V, 1 << \bit
	b	to_page
	addiu	O, O, 2
	op	\clear
	get_page get1_to_change
	andi	V, V, 255 - (1 << \bit)
	b	to_page
	addiu	O, O, 2
	op	\if_set
	get_page get4
	andi	V, V, 1 << \bit
	bnez	V, jump
	addiu	O, O, 3
	b	next
	addiu	LEFT, LEFT, 2
	op	\if_clear
	get_page get4
	andi	V, V, 1 << \bit
	beqz	V, jump
	addiu	O, O, 3
	b	next
	addiu	LEFT, LEFT, 2
.endm
	bits	0, 02, 12, 03, 13
	bits	1, 22, 32, 23, 33
	bits	2, 42, 52, 43, 53
	bits	3, 62, 72, 63, 73
	bits	4, 82, 92, 83, 93
	bits	5, a2, b2, a3, b3
	bits	6, c2, d2, c3, d3
	bits	7, e2, f2, e3, f3

/* one bit of memory and the carry; the upper three bits of the address say which bit */
	.p2align 4
bit:	lbu	$1, 2(O)		/* -> $3, W: its number, V: the byte */
	srl	W, $1, 5
	andi	$1, $1, 31
	sll	$1, $1, 8
	or	ARG, ARG, $1
	srl	$3, ARG, 4
	addu	$3, $3, PLACE
	lb	$3, 0($3)
	addu	AT, RAM, ARG
	bltz	$3, rare
	lbu	V, 0(AT)
	srlv	$3, V, W
	addiu	O, O, 3
	jr	$31
	andi	$3, $3, 1
.macro carry code, how
	op	\code
	bal	bit
	nop
	b	next
	\how	C, C, $3
.endm
.macro carry_not code, how
	op	\code
	bal	bit
	nop
	xori	$3, $3, 1
	b	next
	\how	C, C, $3
.endm
	carry	0a, or
	carry_not 2a, or
	carry	4a, and
	carry_not 6a, and
	carry	8a, xor
	op aa
	bal	bit
	nop
	b	next
	move	C, $3
	op ca
	bal	bit
	nop
	xor	$3, $3, C
	sllv	$3, $3, W
	b	to_memory
	xor	V, V, $3
	op ea
	bal	bit
	li	$3, 1
	li	$3, 1
	sllv	$3, $3, W
	b	to_memory
	xor	V, V, $3
/* all bits of A */
.macro test_and code
	op	\code
	word
	srl	$3, ARG, 4
	addu	$3, $3, PLACE
	lb	$3, 0($3)
	addu	AT, RAM, ARG
	bltz	$3, rare
	lbu	V, 0(AT)
	subu	NZ, A, V
	andi	NZ, NZ, 255
	addiu	O, O, 3
.endm
	test_and 0e
	b	to_memory
	or	V, V, A
	test_and 4e
	or	V, V, A
	b	to_memory
	xor	V, V, A

/* between registers */
.macro move_ code, to, from
	op	\code
	move	\to, \from
	addiu	O, O, 1
	b	next
	move	NZ, \to
.endm
	move_	5d, X, A
	move_	7d, A, X
	move_	dd, A, Y
	move_	fd, Y, A
	move_	9d, X, S
	op bd
	addiu	O, O, 1
	b	next
	move	S, X
	op 9f
	srl	$1, A, 4
	sll	A, A, 4
	or	A, A, $1
	andi	A, A, 255
	addiu	O, O, 1
	b	next
	move	NZ, A
	op cf
	mul	$3, Y, A
	addiu	O, O, 1
	andi	A, $3, 255
	srl	Y, $3, 8
	b	next
	move	NZ, Y
/* the number that comes out has 9 bits; what comes out if it would have more, Fullsnes describes */
	op 9e
	andi	$24, X, 15
	andi	$25, Y, 15
	sltu	$24, $25, $24
	xori	$24, $24, 1
	sll	V, Y, 8
	or	V, V, A
	sll	$1, X, 1
	sltu	$1, Y, $1
	addiu	O, O, 1
	beqz	$1, 1f
	sll	HV, $24, 4
	divu	$0, V, X
	mflo	V
	mfhi	Y
	srl	$1, V, 1
	andi	A, V, 255
	andi	$1, $1, 128
	or	HV, HV, $1
	b	next
	move	NZ, A
1:	sll	$1, X, 9
	subu	V, V, $1
	li	$1, 256
	subu	$1, $1, X
	divu	$0, V, $1
	mfhi	Y
	mflo	A
	addu	Y, Y, X
	andi	Y, Y, 255
	xori	A, A, 255
	andi	A, A, 255
	ori	HV, HV, 128
	b	next
	move	NZ, A

/* two bytes of the page */
.macro get_two how				/* -> V and $3 */
	addiu	$1, ARG, 1
	subu	$1, $1, PLAIN
	bgezal	$1, \how
	lbu	V, 0(AT)
	lbu	$3, 1(AT)
.endm
	op ba
	get_two	pair2
	addiu	O, O, 2
	move	A, V
	move	Y, $3
	sltu	$1, $0, V
	b	next
	or	NZ, $3, $1
	op 9a
	get_two	pair2
	xori	V, V, 255
	xori	$3, $3, 255
	b	1f
	li	$24, 1
	op 7a
	get_two	pair2
	move	$24, $0
1:	addu	A, A, V
	addu	A, A, $24
	srl	$1, A, 8
	andi	A, A, 255
	addu	$1, $1, $3
	addu	$1, $1, Y
	xor	HV, Y, $3
	xor	HV, HV, $1
	srl	C, $1, 8
	andi	Y, $1, 255
	sltu	$1, $0, A
	addiu	O, O, 2
	b	next
	or	NZ, Y, $1
	op 5a
	get_two	pair1
	sll	$3, $3, 8
	or	V, V, $3
	sll	$3, Y, 8
	or	$3, $3, A
	sltu	C, $3, V
	xori	C, C, 1
	subu	V, $3, V
	andi	$1, V, 255
	sltu	$1, $0, $1
	srl	NZ, V, 8
	andi	NZ, NZ, 255
	addiu	O, O, 2
	b	next
	or	NZ, NZ, $1
	op da
	addiu	$1, ARG, 1
	sltu	$1, $1, TO_PLAIN
	beqz	$1, 1f
	lbu	$1, 0(AT)
	lbu	$3, 1(AT)
	sb	A, 0(AT)
	sb	Y, 1(AT)
	xor	$1, $1, A
	xor	$3, $3, Y
	or	DIRTY, DIRTY, $1
	addiu	O, O, 2
	b	next
	or	DIRTY, DIRTY, $3
1:	sltiu	$1, ARG, 0xef
	beqz	$1, 2f
	move	V, A
4:	bal	put
	li	$1, 1
	addiu	AT, AT, 1
	move	V, Y
	bal	put
	move	$1, $0
	b	next
	addiu	O, O, 2
2:	addiu	$1, ARG, -0xf4
	sltiu	$1, $1, 3
	beqz	$1, 3f
	lw	$1, SAID_END(SPC)
	lw	$3, SAID_FIRST(SPC)
	subu	$1, $1, $3
	slti	$1, $1, SAID_SIZE - 8	/* there is room for two */
	bnez	$1, 4b
	move	V, A
3:	sll	V, Y, 8
	or	V, V, A
	lw	$25, PUT_PAIR(SPC)
	bal	call
	li	$1, 1
	beqz	V, rare
	nop
	b	next
	addiu	O, O, 2
.macro count_two code, by
	op	\code
	addiu	$1, ARG, 1
	sltu	$1, $1, PLAIN
	beqz	$1, rare
	lbu	$3, 1(AT)
	lbu	W, 0(AT)
	sll	$3, $3, 8
	or	W, W, $3
	b	count_two
	addiu	W, W, \by
.endm
	count_two 1a, -1
	count_two 3a, 1
	.p2align 4
count_two:
	andi	V, W, 255
	bal	put
	li	$1, 2
	andi	$1, W, 255
	sltu	$1, $0, $1
	srl	V, W, 8
	andi	V, V, 255
	or	NZ, V, $1
	addiu	AT, AT, 1
	addiu	ARG, ARG, 1
	b	to_page
	addiu	O, O, 2

/* flags */
	op 00
	b	next
	addiu	O, O, 1
	op 20
	addiu	O, O, 1
	b	next
	move	DP, RAM
	op 40
	addiu	O, O, 1
	b	next
	addiu	DP, RAM, 0x100
	op 60
	addiu	O, O, 1
	b	next
	move	C, $0
	op 80
	addiu	O, O, 1
	b	next
	li	C, 1
	op ed
	addiu	O, O, 1
	b	next
	xori	C, C, 1
	op e0
	addiu	O, O, 1
	b	next
	move	HV, $0

/* the stack */
	op 2d
	b	push
	move	V, A
	op 4d
	b	push
	move	V, X
	op 6d
	b	push
	move	V, Y
	op 0d
	lw	V, OTHER_FLAGS(SPC)
	or	V, V, C
	andi	$1, NZ, 255
	sltiu	$1, $1, 1
	sll	$1, $1, 1
	or	V, V, $1		/* Z */
	andi	$1, NZ, 0x8080
	sltu	$1, $0, $1
	sll	$1, $1, 7
	or	V, V, $1		/* N */
	srl	$1, HV, 1
	andi	$3, $1, 8
	or	V, V, $3		/* H */
	xor	$1, $1, HV
	srl	$1, $1, 1
	andi	$1, $1, 64
	or	V, V, $1		/* V */
	subu	$1, DP, RAM
	srl	$1, $1, 3
	or	V, V, $1		/* P */
push:	addu	AT, RAM, S
	beqz	TO_PLAIN, 1f
	lbu	$1, 0x100(AT)
	sb	V, 0x100(AT)
	xor	$1, $1, V
	or	DIRTY, DIRTY, $1
	addiu	S, S, -1
	addiu	O, O, 1
	b	next
	andi	S, S, 255
1:	addiu	AT, AT, 0x100
	bal	put
	li	$1, 1
	addiu	S, S, -1
	addiu	O, O, 1
	b	next
	andi	S, S, 255
.macro pull code, reg
	op	\code
	beqz	PLAIN, rare
	addiu	$1, S, 1
	andi	S, $1, 255
	addu	$1, RAM, S
	addiu	O, O, 1
	b	next
	lbu	\reg, 0x100($1)
.endm
	pull	ae, A
	pull	ce, X
	pull	ee, Y
	op 8e
	beqz	PLAIN, rare
	addiu	$1, S, 1
	andi	S, $1, 255
	addu	$1, RAM, S
	lbu	V, 0x100($1)
	addiu	O, O, 1
	lw	$3, OTHER_FLAGS(SPC)
	andi	$1, V, 0x14		/* I and B: only the stack sees them */
	sw	$1, OTHER_FLAGS(SPC)
	xor	$3, $3, $1
	or	DIRTY, DIRTY, $3	/* clean does not look at them */
	andi	C, V, 1
	ext	NZ, V, 1, 1
	xori	NZ, NZ, 1
	srl	$1, V, 7
	sll	$1, $1, 15
	or	NZ, NZ, $1
	andi	$1, V, 0x48		/* H and V */
	sll	HV, $1, 1
	ext	$1, V, 5, 1
	sll	$1, $1, 8
	b	next
	addu	DP, RAM, $1

/* jumps */
.macro branch code, bits, how
	op	\code
	andi	$1, NZ, \bits
	\how	$1, jump
	addiu	O, O, 2
	b	next
	addiu	LEFT, LEFT, 2
.endm
	branch	10, 0x8080, beqz
	branch	30, 0x8080, bnez
	branch	d0, 255, bnez
	branch	f0, 255, beqz
	op 90
	beqz	C, jump
	addiu	O, O, 2
	b	next
	addiu	LEFT, LEFT, 2
	op b0
	bnez	C, jump
	addiu	O, O, 2
	b	next
	addiu	LEFT, LEFT, 2
	op 50
	srl	$1, HV, 1
	xor	$1, $1, HV
	andi	$1, $1, 128
	beqz	$1, jump
	addiu	O, O, 2
	b	next
	addiu	LEFT, LEFT, 2
	op 70
	srl	$1, HV, 1
	xor	$1, $1, HV
	andi	$1, $1, 128
	bnez	$1, jump
	addiu	O, O, 2
	b	next
	addiu	LEFT, LEFT, 2
	op 2f
	b	jump
	addiu	O, O, 2
	op 2e
	get_page get4
	bne	V, A, jump
	addiu	O, O, 3
	b	next
	addiu	LEFT, LEFT, 2
	op de
	page_x
	get_page get4
	bne	V, A, jump
	addiu	O, O, 3
	b	next
	addiu	LEFT, LEFT, 2
	op 6e
	get_page get4_to_change
	addiu	V, V, -1
	andi	V, V, 255
	move	W, V
	bal	put
	li	$1, 3
	bnez	W, jump
	addiu	O, O, 3
	b	next
	addiu	LEFT, LEFT, 2
	op fe
	addiu	Y, Y, -1
	andi	Y, Y, 255
	bnez	Y, jump
	addiu	O, O, 2
	b	next
	addiu	LEFT, LEFT, 2
	op 5f
	lbu	$1, 2(O)
	sll	$1, $1, 8
	b	go
	or	ARG, ARG, $1
	op 1f
	word
	addu	ARG, ARG, X
	srl	$3, ARG, 4
	addu	$3, $3, PLACE
	lb	$3, 0($3)
	addiu	$1, ARG, 1
	srl	$1, $1, 4
	addu	$1, $1, PLACE
	lb	$1, 0($1)
	addu	AT, RAM, ARG
	or	$1, $1, $3
	bltz	$1, rare
	lbu	$3, 1(AT)
	lbu	ARG, 0(AT)
	sll	$3, $3, 8
	b	go
	or	ARG, ARG, $3
	op 3f
	word
	addiu	W, O, 3
	b	do_call
	li	$25, 2
	op 4f
	ori	ARG, ARG, 0xff00
	addiu	W, O, 2
	b	do_call
	li	$25, 1
	op 01
	lb	$3, 0xffd(PLACE)
	srl	$1, OP, 3
	li	AT, 0xffde
	bltz	$3, rare
	subu	AT, AT, $1
	addu	AT, RAM, AT
	lbu	$3, 1(AT)
	lbu	ARG, 0(AT)
	sll	$3, $3, 8
	or	ARG, ARG, $3
	addiu	W, O, 1
	b	do_call
	li	$25, 3
	.irpc	h, 123456789abcdef
	.set	op_\h\()1, op_01
	.endr
	op 6f
	beqz	PLAIN, rare
	addiu	$1, S, 1
	andi	$1, $1, 255
	addu	$1, $1, RAM
	lbu	ARG, 0x100($1)
	addiu	S, S, 2
	andi	S, S, 255
	addu	$1, S, RAM
	lbu	$3, 0x100($1)
	li	$24, 1			/* no look at a loop */
	sll	$3, $3, 8
	or	ARG, ARG, $3
	b	go_on
	addu	$3, RAM, ARG
	.end	sound_spc

/* where they are, for spc.ops */
	.section .rodata.sound_ops, "a", @progbits
	.globl	sound_ops
	.p2align 2
sound_ops:
	.irpc	h, 0123456789abcdef
	.irpc	l, 0123456789abcdef
	.ifdef	op_\h\l
	.half	op_\h\l - sound_spc
	.else
	.half	seldom - sound_spc
	.endif
	.endr
	.endr

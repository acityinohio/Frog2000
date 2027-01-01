#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""z80_small.py HEADER > z80_small.S: the fast Z80 of z80_mips.py with the memory and the ports of the Master System and
the Game Gear, and the numbers that it shares with z80_small.h.

Written from z80.h, sms.c, vdp4.c and cart.c of this folder.  test/z80_small.c compares both, instruction by instruction
and program by program.  No source of an emulator was read for it.

How the Z80 works is in the head of z80_mips.py.  All of it that does not touch the memory is taken from there as it is:
the table of handlers, the sums, the clocks, the pieces, the look for waiting loops.  What is another here:

- Memory.  The 64 KiB are 64 pieces of 1 KiB.  MAP has for each of them what has to be added to an address of the Z80 to
  get where it lies for us, so every byte can be read in six instructions, whatever is there (rnear).  Writes go
  straight into the work memory, C000 to DFFF (wnear), and all others through wrfar: its second half, where the
  registers of Sega's mapper are, and the cartridge.  z80_small.h does these, and changes MAP when the program gets
  other pages.
- PC is an address of the console, and PB is what was added to it.  What lies behind a piece of memory can be another
  page of the program.  CODE has the same as MAP if the next two pieces go on where this one ends, else 0: then a jump
  looks whether the clocks that are left are enough to get to that end (jfar), and "plan" makes the piece of time
  shorter.
- Ports.  The value of an access changes hands at its end, and md.clock has to be there.  C does them, but for two that
  many programs ask all the time: the status of the picture chip while it is known that it says nothing (KNOWN), and the
  line counter within a line (LINE).
- Interrupts.  The caller knows when the picture chip can next ask for one (vdp4_stop), and that is where a turn ends.
  md.z80_int says whether it asks for one now; it stays like that until the turn ends or C is called.
- OTIR to the data port of the picture chip and LDIR do many rounds at once.

COUNT=1 is for the test, as there.
"""
import sys
import z80_mips as z
from z80_mips import code, raw, clk, end, get, K, OFF, MACROS, MCLK

# ---------------------------------------------------------------- numbers

MD = dict(CLOCK=8320, INT=8342, ADDRESS=8480, KIND=8482, HALF=8483, AHEAD=8492)        # from md.zram; the rest is as in z80_mips.py
MD.update({n: z.MD[n] for n in z.MD if z.MD[n] >= z.Z and z.MD[n] < z.Z + 38})
PIECES = 64
VRAM = -0x10000                 # md.vram from there
DUE = dict(FROM=0, TO=2, PART=248)      # struct painter4_due of md.h
SEEN, CHANGED = 4, 8
# the block of z80_small.h: words
FAST = ['KNOWN', 'LINE', 'LINE_V', 'DRAWS', 'DUE', 'IN', 'OUT', 'WRITE', 'WRITE16', 'PUSH', 'MEMORY',
        'NEXT', 'WAIT', 'STEPS', 'LEVEL', 'LOGGED',
        'P_PC', 'P_A', 'P_F', 'P_Q', 'P_BC', 'P_DE', 'P_HL', 'P_SP', 'P_WZ', 'P_CLK',
        'P_IX', 'P_BC2', 'P_HL2', 'P_I', 'P_IFF', 'LOG']
FO = {n: 4 * i for i, n in enumerate(FAST)}
FO['MAP'] = FO['LOG'] + 4 * z.LOGS
FO['MAP4'] = FO['MAP'] + 4
FO['CODE'] = FO['MAP'] + 4 * (PIECES + 2)
STACK = ['RC', 'BASE', 'END', 'TARGET', 'PFM', 'FASTP',
         'S_TAB', 'S_WZ', 'S_T', 'S_LW', 'S_XP', 'S_A3', 'S_PB', 'S_RA', 'S_RA2', 'S_RA3', 'S_V', 'S_W']
SO = {n: 16 + 4 * i for i, n in enumerate(STACK)}
MORE = {n: o for n, o in z.MORE.items() if n not in ('LIMIT', 'LINE', 'BUSY_TIME', 'ZRAM16', 'POLL', 'POLL_TIME')}
MORE.update(ROUND=K(21, 2), THIRD21=3121, PART=DUE['PART'], SEEN=SEEN, CHANGED=CHANGED, VRAM16=VRAM >> 16 & 0xffff,
            AGAIN=(1 << 22) // (21 * MCLK), IN_A_ROW=(1 << 22) // (16 * MCLK), ROUND16=K(16, 2))
assert all(x * 3121 >> 16 == x // 21 for x in range(5000))

def settle():
    """z80_mips.py works with these from now on"""
    OFF.clear()
    for group in (MD, FO, SO, MORE):
        assert not OFF.keys() & group.keys()
        OFF.update(group)
    OFF['PB'] = 'PB'
    z.SAVES = 16 + 4 * len(STACK)
    z.SAVED = [*z.SAVED, '$28']         # MP: the functions in C count on it, see frog2000-snes/layout/near.py
    z.FRAME = (z.SAVES + 4 * len(z.SAVED) + 7) & ~7
    z.JUMP_PAD = 7
    z.counts = 'z80_small_counts'
    other = {'gp': ('MP', 28, 'the block "small" of z80_small.h'),
             't9': ('PB', 25, 'PC less the address that the Z80 has in it; for C: whom we call')}
    z.REGS = [other.get(r[0], r) for r in z.REGS]
    MACROS.update(
        rnear=lambda r, far: at_piece(r, 'a2', 'MAP', 'a2') + '; addu a2,a2,%s' % r,
        rnear2=lambda r, far: 'xori a2,%s,0xc000; sltiu at,a2,0x1fff; beqz at,%s; addu a2,a2,ZR' % (r, far),
        wnear=lambda r, far, x='at': 'xori a2,%s,0xc000; sltu %s,a2,LW; beqz %s,%s; addu a2,a2,ZR' % (r, x, x, far),
        exsp1=lambda: 'xori a2,SP,0xc000',
        exsp2=lambda: 'sltu at,a2,LW; beqz at,cs1; addu a2,a2,ZR',
        goto=lambda r, far: at_piece(r, 'at', 'CODE', 'PB') + '; beqz PB,%s; addu PC,%s,PB' % (far, r),
        wrap=lambda r: 'andi %s,%s,0xffff' % (r, r),
        nowindow=lambda: '',
        piece=at_piece,
    )

def at_piece(r, x, what, to):
    """what[the piece that the address r lies in] -> to; changes x"""
    return 'srl %s,%s,8; andi %s,%s,0xfc; addu %s,%s,MP; lw %s,@%s(%s)' % (x, r, x, x, x, x, to, what, x)

# ---------------------------------------------------------------- handlers that are another here

main0, ed0 = z.make_main, z.make_ed
def make_main():
    m = main0()
    m[0x27] = 'andi v0,F,0x10; andi v1,A,15; b daa; sltiu v1,v1,10'
    m[0xdb] = 'lbu a0,0(PC); sll WZ,A,8; addiu PC,PC,1; addu WZ,WZ,a0; b in_a; addiu WZ,WZ,1'
    m[0xd3] = 'lbu a0,0(PC); sll WZ,A,8; addiu PC,PC,1; addiu at,a0,1; andi at,at,255; or WZ,WZ,at; b out_a; move a1,A'
    return m
def make_ed():
    m = ed0()
    for y in range(8):
        r = z.R8[y]
        if r is None:
            m[0x40 + 8 * y] = 'bal inr; nop; b next_f; nop'
            m[0x41 + 8 * y] = 'b outr; move a1,zero'
            continue
        p = z.PAIR[r]
        m[0x40 + 8 * y] = 'bal inr; nop; ' + (
            'b next_f; move A,v0' if r == 'a' else 'b put_%s; andi %s,%s,%s' % (r, p, p, '255' if r in 'bdh' else '0xff00'))
        m[0x41 + 8 * y] = 'b outr; ' + get(r, 'a1')
    for op in (0xa0, 0xa8, 0xb0, 0xb8):
        m[op + 1] = 'b cpx; move a0,HL'
        m[op + 2] = 'b inx; move a0,BC'
        m[op + 3] = 'b outx; move a0,HL'
    return m

# ---------------------------------------------------------------- the bus

def small():
    code('''
        # ---- reads: a0 -> v0.  A word that does not lie in the work memory
        pop_far:
        move a0,SP
        addiu SP,SP,2
        andi SP,SP,0xffff
        ldw_far:
        rnear a0,x
        lbu v0,0(a2)
        addiu a0,a0,1
        andi a0,a0,0xffff
        rnear a0,x
        lbu v1,0(a2)
        sll v1,v1,8
        jr ra
        or v0,v0,v1

        # ---- writes: a1 to a0
        wr8_far:
        addiu ra,TAB,next_n-z80_table
        wrfar:                                  # keeps T, a3 and XP
        srl at,a0,14
        sltiu at,at,3
        bnez at,wr_c                            # the cartridge
        addiu at,a0,4
        srl at,at,16
        bnez at,wr_c                            # the registers of the mapper
        nop
        andi a0,a0,0x1fff                       # the second half, the last byte, or while a loop is looked for
        bnez LW,1f
        addu a2,a0,ZR
        lbu v1,0(a2)
        sll v1,v1,16
        or v1,v1,a0
        sw ra,@S_RA2(sp)
        bal log
        lw v0,@LOGGED(MP)
        lw ra,@S_RA2(sp)
        1:
        jr ra
        sb a1,0(a2)
        wr_c:
        b wr_any
        lw v0,@WRITE(MP)
        log:                                    # v1: what was there and where; v0: how many there are
        sltiu at,v0,@LOGS
        beqz at,cancel
        sll at,v0,2
        addu at,at,MP
        sw v1,@LOG(at)
        addiu v0,v0,1
        jr ra
        sw v0,@LOGGED(MP)
        call_far:
        bal pushfar
        nop
        b jump
        nop
        push_far:
        bal pushfar
        nop
        b next_n
        nop
        stw_far:
        bal wrword
        lw v0,@WRITE16(MP)
        b next_n
        nop
        pushfar:                                # v1; SP is two less already
        andi SP,SP,0xffff
        move a0,SP
        lw v0,@PUSH(MP)
        move a1,v1
        wrword:                                 # a1 to a0; the function v0 does it if it is not in the work memory
        bnez LW,wr_any
        xori a2,a0,0xc000
        sltiu at,a2,0x1fff
        beqz at,wr_any
        move a3,a2
        addu a2,a2,ZR
        lbu v1,0(a2)
        lbu at,1(a2)
        sll at,at,8
        or v1,v1,at
        sll v1,v1,16
        or v1,v1,a3
        ori v1,v1,0x8000                        # it is a word
        sw ra,@S_RA2(sp)
        bal log
        lw v0,@LOGGED(MP)
        lw ra,@S_RA2(sp)
        srl at,a1,8
        sb a1,0(a2)
        jr ra
        sb at,1(a2)
        wr_any:                                 # the function v0 of C.  It gives 1 if the Z80 sees other pages now
        bnez LW,1f
        sw ra,@S_RA2(sp)
        move a2,v0
        bal cancel
        nop
        move v0,a2
        1:
        bal cc
        nop
        beqz v0,2f
        lw ra,@S_RA2(sp)
        addiu t0,v0,-2
        now v0,v1                               # then the piece ends, and "plan" looks where PC is
        andi CLK,CLK,1023
        sw v0,@BASE(sp)
        bnez t0,2f
        sw v0,@END(sp)
        sw v0,@TARGET(sp)                       # 2: back to the caller
        2:
        jr ra
        nop

        # ---- ports
        in_a:                                   # IN A,(a0)
        bal port_in
        clk 11,1
        b next_n
        move A,v0
        out_a:                                  # OUT (a0),a1
        clk 11,1
        out_next:
        addiu ra,TAB,next_n-z80_table
        port_out:                               # a1 to the port a0; keeps T, a3 and XP
        andi v1,a0,0xc1
        addiu v1,v1,-0x80
        bnez v1,out_c
        nop
        # A byte for the video memory, as vdp4.c does it.  Not if a line is to be drawn first, or if the painter has to
        # do something before: lines wait for it, or what it knows about the sprites is from there
        now v0,v1
        lw at,@DRAWS(MP)
        subu at,v0,at
        bgez at,out_c
        lbu v1,@KIND(ZR)
        addiu v1,v1,-3
        beqz v1,out_c                           # a colour
        lhu a2,@ADDRESS(ZR)
        beqz LW,out_c
        lui t0,@VRAM16
        addu t0,t0,ZR
        andi a2,a2,0x3fff
        addu t0,t0,a2
        lbu t1,0(t0)
        beq t1,a1,1f                            # it is there already
        lw t1,@DUE(MP)
        lw v1,0(t1)
        srl at,v1,16
        andi v1,v1,0xffff
        bne at,v1,out_c
        srl at,a2,5
        addu t1,t1,at
        lbu v1,@PART(t1)
        andi v1,v1,@SEEN
        bnez v1,out_c
        li v1,@CHANGED
        sb v1,@PART(t1)
        sb a1,0(t0)
        1:
        addiu a2,a2,1
        andi a2,a2,0x3fff
        sh a2,@ADDRESS(ZR)
        sb zero,@HALF(ZR)
        jr ra
        sh a1,@AHEAD(ZR)
        out_c:
        bnez LW,1f
        sw ra,@S_RA2(sp)
        bal cancel
        nop
        1:
        now v0,v1
        sw v0,@CLOCK(ZR)
        bal cc
        lw v0,@OUT(MP)
        beqz v0,2f
        lw ra,@S_RA2(sp)
        lw v0,@CLOCK(ZR)                        # an interrupt, or the next one comes at another time: back to the caller
        andi CLK,CLK,1023
        sw v0,@BASE(sp)
        sw v0,@END(sp)
        sw v0,@TARGET(sp)
        2:
        jr ra
        nop
        port_in:                                # the port a0 -> v0; keeps T, a3 and XP
        andi v1,a0,0xc1
        addiu v1,v1,-0x81
        beqz v1,in_status
        addiu v1,v1,0x81-0x40
        bnez v1,in_other
        nop
        now v0,v1                               # the line counter
        lw at,@LINE(MP)
        subu at,v0,at
        bgez at,in_other
        nop
        bnez LW,3f
        sw ra,@S_RA2(sp)
        bal cancel
        nop
        lw ra,@S_RA2(sp)
        3:
        jr ra
        lw v0,@LINE_V(MP)
        in_other:
        bnez LW,1f
        sw ra,@S_RA2(sp)
        bal cancel
        nop
        1:
        now v0,v1
        in_c:                                   # v0: the clock
        sw v0,@CLOCK(ZR)
        bal cc
        lw v0,@IN(MP)
        lw ra,@S_RA2(sp)
        jr ra
        nop
        in_status:
        now v0,v1
        lw at,@KNOWN(MP)
        subu at,v0,at
        bgez at,1f
        sw CLK,@PFM(sp)
        jr ra                                   # md.vdp.half is 0: a write ends what is known
        li v0,0x1f
        1:
        bnez LW,in_c
        sw ra,@S_RA2(sp)
        lw at,@LEVEL(MP)                        # a round begins behind it, not before it, and none ends with it
        sw zero,@STEPS(MP)
        sw zero,@P_PC(MP)
        addiu at,at,-1
        b in_c
        sw at,@LEVEL(MP)
        cc:                                     # calls v0, and keeps what C may change
        sw ra,@S_RA(sp)
        sw WZ,@S_WZ(sp)
        sw T,@S_T(sp)
        sw LW,@S_LW(sp)
        sw XP,@S_XP(sp)
        sw PB,@S_PB(sp)
        move $25,v0
        jalr $25
        sw a3,@S_A3(sp)
        lw MP,@FASTP(sp)
        lw ra,@S_RA(sp)
        lw TAB,@S_TAB(sp)
        lw WZ,@S_WZ(sp)
        lw T,@S_T(sp)
        lw LW,@S_LW(sp)
        lw XP,@S_XP(sp)
        lw PB,@S_PB(sp)
        jr ra
        lw a3,@S_A3(sp)
        inr:                                    # IN r,(C): -> v0 and F
        sw ra,@S_RA3(sp)
        addiu WZ,BC,1
        move a0,BC
        bal port_in
        clk 4,0
        lw ra,@S_RA3(sp)
        addu at,TAB,v0
        lbu at,@SZP(at)
        andi F,F,1
        jr ra
        or F,F,at
        outr:                                   # OUT (C),a1
        addiu WZ,BC,1
        move a0,BC
        b out_next
        clk 4,0''')

def blocks():
    """as in z80_mips.py, bits 7 and 8 of T are bits 3 (down) and 4 (again) of the operation byte"""
    step = '''
        andi at,T,0x80                          # v1: 1 or -1
        srl v1,at,6
        subu v1,zero,v1
        addiu v1,v1,1'''
    code('''
        # ---- LDI LDD LDIR LDDR; a0: HL
        ldx_wr:
        bal wrfar
        move a0,DE
        b 2f
        lw a1,@S_V(sp)
        ldx:
        rnear a0,x
        lbu a1,0(a2)
        sw a1,@S_V(sp)
        wnear DE,ldx_wr
        sb a1,0(a2)
        2:
        clk 8,0
        ''' + step + '''
        addu HL,HL,v1
        andi HL,HL,0xffff
        addu DE,DE,v1
        andi DE,DE,0xffff
        addiu BC,BC,-1
        andi BC,BC,0xffff
        andi F,F,0xc1
        addu v0,a1,A
        andi at,v0,8
        or F,F,at
        sll v0,v0,4
        andi v0,v0,0x20
        beqz BC,next_f
        or F,F,v0
        andi at,T,0x100
        beqz at,next_f
        ori F,F,4
        addiu PC,PC,-2
        subu v1,PC,PB
        addiu WZ,v1,1
        srl v1,v1,8
        andi at,v1,0x28
        andi F,F,0xd7
        or F,F,at
        clk 5,0
        # Nothing but HL, DE and BC changes from now on until the last round.  So many at once as end before this piece
        # and this KiB of the source do, and another one is to follow.  Not if the program itself can be written over,
        # nor for LDDR, which goes down
        sltiu v1,v1,0xc0
        andi at,T,0x80
        movn v1,zero,at
        movz v1,zero,LW
        beqz v1,next_f
        sra v0,CLK,10
        nor v0,v0,zero                          # the clocks that are left, less 1
        blez v0,next_f
        ori at,zero,@THIRD21
        mul v0,v0,at
        srl v0,v0,16
        addiu v1,BC,-1
        sltu at,v1,v0
        movn v0,v1,at
        nor v1,HL,zero
        andi v1,v1,0x3ff                        # bytes behind this one
        sltu at,v1,v0
        movn v0,v1,at
        li v1,0xdfff
        subu v1,v1,DE
        sltu at,v1,v0
        movn v0,v1,at
        beqz v0,next_f
        xori a2,DE,0xc000
        sltiu at,a2,0x2000
        beqz at,next_f
        addu a0,a2,ZR
        rnear HL,x
        addu a3,a2,v0
        3:
        lbu v1,0(a2)
        addiu a2,a2,1
        sb v1,0(a0)
        bne a2,a3,3b
        addiu a0,a0,1
        addu HL,HL,v0
        addu DE,DE,v0
        subu BC,BC,v0
        ori at,zero,@ROUND
        mul v0,v0,at
        b next_f
        addu CLK,CLK,v0

        # ---- CPI CPD CPIR CPDR; a0: HL
        cpx:
        rnear a0,x
        lbu a1,0(a2)
        clk 8,0
        ''' + step + '''
        addu HL,HL,v1
        andi HL,HL,0xffff
        addu WZ,WZ,v1
        addiu BC,BC,-1
        andi BC,BC,0xffff
        subu v0,A,a1
        andi v0,v0,255                          # the result
        xor a0,A,a1
        xor a0,a0,v0
        andi a0,a0,0x10                         # H
        addu at,TAB,v0
        lbu at,@SZP(at)
        andi F,F,1
        ori F,F,2
        andi at,at,0xc0
        or F,F,at
        or F,F,a0
        srl a0,a0,4
        subu a0,v0,a0
        andi at,a0,8
        or F,F,at
        sll a0,a0,4
        andi a0,a0,0x20
        beqz BC,next_f
        or F,F,a0
        andi at,T,0x100
        movz v0,zero,at
        beqz v0,next_f
        ori F,F,4
        again:                                  # PC back, WZ, and two flags
        addiu PC,PC,-2
        subu v1,PC,PB
        addiu WZ,v1,1
        srl v1,v1,8
        andi v1,v1,0x28
        andi F,F,0xd7
        or F,F,v1
        b next_f
        clk 5,0

        # ---- INI IND INIR INDR; a0: BC
        inx:
        bal port_in
        clk 5,0
        sw v0,@S_V(sp)
        ''' + step + '''
        addu WZ,BC,v1
        addiu BC,BC,-256
        andi BC,BC,0xffff
        addu v0,BC,v1                           # C and 1 more or less
        sw v0,@S_W(sp)
        move a0,HL
        addu HL,HL,v1
        andi HL,HL,0xffff
        lw a1,@S_V(sp)
        bal wrany
        clk 3,0
        lw a1,@S_V(sp)
        b io_flags
        lw a0,@S_W(sp)

        # ---- OUTI OUTD OTIR OTDR; a0: HL
        outx:
        andi v1,BC,0xc1
        addiu v1,v1,-0x80
        beqz v1,stream
        andi at,T,0x80
        outx1:
        rnear a0,x
        lbu a1,0(a2)
        ''' + step + '''
        addiu BC,BC,-256
        andi BC,BC,0xffff
        addu WZ,BC,v1
        addu HL,HL,v1
        andi HL,HL,0xffff
        clk 8,0
        sw a1,@S_V(sp)
        bal port_out
        move a0,BC
        lw a1,@S_V(sp)
        move a0,HL
        io_flags:                               # a1: the byte; a0: what it is added to, its lower 8 bits
        andi a0,a0,255
        addu v0,a1,a0
        sltiu at,v0,256
        addiu at,at,-1
        andi at,at,0x11                         # H and C
        srl v1,BC,8
        addu F,TAB,v1
        lbu F,@SZP(F)
        andi v0,v0,7
        xor v0,v0,v1
        addu v0,v0,TAB
        lbu v0,@SZP(v0)
        andi F,F,0xe8
        or F,F,at
        andi v0,v0,4
        or F,F,v0
        srl at,a1,6
        andi at,at,2
        or F,F,at
        andi at,T,0x100
        movz v1,zero,at
        beqz v1,next_f
        # again: if the carry is set B goes through the adder once more, with 1 or -1, and that gives H and turns P
        andi at,F,1
        andi v0,F,2
        subu at,at,v0
        andi v0,F,1
        movz at,zero,v0
        addu a0,v1,at
        xor at,a0,v1
        andi at,at,0x10
        andi F,F,0xef
        or F,F,at
        andi a0,a0,7
        addu a0,a0,TAB
        lbu a0,@SZP(a0)
        andi a0,a0,4
        xori a0,a0,4
        b again
        xor F,F,a0

        # OTIR, or OUTI with more of them behind it, for the data port: many bytes for the video memory at once, under
        # the same conditions as in port_out.  Another one follows here, which sets the flags and WZ.  at: 0 if it goes
        # up
        stream:
        bnez at,outx1
        lbu v1,@KIND(ZR)
        addiu v1,v1,-3
        beqz v1,outx1
        lw t1,@DUE(MP)
        beqz LW,outx1
        lw v1,0(t1)
        srl at,v1,16
        andi v1,v1,0xffff
        bne at,v1,outx1
        sra v1,CLK,10                           # how long?  Up to the end of the piece ...
        sll t2,v1,4
        subu t2,v1,t2
        now v0,v1
        lw v1,@DRAWS(MP)
        subu v1,v1,v0                           # ... or until a line is drawn
        slt at,v1,t2
        movn t2,v1,at
        blez t2,outx1
        andi at,T,0x100
        bnez at,again_out
        li v1,@AGAIN
        # so many more OUTI behind this one.  t2: as many as there is time for
        li v1,@IN_A_ROW
        mul t2,t2,v1
        srl t2,t2,22
        sltiu at,t2,2
        bnez at,outx1
        sll v0,t2,1
        addu v0,v0,PC
        move v1,PC
        1:
        lbu at,0(v1)
        lbu t0,1(v1)
        xori at,at,0xed
        xori t0,t0,0xa3
        or at,at,t0
        bnez at,2f
        nop
        addiu v1,v1,2
        bne v1,v0,1b
        nop
        2:
        subu t2,v1,PC
        b 3f
        srl t2,t2,1
        again_out:
        mul t2,t2,v1
        srl t2,t2,22
        addiu v1,BC,-256
        srl v1,v1,8
        andi v1,v1,255                          # so many rounds are left behind this one
        sltu at,v1,t2
        movn t2,v1,at
        3:
        lhu a2,@ADDRESS(ZR)
        andi a2,a2,0x3fff
        li v1,0x4000
        subu v1,v1,a2
        sltu at,v1,t2
        movn t2,v1,at
        nor v1,HL,zero
        andi v1,v1,0x3ff                        # bytes behind this one in this KiB
        sltu at,v1,t2
        movn t2,v1,at
        blez t2,outx1
        move a3,a2
        rnear HL,x
        move a0,a2                              # from a0 to t0 as long as a0 is not a1; a3: the address there
        move a2,a0
        addu a1,a0,t2
        lui t0,@VRAM16
        addu t0,t0,ZR
        addu t0,t0,a3
        li QV,@CHANGED
        4:
        lbu v0,0(a0)
        lbu v1,0(t0)
        srl at,a3,5
        beq v0,v1,6f
        addu at,at,t1
        lbu v1,@PART(at)
        bne v1,QV,7f
        nop
        5:
        sb v0,0(t0)
        6:
        addiu a0,a0,1
        addiu t0,t0,1
        bne a0,a1,4b
        addiu a3,a3,1
        b 8f
        nop
        7:                                      # not marked as another yet, or the painter has seen sprites there
        andi v1,v1,@SEEN
        bnez v1,8f
        nop
        b 5b
        sb QV,@PART(at)
        8:
        subu t2,a0,a2                           # so many were done
        beqz t2,outx1
        move a0,HL
        andi a3,a3,0x3fff                       # the one that follows sets what else a byte sets
        sh a3,@ADDRESS(ZR)
        addu a0,HL,t2
        move HL,a0
        sll at,t2,8
        subu BC,BC,at
        andi BC,BC,0xffff
        andi at,T,0x100
        li v0,@ROUND
        li v1,@ROUND16
        movz v0,v1,at
        mul v0,v0,t2
        addu CLK,CLK,v0
        sll v1,t2,1                             # OUTI: PC is behind as many more
        movn v1,zero,at
        b outx1
        addu PC,PC,v1''')

def small_jumps():
    code('''
        # ---- jumps that are looked at
        jpv:                                    # to v0, and WZ stays
        goto v0,jfar2
        b next_n
        nop
        retn:
        bal pop
        clk 6,0
        lbu at,@INT(ZR)                         # it can have switched interrupts on
        beqz at,jump
        move WZ,v0
        piece v0,at,MAP,PB
        b 2f
        addu PC,v0,PB
        jfar:                                   # where this piece of the memory ends comes something else
        move v0,WZ
        jfar2:
        piece v0,a0,MAP,PB
        lw at,@MAP4(a0)
        nor a1,v0,zero
        andi a1,a1,0x3ff                        # bytes behind this one
        bne at,PB,1f
        addu PC,v0,PB
        addiu a1,a1,1024
        1:
        lui v1,@FAR16                           # a loop is looked for: CLK is that much larger
        movn v1,zero,LW
        subu v1,CLK,v1
        sra v1,v1,10                            # so many clocks are left, below 0
        addiu a1,a1,-7                          # as in plan_high
        sll at,a1,1
        addu a1,a1,at
        addu v1,v1,a1
        bgez v1,next_n
        nop
        2:
        bnez LW,out_n
        nop
        bal cancel
        nop
        b out_n
        nop
        daa:                                    # v0: not 0 if H is set; v1: 0 if the lower digit is above 9
        xori v1,v1,1
        or v0,v0,v1
        li a0,6
        movz a0,zero,v0
        andi v1,F,1
        sltiu at,A,0x9a
        xori at,at,1
        or v1,v1,at                             # the carry
        addiu at,a0,0x60
        movn a0,at,v1
        andi v0,F,2
        or v1,v1,v0
        subu at,zero,a0
        movn a0,at,v0
        addu v0,A,a0
        andi v0,v0,255
        xor at,A,v0
        andi at,at,0x10
        or v1,v1,at
        move A,v0
        addu at,TAB,v0
        lbu F,@SZP(at)
        clk 4,1
        b next_f
        or F,F,v1''')

def plan():
    code('''
        # ---- what comes next?  a0: the clock; QV; T
        plan:
        lw v0,@TARGET(sp)
        lbu v1,@INT(ZR)
        subu a1,v0,a0                           # a1: how far
        blez a1,leave
        move v0,zero
        bnez v1,plan_int
        subu v1,PC,PB
        plan2:                                  # v1: PC.  It can be in another page now
        piece v1,a2,MAP,PB
        lw at,@CODE(a2)
        beqz at,plan_high
        addu PC,v1,PB
        plan_look:                              # no look for loops while an interrupt waits: EI has to end the piece
        lbu at,@INT(ZR)
        bnez at,plan3
        lw v0,@NEXT(MP)
        subu v0,v0,a0
        srl at,v0,@MOST_BITS                    # it is over, or from another time (more than WAIT_MOST away)
        bnez at,probe_begin
        slt at,v0,a1
        movn a1,v0,at''')

def plan_rest():
    code('''
        plan_high:                              # up to the end of this piece of memory: one byte in 3 clocks at most
        lw at,@MAP4(a2)
        nor v1,v1,zero
        andi v1,v1,0x3ff                        # bytes behind this one
        bne at,PB,1f
        nop
        addiu v1,v1,1024
        1:
        addiu v1,v1,-7
        blez v1,leave
        li v0,1
        li v0,45
        mul v0,v0,v1
        slt at,v0,a1
        b plan_look
        movn a1,v0,at
        plan_int:                               # the picture chip asks for an interrupt.  v1: PC
        lbu t0,@iff1(ZR)
        beqz t0,plan2                           # EI and RETN end the piece
        addiu t0,TAB,@OP_EI
        bne T,t0,interrupt
        nop
        b plan2                                 # behind EI: one instruction first
        li a1,1
        interrupt:                              # mode 1, or 0 with FF on the bus: RST 38; the rest is for z80.h
        lbu at,@im(ZR)
        sltiu at,at,2
        beqz at,leave
        li v0,1
        addiu at,TAB,@OP_57
        beq T,at,leave
        addiu at,TAB,@OP_5F
        beq T,at,leave
        addiu t0,SP,-2
        xori a2,t0,0xc000
        sltiu at,a2,0x1fff
        beqz at,leave
        lw t2,@RC(sp)
        move SP,t0
        addu a2,a2,ZR
        addiu t2,t2,1
        sw t2,@RC(sp)
        sb v1,0(a2)
        srl v1,v1,8
        sb v1,1(a2)
        sh zero,@iff1(ZR)
        li WZ,0x38
        addiu PC,PB,0x38                        # "plan" looks where that is
        addiu a0,a0,195
        move QV,zero
        b plan
        move T,TAB''')

KNOWN = '''
        bnez t0,1f
        lw v0,@TARGET(sp)
        lw v1,@KNOWN(t1)
        subu at,v1,v0
        slt at,at,zero
        movn v0,v1,at                           # a read at that clock itself has the new status
        1:
        subu a1,v0,a0
        addiu a1,a1,-1'''

def entry():
    raw('\t.globl z80_small\n\t.ent z80_small\n\t.type z80_small,@function')
    code('''
        # ---- int z80_small(uint32_t clock, void *small)
        z80_small:
        addiu sp,sp,-%d''' % z.FRAME)
    for i, r in enumerate(z.SAVED):
        code('sw %s,%d(sp)' % (r, z.SAVES + 4 * i))
    code('''
        addiu TAB,$25,z80_table-z80_small
        move MP,a1
        sw a1,@FASTP(sp)
        lw ZR,@MEMORY(MP)
        sw TAB,@S_TAB(sp)
        sw a0,@TARGET(sp)
        move PB,zero                            # "plan" looks where PC is''')
    z.registers()
    code('''
        begins:
        move CLK,zero
        b plan
        lw a0,@CLOCK(ZR)''')
    raw('\t.end z80_small')

# ---------------------------------------------------------------- all together

def main(header):
    with open(header, 'w') as f:
        f.write('/* made by z80_small.py: numbers of z80_small.S that z80_small.h checks and uses */\n')
        f.write('enum { SMALL_LOGS = %d, SMALL_WAIT_LEAST = %d };\n' % (z.LOGS, z.WAIT_LEAST))
        f.write('#define SMALL_FIELDS(X) %s\n' % ' '.join('X(%s)' % n.lower() for n in FAST[:-1]))
        names = dict(CLOCK='clock', INT='z80_int', ADDRESS='vdp.addr', KIND='vdp.code', HALF='vdp.half',
                     AHEAD='vdp.ahead', f2='z80.af2', a2=None)
        for n, o in MD.items():
            n = names[n] if n in names else 'z80.' + n
            if n:
                f.write('_Static_assert(offsetof(md_t, %s) - offsetof(md_t, zram) == %d, "z80_small.py");\n' % (n, o))
        f.write('_Static_assert(offsetof(md_t, zram) - offsetof(md_t, vram) == %d, "z80_small.py");\n' % -VRAM)
        f.write('enum { SMALL_FROM = %(FROM)d, SMALL_TO = %(TO)d, SMALL_PART = %(PART)d };\n' % DUE)
        f.write('#define SMALL_SEEN %d\n#define SMALL_CHANGED %d\n' % (SEEN, CHANGED))
        f.write('#define SMALL_OFFSETS %s\n' % ' '.join(
            '_Static_assert(offsetof(struct small, %s) == %d, "z80_small.py");' % (n.lower(), FO[n])
            for n in ('LOG', 'MAP', 'CODE')))
    settle()
    z.make_main, z.make_ed = make_main, make_ed
    z.write('z80_small', 'z80_small')
    small()
    z.piece_over(), plan(), z.piece_begins(), plan_rest(), z.back()
    z.probe('', KNOWN)
    entry()
    z.rare(), small_jumps(), z.rare2(), blocks(), z.far_memory()
    z.corners()
    z.finish('z80_small')

if __name__ == '__main__':
    main(sys.argv[1])

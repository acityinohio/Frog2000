#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gsujitrom.py KIND OUT.sfc [--seed N]

Super FX ROMs (own code only) for the GSU block translator (patch 0026).
The 65816 starts the GSU programs of a table in turn, for ever; GSU RAM
survives from one session to the next, so the programs see new data each
time.  Backdrop = XOR of a few GSU RAM words.

While the GSU works it has the cartridge's ROM and RAM and the 65816 sees
neither: the routine that starts it and waits is in work RAM (RUN).  A small
GSU program sets its bank registers first ($3036 and $303C are read-only for
the 65816) and fills its RAM.  Writing SFR empties the code cache before each
start, because the program bank changes and the RAM code is patched.

fuzz, budget and rand also contain what the descriptions leave open or forbid
(a colour or an R14 that nobody set, FMULT to R4, ...), edge reads RAM right
after a write, and a few programs of span and fill write over their own code:
they only compare two ways of the same core, as test/gsujit.sh does.  Two different cores need not agree
on them.  test/strict/strict.txt lists what each of them does.

fuzz    random programs that always end: loops (R12, R13) over random
        instructions of the whole opcode space with every prefix, forward
        branches with random delay-slot bytes, PLOT/RPIX in the SCMR modes,
        CMODE, ROMB/RAMB, R14 writes, long straight lines.
budget  fuzz, with the title DIRT RACER: Snes9x runs 350 GSU instructions
        per call, so blocks meet a finite budget; every program is stopped
        by the 65816 (SFR write) if it runs on, and a fifth of the programs
        are plain random bytes.
edge    LOOP with R12 = 1 and 0; every branch with one-, two- and three-byte
        and prefixed delay-slot instructions, taken and not; a branch into
        the middle of an instruction; odd STW/LDW/SM/LM addresses; LOOP
        with a changing R13; writes to R14 and R15; the same address with
        two pipe bytes.
high    R13 of a LOOP and the register of a JMP at a hot head + $10000
        (R15 then has bit 16 set: no block may be entered, and a LOOP
        inside a block must leave it); CACHE and LINK at every R15 mod 16.
wrap    loops and long straight lines across R15 $FFFF -> $0000.
cheat   one hot program in a bank the 65816 sees too; prints the address of
        its ADD for a cheat code (gsujitseq.c).  --seed 2: the same with MULT,
        for a load of another game at the same addresses.
thrash  three sets of hot loops, each about as large as the code cache, that
        take turns every few frames: the build rate must stay bounded.
ramcode a routine in GSU RAM: run, patched by the 65816 and by the GSU
        itself, LJMP from ROM to RAM and back, at the R15 values of ROM
        code that is hot.
top     taken branches from below $FFF0 to R15 >= $10000
alu     every ALU and memory form on full-range operands, every flag consumed
span    polygon spans (LOOP with PLOT in its delay slot and itself as the target) in
        every colour mode and height, dither, transparency, X across 255, rows
        off the screen, R12 = 1 and 0, R13 = head + $10000, a prefix in front of the
        PLOT, loops that only resemble it, and a span in GSU RAM over its own code.
fill    memory clears (STW (R1) ; INC R1 ; LOOP ; INC R1): odd and even R1, over
        $FFFF, R12 = 1 and 0, both RAM banks, SBK behind them, loops that only
        resemble it, and one in GSU RAM over its own code.
memo    the screen base (SCBR), the mode (SCMR, CMODE) and the height change between
        sessions and inside them; every program ends with a sum over the screen.
rand    short hot loops over the forms fuzz weights low
"""
import argparse
import os
import random
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mkstaterom import Asm, colour, header, prologue, show, w16, wram   # noqa: E402

END = 0x01, 0x01, 0x00, 0x01                # NOP ; NOP ; STOP ; NOP: STOP not right after a RAM write
RPIX = 0x1D, 0x3D, 0x4C                     # TO R13 ; RPIX: the last dots go out of the pixel cache into RAM


class G(Asm):                               # GSU assembler: Asm labels, 16-bit and relative
    def iwt(self, n, v): self(0xF0 + n, *(w16(v) if isinstance(v, int) else (v,)))
    def end(self, regs=range(12)):
        for i, q in enumerate(regs): self(0x3E, 0xF0 + q, *w16(0x100 + 2 * i))
        self(0x3E, 0xF1, *w16(0x240), 0x3E, 0xF3, *w16(0x482))      # R1, R3: words the driver shows as backdrop
        self(*END)


GP = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]


class Fuzz:
    def __init__(self, seed):
        self.r = random.Random(seed)

    def reg(self):
        return 14 if self.r.random() < .06 else self.r.choice(GP)

    def adr(self):                          # word addresses $0000-$3FFF mostly, some odd or anywhere
        a = self.r.randrange(0, 0x10000 if self.r.random() < .15 else 0x4000)
        return a if self.r.random() < .15 else a & ~1

    def one(self):
        """an instruction of one byte that writes only R0-R11, R14 (as Dreg: R0)"""
        r = self.r
        k = r.random()
        if k < .30: return [r.choice((0x50, 0x60, 0x70, 0x80, 0xC0)) + r.randrange(1, 12)]
        if k < .45: return [r.choice((0xD0, 0xE0)) + self.reg()]
        if k < .55: return [0x30 + r.randrange(0, 12)]
        if k < .63: return [0x40 + r.randrange(0, 12)]
        if k < .70: return [0x4C]
        if k < .74: return [r.choice((0xDF, 0xEF, 0xEF))]
        if k < .76: return [0x4E]
        if k < .78: return [r.choice((0x91, 0x92, 0x93, 0x94))]
        if k < .79: return [0x02]
        if k < .81: return [0x90]
        if k < .83: return [0x01]
        return [r.choice((0x03, 0x04, 0x4D, 0x4F, 0x70, 0x95, 0x96, 0x97, 0x9E, 0x9F, 0xC0))]

    def prefix(self):
        r = self.r
        k = r.random()
        if k < .35: return [0x10 + self.reg()]
        if k < .55: return [0xB0 + r.randrange(16)]
        if k < .70: return [0x20 + self.reg()]
        return [0x3D + r.randrange(3)]

    def ins(self):
        """one instruction with its prefixes"""
        r = self.r
        k = r.random()
        if k < .06: return [0xA0 + self.reg(), r.randrange(256)]
        if k < .10: return [0xF0 + self.reg(), *w16(r.randrange(0x10000))]
        if k < .20: return [r.choice((0x3D, 0x3E)), 0xA0 + self.reg(), r.randrange(256)]
        if k < .26: return [r.choice((0x3D, 0x3E)), 0xF0 + self.reg(), *w16(self.adr())]
        if k < .32: return [0x20 + self.reg(), r.choice((0x10, 0xB0)) + self.reg()]
        if k < .34: return [0xF0 + r.randrange(1, 12), *w16(self.adr())]
        if k < .345: return [0xA0, r.randrange(2), 0x3E, 0xDF]                   # RAMB
        if k < .355: return [0xA0, r.randrange(4), 0x3F, 0xDF]                   # ROMB
        if k < .365: return [0xA0, r.randrange(32), 0x3D, 0x4E]                  # CMODE
        p = []
        while r.random() < .45 and len(p) < 4:
            p += self.prefix()
        return p + self.one()

    def straight(self, n):
        """n instructions with forward branches among them"""
        at = [self.ins() for _ in range(n)]
        out, fix, pos = bytearray(), [], []
        for i, b in enumerate(at):
            pos.append(len(out))
            if self.r.random() < .22 and i + 2 < n:
                if self.r.random() < .3:
                    out += bytes(self.prefix())
                fix.append((len(out) + 1, i + self.r.randrange(1, min(9, n - i))))
                out += bytes([self.r.randrange(5, 16), 0])
                out += bytes(self.one() if self.r.random() < .7 else self.prefix())   # delay slot
            out += bytes(b)
        pos.append(len(out))
        for a, t in fix:
            d = pos[t] - (a + 1)
            if d > 127:
                t = max(j for j in range(n + 1) if pos[j] - (a + 1) <= 127)
                d = pos[t] - (a + 1)
            # a target inside this very branch or its delay slot is a boundary
            out[a] = d & 0xff
        return bytes(out)

    def program(self, org, big):
        r = self.r
        b = bytearray()
        for _ in range(r.randrange(1, 3)):
            for q in r.sample(GP, 5):       # new data from the last sessions
                b += bytes([0x3D, 0xF0 + q, *w16(self.adr() & 0x3FFE)])
            b += bytes([0xF0 + r.choice(GP), *w16(r.randrange(65536)), 0xFC, *w16(r.randrange(20, 70) if not big else r.randrange(8, 20))])
            b += bytes([0xFD, *w16(org + len(b) + 3)])
            b += self.straight(r.randrange(2, 14) if not big else r.randrange(40, 90))
            b += bytes(self.prefix() if r.random() < .1 else []) + b'\x3C'
            b += bytes(self.one() if r.random() < .8 else self.prefix())             # delay slot
        for q in r.sample(GP, 6):
            b += bytes([0x3E, 0xF0 + q, *w16(self.adr() & 0x3FFE)])
        return bytes(b) + bytes(RPIX + END)


RUN = 0x0300
RUN_CODE = bytes([                          # in work RAM: A = SCMR (RON, RAN), X = address, Y = polls until it is stopped
    0x8D, 0x3A, 0x30, 0x48, 0x8E, 0x1E, 0x30,       # STA $303A ; PHA ; STX $301E (its second byte starts the GSU)
    0xAD, 0x30, 0x30, 0x29, 0x20, 0xF0, 0x06,       # wt: LDA $3030 ; AND #$20 ; BEQ ok
    0x88, 0xD0, 0xF6, 0x9C, 0x30, 0x30,             # DEY ; BNE wt ; STZ $3030 (still running: G = 0)
    0x68, 0x29, 0xE7, 0x8D, 0x3A, 0x30, 0x60])      # ok: PLA ; AND #$E7 ; STA $303A (ROM and RAM back) ; RTS


def driver(table, delay, limit, patch=(), scbr=()):
    """table: (PBR, R15, SCMR) list.  limit: the 65816 stops a session after
    about that many polls.  delay: between sessions, 9000 = one frame.  patch: (GSU RAM address, byte) list applied in turn.
    scbr: the screen base register for each entry of the table"""
    a = G(0x8000)
    prologue(a)
    a(0xA9, 0x10, 0x8D, 0x38, 0x30, 0x9C, 0x39, 0x30, 0xA9, 0x80, 0x8D, 0x37, 0x30)
    wram(a, 'run', RUN_CODE, RUN)
    a(0x9C, 0x34, 0x30, 0x9C, 0x30, 0x30)   # PBR 0 ; SFR 0
    a(0xA2, 'setup', 0xA0, 0, 0, 0xA9, 0x19, 0x20, *w16(RUN))
    if patch:                               # RAM code: file $1000.. -> $70:4000
        a(0xA2, *w16(0)); a.L('cp')
        a(0xBF, *w16(0x9000), 0x00, 0x9F, *w16(0x4000), 0x70, 0xE8, 0xE0, *w16(0x400)); a.rel(0xD0, 'cp')
    a(0xC2, 0x20, 0x64, 0x00, 0x64, 0x02, 0xE2, 0x20)
    show(a)
    a.L('loop')
    a(0xC2, 0x20, 0xE6, 0x00, 0xA5, 0x02, 0x1A, 0xC9, *w16(len(table))); a.rel(0xD0, 'nw'); a(0xA9, 0, 0)
    a.L('nw'); a(0x85, 0x02, 0x0A, 0x0A, 0xAA, 0xE2, 0x20)                 # X = 4 * index
    if patch:                               # $70:adr = byte, one of eight, by the counter
        a(0xDA, 0xC2, 0x20, 0xA5, 0x00, 0x29, *w16(7), 0x0A, 0x0A, 0xAA, 0xBF, 'pat', 0x00, 0x85, 0x20, 0xE2, 0x20)
        a(0xBF, 'pat2', 0x00, 0xA6, 0x20, 0x9F, 0x00, 0x00, 0x70, 0xFA)
    a(0xBF, 'tab', 0x00, 0x8D, 0x34, 0x30)                                 # PBR
    a(0xAD, 0x30, 0x30, 0x29, 0xDE, 0x8D, 0x30, 0x30)                      # SFR: G = 0 again, which empties the cache; the flags stay
    if scbr:
        a(0xBF, 'tabs', 0x00, 0x8D, 0x38, 0x30)
    a(0xBF, 'tab3', 0x00, 0x48, 0xC2, 0x20, 0xBF, 'tab1', 0x00, 0xAA, 0xE2, 0x20, 0x68)    # A = SCMR, X = R15
    a(0xA0, *w16(limit), 0x20, *w16(RUN))
    a(0xC2, 0x20, 0xAF, 0x00, 0x00, 0x70, 0x4F, 0x40, 0x02, 0x70, 0x4F, 0x82, 0x04, 0x70, 0x20, 'colour')
    a(0xA0, *w16(delay)); a.L('dly'); a(0x88); a.rel(0xD0, 'dly')
    a(0x4C, 'loop')
    colour(a)
    a.L('run'); a(*RUN_CODE)
    a.L('setup')                            # GSU: plot options and colour 0, ROM bank $40; both RAM banks filled with words that differ
    a(0xA0, 0, 0x3D, 0x4E, 0x4E, 0xA0, 0x40, 0x3F, 0xDF, 0xFE, 0, 0x80); a.iwt(2, 0x9E37)
    for q in range(3, 12): a(0xA0 + q, 0)   # after a reset only R1 and R2 are 0
    for bank in (1, 0):
        a(0xA0, bank, 0x3E, 0xDF, 0xA1, 0); a.iwt(12, 0x8000); a.iwt(13, 'S%d' % bank); a.L('S%d' % bank)
        a(0x31, 0x52, 0xD1, 0x3C, 0xD1)     # STW (R1) ; ADD R2 ; INC R1 ; LOOP ; INC R1
    a(0x01, 0x01, 0x00, 0x01)
    for i, nm in enumerate(('tab', 'tab1', 'tab2', 'tab3')):
        a.lab[nm] = a.pc() + i
    for pbr, pc, scmr in table:
        a(pbr, *w16(pc), scmr)
    a.lab['tabs'] = a.pc()
    for b in scbr:
        a(b, 0, 0, 0)
    a.lab['pat'], a.lab['pat2'] = a.pc(), a.pc() + 2
    for adr, b in patch:
        a(*w16(adr), b, 0)
    code = a.done()
    assert len(code) <= (0x1000 if patch else 0x7f00)
    rom = bytearray(0x20000)
    rom[0:len(code)] = code
    return rom


def finish(rom, name):
    header(rom, name, 0x13)
    rom[0x7FBD] = 0x07                      # 128 KiB of RAM: some programs use both banks
    header(rom, name, 0x13)
    return rom


SCMR = (0x19, 0x19, 0x19, 0x18, 0x1B, 0x39, 0x1D)      # 4 bpp mostly; 2, 8 bpp; heights


def fuzz(seed, budget):
    f = Fuzz(seed * 2 + budget)
    progs, tab, off = [], [], 0x8000        # file offsets from bank 1 on
    while off < 0x1FC00:
        big = f.r.random() < .15
        if off & 0x7fff > 0x7800:
            off = (off | 0x7fff) + 1
            continue
        lin = f.r.random() < .3             # linear bank $40/$41 or the 32 KiB view
        pbr, org = (0x40 + (off >> 16), off & 0xffff) if lin else (off >> 15, 0x8000 + (off & 0x7fff))
        if budget and f.r.random() < .2:
            b = bytes(f.r.choices(range(256), k=300))
        else:
            b = f.program(org, big)
        if off + len(b) > 0x1FC00 or (off & 0x7fff) + len(b) > 0x8000:
            break
        progs.append((off, b)); tab.append((pbr, org, f.r.choice(SCMR)))
        off += len(b) + f.r.randrange(0, 40)
    n = f.r.randrange(24, 40)               # few enough to come round often
    pick = sorted(f.r.sample(range(len(progs)), min(n, len(progs))))
    rom = driver([tab[i] for i in pick], 1 if budget else 0x300, 0x180 if budget else 0x4000)
    for off, b in progs:
        rom[off:off + len(b)] = b
    return finish(rom, 'DIRT RACER' if budget else 'FROG2000 GSU FUZZ')


def edge():
    a = G(0x8000)                           # bank 1: file $8000
    ent = []
    def prog():
        ent.append(a.pc())
        for q in (1, 2, 3): a(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))
        a.iwt(4, 0x2001); a.iwt(5, 0x2002)
    uid = 0
    delays = {'one': [0x51], 'ibt': [0xA6], 'iwt': [0xF6], 'to': [0x17], 'with': [0x28], 'from': [0xB3],
              'alt1': [0x3D], 'alt2': [0x3E], 'alt3': [0x3F], 'stw': [0x35], 'ldw': [0x45], 'r14': [0xDE], 'getb': [0xEF]}
    ops = {'ibt': 1, 'iwt': 2}
    for br in range(5, 16):                 # taken and not taken: R1 moves in the loop
        for sel in (0, 1):
            prog(); a.iwt(12, 40); a.iwt(13, 'E%d' % uid); a.L('E%d' % uid)
            for d in list(delays)[sel::2]:
                k = ops.get(d, 0)
                a(0x21, 0x52)               # WITH R1 ; ADD R2: flags
                a.rel(br, 'T%d_%s' % (uid, d)); a(*delays[d])
                a(*([0x37, 0x12][:k]))      # its operands if not taken
                a(0x3E, 0x51)               # (ALT2) ADD #1
                a.rel(5, 'J%d_%s' % (uid, d)); a(0xD9)
                a.L('T%d_%s' % (uid, d)); a(*([0x91, 0xD3][:k]))   # its operands if taken
                a(0x53)                     # uses a prefix from the delay slot
                a.L('J%d_%s' % (uid, d)); a(0x22, 0x53)
            a(0xD2, 0x3C, 0xD1); a.end(); uid += 1
    for cnt in (1, 0, 2):                   # LOOP with R12 = 1, 0 (65536 times), 2
        prog(); a.iwt(12, cnt); a.iwt(13, 'L%d' % uid); a.L('L%d' % uid)
        a(0x31, 0xD1, 0x3C, 0xD1); a.end(); uid += 1
        prog(); a.iwt(12, cnt); a.iwt(13, 'L%d' % uid); a.L('L%d' % uid)
        a(0x21, 0x52, 0xD3, 0x3C, 0x01); a.end(); uid += 1
    prog(); a.iwt(12, 300); a.iwt(13, 'L%d' % uid); a.L('L%d' % uid)      # the middle of an instruction
    a(0x21, 0x52); a.rel(0x0B, 'M%d' % uid); a(0x01, 0xF6); a.L('M%d' % uid); a(0xD3, 0xD7, 0x3C, 0x01)
    a.end(); uid += 1
    prog(); a.iwt(12, 200); a.iwt(13, 'L%d' % uid); a.L('L%d' % uid)      # odd and even addresses
    a(0xB1, 0x34, 0x44, 0x35, 0x46, 0xD4, 0xD4, 0xD5, 0xD4, 0x3E, 0xF2, 0x01, 0x21, 0x3D, 0xF6, 0x01, 0x21)
    a(0x3E, 0xA2, 0x91, 0x3D, 0xA7, 0x91, 0x3D, 0x34, 0x3D, 0x45, 0x3C, 0xD1); a.end(); uid += 1
    prog(); a.iwt(12, 400); a.iwt(13, 'P%d' % uid); a.iwt(8, 'Q%d' % uid)  # R13 changes: two heads in turn
    a.L('P%d' % uid); a(0xD1, 0x2D, 0x16, 0x28, 0x1D, 0x26, 0x18, 0x3C, 0xD2)
    a.rel(5, 'X%d' % uid); a(0x01)
    a.L('Q%d' % uid); a(0x21, 0x52, 0xD3, 0x2D, 0x16, 0x28, 0x1D, 0x26, 0x18, 0x3C, 0xD2)
    a.L('X%d' % uid); a.end(); uid += 1
    prog(); a.iwt(12, 200); a.iwt(6, 0x8000); a.iwt(13, 0x8000)           # R13 = $8000 + $8000 = $10000, then + head: ADD takes 16 bits of it, so R13 = head
    a(0x2D, 0x56); a.iwt(6, 'L%d' % uid); a(0x2D, 0x56); a.L('L%d' % uid)
    a(0x21, 0x52, 0xD3, 0x3C, 0xD1); a.end(); uid += 1
    prog(); a.iwt(12, 200); a.iwt(6, 0x8000); a.iwt(7, 0x8000); a(0x27, 0x56); a.iwt(6, 'L%d' % uid); a(0x27, 0x56)
    a.L('L%d' % uid); a(0x21, 0x52, 0xEC); a.rel(9, 'X%d' % uid); a(0xD3, 0x97 + 0, 0x01, 0x27, 0xB7, 0x1F, 0x01)
    a.L('X%d' % uid); a.end(); uid += 1
    prog(); a.iwt(12, 200); a.iwt(7, 'L%d' % uid)                         # JMP R9 ; TO R15 ; IWT R15 ; R14 writes
    a(0x27, 0x19); a.L('L%d' % uid); a(0x21, 0x52, 0xEF, 0x2E, 0x51, 0x15, 0xEF, 0xEC); a.rel(9, 'X%d' % uid); a(0xD3)
    a(0x99, 0xDE); a.L('X%d' % uid); a.iwt(12, 200); a.iwt(7, 'M%d' % uid)
    a.L('M%d' % uid); a(0x21, 0x52, 0xAE, 0x91, 0x15, 0xEF, 0xEC); a.rel(9, 'Y%d' % uid); a(0x01)
    a(0xB7, 0x1F, 0x01, 0x01); a.L('Y%d' % uid); a.iwt(12, 200); a.L('N%d' % uid)
    a(0xDE, 0x3D, 0x15, 0xEF, 0xEC); a.rel(9, 'Z%d' % uid); a(0xD3); a.iwt(15, 'N%d' % uid); a(0x2F & 0x01)
    a.L('Z%d' % uid); a.end(); uid += 1
    # one address, two pipe bytes: the loop's delay byte is NOP, or INC R1 on entry from the jump
    prog(); a.iwt(12, 200); a.iwt(13, 'L%d' % uid); a.iwt(8, 'L%d' % uid)
    a.L('L%d' % uid); a(0x21, 0x52, 0xD3, 0x3C, 0x01); a.iwt(12, 200); a(0x27, 0xB8, 0x01)
    a.iwt(9, 200); a.L('K%d' % uid); a(0x21, 0x52, 0xD3, 0xE9); a.rel(8, 'K%d' % uid); a(0xD1)
    a.end(); uid += 1
    body = a.done()
    assert len(body) < 0x7000, len(body)
    rom = driver([(1, e, 0x19) for e in ent], 0x300, 0xffff)
    rom[0x8000:0x8000 + len(body)] = body
    return finish(rom, 'FROG2000 GSU EDGE')


def high():
    a = G(0x8000)
    ent, uid = [], 0

    def prog():
        ent.append(a.pc())
        for q in (1, 2, 3): a(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))

    def above(reg, lab):                    # reg = $C000 + (lab + $4000): the carry of one addition stays in the register
        a.iwt(reg, 0xC000); a.iwt(6, lab); a.iwt(7, 0x4000); a(0x26, 0x57, 0x20 + reg, 0x56)
    # LOOP: the head gets hot, then the same loop runs with R13 = head + $10000
    for body, delay in (([0x21, 0x52, 0xD3, 0x91, 0x02], 0x21), ([0x21, 0x52, 0x22, 0x63, 0xD4], 0x21), ([0x02, 0xD1, 0x92, 0x24, 0x5B], 0x02)):
        prog(); a.iwt(12, 120); a.iwt(13, 'L%d' % uid); a.L('L%d' % uid)
        a(*body, 0x3C, delay); a.iwt(12, 90); above(13, 'L%d' % uid)
        a(0x3D, 0xF9, *w16(0x180), 0xD9, 0x3E, 0xF9, *w16(0x180))          # R9 counts the visits
        a(0xA0, 3, 0x20, 0x79, 0x20, 0xB0); a.rel(8, 'E%d' % uid); a(0x01)  # R0 = R9 & 3: every fourth one stops here
        a.iwt(12, 90); a(0x2D, 0x1F, body[0])                              # MOVE R15,R13; the pipe byte of the head
        a.L('E%d' % uid); a.end(); uid += 1
    # a loop closed by JMP R8 (head) 40 times, then by JMP R9 (head + $10000)
    for body in ([0x21, 0x52, 0xD3], [0x91, 0x02, 0xD3], [0x22, 0x53, 0x93]):
        prog(); a.iwt(12, 150); a.iwt(8, 'L%d' % uid); above(9, 'L%d' % uid); a.iwt(10, 40)
        a.L('L%d' % uid); a(*body, 0xEC); a.rel(9, 'X%d' % uid); a(0x01, 0xEA); a.rel(10, 'H%d' % uid)
        a(0x01, 0x99, body[0]); a.L('H%d' % uid); a(0x98, body[0]); a.L('X%d' % uid); a.end(); uid += 1
    # enter the hot head by JMP R8 with R13 = head + $10000: the block's own LOOP must leave the block
    prog(); a.iwt(8, 'L%d' % uid); a.iwt(12, 150); a.iwt(13, 'L%d' % uid); a.iwt(10, 2)
    a(0x98, 0x21); a.L('L%d' % uid); a(0x21, 0x52, 0xD3, 0x94, 0x3C, 0x21)
    a(0x52, 0xEA); a.rel(9, 'X%d' % uid); a(0x01)
    a.iwt(12, 30); above(13, 'L%d' % uid); a(0x98, 0x21)
    a.L('X%d' % uid); a.end(); uid += 1
    for k in range(16):                     # CACHE and LINK at each R15 mod 16
        prog(); a.iwt(12, 60)
        while (a.pc() + 3) % 16 != k: a(0x01)
        a.iwt(13, 'L%d' % uid); a.L('L%d' % uid); a(0x02, 0xD1, 0x21, 0x52, 0x02, 0x94, 0x3C, 0x02); a.end(); uid += 1
    body = a.done()
    assert len(body) < 0x7000, len(body)
    rom = driver([(1, e, 0x19) for e in ent], 0x100, 0x4000)
    rom[0x8000:0x8000 + len(body)] = body
    return finish(rom, 'FROG2000 GSU HIGH')


def wrap():
    """bank $41 (file $10000-$1FFFF): the program at $FE00 runs on into $0000"""
    img = bytearray(0x10000)
    org, flat = 0xFE00, bytearray()

    def lab():
        return (org + len(flat)) & 0xffff
    flat += bytes([0x3D, 0xF1, 0x02, 0x01, 0x3D, 0xF2, 0x04, 0x01, 0xFC, *w16(150)])
    flat += bytes([0xFD, *w16(lab() + 3)])
    flat += bytes([0x21, 0x52, 0xD3, 0x22, 0x63] * 14)      # a line over the 48-instruction cap
    flat += bytes([0x3C, 0xD1])
    while lab() < 0xFFDA:
        flat += b'\xD4'
    flat += bytes([0xFC, *w16(500), 0xFD, *w16(lab() + 6)])                   # head $FFE0
    while 0x8000 < lab() < 0xFFF6:
        flat += b'\xD5'
    # IWT R6 at $FFFE: its operand crosses the wrap, then a branch over three INCs
    flat += bytes([0x21, 0x52, 0xD3, 0x22, 0x53, 0xD7, 0xD8, 0xD9, 0xF6, 0x34, 0x12, 0x26, 0x51, 0x0B, 0x03, 0xD7, 0xD8, 0xD9, 0xA7, 0x81, 0x3C, 0xD1])
    flat += bytes([0x3E, 0xF1, 0x02, 0x01, 0x3E, 0xF2, 0x04, 0x01, 0x3E, 0xF3, 0x06, 0x01, 0x3E, 0xF7, 0, 0, 0x3E, 0xF6, 0x40, 0x02])
    flat += bytes([0x3E, 0xF5, 0x82, 0x04, *END])
    for i, b in enumerate(flat):
        img[(org + i) & 0xffff] = b
    # a second one below the wrap jumps up into the first one's last loop, at another instruction
    a = G(0x0200)
    a(0x3D, 0xF1, 0x02, 0x01, 0x3D, 0xF2, 0x04, 0x01); a.iwt(12, 300); a.iwt(13, 0xFFE4); a.iwt(15, 0xFFE4); a(0x01)
    b = a.done()
    img[0x200:0x200 + len(b)] = b
    return img, [(0x41, org, 0x19), (0x41, 0x0200, 0x19)]


def wrap_rom():
    img, tab = wrap()
    rom = driver(tab, 0x300, 0xffff)
    rom[0x10000:0x20000] = img
    return finish(rom, 'FROG2000 GSU WRAP')


def ramcode():
    r = G(0x4000)                           # runs at $70:4000, patched operand and opcode
    r(0x3D, 0xF1, 0x02, 0x01); r.iwt(12, 60); r.iwt(13, 'L'); r.L('L')
    r(0x21); r.L('P1'); r(0x52, 0xD3); r.L('P2'); r(0xA4, 0x05, 0x3C, 0xD1)
    r.end(range(1, 8))
    r.L('SELF')                             # patches its own loop body: STB of R12 into the operand
    r.iwt(12, 60); r.iwt(13, 'S'); r.iwt(6, 0); r.L('S')
    r(0xA7); r.L('SP'); r(0x00, 0xBC); r.iwt(6, 'SP'); r(0xBC, 0x3D, 0x36, 0x22, 0x57, 0x3C, 0x01)
    r.end(range(1, 8))
    r.L('BACK')                             # called by LJMP from ROM; returns by LJMP
    r.iwt(12, 40); r.iwt(13, 'B'); r.L('B'); r(0x21, 0x52, 0xD3, 0x3C, 0xD1)
    r.iwt(9, 'RET0'); r.iwt(0, 0x8001); r(0x3D, 0x99, 0x01)      # IWT R0,#$8001 ; LJMP (R9): bank R9, offset Sreg
    r.lab['RET0'] = 1
    ram = r.done()
    a = G(0x4000)                           # bank $40 linear: the same R15 as the RAM code, hot, other code
    a(0x3D, 0xF2, 0x04, 0x01); a.iwt(12, 60); a.iwt(13, 'L'); a.L('L')
    a(0x21, 0x53, 0xD2, 0xA4, 0x05, 0x3C, 0xD1); a.end(range(1, 8))
    lin = a.done()
    b = G(0x8000)                           # bank 1
    b(0x3D, 0xF1, 0x02, 0x01, 0x3D, 0xF2, 0x04, 0x01); b.iwt(12, 80); b.iwt(13, 'L'); b.L('L')
    b(0x21, 0x52, 0xD3, 0x3C, 0xD1); b.iwt(9, 0x0070); b.iwt(0, r.lab['BACK']); b(0x3D, 0x99, 0x01)
    code = b.done()
    pats = [(r.lab['P1'], 0x52), (r.lab['P1'], 0x62), (r.lab['P2'] + 1, 0x11), (r.lab['P1'], 0x53),
            (r.lab['P2'] + 1, 0x92), (r.lab['P1'], 0x82), (r.lab['P2'], 0xA5), (r.lab['P2'], 0xA4)]
    rom = driver([(0x70, 0x4000, 0x19), (0x40, 0x4000, 0x19), (0x70, 0x4000, 0x19), (0x70, r.lab['SELF'], 0x19),
                  (1, 0x8000, 0x19)], 0x300, 0xffff, pats)
    rom[0x1000:0x1000 + len(ram)] = ram
    rom[0x4000:0x4000 + len(lin)] = lin
    rom[0x8000:0x8000 + len(code)] = code
    return rom, code


def ram_rom():
    rom, code = ramcode()
    # the LJMP back goes to $01:8001: STOP is there, and the program of bank 1 lies higher
    prog = bytes(rom[0x8000:0x8000 + len(code)])
    rom[0x8000:0x8000 + len(code)] = bytes(len(code))
    rom[0x8000:0x8010] = bytes([0x01, 0x01, 0x01, 0x3E, 0xF1, 0x02, 0x01, 0x3E, 0xF3, 0x04, 0x01, *END, 0x01])
    d = 0x100
    fixed = bytearray(prog)
    i = fixed.index(bytes([0xFD])) + 1      # IWT R13: moved by d
    v = (fixed[i] | fixed[i + 1] << 8) + d
    fixed[i], fixed[i + 1] = w16(v)
    rom[0x8000 + d:0x8000 + d + len(fixed)] = fixed
    t = rom.index(bytes([1, 0x00, 0x80, 0x19]))
    rom[t + 1:t + 3] = bytes(w16(0x8000 + d))
    return finish(rom, 'FROG2000 GSU RAM')


def cheat(seed):
    a = G(0x8000)                           # linear bank $40 = the bytes the 65816 sees at $01:8000
    a(0x3D, 0xF1, 0x02, 0x01, 0x3D, 0xF2, 0x04, 0x01); a.iwt(3, 0); a.iwt(12, 200); a.iwt(13, 'L'); a.L('L')
    a(0x21); at = a.pc(); a(0x52 if seed == 1 else 0x82, 0xD3, 0x3C, 0xD1); a.end()
    b = a.done()
    rom = driver([(0x40, 0x8000, 0x19)], 0x300, 0xffff)
    rom[0x8000:0x8000 + len(b)] = b
    print('01%04X' % at)                    # address of the ADD R2: Pro Action Replay code = this + byte
    return finish(rom, 'FROG2000 GSU CHEAT')


def thrash(seed):
    f = Fuzz(seed)
    a, sets = G(0x8000), []
    for s in range(3):
        sets.append([])
        for p in range(5):
            sets[s].append(a.pc())
            for q in range(1, 9): a(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))
            for n in range(20):
                lab = 'L%d_%d_%d' % (s, p, n)
                a.iwt(12, f.r.randrange(80, 120)); a.iwt(13, lab); a.L(lab)
                for _ in range(f.r.randrange(8, 13)): a(*f.one())
                a(0x3C, 0xD0 + f.r.randrange(1, 9))
            a(*RPIX); a.end()
    b = a.done()
    assert len(b) < 0x8000
    rom = driver([(1, e, 0x19) for s in sets for _ in range(6) for e in s], 0x900, 0xffff)
    rom[0x8000:0x8000 + len(b)] = b
    return finish(rom, 'FROG2000 GSU THRASH')


def top():
    """taken forward branches from below $FFF0 to R15 >= $10000 (bit 16 must be set), hot, and back"""
    rom = driver([(0x41 + i, 0x8000, 0x19) for i in range(4)], 0x100, 0x2000)
    rom.extend(bytes(max(0, 0x80000 - len(rom))))
    for i, br in enumerate((5, 8, 9, 10)):                  # BRA, BNE, BEQ, BPL
        b = (1 + i) << 16
        e = G(0x8000)
        for q in (1, 2, 3): e(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))
        e.iwt(12, 200); e.iwt(2, 0x1235); e.iwt(8, 0xFFB0); e(0x98, 0x01); e = e.done()
        rom[b + 0x8000:b + 0x8000 + len(e)] = e
        a = G(0xFFB0); a.L('H'); a(0x21, 0x52, 0xD3, 0x91, 0x23, 0x61, 0x21, 0x3E, 0x51)
        a(0x21, 0x52); a.rel(br, 'T'); a(0xD4)              # taken: to $1000x
        a(0x01, 0xD5, 0x01, 0xEC); a.rel(8, 'H'); a(0x01); a.rel(5, 'Z'); a(0x01)
        while a.pc() < 0x10008: a(0x01)
        a.L('T'); a(0xD6, 0x94, 0xEC); a.rel(8, 'H'); a(0x01); a.L('Z'); a.end(range(1, 8)); c = a.done()
        rom[b + 0xFFB0:b + 0x10000] = c[:0x50]; rom[b:b + len(c) - 0x50] = c[0x50:]
    return finish(rom, 'FROG2000 GSU TOP')


def alu():
    """every ALU and memory form with full-range operands, its result stored above $8000 and each lazy flag (V, S^V, C, Z, S)
    consumed by a branch inside the same block, in hot loops; and ADD/ADC/SUB #n at the overflow edge"""
    a = G(0x8000); ent = []; u = 0
    OPS = [[0x52], [0x3D, 0x52], [0x3E, 0x5F], [0x3F, 0x57], [0x62], [0x3D, 0x62], [0x3E, 0x67], [0x3F, 0x62], [0x72], [0x3D, 0x72], [0x3E, 0x77], [0x3F, 0x77],
           [0xC2], [0x3D, 0xC2], [0x3E, 0xC7], [0x3F, 0xC7], [0x82], [0x3D, 0x82], [0x3E, 0x87], [0x3F, 0x87], [0x03], [0x04], [0x97], [0x96], [0x3D, 0x96], [0x95],
           [0x4D], [0x4F], [0x9E], [0xC0], [0x9F], [0x3D, 0x9F], [0x70], [0xEF], [0x3D, 0xEF], [0x3E, 0xEF], [0x3F, 0xEF]]

    def prog():
        ent.append(a.pc())
        for q in (1, 2, 3, 7): a(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))
        a.iwt(10, 0x9E37); a.iwt(11, 0x6A0D); a.iwt(14, 0x8100); a.iwt(8, 0x9000)

    def flags(brs, src, op, after=()):
        for i, br in enumerate(brs):
            if src == 0xB1 and not after:
                a(0x22, 0x5B); a(0xB1, 0x16, 0x4D)          # R2 += R11; R6 = SWAP R1 (FMULT operand)
                a(0xDE)                                     # INC R14: ROM buffer
            a(src, 0x19, *op); a.rel(br, 'T%d_%d' % (u, i)); a(0x01); a(0xD7); a.L('T%d_%d' % (u, i))
            a(*(after or (0x3E, 0xF9, *w16(0x9000 + 2 * i))))       # SM (high),R9
    for op in OPS:
        for grp in ((0x0F, 0x06, 0x0D), (0x09, 0x0B, 0x0E)):
            prog(); a.iwt(12, 300); a.iwt(13, 'L%d' % u); a.L('L%d' % u); a(0x21, 0x5A)
            flags(grp, 0xB1, op)
            a(0x3D, 0xF3, *w16(0x9000)); a(0x27, 0x53)      # LM R3,(high); R7 += R3
            a(0x3C, 0x21); a.end((1, 2, 3, 6, 7, 9)); u += 1
    for op in ([0x3D, 0x96], [0x96], [0x97], [0x95], [0x9E], [0xC0], [0x03], [0x04]):       # on -4..3
        prog(); a.iwt(12, 200); a.iwt(13, 'L%d' % u); a.L('L%d' % u); a(0xD8, 0xB8, 0x15, 0x3E, 0x77, 0x25, 0x3E, 0x64)
        flags((0x09, 0x0B, 0x0D), 0xB5, op, (0x27, 0x59))
        a(0x3C, 0xD8); a.end((1, 2, 3, 5, 7, 8, 9)); u += 1
    for base, op in ((0xFFF4, [0x3E, 0x57]), (0xFFF4, [0x3F, 0x57]), (0x7FF0, [0x3E, 0x57]), (0x7FF0, [0x3F, 0x57]), (0x7FF0, [0x3F, 0x5F]), (0x8000, [0x3E, 0x67]), (0x7FF8, [0x3D, 0x51])):
        prog(); a.iwt(10, base); a.iwt(12, 200); a.iwt(13, 'L%d' % u); a.L('L%d' % u)
        a(0xD8, 0xB8, 0x15, 0x3E, 0x7F, 0x25, 0x5A, 0xB5, 0x11, 0x50 + 0x0B, 0xB8, 0x16, 0x03)      # R5 = base + (R8 & 15), C = R8 & 1
        for i, br in enumerate((0x0F, 0x0E, 0x06, 0x07)):
            a(0xB8, 0x16, 0x03, 0xB5, 0x19, *op); a.rel(br, 'T%d_%d' % (u, i)); a(0x01); a(0xD7); a.L('T%d_%d' % (u, i)); a(0x27, 0x59)
        a(0x3C, 0xD8); a.end((1, 2, 3, 5, 6, 7, 8, 9)); u += 1
    for st, ld in (([0x38], [0x48]), ([0x3D, 0x38], [0x3D, 0x48]), ([0x3D, 0x38], [0x48]), ([0x38], [0x3D, 0x48])):  # from $9000 up, SBK
        prog(); a.iwt(12, 300); a.iwt(13, 'L%d' % u); a.L('L%d' % u); a(0x21, 0x5A, 0x22, 0x5B)
        a(0xB1, *st, 1, 1, 0x19, *ld, 0x29, 0x52, 0xB9, 0x90, 1, 1, 0x16, *ld, 0x27, 0x56, 0x3E, 0xA2, 0x90, 1, 1, 0x3D, 0xA3, 0x90, 0x27, 0x53, 0xD8, 0xD8, 0x3C, 0x21)     # 1, 1: the write ends first
        a.end((1, 2, 3, 6, 7, 8, 9)); u += 1
    b = a.done()
    rom = driver([(1, e, 0x19) for e in ent], 0x40, 0x4000); rom[0x8000:0x8000 + len(b)] = b
    assert len(b) < 0x7ff0
    return finish(rom, 'FROG2000 GSU ALU')


def rand(seed, budget=False):
    """hot short loops over the forms the fuzz weights low (high RAM, SBK after every address form, prefix chains across
    branches, R13 != loop head, GETC/COLOR/PLOT modes, RAMB/ROMB inside loops)"""
    r = random.Random(seed * 7919 + 5)
    R=lambda:r.randrange(0,12)
    def ea(hi=None):
        a=r.randrange(0x8000,0x10000) if (r.random()<.5 if hi is None else hi) else r.randrange(0,0x8000)
        return a&~1 if r.random()<.93 else a
    def pre():
        o=[]
        for _ in range(r.choice((0,0,1,1,2,3))):
            o.append(r.choice((0x10+r.choice([R(),14]),0xB0+r.randrange(15),0x20+r.choice([R(),14]),0x3D,0x3E,0x3F)))
        return o
    def ins():
        k=r.randrange(22)
        if k==0: return [0x3D,0xF0+r.choice([R(),14]),*w16(ea())]
        if k==1: return [0x3E,0xF0+R(),*w16(ea())]
        if k==2: return [0x3E,0xF0+R(),*w16(ea()),*([0xB0+R()]),0x90]
        if k==3: return [0x3D,0xF0+R(),*w16(ea()),0x90]
        if k==4: return [0xA0+r.choice([R(),14]),r.randrange(0x70,0x100)]
        if k==5: return [0x02]
        if k==6: return [0xA0+R(),r.randrange(256),r.choice((0xDE,0xEE)),*pre(),0xEF]
        if k==7: return [*pre(),0xDF]                       # GETC/RAMB/ROMB by prefix state
        if k==8: return [0xB0+R(),0x4E,0x4C]                # COLOR ; PLOT
        if k==9: return [0xA1,r.randrange(256),0xA2,r.randrange(256),0x4C]
        if k==10: return [0x3D,0x4C]                        # RPIX
        if k==11: return [0x20+R(),r.choice((0x10,0xB0))+r.choice([R(),14])]
        if k==12: return [*pre(),r.choice((0x9F,0x95,0x96,0x97,0x03,0x04,0x4D,0x4F,0xC0,0x70,0x9E))]
        if k==13: return [0xB0+R(),0x30+R()]
        if k==14: return [0x10+R(),0x40+R()]
        if k==15: return [*pre(),0x91+r.randrange(4)]
        if k==16: return [0x3E,0xA0+R(),r.randrange(256),0x90]
        if k==17: return [0x3D,0xA0+r.choice([R(),14]),r.randrange(256)]
        if k==18: return [*pre(),r.choice((0x50,0x60,0x70,0x80,0xC0))+r.randrange(1,15)]
        if k==19: return [*pre(),0xEF]
        if k==20: return [r.choice((0xDE,0xEE)),0xEF]
        return [*pre(),0x01]
    def prog(org):
        b=bytearray()
        for q in r.sample(range(12),6): b+=bytes([0x3D,0xF0+q,*w16(ea(False)&0x3ffe)])
        for _ in range(r.randrange(1,4)):
            b+=bytes([0xFC,*w16(r.randrange(20,120)),0xFD,*w16(org+len(b)+6)])
            for _ in range(r.randrange(2,12)):
                if r.random()<.35:
                    br=r.randrange(5,16); sk=ins(); dl=r.choice(([0x01],pre()[:1] or [0x01],[0xD0+R()],[0x3D],[0x10+R()]))
                    b+=bytes([*pre(),br,(len(sk)+len(dl))&0xff,*dl,*sk])
                else: b+=bytes(ins())
            # restore R14-safe; end: LOOP or DEC R12 ; BNE through JMP R13
            if r.random()<.7: b+=bytes([*(pre() if r.random()<.2 else []),0x3C,r.choice((0x01,0xD1,0x3D,0x11,0xB3))])
            else: b+=bytes([0xEC,0x09,0x03,0x01,0x9D,r.choice((0x01,0xD2,0x22)),0x01])
        for q in r.sample(range(12),8): b+=bytes([0x3E,0xF0+q,*w16(ea(False)&0x3ffe)])
        return bytes(b)+bytes(RPIX+END)
    progs=[];tab=[];off=0x8000
    while len(progs)<30 and off<0x1f000:
        if off&0x7fff>0x7000: off=(off|0x7fff)+1; continue
        lin=r.random()<.4
        pbr,org=(0x40+(off>>16),off&0xffff) if lin else (off>>15,0x8000+(off&0x7fff))
        b=prog(org); progs.append((off,b)); tab.append((pbr,org,r.choice(SCMR))); off+=len(b)+r.randrange(0,3000)
    rom=driver(tab,1 if budget else 0x200,0x4000)
    for o,b in progs: rom[o:o+len(b)]=b
    return finish(rom, 'FROG2000 GSU RAND')


PLOTOPT = (0, 1, 2, 3, 4, 8, 0x10, 0x12, 6)


def screen_sum(a, u, first=0x4000, words=0x490):
    """R3 = a sum over every seventh word of the screen in GSU RAM, order matters; R1 = 2 * R3"""
    a(*RPIX); a.iwt(1, first); a.iwt(3, 0); a.iwt(12, words); a.iwt(13, 'S%d' % u); a.L('S%d' % u)
    a(0x41, 0x23, 0x50, 0xB3, 0x13, 0x4D, 0x21, 0x3E, 0x5D, 0x3C, 0xD1)     # LDW (R1) ; R3 = SWAP(R3 + R0) ; R1 += 14
    a(0xB3, 0x11, 0x53)                                         # R1 = 2 * R3


def moved(a, u, code, at=0x4000):
    """copy code to GSU RAM (at) byte by byte and LJMP to it"""
    a.iwt(1, at); a.iwt(14, 'C%d' % u); a.iwt(12, len(code)); a.iwt(13, 'V%d' % u); a.L('V%d' % u)
    a(0xEF, 0xDE, 0x3D, 0x31, 0x3C, 0xD1)                       # GETB ; INC R14 ; STB (R1) ; LOOP ; INC R1


def far(a, u, loop):
    """the loop with R13 = its head + $10000, entered by JMP R10 with the loop's own delay slot, R11 times from O.  Nothing
    between the last one and STOP takes the upper half from R15 again"""
    a.iwt(10, 0xC000); a.iwt(5, 0x4000); a.iwt(6, 'L%d' % u); a(0x26, 0x55, 0x2A, 0x56, 0x2A, 0x1D)
    a.iwt(10, 'L%d' % u); a(0x9A, loop[-1]); a.L('L%d' % u); a(*loop)
    a(0x01, 0xEB); a.rel(0x09, 'E%d' % u); a(0x01); a.iwt(15, 'O%d' % u); a(0x01); a.L('E%d' % u)


def span():
    a = G(0x8000)
    ent, u = [], 0

    def prog(scmr, opt):
        ent.append((a.pc(), scmr))
        for q in (4, 7, 8, 9): a(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))
        a(0xA0, 1, 0x3F, 0xDF, 0xA0, opt, 0x3D, 0x4E)           # ROMB 1 ; CMODE
        a.iwt(11, 40); a.L('O%d' % u)

    def poly(ymask=0x7f, wmask=0x3f, colour=True):              # next x, y, width, colour
        a.iwt(5, 0x3B35); a(0x27, 0x55); a.iwt(5, 0x2D17); a(0x28, 0x55); a(0x24, 0x57)
        if colour: a(0xB8, 0x4E)                                # COLOR R8
        a(0xB7, 0x11, 0x50 + 9)                                 # R1 = R7 + R9 (all 16 bits)
        a.iwt(5, ymask); a(0xB8, 0x4D, 0x12, 0x75)              # R2 = SWAP(R8) & mask (the prefixes go to SWAP: R0; TO R2 ; AND R5)
        a.iwt(5, wmask); a(0xB4, 0x4D, 0x1C, 0x75, 0xDC)        # R12 = (SWAP(R4) & mask) + 1

    def after():                                                # R1, R12, the flags and the prefix state
        a.rel(0x09, 'z%d' % u); a(0x01); a(0xD9); a.L('z%d' % u); a.rel(0x0A, 'n%d' % u); a(0x01); a(0xD9, 0xD9); a.L('n%d' % u)
        a(0x29, 0x51, 0x29, 0x5C, 0x29, 0x52, 0x52)
        a(0xEB); a.rel(8, 'O%d' % u); a(0x01); screen_sum(a, u); a.end((3, 4, 7, 8, 9))

    def body(kind):
        if kind == 'rom':                                       # as the games write it
            a.iwt(13, 'L%d' % u); a(0x01); a.L('L%d' % u); a(0x3C, 0x4C)
        elif kind == 'high':                                    # R13 = head + $10000
            a.iwt(10, 0xC000); a.iwt(5, 0x4000); a.iwt(6, 'L%d' % u); a(0x26, 0x55); a(0x2A, 0x56); a(0x2A, 0x1D); a(0x01)
            a.L('L%d' % u); a(0x3C, 0x4C)
        elif kind == 'prefix':                                  # ALT1 before the loop: the first PLOT; and WITH R5
            a.iwt(13, 'L%d' % u); a(0x3D); a.L('L%d' % u); a(0x3C, 0x4C)
            a.iwt(12, 9); a.iwt(13, 'P%d' % u); a.L('P%d' % u); a(0x4C, 0x3C, 0x3D)
        elif kind == 'like':                                    # other loops with PLOT in the delay slot
            a.iwt(13, 'L%d' % u); a.L('L%d' % u); a(0xD2, 0x3C, 0x4C)
            a.iwt(12, 9); a.iwt(13, 'P%d' % u); a.L('P%d' % u); a(0x3C, 0x01)
            a.iwt(12, 9); a.iwt(13, 'Q%d' % u); a.L('Q%d' % u); a(0x3D, 0x3C, 0x4C)
            a.iwt(12, 9); a.iwt(13, 'R%d' % u); a.L('R%d' % u); a(0x01, 0x4C, 0x3C, 0x4C)
        elif kind == 'two':                                     # a LOOP with PLOT behind it jumps to one with NOP behind it
            a.iwt(13, 'L%d' % u); a(0xDC, 0x3C, 0x4C); a.L('L%d' % u); a(0x3C, 0x01)
    for scmr in (0x19, 0x18, 0x1B, 0x1D, 0x39, 0x3D):
        for opt in PLOTOPT if scmr in (0x19, 0x3D) else (0, 2, 3):
            prog(scmr, opt); poly(0xff if opt & 1 else 0x7f); body('rom'); after(); u += 1
    for kind in ('high', 'prefix', 'like'):
        for opt in (0, 2): prog(0x19, opt); poly(); body(kind); after(); u += 1
    prog(0x19, 0); poly(); body('two'); after(); u += 1
    prog(0x19, 0); poly(); far(a, u, [0x3C, 0x4C]); a(*RPIX); a.end((1, 2, 12)); u += 1
    for opt in (0, 2):                                          # both colour nibbles 0 in turn; short ones
        prog(0x19, opt); poly(0x3f, 7); a.iwt(5, 0xF0); a(0xB8, 0x4D, 0x75, 0x4E); body('rom'); after(); u += 1
    for cnt in (1, 0, 0x101):                                   # R12 = 1, 0 (65,536 dots), 257
        prog(0x19, 2); a.iwt(11, 2); a.L('M%d' % u); poly(); a.iwt(12, cnt); a.iwt(13, 'L%d' % u); a(0x01)
        a.L('L%d' % u); a(0x3C, 0x4C); a(0x01, 0xEB); a.rel(8, 'M%d' % u); a(0x01, 0xAB, 1); after(); u += 1
    r = G(0x4080)                                               # 4 bpp, height 128: bytes 0, 1 of row 0 of cell (0, 4)
    r(0x3C, 0x4C, 0x01, 0x01, *RPIX); r.end((1, 2, 12)); r = r.done()
    for y in (32, 33):                                          # the span reaches its own code, or the bytes behind it
        ent.append((a.pc(), 0x19)); a(0xA0, 1, 0x3F, 0xDF, 0xA0, 0, 0x3D, 0x4E)
        moved(a, u, r, 0x4080); a(0xA0, 0xFF, 0x4E); a.iwt(1, 0); a.iwt(2, y); a.iwt(12, 9); a.iwt(13, 0x4080)
        a.iwt(9, 0x70); a.iwt(0, 0x4080); a(0x3D, 0x99, 0x01); a.L('C%d' % u); a(*r); u += 1
    b = a.done(); assert len(b) < 0x7ff0
    rom = driver([(1, e, m) for e, m in ent], 0x200, 0xffff); rom[0x8000:0x8000 + len(b)] = b
    return finish(rom, 'FROG2000 GSU SPAN')


def fill():
    a = G(0x8000)
    ent, u = [], 0

    def prog(n, ramb=0):
        ent.append(a.pc())
        for q in (4, 7, 8, 9): a(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))
        a(0xA0, ramb, 0x3E, 0xDF); a.iwt(11, n); a.L('O%d' % u)

    def body(like=0, sbk=True):
        a.iwt(13, 'L%d' % u); a(0xB7)                           # FROM R7: the first STW stores R7, the others R0
        if like == 0: a.L('L%d' % u); a(0x31, 0xD1, 0x3C, 0xD1)
        if like == 1: a.L('L%d' % u); a(0xD1, 0x3C, 0xD1)
        if like == 2: a.L('L%d' % u); a(0xB1, 0x31, 0xD1, 0x3C, 0xD1)                  # stores the address
        if like == 3: a.L('L%d' % u); a(0xBC, 0x31, 0xD1, 0x3C, 0xD1)                  # ... the counter
        if like == 4: a.L('L%d' % u); a(0x3D, 0x31, 0xD1, 0x3C, 0xD1)                  # bytes
        if like == 5: a.L('L%d' % u); a(0x31, 0xD2, 0x3C, 0xD1)
        if sbk: a(0xB9, 0x90)                                   # SBK R9: to the last address
        a.rel(0x09, 'z%d' % u); a(0x01); a(0xD9); a.L('z%d' % u); a.rel(0x0A, 'n%d' % u); a(0x01); a(0xD9, 0xD9); a.L('n%d' % u)
        a(0x29, 0x51, 0x29, 0x5C, 0xEB); a.rel(8, 'O%d' % u); a(0x01)
        screen_sum(a, u, 0, 0x490); a.end((3, 4, 7, 8, 9)); a(0xA0, 0, 0x3E, 0xDF)

    def args(odd, mask=0x1ff):                                  # next R1, R12, R0
        a.iwt(5, 0x3B36); a(0x27, 0x55); a.iwt(5, 0x2D17); a(0x28, 0x55); a.iwt(5, mask); a(0xB8, 0x1C, 0x75, 0xDC)
        a(0xB7, 0x11, 0x3F, 0x71)                               # R1 = R7 & ~1
        if odd: a(0xD1)
        a(0xB8, 0x4D)                                           # R0 = SWAP R8
    for odd in (1, 0):
        for like in range(6): prog(30); args(odd); body(like); u += 1
    prog(30); args(1); far(a, u, [0x31, 0xD1, 0x3C, 0xD1]); a.end((1, 12)); u += 1
    for bank in (0, 1):                                         # over $FFFF, both banks; long
        prog(6, bank); args(1, 0xfff); a.iwt(5, 0xF001); a(0x21, 0x3D, 0xC5); body(); u += 1
    for cnt in (1, 0, 0x7fff, 0x8001):                          # 0: twice around the bank
        prog(1); args(1); a.iwt(12, cnt); body(); u += 1
    r = G(0x5000); r.iwt(13, 0x5004); r(0xD1); assert r.pc() == 0x5004
    r(0x31, 0xD1, 0x3C, 0xD1, 0x01); r.end((1, 12)); r = r.done()
    for at in (0x4FF1, 0x4801):                                 # the fill reaches its own code, or stops before
        ent.append(a.pc()); a(0xA0, 1, 0x3F, 0xDF); moved(a, u, r, 0x5000); a.iwt(1, at); a.iwt(12, 40)
        a.iwt(9, 0x70); a.iwt(0, 0x5000); a(0x3D, 0x99, 0x01); a.L('C%d' % u); a(*r); u += 1
    b = a.done(); assert len(b) < 0x7ff0
    rom = driver([(1, e, 0x19) for e in ent], 0x200, 0xffff); rom[0x8000:0x8000 + len(b)] = b
    return finish(rom, 'FROG2000 GSU FILL')


def memo():
    a = G(0x8000)
    ent, base, u = [], [], 0
    seq = [(0x19, 0x10, 0), (0x19, 0x18, 0), (0x18, 0x18, 0), (0x1B, 0x18, 0), (0x19, 0x18, 0), (0x1D, 0x18, 0), (0x39, 0x18, 0), (0x39, 0x18, 0x10),
           (0x39, 0x18, 0), (0x3D, 0x10, 0), (0x19, 0x10, 0x10), (0x19, 0x10, 0), (0x1D, 0x10, 0), (0x1D, 0x14, 2), (0x19, 0x7F, 0), (0x19, 0x10, 0)]
    for scmr, scbr, opt in (x for x in seq for _ in range(2)):  # each twice: a state load falls between equal ones too
        ent.append((a.pc(), scmr)); base.append(scbr)
        for q in (7, 8): a(0x3D, 0xF0 + q, *w16(0x100 + 2 * q))
        for opt2 in (opt, opt ^ 0x10, opt):                     # object mode is another height
            if u & 1: a(0xA0, opt2, 0x3D, 0x4E)                 # every other program plots before its CMODE
            for _ in range(3):
                a.iwt(5, 0x3B35); a(0x27, 0x55, 0xD8); a(0xB7, 0x4E, 0xB7, 0x11, 0x4D); a.iwt(5, 0x7f); a(0xB7, 0x12, 0x75)
                a.iwt(12, 25); a.iwt(13, 'L%d' % u); a(0x01); a.L('L%d' % u); a(0x3C, 0x4C, 0x01); u += 1
                a.iwt(12, 9); a.iwt(13, 'L%d' % u); a.L('L%d' % u); a(0x3D, 0x4C, 0x29, 0x50, 0xE1, 0x3C, 0xE1); u += 1   # RPIX
            a(0xA0, opt2, 0x3D, 0x4E)
        screen_sum(a, u, 0x4000, 0x6D0); a.end((3, 7, 8, 9)); u += 1
        if u % 2 != len(ent) % 2: u += 1
    b = a.done(); assert len(b) < 0x7ff0
    rom = driver([(1, e, m) for e, m in ent], 0x200, 0xffff, (), base); rom[0x8000:0x8000 + len(b)] = b
    return finish(rom, 'FROG2000 GSU MEMO')


if __name__ == '__main__':
    p = argparse.ArgumentParser()
    p.add_argument('kind', choices=('fuzz', 'budget', 'edge', 'high', 'wrap', 'ramcode', 'cheat', 'thrash', 'top', 'alu', 'rand', 'span', 'fill', 'memo'))
    p.add_argument('out'); p.add_argument('--seed', type=int, default=1)
    o = p.parse_args()
    rom = {'fuzz': lambda: fuzz(o.seed, 0), 'budget': lambda: fuzz(o.seed, 1), 'edge': edge, 'high': high, 'wrap': wrap_rom, 'ramcode': ram_rom, 'cheat': lambda: cheat(o.seed), 'thrash': lambda: thrash(o.seed), 'top': top, 'alu': alu, 'span': span, 'fill': fill, 'memo': memo, 'rand': lambda: rand(o.seed)}[o.kind]()
    open(o.out, 'wb').write(rom)

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""spcfuzz.py OUT.sfc SEED [--variant N]

Verifier's targeted ROM for the SPC700 catch-up (patch 0007,
-DSPC_CATCHUP).  32 KiB LoROM, no copyrighted content.

The 65816 uploads an SPC700 program through the IPL protocol, then runs a
seeded random straight-line sequence (looped forever) of operations on the
ports, interleaved with delays of random length:
  - 8-bit and 16-bit port writes ($2140-$2143; S9xSetWord = two port
    writes) and reads (folded into a checksum shown as the backdrop colour),
  - bounded port polling loops (many port reads in a row),
  - general DMA A->B to a port (modes 0, 1, 3, 4: 1, 2, 4 registers) and
    B->A from a port (port reads through DMA),
  - HDMA channel 1 to a port switched on / off (port writes from the HBlank
    processing, between instructions),
  - WAI on an H-IRQ or a V-IRQ, and a RAM polling loop waiting for the NMI
    (Snes9x's CPU idle-loop shutdown: the idle-loop sync point),
  - register width changes (8/16-bit A and X) around the accesses.
The SPC700 program enables its three timers (reads of $FD-$FF and the
HBlank-end timer update), polls port 0, and on each new value adds a timer
counter to it, echoes to ports 1-3 and runs a data-dependent delay loop.
Variants: 0 plain; 1: on the value $5A in port 0 (written once, after pass
40) it executes SLEEP (re-executed on every wake-up: every later port
access stops the SPC700 again, the replay's binary-search path); 2: STOP
instead (Settings.APUEnabled cleared; later port reads take the rand()
path); 3: like 0 but the SPC700 poll loop is a tight port-0 loop only (idle
detection on every wait); 4: like 3, plus HDMA on channels 2-7 to the
window registers $2126-$2129 on every line (long gaps between two lockstep
targets at HBlank start, where an SPC700 stop exactly at a target makes the
replay's stop target matter: kills the bsearch_gt mutant if a tie occurs);
5: like 3, but an H-IRQ fires on every line (I clear throughout, no WAI
ops) and both interrupt vectors enter their handler through JML [dp], so
the interrupt entry plus that instruction is a gap of more than one SPC700
branch (84 master cycles) between two lockstep targets.
"""
import random
import sys


class Asm:
    def __init__(self, org):
        self.org = org
        self.b = bytearray()
        self.labels = {}
        self.fix = []
        self.n = 0

    def e(self, *x):
        for v in x:
            self.b.append(v & 0xff)

    def w(self, x):
        self.e(x, x >> 8)

    def here(self):
        return self.org + len(self.b)

    def lab(self, n):
        self.labels[n] = self.here()

    def new(self, p='L'):
        self.n += 1
        return '%s%d' % (p, self.n)

    def rel(self, op, n):
        self.e(op, 0)
        self.fix.append((len(self.b) - 1, n, 'rel'))

    def rel2(self, ops, n):   # SPC700 DBNZ Y / CBNE etc: opcode(s) then rel
        self.e(*ops)
        self.e(0)
        self.fix.append((len(self.b) - 1, n, 'rel'))

    def absf(self, op, n):
        self.e(op, 0, 0)
        self.fix.append((len(self.b) - 2, n, 'abs'))

    def done(self):
        for pos, n, k in self.fix:
            a = self.labels[n]
            if k == 'abs':
                self.b[pos] = a & 0xff
                self.b[pos + 1] = (a >> 8) & 0xff
            else:
                d = a - (self.org + pos + 1)
                assert -128 <= d < 128, (n, d)
                self.b[pos] = d & 0xff
        return self.b


SLEEPVAL = 0x5A


def spc_program(v):
    s = Asm(0x0200)
    s.e(0x8F, 0x1D, 0xFA)          # MOV $FA,#$1D  timer0 target
    s.e(0x8F, 0x07, 0xFB)          # MOV $FB,#$07  timer1 target
    s.e(0x8F, 0x31, 0xFC)          # MOV $FC,#$31  timer2 target
    s.e(0x8F, 0x07, 0xF1)          # MOV $F1,#$07  timers on, ports kept
    s.e(0x8F, 0x00, 0x00)          # MOV $00,#0
    s.e(0xCD, 0x00)                # MOV X,#0
    s.lab('loop')
    s.e(0xE4, 0xF4)                # MOV A,$F4
    s.e(0x64, 0x00)                # CMP A,$00
    s.rel(0xF0, 'loop' if v in (3, 4, 5) else 'idle')   # BEQ
    s.e(0xC4, 0x00)                # MOV $00,A
    if v in (1, 2):
        s.e(0x68, SLEEPVAL)        # CMP A,#$5A
        s.rel(0xD0, 'work')        # BNE work
        s.e(0xEF if v == 1 else 0xFF)   # SLEEP / STOP
    s.lab('work')
    s.e(0x60)                      # CLRC
    s.e(0x84, 0xFD)                # ADC A,$FD
    s.e(0xC4, 0xF5)                # MOV $F5,A
    s.e(0x3D)                      # INC X
    s.e(0xD8, 0xF6)                # MOV $F6,X
    s.e(0x28, 0x1F)                # AND A,#$1F
    s.e(0xFD)                      # MOV Y,A
    s.e(0xFC)                      # INC Y
    s.lab('dly')
    s.rel2((0xFE,), 'dly')         # DBNZ Y,dly
    s.e(0xE4, 0xFE)                # MOV A,$FE
    s.e(0x84, 0xF5)                # ADC A,$F5   (input port 1)
    s.e(0xC4, 0xF7)                # MOV $F7,A
    s.rel(0x2F, 'loop')            # BRA loop
    s.lab('idle')
    s.e(0xE4, 0xFF)                # MOV A,$FF
    s.rel(0xF0, 'loop')            # BEQ loop
    s.e(0x84, 0x01)                # ADC A,$01
    s.e(0xC4, 0x01)                # MOV $01,A
    s.e(0xC4, 0xF7)                # MOV $F7,A
    s.rel(0x2F, 'loop')            # BRA loop
    return bytes(s.done())


def build(seed, v):
    R = random.Random(seed * 16 + v)
    a = Asm(0x8000)
    e, w = a.e, a.w
    spc = spc_program(v)
    if (len(spc) + 1) & 0xff == 0:
        spc += b'\x00'
    kick = (len(spc) + 1) & 0xff

    a.lab('reset')
    e(0x78, 0x18, 0xFB)            # SEI; CLC; XCE
    e(0xC2, 0x10, 0xE2, 0x20)      # REP #$10; SEP #$20
    e(0xA2); w(0x1FFF); e(0x9A)    # LDX #$1FFF; TXS
    e(0xA9, 0x00, 0x48, 0xAB)      # PLB = 0
    e(0xC2, 0x20, 0xA9); w(0x0000); e(0x5B)   # REP #$20; LDA #0; TCD
    e(0xE2, 0x20)
    e(0x9C); w(0x4200)             # STZ $4200
    e(0x9C); w(0x420C)             # STZ $420C
    e(0x64, 0x10, 0x64, 0x11, 0x64, 0x12, 0x64, 0x13)   # STZ $10..$13
    e(0xA9, 0x80, 0x8D); w(0x2100) # forced blank during the upload
    # IPL upload of the SPC700 program to $0200
    e(0xC2, 0x20, 0xA9); w(0xBBAA)  # REP #$20; LDA #$BBAA
    a.lab('ipl0')
    e(0xCD); w(0x2140)             # CMP $2140
    a.rel(0xD0, 'ipl0')
    e(0xE2, 0x20)
    e(0xA2); w(0x0200); e(0x8E); w(0x2142)   # LDX #$200; STX $2142
    e(0xA9, 0x01, 0x8D); w(0x2141)
    e(0xA9, 0xCC, 0x8D); w(0x2140)
    a.lab('ipl1')
    e(0xCD); w(0x2140)
    a.rel(0xD0, 'ipl1')
    e(0xA2); w(0x0000)             # LDX #0
    a.lab('ipl2')
    a.absf(0xBD, 'spcprog')        # LDA spcprog,X
    e(0x8D); w(0x2141)
    e(0x8A, 0x8D); w(0x2140)       # TXA; STA $2140
    a.lab('ipl3')
    e(0xCD); w(0x2140)
    a.rel(0xD0, 'ipl3')
    e(0xE8, 0xE0); w(len(spc))     # INX; CPX #len
    a.rel(0xD0, 'ipl2')
    e(0xA2); w(0x0200); e(0x8E); w(0x2142)
    e(0x9C); w(0x2141)             # STZ $2141 (execute)
    e(0xA9, kick, 0x8D); w(0x2140)
    a.lab('ipl4')
    e(0xCD); w(0x2140)
    a.rel(0xD0, 'ipl4')
    # display on: the backdrop (CGRAM colour 0) shows the checksum
    e(0xA9, 0x0F, 0x8D); w(0x2100)
    e(0xA9, 0x80, 0x8D); w(0x4200) # NMI on
    if v == 4:   # HDMA channels 2-7, mode 4 (4 registers) to $2126-$2129
        for ch in range(2, 8):
            e(0xA9, 0x04, 0x8D); w(0x4300 + 16 * ch)
            e(0xA9, 0x26, 0x8D); w(0x4301 + 16 * ch)
            e(0xA2); a.fix.append((len(a.b), 'hdmawin', 'abs')); w(0); e(0x8E); w(0x4302 + 16 * ch)
            e(0x9C); w(0x4304 + 16 * ch)
        e(0xA9, 0xFC, 0x8D); w(0x420C)
    if v == 5:   # JML [$20] / [$24] targets, H-IRQ every line, CLI
        e(0xA2); a.fix.append((len(a.b), 'irq', 'abs')); w(0); e(0x86, 0x20, 0x64, 0x22)   # STX $20; STZ $22
        e(0xA2); a.fix.append((len(a.b), 'nmi', 'abs')); w(0); e(0x86, 0x24, 0x64, 0x26)
        e(0xA2); w(R.randrange(0, 340)); e(0x8E); w(0x4207)
        e(0xA9, 0x90, 0x8D); w(0x4200)
        e(0x58)
    a.lab('main')

    def fold():   # A (8-bit) into the checksum $10/$11
        e(0x18, 0x65, 0x10, 0x85, 0x10)   # CLC; ADC $10; STA $10
        e(0x45, 0x11, 0x2A, 0x85, 0x11)   # EOR $11; ROL A; STA $11

    def val0():
        x = R.randrange(256)
        return x if x != SLEEPVAL else x ^ 1

    def delay():
        n = R.choice([R.randrange(1, 8), R.randrange(1, 64), R.randrange(1, 600)])
        e(0xA0); w(n)              # LDY #n
        l = a.new()
        a.lab(l)
        e(0x88)                    # DEY
        a.rel(0xD0, l)

    def op():
        k = R.randrange(4)
        c = R.randrange(100)
        if c < 18:                 # 8-bit write
            e(0xA9, val0() if k == 0 else R.randrange(256), 0x8D); w(0x2140 + k)
        elif c < 26:               # 16-bit write (two ports)
            k = R.randrange(3)
            x = R.randrange(65536)
            if k == 0 and (x & 0xff) == SLEEPVAL:
                x ^= 1
            e(0xC2, 0x20, 0xA9); w(x); e(0x8D); w(0x2140 + k); e(0xE2, 0x20)
        elif c < 44:               # 8-bit read
            e(0xAD); w(0x2140 + k)
            fold()
        elif c < 50:               # 16-bit read
            k = R.randrange(3)
            e(0xC2, 0x20, 0xAD); w(0x2140 + k); e(0xE2, 0x20)
            fold()
            e(0xEB)                # XBA
            fold()
        elif c < 56:               # bounded poll on a port
            n = R.randrange(2, 300)
            l, o = a.new(), a.new()
            e(0xA2); w(n)
            a.lab(l)
            e(0xAD); w(0x2140 + R.randrange(4))
            e(0xC9, R.randrange(256))
            a.rel(0xF0, o)
            e(0xCA)
            a.rel(0xD0, l)
            a.lab(o)
            e(0xAD); w(0x2140 + k)
            fold()
        elif c < 64:               # DMA A->B to a port
            mode = R.choice([0, 1, 3, 4])
            if mode in (1,):
                k = R.randrange(3)
            elif mode in (3, 4):
                k = 0
            e(0xA9, mode, 0x8D); w(0x4300)
            e(0xA9, 0x40 + k, 0x8D); w(0x4301)
            e(0xA2); a.fix.append((len(a.b), 'dmasrc', 'abs')); w(0); e(0x8E); w(0x4302)
            e(0x9C); w(0x4304)
            e(0xA2); w(R.randrange(1, 40)); e(0x8E); w(0x4305)
            e(0xA9, 0x01, 0x8D); w(0x420B)
        elif c < 68:               # DMA B->A from a port to WRAM $7E:1000
            mode = R.choice([0, 1])
            if mode == 1:
                k = R.randrange(3)
            e(0xA9, 0x80 | mode, 0x8D); w(0x4300)
            e(0xA9, 0x40 + k, 0x8D); w(0x4301)
            e(0xA2); w(0x1000); e(0x8E); w(0x4302)
            e(0xA9, 0x7E, 0x8D); w(0x4304)
            e(0xA2); w(R.randrange(1, 9)); e(0x8E); w(0x4305)
            e(0xA9, 0x01, 0x8D); w(0x420B)
            e(0xAD); w(0x1000)
            fold()
        elif c < 72:               # HDMA channel 1 to a port on / off
            if R.randrange(2):
                e(0x9C); w(0x4310)
                e(0xA9, 0x40 + k, 0x8D); w(0x4311)
                e(0xA2); a.fix.append((len(a.b), 'hdmatab', 'abs')); w(0); e(0x8E); w(0x4312)
                e(0x9C); w(0x4314)
                e(0xA9, 0x02 | (0xFC if v == 4 else 0), 0x8D); w(0x420C)
            else:
                if v == 4:
                    e(0xA9, 0xFC, 0x8D); w(0x420C)
                else:
                    e(0x9C); w(0x420C)
        elif c < 79 and v == 5:
            delay()
        elif c < 76:               # WAI on an H-IRQ
            e(0xA2); w(R.randrange(0, 340)); e(0x8E); w(0x4207)
            e(0xAD); w(0x4211)
            e(0xA9, 0x90, 0x8D); w(0x4200)
            e(0x58, 0xCB, 0x78)    # CLI; WAI; SEI
            e(0xA9, 0x80, 0x8D); w(0x4200)
            e(0xAD); w(0x4211)
        elif c < 79:               # WAI on a V-IRQ
            e(0xA2); w(R.randrange(0, 224)); e(0x8E); w(0x4209)
            e(0xAD); w(0x4211)
            e(0xA9, 0xA0, 0x8D); w(0x4200)
            e(0x58, 0xCB, 0x78)
            e(0xA9, 0x80, 0x8D); w(0x4200)
            e(0xAD); w(0x4211)
        elif c < 81:               # RAM poll until the next NMI (CPU idle loop)
            l = a.new()
            e(0xA5, 0x12)          # LDA $12
            a.lab(l)
            e(0xC5, 0x12)          # CMP $12
            a.rel(0xF0, l)
        elif c < 85:               # 16-bit index / accumulator mode churn
            e(0xC2, 0x30, 0xA9); w(R.randrange(65536)); e(0x8D); w(0x0100)
            e(0xE2, 0x30, 0xC2, 0x10)   # SEP #$30; REP #$10
        else:
            delay()

    for i in range(R.randrange(220, 360)):
        op()
        if R.randrange(3) == 0:
            delay()
    # pass counter; variants 1 and 2: port 0 = $5A once, at pass 40
    e(0xE6, 0x13)                  # INC $13
    if v in (1, 2):
        e(0xA5, 0x13, 0xC9, 40)    # LDA $13; CMP #40
        a.rel(0xD0, 'nosleep')
        e(0xA9, SLEEPVAL, 0x8D); w(0x2140)
        a.lab('nosleep')
    a.absf(0x4C, 'main')

    a.lab('nmi')                   # width-agnostic: 8-bit ops keep B
    e(0x08, 0xE2, 0x20, 0x48)      # PHP; SEP #$20; PHA
    e(0xAD); w(0x4210)
    e(0x9C); w(0x2121)
    e(0xA5, 0x10, 0x8D); w(0x2122)
    e(0xA5, 0x11, 0x29, 0x7F, 0x8D); w(0x2122)
    e(0xE6, 0x12)                  # INC $12
    e(0x68, 0x28, 0x40)            # PLA; PLP; RTI
    a.lab('irq')
    e(0x08, 0xE2, 0x20, 0x48)
    e(0xAD); w(0x4211)
    e(0x68, 0x28, 0x40)
    a.lab('rti')
    e(0x40)
    a.lab('irqj')
    e(0xDC, 0x20, 0x00)            # JML [$0020]
    a.lab('nmij')
    e(0xDC, 0x24, 0x00)            # JML [$0024]
    a.lab('spcprog')
    a.b.extend(spc)
    a.lab('dmasrc')
    for i in range(64):
        x = R.randrange(256)
        a.b.append(x if x != SLEEPVAL else x ^ 1)
    a.lab('hdmatab')
    for i in range(40):
        x = R.randrange(256)
        a.b.extend((R.randrange(1, 8), x if x != SLEEPVAL else x ^ 1))
    a.b.append(0)
    a.lab('hdmawin')   # 127 lines x 4 bytes, twice (254 lines)
    for i in range(2):
        a.b.append(127)
        a.b.extend(bytes((0x10, 0x20, 0x30, 0x40)))
    a.b.append(0)
    b = a.done()
    assert len(b) < 0x7FC0, len(b)
    rom = bytearray(b'\xea' * 0x8000)
    rom[0:len(b)] = b
    rom[0x7fc0:0x7fd5] = b'SPC CATCHUP FUZZ TEST'
    rom[0x7fd5:0x7fe0] = bytes((0x20, 0x00, 0x08, 0x00, 0x01, 0x33, 0x00, 0xff, 0xff, 0x00, 0x00))
    r = a.labels['rti']
    for off in range(0x7fe4, 0x7ffc, 2):
        rom[off], rom[off + 1] = r & 0xff, r >> 8
    for off, n in ((0x7fea, 'nmij' if v == 5 else 'nmi'), (0x7fee, 'irqj' if v == 5 else 'irq')):
        rom[off], rom[off + 1] = a.labels[n] & 0xff, a.labels[n] >> 8
    x = a.labels['reset']
    rom[0x7ffc], rom[0x7ffd] = x & 0xff, x >> 8
    c = sum(rom) & 0xffff
    rom[0x7fde], rom[0x7fdf] = c & 0xff, c >> 8
    rom[0x7fdc], rom[0x7fdd] = (c ^ 0xffff) & 0xff, (c ^ 0xffff) >> 8
    return rom


def main(argv):
    v = 0
    if '--variant' in argv:
        i = argv.index('--variant')
        v = int(argv[i + 1], 0)
        del argv[i:i + 2]
    if len(argv) != 2:
        sys.stderr.write(__doc__)
        return 2
    open(argv[0], 'wb').write(build(int(argv[1], 0), v))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

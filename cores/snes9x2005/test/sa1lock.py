#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sa1lock.py OUT.sfc [--variant N]

Writes a 256 KiB SA-1 test program for the 65816 lockstep (test/lockstep.sh
with -DCPU_TRACE builds): no SA-1 test ROM exists among the gate ROMs, and
the generated main-CPU loop (patch 0004) has SA-1-only paths:
  - the SA-1 main loops (S9xMainLoop_SA1_*): S9xSA1MainLoop() after every
    main-CPU instruction while SA1.Executing;
  - the "SA-1 WaitByte" write bookkeeping (getset.c S9xSetByte/S9xSetWord:
    a write to SA1.WaitByteAddress1/2 restarts a shut-down SA-1), which
    Snes9x only arms for a list of games by header id.  This ROM claims the
    id "ARWE" (Super Mario RPG (U): WaitAddress C0:816F, WaitByteAddress1 =
    I-RAM $3000), so both SA-1 speed hacks are live;
  - SA-1 -> SNES IRQs raised while the SA-1 runs between two main-CPU
    instructions, SNES -> SA-1 IRQs, WAI and the main-CPU RAM-poll shutdown
    with the SA-1 running, BW-RAM through the fast ($40:xxxx) and slow
    ($6000 window) paths, the SA-1 arithmetic unit, MVN out of I-RAM,
    decimal arithmetic on both CPUs.
The main CPU and the SA-1 hand a counter back and forth through I-RAM; the
backdrop colour follows the counters, so the video hash tracks progress.
--variant changes loop lengths and which iterations take the IRQ / WAI /
poll paths (different interleavings).  No ROM goes into the repository.
"""
import sys


class Asm:
    """Tiny 65816 assembler: one 32 KiB LoROM bank at $8000, labels, fixups."""

    def __init__(self, base=0x8000):
        self.base = base
        self.b = bytearray()
        self.labels = {}
        self.fix = []

    def pc(self):
        return self.base + len(self.b)

    def org(self, addr):
        assert addr >= self.pc(), (hex(addr), hex(self.pc()))
        self.b += b'\xea' * (addr - self.pc())     # NOP padding

    def e(self, *xs):
        for x in xs:
            self.b.append(x & 0xff)
        return self

    def w(self, v):
        return self.e(v, v >> 8)

    def l(self, v):
        return self.e(v, v >> 8, v >> 16)

    def lab(self, n):
        assert n not in self.labels, n
        self.labels[n] = self.pc()

    def rel(self, op, n):
        self.e(op)
        self.fix.append((len(self.b), n, 'rel'))
        self.e(0)

    def absl(self, op, n):          # 16-bit address of a label (same bank)
        self.e(op)
        self.fix.append((len(self.b), n, 'abs'))
        self.w(0)

    def lo(self, op, n):            # LDA #<label
        self.e(op)
        self.fix.append((len(self.b), n, 'lo'))
        self.e(0)

    def hi(self, op, n):            # LDA #>label
        self.e(op)
        self.fix.append((len(self.b), n, 'hi'))
        self.e(0)

    def resolve(self, ext=None):
        labels = dict(ext or {})
        labels.update(self.labels)
        for off, n, k in self.fix:
            t = labels[n]
            if k == 'rel':
                d = t - (self.base + off + 1)
                assert -128 <= d <= 127, (n, d)
                self.b[off] = d & 0xff
            elif k == 'abs':
                self.b[off] = t & 0xff
                self.b[off + 1] = (t >> 8) & 0xff
            elif k == 'lo':
                self.b[off] = t & 0xff
            else:
                self.b[off] = (t >> 8) & 0xff
        assert len(self.b) <= 0x8000


def build(variant):
    v = variant
    # ------------------------------------------------------------ main CPU
    m = Asm()
    m.lab('reset')
    m.e(0x78, 0x18, 0xfb)                 # SEI; CLC; XCE
    m.e(0xc2, 0x38)                       # REP #$38
    m.e(0xa2).w(0x1fff).e(0x9a)           # LDX #$1FFF; TXS
    m.e(0xa9).w(0x0000).e(0x5b)           # LDA #0; TCD
    m.e(0xf4).w(0x0000).e(0xab, 0xab)     # PEA 0; PLB; PLB
    m.e(0xe2, 0x20)                       # SEP #$20 (A 8-bit, X/Y 16-bit)
    m.e(0x9c).w(0x2100)                   # STZ $2100
    for reg, lab in ((0x2203, 'sa1_reset'), (0x2205, 'sa1_nmi'), (0x2207, 'sa1_irq')):
        m.lo(0xa9, lab); m.e(0x8d).w(reg)
        m.hi(0xa9, lab); m.e(0x8d).w(reg + 1)
    m.e(0xa9, 0x80, 0x8d).w(0x2201)       # SIE: SA-1 -> SNES IRQ enabled
    for a in (0x3000, 0x3002, 0x3004, 0x3006):
        m.e(0x9c).w(a)                    # STZ I-RAM
    m.e(0x64, 0x10, 0x64, 0x12, 0x64, 0x14, 0x64, 0x16)   # STZ dp counters
    m.e(0xa9, 0x00, 0x8d).w(0x2200)       # release the SA-1 (S9xSA1Reset)
    m.e(0xa9, 0x81, 0x8d).w(0x4200)       # NMI + auto joypad
    m.e(0xa9, 0x0f, 0x8d).w(0x2100)       # display on
    m.e(0x58)                             # CLI
    m.lab('main_loop')
    m.e(0xe6, 0x10)                       # INC $10
    m.e(0xa5, 0x10, 0x8d).w(0x3000)       # LDA $10; STA $3000  (SA-1 WaitByte)
    m.lab('poll_ack')
    m.e(0xad).w(0x3002)                   # LDA $3002
    m.e(0xc5, 0x10)                       # CMP $10
    m.rel(0xd0, 'poll_ack')               # BNE
    # results: BW-RAM through bank $40 (Map pointer) and the $6000 window (MAP_BWRAM)
    m.e(0xc2, 0x20)                       # REP #$20
    m.e(0xaf).l(0x400020)                 # LDA $400020
    m.e(0x18, 0x6d).w(0x6022)             # CLC; ADC $6022
    m.e(0x8f).l(0x7e0200)                 # STA $7E0200
    m.e(0x8d).w(0x6024)                   # STA $6024 (slow write)
    m.e(0x8f).l(0x400026)                 # STA $400026 (fast write, word)
    m.e(0xe2, 0x20)                       # SEP #$20
    # SA-1 arithmetic: multiply $10 * (0x37 + v)
    m.e(0x9c).w(0x2250)                   # STZ $2250 (multiply)
    m.e(0xa5, 0x10, 0x8d).w(0x2251)
    m.e(0x9c).w(0x2252)
    m.e(0xa9, 0x37 + v, 0x8d).w(0x2253)
    m.e(0x9c).w(0x2254)
    m.e(0xc2, 0x20, 0xad).w(0x2306)       # REP #$20; LDA $2306
    m.e(0x8f).l(0x7e0202)
    m.e(0xe2, 0x20)
    # SNES -> SA-1 IRQ on some iterations
    m.e(0xa5, 0x10, 0x29, 0x03, 0xc9, v & 3)
    m.rel(0xd0, 'no_sirq')
    m.e(0xa9, 0x80, 0x8d).w(0x2200)       # LDA #$80; STA $2200
    m.lab('no_sirq')
    # WAI for an NMI / IRQ on some iterations (SA-1 still running)
    m.e(0xa5, 0x10, 0x29, 0x0f, 0xc9, (5 * v) & 15)
    m.rel(0xd0, 'no_wai')
    m.e(0xcb)                             # WAI
    m.lab('no_wai')
    # RAM poll on the NMI frame counter (main-CPU shutdown hack) on some iterations
    m.e(0xa5, 0x10, 0x29, 0x07, 0xc9, (3 + v) & 7)
    m.rel(0xd0, 'no_poll')
    m.e(0xa5, 0x12)                       # LDA $12
    m.lab('poll_frame')
    m.e(0xc5, 0x12)                       # CMP $12   (RAM read: WaitAddress)
    m.rel(0xf0, 'poll_frame')             # BEQ       (taken -> CPUShutdown)
    m.lab('no_poll')
    # MVN 16 bytes I-RAM $3100 -> WRAM $7E:0300 (16-bit A/X/Y)
    m.e(0xc2, 0x30)
    m.e(0xa9).w(0x000f).e(0xa2).w(0x3100).e(0xa0).w(0x0300)
    m.e(0x54, 0x7e, 0x00)                 # MVN $00 -> $7E (dest, src)
    m.e(0xf4).w(0x0000).e(0xab, 0xab)     # PEA 0; PLB; PLB
    m.e(0xe2, 0x20)
    # decimal on the main CPU, from the SA-1's decimal result
    m.e(0xf8, 0xad).w(0x3004)             # SED; LDA $3004
    m.e(0x18, 0x69, 0x27)                 # CLC; ADC #$27
    m.e(0x8d).w(0x3006)                   # STA $3006
    m.e(0xd8)                             # CLD
    # a busy stretch of WRAM work whose length depends on the counter
    m.e(0xc2, 0x20, 0xa5, 0x10, 0x29).w(0x0007)   # REP #$20; LDA $10; AND #$0007
    m.e(0x0a, 0x0a, 0xaa, 0xe2, 0x20)     # ASL; ASL; TAX; SEP #$20
    m.lab('busy')
    m.e(0xbf).l(0x7e0300)                 # LDA $7E0300,X
    m.e(0x4a, 0x9d).w(0x0400)             # LSR; STA $0400,X
    m.e(0xca)                             # DEX
    m.rel(0x10, 'busy')                   # BPL
    m.absl(0x4c, 'main_loop')             # JMP main_loop

    m.org(0x9000)
    m.lab('nmi')
    m.e(0x08, 0xc2, 0x30, 0x48, 0xda, 0xe2, 0x20)   # PHP; REP #$30; PHA; PHX; SEP #$20
    m.e(0xad).w(0x4210)                   # LDA $4210 (ack)
    m.e(0xe6, 0x12)                       # INC $12
    m.e(0x9c).w(0x2121)                   # STZ $2121
    m.e(0xa5, 0x10, 0x8d).w(0x2122)       # LDA $10; STA $2122
    m.e(0xad).w(0x3004).e(0x29, 0x7f, 0x8d).w(0x2122)
    m.e(0xc2, 0x30, 0xfa, 0x68, 0x28, 0x40)         # REP #$30; PLX; PLA; PLP; RTI
    m.org(0x9100)
    m.lab('irq')
    m.e(0x08, 0xe2, 0x20, 0x48)           # PHP; SEP #$20; PHA
    m.e(0xad).w(0x2300)                   # LDA $2300 (SFR)
    m.e(0x85, 0x14)                       # STA $14
    m.e(0xa9, 0x80, 0x8d).w(0x2202)       # clear the SA-1 -> SNES IRQ
    m.e(0xe6, 0x16)                       # INC $16
    m.e(0x68, 0x28, 0x40)                 # PLA; PLP; RTI
    m.org(0x9200)
    m.lab('brk')
    m.e(0x40)

    # SA-1 vectors (16-bit, bank 00)
    m.org(0xa000)
    m.lab('sa1_reset')
    m.e(0x5c).l(0x018000)                 # JML $01:8000
    m.org(0xa100)
    m.lab('sa1_irq')
    m.e(0x08, 0xe2, 0x20, 0x48)           # PHP; SEP #$20; PHA
    m.e(0xa9, 0x80, 0x8d).w(0x220b)       # clear the SNES -> SA-1 IRQ
    if v == 3:
        m.e(0xe6, 0x22)                   # INC $22 (I-RAM $3022; clears SA1.WaitAddress)
    else:
        m.e(0xa5, 0x22, 0x18, 0x69, 0x01, 0x85, 0x22)   # LDA $22; CLC; ADC #1; STA $22
    m.e(0x68, 0x28, 0x40)                 # PLA; PLP; RTI
    m.org(0xa200)
    m.lab('sa1_nmi')
    m.e(0x40)

    # header (LoROM $FFB0) and vectors
    m.org(0xffb0)
    m.e(*b'01').e(*b'ARWE')
    m.e(*([0] * 10))
    m.org(0xffc0)
    m.e(*b'SA1 LOCKSTEP TEST    '[:21])
    m.e(0x23, 0x35, 0x08, 0x05, 0x01, 0x33, 0x00)   # map, type, ROM 256K, BW-RAM 32K, region, ext, ver
    m.e(0xff, 0xff, 0x00, 0x00)           # checksum (filled in below)
    m.org(0xffe4)
    # native: COP FFE4, BRK FFE6, ABORT FFE8, NMI FFEA, (FFEC), IRQ FFEE
    for lab in ('brk', 'brk', 'brk', 'nmi', 'brk', 'irq'):
        m.fix.append((len(m.b), lab, 'abs')); m.w(0)
    m.e(0, 0, 0, 0)                       # FFF0-FFF3
    # emulation: COP FFF4, (FFF6), ABORT FFF8, NMI FFFA, RESET FFFC, IRQ/BRK FFFE
    for lab in ('brk', 'brk', 'brk', 'nmi', 'reset', 'irq'):
        m.fix.append((len(m.b), lab, 'abs')); m.w(0)
    assert m.pc() == 0x10000
    m.resolve()

    # ------------------------------------------------------------ SA-1 (bank 01 = ROM $8000)
    s = Asm()
    s.e(0x18, 0xfb)                       # CLC; XCE
    s.e(0xc2, 0x38)
    s.e(0xa2).w(0x07ff).e(0x9a)           # S = $07FF (I-RAM $37FF)
    s.e(0xa9).w(0x0000).e(0x5b)           # D = 0 (I-RAM $3000)
    s.e(0xf4).w(0x0000).e(0xab, 0xab)
    s.e(0xe2, 0x20)
    s.e(0xa9, 0x80, 0x8d).w(0x220a)       # CIE: SNES -> SA-1 IRQ enabled
    s.e(0x58)                             # CLI
    s.e(0x64, 0x20)                       # STZ $20 (last counter seen)
    s.absl(0x4c, 'wait')                  # JMP wait
    s.org(0x816f)                         # Super Mario RPG's SA-1 WaitAddress (C0:816F = ROM $816F)
    s.lab('wait')
    s.e(0xad).w(0x3000)                   # LDA $3000
    s.e(0xc5, 0x20)                       # CMP $20
    s.rel(0xf0, 'wait')                   # BEQ wait  (taken -> SA-1 CPUShutdown)
    s.e(0x85, 0x20)                       # STA $20
    s.e(0xc2, 0x20)                       # REP #$20
    s.e(0xaf).l(0x400020)                 # LDA $400020
    s.e(0x18, 0x69).w(0x1234 + v)         # CLC; ADC #$1234
    s.e(0x8f).l(0x400020)                 # STA $400020
    s.e(0xad).w(0x6022)                   # LDA $6022 (BW-RAM window)
    s.e(0x65, 0x20, 0x8d).w(0x6022)       # ADC $20; STA $6022
    s.e(0xe2, 0x20)
    s.e(0xf8, 0xad).w(0x3004)             # SED; LDA $3004
    s.e(0x18, 0x65, 0x20)                 # CLC; ADC $20
    s.e(0x8d).w(0x3004)                   # STA $3004
    s.e(0xd8)
    # Snes9x clears CPU.WaitAddress on INC/DEC/INX/INY/DEX/DEY; inside sa1cpu.c that
    # is SA1.WaitAddress, which is only set at ROM load, so one DEX kills the
    # SA-1 idle hack for good.  Variant 3 uses DEX/INC (hack off after the
    # first pass); the others decrement through A so the hack keeps firing and the
    # main CPU's I-RAM writes have to wake the SA-1 (SA1.Executing toggles).
    def decx():
        if v == 3:
            s.e(0xca)                     # DEX
        else:
            s.e(0xc2, 0x20, 0x8a, 0x38, 0xe9).w(0x0001)   # REP #$20; TXA; SEC; SBC #1
            s.e(0xaa, 0xe2, 0x20)         # TAX; SEP #$20 (N from 16-bit X)
    # fill I-RAM $3100..$310F
    s.e(0xa2).w(0x000f)
    s.lab('fill')
    s.e(0xa5, 0x20, 0x9d).w(0x3100)       # LDA $20; STA $3100,X
    decx()
    s.rel(0x10, 'fill')
    # busy loop, length from the counter
    s.e(0xc2, 0x20, 0xa5, 0x20, 0x29).w(0x000f)   # REP #$20; LDA $20; AND #$000F
    s.e(0x0a, 0x0a, 0x0a, 0xaa, 0xe2, 0x20)   # ASL x3; TAX; SEP #$20
    s.lab('spin')
    decx()
    s.rel(0x10, 'spin')
    s.e(0xa5, 0x20, 0x8d).w(0x3002)       # ack
    s.e(0x29, 0x03, 0xc9, (1 + v) & 3)
    s.rel(0xd0, 'no_cirq')
    s.e(0xa9, 0x80, 0x8d).w(0x2209)       # SA-1 -> SNES IRQ
    s.lab('no_cirq')
    s.rel(0x80, 'wait')                   # BRA wait (taken -> CPUShutdown)
    s.resolve()

    rom = bytearray(0x40000)
    rom[0:0x8000] = m.b
    rom[0x8000:0x8000 + len(s.b)] = s.b
    rom[0x8000 + len(s.b):0x10000] = b'\xea' * (0x8000 - len(s.b))
    # checksum (header at file $7FDC)
    rom[0x7fdc:0x7fe0] = b'\xff\xff\x00\x00'
    c = sum(rom) & 0xffff
    rom[0x7fde] = c & 0xff
    rom[0x7fdf] = c >> 8
    rom[0x7fdc] = (c ^ 0xffff) & 0xff
    rom[0x7fdd] = (c ^ 0xffff) >> 8
    return rom


def main(argv):
    out, variant = None, 0
    i = 0
    while i < len(argv):
        if argv[i] == '--variant':
            i += 1
            variant = int(argv[i], 0)
        else:
            out = argv[i]
        i += 1
    if not out:
        sys.stderr.write(__doc__)
        return 2
    open(out, 'wb').write(build(variant))
    print('%s: SA-1 lockstep ROM (variant %d)' % (out, variant))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

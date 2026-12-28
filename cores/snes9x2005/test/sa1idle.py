#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sa1idle.py OUT.sfc [--variant N] [--cases 1,2,...]

Writes a 256 KiB SA-1 test program for patch 0018 (-DFROGOS_SA1_IDLE, the
SA-1 polling loop "LDA dp ; BEQ back" in closed form).  The SA-1 waits in
such a loop in seven ways, one after the other, and the main CPU releases
each wait by writing the polled location after a delay that depends on a
counter (so the loop is entered and left at both instruction phases of
S9xSA1MainLoop's three-instruction calls):
  1. 8-bit A, dp in I-RAM (D = $3000): the fast path;
  2. 16-bit A (REP #$20), dp in I-RAM, the main CPU writes the low or the
     high byte: OpA5M0, the fast path must not apply;
  3. 8-bit A, dp in BW-RAM through the $6000 window (D = $6000, not a Map
     pointer): the fast path must not apply;
  4. 8-bit A, dp in I-RAM through $0000 (D = 0), entered after 0-3 NOPs;
  5. as 1, with SNES -> SA-1 IRQs taken inside the loop (the handler
     counts them in I-RAM);
  7. as 1, but the main CPU pulses the byte (non-zero, then zero with the
     next instruction): the SA-1 leaves the loop only when its LDA falls
     between the two writes, and then its BEQ starts a call with the byte
     zero again and Z clear (the fast path must not apply); it counts
     those exits;
  6. the loop at Super Mario RPG's SA-1 WaitAddress C0:816F (header id
     "ARWE", Settings.Shutdown on), polling $3000 (WaitByteAddress1): the
     SA-1 shuts down there and the main CPU's write restarts it; the fast
     path must not apply (the SA-1 code uses no INC/DEC: in sa1cpu.c they
     clear SA1.WaitAddress).
After each wait the SA-1 acknowledges in I-RAM $3002, waits until the main
CPU has cleared it (so no acknowledgement is missed), then clears the byte;
the main CPU shows the counters as the backdrop colour (NMI), so the video
hash follows the exact interleaving.  For test/sa1idle.sh (the check build,
the lockstep and the mutants).  No ROM goes into the repository.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sa1lock import Asm   # noqa: E402


def build(v, cases=(1, 2, 3, 4, 5, 7, 6)):
    m = Asm()
    m.lab('reset')
    m.e(0x78, 0x18, 0xfb)                 # SEI; CLC; XCE
    m.e(0xc2, 0x38)                       # REP #$38
    m.e(0xa2).w(0x1fff).e(0x9a)           # LDX #$1FFF; TXS
    m.e(0xa9).w(0x0000).e(0x5b)           # LDA #0; TCD
    m.e(0xf4).w(0x0000).e(0xab, 0xab)     # PEA 0; PLB; PLB
    m.e(0xe2, 0x20)                       # SEP #$20
    m.e(0x9c).w(0x2100)                   # STZ $2100
    for reg, lab in ((0x2203, 'sa1_reset'), (0x2205, 'sa1_nmi'), (0x2207, 'sa1_irq')):
        m.lo(0xa9, lab); m.e(0x8d).w(reg)
        m.hi(0xa9, lab); m.e(0x8d).w(reg + 1)
    # Snes9x leaves $2209 (SCNT) at open-bus $22 after reset: bit 5 would take
    # the NMI vector from $220C/D, so clear it first (real hardware resets it)
    m.e(0x9c).w(0x2209)                   # STZ $2209
    for a in (0x3000, 0x3002, 0x3040, 0x3042, 0x3043, 0x3046, 0x3050, 0x3052, 0x3054, 0x3056, 0x3057, 0x3048, 0x3060, 0x6044):
        m.e(0x9c).w(a)                    # STZ
    m.e(0x64, 0x10, 0x64, 0x12)           # STZ $10; STZ $12
    m.e(0xa9, 0x00, 0x8d).w(0x2200)       # release the SA-1
    m.e(0xa9, 0x81, 0x8d).w(0x4200)       # NMI + auto joypad
    m.e(0xa9, 0x0f, 0x8d).w(0x2100)       # display on
    m.e(0x58)                             # CLI
    m.lab('main_loop')
    m.e(0xe6, 0x10)                       # INC $10
    # (case, address written to release it)
    rel = {1: 0x3040, 2: None, 3: 0x6044, 4: 0x3050, 5: 0x3040, 7: 0x3046, 6: 0x3000}
    for c in cases:
        addr = rel[c]
        # delay: (($10 * (c + v)) & 15) * 4 + 3 iterations
        m.e(0xa5, 0x10)                   # LDA $10
        for _ in range(c + v - 1):
            m.e(0x18, 0x65, 0x10)         # CLC; ADC $10
        m.e(0x29, 0x0f, 0x0a, 0x0a, 0x69, 0x03, 0xaa)   # AND #15; ASL; ASL; ADC #3; TAX (X 16-bit)
        if c == 7:
            m.e(0xa9, 0x01, 0x8d).w(0x3048)   # STA $3048: pulses start (the SA-1 waits for it)
        m.lab('dly%d' % c)
        if c == 7:
            m.e(0xa9, 0x01, 0x8d).w(0x3046).e(0x9c).w(0x3046)   # pulse: STA $3046; STZ $3046
            for _ in range(v & 1):
                m.e(0xea)                 # NOP: odd loop length (the other SA-1 phase)
        if c == 5:
            m.e(0x8a, 0x29, 0x07)         # TXA; AND #7
            m.rel(0xd0, 'nirq%d' % c)     # every 8th iteration: SNES -> SA-1 IRQ
            m.e(0xa9, 0x80, 0x8d).w(0x2200)
            m.lab('nirq%d' % c)
        m.e(0xca)                         # DEX
        m.rel(0xd0, 'dly%d' % c)          # BNE
        m.e(0xa5, 0x10, 0x09, 0x01)       # LDA $10; ORA #1 (non-zero)
        if c == 2:
            m.e(0x48, 0xa5, 0x10, 0x29, 0x01)   # PHA; LDA $10; AND #1
            m.rel(0xd0, 'hi2')
            m.e(0x68, 0x8d).w(0x3042)     # PLA; STA $3042 (low byte)
            m.rel(0x80, 'rel2')
            m.lab('hi2')
            m.e(0x68, 0x8d).w(0x3043)     # PLA; STA $3043 (high byte)
            m.lab('rel2')
        else:
            m.e(0x8d).w(addr)             # STA addr
        m.lab('ack%d' % c)
        m.e(0xad).w(0x3002)               # LDA $3002
        m.e(0xc9, c)                      # CMP #c
        m.rel(0xd0, 'ack%d' % c)          # BNE
        m.e(0x9c).w(0x3002)               # STZ $3002 (handshake: the SA-1 waits for it)
    m.absl(0x4c, 'main_loop')

    m.org(0x9000)
    m.lab('nmi')
    m.e(0x08, 0xc2, 0x30, 0x48, 0xda, 0xe2, 0x20)   # PHP; REP #$30; PHA; PHX; SEP #$20
    m.e(0xad).w(0x4210)                   # LDA $4210
    m.e(0xe6, 0x12)                       # INC $12
    m.e(0x9c).w(0x2121)                   # STZ $2121
    m.e(0xa5, 0x10, 0x4d).w(0x3054).e(0x8d).w(0x2122)   # LDA $10; EOR $3054 (pulses seen); STA $2122
    m.e(0xad).w(0x3060)                   # LDA $3060 (SA-1 IRQ count)
    m.e(0x29, 0x7f, 0x8d).w(0x2122)
    m.e(0xc2, 0x30, 0xfa, 0x68, 0x28, 0x40)         # REP #$30; PLX; PLA; PLP; RTI
    m.org(0x9200)
    m.lab('brk')
    m.e(0x40)
    m.org(0xa000)
    m.lab('sa1_reset')
    m.e(0x5c).l(0x018000)                 # JML $01:8000
    m.org(0xa100)
    m.lab('sa1_irq')
    m.e(0x08, 0xe2, 0x20, 0x48)           # PHP; SEP #$20; PHA
    m.e(0xa9, 0x80, 0x8d).w(0x220b)       # clear the SNES -> SA-1 IRQ
    # no INC: an SA-1 INC/DEC clears SA1.WaitAddress (case 6)
    m.e(0xad).w(0x3060).e(0x18, 0x69, 0x01, 0x8d).w(0x3060)   # LDA; CLC; ADC #1; STA $3060
    m.e(0x68, 0x28, 0x40)                 # PLA; PLP; RTI
    m.org(0xa200)
    m.lab('sa1_nmi')
    m.e(0x40)
    m.org(0xffb0)
    m.e(*b'01').e(*b'ARWE')
    m.e(*([0] * 10))
    m.org(0xffc0)
    m.e(*b'SA1 IDLE LOOP TEST   '[:21])
    m.e(0x23, 0x35, 0x08, 0x05, 0x01, 0x33, 0x00)
    m.e(0xff, 0xff, 0x00, 0x00)
    m.org(0xffe4)
    for lab in ('brk', 'brk', 'brk', 'nmi', 'brk', 'brk'):
        m.fix.append((len(m.b), lab, 'abs')); m.w(0)
    m.e(0, 0, 0, 0)
    for lab in ('brk', 'brk', 'brk', 'nmi', 'reset', 'brk'):
        m.fix.append((len(m.b), lab, 'abs')); m.w(0)
    assert m.pc() == 0x10000
    m.resolve()

    # ------------------------------------------------------------ SA-1 (bank 01 = ROM $8000)
    s = Asm()
    s.e(0x18, 0xfb)                       # CLC; XCE
    s.e(0xc2, 0x38)                       # REP #$38
    s.e(0xa2).w(0x07ff).e(0x9a)           # S = $07FF
    s.e(0xf4).w(0x0000).e(0xab, 0xab)     # DB = 0
    s.e(0xe2, 0x20)
    s.e(0xa9, 0x80, 0x8d).w(0x220a)       # CIE: SNES -> SA-1 IRQ enabled
    s.e(0x58)                             # CLI
    s.lab('top')

    def setd(d):
        s.e(0xc2, 0x20, 0xa9).w(d).e(0x5b)   # REP #$20; LDA #d; TCD

    def ack(c, *dps):
        s.e(0xe2, 0x20, 0xa9, c, 0x8d).w(0x3002)   # SEP #$20; LDA #c; STA $3002
        s.lab('hs%d' % c)                 # wait until the main CPU has seen it
        s.e(0xad).w(0x3002)               # LDA $3002
        s.rel(0xd0, 'hs%d' % c)           # BNE (not the LDA dp ; BEQ pattern)
        for dp in dps:                    # then clear the polled byte: the main
            s.e(0x64, dp)                 # CPU's release write is done by now

    def idle(lab, dp):
        s.lab(lab)
        s.e(0xa5, dp)                     # LDA dp
        s.rel(0xf0, lab)                  # BEQ lab  (F0 FC)
    # 1: 8-bit, I-RAM
    if 1 in cases:
        setd(0x3000); s.e(0xe2, 0x20)
        idle('w1', 0x40)
        ack(1, 0x40)

    # 2: 16-bit A
    if 2 in cases:
        setd(0x3000)
        idle('w2', 0x42)
        ack(2, 0x42, 0x43)

    # 3: BW-RAM through the $6000 window
    if 3 in cases:
        setd(0x6000); s.e(0xe2, 0x20)
        idle('w3', 0x44)
        ack(3, 0x44)

    # 4: D = 0, after 0-3 NOPs
    if 4 in cases:
        setd(0x0000); s.e(0xe2, 0x20)
        s.e(0xad).w(0x3052).e(0x18, 0x69, 0x01, 0x8d).w(0x3052)   # $3052 += 1 (round counter)
        s.e(0x29, 0x03, 0x0a, 0xaa)           # AND #3; ASL; TAX
        s.e(0x7c).w(0x0000)                   # JMP (nops,X)  (fixed up below)
        jt = len(s.b) - 2
        s.lab('n3'); s.e(0xea)
        s.lab('n2'); s.e(0xea)
        s.lab('n1'); s.e(0xea)
        s.lab('n0')
        idle('w4', 0x50)
        ack(4, 0x50)

    # 5: as 1, IRQs arrive while waiting
    if 5 in cases:
        setd(0x3000); s.e(0xe2, 0x20)
        idle('w5', 0x40)
        ack(5, 0x40)

    # 7: the main CPU pulses the byte (non-zero, then zero at once): the SA-1
    if 7 in cases:
        # sees a pulse only when its LDA falls between the two writes
        # enters the loop in the middle of the pulse train, at a varying
        # position within S9xSA1MainLoop's three-instruction calls (so its
        # LDA can be the last instruction of a call, read a pulse, and the
        # next call start at the BEQ with Z clear and the byte zero again)
        setd(0x3000); s.e(0xe2, 0x20)
        idle('g7', 0x48)                  # wait for the pulses to start
        s.e(0xc2, 0x20, 0xa5, 0x56, 0x18, 0x69).w(0x0001).e(0x85, 0x56)   # REP #$20; $56 += 1
        s.e(0x29).w(0x0007).e(0x38)       # AND #7; SEC
        s.lab('sp7')
        s.e(0xe9).w(0x0001)               # SBC #1 (two-instruction spin, no DEX:
        s.rel(0x10, 'sp7')                # BPL      it would clear SA1.WaitAddress)
        s.e(0xe2, 0x20)
        idle('w7', 0x46)
        s.e(0xad).w(0x3054).e(0x18, 0x69, 0x01, 0x8d).w(0x3054)   # $3054 += 1 (exits)
        ack(7, 0x46, 0x48)

    # 6: at the WaitAddress
    setd(0x3000); s.e(0xe2, 0x20)
    s.absl(0x4c, 'w6' if 6 in cases else 'top')
    s.lab('jtab')
    if 4 in cases:
        for lab in ('n0', 'n1', 'n2', 'n3'):
            s.fix.append((len(s.b), lab, 'abs')); s.w(0)
    s.org(0x816f)
    s.lab('w6')
    s.e(0xa5, 0x00)                       # LDA $00 ($3000, WaitByteAddress1)
    s.rel(0xf0, 'w6')                     # BEQ w6 (taken -> SA-1 CPUShutdown)
    ack(6, 0x00)
    s.absl(0x4c, 'top')
    if 4 in cases:
        s.fix.append((jt, 'jtab', 'abs'))
    s.resolve()
    assert s.b[s.labels['w6'] - 0x8000:s.labels['w6'] - 0x8000 + 4] == bytes((0xa5, 0x00, 0xf0, 0xfc))

    rom = bytearray(0x40000)
    rom[0:0x8000] = m.b
    rom[0x8000:0x8000 + len(s.b)] = s.b
    rom[0x8000 + len(s.b):0x10000] = b'\xea' * (0x8000 - len(s.b))
    rom[0x7fdc:0x7fe0] = b'\xff\xff\x00\x00'
    c = sum(rom) & 0xffff
    rom[0x7fde] = c & 0xff
    rom[0x7fdf] = c >> 8
    rom[0x7fdc] = (c ^ 0xffff) & 0xff
    rom[0x7fdd] = (c ^ 0xffff) >> 8
    return rom


def main(argv):
    out, variant, cases = None, 0, (1, 2, 3, 4, 5, 7, 6)
    i = 0
    while i < len(argv):
        if argv[i] == '--cases':
            i += 1
            cases = tuple(int(x) for x in argv[i].split(','))
        elif argv[i] == '--variant':
            i += 1
            variant = int(argv[i], 0)
        else:
            out = argv[i]
        i += 1
    if not out:
        sys.stderr.write(__doc__)
        return 2
    open(out, 'wb').write(build(variant, cases))
    print('%s: SA-1 idle-loop ROM (variant %d)' % (out, variant))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cputorture.py OUT.sfc [--seed N] [--cases N]

Writes a 256 KiB LoROM test program for the 65816 lockstep (test/lockstep.sh
with -DCPU_TRACE builds).  It prints nothing on screen: the point is the
instruction stream the trace records, so it only has to execute the corner
cases deterministically.  Straight-line, seeded random cases cover what the
PeterLemon CPU tests leave out or never reach (CPUADC stops at its BCD,8
failure, so 16-bit decimal ADC/SBC never runs there):

  arith   ADC/SBC binary and decimal, 8 and 16 bit, carry in 0/1,
          immediate/direct/absolute/long, BCD-valid and invalid digits,
          overflow edges
  alu     CMP/CPX/CPY, BIT, ROL/ROR/ASL/LSR, INC/DEC, TSB/TRB, XBA,
          transfers across register-width changes (SEP/REP #$10 truncation)
  emul    emulation mode: decimal ADC/SBC, pushes/pulls with S at the page-1
          edge (data only), JSR/RTS, BRK/COP, (dp,X) and dp,X with DL=0
  move    MVN/MVP 8- and 16-bit index, banks $7E/$7F, 1..48 bytes
  wrap    16-bit accesses across bank ends ($7E:FFFF), abs,X across banks,
          direct page with D=$FF80 (wrap in bank 0)
  irq     WAI with NMI, WAI with a V/H-timer IRQ (CLI), in native and
          (in bank 0 only: emulation RTI does not restore PB) emulation mode
  brk     BRK / COP (native and emulation) through RTI handlers
  speed   each 32 KiB bank is entered through $0n:8000 or the FastROM
          mirror $8n:8000 with MEMSEL ($420D) 0 or 1

Only for comparing two ways of one core: it also reads work RAM that nobody
has written, and places where nothing answers (test/strict/strict.txt).

After the cases it idles in WAI with NMI on.  The ROM is generated into a
scratch directory (no ROM goes into the repository).
"""
import random
import struct
import sys

BANK = 0x8000
NBANKS = 8
RESERVED0 = 0x200          # bank 0: handlers at $8000, header/vectors at $FFB0


class Bank:
    def __init__(self, n):
        self.n = n
        self.b = bytearray()
        self.fix = []          # (offset, label, kind)
        self.labels = {}

    def pc(self):
        return 0x8000 + len(self.b)

    def emit(self, *xs):
        for x in xs:
            self.b.append(x & 0xff)

    def w(self, v):
        self.emit(v, v >> 8)

    def l(self, v):
        self.emit(v, v >> 8, v >> 16)

    def label(self, name):
        self.labels[name] = self.pc()

    def rel(self, op, name):            # 8-bit relative branch
        self.emit(op)
        self.fix.append((len(self.b), name, 'rel'))
        self.emit(0)

    def absref(self, op, name):         # 16-bit absolute (same bank)
        self.emit(op)
        self.fix.append((len(self.b), name, 'abs'))
        self.w(0)

    def resolve(self):
        for off, name, kind in self.fix:
            t = self.labels[name]
            if kind == 'rel':
                d = t - (0x8000 + off + 1)
                assert -128 <= d <= 127, (name, d)
                self.b[off] = d & 0xff
            else:
                self.b[off] = t & 0xff
                self.b[off + 1] = (t >> 8) & 0xff


class Gen:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.banks = [Bank(i) for i in range(NBANKS)]
        self.cur = 0
        self.m16 = False        # assembler's view of the M and X flags (native)
        self.x16 = False
        self.pb = 0             # program bank the current code runs in
        self.uid = 0

    @property
    def a(self):
        return self.banks[self.cur]

    def new_label(self):
        self.uid += 1
        return 'L%d' % self.uid

    def limit(self):
        return BANK - (RESERVED0 if self.cur == 0 else 0x10)

    # ---- width bookkeeping -------------------------------------------------
    def rep(self, v):
        self.a.emit(0xc2, v)
        if v & 0x20:
            self.m16 = True
        if v & 0x10:
            self.x16 = True

    def sep(self, v):
        self.a.emit(0xe2, v)
        if v & 0x20:
            self.m16 = False
        if v & 0x10:
            self.x16 = False

    def imm_a(self, op, v):
        self.a.emit(op)
        if self.m16:
            self.a.w(v)
        else:
            self.a.emit(v)

    def imm_x(self, op, v):
        self.a.emit(op)
        if self.x16:
            self.a.w(v)
        else:
            self.a.emit(v)

    def db0(self):
        self.a.emit(0xf4)
        self.a.w(0x0000)        # PEA $0000
        self.a.emit(0xab, 0xab)  # PLB; PLB

    def native_reset(self):
        """native mode, 16-bit A/X, S=$1FFF, D=0, DB=0, binary, I=1"""
        self.a.emit(0x78, 0x18, 0xfb)        # SEI; CLC; XCE
        self.rep(0x38)                        # 16-bit A/X/Y, CLD
        self.imm_x(0xa2, 0x1fff)
        self.a.emit(0x9a)                     # TXS
        self.imm_a(0xa9, 0x0000)
        self.a.emit(0x5b)                     # TCD
        self.db0()

    # ---- operand pools -------------------------------------------------------
    def operand(self, wide):
        r = self.r
        edge8 = [0x00, 0x01, 0x09, 0x0a, 0x0f, 0x10, 0x19, 0x50, 0x49, 0x51, 0x7f, 0x80, 0x81, 0x99, 0x9a, 0xa0, 0xf9, 0xfa, 0xff]
        edge16 = [0x0000, 0x0001, 0x0099, 0x0100, 0x0999, 0x1000, 0x4999, 0x5001, 0x5000, 0x7fff, 0x8000, 0x8001,
                  0x9999, 0x999a, 0x9a00, 0xa000, 0xfa00, 0xffff, 0x0a0a]
        k = r.random()
        if k < 0.3:
            v = r.choice(edge16 if wide else edge8)
        elif k < 0.75:     # BCD-valid digits
            v = 0
            for i in range(4 if wide else 2):
                v |= r.randint(0, 9) << (4 * i)
        else:
            v = r.getrandbits(16 if wide else 8)
        return v

    # ---- cases ---------------------------------------------------------------
    def case_arith(self):
        r, a = self.r, self.a
        wide = r.random() < 0.5
        if wide != self.m16:
            (self.rep if wide else self.sep)(0x20)
        a.emit(0xf8 if r.random() < 0.7 else 0xd8)       # SED / CLD
        a.emit(0x38 if r.random() < 0.5 else 0x18)       # SEC / CLC
        x, y = self.operand(wide), self.operand(wide)
        sbc = r.random() < 0.5
        mode = r.choice(['imm', 'dp', 'abs', 'long'])
        if mode != 'imm':
            # operand into WRAM $0010 (dp $10 = $0010 = $7E:0010); LDA/STA do not touch C or D
            self.imm_a(0xa9, y)
            a.emit(0x85, 0x10)                            # STA $10
        self.imm_a(0xa9, x)
        if mode == 'imm':
            self.imm_a(0xe9 if sbc else 0x69, y)
        elif mode == 'dp':
            a.emit(0xe5 if sbc else 0x65, 0x10)
        elif mode == 'abs':
            a.emit(0xed if sbc else 0x6d)
            a.w(0x0010)
        else:
            a.emit(0xef if sbc else 0x6f)
            a.l(0x7e0010)
        a.emit(0x85, 0x20)                                # STA $20
        a.emit(0x08, 0x28)                                # PHP; PLP
        a.emit(0xd8)                                      # CLD

    def case_alu(self):
        r, a = self.r, self.a
        for _ in range(r.randint(2, 6)):
            k = r.randrange(12)
            if k == 0:
                (self.rep if r.random() < 0.5 else self.sep)(r.choice([0x20, 0x10, 0x30, 0x01, 0x02, 0x40, 0x80, 0xc3]))
            elif k == 1:
                self.imm_a(0xa9, self.operand(self.m16))
            elif k == 2:
                self.imm_x(r.choice([0xa2, 0xa0]), self.operand(self.x16))
            elif k == 3:
                self.imm_a(r.choice([0xc9, 0x89, 0x29, 0x09, 0x49]), self.operand(self.m16))  # CMP BIT AND ORA EOR #
            elif k == 4:
                self.imm_x(r.choice([0xe0, 0xc0]), self.operand(self.x16))  # CPX/CPY #
            elif k == 5:
                a.emit(r.choice([0x2a, 0x6a, 0x0a, 0x4a, 0x1a, 0x3a]))      # ROL ROR ASL LSR INC DEC A
            elif k == 6:
                a.emit(r.choice([0xaa, 0xa8, 0x8a, 0x98, 0x9b, 0xbb, 0xeb, 0xe8, 0xc8, 0xca, 0x88]))
            elif k == 7:
                a.emit(r.choice([0x04, 0x14, 0x06, 0x26, 0x46, 0x66, 0xe6, 0xc6, 0x24]), 0x30)  # TSB TRB ASL ROL LSR ROR INC DEC BIT dp
            elif k == 8:
                a.emit(0x85, 0x30)                    # STA $30
            elif k == 9:
                a.emit(r.choice([0x18, 0x38, 0xb8]))  # CLC SEC CLV
            elif k == 10:
                a.emit(0x08, 0x68)                    # PHP; PLA (width-dependent pull)
                a.emit(0x48, 0x28)                    # PHA; PLP: P from A's low byte
                self.m16 = self.x16 = None            # unknown now
                self.rep(0x30)
                a.emit(0xd8)
            else:
                a.emit(0xb5 if r.random() < 0.5 else 0xb4, 0x40)  # LDA/LDY dp,X
        if self.m16 is None or self.x16 is None:
            self.rep(0x30)
        # keep X small so dp,X stays in WRAM page 0..1
        self.rep(0x10)
        self.imm_x(0xa2, self.r.randrange(0x40))

    def case_emul(self):
        r, a = self.r, self.a
        self.sep(0x30)
        a.emit(0x38, 0xfb)                    # SEC; XCE  -> emulation (S high byte = 1)
        for _ in range(r.randint(3, 8)):
            k = r.randrange(9)
            if k in (6, 7) and self.pb != 0:
                k = 0           # emulation-mode interrupts return to bank 0 (PB is not stacked)
            if k == 0:
                a.emit(0xf8 if r.random() < 0.6 else 0xd8, 0x38 if r.random() < 0.5 else 0x18)
                a.emit(0xa9, self.operand(False), 0xe9 if r.random() < 0.5 else 0x69, self.operand(False))
                a.emit(0xd8)
            elif k == 1:
                # S at the page-1 edge: data pushes/pulls only (Snes9x 2005 wraps pushes but not
                # pulls there, so no control flow may depend on them), then S = $01FF again
                a.emit(0xa2, r.choice([0x00, 0x01, 0x02, 0xfe, 0xff, 0x80]), 0x9a)   # LDX #; TXS (S=$01xx)
                a.emit(0x48, 0x48, 0x48, 0x68, 0x68, 0x68)                            # PHA x3, PLA x3
                a.emit(0xa2, 0xff, 0x9a)
            elif k == 2:
                lj, lr = self.new_label(), self.new_label()
                a.emit(0xa2, r.choice([0x10, 0x80, 0xff]), 0x9a)                       # S in page 1
                a.absref(0x20, lj)                                                     # JSR
                a.rel(0x80, lr)                                                        # BRA over
                a.label(lj)
                a.emit(0xea, 0x60)                                                     # NOP; RTS
                a.label(lr)
            elif k == 3:
                # (dp,X) with D=0 in emulation: pointer at $10/$11 -> $0300
                a.emit(0xa9, 0x00, 0x85, 0x10, 0xa9, 0x03, 0x85, 0x11)
                a.emit(0xa2, 0x20, 0xa1, 0xf0)                                         # LDX #$20; LDA ($F0,X)
                a.emit(0xa2, 0x10, 0xb5, 0xf8)                                         # LDX #$10; LDA $F8,X
            elif k == 4:
                a.emit(0xa9, self.operand(False), 0x2a, 0x6a, 0x0a, 0x4a, 0xeb, 0xaa, 0x9b)  # ROL ROR ASL LSR XBA TAX TXY
            elif k == 5:
                a.emit(0xc2, 0x30, 0xa9, 0x34, 0xa2, 0x56)          # REP #$30 is ignored for M/X in emulation
            elif k == 6:
                # BRK #sig (emulation: vector $FFFE, B set).  Snes9x 2005 pushes the address of
                # the signature byte in emulation mode (native: the byte after it), so the
                # signature is a NOP and either return point continues the program.
                a.emit(0x00, 0xea)
            elif k == 7:
                a.emit(0x02, 0xea)                                  # COP #sig (emulation: vector $FFF4)
            else:
                a.emit(0x8b, 0x4b, 0xab, 0xab)                      # PHB PHK PLB PLB
        a.emit(0xa2, 0xff, 0x9a)                                    # S = $01FF
        self.m16 = self.x16 = False
        self.native_reset()

    def case_move(self):
        r, a = self.r, self.a
        n = r.randint(1, 48)
        mvp = r.random() < 0.5
        wide_x = r.random() < 0.7
        self.rep(0x30)
        self.imm_a(0xa9, n - 1)
        if not wide_x:
            self.sep(0x10)
            src, dst = r.randrange(0x40, 0x100), r.randrange(0x00, 0x100)
            sb, db = r.choice([0x7e, 0x7f]), 0x7f              # never write 7E:00xx (dp scratch, stack)
        else:
            src, dst = r.randrange(0x2000, 0xf000), r.randrange(0x2000, 0xf000)
            sb, db = r.choice([0x7e, 0x7f]), r.choice([0x7e, 0x7f])
        if mvp:     # MVP counts down: X/Y point at the last byte
            src, dst = (src + n - 1), (dst + n - 1)
            if not wide_x:
                src, dst = min(src, 0xff), min(dst, 0xff)
        self.imm_x(0xa2, src & (0xffff if wide_x else 0xff))
        self.imm_x(0xa0, dst & (0xffff if wide_x else 0xff))
        a.emit(0x44 if mvp else 0x54, db, sb)                  # MVP/MVN dstbank, srcbank
        self.rep(0x30)
        self.db0()

    def case_wrap(self):
        r, a = self.r, self.a
        self.rep(0x30)
        a.emit(0xf4)
        a.w(0x7e7e)
        a.emit(0xab, 0xab)                                     # DB = $7E
        self.imm_x(0xa2, r.choice([0x0001, 0x0002, 0x0003, 0x8001]))
        a.emit(0xbd)
        a.w(0xfffe)                                            # LDA $FFFE,X (crosses into bank $7F)
        self.imm_a(0xa9, self.operand(True))
        a.emit(0x8d)
        a.w(0xffff)                                            # STA $FFFF (16-bit: $7E:FFFF and $7F:0000)
        a.emit(0xaf)
        a.l(0x7effff)                                          # LDA $7EFFFF
        a.emit(0x9f)
        a.l(0x7efffe)                                          # STA $7EFFFE,X
        self.imm_a(0xa9, 0xff80)
        a.emit(0x5b)                                           # TCD: D = $FF80
        a.emit(0xa5, 0x90)                                     # LDA $90 -> $0010 (wraps in bank 0)
        a.emit(0xb5, 0xa0)                                     # LDA $A0,X
        a.emit(0x85, 0x92)                                     # STA $92 -> $0012
        self.imm_a(0xa9, 0x0000)
        a.emit(0x5b)                                           # D = 0
        self.db0()
        self.imm_x(0xa2, 0x0000)

    def case_irq(self):
        r, a = self.r, self.a
        emul = r.random() < 0.3 and self.pb == 0     # emulation RTI does not restore PB
        self.sep(0x30)
        if r.random() < 0.5:
            a.emit(0xa9, 0x80, 0x8d, 0x00, 0x42)              # NMI on
            if emul:
                a.emit(0x38, 0xfb)                             # emulation mode
            a.emit(0xcb)                                       # WAI
        else:
            a.emit(0xa9, r.randrange(0, 220), 0x8d, 0x09, 0x42, 0x9c, 0x0a, 0x42)  # VTIME = n
            if r.random() < 0.5:
                a.emit(0xa9, r.randrange(0, 200), 0x8d, 0x07, 0x42, 0x9c, 0x08, 0x42)  # HTIME
                a.emit(0xa9, 0x30)                             # V and H IRQ
            else:
                a.emit(0xa9, 0x20)                             # V IRQ
            a.emit(0x8d, 0x00, 0x42)
            if emul:
                a.emit(0x38, 0xfb)
            a.emit(0x58, 0xcb, 0x78)                           # CLI; WAI; SEI
        a.emit(0x9c, 0x00, 0x42, 0xad, 0x11, 0x42)             # STZ $4200; LDA $4211
        self.m16 = self.x16 = False
        self.native_reset()

    def case_brk(self):
        r, a = self.r, self.a
        a.emit(0x00 if r.random() < 0.5 else 0x02, r.getrandbits(8))   # BRK/COP (native vectors)
        a.emit(0xea)

    CASES = [('arith', 40), ('alu', 18), ('emul', 8), ('move', 8), ('wrap', 4), ('irq', 1), ('brk', 3)]

    def next_bank(self):
        """JML to the next bank, through $0n or the FastROM mirror $8n, with MEMSEL 0/1."""
        a = self.a
        fast = self.r.random() < 0.5
        self.sep(0x20)
        a.emit(0xa9, 1 if self.r.random() < 0.6 else 0, 0x8d, 0x0d, 0x42)  # MEMSEL
        self.rep(0x20)
        self.cur += 1
        self.pb = (0x80 if fast else 0) + self.cur
        a.emit(0x5c)
        a.l(self.pb << 16 | 0x8000)

    def build(self, ncases):
        a = self.a
        # bank 0 $8000: handlers
        # NMI/IRQ/BRK/COP (native and emulation): save, acknowledge, restore
        a.label('h_int')
        a.emit(0xc2, 0x30, 0x48, 0xda, 0x5a, 0x8b, 0x0b)       # REP #$30; PHA PHX PHY PHB PHD
        a.emit(0xe2, 0x20, 0xad, 0x10, 0x42, 0xad, 0x11, 0x42)  # SEP #$20; LDA $4210; LDA $4211
        a.emit(0xee, 0x00, 0x00)                              # INC $0000
        a.emit(0xc2, 0x30, 0x2b, 0xab, 0x7a, 0xfa, 0x68, 0x40)  # REP #$30; PLD PLB PLY PLX PLA; RTI
        a.label('reset')
        self.native_reset()
        self.sep(0x20)
        a.emit(0xa9, 0x80, 0x8d, 0x00, 0x21)                  # forced blank
        a.emit(0x9c, 0x00, 0x42, 0x9c, 0x0d, 0x42)            # STZ $4200; STZ $420D
        self.rep(0x20)
        a.b.extend(b'\xea' * (0x100 - len(a.b)))              # pad handlers to $8100
        names = [n for n, w in self.CASES for _ in range(w)]
        done = 0
        while done < ncases:
            if len(self.a.b) > self.limit() - 160:
                if self.cur == NBANKS - 1:
                    break
                self.next_bank()
                continue
            getattr(self, 'case_' + self.r.choice(names))()
            done += 1
        # idle: WAI with NMI on
        a = self.a
        self.sep(0x30)
        a.emit(0xa9, 0x80, 0x8d, 0x00, 0x42)
        a.label('idle')
        a.emit(0xcb)
        a.rel(0x80, 'idle')
        for b in self.banks:
            b.resolve()
        return done

    def image(self):
        rom = bytearray(b'\xff' * (BANK * NBANKS))
        for b in self.banks:
            assert len(b.b) <= BANK
            rom[b.n * BANK:b.n * BANK + len(b.b)] = b.b
        h = 0x7fc0
        rom[h:h + 21] = b'FROG2000 CPU TORTURE   '
        rom[h + 0x15] = 0x20                 # LoROM, SlowROM header (FastROM via MEMSEL)
        rom[h + 0x16] = 0x00                 # ROM only
        rom[h + 0x17] = 0x08                 # 256 KiB
        rom[h + 0x18] = 0x00
        rom[h + 0x19] = 0x01                 # NTSC
        rom[h + 0x1a] = 0x33
        rom[h + 0x1b] = 0x00
        hi = self.banks[0].labels['h_int']
        rs = self.banks[0].labels['reset']
        vec = {0xffe4: hi, 0xffe6: hi, 0xffea: hi, 0xffee: hi,        # native COP BRK NMI IRQ
               0xfff4: hi, 0xfffa: hi, 0xfffc: rs, 0xfffe: hi}       # emulation COP NMI RESET IRQ/BRK
        for adr, v in vec.items():
            struct.pack_into('<H', rom, adr - 0x8000, v)
        rom[h + 0x1c:h + 0x20] = b'\x00\x00\x00\x00'
        s = sum(rom) & 0xffff
        s = (s + 0x1fe) & 0xffff             # the checksum bytes themselves (0xffff + 0x0000 pair)
        struct.pack_into('<HH', rom, h + 0x1c, s ^ 0xffff, s)
        return bytes(rom)


def main(argv):
    seed, ncases, out = 1, 20000, None
    i = 0
    while i < len(argv):
        if argv[i] == '--seed':
            i += 1
            seed = int(argv[i], 0)
        elif argv[i] == '--cases':
            i += 1
            ncases = int(argv[i], 0)
        else:
            out = argv[i]
        i += 1
    if not out:
        print(__doc__, file=sys.stderr)
        return 2
    g = Gen(seed)
    n = g.build(ncases)
    open(out, 'wb').write(g.image())
    print('%s: %d cases in %d banks (seed %d)' % (out, n, g.cur + 1, seed))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

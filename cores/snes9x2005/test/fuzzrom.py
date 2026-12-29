# SPDX-License-Identifier: MIT
"""test/fuzzrom.py SEED OUT.sfc

Random-code 65816 test ROM for the generated 65816 cores (verifier's
targeted test).  128 KiB FastROM LoROM, no copyrighted content.  The code
runs from banks $80-$83 (FastROM, $420D=1) and $00 is only used for the
vectors/handlers, so memory speed changes on every interrupt.

Each pass runs a few hundred random straight-line blocks.  A block:
  init   S=$1FC0, D=random $0200-$1000, DB=$7F, random A/X/Y, random M/X
         widths, sometimes decimal mode, sometimes emulation mode (bank
         $80 only: an emulation-mode interrupt returns to bank $00, which is
         the same ROM in LoROM);
  body   ~40 random instructions: ADC/SBC/AND/ORA/EOR/CMP/BIT/LDA/STA/...
         in every addressing mode (dp, dp,X, (dp), (dp,X), (dp),Y, [dp],
         [dp],Y, abs, abs,X, abs,Y, long, long,X, sr, (sr),Y), RMW on A and
         memory, TSB/TRB, transfers, XBA, flag ops, REP/SEP, PHP..PLP pairs,
         pushes/pulls, PEA/PEI/PER, forward branches over neutral
         instructions (BRA/BRL/Bcc taken and not taken), JSR/RTS and JSL/RTL
         subroutines, BRK/COP, MVN/MVP (WRAM only), CLI/SEI;
  fold   the registers and P are folded into a WRAM checksum.
Writes are meant for WRAM ($7F bank, the direct page at $0200-$13FE, the
stack); direct-page indexed accesses reload a small index first.  But an
absolute address with an index can run on into bank $80, and hit registers
of the picture there (seed 3 so switches it off for good).
Only for the core in this directory: many reads hit places where nothing
answers, and the colour depends on the instruction that an NMI interrupts,
so two right cores differ (test/strict/strict.txt).
Interrupts: NMI each frame (handler hashes the interrupted PC/registers,
mixes it into the checksum and writes it to CGRAM colour 0, the only colour
on screen, so the frame hash sees the exact interrupted instruction) and a
V-timer IRQ at line 100 (handler mixes the interrupted PC into the
checksum); BRK/COP vectors to RTI handlers.  Two sync points per pass: WAI, and a RAM polling
loop that Snes9x's idle-loop shutdown skips (CPUShutdown / APU idle).
"""
import random
import sys

SEED = int(sys.argv[1])
OUT = sys.argv[2]
R = random.Random(SEED)

ROM = bytearray(b'\xff' * 0x20000)
CHK, TMP, NMIH, FLAG = 0x7F0014, 0x7F0010, 0x7F0018, 0x7F00F0


class Bank:
    def __init__(self, nbank):
        self.nb = nbank            # ROM bank 0..3
        self.pc = 0x8000
        self.b = bytearray()

    def addr(self):
        return 0x8000 + len(self.b)

    def emit(self, *bs):
        for x in bs:
            if isinstance(x, (bytes, bytearray, list)):
                self.b.extend(x)
            else:
                self.b.append(x & 0xff)


def w16(v):
    return [v & 0xff, (v >> 8) & 0xff]


def w24(v):
    return [v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff]


# ------------------------------------------------------------------ opcodes
ALU = {  # mode -> opcode, for ADC SBC AND ORA EOR CMP LDA
    'ADC': dict(imm=0x69, dp=0x65, dpx=0x75, dpi=0x72, dpxi=0x61, dpiy=0x71, dpl=0x67, dply=0x77, ab=0x6D,
                abx=0x7D, aby=0x79, lg=0x6F, lgx=0x7F, sr=0x63, sriy=0x73),
    'SBC': dict(imm=0xE9, dp=0xE5, dpx=0xF5, dpi=0xF2, dpxi=0xE1, dpiy=0xF1, dpl=0xE7, dply=0xF7, ab=0xED,
                abx=0xFD, aby=0xF9, lg=0xEF, lgx=0xFF, sr=0xE3, sriy=0xF3),
    'AND': dict(imm=0x29, dp=0x25, dpx=0x35, dpi=0x32, dpxi=0x21, dpiy=0x31, dpl=0x27, dply=0x37, ab=0x2D,
                abx=0x3D, aby=0x39, lg=0x2F, lgx=0x3F, sr=0x23, sriy=0x33),
    'ORA': dict(imm=0x09, dp=0x05, dpx=0x15, dpi=0x12, dpxi=0x01, dpiy=0x11, dpl=0x07, dply=0x17, ab=0x0D,
                abx=0x1D, aby=0x19, lg=0x0F, lgx=0x1F, sr=0x03, sriy=0x13),
    'EOR': dict(imm=0x49, dp=0x45, dpx=0x55, dpi=0x52, dpxi=0x41, dpiy=0x51, dpl=0x47, dply=0x57, ab=0x4D,
                abx=0x5D, aby=0x59, lg=0x4F, lgx=0x5F, sr=0x43, sriy=0x53),
    'CMP': dict(imm=0xC9, dp=0xC5, dpx=0xD5, dpi=0xD2, dpxi=0xC1, dpiy=0xD1, dpl=0xC7, dply=0xD7, ab=0xCD,
                abx=0xDD, aby=0xD9, lg=0xCF, lgx=0xDF, sr=0xC3, sriy=0xD3),
    'LDA': dict(imm=0xA9, dp=0xA5, dpx=0xB5, dpi=0xB2, dpxi=0xA1, dpiy=0xB1, dpl=0xA7, dply=0xB7, ab=0xAD,
                abx=0xBD, aby=0xB9, lg=0xAF, lgx=0xBF, sr=0xA3, sriy=0xB3),
}
STA = dict(dp=0x85, dpx=0x95, dpi=0x92, dpxi=0x81, dpiy=0x91, ab=0x8D, abx=0x9D, aby=0x99, lg=0x8F,
           lgx=0x9F, sriy=0x93)
RMW = {'INC': (0xE6, 0xF6, 0xEE, 0xFE, 0x1A), 'DEC': (0xC6, 0xD6, 0xCE, 0xDE, 0x3A),
       'ASL': (0x06, 0x16, 0x0E, 0x1E, 0x0A), 'LSR': (0x46, 0x56, 0x4E, 0x5E, 0x4A),
       'ROL': (0x26, 0x36, 0x2E, 0x3E, 0x2A), 'ROR': (0x66, 0x76, 0x6E, 0x7E, 0x6A)}
IMPL = [0xE8, 0xC8, 0xCA, 0x88, 0xAA, 0xA8, 0x8A, 0x98, 0x9B, 0xBB, 0xBA, 0xEB, 0x7B, 0x3B, 0xEA,
        0x18, 0x38, 0xB8, 0xD8, 0xF8, 0x58, 0x78]
BRANCH = [0x10, 0x30, 0x50, 0x70, 0x90, 0xB0, 0xD0, 0xF0, 0x80]
DPX_MODES = ('dpx', 'dpxi')        # indexed by X inside bank 0
DPY_MODES = ()


class St:
    def __init__(self, m, x, e):
        self.m, self.x, self.e = m, x, e   # True = 8-bit


def immw(st, isx):
    return 1 if (st.e or (st.x if isx else st.m)) else 2


def rnd16(lo=0, hi=0xffff):
    return R.randint(lo, hi)


def fix_index(bk, st, reg):
    """Small X (or Y) before a direct-page indexed access (writes stay
    below $1400)."""
    v = R.randint(0, 0xff if (st.x or st.e) else 0x1ff)
    bk.emit(0xA2 if reg == 'X' else 0xA0, w16(v)[:immw(st, True)])


def operand(bk, st, mode):
    if mode in ('dp', 'dpx', 'dpi', 'dpxi', 'dpiy', 'dpl', 'dply'):
        return [R.randint(0, 0xff)]
    if mode in ('ab', 'abx', 'aby'):
        return w16(rnd16())
    if mode in ('lg', 'lgx'):
        return w24((R.choice([0x7F, 0x7E, 0x00, 0x80, 0x81]) << 16) | rnd16())
    if mode in ('sr', 'sriy'):
        return [R.randint(1, 0x20)]
    raise ValueError(mode)


def neutral(bk, st, allow_store=True):
    """One instruction that neither changes M/X/E nor depends on a
    preceding index fix (safe to skip by a branch)."""
    k = R.random()
    if k < 0.45:
        op = R.choice(list(ALU))
        mode = R.choice(['imm', 'dp', 'dpi', 'dpiy', 'dpl', 'dply', 'ab', 'abx', 'aby', 'lg', 'lgx', 'sr', 'sriy'])
        if mode == 'imm':
            bk.emit(ALU[op]['imm'], w16(rnd16())[:immw(st, False)])
        else:
            bk.emit(ALU[op][mode], operand(bk, st, mode))
    elif k < 0.6 and allow_store:
        mode = R.choice(['dp', 'dpi', 'dpiy', 'ab', 'abx', 'aby'])
        bk.emit(STA[mode], operand(bk, st, mode))
    elif k < 0.75:
        op = R.choice(list(RMW))
        i = R.choice([0, 2, 3, 4] if allow_store else [4])
        if i == 4:
            bk.emit(RMW[op][4])
        else:
            bk.emit(RMW[op][i], [R.randint(0, 0xff)] if i == 0 else w16(rnd16()))
    else:
        bk.emit(R.choice(IMPL))


def instr(bk, st, in_sub=False):
    k = R.random()
    if k < 0.30:
        neutral(bk, st)
    elif k < 0.38:                         # dp,X / (dp,X) / dp,Y with a small index
        op = R.choice(list(ALU) + ['STA', 'STZ', 'LDY', 'STY', 'LDX', 'STX', 'RMW'])
        if op in ('LDX', 'STX'):
            fix_index(bk, st, 'Y')
            bk.emit(0xB6 if op == 'LDX' else 0x96, R.randint(0, 0xff))
            return
        fix_index(bk, st, 'X')
        if op == 'STA':
            bk.emit(STA[R.choice(DPX_MODES)], R.randint(0, 0xff))
        elif op == 'STZ':
            bk.emit(0x74, R.randint(0, 0xff))
        elif op == 'LDY':
            bk.emit(0xB4, R.randint(0, 0xff))
        elif op == 'STY':
            bk.emit(0x94, R.randint(0, 0xff))
        elif op == 'RMW':
            bk.emit(RMW[R.choice(list(RMW))][1], R.randint(0, 0xff))
        else:
            bk.emit(ALU[op][R.choice(DPX_MODES)], R.randint(0, 0xff))
    elif k < 0.44:                         # decimal ADC/SBC bursts
        bk.emit(0xF8)
        for _ in range(R.randint(1, 4)):
            op = R.choice(['ADC', 'SBC'])
            mode = R.choice(['imm', 'imm', 'dp', 'ab', 'lg'])
            if mode == 'imm':
                v = int('%04d' % R.randint(0, 9999), 16) if R.random() < 0.7 else rnd16()
                bk.emit(ALU[op]['imm'], w16(v)[:immw(st, False)])
            else:
                bk.emit(ALU[op][mode], operand(bk, st, mode))
            if R.random() < 0.5:
                bk.emit(R.choice([0x18, 0x38]))
        if R.random() < 0.7:
            bk.emit(0xD8)
    elif k < 0.50:                         # other memory ops
        c = R.randrange(7)
        if c == 0:
            bk.emit(R.choice([0x04, 0x14]), R.randint(0, 0xff))       # TSB/TRB dp
        elif c == 1:
            bk.emit(R.choice([0x0C, 0x1C]), w16(rnd16()))             # TSB/TRB abs
        elif c == 2:
            op = R.choice([0x64, 0x9C, 0x9E])                         # STZ dp / abs / abs,X
            bk.emit(op, [R.randint(0, 0xff)] if op == 0x64 else w16(rnd16()))
        elif c == 3:
            bk.emit(R.choice([0x89, 0x24, 0x2C, 0x3C]))
            op = bk.b[-1]
            bk.emit(w16(rnd16())[:immw(st, False)] if op == 0x89 else [R.randint(0, 0xff)] if op == 0x24 else w16(rnd16()))
        elif c == 4:
            op = R.choice([0xA2, 0xA0, 0xE0, 0xC0])                    # LDX/LDY/CPX/CPY #
            bk.emit(op, w16(rnd16())[:immw(st, True)])
        elif c == 5:
            op = R.choice([0xA6, 0xAE, 0xA4, 0xAC, 0xBE, 0xBC, 0xE4, 0xEC, 0xC4, 0xCC, 0x86, 0x8E, 0x84, 0x8C])
            bk.emit(op, [R.randint(0, 0xff)] if op in (0xA6, 0xA4, 0xE4, 0xC4, 0x86, 0x84) else w16(rnd16()))
        else:
            if not in_sub:                                             # STA sr (stack area)
                bk.emit(0x83, R.randint(1, 0x10))
    elif k < 0.56:                         # stack
        c = R.randrange(6)
        if c == 0:
            n = R.randint(1, 3)
            push = R.sample([0x48, 0xDA, 0x5A, 0x8B, 0x0B, 0x4B, 0x08], n)
            bk.emit(push)
            for _ in range(R.randint(0, 3)):
                neutral(bk, st)
            for _ in range(n):
                bk.emit(R.choice([0x68, 0xFA, 0x7A]))
        elif c == 1:
            bk.emit(0xF4, w16(rnd16()))                                # PEA
            bk.emit(0x68)                                              # PLA
        elif c == 2:
            bk.emit(0xD4, R.randint(0, 0xff))                          # PEI
            bk.emit(0xFA)
        elif c == 3:
            bk.emit(0x62, w16(rnd16()))                                # PER
            bk.emit(0x7A)
        elif c == 4:                                                   # PHP ; REP/SEP ; ... ; PLP
            bk.emit(0x08)
            inner = St(st.m, st.x, st.e)
            if not st.e:
                v = R.randint(0, 0xff) & 0x3B
                bk.emit(R.choice([0xC2, 0xE2]), v)
                if bk.b[-2] == 0xC2:
                    inner.m = st.m and not (v & 0x20)
                    inner.x = st.x and not (v & 0x10)
                else:
                    inner.m = st.m or bool(v & 0x20)
                    inner.x = st.x or bool(v & 0x10)
            for _ in range(R.randint(1, 4)):
                neutral(bk, inner)
            bk.emit(0x28)
        else:
            bk.emit(0x48, 0x68)
    elif k < 0.64:                         # forward branch over neutral code
        sub = Bank(0)
        for _ in range(R.randint(1, 3)):
            neutral(sub, st)
        op = R.choice(BRANCH + [0x82])
        if op == 0x82:
            bk.emit(0x82, w16(len(sub.b)))
        else:
            bk.emit(op, len(sub.b))
        bk.emit(sub.b)
    elif k < 0.70 and not st.e and not in_sub:   # JSR/RTS or JSL/RTL
        sub = Bank(0)
        for _ in range(R.randint(1, 5)):
            neutral(sub, st)
        lng = R.random() < 0.5
        sub.emit(0x6B if lng else 0x60)
        bk.emit(0x80 if len(sub.b) < 128 else 0x82)
        bk.emit(len(sub.b) if len(sub.b) < 128 else w16(len(sub.b)))
        start = bk.addr()
        bk.emit(sub.b)
        if lng:
            bk.emit(0x22, w24(((0x80 + bk.nb) << 16) | start))
        else:
            bk.emit(0x20, w16(start))
    elif k < 0.74:                         # REP / SEP
        if not st.e:
            v = R.randint(0, 0xff) & 0x3B
            if R.random() < 0.5:
                bk.emit(0xC2, v)
                st.m = st.m and not (v & 0x20)
                st.x = st.x and not (v & 0x10)
            else:
                bk.emit(0xE2, v)
                st.m = st.m or bool(v & 0x20)
                st.x = st.x or bool(v & 0x10)
        else:
            bk.emit(R.choice([0xC2, 0xE2]), R.randint(0, 0xff) & 0x0B)
    elif k < 0.77 and not in_sub:          # MVN / MVP in WRAM, dest $7F
        if st.e:
            return
        bk.emit(0xA9, w16(R.randint(0, 6))[:immw(st, False)])            # count (A.W; B kept if M=1)
        bk.emit(0xA2, w16(rnd16())[:immw(st, True)])
        bk.emit(0xA0, w16(rnd16())[:immw(st, True)])
        if st.m:
            bk.emit(0xEB, 0xA9, 0x00, 0xEB)                                # B = 0
        bk.emit(R.choice([0x54, 0x44]), 0x7F, R.choice([0x7E, 0x7F]))    # dest, src
        bk.emit(0xF4, 0x7F, 0x7F, 0xAB, 0xAB)                            # DB = $7F again
    elif k < 0.79 and not in_sub:          # BRK / COP (signature NOP: Snes9x
        bk.emit(R.choice([0x00, 0x02]), 0xEA)  # returns to BRK+1 in emulation mode)
    else:
        neutral(bk, st)


def block_init(bk, st, emu_ok):
    bk.emit(0xC2, 0x30)                                   # REP #$30
    bk.emit(0xA9, w16(0x1FC0), 0x1B)                      # LDA #$1FC0 ; TCS
    bk.emit(0xF4, w16(R.randrange(0x0200, 0x1000)), 0x2B)  # PEA ; PLD
    bk.emit(0xF4, 0x7F, 0x7F, 0xAB, 0xAB)                 # DB = $7F
    bk.emit(0xA9, w16(rnd16()), 0xA2, w16(rnd16()), 0xA0, w16(rnd16()))
    st.m = st.x = False
    st.e = False
    v = R.randint(0, 0xff) & 0x30
    if v:
        bk.emit(0xE2, v)
        st.m, st.x = bool(v & 0x20), bool(v & 0x10)
    bk.emit(R.choice([0x18, 0x38]))
    if R.random() < 0.2:
        bk.emit(0xF8)                                     # SED
    if emu_ok and R.random() < 0.25:
        bk.emit(0x38, 0xFB)                               # SEC ; XCE
        st.m = st.x = st.e = True
        bk.emit(R.choice([0x18, 0x38]))


def block_fold(bk, st):
    bk.emit(0x08)                                         # PHP
    if st.e:
        bk.emit(0x18, 0xFB)                               # CLC ; XCE
    bk.emit(0xC2, 0x38)                                   # REP #$38
    st.m = st.x = st.e = False
    T = TMP
    bk.emit(0x8F, w24(T))                                 # STA >T
    for tr in (0x8A, 0x98, 0x7B, 0x3B):                   # TXA TYA TDC TSC
        bk.emit(tr, 0x4F, w24(T), 0x8F, w24(T))
    bk.emit(0xE2, 0x20, 0x68, 0xC2, 0x20, 0x29, 0xFF, 0x00)   # SEP#$20 PLA REP#$20 AND #$FF
    bk.emit(0x4F, w24(T), 0x8F, w24(T))
    bk.emit(0xAF, w24(CHK), 0x0A, 0x69, 0x00, 0x00)       # LDA CHK ; ASL ; ADC #0
    bk.emit(0x4F, w24(T), 0x8F, w24(CHK))


def sync(bk, kind):
    if kind == 'wai':
        bk.emit(0xCB)
    else:                                                 # poll: shutdown idle loop
        bk.emit(0xE2, 0x20, 0x9C, w16(FLAG & 0xffff))     # SEP #$20 ; STZ $00F0 (DB=$7F)
        loop = bk.addr()
        bk.emit(0xAD, w16(FLAG & 0xffff))                 # LDA $00F0
        bk.emit(0xF0, (loop - (bk.addr() + 2)) & 0xff)    # BEQ loop
        bk.emit(0xC2, 0x20)


# ------------------------------------------------------------------ layout
banks = [Bank(i) for i in range(4)]
b0 = banks[0]
# bank 0: reset + handlers first (PB=0 addresses = bank 0 ROM)
RESET = b0.addr()
b0.emit(0x78, 0x18, 0xFB, 0xC2, 0x30, 0xA2, w16(0x1FFF), 0x9A)     # SEI CLC XCE REP#$30 LDX#$1FFF TXS
b0.emit(0xE2, 0x20)
for a, v in ((0x2100, 0x8F), (0x4200, 0x00), (0x420D, 0x01), (0x212C, 0x00), (0x212D, 0x00),
             (0x2130, 0x00), (0x2131, 0x00), (0x2121, 0x00), (0x2122, 0x00), (0x2122, 0x00),
             (0x4209, 100), (0x420A, 0x00), (0x2100, 0x0F), (0x4200, 0xA1)):
    b0.emit(0xA9, v, 0x8F, w24(a))
b0.emit(0xC2, 0x20, 0xA9, 0x00, 0x00, 0x8F, w24(CHK), 0x8F, w24(NMIH))
b0.emit(0x58)                                                       # CLI
JML_FIRST = b0.addr()
b0.emit(0x5C, 0, 0, 0)                                              # JML first block (patched)

NMI_N = b0.addr()
b0.emit(0xC2, 0x30, 0x48, 0xDA, 0x5A, 0x8B, 0x0B)                  # REP#$30 PHA PHX PHY PHB PHD
b0.emit(0xA3, 11, 0x43, 8, 0x43, 6, 0x43, 4, 0x43, 9)              # LDA 11,S ; EOR 8,6,4,9,S
b0.emit(0x4F, w24(CHK), 0x8F, w24(NMIH), 0x8F, w24(CHK))
b0.emit(0xE2, 0x20, 0xAF, w24(0x004210))                            # SEP#$20 ; LDA $4210
b0.emit(0xA9, 1, 0x8F, w24(FLAG))
b0.emit(0xA9, 0, 0x8F, w24(0x2121), 0xAF, w24(NMIH), 0x8F, w24(0x2122),
        0xAF, w24(NMIH + 1), 0x29, 0x7F, 0x8F, w24(0x2122))
b0.emit(0xC2, 0x30, 0x2B, 0xAB, 0x7A, 0xFA, 0x68, 0x40)            # REP#$30 PLD PLB PLY PLX PLA RTI
NMI_E = b0.addr()
b0.emit(0x48, 0xDA, 0x5A, 0x8B, 0x0B)                              # PHA PHX PHY PHB PHD (8-bit)
b0.emit(0xA3, 8, 0x43, 9, 0x43, 6, 0x43, 5, 0x43, 4, 0x43, 7)
b0.emit(0x4F, w24(CHK), 0x8F, w24(NMIH), 0x8F, w24(CHK))
b0.emit(0xAF, w24(0x004210), 0xA9, 1, 0x8F, w24(FLAG))
b0.emit(0xA9, 0, 0x8F, w24(0x2121), 0xAF, w24(NMIH), 0x8F, w24(0x2122),
        0xAF, w24(NMIH + 1), 0x29, 0x7F, 0x8F, w24(0x2122))
b0.emit(0x2B, 0xAB, 0x7A, 0xFA, 0x68, 0x40)
IRQ = b0.addr()                                                     # COP / BRK (native)
b0.emit(0x48, 0xAF, w24(0x004211), 0x68, 0x40)                      # PHA LDA $4211 PLA RTI
IRQ_N = b0.addr()          # native IRQ: CHK ^= interrupted PC, ack
b0.emit(0x08, 0xC2, 0x20, 0x48, 0xA3, 5, 0x4F, w24(CHK), 0x8F, w24(CHK))   # PHP REP#$20 PHA LDA 5,S ...
b0.emit(0xAF, w24(0x004211), 0x68, 0x28, 0x40)                      # LDA $4211 PLA PLP RTI
IRQ_E = b0.addr()          # emulation IRQ / BRK / COP: likewise, 8-bit
b0.emit(0x08, 0x48, 0xA3, 4, 0x4F, w24(CHK), 0x8F, w24(CHK))
b0.emit(0xAF, w24(0x004211), 0x68, 0x28, 0x40)
SIMPLE_RTI = b0.addr()
b0.emit(0x40)

LIMIT = 0xFF00 - 0x8000 - 0x800       # leave room for the header / vectors + one block
first = (0x80 << 16) | b0.addr()
nblocks = 0
syncs = {}
syncs[R.randrange(60, 180)] = 'wai'
syncs[R.randrange(240, 360)] = 'poll'
for bi, bk in enumerate(banks):
    while len(bk.b) < LIMIT:
        st = St(False, False, False)
        block_init(bk, st, emu_ok=(bi == 0))
        for _ in range(R.randint(25, 55)):
            instr(bk, st)
        block_fold(bk, st)
        if nblocks in syncs:
            sync(bk, syncs[nblocks])
        nblocks += 1
    nxt = banks[bi + 1] if bi + 1 < 4 else None
    target = ((0x80 + nxt.nb) << 16 | 0x8000) if nxt else first
    bk.emit(0x5C, w24(target))
b0.b[JML_FIRST - 0x8000 + 1:JML_FIRST - 0x8000 + 4] = bytes(w24(first))
for bk in banks:
    assert len(bk.b) <= 0x7FC0 - 0x40, len(bk.b)
    ROM[bk.nb * 0x8000: bk.nb * 0x8000 + len(bk.b)] = bk.b

# header (bank 0, $FFC0) and vectors
h = 0x7FC0
title = ('FROGFUZZ %06d' % SEED).ljust(21).encode()
ROM[h:h + 21] = title
ROM[h + 0x15] = 0x30          # FastROM LoROM
ROM[h + 0x16] = 0x00          # ROM only
ROM[h + 0x17] = 0x07          # 128 KiB
ROM[h + 0x18] = 0x00
ROM[h + 0x19] = 0x01
ROM[h + 0x1A] = 0x00
ROM[h + 0x1B] = 0x00
vec = {0xFFE4: IRQ, 0xFFE6: IRQ, 0xFFE8: SIMPLE_RTI, 0xFFEA: NMI_N, 0xFFEE: IRQ_N,
       0xFFF4: IRQ_E, 0xFFF8: SIMPLE_RTI, 0xFFFA: NMI_E, 0xFFFC: RESET, 0xFFFE: IRQ_E}
for a, v in vec.items():
    ROM[a - 0x8000:a - 0x8000 + 2] = bytes(w16(v))
ROM[h + 0x1C:h + 0x20] = b'\x00\x00\xff\xff'
s = sum(ROM) & 0xffff
ROM[h + 0x1C:h + 0x20] = bytes(w16(s ^ 0xffff) + w16(s))
open(OUT, 'wb').write(ROM)
print('%s: seed %d, %d blocks, bank sizes %s' % (OUT, SEED, nblocks, [len(b.b) for b in banks]))

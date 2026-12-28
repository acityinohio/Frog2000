#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# mkfmclip.py OUT.bin  (verifier-added; FM mix saturation variant of mkfmrom.py)
#   Writes a tiny Mega Drive test cartridge (our own 68000 code, assembled
#   here; no third-party data) whose six FM channels play at full level, so
#   the stereo mix saturates: hard-panned, centred and split phases, a
#   full-scale DAC square, and a near-full-scale phase (see main()).  The
#   mono build sums (L+R)/2 before the 16-bit clamp, the base clamps L and R
#   first, so the two differ where a side clips; verifier run: corr=0.9974,
#   worst 1 s window 0.9942, gain 1.028 (gate passes).  Video is black.
import struct
import sys

YM0A, YM0D, YM1A, YM1D = 0xA04000, 0xA04001, 0xA04002, 0xA04003
PSG = 0xC00011


class Asm:
    def __init__(self, org):
        self.org, self.code, self.fix = org, bytearray(), []

    def here(self):
        return self.org + len(self.code)

    def w(self, *ws):
        for x in ws:
            self.code += struct.pack('>H', x & 0xffff)

    def l(self, x):
        self.code += struct.pack('>I', x & 0xffffffff)

    def move_b_abs(self, imm, addr):        # move.b #imm,(addr).l
        self.w(0x13FC, imm & 0xff); self.l(addr)

    def move_w_abs(self, imm, addr):        # move.w #imm,(addr).l
        self.w(0x33FC, imm); self.l(addr)

    def move_l_d(self, imm, d):             # move.l #imm,Dd
        self.w(0x203C | (d << 9)); self.l(imm)

    def subq1(self, d):                     # subq.l #1,Dd
        self.w(0x5380 | d)

    def bne(self, target):                  # bne.w target
        pc = self.here() + 2
        self.w(0x6600, target - pc)

    def bra(self, target):                  # bra.w target
        pc = self.here() + 2
        self.w(0x6000, target - pc)

    def delay(self, n, d=0):                # ~18 68k cycles per count
        self.move_l_d(n, d)
        top = self.here()
        self.subq1(d)
        self.bne(top)

    def ym(self, part, reg, val):
        if part == 0:
            self.move_b_abs(reg, YM0A); self.move_b_abs(val, YM0D)
        else:
            self.move_b_abs(reg, YM1A); self.move_b_abs(val, YM1D)

    def psg(self, *bs):
        for b in bs:
            self.move_b_abs(b, PSG)


def fm_patch(a, part, ch, pan, fhi, flo):
    # all four operators: MUL 1; ops 1-3 silent (TL 7F), op 4 carrier TL 0x18;
    # instant attack, no decay, fast release; algorithm 7, no feedback.
    for op in range(4):
        base = op * 4 + ch
        a.ym(part, 0x30 + base, 0x01)
        a.ym(part, 0x40 + base, 0x18 if op == 3 else 0x7F)
        a.ym(part, 0x50 + base, 0x1F)
        a.ym(part, 0x60 + base, 0x00)
        a.ym(part, 0x70 + base, 0x00)
        a.ym(part, 0x80 + base, 0x0F)
        a.ym(part, 0x90 + base, 0x00)
    a.ym(part, 0xB0 + ch, 0x07)
    a.ym(part, 0xB4 + ch, pan)
    a.ym(part, 0xA4 + ch, fhi)
    a.ym(part, 0xA0 + ch, flo)


def key(a, part, ch, on):
    a.ym(0, 0x28, (0xF0 if on else 0x00) | (part << 2) | ch)


def fm_loud(a, part, ch, pan, fhi, flo, tl):
    # carrier op 4 only at attenuation tl (0 = full scale), algorithm 7
    for op in range(4):
        base = op * 4 + ch
        a.ym(part, 0x30 + base, 0x01)
        a.ym(part, 0x40 + base, tl if op == 3 else 0x7F)
        a.ym(part, 0x50 + base, 0x1F)
        a.ym(part, 0x60 + base, 0x00)
        a.ym(part, 0x70 + base, 0x00)
        a.ym(part, 0x80 + base, 0x0F)
        a.ym(part, 0x90 + base, 0x00)
    a.ym(part, 0xB0 + ch, 0x07)
    a.ym(part, 0xB4 + ch, pan)
    a.ym(part, 0xA4 + ch, fhi)
    a.ym(part, 0xA0 + ch, flo)


def main():
    # Verifier's clipping test (scratch, not in the repo): all six FM
    # channels at full level, so the stereo mix saturates.  Phases ~1.3 s:
    #   1 six channels, same note, pan L only (base L clips hard, R silent)
    #   2 six channels pan L+R (both sides clip in both mixes)
    #   3 three L / three R, different notes
    #   4 five channels pan L + DAC full-scale square pan L
    #   5 six channels pan L at a moderate level (TL 0x0C; sum near FS)
    out = sys.argv[1]
    a = Asm(0x200)
    PH = 560000
    a.move_w_abs(0x0100, 0xA11100)
    a.move_w_abs(0x0100, 0xA11200)
    a.ym(0, 0x22, 0x00)
    a.ym(0, 0x27, 0x00)
    a.ym(0, 0x2B, 0x00)
    chans = [(0, 0), (0, 1), (0, 2), (1, 0), (1, 1), (1, 2)]
    notes = [(0x22, 0x69), (0x22, 0x69), (0x22, 0x69), (0x22, 0x69), (0x22, 0x69), (0x22, 0x69)]
    notes3 = [(0x22, 0x69), (0x1A, 0x9A), (0x2A, 0x8F), (0x23, 0x10), (0x1C, 0x40), (0x26, 0x20)]

    def setall(pans, nts, tl):
        for (p, c), pan, (fh, fl) in zip(chans, pans, nts):
            fm_loud(a, p, c, pan, fh, fl, tl)

    def keyall(on, n=6):
        for p, c in chans[:n]:
            key(a, p, c, on)
    top = a.here()
    setall([0x80] * 6, notes, 0x00); keyall(1); a.delay(PH); keyall(0)          # 1
    setall([0xC0] * 6, notes, 0x00); keyall(1); a.delay(PH); keyall(0)          # 2
    setall([0x80, 0x40] * 3, notes3, 0x00); keyall(1); a.delay(PH); keyall(0)   # 3
    setall([0x80] * 6, notes3, 0x00); keyall(1, 5)                              # 4
    a.ym(0, 0x2B, 0x80)
    a.ym(1, 0xB6, 0x80)
    a.move_l_d(580, 1)
    lp = a.here()
    a.ym(0, 0x2A, 0xFF); a.delay(480)
    a.ym(0, 0x2A, 0x00); a.delay(480)
    a.subq1(1)
    a.bne(lp)
    keyall(0, 5)
    a.ym(0, 0x2B, 0x00)
    a.ym(1, 0xB6, 0xC0)
    setall([0x80] * 6, notes3, 0x0C); keyall(1); a.delay(PH); keyall(0)         # 5
    a.bra(top)

    rom = bytearray(0x20000)
    struct.pack_into('>II', rom, 0, 0x00FFFE00, 0x200)
    for v in range(2, 64):
        struct.pack_into('>I', rom, v * 4, 0x200)
    hdr = {0x100: b'SEGA MEGA DRIVE ', 0x110: b'(C)FROG 2026.DEC',
           0x120: b'FROG2000 FM CLIP TEST'.ljust(48), 0x150: b'FROG2000 FM CLIP TEST'.ljust(48),
           0x180: b'GM 00000000-00', 0x190: b'J'.ljust(16), 0x1F0: b'JUE'.ljust(16)}
    for off, s in hdr.items():
        rom[off:off + len(s)] = s
    struct.pack_into('>IIII', rom, 0x1A0, 0, len(rom) - 1, 0xFF0000, 0xFFFFFF)
    rom[0x200:0x200 + len(a.code)] = a.code
    with open(out, 'wb') as f:
        f.write(rom)
    print(f"{out}: {len(a.code)} bytes of code")


if __name__ == '__main__':
    main()

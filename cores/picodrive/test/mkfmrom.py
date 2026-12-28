#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# mkfmrom.py OUT.bin
#   Writes a tiny Mega Drive test cartridge (our own 68000 code, assembled
#   here; no third-party data) that exercises the YM2612 panning and the
#   PSG/FM/DAC mix, for the Frog2000 PicoDrive mono-FM gate (docs/design.md §7.3):
#   the homebrew bench ROMs only use centre-panned FM, where a pan-blind
#   mono mix would pass unnoticed.  It loops over these ~1.3 s phases:
#     1 FM ch1 pan L+R           5 PSG tones 0,1 (FM silent)
#     2 + FM ch2 pan L only      6 DAC square, ch6 pan L only
#     3 + FM ch3 pan R only      7 DAC pan L+R + FM ch1 + PSG
#     4 ch1 off, + FM ch4 pan none (must stay silent in every mix)
#     8 DAC pan none + FM ch2 (L)
#   The 68000 holds the Z80 bus for the whole run and writes the YM2612 at
#   $A04000-3 and the PSG at $C00011 directly.  The VDP is never set up
#   (display off), so video is a constant black frame.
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


def main():
    out = sys.argv[1]
    a = Asm(0x200)
    PH = 560000  # ~1.3 s per phase at ~18 cycles per count, 7.67 MHz
    a.move_w_abs(0x0100, 0xA11100)   # Z80 BUSREQ
    a.move_w_abs(0x0100, 0xA11200)   # Z80 out of reset (held by BUSREQ)
    a.ym(0, 0x22, 0x00)              # LFO off
    a.ym(0, 0x27, 0x00)              # ch3 normal mode, timers off
    a.ym(0, 0x2B, 0x00)              # DAC off
    fm_patch(a, 0, 0, 0xC0, 0x22, 0x69)  # ch1 L+R, ~440 Hz
    fm_patch(a, 0, 1, 0x80, 0x1A, 0x9A)  # ch2 L,   ~330 Hz
    fm_patch(a, 0, 2, 0x40, 0x2A, 0x8F)  # ch3 R,   ~660 Hz
    fm_patch(a, 1, 0, 0x00, 0x23, 0x10)  # ch4 none, ~880 Hz
    top = a.here()
    key(a, 0, 0, 1); a.delay(PH)                      # 1
    key(a, 0, 1, 1); a.delay(PH)                      # 2
    key(a, 0, 2, 1); a.delay(PH)                      # 3
    key(a, 0, 0, 0); key(a, 1, 0, 1); a.delay(PH)     # 4
    key(a, 0, 1, 0); key(a, 0, 2, 0); key(a, 1, 0, 0)
    a.psg(0x80 | 0x0E, 0x0F, 0x90 | 0x02)             # 5: tone 0 ~ 223 Hz
    a.psg(0xA0 | 0x05, 0x0A, 0xB0 | 0x04)             #    tone 1 ~ 340 Hz
    a.delay(PH)
    a.psg(0x9F, 0xBF)                                 # PSG off
    # 6: DAC on ch6, pan L only: square wave written by the 68000
    a.ym(0, 0x2B, 0x80)
    a.ym(1, 0xB6, 0x80)

    def dac_square(n, half):
        a.move_l_d(n, 1)
        lp = a.here()
        a.ym(0, 0x2A, 0xC0); a.delay(half)
        a.ym(0, 0x2A, 0x40); a.delay(half)
        a.subq1(1)
        a.bne(lp)
    dac_square(580, 480)                              # ~440 Hz, ~1.3 s
    # 7: DAC pan L+R + FM ch1 + PSG tone 0
    a.ym(1, 0xB6, 0xC0)
    key(a, 0, 0, 1)
    a.psg(0x80 | 0x0E, 0x0F, 0x90 | 0x04)
    dac_square(580, 480)
    key(a, 0, 0, 0)
    a.psg(0x9F)
    # 8: DAC pan none + FM ch2 (L)
    a.ym(1, 0xB6, 0x00)
    key(a, 0, 1, 1)
    dac_square(580, 480)
    key(a, 0, 1, 0)
    a.ym(0, 0x2B, 0x00)
    a.ym(1, 0xB6, 0xC0)
    a.bra(top)

    rom = bytearray(0x20000)
    struct.pack_into('>II', rom, 0, 0x00FFFE00, 0x200)
    for v in range(2, 64):
        struct.pack_into('>I', rom, v * 4, 0x200)
    hdr = {0x100: b'SEGA MEGA DRIVE ', 0x110: b'(C)FROG 2026.DEC',
           0x120: b'FROG2000 FM PAN TEST'.ljust(48), 0x150: b'FROG2000 FM PAN TEST'.ljust(48),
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

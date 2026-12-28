#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# mkcolscroll.py OUT.bin [--frames=96]
#   Column-vscroll test cartridge for gate E (own 68000 code, assembled
#   here; no third-party data).  The same tiny VDP-script interpreter as
#   test/mkvidedge.py ("wait until V counter == N", "write control word",
#   "write data word", "jump").
#
#   What it exercises: PicoDrive's DrawLayer, with 2-cell column vscroll
#   (reg 11 bit 2) and a plane hscroll that is not a multiple of 16, stores
#   the leftmost column's vscroll in VSRAM words 0x3e/0x3f (scratch past the
#   40 real entries; part of the savestate).  A renderer that leaves a
#   DrawLayer call out on a frame it does not show (0003's no-draw frames:
#   H32 lines; H40 lines whose plane A ends left of x 248 because of a
#   window) would leave a different value there, and the savestate after
#   the next frames would differ (gate E's state check).  So:
#     - column vscroll is switched on only on even frames (the scratch
#       value of a skipped even frame then survives the next frame);
#     - all 40 VSRAM entries, and the plane hscrolls (low nibble 5 for A,
#       9 for B: never a multiple of 16), change every frame;
#     - phases (16 frames each, cycled): H32; H40 with a window right of
#       tile pair 8 (plane A only in cells 0..15); H40 without a window;
#       H32 with a horizontal window band from line 80 (plane A off below
#       it); H40 interlace mode 2; H32 with the display switched off for
#       part of the frame;
#     - raster palette and mid-frame hscroll changes (line scroll mode on
#       some frames, so the stored value also depends on the line).
#   Sound is never touched (silent).
import struct
import sys

CTRL, DATA, HV = 0xC00004, 0xC00000, 0xC00008


class Asm:
    def __init__(self, org):
        self.org, self.code, self.labels, self.fix = org, bytearray(), {}, []

    def here(self):
        return self.org + len(self.code)

    def w(self, *ws):
        for x in ws:
            self.code += struct.pack('>H', x & 0xffff)

    def l(self, x):
        self.code += struct.pack('>I', x & 0xffffffff)

    def label(self, n):
        self.labels[n] = self.here()

    def br(self, op, n):           # bxx.w label (disp from opcode+2)
        self.w(op)
        self.fix.append((len(self.code), n))
        self.w(0)

    def resolve(self):
        for off, n in self.fix:
            disp = self.labels[n] - (self.org + off)
            struct.pack_into('>h', self.code, off, disp)


def vdp_reg(r, v):
    return 0x8000 | (r << 8) | (v & 0xff)


def addr_cmd(kind, addr):
    cd = {'vram': 1, 'cram': 3, 'vsram': 5}[kind]
    hi = ((cd & 3) << 14) | (addr & 0x3fff)
    lo = ((cd >> 2) << 4) | ((addr >> 14) & 3)
    return hi, lo


class Script:
    def __init__(self):
        self.s = []

    def wait(self, line):
        self.s += [1, line & 0xfe]   # even: interlace mode 2 V counter

    def ctrl(self, *ws):
        for x in ws:
            self.s += [2, x]

    def data(self, *ws):
        for x in ws:
            self.s += [3, x]

    def reg(self, r, v):
        self.ctrl(vdp_reg(r, v))

    def set_addr(self, kind, addr):
        self.ctrl(*addr_cmd(kind, addr))

    def mark(self):
        return len(self.s)

    def jump(self, mark):
        off = mark * 2
        self.s += [0, (off >> 16) & 0xffff, off & 0xffff]


def colour(r, g, b):
    return ((b & 7) << 9) | ((g & 7) << 5) | ((r & 7) << 1)


def interpreter():
    a = Asm(0x200)
    a.w(0x46FC, 0x2700)                    # move.w #$2700,sr
    a.w(0x43F9); a.l(CTRL)                 # lea CTRL,a1
    a.w(0x45F9); a.l(DATA)                 # lea DATA,a2
    a.w(0x47F9); a.l(HV)                   # lea HV,a3
    a.w(0x41F9); f1 = len(a.code); a.l(0)  # lea TABLE,a0
    a.label('loop')
    a.w(0x3018)                            # move.w (a0)+,d0
    a.br(0x6700, 'jump')                   # beq jump
    a.w(0x5340)                            # subq.w #1,d0
    a.br(0x6700, 'wait')                   # beq wait
    a.w(0x5340)                            # subq.w #1,d0
    a.br(0x6700, 'ctrl')                   # beq ctrl
    a.w(0x3498)                            # move.w (a0)+,(a2)  data
    a.br(0x6000, 'loop')
    a.label('ctrl')
    a.w(0x3298)                            # move.w (a0)+,(a1)
    a.br(0x6000, 'loop')
    a.label('wait')
    a.w(0x3218)                            # move.w (a0)+,d1
    a.label('wl')
    a.w(0xB213)                            # cmp.b (a3),d1
    a.br(0x6600, 'wl')                     # bne wl
    a.br(0x6000, 'loop')
    a.label('jump')
    a.w(0x2218)                            # move.l (a0)+,d1
    a.w(0x41F9); f2 = len(a.code); a.l(0)  # lea TABLE,a0
    a.w(0xD1C1)                            # adda.l d1,a0
    a.br(0x6000, 'loop')
    a.resolve()
    return a, f1, f2


def main():
    out = sys.argv[1]
    opts = dict(x[2:].split('=', 1) for x in sys.argv[2:] if x.startswith('--'))
    F = int(opts.get('frames', 96))
    a, f1, f2 = interpreter()

    s = Script()
    for r, v in [(0, 0x04), (1, 0x14), (2, 0x30), (3, 0x2C), (4, 0x07), (5, 0x7C),
                 (6, 0x00), (7, 0x00), (10, 0xFF), (11, 0x00), (12, 0x81),
                 (13, 0x3F), (15, 0x02), (16, 0x01), (17, 0x00), (18, 0x00)]:
        s.reg(r, v)
    s.set_addr('cram', 0)
    for c in range(64):
        s.data(colour(c * 3 + 1, c * 5 + 2, c * 7 + 3) if c % 16 else colour(c, 1, c // 2))
    s.set_addr('vram', 0)
    for t in range(64):                      # tiles 0..63
        for y in range(8):
            px = [((t * 5 + x * 3 + y * 7 + (x & y)) & 15) if t else 0 for x in range(8)]
            s.data((px[0] << 12) | (px[1] << 8) | (px[2] << 4) | px[3],
                   (px[4] << 12) | (px[5] << 8) | (px[6] << 4) | px[7])
    s.set_addr('vram', 0xC000)               # plane A, 64x32
    for y in range(32):
        for x in range(64):
            t = (x * 3 + y * 7) % 63 + 1
            pri = 1 if (x + 2 * y) % 7 == 0 else 0
            s.data((pri << 15) | ((((x // 4) + y) % 4) << 13) | t)
    s.set_addr('vram', 0xE000)               # plane B
    for y in range(32):
        for x in range(64):
            t = (x + y * 5) % 63 + 1
            pri = 1 if (x * y) % 5 == 2 else 0
            s.data((pri << 15) | (((x + y) % 4) << 13) | t)
    s.set_addr('vram', 0xB000)               # window
    for y in range(32):
        for x in range(64):
            s.data((1 << 15) | (2 << 13) | ((x * 7 + y) % 63 + 1))
    s.set_addr('vram', 0xF800)               # 12 sprites
    for i in range(12):
        s.data(0x80 + 20 + i * 15, ((i % 4) << 10) | ((i % 3) << 8) | ((i + 1) % 12),
               ((i % 4) << 13) | ((i * 5) % 63 + 1), 0x80 + 10 + i * 25)
    s.reg(1, 0x54)
    loop = s.mark()

    for f in range(F):
        phase = (f // 16) % 6
        h40 = phase in (1, 2, 4)
        ilace = phase == 4
        col = f % 2 == 0                      # column vscroll on even frames
        lines = f % 4 == 2                    # line hscroll on some frames
        r12 = (0x81 if h40 else 0x00) | (0x06 if ilace else 0)
        s.reg(12, r12)
        s.reg(11, (0x04 if col else 0x00) | (0x03 if lines else 0x00))
        s.reg(17, 0x88 if phase == 1 else 0x00)    # window right of pair 8
        s.reg(18, 0x8A if phase == 3 else 0x00)    # window band from line 80
        s.reg(7, (f * 7) % 64)
        # every VSRAM entry, a new value per frame
        s.set_addr('vsram', 0)
        s.data(*[(f * 11 + k * 37 + (k >> 1) * 3) & 0x3ff for k in range(40)])
        # hscroll: full-screen words at FC00/FC02; line mode reads 2 words
        # per line from FC00 on, so fill 224 lines' worth
        s.set_addr('vram', 0xFC00)
        if lines:
            for ln in range(224):
                s.data(((f + ln) * 16 + 5) & 0x3ff, ((f * 3 + ln) * 16 + 9) & 0x3ff)
        else:
            s.data((f * 16 + 5) & 0x3ff, (f * 48 + 9) & 0x3ff)
        s.wait(30 + 2 * (f % 5))
        s.set_addr('cram', 2 * (1 + f % 15))     # raster palette
        s.data(colour(f, f + 3, f * 5))
        s.wait(100)
        if not lines:                             # hscroll mid-frame
            s.set_addr('vram', 0xFC00)
            s.data((f * 32 + 0x45) & 0x3ff, (f * 16 + 0x29) & 0x3ff)
        if phase == 5:                            # display off for a band
            s.wait(120)
            s.reg(1, 0x14)
            s.wait(160)
            s.reg(1, 0x54)
        s.wait(0xE0)
    s.jump(loop)

    words = s.s
    table = (0x200 + len(a.code) + 1) & ~1
    tbl = bytearray()
    for x in words:
        tbl += struct.pack('>H', x & 0xffff)
    size = max(0x20000, 1 << (table + len(tbl) - 1).bit_length())
    rom = bytearray(size)
    struct.pack_into('>II', rom, 0, 0x00FFFE00, 0x200)
    for v in range(2, 64):
        struct.pack_into('>I', rom, v * 4, 0x200)
    hdr = {0x100: b'SEGA MEGA DRIVE ', 0x110: b'(C)FROG 2026.DEC',
           0x120: b'FROG2000 COLUMN VSCROLL TEST'.ljust(48),
           0x150: b'FROG2000 COLUMN VSCROLL TEST'.ljust(48),
           0x180: b'GM 00000000-00', 0x190: b'J'.ljust(16), 0x1F0: b'JUE'.ljust(16)}
    for off, b in hdr.items():
        rom[off:off + len(b)] = b
    struct.pack_into('>IIII', rom, 0x1A0, 0, len(rom) - 1, 0xFF0000, 0xFFFFFF)
    code = a.code
    struct.pack_into('>I', code, f1, table)
    struct.pack_into('>I', code, f2, table)
    rom[0x200:0x200 + len(code)] = code
    rom[table:table + len(tbl)] = tbl
    with open(out, 'wb') as fo:
        fo.write(rom)
    print(f"{out}: code={len(code)} table={len(tbl)} @%06x size={len(rom)}" % table)


if __name__ == '__main__':
    main()

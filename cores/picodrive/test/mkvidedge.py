#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# mkvidedge.py OUT.bin [--frames=96]  (verifier-added)
#   Verifier's video edge-case Mega Drive cartridge (own 68000 code,
#   assembled here; no third-party data).  A tiny 68000 interpreter plays a
#   VDP script from ROM: "wait until V counter == N", "write control word",
#   "write data word", "jump".  The script sets up tiles, two planes, a
#   window, sprites (palette 3 incl. colours 14/15 = S/H operators) and then
#   loops over FRAMES frames of effects:
#     - per-frame scroll (except a static-scroll phase; note that
#       PicoDrive's "no sync needed" line reuse in PicoDrawSync never
#       runs with the accurate renderer at this pin: the end-of-frame
#       PicoVideoSync(-1) at scanline 223 sets PDRAW_SYNC_NEXT every
#       frame);
#     - H40 / H32 phases, and mid-frame H40<->H32 switches;
#     - shadow/highlight phases (also toggled mid-frame);
#     - raster palette: CRAM writes at several lines mid-frame;
#     - background colour register changes mid-frame;
#     - display disable/enable mid-frame (mid-line, polled);
#     - background-colour CRAM DMA with the display off (PicoDrive's
#       PDRAW_BGC_DMA / BgcDMA path);
#     - mid-frame SAT (sprite Y) and tile-pattern writes;
#     - a V30 (240-line) phase and an interlace-mode-2 phase.
#   Sound is never touched (silent).
#   With the gate: ROMS=/path/videdge.bin test/gate.sh picodrive picodrive-base
#   (V passes; E fails: rendered frames after a skipped one differ in output
#   pixels the renderer does not write in that frame, i.e. x 256-319 of the
#   lines after a mid-frame H40->H32 switch and rows 224-239 of an NTSC V30
#   frame, which keep the last drawn frame's pixels).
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


def addr_cmd(kind, addr, dma=False):
    # kind: 'vram' write, 'cram' write, 'vsram' write
    cd = {'vram': 1, 'cram': 3, 'vsram': 5}[kind]
    hi = ((cd & 3) << 14) | (addr & 0x3fff)
    lo = ((cd >> 2) << 4) | ((addr >> 14) & 3) | (0x80 if dma else 0)
    return hi, lo


class Script:
    def __init__(self):
        self.s = []

    def wait(self, line):
        # even values only: in interlace mode 2 the V counter shows odd
        # values only for lines >= 256 (PicoVideoGetV)
        self.s += [1, line & 0xfe]

    def ctrl(self, *ws):
        for x in ws:
            self.s += [2, x]

    def data(self, *ws):
        for x in ws:
            self.s += [3, x]

    def reg(self, r, v):
        self.ctrl(vdp_reg(r, v))

    def set_addr(self, kind, addr, dma=False):
        hi, lo = addr_cmd(kind, addr, dma)
        self.ctrl(hi, lo)

    def mark(self):
        return len(self.s)

    def jump(self, mark):
        # word 0 then a long byte offset from the table start
        off = mark * 2
        self.s += [0, (off >> 16) & 0xffff, off & 0xffff]


def colour(r, g, b):
    return ((b & 7) << 9) | ((g & 7) << 5) | ((r & 7) << 1)


def interpreter():
    """the 68000 code that plays a Script, and where the table's address goes"""
    a = Asm(0x200)
    a.w(0x46FC, 0x2700)                    # move.w #$2700,sr
    a.w(0x43F9); a.l(CTRL)                 # lea CTRL,a1
    a.w(0x45F9); a.l(DATA)                 # lea DATA,a2
    a.w(0x47F9); a.l(HV)                   # lea HV,a3
    a.w(0x41F9); tbl_fix1 = len(a.code); a.l(0)   # lea TABLE,a0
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
    a.w(0x41F9); tbl_fix2 = len(a.code); a.l(0)   # lea TABLE,a0
    a.w(0xD1C1)                            # adda.l d1,a0
    a.br(0x6000, 'loop')
    a.resolve()
    return a, tbl_fix1, tbl_fix2


def cartridge(out, title, words, ramp):
    """writes OUT: the interpreter, the script and, for DMA, RAMP (bytes).
    ctrl words 0x95LL 0x96HH 0x9700 in a row become the address of RAMP's
    word HHLL."""
    a, tbl_fix1, tbl_fix2 = interpreter()
    # layout: code @0x200, table after code (word aligned), DMA source after
    table = 0x200 + len(a.code)
    table = (table + 1) & ~1
    tbl = bytearray()
    for x in words:
        tbl += struct.pack('>H', x & 0xffff)
    dmasrc = (table + len(tbl) + 0x1ff) & ~0x1ff
    # patch DMA source registers (0x9500/0x9600/0x9700 ctrl words)
    srcw = dmasrc >> 1
    i = 0
    while i < len(words):
        if words[i] == 2 and words[i + 1] >> 8 == 0x95 and i + 5 < len(words) and \
                words[i + 3] >> 8 == 0x96 and words[i + 5] == 0x9700:
            at = srcw + (words[i + 3] & 0xff) * 256 + (words[i + 1] & 0xff)
            struct.pack_into('>H', tbl, (i + 1) * 2, 0x9500 | (at & 0xff))
            struct.pack_into('>H', tbl, (i + 3) * 2, 0x9600 | ((at >> 8) & 0xff))
            struct.pack_into('>H', tbl, (i + 5) * 2, 0x9700 | ((at >> 16) & 0x7f))
            i += 6
            continue
        i += 2 if words[i] in (1, 2, 3) else 3 if words[i] == 0 else 1
    size = dmasrc + len(ramp)
    size = max(0x20000, 1 << (size - 1).bit_length())
    rom = bytearray(size)
    struct.pack_into('>II', rom, 0, 0x00FFFE00, 0x200)
    for v in range(2, 64):
        struct.pack_into('>I', rom, v * 4, 0x200)
    hdr = {0x100: b'SEGA MEGA DRIVE ', 0x110: b'(C)FROG 2026.DEC',
           0x120: title.ljust(48), 0x150: title.ljust(48),
           0x180: b'GM 00000000-00', 0x190: b'J'.ljust(16), 0x1F0: b'JUE'.ljust(16)}
    for off, b in hdr.items():
        rom[off:off + len(b)] = b
    struct.pack_into('>IIII', rom, 0x1A0, 0, len(rom) - 1, 0xFF0000, 0xFFFFFF)
    code = a.code
    struct.pack_into('>I', code, tbl_fix1, table)
    struct.pack_into('>I', code, tbl_fix2, table)
    rom[0x200:0x200 + len(code)] = code
    rom[table:table + len(tbl)] = tbl
    rom[dmasrc:dmasrc + len(ramp)] = ramp
    with open(out, 'wb') as fo:
        fo.write(rom)
    print(f"{out}: code={len(code)} table={len(tbl)} @%06x dmasrc=%06x size={len(rom)}" % (table, dmasrc))


def main():
    out = sys.argv[1]
    opts = dict(a[2:].split('=', 1) for a in sys.argv[2:] if a.startswith('--'))
    F = int(opts.get('frames', 96))

    # ---- the VDP script ----
    s = Script()
    # init: display off
    for r, v in [(0, 0x04), (1, 0x14), (2, 0x30), (3, 0x2C), (4, 0x07), (5, 0x7C),
                 (6, 0x00), (7, 0x00), (10, 0xFF), (11, 0x00), (12, 0x81),
                 (13, 0x3F), (15, 0x02), (16, 0x01), (17, 0x00), (18, 0x00)]:
        s.reg(r, v)
    # CRAM: 64 colours
    s.set_addr('cram', 0)
    for c in range(64):
        s.data(colour(c * 7 + 1, c * 5 + 2, c * 3 + 3) if c % 16 else colour(c, c // 2, 1))
    # VSRAM
    s.set_addr('vsram', 0)
    s.data(0, 0)
    # tiles 0..63 at VRAM 0
    s.set_addr('vram', 0)

    def tile_words(t):
        ws = []
        for y in range(8):
            px = []
            for x in range(8):
                if t % 8 == 0:
                    p = (t // 8) & 15                    # solid tiles
                elif t % 8 == 1:
                    p = (x // 4) * 5 + 3                 # two halves (repeated groups)
                elif t % 8 == 2:
                    p = 14 if (x + y) % 3 == 0 else 15   # S/H operators in pal 3
                else:
                    p = (t * 7 + x * 3 + y * 5 + (x ^ y)) & 15
                px.append(p)
            ws.append((px[0] << 12) | (px[1] << 8) | (px[2] << 4) | px[3])
            ws.append((px[4] << 12) | (px[5] << 8) | (px[6] << 4) | px[7])
        return ws
    for t in range(64):
        s.data(*tile_words(t))
    # plane A @C000, 64x32
    s.set_addr('vram', 0xC000)
    for y in range(32):
        for x in range(64):
            t = (x + y * 3) % 64
            pal = ((x // 8) + (y // 4)) % 4
            pri = 1 if (x + y) % 5 == 0 else 0
            hf = 1 if x % 7 == 3 else 0
            vf = 1 if y % 6 == 2 else 0
            s.data((pri << 15) | (pal << 13) | (vf << 12) | (hf << 11) | t)
    # plane B @E000
    s.set_addr('vram', 0xE000)
    for y in range(32):
        for x in range(64):
            t = (x * 5 + y) % 64
            pal = (x // 4 + y) % 4
            pri = 1 if (x * y) % 7 == 1 else 0
            s.data((pri << 15) | (pal << 13) | t)
    # window @B000: a small band (used when reg 17/18 enable it)
    s.set_addr('vram', 0xB000)
    for y in range(32):
        for x in range(64):
            s.data((1 << 15) | (2 << 13) | ((x + y) % 64))
    # sprites @F800: 24 sprites, linked
    s.set_addr('vram', 0xF800)
    NS = 24
    for i in range(NS):
        y = 0x80 + 10 + i * 9
        x = 0x80 + 5 + i * 13
        size = (i % 4) << 2 | (i % 3)          # w,h in tiles - 1
        link = i + 1 if i + 1 < NS else 0
        pal = 3 if i % 3 == 0 else i % 4
        pri = 1 if i % 4 == 1 else 0
        s.data(y, (size << 8) | link, (pri << 15) | (pal << 13) | ((i * 3) % 64), x)
    # hscroll @FC00 (full screen)
    s.set_addr('vram', 0xFC00)
    s.data(0, 0)
    s.reg(1, 0x54)                              # display on
    loop = s.mark()

    # BGC DMA source: colour ramp at ROM DMASRC (filled below)
    DMALEN = 0x1800
    for f in range(F):
        h40 = (f % 32) < 16
        sh = (f // 8) % 2 == 1
        v30 = 60 <= f < 64
        ilace = 70 <= f < 74
        static = 40 <= f < 56
        r12 = (0x81 if h40 else 0x00) | (0x08 if sh else 0) | (0x06 if ilace else 0)
        r1 = 0x54 | (0x08 if v30 else 0)
        # ---- vblank part (after waiting line 0xE0 at the end of the previous frame)
        s.reg(12, r12)
        s.reg(1, r1)
        s.reg(7, (f * 3) % 64 if not static else 0x05)
        s.reg(15, 2)
        if not static:
            s.set_addr('vram', 0xFC00)
            s.data((f * 3) & 0x3ff, (-f) & 0x3ff)
            s.set_addr('vsram', 0)
            s.data((f // 2) & 0x3ff, (f * 2) & 0x3ff)
            # window on some frames
            s.reg(17, 0x05 if f % 9 == 4 else 0x00)
            s.reg(18, 0x83 if f % 11 == 7 else 0x00)
        # ---- active display
        if not static:
            s.wait(20 + 2 * (f % 3))
            s.set_addr('cram', 2 * (1 + f % 15))     # raster palette
            s.data(colour(f, f + 1, f + 2))
            s.wait(42)
            s.set_addr('cram', 2 * 17)
            s.data(colour(f + 3, 7 - f, f * 5), colour(f * 3, f, 2))
            if f % 5 == 0:                           # tile pattern mid-frame
                s.wait(60)
                s.set_addr('vram', 32 * 3)
                s.data(*[(f * 0x1111 + k * 0x0123) & 0xffff for k in range(16)])
            if f % 16 == 5:                          # mid-frame H mode switch
                s.wait(90)
                s.reg(12, r12 ^ 0x81)
            if f % 6 == 1:                           # SAT write mid-frame
                s.wait(100)
                s.set_addr('vram', 0xF800 + 8 * 2)
                s.data(0x80 + 100 + (f % 20))
            if f % 7 == 3:                           # S/H toggled mid-frame
                s.wait(108)
                s.reg(12, r12 ^ 0x08)
            s.wait(116)
            s.reg(7, (f * 5 + 9) % 64)               # bg colour mid-frame
            if f % 4 == 2:                           # BGC DMA, display off
                s.wait(124)
                s.reg(1, r1 & ~0x40)
                s.reg(7, 0x05)
                s.reg(15, 0)
                s.reg(19, DMALEN & 0xff)
                s.reg(20, (DMALEN >> 8) & 0xff)
                src = (0xDEAD00 >> 1)                # patched below
                s.ctrl(0x9500, 0x9600, 0x9700)       # src regs, patched below
                s.set_addr('cram', 0x0A, dma=True)
                s.reg(15, 2)
                s.wait(200)
                s.reg(1, r1)
            elif f % 3 == 0:                         # display off/on mid-frame
                s.wait(150 + 2 * (f % 5))
                s.reg(1, r1 & ~0x40)
                s.wait(170 + 2 * (f % 4))
                s.reg(1, r1)
            s.wait(190)
            s.set_addr('cram', 2 * 33)
            s.data(colour(f * 7, f * 2, f))
        s.wait(0xE0)
    s.jump(loop)

    ramp = bytearray()
    for k in range(DMALEN + 16):
        ramp += struct.pack('>H', colour(k, k >> 3, k >> 6))
    cartridge(out, b'FROG2000 VDP EDGE TEST', s.s, ramp)


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""dmaedge.py OUT.sfc [--variant N]

Writes a 32 KiB LoROM for the 65816 lockstep (test/lockstep.sh with
-DCPU_TRACE builds) that starts long general-purpose DMAs ($420B) on
scanlines around the end of the visible area.  dma.c runs the HBlank
processing that the DMA's cycles cross from inside the $420B write, so the
end of the frame (gfx.c sets finishedFrame) happens in the middle of a
main-CPU instruction; the generated main loop (patch 0004) must then leave
S9xMainLoop after that instruction, as cpuexec.c's -DLAGFIX loops do, and
not run on to the next event.  Of the gate ROMs only a few hit this
(a mutant that drops gen_sync()'s finishedFrame test diverges on
LZ77WRAMGFX and MonsterFarmJump; cpugen.c and the other extra ROMs miss it);
this ROM hits it within the first two frames.

Each pass: V-IRQ timer on line 200 + (counter & 31) (WAI with I set, then
$4211), DMA of $1000 + (counter & 7) * $400 bytes WRAM -> VRAM, a short
busy stretch, the backdrop colour from the counter.  --variant moves the
lines and sizes.  No ROM goes into the repository.
Only for the core in this directory: the DMAs reach into the picture, where a
Super NES refuses every write to picture memory (test/strict/strict.txt).
"""
import sys


def build(v):
    b = bytearray()
    labels, fix = {}, []

    def e(*x):
        b.extend(x)

    def w(x):
        b.extend((x & 0xff, (x >> 8) & 0xff))

    def lab(n):
        labels[n] = 0x8000 + len(b)

    def rel(op, n):
        e(op, 0)
        fix.append((len(b) - 1, n))

    lab('reset')
    e(0x78, 0x18, 0xfb)               # SEI; CLC; XCE
    e(0xc2, 0x10, 0xe2, 0x20)         # REP #$10; SEP #$20 (A 8, X/Y 16)
    e(0xa2); w(0x1fff); e(0x9a)       # LDX #$1FFF; TXS
    e(0xa9, 0x00, 0x48, 0xab)         # LDA #0; PHA; PLB
    e(0x9c); w(0x4200)                # STZ $4200
    e(0xa9, 0x0f, 0x8d); w(0x2100)    # display on
    e(0xa9, 0x80, 0x8d); w(0x2115)    # VMAIN: increment after $2119
    e(0xa9, 0x01, 0x8d); w(0x4300)    # DMAP0: mode 1 (2118/2119)
    e(0xa9, 0x18, 0x8d); w(0x4301)    # BBAD0: $2118
    e(0xa9, 0x7e, 0x8d); w(0x4304)    # A1B0: bank $7E
    e(0x64, 0x10)                     # STZ $10 (counter)
    lab('loop')
    # V-IRQ on line 200 + v*3 + (counter & 31)
    e(0xc2, 0x20, 0xa5, 0x10, 0x29); w(0x001f)    # REP #$20; LDA $10; AND #$1F
    e(0x18, 0x69); w(200 + 3 * v)                 # CLC; ADC #line
    e(0x8d); w(0x4209)                            # STA $4209/$420A
    e(0xe2, 0x20)
    e(0xad); w(0x4211)                # LDA $4211 (clear a stale flag)
    e(0xa9, 0x20, 0x8d); w(0x4200)    # V-IRQ enable
    e(0xcb)                           # WAI (I set: resumes, no IRQ taken)
    e(0xad); w(0x4211)                # ack
    e(0x9c); w(0x4200)                # timer off
    # DMA $1000 + (counter & 7) * $400 bytes from $7E:(counter * 8)
    e(0x9c); w(0x2116); e(0x9c); w(0x2117)
    e(0xc2, 0x20, 0xa5, 0x10, 0x0a, 0x0a, 0x0a, 0x8d); w(0x4302)   # A1T0
    e(0xa5, 0x10, 0x18, 0x69); w(v)   # LDA $10; CLC; ADC #v
    e(0x29); w(0x0007)
    for _ in range(10):
        e(0x0a)                       # ASL x10 (* $400)
    e(0x18, 0x69); w(0x1000)
    e(0x8d); w(0x4305)                # DAS0
    e(0xe2, 0x20)
    e(0xa9, 0x01, 0x8d); w(0x420b)    # MDMAEN: go (frame may end in here)
    # busy stretch right after the DMA, length from the counter
    e(0xc2, 0x20, 0xa5, 0x10, 0x29); w(0x000f)   # REP #$20; LDA $10; AND #$000F
    e(0xaa, 0xe2, 0x20)               # TAX; SEP #$20
    lab('busy')
    e(0xbd); w(0x0100)                # LDA $0100,X
    e(0x18, 0x65, 0x10)               # CLC; ADC $10
    e(0x9d); w(0x0100)                # STA $0100,X
    e(0xca)                           # DEX
    rel(0x10, 'busy')                 # BPL
    # backdrop colour from the counter
    e(0x9c); w(0x2121)
    e(0xa5, 0x10, 0x8d); w(0x2122)
    e(0x4a, 0x8d); w(0x2122)
    e(0xe6, 0x10)                     # INC $10
    e(0x4c); fix.append((len(b), 'loop:abs')); w(0)
    lab('rti')
    e(0x40)

    for pos, n in fix:
        if n.endswith(':abs'):
            a = labels[n[:-4]]
            b[pos] = a & 0xff
            b[pos + 1] = a >> 8
        else:
            d = labels[n] - (0x8000 + pos + 1)
            assert -128 <= d < 128
            b[pos] = d & 0xff
    rom = bytearray(b'\xea' * 0x8000)
    rom[0:len(b)] = b
    rom[0x7fc0:0x7fd5] = b'DMA FRAME EDGE TEST  '
    rom[0x7fd5:0x7fe0] = bytes((0x20, 0x00, 0x08, 0x00, 0x01, 0x33, 0x00, 0xff, 0xff, 0x00, 0x00))
    r, x = labels['rti'], labels['reset']
    for off in range(0x7fe4, 0x7ffc, 2):          # every vector -> RTI
        rom[off], rom[off + 1] = r & 0xff, r >> 8
    rom[0x7ffc], rom[0x7ffd] = x & 0xff, x >> 8    # RESET
    c = sum(rom) & 0xffff
    rom[0x7fde], rom[0x7fdf] = c & 0xff, c >> 8
    rom[0x7fdc], rom[0x7fdd] = (c ^ 0xffff) & 0xff, (c ^ 0xffff) >> 8
    return rom


def main(argv):
    out, v, i = None, 0, 0
    while i < len(argv):
        if argv[i] == '--variant':
            i += 1
            v = int(argv[i], 0)
        else:
            out = argv[i]
        i += 1
    if not out:
        sys.stderr.write(__doc__)
        return 2
    open(out, 'wb').write(build(v))
    print('%s: DMA frame-edge lockstep ROM (variant %d)' % (out, v))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""softreset.py OUT.sfc [--variant N]

32 KiB LoROM: the sound chip is reset (bit 7 of FLG, register 6C) after its registers were set (patch 0040).  On a real
chip that ends all voices, and every other register keeps its value.  The SPC700 writes one list of registers, with
the same pauses and equally many writes in every variant.  So the voice begins at the same moment in each and must sound
the same, sample by sample.  One voice, a square wave; left and right are different in the main volume, the voice's volume
and the echo's; the echo has feedback and a filter, and begins to write only when the voice does.
  0  no reset: what 1 to 4 and 7 are compared with
  1  everything is set; reset; nothing is written again
  2  as 1, and the main volume is written again, the same value, while the reset lasts
  3  as 1, and the main volume is written again after the reset
  4  main volume 0; reset; then the volume
  5  a voice sounds until the reset and is not begun again: silence
  6  as 5 without the reset: the voice goes on
  7  as 3, and all other registers are written again too, as Donkey Kong Country 2 and 3 do
  8  no reset, and the main volume is never written
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hdmaport import Asm  # noqa: E402

N = 32          # writes in each part
V = 2           # the voice
QUIET, RESET, PLAY, KEY, NOP = (0x6c, 0x20), (0x6c, 0xa0), (0x6c, 0x00), (0x4c, 1 << V), (0x1d, 0)
MAIN, ZERO = [(0x0c, 60), (0x1c, 256 - 35)], [(0x0c, 0), (0x1c, 0)]
REST = [(0x5c, 0), (0x2d, 0), (0x3d, 0), (0x5d, 2), (0x6d, 0x40), (0x7d, 2), (0x4d, 1 << V), (0x0d, 50), (0x2c, 40), (0x3c, 256 - 20)]
REST += [(i << 4 | 15, c) for i, c in enumerate((70, 30, 256 - 20, 10, 5, 256 - 5, 3, 1))]      # the echo's filter
REST += [(V << 4 | i, x) for i, x in ((0, 90), (1, 256 - 50), (2, 0), (3, 8), (4, 0), (5, 0), (7, 100))]


def writes(v):
    """five parts, a pause after each"""
    parts = [
        [QUIET] + REST + {4: ZERO, 8: []}.get(v, MAIN) + ([PLAY, KEY] if v in (5, 6) else []),
        [RESET if v in (1, 2, 3, 4, 5, 7) else PLAY if v == 6 else QUIET],
        MAIN if v in (2, 4) else [],
        [PLAY if v in (5, 6) else QUIET] + (MAIN if v in (3, 7) else []) + (REST if v == 7 else []),
        [PLAY] + ([] if v in (5, 6) else [KEY]),
    ]
    return [w for p in parts for w in p + [NOP] * (N - len(p))]


def spc(v):
    e = Asm(0x0200)
    e('wave', 'wave')                   # the directory: sample 0, begin and loop
    e.lab('wave')
    e(0xc3, 0x77, 0x77, 0x77, 0x77, 0x99, 0x99, 0x99, 0x99)
    e.lab('go')
    e(0x20, 0xcd, 0xef, 0xbd)           # CLRP; MOV X,#$EF; MOV SP,X
    e(0x8f, 16, 0xfa, 0x8f, 0x01, 0xf1)         # timer 0: 2 ms
    e(0xcd, 0)                          # MOV X,#0
    e.lab('part')
    e(0x8d, N)                          # MOV Y,#N
    e.lab('w')
    e(0xf5, 'regs', 0xc4, 0xf2, 0xf5, 'vals', 0xc4, 0xf3, 0x3d)   # MOV A,regs+X; MOV $F2,A; MOV A,vals+X; MOV $F3,A; INC X
    e.rel(0xfe, 'w')                    # DBNZ Y,w
    e(0x8d, 20)                         # 20 turns of the timer
    e.lab('t')
    e(0xe4, 0xfd)                       # MOV A,$FD
    e.rel(0xf0, 't')
    e.rel(0xfe, 't')
    e(0xc8, 5 * N)                      # CMP X,#5*N
    e.rel(0xd0, 'part')
    e.lab('end')
    e.rel(0x2f, 'end')
    w = writes(v)
    assert len(w) == 5 * N
    e.lab('regs')
    e(*[r for r, _ in w])
    e.lab('vals')
    e(*[x for _, x in w])
    return e.done(), e.labels['go']


def build(v):
    prog, go = spc(v)
    e = Asm(0x8000)
    # A 8 bits, X and Y 16 bits from here on
    e(0x78, 0x18, 0xfb, 0xc2, 0x10, 0xe2, 0x20, 0xa2, 0xff, 0x1f, 0x9a)    # SEI; CLC; XCE; REP; SEP; LDX #$1FFF; TXS
    e(0x9c, 0x00, 0x42, 0x9c, 0x0c, 0x42, 0xa9, 0x80, 0x8d, 0x00, 0x21)    # STZ $4200; STZ $420C; blank
    # the SPC700's program, by its start-up program
    e(0xa2, 0xaa, 0xbb)
    e.lab('i0')
    e(0xec, 0x40, 0x21)                 # CPX $2140
    e.rel(0xd0, 'i0')
    e(0xa2, 0x00, 0x02, 0x8e, 0x42, 0x21, 0xa9, 0x01, 0x8d, 0x41, 0x21, 0xa9, 0xcc, 0x8d, 0x40, 0x21)
    e.lab('i1')
    e(0xcd, 0x40, 0x21)
    e.rel(0xd0, 'i1')
    e(0xa2, 0x00, 0x00)
    e.lab('i2')
    e(0xbd, 'prog', 0x8d, 0x41, 0x21, 0x8a, 0x8d, 0x40, 0x21)   # LDA prog,X; STA $2141; TXA; STA $2140
    e.lab('i3')
    e(0xcd, 0x40, 0x21)
    e.rel(0xd0, 'i3')
    e(0xe8, 0xe0, len(prog) & 0xff, len(prog) >> 8)     # INX; CPX #len
    e.rel(0xd0, 'i2')
    e(0xa2, go & 0xff, go >> 8, 0x8e, 0x42, 0x21, 0x9c, 0x41, 0x21, 0xa9, (len(prog) + 1) & 0xff or 2, 0x8d, 0x40, 0x21)
    e.lab('end')
    e.rel(0x80, 'end')
    e.lab('rti')
    e(0x40)
    e.lab('prog')
    e(*prog)
    b = e.done()
    rom = bytearray(b'\xea' * 0x8000)
    rom[0:len(b)] = b
    rom[0x7fc0:0x7fd5] = b'RESET OF THE SOUND   '
    rom[0x7fd5:0x7fe0] = bytes((0x20, 0x00, 0x08, 0x00, 0x01, 0x33, 0x00, 0xff, 0xff, 0x00, 0x00))
    for off in range(0x7fe4, 0x7ffe, 2):
        rom[off:off + 2] = e.labels['rti'].to_bytes(2, 'little')
    rom[0x7ffc:0x7ffe] = (0x8000).to_bytes(2, 'little')
    c = sum(rom) & 0xffff
    rom[0x7fdc:0x7fe0] = (c ^ 0xffff).to_bytes(2, 'little') + c.to_bytes(2, 'little')
    return rom


def main(argv):
    v = 0
    if '--variant' in argv:
        i = argv.index('--variant')
        v = int(argv[i + 1])
        del argv[i:i + 2]
    if len(argv) != 1 or not 0 <= v <= 8:
        sys.stderr.write(__doc__)
        return 2
    with open(argv[0], 'wb') as f:
        f.write(build(v))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

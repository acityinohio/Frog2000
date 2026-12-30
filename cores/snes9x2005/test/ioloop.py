#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/ioloop.py KIND OUT.sfc   (KIND: apu | vram | hvb | ram)

Slow-bus-path microbenchmark ROMs (integration verifier), used for the
CPUTest/CPU/MSC explanation in README.md (Cost).  Each is a 32 KiB LoROM
that loops forever on one access pattern after enabling the display and NMI:
  apu   LDA $2140 ; CMP $2140 ; BRA   (APU port handshake polling)
  vram  STA $2118 ; STA $2119 ; BRA   (manual VRAM data-port writes)
  hvb   LDA $4212 ; BRA               (PPU status polling)
  ram   LDA $0010 ; INC ; STA $0010 ; BRA   (control: WRAM only, fast path)
Measure with the libinsn plugin, --warmup=300 --frames=0 and --frames=120,
base vs final frogbench (difference / 120 = insns per frame).
vram is only for the core in this directory: a Super NES refuses these writes
while the picture is on (test/strict/strict.txt).
"""
import sys
kind = sys.argv[1]; out = sys.argv[2]
ROM = bytearray(b'\xff' * 0x8000)
c = bytearray()
def e(*b):
    for x in b: c.append(x & 0xff)
e(0x78, 0x18, 0xFB, 0xC2, 0x30, 0xA2, 0xFF, 0x1F, 0x9A, 0xE2, 0x20)   # SEI CLC XCE REP#$30 LDX#$1FFF TXS SEP#$20
e(0xA9, 0x0F, 0x8D, 0x00, 0x21, 0xA9, 0x80, 0x8D, 0x00, 0x42)        # display on, NMI on
loop = 0x8000 + len(c)
if kind == 'hvb':      # LDA $4212 ; (any) ; BRA loop    (PPU status polling)
    e(0xAD, 0x12, 0x42, 0x80, 0xFB)
elif kind == 'apu':    # LDA $2140 ; CMP $2140 ; BRA  (APU port handshake polling)
    e(0xAD, 0x40, 0x21, 0xCD, 0x40, 0x21, 0x80, 0xF8)
elif kind == 'vram':   # STA $2118 ; STA $2119 ; BRA (manual VRAM writes)
    e(0x8D, 0x18, 0x21, 0x8D, 0x19, 0x21, 0x80, 0xF8)
elif kind == 'ram':    # LDA $0010 ; INC ; STA $0010 ; BRA  (control: RAM only)
    e(0xAD, 0x10, 0x00, 0x1A, 0x8D, 0x10, 0x00, 0x80, 0xF7)
nmi = 0x8000 + len(c); e(0x40)
ROM[:len(c)] = c
h = 0x7FC0; ROM[h:h+21] = b'FROGVFY IOLOOP       '; ROM[h+0x15] = 0x20; ROM[h+0x17] = 5; ROM[h+0x16]=0; ROM[h+0x18]=0
for a, v in {0xFFEA: nmi, 0xFFFC: 0x8000, 0xFFEE: nmi, 0xFFFA: nmi, 0xFFFE: nmi}.items():
    ROM[a-0x8000] = v & 0xff; ROM[a-0x8000+1] = v >> 8
open(out, 'wb').write(ROM)

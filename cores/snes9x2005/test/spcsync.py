#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""spcsync.py OUT.sfc [--variant N]

32 KiB LoROM for the SPC700 catch-up lockstep (0007, -DSPC_CATCHUP): the
SPC700 stays in its IPL port loop (idle detection on, so IAPU.APUExecuting
is cleared a few loop turns after each 65816 port access), and the 65816
writes a port, waits a variable number of cycles (so the SPC700's idle
stop falls at every point of the stretch), then, in turn: starts a DMA
(dma.c's sync point; variants 2 and 3: DMAs of 1-8 bytes, so the
SPC700's idle stop can fall just before the end of the DMA), waits for a V-IRQ with WAI (the idle loop), reads a
port, or nothing; and reads port 0 at the end of every pass.  Variants
16-23: a DMA probe (1-byte DMA right after the port write and a sweep of
delays, so the idle stop falls on each instruction before the DMA start).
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

    def jmp(op, n):
        e(op)
        fix.append((len(b), n + ':abs'))
        w(0)

    lab('reset')
    e(0x78, 0x18, 0xfb)               # SEI; CLC; XCE
    e(0xc2, 0x10, 0xe2, 0x20)         # REP #$10; SEP #$20
    e(0xa2); w(0x1fff); e(0x9a)       # LDX #$1FFF; TXS
    e(0xa9, 0x00, 0x48, 0xab)         # PLB = 0
    e(0x9c); w(0x4200)
    e(0xa9, 0x80, 0x8d); w(0x2100)    # forced blank
    e(0xa9, 0x80, 0x8d); w(0x2115)
    e(0xa9, 0x01, 0x8d); w(0x4300)
    e(0xa9, 0x18, 0x8d); w(0x4301)
    e(0xa9, 0x7e, 0x8d); w(0x4304)
    e(0x64, 0x10)                     # STZ $10
    if v >= 16:
        # DMA probe: 1-byte DMA preloaded; port write, (counter & 63) DEX/BNE
        # turns and (v & 7) NOPs, then the DMA start: the SPC700's idle stop
        # sweeps the instructions just before it
        e(0x9c); w(0x4302); e(0x9c); w(0x4303)
        lab('ploop')
        e(0xa9, 0x01, 0x8d); w(0x4305); e(0x9c); w(0x4306)   # (DAS counts down to 0)
        e(0xa5, 0x10, 0x8d); w(0x2141)            # LDA $10; STA $2141
        e(0xc2, 0x20, 0xa5, 0x10, 0x29); w(0x003f)
        e(0x1a, 0xaa, 0xe2, 0x20)                 # INC A; TAX; SEP #$20
        e(0xa9, 0x01)                             # LDA #1
        lab('pbusy')
        e(0xca)
        rel(0xd0, 'pbusy')
        e(*([0xea] * (v & 7)))
        e(0x8d); w(0x420b)                        # STA $420B
        e(0xad); w(0x2140)                        # LDA $2140
        e(0xa2); w(0x0200)                        # settle: X = $200
        lab('psettle')
        e(0xca)
        rel(0xd0, 'psettle')
        e(0xe6, 0x10)
        jmp(0x4c, 'ploop')
    lab('loop')
    e(0xa5, 0x10, 0x8d); w(0x2141 + (v & 1))      # LDA $10; STA $2141/2
    # delay: X = (counter * 5 + v) & $FF, DEX/BNE
    e(0xc2, 0x20, 0xa5, 0x10, 0x0a, 0x0a, 0x18, 0x65, 0x10, 0x18, 0x69); w(v + 1)
    e(0x29); w(0x00ff); e(0xaa, 0xe2, 0x20)
    lab('busy')
    e(0xca)
    rel(0xd0, 'busy')
    e(0xa5, 0x10, 0x29, 0x03)         # LDA $10; AND #3
    rel(0xf0, 'm0')
    e(0xc9, 0x01)
    rel(0xf0, 'm1')
    e(0xc9, 0x02)
    rel(0xf0, 'm2')
    jmp(0x4c, 'tail')
    lab('m0')
    e(0x9c); w(0x4302); e(0x9c); w(0x4303)
    if v & 2:                         # DMA of 1-8 bytes ((counter >> 2) & 7) + 1
        e(0xa5, 0x10, 0x4a, 0x4a, 0x29, 0x07, 0x1a, 0x8d); w(0x4305)
        e(0x9c); w(0x4306)
    else:                             # DMA $100 + (counter & $C) * $20 bytes
        e(0xa5, 0x10, 0x29, 0x0c, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x8d); w(0x4305)
        e(0xa9, 0x01, 0x8d); w(0x4306)
    e(0xa9, 0x01, 0x8d); w(0x420b)
    jmp(0x4c, 'tail')
    lab('m1')                         # V-IRQ on line 20 + (counter & $7F); WAI
    e(0xc2, 0x20, 0xa5, 0x10, 0x29); w(0x007f)
    e(0x18, 0x69); w(20 + v)
    e(0x8d); w(0x4209)
    e(0xe2, 0x20)
    e(0xad); w(0x4211)
    e(0xa9, 0x20, 0x8d); w(0x4200)
    e(0xcb)                           # WAI
    e(0xad); w(0x4211)
    e(0x9c); w(0x4200)
    jmp(0x4c, 'tail')
    lab('m2')
    e(0xad); w(0x2141)                # LDA $2141
    lab('tail')
    e(0xad); w(0x2140)                # LDA $2140
    e(0xe6, 0x10)                     # INC $10
    jmp(0x4c, 'loop')
    lab('rti')
    e(0x40)

    for pos, n in fix:
        if n.endswith(':abs'):
            a = labels[n[:-4]]
            b[pos] = a & 0xff
            b[pos + 1] = a >> 8
        else:
            d = labels[n] - (0x8000 + pos + 1)
            assert -128 <= d < 128, n
            b[pos] = d & 0xff
    rom = bytearray(b'\xea' * 0x8000)
    rom[0:len(b)] = b
    rom[0x7fc0:0x7fd5] = b'SPC CATCHUP SYNC TEST'
    rom[0x7fd5:0x7fe0] = bytes((0x20, 0x00, 0x08, 0x00, 0x01, 0x33, 0x00, 0xff, 0xff, 0x00, 0x00))
    r, x = labels['rti'], labels['reset']
    for off in range(0x7fe4, 0x7ffc, 2):
        rom[off], rom[off + 1] = r & 0xff, r >> 8
    rom[0x7ffc], rom[0x7ffd] = x & 0xff, x >> 8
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
    print('%s: SPC700 catch-up sync lockstep ROM (variant %d)' % (out, v))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

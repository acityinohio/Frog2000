#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""ppufuzz.py SEED OUT.sfc: random PPU, DMA, HDMA and APU programs, end to end (written by round 5's verifier; test/guard.sh): per frame a random block of PPU registers, VRAM/CGRAM/OAM DMA, up to 8
HDMA channels (all modes, direct/indirect, any B address incl. $2100/$2104/$2105/$2106/$2121/$2122/$2132/$2133/$2140-3/$2180),
random mid-frame register writes with delays, port traffic; an SPC700 program that plays random DSP writes (KON, noise, pitch
modulation, echo, FIR, gain/ADSR) from a table, paced by the timers, with port reads and polling loops.
Only for the core in this directory: it writes picture memory while the picture is on, which a Super NES refuses (test/strict/strict.txt)."""
import random, sys
seed = int(sys.argv[1]); R = random.Random(seed * 7919 + 5)
NF = 24                                       # frame blocks, one ROM bank each (banks 1..24)
rom = bytearray(0x100000)
b = bytearray(); L = {}; fx = []
def e(*x): b.extend(x)
def w(x): b.extend((x & 255, x >> 8 & 255))
def lab(n): L[n] = 0x8000 + len(b)
def rel(op, n): e(op, 0); fx.append((len(b) - 1, n, 0))
def ab(op, n): e(op); fx.append((len(b), n, 1)); w(0)
def ldai(v): e(0xa9, v & 255)
def stab(a): e(0x8d); w(a)
# ---- SPC program at $0400, DSP table $1000-$2FFF, dir $3000, samples random, echo $C000+
s = bytearray(); 
def S(*x): s.extend(x)
S(0xcd, 0xef, 0xbd)                           # mov x,#ef; mov sp,x
for a, v in ((0xfa, R.choice((8, 32, 80))), (0xfb, R.choice((3, 40))), (0xfc, R.randrange(1, 60)), (0xf1, 7), (0, 0), (1, 0x10)): S(0x8f, v, a)
S(0x8d, 0)                                    # mov y,#0
top = len(s)
S(0xf7, 0x00, 0xc4, 0xf2, 0x3a, 0x00, 0xf7, 0x00, 0xc4, 0xf3, 0x3a, 0x00)  # a=[0]+y; f2=a; incw 0; a=[0]+y; f3=a; incw 0
S(0xe4, 0x01, 0x68, 0x30, 0xd0, 3, 0x8f, 0x10, 1)   # a=1; cmp a,#30; bne; mov 1,#10
S(0xe4, 0xf4, 0x04, 0xf2, 0xc4, 0xf5)         # a=f4; or a,f2; f5=a
S(0xe4, 0xf3, 0xc4, 0xf6)                     # read back the DSP register -> port 2
S(0xe4, 0x00, 0x28, R.choice((6, 14, 30)), 0xd0, 4) # every few pairs: wait timer
S(0xe4, R.choice((0xfd, 0xfe, 0xff)), 0xf0, 0xfc)
S(0xe4, 0x00, 0x68, 0x80, 0xd0, 8)            # now and then: ENDX/ENVX to port 3, and a push/pop
S(0x8f, 0x7c, 0xf2, 0xe4, 0xf3, 0xc4, 0xf7, 0x2d, 0xae)
d = top - (len(s) + 3); S(0x5f, (0x400 + top) & 255, (0x400 + top) >> 8)
spc = bytearray(R.randbytes(0x10000)); spc[0x400:0x400 + len(s)] = s
for i in range(256):                          # directory
    a = 0x3400 + 9 * R.randrange(0, 700); l = a + 9 * R.randrange(0, 20)
    spc[0x3000 + i * 4:0x3004 + i * 4] = bytes((a & 255, a >> 8, l & 255, l >> 8))
for i in range(0x3400, 0x5000, 9):            # BRR headers: range mostly sane, end bit rare
    spc[i] = (R.randrange(0, 13) << 4) | (R.randrange(4) << 2) | (R.randrange(4) if R.random() < .06 else 0)
def dsp():
    k = R.random(); v = R.randrange(8) << 4
    if k < .10: return 0x4c, R.randrange(256)
    if k < .13: return 0x5c, R.randrange(256) & R.randrange(256)
    if k < .15: return 0x5c, 0
    if k < .30: return v | R.randrange(2), R.randrange(256)
    if k < .36: return v | 2, R.randrange(256)
    if k < .46: return v | 3, R.choice((0, 1, 2, 4, 8, 12, 16, 24, 63, R.randrange(256)))
    if k < .52: return v | 4, R.randrange(256)
    if k < .60: return v | 5, R.randrange(256)
    if k < .66: return v | 6, R.randrange(256)
    if k < .74: return v | 7, R.randrange(256)
    if k < .78: return R.choice((0x0c, 0x1c)), R.randrange(256)
    if k < .82: return R.choice((0x2c, 0x3c)), R.randrange(256)
    if k < .85: return 0x0d, R.randrange(256)
    if k < .88: return 0x2d, R.randrange(256)
    if k < .91: return 0x3d, R.randrange(256) & R.randrange(256)
    if k < .94: return 0x4d, R.randrange(256)
    if k < .95: return 0x7d, R.choice((0, 1, 2, 3, 5))
    if k < .985: return (R.randrange(8) << 4) | 0xf, R.choice((0, 127, R.randrange(256)))
    if k < .99: return 0x6c, R.randrange(32) | R.choice((0, 0x20, 0x40)) 
    if k < .992: return 0x6c, 0x80 | R.randrange(32)
    return R.randrange(128) & 0x7f, 0
t = bytearray()
for r, v in ((0x6c, 0x0f), (0x5d, 0x30), (0x6d, 0xc0), (0x7d, 2), (0x0c, 90), (0x1c, 100), (0x2c, 60), (0x3c, 50), (0x0f, 80), (0x1f, 20), (0x7f, 9)): t += bytes((r, v))
while len(t) < 0x2000: t += bytes(dsp())
for i in range(0, 0x2000, 2):
    if t[i] in (0x5d, 0x6d) and i > 30: t[i] = 0x4c
spc[0x1000:0x3000] = t
UPB = 25                                      # SPC image in banks 25,26 ($0400-$BFFF only, 47 KB)
img = spc[0x400:0x5000]
rom[UPB * 0x8000:UPB * 0x8000 + len(img)] = img
# ---- 65816
lab('reset'); e(0x78, 0x18, 0xfb, 0xc2, 0x10, 0xe2, 0x20, 0xa2); w(0x1fff); e(0x9a); ldai(0); e(0x48, 0xab)
e(0x9c); w(0x4200); ldai(0x8f); stab(0x2100)
# IPL upload
lab('w1'); e(0xad); w(0x2140); e(0xc9, 0xaa); rel(0xd0, 'w1')
ldai(0); stab(0x2142); ldai(4); stab(0x2143); ldai(1); stab(0x2141); ldai(0xcc); stab(0x2140)
lab('w2'); e(0xcd); w(0x2140); rel(0xd0, 'w2')
e(0xa9, 0, 0x85, 0x10, 0xa9, 0x80, 0x85, 0x11, 0xa9, UPB, 0x85, 0x12)   # [10] = ptr
e(0xa0); w(0); e(0xa2); w(len(img)); e(0x64, 0x14)     # Y=0 X=len count=0
lab('u1'); e(0xb7, 0x10); stab(0x2141); e(0xa5, 0x14); stab(0x2140)
lab('u2'); e(0xcd); w(0x2140); rel(0xd0, 'u2')
e(0xe6, 0x14, 0xc8, 0xc0); w(0x8000); rel(0xd0, 'u3'); e(0xa0); w(0); e(0xe6, 0x12)
lab('u3'); e(0xca); rel(0xd0, 'u1')
e(0xa5, 0x14, 0x1a, 0x1a); e(0xf0, 0xfd) ; stab(0x2f00)
ldai(0); stab(0x2142); stab(0x2141); ldai(4); stab(0x2143); e(0xa5, 0x14, 0x1a, 0x09, 0x02); stab(0x2140)
e(0x64, 0x20, 0xa9, 0x01, 0x85, 0x20)   # block bank
lab('frame')
lab('v0'); e(0xad); w(0x4212); rel(0x30, 'v0')
lab('v1'); e(0xad); w(0x4212); rel(0x10, 'v1')
e(0x9c); w(0x420c)
e(0xa5, 0x20, 0x48, 0xab)               # DB = block bank ($8000+ data, registers visible in low half)
ldai(0x8f); stab(0x2100)
# registers: 80 pairs addrlow,val at $8000
e(0xa2); w(0)
lab('r1'); e(0xbd); w(0x8000); e(0x85, 0x30, 0xa9, 0x21, 0x85, 0x31, 0xbd); w(0x8001); e(0x92, 0x30, 0xe8, 0xe8, 0xe0); w(160); rel(0xd0, 'r1')
# 3 DMAs: 12 byte records at $8100: vmain, addr l h, p, b, a l h, bank, n l h
e(0xa2); w(0)
lab('d1')
for i, a in enumerate((0x2115, 0x2116, 0x2117, 0x4300, 0x4301, 0x4302, 0x4303, 0x4304, 0x4305, 0x4306)): e(0xbd); w(0x8100 + i); stab(a)
e(0x9c); w(0x2121); e(0x9c); w(0x2102); e(0x9c); w(0x2103)
ldai(1); stab(0x420b)
e(0xc2, 0x20, 0x8a, 0x18, 0x69); w(16); e(0xaa, 0xe2, 0x20, 0xe0); w(64); rel(0xd0, 'd1')
# HDMA channels: $8180.. 7 bytes each to $43x0-43x4, 43x7
for ch in range(8):
    for i, r in enumerate((0, 1, 2, 3, 4, 7)): e(0xad); w(0x8180 + ch * 8 + i); stab(0x4300 + ch * 16 + r)
e(0xad); w(0x81f0); stab(0x2100)
e(0xad); w(0x81f1); stab(0x420c)
# mid-frame writes: 60 records of 4 at $8200: delay, addrlow, val, port
e(0xa2); w(0)
lab('m1'); e(0xbc); w(0x8200)           # LDY delay (16 bit: delay, addrlow)
e(0xc2, 0x20, 0x98, 0x29); w(0xff); e(0xa8, 0xe2, 0x20, 0xc8)
lab('m2'); e(0x88); rel(0xd0, 'm2')
e(0xbd); w(0x8201); e(0x85, 0x30, 0xbd); w(0x8202); e(0x92, 0x30)
e(0xad); w(0x2141); e(0xad); w(0x2142); e(0x4d); w(0x2143); e(0x85, 0x40)
e(0xe8, 0xe8, 0xe8, 0xe8, 0xe0); w(240); rel(0xd0, 'm1')
e(0xad); w(0x213e); e(0x8d); w(0x2141 - 1)   # range/time over -> SPC port 0
e(0xa5, 0x20, 0x1a, 0xc9, NF + 1); rel(0xd0, 'n1'); ldai(1); lab('n1'); e(0x85, 0x20)
ldai(0); e(0x48, 0xab); ab(0x4c, 'frame')
lab('rti'); e(0x40)
for p, n, a in fx:
    if a: b[p], b[p + 1] = L[n] & 255, L[n] >> 8
    else:
        q = L[n] - (0x8000 + p + 1); assert -128 <= q < 128, n; b[p] = q & 255
rom[:len(b)] = b
HREG = [0x00] * 3 + [5, 5, 6, 6, 7, 8, 0xb, 0xc] + list(range(0x0d, 0x15)) * 2 + [0x1a] + list(range(0x1b, 0x21)) + [0x21] * 3 + [0x22] * 2 + list(range(0x23, 0x33)) + \
       [0x26, 0x27, 0x28, 0x32, 0x32, 0x32, 0x33, 0x01, 0x02, 0x04, 0x15, 0x19, 0x40, 0x41, 0x43, 0x80, 0x0c, 0x14, 0x1f, 0x1c, 0x2f, 0x31]
hires = seed % 4 == 3
def rv(r):
    v = R.randrange(256)
    if r == 0: v = R.choice((15, 15, 15, 8, 3, 0x80, 0x8f, R.randrange(16)))
    if r == 5: v = (v & 0xf8) | R.choice((0, 1, 1, 1, 2, 3, 4, 7, 7) + ((5, 6, 5) if hires else ()))
    if r == 6: v = v if R.random() < .3 else 0
    if r == 0x33: v = R.choice((0, 0, 0x40, 4, 2, 8 if hires else 0, 1 if hires else 0, 3 if hires else 2))
    if r in (0x2c, 0x2d): v |= R.choice((0, 0x10, 0x11, 0x13))
    if r == 0x31: v = R.choice((0, v, v))
    return v
for f in range(NF):
    o = 0x8000 * (f + 1); B = bytearray(R.randbytes(0x8000))
    regs = [r for r in range(1, 0x34) if r not in (2, 3, 4, 0x15, 0x16, 0x17, 0x18, 0x19, 0x21, 0x22)]
    regs += list(range(0x0d, 0x15)) + list(range(0x1b, 0x21)); R.shuffle(regs)
    regs = ([r for r in regs for _ in (0,)] + [0x2c] * 80)[:80]
    B[0:160] = b''.join(bytes((r, rv(r))) for r in regs)
    for i, (p, bb, n) in enumerate(((R.choice((1, 1, 0, 1)), 0x18, R.choice((2048, 4096, 1002, 6))), (1, 0x18, R.choice((512, 3000, 34))), (0, 0x22, 512), (0, 0x04, 544))):
        va = R.randrange(0x8000) if R.random() < .5 else R.choice((0, 0x1000, 0x7ff0, 0xfff8, 0x7000)); src = R.randrange(0x9000, 0xe000)
        B[0x100 + i * 16:0x10a + i * 16] = bytes((R.choice((0x80, 0x80, 0x80, 0, 0x81, 0x84, 0x8c)), va & 255, va >> 8, p, bb, src & 255, src >> 8, f + 1, n & 255, n >> 8))
    for ch in range(8):
        m = R.choice((0, 1, 2, 2, 3, 3, 4, 5, 6, 7)) | R.choice((0, 0, 0x40)); a = R.randrange(0x9000, 0xf000); r = R.choice(HREG)
        B[0x180 + ch * 8:0x186 + ch * 8] = bytes((m, r, a & 255, a >> 8, f + 1, f + 1 if R.random() < .9 else R.choice((0x7e, 0x7f, f + 1))))
        p = a - 0x8000                        # line counts: mostly short, both kinds; $2100 data mostly bright
        for _ in range(24):
            if p > 0x7f00: break
            c = R.choice((1, 2, 3, 8, 20, 0x81, 0x83, 0x90, 0xa0, 0x80, R.randrange(1, 256))); B[p] = c; p += 1
            if m & 0x40:
                q = R.randrange(0x9000, 0xf000); B[p], B[p + 1] = q & 255, q >> 8; p += 2
            else:
                n = (1, 2, 2, 4, 4, 4, 2, 4)[m & 7] * ((c & 127) if c & 128 else 1)
                if r == 0:
                    for k in range(n): B[min(p + k, 0x7fff)] = rv(0)
                if R.random() < .4:           # repeated values (class 1: no change)
                    for k in range(n): B[min(p + k, 0x7fff)] = B[min(p, 0x7fff)]
                p += n
    B[0x1f0] = rv(0) & 0x7f; B[0x1f1] = R.choice((0xff, 0xff, R.randrange(256), 0))
    for i in range(60):
        r = R.choice(HREG + [0x02, 0x03, 0x04, 0x04, 0x18, 0x19, 0x16, 0x00, 0x00, 0x22, 0x22])
        B[0x200 + i * 4:0x203 + i * 4] = bytes((R.choice((1, 5, 40, R.randrange(1, 150))), r, rv(r)))
    rom[o:o + 0x8000] = B
rom[0x7fc0:0x7fd5] = b'VERIFY1 PPU APU FUZZ '
rom[0x7fd5:0x7fe0] = bytes((0x20, 0, 0x0a, 0, 1, 0x33, 0, 0xff, 0xff, 0, 0))
for q in range(0x7fe4, 0x8000, 2): rom[q], rom[q + 1] = L['rti'] & 255, L['rti'] >> 8
rom[0x7ffc], rom[0x7ffd] = L['reset'] & 255, L['reset'] >> 8
c = sum(rom) & 0xffff; rom[0x7fde], rom[0x7fdf] = c & 255, c >> 8; rom[0x7fdc], rom[0x7fdd] = (c ^ 0xffff) & 255, (c ^ 0xffff) >> 8
open(sys.argv[2], 'wb').write(rom)

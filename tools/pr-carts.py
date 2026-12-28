#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/pr-carts.py [FOLDER]: small cartridges with a battery, made here, for tools/pr-speed.py and test/pr-saves.py.

Hardly any free game for the NES, the Game Boy, the Master System, the Game Gear or the PC Engine saves something, and each
kind of cartridge switches its memory on in another way.  So we make one of every kind: 8 KiB of memory with a battery (PC Engine: 2 KiB, a quarter of everything below), on a
board that the emulators know.  (QuickNES has no such memory for boards without a mapper and for MMC5.)  At the start the
program looks for the save it knows:
  0-3 "FROG"   4 how often it was started   5 a 1 when a byte of 0x100-0xfff was wrong   0x100-0xfff a known pattern
and writes a new one if there is none.  Then it plays: a value that depends on the buttons goes to a new place of
0x1000-0x1fff in every frame, is read again and decides about colour, scrolling and sound.  So whatever goes wrong with this
memory can be seen, heard, and read in the file.  sound(save) tells what is wrong with a file.
"""
import os
import sys

# What the programs write follows from the buttons and does not repeat for 256 frames: value = 5 * value + 2 * buttons + 53.
SIZE = 8192


def pattern(a):
    return (a & 255 ^ a >> 8 & 15 ^ 0x5a) & 255


def sound(save):
    """what is wrong with the battery memory of one of these cartridges, or None"""
    size = min(len(save), SIZE)
    if size not in (2048, SIZE) or save[:4] != b'FROG':
        return 'the save of the game is gone'
    if save[5] or not save[4]:
        return 'the game did not find its save as it was'
    wrong = [a for a in range(0x100, size // 2) if save[a] != pattern(a)]
    if wrong:
        return f'{len(wrong)} bytes of the save are wrong, the first at {wrong[0]}'
    return None if len(set(save[size // 2:size])) > 8 else 'the game could not write'


def assemble(rows, org, ops, high):
    """rows of 'label:' or (name, operand); an operand is a number, a label, '<label' or '>label'"""
    where = {}
    for turn in (0, 1):
        out = bytearray()
        for r in rows:
            if isinstance(r, str):
                where[r] = org + len(out)
                continue
            if isinstance(r, bytes):
                out += r
                continue
            code, n = ops[r[0]]
            v = r[1] if len(r) > 1 else 0
            if isinstance(v, str):
                k = where.get(v.lstrip('<>'), org)
                v = k & 255 if v[0] == '<' else k >> 8 if v[0] == '>' else k
            out += code
            if n == 'r':
                d = v - org - len(out) - 1
                if turn and not -128 <= d < 128:
                    raise ValueError(f'{r} is too far')
                out.append(d & 255)
            elif n:
                out += v.to_bytes(n, 'little')
    if len(out) > high:
        raise ValueError('the program is too long')
    return out, where


# ---- NES --------------------------------------------------------------------------------------------------------------
NES_OPS = {k: (bytes([c]), n) for k, c, n in (
    ('sei', 0x78, 0), ('cld', 0xd8, 0), ('txs', 0x9a, 0), ('tax', 0xaa, 0), ('tay', 0xa8, 0), ('txa', 0x8a, 0), ('tya', 0x98, 0), ('inx', 0xe8, 0),
    ('iny', 0xc8, 0), ('dex', 0xca, 0), ('rts', 0x60, 0), ('rti', 0x40, 0), ('clc', 0x18, 0), ('lsr', 0x4a, 0), ('asl', 0x0a, 0),
    ('pha', 0x48, 0), ('pla', 0x68, 0), ('lda#', 0xa9, 1), ('ldx#', 0xa2, 1), ('ldy#', 0xa0, 1), ('and#', 0x29, 1), ('ora#', 0x09, 1),
    ('eor#', 0x49, 1), ('adc#', 0x69, 1), ('cmp#', 0xc9, 1), ('cpx#', 0xe0, 1), ('ldaz', 0xa5, 1), ('staz', 0x85, 1), ('incz', 0xe6, 1),
    ('eorz', 0x45, 1), ('adcz', 0x65, 1), ('cmpz', 0xc5, 1), ('rolz', 0x26, 1), ('lda', 0xad, 2), ('sta', 0x8d, 2), ('ldax', 0xbd, 2),
    ('bit', 0x2c, 2), ('inc', 0xee, 2), ('jmp', 0x4c, 2), ('jsr', 0x20, 2), ('lda)y', 0xb1, 1), ('sta)y', 0x91, 1),
    ('bne', 0xd0, 'r'), ('beq', 0xf0, 'r'), ('bpl', 0x10, 'r'))}


def serial(at, v):
    """a register of MMC1: five writes of one bit"""
    return [(at, v >> k & 1) for k in range(5)]


# mapper: what switches the memory on and gives the picture its tiles
BOARDS = {'mmc1': (1, [(0x8000, 0x80)] + serial(0x8000, 0x0e) + serial(0xe000, 0)), 'mmc3': (4, [(0xa001, 0x80)]),
          'mmc4': (10, [(0xa000, 0), (0xf000, 1)]), 'n163': (19, [(0xf800, 0x40), (0xe000, 0), (0xf000, 0)]),
          'vrc4': (23, [(0x9002, 1), (0x9008, 1)]), 'vrc6': (24, [(0xb003, 0xa0)]), 'fme7': (69, [(0x8000, 8), (0xa000, 0xc0)]),
          'vrc7': (85, [(0xe000, 0x80)])}


def nes(board):
    mapper, regs = BOARDS[board]
    F, PAD, SEED, P, Q = 0x10, 0x11, 0x12, 0x20, 0x22
    rows = ['reset', ('sei',), ('cld',), ('ldx#', 255), ('txs',), ('lda#', 0), ('sta', 0x2000), ('sta', 0x2001), ('sta', 0x4010),
            ('staz', F), ('staz', PAD), ('staz', P), ('staz', Q)]
    for a, v in regs:
        rows += [('lda#', v), ('sta', a)]
    rows += ['w1', ('bit', 0x2002), ('bpl', 'w1'), 'w2', ('bit', 0x2002), ('bpl', 'w2')]
    # is the save there?
    rows += [('ldx#', 0), 'magic', ('ldax', 0x6000), ('jsr', 'letter'), ('bne', 'fresh'), ('inx',), ('cpx#', 4),
             ('bne', 'magic'), ('inc', 0x6004), ('lda#', 0x61), ('staz', P + 1), ('ldy#', 0), 'check', ('jsr', 'known'),
             ('staz', Q + 1), ('lda)y', P), ('cmpz', Q + 1), ('beq', 'good'), ('lda#', 1), ('sta', 0x6005), 'good', ('iny',), ('bne', 'check'),
             ('incz', P + 1), ('ldaz', P + 1), ('cmp#', 0x70), ('bne', 'check'), ('jmp', 'go')]
    rows += ['fresh', ('lda#', 0x60), ('staz', P + 1), ('ldy#', 0), 'fill', ('jsr', 'known'), ('sta)y', P), ('iny',), ('bne', 'fill'),
             ('incz', P + 1), ('ldaz', P + 1), ('cmp#', 0x70), ('bne', 'fill')]
    for k, v in enumerate(b'FROG' + bytes([1, 0])):
        rows += [('lda#', v), ('sta', 0x6000 + k)]
    rows += ['zero', ('lda#', 0), ('sta)y', P), ('iny',), ('bne', 'zero'), ('incz', P + 1), ('ldaz', P + 1), ('cmp#', 0x80), ('bne', 'zero')]
    # colours, a picture out of the save, sound
    rows += ['go', ('lda#', 0x3f), ('sta', 0x2006), ('lda#', 0), ('sta', 0x2006), ('ldx#', 0), 'pal', ('txa',), ('ora#', 0x10), ('sta', 0x2007),
             ('inx',), ('cpx#', 32), ('bne', 'pal'), ('lda#', 0x20), ('sta', 0x2006), ('lda#', 0), ('sta', 0x2006), ('ldx#', 0),
             'name', ('ldax', 0x6100), ('sta', 0x2007), ('ldax', 0x6000), ('sta', 0x2007), ('ldax', 0x7000), ('sta', 0x2007), ('inx',),
             ('bne', 'name'), ('lda#', 15), ('sta', 0x4015), ('lda#', 0xbf), ('sta', 0x4000), ('lda#', 0x90), ('sta', 0x2000), ('lda#', 0x1e),
             ('sta', 0x2001), 'loop', ('jmp', 'loop')]
    # one frame
    rows += ['nmi', ('incz', F), ('lda#', 1), ('sta', 0x4016), ('lda#', 0), ('sta', 0x4016), ('ldx#', 8), 'pad', ('lda', 0x4016), ('lsr',),
             ('rolz', PAD), ('dex',), ('bne', 'pad'), ('ldaz', F), ('lsr',), ('lsr',), ('lsr',), ('lsr',), ('ora#', 0x70), ('staz', Q + 1),
             ('ldaz', F), ('asl',), ('asl',), ('asl',), ('adcz', F), ('tay',), ('ldaz', SEED), ('asl',), ('asl',), ('clc',),
             ('adcz', SEED), ('clc',), ('adcz', PAD), ('clc',), ('adcz', PAD), ('clc',), ('adc#', 0x35), ('staz', SEED),
             ('sta)y', Q), ('lda)y', Q), ('tax',), ('lda#', 0x3f), ('sta', 0x2006), ('lda#', 0), ('sta', 0x2006), ('txa',), ('and#', 0x3f),
             ('sta', 0x2007), ('lda#', 0), ('sta', 0x2006), ('sta', 0x2006), ('txa',), ('sta', 0x2005), ('sta', 0x2005), ('sta', 0x4002),
             ('and#', 3), ('sta', 0x4003), 'irq', ('rti',)]
    rows += ['known', ('ldaz', P + 1), ('and#', 15), ('staz', SEED), ('tya',), ('eorz', SEED), ('eor#', 0x5a), ('rts',)]
    rows += ['letter', ('staz', SEED), ('ldax', 'text'), ('eorz', SEED), ('rts',), 'text', b'FROG']
    code, at = assemble(rows, 0xe000, NES_OPS, 0x1f00)
    bank = bytearray(code.ljust(0x2000, b'\xea'))
    for k, n in enumerate(('nmi', 'reset', 'irq')):
        bank[0x1ffa + 2 * k:0x1ffc + 2 * k] = at[n].to_bytes(2, 'little')
    chars = bytes((k * 37 ^ k >> 4) & 255 for k in range(0x2000))
    prg = 4 if mapper else 2            # of 8 KiB, all the same: it does not matter which bank is where
    return b'NES\x1a' + bytes([prg // 2, 1, (mapper & 15) << 4 | 2, mapper & 240]) + bytes(8) + bytes(bank) * prg + chars


# ---- Game Boy ------------------------------------------------------------------------------------------------------------
GB_OPS = {k: (bytes([c]) if c < 256 else bytes([c >> 8, c & 255]), n) for k, c, n in (
    ('di', 0xf3, 0), ('ei', 0xfb, 0), ('halt', 0x76, 0), ('nop', 0, 0), ('ld a,', 0x3e, 1), ('ld b,', 0x06, 1), ('ld sp,', 0x31, 2),
    ('ld hl,', 0x21, 2), ('ld de,', 0x11, 2), ('ld a,(', 0xfa, 2), ('ld (),a', 0xea, 2), ('ldh (),a', 0xe0, 1), ('ldh a,(', 0xf0, 1),
    ('ld a,(hl)', 0x7e, 0), ('ld a,(hl+)', 0x2a, 0), ('ld (hl+),a', 0x22, 0), ('ld (hl),a', 0x77, 0), ('ld a,(de)', 0x1a, 0),
    ('inc de', 0x13, 0), ('inc hl', 0x23, 0), ('ld a,h', 0x7c, 0), ('ld a,l', 0x7d, 0), ('ld h,a', 0x67, 0), ('ld l,a', 0x6f, 0),
    ('ld b,a', 0x47, 0), ('ld a,b', 0x78, 0), ('ld c,a', 0x4f, 0), ('xor c', 0xa9, 0), ('xor b', 0xa8, 0), ('cp b', 0xb8, 0), ('xor', 0xee, 1), ('and', 0xe6, 1),
    ('or', 0xf6, 1), ('add', 0xc6, 1), ('add a,a', 0x87, 0), ('add c', 0x81, 0), ('add b', 0x80, 0), ('cp', 0xfe, 1), ('cp (hl)', 0xbe, 0), ('inc a', 0x3c, 0), ('swap a', 0xcb37, 0),
    ('jr nz', 0x20, 'r'), ('jr z', 0x28, 'r'), ('jr c', 0x38, 'r'), ('jr', 0x18, 'r'), ('jp', 0xc3, 2), ('call', 0xcd, 2), ('ret', 0xc9, 0), ('reti', 0xd9, 0))}
# kind of cartridge in the head, and whether it is for the Game Boy Color
CARTS = {'mbc1.gb': (0x03, 0), 'mbc3.gb': (0x13, 0), 'mbc5.gb': (0x1b, 0), 'mbc5.gbc': (0x1b, 0x80), 'mbc3.gbc': (0x10, 0x80)}


def gb(name):
    kind, colour = CARTS[name]
    frame, seed, pad = 0xc000, 0xc001, 0xc002
    rows = ['start', ('di',), ('ld sp,', 0xdff0), 'off', ('ldh a,(', 0x44), ('cp', 145), ('jr nz', 'off'), ('ld a,', 0), ('ldh (),a', 0x40),
            ('ld (),a', frame), ('ld (),a', seed), ('ld (),a', pad), ('ld a,', 10), ('ld (),a', 0), ('ld a,', 0), ('ld (),a', 0x4000)]
    if kind == 3:
        rows += [('ld a,', 0), ('ld (),a', 0x6000)]
    rows += [('ld hl,', 0xa000), ('ld de,', 'text'), 'magic', ('ld a,(de)',), ('cp (hl)',), ('jr nz', 'fresh'), ('inc de',), ('inc hl',),
             ('ld a,l',), ('cp', 4), ('jr nz', 'magic'), ('ld a,(hl)',), ('inc a',), ('ld (hl),a',), ('ld hl,', 0xa100),
             'check', ('call', 'known'), ('cp (hl)',), ('jr z', 'good'), ('ld a,', 1), ('ld (),a', 0xa005), 'good', ('inc hl',), ('ld a,h',),
             ('cp', 0xb0), ('jr nz', 'check'), ('jp', 'go'), 'fresh', ('ld hl,', 0xa000), 'fill', ('call', 'known'), ('ld (hl+),a',), ('ld a,h',),
             ('cp', 0xb0), ('jr nz', 'fill'), 'zero', ('ld a,', 0), ('ld (hl+),a',), ('ld a,h',), ('cp', 0xc0), ('jr nz', 'zero')]
    for k, v in enumerate(b'FROG' + bytes([1, 0])):
        rows += [('ld a,', v), ('ld (),a', 0xa000 + k)]
    rows += ['go', ('ld hl,', 0x8000), 'tiles', ('ld a,l',), ('swap a',), ('xor', 0x35), ('ld (hl+),a',), ('ld a,h',), ('cp', 0x98), ('jr nz', 'tiles'),
             ('ld de,', 0xa000), 'map', ('ld a,(de)',), ('ld (hl+),a',), ('inc de',), ('ld a,h',), ('cp', 0x9c), ('jr nz', 'map')]
    if colour:
        rows += [('ld a,', 0x80), ('ldh (),a', 0x68), ('ld b,', 0), 'pal', ('ld a,b',), ('add', 0x47), ('ld b,a',), ('ldh (),a', 0x69), ('cp', 0xc0),
                 ('jr nz', 'pal')]
    for r, v in ((0x26, 0x80), (0x25, 0xff), (0x24, 0x77), (0x11, 0x80), (0x12, 0xf0), (0x47, 0xe4), (0xff, 1), (0x40, 0x91)):
        rows += [('ld a,', v), ('ldh (),a', r)]
    rows += [('ei',), 'loop', ('halt',), ('nop',), ('jr', 'loop')]
    rows += ['frame', ('ld a,', 0x10), ('ldh (),a', 0), ('ldh a,(', 0), ('ldh a,(', 0), ('and', 15), ('ld b,a',), ('ld a,', 0x20), ('ldh (),a', 0),
             ('ldh a,(', 0), ('ldh a,(', 0), ('and', 15), ('swap a',), ('xor b',), ('ld (),a', pad), ('ld b,a',), ('ld a,(', seed), ('ld c,a',), ('add a,a',), ('add a,a',),
             ('add c',), ('add b',), ('add b',), ('add', 0x35), ('ld (),a', seed), ('ld b,a',), ('ld a,(', frame), ('inc a',), ('ld (),a', frame), ('ld l,a',), ('swap a',),
             ('and', 15), ('or', 0xb0), ('ld h,a',), ('ld a,b',), ('ld (hl),a',), ('ld a,(hl)',), ('ldh (),a', 0x43), ('ldh (),a', 0x42),
             ('ldh (),a', 0x47), ('ldh (),a', 0x13), ('and', 7), ('or', 0x80), ('ldh (),a', 0x14), ('reti',)]
    rows += ['known', ('ld a,h',), ('and', 15), ('ld c,a',), ('ld a,l',), ('xor c',), ('xor', 0x5a), ('ret',), 'text', b'FROG']
    code, at = assemble(rows, 0x150, GB_OPS, 0x3e00)
    rom = bytearray(0x8000)
    rom[0x40:0x43] = b'\xc3' + at['frame'].to_bytes(2, 'little')
    rom[0x100:0x104] = b'\x00\xc3\x50\x01'
    rom[0x134:0x13c] = b'FROGTEST'
    rom[0x143], rom[0x147], rom[0x148], rom[0x149] = colour, kind, 0, 2
    rom[0x150:0x150 + len(code)] = code
    rom[0x14d] = -sum(x + 1 for x in rom[0x134:0x14d]) & 255
    rom[0x14e:0x150] = (sum(rom) & 0xffff).to_bytes(2, 'big')
    return bytes(rom)


# ---- Mega Drive ----------------------------------------------------------------------------------------------------------
def words(text, org):
    """68000 code: hexadecimal words, 'name:' for a place, '>name' for a word with the way to it"""
    parts, where = text.split(), {}
    at = org
    for p in parts:
        if p.endswith(':'):
            where[p[:-1]] = at
        else:
            at += 2
    out = bytearray()
    for p in parts:
        if p.startswith('>'):
            out += (where[p[1:]] - org - len(out) & 0xffff).to_bytes(2, 'big')
        elif not p.endswith(':'):
            out += bytes.fromhex(p)
    return out, where


MD = """
46fc 2700  41f9 0020 0000  0c90 4652 4f47  6600 >fresh          # is the save there?
5228 0004  43e8 0100  343c 0100
check: 6100 >known  b219  6700 >good  117c 0001 0005
good: 5242  0c42 1000  6600 >check  6000 >go
fresh: 43d0  343c 0000
fill: 6100 >known  12c1  5242  0c42 1000  6600 >fill
zero: 4219  5242  0c42 2000  6600 >zero  20bc 4652 4f47  317c 0100 0004
go: 45f9 00c0 0004  47f9 00c0 0000                              # the picture chip: registers, tiles, map, colours
34bc 8004  34bc 8164  34bc 8230  34bc 8407  34bc 8700  34bc 8aff  34bc 8b00  34bc 8c81  34bc 8d3f  34bc 8f02  34bc 9001
24bc 4000 0000  363c 0fff
tiles: 3682  0642 3571  51cb >tiles  24bc 4000 0003  43d0  363c 07ff
map: 3019  0240 007f  3680  51cb >map  24bc c000 0000  363c 003f
pal: 3682  0642 0357  51cb >pal
13fc 0040 00a1 0009  13fc 0040 00a1 0003  13fc 0090 00c0 0011  7c00  7e00  46fc 2000
loop: 60fe
frame: 1a39 00a1 0003  5247  1006  e508  dc00  dc05  dc05  0606 0035              # buttons, counter, a value of both
3007  c0fc 0025  0240 0fff  43f9 0020 1000  1386 0000  1831 0000
24bc c000 0000  3684  24bc 4000 0010  3684                      # colour and scrolling from what was read
1004  0200 000f  0000 0080  13c0 00c0 0011  1004  0200 003f  13c0 00c0 0011  3012  4e73
known: 3202  e049  0201 000f  b501  0a01 005a  4e75
"""


def md():
    code, at = words('\n'.join(r.split('#')[0] for r in MD.split('\n')), 0x200)
    rom = bytearray(0x8000)
    for k in range(2, 64):
        rom[4 * k:4 * k + 4] = at['loop'].to_bytes(4, 'big')
    rom[0:8] = (0xfffe00).to_bytes(4, 'big') + (0x200).to_bytes(4, 'big')
    rom[0x78:0x7c] = at['frame'].to_bytes(4, 'big')
    rom[0x100:0x200] = b' ' * 256
    rom[0x100:0x120] = b'SEGA GENESIS    (C)FROG 2026.DEC'  # the first four letters say what kind of program it is
    rom[0x120:0x129] = b'FROG TEST'
    rom[0x1b0:0x1bc] = b'RA\xe0\x20' + (0x200000).to_bytes(4, 'big') + (0x200000 + SIZE - 1).to_bytes(4, 'big')
    rom[0x1f0:0x1f3] = b'JUE'
    rom[0x200:0x200 + len(code)] = code
    return bytes(rom)


# ---- Master System and Game Gear -----------------------------------------------------------------------------------------
Z80_OPS = {k: (bytes.fromhex(c), n) for k, c, n in (
    ('di', 'f3', 0), ('ei', 'fb', 0), ('im1', 'ed56', 0), ('halt', '76', 0), ('reti', 'ed4d', 0), ('retn', 'ed45', 0), ('ret', 'c9', 0),
    ('ld a,', '3e', 1), ('ld b,', '06', 1), ('ld c,', '0e', 1), ('ld bc,', '01', 2), ('ld de,', '11', 2), ('ld hl,', '21', 2), ('ld sp,', '31', 2),
    ('ld a,(', '3a', 2), ('ld (),a', '32', 2), ('ld a,(hl)', '7e', 0), ('ld (hl),a', '77', 0), ('ld a,(de)', '1a', 0), ('ld a,b', '78', 0),
    ('ld a,c', '79', 0), ('ld a,h', '7c', 0), ('ld a,l', '7d', 0), ('ld b,a', '47', 0), ('ld c,a', '4f', 0), ('ld h,a', '67', 0), ('ld l,a', '6f', 0),
    ('ld d,a', '57', 0), ('ld e,a', '5f', 0), ('ld a,d', '7a', 0), ('ld a,e', '7b', 0), ('inc a', '3c', 0), ('inc de', '13', 0), ('inc hl', '23', 0),
    ('inc (hl)', '34', 0), ('dec a', '3d', 0), ('add hl,de', '19', 0), ('add a,a', '87', 0), ('add b', '80', 0), ('add c', '81', 0), ('add e', '83', 0), ('add', 'c6', 1),
    ('sub', 'd6', 1), ('and', 'e6', 1), ('or', 'f6', 1), ('or c', 'b1', 0), ('or b', 'b0', 0), ('xor', 'ee', 1), ('xor b', 'a8', 0), ('xor c', 'a9', 0),
    ('xor h', 'ac', 0), ('xor l', 'ad', 0), ('cpl', '2f', 0), ('rrca', '0f', 0), ('rlca', '07', 0), ('cp', 'fe', 1), ('cp (hl)', 'be', 0), ('push af', 'f5', 0), ('pop af', 'f1', 0),
    ('out (),a', 'd3', 1), ('in a,(', 'db', 1), ('otir', 'edb3', 0), ('jp', 'c3', 2), ('jp z', 'ca', 2), ('jp nz', 'c2', 2), ('call', 'cd', 2),
    ('jr', '18', 'r'), ('jr nz', '20', 'r'), ('jr z', '28', 'r'), ('jr c', '38', 'r'), ('jr nc', '30', 'r'), ('djnz', '10', 'r'))}


def sega(gg, size, rows):
    """a cartridge of `size` KiB for the Master System or the Game Gear: rows with 'start', 'irq' and 'nmi'"""
    code, at = assemble(rows, 0x80, Z80_OPS, 0x7f00 - 0x80)
    rom = bytearray(size * 1024)
    rom[0:7] = b'\xf3\xed\x56\x31\xf0\xdf\xc3'         # di, im 1, a stack, jp start
    rom[7:9] = at['start'].to_bytes(2, 'little')
    rom[0x38:0x3b] = b'\xc3' + at['irq'].to_bytes(2, 'little')
    rom[0x66:0x69] = b'\xc3' + at['nmi'].to_bytes(2, 'little')
    rom[0x80:0x80 + len(code)] = code
    rom[0x7ff0:0x7ff8] = b'TMR SEGA'
    rom[0x7fff] = 0x7c if gg else 0x4c      # sold outside Japan, 32 KiB count for the checksum
    rom[0x7ffa:0x7ffc] = (sum(rom[:0x7ff0]) & 0xffff).to_bytes(2, 'little')
    return bytes(rom)


def vdp(*regs):
    """rows that write registers of the picture chip"""
    return [r for n, v in regs for r in (('ld a,', v), ('out (),a', 0xbf), ('ld a,', 0x80 | n), ('out (),a', 0xbf))]


def vram(at):
    return [('ld a,', at & 255), ('out (),a', 0xbf), ('ld a,', at >> 8), ('out (),a', 0xbf)]


def sms(gg):
    frame, seed = 0xc000, 0xc001
    rows = ['start', ('ld a,', 8), ('ld (),a', 0xfffc), ('ld a,', 0), ('ld (),a', frame), ('ld (),a', seed)]
    rows += [('ld hl,', 0x8000), ('ld de,', 'text'), 'magic', ('ld a,(de)',), ('cp (hl)',), ('jr nz', 'fresh'), ('inc de',), ('inc hl',),
             ('ld a,l',), ('cp', 4), ('jr nz', 'magic'), ('inc (hl)',), ('ld hl,', 0x8100), 'check', ('call', 'known'), ('cp (hl)',), ('jr z', 'good'),
             ('ld a,', 1), ('ld (),a', 0x8005), 'good', ('inc hl',), ('ld a,h',), ('cp', 0x90), ('jr nz', 'check'), ('jp', 'go'),
             'fresh', ('ld hl,', 0x8000), 'fill', ('call', 'known'), ('ld (hl),a',), ('inc hl',), ('ld a,h',), ('cp', 0x90), ('jr nz', 'fill'),
             'zero', ('ld a,', 0), ('ld (hl),a',), ('inc hl',), ('ld a,h',), ('cp', 0xa0), ('jr nz', 'zero')]
    for k, v in enumerate(b'FROG' + bytes([1, 0])):
        rows += [('ld a,', v), ('ld (),a', 0x8000 + k)]
    # tiles, a picture out of the save, no sprites, colours, sound
    rows += ['go'] + vdp((0, 4), (1, 0x80), (2, 0xff), (5, 0xff), (6, 0xfb), (7, 0), (8, 0), (9, 0), (10, 0xff)) + vram(0x4000)
    rows += [('ld hl,', 0), 'tiles', ('ld a,l',), ('rrca',), ('rrca',), ('xor h',), ('xor', 0x35), ('out (),a', 0xbe), ('inc hl',), ('ld a,h',),
             ('cp', 0x38), ('jr nz', 'tiles'), ('ld hl,', 0x8000), 'map', ('ld a,(hl)',), ('and', 127), ('out (),a', 0xbe), ('ld a,', 0),
             ('ld a,', 0), ('out (),a', 0xbe), ('inc hl',), ('ld a,h',), ('cp', 0x83), ('jr nz', 'map')]
    rows += vram(0x7f00) + [('ld a,', 0xd0), ('out (),a', 0xbe)] + vram(0xc000) + [('ld b,', 64), 'pal', ('ld a,b',), ('add a,a',), ('add b',),
             ('out (),a', 0xbe), ('djnz', 'pal')]
    for v in (0x90, 0xbf, 0xdf, 0xff):
        rows += [('ld a,', v), ('out (),a', 0x7f)]
    rows += vdp((1, 0xe0)) + [('ei',), 'loop', ('halt',), ('jr', 'loop')]
    rows += ['irq', ('in a,(', 0xbf), ('in a,(', 0xdc), ('cpl',), ('and', 63), ('ld b,a',), ('ld a,(', seed), ('ld c,a',), ('add a,a',), ('add a,a',),
             ('add c',), ('add b',), ('add b',), ('add', 0x35), ('ld (),a', seed), ('ld b,a',), ('ld a,(', frame), ('inc a',), ('ld (),a', frame),
             ('ld l,a',), ('rrca',), ('rrca',), ('rrca',), ('rrca',), ('and', 15), ('or', 0x90), ('ld h,a',), ('ld a,b',), ('ld (hl),a',),
             ('ld a,(hl)',), ('ld b,a',)] + vram(0xc000) + [('ld a,b',), ('out (),a', 0xbe), ('and', 15), ('out (),a', 0xbe),
             ('ld a,b',), ('out (),a', 0xbf), ('ld a,', 0x88), ('out (),a', 0xbf), ('ld a,b',), ('and', 127), ('out (),a', 0xbf), ('ld a,', 0x89),
             ('out (),a', 0xbf), ('ld a,b',), ('and', 15), ('or', 0x80), ('out (),a', 0x7f), ('ld a,b',), ('rrca',), ('rrca',), ('and', 63),
             ('out (),a', 0x7f), ('ei',), ('reti',)]
    rows += ['nmi', ('retn',), 'known', ('ld a,h',), ('and', 15), ('xor l',), ('xor', 0x5a), ('ret',), 'text', b'FROG']
    return sega(gg, 32, rows)


# ---- PC Engine ---------------------------------------------------------------------------------------------------------
# name of the operation: '#' a number, 'z' zero page, 'x' 'y' indexed, ')' over a pointer in zero page
PCE_OPS = {k: (bytes([c]), n) for k, c, n in (
    ('sei', 0x78, 0), ('cli', 0x58, 0), ('cld', 0xd8, 0), ('csh', 0xd4, 0), ('txs', 0x9a, 0), ('tax', 0xaa, 0), ('tay', 0xa8, 0), ('txa', 0x8a, 0),
    ('inx', 0xe8, 0), ('dex', 0xca, 0), ('rts', 0x60, 0), ('rti', 0x40, 0), ('clc', 0x18, 0), ('lsr', 0x4a, 0), ('asl', 0x0a, 0),
    ('pha', 0x48, 0), ('pla', 0x68, 0), ('php', 0x08, 0), ('phx', 0xda, 0), ('plx', 0xfa, 0), ('lda#', 0xa9, 1), ('ldx#', 0xa2, 1),
    ('and#', 0x29, 1), ('ldy#', 0xa0, 1), ('iny', 0xc8, 0), ('tya', 0x98, 0),
    ('ora#', 0x09, 1), ('eor#', 0x49, 1), ('cmp#', 0xc9, 1), ('cpx#', 0xe0, 1), ('cpy#', 0xc0, 1), ('ldaz', 0xa5, 1), ('staz', 0x85, 1),
    ('ldxz', 0xa6, 1), ('stzz', 0x64, 1), ('incz', 0xe6, 1), ('eorz', 0x45, 1), ('adcz', 0x65, 1), ('lda', 0xad, 2), ('sta', 0x8d, 2),
    ('stz', 0x9c, 2), ('ldax', 0xbd, 2), ('stax', 0x9d, 2), ('jmp', 0x4c, 2), ('jmpx', 0x7c, 2), ('jsr', 0x20, 2), ('tam', 0x53, 1),
    ('st0', 0x03, 1), ('st1', 0x13, 1), ('st2', 0x23, 1), ('tia', 0xe3, 6), ('tii', 0x73, 6),
    ('lda)y', 0xb1, 1), ('sta)y', 0x91, 1), ('inc', 0xee, 2), ('cmpz', 0xc5, 1),
    ('adc#', 0x69, 1), ('andz', 0x25, 1), ('bne', 0xd0, 'r'), ('beq', 0xf0, 'r'), ('bpl', 0x10, 'r'), ('bmi', 0x30, 'r'), ('bra', 0x80, 'r'))}
PCE_OPS['word'] = b'', 2


def pce(populous):
    """2 KiB behind bank 0xf7, where a console with a memory unit has them; or the 32 KiB on the card of Populous, bank 0x40"""
    F, PAD, SEED, P, Q = 0x10, 0x11, 0x12, 0x20, 0x22
    end = 0x90 if populous else 0x84                    # the page after the known pattern; as much again is for playing
    far = 0xa0 if populous else 0x88
    rows = ['reset', ('sei',), ('csh',), ('cld',), ('ldx#', 255), ('txs',), ('txa',), ('tam', 1), ('lda#', 0xf8), ('tam', 2), ('stz', 0x2000),
            ('tii', 0x2000 | 0x2001 << 16 | 0x1fff << 32), ('lda#', 5), ('sta', 0x1402), ('lda#', 0x80), ('sta', 0x1807),
            ('lda#', 0x40 if populous else 0xf7), ('tam', 16)]
    # is the save there?
    rows += [('ldx#', 0), 'magic', ('ldax', 0x8000), ('jsr', 'letter'), ('bne', 'fresh'), ('inx',), ('cpx#', 4),
             ('bne', 'magic'), ('inc', 0x8004), ('lda#', 0x81), ('staz', P + 1), ('ldy#', 0), 'check', ('jsr', 'known'),
             ('staz', Q + 1), ('lda)y', P), ('cmpz', Q + 1), ('beq', 'good'), ('lda#', 1), ('sta', 0x8005), 'good', ('iny',), ('bne', 'check'),
             ('incz', P + 1), ('ldaz', P + 1), ('cmp#', end), ('bne', 'check'), ('jmp', 'go')]
    rows += ['fresh', ('lda#', 0x80), ('staz', P + 1), ('ldy#', 0), 'fill', ('jsr', 'known'), ('sta)y', P), ('iny',), ('bne', 'fill'),
             ('incz', P + 1), ('ldaz', P + 1), ('cmp#', end), ('bne', 'fill')]
    for k, v in enumerate(b'FROG' + bytes([1, 0])):
        rows += [('lda#', v), ('sta', 0x8000 + k)]
    rows += ['zero', ('lda#', 0), ('sta)y', P), ('iny',), ('bne', 'zero'), ('incz', P + 1), ('ldaz', P + 1), ('cmp#', far), ('bne', 'zero')]
    # a picture of 256 x 240: tiles 0x100-0x1ff out of the program, the map out of the save, colours, one voice
    rows += ['go', ('st0', 0), ('st1', 0), ('st2', 0), ('st0', 2), ('ldy#', 0), 'map']
    for a in (0x8100, 0x8000, 0x8200, 0x8300):
        rows += [('ldax', a), ('sta', 2), ('ldax', 0x8300), ('and#', 0xf0), ('ora#', 1), ('sta', 3), ('inx',)]
    rows += [('bne', 'map'), ('iny',), ('cpy#', 4), ('bne', 'map'), ('st0', 0), ('st1', 0), ('st2', 0x10), ('st0', 2),
             ('tia', 0xe000 | 2 << 16 | 0x2000 << 32), ('stz', 0x402), ('stz', 0x403), ('ldx#', 0), 'pal', ('txa',), ('sta', 0x404), ('eor#', 0x35),
             ('asl',), ('sta', 0x404), ('stz', 0x405), ('inx',), ('bne', 'pal')]
    for reg, v in ((5, 0xc8), (9, 0), (10, 0x0202), (11, 0x031f), (12, 0x0f02), (13, 0xef), (14, 3)):
        rows += [('st0', reg), ('st1', v & 255), ('st2', v >> 8)]
    rows += [('stz', 0x400), ('stz', 0x800), ('lda#', 0xff), ('sta', 0x801), ('sta', 0x805), ('stz', 0x804), ('ldx#', 0), 'wave', ('txa',),
             ('sta', 0x806), ('inx',), ('cpx#', 32), ('bne', 'wave'), ('lda#', 0x9f), ('sta', 0x804), ('cli',), 'loop', ('jmp', 'loop')]
    # one frame
    rows += ['irq', ('lda', 0), ('and#', 0x20), ('bne', 'frame'), 'none', ('rti',), 'frame', ('incz', F), ('lda#', 1), ('sta', 0x1000), ('lda#', 3),
             ('sta', 0x1000), ('lda#', 1), ('sta', 0x1000), ('lda', 0x1000), ('and#', 15), ('staz', PAD), ('stz', 0x1000), ('lda', 0x1000),
             ('asl',), ('asl',), ('asl',), ('asl',), ('eorz', PAD), ('eor#', 255), ('staz', PAD),
             ('ldaz', F), ('lsr',), ('lsr',), ('lsr',), ('lsr',), ('and#', far - end - 1), ('ora#', end), ('staz', Q + 1),
             ('ldaz', F), ('asl',), ('asl',), ('asl',), ('clc',), ('adcz', F), ('tay',), ('ldaz', SEED), ('asl',), ('asl',), ('clc',),
             ('adcz', SEED), ('clc',), ('adcz', PAD), ('clc',), ('adcz', PAD), ('clc',), ('adc#', 0x35), ('staz', SEED),
             ('sta)y', Q), ('lda)y', Q), ('tax',), ('stz', 0x402), ('stz', 0x403), ('sta', 0x404), ('and#', 1), ('sta', 0x405),
             ('st0', 7), ('txa',), ('sta', 2), ('st2', 0), ('st0', 8), ('sta', 2), ('st2', 0), ('sta', 0x802), ('and#', 3), ('sta', 0x803), ('rti',)]
    rows += ['known', ('ldaz', P + 1), ('and#', 15), ('staz', SEED), ('tya',), ('eorz', SEED), ('eor#', 0x5a), ('rts',)]
    rows += ['letter', ('staz', SEED), ('ldax', 'text'), ('eorz', SEED), ('rts',), 'text', b'FROG']
    code, at = assemble(rows, 0xe000, PCE_OPS, 0x1f00)
    bank = bytearray(code.ljust(0x2000, b'\xea'))
    if populous:
        bank[0x1f26:0x1f2e] = b'POPULOUS'               # by this the core knows the card
    for k, n in enumerate(('irq', 'irq', 'none', 'none', 'reset')):
        bank[0x1ff6 + 2 * k:0x1ff8 + 2 * k] = at[n].to_bytes(2, 'little')
    return bytes(bank) * 4


def carts():
    """{file: (core, bytes)}"""
    out = {f'battery-{b}.nes': ('quicknes', nes(b)) for b in BOARDS}
    out.update({f'battery-{c}': ('gambatte', gb(c)) for c in CARTS})
    out['battery-sram.bin'] = ('picodrive', md())
    out.update({f'battery-sega.{k}': ('picodrive', sms(k == 'gg')) for k in ('sms', 'gg')})
    out.update({f'battery-{k}.pce': ('pce_fast', pce(k == '32k')) for k in ('2k', '32k')})
    return out


if __name__ == '__main__':
    where = sys.argv[1] if len(sys.argv) > 1 else '.'
    os.makedirs(where, exist_ok=True)
    for f, (_, data) in carts().items():
        with open(f'{where}/{f}', 'wb') as h:
            h.write(data)
        print(f'{where}/{f}')

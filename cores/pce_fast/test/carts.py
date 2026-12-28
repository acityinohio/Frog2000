#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cores/pce_fast/test/carts.py FOLDER: small PC Engine programs, made here, for test/gate.sh.

The free games hardly do what the patches of this core could get wrong.  These programs do it all the time, at random:
  tiles     writes single words of tiles that are on the screen, blocks, copies inside VRAM, colours, scrolling
  sprites   64 sprites of all sizes in new places in every frame: turned, in front and behind, over the edges, more than 16 on
            a line, sprite 0 on others; ten shapes of the picture, one of them with more than 256 lines
  banks     maps all kinds of banks and reads and writes them with every way that the processor has to reach memory
  populous  the same with 32 KiB of memory at bank 0x40, as only Populous has it
  sf2       the same with 2.5 MiB, of which Street Fighter II switches the last 2 MiB

They share one generator of random numbers.  The buttons, every byte that is read, the flags of the processor and the reason of
every interrupt go into it.  So the first thing that differs makes all that follows different: picture, sound and memory.
"""
import importlib.util
import os
import random
import sys

TOP = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
spec = importlib.util.spec_from_file_location('prcarts', TOP + '/tools/pr-carts.py')
prcarts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prcarts)

# name of the operation: '#' a number, 'z' zero page, 'x' 'y' indexed, ')' over a pointer in zero page
OPS = {k: (bytes([c]), n) for k, c, n in (
    ('sei', 0x78, 0), ('cli', 0x58, 0), ('cld', 0xd8, 0), ('csh', 0xd4, 0), ('txs', 0x9a, 0), ('tax', 0xaa, 0), ('tay', 0xa8, 0), ('txa', 0x8a, 0),
    ('inx', 0xe8, 0), ('dex', 0xca, 0), ('rts', 0x60, 0), ('rti', 0x40, 0), ('clc', 0x18, 0), ('lsr', 0x4a, 0), ('asl', 0x0a, 0),
    ('pha', 0x48, 0), ('pla', 0x68, 0), ('php', 0x08, 0), ('phx', 0xda, 0), ('plx', 0xfa, 0), ('lda#', 0xa9, 1), ('ldx#', 0xa2, 1),
    ('and#', 0x29, 1), ('ora#', 0x09, 1), ('eor#', 0x49, 1), ('cmp#', 0xc9, 1), ('cpx#', 0xe0, 1), ('ldaz', 0xa5, 1), ('staz', 0x85, 1),
    ('ldxz', 0xa6, 1), ('stzz', 0x64, 1), ('incz', 0xe6, 1), ('eorz', 0x45, 1), ('adcz', 0x65, 1), ('lda', 0xad, 2), ('sta', 0x8d, 2),
    ('stz', 0x9c, 2), ('ldax', 0xbd, 2), ('stax', 0x9d, 2), ('jmp', 0x4c, 2), ('jmpx', 0x7c, 2), ('jsr', 0x20, 2), ('tam', 0x53, 1),
    ('st0', 0x03, 1), ('st1', 0x13, 1), ('st2', 0x23, 1), ('tia', 0xe3, 6), ('tii', 0x73, 6),
    ('adc#', 0x69, 1), ('andz', 0x25, 1), ('bne', 0xd0, 'r'), ('beq', 0xf0, 'r'), ('bpl', 0x10, 'r'), ('bmi', 0x30, 'r'), ('bra', 0x80, 'r'))}
OPS['word'] = b'', 2

# zero page: the generator, frames seen by the interrupt and by the program, a pointer, scratch
RA, RB, RC, RX, SEEN, DONE, T, YAND, YADD, YHIGH = range(0x10, 0x1a)
PTR, SET = 0x20, 0x30
STUB, TABLE = 0x2200, 0x2300            # code that the program writes for itself; the 64 sprites


def move(op, src, dst, n):
    return op, src | dst << 16 | n << 32


def vdc(reg, lo, hi):
    """a register of the video chip; lo and hi: a number, 'r' for a random one, or (what, and, or)"""
    rows = [('st0', reg)]
    for port, v in ((2, lo), (3, hi)):
        if isinstance(v, int):
            rows += [('st1' if port == 2 else 'st2', v)]
            continue
        rows += [('jsr', 'rnd')]
        if v != 'r':
            rows += [('and#', v[0]), ('ora#', v[1])]
        rows += [('sta', port)]
    return rows


# dot clock, HSR, HDR, VSR, VDR, VCR, MWR, CR; the interrupt of the picture (0x08) must stay on
SHAPES = [
    (0, 0x0202, 0x031f, 0x0f02, 0x00ef, 0x03, 0x10, 0x00cf),    # 256 pixels, all interrupts
    (0, 0x0202, 0x031f, 0x0f02, 0x00ef, 0x03, 0x50, 0x08cb),    # a map of 64 x 64 tiles; steps of 32 in VRAM
    (1, 0x0303, 0x062b, 0x0f02, 0x00ef, 0x03, 0x30, 0x10ca),    # 352
    (2, 0x040b, 0x083f, 0x0f02, 0x00ef, 0x03, 0x20, 0x18c9),    # 512
    (0, 0x0202, 0x031f, 0x0000, 0x01ff, 0x00, 0x10, 0x00cb),    # from the first line to the last: more than 256
    (0, 0x0402, 0x0917, 0x1302, 0x00bf, 0x20, 0x13, 0x00c8),    # small, tiles of two planes
    (0, 0x0202, 0x031f, 0x0f02, 0x00ef, 0x03, 0x94, 0x00cb),    # sprites of two planes, the other half of the tiles
    (0, 0x0202, 0x031f, 0x0f02, 0x00ef, 0x03, 0x10, 0x0088),    # background only
    (0, 0x0202, 0x031f, 0x0f02, 0x00ef, 0x03, 0x18, 0x004b),    # sprites only
    (0, 0x0202, 0x031f, 0x0f02, 0x00ef, 0x03, 0x10, 0x00cf)] + [(0, 0x0202, 0x031f, 0x0f02, 0x00ef, 0x03, 0x10, 0x00cb)] * 6
COLUMNS = [('clock', lambda s: s[0])] + [
    (f'r{reg}{"hl"[lo]}', lambda s, k=k, lo=lo: s[k] >> (0 if lo else 8) & 255)
    for k, reg in ((1, 10), (2, 11), (3, 12), (4, 13), (5, 14), (6, 9), (7, 5)) for lo in (1, 0)]


def start(shapes=SHAPES, turn='step'):
    """what all have: registers, 8 KiB of tiles and 16 KiB of sprites from banks 1 to 3, colours; then the loop"""
    rows = ['reset', ('sei',), ('csh',), ('cld',), ('ldx#', 255), ('txs',), ('txa',), ('tam', 1), ('lda#', 0xf8), ('tam', 2), ('stz', 0x2000),
            move('tii', 0x2000, 0x2001, 0x1fff), ('lda#', 5), ('sta', 0x1402), ('lda', 0), ('staz', RA)]
    rows += [('st0', 0), ('st1', 0), ('st2', 0), ('st0', 2)]                    # the map: tiles 0x100-0x1ff, all 16 palettes
    rows += [('ldx#', 8), 'map', ('jsr', 'rnd'), ('sta', 2), ('jsr', 'rnd'), ('and#', 0xf0), ('ora#', 1), ('sta', 3), ('incz', T),
             ('bne', 'map'), ('dex',), ('bne', 'map')]
    for bank, at in ((1, 0x10), (2, 0x40), (3, 0x50)):
        rows += [('lda#', bank), ('tam', 4), ('st0', 0), ('st1', 0), ('st2', at), ('st0', 2), move('tia', 0x4000, 2, 0x2000)]
    rows += [('stz', 0x402), ('stz', 0x403), ('ldx#', 0), 'pal', ('jsr', 'rnd'), ('sta', 0x404), ('jsr', 'rnd'), ('sta', 0x405), ('jsr', 'rnd'),
             ('sta', 0x404), ('jsr', 'rnd'), ('sta', 0x405), ('dex',), ('bne', 'pal')]
    rows += [('stz', 0x800), ('lda#', 0xff), ('sta', 0x801), ('sta', 0x805), ('stz', 0x804), ('ldx#', 0), 'wave', ('txa',), ('sta', 0x806), ('inx',),
             ('cpx#', 32), ('bne', 'wave'), ('lda#', 0x9f), ('sta', 0x804)]                                         # one voice
    rows += [('st0', 15), ('st1', 0x10), ('st2', 0)] + vdc(19, 0, 0x7f)         # the table of sprites is copied in every frame
    rows += [('ldx#', 0), ('jsr', 'shape'), ('cli',)]
    rows += ['loop', ('ldaz', SEEN), ('eorz', DONE), ('beq', 'same'), ('jsr', 'frame'), 'same', ('jsr', turn), ('bra', 'loop')]
    rows += ['rnd', ('incz', RX), ('ldaz', RA), ('eorz', RC), ('eorz', RX), ('staz', RA), ('clc',), ('adcz', RB), ('staz', RB), ('lsr',),
             ('clc',), ('adcz', RC), ('eorz', RA), ('staz', RC), ('rts',)]
    rows += ['irq', ('pha',), ('lda', 0), ('pha',), ('eorz', RC), ('staz', RC), ('pla',), ('and#', 0x20), ('beq', 'other'), ('incz', SEEN), 'other',
             ('pla',), 'none', ('rti',)]
    rows += ['shape'] + [r for name, _ in COLUMNS[1:] for r in (
        [('st0', int(name[1:-1]))] if name[-1] == 'l' else []) + [('ldax', name), ('sta', 2 if name[-1] == 'l' else 3)]]
    rows += [('ldax', 'clock'), ('sta', 0x400), ('rts',)]
    for name, f in COLUMNS:
        rows += [name, bytes(f(s) for s in shapes)]
    # once in a frame: buttons, a note, a colour (every other time one of the 32 that share a place), sometimes another shape
    rows += ['frame', ('incz', DONE), ('lda#', 1), ('sta', 0x1000), ('lda#', 3), ('sta', 0x1000), ('lda#', 1), ('sta', 0x1000), ('lda', 0x1000),
             ('eorz', RA), ('staz', RA), ('stz', 0x1000), ('lda', 0x1000), ('eorz', RB), ('staz', RB), ('jsr', 'rnd'), ('sta', 0x802),
             ('and#', 7), ('sta', 0x803), ('jsr', 'rnd'), ('bpl', 'any'), ('and#', 0x70), 'any', ('sta', 0x402), ('jsr', 'rnd'), ('sta', 0x403),
             ('jsr', 'rnd'), ('sta', 0x404), ('jsr', 'rnd'), ('sta', 0x405), ('ldaz', DONE), ('and#', 15), ('bne', 'keep'), ('jsr', 'rnd'),
             ('and#', 15), ('tax',), ('jsr', 'shape'), 'keep'] + vdc(6, 'r', (1, 0)) + [('jmp', 'more')]
    return rows


def scroll():
    return vdc(7, 'r', 'r') + vdc(8, 'r', 'r')


def noise(lo, width):
    """one random word at a random place of VRAM"""
    return vdc(0, 'r', (width, lo)) + vdc(2, 'r', 'r')


def again(bank, size, width, lo, low):
    """size bytes from a random place of a bank to a random place of VRAM, so that not all pictures end as noise"""
    return [('lda#', bank), ('tam', 4), ('lda#', 0xe3), ('sta', STUB), ('jsr', 'rnd'), ('and#', 256 - size), ('sta', STUB + 1), ('jsr', 'rnd'),
            ('and#', 31), ('ora#', 0x40), ('sta', STUB + 2), ('lda#', 2), ('sta', STUB + 3), ('stz', STUB + 4), ('lda#', size),
            ('sta', STUB + 5), ('stz', STUB + 6), ('lda#', 0x60), ('sta', STUB + 7)] + vdc(0, (low, 0), (width, lo)) + [('st0', 2), ('jmp', STUB)]


def step(*names):
    """what the program does again and again: one of these 16, at random"""
    if len(names) != 16:
        raise ValueError(names)
    return ['step', ('jsr', 'rnd'), ('and#', 30), ('tax',), ('jmpx', 'jobs'), 'jobs'] + [('word', n) for n in names]


def tiles():
    rows = start()
    rows += ['more'] + scroll() + [('rts',)]
    rows += step('block', 'block', 'block', 'block', 'shifted', 'copy', 'move', 'name', *['word'] * 8) + ['word'] + noise(0x10, 0x0f) + [('rts',)]
    rows += ['name'] + vdc(0, 'r', (7, 0)) + vdc(2, 'r', (0xf1, 1)) + [('rts',)]
    rows += ['move'] + scroll() + [('rts',)]
    # a tile of bank 1 anew, at a random tile or one word further, with the step that the shape has
    rows += ['block'] + again(1, 32, 0x0f, 0x10, 0xf0) + ['shifted'] + again(1, 32, 0x0f, 0x10, 0xf1)
    # the video chip copies up to 256 words, forwards or backwards, with or without an interrupt
    rows += ['copy'] + vdc(15, (0x0f, 0x10), 0) + vdc(16, 'r', (0x1f, 0x40)) + vdc(17, 'r', (0x0f, 0x10)) + vdc(18, 'r', 0) + [('rts',)]
    return rows


def sprites():
    rows = start([s[:7] + (s[7] & 255,) for s in SHAPES])
    # the 64 sprites, every frame anew; their lines: any, the first 512, 128 of them, 64 of them
    rows += ['more'] + scroll() + [('jsr', 'rnd'), ('and#', 3), ('tax',)]
    for name, at in (('yand', YAND), ('yadd', YADD), ('yhigh', YHIGH)):
        rows += [('ldax', name), ('staz', at)]
    rows += [('ldx#', 0)]
    for a in (TABLE, TABLE + 256):
        put, up = [('jsr', 'rnd'), ('stax', a)], [('inx',), ('inx',)]
        rows += [f'one{a}', ('jsr', 'rnd'), ('andz', YAND), ('clc',), ('adcz', YADD), ('stax', a), ('jsr', 'rnd'), ('andz', YHIGH), ('stax', a + 1)] + up
        rows += put + [('jsr', 'rnd'), ('and#', 1), ('stax', a + 1)] + up + put + [('lda#', 2), ('stax', a + 1)] + up
        rows += put + [('jsr', 'rnd'), ('stax', a + 1)] + up + [('bne', f'one{a}')]
    rows += vdc(0, 0, 0x7f) + [('st0', 2), move('tia', TABLE, 2, 512), ('rts',)]
    rows += ['yand', bytes([255, 255, 127, 63]), 'yadd', bytes([0, 0, 0x40, 0x50]), 'yhigh', bytes([3, 1, 0, 0])]
    rows += step('word', 'word', 'tile', 'tile', *['picture'] * 12) + ['word'] + noise(0x40, 0x1f) + [('rts',)]
    rows += ['tile'] + again(1, 32, 0x0f, 0x10, 0xf0) + ['picture'] + again(2, 128, 0x1f, 0x40, 0xc0)
    return rows


# every way to reach memory with an address of 16 bits
READ = bytes([0xad, 0xae, 0xac, 0x0d, 0x2d, 0x4d, 0x6d, 0xed, 0xcd, 0xec, 0xcc, 0x2c])          # absolute
WRITE = bytes([0x8d, 0x8e, 0x8c, 0x9c, 0xee, 0xce, 0x0e, 0x4e, 0x2e, 0x6e, 0x0c, 0x1c])
READX = bytes([0xbd, 0xbc, 0x1d, 0x3d, 0x5d, 0x7d, 0xfd, 0xdd, 0x3c, 0xb9, 0xbe, 0x19, 0x39, 0x59, 0x79, 0xf9, 0xd9])
WRITEX = bytes([0x9d, 0x9e, 0xfe, 0xde, 0x1e, 0x5e, 0x3e, 0x7e, 0x99])
POINT = bytes([0xb2, 0x12, 0x32, 0x52, 0x72, 0xf2, 0xd2, 0xb1, 0x11, 0x31, 0x51, 0x71, 0xf1, 0xd1, 0x92, 0x91,
               0xa1, 0x01, 0x21, 0x41, 0x61, 0xe1, 0xc1, 0x81])                                  # (zp) (zp),y (zp,x)
SETOP = bytes([0x6d, 0x2d, 0x4d, 0x0d, 0x7d, 0x3d, 0x5d, 0x1d])
MOVES = bytes([0x73, 0xc3, 0xd3, 0xe3, 0xf3])


def table(b, n=32):
    return (b * n)[:n]


def banks(high, safe):
    """high: banks that may be anywhere; safe: banks where also the first 256 bytes may be written"""
    rows = start(turn='often')
    rows += ['more'] + scroll() + [('rts',)]

    def pick(name, page):
        return [('jsr', 'rnd'), ('and#', 31), ('tax',), ('ldax', name), ('tam', 1 << page)]

    def stub(ops, tail=()):
        """the operation, a random place, back"""
        return [('jsr', 'rnd'), ('and#', 31), ('tax',), ('ldax', ops), ('sta', STUB), ('jsr', 'place')] + list(tail) + [
            ('lda#', 0x60), ('sta', STUB + 3), ('jsr', 'rnd'), ('tax',), ('jsr', 'rnd'), ('tay',), ('jsr', 'rnd'), ('jsr', STUB), ('jmp', 'mix')]

    # pages 2 and 4 get any bank, the pages behind them only safe ones: an index may go past the end of a page
    rows += ['often', ('jsr', 'rnd'), ('and#', 3), ('bne', 'stay')] + pick('high', 2) + pick('safe', 3) + pick('high', 4) + pick('safe', 5)
    rows += ['stay', ('jmp', 'step')]
    # a place in page 2 or 4, never the first 1 KiB, where the zero page and the stack of this program are
    rows += ['place', ('jsr', 'rnd'), ('sta', STUB + 1), ('jsr', 'rnd'), ('pha',), ('and#', 0x1f), ('ora#', 0x44), ('staz', T), ('pla',),
             ('bpl', 'two'), ('ldaz', T), ('clc',), ('adc#', 0x40), ('bra', 'put'), 'two', ('ldaz', T), 'put', ('sta', STUB + 2), ('rts',)]
    rows += ['read'] + stub('READ') + ['write'] + stub('WRITE') + ['readx'] + stub('READX') + ['writex'] + stub('WRITEX')
    # over a pointer; for (zp,x) x is 0
    rows += ['point', ('jsr', 'place'), ('lda', STUB + 1), ('staz', PTR), ('lda', STUB + 2), ('staz', PTR + 1), ('jsr', 'rnd'), ('and#', 31), ('tax',),
             ('ldax', 'POINT'), ('sta', STUB), ('lda#', PTR), ('sta', STUB + 1), ('lda#', 0x60), ('sta', STUB + 2), ('jsr', 'rnd'), ('tay',),
             ('ldx#', 0), ('jsr', 'rnd'), ('jsr', STUB), ('jmp', 'mix')]
    # SET: the result goes to the zero page, at x
    rows += ['set', ('jsr', 'rnd'), ('and#', 31), ('tax',), ('jsr', 'place'), ('lda', STUB + 2), ('sta', STUB + 3), ('lda', STUB + 1), ('sta', STUB + 2),
             ('ldax', 'SETOP'), ('sta', STUB + 1), ('lda#', 0xf4), ('sta', STUB), ('lda#', 0x60), ('sta', STUB + 4), ('ldx#', SET),
             ('jsr', STUB), ('ldaz', SET), ('jmp', 'mix')]
    # TST, which has a number too
    rows += ['tst', ('jsr', 'place'), ('lda', STUB + 2), ('sta', STUB + 3), ('lda', STUB + 1), ('sta', STUB + 2), ('jsr', 'rnd'), ('sta', STUB + 1),
             ('and#', 0x20), ('ora#', 0x93), ('sta', STUB), ('lda#', 0x60), ('sta', STUB + 4), ('jsr', 'rnd'), ('tax',), ('jsr', STUB), ('jmp', 'mix')]
    # the five block moves, up to 64 bytes
    rows += ['block', ('jsr', 'place'), ('lda', STUB + 1), ('sta', STUB + 3), ('lda', STUB + 2), ('sta', STUB + 4), ('jsr', 'place'),
             ('jsr', 'rnd'), ('and#', 31), ('tax',), ('ldax', 'MOVES'), ('sta', STUB), ('lda', STUB + 3), ('ora#', 0x40), ('sta', STUB + 3), ('jsr', 'rnd'),
             ('and#', 63), ('ora#', 1), ('sta', STUB + 5), ('stz', STUB + 6), ('lda#', 0x60), ('sta', STUB + 7), ('jsr', STUB), ('jmp', 'mix')]
    # past 0xffff: a page of its own, with the bank of page 0; the devices are away for that time
    rows += ['round', ('sei',), ('jsr', 'rnd'), ('and#', 31), ('tax',), ('ldax', 'high'), ('tam', 1), ('jsr', 'rnd'), ('tax',), ('ldax', 0xfff0), ('pha',),
             ('lda#', 255), ('tam', 1), ('pla',), ('cli',), ('jmp', 'mix')]
    rows += ['roundw', ('sei',), ('jsr', 'rnd'), ('and#', 31), ('tax',), ('ldax', 'safe'), ('tam', 1), ('jsr', 'rnd'), ('tax',), ('jsr', 'rnd'),
             ('stax', 0xfff0), ('ldax', 0xfff0), ('pha',), ('lda#', 255), ('tam', 1), ('pla',), ('cli',), ('jmp', 'mix')]
    # the end of bank 0, where the switch of Street Fighter II is
    rows += ['switch', ('jsr', 'rnd'), ('and#', 15), ('tax',), ('stax', 0xfff0), ('jmp', 'mix')]
    # program code in a mirror of the memory: bank 0xf9 or 0xfa
    rows += ['mirror', ('jsr', 'rnd'), ('and#', 1), ('clc',), ('adc#', 0xf9), ('tam', 0x40), ('jsr', 'place'), ('lda#', 0xad), ('sta', STUB),
             ('lda#', 0x60), ('sta', STUB + 3), ('jsr', STUB - 0x2000 + 0xc000), ('jmp', 'mix')]
    rows += ['draw'] + noise(0x10, 0x0f) + [('rts',)]
    # what came out and the flags go into the random numbers
    rows += ['mix', ('php',), ('eorz', RC), ('staz', RC), ('pla',), ('eorz', RB), ('staz', RB), ('txa',), ('eorz', RA), ('staz', RA), ('rts',)]
    rows += step('read', 'write', 'readx', 'writex', 'point', 'point', 'set', 'tst', 'block', 'block', 'round', 'roundw', 'switch', 'mirror', 'draw', 'draw')
    for name, b in (('high', high), ('safe', safe), ('READ', READ), ('WRITE', WRITE), ('READX', READX), ('WRITEX', WRITEX), ('POINT', POINT),
                    ('SETOP', SETOP), ('MOVES', MOVES)):
        rows += [name, table(bytes(b))]
    return rows


def picture(pick, wide):
    """8 KiB of tiles (wide=8) or sprites (16): empty and full lines, edges, stripes, and any colours in between"""
    out = []
    for _ in range(4096 // (wide // 8 * 16 * (wide // 8))):
        lines = []
        for _ in range(wide):
            shape = pick.choice((0, 0xffff, 0xffff, 0xf0f0, 0x0ff0, 0xff00, 0x00ff, pick.getrandbits(16), pick.getrandbits(16)))
            lines.append([shape & pick.choice((0, 0xffff, pick.getrandbits(16), pick.getrandbits(16))) for _ in range(4)])
        if wide == 16:
            out += [line[p] for p in range(4) for line in lines]
        else:
            out += [line[p] & 255 | (line[p + 1] & 255) << 8 for p in (0, 2) for line in lines]
    return b''.join(w.to_bytes(2, 'little') for w in out)


def cart(rows, size=16, name=b''):
    """the program in bank 0, pictures in banks 1 to 3, any bytes in the others"""
    code, at = prcarts.assemble(rows, 0xe000, OPS, 0x1f00)
    bank = bytearray(code.ljust(0x2000, b'\xea'))
    bank[0x1f26:0x1f26 + len(name)] = name
    for k, n in enumerate(('none', 'irq', 'none', 'none', 'reset')):
        bank[0x1ff6 + 2 * k:0x1ff8 + 2 * k] = at[n].to_bytes(2, 'little')
    pick = random.Random(2000)
    return bytes(bank) + picture(pick, 8) + picture(pick, 16) + picture(pick, 16) + pick.randbytes(8192 * (size - 4))


ANY = [0xf7, 0xf8, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0, 1, 5, 15, 16, 0x3f, 0x40, 0x7f, 0x80, 0xf6]
SAFE = [0xf7, 0xf7, 0xfc, 0, 3, 0x7f, 0x80]
CARTS = {
    'tiles': lambda: cart(tiles()),
    'sprites': lambda: cart(sprites()),
    'banks': lambda: cart(banks(ANY, SAFE)),
    'populous': lambda: cart(banks([0x40, 0x41, 0x42, 0x43] * 3 + ANY, SAFE + [0x40, 0x41, 0x42, 0x43, 0x44]), name=b'POPULOUS'),
    'sf2': lambda: cart(banks([0x40, 0x47, 0x4f, 0x50, 0x5a, 0x60, 0x6c, 0x7e] + ANY, SAFE + [0x40, 0x7f, 0x3f]), 320)}


def main(folder):
    os.makedirs(folder, exist_ok=True)
    for name, make in CARTS.items():
        with open(f'{folder}/{name}.pce', 'wb') as o:
            o.write(make())


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])

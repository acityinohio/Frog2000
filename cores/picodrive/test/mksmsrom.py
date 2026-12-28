#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# mksmsrom.py OUT.sms | OUT.gg
#   A cartridge for the Master System or the Game Gear (own Z80 code, no
#   third-party data) that goes through what the core draws and plays in
#   another way than on the Genesis; gate.sh runs both.  Every 64 frames it
#   takes the next row of PHASES:
#     - picture: the first column off, the rows and columns that do not
#       scroll, tall and doubled sprites, 224 and 240 lines, the four older
#       picture modes, the display off in the middle of the frame;
#     - in every frame: 64 sprites, 16 of them on the same lines, scrolling
#       that changes on every 8th line, colours read from two ROM banks;
#     - sound: three tones and noise with their own volumes; on the Game
#       Gear each one on the left, on the right, on both sides or on none
#       (port 6), which a mix without sides would play too loud.
import importlib.util
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..')
spec = importlib.util.spec_from_file_location('carts', os.path.join(ROOT, 'tools', 'pr-carts.py'))
carts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(carts)

#         reg 0 reg 1  sides
PHASES = [(0x14, 0xe0, 0xff),   # sprites of 8 lines
          (0x34, 0xe2, 0xf0),   # the first column off, sprites of 16 lines
          (0x54, 0xe0, 0x0f),   # the two top rows do not scroll
          (0x94, 0xe1, 0x5a),   # eight columns do not scroll, doubled sprites
          (0x1c, 0xe3, 0x81),   # sprites 8 points to the left
          (0x16, 0xf0, 0x3c),   # 224 lines
          (0x16, 0xe8, 0xff),   # 240 lines
          (0xf4, 0xa0, 0x18),   # switched off at first, on by the line interrupt
          (0x10, 0xe0, 0x00),   # the older modes, and no sound
          (0x12, 0xe2, 0xe1),
          (0x10, 0xf0, 0x1e),
          (0x10, 0xe8, 0xb7),
          (0x34, 0xe0, 0x44),
          (0x14, 0xe2, 0xff),
          (0x36, 0xf2, 0x99),
          (0x74, 0xe0, 0x7b)]


def program():
    frame, phase, line, tick = 0xc000, 0xc001, 0xc002, 0xc003
    out = lambda port: ('out (),a', port)  # noqa: E731
    rows = ['start', ('ld a,', 0)] + [('ld (),a', a) for a in (frame, phase, line, tick, 0xfffc, 0xfffd)]
    rows += [('ld a,', 1), ('ld (),a', 0xfffe)]
    rows += carts.vdp((0, 4), (1, 0x80), (2, 0xff), (3, 0xff), (4, 0xff), (5, 0xff), (6, 0xfb), (7, 0), (8, 0), (9, 0), (10, 7))
    rows += carts.vram(0x4000)
    rows += [('ld hl,', 0), 'tiles', ('ld a,l',), ('rrca',), ('xor h',), ('rrca',), ('xor l',), out(0xbe), ('inc hl',), ('ld a,h',),
             ('cp', 0x37), ('jr nz', 'tiles')]
    # the map: 11 bits of tile and mirrors, second colours and in front of the sprites here and there
    rows += ['map', ('ld a,l',), ('xor h',), out(0xbe), ('inc hl',), ('ld a,l',), ('rrca',), ('rrca',), ('and', 0x1f), out(0xbe), ('inc hl',),
             ('ld a,h',), ('cp', 0x3f), ('jr nz', 'map')]
    rows += carts.vdp((1, 0xa0)) + [('ei',), 'loop', ('halt',), ('jr', 'loop')]

    rows += ['irq', ('in a,(', 0xbf), ('and', 0x80), ('jr nz', 'vblank')]
    # a line interrupt: another place, another border, and the display on
    rows += [('ld a,(', line), ('add', 13), ('ld (),a', line), out(0xbf), ('ld a,', 0x88), out(0xbf), ('ld a,(', line), ('and', 15),
             out(0xbf), ('ld a,', 0x87), out(0xbf), ('ld a,(', phase), ('cp', 7), ('jr nz', 'done')] + carts.vdp((1, 0xe0))
    rows += ['done', ('ei',), ('reti',)]

    rows += ['vblank', ('ld a,(', frame), ('inc a',), ('ld (),a', frame), ('ld (),a', line), ('and', 63), ('jr nz', 'same'),
             ('ld a,(', phase), ('inc a',), ('and', len(PHASES) - 1), ('ld (),a', phase), 'same']
    # hl = the row of the phase (4 bytes)
    rows += [('ld a,(', phase), ('add a,a',), ('add a,a',), ('ld e,a',), ('ld a,', 0), ('ld d,a',), ('ld hl,', 'phases'), ('add hl,de',),
             ('ld a,(hl)',), out(0xbf), ('ld a,', 0x80), out(0xbf), ('inc hl',), ('ld a,(hl)',), out(0xbf), ('ld a,', 0x81), out(0xbf),
             ('inc hl',), ('ld a,(hl)',), out(6)]
    # scrolling down, a colour out of bank 2 or 3
    rows += [('ld a,(', frame), out(0xbf), ('ld a,', 0x89), out(0xbf), ('ld a,(', frame), ('and', 63), out(0xbf), ('ld a,', 0xc0), out(0xbf),
             ('ld a,(', phase), ('and', 1), ('or', 2), ('ld (),a', 0xffff), ('ld a,(', frame), ('ld l,a',), ('ld a,', 0x80), ('ld h,a',),
             ('ld a,(hl)',), out(0xbe), ('inc hl',), ('ld a,(hl)',), out(0xbe)]
    # sprites: how far down, then how far right and which
    rows += carts.vram(0x7f00) + [('ld a,(', frame), ('ld c,a',), ('ld b,', 64), 'down', ('ld a,b',), ('and', 0x30), ('add a,a',), ('add c',),
                                  ('ld d,a',), ('ld a,b',), ('and', 3), ('ld e,a',), ('ld a,d',), ('add e',), out(0xbe), ('djnz', 'down')]
    rows += carts.vram(0x7f80) + [('ld b,', 64), 'right', ('ld a,b',), ('add a,a',), ('add a,a',), ('add a,a',), ('add b',), ('add c',),
                                  out(0xbe), ('ld a,b',), ('add a,a',), out(0xbe), ('djnz', 'right')]
    # sound: tones that glide, volumes 0-7, noise of every kind
    rows += [('ld a,c',), ('and', 15), ('or', 0x80), out(0x7f), ('ld a,c',), ('rrca',), ('rrca',), ('and', 15), ('or', 8), out(0x7f),
             ('ld a,', 0xa3), out(0x7f), ('ld a,c',), ('and', 31), ('or', 4), out(0x7f), ('ld a,', 0xc7), out(0x7f), ('ld a,c',), ('and', 7), ('or', 16), out(0x7f)]
    for tone, turn in ((0x90, 3), (0xb0, 4), (0xd0, 5), (0xf0, 2)):
        rows += [('ld a,c',)] + [('rrca',)] * turn + [('and', 7), ('or', tone), out(0x7f)]
    rows += [('ld a,c',), ('and', 15), ('jr nz', 'quiet'), ('ld a,c',), ('rrca',), ('rrca',), ('rrca',), ('rrca',), ('and', 7), ('or', 0xe0), out(0x7f), 'quiet']
    rows += [('ei',), ('reti',), 'nmi', ('retn',), 'phases'] + [bytes(p) + b'\0' for p in PHASES]
    return rows


def main():
    path = sys.argv[1]
    rom = bytearray(carts.sega(path.endswith('.gg'), 64, program()))
    x = 1
    for k in range(0x8000, 0x10000):    # two banks of numbers
        x = (x * 1103515245 + 12345) & 0x7fffffff
        rom[k] = x >> 16 & 255
    with open(path, 'wb') as f:
        f.write(rom)
    print(f'{path}: {len(rom)} bytes, {len(PHASES)} phases of 64 frames')


if __name__ == '__main__':
    main()

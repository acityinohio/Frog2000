#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""scene.py LOOK OUT.sfc [--seed N]: a Super NES program that keeps the machine as busy as a game does.

The free programs of ../../layout/free run nearly all the code of the emulator, but few do everything at once, as a game does in every
picture.  These do: 28 objects with a small mind each, a sprite list, a scrolling map, HDMA tables, packed pictures, a script, numbers,
fading colours and music with 8 voices and echo.  They play by themselves (a pressed button takes over).

  field   seen from above, clouds over everything (colour math with the sub screen), a text box cut out by a window
  cave    seen from above, darkness subtracted outside a round window that is computed anew all the time
  battle  a menu below the picture (IRQ), the background in waves line by line, a gradient, big sprites
  run     seen from the side, hills at 8 speeds, half transparent water in the lower part
  sa1     field, with the SA-1: it moves the objects and makes the sprite list while the main processor draws and streams
  sa1b    battle, the same way
  race    a mode 7 road in perspective: the DSP-1 computes the matrix of every line and where the other drivers stand
  poly    Super FX: turning solids of polygons over a mode 2 horizon that leans, with sprites
  spin    Super FX: turned and scaled pictures as big sprites, in a level like "run"
A picture depends on the number of steps (tick), never on the number of pictures (frame), and no table is written while the HDMA reads it:
on a slower machine the pictures are the same, each for longer (../strict/strict.sh compares them).
SYMS=1 in the environment lists the addresses.  With an even seed battle, run and race do without colour math (as sa1b).  Everything is made here from the seed.  Not tried on a real console.  Used by ../../layout/free/scenes.tsv."""
import argparse, math, os, random, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import art, asm, chips, engine, music            # noqa: E402
from engine import dma                           # noqa: E402

RAM = dict(frame=0, ready=2, camx=4, camy=6, pad=8, lastcol=0xa, lastrow=0xc, bg2x=0xe, t0=0x10, t1=0x12, t2=0x14, t3=0x16, t4=0x18, t5=0x1a, t6=0x1c, t7=0x1e,
           coladdr=0x20, colsize=0x22, rowaddr=0x24, rowsize=0x26, sc=0x28, sc_wait=0x2c, sc_back=0x2e, textat=0x30, lzsrc=0x32, lzto=0x36, lzbits=0x38, lzflag=0x39,
           score=0x3a, bcd=0x3c, fadeat=0x3e, fademask=0x40, winx=0x42, winy=0x44, sfx=0x46, tick=0x48, bg2y=0x4a, angle=0x4c, irqs=0x68, irqline=0x6a, seenx=0x6c, seeny=0x6e, u0=0x50, u1=0x52, u2=0x54, u3=0x56, u4=0x58,
           u5=0x5a, u6=0x5c, u7=0x5e, hud=0x430, colbuf=0x4b0, rowbuf=0x4f0, vars=0x570, cgram=0x600, wintab=0x800, wavetab=0xa00)
OBJ = 'cur a b c m seed hits at n hi acc x y attr ptr left pad camx camy'.split()     # o_...: the variables of the objects' part, from $80

IRQ = '''
irq: rep #$20                ; the lower part of the picture has a scroll of its own
 pha
 sep #$20
 lda.l $004211
 lda #0
 sta.l $00210d
 sta.l $00210d
 sta.l $00210e
 sta.l $00210e
 rep #$20
 pla
 rti
'''

LATE = ''.join(' lda seen%s\n sta $210%s\n lda seen%s+1\n sta $210%s\n' % (a, r, a, r) for a, r in ('xd', 'ye'))      # what the IRQ changed, in a late picture, too


CLEAR = '''lda #0                    ; the unpacked pictures: they go out before the first of them is ready
 ldx #$ffe
@more_z: sta $7e4000,x
 dex
 dex
 bpl @more_z
 '''


def rom_header(rom, name, mode, kind, ram):
    h = 0x7fc0; rom[h:h + 21] = name.ljust(21).encode()
    rom[h + 21:h + 28] = bytes([mode, kind, 9, ram, 1, 0x33, 0]); rom[h + 28:h + 32] = b'\xff\xff\0\0'
    if kind & 0xf0 == 0x10: rom[h - 3] = 6
    s = sum(rom) & 0xffff; rom[h + 28:h + 32] = (s ^ 0xffff).to_bytes(2, 'little') + s.to_bytes(2, 'little')


def pieces(r, p, big, spin=False):          # shapes of the objects: 7 kinds x 4 steps, each some sprites (x, y, tile, colours, size)
    t = p + '_shapes: .dw ' + ','.join('%s_shape%d_%d' % (p, k, s) for k in range(7) for s in range(4)) + '\n'
    for k in range(7):
        n = 1 if k in (0, 6) else r.randrange(1, 3) if spin else r.randrange(2, 7) if big else r.randrange(1, 4); pal = r.randrange(8)
        at = [(r.randrange(-8, 9), r.randrange(-10, 9), r.random() < (.5 if big else .15)) for _ in range(n)]
        for s in range(4):
            t += '%s_shape%d_%d: .db %d' % (p, k, s, n)
            for i, (x, y, l) in enumerate(at):
                if l: tl = 128 + 4 * ((s + i) % 4) if spin else 128 + 0x40 * (k % 4) + 4 * s
                else: tl = (k * 4 + s) % 8 * 2 + (k * 4 + s) // 8 * 32
                t += ',%d,%d,%d,%d,%d' % (x + (s & 1) * (i & 1) & 255, y & 255, tl & 255, tl >> 8 | (pal + i) % 8 << 1 | 0x20, l)
            t += '\n'
    return t


def script(r):                  # some hundred commands: sums, tests, loops, a word now and then
    b = bytearray(); v = lambda: r.randrange(32) * 2
    calls = []
    for _ in range(60):
        k = r.randrange(8)
        if k < 2: b += bytes([1, v()]) + r.randrange(65536).to_bytes(2, 'little')
        elif k < 4: b += bytes([2, v(), v()])
        elif k == 4: b += bytes([3, v()]) + r.randrange(65536).to_bytes(2, 'little') + b'\3' + bytes([2, v(), v()])
        elif k == 5: b += bytes([7, v()])
        elif k == 6:
            c = v(); b += bytes([1, c, r.randrange(2, 9), 0]); n = len(b); b += bytes([2, (c + 2) % 64, v(), 7, (c + 4) % 64]); b += bytes([6, c, n - len(b) - 3 & 255])
        else:
            for _ in range(r.randrange(2, 7)): b += bytes([5, r.randrange(32, 128)])
            b += bytes([4, r.randrange(1, 3)])
        if r.random() < .1: calls.append(len(b) + 1); b += b'\x08\0\0'
    b += b'\0'
    for c in calls: b[c:c + 2] = len(b).to_bytes(2, 'little')
    return bytes(b + bytes([2, v(), v(), 7, v(), 9]))


def build(look, seed):
    r = random.Random('%s %d' % (look, seed)); chip = {'sa1': 'sa1', 'sa1b': 'sa1', 'race': 'dsp', 'poly': 'gsu', 'spin': 'gsu'}.get(look, '')
    base = {'sa1': 'field', 'sa1b': 'battle', 'spin': 'run'}.get(look, look); side = base == 'run'; sa1 = chip == 'sa1'; big = base == 'battle' or look == 'spin'; plain = look == 'sa1b' or seed % 2 == 0
    fast = not chip; rom = bytearray(0x80000); s = dict(RAM); w = random.Random(seed)
    OB, OAMB = (0x6100, 0x6800) if sa1 else (0x1000, 0x200)
    s.update({'o_' + n: 0x80 + 2 * i for i, n in enumerate(OBJ)}); s.update({'v_' + n: 0x80 + 2 * i + (0x3000 if sa1 else 0) for i, n in enumerate(OBJ)})
    s.update(FAST=int(fast), TOP=0x180 if not side else 0x2c0, PX=OB + 0x40, PY=OB + 4 * 0x40)
    # the data, bank after bank of 32 KiB
    at = [0x10000]; hi = 0x800000 if fast else 0

    def data(name, b, bank=True):
        a = at[0]
        if bank and (a & 0x7fff) + len(b) > 0x8000: a = a + 0x7fff & ~0x7fff
        rom[a:a + len(b)] = b; at[0] = a + len(b); s[name] = (a >> 15) << 16 | a & 0x7fff | 0x8000 | hi; s[name + '_n'] = len(b)
    song = music.program(random.Random(seed + 100), r.choice((9, 11, 13)))
    song += bytes(-len(song) - 1 & 15) + b'\0' if len(song) & 15 else b''
    data('SONG', song)
    data('MAP', art.world(w, side)); data('BLOCKTAB', art.metatab(w)); data('BLOCKS', bytes(int(m // 8 in (1, 3, 6) or (m // 8 == 2 and not side)) for m in range(64)) + bytes(1))
    tiles = art.metas(w); data('TILES', tiles); data('FONT', art.font(w)); data('SPRITES', art.sprites(w)); data('PALETTE', art.palette(w))
    data('LAYER', art.layer(w, [32, 33, 34, 35, 36, 37, 38, 39] if base == 'field' else [40, 41, 42, 43, 44, 45, 46, 47, 32, 32]))
    water = b''.join(art.metas(random.Random(seed + i // 2))[24 * 128 + (i & 1) * 64:][:1024] for i in range(4)); data('PACKED', art.pack(water))
    data('CODE', script(r))
    data('ROUND', bytes(int(math.sqrt(max(0, (i + 32) ** 2 - d * d))) for i in range(32) for d in range(128)))
    pads = [r.choice((0x100, 0x100, 0x100, 0x200, 0x8100, 0x8100, 0x500, 0x900, 0x400, 0x800, 0x8200, 0)) for _ in range(64)]
    data('PADS', b''.join(p.to_bytes(2, 'little') for p in pads))
    s.update(LZSIZE=len(water), LZBYTES=r.randrange(30, 60) if chip in ('dsp', 'gsu') else r.randrange(90, 160), FADES=r.randrange(8, 14) if chip in ('dsp', 'gsu') else r.randrange(12, 28), WAVES=224)
    c = asm.Program('65816', 0x8000, s); add = c.add
    add(engine.BOOT)
    if sa1: add(chips.SA1_BOOT)
    add(' jsr upload\n jsr pictures\n jsr setup\n rep #$30\n jsr begin\n sep #$20\n lda #$81\n sta $4200\n lda #$0f\n sta $2100\n cli\n rep #$30\n.a16\n.i16')
    # what happens in every picture
    main = [' inc tick\n jsr input']
    if not sa1: main += [' jsr m_run']
    if base not in ('race', 'poly'): main += [' jsr camera']
    if sa1: main += [' sep #$20\n lda #1\n sta $3002\n rep #$20']     # the SA-1 begins, and reads where the camera is
    if base not in ('race', 'poly'): main += [' jsr stream']
    if chip in ('dsp', 'gsu'): main += [' jsr chip']
    if not sa1: main += [' jsr m_sprites']
    main += [' jsr script\n jsr numbers\n jsr fade\n jsr unpack']
    main += {'field': [], 'cave': [' jsr circle'], 'battle': [' jsr wave'], 'run': [' jsr bands'], 'race': [], 'poly': []}[base]
    if sa1: main += ['sawait: lda $3004\n and #$ff\n beq sawait\n stz $3004']
    add('main:\n' + '\n'.join(main) + '\n lda #1\n sta ready\nidle: lda ready\n bne idle\n jmp main')
    add('''
input: lda tick
 lsr a
 lsr a
 lsr a
 lsr a
 and #$7e
 tax
 lda PADS,x
 ldx pad
 beq @auto
 txa
@auto: sta v_pad
 lda v_hits
 cmp score
 beq @same
 inc sfx
@same: sta score
 rts
camera: lda PX               ; follows the player, 7 dots a picture at most
 sec
 sbc #120
 bpl @a
 lda #0
@a: cmp #1784
 bcc @b
 lda #1784
@b: sec
 sbc camx
 bmi @neg
 cmp #7
 bcc @c
 lda #7
 bra @c
@neg: cmp #-7
 bcs @c
 lda #-7
@c: clc
 adc camx
 sta camx
 lda PY
 sec
 sbc #110
 bpl @d
 lda #0
@d: cmp #280
 bcc @e
 lda #280
@e: sec
 sbc camy
 bmi @up
 cmp #6
 bcc @f
 lda #6
 bra @f
@up: cmp #-6
 bcs @f
 lda #-6
@f: clc
 adc camy
 sta camy
 lda camx
 sta v_camx
 lda camy
 sta v_camy
 lda camx
 lsr a
 clc
 adc tick
 sta bg2x
 lda camy
 lsr a
 sta bg2y
 lda PX
 sec
 sbc camx
 clc
 adc #8
 sta winx
 lda PY
 sec
 sbc camy
 clc
 adc #8
 sta winy
 rts''')
    if sa1: add(chips.SA1_MAIN); add(engine.objects('a', side, OB, OAMB, 'sa1')); add(pieces(r, 'a', big))
    else: add(engine.objects('m', side, OB, OAMB, 'cpu')); add(pieces(r, 'm', big, look == 'spin'))
    sine = ','.join(str(round(127 * math.sin(i * math.pi / 128)) & 255) for i in range(256))
    add(('a' if sa1 else 'm') + '_sine:\nmain_sine: .db ' + sine)
    if sa1: add('m_sine = 0')
    for t in (engine.UNPACK, engine.SCRIPT, engine.STREAM, engine.NUMBERS, engine.FADE, engine.CIRCLE, engine.WAVE, engine.BANDS): add('.a16\n.i16' + t)
    if chip == 'dsp': add(chips.dsp(s, data))
    if chip == 'gsu': add(chips.gsu(look, s, data, rom, r))
    # once, at the start
    put = lambda reg, v: ' lda #$%02x\n sta $%x\n' % (v & 255, reg)
    kinds = [1] + [r.choice((2, 3, 4, 5) if side else (2, 3, 5, 3, 5)) for _ in range(engine.COUNT - 5)] + [6] * 4
    add('''
begin: ldx #0
@o: lda kindtab,x
 sta %d,x
 lda xtab,x
 sta %d,x
 lda ytab,x
 sta %d,x
 sta %d,x
 lda timetab,x
 sta %d,x
 inx
 inx
 cpx #%d
 bne @o
 lda #$ace1
 sta v_seed
 lda #CODE&$ffff
 sta sc
 lda #^CODE
 sta sc+2
 lda #PACKED&$ffff
 sta lzsrc
 lda #^PACKED
 sta lzsrc+2
 lda #64
 sta textat
 ldx #126
 lda #$2400
@h: sta hud,x
 dex
 dex
 bpl @h
 ldx #510
@c: lda PALETTE,x
 sta cgram,x
 dex
 dex
 bpl @c
 lda #$20
 sta v_camy
 sta camy
 stz lastcol
 lda #33                     ; the first picture of the map, column by column
 sta u0
@m: lda u0
 dec a
 sta t0
 jsr column
 sep #$10
.a16
.i8
%s
 rep #$10
.i16
 dec u0
 bne @m
 lda camy
 lsr a
 lsr a
 lsr a
 sta lastrow
 jmp more
kindtab: .dw %s
xtab: .dw %s
ytab: .dw %s
timetab: .dw %s''' % (OB, OB + 0x40, OB + 4 * 0x40, OB + 8 * 0x40, OB + 7 * 0x40, engine.COUNT * 2, dma('#colbuf', '0', 0x18, 1, '64', 'coladdr', 0x81),
                      ','.join(map(str, kinds)), ','.join(str(r.randrange(16, 700) if base not in ('battle', 'poly', 'race') else r.randrange(10, 230)) for _ in kinds),
                      ','.join(str(r.randrange(40, 200)) for _ in kinds), ','.join(str(r.randrange(128)) for _ in kinds)))
    # registers of each look, and its HDMA: channel, mode, register, table
    regs = {0x2101: 0x63, 0x2105: 9, 0x2107: 1, 0x2108: 9, 0x2109: 0x10, 0x210b: 0x22, 0x210c: 4, 0x212c: 0x17, 0x2130: 0, 0x2131: 0, 0x2132: 0xe0}
    hdma, tab, flip = [], '', None
    grad = lambda n, f: '.db ' + ','.join('%d,%s' % (224 // n, ','.join(str(x) for x in f(i))) for i in range(n)) + ',0\n'
    if base in ('field', 'battle'):
        tab += 'boxtab: .db 24,1,0,%d,16,239,%d,1,0,127,1,0,1,1,0,0\n' % (40, 20)
        hdma += [(1, 1, 0x26, 'boxtab')]
    if base == 'field':
        regs.update({0x212c: 0x15, 0x212d: 2, 0x2130: 0x22, 0x2131: 0x71, 0x2125: 0x20, 0x2123: 2 if r.random() < .5 else 0, 0x212e: 1})
        tab += 'gradtab: ' + grad(32, lambda i: (0x20 | i // 4, 0x40 | 0x80 | (31 - i) // 3)); hdma += [(2, 2, 0x32, 'gradtab')]
    if base == 'cave':
        regs.update({0x2130: 0x20, 0x2131: 0xb7, 0x2125: 0x20, 0x2132: 0xec})
        tab += 'circtab: .db $f0\n .dw wintab\n .db $f0\n .dw wintab+224\n .db 0\ndarktab: ' + grad(56, lambda i: (0xe0 | 8 + int(5 * math.sin(i / 6)),))
        tab += 'circtab2: .db $f0\n .dw wintab+$400\n .db $f0\n .dw wintab+$4e0\n .db 0\n'
        hdma += [(1, 0x41, 0x26, 'circtab'), (2, 0, 0x32, 'darktab')]; flip = 1, 'circtab2', 'circtab', ' inc a\n lsr a\n'
    if base == 'battle':
        regs.update({0x212c: 0x17, 0x2131: 0x22, 0x2123: 3, 0x212e: 1, 0x2130: 0})
        tab += 'wavehdma: .db $f0\n .dw wavetab\n .db $f0\n .dw wavetab+224\n .db 0\ngradtab: ' + grad(56, lambda i: (0x20 | i // 3, 0xc0 | (56 - i) // 4))
        tab += 'wavehdma2: .db $f0\n .dw wavetab+$400\n .db $f0\n .dw wavetab+$4e0\n .db 0\n'
        hdma += [(3, 0x42, 0x0f, 'wavehdma'), (2, 2, 0x32, 'gradtab')]; flip = 3, 'wavehdma', 'wavehdma2', ''
    if base == 'run':
        tab += 'maintab: .db 100,$17,0,56,$17,0,1,$15,2,0\nmathtab: .db 100,0,56,0,1,$41,0\ngradtab: ' + grad(32, lambda i: (0x20 | i // 3, 0xc0 | (31 - i) // 3))
        regs.update({0x2130: 2}); hdma += [(3, 2, 0x0f, 'wavetab'), (4, 1, 0x2c, 'maintab'), (5, 0, 0x31, 'mathtab'), (2, 2, 0x32, 'gradtab')]; flip = 3, 'wavetab', 'wavetab+$400', ''
    if plain and base in ('battle', 'run'): regs.update({0x2131: 0}); hdma = [h for h in hdma if h[3] not in ('gradtab', 'mathtab')]    # no colour math: another renderer
    extra = ''
    if base == 'cave': extra = 'lda #1                    ; both windows shut\n ldx #$5be\n@shut: sta wintab,x\n dex\n dex\n bpl @shut\n rts'
    if look == 'spin': extra = 'jmp chipon'
    if base in ('race', 'poly'): extra = chips.setup(look, regs, hdma, plain); tab += chips.tables(look)
    add('setup: sep #$20\n.a8\n rep #$10\n.i16\n' + ''.join(put(a, v) for a, v in regs.items()))
    for ch, m, reg, t in hdma:
        if chip == 'gsu' and t + ':' in tab: t = '%s-tabs+$%x' % (t, chips.TABS)      # the chip has the ROM: a copy in work RAM
        add(' lda #$%02x\n sta $43%x0\n lda #$%02x\n sta $43%x1\n ldx #%s\n stx $43%x2\n lda #0\n sta $43%x4\n lda #0\n sta $43%x7\n' % (m, ch, reg, ch, t, ch, ch, ch))
    add(' rep #$20\n rts\n' + ('tabs: .any\n' + tab + '\ntabs2: .any\n' if chip == 'gsu' else tab) + '\nmore: ' + CLEAR + (extra or 'rts'))
    v = {'poly': chips.POLY_VRAM, 'race': chips.RACE_VRAM}.get(base) or [('LAYER', 0x800), ('TILES', 0x2000), ('FONT', 0x4000), ('SPRITES', 0x6000)]
    add('pictures: rep #$20\n sep #$10\n.a16\n.i8\n' + ''.join(dma('#%s&$ffff' % n, '^' + n, 0x18, 1, n + '_n', '#$%x' % a) for n, a in v) + ' rep #$10\n.i16\n rts')
    add('''
upload: sep #$20             ; the sound program, by the protocol of the SPC700's own ROM
 rep #$10
.i16
 ldx #$bbaa
@w: cpx $2140
 bne @w
 ldx #$0200
 stx $2142
 lda #1
 sta $2141
 lda #$cc
 sta $2140
@k: cmp $2140
 bne @k
 ldx #0
@b: lda SONG,x
 sta $2141
 txa
 sta $2140
@e: cmp $2140
 bne @e
 inx
 cpx #SONG_n
 bne @b
 ldy #$0200
 sty $2142
 stz $2141
 txa
 clc
 adc #3
 sta $2140
 rts''')
    # vertical blank
    n = engine.NMI + '.a16\n.i8\n'
    n += dma('#$0800' if sa1 else '#$0200', '$40' if sa1 else '0', 4, 0, '544').replace(' lda #$0400\n', ' stz $2102\n lda #$0400\n', 1)
    n += dma('#cgram', '0', 0x22, 0, '512').replace(' lda #$2200\n', ' ldx #0\n stx $2121\n lda #$2200\n', 1)
    if base not in ('race', 'poly'):
        n += ' lda colsize\n beq @nocol\n' + dma('#colbuf', '0', 0x18, 1, '64', 'coladdr', 0x81) + '@nocol: lda rowsize\n beq @norow\n' + dma('#rowbuf', '0', 0x18, 1, '64', 'rowaddr')
        n += ' lda rowaddr\n ora #$400\n sta rowaddr\n' + dma('#rowbuf+64', '0', 0x18, 1, '64', 'rowaddr') + '@norow:\n'
        n += dma('#hud', '0', 0x18, 1, '128', '#$1020') + ' lda tick\n and #3\n xba\n asl a\n asl a\n clc\n adc #$4000\n sta u7\n'
        n += dma('u7', '$7e', 0x18, 1, '$400', '#$2600')
        if look == 'spin': n += dma('#$4000', '$70', 0x18, 1, '$800', '#$6800')
        n += ' sep #$20\n.a8\n' + ''.join(' lda %s\n sta $%x\n lda %s+1\n sta $%x\n' % (v, a, v, a) for v, a in (('camx', 0x210d), ('camy', 0x210e), ('bg2x', 0x210f), ('bg2y', 0x2110)))
    else: n += chips.nmi(look)
    if flip: n = n.replace(engine.NMI + '.a16\n.i8\n', engine.NMI + '.a16\n.i8\n lda tick\n%s lsr a\n lda #%s\n bcc @flip\n lda #%s\n@flip: sta $43%x2\n' % (flip[3], flip[1], flip[2], flip[0]), 1)     # the table that is ready
    irq = base == 'battle'
    if irq: n += ' ldx camx\n stx seenx\n ldx camx+1\n stx seenx+1\n ldx camy\n stx seeny\n ldx camy+1\n stx seeny+1\n lda #160\n sta $4209\n stz $420a\n lda $4211\n lda #$a1\n sta $4200\n'
    n += '''
 lda #$%02x
 sta $420c
 lda sfx
 sta $2140
@late: .any
 sep #$20
.a8
%s@joy: lda $4212
 lsr a
 bcs @joy
 rep #$20
 lda $4218
 sta pad
 inc frame
 stz ready
 rep #$30
 pld
 plb
 ply
 plx
 pla
%s
%s
nmi0: jml.l nmi24
irq0: jml.l irq24''' % (sum(1 << h[0] for h in hdma), LATE if irq else '', chips.NMI_END if chip == 'gsu' else ' rti', chips.RACE_IRQ if base == 'race' else IRQ)
    add(n)
    s.update(start24=s['start'] | hi, nmi24=s['nmi'] | hi, irq24=s['irq'] | hi)
    code = c.bytes()
    if len(code) > 0x7f00: raise SystemExit('scene.py: %s: %d bytes of code' % (look, len(code)))
    rom[:len(code)] = code
    for a, l in ((0x7fea, 'nmi0'), (0x7fee, 'irq0'), (0x7ffc, 'reset'), (0x7ffa, 'nmi0'), (0x7ffe, 'irq0')): rom[a:a + 2] = s[l].to_bytes(2, 'little')
    if chip == 'gsu':
        for a, v in chips.VECTORS.items(): rom[a:a + 2] = v.to_bytes(2, 'little')
        rom[0x7fbd] = 6             # 64 KB of RAM for the chip
    mode, kind, ram = {'': (0x30, 0, 0), 'sa1': (0x23, 0x35, 5), 'dsp': (0x20, 3, 0), 'gsu': (0x20, 0x15, 0)}[chip]
    rom_header(rom, 'FROG2000 ' + look.upper(), mode, kind, ram)
    return rom, c


if __name__ == '__main__':
    ap = argparse.ArgumentParser(); ap.add_argument('look'); ap.add_argument('out'); ap.add_argument('--seed', type=int, default=1); a = ap.parse_args()
    rom, c = build(a.look, a.seed); open(a.out, 'wb').write(rom)
    print('%s: %s, %d bytes of code' % (a.out, a.look, c.pc - 0x8000))
    if os.environ.get('SYMS'): print('\n'.join('%06x %s' % (v, k) for k, v in sorted(c.s.items(), key=lambda x: x[1])))

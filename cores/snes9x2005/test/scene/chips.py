# SPDX-License-Identifier: MIT
"""chips.py: what the extra chips do in the programs of scene.py: the SA-1's part of a game, the DSP-1's road, the Super FX's solids and
turned pictures."""
import math, random
import art, asm
from engine import dma, COUNT

SA1_BOOT = '''
 sep #$20
.a8
 lda #$20
 sta $2200
 lda #<sa_start
 sta $2203
 lda #>sa_start
 sta $2204
 stz $2224                   ; BW-RAM at $6000.  After a reset nobody may write BW-RAM or I-RAM: each processor opens them for itself
 stz $2228
 lda #$80
 sta $2226
 lda #$ff
 sta $2229
 rep #$30
 lda #0
 ldx #$1efe                  ; without the 256 bytes that $2228 may still keep closed: nothing here uses them
@z: sta $6100,x
 dex
 dex
 bpl @z
 ldx #$7fe
@y: sta $3000,x
 dex
 dex
 bpl @y
 sep #$20
 stz $2200
 rep #$30
'''


SA1_MAIN = '''
sa_start: sei                ; the SA-1: waits for a picture to compute
 clc
 xce
 rep #$38
.a16
.i16
 ldx #$37ff
 txs
 lda #$3000
 tcd
 sep #$20
 stz $2209                   ; the 65816 keeps its own vectors: only the SA-1 can say so
 stz $2225
 lda #$80
 sta $2227
 lda #$ff
 sta $222a                   ; the stack is in I-RAM: before the first push
 pea $0000
 plb
 plb
@wait: lda $02
 beq @wait
 stz $02
 rep #$30
 jsr a_run
 jsr a_sprites
 jsr sa_heat
 sep #$20
 lda #1
 sta $04
 bra @wait
.a16
sa_heat: ldx o_at            ; a map of where the danger is: every cell goes towards its neighbours
 ldy #40
 lda $06
 clc
 adc #80
 cmp #1520
 bcc @k
 lda #0
@k: sta $06
 tax
@c: lda $7040,x
 clc
 adc $6fc0,x
 adc $7002,x
 adc $6ffe,x
 lsr a
 lsr a
 and #$3fff
 sta o_a
 lda $7000,x
 lsr a
 clc
 adc o_a
 lsr a
 adc #0
 sta $7000,x
 inx
 inx
 dey
 bne @c
 ldx #0                      ; and every object adds to it
@o: lda $6140,x
 lsr a
 lsr a
 lsr a
 and #$3e
 sta o_a
 lda $6200,x
 asl a
 asl a
 and #$3c0
 ora o_a
 tay
 lda $7000,y
 clc
 adc #$40
 sta $7000,y
 inx
 inx
 cpx #56
 bne @o
 rts
'''


# ---------------------------------------------------------------- DSP-1
LINES, TOP = 128, 96            # the road: from line 96 down
RACERS = 8
RACE_VRAM = [('ROAD', 0), ('LAYER', 0x4000), ('SKY', 0x5800), ('SPRITES', 0x6000)]


def road(r):                    # 128 x 128 tiles of 8 bits and their map: grass, a ring road with kerbs, water inside
    tiles = [[n * 16 + 3 + r.randrange(3) + (x ^ y) % 3 for y in range(8) for x in range(8)] for n in range(8)]
    kinds = [bytes(tiles[k % 8][i] + k // 8 % 4 for i in range(64)) for k in range(256)]; m = bytearray(16384)
    for y in range(128):
        for x in range(128):
            d = math.hypot((x - 64) / 50, (y - 64) / 40) + .06 * math.sin(math.atan2(y - 64, x - 64) * 5); e = abs(d - .85)
            k = 1 if e < .11 else 2 if e < .14 else 3 if d < .4 else 4 + (x // 4 + y // 4) % 2
            m[y * 128 + x] = k + 8 * r.randrange(4)
    c = b''.join(kinds); return bytes(b for i in range(16384) for b in (m[i], c[i]))


# The chip answers in the banks $30-$3F only (a LoROM cartridge of 1 MB without RAM).  Bit 7 of its status says that it has taken the last
# byte or that the next one is there, so every byte or word waits for it.  The matrix of a line comes from command $04 (sine and cosine
# times a radius) and not from $0A: nothing that is public says how the lines of $0A follow each other, or what ends them.
EYE, SCREEN, LEAN = 160, 256, 0x3300 * math.pi / 0x8000   # the driver to the eye, the eye to the picture, how far it leans back
HIGH = EYE * math.cos(LEAN)
BEHIND = EYE * math.sin(LEAN) - HIGH * (1 - math.cos(LEAN)) / math.sin(LEAN)
HORIZON = 112 + SCREEN * (1 - math.cos(LEAN)) / math.sin(LEAN)


def dsp(s, data):
    r = random.Random(5); data('ROAD', road(r)); data('SKY', art.metas(random.Random(9))[128 * 32:192 * 32])
    way = [(int(512 + 8 * 50 * .85 * math.cos(i * math.pi / 6)), int(512 + 8 * 40 * .85 * math.sin(i * math.pi / 6))) for i in range(12)]
    s.update(wx=0x1400, wy=0x1440, wa=0x1480, wn=0x14c0, wt=0x1500, DR=0x308000, SR=0x30c000, m7cx=0x1544, m7cy=0x1546, which=0x1548, wd=0x1580)
    cmd = lambda n: ' lda #$%02x\n jsr dspcmd\n' % n
    n = iter(range(1000)); ready = lambda: '@ready{0}: lda.l SR\n bpl @ready{0}\n'.format(next(n))
    snd = lambda *v: ''.join(ready() + ' lda %s\n sta.l DR\n' % x for x in v)
    get = lambda *v: ''.join(ready() + ' lda.l DR\n' + (' sta %s\n' % x if x else '') for x in v)
    return """
dspcmd: sep #$20             ; a command for the DSP-1, when it is ready
 pha
@w: lda.l SR
 bpl @w
 pla
 sta.l DR
 rep #$20
 rts
chip: ldx #0                 ; every driver goes for the next mark on the road
@car: ldy wn,x
 lda wayx,y
 sec
 sbc wx,x
 sta u0
 lda wayy,y
 sec
 sbc wy,x
 sta u1
""" + cmd(0x28) + snd('u0', 'u1', '#0') + get('u2') + """ lda u0                      ; near enough for the next mark?  Not by $28: the first DSP-1 gets that wrong now and then
 bpl @px
 eor #$ffff
 inc a
@px: cmp #56
 bcs @far
 lda u1
 bpl @py
 eor #$ffff
 inc a
@py: cmp #56
 bcs @far
 tya
 inc a
 inc a
 cmp #24
 bcc @n
 lda #0
@n: sta wn,x
@far: lda wa,x               ; on which side: turned by the driver's own angle
 sta u3
""" + cmd(0x0c) + snd('u3', 'u0', 'u1') + get('u4', 'u5') + """ lda u5
 bmi @left
 lda wa,x
 clc
 adc wt,x
 bra @turn
@left: lda wa,x
 sec
 sbc wt,x
@turn: sta wa,x
""" + cmd(0x04) + snd('wa,x', '#$0300') + get('u6', 'u7') + """ lda u7                    ; a step forward, with 8 bits behind the point
 ldy #0
 jsr step
 lda u6
 ldy #2
 jsr step
 inx
 inx
 cpx #RACERS*2
 jne @car
""".replace('RACERS', str(RACERS)) + ' lda wa\n sec\n sbc #$4000\n sta u3\n' + cmd(0x02) + snd('wx', 'wy', '#0', '#%d' % EYE, '#%d' % SCREEN, 'u3', '#$3300') + get('', '', '', '') + cmd(0x04) + snd('wa', '#%d' % round(BEHIND)) + get('u0', 'u1') + """ lda wx                  ; the place that the road turns around: the picture looks back at the others
 clc
 adc u1
 sta m7cx
 lda wy
 clc
 adc u0
 sta m7cy
 lda which
 eor #2
 sta which
 beq @one
 ldx #$800
 bra @go
@one: ldx #0
@go: ldy #0
@line: sep #$20
@w: lda.l SR
 bpl @w
 lda #4
 sta.l DR
 rep #$20
""" + snd('wa', 'roadt,y') + get('') + """ sta $7e6000,x               ; one command for two lines
 sta $7e6004,x
 sta $7e6402,x
 sta $7e6406,x
""" + get('') + """ sta $7e6002,x
 sta $7e6006,x
 eor #$ffff
 inc a
 sta $7e6400,x
 sta $7e6404,x
 txa
 clc
 adc #8
 tax
 iny
 iny
 cpy #%d
 bne @line
 ldx #2
@seen: """ % LINES + cmd(0x06) + snd('wx,x', 'wy,x', '#4') + get('u0', 'u1', 'u2') + """ lda u2                  ; where the others are to be seen, and how big
 beq @hide
 bmi @hide
 cmp #$600
 bcs @hide
 lda u0
 clc
 adc #120
 sta $1040,x
 lda u1
 clc
 adc #104
 sta $1100,x
 cmp #TOP-16
 bcc @hide
 lda u2
 cmp #$90
 lda #6
 bcc @kind
 lda u2
 cmp #$180
 lda #5
 bcc @kind
 lda #4
@kind: sta $1000,x
 lda wa,x
 sec
 sbc wa
 rol a
 rol a
 rol a
 and #3
 sta $12c0,x
 bra @next
@hide: stz $1000,x
@next: inx
 inx
 cpx #RACERS*2
 jne @seen
 lda #120
 sta $1040
 lda #168
 sta $1100
 lda #3
 sta $1000
 lda wa
 lsr a
 lsr a
 lsr a
 lsr a
 lsr a
 lsr a
 sta bg2x
 lda #32
 sta bg2y
 lda #0
 sta v_camx
 sta v_camy
 rts
step: phy                    ; Y 0: east, 2: south
 phx
 cpy #0
 beq @x
 txa
 clc
 adc #wy-wx
 tax
@x: lda u7
 cpy #0
 beq @v
 lda u6
@v: sep #$20
 clc
 adc wd,x
 sta wd,x
 rep #$20
 lda u7
 cpy #0
 beq @w
 lda u6
@w: xba
 and #$ff
 bit #$80
 beq @p
 ora #$ff00
@p: adc wx,x
 sta wx,x
 plx
 ply
 rts
wayx: .dw """.replace('RACERS', str(RACERS)).replace('TOP', str(TOP)) + ','.join(str(x) for x, _ in way) + '\nwayy: .dw ' + ','.join(str(y) for _, y in way) + \
        '\nroadt: .dw ' + ','.join(str(round(256 * HIGH / (SCREEN * math.cos(LEAN) + (TOP + i + .5 - 112) * math.sin(LEAN)))) for i in range(0, LINES, 2)) + '\n'


def setup(look, regs, hdma, plain):
    if look == 'race':          # the road ends at a window that an IRQ moves every 12 lines
        regs.update({0x2105: 1, 0x2108: 0x41, 0x210b: 0x50, 0x212c: 0x12, 0x211a: 0, 0x2131: 0 if plain else 0x21, 0x2130: 0, 0x2123: 3, 0x212e: 1, 0x2126: 0, 0x2127: 255})
        hdma += [(4, 0, 0x2c, 'maintab'), (5, 0, 5, 'modetab'), (6, 0x43, 0x1b, 'abtab0'), (7, 0x43, 0x1d, 'cdtab0'), (2, 0, 0x32, 'hazetab')][:4 if plain else 5]
        return """ldx #%d
@l: txa
 asl a
 asl a
 clc
 adc #%d
 sta wx,x
 txa
 and #14
 asl a
 asl a
 asl a
 clc
 adc #480
 sta wy,x
 stz wa,x
 stz wn,x
 txa
 asl a
 asl a
 asl a
 asl a
 adc #$0180
 sta wt,x
 dex
 dex
 bpl @l
 ldx #%d
@z: stz $1000+%d,x
 dex
 dex
 bpl @z
 rts""" % (RACERS * 2 - 2, 700, COUNT * 2 - 2 - RACERS * 2, RACERS * 2)
    regs.update({0x2105: 2, 0x2107: 0, 0x2108: 9, 0x2109: 4, 0x210b: 0x12, 0x212c: 0x13, 0x2131: 0x22})
    hdma += [(2, 2, 0x32, 'gradtab')]
    return POLY_MORE


def tables(look):
    if look == 'race':
        t = 'maintab: .db %d,$12,1,$11,0\nmodetab: .db %d,1,1,7,0\n' % (TOP, TOP)
        for b in (0, 1):
            for n, a in (('ab', 0x6000), ('cd', 0x6400)):
                a += b * 0x800; t += '%stab%d: .db %d\n .dw $%x\n .db $ff\n .dw $%x\n .db %d\n .dw $%x\n .db 0\n' % (n, b, TOP, a, a, 128 + LINES - 127, a + 508)
        return t + 'abtabs: .dw abtab0,abtab1\ncdtabs: .dw cdtab0,cdtab1\nhazetab: .db ' + ','.join('4,%d' % (0xe0 | (max(0, i - 6) if i < 22 else max(0, 15 - (i - 22)))) for i in range(56)) + ',0\n'
    return 'gradtab: .db ' + ','.join('7,%d,%d' % (0x20 | i // 3, 0xc0 | (31 - i) // 3) for i in range(32)) + ',0\n'



RACE_IRQ = '''
irq: rep #$30
 pha
 phx
 phb
 pea $0000
 plb
 plb
 sep #$20
 lda $4211
 ldx irqs
 lda edges,x
 clc
 adc tick
 and #$1f
 sta $2126
 eor #$ff
 sta $2127
 lda irqline
 clc
 adc #12
 cmp #220
 bcc @more
 lda #TOP
 ldx #$ffff
@more: sta irqline
 sta $4209
 inx
 stx irqs
 rep #$30
 plb
 plx
 pla
 rti
edges: .db 30,22,16,11,7,4,2,1,0,3,9,17
'''.replace('TOP', str(TOP))


def nmi(look):
    two = lambda v, a: ' lda %s\n sta $%x\n lda %s+1\n sta $%x\n' % (v, a, v, a)
    if look == 'race':
        return ' stz irqs\n ldx #%d\n stx irqline\n stx $4209\n ldx #0\n stx $420a\n ldx #$a1\n stx $4200\n' % TOP + ' lda m7cx\n sec\n sbc #128\n sta u6\n lda m7cy\n sec\n sbc #%d\n sta u7\n ldx which\n lda abtabs,x\n sta $4362\n lda cdtabs,x\n sta $4372\n' % round(HORIZON) + \
            ' sep #$20\n.a8\n lda #$7e\n sta $4367\n sta $4377\n' + two('m7cx', 0x211f) + two('m7cy', 0x2120) + two('u6', 0x210d) + two('u7', 0x210e) + two('bg2x', 0x210f) + two('bg2y', 0x2110) 
    return POLY_NMI


# ---------------------------------------------------------------- Super FX
POLY_VRAM = [('LAYER', 0x800), ('TILES', 0x1000), ('SPRITES', 0x6000)]
POLY_MORE = """sep #$20
 lda #GSU_OFF                ; the chip's memory belongs to the 65816 now
 sta $303a
 rep #$20
 lda #0                      ; and nobody knows what is in it
 ldx #$bffe
@z: sta $700000,x
 dex
 dex
 cpx #$fffe
 bne @z
 ldx #62                     ; the map of the drawn picture: 32 columns of 16 tiles from line 32 down
@m: stz colbuf,x
 dex
 dex
 bpl @m
 sep #$20
 lda #$80
 sta $2115
 rep #$20
 stz $2116
 ldy #0
@row: ldx #0
@col: cpy #4
 bcc @no
 cpy #20
 bcs @no
 txa
 asl a
 asl a
 asl a
 asl a
 sta u0
 tya
 clc
 adc u0
 adc #$03fc
 bra @put
@no: lda #$0400
@put: sta $2118
 inx
 cpx #32
 bne @col
 iny
 cpy #32
 bne @row
 lda #$20
 sta v_camy
 ldx #510
@r: lda ONEBY,x              ; the tables go into the chip's memory
 sta $700800,x
 lda DEPTH,x
 sta $700600,x
 dex
 dex
 bpl @r
 stz which
 lda #4
 sta upload4
 jmp chipon"""
POLY_NMI = """ lda upload4                 ; a quarter of the finished picture
 cmp #4
 bcs @none
 xba
 asl a
 asl a
 asl a
 sta u6
 lda vbase
 clc
 adc u6
 sta u7
 ldx #$80
 stx $2115
 lda u7
 sta $2116
 lda #$1801
 sta $4300
 lda u6
 asl a
 clc
 adc rbase
 sta $4302
 ldx #$70
 stx $4304
 lda #$1000
 sta $4305
 ldx #1
 stx $420b
 inc upload4
 lda upload4
 cmp #4
 bne @none
 ldx nba
 stx $210b
@none: ldx #$80
 stx $2115
 lda #$0420                  ; how far every column is moved up
 sta $2116
 lda #$1801
 sta $4300
 lda #colbuf
 sta $4302
 ldx #0
 stx $4304
 lda #64
 sta $4305
 ldx #1
 stx $420b
 sep #$20
.a8
 lda bg2x
 sta $210f
 lda bg2x+1
 sta $210f
 stz $210d
 stz $210d
 stz $210e
 stz $210e
"""
# While the chip works it has the cartridge's ROM and RAM, and the 65816 sees neither: it reads fixed bytes there, and the vectors of its
# interrupts are $0108 (NMI) and $010C (IRQ) in work RAM.  So whatever runs or is read beside the chip is in work RAM: the loop that
# waits, the way into an interrupt and out of it, the tables of the HDMA.  An interrupt takes ROM and RAM from the chip (it waits then)
# and gives them back at its end.  The bank registers $3036 and $303C are the chip's own: its programs set them (ROMB, RAMB).
STUB, TABS = 0x1d00, 0x1e00     # in work RAM; scmr: what $303A has to be, for the interrupt
VECTORS = {0x7fe4: 0x104, 0x7fe6: 0x100, 0x7fe8: 0x100, 0x7fea: 0x108, 0x7fee: 0x10c, 0x7ff4: 0x104, 0x7ff8: 0x100, 0x7ffa: 0x108, 0x7ffe: 0x10c}
NMI_END = ' jml.l nmi_out-stub+$%x' % STUB
GSU_ON = """
chipon: ldx #stub2-stub-1
 sep #$20
@s: lda stub,x
 sta $STUB,x
 dex
 bpl @s
 ldx #tabs2-tabs-1
@t: lda tabs,x
 sta $TABS,x
 dex
 bpl @t
 ldx #vectors2-vectors-1
@v: lda vectors,x
 sta $0100,x
 dex
 bpl @v
 lda #^GCODE
 sta $3034
 stz $3033
 lda #$80                    ; no IRQ at its end
 sta $3037
 lda #1
 sta $3039
 lda #GSU_OFF
 sta scmr
 sta $303a
 lda #$10
 sta $3038
 rep #$20
 rts
vectors: rti                 ; $0100 and $0104: BRK and COP, which nobody uses
 .db 0,0,0
 rti
 .db 0,0,0
 jml.l nmi_in-stub+$STUB       ; $0108
 rti                         ; $010C: no IRQ in these programs
vectors2:
.a16
.i16
stub: pha                    ; A: address.  The chip gets ROM and RAM, starts, and gives them back when it is done
 sep #$20
 lda #GSU_OFF+$18
 sta scmr
 sta $303a
 rep #$20
 pla
 sta $301e
stub1: lda $3030
 and #$20
 bne stub1
 sep #$20
 lda #GSU_OFF
 sta scmr
 sta $303a
 rep #$20
 rts
nmi_in: rep #$20
 pha
 sep #$20
 lda #GSU_OFF
 sta.l $00303a
 rep #$20
 pla
 jml.l nmi24
nmi_out: pha
 sep #$20
 lda.l scmr
 sta.l $00303a
 rep #$20
 pla
 rti
stub2:
""".replace('STUB', '%04x' % STUB).replace('TABS', '%04x' % TABS)
POLY_65816 = """
chip: inc angle
 ldx #COUNT*2-2              ; whoever flies away comes back on the other side
@near: lda $1040,x
 and #$ff
 sta $1040,x
 lda $1100,x
 cmp #$d0
 bcc @k
 lda #$20
 sta $1100,x
@k: dex
 dex
 bpl @near
 lda tick
 and #3
 sta u0
 bne @draw
 lda which                   ; every fourth picture: the finished one goes out, the other one is cleared
 eor #1
 sta which
 beq @a
 lda #$4000
 sta rbase
 lda #$2000
 sta vbase
 lda #$12
 sta nba
 lda #$20
 bra @b
@a: lda #$8000
 sta rbase
 lda #$4000
 sta vbase
 lda #$14
 sta nba
 lda #$10
@b: sep #$20
 sta $3038
 rep #$20
 xba
 asl a
 asl a
 sta $3002
 stz upload4
 lda #g_clear&$ffff
 jsr $1d00
@draw: lda u0                ; two solids in a picture
 asl a
 sta u1
 jsr solid
 inc u1
 jsr solid
 ldx #0                      ; the horizon leans
 lda angle
 lsr a
 and #$ff
 tay
 lda main_sine,y
 and #$ff
 bit #$80
 beq @p
 ora #$ff00
@p: sta u2
 asl a
 asl a
 asl a
 asl a
 eor #$ffff
 sta u3
@col: lda u3
 clc
 adc u2
 sta u3
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 clc
 adc #40
 and #$1ff
 ora #$4000
 sta colbuf,x
 inx
 inx
 cpx #64
 bne @col
 lda angle
 asl a
 sta bg2x
 rts
solid: lda u1                ; number u1: its angles, place and shape, then the chip draws it
 asl a
 tax
 lda angle
 asl a
 adc turns,x
 pha
 jsr sincos
 lda u4
 sta $700010
 lda u5
 sta $700012
 pla
 lsr a
 adc turns+2,x
 jsr sincos
 lda u4
 sta $700014
 lda u5
 sta $700016
 lda angle
 lsr a
 adc turns,x
 jsr sincos
 lda u4
 xba
 and #$ff
 bit #$80
 beq @p
 ora #$ff00
@p: cmp #$8000
 ror a
 clc
 adc placex,x
 sta $700018
 lda u5
 xba
 and #$ff
 bit #$80
 beq @q
 ora #$ff00
@q: cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 pha
 clc
 adc #64
 sta $70001a
 pla
 clc
 adc placez,x
 sta $70001c
 lda shapes,x
 sta $70001e
 lda #g_solid&$ffff
 jmp $1d00
sincos: and #$ff             ; A: angle; u4, u5: sine and cosine times 32512
 tay
 lda main_sine-1,y
 and #$ff00
 sta u4
 tya
 clc
 adc #64
 and #$ff
 tay
 lda main_sine-1,y
 and #$ff00
 sta u5
 rts
"""
GSU_SOLID = """
g_clear: iwt r12,#$2000      ; R1: address
 iwt r13,#@l
 ibt r0,#0
 ramb
 cache
@l: stw (r1)
 inc r1
 loop
 inc r1
 stop
 nop
g_solid: ibt r0,#^SOLID0     ; its banks and how it plots: nobody else can set them
 romb
 ibt r0,#0
 ramb
 cmode
 cache
 lm r14,($1e)
 iwt r10,#$0200
 ibt r0,#$7f
 sm ($20),r0                 ; the highest line, the lowest
 ibt r0,#0
 sm ($22),r0
 to r12
 getb
 inc r14
 iwt r13,#@v
@v: to r1                    ; a corner: turned twice
 getbs
 inc r14
 to r2
 getbs
 inc r14
 to r3
 getbs
 inc r14
 with r1
 swap
 with r2
 swap
 with r3
 swap
 lm r6,($12)
 from r1
 to r5
 fmult
 from r3
 to r7
 fmult
 lm r6,($10)
 from r1
 to r8
 fmult
 with r7
 add r8
 from r3
 to r8
 fmult
 with r5
 sub r8
 with r5
 asr
 with r2
 asr
 lm r6,($16)
 from r2
 to r3
 fmult
 from r7
 to r8
 fmult
 lm r6,($14)
 from r2
 to r9
 fmult
 with r8
 add r9
 from r7
 to r9
 fmult
 with r3
 sub r9
 with r8                     ; how far away: a table says what one unit is there
 asr
 with r8
 asr
 with r8
 asr
 with r8
 asr
 with r8
 asr
 with r8
 asr
 lm r9,($1c)
 with r8
 add r9
 with r8
 bic #1
 iwt r9,#$0600
 with r9
 add r8
 to r6
 ldw (r9)
 from r5
 to r5
 fmult
 from r3
 to r3
 fmult
 lm r9,($18)
 with r5
 add r9
 lm r9,($1a)
 with r3
 add r9
 from r5
 stw (r10)
 inc r10
 inc r10
 from r3
 stw (r10)
 inc r10
 inc r10
 loop
 nop
 to r0                       ; the faces: colour, number of corners, corners
 getb
 inc r14
 sm ($24),r0
@face: to r0
 getb
 inc r14
 color
 to r12
 getb
 inc r14
 sm ($26),r14
 sm ($2e),r12
 iwt r9,#$0200               ; three corners say whether it can be seen
 to r7
 getb
 inc r14
 with r7
 add r7
 with r7
 add r7
 with r7
 add r9
 to r1
 ldw (r7)
 inc r7
 inc r7
 to r2
 ldw (r7)
 to r7
 getb
 inc r14
 with r7
 add r7
 with r7
 add r7
 with r7
 add r9
 to r3
 ldw (r7)
 inc r7
 inc r7
 to r5
 ldw (r7)
 to r7
 getb
 with r7
 add r7
 with r7
 add r7
 with r7
 add r9
 to r8
 ldw (r7)
 inc r7
 inc r7
 to r9
 ldw (r7)
 with r3
 sub r1
 with r5
 sub r2
 with r8
 sub r1
 with r9
 sub r2
 from r3
 to r6
 mult r9                     ; 8 x 8 bits are enough here
 from r5
 to r7
 mult r8
 from r6
 sub r7
 bmi @seen
 nop
 iwt r15,#@skip
 nop
@seen: lm r14,($26)
 iwt r0,#$7f
 sm ($20),r0
 ibt r0,#0
 sm ($22),r0
 to r11                      ; the edges: from the last corner to the first and so on
 getb
 inc r14
 sm ($28),r11
@edge: dec r12
 beq @lastedge
 nop
 to r7
 getb
 inc r14
 bra @both
 nop
@lastedge: lm r7,($28)
@both: sm ($2a),r7
 iwt r9,#$0200
 with r11
 add r11
 with r11
 add r11
 with r11
 add r9
 with r7
 add r7
 with r7
 add r7
 with r7
 add r9
 to r1
 ldw (r11)
 inc r11
 inc r11
 to r2
 ldw (r11)
 to r3
 ldw (r7)
 inc r7
 inc r7
 to r5
 ldw (r7)
 iwt r10,#$0400              ; downwards it is a left edge, upwards a right one
 from r5
 cmp r2
 beq @flat
 nop
 bpl @down
 nop
 iwt r10,#$0402
 move r0,r1
 move r1,r3
 move r3,r0
 move r0,r2
 move r2,r5
 move r5,r0
@down: lm r0,($20)
 from r2
 cmp r0
 bge @t1
 nop
 sm ($20),r2
 nop                         ; a write takes 10 cycles; nobody says what a read before its end gives
 nop
 nop
 nop
 nop
 nop
@t1: lm r0,($22)
 from r5
 cmp r0
 blt @t2
 nop
 sm ($22),r5
@t2: with r3                 ; the slope: a table of 1 / lines
 sub r1
 with r5
 sub r2
 iwt r9,#$0800
 with r9
 add r5
 with r9
 add r5
 to r6
 ldw (r9)
 with r3
 swap
 from r3
 to r3
 fmult
 with r1
 swap
 with r1
 lsr
 with r2
 add r2
 with r2
 add r2
 with r10
 add r2
 sm ($2c),r12
 move r12,r5
 iwt r13,#@walk
@walk: from r1
 stw (r10)
 with r10
 add #4
 with r1
 add r3
 loop
 nop
 nop                         ; as above: the last write ends first
 lm r12,($2c)
@flat: lm r11,($2a)
 with r12
 or r12
 beq @fill
 nop
 iwt r15,#@edge
 nop
@fill: lm r2,($20)
 lm r9,($22)
 iwt r10,#$0400
 with r10
 add r2
 with r10
 add r2
 with r10
 add r2
 with r10
 add r2
@line: from r2
 cmp r9
 bge @skip
 nop
 to r1
 ldw (r10)
 inc r10
 inc r10
 to r5
 ldw (r10)
 inc r10
 inc r10
 with r1
 add r1
 with r1
 hib
 with r5
 add r5
 with r5
 hib
 from r5
 to r12
 sub r1
 beq @none
 nop
 bmi @none
 nop
 iwt r13,#@dot
@dot: loop
 plot
@none: bra @line
 inc r2
@skip: lm r14,($26)
 lm r12,($2e)
 with r14
 add r12
 lm r0,($24)
 dec r0
 sm ($24),r0
 bne @again
 nop
 rpix
 stop
 nop
@again: iwt r15,#@face
 nop
"""

GSU_SPIN = """
g_clear: iwt r1,#$4000
 iwt r12,#$0400
 iwt r13,#@l
 ibt r0,#0
 ramb
 cache
@l: stw (r1)
 inc r1
 loop
 inc r1
 stop
 nop
g_spin: ibt r0,#^TEXTURE     ; its banks and how it plots: nobody else can set them
 romb
 ibt r0,#0
 ramb
 cmode
 lm r3,($10)          ; a picture of 32 x 32 dots out of one of 128 x 128, turned and scaled
 lm r4,($12)
 lm r5,($14)
 lm r9,($16)
 lm r10,($18)
 ibt r2,#0
 ibt r11,#32
 iwt r13,#@dot
 cache
@row: move r1,r10
 move r8,r5
 move r7,r9
 ibt r12,#32
@dot: to r14
 merge
 with r8
 add r3
 with r7
 add r4
 getc
 loop
 plot
 with r5
 sub r4
 with r9
 add r3
 inc r2
 dec r11
 bne @row
 nop
 rpix
 stop
 nop
"""
SPIN_65816 = """
chip: inc angle
 lda #g_clear&$ffff
 jsr $1d00
 lda #6                      ; four pictures, each with its own angle and size
 sta u0
@pic: ldx u0
 lda angle
 asl a
 cpx #4
 bcc @s
 eor #$ffff
@s: clc
 adc turns,x
 and #$ff
 tay
 lda main_sine-1,y
 and #$ff00
 sta u1
 tya
 clc
 adc #64
 and #$ff
 tay
 lda main_sine-1,y
 and #$ff00
 sta u2
 lda angle
 adc turns,x
 and #$7f
 bit #$40
 beq @up
 eor #$7f
@up: adc #28
 sta u3                      ; size: 28 to 92, 32 is as it is
 lda u2
 jsr times
 sta $700010
 sta u4
 lda u1
 jsr times
 sta $700012
 sta u5
 lda u5                      ; the corner to begin with
 sec
 sbc u4
 asl a
 asl a
 asl a
 asl a
 clc
 adc centre,x
 sta $700014
 lda u5
 clc
 adc u4
 asl a
 asl a
 asl a
 asl a
 eor #$ffff
 inc a
 clc
 adc #$c000
 sta $700016
 txa
 asl a
 asl a
 asl a
 asl a
 sta $700018
 lda #g_spin&$ffff
 jsr $1d00
 dec u0
 dec u0
 jpl @pic
 rts
centre: .dw $4000,$c000,$4000,$c000
times: cmp #$8000            ; A / 16 * u3 / 256, by the picture chip's multiplier
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 sep #$20
 sta $211b
 xba
 sta $211b
 lda u3
 sta $211c
 rep #$20
 lda $2135
 rts
"""


def solids():                   # corners and faces, the corners of a face one way round as seen from outside
    def ball(rings, n, rad):
        p = [(0, rad, 0)] + [(rad * math.sin(a) * math.cos(b), rad * math.cos(a), rad * math.sin(a) * math.sin(b)) for a in [math.pi * (i + 1) / (rings + 1) for i in range(rings)]
                             for b in [2 * math.pi * j / n for j in range(n)]] + [(0, -rad, 0)]
        f = [(0, 1 + (j + 1) % n, 1 + j) for j in range(n)]; at = lambda i, j: 1 + i * n + j % n
        f += [(at(i, j), at(i, j + 1), at(i + 1, j + 1), at(i + 1, j)) for i in range(rings - 1) for j in range(n)]
        return p, f + [(len(p) - 1, at(rings - 1, j), at(rings - 1, j + 1)) for j in range(n)]
    ship = ([(0, 0, 60), (-50, 4, -30), (50, 4, -30), (0, 24, -26), (0, -10, -30)], [(0, 3, 1), (0, 2, 3), (0, 1, 4), (0, 4, 2), (1, 3, 4), (3, 2, 4)])
    out = []
    for p, f in (ball(2, 4, 58), ship, ball(3, 6, 54), ball(1, 4, 60)):
        p = [tuple(round(c) for c in q) for q in p]; b = bytearray([len(p)]) + bytes(c & 255 for q in p for c in q) + bytes([len(f)]); g = []
        for q in f:
            u, v, w = (p[i] for i in q[:3]); a = [v[i] - u[i] for i in range(3)]; c = [w[i] - u[i] for i in range(3)]
            nx = (a[1] * c[2] - a[2] * c[1], a[2] * c[0] - a[0] * c[2], a[0] * c[1] - a[1] * c[0])
            if sum(nx[i] * u[i] for i in range(3)) < 0: q = q[::-1]; nx = tuple(-x for x in nx)
            shade = 2 + int(5 + 5 * nx[1] / math.hypot(*nx) + 2.5 * nx[0] / math.hypot(*nx))
            b += bytes([max(1, min(15, shade)), len(q)]) + bytes(q)
        out.append(bytes(b))
    return out


def gsu(look, s, data, rom, r):
    s.update(upload4=0x4e, rbase=0x60, vbase=0x62, nba=0x64, which=0x66, scmr=0x6c, GSU_OFF=0x01 if look == 'poly' else 0x25); poly = look == 'poly'
    data('GCODE', bytes(0x300))

    def program():              # when the data is in its place
        p = asm.Program('gsu', s['GCODE'] & 0xffff, s); p.add(GSU_SOLID if poly else GSU_SPIN); b = p.bytes()
        if len(b) > 0x300: raise SystemExit('chips.py: %d bytes for the Super FX' % len(b))
        a = (s['GCODE'] >> 16) * 0x8000 + (s['GCODE'] & 0x7fff); rom[a:a + len(b)] = b
    word = lambda v: ','.join(str(x & 0xffff) for x in v)
    if poly:
        adr = []
        for i, m in enumerate(solids()): data('SOLID%d' % i, m); adr.append(s['SOLID%d' % i] & 0xffff)
        if s['SOLID3'] >> 16 != s['GCODE'] >> 16: raise SystemExit('chips.py: the solids are in another bank')
        program()
        data('ONEBY', b''.join((32767 // max(1, i)).to_bytes(2, 'little') for i in range(256)))
        data('DEPTH', b''.join(min(32767, 128 * 1024 // max(1, i)).to_bytes(2, 'little') for i in range(0, 512, 2)))
        return GSU_ON + POLY_65816.replace('COUNT', str(COUNT)) + '\n'.join('%s: .dw %s' % (n, word(v)) for n, v in (
            ('turns', [r.randrange(256) for _ in range(10)]), ('placex', [60, 190, 128, 80, 170, 120, 100, 150]), ('placez', [250, 230, 320, 280, 260, 300, 240, 340]),
            ('shapes', [adr[i % 4] for i in range(8)]))) + '\n'
    t = bytearray(0x8000)
    for k in range(2):
        for y in range(64):
            for x in range(64):
                d = math.hypot(x - 31.5, y - 31.5); w = 26 + 5 * math.sin(math.atan2(y - 31.5, x - 31.5) * (5 + 3 * k))
                if d < w: t[(y + 32) * 256 + k * 128 + x + 32] = 1 if d > w - 3 else 3 + int(d / 4 + (x + y) / 16) % 11
    data('TEXTURE', bytes(t)); program()
    return GSU_ON + SPIN_65816 + 'turns: .dw %s\n' % word(r.randrange(256) for _ in range(4))

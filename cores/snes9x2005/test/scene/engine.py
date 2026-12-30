# SPDX-License-Identifier: MIT
"""engine.py: the 65816 side of scene.py, written as games are: objects with a routine for each kind, a sprite list built anew for every
picture, a map that is fetched column by column, tables for the HDMA, packed data, a small script language, numbers on the screen.
objects() is assembled a second time for the SA-1, with its variables in the memory that both processors see."""

COUNT = 28          # objects; 0 is the player, the last 4 are shots


def objects(p, side, ob, oam, mul):   # p: prefix of the labels; side: seen from the side; ob: base of the object table; oam: where the sprite list goes; mul: the multiplier in use
    f = {n: '$%x' % (ob + i * 64) for i, n in enumerate('type x xf vx y yf vy time home flash dir anim'.split())}
    if mul == 'sa1':            # the SA-1's own arithmetic: signed 16 x 16 bits
        times = ' stz $2250\n sta $2251\n lda o_m\n sta $2253\n nop\n nop\n lda $2306\n'
    else:                       # the multiplier of the main processor: 8 x 8 bits, so sign and size apart
        times = ''' bpl @pos
 eor #$ffff
 inc a
 sep #$20
 sta $4202
 lda o_m
 sta $4203
 nop
 nop
 rep #$20
 lda $4216
 eor #$ffff
 inc a
 bra @done
@pos: sep #$20
 sta $4202
 lda o_m
 sta $4203
 nop
 nop
 rep #$20
 lda $4216
@done:'''
    t = '''
.a16
.i16
P_run: ldx #0
@n: stx o_cur
 lda TYPE,x
 beq @skip
 inc TIME,x
 asl a
 tax
 jsr (P_kinds,x)
 ldx o_cur
 lda FLASH,x
 beq @skip
 dec FLASH,x
@skip: inx
 inx
 cpx #COUNT*2
 bne @n
 jmp P_hits
P_kinds: .dw P_none,P_player,P_walk,P_fly,P_jump,P_hunt,P_shot
P_none: rts

P_move: sep #$20             ; position (16.8) += speed (8.8)
 lda XF,x
 clc
 adc VX,x
 sta XF,x
 lda VX+1,x
 rep #$20
 and #$ff
 bit #$80
 beq @a
 ora #$ff00
@a: adc X,x
 and #$7ff
 sta X,x
P_movey: sep #$20
 lda YF,x
 clc
 adc VY,x
 sta YF,x
 lda VY+1,x
 rep #$20
 and #$ff
 bit #$80
 beq @a
 ora #$ff00
@a: adc Y,x
 bpl @b
 lda #0
@b: cmp #$1e0
 bcc @c
 lda #$1e0
@c: sta Y,x
 rts

P_solid: tya                 ; A x, Y y: is there a wall?  carry
 and #$1f0
 asl a
 asl a
 asl a
 sta o_a
 lda o_b
 lsr a
 lsr a
 lsr a
 lsr a
 and #$7f
 ora o_a
 tax
 lda MAP,x
 and #$ff
 tax
 lda BLOCKS,x
 lsr a
 rts

P_player: ldx o_cur
 stz o_c
 lda o_pad
 bit #$100
 beq @l
 lda #$20
 sta o_c
 stz DIR,x
@l: lda o_pad
 bit #$200
 beq @go
 lda #-$20
 sta o_c
 lda #$4000
 sta DIR,x
@go: lda VX,x
 clc
 adc o_c
 bmi @neg
 cmp #TOP
 bcc @ok
 lda #TOP
 bra @ok
@neg: cmp #-TOP
 bcs @ok
 lda #-TOP
@ok: sta VX,x
 lda o_c
 bne @run
 lda VX,x                    ; slows down by a sixteenth
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 sta o_a
 lda VX,x
 sec
 sbc o_a
 sta VX,x
@run: lda TIME,x
 lsr a
 lsr a
 lsr a
 and #3
 sta ANIM,x
'''
    beside = '''
 lda o_pad
 bpl @fall
 jsr P_ground
 bcc @fall
 lda #-$480
 sta VY,x
@fall: jmp P_gravity
'''
    above = '''
 stz VY,x
 lda o_pad
 bit #$400
 beq @u
 lda #TOP
 sta VY,x
@u: lda o_pad
 bit #$800
 beq @m
 lda #-TOP
 sta VY,x
@m: jmp P_walls
'''
    t += beside if side else above
    t += '''
P_ground: ldx o_cur
 lda X,x
 clc
 adc #8
 sta o_b
 lda Y,x
 clc
 adc #16
 tay
 jsr P_solid
 ldx o_cur
 rts
P_gravity: lda VY,x
 clc
 adc #$30
 bmi @up
 cmp #$500
 bcc @up
 lda #$500
@up: sta VY,x
 jsr P_walls
 lda VY,x
 bmi @out
 jsr P_ground
 bcc @out
 lda Y,x
 and #$fff0
 sta Y,x
 stz VY,x
@out: rts
P_walls: lda VX,x            ; the block in front
 bmi @left
 lda #15
 bra @w
@left: lda #0
@w: clc
 adc X,x
 sta o_b
 lda Y,x
 clc
 adc #7
 tay
 jsr P_solid
 ldx o_cur
 bcc @free
 lda VX,x
 eor #$ffff
 inc a
 sta VX,x
 lda DIR,x
 eor #$4000
 sta DIR,x
@free: jmp P_move

P_walk: ldx o_cur
 lda TIME,x
 lsr a
 lsr a
 lsr a
 lsr a
 and #3
 sta ANIM,x
 lda TIME,x
 and #$7f
 bne @on
 jsr P_random
 ldx o_cur
 and #$1ff
 sec
 sbc #$100
 sta VX,x
 and #$8000
 lsr a
 sta DIR,x
@on: jmp P_gravity

P_fly: ldx o_cur             ; a wave around its height
 lda TIME,x
 asl a
 adc o_cur
 and #$ff
 tay
 lda P_sine,y
 and #$ff
 bit #$80
 beq @s
 ora #$ff00
@s: pha
 lda #40
 sta o_m
 pla
''' + times + '''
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
 cmp #$8000
 ror a
 ldx o_cur
 clc
 adc HOME,x
 sta Y,x
 lda #$c0
 bit DIR,x
 bvc @r
 lda #-$c0
@r: sta VX,x
 stz VY,x
 lda TIME,x
 lsr a
 lsr a
 and #3
 sta ANIM,x
 jmp P_move

P_jump: ldx o_cur
 jsr P_ground
 bcc @air
 stz VX,x
 lda TIME,x
 and #$3f
 bne @air
 jsr P_random
 ldx o_cur
 pha
 and #$1ff
 eor #$ffff
 sec
 sbc #$280
 sta VY,x
 pla
 xba
 and #$3ff
 sec
 sbc #$200
 sta VX,x
@air: lda VY,x
 beq @f
 lda #1
@f: sta ANIM,x
 jmp P_gravity

P_hunt: ldx o_cur            ; goes for the player
 lda X
 sec
 sbc X,x
 php
 bpl @a
 eor #$ffff
 inc a
@a: cmp #$180
 bcs @far
 plp
 bmi @l
 lda VX,x
 clc
 adc #$0c
 bra @v
@l: lda VX,x
 sec
 sbc #$0c
@v: bmi @n
 cmp #$1c0
 bcc @w
 lda #$1c0
 bra @w
@n: cmp #-$1c0
 bcs @w
 lda #-$1c0
@w: sta VX,x
 and #$8000
 lsr a
 sta DIR,x
 lda Y,x
 cmp Y
 lda VY,x
 bcs @high
 adc #8
 bra @y
@high: sbc #8
@y: cmp #$8000
 bcs @yn
 cmp #$140
 bcc @ys
 lda #$140
 bra @ys
@yn: cmp #-$140
 bcs @ys
 lda #-$140
@ys: sta VY,x
 lda TIME,x
 lsr a
 and #3
 sta ANIM,x
 jmp P_move
@far: plp
 rts

P_shot: ldx o_cur
 lda TIME,x
 cmp #48
 bcs @new
 jsr P_move
 lda TIME,x
 and #1
 sta ANIM,x
 rts
@new: stz TIME,x             ; starts at the player again
 lda X
 sta X,x
 lda Y
 sta Y,x
 jsr P_random
 ldx o_cur
 and #$7f
 sec
 sbc #$40
 sta VY,x
 lda DIR
 bne @back
 lda #$500
 sta VX,x
 rts
@back: lda #-$500
 sta VX,x
 rts

P_random: lda o_seed         ; a shift register, 8 steps
 ldy #8
@b: lsr a
 bcc @n
 eor #$b400
@n: dey
 bne @b
 sta o_seed
 rts

P_hits: ldy #0               ; player and shots against all others
@one: ldx #2
@two: lda X,x
 sec
 sbc X,y
 clc
 adc #14
 cmp #28
 bcs @no
 lda Y,x
 sec
 sbc Y,y
 clc
 adc #14
 cmp #28
 bcs @no
 lda FLASH,x
 bne @no
 lda #20
 sta FLASH,x
 inc o_hits
 lda VX,x
 eor #$ffff
 inc a
 sta VX,x
@no: inx
 inx
 cpx #COUNT*2-8
 bcc @two
 cpy #0
 bne @next
 ldy #COUNT*2-10
@next: iny
 iny
 cpy #COUNT*2
 bcc @one
 rts

P_sprites: stz o_at          ; the sprite list: x, y, tile, colours; two more bits each in the high table
 lda #4
 sta o_n
 stz o_hi
 stz o_acc
 ldx #0
@obj: stx o_cur
 lda TYPE,x
 beq @gone
 lda X,x
 sec
 sbc o_camx
 sta o_x
 cmp #-32
 bcs @in
 cmp #256
 bcs @gone
@in: lda Y,x
 sec
 sbc o_camy
 sta o_y
 cmp #-32
 bcs @iny
 cmp #224
 bcs @gone
@iny: lda FLASH,x
 and #2
 bne @gone
 lda TYPE,x
 asl a
 asl a
 ora ANIM,x
 asl a
 tay
 lda DIR,x
 sta o_attr
 lda P_shapes,y
 sta o_ptr
 ldy #0
 lda (o_ptr),y
 and #$ff
 sta o_left
 iny
@piece: jsr P_piece
 dec o_left
 bne @piece
@gone: ldx o_cur
 inx
 inx
 cpx #COUNT*2
 bne @obj
 ldx o_at                    ; the rest out of the picture
 lda #$e0e0
@rest: cpx #$200
 bcs @fill
 sta OAM,x
 inx
 inx
 inx
 inx
 bra @rest
@fill: sep #$20
@f: lsr o_acc
 lsr o_acc
 dec o_n
 bne @f
 ldx o_hi
 lda o_acc
 sta OAM+$200,x
 rep #$20
 rts

P_piece: ldx o_at            ; Y: the shape: x, y, tile, colours (bit 8 of the tile, size in bit 1 of a byte of its own)
 cpx #$200
 bcs @full
 lda (o_ptr),y
 iny
 and #$ff
 bit #$80
 beq @a
 ora #$ff00
@a: clc
 adc o_x
 sta o_a
 sep #$20
 sta OAM,x
 lda (o_ptr),y
 iny
 clc
 adc o_y
 sta OAM+1,x
 rep #$20
 lda (o_ptr),y
 iny
 iny
 eor o_attr
 sta OAM+2,x
 lda (o_ptr),y
 iny
 lsr a
 lda o_a
 sep #$20
 xba
 php
 lsr a
 ror o_acc
 plp
 ror o_acc
 dec o_n
 bne @same
 phx
 ldx o_hi
 lda o_acc
 sta OAM+$200,x
 inc o_hi
 plx
 lda #4
 sta o_n
@same: rep #$20
 txa
 clc
 adc #4
 sta o_at
 rts
@full: iny
 iny
 iny
 iny
 iny
 rts
'''
    for n, a in f.items(): t = t.replace(' %s,' % n.upper(), ' %s,' % a).replace(' %s\n' % n.upper(), ' %s\n' % a).replace(' %s+1,' % n.upper(), ' %s+1,' % a)
    return t.replace('OAM', '$%x' % oam).replace('COUNT', str(COUNT)).replace('P_', p + '_')


def dma(src, bank, reg, mode, size, vram=None, inc=0x80):   # 16-bit A, 8-bit X
    t = ' ldx #$%x\n stx $2115\n lda %s\n sta $2116\n' % (inc, vram) if vram else ''
    return t + ' lda #$%02x%02x\n sta $4300\n lda %s\n sta $4302\n ldx #%s\n stx $4304\n lda #%s\n sta $4305\n ldx #1\n stx $420b\n' % (reg, mode, src, bank, size)


BOOT = '''
.org $8000
reset: sei
 clc
 xce
 jml.l start24
start: rep #$38
 ldx #$1fff
 txs
 lda #0
 tcd
 sep #$20
 lda #$8f
 sta $2100
 stz $4200
 stz $420c
 lda #FAST
 sta $420d
 pea $0000
 plb
 plb
 rep #$30
 lda #0
 sta $0000
 ldx #$0000
 ldy #$0001
 lda #$1fdf
 mvn $7e,$7e                 ; clears $0000-$1FDF
 pea $0000
 plb
 plb
 sep #$20
 ldx #$2101                  ; every register of the picture
@r: stz $00,x
 cpx #$210d
 bcc @o
 stz $00,x
@o: inx
 cpx #$2134
 bne @r
 rep #$30
'''

NMI = '''
nmi: rep #$30
 pha
 phx
 phy
 phb
 phd
 pea $0000
 pld
 pea $0000
 plb
 plb
 sep #$10
 ldx $4210
 lda ready
 jeq @late
'''


UNPACK = '''
unpack: sep #$20             ; LZBYTES more bytes of the packed pictures into $7E4000
 ldy #0
 lda #LZBYTES
 sta t0
@item: dec lzbits
 bpl @have
 lda #7
 sta lzbits
 jsr byte
 sta lzflag
@have: lsr lzflag
 bcc @copy
 jsr byte
 ldx lzto
 sta $7e4000,x
 inx
 stx lzto
 cpx #LZSIZE
 bcs @again
 dec t0
 bne @item
 rep #$20
 rts
@copy: jsr byte
 sta t1
 jsr byte
 sta t1+1
 lsr a
 lsr a
 lsr a
 lsr a
 clc
 adc #3
 sta t2
 stz t2+1
 rep #$20
 lda t1
 and #$fff
 eor #$ffff
 clc
 adc lzto
 tax
 ldy lzto
 lda t2
 dec a
 phb
 pha
 txa
 clc
 adc #$4000
 tax
 tya
 clc
 adc #$4000
 tay
 pla
 mvn $7e,$7e
 plb
 lda lzto
 clc
 adc t2
 sta lzto
 cmp #LZSIZE
 sep #$20
 bcs @again
 lda t0
 sec
 sbc t2
 sta t0
 beq @out
 bcs @item
@out: rep #$20
 rts
@again: rep #$20
 lda #PACKED&$ffff
 sta lzsrc
 stz lzto
 sep #$20
 stz lzbits
 rep #$20
 rts
.a8
byte: lda [lzsrc]
 inc lzsrc
 bne @k
 inc lzsrc+1
@k: rts
'''.replace(' inc lzsrc\n bne @k\n inc lzsrc+1\n', ' rep #$20\n inc lzsrc\n sep #$20\n').replace('@k: rts', ' rts')


SCRIPT = '''
.a16
.i16
script: lda sc_wait          ; a small language: numbers in 32 variables, texts, waits
 beq @run
 dec sc_wait
 rts
@run: lda #14
 sta t7
@next: dec t7
 bmi @out
 lda [sc]
 inc sc
 and #$ff
 asl a
 tax
 jsr (ops,x)
 bra @next
@out: rts
ops: .dw s_again,s_set,s_add,s_less,s_wait,s_char,s_loop,s_mul,s_call,s_ret
arg: lda [sc]
 inc sc
 and #$ff
 rts
arg2: lda [sc]
 inc sc
 inc sc
 rts
s_again: lda #CODE&$ffff
 sta sc
 rts
s_set: jsr arg
 tax
 jsr arg2
 sta vars,x
 rts
s_add: jsr arg
 tax
 jsr arg
 tay
 lda vars,x
 clc
 adc vars,y
 sta vars,x
 rts
s_less: jsr arg              ; variable, number, distance
 tax
 jsr arg2
 sta t0
 jsr arg
 bit #$80
 beq @p
 ora #$ff00
@p: sta t1
 lda vars,x
 cmp t0
 bcs @no
 lda sc
 adc t1
 sta sc
@no: rts
s_wait: jsr arg
 sta sc_wait
 stz t7
 rts
s_char: jsr arg
 ora #$2c00
 ldx textat
 sta hud,x
 inx
 inx
 cpx #128
 bcc @k
 ldx #64
@k: stx textat
 rts
s_loop: jsr arg
 tax
 jsr arg
 ora #$ff00
 sta t1
 dec vars,x
 beq @no
 lda sc
 clc
 adc t1
 sta sc
@no: rts
s_mul: jsr arg
 tax
 lda vars,x
 sep #$20
 sta $4202
 xba
 sta $4203
 rep #$20
 pha
 pla
 lda $4216
 eor vars,x
 sta vars,x
 rts
s_call: jsr arg2
 sta t0
 lda sc
 sta sc_back
 lda t0
 clc
 adc #CODE&$ffff
 sta sc
 rts
s_ret: lda sc_back
 sta sc
 rts
'''


STREAM = '''
stream: stz colsize          ; a new column or row of the map comes into the picture
 stz rowsize
 lda camx
 lsr a
 lsr a
 lsr a
 cmp lastcol
 beq @row
 bcc @west
 sta lastcol
 clc
 adc #32
 bra @col
@west: sta lastcol
@col: and #$ff
 sta t0
 jsr column
@row: lda camy
 lsr a
 lsr a
 lsr a
 cmp lastrow
 beq @out
 bcc @north
 sta lastrow
 clc
 adc #28
 bra @r
@north: sta lastrow
@r: and #$3f
 sta t0
 jsr row
@out: rts

column: and #$1f             ; t0: column of the map; address in the video memory
 sta coladdr
 lda t0
 and #$20
 xba
 lsr a
 lsr a
 lsr a
 ora coladdr
 sta coladdr
 lda t0
 and #1
 asl a
 sta t1                      ; which half of the block
 lda t0
 lsr a
 sta t2
 lda camy
 lsr a
 lsr a
 lsr a
 sta t3
 ldy #32
 sty t4
@tile: lda t3
 and #$3e
 asl a
 asl a
 asl a
 asl a
 asl a
 asl a
 ora t2
 tax
 lda MAP,x
 and #$3f
 asl a
 asl a
 asl a
 ora t1
 sta t5
 lda t3
 lsr a
 lda t5
 bcc @up
 ora #4
@up: tax
 lda BLOCKTAB,x
 pha
 lda t3
 and #$1f
 asl a
 tay
 pla
 sta colbuf,y
 inc t3
 dec t4
 bne @tile
 lda #64
 sta colsize
 rts

row: pha                     ; t0: row of the map, 64 tiles around the picture
 and #$1f
 asl a
 asl a
 asl a
 asl a
 asl a
 sta rowaddr
 pla
 and #1
 asl a
 asl a
 sta t1
 lda t0
 and #$3e
 asl a
 asl a
 asl a
 asl a
 asl a
 asl a
 clc
 adc #MAP&$ffff
 sta t2
 lda #^MAP
 sta t3
 lda camx
 lsr a
 lsr a
 lsr a
 sec
 sbc #15
 sta t0
 lda #64
 sta t4
@tile: lda t0
 lsr a
 and #$7f
 tay
 lda [t2],y
 and #$3f
 asl a
 asl a
 asl a
 ora t1
 tax
 lda t0
 and #$3f
 asl a
 tay
 lda t0
 lsr a
 bcc @even
 inx
 inx
@even: lda BLOCKTAB,x
 sta rowbuf,y
 inc t0
 dec t4
 bne @tile
 lda #64
 sta rowsize
 rts
'''


NUMBERS = '''
numbers: lda score           ; five digits by dividing
 ldx #8
@d: sta $4204
 sep #$20
 lda #10
 sta $4206
 rep #$20
 nop
 nop
 nop
 nop
 nop
 nop
 lda $4216
 clc
 adc #$2410
 sta hud+4,x
 lda $4214
 dex
 dex
 bpl @d
 sep #$28                    ; and one counter in decimal
 lda tick
 and #$0f
 bne @k
 lda bcd
 clc
 adc #1
 sta bcd
 lda bcd+1
 adc #0
 sta bcd+1
@k: rep #$08
 ldx #0
 ldy #0
@b: lda bcd,x
 pha
 lsr a
 lsr a
 lsr a
 lsr a
 clc
 adc #$10
 sta hud+24,y
 pla
 and #$0f
 ora #$10
 sta hud+22,y
 iny
 iny
 iny
 iny
 inx
 cpx #2
 bne @b
 lda score                   ; a bar
 lsr a
 lsr a
 and #$3f
 ldx #0
@bar: cmp #8
 bcc @last
 sbc #8
 pha
 lda #9
 sta hud+36,x
 pla
 inx
 inx
 cpx #16
 bne @bar
@last: inc a
 sta hud+36,x
 rep #$20
 rts
'''


FADE = '''
fade: ldy #FADES             ; colours go one step towards the wanted ones, in turn
 ldx fadeat
@c: lda PALETTE,x
 eor fademask
 sta t0
 lda cgram,x
 sta t1
 and #$1f
 sta t2
 lda t0
 and #$1f
 cmp t2
 beq @g
 bcs @r1
 dec t1
 bra @g
@r1: inc t1
@g: lda t1
 and #$3e0
 sta t2
 lda t0
 and #$3e0
 cmp t2
 beq @b
 lda t1
 bcs @g1
 sbc #$1f
 bra @g2
@g1: adc #$1f
@g2: sta t1
@b: lda t1
 and #$7c00
 sta t2
 lda t0
 and #$7c00
 cmp t2
 beq @s
 lda t1
 bcs @b1
 sbc #$3ff
 bra @b2
@b1: adc #$3ff
@b2: sta t1
@s: lda t1
 sta cgram,x
 txa
 inc a
 inc a
 and #$1ff
 tax
 dey
 bne @c
 stx fadeat
 lda tick
 and #$ff
 bne @out
 lda fademask
 eor #$0c63
 sta fademask
@out: rts
'''


# The HDMA reads these tables while the picture is on, so there are two of each, $400 apart: one is shown and the other one is written.  The
# vertical blank changes them (flip in scene.py).  Without that the picture would depend on how fast a processor is.
CIRCLE = '''
circle: lda tick             ; a round window: left and right edge of every line, one half of the picture at a time
 lsr a
 and #15
 cmp #8
 bcc @s
 eor #15
@s: clc
 adc #56
 sta t6                      ; radius
 lda tick
 lsr a
 ldy #0
 ldx #0
 bcc @half
 ldy #112
 ldx #224
@half: sty t0
 lsr a                       ; two pictures for a whole table
 bcc @first
 txa
 clc
 adc #$400
 tax
@first: tya
 clc
 adc #112
 sta t5
 sep #$20
@line: lda t0
 sec
 sbc winy
 bcs @p
 eor #$ff
 inc a
@p: cmp t6
 bcs @shut
 phx
 rep #$20
 and #$ff
 sta t2
 lda t6
 and #$1f
 xba
 lsr a
 ora t2
 tax
 sep #$20
 lda ROUND,x
 plx
 sta t1
 lda winx
 sec
 sbc t1
 bcs @l
 lda #0
@l: sta wintab,x
 lda winx
 clc
 adc t1
 bcc @r
 lda #$ff
@r: sta wintab+1,x
 bra @n
@shut: lda #1
 sta wintab,x
 stz wintab+1,x
@n: inx
 inx
 inc t0
 lda t0
 cmp t5
 bne @line
 rep #$20
 rts
'''


WAVE = '''
wave: lda tick               ; the scroll of the far layer, line by line
 and #$ff
 sta t0
 lsr a
 ldx #0
 bcc @first
 ldx #$400
@first: txa
 clc
 adc #WAVES*2
 sta t1
@l: lda t0
 clc
 adc #3
 and #$ff
 sta t0
 tay
 lda main_sine,y
 and #$ff
 bit #$80
 beq @p
 ora #$ff00
@p: cmp #$8000
 ror a
 cmp #$8000
 ror a
 cmp #$8000
 ror a
 clc
 adc bg2x
 sta wavetab,x
 sta wavetab+2,x
 inx
 inx
 inx
 inx
 cpx t1
 bcc @l
 rts
'''


BANDS = '''
bands: lda camx              ; hills that go by at different speeds
 lsr a
 sta t0
 lda camx
 lsr a
 lsr a
 sta t1
 lda tick
 lsr a
 ldx #0
 bcc @first
 ldx #$400
@first: ldy #0
@b: lda bandlines,y
 and #$ff
 sta wavetab,x
 lda t1
 sta wavetab+1,x
 clc
 adc t0
 ror a
 sta t1
 inx
 inx
 inx
 iny
 iny
 iny
 cpy #24
 bne @b
 stz wavetab,x
 rts
bandlines: .db 28,0,0,24,0,0,20,0,0,18,0,0,16,0,0,14,0,0,12,0,0,92,0,0
'''

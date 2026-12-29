# SPDX-License-Identifier: MIT
"""music.py: the sound program of scene.py: 8 voices with notes, vibrato, envelopes, stereo and echo, one step every 2 to 4 ms, and a
sound effect when the 65816 asks for one."""
import asm, art

CODE = '''
.org $0200
start: clrp
 mov x,#$ef
 mov sp,x
 mov x,#0
@reg: mov a,regs+x          ; pairs: register, value
 cmp a,#$ff
 beq @clear
 mov $f2,a
 inc x
 mov a,regs+x
 mov $f3,a
 inc x
 bra @reg
@clear: mov x,#$10
 mov a,#0
@c: mov b_+x,a
 inc x
 cmp x,#$e0
 bne @c
 mov x,#7
@v: mov a,songl+x
 mov ptrl+x,a
 mov a,songh+x
 mov ptrh+x,a
 mov a,#1
 mov wait+x,a
 dec x
 bpl @v
 mov $fa,#TICK               ; eighths of a millisecond
 mov $f1,#1
main: mov a,$f4              ; port 0: a new number is a new effect
 cmp a,last
 beq @noeff
 mov last,a
 mov $f4,a
 and a,#7
 or a,#$28
 mov pitch_e,a
 mov fxlen,#12
@noeff: mov a,$fd
 beq main
 mov ticks,a
@tick: call step
 dec ticks
 bne @tick
 inc beat
 mov $f5,beat
 bra main

step: mov kon,#0
 inc sub
 mov x,#7
@v: mov cur,x
 mov a,bits+x
 mov bit,a
 mov a,sub                   ; notes every other time, the rest always
 lsr a
 bcs @hold
 dec wait+x
 bne @hold
 call fetch
@hold: call voice
 mov x,cur
 dec x
 bpl @v
 mov $f2,#$4c
 mov $f3,kon
 mov a,fxlen
 beq @out
 dec fxlen
 mov $f2,#$73                ; the effect takes voice 7
 mov $f3,pitch_e
 inc pitch_e
@out: ret

fetch: mov a,ptrl+x
 mov zp,a
 mov a,ptrh+x
 mov zp1,a
@next: mov y,#0
 mov a,(zp)+y
 incw zp
 cmp a,#$ff
 beq @again
 cmp a,#$60
 bcc @note
 beq @rest
 mov tmp,a
 and a,#15
 mov y,a
 mov a,tmp
 cmp a,#$80
 bcc @smp
 cmp a,#$90
 bcc @vol
 mov a,y
 mov pan+x,a
 bra @next
@vol: mov a,y
 mov vol+x,a
 bra @next
@smp: mov a,x
 xcn a
 or a,#4
 mov $f2,a
 mov $f3,y
 bra @next
@again: mov a,songl+x
 mov zp,a
 mov a,songh+x
 mov zp1,a
 bra @next
@rest: mov a,#0
 mov env+x,a
 bra @len
@note: mov note+x,a
 mov a,#$7f
 mov env+x,a
 mov a,kon
 or a,bit
 mov kon,a
 mov a,#0
 mov phase+x,a
 mov a,note+x                ; pitch = table of the 12 steps, shifted by the octave
 mov y,#0
 push x
 mov x,#12
 div ya,x                    ; a octave, y step
 mov oct,a
 mov a,y
 asl a
 mov y,a
 mov a,notes+y
 mov tmp,a
 inc y
 mov a,notes+y
 mov tmp1,a
 mov a,#5
 setc
 sbc a,oct
 beq @o
 mov y,a
@s: lsr tmp1
 ror tmp
 dbnz y,@s
@o: pop x
 mov a,tmp
 mov pl+x,a
 mov a,tmp1
 mov ph+x,a
@len: mov y,#0
 mov a,(zp)+y
 incw zp
 mov y,#SPEED
 mul ya
 mov wait+x,a
 mov a,zp
 mov ptrl+x,a
 mov a,zp1
 mov ptrh+x,a
 ret

voice: mov a,phase+x         ; vibrato: a triangle times the pitch
 clrc
 adc a,#11
 mov phase+x,a
 bpl @up
 eor a,#$ff
@up: mov y,a
 mov a,ph+x
 inc a
 mul ya
 mov tmp,y
 mov a,pl+x
 clrc
 adc a,tmp
 mov tmp,a
 mov a,ph+x
 adc a,#0
 mov tmp1,a
 mov a,x
 xcn a
 or a,#2
 mov $f2,a
 mov $f3,tmp
 inc $f2
 mov $f3,tmp1
 mov a,env+x                 ; envelope
 beq @z
 mov y,#253
 mul ya
 mov a,y
 mov env+x,a
@z: mov y,a
 mov a,vol+x
 asl a
 asl a
 asl a
 mul ya
 mov lev,y
 mov a,pan+x
 asl a
 asl a
 asl a
 asl a
 mov y,lev
 mul ya
 mov a,x
 xcn a
 mov $f2,a
 mov $f3,y
 mov a,lev
 setc
 mov tmp,y
 sbc a,tmp
 inc $f2
 mov $f3,a
 ret
bits: .db 1,2,4,8,16,32,64,128
regs: .db $6c,$20,$0c,$60,$1c,$60,$2c,ECHO,$3c,-ECHO,$5d,$05,$6d,$c0,$7d,$02,$0d,FEED,$4d,VOICES,$3d,$80,$2d,PMON,$5c,0
 .db $0f,$58,$1f,$10,$2f,$08,$3f,$08,$4f,4,$5f,2,$6f,0,$7f,0
'''
NAMES = 'ptrl ptrh wait note pl ph phase env vol pan'.split()


def program(r, speed):          # the bytes from $0200 on
    p = asm.Program('spc', 0x200, {n: 0x20 + 8 * i for i, n in enumerate(NAMES)}); s = p.s
    s.update(dict(b_=0, cur=0x10, bit=0x11, kon=0x12, zp=0x14, zp1=0x15, tmp=0x16, tmp1=0x17, oct=0x18, lev=0x19, ticks=0x1a, beat=0x1b, last=0x1c, fxlen=0x1d, pitch_e=0x1e, sub=0x1f, TICK=r.choice((16, 24, 32)),
                  SPEED=speed, ECHO=r.randrange(16, 40), FEED=r.randrange(40, 80), VOICES=r.randrange(1, 128), PMON=0))
    p.add(CODE)
    p.add(' .db ' + ','.join('%d,%d,%d,%d' % (v * 16 + 5, 0x80 | r.randrange(128), v * 16 + 6, r.randrange(8) << 5 | r.randrange(8, 20)) for v in range(8)) + ',$ff')
    p.add('notes: .dw ' + ','.join(str(round(0x1000 * 1.7 * 2 ** (i / 12))) for i in range(12)))
    for n, d in (('songl', '<'), ('songh', '>')): p.add(n + ': .db ' + ','.join(d + 'voice%d' % v for v in range(8)))
    for v, b in enumerate(art.song(r)): p.add('voice%d: .db ' % v + ','.join(map(str, b)))
    p.add('.org $0500' if p.pc < 0x500 else '.org %d' % (p.pc + 255 & ~255)); d = p.pc >> 8
    w = art.waves(r)
    for i in range(6): p.add(' .dw wave%d,wave%d' % (i, i))
    for i, b in enumerate(w): p.add('wave%d: .db ' % i + ','.join(map(str, b)))
    code = bytearray(p.bytes()); i = code.index(bytes([0x5d, 0x05, 0x6d]), 0x100); code[i + 1] = d
    if p.pc > 0xc000: raise SystemExit('music.py: too long')
    return bytes(code)

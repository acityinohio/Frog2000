#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/waitfuzz.py OUT.sfc SEED: a program with twelve random waiting loops for patch 0033 (assembler: waitloop.py).

A loop has a random body that comes back to its state (calls, stack pairs, 16-bit parts, inner loops, every address mode), in ROM bank $00,
ROM bank $80 (FastROM) or WRAM, with I set or not, and ends by a flag that the NMI or the IRQ handler sets, by $4210 / $4212, by HDMA through
$2180, or because a handler changes the loop's code, its saved registers or its return address.  Handlers also move the timers, turn HDMA
channels, switch FastROM.  The SPC700 runs a program that counts its timer 0 into port 0.  After every wait registers, WRAM, ports and the
H/V counter go into a checksum that is shown as colour 0.
Only for the core in this directory: it writes picture memory while the picture is on, which a Super NES refuses (test/strict/strict.txt)."""
import os
import random
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import waitloop as W

W.OPS['ora', 'l'] = 0x0f, 3
W.OPS['eor', 'ax'] = 0x5d, 2
SPC = bytes.fromhex('cdefbd8f10fa8f01f1' 'e4fd608400c400c4f4' '2ff5')
R = None
n_lab = 0


def lab(p='l'):
    global n_lab
    n_lab += 1
    return '%s%d' % (p, n_lab)


def flag(db):       # an 8-bit read of the flag at $10 (D = 0)
    return R.choice(['lda $10', 'lda $0010', 'lda $000010', 'lda $7e0010', 'lda ($70)', 'lda [$72]', 'lda $0e,x' if db == 'x2' else 'lda $10',
                     'lda ($72)', 'lda $7e0000,x' if db == 'x10' else 'lda $0010'])


def item(far):      # a piece that leaves X, Y, D, DB, S as they were and memory the same at every pass
    a = lambda: '$%02x' % R.randrange(0x80, 0xc0)
    c = lambda: '$%02x' % R.randrange(0x44, 0x50)
    A = lambda: R.choice(['$%04x' % R.randrange(0x180, 0x1f0), '$7e%04x' % R.randrange(0x180, 0x1f0), '$7f%04x' % R.randrange(0x40, 0x80)])
    k = R.randrange(24)
    if k == 0: return 'lda %s|sta %s' % (c(), a())
    if k == 1: return 'lda %s|sta %s|lda %s' % (c(), A(), c())
    if k == 2: return 'php|rep #$20|lda %s|sta %s|plp' % (c(), a())
    if k == 3: return 'phx|phy|ldx %s|ldy %s|stx %s|ply|plx' % (c(), c(), a())
    if k == 4: x = c(); return 'inc %s|dec %s' % (x, x)
    if k == 5: return 'pha|lda #$%02x|%s %s|sta %s|pla' % (R.randrange(256), R.choice(['eor', 'ora', 'and', 'cmp']), c(), a())
    if k == 6: return 'phb|phk|plb|lda $8000|sta $7e0190|plb'
    if k == 7: return 'phd|pea $0100|pld|lda $44|sta $9%x|pld' % R.randrange(16)
    if k == 8: l = lab(); return 'phx|ldx #$%04x\n%s: dex|bne %s|plx' % (R.randrange(1, 7), l, l)
    if k == 9: return '|'.join(['nop'] * R.randrange(1, 6))
    if k == 10: return R.choice(['clc', 'sec', 'xba|xba', 'cld', 'bit $44', 'bit #$81', 'lda #$00|xba'])
    if k == 11: return 'clc|lda %s|adc %s|sta %s' % (c(), c(), a())
    if k == 12: return R.choice(['jsr s_rts', 'jsr s_mix', 'jsr s_php']) if not far else R.choice(['jsl s_rtl', 'jsl s_rtl2'])
    if k == 13: return 'lda $4212|and #$%02x|sta %s' % (R.choice([0x80, 0x40, 0xc0, 0]), a())
    if k == 14: return 'php|rep #$30|pha|phx|lda $44|asla|sta %s|plx|pla|plp' % a()
    if k == 15: x = a(); return 'lda #$0f|sta %s|asl %s|lda #$08|tsb %s|trb %s' % (x, x, x, x)
    if k == 16: return 'lda %s' % R.choice(['$8000', '$00c123', '$8010,y', '$808020,x', '$7f0044'])
    if k == 17: return 'phx|ldx $%04x|stx $%04x|plx' % (0x44, R.randrange(0x180, 0x1e0))
    if k == 18: return 'php|pla|and #$c3|sta %s' % a()
    if k == 19 and R.random() < .25: return 'lda $2140|sta $5e|lda $5e'
    if k == 20 and R.random() < .25: return 'cli|nop|sei'
    if k == 21 and R.random() < .3: return 'lda $4210|and #$00'
    if k == 22: l = lab(); return 'lda %s|cmp %s|bne %s|lda #$%02x|sta %s\n%s: lda #$01' % (c(), c(), l, R.randrange(256), a(), l)
    return 'tdc|sta %s|tsc|sta %s' % (a(), a())


def loop(i, where):
    far = where != 'rom'
    w, e = lab('w'), 'e%d' % i
    x = R.choice(['x2', 'x10', 'r', 'r'])
    pre = 'ldx #$%04x|ldy #$%04x|lda #$%02x|xba|lda #$%02x|%s' % ({'x2': 2, 'x10': 16}.get(x, R.randrange(0x100)), R.randrange(0x100), R.randrange(256), R.randrange(256),
                                                             R.choice(['clc', 'sec', 'clc|clc']))
    b = [item(far) for _ in range(R.choice([0, 0, 1, 1, 2, 3, 4, 7]))]
    b2 = [item(far) for _ in range(R.choice([0, 0, 0, 1, 2]))]
    k = R.randrange(9)
    if k < 5: end = flag(x) + '|' + (R.choice(['', 'and #$ff|', 'cmp #$00|']))
    elif k == 5: end = 'lda $4212|and #$%02x|' % R.choice([0x80, 0x40])
    elif k == 6: end = 'lda $4210|and #$80|'      # (the NMI is off meanwhile)
    elif k == 7: end = 'lda $49|cmp #$33|php|lda $10|bne %s_f|plp|beq %s_g|lda #$00|bra %s_h\n%s_f: plp\n%s_g: lda #$01\n%s_h: ' % ((w,) * 6)
    else: end = 'rep #$20|lda $0f|and #$ff00|sep #$20|'
    m = ' %s: ' % w
    if k == 6:
        pre = 'lda #$%02x|sta $4200|' % R.choice([0x01, 0x21, 0x11]) + pre
    if k in (5, 6) and R.random() < .5:
        end += R.choice(['', 'pha|pla|'])
    body = '|'.join(b)
    s = pre + '\n' + w + ': ' + (body + '|' if body else '') + end
    if b2:
        s += 'bne %s_x|' % w + '|'.join(b2) + '|jmp %s\n%s_x: nop' % (w, w) if where != 'ram' else 'bne %s_x|' % w + '|'.join(b2) + '|brl %s\n%s_x: nop' % (w, w)
    else:
        s += 'beq %s' % w if len(b) < 4 else 'bne %s_x|brl %s\n%s_x: nop' % (w, w, w)
    if k == 6:
        s += '|inc $20|pha|jsl fr_hv|pla'
    return s


def act(irq):       # what a handler does; A 8, X Y 16, everything saved
    k = R.randrange(13)
    s = {0: 'inc $44', 1: 'lda $20|sta $4%x' % R.randrange(4, 16), 2: 'lda $20|asla|asla|sta $4209', 3: 'lda $20|asla|sta $4207',
         4: 'lda #$%02x|sta $4301' % R.choice([0x32, 0x80, 0x05, 0x40]), 5: 'lda #$0%x|sta $420c' % R.choice([0, 1, 2, 3]),
         6: 'lda $20|and #$01|sta $420d', 7: 'tsx|lda $20|sta $00%02x,x' % R.choice([4, 6, 8]),
         8: 'tsx|lda $000a,x|and #$fe|sta $000a,x', 9: 'ldx $1e|lda $20|sta $7e0000,x',
         10: 'lda $4211' if irq else 'lda $4210', 11: 'lda #$01|sta $10', 12: 'lda $20|sta $7f0044'}[k]
    if irq and k == 11 and R.random() < .3:
        s = 'dec $44'
    return s


def acts(p, irq):
    s = 'lda $%02x|and #$07\n' % (0x22 if irq else 0x20)
    ls = [lab(p) for _ in range(8)]
    for l in ls[1:]:
        s += 'deca|bne %s_n|brl %s\n%s_n: ' % (l, l, l)
    s += 'brl %s\n' % ls[0]
    for l in ls:
        s += '%s: %s|brl %s_end\n' % (l, '|'.join(act(irq) for _ in range(R.choice([0, 1, 1, 2]))) or 'nop', p)
    return s + p + '_end: '


SUM = """
fr_hv: lda #$%02x|sta $4200|rtl
sum: php|rep #$30|sta $60|stx $62|sty $64|tdc|sta $66|tsc|sta $68
 lda $30|asla|adc $60|eor $62|adc $64|eor $66|adc $68|adc $44|eor $46|adc $48|eor $4a|adc $0184|eor $7f0044|adc $0190|eor $80|adc $90|eor $a0|adc $b0
 sta $30|sep #$20|pla|pha|eor $31|sta $31
 lda $2137|lda $213c|xba|lda $213c|and #$01|xba|rep #$20|adc $30|sta $30|sep #$20
 lda $2137|lda $213d|xba|lda $213d|and #$01|xba|rep #$20|adc $30|sta $30|sep #$20
 lda $2140|eor $30|sta $30|lda $2141|adc $31|sta $31|plp|rts
s_rts: rts
s_mix: pha|lda $44|sta $8f|pla|rts
s_php: php|rep #$20|inc $a2|dec $a2|plp|rts
s_rtl: rtl
s_rtl2: phb|phk|plb|phd|pld|plb|rtl
"""


def build(seed):
    global R, n_lab
    R = random.Random(seed)
    n_lab = 0
    hv = 0x81 | R.choice([0, 0x10, 0x20, 0x20, 0x30, 0x30])
    main, ram, high = 'main: ', '', ''
    for i in range(12):
        where = R.choice(['rom', 'rom', 'ram', 'bank80'])
        sei = R.random() < .5
        main += 'inc $5c|lda #$%02x|sta $11|stz $10|%s|lda #$%02x|sta $4200|' % (R.choice([1, 1, 2, 3]), 'sei' if sei else 'cli', hv)
        body = loop(i, where)
        if where == 'rom':
            main += body
        elif where == 'bank80':
            main += '.db 22|.db_%d' % i
            high += 'b%d: %s|rtl\n' % (i, body)
        else:
            main += 'ldx #$0000\nc%d: lda r%d,x|sta $7e%04x,x|inx|cpx #$0180|bne c%d|ldx #$%04x|stx $1e|.db 22|.dr_%d' % (i, i, 0x1000, i, 0x1000 + R.choice([1, 8, 14, 20, 0x1c0]), i)
            ram += 'r%d: %s|rtl\n' % (i, body)
        main += '|%s|jsr sum\n' % R.choice(['cli|nop|sei', 'cli', 'nop', 'sei', 'rep #$04'])
        for q in ('.db_%d' % i,):
            main = main.replace(q, 'JB%d' % i)
        main = main.replace('.dr_%d' % i, '.db 00 10 7e')
    main += 'jmp main\n'
    # far calls into bank $80: jsl with a label only knows 16 bits, so spell it: jsl b_i with bank $80 patched after assembly
    import re
    main = re.sub(r'\.db 22\|JB(\d+)', r'jsl b\1', main)
    main = main.replace('jmp main', 'brl main')
    pre = W.PRO + 'ldx #$0000\nup: lda spc,x|sta $2141|txa|sta $2140\nup2: cmp $2140|bne up2|inx|cpx #$%04x|bne up|stz $2142|lda #$02|sta $2143|stz $2141|lda #$%02x|sta $2140\nup3: cmp $2140|bne up3\n' % (len(SPC), len(SPC) + 2)
    pre += 'ldx #$0000\nh1: lda #$01|sta $0200,x|inx|txa|ora #$20|sta $0200,x|inx|cpx #$0180|bne h1|stz $0200,x\n'
    pre += 'ldx #$0010|stx $70|stx $72|lda #$7e|sta $74|ldx #$1000|stx $1e|ldx #$4344|stx $44|stx $48|stx $4c\n'
    pre += 'lda #$00|sta $4300|lda #$80|sta $4301|rep #$20|lda tab_v|sta $4302|sep #$20|stz $4304|lda #$00|sta $4310|lda #$32|sta $4311|rep #$20|lda #$0200|sta $4312|sep #$20|stz $4314\n'
    pre += 'stz $420b|lda #$%02x|sta $4207|stz $4208|lda #$%02x|sta $4209|stz $420a|lda $4210|lda #$%02x|sta $4200|cli\n' % (R.randrange(256), R.randrange(240), hv)
    nmi = """nmi: rep #$30|pha|phx|phy|phb|phd|lda #$0000|tcd|sep #$20|phk|plb
 inc $20|lda $4210|stz $2121|lda $30|sta $2122|lda $31|sta $2122|lda #$49|sta $2181|stz $2182|stz $2183|lda $20|and #$1f|bne nk|lda #$33|sta $4a
nk: """ + acts('na', False) + """
 dec $11|bne nn|lda #$01|sta $10
nn: rep #$30|pld|plb|ply|plx|pla|rti
irq: rep #$30|pha|phx|phy|phb|phd|lda #$0000|tcd|sep #$20|phk|plb
 inc $22|lda $4211|""" + acts('ia', True) + """ rep #$30|pld|plb|ply|plx|pla|rti
"""
    src = pre + main + high + ram + SUM % hv + nmi
    src += 'spc: .db %s\n' % ' '.join('%02x' % x for x in SPC)
    src += 'tab_v: .db 00 00\ntab: .db 30 11 28 22 05 33 01 44 00\n'
    code, lb = W.asm(src)
    at = lb['tab_v'] - W.ORG
    code[at:at + 2] = lb['tab'].to_bytes(2, 'little')
    # jsl to a loop of bank $80
    for i in range(12):
        if 'b%d' % i in lb:
            v = lb['b%d' % i].to_bytes(2, 'little')
            q = bytes(code).find(b'\x22' + v + b'\x00')
            assert q >= 0
            code[q + 3] = 0x80
    rom = bytearray(b'\xff' * 0x8000)
    assert len(code) < 0x7f00, len(code)
    rom[:len(code)] = code
    h = 0x7fc0
    rom[h:h + 21] = b'FROG WAITFUZZ        '
    rom[h + 0x15:h + 0x19] = bytes((0x30, 0, 5, 0))
    for a, v in {0xffea: 'nmi', 0xffee: 'irq', 0xfffc: 'start', 0xfffa: 'nmi', 0xfffe: 'irq'}.items():
        rom[a - W.ORG:a - W.ORG + 2] = lb[v].to_bytes(2, 'little')
    s = sum(rom) & 0xffff
    rom[h + 0x1c:h + 0x20] = (s ^ 0xffff).to_bytes(2, 'little') + s.to_bytes(2, 'little')
    return rom


if __name__ == '__main__':
    open(sys.argv[1], 'wb').write(build(int(sys.argv[2])))

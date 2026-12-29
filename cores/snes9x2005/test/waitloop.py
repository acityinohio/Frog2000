#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/waitloop.py OUT.sfc --variant N      (waitloop.py --list: the variants)

32 KiB LoROM programs for patch 0033 (-DWAIT_SKIP, source/frogos_wait.c): the main program waits every frame in a loop
that something from outside ends or changes.  After every wait the program adds what it can see (registers, WRAM, the
H and V counter of $2137, the number of polls until the SPC700's boot program echoes a byte) to a checksum, and the NMI
handler shows it as backdrop colour 0, so a wrong byte, a wrong cycle or a wrong SPC700 target changes the picture.

Use: lockstep.sh / hashes.sh (test/genroms.sh writes them); test/waitskip.sh runs the mutants on them.
Only for the core in this directory: colour 0 is also written while the picture is on, which a Super NES refuses, and one variant reads
the pads while the console still does (test/strict/strict.txt).
"""
import argparse
import re

ORG = 0x8000
# mnemonic + mode -> opcode, operand bytes (r: relative)
OPS = {}
for ln in """adc # 69 0|adc d 65 1|adc a 6D 2|sbc # E9 0|and # 29 0|and d 25 1|ora # 09 0|ora d 05 1|eor # 49 0|eor d 45 1|eor a 4D 2|eor l 4F 3|adc l 6F 3|ora a 0D 2|cmp # C9 0|cmp d C5 1|cmp a CD 2
lda # A9 0|lda d A5 1|lda a AD 2|lda ax BD 2|lda ay B9 2|lda dx B5 1|lda l AF 3|lda lx BF 3|lda [d] A7 1|lda (d) B2 1|lda (d),y B1 1|lda (dx) A1 1
sta d 85 1|sta a 8D 2|sta ax 9D 2|sta dx 95 1|sta l 8F 3|sta lx 9F 3|sta [d] 87 1|sta (d),y 91 1|stz d 64 1|stz a 9C 2|stz ax 9E 2
ldx # A2 0|ldx d A6 1|ldx a AE 2|ldy # A0 0|ldy d A4 1|ldy a AC 2|stx d 86 1|stx a 8E 2|sty d 84 1|sty a 8C 2|cpx # E0 0|cpx d E4 1|cpy # C0 0|cpy d C4 1
bit d 24 1|bit a 2C 2|bit # 89 0|inc d E6 1|inc a EE 2|inc ax FE 2|dec d C6 1|dec a CE 2|asl d 06 1|tsb d 04 1|trb d 14 1|rol d 26 1
rep # C2 1|sep # E2 1|jsr a 20 2|jsl l 22 3|jmp a 4C 2|jml l 5C 3|brl R 82 2|bra r 80 1|bcc r 90 1|bcs r B0 1|beq r F0 1|bne r D0 1|bmi r 30 1|bpl r 10 1|bvc r 50 1|bvs r 70 1
pea a F4 2""".replace('\n', '|').split('|'):
    m, md, op, n = ln.split()
    OPS[m, md] = int(op, 16), int(n)
for ln in """nop EA|clc 18|sec 38|cli 58|sei 78|cld D8|xce FB|xba EB|tax AA|tay A8|txa 8A|tya 98|tcd 5B|tdc 7B|tcs 1B|tsc 3B|txs 9A|tsx BA|inca 1A|deca 3A|inx E8|iny C8
dex CA|dey 88|pha 48|pla 68|phx DA|plx FA|phy 5A|ply 7A|php 08|plp 28|phb 8B|plb AB|phd 0B|pld 2B|phk 4B|rts 60|rtl 6B|rti 40|wai CB|asla 0A|lsra 4A|rola 2A""".replace('\n', '|').split('|'):
    m, op = ln.split()
    OPS[m, ''] = int(op, 16), 0


def asm(src):
    """One instruction or 'label:' per line, ';' comments.  Operands: #$xx (size by digits), $xx d, $xxxx a, $xxxxxx l,
    with ,x ,y () []; a name is a 16-bit label (or a branch target)."""
    out, lab, fix = bytearray(), {}, []
    for raw in src.split('\n'):
        for ln in raw.split(';')[0].split('|'):
            ln = ln.strip()
            if not ln:
                continue
            t = re.match(r'([a-z_][a-z0-9_]*):\s*', ln)
            if t:
                assert t[1] not in lab, t[1]
                lab[t[1]] = ORG + len(out)
                ln = ln[t.end():]
                if not ln:
                    continue
            if ln.startswith('.db'):
                out += bytes(int(x, 16) for x in ln[3:].split())
                continue
            m, _, a = ln.partition(' ')
            a = a.strip()
            if not a:
                out.append(OPS[m, ''][0])
                continue
            t = re.fullmatch(r'(#?)([(\[]?)(\$[0-9a-f]+|[a-z_][a-z0-9_]*)(,x)?([)\]]?)(,[xy])?', a)
            assert t, ln
            v = t[3]
            nd = (len(v) - 1) // 2 if v[0] == '$' else 0
            if t[1]:
                op = OPS[m, '#'][0]
                nd = nd or 2
            elif (m, 'r') in OPS or (m, 'R') in OPS:
                op, nd = OPS[m, 'r' if (m, 'r') in OPS else 'R']
                nd = -nd
            else:
                md = {0: 'l' if m in ('jsl', 'jml') else 'a', 1: 'd', 2: 'a', 3: 'l'}[nd]
                nd = nd or (3 if md == 'l' else 2)
                if t[2] == '(':
                    md = '(dx)' if t[4] else '(d)' + (t[6] or '')
                elif t[2] == '[':
                    md = '[d]' + (t[6] or '')
                else:
                    md += (t[4] or t[6] or '')[1:]
                op = OPS[m, md][0]
            out.append(op)
            if v[0] == '$':
                out += int(v[1:], 16).to_bytes(nd, 'little')
            else:
                fix.append((len(out), v, nd))
                out += bytes(abs(nd))
    for at, v, nd in fix:
        x = lab[v]
        if nd < 0:
            d = x - (ORG + at - nd)
            assert -128 <= d < 128 or nd == -2, v
            out[at:at - nd] = (d & (0xff if nd == -1 else 0xffff)).to_bytes(-nd, 'little')
        else:
            out[at:at + nd] = x.to_bytes(nd, 'little')
    return out, lab


# $20 frames  $10 the flag  $30/$31 checksum  $40.. work.  The main program: 8-bit A, 16-bit X Y, DB = 0, D = 0.
PRO = """
start: sei|clc|xce|rep #$30|ldx #$1fff|txs|lda #$0000|tcd|ldx #$0000
clr: sta $7e0000,x|sta $7f0000,x|inx|inx|cpx #$2000|bne clr
 sep #$20|phk|plb|lda #$80|sta $2100|lda #$0f|sta $2100|stz $2121|stz $2122|stz $2122
 lda #$01|sta $4200
apu0: lda $2140|cmp #$aa|bne apu0      ; the SPC700's boot program is ready
 lda #$01|sta $2141|stz $2142|lda #$02|sta $2143|lda #$cc|sta $2140
apu1: cmp $2140|bne apu1
 stz $50
"""
SUM = """
sum:                                   ; checksum of what the program can see
 php|rep #$30|sta $60|stx $62|sty $64|tdc|sta $66|tsc|sta $68
 lda $30|asla|adc $60|eor $62|adc $64|eor $66|adc $68|adc $44|eor $46|adc $48|eor $4a|adc $0144|eor $7f0044
 sta $30|sep #$20|pla|pha|eor $31|sta $31
 lda $2137|lda $213c|xba|lda $213c|and #$01|xba|rep #$20|adc $30|sta $30|sep #$20
 lda $2137|lda $213d|xba|lda $213d|and #$01|xba|rep #$20|adc $30|sta $30|sep #$20
 lda $50|sta $2141|sta $2140|ldy #$0000    ; one byte to the boot program: how long until it answers?
s1: iny|cpy #$0800|beq s2|cmp $2140|bne s1
s2: inca|cmp #$cc|bne s3|lda #$00
s3: sta $50|rep #$30|tya|asla|asla|asla|asla|eor $30|sta $30
 plp|rts
"""
NMI = """
nmi: rep #$30|pha|phx|phy|phb|phd|lda #$0000|tcd|sep #$20|phk|plb
 inc $20|lda $4210|stz $2121|lda $30|sta $2122|lda $31|sta $2122
 %s
 lda #$01|sta $10|rep #$30|pld|plb|ply|plx|pla|rti
"""
IRQ = """
irq: rep #$30|pha|phx|phy|phb|phd|lda #$0000|tcd|sep #$20|phk|plb
 inc $22|lda $4211
 %s
 rep #$30|pld|plb|ply|plx|pla|rti
"""
# the wait: a loop that the old skip does not know (a call and a write in it)
CALL = """w%d: jsr sub%d|lda $10|beq w%d"""
SUB = """sub%d: php|rep #$20|inc $42|lda #$1234|sta $44|dec $42|plp|rts"""

V = []


def variant(name, main, sub='', nmi='', irq='', hv='$81', pre='', cli='cli'):
    V.append((name, main, sub, nmi, irq, hv, pre, cli))


# 0: the plain loop, registers that change every frame
variant('nmi', "main: lda $20|sta $46|ldx $20|ldy $46|stz $10|" + CALL % (1, 1, 1) + "|stz $44|jsr sum|jmp main", SUB % 1)
# 1: the direct page moves every other frame; the loop writes through it
variant('dp', "main: lda $20|and #$01|xba|lda #$00|tcd|lda #$01|stz $44|stz $43|stz $45|stz $10|clc\nw1: lda #$55|sta $44|jsr sub1|lda $0010|beq w1|pea $0000|pld|jsr sum|jmp main",
        "sub1: inc $42|dec $42|rts")
# 2: the data bank moves every other frame; the loop writes and reads through it
variant('db', "main: stz $10|lda $20|and #$01|ora #$7e|pha|plb|lda #$00|stz $0044|stz $0045\nw1: lda #$66|sta $0044|jsr sub1|lda $10|beq w1|phk|plb|jsr sum|jmp main",
        "sub1: ldx $0046|rts", pre="rep #$20|lda #$1111|sta $7e0046|lda #$2222|sta $7f0046|sep #$20")
# 3: an unmasked V+H IRQ in the loop changes a byte the loop reads (and then something it does not)
variant('irq', "main: stz $10|lda $20|asla|sta $4209|lda $20|sta $4207\nw1: jsr sub1|lda $48|sta $46|lda $10|beq w1|jsr sum|jmp main", SUB % 1,
        irq="lda $22|and #$03|bne i1|inc $48\ni1:", hv='$b1')
# 4: the IRQ stays pending and masked; plain loops the old skip counts
variant('masked', "main: stz $10|sei\nw1: lda $10|beq w1|lda $20|and #$03|bne m1|cli|nop|nop|sei\nm1: jsr sum|jmp main", hv='$a1', cli='sei')
# 5: masked; the NMI handler clears I in the P that RTI pulls: the IRQ comes at once
variant('rti', "main: sei|stz $10|" + CALL % (1, 1, 1) + "|jsr sum|sei|jmp main", SUB % 1, nmi="lda $20|and #$01|beq n1|lda $0a,x|tsx|lda $000a,x|and #$fb|sta $000a,x\nn1:".replace("lda $0a,x|", ""),
        irq="inc $46", hv='$a1', cli='sei')
# 6: masked; PLP and REP in the loop's way open the window, the loop itself has a PHP / PLP pair
variant('plp', "main: sei|stz $10|" + CALL % (1, 1, 1) + "|lda $20|and #$01|beq m1|php|pla|and #$fb|pha|plp|bra m2\nm1: rep #$04\nm2: nop|sei|jsr sum|jmp main", SUB % 1, irq="inc $46", hv='$a1', cli='sei')
# 7: an H IRQ on every line, masked: IRQCycleCount runs down from 3 again and again
variant('hirq', "main: sei|stz $10\nw1: lda $10|beq w1|lda $20|and #$07|bne m1|cli|nop|sei\nm1: jsr sum|jmp main", hv='$91', cli='sei')
# 8: WAI with a masked IRQ, then a loop
variant('wai', "main: sei|stz $10|wai|inc $46|wai|inc $47|" + CALL % (1, 1, 1) + "|jsr sum|jmp main", SUB % 1, hv='$a1', cli='sei')
# 9: $4210 polled, no NMI, IRQ masked and not
variant('r4210', "main: lda $20|and #$04|beq m1|sei|bra w1\nm1: cli\nw1: jsr sub1|lda $4210|bpl w1|jsr nmi2|jsr sum|jmp main", "sub1: rts", hv='$21',
        pre='stz $20')
# 10: $4212: V-blank, both ways, and the H-blank bit, masked and not
variant('r4212', "main: lda $20|and #$04|beq m1|sei|bra w1\nm1: cli\nw1: lda $4212|bpl w1\nw2: jsr sub1|bit $4212|bmi w2\nw3: lda $4212|and #$40|beq w3\nw4: jsr sub1|bit $4212|bvs w4|ldx #$0020\nw5: lda $4212|and #$40|beq w5\nw6: lda $4212|and #$40|bne w6|dex|bne w5|jsr nmi2|jsr sum|jmp main",
        "sub1: rts", hv='$21')
# 11: HDMA writes the polled byte through $2180; another channel reads its table from WRAM (CPU.WaitAddress)
variant('hdma2180', "main: stz $10|stz $49\nw1: lda $49|sta $4a|cmp #$33|bne w1|" + CALL % (2, 2, 2) + "|jsr sum|jmp main", SUB % 2,
        nmi="lda #$49|sta $2181|stz $2182|stz $2183|stz $420c|lda #$00|sta $4300|lda #$80|sta $4301|rep #$20|lda tab_v|sta $4302|sep #$20|lda tab_v|stz $4304|lda #$01|sta $420c")
# 12: HDMA with its table in WRAM moves CPU.WaitAddress under a masked wait
variant('hdmaram', "main: sei|stz $10\nw1: lda $10|beq w1|" + "stz $10|" + CALL % (2, 2, 2) + "|jsr sum|jmp main", SUB % 2, hv='$a1', cli='sei',
        nmi="stz $420c|lda #$00|sta $4300|lda #$32|sta $4301|rep #$20|lda #$0200|sta $4302|sep #$20|stz $4304|lda $20|ora #$e0|sta $0201|lda #$01|sta $420c",
        pre="ldx #$0000\np1: lda #$01|sta $0200,x|inx|txa|ora #$20|sta $0200,x|inx|cpx #$0180|bne p1|stz $0200,x")
# 13: the automatic joypad read and the ports, polled
variant('ports', "main: stz $10\nw1: jsr sub1|lda $4218|ora $4016|sta $46|lda $2140|sta $47|lda $10|beq w1\nw2: jsr sub1|lda $4212|and #$01|bne w2|jsr sum|jmp main", "sub1: rts")
# 14: a counter in the loop (never the same twice), a long loop, a loop that settles after some passes
variant('never', "main: stz $10|rep #$20|stz $44|sep #$20\nw1: rep #$20|inc $44|sep #$20|lda $10|beq w1|stz $10|lda #$ff|sta $46\nw2: lda $46|beq m1|dec $46\nm1: jsr sub1|lda $10|beq w2|stz $10\nw3: " +
        "|".join(["lda $%02x|sta $%02x" % (0x70 + i, 0x71 + i) for i in range(12)]) + "|" + "|".join(["nop"] * 50) + "|lda $20|sta $70|lda $10|bne m3|jmp w3\nm3: jsr sum|jmp main", "sub1: rts")
# 15: code in WRAM that the NMI handler rewrites
variant('ramcode', "main: stz $10|jsl $7e1000|jsr sum|jmp main", nmi="lda $20|sta $7e1001",
        pre="ldx #$0000\np1: lda ram_code,x|sta $7e1000,x|inx|cpx #$0020|bne p1", sub="ram_code: lda #$11|sta $7e0046|jsl far1|lda $000010|beq ram_code|rtl\nfar1: rtl")
# 16: tables in ROM, indirect reads, a far call, XBA, 16-bit index: every way to an address the recorder knows
variant('modes', "main: stz $10|rep #$20|lda #$0044|sta $70|lda #$8000|sta $72|stz $74|lda #$0140|sta $76|sep #$20|lda #$7e|sta $78|ldx #$0004|ldy #$0002\n" +
        "w1: lda ($72)|lda ($72),y|lda ($6e,x)|lda [$72]|sta [$76]|sta ($76),y|lda $8000,x|lda $8001,y|lda $008002,x|sta $7e0150,x|sta $0150,x|stz $0158,x|lda $44,x|sta $48,x|jsl far1|" +
        "asl $7a|lda #$01|sta $7a|tsb $7a|trb $7a|sta $7a|rep #$20|lda $8003|xba|sta $46|sep #$20|lda $10|beq w1|jsr sum|jmp main", "far1: phb|phk|plb|phd|phx|phy|ply|plx|pld|plb|rtl")
# 17: a two-byte flag across the direct page, STZ of the flag's neighbour; ends by IRQ and by NMI in turn
variant('mixed', "main: cli|stz $10|stz $24|rep #$20|lda $20|and #$00ff|sta $4209|sep #$20\nw1: jsr sub1|lda $10|ora $24|beq w1|sei|jsr sum\nw2: lda $10|beq w2|stz $10|jsr sum|" + CALL % (3, 3, 3) + "|jsr sum|jmp main", "sub1: rts\n" + SUB % 3,
        irq="lda #$01|sta $24", hv='$a1')

# 18: the IRQ handler turns a running HDMA channel from $2132 to $2180 (same channels, other register)
variant('hdmaturn', "main: stz $10|stz $49|lda #$40|sta $4209\nw1: lda $49|sta $4a|cmp #$33|bne w1|" + CALL % (2, 2, 2) + "|jsr sum|jmp main", SUB % 2, hv='$a1',
        irq="lda #$80|sta $4301",
        nmi="lda #$49|sta $2181|stz $2182|stz $2183|stz $420c|lda #$00|sta $4300|lda #$32|sta $4301|rep #$20|lda tab_v|sta $4302|sep #$20|stz $4304|lda #$01|sta $420c")
# 19, 20: the same loop with a flag at another address (D, DB) and everything else that the loop
# shows the same: one flag is set by the IRQ, the other by the NMI
variant('dpflag', "main: inc $24|stz $0044|stz $0144|ldx #$0000|ldy #$0000|lda $24|and #$01|xba|lda #$00|tcd|clc|lda #$00|xba|lda #$00\nw1: jsr sub1|lda $44|bne e1|jmp w1\ne1: pea $0000|pld|jsr sum|jmp main",
        "sub1: inc $42|dec $42|rts", hv='$b1', irq="lda #$01|sta $0144", nmi="lda #$01|sta $0044")
variant('dbflag', "main: inc $24|lda #$00|sta $7e0044|sta $7f0044|ldx #$0000|ldy #$0000|lda $24|and #$01|ora #$7e|pha|plb|clc|lda #$00|xba|lda #$00\nw1: jsr sub1|lda $0044|bne e1|jmp w1\ne1: phk|plb|jsr sum|jmp main",
        "sub1: inc $42|dec $42|rts", hv='$b1', irq="lda #$01|sta $7f0044", nmi="lda #$01|sta $7e0044")

# 21: a masked IRQ, a stretch without a port access, then the window: CLI, PLP, REP and RTI in turn
variant('window', "main: sei|stz $10\nw1: lda $10|beq w1|ldx #$0400\nd1: dex|bne d1|lda $20|and #$03|beq c0|deca|beq c1|deca|beq c2|phk|pea cr|php|pla|and #$fb|pha|rti\ncr: nop|sei|bra cx\n" +
        "c0: cli|nop|nop|sei|bra cx\nc1: php|pla|and #$fb|pha|plp|nop|sei|bra cx\nc2: rep #$04|nop|nop|sei\ncx: jsr sum|jmp main", irq="inc $46", hv='$a1', cli='sei')

# 22: code in WRAM; the IRQ handler rewrites an operand in the middle of the wait, and no register or byte tells at the place it returns to
variant('codeirq', "main: stz $10|jsl $7e1000|jsr sum|jmp main", irq="lda $20|sta $7e1001", hv='$a1',
        pre="ldx #$0000\np1: lda ram_code,x|sta $7e1000,x|inx|cpx #$0030|bne p1",
        sub="ram_code: lda #$11|sta $7e0046|jsl far1|" + "|".join(["nop"] * 4) + "|lda $000010|beq ram_code|rtl\nfar1: rtl")


def build(n):
    name, main, sub, nmi, irq, hv, pre, cli = V[n]
    src = PRO + pre + "|stz $420b|lda #$90|sta $4207|stz $4208|lda #$50|sta $4209|stz $420a|lda $4210|lda %s|sta $4200|%s\n" % ('#' + hv, cli)
    src += main + "\n" + sub + "\n" + SUM + NMI % nmi + IRQ % irq
    src += "nmi2: inc $20|stz $2121|lda $30|sta $2122|lda $31|sta $2122|rts\n"
    src += "tab_v: .db 00 00\ntab: .db 30 11 28 22 05 33 01 44 00\n"
    code, lab = asm(src)
    t = lab['tab']
    at = lab['tab_v'] - ORG
    code[at:at + 2] = t.to_bytes(2, 'little')
    rom = bytearray(b'\xff' * 0x8000)
    assert len(code) < 0x7f00
    rom[:len(code)] = code
    h = 0x7fc0
    rom[h:h + 21] = ('FROG WAIT %-11s' % name.upper()).encode()
    rom[h + 0x15:h + 0x19] = bytes((0x20, 0, 5, 0))
    for a, v in {0xffea: 'nmi', 0xffee: 'irq', 0xfffc: 'start', 0xfffa: 'nmi', 0xfffe: 'irq'}.items():
        rom[a - ORG:a - ORG + 2] = lab[v].to_bytes(2, 'little')
    s = sum(rom) & 0xffff
    rom[h + 0x1c:h + 0x20] = (s ^ 0xffff).to_bytes(2, 'little') + s.to_bytes(2, 'little')
    return rom


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('out', nargs='?')
    ap.add_argument('--variant', type=int, default=0)
    ap.add_argument('--list', action='store_true')
    a = ap.parse_args()
    if a.list:
        for i, v in enumerate(V):
            print(i, v[0])
    else:
        with open(a.out, 'wb') as f:
            f.write(build(a.variant))

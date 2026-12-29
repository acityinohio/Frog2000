# SPDX-License-Identifier: MIT
"""asm.py: a small assembler for the 65816, the SPC700 and the Super FX, for the programs of scene.py.

Program(cpu, base).add(text) takes lines "label:", "name = value", "op operand ; comment", ".db/.dw/.dl values", ".org address",
".a8 .a16 .i8 .i16" (REP and SEP are followed by themselves).  "@name" is a label that belongs to the last full one.  Values are Python
expressions; $12 and %101 are numbers, <x >x ^x the low, high and bank byte.  An operand is as short as its value allows; a label is an
absolute address (op.b, op.w and op.l say it).  The width of A and X goes along with every jump, and two ways to one label that do
not agree are an error (.any behind the label: that is meant so).  jeq jne jcc jcs jmi jpl are branches that reach everywhere."""
import re


def table_65816():
    t = {}
    alu = {'(b,x)': 1, 'b,s': 3, 'b': 5, '[b]': 7, '#m': 9, 'w': 13, 'l': 15, '(b),y': 17, '(b)': 18, '(b,s),y': 19, 'b,x': 21, '[b],y': 23,
           'w,y': 25, 'w,x': 29, 'l,x': 31}
    for i, n in enumerate(('ora', 'and', 'eor', 'adc', 'sta', 'lda', 'cmp', 'sbc')):
        for m, o in alu.items():
            if (n, m) != ('sta', '#m'): t[n, m] = i * 32 + o
    for n, o in (('asl', 0), ('rol', 32), ('lsr', 64), ('ror', 96), ('dec', 0xc0), ('inc', 0xe0)):
        for m, p in (('b', 6), ('w', 14), ('b,x', 22), ('w,x', 30)): t[n, m] = o + p
    for l in ('asl a 0a|rol a 2a|lsr a 4a|ror a 6a|inc a 1a|dec a 3a|stx b 86|stx w 8e|stx b,y 96|sty b 84|sty w 8c|sty b,x 94|ldx #x a2|ldx b a6|'
              'ldx w ae|ldx b,y b6|ldx w,y be|ldy #x a0|ldy b a4|ldy w ac|ldy b,x b4|ldy w,x bc|cpx #x e0|cpx b e4|cpx w ec|cpy #x c0|cpy b c4|cpy w cc|'
              'bit #m 89|bit b 24|bit w 2c|bit b,x 34|bit w,x 3c|stz b 64|stz w 9c|stz b,x 74|stz w,x 9e|tsb b 04|tsb w 0c|trb b 14|trb w 1c|'
              'jmp w 4c|jmp (w) 6c|jmp (w,x) 7c|jml l 5c|jsr w 20|jsr (w,x) fc|jsl l 22|pea w f4|pei (b) d4|per R 62|brl R 82|mvn n 54|mvp n 44|'
              'rep #b c2|sep #b e2|bpl r 10|bmi r 30|bvc r 50|bvs r 70|bra r 80|bcc r 90|bcs r b0|bne r d0|beq r f0|cop #b 02').split('|'):
        n, m, o = l.split(); t[n, m] = int(o, 16)
    for l in ('php 08|phd 0b|clc 18|tcs 1b|plp 28|pld 2b|sec 38|tsc 3b|rti 40|pha 48|phk 4b|cli 58|phy 5a|tcd 5b|rts 60|pla 68|rtl 6b|sei 78|ply 7a|tdc 7b|'
              'dey 88|txa 8a|phb 8b|tya 98|txs 9a|txy 9b|tay a8|tax aa|plb ab|clv b8|tsx ba|tyx bb|iny c8|dex ca|wai cb|cld d8|phx da|inx e8|nop ea|xba eb|'
              'sed f8|plx fa|xce fb').split('|'):
        n, o = l.split(); t[n, ''] = int(o, 16)
    return t


SPC = '''mov a,#i e8|mov a,b e4|mov a,b+x f4|mov a,w e5|mov a,w+x f5|mov a,w+y f6|mov a,(b)+y f7|mov a,(x) e6|mov b,a c4|mov b+x,a d4|mov w,a c5
mov w+x,a d5|mov w+y,a d6|mov x,#i cd|mov x,b f8|mov y,#i 8d|mov y,b eb|mov y,b+x fb|mov b,x d8|mov b,y cb|mov b+x,y db|mov b,#i 8f|mov b,b fa|mov a,x 7d
mov a,y dd|mov x,a 5d|mov y,a fd|mov x,sp 9d|mov sp,x bd|movw ya,b ba|movw b,ya da|incw b 3a|decw b 1a|addw ya,b 7a|subw ya,b 9a|mul ya cf|div ya,x 9e|adc a,#i 88
adc a,b 84|adc a,b+x 94|adc a,w+x 95|adc a,w+y 96|sbc a,#i a8|sbc a,b a4|cmp a,#i 68|cmp a,b 64|cmp x,#i c8|cmp y,#i ad|and a,#i 28|and a,b 24
or a,#i 08|or a,b 04|or a,w+x 15|or a,w+y 16|eor a,#i 48|eor a,b 44|inc a bc|inc x 3d|inc y fc|inc b ab|inc b+x bb|dec a 9c|dec x 1d|dec y dc|dec b 8b
dec b+x 9b|asl a 1c|lsr a 5c|rol a 3c|ror a 7c|asl b 0b|rol b 2b|lsr b 4b|ror b 6b|xcn a 9f|push a 2d|push x 4d|push y 6d|pop a ae|pop x ce|pop y ee
call w 3f|ret  6f|jmp w 5f|jmp (w+x) 1f|bra r 2f|beq r f0|bne r d0|bcc r 90|bcs r b0|bmi r 30|bpl r 10|dbnz b,r 6e|dbnz y,r fe|cbne b,r 2e|clrc  60
setc  80|clrp  20|nop  00'''


def table_spc():
    t = {}
    for l in SPC.replace('\n', '|').split('|'):
        n, m, o = l.split(' '); t[n, m] = int(o, 16)
    return t


def table_gsu():
    t = {}
    for l in ('stop 00|nop 01|cache 02|lsr 03|rol 04|loop 3c|alt1 3d|alt2 3e|alt3 3f|plot 4c|rpix 3d4c|swap 4d|color 4e|cmode 3d4e|not 4f|merge 70|sbk 90|sex 95|'
              'asr 96|div2 3d96|ror 97|lob 9e|fmult 9f|lmult 3d9f|hib c0|getc df|ramb 3edf|romb 3fdf|getb ef|getbh 3def|getbl 3eef|getbs 3fef').split('|'):
        n, o = l.split(); t[n, ''] = bytes.fromhex(o)
    for i, n in enumerate(('bra', 'bge', 'blt', 'bne', 'beq', 'bpl', 'bmi', 'bcc', 'bcs', 'bvc', 'bvs')): t[n, 'r'] = bytes([5 + i])
    for r in range(16):
        R = 'r%d' % r
        for n, p, o in (('to', '', 0x10), ('with', '', 0x20), ('from', '', 0xb0), ('add', '', 0x50), ('adc', '3d', 0x50), ('sub', '', 0x60), ('sbc', '3d', 0x60),
                        ('cmp', '3f', 0x60), ('and', '', 0x70), ('bic', '3d', 0x70), ('mult', '', 0x80), ('umult', '3d', 0x80), ('or', '', 0xc0), ('xor', '3d', 0xc0),
                        ('inc', '', 0xd0), ('dec', '', 0xe0)):
            if r == 0 and n in ('and', 'bic', 'or', 'xor') or r == 15 and n in ('inc', 'dec'): continue
            t[n, R] = bytes.fromhex(p) + bytes([o + r])
        for n, p, o in (('add', '3e', 0x50), ('adc', '3f', 0x50), ('sub', '3e', 0x60), ('and', '3e', 0x70), ('bic', '3f', 0x70), ('mult', '3e', 0x80),
                        ('umult', '3f', 0x80), ('or', '3e', 0xc0), ('xor', '3f', 0xc0)):
            if r or n not in ('and', 'bic', 'or', 'xor'): t[n, '#%d' % r] = bytes.fromhex(p) + bytes([o + r])
        t['iwt', R + ',#w'] = bytes([0xf0 + r]); t['ibt', R + ',#b'] = bytes([0xa0 + r])
        t['lm', R + ',(w)'] = bytes([0x3d, 0xf0 + r]); t['sm', '(w),' + R] = bytes([0x3e, 0xf0 + r])
        if r < 12:
            t['ldw', '(%s)' % R] = bytes([0x40 + r]); t['ldb', '(%s)' % R] = bytes([0x3d, 0x40 + r])
            t['stw', '(%s)' % R] = bytes([0x30 + r]); t['stb', '(%s)' % R] = bytes([0x3d, 0x30 + r])
        if 8 <= r < 14: t['jmp', R] = bytes([0x90 + r])
        if 1 <= r < 5: t['link', '#%d' % r] = bytes([0x90 + r])
        for s in range(16): t['move', '%s,r%d' % (R, s)] = bytes([0x20 + s, 0x10 + r])
    return t


TABLES = {'65816': table_65816(), 'spc': table_spc(), 'gsu': table_gsu()}
SHAPES = [(r'#(.+)$', '#%s'), (r'\((.+),x\)$', '(%s,x)'), (r'\((.+),s\),y$', '(%s,s),y'), (r'\((.+)\),y$', '(%s),y'), (r'\[(.+)\],y$', '[%s],y'),
          (r'\[(.+)\]$', '[%s]'), (r'\((.+)\)$', '(%s)'), (r'(.+),x$', '%s,x'), (r'(.+),y$', '%s,y'), (r'(.+),s$', '%s,s'), (r'(.+)$', '%s')]
LONG = {'jeq': 'bne', 'jne': 'beq', 'jcc': 'bcs', 'jcs': 'bcc', 'jmi': 'bpl', 'jpl': 'bmi'}
LEN = {'b': 1, 'i': 1, 'w': 2, 'l': 3, 'r': 1, 'R': 2, 'n': 2}


class Program:
    def __init__(self, cpu, base, syms=None):
        self.cpu, self.t, self.pc, self.base = cpu, TABLES[cpu], base, base
        self.s, self.labels, self.items, self.m, self.x, self.scope = {} if syms is None else syms, set(), [], 1, 1, ''
        self.width, self.at, self.here, self.gone = {}, {}, '', False

    def expr(self, e): return re.sub(r'\$([0-9a-fA-F]+)', r'0x\1', re.sub(r'%([01]{2,})', r'0b\1', e)).replace('@', self.scope + '__')

    def val(self, e, need=True):
        e = e.strip(); pre = e[0] if e[0] in '<>^' else ''
        try: v = int(eval(e[len(pre):], {'__builtins__': {}}, self.s))
        except NameError:
            if need: raise SystemExit('asm: unknown name in "%s"' % e)
            return None
        return {'': v, '<': v & 255, '>': v >> 8 & 255, '^': v >> 16 & 255}[pre]

    def known(self, e):         # the value if it is made of constants only (labels are always absolute addresses)
        return None if set(re.findall(r'[A-Za-z_]\w*', e)) & self.labels else self.val(e, False)

    def put(self, op, args, line):  # args: (kind, expression)
        self.items.append((self.pc, op, args, line)); self.pc += len(op) + sum(LEN[k] for k, _ in args)

    def add(self, text):
        for line in text.split('\n'):
            l = line.split(';')[0].strip()
            m = re.match(r'(@?\w+):\s*', l)
            if m:
                n = m.group(1)
                if n[0] == '@': n = self.scope + '__' + n[1:]
                else: self.scope = n
                if n in self.s: raise SystemExit('asm: %s twice' % n)
                self.s[n] = self.pc; self.labels.add(n); l = l[m.end():]
                if self.gone and n in self.width: self.m, self.x = self.width[n][0][:2]
                self.here = n; self.reach(n, line); self.at[n] = len(self.width[n]) - 1
            if not l: continue
            m = re.match(r'(\w+)\s*=\s*(.+)$', l)
            if m: self.s[m.group(1)] = self.val(self.expr(m.group(2))); continue
            op, _, arg = l.partition(' '); op = op.lower(); arg = self.expr(arg.strip())
            if self.cpu == '65816' and (op in ('jmp', 'jsr') or op in LONG or (op, 'r') in self.t): self.reach(arg, line)
            if op[0] != '.': self.gone = op in ('rts', 'rti', 'rtl', 'jmp', 'jml', 'bra')
            if op in ('.db', '.dw', '.dl'):
                for e in arg.split(','): self.put(b'', [({'.db': 'b', '.dw': 'w', '.dl': 'l'}[op], e)], l)
            elif op == '.org':
                n = self.val(arg) - self.pc
                if n < 0: raise SystemExit('asm: .org goes back: ' + l)
                self.put(bytes(n), [], l)
            elif op == '.any': self.width[self.here] = []
            elif op in ('.a8', '.a16', '.i8', '.i16'):
                setattr(self, 'm' if op[1] == 'a' else 'x', int(op[2:] == '8'))
                if self.here in self.at and self.s[self.here] == self.pc: self.width[self.here][self.at[self.here]] = (self.m, self.x, line)
            elif op in LONG:
                self.put(bytes([self.t[LONG[op], 'r'], 3]), [], l); self.put(b'\x4c', [('w', arg)], l)
            else: getattr(self, 'op_' + self.cpu)(op, arg, l)
        return self

    def reach(self, n, line): self.width.setdefault(n, []).append((self.m, self.x, line.strip()))

    def op_65816(self, op, arg, l):
        op, _, force = op.partition('.')
        if (op, '') in self.t and not arg: return self.put(bytes([self.t[op, '']]), [], l)
        if arg == 'a' or not arg: return self.put(bytes([self.t[op, 'a']]), [], l)
        if op in ('mvn', 'mvp'):                              # source, destination, as in the books; the bytes are the other way round
            s, d = arg.split(','); return self.put(bytes([self.t[op, 'n']]), [('b', d), ('b', s)], l)
        for k in 'rR':
            if (op, k) in self.t: return self.put(bytes([self.t[op, k]]), [(k, arg)], l)
        for rx, sh in SHAPES:
            m = re.match(rx, arg)
            if m and any((op, sh % w) in self.t for w in 'bwlmx'): break
        else: raise SystemExit('asm: ' + l)
        e = m.group(1)
        if sh[0] == '#':
            k = next(w for w in 'bmx' if (op, '#' + w) in self.t); code = self.t[op, '#' + k]
            n = 'b' if k == 'b' or (self.m if k == 'm' else self.x) else 'w'
            if op in ('rep', 'sep'):
                v = self.val(e)
                if v & 32: self.m = int(op == 'sep')
                if v & 16: self.x = int(op == 'sep')
            return self.put(bytes([code]), [(n, e)], l)
        v = self.known(e); w = force or ('w' if v is None or 0x100 <= v < 0x10000 else 'b' if v < 0x100 else 'l')
        while (op, sh % w) not in self.t:
            if force or w == 'l': raise SystemExit('asm: no such form: ' + l)
            w = 'w' if w == 'b' else 'l'
        self.put(bytes([self.t[op, sh % w]]), [(w, e)], l)

    def op_spc(self, op, arg, l):
        parts, shape, args = [p.strip() for p in arg.split(',')] if arg else [], [], []
        for i, p in enumerate(parts):
            if p in ('a', 'x', 'y', 'ya', 'sp', '(x)'): shape.append(p); continue
            if p[0] == '#': shape.append('#i'); args.append(('i', p[1:])); continue
            if op[0] == 'b' or op in ('dbnz', 'cbne') and i == len(parts) - 1: shape.append('r'); args.append(('r', p)); continue
            m = re.match(r'\((.+)\)\+y$|\((.+)\+x\)$|(.+)\+([xy])$|(.+)$', p); e = m.group(1) or m.group(2) or m.group(3) or m.group(5)
            form = '(%s)+y' if m.group(1) else '(%s+x)' if m.group(2) else '%s+' + m.group(4) if m.group(3) else '%s'
            v = self.known(e); w = 'w' if v is None or v > 255 else 'b'
            if not any(k[0] == op and k[1].split(',')[i:i + 1] == [form % w] for k in self.t): w = 'w'
            shape.append(form % w); args.append((w, e))
        k = (op, ','.join(shape))
        if k not in self.t: raise SystemExit('asm: no such form: %s %s' % (l, k))
        if len(args) == 2 and args[1][0] != 'r': args.reverse()
        self.put(bytes([self.t[k]]), args, l)

    def op_gsu(self, op, arg, l):
        arg = arg.replace(' ', '')
        if (op, arg) in self.t: return self.put(self.t[op, arg], [], l)
        if (op, 'r') in self.t: return self.put(self.t[op, 'r'], [('r', arg)], l)
        m = re.match(r'(r\d+),(#|\()(.+?)\)?$', arg) if op != 'sm' else re.match(r'(\()(.+)\),(r\d+)$', arg)
        try:
            if op == 'sm': return self.put(self.t[op, '(w),' + m.group(3)], [('w', m.group(2))], l)
            w = 'b' if op == 'ibt' else 'w'
            return self.put(self.t[op, m.group(1) + (',#' + w if m.group(2) == '#' else ',(w)')], [(w, m.group(3))], l)
        except (KeyError, AttributeError): raise SystemExit('asm: no such form: ' + l)

    def bytes(self):
        for n, w in self.width.items():
            for m, x, line in w if self.cpu == '65816' and n in self.at else []:
                if (m, x) != w[0][:2]: raise SystemExit('asm: %s: A and X have %s bits at "%s", but %s at "%s"' % (n, [16 - 8 * i for i in w[0][:2]], w[0][2], [16 - 8 * m, 16 - 8 * x], line))
        out = bytearray()
        for pc, op, args, line in self.items:
            out += op
            for k, e in args:
                v = self.val(e)
                if k in 'rR':
                    v -= pc + len(op) + sum(LEN[a] for a, _ in args)
                    if not (-128 <= v < 128 if k == 'r' else -32768 <= v < 32768): raise SystemExit('asm: %d bytes are too far: %s' % (v, line))
                elif k in 'bi' and not -128 <= v < 256: raise SystemExit('asm: not a byte (%#x): %s' % (v, line))
                out += (v & (1 << 8 * LEN[k]) - 1).to_bytes(LEN[k], 'little')
        return bytes(out)

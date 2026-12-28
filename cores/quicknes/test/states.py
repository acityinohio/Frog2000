#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/states.py [--qemu=QEMU] [--jobs=N] [--roms=FILE] NEW OLD: the states of QuickNES (test/states.sh calls it).

NEW and OLD are tools/pr-run.c with the core of today and with the one of older cards.  For our own cartridges:

  same    without a state both give the same pictures, sound and memory
  whole   NEW's state, loaded into a fresh machine, gives the same pictures and memory as the game that went on, and
          a second state 90 frames later is the same byte for byte, so the sound registers are, too.  (The samples are not
          compared: every state of this core, old or new, starts the sound buffer anew.)
  format  NEW's state is the same as OLD's byte for byte, where OLD's was right
  older   what NEW makes of OLD's state: goes on like the game ("whole"), is taken ("taken"), or is refused ("refused")
  back    OLD takes NEW's state, if it takes its own

For the games of FILE ("KEY PATH" lines) OLD is the measure: the same without a state, the same states but for the blocks that
patch 0007 names, and the same pictures, sound and memory after loading what OLD takes.
"""
import concurrent.futures
import importlib.util
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SAVE, AGAIN = 183, 90       # the banks change every 32 frames; here it is program bank 1 and pattern bank 1
spec = importlib.util.spec_from_file_location('pr_carts', HERE + '/../../../tools/pr-carts.py')
carts = importlib.util.module_from_spec(spec)
spec.loader.exec_module(carts)

# name: mapper, 16 KiB of program, 8 KiB of patterns (0: CHR RAM), four screens, format, older
BOARDS = {
    'unrom':          (2, 4, 0, 0, 'same', 'whole'),
    'nrom-four':      (0, 2, 1, 1, 'same', 'whole'),
    'mmc3-four':      (4, 4, 4, 1, 'same', 'whole'),
    'mmc3-four-ram':  (4, 4, 0, 1, 'other', 'taken'),
    '206-four':       (206, 4, 4, 1, 'same', 'whole'),
    'm30':            (30, 4, 0, 0, 'other', 'taken'),
    'm30-four':       (30, 4, 0, 1, 'other', 'refused'),
    'm30-four-rom':   (30, 4, 4, 1, 'other', 'refused'),
}


def cartridge(board):
    """Four different screens and the patterns are drawn once.  The program bank (and with mapper 30 the pattern bank) changes
    every 32 frames; what is read from it decides about a colour, the scrolling and the sound."""
    mapper, prg, chars, four = BOARDS[board][:4]
    F, BANK, P = 0x10, 0x12, 0x20
    rows = ['reset', ('sei',), ('cld',), ('ldx#', 255), ('txs',), ('lda#', 0), ('sta', 0x2000), ('sta', 0x2001), ('sta', 0x4010),
            ('staz', F), ('staz', BANK)]
    rows += ['w1', ('bit', 0x2002), ('bpl', 'w1'), 'w2', ('bit', 0x2002), ('bpl', 'w2')]
    # patterns, if they can be written, and the screens: value = low ^ 5 * high
    for start, end in ((0, 0x20), (0x20, 0x30)):
        n = f'{start:x}'
        rows += [('lda#', start), ('staz', P), ('sta', 0x2006), ('lda#', 0), ('sta', 0x2006), ('tay',), 'fill' + n,
                 ('ldaz', P), ('asl',), ('asl',), ('clc',), ('adcz', P), ('staz', P + 1), ('tya',), ('eorz', P + 1), ('sta', 0x2007),
                 ('iny',), ('bne', 'fill' + n), ('incz', P), ('ldaz', P), ('cmp#', end), ('bne', 'fill' + n)]
    rows += [('lda#', 0x3f), ('sta', 0x2006), ('lda#', 0), ('sta', 0x2006), ('ldx#', 0), 'pal', ('txa',), ('ora#', 0x10), ('sta', 0x2007),
             ('inx',), ('cpx#', 32), ('bne', 'pal'), ('lda#', 15), ('sta', 0x4015), ('lda#', 0xbf), ('sta', 0x4000), ('lda#', 0x1e),
             ('sta', 0x2001), ('lda#', 0x90), ('sta', 0x2000), 'loop', ('jmp', 'loop')]
    rows += ['nmi', ('incz', F), ('ldaz', F), ('and#', 31), ('bne', 'stay')]
    rows += [('ldaz', BANK), ('clc',), ('adc#', 0x21), ('staz', BANK)]
    if mapper in (2, 30):
        rows += [('and#', 0x63), ('sta', 0xfff0)]
    elif mapper:
        rows += [('lda#', 6), ('sta', 0x8000), ('ldaz', BANK), ('and#', 7), ('sta', 0x8001)]
    rows += ['stay', ('lda#', 0x3f), ('sta', 0x2006), ('lda#', 0), ('sta', 0x2006), ('lda', 0x8000), ('and#', 0x3f), ('sta', 0x2007),
             ('lda#', 0), ('sta', 0x2006), ('sta', 0x2006), ('lda', 0x8000), ('clc',), ('adcz', F), ('sta', 0x2005), ('sta', 0x4002),
             ('ldaz', F), ('sta', 0x2005), ('and#', 3), ('ora#', 0x90), ('sta', 0x2000), ('and#', 3), ('sta', 0x4003), 'irq', ('rti',)]
    code, at = carts.assemble(rows, 0xe000, carts.NES_OPS, 0x1f00)
    last = bytearray(code.ljust(0x2000, b'\xea'))
    for k, n in enumerate(('nmi', 'reset', 'irq')):
        last[0x1ffa + 2 * k:0x1ffc + 2 * k] = at[n].to_bytes(2, 'little')
    banks = [bytes([(k * 37 + 11) & 255]) * 0x2000 for k in range(2 * prg - 1)] + [bytes(last)]
    pictures = b''.join(bytes((k * 37 ^ k >> 4 ^ b * 85) & 255 for k in range(0x2000)) for b in range(chars))
    return b'NES\x1a' + bytes([prg, chars, (mapper & 15) << 4 | (8 if four else 0) | 1, mapper & 240]) + bytes(8) + b''.join(banks) + pictures


class Run:
    def __init__(self, exe, rom, frames, load=None, save=None):
        a = QEMU + [exe, rom, f'--frames={frames}'] + ([f'--load={load}'] if load else []) + ([f'--save={save}'] if save is not None else [])
        p = subprocess.run(a, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=600)
        self.rc, self.frames, self.state, i = p.returncode, [], None, 0
        while i + 16 <= len(p.stdout):
            magic, kind, a, n = struct.unpack_from('<4I', p.stdout, i)
            if magic != 0x46524f47:
                break
            b, kind = p.stdout[i + 16:i + 16 + n], chr(kind)
            if kind == 'F':
                self.frames.append([])
            elif kind == 'S':
                self.state = b
            elif self.frames and kind in 'VDAM':
                self.frames[-1].append((kind, a, b))
            i += 16 + n

    def of(self, kinds, start=0):
        return [[x for x in f if x[0] in kinds] for f in self.frames[start:]]


def blocks(s):
    """{tag: bytes} of a state"""
    out, i = {}, 0
    while i + 8 <= len(s):
        n = int.from_bytes(s[i + 4:i + 8], 'little', signed=True)
        out[s[i:i + 4].decode('latin-1')] = s[i + 8:i + 8 + max(n, 0)]
        i += 8 + max(n, 0)
    return out


def write(name, data):
    with open(name, 'wb') as f:
        f.write(data)
    return name


def goes_on(exe, rom, state, at, name):
    """does the state go on like the game?  None, or what is different"""
    n = write(name, state)
    r = Run(exe, rom, AGAIN + 1, n, AGAIN)
    if r.rc:
        return 'it is refused' if r.rc == 4 else f'exit {r.rc}'
    whole = Run(exe, rom, at + AGAIN + 1, None, at + AGAIN)
    a, b = whole.of('VD', at), r.of('VD')
    bad = [k for k, (p, q) in enumerate(zip(a, b)) if p != q]
    if len(a) != len(b) or bad:
        return f'{len(bad)} of {len(a)} pictures differ, the first at {bad[0] if bad else "-"}'
    if whole.state != r.state:
        p, q = blocks(whole.state), blocks(r.state)
        return 'a later state differs in ' + ' '.join(t for t in p if p[t] != q.get(t))
    return None


def own(board, tmp):
    fmt, older = BOARDS[board][4:]
    rom, bad = write(f'{tmp}/{board}.nes', cartridge(board)), []
    a, b = Run(NEW, rom, 400, None, SAVE), Run(OLD, rom, 400, None, SAVE)
    if a.rc or b.rc or a.frames != b.frames:
        bad.append('same: the game is another one without a state')
    if len({x[2] for f in a.of('V') for x in f}) < 100:
        bad.append('same: the cartridge shows nothing')
    if not a.state or not b.state:
        return bad + ['no state']
    e = goes_on(NEW, rom, a.state, SAVE, f'{tmp}/{board}.new')
    if e:
        bad.append('whole: ' + e)
    if (a.state == b.state) != (fmt == 'same'):
        bad.append(f'format: OLD and NEW write {"different" if fmt == "same" else "the same"} states')
    e = goes_on(NEW, rom, b.state, SAVE, f'{tmp}/{board}.old')
    refused = e == 'it is refused'
    if older == 'whole' and e or older == 'refused' and not refused or older == 'taken' and (refused or e and e.startswith('exit')):
        bad.append(f'older: expected {older}, but {e or "it goes on"}')
    if not Run(OLD, rom, 2, f'{tmp}/{board}.old').rc and Run(OLD, rom, 2, f'{tmp}/{board}.new').rc:
        bad.append('back: OLD refuses the state of NEW')
    return bad


def game(key, rom, tmp):
    """OLD is the measure"""
    h = open(rom, 'rb').read(16)
    mapper = h[6] >> 4 | (0 if h[15] else h[7] & 240)
    t, bad = f'{tmp}/{key.replace("/", "_")}', []
    a, b = Run(NEW, rom, 600, None, 400), Run(OLD, rom, 600, None, 400)
    if a.rc or b.rc:
        return [] if a.rc == b.rc else [f'same: exit {a.rc} and {b.rc}']
    if a.frames != b.frames:
        bad.append('same: the game is another one without a state')
    p, q = blocks(a.state), blocks(b.state)
    other = {k for k in set(p) | set(q) if p.get(k) != q.get(k)}
    may = ({'MAPR'} if mapper == 30 else set()) | ({'NTAB'} if h[6] & 8 and not h[5] else set())
    if other - may:
        bad.append('format: other bytes in ' + ' '.join(sorted(other)))
    if 'NTAB' in other and p['NTAB'][:0x800] != q['NTAB'][:0x800]:
        bad.append('format: the first two screens differ')
    write(t + '.new', a.state)
    write(t + '.old', b.state)
    x, y, z = Run(OLD, rom, 100, t + '.old'), Run(NEW, rom, 100, t + '.old'), Run(NEW, rom, 100, t + '.new')
    if z.rc:
        bad.append('whole: NEW refuses its own state')
    if not x.rc and (y.rc or x.frames != y.frames):
        bad.append('older: goes on in another way than with OLD')
    if x.rc or mapper == 30:
        e = goes_on(NEW, rom, a.state, 400, t + '.new')
        if e:
            bad.append('whole: ' + e)
    os.remove(t + '.new')
    os.remove(t + '.old')
    return bad


opt = dict(a[2:].split('=', 1) for a in sys.argv[1:] if a.startswith('--'))
NEW, OLD = [a for a in sys.argv[1:] if not a.startswith('--')]
QEMU = [opt['qemu'], '-cpu', '24Kc'] if 'qemu' in opt else []
failed = 0
with tempfile.TemporaryDirectory() as tmp, concurrent.futures.ThreadPoolExecutor(int(opt.get('jobs', 2))) as pool:
    jobs = {'cart/' + b: pool.submit(own, b, tmp) for b in BOARDS}
    if opt.get('roms'):
        for line in open(opt['roms'], encoding='utf-8'):
            if line.strip():
                k, path = line.rstrip('\n').split(' ', 1)
                jobs[k] = pool.submit(game, k, path, tmp)
    for k, j in jobs.items():
        bad = j.result()
        failed += bool(bad)
        print(f'FAIL {k}: ' + '; '.join(bad) if bad else f'PASS {k}', flush=True)
print(f'states: {len(jobs)} cartridges, {failed} failed')
sys.exit(failed > 0)

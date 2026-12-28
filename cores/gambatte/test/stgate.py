#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""stgate.py QEMU DIR: the checks of stgate.sh.  DIR has sst-new and sst-ref.

Every run is made twice, with the free stack full of 0x55 and full of 0xAA (sst.c, --stack), at a fixed clock.
For each cartridge, at frames 0, 1 and 600, and after a reset at frame 601:
  set     the two states of NEW are the same, byte for byte: nothing in them was left unset
  same    NEW has REF's entries in REF's order and sizes, and the same value in every entry that REF sets
          (an entry of REF counts as set when its own two states agree there)
  old     REF's two states of frame 600, unset bytes and all, play on in NEW like NEW's own state: picture, sound and
          the state 300 frames later
  back    NEW's state plays on in REF (an older card) like REF's own state: picture and sound
"""
import concurrent.futures
import os
import subprocess
import sys

QEMU, DIR = sys.argv[1:3]
HERE = os.path.dirname(os.path.abspath(__file__))
AT = {'frame 0': [], 'frame 1': ['run:1'], 'frame 600': ['run:599'], 'the reset': ['run:1', 'reset']}
LAST = 'frame 600'
FILL = ('0x55', '0xAA')
# type of cartridge (header byte 0x147), Game Boy Color?
CARTS = [(0x00, 0), (0x00, 1), (0x03, 0), (0x06, 0), (0x10, 0), (0x10, 1), (0x1B, 0), (0x1B, 1), (0xFE, 0), (0xFF, 0)]
NAMES = {0x00: 'plain', 0x03: 'MBC1', 0x06: 'MBC2', 0x10: 'MBC3 with clock', 0x1B: 'MBC5', 0xFE: 'HuC3', 0xFF: 'HuC1'}


def cart(kind, color):
    path = f'{DIR}/{kind:02x}{"c" if color else "g"}.gb'
    subprocess.run([sys.executable, '-I', HERE + '/mksnd.py', path] + ['cgb'] * color, check=True, stdout=subprocess.DEVNULL)
    rom = bytearray(open(path, 'rb').read())
    rom[0x147] = kind
    rom[0x149] = 0 if kind in (0x00, 0x06) else 3       # four banks of memory
    rom[0x14D] = -sum(b + 1 for b in rom[0x134:0x14D]) & 0xFF
    open(path, 'wb').write(rom)
    return path


def sst(side, rom, fill, *cmd):
    """the hashes of a run, or None if it did not end well"""
    r = subprocess.run([QEMU, '-cpu', '24Kc', f'{DIR}/sst-{side}', rom, '--stack', fill, '--clock', '1700000000',
                        '--opt', 'gambatte_gb_colorization=disabled', '--opt', 'gambatte_gbc_color_correction=GBC only',
                        '--opt', 'gambatte_gb_bootloader=disabled', *cmd], capture_output=True, text=True)
    out = [x for x in r.stdout.splitlines() if x.startswith('hash=')]
    return out[0] if r.returncode == 0 and out else None


def entries(state):
    """[(name, value)] of a state (statesaver.cpp)"""
    out, i = [], 5
    while i < len(state):
        j = state.index(0, i)
        n = int.from_bytes(state[j + 1:j + 4], 'big')
        out.append((state[i:j].decode('latin1'), state[j + 4:j + 4 + n]))
        i = j + 4 + n
    return out


def check(c):
    kind, color = c
    bad, rom = [], cart(kind, color)
    st = {}
    for side in ('new', 'ref'):
        for fill in FILL:
            cmd = []
            for k, (f, way) in enumerate(AT.items()):
                cmd += way + [f'save:{rom}.{side}.{fill}.{k}']
            if not sst(side, rom, fill, *cmd):
                return c, [f'{side}: the run does not end well']
            for k, f in enumerate(AT):
                st[side, fill, f] = open(f'{rom}.{side}.{fill}.{k}', 'rb').read()
    unset = set()
    for f in AT:
        n, m = (entries(st['new', x, f]) for x in FILL)
        r, q = (entries(st['ref', x, f]) for x in FILL)
        differ = [a[0] for a, b in zip(n, m) if a != b]
        if st['new', FILL[0], f] != st['new', FILL[1], f]:
            bad.append(f'set: {f}: {" ".join(differ)}')
        if [(k, len(v)) for k, v in n] != [(k, len(v)) for k, v in r]:
            bad.append(f'same: {f}: other entries')
            continue
        unset |= {a[0] for a, b in zip(r, q) if a != b}
        other = [a[0] for a, b, z in zip(r, q, n) if a == b and a != z]
        if other:
            bad.append(f'same: {f}: other values in {" ".join(other)}')

    def on(side, state, tag):
        end = f'{rom}.{side}.{tag}.end'
        h = sst(side, rom, FILL[0], 'run:1', f'load:{state}', 'hashreset', 'run:300', f'save:{end}')
        return h, open(end, 'rb').read() if h else b''
    k = list(AT).index(LAST)
    own = on('new', f'{rom}.new.0x55.{k}', 'own')
    for fill in FILL:
        if not own[0] or on('new', f'{rom}.ref.{fill}.{k}', 'old' + fill) != own:
            bad.append(f'old: a state of REF ({fill}) goes on in another way')
    ref = on('ref', f'{rom}.ref.0x55.{k}', 'own')[0]
    if not ref or on('ref', f'{rom}.new.0x55.{k}', 'back')[0] != ref:
        bad.append('back: the state goes on in another way in REF')
    return c, bad or f'ok (REF leaves unset: {" ".join(sorted(unset)) or "nothing"})'


def main():
    fail = 0
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as ex:
        for (kind, color), r in ex.map(check, CARTS):
            name = f'{NAMES[kind]}, {"Game Boy Color" if color else "Game Boy"}'
            if isinstance(r, str):
                print(f'PASS {name}: {r}')
            else:
                fail += 1
                print(*(f'FAIL {name}: {x}' for x in r), sep='\n')
    print(f'stgate: {len(CARTS) - fail} of {len(CARTS)} cartridges pass')
    return fail > 0


sys.exit(main())

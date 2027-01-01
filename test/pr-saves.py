#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/pr-saves.py: a person plays for a while; is every save still there afterwards?

  test/pr-saves.py [--seed=TEXT] [--keep]      the test (needs lib, launcher and players of tools/build-card.sh)
  test/pr-saves.py --mutants[=NAME]            changes that lose saves; every one must be noticed

It makes a card with thousands of games for all systems, with battery saves, save states in four slots, their
pictures, box art, settings and files of the owner's own, in the formats that cards out there have (written here in
Python, not by the code that is tested).  The real launcher then starts the real players (both for the PC, qemu-mipsel
runs the players) and somebody walks through lists, plays, saves, loads, quits, waits for hours and starts again.
Then every file of the card is compared:
  - what the person did not save is the same byte for byte, and nothing is missing;
  - what they saved is whole, is newer than before, and still has the save before it as its second half;
  - nothing new is there except the files on a short list;
  - a game of the long lists, which is only random bytes, may have saved by itself: then its file holds just that;
  - every old state and battery save still loads;
  - a state of the core before this one (Super NES, Genesis, Master System, Game Gear) is not loaded, and its file
    stays as it is.
Which games, buttons, times and names it takes comes from --seed; without it from the clock.  Exit status 0: all saved.
"""
import concurrent.futures
import hashlib
import importlib.util
import json
import os
import random
import re
import shutil
import subprocess
import sys
import time
import zlib

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.environ.get('FROG2000_OUT', TOP + '/build/out')
QEMU = os.environ.get('QEMU', TOP + '/build/in/qemu-user/inst/bin/qemu-mipsel')
LSD, PSD, PTMP = OUT + '/launcher/fx/sd', OUT + '/player/fx/sd', OUT + '/player/fx/tmp'
WORK = os.environ.get('PR_SAVES', OUT + '/pr-saves')
CARD, LOGS = WORK + '/card', WORK + '/logs'
JOBS = int(os.environ.get('PR_JOBS', os.cpu_count() or 2))
MENU = 'START+SELECT'
# id, folder on the card, ending, core, layout of its states (a change makes old states useless: that is the owner's)
SYSTEMS = (('gb', 'Gameboy', 'gb', 'gambatte', 1), ('gbc', 'Gameboy Color', 'gbc', 'gambatte', 1),
           ('gba', 'Gameboy Advance', 'gba', 'gpsp_multicore', 0x10004), ('nes', 'NES', 'nes', 'quicknes', 1),
           ('snes', 'SNES', 'sfc', 'snes', 1002), ('genesis', 'Sega Genesis', 'bin', 'genesis', 1003),
           ('sms', 'Master System', 'sms', 'genesis', 1003), ('gg', 'Game Gear', 'gg', 'genesis', 1003),
           ('pce', 'PC Engine', 'pce', 'pce_fast', 1))
# The name in the head of every save is that of the core that a system had first.  Battery saves go from core to core;
# states do not: OLD_STATE is the layout of those that release 1.0 wrote for the systems that have another core since.
FIRST = {'snes': 'snes9x2005', 'genesis': 'picodrive'}
OLD_STATE = {'snes': 3, 'genesis': 1, 'sms': 1, 'gg': 1}
# The free programs (tools/pr-roms.tsv) that are really played: two for each system.  CART: one of the cartridges of
# tools/pr-carts.py, another kind with each seed; the program on it knows its save and says when something is wrong with it.
CART = 'a cartridge of our own'
PLAYED = {'gb': ('shock-lobster.gb', CART), 'gbc': ('crossconnect.gbc', CART),
          'gba': ('meteorain-gba-jam-2021.gba', 'attack-on-voxelburg.gba'), 'nes': ('novathesquirrel.nes', CART),
          'snes': ('gothicvania.sfc', 'superbossgaiden.sfc'), 'genesis': ('miniplanets.bin', CART),
          'sms': ('gravitybeam.sms', CART), 'gg': (CART, CART),          # (no free Game Gear game has a home we can fetch it from)
          'pce': ('sample3.pce', CART)}
SAVING = set(PLAYED)       # in every system at least one of them has a battery
# The games of the long lists are random bytes, and now and then such a program runs and writes its battery memory.  With
# this seed somebody starts one that does so for certain: the game of this number is a cartridge of our own, too.
BY_ITSELF = {'menu11': ('gg', 434)}
# files that the software may write on its own
OWN = re.compile(r'system/(ui/ui\.dat|cache/(gb|gbc|gba|nes|snes|genesis|sms|gg|pce)\.ids|frog2000-log\.txt)')
PIC = 24608


# ---- the container of all saves: "FROGAB01", two halves (lib/include/frog_ab.h) ----------------------------------------
def half(data, off):
    h = data[off:off + 512]
    if len(h) < 512 or h[:8] != b'FROGAB01' or zlib.crc32(h[:508]) != int.from_bytes(h[508:], 'little'):
        return None

    def g(o, n=4):
        return int.from_bytes(h[o:o + n], 'little')
    d = {'kind': g(12), 'system': g(16), 'abi': g(20), 'core': h[24:40], 'seq': g(40, 8), 'cap': g(56), 'size': g(60),
         'crc': g(64), 'name': h[68:132], 'payload': data[off + 512:off + 512 + g(48)]}
    return d if g(48) == len(d['payload']) <= d['cap'] and zlib.crc32(d['payload']) == g(52) else None


def halves(data):
    """the sound halves of a container, the newer one first"""
    a = half(data, 0)
    offs = [(512 + a['cap'] + 4095) // 4096 * 4096] if a else range(4096, len(data), 4096)
    b = next((x for x in (half(data, o) for o in offs) if x), None)
    return sorted((x for x in (a, b) if x), key=lambda x: -x['seq'])


def container(like, payloads, seq):
    """a file with one or two saves: payloads[0] is the newer one"""
    cap = max(like['cap'], *(len(p) for p in payloads))
    size = (512 + cap + 4095) // 4096 * 4096
    out = bytearray(2 * size)
    for k, p in enumerate(payloads):
        h = bytearray(512)
        h[:8] = b'FROGAB01'
        for o, v in ((8, 1), (12, like['kind']), (16, like['system']), (20, like['abi']), (48, len(p)), (52, zlib.crc32(p)),
                     (56, cap), (60, like['size']), (64, like['crc'])):
            h[o:o + 4] = v.to_bytes(4, 'little')
        h[24:40], h[40:48], h[68:132] = like['core'], (seq - k).to_bytes(8, 'little'), like['name']
        h[508:] = zlib.crc32(h[:508]).to_bytes(4, 'little')
        at = (seq - k) % 2 * size if len(payloads) > 1 else 0
        out[at:at + 512], out[at + 512:at + 512 + len(p)] = h, p
    return bytes(out)


def first_name(core):
    return FIRST.get(core, core).encode().ljust(16, b'\0')


# ---- playing -----------------------------------------------------------------------------------------------------------
def play(core, args, log, script, env=None):
    """one run of the real player; its marks"""
    os.makedirs(os.path.dirname(log), exist_ok=True)
    with open(log + '.pad', 'w') as f:
        f.write(''.join(f'{at} {b}\n' for at, b in sorted(script, key=lambda x: x[0])))
    e = {k: v for k, v in os.environ.items() if not k.startswith('FROG')}
    e.update({'FROG_HOST_DEBUG': '1', 'FROG_HOST_MARK_FILE': log, 'FROG_HOST_PAD_SCRIPT': log + '.pad', 'FROG_HOST_HANG_S': '120', 'FROG_HOST_COST': '1',
              **(env or {})})
    with open(log + '.err', 'w') as err:
        p = subprocess.run([QEMU, '-cpu', '24Kc', f'{OUT}/player/qemu/frog2000-{core}'] + args, env=e, stdout=err, stderr=err,
                           cwd=WORK, timeout=1500)
    return p.returncode


def marks(log, what):
    if not os.path.exists(log):
        return []
    return [r[len('frog2000: '):].rstrip('\n') for r in open(log, encoding='utf-8', errors='replace')
            if r.startswith('frog2000: ' + what)]


def dirty(log):
    """the frames at which the player saw that the battery memory is another one"""
    return [int(x.rpartition('=')[2]) for x in marks(log, 'sram dirty frame=')]


def by_itself(d):
    """did the game write its battery memory?  Our byte does not count, nor the first change after a state was loaded"""
    loaded = False
    for x in marks(d['log'], 's'):
        if x.startswith('state load ok'):
            loaded = True
        elif x.startswith('sram dirty frame=') and not d['when'] <= int(x.rpartition('=')[2]) <= d['when'] + 30:
            if not loaded:
                return True
            loaded = False
    return False


def got_it(d, file):
    """[did the game get the battery save of its file?], or [] when that cannot be told: the first save after our byte must
    be the file and our byte (player/host/host_io.c, sram_poke_frame) and nothing else"""
    first = marks(d['log'], 'sram dirty frame=')[:1]
    if d['poked'] is None or not first or not d['when'] <= dirty(d['log'])[0] <= d['when'] + 30:
        return []
    want = bytearray(halves(file)[0]['payload'])
    want[d['poked']] = d['when'] * 37 + 1 & 255
    return [f'crc={zlib.crc32(want):08x}' in m for m in marks(d['log'], 'sram flush ')[:1]]


def said(d):
    """the checksums of the battery saves that the player says it wrote in this run"""
    return [m.rpartition(' crc=')[2] for m in marks(d['log'], 'sram flush ') if ' crc=' in m]


def by_chance(crcs, old, new):
    """what is wrong with the battery save of a game of the lists?  Those games are random bytes, and now and then such a
    program runs and writes its battery memory.  The player has to save that, so the file is new or another one, but it must
    hold what the player said last (crcs), and what was there before as its second half unless the file had to grow"""
    a, b = halves(old), halves(new)
    if not b:
        return 'no sound save of what the game wrote by itself'
    crc = [f'{zlib.crc32(x["payload"]):08x}' for x in b]
    if a and any(a[0][x] != b[0][x] for x in ('kind', 'system', 'core')) or b[0]['seq'] != (a[0]['seq'] if a else 0) + len(crcs):
        return 'its head is not that of the next save'
    if crc[0] != crcs[-1]:
        return 'not what the game wrote by itself'
    was = crcs[-2] if len(crcs) > 1 else f'{zlib.crc32(a[0]["payload"]):08x}' if a and a[0]['cap'] == b[0]['cap'] else None
    if was and crc[1:] != [was]:
        return 'the save before it is gone'


def menu(at, *keys, step=24):
    """opens the menu and presses keys, one every step; the game goes on (B) or ends"""
    out = [(at, MENU), (at + 2, '0')]
    for i, k in enumerate(keys):
        out += [(at + 24 + i * step, k), (at + 25 + i * step, '0')]
    return out, at + 24 + len(keys) * step


def fiddle(r, at, end):
    out = []
    while at < end:
        hold = r.randint(2, 30)
        out += [(at, r.choice(('LEFT', 'RIGHT', 'RIGHT', 'UP', 'DOWN', 'A', 'B', 'RIGHT+A', 'START'))), (at + hold, '0')]
        at += hold + r.randint(2, 20)
    return out, at


def driver(argv):
    """what the card has in the place of a player: plays by the plan of this run, and notes what it did"""
    plan = json.load(open(WORK + '/plan.json'))
    arg = dict(a[2:].split('=', 1) for a in argv)
    n = len([f for f in os.listdir(LOGS) if f.endswith('.run')])
    mine = f'{arg["system"]}/{arg["key"]}'
    r = random.Random(f'{plan["seed"]} {n} {mine}')
    core = next(s[3] for s in SYSTEMS if s[0] == arg['system'])
    know = plan['played'].get(mine)
    did = {'key': mine, 'saved': [], 'loaded': [], 'poked': None, 'when': 0}
    env, s = {}, []
    if know:
        runs = [json.load(open(f'{LOGS}/{f}')) for f in sorted(os.listdir(LOGS)) if f.endswith('.run')]
        turns = [d for d in runs if d['key'] == mine]
        s, at = fiddle(r, 60, r.randint(260, 700))
        # the menu opens on the slot that was used last: that of the card, or of the turn before this one
        slot = turns[-1]['slot'] if turns else know['slot']
        if not turns or r.random() < .5:
            # load the slot that was used last, then save into another one
            m, at = menu(at + 40, 'DOWN', 'A', 'UP', 'B')
            m = [x for x in m if x[1] != 'UP']
            did['loaded'].append(slot)
            s += m
            f, at = fiddle(r, at + 40, at + r.randint(80, 300))
            s += f
            to = r.randint(1, 3)
            m, at = menu(at + 40, *['RIGHT'] * to, 'A', 'B')
            slot = (slot - 1 + to) % 4 + 1
            did['saved'].append(slot)
            s += m
            f, at = fiddle(r, at + 100, at + 300)
            s += f
        did['slot'] = slot
        if know['battery'] and not know['own']:
            off, when = r.randrange(know['battery']), r.randint(100, 250)
            env['FROG_HOST_SRAM_POKE'] = f'{when}:{off}'
            did['poked'], did['when'] = off, when
        if n in plan['long']:
            at += plan['frames']        # a long evening
        m, at = menu(at + 60, 'DOWN', 'DOWN', 'A')
        s += m
        env['FROG_HOST_STOP_FRAME'] = str(at + 1500)
    else:
        s = [(100, 'A'), (105, '0')]
        sid, i = BY_ITSELF.get(plan['seed'], ('', 0))
        env['FROG_HOST_STOP_FRAME'] = '600' if mine.startswith(sid + '/') and mine.endswith(f' {i:04d}') else '200'   # until it has saved
    log = f'{LOGS}/{n:03d}'
    did['log'] = log
    did['status'] = play(core, argv, log, s, env)
    with open(log + '.run', 'w') as f:
        json.dump(did, f)
    return did['status']


# ---- the card ----------------------------------------------------------------------------------------------------------
def put(rel, data, card=None):
    p = f'{card or CARD}/{rel}'
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, 'wb') as f:
        f.write(data)


def link(tree):
    for sd in (LSD, PSD):
        if os.path.islink(sd):
            os.unlink(sd)
        elif os.path.isdir(sd):
            shutil.rmtree(sd)
        os.makedirs(os.path.dirname(sd), exist_ok=True)
        os.symlink(tree, sd)


def tool(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), f'{TOP}/tools/{name}.py')
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def programs(r):
    """{system: [(name, bytes, one of our cartridges?)]}"""
    have = dict(tool('pr-speed').fetched(names={f for v in PLAYED.values() for f in v}))
    ours, out = tool('pr-carts').carts(), {}
    for sid, _, ext, _, _ in SYSTEMS:
        cart = [f for f in sorted(ours) if f.endswith('.' + ext)]
        out[sid] = []
        for f in PLAYED[sid]:
            f, own = (r.choice(cart), True) if f == CART else (f, False)
            out[sid].append((f, ours[f][1] if own else open(have[f], 'rb').read(), own))
    return out


def make_card(r, seed):
    """the card and {key: what is known of a game that is played}; the states in it are from real runs of the players"""
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(LOGS)
    have, played, first = programs(r), {}, WORK + '/first'
    for sid, folder, ext, core, abi in SYSTEMS:
        for k, (f, data, own) in enumerate(have[sid]):
            name = f'{k} {f.rsplit(".", 1)[0]} {r.randint(100, 999)}'
            put(f'rom/{folder}/{name}.{ext}', data, first)
            played[f'{sid}/{name}'] = {'core': core, 'abi': abi, 'folder': folder, 'rom': f'{name}.{ext}', 'own': own}
    os.makedirs(first + '/system', exist_ok=True)
    link(first)

    # a run of each to get at real states: what a card has is made of them here
    def start(item):
        (key, g), s = item, []
        sid, name = key.split('/')
        s, at = fiddle(random.Random(key), 60, 300)
        for _ in range(2):
            m, at = menu(at + 40, 'A', 'B')
            f, at = fiddle(random.Random(key + 'x'), at + 100, at + 260)
            s += m + f
        m, at = menu(at + 40, 'DOWN', 'DOWN', 'A')
        log = f'{WORK}/start/{sid}-{name}'
        rc = play(g['core'], [f'--system={sid}', f'--rom={PSD}/rom/{g["folder"]}/{g["rom"]}', f'--key={name}', f'--name={name}'],
                  log, s + m, {'FROG_HOST_STOP_FRAME': str(at + 1500), **({} if g['own'] else {'FROG_HOST_SRAM_POKE': '150:5'})})
        g['dirty'] = max(dirty(log), default=0) > 200       # after its first write and our byte
        return key, rc
    # one after the other: the players share a folder for what they unpack
    for key, rc in map(start, played.items()):
        if rc:
            raise SystemExit(f'pr-saves.py: {key} does not run ({rc}), see {WORK}/start')
    link(CARD)
    count = 0
    for n, (sid, folder, ext, core, abi) in enumerate(SYSTEMS):
        # lists shorter and longer than one screen, than 900, than 2000; names that sort everywhere
        fakes = r.randint(*((905, 1300), (300, 899), (901, 999), (905, 1100), (2050, 2600), (905, 1023), (300, 899), (901, 999), (905, 1100))[n])
        for i in range(fakes):
            w = ' '.join(r.choice(('Moon', 'Pixel', 'Turbo', 'Garden', 'Iron', 'Tiny', 'Ghost', 'Lemon', 'Été', 'River', 'Quest', 'II'))
                         for _ in range(r.randint(1, 5)))
            name = f'{w} {i:04d}'
            if i % 97 == 0:
                name += ' - a name that is a good deal longer than one line of the list (Europe) (Rev 2)'
            data = r.randbytes(r.randint(300, 1500))
            put(f'rom/{folder}/{name}.{ext}', tool('pr-carts').carts()[f'battery-sega.{ext}'][1] if (sid, i) == BY_ITSELF.get(seed) else data)
            count += 1
            if i % 3 == 0:
                put(f'save/{sid}/{name}.sav', container({'kind': 1, 'system': n, 'abi': 1, 'core': first_name(core), 'cap': 8192,
                    'size': 1, 'crc': r.getrandbits(32), 'name': name.encode()[:63].ljust(64, b'\0')}, [r.randbytes(2048)], r.randint(1, 99)))
            if i % 11 == 0:
                put(f'save/{sid}/{name}.st{r.randint(2, 4)}', r.randbytes(6000))
                put(f'rom/{folder}/art/{name}.png', r.randbytes(300))
        for key, g in played.items():
            if not key.startswith(sid + '/'):
                continue
            name, d = key.split('/')[1], f'{first}/save/{key}'
            put(f'rom/{folder}/{g["rom"]}', open(f'{first}/rom/{folder}/{g["rom"]}', 'rb').read())
            state, pic = halves(open(d + '.sta', 'rb').read()), halves(open(d + '.pic', 'rb').read())
            if len(state) < 2 or not pic:
                raise SystemExit(f'pr-saves.py: {key}: no two states to begin with')
            g['slot'], g['battery'] = r.randint(1, 4), 0
            for s in range(1, 5):
                p = [state[s % 2]['payload'], state[1 - s % 2]['payload']]
                seq = r.randint(3, 4000)
                body = bytearray(pic[0]['payload'])
                body[8:16], body[16:20], body[20:24] = seq.to_bytes(8, 'little'), zlib.crc32(p[0]).to_bytes(4, 'little'), \
                    len(p[0]).to_bytes(4, 'little')
                put(f'save/{key}.' + ('sta' if s == 1 else f'st{s}'), container({**state[0], 'abi': abi, 'core': first_name(core)}, p, seq))
                put(f'save/{key}.' + ('pic' if s == 1 else f'pi{s}'), container(pic[0], [bytes(body)], r.randint(1, 9)))
            put(f'save/{key}.slt', container({**pic[0], 'kind': 6, 'cap': 8}, [b'FSLT' + g['slot'].to_bytes(4, 'little')], 7))
            if os.path.exists(d + '.sav'):
                sav = halves(open(d + '.sav', 'rb').read())
                g['battery'] = min(len(sav[0]['payload']), 512)
                put(f'save/{key}.sav', container({**sav[0], 'abi': 0, 'core': first_name(core)},
                                                 [sav[0]['payload'], bytes(len(sav[0]['payload']))], r.randint(3, 900)))
            wrong = tool('pr-carts').sound(sav[0]['payload'] if g['battery'] else b'') if g['own'] else None
            if wrong:
                raise SystemExit(f'pr-saves.py: {key}: {wrong}, before anything happened')
        put(f'system/bios/{sid}.bin', r.randbytes(400))
        with open(f'{WORK}/driver.sh', 'w') as f:
            f.write(f'#!/bin/sh\nexec {sys.executable} -I {os.path.abspath(__file__)} --player "$@"\n')
        put(f'system/cores/frog2000-{core}', open(f'{WORK}/driver.sh', 'rb').read())
        os.chmod(f'{CARD}/system/cores/frog2000-{core}', 0o755)
    # what else people have on a card
    for rel, n in (('saves/Old Game.srm', 8192), ('saves/Another.sav', 512), ('Photos/holiday 1.jpg', 90000), ('save/notes.txt', 99),
                   ('save/gb/a game that is gone.sav', 8192), ('save/snes/half.sta.new', 5000), ('system/frog2000-safe-sound', 1),
                   ('._hidden', 80), ('rom/readme.txt', 60), ('save/zz unknown/x.st2', 700)):
        put(rel, r.randbytes(n))
    shutil.rmtree(first)
    return played, count


def look(card=CARD):
    out = {}
    for p, ds, fs in os.walk(card):
        for d in ds:
            out[os.path.relpath(f'{p}/{d}', card) + '/'] = 'folder'
        for f in fs:
            if p == card and f.startswith('.run-frog2000-'):
                continue                # stands for /run, which is memory on the console
            with open(f'{p}/{f}', 'rb') as h:
                out[os.path.relpath(f'{p}/{f}', card)] = hashlib.sha256(h.read()).hexdigest()
    return out


# ---- the person --------------------------------------------------------------------------------------------------------
def tour(r, hours):
    """a script for the launcher (launcher/hostio.c): through all lists, up and down, into games, away for hours"""
    out, at = [], 200

    def press(b, hold=4, rest=22):
        nonlocal at
        out.append(f'{at} pad {b}')
        out.append(f'{at + hold} pad none')
        at += hold + rest
    for k in range(len(SYSTEMS)):
        press('A')
        at += 60
        press('A')                      # the first game
        at += 90
        press('DOWN')
        press('A')                      # the second one
        at += 90
        press('DOWN', r.randint(200, 900))
        for _ in range(r.randint(2, 40)):
            press(r.choice(('R', 'R', 'L', 'DOWN', 'UP')), rest=8)
        at += 60
        press('A')                      # some other one
        at += 90
        press('UP', r.randint(60, 400))
        press('B')
        at += 30
        if k == 2:
            at += hours * 216000        # left lying about
            press('UP')
            press('DOWN')
        press('DOWN')
    at += 300
    out.append(f'{at} quit')
    return '\n'.join(out) + '\n'


def launcher(name, script):
    path = f'{WORK}/{name}'
    with open(path + '.txt', 'w') as f:
        f.write(script)
    tmp = OUT + '/launcher/fx/tmp'
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp + '/frog2000')
    e = {k: v for k, v in os.environ.items() if not k.startswith(('FROG', 'STANDIN'))}
    e.update({'FROG_LAUNCHER_SCRIPT': path + '.txt', 'FROG_LAUNCHER_VCLOCK': '1', 'FROG_LAUNCHER_SHOTS': WORK, 'FROG_HOST_DEBUG': '1',
              'FROG_HOST_MARK_FILE': path + '.log', 'FROG_LAUNCHER_MAX_FRAMES': '2000000000', 'QEMU': QEMU, 'FROG2000_OUT': OUT})
    with open(path + '.out', 'w') as o:
        return subprocess.run([OUT + '/launcher/host/frog2000-launcher'], env=e, stdout=o, stderr=o, timeout=3000).returncode


def test(seed, quiet=False):
    why, t0, r = [], time.time(), random.Random(seed)

    def bad(x):
        why.append(x)
    for f in [OUT + '/launcher/host/frog2000-launcher'] + [f'{OUT}/player/qemu/frog2000-{s[3]}' for s in SYSTEMS]:
        if not os.path.exists(f):
            raise SystemExit(f'pr-saves.py: no {f}; tools/build-card.sh lib cores launcher players comes first')
    played, count = make_card(r, seed)
    before = look()
    old = {k: open(f'{CARD}/{k}', 'rb').read() for k in before
           if k.startswith('save/') and k.endswith('.sav') or any(k.startswith(f'save/{g}.') for g in played)}
    hours = r.randint(5, 60)
    with open(WORK + '/plan.json', 'w') as f:
        json.dump({'seed': seed, 'played': played, 'long': r.sample([n for n in range(3 * len(SYSTEMS)) if n % 3 < 2], 2), 'frames': r.randint(20000, 40000)}, f)
    for n in ('one', 'two'):
        rc = launcher(n, tour(r, hours))
        if rc:
            bad(f'the launcher ends with status {rc} (start {n}), see {WORK}/{n}.out')
    did = [json.load(open(f'{LOGS}/{f}')) for f in sorted(os.listdir(LOGS)) if f.endswith('.run')]
    real = [d for d in did if d['key'] in played]
    if {d['key'] for d in real} != set(played):
        bad(f'not every game was started: {sorted(set(played) - {d["key"] for d in real})}')
    may, polite, given, chance = {}, 0, [], {}
    for d in did:
        if d['key'] not in played and said(d):
            chance.setdefault(f'save/{d["key"]}.sav', []).extend(said(d))
    if seed in BY_ITSELF and not any(k.startswith(f'save/{BY_ITSELF[seed][0]}/') for k in chance):
        bad('the game of the lists that saves by itself did not do it, or was not started')
    for d in real:
        if d['status']:
            bad(f'{d["key"]}: the player ends with status {d["status"]} ({d["log"]})')
        ok = len(marks(d['log'], 'state save ok'))
        if ok != len(d['saved']) or len(marks(d['log'], 'state load ok')) != len(d['loaded']):
            bad(f'{d["key"]}: saved {ok} of {len(d["saved"])} states, loaded {len(marks(d["log"], "state load ok"))} of '
                f'{len(d["loaded"])} ({d["log"]})')
        if played[d['key']]['battery'] and not marks(d['log'], 'sram load ok'):
            bad(f'{d["key"]}: the battery save of the card was not loaded ({d["log"]})')
        polite += ok
        for s in d['saved']:
            for e in ('sta' if s == 1 else f'st{s}', 'pic' if s == 1 else f'pi{s}'):
                may.setdefault(f'save/{d["key"]}.{e}', []).append(d)
        if d['saved'] or d['loaded']:
            may.setdefault(f'save/{d["key"]}.slt', []).append(d)
        given += got_it(d, old.get(f'save/{d["key"]}.sav'))
        if by_itself(d):
            played[d['key']]['dirty'] = True
        if d['poked'] is not None or played[d['key']]['dirty']:
            may.setdefault(f'save/{d["key"]}.sav', []).append(d)
    if not any(given):                  # one may have saved by itself in the same second, not all
        bad(f'no game had the battery save of its file ({len(given)} looked at)')
    after = look()
    for k in sorted(set(before) - set(after)):
        bad(f'gone: {k}')
    for k in sorted(set(after) - set(before)):
        if not OWN.fullmatch(k) and k not in ('system/ui/', 'system/cache/') and k not in chance:
            bad(f'new: {k}')
    for k in sorted(set(before) & set(after)):
        if before[k] == after[k] or OWN.fullmatch(k) or k in chance:
            continue
        if k not in may:
            bad(f'changed, and nobody saved it: {k}')
            continue
        a, b = halves(old[k]), halves(open(f'{CARD}/{k}', 'rb').read())
        if not b:
            bad(f'no longer a sound save: {k}')
            continue
        if any(a[0][x] != b[0][x] for x in ('kind', 'system', 'abi', 'core', 'size', 'crc')) or b[0]['seq'] <= a[0]['seq']:
            bad(f'its head is not that of the next save: {k}')
        if b[0]['seq'] == a[0]['seq'] + 1 and (len(b) < 2 or b[1]['payload'] != a[0]['payload']):
            bad(f'the save before it is gone: {k}')
        if k.endswith('.sav') and not played[k[5:-4]]['dirty']:
            pokes = {d['poked'] for d in may[k]}
            odd = [i for i, (x, y) in enumerate(zip(a[0]['payload'], b[0]['payload'])) if x != y and i not in pokes]
            if odd or len(a[0]['payload']) != len(b[0]['payload']):
                bad(f'the battery save has {len(odd)} bytes that the game did not write: {k}')
        if k.endswith(('.sta', '.st2', '.st3', '.st4')) and len(a[0]['payload']) != len(b[0]['payload']):
            bad(f'the state has another length than those of the cards out there: {k}')
    for k in sorted(may):
        if k.endswith(('.sta', '.st2', '.st3', '.st4')) and before.get(k) == after.get(k):
            bad(f'"State saved", and the file is the old one: {k}')
    for k, crcs in sorted(chance.items()):
        wrong = by_chance(crcs, old.get(k, b''), open(f'{CARD}/{k}', 'rb').read() if k in after else b'')
        if wrong:
            bad(f'{wrong}: {k}')
    for key, g in played.items():       # what the programs on our cartridges say themselves
        f = f'{CARD}/save/{key}.sav'
        if g['own']:
            b = halves(open(f, 'rb').read()) if os.path.isfile(f) else []
            wrong = tool('pr-carts').sound(b[0]['payload'] if b else b'')
            if wrong:
                bad(f'{g["rom"]}: {wrong}: save/{key}.sav')
    kept = {k.split('/')[0] for k, g in played.items() if g['battery']}
    if kept != SAVING:
        bad(f'games with a battery were only played for {", ".join(sorted(kept))}')
    # everything that was there still loads: each slot, in a fresh start of the player
    for key, g in played.items():
        sid, name = key.split('/')
        files = [f'{CARD}/save/{key}{e}' for e in ('.slt', '.sta', '.st2', '.st3', '.st4')]
        if not all(os.path.isfile(f) and halves(open(f, 'rb').read()) for f in files):
            bad(f'a state of {key} is gone')
            continue
        for step in range(4):
            slot = halves(open(f'{CARD}/save/{key}.slt', 'rb').read())[0]['payload'][4]
            want = slot % 4 + 1
            st = halves(open(f'{CARD}/save/{key}.' + ('sta' if want == 1 else f'st{want}'), 'rb').read())[0]
            m, at = menu(100, 'RIGHT', 'DOWN', 'A')
            log = f'{WORK}/load/{sid}-{name}-{want}'
            play(g['core'], [f'--system={sid}', f'--rom={PSD}/rom/{g["folder"]}/{g["rom"]}', f'--key={name}', f'--name={name}'],
                 log, m, {'FROG_HOST_STOP_FRAME': str(at + 60)})
            if f'state load ok bytes={len(st["payload"])} seq={st["seq"]}' not in ' '.join(marks(log, 'state load ok')):
                bad(f'slot {want} of {key} does not load any more ({log})')
            if g['battery'] and not marks(log, 'sram load ok'):
                bad(f'the battery save of {key} does not load any more ({log})')
    # a state of the core before this one: the slot is empty for the player, and the file stays
    for sid, abi in OLD_STATE.items():
        key = next(k for k in played if k.startswith(sid + '/'))
        g, name = played[key], key.split('/')[1]
        slt = halves(open(f'{CARD}/save/{key}.slt', 'rb').read()) if os.path.isfile(f'{CARD}/save/{key}.slt') else []
        slot = slt[0]['payload'][4] % 4 + 1 if slt else 1
        rel = f'save/{key}.' + ('sta' if slot == 1 else f'st{slot}')
        now = open(f'{CARD}/{rel}', 'rb').read() if os.path.isfile(f'{CARD}/{rel}') else b''
        h = halves(now)
        if slt and h:                       # else it has been said above
            then = container({**h[0], 'abi': abi}, [x['payload'] for x in h], h[0]['seq'])
            put(rel, then)
            m, at = menu(100, 'RIGHT', 'DOWN', 'A', 'B')
            log = f'{WORK}/load/{sid}-{name}-old'
            rc = play(g['core'], [f'--system={sid}', f'--rom={PSD}/rom/{g["folder"]}/{g["rom"]}', f'--key={name}', f'--name={name}'],
                      log, m, {'FROG_HOST_STOP_FRAME': str(at + 60)})
            if rc or marks(log, 'state load') != [f'state load nothing slot={slot}']:
                bad(f'{key}: a state of the core before this one is not left alone (status {rc}, {marks(log, "state load")}, {log})')
            if not os.path.isfile(f'{CARD}/{rel}') or open(f'{CARD}/{rel}', 'rb').read() != then:
                bad(f'the state of the core before this one is another file now: {rel}')
            put(rel, now)
    end = look()
    for k in sorted(set(after) ^ set(end)):
        bad(f'loading makes or takes away a file: {k}')
    if not quiet or why:
        print(f'pr-saves.py: seed {seed}: {count} games in the lists, {len(before)} files, {len(did)} starts, {polite} states saved, '
              f'{hours} h in between, {time.time() - t0:.0f} s')
    return why


# ---- changes that lose saves ---------------------------------------------------------------------------------------------
# name: (what is built again, file, the line before which it goes, or a (from, to), the new line[, the seed])
# With the seed menu11 a game of the lists saves by itself (BY_ITSELF: "... 0434" for the Game Gear).
SAVE = '\trc = frog_ab_write_async(S.path, &S.id, S.buf, len, S.cap);\n'
MUTANTS = {
    'nothing': ('none', 'launcher/ui.c', '\tif (l->n == 0) {\n', '\t(void)i;\n'),
    'a long list': ('launcher', 'launcher/ui.c', '\tif (l->n == 0) {\n', '\tif (l->n > 900) rm_children(FROG_SAVE_DIR);\n'),
    'after hours': ('launcher', 'launcher/ui.c', '\tif (l->n == 0) {\n',
                    '#ifdef FROG_HOST\n\tif (host_now() > 14400000000ull) rm_children(FROG_SD "/Photos");\n#endif\n'),   # the time of the script
    'the tenth start': ('launcher', 'launcher/main.c', '\tL.launches++;\n',
                        '\tif (L.launches == 9) rm_children(FROG_SAVE_DIR "/nes");\n'),
    'a long evening': ('player', 'player/player.c', '\t\thost_frame_begin(frame_no);\n',
                       '\t\tif (frame_no == 15000) { static char p[600]; frog_save_path(sys_id, arg_key, ".st3", p, sizeof(p)); unlink(p); }\n'),
    'a new file': ('player', 'player/player.c', '\t\thost_frame_begin(frame_no);\n',
                   '\t\tif (frame_no == 500) close(open(FROG_SAVE_DIR "/frames", O_WRONLY | O_CREAT, 0644));\n'),
    'the battery save': ('player', 'player/saves.c', '\t\tapply(S.buf, len);\n', '\t\tS.buf[len - 1] ^= 1;\n'),
    'the game does not get it': ('player', 'player/saves.c', ('\t\tapply(S.buf, len);\n', ''), None),
    'the wrong half': ('lib', 'lib/src/frog_ab.c', ('? ab_half_size(cap) : 0;\n\t\treturn', '? 0 : ab_half_size(cap);\n\t\treturn'), None),
    'the name of the core in the saves': ('player', 'player/player.c', ('"%s", sysinfo->save_core)', '"%s", FROG_CORE_ID)'), None),
    'battery saves of this core only': ('player', 'player/saves.c', '\tS.id.core_abi = 0;\n',
                                        '\tif (!strcmp(S.id.core, "snes9x2005")) strcpy(S.id.core, "snes");\n'),
    'states of any core': ('lib', 'lib/src/frog_ab.c', ('\tif (e->core_abi && e->core_abi != h->core_abi)\n\t\treturn 0;\n', ''), None),
    'another container': ('lib', 'lib/src/frog_ab.c', ('"FROGAB01"', '"FROGAB02"'), None),
    'nothing, and a game of the lists saves': ('none', 'launcher/ui.c', '\tif (l->n == 0) {\n', '\t(void)i;\n', 'menu11'),
    'a game of the lists: another byte': ('player', 'player/saves.c', (SAVE, '\tS.buf[9] ^= strstr(S.path, " 0434") != NULL;\n' + SAVE +
                                          '\tS.buf[9] ^= strstr(S.path, " 0434") != NULL;\n'), None, 'menu11'),
    'a game of the lists: said, not saved': ('player', 'player/saves.c', (SAVE, '\trc = strstr(S.path, " 0434") ? 0 : ' + SAVE[6:]),
                                             None, 'menu11'),
}


def chances():
    """by_chance() with files made here: the sound ones, and one for each thing that can be wrong"""
    like = {'kind': 1, 'system': 7, 'abi': 0, 'core': b'picodrive'.ljust(16, b'\0'), 'cap': 2048, 'size': 1, 'crc': 2, 'name': bytes(64)}
    a, b, c = (bytes([x]) * 2048 for x in b'abc')
    big = {**like, 'cap': 8192}

    def crc(*p):
        return [f'{zlib.crc32(x):08x}' for x in p]
    old = container(like, [a], 5)
    return [f'{name}: {got}' for name, want, got in (
        ('a new file', None, by_chance(crc(b), b'', container(like, [b], 1))),
        ('two saves in a new file', None, by_chance(crc(b, c), b'', container(like, [c, b], 2))),
        ('the next save', None, by_chance(crc(b), old, container(like, [b, a], 6))),
        ('a file that grew', None, by_chance(crc(b), old, container(big, [b], 6))),
        ('no file', 'no sound', by_chance(crc(b), b'', b'')),
        ('half a file', 'no sound', by_chance(crc(b), b'', container(like, [b], 1)[:900])),
        ('other bytes', 'not what', by_chance(crc(b), old, container(like, [c, a], 6))),
        ('the first of two saves', 'its head', by_chance(crc(b, c), old, container(like, [b, a], 6))),
        ('an old number', 'its head', by_chance(crc(b), old, container(like, [b, a], 5))),
        ('another system', 'its head', by_chance(crc(b), old, container({**like, 'system': 6}, [b, a], 6))),
        ('no second half', 'the save before', by_chance(crc(b), old, container(like, [b], 6))),
        ('another second half', 'the save before', by_chance(crc(b), old, container(like, [b, c], 6))),
        ('grown, the first of two is gone', 'the save before', by_chance(crc(b, c), old, container(big, [c, a], 7))),
    ) if bool(got) != bool(want) or not (got or '').startswith(want or '')]


def mutants(only):
    """each in a copy of the sources under WORK; the test must fail for all but those that change nothing"""
    bad = chances()
    print('\n'.join(f'FAIL by_chance(): {x}' for x in bad) or 'ok   by_chance(): 13 files made for it')
    for name, (what, path, at, new, *seed) in MUTANTS.items():
        if only and only not in name:
            continue
        d = WORK + '.mutant'
        shutil.rmtree(d, ignore_errors=True)
        for n in ('launcher', 'player', 'lib', 'tools', 'test'):
            shutil.copytree(f'{TOP}/{n}', f'{d}/{n}', symlinks=True)
        os.makedirs(d + '/cores')
        shutil.copy(TOP + '/cores/common.sh', d + '/cores')
        os.makedirs(d + '/build')
        os.symlink(TOP + '/build/in', d + '/build/in')
        s = open(f'{d}/{path}', encoding='utf-8').read()
        a, b = at if isinstance(at, tuple) else (at, new + at)
        if s.count(a) != 1:
            raise SystemExit(f'pr-saves.py: mutant "{name}": {s.count(a)} places for it in {path}')
        with open(f'{d}/{path}', 'w', encoding='utf-8') as f:
            f.write(s.replace(a, b))
        env = {**os.environ, 'FROG2000_OUT': d + '/out', 'PR_SAVES': d + '/saves', 'JOBS': str(JOBS), 'QEMU': QEMU,
               'PLAYER_QEMU_ONLY': '1', 'PR_ROMS': os.environ.get('PR_ROMS', TOP + '/build/ext/pr-roms')}
        env.pop('OUT', None)
        shutil.copytree(OUT + '/cores', d + '/out/cores')
        for n in ('launcher', 'player'):
            shutil.copytree(f'{OUT}/{n}', f'{d}/out/{n}', symlinks=True, ignore=shutil.ignore_patterns('fx', 'test*'))
        todo = [['sh', d + '/lib/build.sh'], ['sh', d + '/launcher/build.sh']] + \
            [['sh', d + '/player/build.sh', c] for c in dict.fromkeys(s[3] for s in SYSTEMS)]
        for c in todo:
            r = subprocess.run(c, env=env, capture_output=True, text=True)
            if r.returncode:
                raise SystemExit(f'pr-saves.py: mutant "{name}" does not build:\n{(r.stdout + r.stderr)[-2000:]}')
        r = subprocess.run([sys.executable, '-I', d + '/test/pr-saves.py', f'--seed={(seed or ["mutant"])[0]}'], env=env, capture_output=True, text=True)
        seen = [x for x in r.stdout.split('\n') if x.startswith('  ')]
        said = 'SAVES: ' in r.stdout or r.stderr.startswith('pr-saves.py: ')    # and no error of the test itself
        ok = (r.returncode == 0) == (what == 'none') and said
        print(f'{"ok  " if ok else "FAIL"} {name}: ' + (seen[0].strip() + f' ({len(seen)} lines)' if seen else 'all saved' if not r.returncode else r.stderr.strip()[-500:]), flush=True)
        if not ok:
            bad.append(name)
        shutil.rmtree(d, ignore_errors=True)
    print('MUTANTS: ' + ('FAIL ' + ', '.join(bad) if bad else 'PASS'))
    return 1 if bad else 0


def main(argv):
    if argv[:1] == ['--player']:
        return driver(argv[1:])
    opts = {a.split('=')[0]: a.partition('=')[2] for a in argv}
    if set(opts) - {'--seed', '--keep', '--mutants'}:
        print(__doc__.split('\n\n')[1], file=sys.stderr)
        return 2
    if '--mutants' in opts:
        return mutants(opts['--mutants'])
    why = test(opts.get('--seed') or str(time.time_ns()))
    for w in why[:40]:
        print('  ' + w)
    if len(why) > 40:
        print(f'  and {len(why) - 40} more')
    print('SAVES: ' + ('FAIL' if why else 'PASS'))
    if '--keep' not in opts:
        for sd in (LSD, PSD):           # as the builds left them, for the other tests
            os.unlink(sd)
            os.makedirs(sd)
        if not why:
            shutil.rmtree(WORK, ignore_errors=True)
    return 1 if why else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))

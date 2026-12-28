#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""pinlayout.py: keep the headless Frog2000 frogbench's memory layout fixed.

The SF2000's L1 caches are 16 KiB 2-way (8 KiB per way, 16-byte lines,
cores/snes9x2005/README.md "I-cache layout"), so where the core's
code and data sit modulo 8 KiB, relative to libc, to the bench's own
per-frame callbacks and to the heap and stack, decides which of them evict
each other.  Any change to frogbench.c or libfrog moved all of it: the
one device run lost 2-11 % on PicoDrive, gpSP and some SNES games
against the run with the same cores (README-bench.txt "Layout
pinning").  link-frogbench.sh therefore links the device binary with three
pad objects and lets this script size the pads so that chosen anchors land
where a reference build (named in the pins file) had them, modulo MOD:

  pad fb    before frogbench.o            (its per-frame callbacks)
  pad core  before the core archive       (the core and lrc.a; with an
                                           ordering file also first in it)
  pad sys   after crtn.o, before the toolchain libraries (libc, libgcc)

Each pad object has a .text, .rodata, .data.rel.ro, .data and .bss
section.  A pins file (layout/NAME.pins) lists the anchors:

  modulus 8192
  # pad  section  anchor   target
  fb    .text    now_us   0x0024
  sys   .bss     @span    0x0000

A line 'dataseg rounded' keeps ld's choice of a page-aligned writable
segment (dataseg_fix): PicoDrive's reference had it.

An anchor is a symbol (unique name among the binary's functions and
objects), @span (the page-rounded image end: the kernel puts the 128 KiB
stack right after it, fs/binfmt_elf_nommu.c) or @got (.got start).  Each
pad/section pair moves exactly one anchor.  Pads only add bytes, each less
than MOD.  The code is not changed, only where it sits: the video and
audio hashes stay the same (README-bench.txt "Layout pinning").

  pinlayout.py init PINS > PADS            zero pads
  pinlayout.py pads PADS PAD               the pad object's assembly
  pinlayout.py solve BIN PINS PADS         0: all anchors in place; 1:
                                           PADS updated, link again; 2: error
  pinlayout.py check BIN PINS              anchors only (exit 0/1)
  pinlayout.py report BIN REF [MAP CORE]   symbols at the reference's
                                           address modulo MOD, per region
  pinlayout.py mkpins BIN MAP CORE_ARCHIVE REF [MOD] [pad.sec=sym ...]
                                           pins file for a reference build
"""
import json
import re
import struct
import sys

PADS = ('fb', 'core', 'sys')
SECS = ('.text', '.rodata', '.data.rel.ro', '.data', '.bss')


def elf(path):
    d = open(path, 'rb').read()
    if d[:4] != b'\x7fELF' or d[4] != 1 or d[5] != 1:
        raise SystemExit('pinlayout: %s: not a 32-bit LE ELF' % path)
    phoff, shoff = struct.unpack_from('<II', d, 28)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from('<HHHHH', d, 42)
    secs = []
    for i in range(shnum):
        secs.append(struct.unpack_from('<10I', d, shoff + i * shentsize))
    so = secs[shstrndx][4]

    def cstr(off):
        return d[off:d.index(b'\0', off)].decode('latin-1')
    names = [cstr(so + s[0]) for s in secs]
    span = 0
    loads = []
    for i in range(phnum):
        p_type, _, p_vaddr, _, _, p_memsz, p_flags = struct.unpack_from('<7I', d, phoff + i * phentsize)
        if p_type == 1:
            span = max(span, p_vaddr + p_memsz)
            loads.append((p_vaddr, p_memsz, p_flags))
    sec = {names[i]: (s[3], s[5]) for i, s in enumerate(secs)}  # addr, size
    syms = {}
    dup = set()
    for i, s in enumerate(secs):
        if s[1] != 2:  # SHT_SYMTAB
            continue
        stro = secs[s[6]][4]
        for k in range(s[5] // 16):
            st_name, value, size, info, _, shndx = struct.unpack_from('<IIIBBH', d, s[4] + 16 * k)
            if info & 15 not in (1, 2) or not size or shndx == 0 or shndx >= len(secs):
                continue
            n = cstr(stro + st_name)
            if n in syms and syms[n][0] != value:
                dup.add(n)
            syms[n] = (value, size, names[shndx])
    for n in dup:
        del syms[n]
    return {'span': span, 'sec': sec, 'syms': syms, 'loads': loads}


def outsec(name):
    for s in ('.text', '.rodata', '.data.rel.ro', '.data', '.bss', '.sbss', '.sdata', '.got'):
        if name == s or name.startswith(s + '.'):
            return s
    return name


def read_pins(path):
    mod, anchors = 8192, []
    for ln in open(path):
        ln = ln.split('#', 1)[0].split()
        if not ln:
            continue
        if ln[0] == 'modulus':
            mod = int(ln[1], 0)
        elif ln[0] in ('reference', 'dataseg'):
            pass
        else:
            pad, sec, sym, tgt = ln
            if pad not in PADS or sec not in SECS:
                raise SystemExit('pinlayout: %s: bad pad or section in %s' % (path, ' '.join(ln)))
            anchors.append((pad, sec, sym, int(tgt, 0)))
    if mod & (mod - 1) or mod < 4096:
        raise SystemExit('pinlayout: %s: modulus must be a power of two >= 4096' % path)
    slots = [(a[0], a[1]) for a in anchors]
    if len(set(slots)) != len(slots):
        raise SystemExit('pinlayout: %s: two anchors share one pad section' % path)
    return mod, anchors


def read_dataseg(path):
    """'dataseg rounded' in a pins file: keep the writable segment where
    the reference had it, on a page boundary (see dataseg_fix)"""
    for ln in open(path):
        ln = ln.split('#', 1)[0].split()
        if len(ln) == 2 and ln[0] == 'dataseg':
            if ln[1] != 'rounded':
                raise SystemExit('pinlayout: %s: dataseg must be "rounded"' % path)
            return ln[1]
    return None


def dataseg_unrounded(e):
    """ld put the writable segment at the text end, not on the next page"""
    rx = [l for l in e['loads'] if not l[2] & 2]
    rw = [l for l in e['loads'] if l[2] & 2]
    return len(rx) == 1 and len(rw) == 1 and bool(rw[0][0] & 4095) and bool((rx[0][0] + rx[0][1]) & 4095)


def dataseg_fix(e, old, pads):
    """The sys .bss pad that keeps ld's page-saving choice for the writable
    segment the same as in the reference.

    DATA_SEGMENT_ALIGN puts the writable segment at the text end modulo the
    64 KiB max page size, or rounds it up to the next 4 KiB page when that
    costs no extra page: when the segment's end lies at most (4 KiB - the
    rounding) into its last page (ld/ldlang.c lang_size_segment).  The two
    choices place every data and bss anchor 'rounding' bytes apart, and the
    pads themselves move the end, so the plain solver can flip between them
    without end (PicoDrive).  A pins file with 'dataseg rounded'
    asks for the rounded choice: the end is moved to 16 bytes into its page
    with the last pad (sys .bss, after every anchor but @span), which keeps
    the page-rounded end (@span) where it was.  Returns the new sys .bss
    pad, or None if nothing is needed."""
    rx = [l for l in e['loads'] if not l[2] & 2]
    rw = [l for l in e['loads'] if l[2] & 2]
    if len(rx) != 1 or len(rw) != 1:
        return None
    rx_end = rx[0][0] + rx[0][1]
    rw_vaddr, rw_end = rw[0][0], rw[0][0] + rw[0][1]
    first = -rx_end & 4095
    unrounded_end = rw_end - (first if first and rw_vaddr & 4095 == 0 else 0)
    dtext = sum(pads[p][s] - old[p][s] for p in PADS for s in ('.text', '.rodata'))
    dall = sum(pads[p][s] - old[p][s] for p in PADS for s in SECS)
    first = -(rx_end + dtext) & 4095
    end = unrounded_end + dall
    last = end & 4095
    if not first or 1 <= last <= 4096 - first:
        return None
    new_end = ((end - 1) & ~4095) + 16
    return pads['sys']['.bss'] + new_end - end


def where(e, sym):
    if sym == '@span':
        return (e['span'] + 4095) & ~4095
    if sym == '@got':
        return e['sec']['.got'][0] if '.got' in e['sec'] else None
    s = e['syms'].get(sym)
    return s[0] if s else None


def cmd_init(pins):
    read_pins(pins)
    print(json.dumps({p: {s: 0 for s in SECS} for p in PADS}, sort_keys=True))


def cmd_pads(padsf, pad):
    pads = json.load(open(padsf))[pad]
    flags = {'.text': '"axR",@progbits', '.rodata': '"aR",@progbits',
             '.data.rel.ro': '"awR",@progbits', '.data': '"awR",@progbits',
             '.bss': '"awR",@nobits'}
    out = ['/* frogbench layout pad "%s" (bench/layout/pinlayout.py) */' % pad]
    for s in SECS:
        # .data.rel.ro: the linker script puts .data.rel.ro.local* (static
        # pointer tables such as a core's opcode jump tables) first
        out.append('\t.section %s.frogpad_%s,%s' % (s + '.local' if s == '.data.rel.ro' else s, pad, flags[s]))
        if pads[s]:
            out.append('\t.space %d' % pads[s])
    print('\n'.join(out))


def cmd_solve(binf, pins, padsf, update=True):
    mod, anchors = read_pins(pins)
    pads = json.load(open(padsf)) if padsf else None
    e = elf(binf)
    cur = []
    for a in anchors:
        w = where(e, a[2])
        if w is None:
            print('pinlayout: %s: anchor %s not found' % (binf, a[2]), file=sys.stderr)
            return 2
        cur.append((w, a))
    cur.sort()
    bad = [(w, a) for w, a in cur if (w - a[3]) % mod]
    for w, a in cur:
        print('pinlayout: %-4s %-7s %-34s at %#08x mod %#x = %#06x, want %#06x%s' % (
            a[0], a[1], a[2], w, mod, w % mod, a[3], '' if (w - a[3]) % mod == 0 else '  MOVE'),
            file=sys.stderr)
    ds = read_dataseg(pins) == 'rounded' and dataseg_unrounded(e)
    if ds:
        print('pinlayout: %s: writable segment not page-aligned (dataseg rounded)' % binf, file=sys.stderr)
    if not bad and not ds:
        return 0
    if not update:
        return 1
    old = json.loads(json.dumps(pads))
    shift = 0
    for w, a in cur:
        d = (a[3] - (w + shift)) % mod
        p = pads[a[0]][a[1]]
        if a[1] == '.text' and d % 4:
            print('pinlayout: %s: .text anchor %s needs a %d-byte move' % (binf, a[2], d), file=sys.stderr)
            return 2
        n = p + d
        if n >= mod:
            n -= mod
        pads[a[0]][a[1]] = n
        shift += n - p
    if read_dataseg(pins) == 'rounded':
        n = dataseg_fix(e, old, pads)
        if n is not None:
            pads['sys']['.bss'] = n % mod
            print('pinlayout: dataseg rounded: sys .bss pad %d' % pads['sys']['.bss'], file=sys.stderr)
    json.dump(pads, open(padsf, 'w'), sort_keys=True)
    return 1


def parse_map(path):
    """input sections: (addr, size, file) in output-section order"""
    out, pend = [], None
    rx = re.compile(r'^ (\S+)?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$')
    for ln in open(path, errors='replace'):
        if ln.startswith(' ') and not ln.startswith('  ') and len(ln.split()) == 1:
            pend = ln.split()[0]
            continue
        m = rx.match(ln.rstrip('\n'))
        if m:
            name = m.group(1) or pend
            pend = None
            if name and not name.startswith('*') and int(m.group(3), 16):
                out.append((name, int(m.group(2), 16), int(m.group(3), 16), m.group(4)))
        else:
            pend = None
    return out


def region(f, core):
    if '/frogbench.o' in f:
        return 'fb'
    if f.endswith('/oom.o') or f.endswith('/nommu_new.o'):
        return 'fbx'
    if 'frogpad' in f or '/pad-' in f:
        return 'pad'
    if f.startswith(core + '(') or '/lrc.a(' in f:
        return 'core'
    if 'libfrog' in f:
        return 'frog'
    if re.search(r'/(rcrt1|crti|crtn|crtbeginS|crtendS)\.o$', f):
        return 'crt'
    return 'sys'


def sym_regions(binf, mapf, core):
    e = elf(binf)
    secs = parse_map(mapf)
    starts = sorted((a, a + s, region(f, core), outsec(n)) for n, a, s, f in secs)
    import bisect
    keys = [x[0] for x in starts]
    reg = {}
    for n, (v, sz, sn) in e['syms'].items():
        i = bisect.bisect_right(keys, v) - 1
        if i >= 0 and starts[i][0] <= v < starts[i][1]:
            reg[n] = (starts[i][2], outsec(sn))
    return e, reg


def cmd_report(binf, reff, mapf=None, core=None, mod=8192):
    e, r = elf(binf), elf(reff)
    reg = sym_regions(binf, mapf, core)[1] if mapf else {}
    tot = {}
    for n, (v, sz, sn) in e['syms'].items():
        rv = r['syms'].get(n)
        if not rv or rv[1] != sz:
            continue
        k = (reg.get(n, ('?', outsec(sn)))[0], outsec(sn))
        t = tot.setdefault(k, [0, 0])
        t[0] += 1
        t[1] += (v - rv[0]) % mod == 0
    for k in sorted(tot):
        print('%-5s %-13s %5d of %5d symbols at the reference address mod %#x (%5.1f%%)' % (
            k[0], k[1], tot[k][1], tot[k][0], mod, 100.0 * tot[k][1] / tot[k][0]))
    sp, rsp = (e['span'] + 4095) & ~4095, (r['span'] + 4095) & ~4095
    print('span  %#x (mod %#x: %#x), reference %#x (%#x)' % (sp, mod, sp % mod, rsp, rsp % mod))


def cmd_mkpins(binf, mapf, core, reff, mod, overrides):
    e, reg = sym_regions(binf, mapf, core)
    r = elf(reff)
    out = ['modulus %d' % mod, 'reference %s' % reff.split('/')[-1],
           '# pad  section  anchor  target (address mod modulus in the reference build)']
    pad_of = {'fb': 'fb', 'core': 'core', 'sys': 'sys'}
    for rg in PADS:
        for sec in SECS:
            key = '%s%s' % (rg, sec)
            cands = [n for n, (g, s) in reg.items() if g == rg and s == sec and n in r['syms']
                     and r['syms'][n][1] == e['syms'][n][1]]
            if key in overrides:
                best = overrides[key]
            elif not cands:
                continue
            else:
                # the anchor that puts most of the region where the reference had it
                def score(n):
                    dlt = r['syms'][n][0] - e['syms'][n][0]
                    return sum(1 for m in cands if r['syms'][m][0] - e['syms'][m][0] == dlt)
                best = max(sorted(cands, key=lambda n: e['syms'][n][0]), key=score)
                n_ok = score(best)
                out.append('# %s: %d of %d symbols keep their reference offset from %s' % (
                    key, n_ok, len(cands), best))
            if best == '-':
                continue
            tgt = where(r, best) % mod
            out.append('%-4s %-8s %-34s %#06x' % (pad_of[rg], sec, best, tgt))
    print('\n'.join(out))


def main(a):
    if len(a) >= 2 and a[0] == 'init':
        return cmd_init(a[1])
    if len(a) == 3 and a[0] == 'pads':
        return cmd_pads(a[1], a[2])
    if len(a) == 4 and a[0] == 'solve':
        return cmd_solve(a[1], a[2], a[3])
    if len(a) == 3 and a[0] == 'check':
        return cmd_solve(a[1], a[2], None, update=False)
    if len(a) in (3, 5, 6) and a[0] == 'report':
        return cmd_report(a[1], a[2], *(a[3:5] if len(a) >= 5 else ()), *([int(a[5], 0)] if len(a) == 6 else []))
    if len(a) >= 5 and a[0] == 'mkpins':
        mod = int(a[5], 0) if len(a) > 5 and '=' not in a[5] else 8192
        ov = dict(x.split('=', 1) for x in a[5:] if '=' in x)
        return cmd_mkpins(a[1], a[2], a[3], a[4], mod, ov)
    print(__doc__, file=sys.stderr)
    return 2


if __name__ == '__main__':
    # any error is exit 2: link-frogbench.sh links again only on exit 1
    try:
        rc = main(sys.argv[1:]) or 0
    except SystemExit as ex:
        if isinstance(ex.code, str):
            print(ex.code, file=sys.stderr)
            rc = 2
        else:
            rc = ex.code or 0
    except Exception as ex:  # noqa: BLE001 (a bad pins file, an unreadable binary)
        print('pinlayout: %s: %s' % (type(ex).__name__, ex), file=sys.stderr)
        rc = 2
    sys.exit(rc)

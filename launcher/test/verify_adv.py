#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""launcher/test/verify_adv.py [--mode host|mips] [TEST...]

Adversarial checks of frog2000-launcher written by the launcher verifier.
They reuse run.py's runner (scripted input, virtual clock, stand-in
player) on extra fixture trees built here: 1000- and 4100-entry folders,
odd file names (quotes, shell metacharacters, printf conversions, very
long and 4-byte UTF-8 names), macOS litter (__MACOSX, "._" files and
folders), mixed-case roots and system folders, empty system folders,
hostile box art (empty, truncated, directory, too wide, 1x1000, 16-bit,
grey+alpha, GIF, over 4 MiB, a 2 Mpx RGBA decompression bomb), crafted
ui.dat containers, a /tmp/frog2000 holding a symlink into the SD card,
/system/ui being a file, buttons held across screen changes, and 50 mixed
launch cycles.  Set OUT to the build tree to test (its host/mipshost
binaries carry FROG_SD=$OUT/launcher/fx/sd).
"""
import argparse
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import run as RUN  # noqa: E402  (OUT is read from the environment at import)
from run import R, Run, Script  # noqa: E402

sys.path.insert(0, os.path.join(RUN.FROG2000, "test"))
import abcheck  # noqa: E402

from PIL import Image  # noqa: E402

TREES = os.path.join(RUN.FX, "trees")


def put(root, rel, data=b"", mode=0o644):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f:
        f.write(data if isinstance(data, bytes) else data.encode())
    os.chmod(p, mode)
    return p


def fresh(name, base=None):
    root = os.path.join(TREES, name)
    if os.path.isdir(root):
        shutil.rmtree(root)
    if base:
        shutil.copytree(os.path.join(TREES, base), root, symlinks=True)
    else:
        os.makedirs(root)
        for c in ["gambatte", "quicknes", "snes9x2005", "gpsp_multicore", "picodrive", "pce_fast"]:
            put(root, "system/cores/frog2000-" + c, open(RUN.STANDIN, "rb").read(), 0o755)
    return root


def png(w, h, mode="RGB", color=(200, 60, 60, 255)):
    import io
    b = io.BytesIO()
    im = Image.new(mode, (w, h), color[:len(mode)] if mode in ("RGB", "RGBA") else color[0])
    im.save(b, "PNG")
    return b.getvalue()


def jpg(w, h, mode="RGB"):
    import io
    b = io.BytesIO()
    Image.new(mode, (w, h), (10, 200, 30, 0)[:len(mode)]).save(b, "JPEG")
    return b.getvalue()


def args_for(mode):
    a = argparse.Namespace()
    a.mode = mode
    a.launcher = os.path.join(RUN.L, "host" if mode == "host" else "mipshost", "frog2000-launcher")
    a.mutant = True
    a.pil = Image
    a.note = lambda s: print("note: " + s)
    a.copy_shot = lambda src, name: None
    return a


# ------------------------------------------------------------------ tests

def t_big(a):
    """1000 games in one folder: count, natural order, wrap, R clamps, launch the last one."""
    root = fresh("adv-big")
    for i in range(1, 1001):
        put(root, "rom/Gameboy Advance/Game %d.gba" % i, b"x" * 64)
    s = Script().tap(2, "A").tap(6, "UP")
    # L and R move by a screen of 11 rows (L_LIST_ROWS): 91 reach the end
    f = s.taps(10, "R", 91, 2)
    s.tap(f + 2, "A")
    f = s.taps(f + 6, "L", 91, 2)
    s.tap(f + 2, "UP")                          # 0 -> 999 again
    s.quit(f + 10)
    r = Run(a, "adv-big", "adv-big", s)
    r.sane("adv-big")
    R.ok(r.rows() == [("gba", 1000)], "1000 ROMs counted (%s)" % r.rows())
    items = r.items("gba")
    R.ok([d for d, p in items][:3] == ["Game 1", "Game 2", "Game 3"] and items[-1][0] == "Game 1000",
         "natural order over 1000 names")
    sels = [int(m.group(1)) for e, m in r.find(r"^screen=games sys=gba sel=(\d+) ")]
    R.ok(sels[:2] == [0, 999], "UP from the first of 1000 wraps to 999 (%s)" % sels[:3])
    R.ok(max(sels) == 999 and 999 in sels and sels.count(999) >= 2, "R clamps at 999")
    R.ok(len(r.runs) == 1 and r.runs[0]["argv"][2].endswith("/Game 1000.gba"),
         "launch from the clamped end: %s" % (r.runs[0]["argv"][2] if r.runs else None))
    R.ok(sels[-1] == 999 and 0 in sels[-5:], "L clamps at 0 then UP wraps (%s)" % sels[-4:])


def t_over(a):
    """4100 ROMs (more than L_MAX_GAMES): no crash, list truncated to 4096, end reachable."""
    root = fresh("adv-over")
    for i in range(4100):
        put(root, "rom/NES/g%04d.nes" % i, b"")
    s = Script().tap(2, "A").tap(6, "UP").tap(10, "DOWN").tap(14, "UP").tap(18, "A").quit(30)
    r = Run(a, "adv-over", "adv-over", s)
    r.sane("adv-over")
    e, m = r.first(r"^host: list sys=nes n=(\d+) truncated=(\d)")
    R.ok(m is not None and m.group(1) == "4096" and m.group(2) == "1", "list truncated to 4096 (%s)"
         % (e.text if e else None))
    R.ok(r.rows() == [("nes", 4100)], "SYSTEMS count shows all 4100 files (%s; the list holds 4096)"
         % r.rows())
    e, m = r.first(r"toast text=\"Too many games: only (\d+) shown\"")
    R.ok(m is not None and m.group(1) == "4096", "the screen says that some are not shown (%s)" % (e.text if e else None))
    R.ok(len(r.runs) == 1, "launch from the last listed entry works")


NAMES = [
    'Game "Quoted" Edition.gb',
    "It's a Trap!.gb",
    "$(touch pwned) `id` ; rm -rf x.gb",
    "  Leading spaces.gb",
    "%s%n%x%p format.gb",
    "(USA).gb",
    "L" * 200 + ".gb",
    "é" * 100 + ".gb",
    "emoji \U0001F438 frog.gb",
    "UPPER.GB",
    "noext",
    "dots...in...name.gb",
]


def t_names(a):
    """Odd file names: listed, launched with exact argv (no shell, no printf), markers intact."""
    root = fresh("adv-names")
    for n in NAMES:
        put(root, "rom/gb/" + n, b"rom")
    s = Script().tap(2, "A")
    f = 10
    for i in range(len(NAMES) - 1):          # "noext" is not a ROM
        s.tap(f, "A")
        s.tap(f + 4, "DOWN")
        f += 8
    s.quit(f + 10)
    r = Run(a, "adv-names", "adv-names", s)
    r.sane("adv-names")
    items = r.items("gb")
    files = sorted(os.path.basename(p) for d, p in items)
    want = sorted(n for n in NAMES if n != "noext")
    launched = sorted(os.path.basename(x["argv"][2]) for x in r.runs if len(x["argv"]) > 2)
    R.ok(launched == want, "all names with a gb extension listed and launched, 'noext' excluded (%d)"
         % len(launched))
    disp = dict((os.path.basename(p), d) for d, p in items)
    # host_log lines are cut at 480 bytes: the two longest names are not in
    # the item log; their display name is the key (no tags)
    for n in want:
        disp.setdefault(n, os.path.splitext(n)[0])
    R.ok(disp.get("(USA).gb") == "(USA)", "tag-only name falls back to the bare name (%r)" % disp.get("(USA).gb"))
    R.ok(len(r.runs) == len(want), "%d launches (got %d)" % (len(want), len(r.runs)))
    ok_argv = True
    for run in r.runs:
        av = run["argv"]
        rom = av[2][len("--rom="):] if len(av) > 2 else ""
        fn = os.path.basename(rom)
        key = os.path.splitext(fn)[0] if "." in fn[1:] else fn
        if not (run["argc"] == 6 and av[1] == "--system=gb" and os.path.exists(rom) and
                av[3] == "--key=" + key and av[4] == "--name=" + disp.get(fn, "?") and
                av[5].startswith("--batt=")):
            ok_argv = False
            print("    argv mismatch:", av)
    R.ok(ok_argv, "every argv: --rom is the real file, --key and --name exact (quotes, $(), %%, UTF-8)")
    R.ok(not os.path.exists(os.path.join(RUN.SD, "pwned")) and not os.path.exists("pwned"),
         "no shell expansion")
    keys = [m.group(1) for e, m in r.find(r'^launch sys=gb core=gambatte rom="(.*)"$')]
    R.ok(any('"Quoted"' in k for k in keys), "marker carries the raw name (an embedded quote is not escaped)")


def t_macos(a):
    """__MACOSX folders, '._' files and folders, .Trashes, System Volume Information: ignored."""
    root = fresh("adv-macos")
    put(root, "rom/__MACOSX/SNES/._a.smc", b"fork")
    put(root, "rom/SNES/__MACOSX/._a.smc", b"fork")
    put(root, "rom/SNES/__MACOSX/b.smc", b"fork")
    put(root, "rom/SNES/._a.smc", b"fork")
    put(root, "rom/SNES/a.smc", b"rom")
    put(root, "rom/SNES/art/._a.png", b"fork")
    put(root, "rom/SNES/art/a.png", png(100, 140))
    put(root, "rom/._SNES", b"fork")
    os.makedirs(os.path.join(root, "rom/.Trashes/SNES"))
    put(root, "rom/.Trashes/SNES/c.smc", b"rom")
    put(root, "rom/System Volume Information/IndexerVolumeGuid", b"x")
    put(root, "rom/._gb", b"fork")
    os.makedirs(os.path.join(root, "rom/._gba"))
    put(root, "rom/._gba/x.gba", b"rom")
    s = Script().tap(2, "A").quit(40)
    r = Run(a, "adv-macos", "adv-macos", s)
    r.sane("adv-macos")
    R.ok(r.rows() == [("snes", 1)], "only rom/SNES/a.smc counts (%s)" % r.rows())
    R.ok([os.path.relpath(p, RUN.SD) for d, p in r.items("snes")] == ["rom/SNES/a.smc"], "list = a.smc")
    R.ok(r.first(r'^screen=games sys=snes sel=0 key="a" art=loaded' + RUN.TITLE_END)[0] is not None,
         "art/a.png loads; art/._a.png ignored")


def t_mixed(a):
    """Mixed-case roots (ROMS, Rom) and folders (GAME BOY COLOUR, Super-Nintendo, mega_drive)."""
    root = fresh("adv-mixed")
    put(root, "ROMS/Gameboy Advance/x.gba", b"r")
    put(root, "Rom/SNES/y.sfc", b"r")
    put(root, "Rom/Super-Nintendo/z.smc", b"r")
    put(root, "ROMS/GAME BOY COLOUR/c.gbc", b"r")
    put(root, "ROMS/mega_drive/m.md", b"r")
    put(root, "Rom/Sega Genesis/g.gen", b"r")
    put(root, "Rom/nes/n.NES", b"r")
    put(root, "Rom/gameboy/a.gb", b"r")
    put(root, "rOmS/sfc/w.sfc", b"r")
    put(root, "rom.txt", b"not a folder")
    s = Script().quit(10)
    r = Run(a, "adv-mixed", "adv-mixed", s)
    r.sane("adv-mixed")
    R.ok(r.rows() == [("gb", 1), ("gbc", 1), ("gba", 1), ("nes", 1), ("snes", 3), ("genesis", 2)],
         "every root/alias spelling found (%s)" % r.rows())


def t_empty(a):
    """Empty system folders and folders with only litter give no row."""
    root = fresh("adv-empty")
    os.makedirs(os.path.join(root, "rom/SNES"))
    put(root, "rom/NES/._x.nes", b"fork")
    os.makedirs(os.path.join(root, "rom/NES/art"))
    put(root, "rom/Gameboy/one.gb", b"r")
    os.makedirs(os.path.join(root, "bench/bin"))
    put(root, "bench/README.txt", b"x")
    s = Script().quit(10)
    r = Run(a, "adv-empty", "adv-empty", s)
    r.sane("adv-empty")
    R.ok(r.rows() == [("gb", 1)], "only Game Boy listed, no Benchmark row without *.fbench (%s)" % r.rows())


ART = [
    ("a-empty", ".png", b"", "missing"),
    ("b-trunc", ".jpg", None, None),       # filled below: half of a JPEG
    ("c-dir", ".png", "DIR", "missing"),
    ("d-wide", ".png", None, "missing"),   # 4097x8
    ("e-thin", ".png", None, "loaded"),    # 1x1000
    ("f-16bit", ".png", None, "loaded"),
    ("g-la", ".png", None, "loaded"),
    ("h-gif", ".png", None, "missing"),
    ("i-huge", ".png", None, "missing"),   # > 4 MiB
    ("j-bomb", ".png", None, "missing"),   # 2048x1024 RGBA zeros: 8 MiB decoded, over the largest block
    ("k-over", ".png", None, "missing"),   # 2049x1024
    ("l-cmyk", ".jpg", None, None),
    ("m-bmp", ".jpg", None, "missing"),
    ("n-rgba", ".png", None, "loaded"),    # 1448x1024 RGBA zeros: about the most that fits (frog_image.c)
]


def t_art(a):
    """Hostile box art: every decode returns, failures show the placeholder, no leak, peak heap bounded."""
    import io
    root = fresh("adv-art")
    data = {}
    full = jpg(300, 400)
    data["b-trunc"] = full[:len(full) // 2]
    data["d-wide"] = png(4097, 8)
    data["e-thin"] = png(1, 1000)
    b = io.BytesIO()
    Image.new("I;16", (64, 64), 30000).save(b, "PNG")
    data["f-16bit"] = b.getvalue()
    data["g-la"] = png(80, 80, "LA", (128, 100))
    b = io.BytesIO()
    Image.new("RGB", (40, 40), (1, 2, 3)).save(b, "GIF")
    data["h-gif"] = b.getvalue()
    data["i-huge"] = b"\x89PNG\r\n\x1a\n" + random.Random(1).randbytes(4 * 1024 * 1024 + 10)
    data["j-bomb"] = png(2048, 1024, "RGBA", (0, 0, 0, 0))
    data["n-rgba"] = png(1448, 1024, "RGBA", (0, 0, 0, 0))
    data["k-over"] = png(2049, 1024)
    b = io.BytesIO()
    Image.new("CMYK", (50, 50), (0, 100, 0, 0)).save(b, "JPEG")
    data["l-cmyk"] = b.getvalue()
    b = io.BytesIO()
    Image.new("RGB", (40, 40)).save(b, "BMP")
    data["m-bmp"] = b.getvalue()
    for key, ext, d, _ in ART:
        put(root, "rom/gba/%s.gba" % key, b"r")
        if d == "DIR":
            os.makedirs(os.path.join(root, "rom/gba/art", key + ext))
        else:
            put(root, "rom/gba/art/%s%s" % (key, ext), d if d is not None else data[key])
    s = Script().tap(2, "A")
    f = 30
    for i in range(len(ART)):
        s.shot(f - 2, "art-" + ART[i][0])
        s.tap(f, "DOWN")
        f += 30
    s.quit(f)
    r = Run(a, "adv-art", "adv-art", s, timeout=900)
    r.sane("adv-art")
    for i, (key, ext, d, want) in enumerate(ART):
        txt = r.screen_at(30 + 30 * i - 2) or ""
        e, m = r.first(r"^host: art decode idx=%d sel=\d+ r=(-?\d+) " % i)
        rc = m.group(1) if m else None
        if want:
            R.ok(('key="%s" art=%s' % (key, want)) in txt, "%s: art=%s (%s, decode r=%s)" % (key, want, txt, rc))
        else:
            R.ok(re.search(r" art=(loaded|missing)" + RUN.TITLE_END, txt), "%s: decode returned (%s, r=%s)" % (key, txt, rc))
    q = r.quit_line()
    a.note("adv-art (%s): decode_peak=%s bytes, decode allocs=%s" % (a.mode, q.get("decode_peak"), q.get("decode_allocs")))
    R.ok(int(q.get("decode_peak", "0")) < 32 * 1024 * 1024, "decode peak transient heap < 32 MiB (%s)"
         % q.get("decode_peak"))
    R.ok(q.get("live_drift_max") == "0", "heap back to the arena after every decode (drift %s)" % q.get("live_drift_max"))
    us = [(int(m.group(2)), m.group(3)) for e, m in r.find(r"^host: art decode idx=(\d+) sel=\d+ r=-?\d+ us=(\d+) .*path=(.*)$")]
    if us:
        mx = max(us)
        a.note("adv-art (%s): slowest decode %.1f ms (%s)" % (a.mode, mx[0] / 1e3, os.path.basename(mx[1])))


UI_SLOTS = 7


def uidat_payload(last, per):
    p = bytearray(8 + UI_SLOTS * 132)
    struct.pack_into("<II", p, 0, 0x31495546, last & 0xffffffff)
    for i, (idx, key) in per.items():
        struct.pack_into("<I", p, 8 + i * 132, idx & 0xffffffff)
        kb = key.encode()[:127]
        p[8 + i * 132 + 4:8 + i * 132 + 4 + len(kb)] = kb
    return bytes(p)


def uidat_file(payload, seq=1):
    return abcheck.build_container(1024, a=(seq, payload), ident={"kind": 3, "core": "launcher", "name": "ui"})


def t_uidat(a):
    """Crafted ui.dat: garbage, truncated, wrong magic, huge indexes, seq near wrap."""
    cases = [
        ("garbage", random.Random(2).randbytes(4096), "gb", 0),
        ("truncated", uidat_file(uidat_payload(4, {4: (2, "moonbase_m7test")}))[:700], "gb", 0),
        ("short", uidat_file(b"FUI1\x04\x00\x00\x00"), "gb", 0),
        ("ok-key", uidat_file(uidat_payload(4, {4: (0, "moonbase_m7test")})), "snes", 2),
        ("idx-big", uidat_file(uidat_payload(0, {0: (5000, "")})), "gb", 1),
        ("idx-2g", uidat_file(uidat_payload(0, {0: (0x80000000, "")})), "gb", 1),
        ("idx-neg1", uidat_file(uidat_payload(0, {0: (0xffffffff, "")})), "gb", 1),
        ("last-bad", uidat_file(uidat_payload(99, {})), "gb", 0),
    ]
    for name, blob, want_sys, want_sel in cases:
        root = fresh("adv-ui-" + name, base="all6")
        put(root, "system/ui/ui.dat", blob)
        s = Script().tap(4, "A").tap(10, "B").quit(20)
        r = Run(a, "adv-ui-" + name, "adv-ui-" + name, s)
        R.ok(r.rc == 0, "ui.dat %s: launcher survives (rc=%s)" % (name, r.rc))
        e, m = r.first(r"^screen=systems sel=(\S+)$")
        R.ok(m is not None and m.group(1) == want_sys, "ui.dat %s: starts on %s (%s)" % (name, want_sys, e.text if e else None))
        e, m = r.first(r"^screen=games sys=\S+ sel=(-?\d+) ")
        R.ok(m is not None and int(m.group(1)) == want_sel,
             "ui.dat %s: list opens on index %d (%s)" % (name, want_sel, e.text if e else r.output[-300:]))
    # seq wrap: the newest half has seq 2^64-1; a launch must write a half the loader prefers
    root = fresh("adv-ui-seqwrap", base="all6")
    pay_old = uidat_payload(1, {1: (1, "ucity")})
    pay_new = uidat_payload(4, {4: (1, "kannagi_mode7")})
    blob = bytearray(abcheck.build_container(1024, a=(0xfffffffffffffffe, pay_old), b=(0xffffffffffffffff, pay_new),
                                             ident={"kind": 3, "core": "launcher", "name": "ui"}))
    put(root, "system/ui/ui.dat", bytes(blob))
    s = Script().tap(4, "A").tap(10, "DOWN").tap(14, "A").quit(30)    # snes: sel 1 -> 2, launch
    r = Run(a, "adv-ui-seqwrap", "adv-ui-seqwrap", s)
    e, m = r.first(r"^screen=systems sel=(\S+)$")
    R.ok(m is not None and m.group(1) == "snes", "seq 2^64-1 half is the newest (starts on snes)")
    s = Script().tap(4, "A").quit(20)
    r = Run(a, "adv-ui-seqwrap2", "adv-ui-seqwrap", s, work=os.path.join(RUN.FX, "work", "%s-adv-ui-seqwrap" % a.mode),
            fresh=False)
    R.ok(r.first(r'^screen=games sys=snes sel=2 key="moonbase_m7test"')[0] is not None,
         "after a write past the seq wrap the newer half is read (%s)" % r.screen_at(19))


def t_tmp(a):
    """/tmp/frog2000 with a symlink into the SD, nested folders and odd entries: emptied, SD untouched."""
    root = fresh("adv-tmp", base="one")
    s = Script().tap(2, "A").tap(10, "A").quit(30)
    # prepare TMP after Run() recreated it: use a pre-run hook via env-less trick: run twice
    r = Run(a, "adv-tmp-0", "adv-tmp", Script().quit(2))
    tmp = RUN.TMPROM
    os.symlink(os.path.join(RUN.SD, "rom"), os.path.join(tmp, "lynx-to-sd-rom"))
    os.symlink(os.path.join(RUN.SD, "rom", "gb"), os.path.join(tmp, "core-lynx"))
    # rm_tree() in games.c goes nine folders deep and no further (each level
    # needs stack); the player and the cores write files and one folder
    deep = tmp
    for i in range(8):
        deep = os.path.join(deep, "d%d" % i)
    os.makedirs(deep)
    put(deep, "f.bin", b"x")
    os.mkfifo(os.path.join(tmp, "fifo"))
    put(tmp, "rom.sfc", b"x")
    # Run() resets TMP: emulate the launch by running with fresh=False and no TMP reset
    keep = RUN.Run.__init__

    def init_keep_tmp(self, *aa, **kw):
        real_rmtree = shutil.rmtree

        def guarded(p, *x, **y):
            if os.path.abspath(p) == os.path.abspath(RUN.TMP):
                return None
            return real_rmtree(p, *x, **y)
        real_makedirs = os.makedirs

        def mk(p, *x, **y):
            if os.path.abspath(p) == os.path.abspath(RUN.TMPROM):
                return None
            return real_makedirs(p, *x, **y)
        shutil.rmtree, os.makedirs = guarded, mk
        try:
            keep(self, *aa, **kw)
        finally:
            shutil.rmtree, os.makedirs = real_rmtree, real_makedirs
    RUN.Run.__init__ = init_keep_tmp
    try:
        r = Run(a, "adv-tmp", "adv-tmp", s, work=os.path.join(RUN.FX, "work", "%s-adv-tmp-0" % a.mode), fresh=False)
    finally:
        RUN.Run.__init__ = keep
    r.sane("adv-tmp")
    R.ok(os.path.exists(os.path.join(RUN.SD, "rom/gb/Tobu Tobu Girl.gb")), "the SD ROM behind the symlinks survives")
    left = []
    for dp, dn, fn in os.walk(tmp):
        left += [os.path.join(dp, x) for x in dn + fn]
    R.ok(len(r.runs) == 1 and r.runs[0]["tmp"] == "", "the player found /tmp/frog2000 empty (%r)"
         % (r.runs[0]["tmp"] if r.runs else None))
    a.note("adv-tmp (%s): left after emptying: %s" % (a.mode, [os.path.relpath(x, tmp) for x in left][:3]))


def t_uifile(a):
    """/system/ui is a regular file: the ui.dat write fails, the game still launches."""
    root = fresh("adv-uifile", base="one")
    put(root, "system/ui", b"not a folder")
    s = Script().tap(2, "A").tap(10, "A").quit(30)
    r = Run(a, "adv-uifile", "adv-uifile", s)
    r.sane("adv-uifile")
    R.ok(len(r.runs) == 1, "launch proceeds")
    R.ok(r.first(r"^ui\.dat write failed err=-\d+$")[0] is not None, "marker: ui.dat write failed")


def t_heldx(a):
    """Buttons held across screen changes and at power-on."""
    s = Script().pad(0, "A").pad(40, "none")     # A held at power-on: nothing opens
    s.pad(50, "A").pad(120, "none")              # A held: opens the list once, no launch
    s.pad(130, "B").pad(200, "none")             # B held: back once; nothing on SYSTEMS
    s.pad(210, "A").pad(212, "A+B").pad(260, "none")   # A then B while A held: back
    s.quit(280)
    r = Run(a, "adv-heldx", "nav", s)
    r.sane("adv-heldx")
    scr = [(e.frame, e.text.split()[0]) for e, m in r.find(r"^screen=")]
    R.ok(not [x for x in scr if x[0] < 50 and x[1] != "screen=systems"], "A held at power-on opens nothing")
    R.ok(len(r.runs) == 0, "no launch from a held A")
    opens = [x for x in scr if x[1] == "screen=games"]
    R.ok(opens and opens[0][0] == 50, "A opens the list on its down edge (%s)" % opens[:2])


def t_cycles(a):
    """50 mixed launches (art list, moves, crashes, 127): fds and heap constant."""
    root = fresh("adv-cyc", base="art")
    put(root, "rom/gb/exit2.gb", b"r")
    put(root, "rom/gb/segv.gb", b"r")
    put(root, "rom/gb/kill9.gb", b"r")
    os.unlink(os.path.join(root, "system/cores/frog2000-snes9x2005"))   # snes launches -> 127
    s = Script().stat(1, "start")
    s.tap(2, "DOWN").tap(4, "A")          # snes list (rows: gb snes)
    f = 10
    for i in range(25):
        s.tap(f, "DOWN")
        s.tap(f + 14, "A")                # missing player: 127
        f += 30
    s.tap(f, "B").tap(f + 4, "UP").tap(f + 8, "A")
    f += 12
    for i in range(25):
        s.tap(f, "DOWN")
        s.tap(f + 4, "A")
        f += 140
    s.stat(f, "end")
    s.quit(f + 2)
    r = Run(a, "adv-cyc", "adv-cyc", s, max_frames=100000, timeout=1200)
    r.sane("adv-cyc")
    cyc = [r.kv(e.text) for e, m in r.find(r"^host: cycle n=\d+ ")]
    R.ok(len(cyc) == 50, "50 cycles (%d)" % len(cyc))
    R.ok(len({c["fds"] for c in cyc}) == 1 and len({c["heap_live"] for c in cyc}) == 1,
         "fds %s and heap %s constant" % (sorted({c["fds"] for c in cyc}), sorted({c["heap_live"] for c in cyc})))
    q = r.quit_line()
    R.ok(q.get("live_drift_max") == "0" and q.get("outside_big") == "0",
         "no heap drift, no large allocation after start (%s, %s)" % (q.get("live_drift_max"), q.get("outside_big")))
    toasts = [m.group(1) for e, m in r.find(r'^toast text="([^"]*)"$')]
    R.ok(toasts.count("Emulator missing") == 25, "25 x Emulator missing (%d)" % toasts.count("Emulator missing"))


def t_idle(a):
    """Game list and Benchmark list at rest (art loaded, short names): nothing is presented."""
    s = Script()
    s.taps(2, "DOWN", 4)                      # mixed: SNES row
    s.tap(12, "A").tap(16, "DOWN")            # Star Fog (art), short name
    s.stat(120, "g0").stat(300, "g1")
    s.press(302, "B").tap(306, "UP").tap(310, "UP").tap(314, "A").tap(318, "DOWN")   # bench: homebrew
    s.stat(400, "b0").stat(600, "b1").quit(602)
    r = Run(a, "adv-idle", "mixed", s)
    r.sane("adv-idle")
    g0, g1, b0, b1 = r.stat("g0"), r.stat("g1"), r.stat("b0"), r.stat("b1")
    R.ok(g0 and g0["presents"] == g1["presents"], "game list at rest: no presents for 3 s (%s -> %s)"
         % (g0.get("presents"), g1.get("presents")))
    R.ok(b0 and b0["presents"] == b1["presents"], "Benchmark list at rest: no presents for 3 s (%s -> %s)"
         % (b0.get("presents"), b1.get("presents")))


TESTS = [("idle", t_idle), ("big", t_big), ("over", t_over), ("names", t_names), ("macos", t_macos), ("mixed", t_mixed),
         ("empty", t_empty), ("art", t_art), ("uidat", t_uidat), ("tmp", t_tmp), ("uifile", t_uifile),
         ("heldx", t_heldx), ("cycles", t_cycles)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["host", "mips"], default="host")
    ap.add_argument("--launcher")
    ap.add_argument("tests", nargs="*")
    o = ap.parse_args()
    a = args_for(o.mode)
    if o.launcher:
        a.launcher = o.launcher
    if not os.path.isdir(os.path.join(TREES, "all6")):
        subprocess.run([sys.executable, os.path.join(HERE, "mkfixtures.py"), TREES, RUN.STANDIN], check=True,
                       stdout=subprocess.DEVNULL)
    for name, fn in TESTS:
        if o.tests and not any(name.startswith(x) for x in o.tests):
            continue
        R.test = name
        print("test %s (%s): %s" % (name, o.mode, fn.__doc__.strip().splitlines()[0]))
        n0, f0 = R.checks, len(R.fails)
        try:
            fn(a)
        except Exception as ex:  # noqa: BLE001
            import traceback
            traceback.print_exc()
            R.ok(False, "exception %r" % ex)
        print("test %s: %s (%d checks)" % (name, "PASS" if len(R.fails) == f0 else "FAIL", R.checks - n0))
    print("verify_adv.py: %s mode=%s checks=%d failures=%d" % ("PASS" if not R.fails else "FAIL", o.mode,
                                                                R.checks, len(R.fails)))
    for f in R.fails:
        print("  failed: " + f)
    sys.exit(0 if not R.fails else 1)


if __name__ == "__main__":
    main()

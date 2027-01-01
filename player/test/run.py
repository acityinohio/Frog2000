#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""player/test/run.py: qemu-user scenario tests of the player.

Runs $OUT/player/qemu/frog2000-<core> (the MIPS FROG_HOST build, see
player/build.sh) under qemu-mipsel -cpu 24Kc on the bundled ROMs and checks
the frame log, the markers, the PPM frames and the files on the fixture SD
($OUT/player/fx/sd, compiled into that build as FROG_SD).

    run.py [--core CORE]... [--test TEST]... [--player PATH] [--results DIR] [--quiet]

Tests (all by default): geometry roms pause input resume state preview slots previewslow sram workram import
battery pausebatt autosave battedge badgepaths skip exits zip bench
gepath pace benchstate live tone sega8 pad6 refused.  Exit status 0 when every check
passes, 77 when there was nothing but skipped tests; a SKIP line says what is
missing and how to get it.
Results and artefacts: $OUT/player/test/results/<core>/<test>/.
Needs test/tools (host helper) and, for "bench", a headless frogbench linked
against the same core archive (both built by test/gates.sh); for "benchstate"
the benchmark programs (tools/build-card.sh --dev --no-fetch bench).
"""
import array
import os
import re
import shutil
import subprocess
import sys
import threading
import time
import zipfile
import zlib

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCR = FROG2000 + "/build"
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or SCR + "/out"
QEMU = os.environ.get("FROG2000_QEMU_USER", SCR + "/in/qemu-user/inst/bin/qemu-mipsel")
ROMS = os.environ.get("FROG2000_ROMS", SCR + "/roms")
GBAT = os.environ.get("FROG2000_GBA_TESTS", SCR + "/ext/gba-tests")
HERE = os.path.dirname(os.path.abspath(__file__))
PD = OUT + "/player"
FX = PD + "/fx"
SD = FX + "/sd"
TMPD = FX + "/tmp"
TOOLS = PD + "/test/tools"
PCE = PD + "/test/pce"          # cartridges, see pce_carts()
RES = PD + "/test/results"

SYS_ID = {"gb": 0, "gbc": 1, "gba": 2, "nes": 3, "snes": 4, "genesis": 5, "sms": 6, "gg": 7, "pce": 8}
# libretro joypad ids -> bits of the frame log's core=/read= masks
J = {"B": 0, "Y": 1, "SELECT": 2, "START": 3, "UP": 4, "DOWN": 5, "LEFT": 6,
     "RIGHT": 7, "A": 8, "X": 9, "L": 10, "R": 11}
JB = {k: 1 << v for k, v in J.items()}
LEVEL = {"OK": 1, "LOW": 2, "CRITICAL": 3, "CUTOFF": 4}
BLACK = (0, 0, 0)

CORES = {
    "gambatte": dict(sys="gb", rom=ROMS + "/gb/tobu.gb", pad=(192, 144, 16, 0),
                     sram=("gb", ROMS + "/gb/tobu.gb"), select=True),
    "quicknes": dict(sys="nes", rom=ROMS + "/nes/thwaite.nes", pad=None, sram=None,
                     select=True),
    "genesis": dict(sys="genesis", rom=ROMS + "/genesis/sgdk_cube3d.bin", pad=None,
                    sram=None, select=False),
    "snes": dict(sys="snes", rom=ROMS + "/snes/gothicvania.sfc", pad=None,
                       sram=None, select=True),
    "gpsp_multicore": dict(sys="gba", rom=ROMS + "/gba/voxelburg_jam.gba",
                           pad=(240, 180, 0, 10), sram=("gba", GBAT + "/save/sram.gba"),
                           select=True),
    # (made here: hardly any free program for this console has a home we can fetch it from)
    "pce_fast": dict(sys="pce", rom=PCE + "/steady.pce", pad=None,
                     sram=("pce", PCE + "/battery-2k.pce"), select=True),
}

QUIET = False
PLAYER_OVERRIDE = None


def log(msg):
    if not QUIET:
        print(msg, flush=True)


class Check:
    def __init__(self):
        self.items = []

    def ok(self, cond, what, detail=""):
        self.items.append((bool(cond), what, detail))
        return bool(cond)

    def info(self, cond, what, detail=""):
        """Reported, never a failure (a known core limitation)."""
        self.items.append((None if cond else "info", what, detail))

    def skip(self, what, how):
        """The test cannot run here: what is missing, how to get it."""
        self.items.append(("skip", what, how))


# ---------------------------------------------------------------- images
def ppm_read(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(maxsplit=4)
    assert parts[0] == b"P6"
    w, h = int(parts[1]), int(parts[2])
    pix = parts[4] if len(parts) > 4 else b""
    pix = data[len(data) - w * h * 3:]
    return w, h, [tuple(pix[i:i + 3]) for i in range(0, w * h * 3, 3)]


def ppm_write(path, w, h, px):
    with open(path, "wb") as f:
        f.write(b"P6\n%d %d\n255\n" % (w, h))
        f.write(bytes(c for p in px for c in p))


def pad_image(src, pad):
    w, h, px = src
    if not pad:
        return src
    pw, ph, ox, oy = pad
    out = [BLACK] * (pw * ph)
    for y in range(h):
        out[(oy + y) * pw + ox:(oy + y) * pw + ox + w] = px[y * w:(y + 1) * w]
    return pw, ph, out


def stretch(src, dw=320, dh=240):
    """The soft GE's (and the device GE's full-surface) nearest stretch."""
    w, h, px = src
    xs = [x * w // dw for x in range(dw)]
    out = []
    for y in range(dh):
        row = (y * h // dh) * w
        out.extend(px[row + sx] for sx in xs)
    return dw, dh, out


def area(src, dw=128, dh=96):
    """The mean of every output pixel's area of an RGB565 picture, rounded to
    the nearest (statepic.h), without the player's code."""
    w, h, px = src

    def cuts(n, d):     # output i covers [i*n, (i+1)*n) in 1/d source pixels
        out = []
        for i in range(d):
            a, e, c = i * n, (i + 1) * n, []
            while a < e:
                b = min(e, (a // d + 1) * d)
                c.append((a // d, b - a))
                a = b
            out.append(c)
        return out
    cx, cy, out = cuts(w, dw), cuts(h, dh), []
    rows = [[[sum((px[y * w + x][k] >> (2 if k == 1 else 3)) * n for x, n in c) for k in range(3)]
             for c in cx] for y in range(h)]
    for c in cy:
        for x in range(dw):
            v = [(2 * sum(rows[y][x][k] * n for y, n in c) + w * h) // (2 * w * h) for k in range(3)]
            out.append(((v[0] << 3) | (v[0] >> 2), (v[1] << 2) | (v[1] >> 4), (v[2] << 3) | (v[2] >> 2)))
    return dw, dh, out


def diff_count(a, b, region=None):
    w = a[0]
    n = 0
    for i, (p, q) in enumerate(zip(a[2], b[2])):
        if p != q and (region is None or region(i % w, i // w)):
            n += 1
    return n


def overlay(base, img, x0, y0, sx0=0):
    w, h, px = base
    iw, ih, ipx = img
    out = list(px)
    for y in range(ih):
        for x in range(sx0, iw):
            out[(y0 + y) * w + x0 + x] = ipx[y * iw + x]
    return w, h, out


def c565(r, g, b):
    """lib/include/frog_draw.h FROG_RGB565, as the PPM writer expands it."""
    r5, g6, b5 = r >> 3, g >> 2, b >> 3
    return ((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2))


# frog_draw.h palette, written out independently of the C code
C_HEADER = c565(0x1c, 0x24, 0x34)
C_PANEL = c565(0x20, 0x28, 0x38)
C_BG = c565(0x10, 0x14, 0x1c)
C_SEL = c565(0x3a, 0x7b, 0x4c)
C_TEXT = c565(0xf0, 0xf0, 0xf0)
C_DIM = c565(0x90, 0x98, 0xa8)
C_DISABLED = c565(0x60, 0x66, 0x70)
C_WARN = c565(0xf0, 0x40, 0x30)


def px_at(img, x, y):
    return img[2][y * img[0] + x]


def colours_in(img, x0, y0, x1, y1):
    """Set of colours in the box x0..x1-1, y0..y1-1."""
    return {px_at(img, x, y) for y in range(y0, y1) for x in range(x0, x1)}


# The pause panel (pausemenu.h), written out independently of the C code.
PX0, PY0, PW, PH = 6, 44, 308, 153           # panel x 6-313, y 44-196
ROW_Y, ROW_H = 72, 32                        # rows y 72-103, 104-135, 136-167
ROW_X0, ROW_X1 = 10, 167                     # the bar of the selected row
ICON_X, TEXT_X = 14, 44                      # 24x24 icon, 12x24 label
PIC_X, PIC_Y, PIC_W, PIC_H = 177, 72, 128, 96  # the preview, its frame 1 px outside
SLOT_X = 217                                 # "Slot 2" in 8x16, y 49-64
HINT_Y = 175                                 # 8x16 hint and caption y 175-190
# "A Confirm  B Back" as the launcher footer draws "A Play  B Back": 16x16
# round badges at x 18 and 108, labels from x 38 and 128, x 18-159 in all
# (142 px centred under the rows).
HINT_X0, HINT_X1, BADGE_X = 18, 159, (18, 108)
SAVE_BIT, LOAD_BIT, QUIT_BIT = 1, 2, 4
# Icon colours (pausemenu.c icon_pal), one that each enabled icon must show.
ICON_COLOURS = [
    {"blue disk body": c565(0x38, 0x60, 0xd0), "green arrow": c565(0x38, 0xa8, 0x48)},
    {"blue disk body": c565(0x38, 0x60, 0xd0), "green arrow": c565(0x38, 0xa8, 0x48)},
    {"wooden door": c565(0xb8, 0x78, 0x38), "red arrow": c565(0xd8, 0x30, 0x50)},
]


def in_panel(x, y):
    return PX0 <= x < PX0 + PW and PY0 <= y < PY0 + PH


def mask_of(load, save=True):
    return QUIT_BIT | (LOAD_BIT if load else 0) | (SAVE_BIT if save else 0)


def pause_geometry(ck, label, got, game, sel_row, enabled):
    """docs/design.md 6.5 numbers checked on the screen itself (not through
    pausemenu.c): the panel x 6-313, y 44-196 in FROG_C_PANEL with a 1 px
    FROG_C_DIM outline, "Paused" in 8x16 at (14,49), the battery icon at
    (286,52), "Slot n" in 8x16 at (217,49) between two 5x9 triangles (on
    Quit Game FROG_C_DIM without them), three 32 px rows from y 72, each with a 24x24 icon at x 14
    (colourful when the row can be chosen, grey when not) and its label at
    x 44, the selected row on a FROG_C_SEL bar x 10-167, rows that cannot
    be chosen in FROG_C_DISABLED, the preview's 1 px FROG_C_DIM frame around
    x 177-304, y 72-167, the hint "A Confirm  B Back" at y 175 in the
    launcher's footer style (round FROG_C_DIM badges with the letter cut out
    at x 18 and 108, FROG_C_DIM labels, x 18-159 centred under the rows,
    nothing in FROG_C_TEXT); outside the panel the last game frame dimmed to
    50%.  What the preview shows is preview_check()'s."""
    x1, y1 = PX0 + PW - 1, PY0 + PH - 1
    edge = [(x, PY0) for x in range(PX0, x1 + 1)] + [(x, y1) for x in range(PX0, x1 + 1)] + \
        [(PX0, y) for y in range(PY0, y1 + 1)] + [(x1, y) for y in range(PY0, y1 + 1)]
    ck.ok(all(px_at(got, x, y) == C_DIM for x, y in edge),
          "%s: 1 px outline at x %d/%d, y %d/%d" % (label, PX0, x1, PY0, y1))
    ck.ok(colours_in(got, PX0 + 1, PY0 + 1, x1, PY0 + 5) == {C_PANEL} and
          colours_in(got, PX0 + 1, PIC_Y + PIC_H + 1, x1, HINT_Y) == {C_PANEL} and
          colours_in(got, PX0 + 1, ROW_Y + 3 * ROW_H, PIC_X - 1, HINT_Y) == {C_PANEL} and
          colours_in(got, PX0 + 1, HINT_Y + 16, x1, y1) == {C_PANEL},
          "%s: panel fill above the title, between the rows and the hint, below the hint"
          % label)
    fx0, fy0, fx1, fy1 = PIC_X - 1, PIC_Y - 1, PIC_X + PIC_W, PIC_Y + PIC_H
    ck.ok(colours_in(got, fx0, fy0, fx1 + 1, fy0 + 1) == {C_DIM} and
          colours_in(got, fx0, fy1, fx1 + 1, fy1 + 1) == {C_DIM} and
          colours_in(got, fx0, fy0, fx0 + 1, fy1 + 1) == {C_DIM} and
          colours_in(got, fx1, fy0, fx1 + 1, fy1 + 1) == {C_DIM} and
          colours_in(got, ROW_X1 + 1, ROW_Y, fx0, fy1) == {C_PANEL} and
          colours_in(got, fx1 + 1, ROW_Y, x1, fy1) == {C_PANEL},
          "%s: the preview's 1 px frame at x %d/%d, y %d/%d" % (label, fx0, fx1, fy0, fy1))
    title = colours_in(got, PX0 + 8, PY0 + 5, PX0 + 8 + 48, PY0 + 21)
    ck.ok(C_TEXT in title and title <= {C_TEXT, C_PANEL},
          "%s: title text at the panel's top left (8x16 at %d,%d)" % (label, PX0 + 8, PY0 + 5))
    bx = PX0 + PW - 8 - 20
    icon = colours_in(got, bx, PY0 + 8, bx + 20, PY0 + 18)
    ck.ok(len(icon - {C_PANEL}) >= 1 and colours_in(got, bx - 8, PY0 + 8, bx, PY0 + 18) ==
          {C_PANEL}, "%s: battery icon at the panel's top right (%d,%d 20x10)" % (
              label, bx, PY0 + 8), icon)
    quit = sel_row == 2
    slot = colours_in(got, SLOT_X, PY0 + 5, SLOT_X + 48, PY0 + 21)
    tri = [[sum(px_at(got, x0 + i, y) == C_TEXT for y in range(PY0 + 5, PY0 + 21)) for i in range(5)]
           for x0 in (SLOT_X - 13, SLOT_X + 56)]
    ck.ok(slot == {C_PANEL, C_DIM if quit else C_TEXT} and
          tri == ([[0] * 5] * 2 if quit else [[1, 3, 5, 7, 9], [9, 7, 5, 3, 1]]) and
          colours_in(got, PX0 + 70, PY0 + 5, SLOT_X - 13, PY0 + 21) == {C_PANEL} and
          colours_in(got, SLOT_X + 61, PY0 + 5, bx, PY0 + 21) == {C_PANEL},
          "%s: the slot over the preview%s" % (label, "" if quit else " between its triangles"), tri)
    names = ("Save State", "Load State", "Quit Game")
    for row in range(3):
        y0 = ROW_Y + ROW_H * row
        on = row == 2 or bool(enabled & (1 << row))
        bg = C_SEL if row == sel_row else C_PANEL
        box = colours_in(got, PX0 + 1, y0, PIC_X - 1, y0 + ROW_H)
        if row == sel_row:
            ck.ok(on and px_at(got, ROW_X0, y0) == C_SEL and
                  px_at(got, ROW_X1, y0 + ROW_H - 1) == C_SEL and C_TEXT in box and
                  px_at(got, ROW_X0 - 1, y0) == C_PANEL,
                  "%s: row %d (%s) selected (FROG_C_SEL bar %d..%d x %d..%d)" % (
                      label, row, names[row], ROW_X0, ROW_X1, y0, y0 + ROW_H - 1), box)
        else:
            ck.ok(C_SEL not in box, "%s: row %d (%s) not selected" % (label, row, names[row]))
        text = colours_in(got, TEXT_X, y0 + 4, TEXT_X + 120, y0 + 28)
        if on:
            ck.ok(C_TEXT in text and C_DISABLED not in text,
                  "%s: row %d (%s) label in FROG_C_TEXT" % (label, row, names[row]), text)
        else:
            ck.ok(C_DISABLED in text and C_TEXT not in text,
                  "%s: row %d (%s) greyed (FROG_C_DISABLED label)" % (label, row, names[row]),
                  text)
        # The icon: 24x24 at (14, row+4); nothing of it left of x 14 or
        # right of x 37 (the label starts at 44).
        ipx = [px_at(got, x, y) for y in range(y0 + 4, y0 + 28) for x in range(ICON_X, ICON_X + 24)]
        drawn = [p for p in ipx if p != bg]
        ck.ok(len(drawn) >= 200 and colours_in(got, ICON_X - 4, y0 + 4, ICON_X, y0 + 28) == {bg}
              and colours_in(got, ICON_X + 24, y0 + 4, TEXT_X, y0 + 28) == {bg},
              "%s: row %d (%s) 24x24 icon at (%d,%d)" % (label, row, names[row], ICON_X, y0 + 4),
              len(drawn))
        grey = all(abs(p[0] - p[2]) <= 16 and abs(p[1] - p[2]) <= 16 for p in drawn)
        if on:
            miss = [n for n, c in ICON_COLOURS[row].items() if c not in drawn]
            ck.ok(not miss and not grey, "%s: row %d icon in colour (%s)" % (
                label, row, ", ".join(ICON_COLOURS[row])), miss)
        else:
            ck.ok(grey and drawn, "%s: row %d icon greyed (no colour)" % (label, row))
    hint = colours_in(got, HINT_X0, HINT_Y, HINT_X1 + 1, HINT_Y + 16)
    ck.ok(hint == {C_DIM, C_PANEL} and
          colours_in(got, PX0 + 1, HINT_Y, HINT_X0, HINT_Y + 16) == {C_PANEL} and
          colours_in(got, HINT_X1 + 1, HINT_Y, PIC_X - 1, HINT_Y + 16) == {C_PANEL} and
          HINT_X0 - ROW_X0 == ROW_X1 - HINT_X1,
          "%s: hint line at y %d, x %d-%d centred, FROG_C_DIM only" % (
              label, HINT_Y, HINT_X0, HINT_X1), hint)
    badges = []
    for bx in BADGE_X:
        ring = [(bx, HINT_Y + 7), (bx + 15, HINT_Y + 8), (bx + 7, HINT_Y), (bx + 8, HINT_Y + 15)]
        corners = [(bx, HINT_Y), (bx + 15, HINT_Y), (bx, HINT_Y + 15), (bx + 15, HINT_Y + 15)]
        cut = sum(1 for y in range(HINT_Y + 2, HINT_Y + 14) for x in range(bx + 4, bx + 12)
                  if px_at(got, x, y) == C_PANEL)
        badges.append([px_at(got, x, y) for y in range(HINT_Y, HINT_Y + 16)
                       for x in range(bx, bx + 16)])
        ck.ok(all(px_at(got, x, y) == C_DIM for x, y in ring) and
              all(px_at(got, x, y) == C_PANEL for x, y in corners) and cut >= 10 and
              colours_in(got, bx + 16, HINT_Y, bx + 20, HINT_Y + 16) == {C_PANEL},
              "%s: round 16x16 button badge at (%d,%d), letter cut out, 4 px to the label"
              % (label, bx, HINT_Y), cut)
    ck.ok(badges[0] != badges[1], "%s: the badges carry different letters (A, B)" % label)
    ck.ok(colours_in(got, 94, HINT_Y, BADGE_X[1], HINT_Y + 16) == {C_PANEL} and
          C_DIM in colours_in(got, 38, HINT_Y, 94, HINT_Y + 16) and
          C_DIM in colours_in(got, 128, HINT_Y, HINT_X1 + 1, HINT_Y + 16),
          "%s: labels at x 38-93 and 128-159 with 14 px between them" % label)
    if game:
        dim = lambda p: tuple(((c >> 1) & 0xff) for c in p)
        out = [(x, y) for y in range(240) for x in range(320) if not in_panel(x, y)]
        bad = sum(1 for x, y in out if abs(px_at(got, x, y)[0] - dim(px_at(game, x, y))[0]) > 8
                  or abs(px_at(got, x, y)[1] - dim(px_at(game, x, y))[1]) > 8
                  or abs(px_at(got, x, y)[2] - dim(px_at(game, x, y))[2]) > 8)
        ck.ok(bad == 0, "%s: outside the panel the game frame at about 50%% brightness" % label,
              "%d px off" % bad)


# ---------------------------------------------------------------- runner
class Run:
    pass


def reset_fixture():
    for d in (SD, TMPD):
        if os.path.isdir(d):
            for e in os.listdir(d):
                p = os.path.join(d, e)
                if os.path.isdir(p) and not os.path.islink(p):
                    shutil.rmtree(p)
                else:
                    os.unlink(p)
        os.makedirs(d, exist_ok=True)


def sd_files():
    out = {}
    for root, _, files in os.walk(SD):
        for fn in files:
            if root == SD and fn.startswith(".run-frog2000-"):
                continue        # the host build's stand-in for /run (RAM on the console)
            p = os.path.join(root, fn)
            with open(p, "rb") as f:
                out[os.path.relpath(p, SD)] = zlib.crc32(f.read())
    return out


def player_path(core):
    return PLAYER_OVERRIDE or "%s/qemu/frog2000-%s" % (PD, core)


def load_module(name, path):
    import importlib.util
    spec = importlib.util.spec_from_file_location(name, FROG2000 + "/" + path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


PCE_MADE = []


def pce_carts():
    """PC Engine cartridges in PCE: the two with a battery (tools/pr-carts.py)
    and the program "tiles" of the core's gate (cores/pce_fast/test/carts.py),
    as it is and with a picture that stays 256 wide."""
    if PCE_MADE:
        return
    PCE_MADE.append(1)
    os.makedirs(PCE, exist_ok=True)
    gate = load_module("pce_carts", "cores/pce_fast/test/carts.py")
    all_carts = {f: data for f, (core, data) in load_module("pr_carts", "tools/pr-carts.py").carts().items() if core == "pce_fast"}
    all_carts["wide.pce"] = gate.cart(gate.tiles())
    all_carts["steady.pce"] = gate.cart(gate.tiles(gate.SHAPES[:1] * 16))
    for f, data in all_carts.items():
        with open(PCE + "/" + f, "wb") as o:
            o.write(data)


def run_player(core, name, script=None, ppm=None, stop=None, env=None, args=None,
               rom=None, system=None, key="game", keep_sd=False, timeout=900):
    c = CORES[core]
    if core == "pce_fast":
        pce_carts()
    wd = "%s/%s/%s" % (RES, core, name)
    if os.path.isdir(wd):
        shutil.rmtree(wd)
    os.makedirs(wd + "/fb")
    if not keep_sd:
        reset_fixture()
    e = dict(os.environ)
    e.update({
        "FROG_HOST_DEBUG": "1",
        "FROG_HOST_FRAME_LOG": wd + "/log",
        "FROG_HOST_MARK_FILE": wd + "/log",
        "FROG_HOST_KMSG": wd + "/kmsg",
        "FROG_HOST_FB_DIR": wd + "/fb",
        "FROG_HOST_HANG_S": "60",
    })
    if ppm:
        e["FROG_HOST_PPM"] = ppm
        e["FROG_HOST_SRC_PPM"] = "1"
    if stop is not None:
        e["FROG_HOST_STOP_FRAME"] = str(stop)
    if script is not None:
        with open(wd + "/pad.txt", "w") as f:
            f.write(script)
        e["FROG_HOST_PAD_SCRIPT"] = wd + "/pad.txt"
    if env:
        e.update(env)
    if args is None:
        args = ["--system=" + (system or c["sys"]), "--rom=" + (rom or c["rom"]),
                "--key=" + key, "--name=Test " + key]
    cmd = [QEMU, "-cpu", "24Kc", player_path(core)] + args
    with open(wd + "/cmd", "w") as f:
        f.write(" ".join("%s=%s" % (k, v) for k, v in sorted(e.items())
                         if k.startswith("FROG_HOST")) + " \\\n  " + " ".join(cmd) + "\n")
    try:
        p = subprocess.run(cmd, env=e, cwd=wd, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=timeout)
        rc, so, se = p.returncode, p.stdout.decode(errors="replace"), p.stderr.decode(
            errors="replace")
    except subprocess.TimeoutExpired:
        rc, so, se = "timeout", "", ""
    with open(wd + "/stdout", "w") as f:
        f.write(so)
    with open(wd + "/stderr", "w") as f:
        f.write(se)
    # Snapshot of the SD after the run (for later inspection); links stay
    # links: some tests put /dev/full there.
    shutil.copytree(SD, wd + "/sd-after", symlinks=True)
    r = Run()
    r.rc, r.stdout, r.stderr, r.wd, r.core = rc, so, se, wd, core
    r.events, r.frames, r.marks = [], [], []
    if os.path.exists(wd + "/log"):
        with open(wd + "/log") as f:
            for line in f:
                line = line.rstrip("\n")
                if line.startswith("f="):
                    d = dict(kv.split("=", 1) for kv in line.split())
                    fr = {"f": int(d["f"]), "scan": int(d["scan"]),
                          "core": int(d["core"], 16), "read": int(d["read"], 16),
                          "phys": int(d["phys"], 16), "av": int(d["av"]),
                          "vcalls": int(d["vcalls"]), "vh": d["vh"], "ah": d["ah"],
                          "ge": d["ge"], "t": int(d["t"]), "raw": int(d["raw"]), "idx": len(r.events)}
                    r.frames.append(fr)
                    r.events.append(("frame", fr))
                elif line.startswith("frog2000: "):
                    r.marks.append(line[len("frog2000: "):])
                    r.events.append(("mark", line[len("frog2000: "):]))
    r.fb = wd + "/fb"
    return r


def marks_like(r, prefix):
    return [m for m in r.marks if m.startswith(prefix)]


def frames_after(r, mark_prefix, nth=0):
    """Frames logged after the nth marker starting with mark_prefix."""
    seen = -1
    out = []
    for kind, v in r.events:
        if kind == "mark" and v.startswith(mark_prefix):
            seen += 1
            if seen > nth:
                break
            continue
        if kind == "frame" and seen == nth:
            out.append(v)
    return out


def expected_game(r, core, f, dw=320, dh=240):
    src = r.fb + "/src-%06d.ppm" % f
    if not os.path.exists(src):
        return None
    return stretch(pad_image(ppm_read(src), CORES[core]["pad"]), dw, dh)


def tool(*a):
    return subprocess.run([TOOLS] + [str(x) for x in a], check=True,
                          stdout=subprocess.PIPE).stdout.decode()


def saved_as(core):
    """The core's name in the headers of the saves: that of the core the system had on the first card, for ever
    (frog_sys.h save_core)."""
    return {"snes": "snes9x2005", "genesis": "picodrive"}.get(core, core)


def core_abi(core):
    with open("%s/qemu/frog2000-%s.build" % (PD, core)) as f:
        d = dict(kv.split("=", 1) for kv in f.read().split())
    return int(d["abi"], 0), d["archive"]


# ---------------------------------------------------------------- containers
def ab_parse_half(data, off):
    h = data[off:off + 512]
    if len(h) < 512 or h[:8] != b"FROGAB01" or int.from_bytes(h[8:12], "little") != 1:
        return None
    if int.from_bytes(h[508:512], "little") != zlib.crc32(h[:508]):
        return None
    g = lambda o: int.from_bytes(h[o:o + 4], "little")
    d = {"kind": g(12), "system": g(16), "core_abi": g(20),
         "core": h[24:40].split(b"\0")[0].decode(), "seq": int.from_bytes(h[40:48], "little"),
         "len": g(48), "crc": g(52), "cap": g(56), "rom_size": g(60), "rom_crc": g(64),
         "name": h[68:132].split(b"\0")[0].decode(), "off": off}
    if d["cap"] == 0 or d["len"] > d["cap"]:
        return None
    pl = data[off + 512:off + 512 + d["len"]]
    if len(pl) != d["len"] or zlib.crc32(pl) != d["crc"]:
        return None
    d["payload"] = pl
    return d


def ab_parse(path):
    """Independent reader of the A/B container (lib/include/frog_ab.h):
    returns the newest valid half as a dict, or None."""
    with open(path, "rb") as f:
        data = f.read()

    a = ab_parse_half(data, 0)
    hsz = None
    if a:
        hsz = (512 + a["cap"] + 4095) // 4096 * 4096
    else:
        for off in range(4096, len(data), 4096):
            b = ab_parse_half(data, off)
            if b and (512 + b["cap"] + 4095) // 4096 * 4096 == off:
                hsz = off
                break
    b = ab_parse_half(data, hsz) if hsz else None
    best = None
    for x in (a, b):
        if x and (best is None or x["seq"] > best["seq"]):
            best = x
    return best


# ---------------------------------------------------------------- scripts
def script(*events):
    return "".join("%d %s\n" % (s, b) for s, b in events)


CHORD = "START+SELECT"


def saving(at, a=5):
    """The menu at scan at, A on Save State a scans later, B 30 after that:
    the game goes on at scan at + a + 31."""
    return ((at, CHORD), (at + 2, "0"), (at + a, "A"), (at + a + 1, "0"), (at + a + 30, "B"), (at + a + 31, "0"))


# ---------------------------------------------------------------- tests
def t_geometry(core, ck):
    c = CORES[core]
    r = run_player(core, "geometry", ppm="0-2,60,149", stop=150)
    ck.ok(r.rc == 0, "exit 0", r.rc)
    ff = marks_like(r, "player first-frame")
    ck.ok(ff, "first-frame marker", ff)
    first = min((fr["f"] for fr in r.frames if fr["ge"] not in ("-",)), default=None)
    compared = 0
    for f in sorted({first, 1, 2, 60, 149} - {None}):
        fp = r.fb + "/frame-%06d.ppm" % f
        exp = expected_game(r, core, f)
        if not os.path.exists(fp) or exp is None:
            continue
        got = ppm_read(fp)
        src = ppm_read(r.fb + "/src-%06d.ppm" % f)
        n = diff_count(got, exp)
        ck.ok(n == 0, "frame %d == nearest stretch of the %s source %dx%d to 320x240" % (
            f, "padded" if c["pad"] else "unpadded", src[0], src[1]), "%d px differ" % n)
        compared += 1
        if c["pad"]:
            pw, ph, ox, oy = c["pad"]
            border = [(x, y) for y in range(240) for x in range(320)
                      if not (ox <= x * pw // 320 < ox + src[0] and oy <= y * ph // 240 < oy + src[1])]
            black = all(got[2][y * 320 + x] == BLACK for x, y in border)
            xs = sorted({x for x, y in border})
            ck.ok(border and black, "frame %d: all %d border px black (%s)" % (
                f, len(border), "pillarbox x 0..%d and %d..319" % (
                    max(x for x in xs if x < 160), min(x for x in xs if x > 160))
                if ox else "letterbox rows %d px" % (len(border) // 320)))
        if core == "quicknes":
            ck.ok((src[0], src[1]) == (256, 224), "NES source is 256x224 (overscan options)",
                  src[:2])
    ck.ok(compared >= 3, "compared %d frames (first presented = %s)" % (compared, first))
    if first is not None:
        ck.ok(os.path.exists(r.fb + "/frame-%06d.ppm" % first), "first presented frame %d dumped" % first)
    # the last frame is not blank (the comparison is meaningful)
    fp = r.fb + "/frame-000149.ppm"
    if os.path.exists(fp):
        ck.ok(len(set(ppm_read(fp)[2])) > 1, "frame 149 has content")


def pause_expect(r, wd, name, last_frame, sel, load, level="OK", bars=4, message=None,
                 core=None, save=True, preview="empty", slot=1):
    """The expected pause screen: the last game frame (without the badge:
    the pause snapshot is taken from the game image, the panel carries
    its own battery icon) dimmed, with the panel drawn by pausemenu.c.
    preview: empty, unknown, wait, none, or the state's 128x96 picture;
    message: the status under it."""
    exp = wd + "/" + name
    base = r.fb + "/frame-%06d.ppm" % last_frame
    game = expected_game(r, core or r.core, last_frame)
    if game:
        base = wd + "/game-%06d.ppm" % last_frame
        ppm_write(base, *game)
    if not isinstance(preview, str):
        ppm_write(wd + "/preview.ppm", *preview)
        preview = wd + "/preview.ppm"
    a = [base, exp, sel, mask_of(load, save), LEVEL[level], bars, preview, slot]
    if message:
        a.append(message)
    tool("pause", *a)
    return ppm_read(exp)


def pause_shots(r):
    return sorted(fn for fn in os.listdir(r.fb) if fn.startswith("pause-"))


# Every bundled ROM of the core's systems (docs/design.md 7: every ROM we have).
CORE_SYSTEMS = {"gambatte": ("gb", "gbc"), "quicknes": ("nes",), "genesis": ("genesis", "sms", "gg"),
                "snes": ("snes",), "gpsp_multicore": ("gba",), "pce_fast": ("pce",)}
SYS_EXTS = {"gb": (".gb",), "gbc": (".gbc", ".gb", ".cgb"), "gba": (".gba",),
            "nes": (".nes",), "snes": (".sfc", ".smc"), "genesis": (".gen", ".md", ".bin", ".smd"),
            "sms": (".sms",), "gg": (".gg", ".sms"), "pce": (".pce",)}


def t_roms(core, ck):
    """Each bundled ROM: loads, its first presented frame and a later one
    are the nearest stretch of the (padded) source with black borders,
    Quit Game from the menu exits 0, and nothing but a battery save is
    written.  gpSP frames are taken after its 360-frame splash."""
    at = 420 if core == "gpsp_multicore" else 150
    for sysn in CORE_SYSTEMS[core]:
        d = ROMS + "/" + sysn
        for fn in sorted(os.listdir(d)) if os.path.isdir(d) or sysn not in ("sms", "gg", "pce") else ():
            if not fn.lower().endswith(SYS_EXTS[sysn]):
                continue
            tag = os.path.splitext(fn)[0]
            r = run_player(core, "rom-%s-%s" % (sysn, tag), ppm="0-3,%d" % (at - 1),
                           script=quit_script(at), stop=at + 400, rom=d + "/" + fn, system=sysn)
            lab = "%s/%s" % (sysn, fn)
            last = max((fr["f"] for fr in r.frames), default=None)
            ck.ok(r.rc == 0 and marks_like(r, "pause open") and marks_like(r, "quit") and
                  last == at - 1, "%s: Quit Game from the menu at frame %d exits 0" % (lab, at),
                  (r.rc, last))
            first = min((fr["f"] for fr in r.frames if fr["ge"] not in ("-",)), default=None)
            ck.ok(first is not None and marks_like(r, "player first-frame"),
                  "%s: first frame presented (frame %s)" % (lab, first))
            for f in sorted({first, at - 1} - {None}):
                fp = r.fb + "/frame-%06d.ppm" % f
                exp = expected_game(r, core, f)
                if not os.path.exists(fp) or exp is None:
                    ck.ok(False, "%s: frame %d dumped" % (lab, f))
                    continue
                got = ppm_read(fp)
                n = diff_count(got, exp)
                src = ppm_read(r.fb + "/src-%06d.ppm" % f)
                ck.ok(n == 0, "%s: frame %d == stretch of the %s %dx%d source" % (
                    lab, f, "padded" if CORES[core]["pad"] else "unpadded", src[0], src[1]),
                    "%d px differ" % n)
                if CORES[core]["pad"]:
                    pw, ph, ox, oy = CORES[core]["pad"]
                    ck.ok((src[0], src[1]) == (pw - 2 * ox, ph - 2 * oy),
                          "%s: core image %dx%d" % (lab, pw - 2 * ox, ph - 2 * oy), src[:2])
                    if ox:
                        border = colours_in(got, 0, 0, 26, 240) | colours_in(got, 294, 0, 320, 240)
                    else:
                        border = colours_in(got, 0, 0, 320, 13) | colours_in(got, 0, 227, 320, 240)
                    ck.ok(border == {BLACK}, "%s: frame %d %s black" % (
                        lab, f, "pillarbox bars" if ox else "letterbox bands"), border)
                if core == "quicknes":
                    ck.ok((src[0], src[1]) == (256, 224), "%s: 256x224 from the core" % lab,
                          src[:2])
            fp = r.fb + "/frame-%06d.ppm" % (at - 1)
            if os.path.exists(fp):
                ck.info(len(set(ppm_read(fp)[2])) > 1, "%s: frame %d has content" % (lab, at - 1))
            extra = [k for k in sd_files() if not k.endswith("/game.sav")]
            ck.ok(not extra, "%s: nothing but a battery save on the SD" % lab, extra)


def t_pause(core, ck):
    # Pause 1 is left with B (the button the hint names), pause 2 with
    # Start+Select (still accepted, not listed), pause 3 with B again.  When
    # a button does not resume (mutations m15/m16), the presses that follow
    # leave the menu still open (B on scan 185 or Start+Select on scan 190),
    # so the run ends at frame 200 instead of at the 900 s timeout; the
    # marker and scan checks below then fail.
    reset_fixture()
    os.makedirs(SD + "/system")     # the log's directory
    r = run_player(core, "pause", ppm="99,pause", stop=200, keep_sd=True,
                   script=script((100, CHORD), (102, "0"), (110, "B"), (111, "0"),
                                 (150, CHORD), (152, "0"), (160, CHORD), (162, "0"),
                                 (185, "B"), (186, "0"), (190, CHORD), (192, "0"),
                                 (200, "B"), (201, "0")))
    ck.ok(r.rc == 0, "exit 0", r.rc)
    order = [m for m in r.marks if m.startswith("pause ") and not m.startswith("pause rows")
             and not m.startswith("pause slot=")]
    ck.ok(order == ["pause open", "pause drawn", "pause resume"] * 3,
          "markers pause open/drawn/resume three times", order)
    lp = r.wd + "/sd-after/system/frog2000-log.txt"
    rl = [ln.strip() for ln in open(lp) if ln.startswith("R ")] if os.path.exists(lp) else []
    ck.ok(not rl, "render log: no line, no core on the card counts what its renderer did", rl)
    # host/host_io.c refuses data after DROP until PREPARE (as ALSA does):
    # resume must prepare, prime and start the stream again
    ck.ok(not marks_like(r, "host pcm write while stopped"),
          "audio after each resume (the stream is prepared and started again)",
          marks_like(r, "host pcm write while stopped"))
    for nth, scan, how in ((0, 110, "B"), (1, 160, "Start+Select"), (2, 200, "B")):
        res = frames_after(r, "pause resume", nth)
        ck.ok(res and scan < res[0]["scan"] <= scan + 5,
              "%s on scan %d resumes pause %d (next frame on scan %s)"
              % (how, scan, nth + 1, res[0]["scan"] if res else None))
    shots = pause_shots(r)
    ck.ok(shots, "pause frame dumped", shots)
    if shots and os.path.exists(r.fb + "/frame-000099.ppm"):
        got = ppm_read(r.fb + "/" + shots[0])
        exp = pause_expect(r, r.wd, "exp-pause.ppm", 99, 0, 0)
        n = diff_count(got, exp)
        ck.ok(n == 0, "pause screen == last frame dimmed 50% + panel (Save selected, Load greyed, "
              "battery icon)", "%d px differ" % n)
        ck.ok(diff_count(got, exp, lambda x, y: not in_panel(x, y)) == 0,
              "outside the panel: frame 99 dimmed to 50%")
        last = ppm_read(r.fb + "/frame-000099.ppm")
        ck.ok(diff_count(got, last) > 0, "the pause screen differs from the game frame")
        pause_geometry(ck, "pause screen", got, last, 0, mask_of(False))
    ck.ok(marks_like(r, "pause rows") == ["pause rows save=1 load=0 sel=0"] * 3,
          "pause rows marker (each pause): Save on, Load off (no state), cursor on Save",
          marks_like(r, "pause rows"))
    after = [fr for fr in r.frames if fr["f"] >= 100]
    ck.ok(after and after[0]["f"] == 100, "the chord frame 100 runs only after resume",
          after[0] if after else None)
    ck.ok(all(fr["scan"] > 110 for fr in after), "frames after resume use later scans")
    bad = [fr["f"] for fr in r.frames if fr["core"] & (JB["START"] | JB["SELECT"])]
    ck.ok(not bad, "Start/Select of the chord never reach the core", bad[:5])


def t_input(core, ck):
    c = CORES[core]
    r = run_player(core, "input", stop=300, script=script(
        (50, "START"), (60, "0"), (80, "SELECT"), (81, "0"),
        (120, CHORD), (122, "0"), (130, "B"), (131, "0")))
    ck.ok(r.rc == 0, "exit 0", r.rc)
    pre = {fr["f"]: fr for fr in r.frames if fr["f"] < 120}
    ck.ok(all(fr["scan"] == fr["f"] for fr in pre.values()), "scan index == frame before pause")
    st = sorted(f for f, fr in pre.items() if fr["core"] & JB["START"])
    ck.ok(st == list(range(53, 63)), "Start held scans 50-59 reaches the core on frames 53-62 "
          "(3 late, full 10 frames)", st)
    se = sorted(f for f, fr in pre.items() if fr["core"] & JB["SELECT"])
    if c["select"]:
        ck.ok(se == [81, 82], "Select tapped on scan 80 reaches the core as a 2-frame press "
              "on frames 81-82", se)
    else:
        ck.ok(se == [], "Select never reaches the Genesis core", se)
    ck.ok(marks_like(r, "pause open"), "Start+Select opens pause")
    bad = [fr["f"] for fr in r.frames if fr["f"] >= 115 and fr["core"] & (JB["START"] | JB["SELECT"])]
    ck.ok(not bad, "Start+Select never reaches the core", bad)
    rd = [fr["f"] for fr in r.frames if fr["read"] & ~fr["core"]]
    ck.ok(not rd, "the core reads only offered buttons", rd[:5])
    ck.ok(any(fr["read"] & JB["START"] for fr in pre.values()) or
          all(not fr["read"] for fr in pre.values()),
          "the core read Start on the delivered frames (or reads nothing per button)")


def t_resume(core, ck):
    r = run_player(core, "resume", stop=400, script=script(
        (90, "A"), (100, "A+" + CHORD), (102, "A"), (110, "A+B"), (112, "A"),
        (300, "0"), (330, "A"), (340, "0")))
    ck.ok(r.rc == 0, "exit 0", r.rc)
    before = [fr for fr in r.frames if 90 <= fr["scan"] < 100]
    ck.ok(before and all(fr["core"] & JB["A"] for fr in before), "A reaches the core before the chord")
    masked = [fr for fr in r.frames if 110 < fr["scan"] < 300]
    ck.ok(masked and not any(fr["core"] & (JB["A"] | JB["B"]) for fr in masked),
          "A (held through pause) and B (the resume press) read as released until let go",
          [fr["f"] for fr in masked if fr["core"] & (JB["A"] | JB["B"])][:5])
    again = [fr for fr in r.frames if 330 <= fr["scan"] < 340]
    ck.ok(again and all(fr["core"] & JB["A"] for fr in again), "A pressed again reaches the core")


# Cores whose libretro serialize leaves the audio resampler out: the samples
# after a load differ from the original run (the video does not).
AUDIO_NOT_IN_STATE = {
    "gambatte": "libretro gambatte does not serialize its blipper resampler",
    "quicknes": "QuickNES saves its Blip_Buffer only for fast (runahead) states",
    "pce_fast": "Beetle PCE Fast does not save its two Blip_Buffers",
}


def t_state(core, ck):
    """Save State at scan S, Load State at scan L; the K frames after the
    load must repeat the K frames after the save point.  S is past gpSP's
    6 s splash (drawn by the core outside the emulated machine)."""
    c = CORES[core]
    K, S, L = 180, 400, 700
    # Pause 1 consumes 36 scans (chord, A after 5, B 30 after that), so
    # the last frame before the scan-L chord is about L - 37.
    # The window after the save (frames S.., scans S+36..) and the window
    # after the load get no input; between them the pad drives the game away
    # from the saved state (Start, A, Right), so that the load is visible.
    a0 = S + 36
    r = run_player(core, "state", ppm="%d,%d-%d,pause" % (S - 1, L - 45, L - 30),
                   stop=L - 36 + K + 40, script=script(
        *saving(S),
        (a0 + K + 4, "START"), (a0 + K + 10, "0"), (a0 + K + 30, "A"), (a0 + K + 36, "0"),
        (a0 + K + 50, "RIGHT"), (L - 10, "0"),
        (L, CHORD), (L + 2, "0"), (L + 5, "DOWN"), (L + 6, "0"), (L + 8, "A"), (L + 9, "0")))
    ck.ok(r.rc == 0, "exit 0", r.rc)
    sv = marks_like(r, "state save ok")
    ld = marks_like(r, "state load ok")
    ck.ok(len(sv) == 1, "state save ok marker", sv or marks_like(r, "state"))
    ck.ok(len(ld) == 1, "state load ok marker", ld or marks_like(r, "state"))
    path = SD + "/save/%s/game.sta" % c["sys"]
    ck.ok(os.path.exists(path), "container %s written" % path)
    if os.path.exists(path):
        h = ab_parse(path)
        abi, _ = core_abi(core)
        rs, rcrc = (int(x) for x in tool("romid", c["rom"]).split())
        ok = h is not None and h["kind"] == 2 and h["system"] == SYS_ID[c["sys"]] and \
            h["core"] == saved_as(core) and h["core_abi"] == abi and h["rom_size"] == rs and \
            h["rom_crc"] == rcrc and h["name"] == "Test game"
        ck.ok(ok, "state container validates (magic, header and payload CRC, kind 2, system, "
              "core, core_abi=%#x, ROM size/CRC, name)" % abi,
              {k: v for k, v in (h or {}).items() if k != "payload"})
        if h and sv:
            ck.ok("bytes=%d " % h["len"] in sv[0] + " ", "payload length matches the marker",
                  (h["len"], sv[0]))
    a = frames_after(r, "pause resume", 0)
    b = frames_after(r, "pause resume", 1)
    ck.ok(a and a[0]["f"] == S and a[0]["scan"] == a0,
          "frames after Save resume at the chord frame %d (scan %d)" % (S, a0), a[:1])
    ck.ok(all(fr["core"] == 0 for fr in a[:K] + b[:K]),
          "no input reaches the core in either window")
    n = min(K, len(a), len(b))
    vmis = [i for i in range(n) if a[i]["vh"] != b[i]["vh"]]
    amis = [i for i in range(n) if a[i]["ah"] != b[i]["ah"]]
    ck.ok(n == K and not vmis, "determinism: video hash of the %d frames after Load == the "
          "%d frames after the save point" % (n, n), vmis[:5])
    pre2 = [fr for fr in r.frames if fr["scan"] < L]
    moved = pre2 and b and [fr["vh"] for fr in pre2[-K:]] != [fr["vh"] for fr in b[:K]]
    ck.ok(moved, "the load changed the picture (the %d frames before it differ from the %d "
          "after it)" % (K, K))
    ck.ok(any(fr["core"] for fr in r.frames if a0 + K <= fr["scan"] < L),
          "input reached the core between the windows")
    # Reported, not gated: no bundled core serializes its audio output
    # pipeline, so the per-frame samples after a load differ although the
    # emulated machine (video) is identical.
    ck.info(not amis, "determinism: audio hash of the same frames (%s)" %
            AUDIO_NOT_IN_STATE.get(core, "audio output buffering is outside this "
                                   "core's serialized state"),
            "%d/%d frames differ" % (len(amis), n))
    shots = pause_shots(r)
    # pause 1: menu (load greyed), "Saving...", "State saved"; pause 2: menu (load
    # on), cursor on Load.
    if os.path.exists(r.fb + "/frame-%06d.ppm" % (S - 1)) and len(shots) >= 3:
        pic = picture_of(r, S - 1)
        exp = [("exp-p1.ppm", 0, 0, None, "empty"), ("exp-p1-saving.ppm", 0, 0, "Saving...", "empty"),
               ("exp-p1-saved.ppm", 0, 1, "State saved", pic)]
        for shot, (name, sel, load, msg, pv) in zip(shots[:3], exp):
            e = pause_expect(r, r.wd, name, S - 1, sel, load, message=msg, preview=pv)
            n2 = diff_count(ppm_read(r.fb + "/" + shot), e)
            ck.ok(n2 == 0, "%s == menu sel=%d load=%d msg=%s" % (shot, sel, load, msg),
                  "%d px differ" % n2)
    else:
        ck.ok(False, "first pause frames dumped", shots)
    if pre2:
        lf = pre2[-1]["f"]
        fp = r.fb + "/frame-%06d.ppm" % lf
        if os.path.exists(fp) and len(shots) >= 5:
            e = pause_expect(r, r.wd, "exp-p2.ppm", lf, 0, 1, preview=pic)
            n2 = diff_count(ppm_read(r.fb + "/" + shots[3]), e)
            ck.ok(n2 == 0, "second pause: Load State enabled", "%d px differ" % n2)
            pause_geometry(ck, "second pause", ppm_read(r.fb + "/" + shots[3]), None, 0,
                           mask_of(True))
            e = pause_expect(r, r.wd, "exp-p2-load.ppm", lf, 1, 1, preview=pic)
            n2 = diff_count(ppm_read(r.fb + "/" + shots[4]), e)
            ck.ok(n2 == 0, "second pause: cursor moved to Load State", "%d px differ" % n2)
        else:
            ck.ok(False, "second pause frames dumped", (fp, shots))


# ---------------------------------------------------------------- preview
def picture_of(r, f):
    """The picture a state saved over frame f gets: the whole screen."""
    return area(pad_image(ppm_read(r.fb + "/src-%06d.ppm" % f), CORES[r.core]["pad"]))


def ab_halves(path):
    """Every valid half of a container by its sequence number: ab_parse()
    dicts (the length of a half is taken from any valid header)."""
    with open(path, "rb") as f:
        data = f.read()
    out = {}
    n = len(data) // 2
    for off in (0, n):
        h = ab_parse_half(data, off)
        if h:
            out[h["seq"]] = h
    return out


def pic_parse(h):
    """(state seq, crc, len, picture) of a .pic half's payload, or None."""
    p = h["payload"]
    g = lambda o, n=4: int.from_bytes(p[o:o + n], "little")
    if len(p) != 24608 or p[:4] != b"FPIC" or g(4) != 1 or (g(24, 2), g(26, 2), g(28)) != (128, 96, 0):
        return None
    px = [g(32 + 2 * i, 2) for i in range(128 * 96)]
    return g(8, 8), g(16), g(20), (128, 96, [c565((v >> 11) << 3, (v >> 5 & 63) << 2, (v & 31) << 3)
                                             for v in px])


def t_preview(core, ck):
    """The save state's picture (docs/design.md 6.5 "Preview"): saved, shown, replaced,
    made after a load, never another state's, never at CUTOFF, never by a
    benchmark job, and no matter for the state when it cannot be written."""
    c = CORES[core]
    S = 400                     # past gpSP's splash
    d = SD + "/save/" + c["sys"]
    sta, pic = d + "/game.sta", d + "/game.pic"
    keep = "%s/%s/preview-kept" % (RES, core)
    shutil.rmtree(keep, ignore_errors=True)
    os.makedirs(keep)
    log = SD + "/system/frog2000-log.txt"
    save = saving
    args = ["--system=" + c["sys"], "--rom=" + c["rom"], "--key=game", "--name=Test game"]
    saves = lambda: {k: v for k, v in sd_files().items() if k.startswith("save/") and
                     not k.endswith(".sav")}

    def restore(*names):
        for f in (sta, pic, pic + ".new"):
            if os.path.lexists(f):
                os.rmdir(f) if os.path.isdir(f) else os.unlink(f)
        for n in names:
            shutil.copyfile(keep + "/" + n, d + "/game" + os.path.splitext(n)[1])

    def shown(r, last, sel, load, pv, n, what, **kw):
        """Shot n is the menu over frame last with that preview."""
        shots = pause_shots(r)
        if len(shots) <= n:
            ck.ok(False, "%s: shot %d dumped" % (what, n), shots)
            return
        e = pause_expect(r, r.wd, "exp-%d.ppm" % n, last, sel, load, preview=pv, **kw)
        k = diff_count(ppm_read(r.fb + "/" + shots[n]), e)
        ck.ok(k == 0, what, "%s: %d px differ" % (shots[n], k))

    def is_of(h, s):
        t = pic_parse(h) if h else None
        return bool(t) and t[:3] == (s["seq"], s["crc"], s["len"])

    # 1. the first save: the picture of the screen, after the state
    reset_fixture()
    os.makedirs(SD + "/system")
    r = run_player(core, "pv-save", keep_sd=True, ppm="%d,pause" % (S - 1), stop=S + 60, script=script(*save(S)))
    ck.ok(r.rc == 0 and os.path.exists(sta) and os.path.exists(pic), "save: .sta and .pic written", r.rc)
    if not os.path.exists(pic):
        return
    p1 = picture_of(r, S - 1)
    s, h = ab_parse(sta), ab_parse(pic)
    ck.ok(h and h["kind"] == 5 and all(h[k] == s[k] for k in ("system", "core", "core_abi", "rom_size", "rom_crc", "name")),
          "save: .pic is a container of kind 5 with the state's identity", h and h["kind"])
    ck.ok(is_of(h, s), "save: the picture names its state (seq, CRC, length)")
    ck.ok(diff_count(pic_parse(h)[3], p1) == 0, "save: the picture is the area mean of the whole screen of "
          "frame %d" % (S - 1), diff_count(pic_parse(h)[3], p1))
    order = [m.split(" seq")[0].split(" bytes")[0] for m in marks_like(r, "state ")]
    ck.ok(order[:2] == ["state save ok", "state picture write"], "save: the picture after the state", order)
    shown(r, S - 1, 0, 0, "empty", 0, "save: \"No state yet\" before")
    shown(r, S - 1, 0, 1, p1, 2, "save: the new picture beside \"State saved\"", message="State saved")
    shutil.copyfile(sta, keep + "/one.sta")
    shutil.copyfile(pic, keep + "/one.pic")
    if len(set(p1[2])) < 8:
        ck.info(True, "the picture has content", len(set(p1[2])))

    # 2. the next start: the menu first, then the picture; every row
    before = saves()
    keys = script((100, CHORD), (102, "0"), (200, "DOWN"), (201, "0"), (210, "DOWN"), (211, "0"),
                  (220, "B"), (221, "0"))
    r = run_player(core, "pv-menu", keep_sd=True, ppm="99,pause", stop=150, script=keys)
    m = [x.split(" seq")[0] for x in r.marks if x.startswith(("pause drawn", "state "))]
    ck.ok(m[:2] == ["pause drawn", "state picture found"] and len(m) == 3 and
          m[2].startswith("state read slot=1 bytes="),
          "menu: on the screen before the picture is looked for", m)
    shown(r, 99, 0, 1, "wait", 0, "menu: opens with an empty frame")
    for n, sel in ((1, 0), (2, 1), (3, 2)):
        shown(r, 99, sel, 1, p1, n, "menu: the picture with row %d chosen" % sel)
    ck.ok(saves() == before, "menu: nothing written", saves())

    # 3. replaced; the picture of the state before stays in the older half
    r = run_player(core, "pv-replace", keep_sd=True, ppm="%d,pause" % (S + 9), stop=S + 70,
                   script=script((S - 60, "RIGHT"), (S - 30, "0"), *save(S + 10)))
    s2, h2 = ab_halves(sta), ab_halves(pic)
    p2 = picture_of(r, S + 9)
    ck.ok(r.rc == 0 and sorted(s2) == [1, 2] and sorted(h2) == [1, 2] and is_of(h2[2], s2[2]) and
          is_of(h2[1], s2[1]) and diff_count(pic_parse(h2[2])[3], p2) == 0,
          "replace: the new picture for the new state, the old one for the old state", (sorted(s2), sorted(h2)))
    shown(r, S + 9, 0, 1, p2, len(pause_shots(r)) - 1, "replace: \"State saved\" shows the new picture", message="State saved")
    shutil.copyfile(sta, keep + "/two.sta")
    shutil.copyfile(pic, keep + "/two.pic")

    # 4. the newest state damaged: the older one would be loaded, its picture
    # is shown
    with open(sta, "r+b") as f:
        f.seek(s2[2]["off"] + 512 + s2[2]["len"] // 2)
        x = f.read(1)[0]
        f.seek(-1, 1)
        f.write(bytes([x ^ 0x55]))
    r = run_player(core, "pv-damaged", keep_sd=True, ppm="99,pause", stop=150, script=script(
        (100, CHORD), (102, "0"), (200, "DOWN"), (201, "0"), (210, "A"), (211, "0")))
    shown(r, 99, 1, 1, p1, len(pause_shots(r)) - 1, "damaged newest state: the picture of the older one")
    ck.ok([x for x in marks_like(r, "state load ok") if x.endswith("seq=1")] and
          marks_like(r, "state half damaged seq=2"), "damaged newest state: the older one is loaded",
          marks_like(r, "state"))

    # ... and the saves after that are ordinary ones: a new number, each its
    # own picture, the two halves in turn, and the menu shows what loads
    r = run_player(core, "pv-damaged-save", keep_sd=True, ppm="99,190-235,pause", stop=400, script=script(
        *saving(100, 50), *saving(300, 40),
        (460, CHORD), (462, "0"), (500, "DOWN"), (501, "0"), (520, "A"), (521, "0")))
    s4, h4 = ab_halves(sta), ab_halves(pic)
    at = [x for x in r.frames if x["scan"] < 300][-1]["f"]
    if ck.ok(r.rc == 0 and sorted(s4) == [3, 4] and sorted(h4) == [3, 4] and is_of(h4[3], s4[3]) and is_of(h4[4], s4[4]),
             "saved twice after the damage: states 3 and 4 in the two halves, each with its picture",
             (sorted(s4), sorted(h4), marks_like(r, "state"))):
        p3, p4 = picture_of(r, 99), picture_of(r, at)
        ck.ok(diff_count(pic_parse(h4[3])[3], p3) == 0 and diff_count(pic_parse(h4[4])[3], p4) == 0,
              "... the right ones")
        i = [e[1] for e in r.events if e[0] == "mark" and e[1].startswith(("pause open", "state"))]
        ck.ok(i[-2:] == ["pause open", "state load ok bytes=%d seq=4" % s4[4]["len"]], "... the last one is loaded", i[-3:])
        last = [x for x in r.frames if x["scan"] < 460][-1]["f"]
        e = pause_expect(r, r.wd, "exp-last.ppm", at, 1, 1, preview=p4)
        got = ppm_read(r.fb + "/" + pause_shots(r)[-1])
        inside = [(x, y) for y in range(PY0, PY0 + PH) for x in range(PX0, PX0 + PW)]
        k = sum(px_at(got, x, y) != px_at(e, x, y) for x, y in inside)
        ck.ok(k == 0, "... under its own picture (menu over frame %d)" % last, "%d px differ" % k)

    # 4b. a card error that passes, in the payload and in the header of the
    # newest state: no picture in that menu, the right one in the next, and
    # never the older state's
    for what, a, n in (("payload", s2[2]["off"] + 512, s2[2]["len"]), ("header", s2[2]["off"], 512)):
        restore("two.sta", "two.pic")
        r = run_player(core, "pv-eio", keep_sd=True, ppm="99,pause", stop=200,
                       env={"FROG_HOST_AB_EIO": "game.sta:%d:%d:1" % (a, a + n)}, script=script(
            (100, CHORD), (102, "0"), (200, "DOWN"), (201, "0"), (210, "B"), (211, "0"), (260, CHORD), (262, "0"),
            (300, "DOWN"), (301, "0"), (310, "A"), (311, "0")))
        opens = [i for i, e in enumerate(r.events) if e == ("mark", "pause open")]
        first = [m for e, m in r.events[opens[0]:opens[1]] if e == "mark" and m.startswith("state picture")]
        shown(r, 99, 1, 1, "none", 1 if what == "header" else 2,
              "card error in the %s: \"No preview\"" % what)
        got = ppm_read(r.fb + "/" + pause_shots(r)[-1])
        k = sum(px_at(got, PIC_X + x, PIC_Y + y) != p2[2][y * 128 + x] for y in range(96) for x in range(128))
        ck.ok(r.rc == 0 and not first and k == 0 and marks_like(r, "state load ok") and
              marks_like(r, "state load ok")[0].endswith("seq=2"),
              "... the next menu shows the newest state's picture and loads that state", (k, marks_like(r, "state")))

    # 5. a picture of another state is not shown
    restore("two.sta", "one.pic")
    # (the older half of two.sta is the state of one.pic, but not the one to load)
    r = run_player(core, "pv-mismatch", keep_sd=True, ppm="99,pause", stop=150, script=keys)
    for n, sel in ((1, 0), (2, 1), (3, 2)):
        shown(r, 99, sel, 1, "none", n, "another state's picture: \"No preview\", row %d" % sel)

    # 6. a state without one: made after the load, there in the next menu
    restore("two.sta")
    r = run_player(core, "pv-old", keep_sd=True, ppm="99-120,150-170,pause", stop=200, script=script(
        (100, CHORD), (102, "0"), (200, "DOWN"), (201, "0"), (210, "A"), (211, "0"),
        (290, CHORD), (292, "0"), (300, "B"), (301, "0")))
    shown(r, 99, 1, 1, "none", 2, "state without a picture: \"No preview\"")
    t = marks_like(r, "state picture taken")
    ck.ok(len(t) == 1 and marks_like(r, "state picture write ok"), "state without a picture: taken after the load",
          marks_like(r, "state"))
    if t and os.path.exists(pic):
        f = int(t[0].split("frame=")[1].split()[0]) - 1
        n = int(t[0].split("pictures=")[1])
        want = picture_of(r, f)
        h = ab_parse(pic)
        ck.ok(n == 4 and f >= 103, "... the fourth picture after it (frame %d)" % f, (n, f))
        ck.ok(is_of(h, s2[2]) and diff_count(pic_parse(h)[3], want) == 0, "... and written for that state")
        last = [x for x in r.frames if x["scan"] < 290][-1]["f"]
        shots = pause_shots(r)
        ck.ok(len(shots) == 4, "... the menu after it is drawn once", shots)
        if os.path.exists(r.fb + "/frame-%06d.ppm" % last):
            shown(r, last, 0, 1, want, 3, "... with the picture")
    g = [x["f"] for x in r.frames if x["f"] >= 100 and x["vcalls"] == 0]
    ck.ok(not g, "... no picture of the game left out for it", g[:5])

    # 7. it cannot be written: the state is saved all the same
    for what, err in (("full", 28), ("in the way", None)):
        restore()
        if err:
            os.symlink("/dev/full", pic + ".new")
        else:
            os.makedirs(pic + ".new/x")
        r = run_player(core, "pv-fail", keep_sd=True, ppm="%d,pause" % (S - 1), stop=S + 60, script=script(*save(S)))
        ck.ok(r.rc == 0 and ab_parse(sta) and not os.path.exists(pic) and marks_like(r, "state save ok") and
              marks_like(r, "state picture write fail"), "card %s: the state is saved, the picture is not" % what,
              marks_like(r, "state"))
        shown(r, S - 1, 0, 1, picture_of(r, S - 1), 2, "card %s: \"State saved\"" % what, message="State saved")
        v = [l.split() for l in open(log) if l.startswith("V ")][-1]
        ck.ok("pic=0/1" in v and (not err or "err=-%d" % err in v), "card %s: a line in the log" % what, v)
        if err:
            ck.ok(not os.path.lexists(pic + ".new"), "card full: no unfinished file stays")
        else:
            shutil.rmtree(pic + ".new")

    # 8. CUTOFF: shown, never made
    for name, pv in (("one", p1), ("two", None)):
        restore(*(["one.sta", "one.pic"] if pv else ["two.sta"]))
        before, had = saves(), open(log).read()
        r = run_player(core, "pv-cutoff", keep_sd=True, ppm="199,pause", stop=500, env=batt_env(170),
                       args=args + ["--batt=%d" % (170 * 256)], script=script(
            (200, CHORD), (202, "0"), (300, "A"), (301, "0")))
        shown(r, 199, 1, 1, pv or "none", 1, "CUTOFF: %s" % ("the picture" if pv else "\"No preview\""),
              level="CUTOFF", bars=0, save=False)
        ck.ok(r.rc == 0 and marks_like(r, "state load ok") and
              bool(marks_like(r, "state picture taken")) == (not pv) and saves() == before and
              "\nV " not in open(log).read()[len(had):] and not marks_like(r, "state picture write"),
              "CUTOFF: a state loaded, nothing of the picture written", marks_like(r, "state"))

    # 9. benchmark jobs, live ones too, from a state with and without one
    for names in (("two.sta",), ("two.sta", "one.pic")):
        restore(*names)
        before = saves()
        for job in (["--bench=60,10", "--bench-state=" + sta], ["--live=2,1", "--bench-state=" + sta]):
            r = run_player(core, "pv-bench", keep_sd=True, args=args + job)
            ck.ok(r.rc == 0 and saves() == before and not marks_like(r, "state picture"),
                  "%s: no picture made, none changed (%s)" % (job[0], names[-1]), (r.rc, saves()))

    # 10. a battery save due while the picture is made and written
    if core == "gambatte":
        rom = ROMS + "/gbc/ucity.gbc"
        kw = dict(system="gbc", rom=rom)
        sta = SD + "/save/gbc/game.sta"
        reset_fixture()
        run_player(core, "pv-sram-save", keep_sd=True, stop=260, script=script(*save(200)), **kw)
        os.unlink(SD + "/save/gbc/game.pic")
        for poke, end in (("60-600:8", 600), ("90-94:8", None), ("108:8", 108), ("103-112:8", 112)):
            r = run_player(core, "pv-sram", keep_sd=True, stop=700, env={"FROG_HOST_SRAM_POKE": poke},
                           script=script((100, CHORD), (102, "0"), (200, "DOWN"), (201, "0"), (210, "A"), (211, "0")), **kw)
            h = ab_parse(SD + "/save/gbc/game.sav")
            ck.ok(r.rc == 0 and h and (end is None or h["payload"][8] == poke_val(end)) and flushes(r) and
                  marks_like(r, "state picture write ok") and ab_parse(SD + "/save/gbc/game.pic") and
                  not marks_like(r, "sram write fail"),
                  "battery saves (poke %s) and the picture both written" % poke,
                  (h and h["payload"][8], marks_like(r, "sram") + marks_like(r, "state")))
            os.unlink(SD + "/save/gbc/game.pic")
        # the picture's failure is not the battery save's
        load = script((100, CHORD), (102, "0"), (200, "DOWN"), (201, "0"), (210, "A"), (211, "0"))
        os.symlink("/dev/full", SD + "/save/gbc/game.pic.new")
        r = run_player(core, "pv-sram-fail", keep_sd=True, stop=400, env={"FROG_HOST_SRAM_POKE": "103-113:8"},
                       script=load, **kw)
        h = ab_parse(SD + "/save/gbc/game.sav")
        ck.ok(h["payload"][8] == poke_val(113) and marks_like(r, "state picture write fail err=-28") and
              not marks_like(r, "sram write fail") and len(flushes(r)) == 1,
              "the picture fails, the battery save beside it does not", marks_like(r, "sram") + marks_like(r, "state"))
        # a battery save that finds the card full takes the picture's place
        r = run_player(core, "pv-sram-pic", keep_sd=True, stop=300, script=load, **kw)
        for name, poke, stop in (("async", "150:8", 400), ("sync", "290:8", 300)):
            if not os.path.exists(SD + "/save/gbc/game.pic"):
                shutil.copyfile(keep + "/gbc.pic", SD + "/save/gbc/game.pic")
            shutil.copyfile(SD + "/save/gbc/game.pic", keep + "/gbc.pic")
            os.unlink(SD + "/save/gbc/game.sav")
            os.symlink("/dev/full", SD + "/save/gbc/game.sav.new")
            r = run_player(core, "pv-sram-full", keep_sd=True, stop=stop + 200, env={"FROG_HOST_SRAM_POKE": poke},
                           script=script((stop, CHORD), (stop + 2, "0"), (stop + 20, "B"), (stop + 21, "0")), **kw)
            h = ab_parse(SD + "/save/gbc/game.sav") if os.path.exists(SD + "/save/gbc/game.sav") else None
            ck.ok(h and h["payload"][8] == poke_val(int(poke.split(":")[0])) and marks_like(r, "card full") and
                  not os.path.exists(SD + "/save/gbc/game.pic") and ab_parse(sta),
                  "card full (%s): the battery save takes the picture's place" % name, marks_like(r, "sram"))


EIO_READS = 2   # frog_ab_read tries a failed read once more


def t_slots(core, ck):
    """Four slots (docs/design.md 6.5 "Slots"): each its own files and picture, Left and
    Right wrap, the menu stays open after a save, it opens on the slot used last,
    looking writes nothing, one slot's trouble leaves the others alone."""
    c = CORES[core]
    S, K = 400, 40
    d = SD + "/save/" + c["sys"]
    f = lambda n, pic=False: d + "/game." + (("pic" if pic else "sta") if n == 1 else ("pi%d" if pic else "st%d") % n)
    slt = d + "/game.slt"
    used = lambda: ab_parse(slt)["payload"][4] if os.path.exists(slt) else None
    names = lambda: sorted(k for k in os.listdir(d) if not k.endswith(".sav")) if os.path.isdir(d) else []
    saves = lambda: {k: v for k, v in sd_files().items() if k.startswith("save/") and not k.endswith(".sav")}
    keep = "%s/%s/slots-kept" % (RES, core)

    def keys(at, *k, step=20, first=20, end=True):
        """The menu at scan at, then a key every step scans (None: a pause)."""
        out = [(at, CHORD), (at + 2, "0")] + [(at + 900, "B")] * end     # never stuck in the menu
        for i, x in enumerate(k):
            if x:
                out += [(at + first + i * step, x), (at + first + i * step + 1, "0")]
        return sorted(out)

    def restore(src=keep):
        shutil.rmtree(d, ignore_errors=True)
        shutil.copytree(src, d)

    def shots(r):
        """[(slot marker before it or None, image)] of the menu."""
        return [ppm_read(r.fb + "/" + x) for x in pause_shots(r)]

    def is_menu(r, img, last, sel, load, pv, slot, what, **kw):
        e = pause_expect(r, r.wd, "exp-slot.ppm", last, sel, load, preview=pv, slot=slot, **kw)
        k = diff_count(img, e)
        ck.ok(k == 0, what, "%d px differ" % k)

    # 1. a state in every slot, each of another moment: Left from slot 1 is 4
    reset_fixture()
    os.makedirs(SD + "/system")
    evs = [(S - 200, "START"), (S - 190, "0"), (S - 60, "RIGHT"), (S - 30, "0")]
    plan = ((1, ()), (4, ("LEFT",)), (3, ("LEFT",)), (2, ("LEFT",)))
    at = S
    for n, k in plan:
        evs += keys(at, *k, "A", None, "B", end=False)
        # play on, so that the pictures and the frames after a load differ
        evs += [(at + 150, ("START", "RIGHT", "A", "DOWN")[n - 1]), (at + 158, "0"), (at + 170, "RIGHT"), (at + 200, "0"), (at + 210, "START"), (at + 215, "0")]
        at += 640 if n == 1 else 240
    r = run_player(core, "sl-save", keep_sd=True, ppm="%d-%d,pause" % (S - 1, S + 1000), stop=S + 1040, script=script(*evs))
    order = [int(m.split("=")[1]) for m in marks_like(r, "pause slot=")]
    ck.ok(r.rc == 0 and order == [1, 1, 4, 4, 3, 3, 2], "the menu opens on the slot saved to last, Left goes 1, 4, 3, 2", order)
    ck.ok(names() == sorted(["game.sta", "game.pic", "game.slt"] + ["game.%s%d" % (x, i) for x in ("st", "pi") for i in (2, 3, 4)]),
          "every slot has its state and picture", names())
    after = [frames_after(r, "pause resume", i) for i in range(4)]
    last = [a[0]["f"] - 1 for a in after if a]
    st, pics = {}, {}
    for (n, k), l in zip(plan, last):
        h, p = ab_parse(f(n)), ab_parse(f(n, True)) if os.path.exists(f(n, True)) else None
        st[n], pics[n] = h, picture_of(r, l)
        t = pic_parse(p) if p else None
        ck.ok(h and h["seq"] == 1 and t and t[:3] == (1, h["crc"], h["len"]) and diff_count(t[3], pics[n]) == 0,
              "slot %d: its picture is that of its state (frame %d)" % (n, l))
    ck.ok(len({h["crc"] for h in st.values()}) == 4, "four different states")
    ck.info(len({bytes(sum(map(list, p[2]), [])) for p in pics.values()}) == 4, "four different pictures")
    ck.ok(used() == 2 and ab_parse(slt)["kind"] == 6 and os.path.getsize(slt) == 8192, "the slot used last is kept", used())
    img = shots(r)
    # each menu: opened, [moved], "Saving...", "State saved"
    is_menu(r, img[2], last[0], 0, 1, pics[1], 1, "\"State saved\" with the new picture", message="State saved")
    is_menu(r, img[3], last[1], 0, 1, pics[1], 1, "the next menu opens with it")
    is_menu(r, img[4], last[1], 0, 1, "empty", 4, "slot 4: \"No state yet\", \"Empty slot\"")
    is_menu(r, img[5], last[1], 0, 1, "empty", 4, "... \"Saving...\"", message="Saving...")
    is_menu(r, img[6], last[1], 0, 1, pics[4], 4, "... \"State saved\"", message="State saved")
    shutil.rmtree(keep, ignore_errors=True)
    shutil.copytree(d, keep)

    # 2. the next start: opens on slot 2; every slot looked at, on every row
    before = saves()
    r = run_player(core, "sl-look", keep_sd=True, ppm="99,pause", stop=160, script=script(*keys(
        100, "RIGHT", "RIGHT", "RIGHT", "DOWN", "LEFT", "DOWN", "LEFT", "B")))
    order = [int(m.split("=")[1]) for m in marks_like(r, "pause slot=")]
    ck.ok(r.rc == 0 and order == [2, 3, 4, 1, 4] and saves() == before,
          "after a restart: opens on the slot used last, wraps to the right, Quit Game has no slots, nothing written",
          (order, marks_like(r, "state")))
    img = shots(r)
    is_menu(r, img[1], 99, 0, 1, pics[2], 2, "slot 2 with its picture")
    is_menu(r, img[-2], 99, 1, 1, pics[4], 4, "slot 4 to load")
    is_menu(r, img[-1], 99, 2, 1, pics[4], 4, "slot 4 on Quit Game")
    check_shots(ck, r, 99, pics, {})
    pause_geometry(ck, "slot 4, Load", img[-2], None, 1, mask_of(True))
    pause_geometry(ck, "slot 4, Quit", img[-1], None, 2, mask_of(True))

    # a slot's number comes before its files are read
    r = run_player(core, "sl-first", keep_sd=True, ppm="99,pause", stop=130, script=script(*keys(
        100, "RIGHT", None, "B", first=3)))
    img = shots(r)
    ck.ok(any(diff_count(x, pause_expect(r, r.wd, "exp-first.ppm", 99, 0, 1, preview=pv, slot=3)) == 0
              for pv in ("unknown", "wait") for x in img), "Right as the menu opens: the number, an empty frame")
    is_menu(r, img[-1], 99, 0, 1, pics[3], 3, "... then its picture")

    # 3. each slot loads its own state, and the slot loaded from is kept
    for n in (1, 2, 3, 4):
        restore()
        go = {2: (), 3: ("RIGHT",), 4: ("RIGHT", "RIGHT"), 1: ("LEFT",)}[n]
        r = run_player(core, "sl-load%d" % n, keep_sd=True, stop=180, script=script(*keys(100, *go, "DOWN", "A")))
        a, b = after[[x for x, _ in plan].index(n)], frames_after(r, "pause resume", 0)
        # (gambatte may give one frame less after a load, as on the card before)
        va, vb = ([x["vh"] for x in t if x["vcalls"]][:K] for t in (a, b))
        ck.ok(r.rc == 0 and len(vb) == K and va == vb and names(),
              "slot %d: Load State gives its %d frames" % (n, K), marks_like(r, "state"))
        ck.ok(used() == n and {k: v for k, v in saves().items() if not k.endswith(".slt")} ==
              {k: v for k, v in before.items() if not k.endswith(".slt")} and len(marks_like(r, "state slot write slot")) == (n != 2),
              "slot %d: only the slot's number is written, and only when it is another" % n, (used(), marks_like(r, "state slot")))

    # 3b. a state without a picture: it gets one from the game, its own slot's
    for n, go in ((3, ("RIGHT",)), (2, ())):
        restore()
        os.unlink(f(n, True))
        r = run_player(core, "sl-want%d" % n, keep_sd=True, ppm="100-160", stop=460, script=script(*keys(
            100, *go, "DOWN", "A", end=False)))
        t = marks_like(r, "state picture taken")
        p = pic_parse(ab_parse(f(n, True))) if os.path.exists(f(n, True)) else None
        fr = int(re.search(r"frame=(\d+)", t[0]).group(1)) - 1 if t else 0
        ck.ok(r.rc == 0 and len(t) == 1 and p and p[:3] == (1, st[n]["crc"], st[n]["len"]) and
              diff_count(p[3], picture_of(r, fr)) == 0 and
              all(ab_parse(f(k, True)) == ab_parse(keep + f(k, True)[len(d):]) for k in (1, 2, 3, 4) if k != n),
              "slot %d loaded without a picture: it gets that of frame %d, the other slots keep theirs" % (n, fr),
              (t, names(), p and p[:3]))

    # 4. empty slots: Load State stays there, A does nothing, the next slot loads
    for name, only, go in (("first", 1, ("DOWN", "RIGHT", "A", "A", None, "LEFT", "A")),
                           ("third", 3, ("DOWN", "A", "LEFT", "A", "LEFT", "A"))):
        restore()
        for k in names():
            if d + "/" + k not in (f(only), f(only, True)):
                os.unlink(d + "/" + k)
        r = run_player(core, "sl-empty", keep_sd=True, ppm="99,pause", stop=150, script=script(*keys(100, *go)))
        ck.ok(r.rc == 0 and marks_like(r, "pause rows")[0] == "pause rows save=1 load=1 sel=0" and
              len(marks_like(r, "state load nothing")) == 2 and len(marks_like(r, "state load ok")) == 1 and
              len(marks_like(r, "pause open")) == 1, "a state in the %s slot only: A on an empty one does nothing" % name,
              marks_like(r, "state"))
        check_shots(ck, r, 99, {only: pics[only]}, {})
        ck.ok(used() == (None if only == 1 else only), "... slot %d kept" % only, used())

    # 5. A again after "State saved" does nothing; after a move it saves
    r = run_player(core, "sl-again", stop=160, ppm="99,pause", script=script(*keys(
        100, "A", "A", "A", "RIGHT", "LEFT", "A", "A", "DOWN", "UP", "A", None, "B")))
    h = ab_halves(f(1))
    ck.ok(r.rc == 0 and len(marks_like(r, "state save ok")) == 3 and sorted(h) == [2, 3] and
          len(marks_like(r, "pause save not taken: saved already")) == 3 and len(marks_like(r, "pause open")) == 1 and
          names() == ["game.pic", "game.sta"], "A after \"State saved\" does nothing until the cursor or slot has moved",
          (marks_like(r, "state save"), names()))
    is_menu(r, shots(r)[2], 99, 0, 1, picture_of(r, 99), 1, "the first state enables Load State at once", message="State saved")

    # 5b. two slots saved to in one menu: each has the picture
    r = run_player(core, "sl-both", stop=200, ppm="99,pause", script=script(*keys(100, "A", "RIGHT", "A", None, "B")))
    p = [pic_parse(ab_parse(f(n, True))) if os.path.exists(f(n, True)) else None for n in (1, 2)]
    ck.ok(r.rc == 0 and len(marks_like(r, "state save ok")) == 2 and len(marks_like(r, "pause open")) == 1 and
          all(x and x[1] == ab_parse(f(n))["crc"] and diff_count(x[3], picture_of(r, 99)) == 0 for n, x in zip((1, 2), p)),
          "saved to two slots in one menu: both have the picture", (names(), marks_like(r, "state")))

    # 5c. B pressed during a save: the menu closes when the save went well, not
    # over "Could not save"
    for good in (True, False):
        restore()
        if not good:
            os.unlink(f(2))
            os.makedirs(f(2) + ".new/x")
        r = run_player(core, "sl-b", keep_sd=True, ppm="99,pause", stop=140, env={"FROG_HOST_PAUSE_COST_US": "2000"},
                       script=script((100, CHORD), (102, "0"), (130, "A"), (131, "B"), (133, "0"), (300, "B"), (301, "0")))
        res = [e[1] for e in r.events if e[0] == "mark" and e[1].startswith(("state save", "pause resume"))]
        fr = frames_after(r, "pause resume")
        ck.ok(r.rc == 0 and len(res) == 2 and res[0].startswith("state save ok" if good else "state save fail") and
              fr and (fr[0]["scan"] < 200) == good, "B during a save that %s" % (
                  "goes well: the menu closes" if good else "fails: the menu stays"), (res, fr and fr[0]["scan"]))
        if not good:
            is_menu(r, shots(r)[-1], 99, 0, 1, "empty", 2, "... and says so", message="Could not save")

    # 5d. the pad could not be read for 70 ms: a press may have been lost, A does
    # not replace a state for a moment
    restore()
    r = run_player(core, "sl-doubt", keep_sd=True, stop=140, env={"FROG_HOST_PAUSE_COST_US": "70000"},
                   script=script(*keys(100, "A", None, None, "A", None, "B", first=8)))
    m = [x for x in r.marks if x.startswith(("state save", "pause save"))]
    ck.ok(r.rc == 0 and len(m) == 2 and m[0].startswith("pause save not taken: the pad") and m[1].startswith("state save ok"),
          "A just after a time without a look at the pad: not taken, later it is", m)

    # 6. it cannot be saved: said in the menu, the other slots untouched; a full
    # card: pictures of whichever slots make room, states never
    restore()
    os.unlink(f(3))
    os.unlink(f(3, True))
    os.makedirs(f(3) + ".new/x")
    before = saves()
    r = run_player(core, "sl-fail", keep_sd=True, ppm="99,pause", stop=160, script=script(*keys(
        100, "RIGHT", "A", "A", "LEFT", "RIGHT", None, "B")))
    ck.ok(r.rc == 0 and len(marks_like(r, "state save fail")) == 2 and len(marks_like(r, "pause open")) == 1 and
          saves() == before, "not saved, tried again, the menu stays open; the other states, pictures and the slot stay",
          marks_like(r, "state"))
    e = pause_expect(r, r.wd, "exp-fail.ppm", 99, 0, 1, preview="empty", slot=3, message="Could not save")
    img = shots(r)
    ck.ok(sum(diff_count(x, e) == 0 for x in img) == 2, "... \"Could not save\", the empty slot as it was")
    is_menu(r, img[-1], 99, 0, 1, "empty", 3, "... and gone after a move")
    shutil.rmtree(f(3) + ".new")
    os.symlink("/dev/full", f(3) + ".new")
    os.unlink(f(1, True))
    r = run_player(core, "sl-full", keep_sd=True, stop=160, script=script(*keys(100, "RIGHT", "A", None, "B")))
    ck.ok(r.rc == 0 and marks_like(r, "state save ok") and marks_like(r, "card full") and ab_parse(f(3)) and
          all(ab_parse(f(n)) == st[n] for n in (1, 2, 4)) and
          len([k for k in names() if ".p" in k and k != "game.pi3"]) < 2 and ab_parse(f(3, True)),
          "card full: pictures of the other slots make room for slot 3, their states stay", (names(), marks_like(r, "card")))

    # 7. damage: both states of slot 4, the newest of slot 3; slots 1 and 2 good
    restore()
    r = run_player(core, "sl-two", keep_sd=True, ppm="150,pause", stop=200, script=script((90, "RIGHT"), (140, "0"), *keys(
        151, "RIGHT", "A", None, "B")))
    two = picture_of(r, 150)
    h3 = ab_halves(f(3))
    ck.ok(sorted(h3) == [1, 2], "slot 3 saved again", sorted(h3))
    for p, half in ((f(3), h3[2]), (f(4), ab_halves(f(4))[1])):
        with open(p, "r+b") as fh:
            fh.seek(half["off"] + 512 + half["len"] // 2)
            fh.write(bytes([half["payload"][half["len"] // 2] ^ 0x55]))
    bad = shutil.copytree(d, keep + "-bad", dirs_exist_ok=True)
    r = run_player(core, "sl-damaged", keep_sd=True, ppm="99,pause", stop=160, script=script(*keys(
        100, None, "DOWN", "RIGHT", None, "A", None, "RIGHT", None, "RIGHT", None, "RIGHT", None, "A", "B")))
    ck.ok(r.rc == 0 and marks_like(r, "state load fail") and [x[-5:] for x in marks_like(r, "state load ok")] == ["seq=1"] and
          len(marks_like(r, "state half damaged")) == 2, "both of slot 4 damaged: not loaded; slot 3 loads the older one",
          marks_like(r, "state"))
    check_shots(ck, r, 99, {1: pics[1], 2: pics[2], 3: pics[3]}, {4: ("none", "empty")})
    # every slot read, then slot 3 saved twice: the good half goes last
    restore(bad)
    r = run_player(core, "sl-damaged-save", keep_sd=True, stop=160, script=script(*keys(
        100, None, "RIGHT", None, "RIGHT", None, "RIGHT", None, "RIGHT", None, "A", None, "B")))
    h = ab_halves(f(3))
    ck.ok(r.rc == 0 and sorted(h) == [1, 3], "a save to slot 3 after all have been read: over its damaged half", sorted(h))

    # 8. quick presses: A acts on the slot whose number is shown
    for go, n in ((("RIGHT",) * 5 + ("A",), 3), (("LEFT",) * 6 + ("A",), 4), (("RIGHT", "DOWN", "LEFT", "UP", "LEFT", "A"), 1)):
        restore()
        r = run_player(core, "sl-quick", keep_sd=True, ppm="99,pause", stop=160, script=script(*keys(
            100, *go, *[None] * 6, "B", step=2)))
        new = [k for k in (1, 2, 3, 4) if ab_parse(f(k))["seq"] == 2]
        ck.ok(r.rc == 0 and new == [n] and used() == n, "%s two scans apart: saved to slot %d" % (" ".join(go), n), (new, r.marks[-8:]))
        check_shots(ck, r, 99, pics, {n: (picture_of(r, 99),)})

    # 9. a card of before the slots: its state is slot 1's; no slot's file for it
    restore()
    for k in names():
        if k not in ("game.sta", "game.pic"):
            os.unlink(d + "/" + k)
    r = run_player(core, "sl-old", keep_sd=True, ppm="99,pause", stop=200, script=script(*keys(100, None, "A", None, "B")))
    is_menu(r, shots(r)[1], 99, 0, 1, pics[1], 1, "files of an older card: slot 1 with its picture")
    ck.ok(names() == ["game.pic", "game.sta"] and sorted(ab_halves(f(1))) == [1, 2], "... saved again, the same files as before", names())

    # 10. the slot's file damaged, of another game, or nonsense: slot 1
    good = open(keep + "/game.slt", "rb").read()
    for what, data in (("damaged", good[:512] + b"\x99" + good[513:4608] + b"\x99" + good[4609:]), ("nonsense", b"x" * 8192), ("empty", b"")):
        restore()
        with open(slt, "wb") as fh:
            fh.write(data)
        r = run_player(core, "sl-slt", keep_sd=True, stop=160, script=script(*keys(100, "RIGHT", "DOWN", "A")))
        ck.ok(r.rc == 0 and marks_like(r, "pause slot=")[0] == "pause slot=1" and used() == 2,
              "the slot's file %s: slot 1, and written afresh" % what, marks_like(r, "pause slot"))
    # it cannot be read as the game starts: slot 1, and that is written if it is used
    restore()
    r = run_player(core, "sl-slt-eio", keep_sd=True, stop=200, env={"FROG_HOST_AB_EIO": "game.slt:0:8192:%d" % EIO_READS},
                   script=script(*keys(100, "A", None, "B")))
    ck.ok(r.rc == 0 and marks_like(r, "pause slot=") == ["pause slot=1"] and marks_like(r, "state save ok") and used() == 1,
          "the slot's file (2) cannot be read: slot 1 saved, and the file says so", (used(), marks_like(r, "state slot")))
    # it cannot be written: nothing else is lost by that
    restore()
    os.unlink(slt)
    os.symlink("/dev/full", slt + ".new")
    r = run_player(core, "sl-slt-full", keep_sd=True, stop=160, script=script(*keys(100, "RIGHT", "A", None, "B")))
    ck.ok(r.rc == 0 and marks_like(r, "state save ok") and marks_like(r, "state slot write fail") and
          sorted(ab_halves(f(2))) == [1, 2] and sorted(ab_halves(f(2, True))) == [1, 2] and not os.path.exists(slt) and
          not marks_like(r, "card full"), "the slot's file does not fit: the state and its picture are written, none deleted",
          marks_like(r, "state"))

    # 11. CUTOFF: a slot loaded, nothing written
    restore()
    before = saves()
    r = run_player(core, "sl-cutoff", keep_sd=True, stop=500, env=batt_env(170), args=[
        "--system=" + c["sys"], "--rom=" + c["rom"], "--key=game", "--name=Test game", "--batt=%d" % (170 * 256)],
                   script=script(*keys(200, "RIGHT", "A")))
    ck.ok(r.rc == 0 and marks_like(r, "state load ok") and saves() == before, "CUTOFF: slot 3 loaded, nothing written",
          marks_like(r, "state"))

    # 12. the cursor has to leave a row while A is being pressed: that A was not
    # for the row it comes to.  First CUTOFF while Save State is chosen
    def jump(r, at, says):
        """The A presses not taken after the marker at, whether says came only
        after them, and all markers."""
        i = [k for k, e in enumerate(r.events) if e[0] == "mark" and e[1].startswith(at)]
        after = [e[1] for e in r.events[i[0] + 1:] if e[0] == "mark"] if i else []
        n = len([m for m in after if m.startswith("pause key not taken")])
        last = [m for m in after if m.startswith(says)]
        return n, last and after.index(last[0]) > n - 1, after

    restore()
    r = run_player(core, "sl-jump", keep_sd=True, ppm="99,pause", stop=140, env=dict(
        batt_env(185), FROG_HOST_BATT_SCAN="140:100"), args=[
            "--system=" + c["sys"], "--rom=" + c["rom"], "--key=game", "--name=Test game", "--batt=%d" % (185 * 256)],
                   script=script((100, CHORD), (102, "0"), *[(130 + i * 6 + j, k) for i in range(100) for j, k in ((0, "A"), (2, "0"))]))
    n, late, after = jump(r, "pause rows save=0 load=1 sel=1", "state load ok")
    ck.ok(r.rc == 0 and len(marks_like(r, "state save ok")) == 1 and 4 <= n <= 11 and late,
          "CUTOFF as A is pressed on Save State: the cursor goes to Load State, A loads only a second later", (n, after[:14]))
    img = shots(r)
    ck.ok(any(diff_count(x, pause_expect(r, r.wd, "exp-jump.ppm", 99, 1, 1, preview=picture_of(r, 99), slot=2, level="CUTOFF",
                                         bars=0, save=False)) == 0 for x in img), "... \"State saved\" is gone, \"Will be loaded\"")

    # the only state turns out to be damaged as it is loaded, before the menu has
    # checked it: said, and a second A does not quit
    restore()
    for k in names():
        if k != "game.sta":
            os.unlink(d + "/" + k)
    h = ab_parse(f(1))
    with open(f(1), "r+b") as fh:
        fh.seek(h["off"] + 512 + h["len"] // 2)
        fh.write(bytes([h["payload"][h["len"] // 2] ^ 0x55]))
    r = run_player(core, "sl-gone", keep_sd=True, ppm="99,pause", stop=140, env={"FROG_HOST_PAUSE_COST_US": "2000"},
                   script=script((100, CHORD), (101, "DOWN"), (102, "A"), (103, "0"), (110, "A"), (111, "0"), (130, "B"), (131, "0")))
    n, late, after = jump(r, "state load fail", "pause resume")
    ck.ok(r.rc == 0 and not marks_like(r, "state half damaged") and marks_like(r, "state load fail") and n == 1 and late and r.frames[-1]["f"] >= 139,
          "the only state is damaged: the cursor goes to Quit Game, a second A does not quit", (n, after))
    is_menu(r, shots(r)[-1], 99, 2, 0, "empty", 1, "... \"Could not load\" is said there", message="Could not load")


def check_shots(ck, r, last, pics, more):
    """No menu of the run shows a picture that is not its slot's: every shot is
    the menu drawn for the slot of the marker before it.  The number is read off the
    screen; the preview is then that slot's picture, one of more[slot] or a blank
    frame."""
    ref = {n: ppm_read_slot(n) for n in (1, 2, 3, 4)}
    bad = []
    seen = set()
    for x in pause_shots(r):
        img = ppm_read(r.fb + "/" + x)
        on = [px_at(img, SLOT_X + 40 + i, 49 + j) != C_PANEL for j in range(16) for i in range(8)]
        n = [k for k, v in ref.items() if v == on]
        pv = [px_at(img, PIC_X + i, PIC_Y + j) for j in range(96) for i in range(128)]
        blank = set(pv) <= {C_BG, C_DIM}
        ok = len(n) == 1 and (blank or any(not isinstance(p, str) and p[2] == pv for p in
                                           ((pics[n[0]],) if n[0] in pics else ()) + tuple(more.get(n[0], ()))))
        if n and not blank:
            seen.add(n[0])
        if not ok:
            bad.append((x, n))
    ck.ok(not bad, "no picture under another slot's number (%d menus, pictures of slots %s)" % (
        len(pause_shots(r)), sorted(seen)), bad)


def ppm_read_slot(n):
    """The pixels of the digit n as the menu draws it (8x16)."""
    p = RES + "/slot-ref"
    ppm_write(p + ".in", 320, 240, [BLACK] * 76800)
    tool("pause", p + ".in", p + ".out", 0, 7, 1, 4, "empty", n)
    img = ppm_read(p + ".out")
    return [px_at(img, SLOT_X + 40 + i, 49 + j) != C_PANEL for j in range(16) for i in range(8)]


class Hold:
    """A card that does not answer: the writer of `path` waits while
    "<path>.hold" exists (frog_test_hooks.h).  It goes when the player's log
    holds `until`, or `seconds` after it holds `since`; done(): "log", "time",
    or "late" when neither came."""

    def __init__(self, path, log, until=None, since=None, seconds=0):
        self.path, self.log, self.until, self.since, self.seconds = path + ".hold", log, until, since, seconds
        self.why = None
        open(self.path, "w").close()
        self.t = threading.Thread(target=self.run)
        self.t.start()

    def run(self):
        end, t0 = time.time() + 40, None
        while not self.why:
            text = ""
            if os.path.exists(self.log):
                with open(self.log) as f:
                    text = f.read()
            now = time.time()
            t0 = t0 or (now if self.since and self.since in text else None)
            self.why = "log" if self.until and self.until in text else \
                "time" if t0 and now - t0 > self.seconds else "late" if now > end else None
            time.sleep(0.02)
        os.unlink(self.path)

    def done(self):
        self.t.join()
        return self.why


def t_previewslow(core, ck):
    """The picture and a slow card (class Hold):
    neither the game nor the menu waits for it, battery saves come first, the
    watchdog's time is each file's own; and the pictures that must not be taken."""
    if core != "gambatte":
        ck.ok(True, "covered on gambatte (ucity.gbc + SRAM pokes)")
        return
    kw = dict(system="gbc", rom=ROMS + "/gbc/ucity.gbc")
    d = SD + "/save/gbc"
    sta, pic, sav = d + "/game.sta", d + "/game.pic", d + "/game.sav"
    save = lambda at: saving(at, 20)
    load = lambda at: ((at, CHORD), (at + 2, "0"), (at + 30, "DOWN"), (at + 31, "0"), (at + 40, "A"), (at + 41, "0"))
    reset_fixture()
    run_player(core, "ps-save", keep_sd=True, stop=260, script=script(*save(200)), **kw)
    state = open(sta, "rb").read()

    def fresh():
        os.makedirs(d, exist_ok=True)
        for f in os.listdir(d):
            os.unlink(d + "/" + f)
        with open(sta, "wb") as f:
            f.write(state)

    def play(name, holds, **k):
        """holds: [(file, Hold's arguments)]; returns (run, their ends)."""
        fresh()
        wd = "%s/%s/%s" % (RES, core, name)
        shutil.rmtree(wd, ignore_errors=True)
        hs = [Hold(f, wd + "/log", **h) for f, h in holds]
        r = run_player(core, name, keep_sd=True, **dict(kw, **k))
        return r, [h.done() for h in hs]

    # 1. a battery save falls due while the picture is being written
    for name, env in (("quiet", {"FROG_HOST_SRAM_POKE": "140:8"}),
                      ("low", dict(batt_env(185), FROG_HOST_SRAM_POKE="140-600:8", FROG_HOST_BATT_AT="60:180"))):
        r, why = play("ps-due", [(pic, dict(until="\nf=500 "))], stop=700, env=env, script=script(*load(100)))
        fl = [x for x in flushes(r) if x[0] >= 500]
        h = ab_parse(sav) if os.path.exists(sav) else None
        ck.ok(r.rc == 0 and why == ["log"] and marks_like(r, "state picture write seq"),
              "due (%s): the game goes on while the picture is written" % name, (r.rc, why))
        ck.ok(len(flushes(r)) == len(fl) and fl and fl[0][0] < 560 and (name == "quiet" or fl[0][1] in ("low", "critical")) and
              h and h["payload"][8] == poke_val(140 if name == "quiet" else 600) and not marks_like(r, "sram write fail"),
              "due (%s): the battery save follows it at once" % name, (flushes(r), marks_like(r, "sram")))

    # 2. the menu while the picture is being written, nothing else to write
    r, why = play("ps-menu", [(pic, dict(until="\nf=300 "))],
                  ppm="pause", stop=320, script=script(*load(100), (240, CHORD), (242, "0"), (270, "DOWN"), (271, "0"),
                                                       (280, "B"), (281, "0")))
    ck.ok(r.rc == 0 and why == ["log"] and len(marks_like(r, "pause resume")) == 2 and len(pause_shots(r)) >= 5,
          "the menu opens, moves and closes while the picture is written", (r.rc, why, marks_like(r, "pause")))

    # 3. the end of the game: the picture under way, the battery save and a
    # picture not written yet take 3 s each, the watchdog 4
    hang = {"FROG_HOST_HANG_S": "4"}
    saved = lambda f: os.path.exists(sav) and ab_parse(sav)["payload"][8] == poke_val(f)
    r, why = play("ps-quit-save", [(pic, dict(since="\nfrog2000: state picture write seq", seconds=3)),
                                  (sav, dict(since="\nfrog2000: state picture write ok", seconds=3))],
                  stop=135, env=dict(hang, FROG_HOST_SRAM_POKE="130:8"), script=script(*load(100)))
    ck.ok(r.rc == 0 and why == ["time", "time"] and saved(130),
          "quit: a picture and a battery save, slow, are no hang", (r.rc, why, marks_like(r, "s")))
    r, why = play("ps-quit-pic", [(sav, dict(since="\nf=107 ", seconds=3)),
                                  (pic, dict(since="\nfrog2000: state picture write seq", seconds=3))],
                  stop=108, env=dict(hang, FROG_HOST_SRAM_POKE="106:8"), script=script(*load(100)))
    ck.ok(r.rc == 0 and why == ["time", "time"] and marks_like(r, "state picture write ok") and
          os.path.exists(pic) and saved(106),
          "quit: a battery save and then a picture, slow, are no hang", (r.rc, why, marks_like(r, "s")))
    r, why = play("ps-pause-save", [(pic, dict(since="\nfrog2000: state picture write seq", seconds=3)),
                                   (sav, dict(since="\nfrog2000: state picture write ok", seconds=3))],
                  stop=200, env=dict(hang, FROG_HOST_SRAM_POKE="130:8"),
                  script=script(*load(100), (180, CHORD), (182, "0"), (300, "B"), (301, "0")))
    ck.ok(r.rc == 0 and why == ["time", "time"] and saved(130), "pause: the same", (r.rc, why, marks_like(r, "s")))

    r, why = play("ps-pause-state", [(pic, dict(since="\nfrog2000: state picture write seq", seconds=3)),
                                    (sta, dict(since="\nfrog2000: state picture write seq", seconds=6))],
                  stop=200, env=hang, script=script(*load(100), *saving(180, 30)))
    ck.ok(r.rc == 0 and why == ["time", "time"] and marks_like(r, "state save ok") and sorted(ab_halves(sta)) == [1, 2],
          "Save State behind a slow picture is no hang", (r.rc, why, marks_like(r, "s")))

    # 3a. four slots saved to in one menu, then Quit Game, each picture slow (a
    # save waits for the one before): none is lost, nor the slot used last
    fresh()
    os.unlink(sta)
    slots = [d + "/game" + x for x in (".sta", ".st2", ".st3", ".st4")]
    wd = "%s/%s/ps-quit-all" % (RES, core)
    shutil.rmtree(wd, ignore_errors=True)
    hs = [Hold(x.replace(".st", ".pi").replace(".pia", ".pic"), wd + "/log", since="\nfrog2000: state picture write seq=1 slot=%d" % (n + 1),
               seconds=3) for n, x in enumerate(slots)]
    r = run_player(core, "ps-quit-all", keep_sd=True, stop=400, env=hang, script=script(*[
        (100, CHORD), (102, "0")] + [(120 + 12 * i + j, k) for i, x in enumerate(
            ["A", "RIGHT"] * 3 + ["A", "DOWN", "DOWN", "A"]) for j, k in ((0, x), (1, "0"))]), **kw)
    why = [h.done() for h in hs]
    p = [(ab_parse(x), ab_parse(h.path[:-5]) if os.path.exists(h.path[:-5]) else None) for x, h in zip(slots, hs)]
    ck.ok(r.rc == 0 and why == ["time"] * 4 and all(a and b and pic_parse(b)[1] == a["crc"] for a, b in p) and
          os.path.exists(d + "/game.slt") and ab_parse(d + "/game.slt")["payload"][4] == 4,
          "four quick saves and Quit Game: every picture and the slot are written",
          (r.rc, why, sorted(os.listdir(d)), marks_like(r, "state")))

    # 3b. the battery runs empty meanwhile: the game does not wait either
    r, why = play("ps-cutoff", [(pic, dict(until="\nf=560 "))], stop=600,
                  env=dict(batt_env(175), FROG_HOST_BATT_AT="110:160"), script=script(*load(100)))
    co = frames_after(r, "batt cutoff")
    ck.ok(r.rc == 0 and why == ["log"] and co and co[0]["f"] < 540, "CUTOFF while the picture is written: the game goes on",
          (r.rc, why, co and co[0]["f"], marks_like(r, "state")))

    # 4. the picture lets a battery save that is due go first
    fresh()
    r = run_player(core, "ps-first", keep_sd=True, stop=300, env={"FROG_HOST_SRAM_POKE": "103-112:8"},
                   script=script(*load(100)), **kw)
    m = [x.split()[1] for x in r.marks if x.startswith(("sram flush async", "state picture write seq"))]
    ck.ok(m == ["flush", "picture"], "the due battery save is written before the picture", m)

    # 5. a state loaded, the next one saved before the first got its picture
    fresh()
    r = run_player(core, "ps-loadsave", keep_sd=True, ppm="98-110", stop=300,
                   script=script(*load(100), *saving(143, 27)), **kw)
    f = [x for x in r.frames if x["scan"] < 143][-1]["f"]
    h, st = ab_halves(pic), ab_halves(sta)
    t = pic_parse(h[max(h)]) if h else None
    ck.ok(t and len(h) == 1 and t[:3] == (2, st[2]["crc"], st[2]["len"]) and not marks_like(r, "state picture taken") and
          diff_count(t[3], area(pad_image(ppm_read(r.fb + "/src-%06d.ppm" % f), CORES[core]["pad"]))) == 0,
          "load, save %d frames later: the picture of the save, and no other after it" % (f - 99), marks_like(r, "state"))

    # 5b. the newest state loaded, and loaded again before it got its picture,
    # but now the card fails and the older one comes: its picture is not stored
    # as the newest one's
    s2 = ab_halves(sta)[2]
    os.unlink(pic)
    reads = (s2["len"] + 32767) // 32768 + 1    # the menu's check, the first load
    r = run_player(core, "ps-other", keep_sd=True, stop=300, env={
        "FROG_HOST_AB_EIO": "game.sta:%d:%d:1:%d" % (s2["off"] + 512, s2["off"] + 512 + s2["len"], reads)},
                   script=script(*load(100), *load(143)), **kw)
    ck.ok([x[-5:] for x in marks_like(r, "state load ok")] == ["seq=2", "seq=1"] and not os.path.exists(pic) and
          not marks_like(r, "state picture taken"),
          "another state loaded in between: no picture under the wrong name", marks_like(r, "state"))

    # 6. two menus with no picture of the game between them
    fresh()
    r = run_player(core, "ps-nodraw", keep_sd=True, stop=200, script=script(
        (100, CHORD), (102, "0"), (130, "B"), *saving(131, 29)), **kw)
    n = [i for i, e in enumerate(r.events) if e == ("mark", "pause open")]
    ck.ok(len(n) == 2 and not [e for e in r.events[n[0]:n[1]] if e[0] == "frame"] and marks_like(r, "state save ok") and
          not os.path.exists(pic), "a menu over a menu: the state is saved, the menu is not its picture",
          (n, marks_like(r, "state")))

    # 7. a state saved while the screen was blank
    c = CORES[core]
    reset_fixture()
    run_player(core, "ps-blank-save", keep_sd=True, stop=30, script=script(*save(8)))
    b = "%s/save/%s/game" % (SD, c["sys"])
    p = pic_parse(ab_parse(b + ".pic"))
    ck.ok(len(set(p[3][2])) <= 3, "a blank screen: saved with its blank picture")
    os.unlink(b + ".pic")
    r = run_player(core, "ps-blank", keep_sd=True, stop=300, script=script(*load(100)))
    t = marks_like(r, "state picture taken")
    p = pic_parse(ab_parse(b + ".pic")) if os.path.exists(b + ".pic") else None
    n = int(t[0].split("pictures=")[1]) if t else 0
    ck.ok(p and 4 < n < 64 and len(set(p[3][2])) > 3, "loaded: the picture waits for a screen that is not blank",
          (n, p and len(set(p[3][2]))))

    # 8. a full card: the pictures of other games give way as well
    other = lambda n, size=57344: open(n, "wb").write(b"x" * size)
    for what, k in (("a battery save", dict(stop=400, env={"FROG_HOST_SRAM_POKE": "110:8"}, script=script((1, "0")))),
                    ("a new state", dict(stop=160, script=script(*save(100))))):
        fresh()
        if what == "a new state":
            os.unlink(sta)
        os.makedirs(SD + "/save/nes", exist_ok=True)
        for i in range(4):
            other(d + "/other %d.pic" % i)
            other(SD + "/save/nes/%d.pic" % i)
        other(d + "/mine.pic", 100)
        target = sav if what == "a battery save" else sta
        os.symlink("/dev/full", target + ".new")
        r = run_player(core, "ps-full", keep_sd=True, **dict(kw, **k))
        left = [x for x in os.listdir(d) + os.listdir(SD + "/save/nes") if x.endswith(".pic") and x not in ("mine.pic", "game.pic")]
        ck.ok(r.rc == 0 and os.path.exists(target) and ab_parse(target) and marks_like(r, "card full") and
              os.path.getsize(d + "/mine.pic") == 100 and len(left) in range(1, 5),
              "card full: other games' pictures make room for %s, no more than needed" % what,
              (sorted(left), marks_like(r, "card"), marks_like(r, "s")))
        shutil.rmtree(SD + "/save/nes")


def quit_events(at):
    # chord, UP (Save -> Quit, wraps), A
    return ((at, CHORD), (at + 2, "0"), (at + 5, "UP"), (at + 6, "0"), (at + 9, "A"), (at + 10, "0"))


def quit_script(at):
    return script(*quit_events(at))


# Battery-RAM ROMs per core: (system, ROM, expected SAVE_RAM bytes).
# "clean": the game leaves its battery RAM untouched in 300 frames (ucity
# writes it only when a city is saved), so nothing may be written.
# flash128: gpSP reports 64 KiB of flash until the game bank-switches or its
# database lists the title (the gba-tests ROM does neither in 300 frames);
# the container's cap is 128 KiB, so a later switch still fits.
SRAM_ROMS = {
    "gambatte": [("gb", ROMS + "/gb/tobu.gb", 8192), ("gbc", ROMS + "/gbc/tobudx.gb", 8192),
                 ("gbc", ROMS + "/gbc/ucity.gbc", "clean")],
    "gpsp_multicore": [("gba", GBAT + "/save/sram.gba", 32768),
                       ("gba", GBAT + "/save/flash64.gba", 65536),
                       ("gba", GBAT + "/save/flash128.gba", 65536)],
}


def t_sram(core, ck):
    c = CORES[core]
    if core not in SRAM_ROMS:
        r = run_player(core, "sram", script=quit_script(300), stop=2000)
        ck.ok(r.rc == 0, "Quit Game exits 0", r.rc)
        ck.ok(marks_like(r, "quit"), "quit marker")
        files = sd_files()
        ck.ok(not any(k.endswith(".sav") for k in files),
              "no battery save written for a ROM without battery RAM", files)
        ck.ok(marks_like(r, "sram none") or not marks_like(r, "sram flush"),
              "no SRAM flush", marks_like(r, "sram"))
        return
    for sysn, rom, want in SRAM_ROMS[core]:
        tag = os.path.splitext(os.path.basename(rom))[0]
        r = run_player(core, "sram-" + tag, script=quit_script(300), stop=2000, rom=rom,
                       system=sysn)
        ck.ok(r.rc == 0 and marks_like(r, "quit"), "%s: Quit Game exits 0 (quit marker)" % tag,
              r.rc)
        if want == "clean":
            ck.ok(not marks_like(r, "sram") and not sd_files(), "%s: battery RAM unchanged: "
                  "no flush, nothing written to the SD" % tag, (marks_like(r, "sram"), sd_files()))
            continue
        fl = marks_like(r, "sram flush")
        ck.ok(fl, "%s: SRAM flushed (idle async or pause/quit sync)" % tag,
              marks_like(r, "sram"))
        path = SD + "/save/%s/game.sav" % sysn
        ck.ok(os.path.exists(path), "%s: battery save %s written" % (tag, path))
        if os.path.exists(path):
            h = ab_parse(path)
            rs, rcrc = (int(x) for x in tool("romid", rom).split())
            ok = h is not None and h["kind"] == 1 and h["system"] == SYS_ID[sysn] and \
                h["core"] == saved_as(core) and h["core_abi"] == 0 and h["len"] > 0 and \
                h["rom_size"] == rs and h["rom_crc"] == rcrc and h["len"] == want
            ck.ok(ok, "%s: SRAM container validates (kind 1, system %s, core, core_abi 0, "
                  "ROM id, %s bytes, expected %d)" % (tag, sysn, h and h["len"], want),
                  {k: v for k, v in (h or {}).items() if k != "payload"})
            if h and fl:
                ck.ok("bytes=%d " % h["len"] in fl[-1] + " ", "%s: payload length == last "
                      "flushed bytes" % tag, (h["len"], fl[-1]))
                ck.ok(any(h["payload"]), "%s: payload is not all zero" % tag)
        # Load at start: the next run reads it back ("sram load ok").
        r2 = run_player(core, "sram-reload-" + tag, stop=5, rom=rom, system=sysn, keep_sd=True)
        ck.ok(marks_like(r2, "sram load ok"), "%s: the next start loads the container" % tag,
              marks_like(r2, "sram"))


# The cartridges without a battery (saves.c no_battery): CRC-32, KiB, SA-1 (else Super FX).
NO_BATTERY = [(c, 1024, False) for c in  # Star Fox, Starwing and their competition carts
              (0x41a60b3f, 0xad668a41, 0x0bae0941, 0xb18676b2, 0x8fc4e6d0, 0xcd1f04b8,
               0x865f1a71, 0xba64da2b, 0xb48ca238, 0x17c8fe56, 0xb25f606a)] + [
    (0x360243e4, 2048, False), (0x09e85ea6, 2048, False),                             # Doom
    (0xc6867604, 512, False), (0x31b1ad00, 512, False), (0x51e8a19c, 512, False),     # Vortex
    (0x9dbc2330, 512, False), (0x61a86c7f, 512, False), (0x0354f4b1, 512, False),     # Dirt Trax FX, Dirt Racer
    (0xa6dc166b, 3072, True), (0xfc633ecb, 1024, True)]        # Dragon Ball Z HD (France), Panic Bomber W


def fx_rom(crc=None, kib=1024, sa1=False):
    """A made-up game whose header has a Super FX chip (type 0x13, as Star Fox) or
    an SA-1 (0x34), work memory and no battery, and that fills 32 KiB of that
    memory (sramrom.py).  crc: four bytes of the empty part are chosen so that
    this is its CRC-32."""
    sys.path.insert(0, FROG2000 + "/test/qemu")
    import sramrom
    d = bytearray(sramrom.rom().ljust(kib << 10, b"\xff"))
    if sa1:
        at = d.index(b"\x9f\x00\x00\x70")     # sta $700000,x: an SA-1 has it at $400000
        d[at + 3] = 0x40
        d[at - 1] = 0x01                      # from $400100 on: $2228 = 0 still protects the first 256 bytes
        d[0x7fd5:0x7fd9] = 0x23, 0x34, 0x0a, 0x05
    else:
        d[0x7fd6:0x7fd9] = 0x13, 0x0a, 0x00
    # first of all: after a reset nobody may write an SA-1's memory (lda #$80; sta $2226;
    # stz $2228 opens it), and a Super FX may have its own (stz $303a); then jmp $8000
    first = b"\xa9\x80\x8d\x26\x22\x9c\x28\x22" if sa1 else b"\x9c\x3a\x30"
    d[0x7f00:0x7f00 + len(first) + 3] = first + b"\x4c\x00\x80"
    d[0x7ffc:0x7ffe] = b"\x00\xff"
    if crc is not None:
        at = len(d) - 4
        # the register before the four bytes, and the one they must lead to
        a, b = zlib.crc32(d[:at]) ^ 0xffffffff, crc ^ 0xffffffff
        table = [zlib.crc32(bytes([i])) ^ zlib.crc32(b"\0") for i in range(256)]
        for _ in range(4):
            i = next(i for i in range(256) if table[i] >> 24 == b >> 24)
            b = ((b ^ table[i]) << 8 | i) & 0xffffffff
        d[at:] = (a ^ b).to_bytes(4, "little")
        assert zlib.crc32(d) == crc
    return bytes(d)


def t_workram(core, ck):
    """Star Fox and some others have no battery; what the core reports as one is the
    work memory of their chip (saves.c no_battery).  No save is written for the
    known cartridges, and one is for every other game with the same header."""
    if core != "snes":
        ck.ok(True, "only the Super NES has the Super FX chip")
        return
    rom, sav = RES + "/workram.sfc", SD + "/save/snes/game.sav"

    def play(name, data, **kw):
        with open(rom, "wb") as f:
            f.write(data)
        return run_player(core, "workram-" + name, rom=rom, **kw)

    for chip, sa1 in ("SA-1", True), ("Super FX", False):
        r = play("other", fx_rom(sa1=sa1), script=quit_script(300), stop=2000)
        h = ab_parse(sav) if os.path.exists(sav) else None
        ck.ok(r.rc == 0 and h and h["len"] == 32768 and any(h["payload"]),
              "%s, a game nobody knows, with the same header: its save is written" % chip,
              marks_like(r, "sram"))
    old = open(sav, "rb").read() if h else b""
    for crc, kib, sa1 in NO_BATTERY:
        r = play("%08x" % crc, fx_rom(crc, kib, sa1), stop=5)
        ck.ok(r.rc == 0 and marks_like(r, "sram work-ram") and not sd_files(),
              "%08x: known to have no battery, nothing is written" % crc,
              (r.rc, marks_like(r, "sram"), sd_files()))
    data = fx_rom(NO_BATTERY[4][0])
    r = play("header", bytes(512) + data, stop=5)
    ck.ok(r.rc == 0 and not sd_files(), "the same behind a copier header", sd_files())
    r = play("play", data, script=script(*saving(300), (900, CHORD), (902, "0"), (905, "UP"), (906, "0"),
             (909, "A"), (910, "0")), stop=2000)
    files = sorted(k for k in sd_files() if k.startswith("save/"))
    ck.ok(r.rc == 0 and marks_like(r, "quit") and marks_like(r, "state save ok") and
          "save/snes/game.sta" in files and not marks_like(r, "sram flush") and
          not any(".sav" in k for k in files),
          "played for 800 frames, menu, Save State, Quit Game: a state and no battery save",
          (r.rc, files, marks_like(r, "sram")))
    # what an older card wrote
    with open(sav, "wb") as f:
        f.write(old)
    r = play("older", data, script=script((300, CHORD), (302, "0"), (305, "DOWN"), (306, "0"),
             (308, "A"), (309, "0")), stop=700, keep_sd=True)
    ck.ok(r.rc == 0 and marks_like(r, "sram load ok bytes=32768") and marks_like(r, "state load ok"),
          "a save and a state that are there still load", (r.rc, marks_like(r, "s")))
    ck.ok(old and open(sav, "rb").read() == old, "and the save stays as it is, byte for byte")


def ab_half(payload, cap, seq, **id):
    """Half a container (lib/include/frog_ab.h), written here byte by byte, not by the code under test."""
    h = bytearray(512)
    h[:8] = b"FROGAB01"
    for at, v in ((8, 1), (12, id["kind"]), (16, id["system"]), (20, id["core_abi"]), (48, len(payload)),
                  (52, zlib.crc32(payload)), (56, cap), (60, id["rom_size"]), (64, id["rom_crc"])):
        h[at:at + 4] = v.to_bytes(4, "little")
    h[24:40] = id["core"].encode().ljust(16, b"\0")
    h[40:48] = seq.to_bytes(8, "little")
    h[68:132] = b"Test game".ljust(64, b"\0")
    h[508:] = zlib.crc32(h[:508]).to_bytes(4, "little")
    return (bytes(h) + payload).ljust((512 + cap + 4095) // 4096 * 4096, b"\0")


def t_firstcard(core, ck):
    """The saves of the card of release 1.0, whose core for the Super NES was another one, and that for Genesis, Master
    System and Game Gear.  Its battery save loads and is written back under the name that both cards know.  Its save
    state means nothing to the core of today: the slot shows as empty, the file stays as it is until somebody saves
    there, and then the new state is the one that loads."""
    if core == "snes":
        sys.path.insert(0, FROG2000 + "/test/qemu")
        import sramrom
        # its first two bytes of battery memory are all that this game changes
        data = sramrom.rom()
        fill = b"\xe8\xe8\xe0\x00\x80"        # inx inx; cpx #$8000
        assert data.count(fill) == 1
        older, newer = (bytes((i * m + (i >> 8)) & 0xff for i in range(32768)) for m in (7, 11))
        firstcard(core, ck, "snes", "sfc", data.replace(fill, b"\xe8\xe8\xe0\x02\x00"), older, newer, 3,
                  "what was in it, but for the two bytes that the game wrote",
                  lambda p: p[2:] == newer[2:] and p[:2] != newer[:2])
    elif core == "genesis":
        carts = load_module("pr_carts", "tools/pr-carts.py")
        # the first card's core gave a game as much memory as its header says, and the small systems 32 KiB
        for sysn, name, size in (("genesis", "battery-sram.bin", 8192), ("sms", "battery-sega.sms", 32768), ("gg", "battery-sega.gg", 32768)):
            # two saves that this cartridge knows as its own, started 4 and 5 times
            older, newer = ((b"FROG" + bytes([n, 0]) + bytes(250) + bytes(carts.pattern(a) for a in range(0x100, 0x1000)) +
                             bytes((i * n) & 0xff for i in range(4096))).ljust(size, b"\0") for n in (4, 5))
            firstcard(core, ck, sysn, name.rsplit(".", 1)[1], carts.carts()[name][1], older, newer, 1,
                      "what was in it: the cartridge knows it and counts one start more",
                      lambda p: len(p) == size and carts.sound(p) is None and p[4] == 6 and p[0x100:0x1000] == newer[0x100:0x1000])
    else:
        ck.ok(True, "only the Super NES and the three systems of Sega have another core than on the first card")


def firstcard(core, ck, sysn, ext, data, older, newer, state_abi, what, kept):
    """one cartridge: its save with two halves, newer over older, and a state of that core"""
    was = saved_as(core)
    rom = RES + "/firstcard." + ext
    with open(rom, "wb") as f:
        f.write(data)
    rs, rcrc = (int(x) for x in tool("romid", rom).split())
    who = dict(system=SYS_ID[sysn], core=was, rom_size=rs, rom_crc=rcrc)
    sav, sta = (SD + "/save/%s/game.%s" % (sysn, x) for x in ("sav", "sta"))
    cap = 256 << 10
    halves = [ab_half(p, cap, n, kind=1, core_abi=0, **who) for p, n in ((older, 6), (newer, 7))]
    reset_fixture()
    os.makedirs(SD + "/save/" + sysn)
    with open(sav, "wb") as f:
        f.write(b"".join(halves))
    lab = sysn + ": "
    r = run_player(core, "firstcard-sav-" + sysn, script=quit_script(300), stop=2000, rom=rom, system=sysn, keep_sd=True)
    ck.ok(r.rc == 0 and marks_like(r, "sram load ok bytes=%d" % len(newer)) and marks_like(r, "sram flush"),
          lab + "a battery save of the first card loads, and the game's is written", (r.rc, marks_like(r, "sram")))
    with open(sav, "rb") as f:
        now = f.read()
    a, size = ab_parse_half(now, 0), len(halves[0])
    ck.ok(a and a["kind"] == 1 and a["core"] == was and a["core_abi"] == 0 and a["cap"] == cap and a["seq"] > 7
          and a["system"] == SYS_ID[sysn] and a["rom_size"] == rs and a["rom_crc"] == rcrc,
          lab + "over its older half, under the name that the first card reads",
          {k: v for k, v in (a or {}).items() if k != "payload"})
    ck.ok(a and kept(a["payload"]), lab + "with " + what, a and (len(a["payload"]), a["payload"][:8]))
    ck.ok(len(now) == 2 * size and now[size:] == halves[1], lab + "the newer half is still there, byte for byte", len(now))

    states = b"".join(ab_half((p * 64)[:425984], 450000, n, kind=2, core_abi=state_abi, **who) for p, n in ((older, 1), (newer, 2)))
    with open(sta, "wb") as f:
        f.write(states)
    h = ab_parse(sta)
    assert h and h["core_abi"] == state_abi and h["seq"] == 2, "a sound file, so that only its version speaks against it"
    r = run_player(core, "firstcard-sta-" + sysn, ppm="299,pause", rom=rom, system=sysn, stop=2000, keep_sd=True,
                   script=script((300, CHORD), (302, "0"), (330, "DOWN"), (331, "0"), (340, "A"), (341, "0"),
                                 (370, "B"), (371, "0"), (460, CHORD), (600, "0")))
    shots = pause_shots(r)
    with open(sta, "rb") as f:
        ck.ok(r.rc == 0 and f.read() == states and not marks_like(r, "state load ok"),
              lab + "a save state of the first card does not load, and the file stays as it is", (r.rc, marks_like(r, "state")))
    if shots and os.path.exists(r.fb + "/frame-000299.ppm"):
        n = diff_count(ppm_read(r.fb + "/" + shots[0]), pause_expect(r, r.wd, "exp-old.ppm", 299, 0, 0, preview="empty"))
        ck.ok(n == 0, lab + "the menu shows the slot as empty, Load State in grey", "%d px differ" % n)
    else:
        ck.ok(False, lab + "the menu's picture is there", shots)
    abi, _ = core_abi(core)
    r = run_player(core, "firstcard-new-" + sysn, rom=rom, system=sysn, stop=700, keep_sd=True,
                   script=script(*saving(300), (500, CHORD), (502, "0"), (505, "DOWN"), (506, "0"), (508, "A"), (509, "0")))
    h = ab_parse(sta)
    ck.ok(r.rc == 0 and marks_like(r, "state save ok") and marks_like(r, "state load ok") and h and h["core_abi"] == abi
          and h["seq"] == 3, lab + "Save State writes one of today over its older half, and that one loads",
          (r.rc, marks_like(r, "state"), h and (h["core_abi"], h["seq"])))


def t_import(core, ck):
    c = CORES[core]
    if core not in ("gambatte", "gpsp_multicore"):
        ck.ok(True, "no battery-RAM ROM bundled for this core: imports covered on gambatte/gpsp")
        return
    sysn, rom = c["sram"]
    if core == "gpsp_multicore":
        # frog2k's raw gpSP save (<rom stem>.sav, written by gpSP itself)
        # of the bundled voxelburg_jam ROM: a 32 KiB SRAM image with a
        # pattern no core would produce, so the payload check proves the
        # import was applied.
        rom = ROMS + "/gba/voxelburg_jam.gba"
        raw = bytes((i * 11 + 5) & 0xff for i in range(32768))
        reset_fixture()
        os.makedirs(SD + "/saves")
        with open(SD + "/saves/voxelburg_jam.sav", "wb") as f:
            f.write(raw)
        r = run_player(core, "import-gba-sav", stop=3, rom=rom, keep_sd=True)
        im = marks_like(r, "sram import")
        ck.ok(im and "saves/voxelburg_jam.sav" in im[0], "imports frog2k's raw "
              "<rom stem>.sav", marks_like(r, "sram"))
        h = ab_parse(SD + "/save/gba/game.sav") if os.path.exists(SD + "/save/gba/game.sav") else None
        ck.ok(h and h["payload"][:len(raw)] == raw, "container payload starts with the imported "
              "%d bytes" % len(raw), h and h["len"])
        # a container present: no import
        r = run_player(core, "import-gba-container-wins", stop=3, rom=rom, keep_sd=True)
        ck.ok(marks_like(r, "sram load ok") and not marks_like(r, "sram import"),
              "an existing container wins over imports", marks_like(r, "sram"))
        # GBA .srm in /save/<sys>
        reset_fixture()
        pat = bytes((i * 7 + 3) & 0xff for i in range(32768))
        os.makedirs(SD + "/save/gba")
        with open(SD + "/save/gba/game.srm", "wb") as f:
            f.write(pat)
        r = run_player(core, "import-gba-srm", stop=3, rom=rom, keep_sd=True)
        im = marks_like(r, "sram import")
        ck.ok(im and "save/gba/game.srm" in im[0], "imports /save/gba/<key>.srm",
              marks_like(r, "sram"))
        h = ab_parse(SD + "/save/gba/game.sav") if os.path.exists(SD + "/save/gba/game.sav") else None
        ck.ok(h and h["payload"][:len(pat)] == pat, "container payload == imported .srm", h and h["len"])
        return
    # gambatte, tobu.gb (8 KiB battery RAM)
    stem = os.path.splitext(os.path.basename(rom))[0]
    pat1 = bytes((i * 13 + 1) & 0xff for i in range(8192))
    pat2 = bytes((i * 5 + 9) & 0xff for i in range(8192))
    for name, files, want, frm in (
            ("import-srm", {"save/%s/game.srm" % sysn: pat1}, pat1, "save/%s/game.srm" % sysn),
            ("import-frog2k", {"saves/%s.srm" % stem: pat2}, pat2, "saves/%s.srm" % stem),
            ("import-order", {"save/%s/game.srm" % sysn: pat1, "saves/%s.srm" % stem: pat2},
             pat1, "save/%s/game.srm" % sysn)):
        reset_fixture()
        for rel, data in files.items():
            os.makedirs(os.path.dirname(SD + "/" + rel), exist_ok=True)
            with open(SD + "/" + rel, "wb") as f:
                f.write(data)
        r = run_player(core, name, stop=3, rom=rom, system=sysn, keep_sd=True)
        im = marks_like(r, "sram import")
        ck.ok(im and frm in im[0], "%s: imported from %s" % (name, frm), marks_like(r, "sram"))
        p = SD + "/save/%s/game.sav" % sysn
        h = ab_parse(p) if os.path.exists(p) else None
        # tobu rewrites its own 128-byte save header at boot when the
        # checksum is bad (our pattern): the rest must be the import.
        same = h is not None and h["len"] == len(want) and h["payload"][128:] == want[128:]
        ck.ok(same, "%s: the core ran with the imported bytes and the quit flush wrote them "
              "to the container (bytes 128..8191 == import; the game rewrote its header)" % name,
              h and h["len"])
    r = run_player(core, "import-container-wins", stop=3, rom=rom, system=sysn, keep_sd=True)
    ck.ok(marks_like(r, "sram load ok") and not marks_like(r, "sram import"),
          "an existing container wins over imports", marks_like(r, "sram"))


BADGE_FRAMES = (30, 90, 150, 210, 270, 330)


def badge_check(ck, r, core, level, label, dw=320, dh=240, frames=BADGE_FRAMES, exact_game=True):
    bimg = r.wd + "/badge.ppm"
    tool("badge", LEVEL[level], 0, bimg)
    badge = ppm_read(bimg)
    steady = level in ("CRITICAL", "CUTOFF")
    # The episode starts at the battery sample of the first frame after
    # "lowbatt on"; a frame's t= is its battery_frame time (the virtual
    # clock does not advance inside retro_run).
    ep = frames_after(r, "lowbatt on")
    ck.ok(ep, "%s: lowbatt on before frame %s" % (label, ep and ep[0]["f"]))
    if not ep:
        return
    t0 = ep[0]["t"]
    tf = {fr["f"]: fr["t"] for fr in r.frames}
    for f in frames:
        fp = r.fb + "/frame-%06d.ppm" % f
        if not os.path.exists(fp) or f not in tf:
            ck.ok(False, "%s: frame %d dumped" % (label, f))
            continue
        got = ppm_read(fp)
        t = (tf[f] - t0) / 1e6  # virtual time since the LOW episode began
        on = steady or int(t) % 2 == 0
        text = t < 3.0
        region = lambda x, y: (200 if text else 288) <= x < 312 and 2 <= y < 18
        bx = lambda x, y: 200 <= x < 312 and 2 <= y < 18
        if on:
            reg = colours_in(got, 200 if text else 288, 2, 312, 18)
            icon = colours_in(got, 292, 5, 312, 15)
            ok = C_WARN in icon and C_HEADER in reg and px_at(got, 291, 9) == C_HEADER and \
                (not text or C_TEXT in colours_in(got, 200, 2, 288, 18))
            ck.ok(ok, "%s: frame %d: badge geometry on screen (FROG_C_HEADER box from x %d, "
                  "red icon at 292,5%s)" % (
                      label, f, 200 if text else 288, ", LOW BATTERY in x 200-287" if text else ""))
        if exact_game:
            game = expected_game(r, core, f, dw, dh)
            exp = overlay(game, badge, 200, 2, 0 if text else 88) if on else game
            n = diff_count(got, exp)
            ck.ok(n == 0, "%s: frame %d (t=%.1fs) %s" % (
                label, f, t, ("badge text+icon" if text else "icon only") if on else "badge off"),
                "%d px differ" % n)
        else:
            exp = overlay(got, badge, 200, 2, 0 if text else 88)
            n = diff_count(got, exp, region)
            ck.ok(on and n == 0, "%s: frame %d badge region == badge image" % (label, f),
                  "%d px differ" % n)
            del bx


def batt_env(raw):
    return {"FROG_HOST_BATT_RAW": str(raw)}


def t_battery(core, ck):
    c = CORES[core]
    ppm = ",".join(str(f) for f in BADGE_FRAMES)
    r = run_player(core, "batt-low", ppm=ppm, stop=340, env=batt_env(184),
                   args=["--system=" + c["sys"], "--rom=" + c["rom"], "--key=game",
                         "--batt=%d" % (184 * 256)])
    ck.ok(r.rc == 0, "LOW: exit 0", r.rc)
    ck.ok(marks_like(r, "lowbatt on"), "LOW: lowbatt on marker", r.marks[:6])
    badge_check(ck, r, core, "LOW", "LOW blink")
    # LOW, then the ADC recovers at frame 120: "lowbatt off" and no badge
    # at frame 270, where a LOW badge would blink on (t = 4.5 s).
    r = run_player(core, "batt-recover", ppm="90,270", stop=300,
                   env=dict(batt_env(184), FROG_HOST_BATT_AT="120:200"),
                   args=["--system=" + c["sys"], "--rom=" + c["rom"], "--key=game",
                         "--batt=%d" % (184 * 256)])
    seq = [m for m in r.marks if m.startswith("lowbatt")]
    ck.ok(r.rc == 0 and seq == ["lowbatt on", "lowbatt off"],
          "recovery: lowbatt on, then lowbatt off after the ADC reads 200 again", seq)
    off = frames_after(r, "lowbatt off")
    ck.ok(off and off[0]["f"] < 270, "recovery: lowbatt off at frame %s" % (off and off[0]["f"]))
    for f, on in ((90, False), (270, False)):
        fp = r.fb + "/frame-%06d.ppm" % f
        game = expected_game(r, core, f)
        if os.path.exists(fp) and game:
            n = diff_count(ppm_read(fp), game)
            ck.ok(n == 0, "recovery: frame %d is the bare game image (%s)" % (
                f, "LOW blink-off phase" if f == 90 else "after lowbatt off"), "%d px differ" % n)
        else:
            ck.ok(False, "recovery: frame %d dumped" % f)
    r = run_player(core, "batt-critical", ppm=ppm, stop=340, env=batt_env(180),
                   args=["--system=" + c["sys"], "--rom=" + c["rom"], "--key=game",
                         "--batt=%d" % (180 * 256)])
    ck.ok(r.rc == 0, "CRITICAL: exit 0", r.rc)
    ops = {fr["ge"] for fr in r.frames if fr["vcalls"] and fr["av"] == 3}
    ck.ok(ops and all(o.endswith("[SB]") for o in ops), "CRITICAL: default present path, "
          "badge blit in the same GE batch as the stretch", ops)
    badge_check(ck, r, core, "CRITICAL", "CRITICAL steady")
    # CUTOFF: Save State greyed out and skipped by the cursor, nothing
    # written (an SRAM ROM where available).  The menu opens on Quit Game
    # (no state either); UP/DOWN cannot reach Save State; A quits.
    sysn, rom = c["sram"] if c["sram"] else (c["sys"], c["rom"])
    sc = script((200, CHORD), (202, "0"), (205, "UP"), (206, "0"), (208, "DOWN"), (209, "0"),
                (212, "A"), (213, "0"), (400, "B"), (401, "0"))     # B: never stuck in the menu
    r = run_player(core, "batt-cutoff", ppm="199,pause,60", stop=3000, env=batt_env(170),
                   script=sc, rom=rom, system=sysn,
                   args=["--system=" + sysn, "--rom=" + rom, "--key=game",
                         "--batt=%d" % (170 * 256)])
    ck.ok(r.rc == 0, "CUTOFF: Quit exits 0", r.rc)
    ck.ok(marks_like(r, "batt cutoff"), "CUTOFF: batt cutoff marker", r.marks[:8])
    ck.ok(marks_like(r, "pause rows") == ["pause rows save=0 load=0 sel=2"],
          "CUTOFF: pause opens with Save State and Load State off, cursor on Quit Game",
          marks_like(r, "pause rows"))
    ck.ok(not marks_like(r, "state "), "CUTOFF: no state save attempted",
          marks_like(r, "state"))
    ck.ok(marks_like(r, "quit"), "CUTOFF: A (cursor still on Quit after UP, DOWN) quits")
    files = sd_files()
    ck.ok(not files, "CUTOFF: nothing written to the SD (no .sta, no .sav)", files)
    if c["sram"]:
        ck.ok(marks_like(r, "sram flush refused"), "CUTOFF: SRAM flush refused (dirty SRAM)",
              marks_like(r, "sram"))
    shots = pause_shots(r)
    ck.ok(len(shots) == 1, "CUTOFF: UP and DOWN change nothing", shots)
    if shots and os.path.exists(r.fb + "/frame-000199.ppm"):
        e = pause_expect(r, r.wd, "exp-cutoff.ppm", 199, 2, 0, level="CUTOFF", bars=0,
                         core=core, save=False)
        n = diff_count(ppm_read(r.fb + "/" + shots[0]), e)
        ck.ok(n == 0, "CUTOFF: the menu with Save State greyed, cursor on Quit Game (red "
              "battery icon)", "%d px differ" % n)
        pause_geometry(ck, "CUTOFF menu", ppm_read(r.fb + "/" + shots[0]), None, 2,
                       mask_of(False, save=False))
    else:
        ck.ok(False, "CUTOFF: menu frame dumped", shots)
    badge_check(ck, r, core, "CUTOFF", "CUTOFF steady", frames=(60,))


def t_pausebatt(core, ck):
    """The battery crosses CUTOFF while the menu is open (pad scans go on,
    frames do not): Save State greys out and the cursor leaves it; when
    the battery recovers Save State comes back; Save then works."""
    c = CORES[core]
    # Menu at scan 100 with the cursor on Save; ADC 160 from scan 110:
    # the filter (EMA 1/64 at 10 Hz) passes raw 172 after about 8 s (480
    # scans); ADC 200 from scan 900: CUTOFF clears within a few samples.
    # UP at scan 1050 (Quit -> Load is off -> Save), A at scan 1100.
    sc = script((100, CHORD), (102, "0"), (1050, "UP"), (1051, "0"), (1100, "A"), (1101, "0"),
                (1130, "B"), (1131, "0"))
    r = run_player(core, "pause-batt", ppm="99,pause", stop=1300,
                   env=dict(batt_env(200), FROG_HOST_BATT_SCAN="110:160,900:200"), script=sc,
                   args=["--system=" + c["sys"], "--rom=" + c["rom"], "--key=game",
                         "--batt=%d" % (200 * 256)])
    ck.ok(r.rc == 0, "exit 0", r.rc)
    rows = marks_like(r, "pause rows")
    ck.ok(rows[:3] == ["pause rows save=1 load=0 sel=0", "pause rows save=0 load=0 sel=2",
                       "pause rows save=1 load=0 sel=2"],
          "rows: Save on (cursor on it), off at CUTOFF (cursor moved to Quit), on again after "
          "recovery (cursor stays on Quit)", rows)
    ck.ok(not marks_like(r, "state save refused"),
          "no refusal: Save State was never selectable at CUTOFF", r.marks[-12:])
    ck.ok(len(marks_like(r, "state save ok")) == 1 and marks_like(r, "pause resume"),
          "after the recovery UP reaches Save State again and A saves", marks_like(r, "state"))
    shots = pause_shots(r)
    if len(shots) >= 3 and os.path.exists(r.fb + "/frame-000099.ppm"):
        for i, (sel, save, level, bars, what) in enumerate((
                (0, True, "OK", 4, "Save selected"),
                (2, False, "CUTOFF", 0, "Save greyed, cursor on Quit"),
                (2, True, "OK", None, "Save back, cursor on Quit"))):
            got = ppm_read(r.fb + "/" + shots[i])
            if bars is not None:
                e = pause_expect(r, r.wd, "exp-pb-%d.ppm" % i, 99, sel, 0, level=level, bars=bars,
                                 save=save)
                n = diff_count(got, e)
                ck.ok(n == 0, "pause frame %d == %s" % (i, what), "%d px differ" % n)
            pause_geometry(ck, "pause frame %d (%s)" % (i, what), got, None, sel,
                           mask_of(False, save=save))
    else:
        ck.ok(False, "three pause frames dumped", shots)


# ---------------------------------------------------------------- autosave
# ucity.gbc leaves its battery RAM alone (SRAM_ROMS "clean"), so every SRAM
# change in these runs is a FROG_HOST_SRAM_POKE stand-in for a game's own
# write: byte <off> becomes (f * 37 + 1) & 0xff on frame f.
AUTO_ROM = ("gbc", ROMS + "/gbc/ucity.gbc")
POKE_OFF = 100


def poke_val(f):
    return (f * 37 + 1) & 0xff


def flushes(r, kind="async"):
    """[(frame, why, crc)] of the 'sram flush <kind>' markers."""
    out = []
    for m in marks_like(r, "sram flush " + kind):
        d = dict(kv.split("=", 1) for kv in m.split()[3:] if "=" in kv)
        out.append((int(d.get("frame", -1)), d.get("why"), d.get("crc")))
    return out


def sav_payload(sysn="gbc"):
    p = SD + "/save/%s/game.sav" % sysn
    if not os.path.exists(p):
        return None
    h = ab_parse(p)
    return h


def auto_run(core, name, pokes, stop, env=None, batt=None):
    sysn, rom = AUTO_ROM
    e = {"FROG_HOST_SRAM_POKE": pokes}
    args = ["--system=" + sysn, "--rom=" + rom, "--key=game", "--name=Test game"]
    if batt is not None:
        e.update(batt_env(batt))
        args.append("--batt=%d" % (batt * 256))
    e.update(env or {})
    return run_player(core, name, stop=stop, env=e, rom=rom, system=sysn, args=args)


def t_autosave(core, ck):
    """SRAM autosave timing (saves.h): a change is on the card about 1-1.25 s
    after the game's last write (quiet), a game that keeps writing is
    flushed every 10 s (busy), automatic flushes are rate-limited by a
    4-flush bucket refilled every 10 s, and a power cut 1.5 s after a
    write finds it on the card."""
    if core != "gambatte":
        ck.ok(True, "autosave timing covered on gambatte (ucity.gbc + SRAM pokes)")
        return
    # 1. quiet: two saves 2 s apart, each flushed within 90 frames (1.5 s).
    r = auto_run(core, "auto-quiet", "300:%d,420:%d" % (POKE_OFF, POKE_OFF + 1), 700)
    fl = flushes(r)
    ck.ok(r.rc == 0, "quiet: exit 0", r.rc)
    for f in (300, 420):
        hit = [x for x in fl if f < x[0] <= f + 90 and x[1] == "quiet"]
        ck.ok(len(hit) == 1, "quiet: the write at frame %d is flushed by frame %d (1.5 s), "
              "why=quiet" % (f, f + 90), fl)
    ck.ok(len(fl) == 2, "quiet: exactly 2 automatic flushes", fl)
    h = sav_payload()
    ck.ok(h and h["payload"][POKE_OFF] == poke_val(300) and
          h["payload"][POKE_OFF + 1] == poke_val(420) and
          fl and "%08x" % zlib.crc32(h["payload"]) == fl[-1][2],
          "quiet: the container holds both writes (payload CRC == the last flush's crc)",
          h and (h["payload"][POKE_OFF:POKE_OFF + 2], fl[-1:]))
    # 2. busy: a write on every frame 300-1500 (20 s): never quiet, flushed
    # every 600 frames (10 s); the final content once the writes stop.
    r = auto_run(core, "auto-busy", "300-1500:%d" % POKE_OFF, 1700)
    fl = flushes(r)
    busy = [x for x in fl if x[1] == "busy"]
    ck.ok(busy and 900 <= busy[0][0] <= 930, "busy: first flush 600 frames (10 s) after the "
          "writes began (frame 900-930)", fl)
    ck.ok(len(busy) >= 2 and all(b[0] - a[0] >= 600 for a, b in zip(busy, busy[1:])),
          "busy: flushes at least 600 frames apart", busy)
    ck.ok(not [x for x in fl if x[1] == "quiet" and x[0] <= 1500],
          "busy: no quiet flush while the game keeps writing", fl)
    h = sav_payload()
    ck.ok(h and h["payload"][POKE_OFF] == poke_val(1500) and
          [x for x in fl if x[0] <= 1500 + 90 + 600],
          "busy: the last write (frame 1500) is on the card", h and h["payload"][POKE_OFF])
    # 3. rate limit: 10 saves 1.5 s apart (frames 300..1110).  The bucket
    # lets the first 4 out at once, then one per 10 s.
    pk = ",".join("%d:%d" % (300 + 90 * i, POKE_OFF) for i in range(10))
    r = auto_run(core, "auto-bucket", pk, 1900)
    fl = flushes(r)
    first4 = [any(300 + 90 * i < x[0] <= 300 + 90 * i + 90 for x in fl) for i in range(4)]
    ck.ok(all(first4), "bucket: the first 4 saves are each flushed within 1.5 s", fl)
    ck.ok(4 <= len([x for x in fl if x[0] <= 1200]) <= 6,
          "bucket: at most 4 + 1 per 10 s automatic flushes for 10 saves in 15 s (old: 1 per "
          "30 s, unlimited: 10)", fl)
    h = sav_payload()
    ck.ok(h and h["payload"][POKE_OFF] == poke_val(300 + 90 * 9),
          "bucket: the last save is on the card once a token is back", h and h["payload"][POKE_OFF])
    # 4. power cut (SIGKILL, nothing more is written) 1.5 s after a write:
    # the write is on the card; 0.5 s after it: not yet (the window is real).
    for cut, want in ((90, True), (30, False)):
        r = auto_run(core, "auto-cut-%d" % cut, "300:%d" % POKE_OFF, None,
                     env={"FROG_HOST_KILL_FRAME": str(300 + cut)})
        time.sleep(0.5)    # an async writer of the killed player may still be finishing
        h = sav_payload()
        got = h is not None and h["payload"][POKE_OFF] == poke_val(300)
        ck.ok(r.rc == -9 and got == want, "power cut %.1f s after a write: the write is %s the "
              "card" % (cut / 60.0, "on" if want else "not yet on"), (r.rc, h and h["seq"]))
    # 5. a save that fails in the writer child (here "<name>.sav.new" is a
    # directory) is not forgotten: tried again, though the game writes no more.
    reset_fixture()
    os.makedirs(SD + "/save/gbc/game.sav.new")
    r = run_player(core, "auto-fail", stop=500, env={"FROG_HOST_SRAM_POKE": "300:%d" % POKE_OFF}, keep_sd=True,
                   rom=AUTO_ROM[1], system=AUTO_ROM[0])
    fl, bad = flushes(r), marks_like(r, "sram write fail")
    ck.ok(r.rc == 0 and len(fl) >= 3 and len(bad) >= 3 and len(set(x[2] for x in fl)) == 1,
          "a failed automatic save stays due and is tried again", (fl, bad))


def t_battedge(core, ck):
    """SRAM flushes on battery edges (saves.h): entering LOW, entering
    CRITICAL, entering CUTOFF (in place only: never creates a container at
    CUTOFF); nothing automatic after CUTOFF."""
    if core != "gambatte":
        ck.ok(True, "battery-edge flushes covered on gambatte (ucity.gbc + SRAM pokes)")
        return
    # A. LOW, then CRITICAL, while the game writes on every frame (never
    # quiet; the busy flush would come 600 frames after frame 30): seeded
    # at raw 185 (17 %), ADC 180 from frame 60, the filter shows <= 10 %
    # (LOW after 10 such samples) about 2 s later and CRITICAL (raw 183)
    # about 1 s after that.  Each edge flushes at once.
    r = auto_run(core, "edge-low", "30-900:%d" % POKE_OFF, 1000, batt=185,
                 env={"FROG_HOST_BATT_AT": "60:180"})
    fl = flushes(r)
    lo = frames_after(r, "lowbatt on")
    low = [x for x in fl if x[1] == "low"]
    crit = [x for x in fl if x[1] == "critical"]
    ck.ok(lo and len(low) == 1 and abs(low[0][0] - lo[0]["f"]) <= 2,
          "LOW: one flush why=low at the LOW edge (frame %s)" % (lo and lo[0]["f"]), fl)
    ck.ok(low and crit and fl[:2] == [low[0], crit[0]] and crit[0][0] < 630,
          "LOW then CRITICAL: the two edge flushes come first, before the busy flush", fl)
    # B. CRITICAL, then CUTOFF: the CUTOFF edge writes in place one last
    # time; then nothing (no busy flush, quit flush refused).
    r = auto_run(core, "edge-cutoff", "30-2400:%d" % POKE_OFF, 2500, batt=186,
                 env={"FROG_HOST_BATT_AT": "60:165"})
    fl = flushes(r)
    crit = [x for x in fl if x[1] == "critical"]
    cut = [x for x in fl if x[1] == "cutoff"]
    co = frames_after(r, "batt cutoff")
    ck.ok(len(crit) == 1, "CRITICAL: one flush why=critical", fl)
    ck.ok(co and len(cut) == 1 and abs(cut[0][0] - co[0]["f"]) <= 2,
          "CUTOFF: one in-place flush why=cutoff at the edge (frame %s)" % (co and co[0]["f"]),
          fl)
    ck.ok(cut and fl[-1] == cut[0], "CUTOFF: no automatic flush after it", fl)
    ck.ok(marks_like(r, "sram flush refused why=quit"), "CUTOFF: the quit flush is refused",
          marks_like(r, "sram flush refused"))
    h = sav_payload()
    ck.ok(h and cut and "%08x" % zlib.crc32(h["payload"]) == cut[0][2],
          "CUTOFF: the container's newest half is the CUTOFF flush", h and h["seq"])
    # C. CUTOFF reached while the SRAM is dirty and there is no container
    # yet: refused (no create at CUTOFF), nothing on the card.
    r = auto_run(core, "edge-cutoff-new", "100-400:%d" % POKE_OFF, 450, batt=175,
                 env={"FROG_HOST_BATT_AT": "60:160"})
    ck.ok(marks_like(r, "batt cutoff") and marks_like(r, "sram flush refused why=cutoff"),
          "CUTOFF without a container: the edge flush is refused", marks_like(r, "sram"))
    ck.ok(not sd_files(), "CUTOFF without a container: nothing written", sd_files())


def t_badgepaths(core, ck):
    """The badge on every present path of this core: the default path is in
    t_battery; here the buffered path (core memory not GE-addressable), the
    oversized two-stage path (a 200-line panel) and the CPU renderer."""
    c = CORES[core]
    ppm = "30,90"
    base = ["--system=" + c["sys"], "--rom=" + c["rom"], "--key=game", "--batt=%d" % (180 * 256)]
    r = run_player(core, "badge-buffered", ppm=ppm, stop=100,
                   env=dict(batt_env(180), FROG_HOST_GE_NODIRECT="1"), args=base)
    ck.ok(r.rc == 0, "buffered: exit 0", r.rc)
    ops = {fr["ge"] for fr in r.frames if fr["f"] >= 20 and fr["vcalls"] and fr["av"] == 3}
    ck.ok(ops == {"[SB]"},
          "buffered: CPU-staged source, GE stretch then badge blit in one batch", ops)
    badge_check(ck, r, core, "CRITICAL", "buffered", frames=(30, 90))
    r = run_player(core, "badge-oversized", ppm=ppm, stop=100,
                   env=dict(batt_env(180), FROG_HOST_FB_H="200"), args=base)
    ck.ok(r.rc == 0, "oversized: exit 0", r.rc)
    ops = {fr["ge"] for fr in r.frames if fr["f"] >= 20 and fr["vcalls"] and fr["av"] == 3}
    if c["pad"]:
        # The padded image goes through pad_stage and one stretch even onto a
        # 320x200 panel (no two-stage oversized path).
        ck.ok(ops == {"b[SB]"}, "320x200 panel, padded image: pad_stage blit, stretch + "
              "badge blit in one batch", ops)
    else:
        ck.ok(ops and all(o.endswith("s[BB]") for o in ops),
              "oversized: stretch to the second surface, then present blit + badge blit "
              "in one batch", ops)
    badge_check(ck, r, core, "CRITICAL", "320x200 panel", dh=200, frames=(30, 90))
    r = run_player(core, "badge-cpu", ppm=ppm, stop=100,
                   env=dict(batt_env(180), FROG_HOST_NO_GE="1"), args=base)
    ck.ok(r.rc == 0, "CPU renderer: exit 0", r.rc)
    ck.ok(any("presenter=CPU" in m for m in r.marks), "CPU renderer active",
          marks_like(r, "player first"))
    badge_check(ck, r, core, "CRITICAL", "CPU renderer", frames=(30, 90), exact_game=False)


def t_skip(core, ck):
    # 25 ms of injected work per frame on frames 100-111: each ends > 1/4
    # frame late, so the next frame skips rendering, at most 2 in a row.
    r = run_player(core, "skip", ppm="", stop=620, env={"FROG_HOST_LATE": "100-111:25000"})
    ck.ok(r.rc == 0, "exit 0", r.rc)
    sk = [fr["f"] for fr in r.frames if fr["av"] == 2]
    ck.ok(sk and min(sk) == 101 and max(sk) <= 113, "render-skip only after late frames "
          "(101..113)", sk)
    run_ = best = 0
    prev = None
    for f in sk:
        run_ = run_ + 1 if prev == f - 1 else 1
        best = max(best, run_)
        prev = f
    ck.ok(best <= 2, "never more than 2 consecutive skipped frames", best)
    nopres = [fr["f"] for fr in r.frames if fr["av"] == 2 and "S" in fr["ge"]]
    ck.ok(not nopres, "skipped frames are not presented", nopres)
    sp = marks_like(r, "speed skipped=")
    ck.ok(sp and sp[0].startswith("speed skipped=%d " % len(sk)), "speed marker at frame 600",
          sp)


def t_gepath(core, ck):
    """Every core is presented without a CPU copy of its frame: the GE
    stages the callback surface (or pad_stage blits it) before the stretch,
    whatever the core's pitch (Beetle PCE Fast: 256 wide, 1024-byte pitch), and
    the scanout is identical to the CPU-staged path's (core memory not
    GE-addressable, FROG_HOST_GE_NODIRECT)."""
    ppm = "60,120,180"
    r = run_player(core, "gepath-default", ppm=ppm, stop=200, env=batt_env(200))
    rb = run_player(core, "gepath-buffered", ppm=ppm, stop=200,
                    env=dict(batt_env(200), FROG_HOST_GE_NODIRECT="1"))
    ck.ok(r.rc == 0 and rb.rc == 0, "exit 0 (both paths)", (r.rc, rb.rc))
    ops = {fr["ge"] for fr in r.frames if fr["f"] >= 20 and fr["vcalls"] and fr["av"] == 3}
    opsb = {fr["ge"] for fr in rb.frames if fr["f"] >= 20 and fr["vcalls"] and fr["av"] == 3}
    ck.ok(ops == {"bS"}, "default path: GE staging blit, then the stretch (no CPU copy)", ops)
    ck.ok(opsb == {"S"}, "buffered path: CPU-staged source, then the stretch", opsb)
    shots = sorted(n for n in os.listdir(r.wd + "/fb") if n.startswith("frame-"))
    same = [n for n in shots if os.path.exists(rb.wd + "/fb/" + n) and
            open(r.wd + "/fb/" + n, "rb").read() == open(rb.wd + "/fb/" + n, "rb").read()]
    ck.ok(len(shots) == 3 and same == shots, "scanout identical on both paths "
          "(frames %s)" % ppm, (shots, same))
    hv = [(a["f"], a["vh"], a["ah"]) for a in r.frames]
    hb = [(a["f"], a["vh"], a["ah"]) for a in rb.frames]
    ck.ok(hv and hv == hb, "per-frame output hashes identical on both paths")
    # an engine that stops on every page and answers after every reset: the
    # CPU draws after four of these, not a frozen picture for ever
    rs = run_player(core, "gepath-stall", stop=200, env=dict(batt_env(200), FROG_HOST_GE_STALL_AT="60"))
    faults = marks_like(rs, "player engine fault")
    cpu = "using CPU renderer" in open(rs.wd + "/kmsg", errors="replace").read()
    ck.ok(rs.rc == 0 and len(faults) == 4 and cpu,
          "engine stops on every page: the CPU renderer after 4 faults", (rs.rc, len(faults), cpu))


def pace_run(core, label, *args):
    c = CORES[core]
    p = subprocess.run([sys.executable, HERE + "/pace.py", core, c["sys"], c["rom"],
                        "--player", player_path(core), "--label", label,
                        "--from", "600", "--to", "1800"] + list(args),
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=1800)
    out = p.stdout.decode(errors="replace").strip()
    d = {}
    for kv in out.split():
        if "=" in kv:
            k, v = kv.split("=", 1)
            try:
                d[k] = float(v.rstrip("%ms"))
            except ValueError:
                pass
    return out, d


def t_pace(core, ck):
    """The pacing model (pace.py, host FROG_HOST_PACE): a game that fits the
    frame runs at full speed and never skips; one whose every rendered frame
    takes 40 ms skips every other frame (a skip follows a late frame; the
    rebased timeline is not caught up) and the starved ring is sustained,
    never emptied."""
    flat = ["--p50", "%s", "--p90", "%s", "--p99", "%s", "--max", "%s", "--mean", "%s"]
    out, d = pace_run(core, "fits", *[x % 15 if "%" in x else x for x in flat])
    # A core whose audio runs a little slow against the pacer (QuickNES makes
    # 532.5 samples a frame for 533.3 consumed) drains to the low mark about
    # every 30 s, where the rate tracking and one sustain block fire
    # together: allow those, never an underrun.
    ck.ok(d.get("speed") == 100.0 and d.get("skipped") == 0.0 and
          d.get("underruns", 1) == 0 and d.get("sustained_ms", 999) <= 100,
          "15 ms frames: 100% speed, nothing skipped, at most a drift sustain", out)
    out, d = pace_run(core, "slow", "--skip-ratio", "0.35", "--overhead", "0",
                      *[x % 40 if "%" in x else x for x in flat])
    ck.ok(45.0 <= d.get("skipped", 0) <= 55.0 and 50.0 <= d.get("speed", 0) <= 65.0,
          "40 ms frames: about every other frame skipped, speed 2T/(R+S)", out)
    # The gaps are faded silence.  A starved low event counts as a
    # sustain block; the stand-in's exact-zero audio is topped up by the
    # 1 s zero-run refill instead, which counts only in sustained_ms.
    ck.ok(d.get("underruns", 1) == 0 and
          (d.get("sustain_blocks", 0) > 0 or d.get("sustained_ms", 0) > 0),
          "40 ms frames: the ring is sustained (faded silence), never empty", out)


def t_exits(core, ck):
    c = CORES[core]
    r = run_player(core, "exit-missing-rom", rom=c["rom"] + ".missing")
    ck.ok(r.rc == 2, "missing ROM exits 2", r.rc)
    empty = RES + "/empty.%s" % os.path.splitext(c["rom"])[1][1:]
    open(empty, "wb").close()
    r = run_player(core, "exit-empty-rom", rom=empty)
    ck.ok(r.rc == 2, "empty ROM exits 2", r.rc)
    other = "nes" if c["sys"] != "nes" else "gb"
    r = run_player(core, "exit-wrong-system", system=other)
    ck.ok(r.rc == 3, "--system of another core exits 3", r.rc)
    r = run_player(core, "exit-args", args=["--rom=" + c["rom"]])
    ck.ok(r.rc == 3, "missing --system/--key exits 3", r.rc)
    r = run_player(core, "exit-nofb", env={"FROG_HOST_NO_FB": "1"})
    ck.ok(r.rc == 3, "platform init failure (no framebuffer) exits 3", r.rc)
    r = run_player(core, "exit-fault", env={"FROG_HOST_FAULT_FRAME": "30"})
    ck.ok(r.rc == 139, "forced SIGSEGV exits 128+11", r.rc)
    km = open(r.wd + "/kmsg").read() if os.path.exists(r.wd + "/kmsg") else ""
    ck.ok("fatal signal=11" in km, "kmsg crash record written", km[-200:])
    r = run_player(core, "exit-hang", env={"FROG_HOST_HANG_FRAME": "30", "FROG_HOST_HANG_S": "3"})
    ck.ok(r.rc == 4, "hung core: alarm watchdog exits 4", r.rc)


def t_zip(core, ck):
    c = CORES[core]
    wd = RES + "/" + core
    os.makedirs(wd, exist_ok=True)
    z = wd + "/rom.zip"
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("README.txt", "not a rom\n")
        zf.write(c["rom"], "Some Game/" + os.path.basename(c["rom"]))
    plain = run_player(core, "zip-plain", stop=60)
    r = run_player(core, "zip", stop=60, rom=z)
    ck.ok(r.rc == 0, "zip ROM: exit 0", r.rc)
    zm = marks_like(r, "rom zip")
    ck.ok(zm, "rom zip marker", zm)
    va = [fr["vh"] for fr in plain.frames]
    vb = [fr["vh"] for fr in r.frames]
    ck.ok(va and va == vb, "zip run == plain run (video hash of 61 frames)",
          len(va), )
    ext = os.path.splitext(c["rom"])[1]
    tmp = TMPD + "/frog2000/rom" + ext
    if zm and "mode=file" in zm[0]:
        ck.ok(not os.path.exists(tmp), "path core: extracted %s deleted on exit" % tmp)
        r = run_player(core, "zip-fault", rom=z, env={"FROG_HOST_FAULT_FRAME": "10"})
        ck.ok(r.rc == 139 and not os.path.exists(tmp), "path core: deleted by the fault handler "
              "too", r.rc)
    else:
        ck.ok(zm and "mode=memory" in zm[0] and not os.path.exists(tmp),
              "memory core: extracted in process, nothing written to tmp", zm)
    # state identity of a zipped ROM == the ROM itself
    rs, rcrc = (int(x) for x in tool("romid", c["rom"]).split())
    sc = script(*saving(40))
    r = run_player(core, "zip-state", stop=200, rom=z, script=sc)
    h = ab_parse(SD + "/save/%s/game.sta" % c["sys"]) if os.path.exists(
        SD + "/save/%s/game.sta" % c["sys"]) else None
    ck.ok(h and h["rom_size"] == rs and h["rom_crc"] == rcrc,
          "zip: state identity is the inner ROM's", h and (h["rom_size"], h["rom_crc"]))


BENCH_LINES = ("core=", "rom=", "warmup=", "hash=v2 ", "frame_us mean=", "uncapped_fps=",
               "excluded_hash_us_per_frame=", "player_split ", "underruns=n/a")


def t_bench(core, ck, frames=300, warmup=60):
    c = CORES[core]
    fb = "%s/test/frogbench-%s" % (PD, core)
    if not os.path.exists(fb):
        ck.ok(False, "headless frogbench %s built (test/gates.sh)" % fb)
        return
    r = run_player(core, "bench", args=["--system=" + c["sys"], "--rom=" + c["rom"],
                                        "--key=game", "--bench=%d,%d" % (frames, warmup)])
    ck.ok(r.rc == 0, "bench: exit 0", r.rc)
    lines = r.stdout.splitlines()
    for p in BENCH_LINES:
        ck.ok(any(l.startswith(p) for l in lines), "bench prints %s..." % p.strip())
    ck.ok(not sd_files(), "bench: no SRAM load/store, nothing on the SD", sd_files())
    def want(f):  # frogbench.c input_state_cb
        m = JB["START"] if f >= 120 and f % 240 < 6 else 0
        m |= JB["A"] | JB["B"] if f >= 150 and f % 30 < 4 else 0
        m |= JB["RIGHT"] if f >= 300 and (f // 180) % 2 == 0 else 0
        return m
    bad = [fr["f"] for fr in r.frames if fr["core"] != want(fr["f"]) or fr["phys"]]
    ck.ok(r.frames and not bad, "bench: the core sees frogbench's input script (Start, A+B, "
          "Right by frame number), never the pad", bad[:5])
    ck.info(any(l.startswith("core_stats ") for l in lines), "bench: core_stats line "
            "(only when the core exports frogcore_stats)")
    wd = r.wd + "/frogbench"
    os.makedirs(wd + "/sys", exist_ok=True)
    cmd = [QEMU, "-cpu", "24Kc", fb, c["rom"], "--warmup=%d" % warmup, "--frames=%d" % frames,
           "--system=" + wd + "/sys"]
    for kv in tool("opts", core).splitlines():
        cmd += ["--opt", kv]
    p = subprocess.run(cmd, cwd=wd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=900)
    so = p.stdout.decode()
    with open(wd + "/stdout", "w") as f:
        f.write(" ".join(cmd) + "\n" + so)
    hp = [l for l in lines if l.startswith("hash=v2 ")]
    hb = [l for l in so.splitlines() if l.startswith("hash=v2 ")]
    ck.ok(p.returncode == 0 and hb, "headless frogbench ran", p.returncode)
    ck.ok(hp and hb and hp == hb, "bench hash == headless frogbench hash (same archive, ROM, "
          "%d+%d frames, fixed options)" % (warmup, frames), (hp, hb))
    wp = [l for l in lines if l.startswith("warmup=")]
    wb = [l for l in so.splitlines() if l.startswith("warmup=")]
    ck.ok(wp == wb, "warmup/frames/audio_frames line equal", (wp, wb))


def t_benchstate(core, ck, frames=240, warmup=30):
    """--bench-state/--bench-pad (states.fbench's player jobs): a state saved
    with the pause menu, then the player's bench from it with a pad script
    and the headless frogbench's --state/--pad on the same state and script
    must print the same hashes; the player's load line names the state."""
    c = CORES[core]
    # the Frog2000 frogbench (bench/build.sh; the baseline one has no --state)
    # with --frog2000, the player's fixed core options
    fb = os.path.join(os.path.dirname(PD), "bench/qemu/frogbench-%s-frog2000" % core)
    if core == "pce_fast":
        pce_carts()     # its game is made here
    for path, how in ((fb, "tools/build-card.sh --dev --no-fetch bench"), (c["rom"], "tools/fetch.sh --tests")):
        if not os.path.exists(path):
            ck.skip("benchstate: no " + path, how)
            return
    S = 400
    r = run_player(core, "benchstate-save", stop=S + 60, script=script(
        (S - 60, "RIGHT"), (S - 30, "0"), *saving(S)))
    path = SD + "/save/%s/game.sta" % c["sys"]
    ck.ok(r.rc == 0 and os.path.exists(path), "benchstate: a state saved with the pause menu", r.rc)
    if not os.path.exists(path):
        return
    keep = "%s/%s/benchstate.sta" % (RES, core)
    shutil.copyfile(path, keep)
    pad = "A:30:4,RIGHT:90:40:15,B:45:6:7"
    r = run_player(core, "benchstate", args=["--system=" + c["sys"], "--rom=" + c["rom"], "--key=game",
                                             "--bench=%d,%d" % (frames, warmup),
                                             "--bench-state=" + keep, "--bench-pad=" + pad])
    lines = r.stdout.splitlines()
    ck.ok(r.rc == 0, "benchstate: player bench exit 0", r.rc)
    ck.ok(any(l.startswith("state=" + keep + " seq=") for l in lines),
          "benchstate: the player prints the state it loaded", [l for l in lines if "state" in l][:3])
    wd = r.wd + "/frogbench"
    os.makedirs(wd + "/sys", exist_ok=True)
    cmd = [QEMU, "-cpu", "24Kc", fb, c["rom"], "--warmup=%d" % warmup, "--frames=%d" % frames,
           "--system=" + wd + "/sys", "--frog2000", "--state=" + keep, "--pad=" + pad]
    p = subprocess.run(cmd, cwd=wd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=900)
    so = p.stdout.decode()
    with open(wd + "/stdout", "w") as f:
        f.write(" ".join(cmd) + "\n" + so + p.stderr.decode(errors="replace"))
    hp = [l for l in lines if l.startswith("hash=v2 ")]
    hb = [l for l in so.splitlines() if l.startswith("hash=v2 ")]
    ck.ok(p.returncode == 0 and hb, "benchstate: headless frogbench --state ran", p.returncode)
    ck.ok(hp and hb and hp == hb, "benchstate: player --bench-state/--bench-pad hash == headless "
          "--state/--pad hash", (hp, hb))
    r2 = run_player(core, "benchstate-nopad", args=["--system=" + c["sys"], "--rom=" + c["rom"],
                                                    "--key=game", "--bench=%d,%d" % (frames, warmup),
                                                    "--bench-state=" + keep])
    h2 = [l for l in r2.stdout.splitlines() if l.startswith("hash=v2 ")]
    ck.info(h2 != hp, "benchstate: the pad script changes the emulation (%s)" %
            ("video/audio differ" if h2 != hp else "same hash: this game ignores those buttons there"))


def t_live(core, ck):
    """--live=N,P (the benchmark's live jobs): normal play that ends by
    itself, one scripted pause, the pad from the script and not from the
    buttons, the save read and never written."""
    c = CORES[core]
    save = [(x, y) for x, y, want in SRAM_ROMS.get(core, []) if want != "clean"]
    sysid, rom = save[0] if save else (c["sys"], c["rom"])
    # by hand: the game's own save, if it has one (control)
    r = run_player(core, "live-save", script=quit_script(300), stop=2000, system=sysid, rom=rom)
    before = sd_files()
    ck.ok(not save or "save/%s/game.sav" % sysid in before, "live: a game with battery memory (control)")
    args = ["--system=" + sysid, "--rom=" + rom, "--key=game", "--name=Test", "--live=4,2",
            "--bench-pad=A:30:4,RIGHT:90:40:15"]
    r = run_player(core, "live", args=args, keep_sd=True, script=script((20, "B"), (60, "DOWN"), (90, CHORD)),
                   ppm="pause")
    after = {k: v for k, v in sd_files().items() if k != "system/frog2000-log.txt"}
    ck.ok(r.rc == 0, "live: exit 0 by itself", r.rc)
    ck.ok(after == {k: v for k, v in before.items() if k != "system/frog2000-log.txt"},
          "live: nothing on the card changed but the log", sorted(set(after.items()) ^ set(before.items())))
    line = next((l for l in r.stdout.splitlines() if l.startswith("live fps=")), "")
    d = dict(kv.split("=", 1) for kv in line.split()[1:])
    ck.ok(d and 4000 <= int(d["play_ms"]) < 4200 and int(d["frames"]) == len(r.frames) - 2 and
          1000 < int(d["paused_ms"]) < 6000, "live: 4 s of play, the pause not counted", line)
    ck.ok(marks_like(r, "pause open") == ["pause open"] and marks_like(r, "pause resume") == ["pause resume"],
          "live: one pause, opened and closed by the script", marks_like(r, "pause "))
    shots = pause_shots(r)
    line = [px_at(ppm_read(r.fb + "/" + x), PIC_X + i, 49 + j) for x in shots[:1] for j in range(16) for i in range(109)]
    ck.ok(shots and set(line) == {C_PANEL}, "live: no slots in the menu", (len(shots), len(set(line))))
    want = [(JB["A"] if f % 30 < 4 else 0) | (JB["RIGHT"] if f >= 15 and (f - 15) % 90 < 40 else 0)
            for f in range(len(r.frames))]
    bad = [x["f"] for x, w in zip(r.frames, want) if x["core"] not in (w, 0) or (w and not x["core"] and
           x["idx"] and not marks_like(r, "pause"))]
    ck.ok(not bad and sum(x["core"] == w for x, w in zip(r.frames, want)) >= len(want) - 1,
          "live: the core's pad is the script, the buttons are ignored", bad[:5])
    # the tear check: 16 steps by itself, round the trim of the file (a bad
    # file: the built-in one), nothing written
    for text, now in (("-6\n", -6), ("-6 lines\n", 0)):
        os.makedirs(SD + "/system", exist_ok=True)
        with open(SD + "/system/frog2000-tear-trim", "w") as f:
            f.write(text)
        before = sd_files()
        q = run_player(core, "live-tear", args=args[:4] + ["--live=9", "--tear-check"], keep_sd=True)
        os.unlink(SD + "/system/frog2000-tear-trim")
        t = [dict(kv.split("=", 1) for kv in l.split()[1:] if "=" in kv) for l in q.stdout.splitlines()
             if l.startswith("tear step=")]
        ck.ok(q.rc == 0 and [x["step"] for x in t] == ["OFF"] + [str(i) for i in range(1, 14)] + ["A", "B"] and
              [int(x["trim"]) for x in t] == [now] + [now + 8 * (i - 7) for i in range(1, 14)] + [now, now] and
              [x["way"] for x in t] == ["2"] * 14 + ["1", "3"],
              "live: tear check, file %r: its steps and trims" % text, q.stdout[-900:])
        ck.ok(t and all(22 <= int(x["frames"]) <= 30 for x in t) and
              all(int(b["first"]) == int(a["first"]) + int(a["frames"]) for a, b in zip(t, t[1:])),
              "live: tear check: half a second of pictures a step", [x["frames"] for x in t])
        ck.ok({k: v for k, v in sd_files().items() if not k.startswith("system/frog2000-")} ==
              {k: v for k, v in before.items() if not k.startswith("system/frog2000-")}, "live: tear check: no save written")
    # a stall of 1 s in the first frame after the pause is reported too
    first = frames_after(r, "pause resume", 0)[0]["f"]
    r = run_player(core, "live-stall", args=args, env={"FROG_HOST_LATE": "%d-%d:1000000" % (first, first)})
    ck.ok(" gaps50=1 gaps=10" in r.stdout, "live: a stall right after the pause is a gap",
          [l for l in r.stdout.splitlines() if l.startswith("live fps=")])


def t_pausetick(core, ck):
    """The pause menu's tick (docs/design.md 5 "Menu tick"): the game's pictures and
    sound are those of the same pauses without moves, and all the device
    gets on top is the ticks.  "stuck": without a pacing trace the stand-in's
    queue never drains, as with an engine that does not run: the menu tries
    twice in a pause, then stays silent, and the game goes on."""
    keys = [(100, CHORD), (102, "0"), (260, "B"), (261, "0"), (300, CHORD), (302, "0"),
            (420, "B"), (421, "0")]
    # pause 1: four moves, each less than 2 s after the one before; pause 2: one
    moves = [(120, "DOWN"), (122, "0"), (140, "UP"), (142, "0"), (160, "DOWN"), (162, "0"),
             (256, "UP"), (258, "0"), (320, "DOWN"), (322, "0")]
    # frames at 44.1 kHz: 4 + 20 + 12 ms, out of silence 80 ms in front, not 4
    run, first = 176 + 882 + 529, 3528 + 882 + 529
    trace = "%s/%s/pausetick.trace" % (RES, core)
    os.makedirs(os.path.dirname(trace), exist_ok=True)
    with open(trace, "w") as f:
        f.write("1000 1000\n")
    for case, env, want, what in (
            ("paced", {"FROG_HOST_PACE": trace}, 2 * first + 3 * run, "five ticks, two out of silence"),
            ("stuck", {}, 3 * first, "two tries in pause 1, one in pause 2")):
        out = []
        for name, sc in (("ref", keys), ("moves", sorted(keys + moves))):
            wav = "%s/%s/pausetick-%s-%s.wav" % (RES, core, case, name)
            r = run_player(core, "pausetick-%s-%s" % (case, name), stop=300, script=script(*sc),
                           env=dict(env, FROG_HOST_WAV=wav))
            ck.ok(r.rc == 0 and len(marks_like(r, "pause resume")) == 2,
                  "%s, %s: exit 0, two pauses" % (case, name), r.rc)
            ck.ok(not marks_like(r, "host pcm write while stopped"),
                  "%s, %s: no write to a stopped stream" % (case, name))
            with open(wav, "rb") as f:
                out.append((r, f.read()[44:]))
            os.unlink(wav)
        (a, wa), (b, wb) = out
        fa, fb = ([(x["f"], x["vh"], x["ah"]) for x in r.frames] for r in (a, b))
        ck.ok(len(fa) >= 300 and fa == fb, "%s: every picture and sound of the core as without moves" % case,
              (len(fa), len(fb)))
        extra = (len(wb) - len(wa)) // 2
        ck.ok(extra == want, "%s: %s (%d frames more than without)" % (case, what, extra), want)
        # cut the ticks out again (a tick starts and ends with zeros, so where
        # exactly the cut falls in the zeros around it does not matter)
        n = 0
        while n < len(wa) and wa[n:n + 2] == wb[n:n + 2]:
            n += 2
        k = 0
        while k < len(wa) - n and wa[len(wa) - k - 2:len(wa) - k] == wb[len(wb) - k - 2:len(wb) - k]:
            k += 2
        mid, ins = wa[n:len(wa) - k], wb[n:len(wb) - k]
        at = ins.find(mid)
        while at % 2 and at >= 0:
            at = ins.find(mid, at + 1)
        ck.ok(at >= 0, "%s: the game's own sound is all there, unchanged, between the ticks" % case,
              (len(mid) // 2, len(ins) // 2))


def t_sega8(core, ck):
    """Master System and Game Gear in the Genesis player, with cartridges made
    here (cores/picodrive/test/mksmsrom.py, tools/pr-carts.py): the picture
    fills the screen without borders whatever its size, the two buttons and
    Pause arrive and nothing else, states and the battery are kept under the
    system's own name and number."""
    if core != "genesis":
        return
    carts = load_module("pr_carts", "tools/pr-carts.py")
    d = PD + "/test/sega8"
    os.makedirs(d, exist_ok=True)
    # frame (64 a phase of the cartridge) -> size of the picture
    sizes = {"sms": {40: (256, 192), 100: (256, 192), 360: (256, 224), 680: (256, 192)},
             "gg": {40: (160, 144), 100: (160, 144), 360: (160, 144), 680: (160, 144)}}
    for sysn in ("sms", "gg"):
        rom = "%s/phases.%s" % (d, sysn)
        subprocess.run([sys.executable, FROG2000 + "/cores/picodrive/test/mksmsrom.py", rom], check=True,
                       stdout=subprocess.DEVNULL)
        r = run_player(core, "sega8-" + sysn, rom=rom, system=sysn, ppm=",".join(map(str, sizes[sysn])),
                       script=quit_script(700), stop=1100)
        ck.ok(r.rc == 0 and marks_like(r, "quit"), "%s: runs, Quit Game exits 0" % sysn, r.rc)
        for f, want in sizes[sysn].items():
            fp = r.fb + "/frame-%06d.ppm" % f
            exp = expected_game(r, core, f)
            if not os.path.exists(fp) or exp is None:
                ck.ok(False, "%s: frame %d dumped" % (sysn, f))
                continue
            src = ppm_read(r.fb + "/src-%06d.ppm" % f)
            ck.ok(src[:2] == want, "%s: frame %d is %dx%d" % ((sysn, f) + want), src[:2])
            n = diff_count(ppm_read(fp), exp)
            ck.ok(n == 0, "%s: frame %d == stretch of the %dx%d source to the whole screen" % ((sysn, f) + src[:2]),
                  "%d px differ" % n)
            ck.ok(len(set(src[2])) > 4, "%s: frame %d has a picture" % (sysn, f))

        # a cartridge with a battery: buttons, a state, the memory
        rom = "%s/battery.%s" % (d, sysn)
        with open(rom, "wb") as f:
            f.write(carts.carts()["battery-sega." + sysn][1])
        r = run_player(core, "sega8-save-" + sysn, rom=rom, system=sysn, stop=900, script=script(
            (50, "A"), (56, "0"), (60, "B"), (66, "0"), (70, "START"), (76, "0"), (80, "SELECT"), (86, "0"),
            (90, "X"), (96, "0"), (100, "Y"), (106, "0"), (110, "L"), (116, "0"), (120, "R"), (126, "0"), (130, "UP"), (136, "0"),
            *saving(200), *quit_events(400)))
        ck.ok(r.rc == 0 and marks_like(r, "quit"), "%s battery: Quit Game exits 0" % sysn, r.rc)
        seen = 0
        for fr in r.frames:
            seen |= fr["core"]
        ck.ok(seen == JB["A"] | JB["B"] | JB["START"] | JB["UP"],
              "%s: only the D-pad, 1 (B), 2 (A) and Pause (Start) reach the core" % sysn, bin(seen))
        rs, rcrc = (int(x) for x in tool("romid", rom).split())
        for ext, kind in ((".sta", 2), (".sav", 1)):
            path = SD + "/save/%s/game%s" % (sysn, ext)
            h = ab_parse(path) if os.path.exists(path) else None
            ck.ok(h is not None and h["kind"] == kind and h["system"] == SYS_ID[sysn] and h["core"] == saved_as(core) and
                  h["rom_size"] == rs and h["rom_crc"] == rcrc,
                  "%s: %s is a sound save of system %d" % (sysn, ext, SYS_ID[sysn]),
                  {k: v for k, v in (h or {}).items() if k != "payload"})
            if ext == ".sav" and h:
                ck.ok(h["len"] == 32768 and carts.sound(h["payload"]) is None and h["payload"][4] == 1,
                      "%s: the cartridge finds its memory in the file as it left it" % sysn,
                      (h["len"], carts.sound(h["payload"])))
        r = run_player(core, "sega8-again-" + sysn, rom=rom, system=sysn, keep_sd=True, stop=700,
                       script=script((100, CHORD), (102, "0"), (105, "DOWN"), (106, "0"), (108, "A"), (109, "0"), *quit_events(300)))
        ck.ok(marks_like(r, "sram load ok") and marks_like(r, "state load ok") and r.rc == 0,
              "%s: the next start loads both" % sysn, r.marks[-12:])
        h = ab_parse(SD + "/save/%s/game.sav" % sysn)
        ck.ok(h and carts.sound(h["payload"]) is None and h["seq"] > 1, "%s: and they are sound after it" % sysn,
              h and (h["seq"], carts.sound(h["payload"]), h["payload"][:6]))


# a program for the Genesis: every picture for 768 pictures it reads the first pad eight times, as games do that know the
# pad with six buttons, and keeps what it heard in the battery memory, four bytes a picture (0: pressed)
PAD6 = """
46fc 2700  13fc 0001 00a1 30f1  33fc 8144 00c0 0004  41f9 00a1 0003  13fc 0040 00a1 0009  43f9 0020 0000  3e3c 02ff
frame: 3039 00c0 0004  0800 0003  6600 >frame
blank: 3039 00c0 0004  0800 0003  6700 >blank
10bc 0040 4e71 4e71 12d0  10bc 0000 4e71 4e71 12d0  10bc 0040 4e71 4e71  10bc 0000 4e71 4e71
10bc 0040 4e71 4e71  10bc 0000 4e71 4e71 12d0  10bc 0040 4e71 4e71 12d0  51cf >frame
loop: 60fe
"""


def t_pad6(core, ck):
    """The pad as a game of the Genesis sees it: Y, B, A are its A, B, C; L, X, R are X, Y, Z of the pad with six buttons.
    A game from before that pad (by the year and the devices in its header) gets one with three."""
    if core != "genesis":
        return
    carts = load_module("pr_carts", "tools/pr-carts.py")
    code, _ = carts.words(PAD6, 0x200)
    keys = ("Y", "B", "A", "L", "X", "R", "START", "SELECT")
    at = [(100 + 40 * i, 100 + 40 * i + 20) for i in range(len(keys))]
    for year, want in ((b"1994", ["A", "B", "C", "X", "Y", "Z", "Start"]), (b"1991", ["A", "B", "C", "Start"])):
        data = bytearray(carts.md())
        data[0x200:0x1000] = bytes(code).ljust(0xe00, b"\0")
        data[0x118:0x11c] = year
        rom = RES + "/pad6.bin"
        with open(rom, "wb") as f:
            f.write(data)
        r = run_player(core, "pad6-" + year.decode(), rom=rom, stop=900, script=script(
            *(e for k, (a, b) in zip(keys, at) for e in ((a, k), (b, "0"))), *quit_events(600)))
        h = ab_parse(SD + "/save/genesis/game.sav") if r.rc == 0 and os.path.exists(SD + "/save/genesis/game.sav") else None
        heard = []
        for i in range(0, 4 * 560, 4):
            high, low, third, more = h["payload"][i:i + 4] if h else (0xff,) * 4
            now = [n for n, b in (("B", high >> 4), ("C", high >> 5), ("A", low >> 4), ("Start", low >> 5)) if not b & 1]
            if not third & 15:      # the pad says that it has six
                now += [n for n, b in (("Z", more), ("Y", more >> 1), ("X", more >> 2), ("Mode", more >> 3)) if not b & 1]
            if now and now != heard[-1:]:
                heard.append(now if len(now) > 1 else now[0])
        heard = [n for i, n in enumerate(heard) if i == 0 or n != heard[i - 1]]
        ck.ok(heard == want, "a game of %s hears %s, in the order of Y, B, A, L, X, R, Start, and nothing of Select" % (
            year.decode(), ", ".join(want)), (r.rc, heard))


def t_refused(core, ck):
    """A game that the core does not take: the player ends with the status for "Could not load this game", writes the core's
    reason into the log on the card and no save."""
    if core != "genesis":
        return
    md = load_module("pr_carts", "tools/pr-carts.py").md()
    for name, at, text, why in (("32x", 0x100, b"SEGA 32X", "32X"), ("svp", 0x120, b"VIRTUA RACING", "SVP"),
                                ("start", 0x4, b"\0\0\2\1", "not a program")):
        rom = RES + "/refused.bin"
        with open(rom, "wb") as f:
            f.write(md[:at] + text + md[at + len(text):])
        reset_fixture()
        os.makedirs(SD + "/system")     # the log's directory
        r = run_player(core, "refused-" + name, rom=rom, stop=100, keep_sd=True)
        says = marks_like(r, "player core says=")
        ck.ok(r.rc == 2 and len(says) == 1 and why in says[0] and marks_like(r, "player exit status=2 reason=load"),
              "%s: exits 2 after the core's reason" % name, (r.rc, says, r.marks[-2:]))
        ck.ok(not os.path.exists(SD + "/save"), "%s: no save is written" % name)
        log = SD + "/system/frog2000-log.txt"
        said = [x for x in open(log).read().splitlines() if x.startswith("N v=1 ")] if os.path.exists(log) else []
        ck.ok(len(said) == 1 and re.match(r'N v=1 up=\d+ core=genesis rom=%08x says="[^"]*%s[^"]*"$'
                                          % (zlib.crc32(open(rom, "rb").read()), re.escape(why)), said[0]),
              "%s: the log on the card has the reason" % name, said)


def t_pce(core, ck):
    """PC Engine, with cartridges made here: every width of the picture fills
    the screen without borders; I, II, Run, Select and the D-pad arrive, and
    the other four with them (the core only hears those for Street Fighter
    II); states and the battery are kept under the system's own number, with
    the 2 KiB of a memory unit and the 32 KiB of Populous."""
    if core != "pce_fast":
        return
    carts = load_module("pr_carts", "tools/pr-carts.py")
    r = run_player(core, "pce-sizes", rom=PCE + "/wide.pce", ppm="0-199", script=quit_script(200), stop=600)
    ck.ok(r.rc == 0 and marks_like(r, "quit"), "runs, Quit Game exits 0", r.rc)
    seen = {}
    for f in range(200):
        exp = expected_game(r, core, f)
        if exp is None or not os.path.exists(r.fb + "/frame-%06d.ppm" % f):
            continue
        src = ppm_read(r.fb + "/src-%06d.ppm" % f)
        if len(set(src[2])) > 4 and seen.setdefault(src[:2], 0) < 3:
            seen[src[:2]] += 1
            n = diff_count(ppm_read(r.fb + "/frame-%06d.ppm" % f), exp)
            ck.ok(n == 0, "frame %d == stretch of the %dx%d source to the whole screen" % ((f,) + src[:2]),
                  "%d px differ" % n)
    ck.ok(set(seen) == {(256, 240), (352, 240), (512, 240)}, "pictures 256, 352 and 512 wide, always 240 high", seen)

    for kind, size in (("2k", 2048), ("32k", 32768)):
        rom = PCE + "/battery-%s.pce" % kind
        press = []
        for k, b in enumerate(("A", "B", "START", "SELECT", "X", "Y", "L", "R", "UP", "DOWN", "LEFT", "RIGHT")):
            press += [(50 + 10 * k, b), (56 + 10 * k, "0")]
        r = run_player(core, "pce-save-" + kind, rom=rom, stop=900, script=script(*press, *saving(200), *quit_events(400)))
        ck.ok(r.rc == 0 and marks_like(r, "quit"), "%s battery: Quit Game exits 0" % kind, r.rc)
        got = []
        for fr in r.frames:
            if fr["core"] and fr["core"] not in got:
                got.append(fr["core"])
        ck.ok(got == [JB[b] for b in ("A", "B", "START", "SELECT", "X", "Y", "L", "R", "UP", "DOWN", "LEFT", "RIGHT")],
              "%s: every button reaches the core as itself" % kind, got)
        rs, rcrc = (int(x) for x in tool("romid", rom).split())
        for ext, what in ((".sta", 2), (".sav", 1)):
            path = SD + "/save/pce/game" + ext
            h = ab_parse(path) if os.path.exists(path) else None
            ck.ok(h is not None and h["kind"] == what and h["system"] == 8 and h["core"] == saved_as(core) and
                  h["rom_size"] == rs and h["rom_crc"] == rcrc,
                  "%s: %s is a sound save of system 8" % (kind, ext), {k: v for k, v in (h or {}).items() if k != "payload"})
            if ext == ".sav" and h:
                ck.ok(h["len"] == size and carts.sound(h["payload"]) is None and h["payload"][4] == 1,
                      "%s: the game finds its memory in the file as it left it" % kind, (h["len"], carts.sound(h["payload"])))
        r = run_player(core, "pce-again-" + kind, rom=rom, keep_sd=True, stop=700,
                       script=script((100, CHORD), (102, "0"), (105, "DOWN"), (106, "0"), (108, "A"), (109, "0"), *quit_events(300)))
        ck.ok(marks_like(r, "sram load ok") and marks_like(r, "state load ok") and r.rc == 0,
              "%s: the next start loads both" % kind, r.marks[-12:])
        h = ab_parse(SD + "/save/pce/game.sav")
        ck.ok(h and carts.sound(h["payload"]) is None and h["seq"] > 1, "%s: and they are sound after it" % kind,
              h and (h["seq"], carts.sound(h["payload"]), h["payload"][:6]))

    # a game that saves nothing leaves no file: the core's empty memory is no save
    r = run_player(core, "pce-none", rom=PCE + "/wide.pce", script=quit_script(120), stop=500)
    ck.ok(r.rc == 0 and not sd_files(), "a game that does not save leaves nothing on the card", sd_files())


# ---------------------------------------------------------------- tone
def s16(v):
    return max(-32768, min(32767, v))


def folded(raw, n0, n1, acc):
    """The sound of the core from frame n0 to n1 as one channel behind the filter that takes a constant part away
    (frog_resample.h, frog_rs_set_dc), which starts at the first frame; and what the filter holds at the end."""
    out, x1 = [], None
    for i in range(n0, n1):
        x = (raw[2 * i] + raw[2 * i + 1]) >> 1
        a = acc + (x - (x if x1 is None else x1)) * 256
        a -= (a + (511 if a > 0 else 0)) >> 9
        x1, acc = x, a
        out.append(s16((a + 128) >> 8))
    return out, acc


def converted(x, rate, to, table):
    """The samples x at another rate: with a table of weights eight inputs for each output, the newest the one that has just
    come in, else straight lines from the first input on."""
    step, out, pos = ((rate << 16) + to // 2) // to, [], 0
    if table:
        x = [0] * 7 + x
        while (pos >> 16) + 8 <= len(x):
            i, w = pos >> 16, table[(pos & 65535) >> 9]
            out.append(s16((8192 + sum(a * b for a, b in zip(x[i:i + 8], w))) >> 14))
            pos += step
        return out
    while (pos >> 16) + 1 < len(x):
        i = pos >> 16
        out.append(x[i] + (((x[i + 1] - x[i]) * ((pos & 65535) >> 1)) >> 15))
        pos += step
    return out


def t_tone(core, ck):
    """What reaches the driver is the sound of the core at the driver's rate, sample for sample: behind a pause and behind Load
    State, computed again here.  32000 Hz goes through the table of weights (lib/src/frog_tone.c), every other rate
    through straight lines.  With the table the wave goes on behind a pause, but the one from before Load State does not.
    The free games of the other two cores are silent or too loud for this; the Super NES's sound takes the way of the
    NES's, which is seen by its rate, and the Game Boy Advance's that of the Game Boy's."""
    if core == "snes":
        r = run_player(core, "tone", stop=5)
        with open(r.wd + "/kmsg") as f:
            rate = re.search(r"stream ready .* rate=44100 core_rate=(\d+)", f.read())
        ck.ok(rate and rate.group(1) == "32000", "the core gives 32000 Hz, the rate of the table", rate and rate.group(1))
        return
    if core not in ("gambatte", "quicknes", "genesis", "pce_fast"):
        return
    base = "%s/%s/tone" % (RES, core)
    rom = ROMS + "/genesis/miniplanets_remix_rev04.bin" if core == "genesis" else None    # the other one is silent
    os.makedirs(os.path.dirname(base), exist_ok=True)
    r = run_player(core, "tone", stop=760, env={"FROG_HOST_WAV": base + ".wav", "FROG_HOST_RAW": base + ".raw",
                                                 "FROG_HOST_RATE_TRACE": "1"},
                   script=script((200, "START"), (206, "0"), (300, "A"), (306, "0"), *saving(400), (550, "RIGHT"), (690, "0"),
                                 (700, CHORD), (702, "0"), (705, "DOWN"), (706, "0"), (708, "A"), (709, "0")), rom=rom)
    ck.ok(r.rc == 0 and len(marks_like(r, "state save ok")) == 1 and len(marks_like(r, "state load ok")) == 1,
          "exit 0, one save, one load", (r.rc, marks_like(r, "state")))
    got = []
    for name, head in ((".raw", 0), (".wav", 44)):
        with open(base + name, "rb") as f:
            got.append(array.array("h", f.read()[head:]))
        os.unlink(base + name)
    raw, wav = got
    with open(r.wd + "/kmsg") as f:
        rate = int(re.search(r"stream ready .* rate=44100 core_rate=(\d+)", f.read()).group(1))
    ck.ok(rate == {"gambatte": 32768, "quicknes": 32000, "genesis": 53267, "pce_fast": 44100}[core],
          "the core's rate is the one this test knows", rate)
    with open(FROG2000 + "/lib/src/frog_tone.c") as f:
        table = [[int(v) for v in row.split(",")] for row in re.findall(r"^\t\{ (.*) \},$", f.read(), re.M)]
    table = table if rate == 32000 else None
    # the stand-in's queue never changes, so the rate control stays at one rate
    to = re.findall(r" rate=(\d+) ", r.stderr)
    to = int(max(set(to), key=to.count))
    ck.ok(not table or len(table) == 128 and all(len(w) == 8 for w in table), "the table has 128 places")
    begin, acc = 0, 0
    for nth, what in enumerate(("Save State", "Load State")):
        after = frames_after(r, "pause resume", nth)
        first = max([x["raw"] for x in r.frames if x["idx"] < after[0]["idx"]])
        _, acc = folded(raw, begin, first, acc)
        begin, held = first, acc
        acc = held if table and nth == 0 else 0
        want = converted(folded(raw, first, min(first + 6000, after[-1]["raw"]), acc)[0], rate, to, table)
        # the first 64 samples come up from silence; past half of the full loudness the player's limiter begins
        want = array.array("h", want[64:4064])
        loud = max(abs(v) for v in want)
        ck.ok(len(want) == 4000 and 100 < loud <= 16384, "%s: 4000 samples to compare, the loudest %d" % (what, loud), len(want))
        ck.ok(wav.tobytes().find(want.tobytes()) >= 0, "%s: they reach the driver as computed here (%d to %d Hz, %s; "
              "the filter held %d)" % (what, rate, to, "table of weights" if table else "straight lines", held))


TESTS = {
    "geometry": t_geometry, "roms": t_roms, "pause": t_pause, "input": t_input, "resume": t_resume,
    "state": t_state, "preview": t_preview, "slots": t_slots, "previewslow": t_previewslow, "sram": t_sram, "workram": t_workram,
    "firstcard": t_firstcard, "import": t_import, "battery": t_battery,
    "pausebatt": t_pausebatt, "autosave": t_autosave, "battedge": t_battedge,
    "badgepaths": t_badgepaths, "skip": t_skip, "exits": t_exits, "zip": t_zip,
    "bench": t_bench, "gepath": t_gepath, "pace": t_pace, "benchstate": t_benchstate,
    "live": t_live, "pausetick": t_pausetick, "tone": t_tone, "sega8": t_sega8, "pad6": t_pad6, "refused": t_refused, "pce": t_pce,
}


def main():
    global QUIET, PLAYER_OVERRIDE, RES
    cores, tests = [], []
    a = sys.argv[1:]
    while a:
        x = a.pop(0)
        if x == "--core":
            cores.append(a.pop(0))
        elif x == "--test":
            tests.append(a.pop(0))
        elif x == "--player":
            PLAYER_OVERRIDE = a.pop(0)
        elif x == "--results":
            RES = a.pop(0)
        elif x == "--quiet":
            QUIET = True
        else:
            print(__doc__)
            return 2
    cores = cores or list(CORES)
    tests = tests or list(TESTS)
    os.makedirs(RES, exist_ok=True)
    total = fails = skips = 0
    for core in cores:
        for t in tests:
            ck = Check()
            try:
                TESTS[t](core, ck)
            except Exception as ex:  # a crash of the checker is a failure
                import traceback
                ck.ok(False, "checker raised", traceback.format_exc())
            for ok, what, detail in ck.items:
                if ok == "info":
                    print("info %-14s %-10s %s  [%s]" % (core, t, what, detail), flush=True)
                    continue
                if ok == "skip":
                    skips += 1
                    print("SKIP %-14s %-10s %s (get it with: %s)" % (core, t, what, detail), flush=True)
                    continue
                if ok is None:
                    ok = True
                total += 1
                if not ok:
                    fails += 1
                if not ok or not QUIET:
                    print("%s %-14s %-10s %s%s" % ("ok  " if ok else "FAIL", core, t, what,
                          "" if ok else "  [%s]" % (detail,)), flush=True)
    print("player qemu tests: %d checks, %d failed%s" % (total, fails, ", %d tests skipped" % skips if skips else ""))
    return 1 if fails else 77 if skips and not total else 0


if __name__ == "__main__":
    sys.exit(main())

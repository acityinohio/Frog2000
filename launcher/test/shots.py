#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""launcher/test/shots.py [SHOTS_DIR]

Checks that every screenshot the launcher task requires exists in
$OUT/launcher/shots/ (written by run.py --mode host), is a 320x240 PNG, and
writes a labelled contact sheet of all of them to
$OUT/launcher/shots-sheet.png for review.  Exit 0 only when none is missing.
"""
import os
import sys

from PIL import Image, ImageDraw

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or \
    FROG2000 + "/build/out"

# name: what it shows (docs/design.md §5)
REQUIRED = [
    ("systems-1", "SYSTEMS with one system"),
    ("systems-7", "SYSTEMS with six systems + Benchmark = 7 rows of 28 px, footer 'A Open'"),
    ("systems-7-bench", "7 rows, Benchmark row selected (y 190..217), above the footer"),
    ("games-art-portrait", "game list with portrait art (300x420 PNG)"),
    ("games-art-landscape", "game list with landscape art (640x360 JPEG)"),
    ("games-art-square", "game list with square art"),
    ("games-art-alpha", "game list with RGBA art over the background"),
    ("games-art-none", "game list, art folder but no art for this game: placeholder"),
    ("games-noart", "game list without an art folder: placeholder"),
    ("games-art-broken", "corrupt art file: placeholder"),
    ("marquee-0", "long name at 0.4 s: cut with '..'"),
    ("marquee-1", "long name at 3.5 s: scrolled 90 px"),
    ("marquee-2", "long name in the 1 s pause at the end"),
    ("loading", "loading card"),
    ("bench-loading", "loading card of a benchmark job"),
    ("toast-exit2", "exit 2: Could not load this game"),
    ("toast-exit3", "exit 3: Emulator failed to start"),
    ("toast-exit4", "exit 4: The game stopped responding"),
    ("toast-exit127", "exit 127: Emulator missing"),
    ("toast-missing", "no player file: Emulator missing"),
    ("toast-noexec", "player not executable: Emulator missing"),
    ("toast-exit1", "exit 1: The emulator crashed"),
    ("toast-exit5", "exit 5: The emulator crashed"),
    ("toast-exit129", "exit 129 (128+SIGHUP from the fault handler): The emulator crashed"),
    ("toast-exit139", "exit 139 (128+SIGSEGV): The emulator crashed"),
    ("toast-kill9", "killed by SIGKILL: The emulator crashed"),
    ("toast-kill11", "killed by SIGSEGV: The emulator crashed"),
    ("toast-kill15", "killed by SIGTERM: The emulator crashed"),
    ("toast-segv", "NULL store (SIGSEGV), selection in the bottom row: toast moves up"),
    ("toast-bench-failed", "frogbench-run exit 1: The benchmark failed"),
    ("header-full", "battery 100%: 4 bars"),
    ("header-low", "LOW battery: red icon, 0 bars"),
    ("header-low-games", "LOW battery on the game list header"),
    ("header-critical", "CRITICAL: red, 0 bars"),
    ("header-cutoff", "CUTOFF: red, 0 bars"),
    ("header-unknown", "no valid sample: DIM outline with '?'"),
    ("nogames", "No games yet: where games go"),
    ("sdfail", "SD card not readable message"),
    ("bench-list", "Benchmark list (full width, no art)"),
    ("bench-list-marquee", "Benchmark list, long job name scrolling"),
    ("art-open", "first presented frame of a list: the selected game's art already shown"),
    ("ident-open", "list at open: file-name titles, placeholder while identifying, footer 'A Play  B Back'"),
    ("ident-smb-first", "the frame the cursor lands on a game with pack art: art shown at once"),
    ("ident-nes", "identified: No-Intro titles, sorted, duplicate titles keep their region"),
    ("ident-user-art", "user art in rom/nes/art wins over the art pack"),
    ("ident-noart", "identified game without art: the name panel"),
    ("ident-gb", "a Game Boy Color game in rom/gb, title and art from the GBC database/pack"),
    ("ident-genesis", "no art pack: titles from the database, the name wrapped at a space"),
]


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(OUT, "launcher", "shots")
    missing, bad = [], []
    for name, _ in REQUIRED:
        p = os.path.join(d, name + ".png")
        if not os.path.exists(p):
            missing.append(name)
            continue
        im = Image.open(p)
        if im.size != (320, 240):
            bad.append("%s %s" % (name, im.size))
    cols, cw, ch = 4, 330, 262
    rows = (len(REQUIRED) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * cw, rows * ch), (255, 255, 255))
    dr = ImageDraw.Draw(sheet)
    for i, (name, what) in enumerate(REQUIRED):
        x, y = (i % cols) * cw + 5, (i // cols) * ch
        p = os.path.join(d, name + ".png")
        dr.text((x, y + 2), "%s: %s" % (name, what[:52]), fill=(0, 0, 0))
        if os.path.exists(p):
            sheet.paste(Image.open(p).convert("RGB"), (x, y + 18))
    out = os.path.join(OUT, "launcher", "shots-sheet.png")
    sheet.save(out)
    for name, what in REQUIRED:
        print("%-8s %-20s %s" % ("MISSING" if name in missing else "ok", name, what))
    print("shots: %d required, %d missing, %d wrong size; sheet %s" % (len(REQUIRED), len(missing), len(bad), out))
    for b in bad:
        print("  wrong size: " + b)
    sys.exit(1 if missing or bad else 0)


if __name__ == "__main__":
    main()

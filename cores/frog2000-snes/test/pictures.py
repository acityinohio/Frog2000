#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/pictures.py RUN PETERLEMON: the pictures of PeterLemon/SNES against those its author put beside them.

RUN is run.c, built.  Each program of the folder PPU that has a PNG of the same name runs for a second; every dot
of its last picture must be that of the PNG.  Some need a button or a certain moment, some PNGs show a moment that
was not found: see BUTTONS, ANY and NOT_FOUND.
"""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image

BUTTONS = {"MosaicMode3": ["-b", "30:0010"], "InterlaceScroll": ["-b", "30:0800", "-b", "32:0"]}	# R; up
ANY = {"MosaicMode3": 200, "WaveHDMA": 330, "InterlaceScroll": 60}	# one picture of so many must be the one
NOT_FOUND = {
    "InterlaceFont": "the PNG has the text at another height",
    "InterlaceMoogle": "the PNG has a few other shades of the same colours",
    "MosaicMode5": "the PNG has blocks of 8 dots and 16 lines; the description says as high as wide",
    "RotZoom": "the PNG is turned and zoomed with buttons",
    "StarWars": "the PNG shows another moment",
    "WindowMultiHDMA": "the PNG is scrolled with buttons",
}
ROWS, SIZE = 478, 478 * 1025


def pictures(run, rom, frames, more):
    with tempfile.NamedTemporaryFile() as f:
        subprocess.run([run, rom, "-n", str(frames), "-v", f.name, *more], check=True, stdout=subprocess.DEVNULL)
        raw = np.fromfile(f.name, "u1").reshape(-1, SIZE)
    for p in raw[::-1]:
        c = p[: ROWS * 1024].view("<u2").reshape(ROWS, 512)
        b = p[ROWS * 1024 :][:, None, None].astype(int)
        c = np.stack([c & 31, c >> 5 & 31, c >> 10 & 31], 2).astype(int)
        yield (c << 3 | c >> 2) * (b + 1) // 16 * (b > 0)	# the brightness works finer than 5 bits


def check(run, rom):
    name = os.path.basename(rom)[:-4]
    want = np.asarray(Image.open(rom[:-4] + ".png").convert("RGB")).astype(int)
    want = want[-224:] if len(want) < 300 else want		# one has a line more at the top
    want = want.repeat(448 // len(want), 0).repeat(512 // want.shape[1], 1)
    best = None
    for i, got in enumerate(pictures(run, rom, ANY.get(name, 60), BUTTONS.get(name, []))):
        if i and name not in ANY:
            break
        # the PNGs make 8 bits of 5 in more than one way: the same 5 bits are the same, and so is what is as near as 2
        n = int(((got[:448] >> 3 != want >> 3) & (abs(got[:448] - want) > 2)).any(2).sum())
        best = n if best is None else min(best, n)
        if not n:
            break
    return name, best


def main():
    run, top = sys.argv[1:]
    roms = [os.path.join(d, f) for d, _, fs in os.walk(os.path.join(top, "PPU")) for f in fs
            if f.endswith(".sfc") and f[:-4] + ".png" in fs]
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        got = sorted(pool.map(lambda r: check(run, r), roms))
    equal = [n for n, d in got if not d]
    wrong = [(n, d) for n, d in got if d and n not in NOT_FOUND]
    for n, d in wrong:
        print("  WRONG %s: %d of 229376 dots are not those of the PNG" % (n, d))
    print("pictures of PeterLemon/SNES: %d of %d are the author's own, dot by dot; %d cannot be compared"
          % (len(equal), len(got), len(got) - len(equal) - len(wrong)))
    return bool(wrong) or not equal


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/fx.py RUN PETERLEMON: the 58 programs for the Super FX of PeterLemon/SNES against the PNGs beside them.

RUN is run.c, built with the chips.  31 programs do an instruction with many registers, write PASS or FAIL for each,
and stop at the first FAIL; 27 draw a dot, lines or an area with 4, 16 or 256 colours and in the three heights.  The
last picture must be that of the PNG, dot by dot.

The author runs them on a console, but with a cartridge that has a copy of the chip.  In one thing the descriptions of
the real one say something else: FMULT with R4 as its destination leaves it unchanged.  So that program begins this
one test with what it wants to see at its end.
"""
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image

R4 = bytes.fromhex("f4ffff f60000 249f"), bytes.fromhex("f40000 f60000 249f")	# IWT R4; IWT R6; WITH R4; FMULT


def check(run, rom):
    want = np.asarray(Image.open(rom[:-4] + ".png").convert("RGB")).astype(int)
    want = want.repeat(448 // len(want), 0).repeat(512 // want.shape[1], 1)
    data = open(rom, "rb").read()
    if rom.endswith("GSUFMULT.sfc"):
        assert data.count(R4[0]) == 1
        data = data.replace(*R4)
    with tempfile.TemporaryDirectory() as d:
        open(d + "/rom", "wb").write(data)
        frames = "700" if "GSUTest" in rom else "120"
        subprocess.run([run, d + "/rom", "-n", frames, "-p", d + "/ppm"], check=True, stdout=subprocess.DEVNULL)
        got = np.asarray(Image.open(d + "/ppm")).astype(int)
    if rom.endswith("256x192PlotPixel.sfc"):	# their PNGs are older than the programs, which darken two lines more at the top
        got[34:38] = want[34:38]
    # the PNGs make 8 bits of 5 in more than one way: the same 5 bits are the same, and so is what is as near as 2
    return os.path.basename(rom), int(((got[:448] >> 3 != want >> 3) & (abs(got[:448] - want) > 2)).any(2).sum())


def main():
    run, top = sys.argv[1:]
    roms = sorted(os.path.join(d, f) for d, _, fs in os.walk(os.path.join(top, "CHIP", "GSU")) for f in fs if f.endswith(".sfc"))
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        got = list(pool.map(lambda r: check(run, r), roms))
    for n, d in got:
        if d:
            print("  WRONG %s: %d of 229376 dots are not those of the PNG" % (n, d))
    print("programs of PeterLemon/SNES for the Super FX: %d of %d show the author's own picture" % (sum(not d for _, d in got), len(got)))
    return len(got) != 58 or any(d for _, d in got)


if __name__ == "__main__":
    sys.exit(main())

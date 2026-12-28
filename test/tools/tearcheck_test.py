#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tearcheck_test.py [film]: the player's test picture and tearfilm.py's idea
of it are the same (every step, 256 frames), and the steps are as told.
film: also four short made-up films (tearsim.py) whose hidden offsets
tearfilm.py must find within 2 lines (about 6 minutes): 60 and 240 pictures a
second; an upright phone in a dark room, 120 pictures a second played at 30,
five seconds of something else first, the right edge of the screen outside the
film; and one with a fifth of the screen, and with it the step code, outside."""
import ctypes as ct
import glob
import os
import subprocess
import sys
import tempfile
import time

import numpy as np

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import tearfilm as TF  # noqa: E402

F = os.path.join(HERE, "..", "..")
OUT = os.environ.get("FROG2000_OUT", FROG2000 + "/build/out")
fails = 0


def check(ok, what):
    global fails
    fails += not ok
    print(("ok   " if ok else "FAIL ") + what)


def main():
    d = tempfile.mkdtemp(prefix="tearcheck")
    so = d + "/t.so"
    subprocess.check_call(["gcc", "-O2", "-Wall", "-Wextra", "-shared", "-fPIC", "-I" + F + "/lib/include", "-I" + F + "/lib/src",
                           "-I" + OUT + "/lib/gen", F + "/player/tearcheck.c", F + "/lib/src/frog_draw.c"] + glob.glob(OUT + "/lib/gen/*.c") + ["-o", so])
    L = ct.CDLL(so)
    L.tearcheck_label.restype = ct.c_char_p
    px = np.zeros((240, 320), np.uint16)
    p = px.ctypes.data_as(ct.c_void_p)
    st = TF.steps(-6)
    check(TF.STEPS == len(st) == 16 and all(L.tearcheck_label(i + 1).decode() == n and
          (t is None or L.tearcheck_trim(i + 1, -6) == t) for i, (n, t) in enumerate(st)), "16 steps, their names and trims")
    check([L.tearcheck_way(i) for i in range(17)] == [2] * 15 + [1, 3], "A is drawn in one list, B the third way, all others as in play")
    L.tearcheck_step.argtypes = [ct.c_uint64, ct.c_uint]
    total = int(TF.WARN_S + TF.STEPS * TF.STEP_S)
    at = [L.tearcheck_step(int((TF.WARN_S + (i + 0.5) * TF.STEP_S) * 1e6), total) for i in range(TF.STEPS)]
    check(at == list(range(1, 17)) and L.tearcheck_step(1999999, total) == 0 and L.tearcheck_step(10**9, total) == 16,
          "%d s: two for the warning, %.1f a step" % (total, TF.STEP_S))
    b, bad = TF.bars(), 0
    L.tearcheck_draw(p, 0, 0)
    check(len(np.unique(px)) >= 4, "the warning is drawn")
    for f in range(0, 300):
        s = f % 16 + 1
        L.tearcheck_draw(p, f, s)
        lum = (px >> 11) / 31.0
        w = np.roll(b, -TF.SPEED * f)[:320]
        ref = TF.overlay(np.tile(w.astype(np.float32), (240, 1)), np.full((240, 320), f), s)
        x, y, ww, h = TF.PLATE
        ref[y:y + h, x:x + ww] = lum[y:y + h, x:x + ww]     # the digits
        bad += int(((lum > 0.5) != (ref > 0.5)).sum())
    check(bad == 0, "300 frames: bars, codes and marks alike (%d pixels differ)" % bad)
    if "film" in sys.argv[1:]:
        jobs = []
        for name, off, args in (("60", 5.0, ["--fps", "60", "--step", "2.2", "--exposure", "0.0166", "--lost", "A"]),
                                ("240", -6.0, ["--fps", "240", "--step", "2.2"]),
                                ("phone", -4.0, ["--fps", "120", "--file-fps", "30", "--step", "2.2", "--size", "480x854",
                                                 "--cut", "right=0.05", "--gain", "1.8", "--noise", "8", "--lead", "5"]),
                                ("cut", 5.0, ["--fps", "60", "--step", "2.2", "--size", "480x854", "--cut", "right=0.2"])):
            while sum(j[3].poll() is None for j in jobs) >= 3:
                time.sleep(1)
            jobs.append((name, off, args, subprocess.Popen(
                "nice python3 '%s/tearsim.py' '%s/%s.mp4' --offset %s %s && nice python3 '%s/tearfilm.py' '%s/%s.mp4' --step 2.2%s"
                % (HERE, d, name, off, " ".join(args), HERE, d, name, " --every 2" if name == "240" else ""),
                shell=True, stdout=open(d + "/" + name + ".txt", "wb"))))
        for name, off, args, j in jobs:
            j.wait()
            t = open(d + "/" + name + ".txt").read()
            got = [l for l in t.splitlines() if l.startswith("the picture is ")]
            v = float(got[0].split()[3]) if got else 99
            miss = [l.split(",")[0] for l in t.splitlines() if l.endswith("ITS PIECES ARE MISSING")]
            check(miss == (["A"] if "--lost" in args else []), "film at %s: pieces missing in %s" % (name, miss))
            check(j.returncode == 0 and abs(v - off) <= 2, "film at %s: hidden %+.1f lines, found %+.2f" % (name, off, v))
    subprocess.call(["rm", "-rf", d])
    print("tearcheck: %d failed" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

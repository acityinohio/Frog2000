#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""worst.py QEMU PLUGIN PROGRAM FRAME DIR SCENE: for train.sh with WORST=DIR.  Plays SCENE (train.sh says what that is),
counts for each picture how often PROGRAM misses in the instruction cache (PLUGIN: tools/pr-cost.c, FRAME: the address
of pr_frame()), and saves states that come shortly before the worst pictures, as scenes for the next training.

Some pictures are rare and dear: a game that changes colours or registers in every line of a title lets the painter go
through nearly all its code 200 times.  If the places know nothing of that, such a picture can take three times as
long, and scenes that were only taken from the middle of a game do not show it.
"""
import os
import struct
import subprocess
import sys

qemu, plugin, program, frame, folder, scene = sys.argv[1:]
PICTURES, MISSES = int(os.environ.get("PICTURES", "1500")), int(os.environ.get("MISSES", "8000"))
MOST, APART = 3, 90                     # so many states of a scene, and so many pictures between them
BEFORE = 4                              # train.sh looks at the pictures 4, 11, 18 and 25 behind a state
name, kind = os.path.splitext(scene)
if not os.path.exists(name + ".game"):
    name = os.path.splitext(name)[0]
with open(name + ".game") as f:
    game = f.read().strip()
script = scene if kind == ".boot" else name + ".pad"
pads = []
if os.path.exists(script):
    with open(script) as f:
        pads = [(int(a), b) for a, b in map(str.split, filter(str.strip, f))]
start = ["nice", "setarch", "-R", qemu, "-cpu", "24Kc"]
play = [program, game] + [f"--script={script}"] * bool(pads) + [f"--load={scene}"] * (kind != ".boot")


def state(at):
    """the state before this picture: an S record of tools/pr-run.c"""
    out = subprocess.run([*start, *play, f"--frames={at + 1}", f"--save={at}"], capture_output=True, check=True).stdout
    i = 0
    while i < len(out):
        _, what, _, size = struct.unpack_from("<4I", out, i)
        if chr(what & 255) == "S":
            return out[i + 16:i + 16 + size]
        i += 16 + size
    sys.exit(f"{scene}: no state")


out = subprocess.run([*start, "-plugin", f"{plugin},frame={frame},skip=0,n={PICTURES}", "-d", "plugin", *play,
                      "--quiet", f"--frames={PICTURES + 2}"], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE).stderr
counts = [l.split() for l in out.decode(errors="replace").split("\n") if l.startswith("F ")]
if not counts:
    sys.exit(f"{scene}: does not run")
take = []
for misses, at in sorted(((int(c[5]), int(c[1]) - BEFORE) for c in counts), reverse=True):
    if misses <= MISSES or len(take) == MOST:
        break
    if at >= 0 and all(abs(at - t) >= APART for t in take):
        take.append(at)
        new = os.path.join(folder, f"{os.path.basename(name)}-{kind[1:]}{at}")
        with open(new + ".st", "wb") as f:
            f.write(state(at))
        with open(new + ".game", "w") as f:
            f.write(game + "\n")
        with open(new + ".pad", "w") as f:
            f.writelines(f"0 {b}\n" for a, b in [p for p in pads if p[0] <= at][-1:])
            f.writelines(f"{a - at} {b}\n" for a, b in pads if a > at)
        print(f"{new}.st: {misses} misses")

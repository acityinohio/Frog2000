#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present_games.py: plays whole games in this core and in the present one with the same buttons and says how alike the pictures are.

  present_games.py LIST... [--games DIR] [--seconds N] [--seed N] [--only TEXT] [--sheets DIR] [--note]

LIST is a scene, or a folder with scenes: text files that somebody keeps outside of this repository, together with the games.  This file
knows no game by name.  A scene is NAME-SCENE.txt with lines "word: value":

  game: file name of the game, looked for in --games
  frame: number of the picture (from 0) after which the scene begins: there the game is in play
  play: run, fight, fly, walk, race or pinball: which buttons are useful from then on
  buttons: FRAME:MASK ..., as "run -b" takes them; what leads from power on to the scene
  seed: another choice of buttons than --seed
  same: how many of 100 pictures were the same, dot for dot, when somebody last looked at the scene (--note writes it)
  known: why the present core shows something else here, if somebody has found out

What is done for each scene:
1. Both cores start from power on, press these buttons and then others for --seconds, by chance but always the same ones, with a pause now and
   then.  Every fifth picture is looked for among those of the other core that are up to 40 pictures away (loading does not take equally long).
2. Sooner or later the two play apart: one is a picture ahead when a button comes, and the player falls into another hole.  So each piece of 8 dots
   side by side in our pictures is looked for in every third picture of the present core, wherever it lay there.  A piece that never appeared
   there is strange: another place of the game, or a fault.  The pictures with the most strange pieces are the ones to look at (--sheets).
3. The game must not stand still or stay black for 10 seconds while the present core moves, and the size of its picture must be one that the
   present core shows, too.
4. A state taken in the scene and loaded again changes nothing, and with "-f 1" the same place is reached (its picture is there within 40).

"different" is a scene that fails in 3 or 4, that has a picture with more than a quarter of strange pieces though the rest is like one of the
present core, or that has fewer pictures that are the same than its line "same" says.  Both cores do the same each time, so that number is exact; it
belongs to 60 seconds and the seed 1.  Not each of these is a fault, and not each fault is found: the pictures have to be looked at.  Tried
with seven planted mistakes (cells not mirrored, priority of sprites lost, window without end, sprites one dot to the right, only 32 sprites,
line scroll one line late, a bit of blue lost) in three scenes: "same" finds all seven, the strange pieces
alone only two of the first six.  A scene takes 15 to 30 seconds.

Needs what present.py needs, and python3-pil for --sheets.
"""
import argparse
import os
import random
import struct
import subprocess
import sys
import tempfile
from collections import OrderedDict

import numpy as np

import present
from present import A, B, C, DOWN, LEFT, RIGHT, START, UP, X, Y, Z

STEP, WINDOW = 5, 40
KINDS = {   # directions and buttons, each taken with the same chance
    "run": ([RIGHT] * 7 + [LEFT] * 2 + [DOWN, 0], [0, A, B, C, B, C]),
    "fight": ([RIGHT] * 4 + [LEFT] * 3 + [DOWN, UP, UP | RIGHT, DOWN | RIGHT, DOWN | LEFT, 0], [0, A, B, C, A, B, C, X, Y, Z]),
    "fly": ([UP, DOWN, LEFT, RIGHT, UP | RIGHT, DOWN | RIGHT, UP | LEFT, DOWN | LEFT, 0], [B, A | B, C, B, A, B | C]),
    "walk": ([UP, DOWN, LEFT, RIGHT, 0], [0, 0, 0, C, A, B]),
    "race": ([0, 0, LEFT, RIGHT], [B, B, B, B, A, C, B | C]),
    "pinball": ([0, LEFT, RIGHT, DOWN], [A, B, C, 0]),
}

# The present core shows the 15 steps of a colour (md_picture) as these of 31, found by counting dots in pictures that were the same
SHOWN = [0, 4, 6, 8, 10, 12, 14, 16, 17, 19, 21, 23, 25, 27, 29]
STEPS = np.array([min(range(15), key=lambda s: abs(SHOWN[s] - v)) for v in range(32)])
CODES = np.arange(65536)
CODES = (STEPS[CODES >> 11] | STEPS[CODES >> 6 & 31] << 4 | STEPS[CODES & 31] << 8).astype("<u2")


def scene(name):
    s = {"file": name, "name": os.path.splitext(os.path.basename(name))[0], "play": "run", "frame": "0", "buttons": "", "known": ""}
    with open(name) as f:
        for line in f:
            k, _, v = line.partition(":")
            if line[0] != "#" and v:
                s[k.strip()] = v.strip()
    s["frame"] = int(s["frame"])
    s["buttons"] = [(int(f), int(m, 16)) for f, m in (b.split(":") for b in s["buttons"].split())]
    return s


def play(kind, at, pictures, seed):
    """useful buttons by chance: pairs (frame, mask)"""
    r, events, end, pause = random.Random(seed), [], at + pictures, at + 600
    where, what = KINDS[kind]
    while at < end:
        if at >= pause:         # pause for a second
            events += [(at, 0), (at + 8, START), (at + 14, 0), (at + 64, START), (at + 70, 0)]
            at, pause = at + 90, at + 900
        way, button, hold = r.choice(where), r.choice(what), r.choice([12, 20, 30, 45, 70])
        for k in range(0, hold, 15):            # presses again while the direction stays
            events += [(at + k, way | button), (at + k + 8, way)] if hold >= 30 else [(at + k, way | button)]
        at += hold
    return [e for e in events if e[0] < end]


def ours(game, frames, buttons, more=(), start=(0, None)):
    """the pictures of this core, one after the other: numbers as in md_picture.  start: from the picture with this number on, and the state
    that was taken before it"""
    # run takes 256 pairs, so a long play is done in parts that go on from a state
    at, state = start
    with tempfile.TemporaryDirectory() as d:
        while at < frames:
            part = [b for b in buttons if b[0] >= at][:200]
            end = min(part[-1][0], frames) if len(part) == 200 else frames
            held = [m for f, m in buttons if f < at][-1:]
            cmd = [present.RUN, game, "-n", str(end - at), "-v", "/dev/stdout"]
            if state:
                cmd += ["-l", state]
            for f, m in [(at, m) for m in held] + [b for b in part if b[0] < end]:
                cmd += ["-b", "%d:%x" % (f - at, m)]
            for k in range(0, len(more), 2):        # the frames in more count from power on
                f, _, rest = more[k + 1].partition(":")
                if more[k] not in ("-s", "-o"):
                    cmd += more[k:k + 2]
                elif at <= int(f) < end:
                    cmd += [more[k], str(int(f) - at) + (":" + rest if rest else "")]
            if end < frames:
                cmd += ["-o", "%d:%s/t" % (end - at - 1, d)]
            p = subprocess.Popen(cmd, stdout=subprocess.PIPE, bufsize=1 << 20)
            try:
                while True:
                    head = p.stdout.read(4)
                    if len(head) < 4:
                        break
                    w, h = struct.unpack("<HH", head)
                    yield np.frombuffer(p.stdout.read(2 * w * h), "<u2").reshape(h, w)
            finally:
                p.stdout.close()
                if p.wait() > 0:
                    raise RuntimeError("this core gave up")
            if end < frames:
                state = d + "/s"
                os.replace(d + "/t", state)
            at = end


def theirs(game, frames, buttons):
    """the same for the present core"""
    with tempfile.NamedTemporaryFile("w", suffix=".script", delete=False) as f:
        f.write("0 0\n")
        for at, m in buttons:
            f.write("%d %x\n" % (at, sum(1 << present.LIBRETRO[k] for k in present.LIBRETRO if m & k)))
    p = subprocess.Popen(["setarch", "-R", present.QEMU, "-cpu", "24Kc", present.PRESENT, game, "--frames=%d" % frames, "--script=" + f.name],
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, bufsize=1 << 20)
    last = None
    try:
        while True:
            head = p.stdout.read(16)
            if len(head) < 16:
                break
            _, kind, a, n = struct.unpack("<4I", head)
            data = p.stdout.read(n)
            if chr(kind & 255) == "V":
                last = CODES[np.frombuffer(data, "<u2").reshape(a & 0xffff, -1)[:, :a >> 16]]
            if chr(kind & 255) in "VD" and last is not None:
                yield last
    finally:
        p.stdout.close()
        p.wait()
        os.unlink(f.name)


def like(a, b):
    return float((a == b).mean()) if a is not None and b is not None and a.shape == b.shape else 0.0


def drawn_like(a, b):
    """the same, but only for the dots that are not of the commonest colour: two dark pictures are not alike because they are dark"""
    if a.shape != b.shape:
        return 0.0
    m = (a != np.bincount(a.ravel()).argmax()) | (b != np.bincount(b.ravel()).argmax())
    return float((a == b)[m].mean()) if m.any() else 1.0


def pieces(p, every):
    """a number for each 8 dots side by side that are not all of one colour"""
    n = p.astype(np.uint64)
    total, plain = np.zeros((p.shape[0], p.shape[1] - 7), np.uint64), np.ones((p.shape[0], p.shape[1] - 7), bool)
    for k in range(8):
        part = n[:, k:p.shape[1] - 7 + k]
        total = total * np.uint64(0x9e3779b97f4a7c15) + part + np.uint64(1)
        plain &= part == n[:, :p.shape[1] - 7]
    total ^= total >> np.uint64(29)
    return (total[~plain][::every] & np.uint64(0x7ffffff)).astype(np.int64)


def rgb(p):
    return np.dstack([(p >> s & 15) * 17 for s in (0, 4, 8)]).astype("u1")


def look(s, args):
    """plays one scene; returns (good, text)"""
    from_, frames = s["frame"], s["frame"] + args.seconds * 60
    game = os.path.join(args.games, s["game"])
    buttons = s["buttons"] + play(s["play"], from_ + 1, args.seconds * 60, int(s.get("seed", args.seed)))
    early, room = max(0, from_ - 2 * WINDOW), tempfile.TemporaryDirectory()
    mine = ours(game, frames + WINDOW, buttons, ["-o", "%d:%s/early" % (early, room.name)])
    ring, at, shift, asked = OrderedDict(), -1, 0, -99
    seen = np.zeros(1 << 27, bool)
    alike, samples, sizes, pairs, last, still, black, most, moved = [], [], set(), [], None, 0, 0, [0, 0], None
    for i, p in enumerate(theirs(game, frames, buttons)):
        while at < i + WINDOW:
            q = next(mine, None)
            if q is None:
                break
            at += 1
            ring[at] = q
        while next(iter(ring)) < i - WINDOW:
            ring.popitem(last=False)
        sizes.add(p.shape)
        if i > from_ - 2 * WINDOW and i % 3 == 0:     # not every second one: some games show things in every second picture
            seen[pieces(p, 1)] = True
        if i % STEP:
            continue
        best = like(ring.get(i + shift), p)
        if best < .995 and (not alike or alike[-1][1] > .9 or i - asked >= 60):
            asked = i
            for k in sorted(range(-WINDOW, WINDOW + 1), key=lambda k: abs(k - shift)):
                q = ring.get(i + k)
                if q is not None and q.shape == p.shape and like(q[::16], p[::16]) > best - .03 and like(q, p) > best:
                    best, shift = like(q, p), k
        alike.append((i, best, shift))
        q = ring.get(i + shift if best > .6 else i)
        if q is None:
            continue
        if i > from_ and best < .97:
            samples.append((i, q.shape, pieces(q, 7), drawn_like(q, p)))
        if i % 60 == 0:
            # stands still, or is black, while the other one is not
            move = moved is not None and like(moved, p) < .999
            still = still + 1 if last is not None and like(last, q) == 1 and move else 0
            black = black + 1 if not q.any() and p.any() else 0
            most, last, moved = [max(most[0], still), max(most[1], black)], q, p
            pairs.append((i, q, p))
    mine.close()
    strange = [(float((~seen[h]).mean()) if len(h) > 200 else 0., i) for i, _, h, _ in samples]
    before = [a for a in alike if 120 < a[0] <= from_]
    after = [a for a in alike if a[0] > from_]
    apart = next((a[0] for k, a in enumerate(alike[:-6]) if max(b[1] for b in alike[k:k + 6]) < .97), None)
    same = 100 * np.mean([a[1] > .99999 for a in alike])
    worst = max(strange, default=(0., 0))
    # in the same place, and twice in a row: a level of a fade to black that the present core skips is no fault
    here = max([min(strange[k], strange[k + 1]) for k in range(len(samples) - 1) if samples[k + 1][0] == samples[k][0] + STEP
                and min(samples[k][3], samples[k + 1][3]) > .5], default=(0., 0))
    bad = []
    if max(most) >= 10:
        bad.append("%s for %d s" % ("black" if most[1] >= 10 else "still", max(most)))
    if {q for _, q, _, _ in samples} - sizes:
        bad.append("a size that the present core never shows")
    if here[0] > 1 / 4:
        bad.append("strange pieces at %d" % here[1])
    if s.get("same") and args.seconds == 60 and args.seed == 1 and same < float(s["same"]) - 1:
        bad.append("fewer the same than %s%%" % s["same"])
    if args.note:
        with open(s["file"]) as f:
            lines = [line for line in f if not line.startswith("same:")]
        with open(s["file"], "w") as f:
            f.writelines(lines + ["same: %.1f\n" % same])
    bad += states(game, s, buttons, (early + 1, room.name + "/early"))
    room.cleanup()
    text = "same %5.1f%%  before %5.1f%%  play %5.1f%% alike, %s, shift %+d; strange %.0f%% at %d, in the same place %.1f%% at %d" % (
        same, 100 * np.mean([a[1] for a in before] or [1]), 100 * np.mean([a[1] for a in after] or [0]),
        "apart from %d" % apart if apart is not None else "never apart", alike[-1][2], 100 * worst[0], worst[1], 100 * here[0], here[1])
    if args.sheets:
        sheet(os.path.join(args.sheets, s["name"] + ".png"), pairs, dict((i, p) for p, i in strange), from_)
    return not bad or bool(s["known"]), text + "".join("; " + b for b in bad) + ("  (known: %s)" % s["known"] if bad and s["known"] else "")


def states(game, s, buttons, early):
    """a state in the scene, and the Z80 without its slices"""
    at, bad = s["frame"], []
    plain = list(ours(game, at + 180, buttons, (), early))
    again = list(ours(game, at + 180, buttons, ["-s", str(at)], early))
    if any(like(a, b) < 1 for a, b in zip(plain, again)):
        bad.append("a state changes the play")
    for fine in ours(game, at + 1, buttons, ["-f", "1"]):
        pass
    if max(like(fine, p) for p in plain[:3 * WINDOW]) < .9:
        bad.append("another place with -f 1")
    return bad


def sheet(name, pairs, strange, from_):
    """ours over theirs, a pair each four seconds of play, and the pairs with the most strange pieces"""
    from PIL import Image, ImageDraw
    pairs = [p for p in pairs if p[0] > from_ - 120]
    top = sorted(pairs, key=lambda p: -strange.get(p[0], 0))[:4]
    pairs = sorted(pairs[::4] + [p for p in top if all(p is not q for q in pairs[::4])], key=lambda p: p[0])
    im = Image.new("RGB", (8 * 192, (len(pairs) + 7) // 8 * 280))
    draw = ImageDraw.Draw(im)
    for k, (i, q, p) in enumerate(pairs):
        x, y = k % 8 * 192, k // 8 * 280
        im.paste(Image.fromarray(rgb(q)).resize((190, 134)), (x, y))
        im.paste(Image.fromarray(rgb(p)).resize((190, 134)), (x, y + 135))
        draw.text((x + 2, y + 268), "%d  strange %.0f%%" % (i, 100 * strange.get(i, 0)), fill="yellow")
    im.save(name)


def main():
    a = argparse.ArgumentParser(usage=__doc__.split("\n\n")[1].strip())
    a.add_argument("list", nargs="+")
    a.add_argument("--games", default=".")
    a.add_argument("--seconds", type=int, default=60)
    a.add_argument("--seed", type=int, default=1)
    a.add_argument("--only", default="")
    a.add_argument("--sheets")
    a.add_argument("--note", action="store_true")
    a = a.parse_args()
    names = []
    for n in a.list:
        names += sorted(os.path.join(n, f) for f in os.listdir(n) if f.endswith(".txt")) if os.path.isdir(n) else [n]
    present.need_run()
    if a.sheets:
        os.makedirs(a.sheets, exist_ok=True)
    count = wrong = 0
    for s in map(scene, names):
        if "game" not in s or a.only.lower() not in s["name"].lower():
            continue
        good, text = look(s, a)
        count, wrong = count + 1, wrong + (not good)
        print("%s %-28s %s" % ("    " if good else "BAD ", s["name"], text), flush=True)
    print("%d compared, %d different" % (count, wrong))
    return wrong > 0 or not count


if __name__ == "__main__":
    sys.exit(main())

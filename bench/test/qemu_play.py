#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench/test/qemu_play.py: states.fbench (gameplay from save states)
on the QEMU SF2000 board, with your own games and states.

    qemu_play.py RUNDIR --card=TREE --roms=DIR --states=DIR [--tree=TREE ...]
                 [--expect=FILE] [--keep-image]

TREE is an unpacked Frog2000 card (mksd.sh output: bios/BISRV.ASD, the
players, bench/bin with frogbench-run, states.fbench); further --tree dirs are laid
over it in order (newer binaries, another states.fbench).  DIR for --roms
holds the four games under the names states.fbench uses ("Star Fox.smc",
...), --states the four pause-menu states ("Star Fox.sta", ...), saved with
the core that the card has (it refuses those of another core); they are
copied into the image only (rom/snes/, save/snes/), never into a card tree.
The image (RUNDIR/sd.img, it holds the games) is deleted at the end unless
--keep-image.

Runs the launcher's Benchmark entry "play" (needs system/frog2000-debug in
one of the trees for the console markers; this script adds it), pulls
/bench/results/play-*.txt and checks it with check_results.py (every job
ok; a headless or reference job in another states.fbench must print the
player's hash).  --expect=FILE: lines "<rom file> <video_hash> <audio_hash>"
that every job of that game must print (e.g. what frogbench-snes-ref1
--state= --pad= prints under qemu-user for the same states).
Exit 0 when everything passes.  Uses the shared lock $OUT/qemu-system.lock
(one QEMU system run at a time on this host).
"""
import fcntl
import os
import re
import shutil
import sys
import time

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "test", "qemu"))
sys.path.insert(0, HERE)
import check_results  # noqa: E402
import frogqemu as fq  # noqa: E402

OUT = os.environ.get("OUT", os.environ.get("FROG2000_OUT", FROG2000 + "/build/out"))
KEY = "play"


def main(argv):
    args = [a for a in argv if not a.startswith("--")]
    opts, trees = {}, []
    for a in argv:
        if a.startswith("--tree="):
            trees.append(a[7:])
        elif a.startswith("--"):
            k, _, v = a[2:].partition("=")
            opts[k] = v or "1"
    if len(args) != 1 or not all(k in opts for k in ("card", "roms", "states")):
        print(__doc__)
        return 2
    run = os.path.abspath(args[0])
    os.makedirs(run, exist_ok=True)
    priv = os.path.join(run, "private-tree")  # the games and states: removed below
    shutil.rmtree(priv, ignore_errors=True)
    os.makedirs(priv + "/rom/snes")
    os.makedirs(priv + "/save/snes")
    os.makedirs(priv + "/system")
    open(priv + "/system/frog2000-debug", "w").close()
    for src, dst in ((opts["roms"], "rom/snes"), (opts["states"], "save/snes")):
        for n in sorted(os.listdir(src)):
            if os.path.isfile(os.path.join(src, n)):
                shutil.copyfile(os.path.join(src, n), os.path.join(priv, dst, n))
    img = os.path.join(run, "sd.img")
    asd = os.path.join(opts["card"], "bios/BISRV.ASD")
    fails = []
    results = None
    try:
        fq.mkimg(img, [opts["card"]] + trees + [priv], size=opts.get("size", "256M"))
    finally:
        shutil.rmtree(priv, ignore_errors=True)
    lock = open(os.path.join(OUT, "qemu-system.lock"), "a")
    fcntl.flock(lock, fcntl.LOCK_EX)
    m = fq.Machine(run, img, asd, icount=os.environ.get("FROG2000_ICOUNT", "shift=1,sleep=on,align=off"))
    try:
        m.start()
        m.wait(r"frog2000: init launcher t_ms=", 240)
        s = m.wait(r"frog2000: screen=systems sel=(\S+)", 60)
        for _ in range(12):
            if s.group(1).startswith("bench"):
                break
            mk = m.mark()
            m.press("down")
            s = m.wait(r"frog2000: screen=systems sel=(\S+)", 20, since=mk)
        mk = m.mark()
        m.press("a")
        b = m.wait(r'frog2000: screen=bench sel=(\d+) key="([^"]*)"', 20, since=mk)
        for _ in range(20):
            if b.group(2) == KEY:
                break
            mk = m.mark()
            m.press("down")
            b = m.wait(r'frog2000: screen=bench sel=(\d+) key="([^"]*)"', 20, since=mk)
        if b.group(2) != KEY:
            raise fq.QemuError("no %r entry in the Benchmark list" % KEY)
        m.gsleep(0.3)
        mk = m.mark()
        m.press("a")
        ln = m.wait(r'frog2000: launch bench job="([^"]*)"', 20, since=mk)
        t0 = time.monotonic()
        k = 0
        while True:  # a screenshot every 10 s of wall time (RUNDIR/shots)
            try:
                ex = m.wait(r"frog2000: bench exit (status|signal)=(\d+)", 10, since=ln.line.idx)
                break
            except fq.Timeout:
                if time.monotonic() - t0 > float(opts.get("timeout", "3600")):
                    raise
                os.makedirs(os.path.join(run, "shots"), exist_ok=True)
                m.screendump(os.path.join(run, "shots", "%03d.png" % k))
                k += 1
        print("bench exit: %s after %.0f s wall" % (ex.text, time.monotonic() - t0))
        m.gsleep(1.0)
    except fq.QemuError as e:
        fails.append("harness: %s: %s" % (type(e).__name__, e))
    finally:
        m.close()
        fcntl.flock(lock, fcntl.LOCK_UN)
    for n in fq.ls(img, "/bench/results") or []:
        if n.lower().startswith(KEY + "-"):
            fq.pull(img, "/bench/results/" + n, os.path.join(run, n))
            with open(os.path.join(run, n), errors="replace") as f:
                results = f.read()
            print("results:", os.path.join(run, n))
    if "keep-image" not in opts:
        os.unlink(img)
    if results is None:
        fails.append("no /bench/results/%s-*.txt" % KEY)
    else:
        for good, msg in check_results.check(results, require_twin=False):
            print(("ok   " if good else "FAIL ") + msg)
            if not good:
                fails.append(msg)
        if "expect" in opts:
            want = {}
            with open(opts["expect"]) as f:
                for ln in f:
                    p = ln.rstrip("\n").rsplit(" ", 2)
                    if len(p) == 3:
                        want[p[0]] = (p[1], p[2])
            got = re.findall(r"^# result job=\d+ status=\S+ .* video_hash=(\S+) audio_hash=(\S+) "
                             r"binary=\S+ rom=(.*)$", results, re.M)
            for rom, w in sorted(want.items()):
                rows = [(v, a) for v, a, r in got if r == rom]
                good = rows and all(x == w for x in rows)
                print(("ok   " if good else "FAIL ") + "%s: %d jobs print %s %s" % (rom, len(rows), w[0], w[1]))
                if not good:
                    fails.append("%s: %s" % (rom, rows))
    for f in fails:
        print("FAILED: " + f)
    print("qemu_play: %s" % ("PASS" if not fails else "FAIL"))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

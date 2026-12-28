#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Battery icon across the launcher -> player -> launcher hand-over.

Boots with -M sf2000,battery-raw=<raw> (optionally the cold-start knob of
0002-battery-cold.patch), waits until the launcher's start-up is over,
launches the GB homebrew ROM (the launcher passes its filter state with
--batt=), screenshots the player, quits, and screenshots the launcher's
header icon right after the return (+0, 0.1, 0.2, 0.4, 0.7, 1.0, 1.5,
2.5 s after the "screen=games" marker that follows "player exit"): the
launcher re-initialises frog_batt without a seed there (the ADC is warm).
  --expect same   every shot after the return shows the icon the launcher
                  showed before the launch (no flicker)
  --expect any    record only (e.g. the old launcher, for comparison)
  batt_handover.py --name NAME --raw 184 [--asd A] [--launcher BIN]
                   [--player BIN] [--cold 170 --reads 8] --expect same
Artefacts: $OUT/test/<name>/ (before.png, player.png, back-*.png, sheet.png,
icons.txt).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
from batt_coldboot import classify  # noqa: E402

AFTER = [0, 0.1, 0.2, 0.4, 0.7, 1.0, 1.5, 2.5]


def body(sc, a):
    asd = a.asd or C.need_frog2000_asd()
    if a.launcher:
        asd = C.variant("launcher", puts=[("/usr/bin/frog2000-launcher", a.launcher)], base=asd)
    o = C.overlay("players")
    C.put(o, "system/cores/frog2000-gambatte", src=a.player, mode=0o755)
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["gb"]), o])
    props = {"battery-raw": a.raw}
    if a.cold:
        props.update({"battery-cold-raw": a.cold, "battery-cold-reads": a.reads})
    m = sc.machine(img, asd, props=props)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    m.gsleep(5.0)                       # past the launcher's start-up (5 s at LOW or worse)
    p0 = m.screendump("before.png", freeze=True)
    ref = classify(p0)
    sc.log("launcher before the launch: icon %s/%d" % ref)
    ln = C.launch(sc, m, "gb", "tobu")
    shot = C.first_frame(sc, m, "player")
    m.gsleep(1.0)
    pl = m.screendump("player.png", freeze=True)
    lb = m.find(r"frog2000: lowbatt on", since=ln.line.idx)
    sc.log("player running%s" % (": " + lb.text if lb else ", no lowbatt marker"))
    C.pause(sc, m)
    mark = C.pause_select(sc, m, 1)     # no state: Save, Quit (Load disabled)
    C.wait_or_fail(m, C.M_QUIT, C.STEP_TIMEOUT, since=mark)
    ex = C.wait_or_fail(m, C.M_EXIT, C.STEP_TIMEOUT, since=mark)
    back = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
    rows, shots, prev = [], [p0, pl], 0.0
    for t in AFTER:
        if t > prev:
            m.gsleep(t - prev)
            prev = t
        p = m.screendump("back-%04.1fs.png" % t, freeze=True)
        rows.append((t,) + classify(p))
        shots.append(p)
        sc.log("+%.1f s after the return: icon %s/%d" % rows[-1])
    with open(os.path.join(sc.dir, "icons.txt"), "w") as f:
        f.write("before-launch %s %d\n" % ref)
        for r in rows:
            f.write("%4.1f %s %d\n" % r)
        for b in m.find_all(C.M_BATT, since=0):
            f.write(b.text + "\n")
    fq.contact_sheet(shots, os.path.join(sc.dir, "sheet.png"), cols=5,
                     labels=["before %s/%d" % ref, "player"] +
                     ["back +%.1fs %s/%d" % r for r in rows])
    if a.expect == "same":
        bad = [r for r in rows if (r[1], r[2]) != ref]
        sc.check(not bad, "after the return the icon stays %s/%d (bad: %s)" % (ref + (bad,)))
    return "before %s/%d; back: %s; %s" % (ref + (", ".join("+%.1fs %s/%d" % r for r in rows),
                                                 back.text))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    ap.add_argument("--asd")
    ap.add_argument("--launcher")
    ap.add_argument("--player", required=True)
    ap.add_argument("--raw", type=int, default=204)
    ap.add_argument("--cold", type=int, default=0)
    ap.add_argument("--reads", type=int, default=0)
    ap.add_argument("--expect", default="same")
    a = ap.parse_args()
    C.Scenario(a.name, "battery icon across the player hand-over").run(lambda sc: body(sc, a))

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 3 (docs/design.md §9.4): each of the 6 cores through the player,
picodrive with each of its three systems.

For gambatte (gb), quicknes (nes), snes9x2005 (snes), picodrive (genesis,
sms, gg), gpsp_multicore (gba) and pce_fast (pce): launch -> first frame -> pause (screenshot) ->
Save State ("frog2000: state save ok bytes= seq=") -> Load State ("state load
ok") -> resume -> Quit Game ("quit", "player exit status=0") -> back on the
same game in the list.  Every game runs in Smooth: entered at the start and
again after each pause (on the panel model, -M sf2000,panel-mcu=on; without
it or on the fallback image that is not checked).  Needs the real launcher
and the 6 players.
  s03_cores.py [--only gb,nes]
Artefacts: $OUT/test/s03-cores/<sys>-{first,pause,saved}.png, sheet.png
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

ORDER = ["gb", "nes", "snes", "genesis", "gba", "sms", "gg", "pce"]


def body(sc, only):
    C.need_real_launcher()
    systems = [s for s in ORDER if not only or s in only]
    C.need_players(sorted({C.CORES[s] for s in systems}))
    trees = [C.sd_tree(), C.debug_overlay(), C.rom_overlay(systems)]
    o = C.overlay("s03-players")
    for core in sorted({C.CORES[s] for s in systems}):
        C.put(o, "system/cores/frog2000-" + core, src=C.player(core), mode=0o755)
    img = C.image("s03-cores", trees + [o])
    smooth = "/fallback/" not in os.path.abspath(C.ASD) and \
        any("panel-mcu=" in l for l in os.popen(fq.QEMU + " -M sf2000,help 2>&1"))
    m = sc.machine(img, C.ASD, props={"panel-mcu": "on"} if smooth else None)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    shots, res = [], []
    for s in systems:
        start = m.mark()
        key = os.path.splitext(os.path.basename(C.ROM_FOR[s]))[0]
        ln = C.launch(sc, m, s, key)
        sc.check(ln.group(2) == C.CORES[s], "%s launches %s" % (s, ln.group(2)))
        shots.append(C.first_frame(sc, m, s))
        m.gsleep(2.0)
        C.pause(sc, m)
        m.gsleep(0.3)
        shots.append(m.screendump("%s-pause.png" % s, freeze=True))
        sv = C.save_state(sc, m, back=False)
        sc.check(sv.group(1).startswith("ok"), "%s: %s" % (s, sv.text))
        m.gsleep(1.0)
        shots.append(m.screendump("%s-saved.png" % s, freeze=True))
        sc.check(m.find(C.M_PAUSE_RESUME, since=sv.line.idx) is None, "%s: the menu stays open" % s)
        C.resume(sc, m)
        m.gsleep(1.0)
        C.pause(sc, m)
        mark = C.pause_select(sc, m, 1)
        ld = C.wait_or_fail(m, C.M_LOAD, C.STEP_TIMEOUT, since=mark)
        sc.check(ld.group(1) == "ok", "%s: state load ok" % s)
        C.wait_or_fail(m, C.M_PAUSE_RESUME, C.STEP_TIMEOUT, since=mark)
        m.gsleep(1.0)
        ex, back = C.quit_game(sc, m)
        sc.check(ex.group(1) == "0", "%s: player exit status=0 (%s)" % (s, ex.text))
        if smooth:
            en = [(x.group(1), x.group(2)) for x in
                  m.find_all(r"frog2000: player screen (enter|resume) mode=smooth r=(-?\d+)", since=start)]
            sc.check(en == [("enter", "0"), ("resume", "0"), ("resume", "0")],
                     "%s: Smooth at the start and after both pauses (%s)" % (s, en))
        sc.check(back.group(1) == s and back.group(3) == key, "%s: back on %s (%s)" % (s, key, back.text))
        res.append("%s:save %s seq %s" % (s, sv.group(2), sv.group(3)))
        mark = m.mark()
        m.press("b")
        C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    fq.contact_sheet(shots, os.path.join(sc.dir, "sheet.png"), cols=3)
    m.close()
    return "; ".join(res)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    C.Scenario("s03-cores", "launch, pause, save, load, quit per core").run(
        lambda sc: body(sc, [x for x in a.only.split(",") if x]))

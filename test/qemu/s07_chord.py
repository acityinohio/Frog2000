#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 7 (docs/design.md §9.4): chord leak.

Gothicvania (snes/gothicvania.sfc, homebrew) waits on its title screen for
Start.  Start+Select sent atomically (one input-send-event) must open the
pause menu without the core ever seeing Start: after B (resume) the game
must still be on the title.  Control: Start alone afterwards must leave
the title (otherwise the check proves nothing and the scenario FAILs).
Screens are compared by the fraction of changed pixels.
Needs the real launcher and frog2000-snes9x2005.
Artefacts: $OUT/test/s07-chord/{title,after-chord,after-start}.png
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402


def changed(a, b):
    from PIL import ImageChops
    d = ImageChops.difference(fq.load_rgb(a), fq.load_rgb(b)).convert("L").point(lambda v: 255 if v > 24 else 0)
    return sum(1 for v in d.getdata() if v) / float(d.size[0] * d.size[1])


def body(sc):
    C.need_real_launcher()
    C.need_players(["snes9x2005"])
    o = C.overlay("s07-players")
    C.put(o, "system/cores/frog2000-snes9x2005", src=C.player("snes9x2005"), mode=0o755)
    img = C.image("s07-chord", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["snes"]), o])
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "snes", "gothicvania")
    C.first_frame(sc, m, "snes")
    m.gsleep(15.0)                        # intro -> title (guest time)
    t1 = m.screendump("title.png", freeze=True)
    m.gsleep(2.0)
    t2 = m.screendump("title-2.png", freeze=True)
    noise = changed(t1, t2)
    sc.log("title animation: %.1f%% pixels change in 2 s" % (100 * noise))
    C.pause(sc, m)
    m.gsleep(0.5)
    C.resume(sc, m)
    m.gsleep(3.0)
    after = m.screendump("after-chord.png", freeze=True)
    d_chord = changed(t2, after)
    m.press("start")
    m.gsleep(3.0)
    ctrl = m.screendump("after-start.png", freeze=True)
    d_ctrl = changed(after, ctrl)
    sc.log("after chord: %.1f%% changed; after Start alone: %.1f%%" % (100 * d_chord, 100 * d_ctrl))
    sc.check(d_ctrl > max(0.15, 3 * noise), "control: Start alone leaves the title")
    sc.check(d_chord <= max(0.05, 2 * noise), "Start+Select left the game on the title")
    fq.contact_sheet([t1, after, ctrl], os.path.join(sc.dir, "sheet.png"), cols=3,
                     labels=["title", "after chord + resume", "after Start"])
    m.close()
    return "chord did not leak Start (%.1f%% vs control %.1f%%)" % (100 * d_chord, 100 * d_ctrl)


if __name__ == "__main__":
    C.Scenario("s07-chord", "Start+Select does not leak to the core").run(body)

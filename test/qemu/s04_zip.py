#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 4 (docs/design.md §9.4): a zip ROM.

/rom/nes/zipped_thwaite.zip holds thwaite.nes (deflate).  The launcher must
list it (key "zipped_thwaite"), the player must extract it in process
(QuickNES is a memory-loaded core) and reach a game frame, and Quit Game
must return status 0 to the same list entry.  Needs the real launcher and
frog2000-quicknes.
Artefacts: $OUT/test/s04-zip/
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402


def body(sc):
    C.need_real_launcher()
    C.need_players(["quicknes"])
    o = C.overlay("s04-players")
    C.put(o, "system/cores/frog2000-quicknes", src=C.player("quicknes"), mode=0o755)
    img = C.image("s04-zip", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["nes"], zip_rom=True), o])
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    ln = C.launch(sc, m, "nes", "zipped_thwaite")
    sc.check(ln.group(3).endswith("/zipped_thwaite.zip"), "the .zip itself is passed (%s)" % ln.text)
    shot = C.first_frame(sc, m, "zip")
    m.gsleep(2.0)
    sc.check(m.find(C.M_EXIT, since=ln.line.idx) is None, "the player is still running")
    ex, back = C.quit_game(sc, m, load_enabled=False)
    sc.check(ex.group(1) == "0", "player exit status=0 (%s)" % ex.text)
    sc.check(back.group(3) == "zipped_thwaite", "back on the zip ROM")
    m.close()
    return "zip ROM ran (%s)" % shot


if __name__ == "__main__":
    C.Scenario("s04-zip", "zip ROM").run(body)

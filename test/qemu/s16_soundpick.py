#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 16 (docs/design.md §6.5 "Audio", round 5): no sound settings.

Round 4 had a Sound picker (pause menu row, bench job, choice file).  There
are no sound or screen settings for players any more: the card plays one
fixed set-up (the driver's `speaker`, round 4's Speaker B, FADE 0x20).  A
card that held round 4's files is the case to check:

  stale    the card carries bench/sound-picker.fbench, bench/bin/soundpick
           and a choice file "sound=standard level=5" (+ its .tmp): at
           boot the launcher deletes all four (frog_snd_retire), so the
           bench menu cannot list the picker and nothing reads the choice;
  game     a game opens the fixed set-up whatever the old choice said:
           "audio open sound=speakerb level=3 cfg=fixed ... safe=0" (the
           player's key for the driver's `speaker`), and the game plays
           (DMA ring non-zero);
  pause    the pause menu opens on Resume and has no Sound row (no
           "pause sound" line);
  files    after the run none of the four stale files is on the card, and
           the driver's health lines in the log say cfg=speaker level=3.

Needs the real launcher (with frog_snd_retire), a player for snes9x2005
(FROG2000_PLAYER_DIR) and the boot image under test (FROG2000_ASD) with kernel
patch 0011.  The ROM is Gothicvania (homebrew).
Artefacts: $OUT/test/s16-nosettings/
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DEV = os.path.normpath(os.path.join(HERE, "../../bench/dev"))
STALE = ("bench/sound-picker.fbench", "bench/bin/soundpick",
         "system/frogos-sound-choice", "system/frogos-sound-choice.tmp")


def ring_nonzero(m):
    """Non-zero frames queued in the DMA ring now (QEMU 0006 audio-dma)."""
    d = dict(re.findall(r"(\w+)=(\S+)", m.qom_get("audio-dma") or ""))
    return int(d.get("queued", "0")), d


def body(sc):
    fails = []

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    C.need_real_launcher()
    C.need_players(["snes9x2005"])
    o = C.overlay("s16-nosettings")
    C.put(o, "system/cores/frog2000-snes9x2005", src=C.player("snes9x2005"), mode=0o755)
    # round 4's files, as a card updated in place would still have them
    C.put(o, "bench/sound-picker.fbench", src=os.path.join(DEV, "sound-picker.fbench"))
    C.put(o, "bench/bin/soundpick", data=b"\x7fELF stale round-4 picker\n", mode=0o755)
    C.put(o, "system/frogos-sound-choice", data=b"sound=standard level=5 rev=1\n")
    C.put(o, "system/frogos-sound-choice.tmp", data=b"sound=stereo level=6 rev=1\n")
    img = C.image("s16-nosettings", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["snes"]), o])
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "snes", "gothicvania")
    C.first_frame(sc, m, "snes")
    m.gsleep(3.0)
    op = m.find(r"frog2000: audio open sound=(\S+) level=(\d) cfg=(\S+) rate=(\d+) .*safe=(\d)")
    check(op is not None and op.groups() == ("speakerb", "3", "fixed", "44100", "0"),
          "the game opens the fixed set-up, not the old choice (%s)" % (op.text if op else "-"))
    q, _ = ring_nonzero(m)
    check(q > 0, "the game plays (DMA ring queued=%d frames)" % q)
    mk = C.pause(sc, m).line.idx
    rows = m.wait(r"frog2000: pause rows save=(\d) load=(\d) sel=(\d+)", C.STEP_TIMEOUT, since=mk)
    check(rows is not None and rows.group(3) == "0",
          "the pause menu opens on Resume (%s)" % (rows.text if rows else "no marker"))
    check(m.find(r"frog2000: pause sound", since=mk) is None, "no Sound row (no 'pause sound' line)")
    C.resume(sc, m)
    C.quit_game(sc, m, load_enabled=False)
    m.quit(settle=1.0)
    names = {d: (fq.ls(img, "/" + d) or []) for d in ("bench", "bench/bin", "system")}
    for rel in STALE:
        d, n = rel.rsplit("/", 1)
        check(n not in names[d], "stale %s deleted (/%s holds %d names)" % (rel, d, len(names[d])))
    lg = fq.pull(img, "/system/frog2000-log.txt", os.path.join(sc.dir, "frog2000-log.txt"))
    lines = open(lg).read().splitlines() if lg and os.path.exists(lg) else []
    hs = [ln for ln in lines if ln.startswith("H ") and " cfg=" in ln]
    check(bool(hs) and all(" cfg=speaker " in ln and " level=3 " in ln for ln in hs),
          "the driver played cfg=speaker level=3 (%s)" % [
              " ".join(re.findall(r" (cfg=\S+|level=\S+)", ln)) for ln in hs][:3])
    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "stale picker files removed; the game played the fixed set-up"


if __name__ == "__main__":
    C.Scenario("s16-nosettings", "No sound settings (round 5)").run(body)

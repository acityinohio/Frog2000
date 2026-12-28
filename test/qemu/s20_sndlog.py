#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 20 (docs/design.md §6.5 "Health log", rounds 4-5): the passive sound
health log and a left-over choice file, under the real kernel (patch 0011).

The card starts with a /system/frog2000-log.txt of 300 KiB (over the 256 KiB
rotation size) and a round-4 /system/frogos-sound-choice that does not
parse.  Checks:

  rotate   frog2000-init renamed the big log to frog2000-log.old.txt at boot
           (same bytes) and the new frog2000-log.txt holds only this boot's
           lines;
  stale    round 5 has no sound settings: the launcher deletes the choice
           file at boot and the player opens the fixed set-up ("audio open
           sound=speakerb level=3 cfg=fixed ... safe=0");
  lines    the new log holds, in order: B1.. (the driver's boot register
           snapshot) and P1, P2 (the pins at probe: port words, t15in,
           t15rest, the pinmux), once per boot, before the first G; G (game
           start: core, ROM CRC, cfg=fixed, snd=speakerb, lvl=3,
           rate=44100); S, H, H2 at each pause and quit (S with the round-5
           fields dry low gap_ms gap_max gaps50 gap_why refill lim limdb
           peak safe=0; H with cfg=speaker safe=0 soft=1; H2 with pins=);
           P3.. (the pins while playing) once per boot; R (render_log.h) once
           after each pause's and quit's S/H lines; a second G without
           B or P1 lines for the second game.  Every sound line is at most
           480 bytes and starts with its tag and "v=1"; the display
           stream's own "display..." lines are the only others allowed;
  start    round 5 fix 1: every START comes after the game's screen
           set-up ("audio start ... flip=1", not 0), and no game start or
           resume runs dry: every S line has sust=0 dry=0, every H line
           tu_ms at most 40 per start + 20 (the driver's start zeros);
           before the fix the Smooth enter (~330 ms in the model, 250-514
           ms on the device) ran under a started stream (sust=1 dry=1,
           tu_ms 194-254);
  limit    the first S line (Gothicvania's title music peaks over -6
           dBFS) shows the limiter working: lim > 0, limdb > 0;
  gate     H lines: gate=1 hold=3000 (s18 gm5 times it in the model).

Run on the main and on the fallback image (FROG2000_ASD): both carry 0011.
Needs the real launcher and a player for snes9x2005 (FROG2000_PLAYER_DIR).
Artefacts: $OUT/test/s20-sndlog/{frog2000-log.txt,...}
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

BIG = 300 * 1024
BAD = "sound=loud level=9\n"


def body(sc):
    fails = []

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    C.need_real_launcher()
    C.need_players(["snes9x2005"])
    o = C.overlay("s20-sndlog")
    C.put(o, "system/cores/frog2000-snes9x2005", src=C.player("snes9x2005"), mode=0o755)
    old = ("X v=1 an old line from an earlier card " + "." * 60 + "\n")
    old = (old * (BIG // len(old) + 1))[:BIG]
    C.put(o, "system/frog2000-log.txt", data=old)
    C.put(o, "system/frogos-sound-choice", data=BAD)
    img = C.image("s20-sndlog", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["snes"]), o])
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "snes", "gothicvania")
    C.first_frame(sc, m, "snes")
    m.gsleep(3.0)
    op = m.find(r"frog2000: audio open sound=(\S+) level=(\d) cfg=(\S+) rate=(\d+) .*safe=(\d)")
    check(op is not None and op.groups() == ("speakerb", "3", "fixed", "44100", "0"),
          "the fixed set-up, whatever the old file said (%s)" % (op.text if op else "-"))
    C.pause(sc, m)
    m.gsleep(0.5)
    C.resume(sc, m)
    m.gsleep(1.0)
    C.quit_game(sc, m, load_enabled=False)
    mk = m.mark()
    C.goto_game(sc, m, "gothicvania")
    m.list_shot = m.screendump("snes-list-2.png", freeze=True)
    m.press("a")
    C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mk)
    C.first_frame(sc, m, "snes-2")
    m.gsleep(2.0)
    C.quit_game(sc, m, load_enabled=False)
    m.quit(settle=1.0)

    names = fq.ls(img, "/system") or []
    check("frog2000-log.old.txt" in names, "init rotated the 300 KiB log (%s)" % names)
    if "frog2000-log.old.txt" in names:
        p = fq.pull(img, "/system/frog2000-log.old.txt", os.path.join(sc.dir, "old.txt"))
        check(open(p).read() == old, "frog2000-log.old.txt holds the old log unchanged")
        os.unlink(p)
    check("frogos-sound-choice" not in names, "the round-4 choice file was deleted at boot")
    lg = fq.pull(img, "/system/frog2000-log.txt", os.path.join(sc.dir, "frog2000-log.txt"))
    raw = open(lg, "rb").read()
    lines = raw.decode("ascii", "replace").splitlines()
    check(len(raw) < 16384 and not any(l.startswith("X ") for l in lines),
          "the new log holds only this boot's lines (%d bytes)" % len(raw))
    lines = [l for l in lines if not l.startswith("display")]   # the display stream's
    bad = [l[:60] for l in lines if not (len(l) + 1 <= 480 and re.match(r"(B\d|P\d|G|S|H\d?|R|V) v=1 ", l))]
    check(not bad, "every sound line: a known tag, v=1, at most 480 bytes (%s)" % bad[:3])
    tags = [l.split()[0] for l in lines]
    sc.log("tags: %s" % " ".join(tags))
    # B/P1/P2 -> b, G -> G, S -> S, H/H2/H3 -> H, P3.. -> p, R -> R
    seq = "".join("b" if re.match(r"B\d|P[12]$", t) else "p" if t.startswith("P") else t[0]
                  for t in tags)
    seq = re.sub(r"H+", "H", seq)
    check(re.fullmatch(r"b+G(SHp?R)+G(SHp?R)+", seq) is not None and seq.count("p") == 1,
          "order: B and P1-P2 once before G, S/H then R per pause and quit, P3 once, "
          "then G for the second game (%s)" % seq)
    p1 = [l for l in lines if l.startswith("P1 ")]
    check(len(p1) == 1 and re.search(r" t15in=[01]{1,8} t15rest=1 ", p1[0]) is not None,
          "P1: the pins at probe with the T15 read (t15in, t15rest=1)")
    gs = [l for l in lines if l.startswith("G ")]
    check(len(gs) == 2 and all("core=snes9x2005" in g and "cfg=fixed" in g and "snd=speakerb" in g
                               and "lvl=3" in g and "rate=44100" in g for g in gs),
          "G lines: core, cfg=fixed, Speaker B, level 3, 44.1 kHz (%s)" % gs)
    ss = [l for l in lines if l.startswith("S ")]
    check(any("ev=pause" in s for s in ss) and sum("ev=quit" in s for s in ss) == 2 and
          all("xrun=0" in s for s in ss), "S lines: the pause and both quits, no xrun (%s)"
          % [s[:80] for s in ss])
    want = ("dry", "low", "gap_ms", "gap_max", "gaps50", "gap_why", "refill", "lim", "limdb", "peak")
    check(ss and all(all(re.search(r" %s=\S" % k, x) for k in want) and x.endswith(" safe=0")
                     for x in ss), "S lines carry the round-5 fields, safe=0")
    hs = [l for l in lines if l.startswith("H ")]
    check(hs and all(re.search(r" cfg=speaker rung=\d floor=\d state=\w+", h) and " safe=0 " in h
                     and " soft=1" in h for h in hs),
          "H lines carry the driver's health (cfg=speaker, rung, floor, state, safe=0, soft=1)")
    # round 5, fix 1: the START waits for the game's screen enter (the
    # model's Smooth enter blocks ~330 ms, the device's 250-514 ms [DEV]),
    # so no game start runs dry: no sustain, no dry refill, and the
    # driver's top-up is only its 40 ms of start zeros per start
    st = [mm.group(1) for mm in m.find_all(r"frog2000: audio start waited=\d+ flip=(-?\d+)")]
    check(len(st) >= 2 and "0" not in st,
          "every START came after the screen set-up (flip state %s)" % st)
    check(ss and all(re.search(r" sust=0 ", x) and re.search(r" dry=0 ", x) for x in ss),
          "no game start or resume ran dry (sust=0 dry=0: %s)"
          % [" ".join(re.findall(r"(?:sust|dry|gap_max)=\S+", x)) for x in ss])
    # the pause menu's ticks run the stream too: S says what part of H's
    # counters is theirs (mt=starts/ticks/tu_ms/tu_n); the rest is the game's
    tu = []
    for x, h, h2 in zip(ss, hs, [l for l in lines if l.startswith("H2 ")]):
        mt = [int(v) for v in (re.findall(r" mt=(\d+)/(\d+)/(\d+)/(\d+) safe=", x) or [(0, 0, 0, 0)])[0]]
        v = [int((re.search(r" %s=(\d+)" % k, h + " " + h2) or [0, -1])[1]) for k in ("tu_ms", "starts", "tu_n")]
        tu.append((v[0] - mt[2], v[1] - mt[0], v[2] - mt[3], mt))
    check(len(tu) == len(ss) == len(hs) and all(0 < a <= 40 * b + 20 and b > 0 and n == 0 for a, b, n, _ in tu),
          "the driver topped up only its start zeros under the game (tu_ms <= 40 per start + 20, tu_n 0; "
          "(tu_ms, starts, tu_n, mt): %s)" % tu)
    check([t[3][:2] for t in tu if t[3][0]] == [[1, 1], [1, 1]], "mt= after a pause whose cursor moved once")
    # the player's limiter worked on Gothicvania's title music (louder
    # than -6 dBFS): a mutant without the frog_lim_run call shows lim=0
    first_s = ss[0] if ss else ""
    lim = re.search(r" lim=(\d+) limdb=(\d+)\.(\d) peak=(\d+)", first_s)
    check(lim is not None and int(lim.group(4)) > 16384 and int(lim.group(1)) > 0 and
          (int(lim.group(2)) or int(lim.group(3))),
          "the limiter reduced the loud game (lim, limdb > 0 with peak over -6 dBFS: %s)"
          % (lim.group(0).strip() if lim else "-"))
    check(hs and all(" gate=1 " in h and " hold=3000 " in h for h in hs),
          "the silence gate runs with its 3 s hold (gate=1 hold=3000)")
    h2 = [l for l in lines if l.startswith("H2 ")]
    check(h2 and all(re.search(r" pins=[01]{5}", h) and " tu_hard=0" in h for h in h2),
          "H2 lines: pins and no unfaded top-up edge (tu_hard=0)")
    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "rotated; stale choice deleted; fixed set-up; %d sound log lines" % len(lines)


if __name__ == "__main__":
    C.Scenario("s20-sndlog", "sound health log and bad choice file").run(body)

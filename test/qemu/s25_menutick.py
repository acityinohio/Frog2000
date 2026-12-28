#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 25 (docs/design.md §5 "Menu tick"): the tick in the lists and in the
pause menu, on the board model's sound device.

What the speaker gets is the model's capture (machine property
snd-capture: every rendered frame with the amplifier's state, and an event
log), so this is the driver's and the programs' behaviour against the
model, not the console's amplifier.

  idle     the system screen at rest: device open and stopped, amplifier
           off, no zeros played;
  first    a press out of silence: the launcher at rest looks at the pad every
           50 ms (launcher.h L_IDLE_SCAN_HZ), so the amplifier goes on
           within 75 ms of the key, wherever between two looks it falls; the
           tick comes 95 to 110 ms after that (frog_tick.c);
  next     presses while the stream runs: heard within 75 ms (one 60 Hz
           scan included), one tick each;
  quick    50 presses, ten a second: every one ticks at most once, none
           is queued: the last is heard with its press;
  held     3 s of a held key: 6 to 9 ticks a second, none after it;
  stop     2 s after the last tick the engine and the amplifier stop;
           the driver's own gate never has to close;
  shape    every tick is the synthesised one, no step at its ends, exact
           zeros between the ticks (no loop, no DC);
  launch   A 50 ms after a move, in the middle of its tick: amplifier off, device closed before the
           player starts; the player's sound starts as without the tick;
  pause    the menu's moves tick, nothing of the game is heard; B right
           after a move resumes: the game's sound comes back, no tick in
           it; a menu left alone is silent (amplifier off); the health
           log's S line counts the menu's starts (mt=).

Artefacts: $OUT/test/s25-menutick/ (log.txt; tick.wav: 1 s before to 3 s
after the first presses as the speaker gets it).  Needs the launcher and a
snes9x2005 player (FROG2000_LAUNCHER, FROG2000_PLAYER_DIR); the boot image's
launcher is replaced.  FROG2000_TICK_BASE=1: only the launch, for a launcher
without a tick (the time from A to the player's sound).
"""
import os
import re
import sys
import wave

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import menutick  # noqa: E402
import frogqemu as fq  # noqa: E402
import sndcheck as S  # noqa: E402

BASE = os.environ.get("FROG2000_TICK_BASE") == "1"
RATE = 44100
KEYS = []       # what each logged mark was


def key(m, what, names, down=True):
    """A key edge with a mark in the capture's log right before it."""
    m.qom_set("snd-variant", "")        # logs "variant  (qom)" with the time
    if names:
        m._keys(names, down)
    KEYS.append(what)


def press(m, what, name, hold=60, gap=40):
    key(m, what, [name])
    m.gsleep(hold / 1000.0)
    m.release([name])
    m.gsleep(gap / 1000.0)


def body(sc):
    fails = []

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    C.need_frog2000_asd()
    C.need_players(["snes9x2005"])
    asd = C.variant("tick", puts=[("/usr/bin/frog2000-launcher", C.LAUNCHER)])
    o = C.overlay("s25-tick")
    C.put(o, "system/cores/frog2000-snes9x2005", src=C.player("snes9x2005"), mode=0o755)
    rom = os.path.join(C.TEST_ROMS, C.ROM_FOR["snes"])
    for n in ("aa", "bb", "cc", "dd"):
        C.put(o, "rom/snes/%s.sfc" % n, src=rom)
    img = C.image("s25-tick", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["snes", "nes", "gb"]), o])
    cap = os.path.join(sc.dir, "snd.cap")
    m = sc.machine(img, asd, props={"snd-capture": cap})
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    m.gsleep(2.0)
    if not BASE:
        check(m.find(r"frog2000: tick open rc=0") is not None, "the device opens")
        press(m, "first", "down")
        m.gsleep(0.7)
        press(m, "next", "down")
        m.gsleep(0.5)
        press(m, "next", "up")
        m.gsleep(4.0)
        press(m, "quick0", "down", 50, 50)
        for _ in range(49):
            press(m, "quick", "down", 50, 50)
        m.gsleep(4.0)
        key(m, "held", ["down"])
        m.gsleep(3.0)
        key(m, "release", ["down"], down=False)
        m.gsleep(4.0)
    C.open_system(sc, m, "snes")
    C.goto_game(sc, m, "cc")
    m.gsleep(1.0)
    press(m, "warm", "up")
    m.gsleep(0.4)
    key(m, "move", ["up"])
    m.gsleep(0.03)
    m.release(["up"])
    m.gsleep(0.018)
    mark = m.mark()
    key(m, "launch", ["a"])
    m.gsleep(0.1)
    m.release(["a"])
    C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mark)
    m.list_shot = None
    C.first_frame(sc, m, "snes")
    m.gsleep(4.0)
    if BASE:
        KEYS.append("end")
        m.qom_set("snd-variant", "")
        m.quit(settle=0.5)
    else:
        for n, moves in enumerate((("down", "down", "up"), ("down",), ())):
            key(m, "pause%d" % n, ["start", "select"])
            m.gsleep(0.15)
            m.release(["start", "select"])
            C.wait_or_fail(m, C.M_PAUSE_DRAWN, C.STEP_TIMEOUT)
            m.gsleep(1.0)
            for x in moves:
                press(m, "pmove%d" % n, x)
                m.gsleep(0.25)
            if n:
                m.gsleep(4.0)
            press(m, "resume%d" % n, "b", 100, 0)
            m.gsleep(3.0)
        m.press("a", 50, 50)
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(1.0)
        press(m, "back", "down")
        m.gsleep(5.0)
        key(m, "end", [])
        m.quit(settle=1.0)

    # ---- the capture ----
    c = S.Capture(cap)
    mk = [t for t, w, r in c.events if w == "variant"]
    if len(mk) != len(KEYS):
        raise C.Fail("%d marks for %d keys" % (len(mk), len(KEYS)))
    K = {}
    for w, t in zip(KEYS, mk):
        K.setdefault(w, []).append(t)
    t = c.times(0, c.n)
    s = c.sample.astype(np.int64)
    amp = (c.flags & S.F_AMP) != 0
    # the kernel sets the amplifier's pin up at boot: on and off at once (us)
    raw = c.amp_edges()
    edges = [x for i, x in enumerate(raw) if not any(
        0 <= i + d < len(raw) and abs(raw[i + d][0] - x[0]) <= 10 and raw[i + d][1] != x[1] for d in (-1, 1))]
    starts = [x for x, _ in c.find("start")]

    def runs(a, b, gap_ms=8.0):
        """[(first, last)] frame indices of the sounds heard in time [a, b]"""
        i = np.nonzero((s != 0) & amp & (t >= a) & (t <= b))[0]
        if not len(i):
            return []
        cut = np.nonzero(np.diff(t[i]) > gap_ms * 1000)[0]
        return list(zip(np.r_[i[0], i[cut + 1]], np.r_[i[cut], i[-1]]))

    def amp_on(a, b):
        """Is the amplifier on at any time in [a, b]?"""
        st = [w for x, w in edges if x <= a][-1:] == ["on"]
        return st or any(a < x < b and w == "on" for x, w in edges)

    a = K["launch"][0]
    pl = [x for x in starts if x > a]
    op = [x for x, size, addr, v, old, run in c.writes if x > a + 1000]
    first = next((int(i) for i in np.nonzero((s != 0) & (t > pl[0]))[0]), None) if pl else None
    sc.log("A to: launcher quiet and player's sound start %.1f ms, first game sound %.1f ms"
           % ((pl[0] - a) / 1000, (t[first] - a) / 1000 if first is not None else -1))
    lm = {n: m.find(p) for n, p in (("launch", C.M_LAUNCH), ("first-frame", C.M_PLAYER_FIRST))}
    sc.log("marker times: launch %.3f s, player first-frame %.3f s: %.1f ms"
           % (lm["launch"].guest, lm["first-frame"].guest,
              (lm["first-frame"].guest - lm["launch"].guest) * 1000))
    if BASE:
        return "A to the player's sound start %.1f ms" % ((pl[0] - a) / 1000)

    menu_end = K["move"][0] - 1000
    check(not amp_on(0, K["first"][0]) and not [x for x in starts if x < K["first"][0]],
          "idle system screen: amplifier off, engine never started")
    f = runs(K["first"][0], K["next"][0])
    on = [x for x, w in edges if w == "on" and x > K["first"][0]][0]
    lat = (t[f[0][0]] - K["first"][0]) / 1000 if f else -1
    up = (on - K["first"][0]) / 1000
    check(len(f) == 1, "first press: one tick, heard after %.1f ms" % lat)
    check(0 < up <= 75, "the amplifier is on %.1f ms after the key" % up)
    check(f and 95 <= lat - up <= 110, "and %.1f ms before the tick" % (lat - up))
    for i, k in enumerate(K["next"]):
        r = runs(k, k + 400000)
        lat = (t[r[0][0]] - k) / 1000 if r else -1
        check(len(r) == 1 and 0 < lat <= 75, "press while it runs: one tick after %.1f ms" % lat)
    q = [K["quick0"][0]] + K["quick"]
    r = runs(q[0], q[-1] + 1500000)
    lats = [(t[x[0]] - max(k for k in q if k < t[x[0]])) / 1000 for x in r]
    check(49 <= len(r) <= 50, "50 quick presses in %.1f s: %d ticks" % ((q[-1] - q[0]) / 1e6, len(r)))
    check(r and t[r[-1][0]] - q[-1] <= 75000, "the last press ticks %.1f ms after it, nothing follows"
          % ((t[r[-1][0]] - q[-1]) / 1000))
    sc.log("quick presses: key to tick %.1f .. %.1f ms, median %.1f" % (min(lats), max(lats), np.median(lats)))
    r = runs(K["held"][0], K["held"][0] + 6000000)
    e = K["release"][0]
    n = [x for x in r if t[x[0]] < e]
    gaps = np.diff([t[x[0]] for x in n])[1:] / 1000
    check(6 <= 1000 / gaps.mean() <= 9, "held key: %.1f ticks a second (gaps %.0f .. %.0f ms)"
          % (1000 / gaps.mean(), gaps.min(), gaps.max()))
    check(t[r[-1][0]] - e < 75000, "none later than 75 ms after the release (%.1f)" % ((t[r[-1][0]] - e) / 1000))

    # every sound in the menus is the tick
    allr = runs(0, menu_end)
    tpls = menutick.templates(sc.dir)
    tpl = tpls["move"]
    kinds = [menutick.which(s[x[0]:x[1] + 1], tpls) for x in allr]
    odd = [(k, round(c, 3)) for k, c in kinds if c < 0.98]
    check(not odd, "%d sounds in the menus, all ticks (%s; least likeness %.4f) %s" % (
        len(allr), ", ".join("%d %s" % (sum(k == w for k, _ in kinds), w) for w in menutick.KINDS),
        min(c for _, c in kinds), odd[:4]))
    pk = [int(np.abs(s[x[0]:x[1] + 1]).max()) for x in allr]
    ends = [max(abs(int(s[x[0]])), abs(int(s[x[1]]))) for x in allr]
    dur = [(t[x[1]] - t[x[0]]) / 1000 for x in allr]
    check(max(ends) <= 40, "no step at the ends (at most %d of 32768)" % max(ends))
    check(4000 <= min(pk) and max(pk) <= 8192 and max(dur) <= 20.5, "peak %d .. %d (%.1f dBFS), %.1f ms at most"
          % (min(pk), max(pk), 20 * np.log10(max(pk) / 32768), max(dur)))
    lost = ((s != 0) & ~amp & (t < menu_end)).sum()
    check(not lost, "the amplifier is on for all of every tick (%d samples lost)" % lost)
    # the stream stops after its last tick, by the program and not by the gate
    offs = [x for x, w in edges if w == "off"]
    ons = [x for x, w in edges if w == "on"]
    stops = []
    for w, k in (("next", K["next"][-1]), ("quick", q[-1]), ("held", e)):
        z = max(t[x[0]] for x in allr if t[x[0]] < k + 200000)
        o1 = next((x for x in offs if x > k), None)
        stops.append((o1 - z) / 1e6 if o1 else None)
    check(all(x and 1.7 <= x <= 2.15 for x in stops), "amplifier off %s s after the last tick"
          % ["%.2f" % x if x else x for x in stops])
    sc.log("amplifier on %d times, off %d times in the run" % (len(ons), len(offs)))
    t_on = sum(min([y for y in offs if y > x] + [t[-1]]) - x for x in ons if x < menu_end) / 1e6
    sc.log("amplifier on %.1f s of the menus' %.1f s" % (t_on, (menu_end - 0) / 1e6))

    # launch in the middle of a tick
    off = next((x for x in offs if x > a), None)
    check(off is not None and off - a < 60000 and off < pl[0], "A: amplifier off %.1f ms after it, %.0f ms before "
          "the player's start" % ((off - a) / 1000, (pl[0] - off) / 1000))
    cut = runs(K["move"][0], pl[0])
    check(len(cut) <= 1 and (not cut or t[cut[0][0]] < off), "the tick is cut off (%s ms of it), then silence "
          "until the player starts" % ["%.1f" % ((t[y] - t[x]) / 1000) for x, y in cut])
    cl = m.find(r"frog2000: tick close")
    ex = m.find(C.M_LAUNCH)
    check(cl is not None and ex is not None and cl.line.idx > ex.line.idx, "device closed after the loading card")

    # pause menu
    for n in range(3):
        p, b = K["pause%d" % n][0], K["resume%d" % n][0]
        mv = K.get("pmove%d" % n, [])
        quiet = p + 300000                     # the chord and the driver's stop
        r = runs(quiet, b)
        check(len(r) == len(mv) and all(menutick.which(s[x[0]:x[1] + 1], tpls)[1] > 0.98 for x in r),
              "pause %d: %d moves, %d ticks, nothing else" % (n, len(mv), len(r)))
        if mv:
            sc.log("pause %d: key to tick %s ms" % (n, ["%.0f" % ((t[x[0]] - k) / 1000) for x, k in zip(r, mv)]))
        if n:
            check(not amp_on(b - 500000, b), "pause %d left alone: amplifier off" % n)
        # after the resume: the game, continuous, no tick in it
        g = np.nonzero((s != 0) & (t > b))[0]
        g0 = g[0]
        seg = s[g0:g0 + 2 * RATE].astype(float)
        k = np.abs(np.correlate(seg, tpl, "valid"))
        en = np.sqrt(np.convolve(seg * seg, np.ones(len(tpl)), "valid")) * np.linalg.norm(tpl) + 1e-9
        loud = en > 0.3 * np.linalg.norm(tpl) ** 2
        check((k[loud] / en[loud]).max() < 0.9 if loud.any() else False,
              "resume %d: sound again after %.0f ms, no tick in it (%.2f)"
              % (n, (t[g0] - b) / 1000, (k[loud] / en[loud]).max() if loud.any() else 1))
        # s15's rule for a resume that ramps in (without the ramp 2.5-2.9)
        edge = np.abs(s[g0:g0 + 11]).max() / max(1.0, np.sqrt(np.mean(s[g0:g0 + 13230].astype(float) ** 2)))
        check(edge < 0.6, "resume %d: ramps in (first 0.25 ms peak %.2f x the rms after it)" % (n, edge))
    bk = K["back"][0]
    check(len(runs(bk, bk + 1000000)) == 1, "back in the list: ticks again")
    check(not amp_on(K["end"][0] - 500000, K["end"][0]), "and is quiet after it")
    lg = fq.pull(img, "/system/frog2000-log.txt", os.path.join(sc.dir, "frog2000-log.txt"))
    ls = open(lg).read().splitlines() if lg and os.path.exists(lg) else []
    sl = [x for x in ls if x.startswith("S ")]
    mt = [(re.findall(r" mt=(\d+/\d+)/", x) or ["-"])[0] for x in sl]
    hs = [S.kv(x) for x in ls if x.startswith("H ")]
    check(mt[:4] == ["-", "1/3", "2/4", "2/4"], "health log: mt= %s" % mt)
    sc.log("H starts/stops: %s" % [(h.get("starts"), h.get("stops"), h.get("gate_off")) for h in hs])

    # for the ear: the first presses as they are heard
    i0, i1 = np.searchsorted(t, [K["first"][0], K["next"][-1] + 1000000])
    out = np.zeros(int((t[i1 - 1] - t[i0]) / 1e6 * RATE) + 1, dtype="<i2")
    out[np.clip(((t[i0:i1] - t[i0]) / 1e6 * RATE).round().astype(int), 0, len(out) - 1)] = \
        np.where(amp[i0:i1], s[i0:i1], 0)
    with wave.open(os.path.join(sc.dir, "tick.wav"), "wb") as w:
        w.setparams((1, 2, RATE, 0, "NONE", ""))
        w.writeframes(np.r_[np.zeros(RATE // 2, dtype="<i2"), out].tobytes())
    os.unlink(cap)
    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "%d menu ticks; pause menu and launch clean" % len(allr)


if __name__ == "__main__":
    C.Scenario("s25-menutick" + ("-base" if BASE else ""), "Menu tick").run(body)

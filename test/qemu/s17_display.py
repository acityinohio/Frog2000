#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 17 (docs/design.md §6.11 "Scanout page flips"): the player never draws
into the page the panel scans, and a new frame becomes visible only as a
whole, at a frame boundary.

The tear seen on the console has a SoC part: the
player stretched every frame into the one page the VOU scans, so the scan
showed the top of one frame and the bottom of the previous.  The player now
renders into one of three flip pages (four pages with the home page) and
stages a page's descriptor only once the
GE has finished it; the GMA applies it at the next frame boundary.

The board model needs qemu-sf2000/0003-gma-vblank-latch.patch:
  gma-oracle=on        counts GE queues that wrote into the scanned page
                       ("front") or into a staged page that has not latched
                       yet ("staged"): either is a torn frame on the panel;
  gma-vblank-latch     holds every commit to a gma-refresh-hz tick (hardware
                       latches at a frame boundary; the base model at once).

Per system (default nes,gb,genesis,gba,snes; S17_SYSTEMS to choose):
  on       "player flip on" (the self-test latched), and no "flip off"
           while playing;
  imm      2 s with immediate latching: front=0 staged=0, commits and GE
           queues counted, the scanned page rotates over the flip pages;
  vbl      2 s with frame-boundary latching at the device's 48.897 Hz
           (gma-refresh-mhz, 0005) and at 50 Hz (the game runs at its
           own rate, so the mailbox replaces staged frames): front=0
           staged=0, latches > 0, latches <= commits; then 20 Hz (S17_SLOW)
           for the first system: still 0/0 while most frames are replaced;
  pause    (first system: with immediate latching until one pause went
           back from a flip page through frog_flip_home's copy into the
           home page, gma-home-copies (at least S17_PAUSES_IMM=2, at most
           10 pauses; one such copy is required), then S17_PAUSES=4 times at
           the frame-boundary latch) in the pause menu the home
           page is scanned again and shows the menu; when it became the
           scanned page the GE had written the newest frame into it
           (gma-home-page oracle: unwritten 0, stale 0 -- else an older
           picture would flash before the menu is drawn); after the resume
           flips run again (0/0);
  stall    (last system, S17_STALL=1) latches slow to 2 Hz, below the
           player's 250 ms stall limit: "player flip off reason=latch", the
           home page is scanned again and the game goes on in it (a GMA
           that stops latching must not freeze the screen);
  quit     the home page is scanned again ("player flip off reason=exit"),
           holding the newest frame when it latched (unwritten 0), and the
           launcher list is on screen as before the launch (that picture is
           taken once the launcher has identified the game).
Bench (S17_BENCH=1, default): a player job (frames=120) under a 50 Hz
latch: the player's own exit (no pause menu) re-homes ("flip off
reason=exit", the newest frame copied: unwritten 0) and frogbench-run and then the launcher draw into the scanned
home page; then S17_KILLED=3 jobs are SIGKILLed at their 2 s limit while
flipping (1 s of each, unpaced: 0 front and 0 staged writes, so the next
frame skips the page still to be staged), and each time the home page is
scanned afterwards (frog_fb_open() in frogbench-run
re-stages it when a flip page was left scanned).
Legacy (S17_LEGACY=1, default): a second boot with /system/frog2000-noflip:
"player flip unavailable err=-1" and the oracle counts front-page writes in
every frame window (the old single-page path the oracle is meant to catch).

Needs the real launcher, players (FROG2000_PLAYER_DIR) and the boot image.
Artefacts: $OUT/test/s17-display/{*.png,sheet.png,counters.txt,log}
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

HOME = 0x00F10000
PAGES = (0x00F10000, 0x00F40000, 0x00F70000, 0x00FA0000)
M_FLIP_ON = r"frog2000: player flip on open_us=(\d+)"
M_FLIP_OFF = r"frog2000: player flip off reason=(\S+) commits=(\d+) latch_timeouts=(\d+)"
M_FLIP_NA = r"frog2000: player flip unavailable err=(-?\d+)"
ORDER = ["nes", "gb", "genesis", "gba", "snes"]
KILLED = int(os.environ.get("S17_KILLED", "3"))   # bench jobs killed mid-flip
COUNTERS = ("gma-front-writes", "gma-staged-writes", "gma-ge-queues", "gma-commits", "gma-latches",
            "gma-home-returns", "gma-home-copies", "gma-home-unwritten", "gma-home-stale")


def counters(m):
    m.qmp("stop")
    try:
        return {k: int(m.qom_get(k)) for k in COUNTERS + ("gma-front-page",)}
    finally:
        m.qmp("cont")


def delta(a, b):
    return {k: b[k] - a[k] for k in COUNTERS}


def set_rate(m, hz):
    """The latch tick: whole Hz with gma-refresh-hz, else gma-refresh-mhz
    (0005; 48.897 is the device's rate)."""
    if hz == int(hz):
        m.qom_set("gma-refresh-mhz", 0)
        m.qom_set("gma-refresh-hz", int(hz))
    else:
        m.qom_set("gma-refresh-mhz", int(round(hz * 1000)))


def body(sc):
    fails = []
    out = open(os.path.join(sc.dir, "counters.txt"), "w")

    def check(cond, msg):
        if cond:
            sc.log("ok: " + msg)
        else:
            fails.append(msg)
            sc.log("FAILED: " + msg)

    def window(m, tag, secs):
        a = counters(m)
        m.gsleep(secs)
        b = counters(m)
        d = delta(a, b)
        out.write("%-22s %s front_page=0x%08x\n" % (tag, " ".join("%s=%d" % (k[4:], v) for k, v in d.items()),
                                                    b["gma-front-page"]))
        out.flush()
        sc.log("%s: %s front_page=0x%x" % (tag, d, b["gma-front-page"]))
        return d, b

    C.need_real_launcher()
    systems = [s for s in os.environ.get("S17_SYSTEMS", ",".join(ORDER)).split(",") if s]
    cores = sorted({C.CORES[s] for s in systems})
    C.need_players(cores)
    if not any("gma-refresh-mhz=" in l for l in os.popen(fq.QEMU + " -M sf2000,help 2>&1")):
        raise C.Skip("board model without gma-refresh-mhz (tools/qemu-sf2000/build.sh)")
    o = C.overlay("s17-players")
    for core in cores:
        C.put(o, "system/cores/frog2000-" + core, src=C.player(core), mode=0o755)
    trees = [C.sd_tree(), C.debug_overlay(), C.rom_overlay(systems), o]
    bench = os.environ.get("S17_BENCH", "1") == "1" and C.dev_image()   # the released image has no Benchmark
    extra = []
    if bench:
        s0 = systems[0]
        job = "player:%s rom:%s --warmup=10 --frames=%%d\n" % (C.CORES[s0], C.ROM_FOR[s0])
        extra = [C.bench_overlay({"s17.fbench": "# Frog2000 QEMU scenario 17\n" + job % 120 +
                                  "#!timeout=2\n" + (job % 1000000) * KILLED})]
    img = C.image("s17-display", trees + extra)
    m = sc.machine(img, C.ASD, props={"gma-oracle": "on"})
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    m.qom_set("gma-home-page", HOME)

    home_returns = []

    def home_ok(a, tag):
        # every time the home page is scanned again the GE has written the
        # newest frame into it first (rendered as a flip page, or copied by
        # frog_flip_home before the menu / exit); unwritten: an older picture
        b = counters(m)
        r, cp, uw, st = (b[k] - a[k] for k in ("gma-home-returns", "gma-home-copies",
                                                "gma-home-unwritten", "gma-home-stale"))
        home_returns.append(r)
        out.write("%-22s home-returns=%d home-copies=%d home-unwritten=%d home-stale=%d\n"
                  % (tag, r, cp, uw, st))
        check(uw == 0 and st == 0,
              "%s: the home page got the newest frame before it was scanned again "
              "(returns=%d copies=%d unwritten=%d stale=%d)" % (tag, r, cp, uw, st))
        return cp

    shots, labels, res = [], [], []
    for n, s in enumerate(systems):
        key = os.path.splitext(os.path.basename(C.ROM_FOR[s]))[0]
        since = m.mark()
        C.launch(sc, m, s, key, identified=True)    # its list shot is compared after the quit
        shots.append(C.first_frame(sc, m, s))
        labels.append("%s first frame" % s)
        on = m.find(M_FLIP_ON, since=since)
        check(on is not None, "%s: scanout flips on (%s)" % (s, on.text if on else "no marker"))
        m.gsleep(1.0)
        # immediate latching (the base model)
        d, b = window(m, s + " imm", 2.0)
        check(d["gma-commits"] >= 20 and d["gma-ge-queues"] >= d["gma-commits"],
              "%s imm: frames are committed (%d commits, %d GE queues in 2 s)"
              % (s, d["gma-commits"], d["gma-ge-queues"]))
        check(d["gma-front-writes"] == 0 and d["gma-staged-writes"] == 0,
              "%s imm: no GE write into the scanned page (front=%d staged=%d)"
              % (s, d["gma-front-writes"], d["gma-staged-writes"]))
        seen = set()
        for _ in range(8):
            seen.add(counters(m)["gma-front-page"])
            m.gsleep(0.07)
        check(len(seen & set(PAGES[1:])) >= 1 and seen <= set(PAGES),
              "%s imm: the scanned page moves over the flip pages (%s)"
              % (s, ",".join("0x%x" % p for p in sorted(seen))))
        shots.append(m.screendump("%s-imm.png" % s, freeze=True))
        labels.append("%s flips, immediate latch" % s)
        # frame-boundary latching
        rates = [48.897, 50] + ([int(os.environ.get("S17_SLOW", "20"))] if n == 0 else [])
        for hz in rates:
            set_rate(m, hz)
            m.qom_set("gma-vblank-latch", True)
            m.gsleep(0.3)
            d, b = window(m, "%s vbl%g" % (s, hz), 2.0)
            check(d["gma-front-writes"] == 0 and d["gma-staged-writes"] == 0,
                  "%s vbl %g Hz: no GE write into the scanned or the staged page (front=%d staged=%d)"
                  % (s, hz, d["gma-front-writes"], d["gma-staged-writes"]))
            check(0 < d["gma-latches"] <= d["gma-commits"] and d["gma-latches"] <= 2.0 * hz + 2,
                  "%s vbl %g Hz: pages latch at the frame ticks (%d latches for %d commits)"
                  % (s, hz, d["gma-latches"], d["gma-commits"]))
            shots.append(m.screendump("%s-vbl%g.png" % (s, hz), freeze=True))
            labels.append("%s flips, %g Hz latch" % (s, hz))
        off = m.find(M_FLIP_OFF, since=since)
        check(off is None, "%s: flips stay on while playing (%s)" % (s, off.text if off else "no flip off"))
        if n == 0:
            # pause menu: the home page comes back and shows the menu.  A
            # player that forgot the home page would still be right when
            # its last frame happened to be on the home page (1 in 2-3),
            # so pause several times: first with immediate latching (the
            # newest frame is the scanned one, so a pause while a flip page
            # is scanned goes through frog_flip_home's copy into the home
            # page: gma-home-copies) until such a copy was seen (at least
            # S17_PAUSES_IMM=2, at most 10 pauses; a copy is required), then
            # S17_PAUSES=4 times at the frame-boundary latch.
            npi = int(os.environ.get("S17_PAUSES_IMM", "2"))
            nvb = int(os.environ.get("S17_PAUSES", "4"))
            plan = []                           # (vbl, label) as they run
            copies = 0

            def pause_once(k, vbl):
                a = counters(m)
                C.pause(sc, m)
                m.gsleep(0.3)
                cp = home_ok(a, "%s pause %d %s" % (s, k + 1, "vbl" if vbl else "imm"))
                fp = counters(m)["gma-front-page"]
                check(fp == HOME, "%s pause %d: the home page is scanned (0x%x)" % (s, k + 1, fp))
                if vbl and not any(v for v, _ in plan):
                    p = m.screendump("%s-pause.png" % s, freeze=True)
                    shots.append(p)
                    labels.append("%s pause menu (vbl latch)" % s)
                    check(fq.diff_bbox(shots[-2], p) is not None, "%s pause: the menu is on screen" % s)
                plan.append((vbl, cp))
                C.resume(sc, m)
                m.gsleep(0.4)
                return cp

            if npi:
                m.qom_set("gma-vblank-latch", False)
                while len(plan) < 10 and (len(plan) < npi or copies == 0):
                    copies += pause_once(len(plan), False)
                check(copies > 0, "%s: %d of %d immediate-latch pauses went back from a flip page through "
                      "the copy into the home page" % (s, sum(1 for _, c in plan if c), len(plan)))
                m.qom_set("gma-vblank-latch", True)
            for _ in range(nvb):
                pause_once(len(plan), True)
            m.gsleep(0.6)
            d, b = window(m, s + " resumed", 2.0)
            check(d["gma-front-writes"] == 0 and d["gma-staged-writes"] == 0 and d["gma-latches"] > 0,
                  "%s resumed: flips run again (front=%d staged=%d latches=%d)"
                  % (s, d["gma-front-writes"], d["gma-staged-writes"], d["gma-latches"]))
        stalled = n == len(systems) - 1 and os.environ.get("S17_STALL", "1") == "1"
        if stalled:
            # the GMA stops applying commits in time (2 Hz < 1/250 ms): the
            # player must go back to the home page, not freeze the screen
            mark = m.mark()
            set_rate(m, 2)
            m.gsleep(2.0)
            st = m.find(M_FLIP_OFF, since=mark)
            check(st is not None and st.group(1) == "latch",
                  "%s stall: flips end when latches stop (%s)" % (s, st.text if st else "no marker"))
            m.gsleep(0.6)
            fp = counters(m)["gma-front-page"]
            check(fp == HOME, "%s stall: the home page is scanned again (0x%x)" % (s, fp))
            d, b = window(m, s + " after stall", 1.0)
            check(d["gma-front-writes"] > 0 and d["gma-commits"] == 0,
                  "%s stall: the game goes on in the home page (single page, %d frames)"
                  % (s, d["gma-front-writes"]))
            shots.append(m.screendump("%s-stalled.png" % s, freeze=True))
            labels.append("%s after the stall (home page)" % s)
        mark = m.mark()
        a = counters(m)
        ex, back = C.quit_game(sc, m, load_enabled=False)
        check(ex.group(1) == "0", "%s: player exit status=0 (%s)" % (s, ex.text))
        home_ok(a, "%s quit" % s)
        off = m.find(M_FLIP_OFF, since=since)
        want = "latch" if stalled else "exit"
        check(off is not None and off.group(1) == want and (stalled or off.group(3) == "0"),
              "%s quit: flips ended once, reason %s (%s)" % (s, want, off.text if off else "no marker"))
        m.gsleep(1.0)
        fp = counters(m)["gma-front-page"]
        check(fp == HOME, "%s quit: the launcher's home page is scanned (0x%x)" % (s, fp))
        lst = m.screendump("%s-back.png" % s, freeze=True)
        shots.append(lst)
        labels.append("%s back in the list" % s)
        ref = getattr(m, "list_shot", None)
        bb = fq.diff_bbox(ref, lst) if ref else (0, 0, 320, 240)
        # a long title scrolls in the selected row of the list column
        check(bb is None or bb[2] <= 170,
              "%s quit: the launcher list is on screen as before the launch (diff %s)" % (s, bb))
        m.qom_set("gma-vblank-latch", False)
        res.append("%s:%s" % (s, off.group(2) if off else "?"))
        mark = m.mark()
        m.press("b")
        C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    if bench:
        # bench mode: the player ends by itself (no pause menu) and
        # frogbench-run then draws its results into the home page
        set_rate(m, 50)
        m.qom_set("gma-vblank-latch", True)
        C.goto_system(sc, m, r"bench\w*")
        mark = m.mark()
        m.press("a")
        C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
        m.gsleep(0.5)
        mark = m.mark()
        a = counters(m)
        m.press("a")
        C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
        on = C.wait_or_fail(m, M_FLIP_ON, 300, since=mark)
        off = C.wait_or_fail(m, M_FLIP_OFF, 120, since=on.line.idx)
        check(off.group(1) == "exit" and off.group(3) == "0",
              "bench: the player's own exit brings the home page back (%s)" % off.text)
        home_ok(a, "bench player exit")
        m.gsleep(0.5)
        fp = counters(m)["gma-front-page"]
        check(fp == HOME, "bench: frogbench-run draws into the scanned home page (0x%x)" % fp)
        shots.append(m.screendump("bench-run.png", freeze=True))
        labels.append("bench: frogbench-run after the player job")
        # jobs 2.. are killed (SIGKILL at their 2 s limit) while they flip:
        # no handler runs; frogbench-run's frog_fb_open() brings the home
        # page back when a flip page was left scanned (about 2 kills in 3)
        last = off.line.idx
        recovered = 0
        for k in range(KILLED):
            on2 = C.wait_or_fail(m, M_FLIP_ON, 300, since=last)
            # bench mode (no pacer): the previous page is staged only at the
            # next present, so the page the next frame goes into must skip
            # it (frog_flip_target_avoid); else the GE writes a staged page
            m.gsleep(0.2)
            d, b = window(m, "bench job %d" % (k + 2), 1.0)
            check(d["gma-commits"] > 0 and d["gma-front-writes"] == 0 and d["gma-staged-writes"] == 0,
                  "bench job %d (no pacer): no GE write into the scanned or the staged page "
                  "(front=%d staged=%d, %d commits)" % (k + 2, d["gma-front-writes"],
                                                        d["gma-staged-writes"], d["gma-commits"]))
            m.gsleep(1.8)                  # the 2 s limit, the kill, the redraw
            rec = m.find(r"frog2000: fb: scanout recovered from a flip page", since=on2.line.idx)
            recovered += rec is not None
            fp = counters(m)["gma-front-page"]
            check(fp == HOME, "bench: after killed job %d the home page is scanned (0x%x; %s)"
                  % (k + 2, fp, "recovered by frog_fb_open" if rec else "it was scanned at the kill"))
            last = on2.line.idx + 1
        res.append("killed:%d/%d recovered" % (recovered, KILLED))
        shots.append(m.screendump("bench-killed.png", freeze=True))
        labels.append("bench: after the killed jobs")
        back = C.wait_or_fail(m, r"frog2000: screen=", 600, since=last)
        m.gsleep(1.0)
        fp = counters(m)["gma-front-page"]
        check(fp == HOME, "bench: the launcher is back on the home page (0x%x, %s)" % (fp, back.text))
        shots.append(m.screendump("bench-back.png", freeze=True))
        labels.append("bench: launcher back")
        res.append("bench:%s" % off.group(2))
    m.close()
    check(sum(home_returns) > 0, "the home-page oracle saw the home page scanned again (%d times)"
          % sum(home_returns))

    if os.environ.get("S17_LEGACY", "1") == "1":
        s = systems[0]
        key = os.path.splitext(os.path.basename(C.ROM_FOR[s]))[0]
        nf = C.overlay("s17-noflip")
        C.put(nf, "system/frog2000-noflip", data="")
        img2 = C.image("s17-display-noflip", trees + [nf])
        m = sc.machine(img2, C.ASD, props={"gma-oracle": "on"}, sub="noflip")
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 60)
        since = m.mark()
        C.launch(sc, m, s, key)
        shots.append(C.first_frame(sc, m, s + "-noflip"))
        labels.append("%s frog2000-noflip" % s)
        na = m.find(M_FLIP_NA, since=since)
        check(na is not None and na.group(1) == "-1",
              "noflip: the kill switch keeps the single page (%s)" % (na.text if na else "no marker"))
        m.gsleep(1.0)
        d, b = window(m, s + " noflip", 2.0)
        check(b["gma-front-page"] == HOME and d["gma-front-writes"] >= 20,
              "noflip: the oracle sees the old path draw into the scanned page (%d of %d GE queues)"
              % (d["gma-front-writes"], d["gma-ge-queues"]))
        res.append("noflip front=%d/%d" % (d["gma-front-writes"], d["gma-ge-queues"]))
        m.close()

    out.close()
    fq.contact_sheet(shots, os.path.join(sc.dir, "sheet.png"), cols=4, labels=labels)
    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "; ".join(res)


if __name__ == "__main__":
    C.Scenario("s17-display", "scanout page flips: no torn frames, home page at pause/quit").run(body)

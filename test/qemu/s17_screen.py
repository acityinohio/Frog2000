#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 17 screen (docs/design.md §6.11 "Screen modes"): every game runs in
Smooth, entered directly; the only fallback is Stock.  On the MCU-mode panel
model (qemu-sf2000/0009, -M sf2000,panel-mcu=on).

The model: the VOU streams into the ST7789V's memory (8080 MCU mode) only
while the pads are on PRGB and RAMWR is armed; the panel scans its memory
on its own oscillator (344 lines of 49 us at the default 10 MHz); GSCAN
(45h) reads that scan line; screendumps show the glass.  Counters (deltas):
  panel-cmd-in-active    panel commands during the active lines: 0
  panel-forbidden-cmd    RAMCTRL, COLMOD, RAMRD, SLPIN, DISPOFF, ...: 0
  panel-ramwr-missing    frames streamed with no RAMWR armed: 0
  panel-partial-frames   frames cut by a pad switch mid-frame: 0
  vou-geometry-mismatch  GMA descriptor geometry != VOU active size: 0
  vou-restart-on-prgb    stream restarted while the pads carried it: 0
  vou-period-ns          the latched stream period
  panel-madctl           the panel's MADCTL

Every card here carries /system/frog2000-tear-off: this scenario is about the
plain Smooth (444 x v, no scan-line read), which is also what a game falls
back to.  Follow, the default, is s22_follow.py.

Phases (one boot each unless said):
  auto     NES on a card as round 5 left it (frogos-screen-state with bans,
           a strike, a pending mark and slow games, the Smooth-only file,
           round 4's choice file): the launcher deletes the files, the game
           comes up in Smooth (16.625 ms, MADCTL 0x70) with no scan-line
           read, no attempt at anything else and no card on the screen; the
           pause menu is in Stock, the resume enters Smooth again, Quit
           leaves Stock for the launcher; a second game of the power-on does
           the same; the session line "display req=auto ..." carries the
           guard's tick numbers and the work times.
  kill     the player SIGKILLed in Smooth (guest/killplayer.c): the marker
           is left and the launcher's frog_fb_open() restores Stock.
  recover  L+R held at power-on: "launcher safe power-on", a game in Stock
           ("reason=safe"), nothing written; the next power-on: Smooth.
  switches /system/frog2000-screen-off and /system/frog2000-noflip: the game
           stays in Stock ("reason=off|noflip").
  clock    the guard on the real code (vou-9mhz-ppm): the 9 MHz stream
           +0.3 % and -0.9 % off: Smooth enters; 6 % short or long: refused
           ("code=period"), the game in Stock.
  dead     vou-clock-glitch=dead (the 9 MHz clock select stops the timing
           generator for good): Smooth refused, the game goes on, the next
           game of the power-on makes no attempt ("reason=broken"); nothing
           on the card.  dead-until-start: a stream that Leave revives.
  wedge    the drawing engine stops answering in a game (ge-wedge): the
           player goes on with the CPU renderer in Stock, no hang watchdog; the next
           game draws with the engine again.
  trace    the write-for-write proof (vou-trace-file): the register writes
           and panel commands of Enter, Leave (pause), Enter (resume) and
           Leave (Quit), and the register snapshot the first Enter starts
           from, equal those of an older player
           (S17S_HEAD_PLAYER, a frog2000-quicknes; without it the phase is
           skipped).  2 boots.
Every boot runs with the panel oracle on (panel-oracle=on): from the
launcher on panel-forbidden-cmd must not move.
S17S_PHASES=auto,kill,recover,switches,clock,dead,wedge,trace (default all).
The fallback image (HZ 250; FROG2000_ASD under a "fallback" directory, or
S17S_FALLBACK=1) never enters a mode: a game stays in Stock
("reason=fallback").
Artefacts: $OUT/test/s17-screen/{*.png,sheet.png,*-log.txt,*-state.txt}.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

PHASES = os.environ.get("S17S_PHASES",
                        "auto,kill,recover,switches,clock,dead,wedge,trace").split(",")
FALLBACK = os.environ.get("S17S_FALLBACK",
                          "1" if "/fallback/" in os.path.abspath(C.ASD) else "0") == "1"

BOOT_NS = 20450909
TEAR_OFF = "system/frog2000-tear-off"
SMOOTH_NS = 16625333     # 444 x 337 at 9 MHz (NES, 60.0988 Hz)
SAFE = ["panel-cmd-in-active", "panel-forbidden-cmd", "panel-ramwr-missing",
        "panel-partial-frames", "vou-geometry-mismatch", "vou-restart-on-prgb"]
CTRS = SAFE + ["panel-scans", "panel-frames", "panel-gpio-frames"]
M_OTHER = r"frog2000: screen: (survey|locked)|frog2000: player screen (offer|locked|rot|fallback)"
R5_CARD = {
    "system/frogos-screen-state": "rev=5 cap=smooth sdead=2 sban=9/10 pend=entry strike=1 "
                                  "ban=39/40 late=1/0a1b2c3d:7\n",
    "system/frogos-screen-smooth": "",
    "system/frogos-screen-choice": "mode=stock rev=1 why=kept\n",
}

def trace_norm(text):
    """The trace as tokens (vou-trace-file, 0009): the "S" snapshot lines,
    then every write and panel command.  Waiting does not write, so the
    sequence is the code's; only the count of the paced queue's re-arms
    depends on how long the game ran: a run of whole re-arm transactions
    becomes one token."""
    toks = [l.strip() for l in text.splitlines() if l.strip()]
    out, chunk, prev = [], [], None

    def rearm(c):     # pads, GPIO and window/RAMWR only: no timing, no MADCTL
        return all(t in ("C 2a", "C 2b", "C 2c") or
                   (t.startswith("W 188004") or t.startswith("W 188005")) for t in c)
    for t in toks:
        chunk.append(t)
        if t == "C 2c":
            if not (rearm(chunk) and chunk == prev):
                out.extend(chunk)
            prev, chunk = chunk, []
    return out + chunk


def snap(m):
    return {k: int(m.qom_get(k)) for k in CTRS}


def delta(a, b):
    return {k: b[k] - a[k] for k in CTRS}


def body(sc):
    fails, shots, labels = [], [], []

    def check(cond, msg):
        if cond:
            sc.log("ok: " + msg)
        else:
            fails.append(msg)
            sc.log("FAILED: " + msg)

    def safe(d, what):
        bad = {k: d[k] for k in SAFE if d[k]}
        check(not bad, "%s: no unsafe panel event (%s)" % (what, bad or "all 0"))

    def state(m, ns, madctl, what):
        p, md = int(m.qom_get("vou-period-ns")), int(m.qom_get("panel-madctl"))
        check(p == ns and md == madctl, "%s: stream %d ns (want %d), MADCTL 0x%02x (want 0x%02x)"
              % (what, p, ns, md, madctl))

    def shot(m, name, label):
        shots.append(m.screendump(name + ".png", freeze=True))
        labels.append(label)
        return shots[-1]

    C.need_real_launcher()
    if not any("panel-mcu=" in l for l in os.popen(fq.QEMU + " -M sf2000,help 2>&1")):
        raise C.Skip("board model without panel-mcu (tools/qemu-sf2000/0009)")
    props = {"panel-mcu": "on", "panel-oracle": "on"}
    boot_fc = {}
    nes = os.path.splitext(os.path.basename(C.ROM_FOR["nes"]))[0]

    def booted(m, what):
        boot_fc[id(m)] = int(m.qom_get("panel-forbidden-cmd"))
        sc.log("%s: panel-forbidden-cmd at the launcher = %d (the boot's screen service)"
               % (what, boot_fc[id(m)]))

    def close_check(m, what):
        n = int(m.qom_get("panel-forbidden-cmd"))
        check(n == boot_fc.get(id(m), -1),
              "%s: no forbidden panel command after the boot (%d at the launcher, %d at the end)"
              % (what, boot_fc.get(id(m), -1), n))
        m.close()

    def pull(img, path, name):
        dest = os.path.join(sc.dir, name)
        if os.path.exists(dest):
            os.unlink(dest)
        try:
            p = fq.pull(img, path, dest)
        except fq.QemuError:
            return None          # not on the card
        return open(p).read() if p and os.path.exists(p) else None

    def game_card(name, files=None, extra=()):
        C.need_players(["quicknes"])
        o = C.overlay("s17-screen-" + name)
        C.put(o, "system/cores/frog2000-quicknes", src=C.player("quicknes"), mode=0o755)
        for rel, text in (files or {}).items():
            C.put(o, rel, data=text)
        for rel in tuple(extra) + (TEAR_OFF,):
            C.put(o, rel, data="")
        return C.image("s17-screen-" + name, [C.sd_tree(), C.debug_overlay(),
                                             C.rom_overlay(["nes"]), o])

    def boot(img, name):
        m = sc.machine(img, C.ASD, props=props, sub=name)
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 60)
        booted(m, name)
        return m

    def left(img):
        names = fq.ls(img, "/system") or []
        return sorted(n for n in names if n.startswith("frog2000-screen"))

    if FALLBACK:
        img = game_card("fb-game", {"system/frogos-screen-choice": "mode=smooth rev=1 why=kept\n"})
        m = boot(img, "fb-game")
        C.launch(sc, m, "nes", nes)
        r = C.wait_or_fail(m, r"frog2000: player screen stock reason=(\S+)", 60)
        check(r.group(1) == "fallback", "fallback: the player stays in Stock (reason=%s)" % r.group(1))
        C.first_frame(sc, m, "nes")
        m.gsleep(2.0)
        check(m.find(r"frog2000: player screen (enter|resume) mode=") is None,
              "fallback: no mode entered")
        state(m, BOOT_NS, 0x70, "fallback: game in Stock")
        shot(m, "fallback-game", "fallback: NES in Stock")
        close_check(m, "fallback-game")
        fq.contact_sheet(shots, os.path.join(sc.dir, "sheet.png"), cols=3, labels=labels)
        if fails:
            raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
        return "fallback image: no mode entered"

    if "auto" in PHASES:
        img = game_card("auto", R5_CARD)
        m = boot(img, "auto")
        a0 = snap(m)
        trace = os.path.join(sc.dir, "auto-trace.txt")
        if os.path.exists(trace):
            os.unlink(trace)
        m.qom_set("vou-trace-file", trace)
        C.launch(sc, m, "nes", nes)
        C.wait_or_fail(m, r"frog2000: player screen auto mode=smooth", 60)
        C.first_frame(sc, m, "nes")
        r = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+) code=(\S+)", 60)
        check(r.group(1) == "0", "auto: Smooth entered (code %s)" % r.group(2))
        m.gsleep(2.0)
        state(m, SMOOTH_NS, 0x70, "game in Smooth")
        safe(delta(a0, snap(m)), "Smooth entry")
        shot(m, "auto-smooth", "NES in Smooth (automatic)")
        C.pause(sc, m)
        m.gsleep(0.5)
        state(m, BOOT_NS, 0x70, "pause menu in Stock")
        a = snap(m)
        mark = m.cursor
        C.resume(sc, m)
        r = C.wait_or_fail(m, r"frog2000: player screen resume mode=smooth r=(-?\d+)", 30, since=mark)
        check(r.group(1) == "0", "resume: Smooth entered again")
        m.gsleep(2.0)
        safe(delta(a, snap(m)), "game after resume")
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(1.0)
        state(m, BOOT_NS, 0x70, "launcher after Quit")
        # a second game of the same power-on: Smooth again
        mark = m.mark()
        m.press("a")
        C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mark)
        r = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+)", 90, since=mark)
        check(r.group(1) == "0", "second game: Smooth")
        m.gsleep(1.0)
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(1.0)
        m.qom_set("vou-trace-file", "")
        cmds = [l.split()[1].lower() for l in open(trace).read().splitlines() if l.startswith("C ")]
        check(len(cmds) > 10 and "45" not in cmds and "b2" not in cmds and "2e" not in cmds,
              "auto: no scan-line read, porch or memory-read command in two games (%d commands: %s)"
              % (len(cmds), " ".join(sorted(set(cmds)))))
        check(m.find(M_OTHER) is None, "auto: no survey, no attempt at another mode, no offer")
        close_check(m, "auto")
        check(left(img) == [], "auto: round 5's screen files are gone, nothing new (%s)" % left(img))
        log = pull(img, "/system/frog2000-log.txt", "auto-log.txt") or ""
        check("display-probe" not in log, "log: no display-probe line")
        sess = [l for l in log.splitlines() if l.startswith("display req=auto")]
        check(len(sess) == 2 and all(" mode=stock code=- " in l and " ran=smooth fb=- " in l and
                                     " work_p95_us=" in l for l in sess),
              "log: two session lines, req=auto, ran=smooth, work times (%d)" % len(sess))
        if sess:
            g = dict(kv.split("=", 1) for kv in sess[0].split() if "=" in kv)
            check(int(g.get("stock_ticks", "0")) > 0 and abs(int(g.get("ratio_ppm", "99999"))) < 2000
                  and abs(int(g.get("abs_ppm", "99999"))) < 20000,
                  "log: the guard's tick numbers (cnt_khz=%s stock_ticks=%s mode_ticks=%s "
                  "ratio_ppm=%s abs_ppm=%s low_ppm=%s)"
                  % (g.get("cnt_khz"), g.get("stock_ticks"), g.get("mode_ticks"),
                     g.get("ratio_ppm"), g.get("abs_ppm"), g.get("low_ppm")))

    if "kill" in PHASES:
        o = C.overlay("s17-screen-kill")
        C.need_guest_bins()
        C.put(o, "system/cores/frog2000-quicknes", src=os.path.join(C.GUEST_BIN, "killplayer"), mode=0o755)
        C.put(o, "system/cores/frog2000-quicknes.real", src=C.player("quicknes"), mode=0o755)
        C.put(o, TEAR_OFF, data="")
        img = C.image("s17-screen-kill", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["nes"]), o])
        m = boot(img, "kill")
        mk = m.mark()
        C.launch(sc, m, "nes", nes)
        r = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+)", 60, since=mk)
        m.gsleep(1.0)
        state(m, SMOOTH_NS, 0x70, "kill: game in Smooth")
        C.wait_or_fail(m, r"frog2000-test: killplayer killed=1 signal=9", 60, since=mk)
        C.wait_or_fail(m, r"frog2000: screen: marker found; restoring Stock", 30, since=mk)
        C.wait_or_fail(m, C.M_GAMES, 60, since=mk)
        m.gsleep(1.0)
        a = snap(m)
        m.gsleep(1.0)
        d = delta(a, snap(m))
        state(m, BOOT_NS, 0x70, "after the SIGKILL: Stock")
        check(d["panel-gpio-frames"] == 0 and d["panel-frames"] > 30,
              "after the SIGKILL: the pads stream again (%d frames, %d on GPIO pads)"
              % (d["panel-frames"], d["panel-gpio-frames"]))
        shot(m, "kill-after", "launcher after a SIGKILL in Smooth")
        close_check(m, "kill")

    if "recover" in PHASES:
        img = game_card("recover", R5_CARD)
        m = sc.machine(img, C.ASD, props=props, sub="recover")
        m.start()
        m.hold(["l", "r"])
        C.wait_or_fail(m, r"frog2000: launcher safe power-on held=\S+", C.BOOT_TIMEOUT + 60)
        C.wait_or_fail(m, r"frog2000: launcher first-frame", 60)
        m.release(["l", "r"])
        C.wait_or_fail(m, C.M_SYSTEMS, 60)
        booted(m, "recover")
        C.launch(sc, m, "nes", nes)
        r = C.wait_or_fail(m, r"frog2000: player screen stock reason=(\S+)", 60)
        check(r.group(1) == "safe", "recover: the game of this power-on is in Stock (reason=%s)"
              % r.group(1))
        C.first_frame(sc, m, "nes")
        m.gsleep(1.5)
        state(m, BOOT_NS, 0x70, "recover: game in Stock")
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(1.0)
        close_check(m, "recover")
        check(left(img) == [], "recover: no screen file on the card (%s)" % left(img))
        # the next power-on: Smooth
        m = boot(img, "recover2")
        C.launch(sc, m, "nes", nes)
        C.first_frame(sc, m, "nes")
        r = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+)", 60)
        check(r.group(1) == "0", "recover: the next power-on uses Smooth")
        m.gsleep(1.5)
        state(m, SMOOTH_NS, 0x70, "recover: next power-on in Smooth")
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(1.0)
        close_check(m, "recover2")

    if "clock" in PHASES:
        # the guard's go/no-go on the real code (vou-9mhz-ppm: the 9 MHz
        # stream's period off): within 1 % either way Smooth enters, 6 %
        # either way it is refused ("period"), the game runs in Stock
        img = game_card("clock")
        m = boot(img, "clock")
        for ppm, want in ((3000, 1), (-9000, 1), (-60000, 0), (60000, 0)):
            m.qom_set("vou-9mhz-ppm", ppm)
            mark = m.mark()
            if ppm == 3000:
                C.launch(sc, m, "nes", nes)
            else:       # back in the game list on the same game
                m.press("a")
                C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mark)
            r = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+) code=(\S+)", 90,
                               since=mark)
            if want:
                check(r.group(1) == "0", "clock %+d ppm: Smooth enters (code %s)" % (ppm, r.group(2)))
                m.gsleep(1.0)
                p, want_ns = int(m.qom_get("vou-period-ns")), SMOOTH_NS * (1 + ppm / 1e6)
                check(abs(p - want_ns) < 3 and int(m.qom_get("panel-madctl")) == 0x70,
                      "clock %+d ppm: game in Smooth (stream %d ns, want %.0f)" % (ppm, p, want_ns))
            else:
                check(r.group(1) != "0" and r.group(2) == "period",
                      "clock %+d ppm: Smooth refused (r=%s code=%s)" % (ppm, r.group(1), r.group(2)))
                m.gsleep(1.0)
                state(m, BOOT_NS, 0x70, "clock %+d ppm: game in Stock" % ppm)
            C.quit_game(sc, m, load_enabled=False)
            m.gsleep(1.0)
        m.qom_set("vou-9mhz-ppm", 0)
        close_check(m, "clock")
        log = pull(img, "/system/frog2000-log.txt", "clock-log.txt") or ""
        sess = [l for l in log.splitlines() if l.startswith("display req=auto")]
        check(len(sess) == 4 and sum(" code=period " in l for l in sess) == 2,
              "clock: four session lines, two with code=period (%s)"
              % [l.split(" hz=")[0] for l in sess])
        check(left(img) == [], "clock: a refused Smooth writes no screen file (%s)" % left(img))

    if "dead" in PHASES:
        # a stream that Leave cannot revive: no more modes until power-off
        # (/run/frog2000-screen-broken), nothing on the card; the next
        # power-on tries again
        img = game_card("dead")
        for n, glitch in ((1, "dead-until-start"), (2, "dead")):
            m = sc.machine(img, C.ASD, props=dict(props, **{"vou-clock-glitch": glitch}),
                           sub="dead%d" % n)
            C.boot_to_launcher(sc, m)
            C.wait_or_fail(m, C.M_SYSTEMS, 60)
            booted(m, "dead%d" % n)
            mark = m.mark()
            C.launch(sc, m, "nes", nes)
            if glitch == "dead":     # no stream, no picture: the marker only
                C.wait_or_fail(m, C.M_PLAYER_FIRST, 60, since=mark)
            else:
                C.first_frame(sc, m, "dead%d" % n)
            r = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+) code=(\S+)", 90,
                               since=mark)
            gone = r"frog2000: screen: stream dead after leave; modes off until power-off"
            if glitch == "dead":
                check(r.group(1) != "0", "dead%d: Smooth refused (code %s)" % (n, r.group(2)))
                C.wait_or_fail(m, gone, 30, since=mark)
            else:
                m.gsleep(2.0)
                check(m.find(gone) is None, "dead%d: a stream that Leave revives (r=%s code=%s)"
                      % (n, r.group(1), r.group(2)))
            m.gsleep(1.0)
            C.quit_game(sc, m, load_enabled=False)
            m.gsleep(0.5)
            if glitch == "dead":
                mark = m.mark()
                m.press("a")
                C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mark)
                r = C.wait_or_fail(m, r"frog2000: player screen stock reason=(\S+)", 60, since=mark)
                check(r.group(1) == "broken", "dead%d: the next game makes no attempt (reason=%s)"
                      % (n, r.group(1)))
                C.wait_or_fail(m, C.M_PLAYER_FIRST, 60, since=mark)
            m.close()
        check(left(img) == [], "dead: no screen file on the card (%s)" % left(img))

    if "wedge" in PHASES:
        img = game_card("wedge")
        m = boot(img, "wedge")
        C.launch(sc, m, "nes", nes)
        C.first_frame(sc, m, "nes")
        C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=0", 60)
        m.gsleep(2.0)
        mark = m.mark()
        m.qom_set("ge-wedge", True)
        C.wait_or_fail(m, r"using CPU renderer", 60, since=mark)
        m.gsleep(8.0)
        check(m.find(r"hang watchdog|frog2000: game exit|frog2000: player exit", since=mark) is None,
              "wedge: the game goes on with the CPU renderer, no hang watchdog")
        state(m, BOOT_NS, 0x70, "wedge: the CPU renderer plays in Stock")
        shot(m, "wedge", "NES, CPU renderer after the engine wedged")
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(0.5)
        m.qom_set("ge-wedge", False)
        mark = m.mark()
        m.press("a")
        C.wait_or_fail(m, C.M_LAUNCH, C.STEP_TIMEOUT, since=mark)
        C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=0", 90, since=mark)
        m.gsleep(6.0)
        check(m.find(r"hang watchdog|CPU renderer", since=mark) is None,
              "wedge: the next game draws with the engine, for more than 5 s")
        state(m, SMOOTH_NS, 0x70, "wedge: next game in Smooth")
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(0.5)
        close_check(m, "wedge")

    if "trace" in PHASES:
        # smooth-trace: every register write and panel command of a Smooth
        # Enter, the Leave at the pause, the Enter at the resume and the
        # Leave at Quit equal the round-4 card's (e2a8792, the player the
        # device ran), and so does the register state the first Enter
        # starts from.
        head = os.environ.get("S17S_HEAD_PLAYER",
                              os.path.join(C.OUT, "test", "display-head", "player", "frog2000-quicknes"))
        if not os.path.isfile(head):
            print("trace: SKIP (no older player %s to compare with)" % head)
        else:
            traces = {}
            for who, pl in (("head", head), ("new", C.player("quicknes"))):
                o = C.overlay("s17-screen-trace-" + who)
                if who == "head":        # it asks unless its choice file is there (killplayer.c)
                    C.need_guest_bins()
                    C.put(o, "system/cores/frog2000-quicknes", mode=0o755,
                          src=os.path.join(C.GUEST_BIN, "killplayer"))
                    C.put(o, "system/cores/frog2000-quicknes.real", src=pl, mode=0o755)
                    C.put(o, "system/cores/frog2000-quicknes.choice", data="")
                else:
                    C.put(o, "system/cores/frog2000-quicknes", src=pl, mode=0o755)
                    C.put(o, TEAR_OFF, data="")
                img = C.image("s17-screen-trace-" + who, [C.sd_tree(), C.debug_overlay(),
                                                          C.rom_overlay(["nes"]), o])
                m = boot(img, "trace-" + who)
                main = os.path.join(sc.dir, "trace-%s.txt" % who)
                if os.path.exists(main):
                    os.unlink(main)
                m.qom_set("vou-trace-file", main)
                C.launch(sc, m, "nes", nes)
                r = C.wait_or_fail(m, r"frog2000: player screen enter mode=smooth r=(-?\d+)", 90)
                check(r.group(1) == "0", "trace %s: Smooth entered" % who)
                m.gsleep(1.0)
                C.pause(sc, m)
                m.gsleep(0.5)
                mark = m.mark()
                C.resume(sc, m)
                C.wait_or_fail(m, r"frog2000: player screen resume mode=smooth r=0", 30, since=mark)
                m.gsleep(1.0)
                C.quit_game(sc, m, load_enabled=False)
                m.gsleep(0.5)
                m.qom_set("vou-trace-file", "")
                close_check(m, "trace-" + who)
                traces[who] = trace_norm(open(main).read())
            same = traces["head"] == traces["new"]
            if not same:
                import difflib
                d = list(difflib.unified_diff(traces["head"], traces["new"], "head", "new", n=2,
                                              lineterm=""))
                sc.log("trace diff (first 40 lines):\n" + "\n".join(d[:40]))
            check(same, "trace: Smooth Enter/Leave writes, panel commands and the starting "
                  "register state equal the round-4 card's (%d tokens)" % len(traces["new"]))

    if "switches" in PHASES:
        for sw, why in (("frog2000-screen-off", "off"), ("frog2000-noflip", "noflip")):
            img = game_card("sw-" + why, extra=["system/" + sw])
            m = boot(img, "sw-" + why)
            C.launch(sc, m, "nes", nes)
            r = C.wait_or_fail(m, r"frog2000: player screen stock reason=(\S+)", 60)
            check(r.group(1) == why, "%s: the player stays in Stock (reason=%s)" % (sw, r.group(1)))
            C.first_frame(sc, m, "nes")
            m.gsleep(2.0)
            check(m.find(r"frog2000: player screen (enter|resume) mode=") is None,
                  "%s: no screen mode entered" % sw)
            state(m, BOOT_NS, 0x70, "%s: game in Stock" % sw)
            close_check(m, "sw-" + why)

    fq.contact_sheet(shots, os.path.join(sc.dir, "sheet.png"), cols=3, labels=labels)
    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "%d phases" % len(PHASES)


if __name__ == "__main__":
    C.Scenario("s17-screen", "Smooth for every game, round-5 card, kill, L+R, kill switches, "
               "guard ratio, dead stream, trace against round 4").run(body)

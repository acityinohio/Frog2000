#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 22 follow (docs/design.md §6.11 "Follow"): Smooth at the game's own rate,
every page composed so that a panel refresh shows one whole game frame.  On
the panel model of qemu-sf2000/0009 with 0011 (the scan-line counter rests at
1 round the blanking, as on the console).

The pictures come from three small ROMs written here: every game frame is one
flat shade, another one each frame, so that a screenshot of the glass (one
panel refresh) with two shades in it is a refresh with two game frames in it.

  play    GB (padded 160x144), NES (256x240, a second game of the power-on) and
          PC Engine (256x240, a rate that its core rounds): entered, the
          refreshes whole, pause, resume, Quit; no unsafe panel event; the
          session lines.
  plain   the same GB game with /system/frog2000-tear-off: 444 x v, the tear is
          there (the check itself works).
  reads   the scan-line reads turn to garbage in the game: it plays on, no
          mode switch; the next game (its survey fails) is in plain Smooth.
  slip    the stream slips by 3, 12 and 30 lines in the game (the console
          once left Follow in 5 of 12 sessions because of something like
          it): measured, and the refreshes are whole again within 30 of them.
  stall   the drawing engine does not answer for 1.5 s in the game (the console
          had 11 pauses of 1.4 to 2.5 s of it in 45 s): no pause
          over 100 ms, no underrun, plain pages from then on; then it never
          answers again: the CPU renderer in Stock.
  submit  the engine stops at the moment the player hands it a list (a
          breakpoint in the kernel's driver): the pause is no longer than with
          "stall" (the library once waited 1 s more there).
  engine  faults of the engine that are theories (qemu-sf2000/0012: a stretch
          that lands after the copies of its list; copies that draw nothing
          after a stretch in their list): the pages are whole all the same.
          Copies that draw nothing when their source position is not 0,0: the
          check of the finished pages sees it, the drawing changes (way=3) and
          is whole again.  No copy at all: Follow ends (follow=strips).
          S22_ENGINE=1: only the first two faults, and an old player may run.
S22_PHASES=play,plain,reads,slip,stall,submit,engine (default all).
Artefacts: $OUT/test/s22-follow/."""
import importlib.util
import os
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

PHASES = os.environ.get("S22_PHASES", "play,plain,reads,slip,stall,submit,engine").split(",")
SAFE = ["panel-cmd-in-active", "panel-forbidden-cmd", "panel-ramwr-missing",
        "panel-partial-frames", "vou-geometry-mismatch", "vou-restart-on-prgb"]
GE_SUBMIT = 0x20002308          # _IO(35, 8), the engine's driver
ENTER = r"frog2000: player screen enter mode=smooth r=(-?\d+) code=(\S+)"
SMOOTH = r"frog2000: screen: Smooth h_total=(\d+) v_total=(\d+) .*follow=(\d)"


class Gdb:
    """QEMU's gdb stub, for writes to the video unit's registers that the
    guest does not know of.  Connecting stops the machine, close() lets it go."""

    def __init__(self, m):
        path = os.path.join(m.outdir, "gdb.sock")
        if not os.path.exists(path):
            m.hmp("gdbserver unix:%s,server=on,wait=off" % path)
        self.s = socket.socket(socket.AF_UNIX)
        self.s.settimeout(10)
        self.s.connect(path)
        self.cmd("?")
        if self.cmd("Qqemu.PhyMemMode:1") != "OK":
            raise C.Fail("gdb stub: no physical memory mode")

    def cmd(self, t):
        self.s.sendall(("$%s#%02x" % (t, sum(t.encode()) & 255)).encode())
        b = b""
        while b"#" not in b or len(b) < b.index(b"#") + 3:
            c = self.s.recv(4096)
            if not c:
                raise C.Fail("gdb stub: closed")
            b += c
        self.s.sendall(b"+")
        return b[b.index(b"$") + 1:b.index(b"#")].decode()

    def get(self, a):
        return int.from_bytes(bytes.fromhex(self.cmd("m%x,4" % a)), "little")

    def put(self, a, v):
        if self.cmd("M%x,4:%s" % (a, v.to_bytes(4, "little").hex())) != "OK":
            raise C.Fail("gdb stub: write failed")

    def lines(self, d):
        """The stream's frames d lines longer (all five places)."""
        v = (self.get(0x1880800C) >> 16) + d
        for a in (0x18808018, 0x18808048):          # these four read as 0
            self.put(a, 0x24 << 16 | v)
        for a in (0x1880802C, 0x1880805C):
            self.put(a, v << 16 | 0x07FF)
        self.put(0x1880800C, (self.get(0x1880800C) & 0xFFFF) | v << 16)

    def stop_at(self, addr, reg, value, nth):
        """Run until the code at addr is reached the nth time with this value in
        the register; the machine stands there."""
        b = "0,%x,4" % addr
        while nth:
            self.cmd("Z" + b)
            self.cmd("c")
            r = int.from_bytes(bytes.fromhex(self.cmd("p%x" % reg)), "little")
            nth -= r == value
            self.cmd("z" + b)
            if nth:
                self.cmd("s")

    def close(self):
        self.cmd("D")
        self.s.close()


def slip(m, d):
    """One frame of the stream (now and then two) d lines longer."""
    g = Gdb(m)
    g.lines(d)
    t = m.guest_us()
    g.close()
    while m.guest_us() - t < 16700:         # a frame: 16667
        time.sleep(0.0005)
    g = Gdb(m)
    g.lines(-d)
    t = m.guest_us() - t
    g.close()
    return t


def gb_rom():
    r = bytearray(0x8000)
    r[0x100:0x104] = b"\x00\xc3\x50\x01"
    r[0x134:0x13A] = b"SHADES"
    code = bytes([0xF3,                          # di
                  0xF0, 0x44, 0xFE, 144, 0x20, 0xFA,   # wait for line 144
                  0x04, 0x78, 0xE6, 0x03, 0x6F, 0x26, 0x02, 0x7E, 0xE0, 0x47,  # BGP = table[++b & 3]
                  0xF0, 0x44, 0xFE, 144, 0x28, 0xFA,   # wait for its end
                  0x18, 0xE8])
    r[0x150:0x150 + len(code)] = code
    r[0x200:0x204] = bytes([0x00, 0x55, 0xAA, 0xFF])
    x = 0
    for b in r[0x134:0x14D]:
        x = (x - b - 1) & 0xFF
    r[0x14D] = x
    return bytes(r)


def nes_rom():
    prg = bytearray(0x4000)
    main = bytes([0x78, 0xD8, 0xA2, 0xFF, 0x9A,        # sei cld ldx #ff txs
                  0x2C, 0x02, 0x20, 0x10, 0xFB, 0x2C, 0x02, 0x20, 0x10, 0xFB,
                  0xA9, 0x80, 0x8D, 0x00, 0x20, 0xA9, 0x08, 0x8D, 0x01, 0x20])
    main += bytes([0x4C, len(main), 0xC0])
    prg[0:len(main)] = main
    nmi = bytes([0xE6, 0x10, 0xA5, 0x10, 0x29, 0x03, 0xAA, 0x2C, 0x02, 0x20,
                 0xA9, 0x3F, 0x8D, 0x06, 0x20, 0xA9, 0x00, 0x8D, 0x06, 0x20,
                 0xBD, 0x00, 0xC2, 0x8D, 0x07, 0x20,
                 0xA9, 0x00, 0x8D, 0x06, 0x20, 0x8D, 0x06, 0x20,
                 0x8D, 0x05, 0x20, 0x8D, 0x05, 0x20, 0x40])
    prg[0x100:0x100 + len(nmi)] = nmi
    prg[0x200:0x204] = bytes([0x0F, 0x11, 0x16, 0x2A])
    prg[0x3FFA:0x4000] = bytes([0x00, 0xC1, 0x00, 0xC0, 0x40, 0xC1])
    return b"NES\x1a\x01\x01\x00\x00" + bytes(8) + bytes(prg) + bytes(0x2000)


def pce_rom():
    """No tile has a dot, so the picture is colour 0: another one from each vertical blanking on."""
    spec = importlib.util.spec_from_file_location("prcarts", os.path.join(C.FROG2000, "tools/pr-carts.py"))
    carts = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(carts)
    rows = ["reset", ("sei",), ("csh",), ("cld",), ("ldx#", 255), ("txs",), ("txa",), ("tam", 1), ("lda#", 0xF8), ("tam", 2),
            ("stz", 0x2000), ("tii", 0x2000 | 0x2001 << 16 | 0x1FFF << 32), ("lda#", 5), ("sta", 0x1402),
            ("st0", 0), ("st1", 0), ("st2", 0), ("st0", 2), ("ldy#", 0x80), ("ldx#", 0),
            "clear", ("st1", 0), ("st2", 0), ("inx",), ("bne", "clear"), ("iny",), ("bne", "clear"), ("stz", 0x400)]
    for reg, v in ((5, 0x88), (7, 0), (8, 0), (9, 0), (10, 0x0202), (11, 0x031F), (12, 0x0F02), (13, 0xEF), (14, 3)):
        rows += [("st0", reg), ("st1", v & 255), ("st2", v >> 8)]
    rows += [("cli",), "loop", ("bra", "loop"),
             "irq", ("pha",), ("phx",), ("lda", 0), ("and#", 0x20), ("beq", "other"), ("incz", 0x10), ("ldaz", 0x10), ("and#", 3), ("tax",),
             ("stz", 0x402), ("stz", 0x403), ("ldax", "low"), ("sta", 0x404), ("ldax", "high"), ("sta", 0x405),
             "other", ("plx",), ("pla",), "none", ("rti",),
             "low", bytes([0x00, 0x07, 0x38, 0xC0]), "high", bytes([0, 0, 0, 1])]       # black, blue, red, green
    code, at = carts.assemble(rows, 0xE000, carts.PCE_OPS, 0x1F00)
    bank = bytearray(code.ljust(0x2000, b"\xea"))
    for k, n in enumerate(("irq", "irq", "none", "none", "reset")):
        bank[0x1FF6 + 2 * k:0x1FF8 + 2 * k] = at[n].to_bytes(2, "little")
    return bytes(bank) * 4


def body(sc):
    if "panel-gscan-ideal=" not in os.popen(fq.QEMU + " -M sf2000,help 2>&1").read():
        raise C.Skip("the QEMU has no patch 0011 (tools/qemu-sf2000/build.sh)")
    if "/fallback/" in os.path.abspath(C.ASD):
        raise C.Skip("the fallback image shows games in Stock")
    fails = []

    def check(cond, msg):
        sc.log(("ok: " if cond else "FAILED: ") + msg)
        if not cond:
            fails.append(msg)

    C.need_real_launcher()
    if not any("panel-gscan-ideal=" in l for l in os.popen(fq.QEMU + " -M sf2000,help 2>&1")):
        raise C.Skip("board model without panel-gscan-ideal (tools/qemu-sf2000/0011)")
    cores = ["gambatte", "quicknes"] + ["pce_fast"] * ("play" in PHASES)    # test/mutations.sh builds only two
    C.need_players(cores)

    def boot(name, files=(), props=None):
        o = C.overlay("s22-" + name)
        for c in cores:
            C.put(o, "system/cores/frog2000-" + c, src=C.player(c), mode=0o755)
        for f in files:
            C.put(o, f, data="")
        for rel, data in (("rom/gb/shades.gb", gb_rom()), ("rom/nes/shades.nes", nes_rom()), ("rom/pce/shades.pce", pce_rom())):
            p = os.path.join(o, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as fh:
                fh.write(data)
        img = C.image("s22-" + name, [C.sd_tree(), C.debug_overlay(), o])
        p = {"panel-mcu": "on", "panel-oracle": "on", "panel-osc-hz": "10000000",
             "panel-osc-drift-ppm-s": "-17"}
        p.update(props or {})
        m = sc.machine(img, C.ASD, props=p, sub=name)
        C.boot_to_launcher(sc, m)
        C.wait_or_fail(m, C.M_SYSTEMS, 60)
        return img, m

    def start(m, sysid, first=True):
        mark = m.mark()
        C.launch(sc, m, sysid, "shades")
        r = C.wait_or_fail(m, ENTER, 90, since=mark)
        s = m.find(SMOOTH, since=mark)
        return r, s

    def mixed(m, name, n=24):
        """Percent of the picture not in the refresh's main shade, per refresh."""
        out = []
        for i in range(n):
            p = m.screendump("%s-%02d.png" % (name, i), freeze=True)
            im = fq.load_rgb(p)
            im = im if hasattr(im, "crop") else im[-1]
            w, h = im.size
            box = im.crop((w // 10 + 4, 40, w - w // 10 - 4, h - 8))    # inside the GB borders
            c = sorted((k for k, _ in box.getcolors(1 << 20)), reverse=True)
            out.append(100.0 * (1 - c[0] / float(box.size[0] * box.size[1])))
            if out[-1] <= 2 and i > 2:
                os.unlink(p)
            m.gsleep(0.05 + 0.013 * (i % 5))
        sc.log("%s: percent of other frames in a refresh: %s" % (name, " ".join("%.1f" % x for x in out)))
        return out

    def lines(img, name, req):
        """The session lines (req=auto), or those of the pauses (req=pause)."""
        dest = os.path.join(sc.dir, name + "-log.txt")
        fq.pull(img, "/system/frog2000-log.txt", dest)
        out = [l for l in open(dest).read().splitlines() if l.startswith("display req=" + req)]
        return [dict(kv.split("=", 1) for kv in l.split() if "=" in kv) for l in out]

    def sessions(img, name):
        return lines(img, name, "auto")

    def held(s, least):
        """The check of the finished pages: enough points, all of them right."""
        old, new, other, late = [int(v) for v in s["strips"].split("/")]
        base, latch = s["base"].split("/"), s["latch"].split("/")
        return (old >= least and new == other == 0 and int(base[0]) and base[1] == "0" and
                int(latch[0]) and latch[1] == "0")

    def missed(strips2):
        """The points of the drawing that was given up, up to that moment.  A
        missing piece shows what lies under it: the newest frame, or, in a page
        whose base is an older one, a third frame ("neither").  The player gives
        a drawing up when most of at least 32 points (SEEN_JUDGE) are wrong, of
        both kinds together: so more than 16, whenever the fault began.  How they
        divide depends on that moment; the first kind is in every such count."""
        old, new, other = [int(v) for v in strips2.split("/")]
        return new + other > 16 and new > 0

    def counters(m):
        return {k: int(m.qom_get(k)) for k in SAFE}

    def to_systems(m):
        mark = m.mark()
        m.press("b")
        C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)

    if "play" in PHASES:
        img, m = boot("play")
        a = counters(m)
        for s in ("gb", "nes", "pce"):
            r, g = start(m, s)
            check(r.group(1) == "0" and g and g.group(3) == "1" and
                  g.group(1) + "x" + g.group(2) == {"gb": "458x329", "nes": "487x308", "pce": "490x307"}[s],
                  "%s: Smooth at the game's rate (%s)" % (s, g and g.text))
            m.gsleep(4.0)
            x = mixed(m, s)
            check(sum(v < 2 for v in x) >= len(x) - 1, "%s: the refreshes show one game frame" % s)
            C.pause(sc, m)
            m.gsleep(0.3)
            m.screendump("%s-pause.png" % s, freeze=True)
            mark = m.mark()
            C.resume(sc, m)
            C.wait_or_fail(m, r"frog2000: player screen resume mode=smooth r=0", 30, since=mark)
            m.gsleep(3.0)
            x = mixed(m, s + "-resumed", 8)
            check(sum(v < 2 for v in x) >= len(x) - 1, "%s: and after a pause" % s)
            C.quit_game(sc, m, load_enabled=False)
            m.gsleep(0.5)
            to_systems(m)
        b = counters(m)
        check(a == b, "play: no unsafe panel event (%s)" % {k: b[k] - a[k] for k in SAFE if b[k] != a[k]})
        m.close()
        ss = sessions(img, "play")
        check(len(ss) == 3 and all(s.get("follow") == "-" and int(s["ok"]) > 0.9 * int(s["frames"]) and
                                   s["losts"] == "0" and s["ge"] == "0/0" and int(s["copies"]) <= 61 for s in ss),
              "play: three session lines, phase held, no engine fault, at most 61 pieces a page")
        if ss and "strips" in ss[0]:
            check(all(held(s, 100) and s["way"] == "2" for s in ss),
                  "play: the pages read back hold their pieces and are the ones scanned")
            pp = lines(img, "play", "pause")[::2]     # each game: the pause, then Quit's
            check(len(pp) == 3 and all(int(p["frames"]) < int(s["frames"]) and p["way"] == "2"
                                       for p, s in zip(pp, ss)), "play: a line of its own at the pause")
        for s in ss:
            sc.log(" ".join("%s=%s" % (k, s.get(k)) for k in
                            "follow hv frames ok reads rej losts err_rms pages whole tight nokept repeats dropped "
                            "shed snaps copies wake150 wake_out wake_max gap_us ge ge_wait ge_wraps ge_subs "
                            "ge_irq late over way strips base chk fin_us latch refused cut off".split()))

    if "plain" in PHASES:
        img, m = boot("plain", files=["system/frog2000-tear-off"])
        r, g = start(m, "gb")
        check(r.group(1) == "0" and g and g.group(1) == "444" and g.group(3) == "0",
              "tear-off: plain Smooth (%s)" % (g and g.text))
        m.gsleep(2.0)
        x = mixed(m, "plain")
        check(sum(v > 2 for v in x) > len(x) // 2, "tear-off: the refreshes mix game frames")
        C.quit_game(sc, m, load_enabled=False)
        m.close()
        ss = sessions(img, "plain")
        check(len(ss) == 1 and ss[0].get("follow") == "off", "tear-off: follow=off in the log")

    if "reads" in PHASES:
        img, m = boot("reads")
        r, g = start(m, "gb")
        check(g and g.group(3) == "1", "reads: follow on at first")
        m.gsleep(3.0)
        mark = m.mark()
        m.qom_set("panel-gscan", "garbage")
        m.gsleep(6.0)
        check(m.find(r"player screen|hang watchdog|player exit", since=mark) is None,
              "reads: garbage in the game: no mode switch, no hang")
        C.pause(sc, m)
        C.resume(sc, m)
        m.gsleep(1.0)
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(0.5)
        to_systems(m)
        r, g = start(m, "nes")
        check(r.group(1) == "0" and g and g.group(1) == "444" and g.group(3) == "0",
              "reads: the next game in plain Smooth (%s)" % (g and g.text))
        m.gsleep(2.0)
        C.quit_game(sc, m, load_enabled=False)
        m.close()
        ss = sessions(img, "reads")
        check(len(ss) == 2 and int(ss[0]["losts"]) >= 1 and ss[1]["follow"] not in ("-", "off"),
              "reads: the log says so (%s)" % [(s.get("follow"), s.get("losts"), s.get("rej")) for s in ss])

    if "slip" in PHASES:
        img, m = boot("slip")
        r, g = start(m, "nes")
        check(g and g.group(3) == "1", "slip: follow on at first")
        m.gsleep(4.0)
        for d in [int(d) for d in os.environ.get("S22_SLIPS", "3,12,30,-12").split(",")]:
            t = slip(m, d)
            m.gsleep(0.5)
            x = mixed(m, "slip%+d" % d, 12)
            check(sum(v < 2 for v in x) >= len(x) - 1,
                  "slip: %+d lines a frame for %d us: the refreshes are whole 0.5 s later" % (d, t))
            m.gsleep(1.0)
        C.quit_game(sc, m, load_enabled=False)
        m.close()
        ss = sessions(img, "slip")
        sc.log(" ".join("%s=%s" % (k, ss[0].get(k)) for k in "follow hv frames ok reads rej losts err_rms edges ppm "
                        "ppb edge_ns slip lost spin_max lat wake150 wake_max gap_us ge copies".split()))
        check(len(ss) == 1 and ss[0]["follow"] == "-" and int(ss[0].get("slip", "0").split("/")[0]) >= 4 and
              int(ss[0].get("spin_max", 0)) <= 400, "slip: four slips in the log, Follow stays on")

    if "engine" in PHASES:
        few = os.environ.get("S22_ENGINE") == "1"
        if "ge-fault=" not in os.popen(fq.QEMU + " -M sf2000,help 2>&1").read():
            sc.log("engine: left out, the QEMU has no patch 0012 (tools/qemu-sf2000/build.sh)")
        else:
            img, m = boot("engine")
            for s in ("gb", "nes"):
                r, g = start(m, s)
                check(g and g.group(3) == "1", "engine: %s: follow on at first" % s)
                m.gsleep(2.0)
                for f in ("order", "matrix"):
                    m.qom_set("ge-fault", f)
                    m.gsleep(1.0)
                    x = mixed(m, "engine-%s-%s" % (s, f), 16)
                    check(sum(v < 2 for v in x) >= len(x) - 1, "engine: %s, %s: the refreshes are whole" % (s, f))
                C.pause(sc, m)
                C.resume(sc, m)
                m.gsleep(1.5)
                if not few:
                    m.qom_set("ge-fault", "position")
                    C.wait_or_fail(m, r"player follow way=3", 60)
                    m.gsleep(0.5)
                    x = mixed(m, "engine-%s-position" % s, 12)
                    check(sum(v < 2 for v in x) >= len(x) - 1, "engine: %s: whole again, drawn the other way" % s)
                if not few and s == "nes":
                    mark = m.mark()
                    m.qom_set("ge-fault", "strips")
                    C.wait_or_fail(m, r"follow off \(strips\)", 90, since=mark)
                    m.gsleep(0.5)
                    x = mixed(m, "engine-%s-strips" % s, 6)
                    check(any(v > 2 for v in x), "engine: no copy arrives: plain pages")
                m.qom_set("ge-fault", "")
                C.quit_game(sc, m, load_enabled=False)
                m.gsleep(0.5)
                to_systems(m)
            m.close()
            for k in ("pause", "auto"):
                for s in lines(img, "engine", k):
                    sc.log(k + ": " + " ".join("%s=%s" % (n, s.get(n)) for n in
                           "follow way strips strips2 base chk fin_us latch off ge cut copies".split()))
            if not few:
                pp, ss = lines(img, "engine", "pause")[::2], lines(img, "engine", "auto")
                check(len(pp) == 2 and all(held(s, 20) for s in pp),
                      "engine: order, matrix: the check of the pages finds every piece")
                check(len(ss) == 2 and all(s["way"] == "3" and missed(s["strips2"]) for s in ss) and
                      [s["follow"] for s in ss] == ["-", "strips"] and
                      ss[0]["strips"].split("/")[1:3] == ["0", "0"] and int(ss[0]["strips"].split("/")[0]) > 5,
                      "engine: missing pieces are counted, the way changes, and Follow ends when that does not help")

    if "stall" in PHASES:
        img, m = boot("stall")
        r, g = start(m, "gb")
        check(g and g.group(3) == "1", "stall: follow on at first")
        m.gsleep(5.0)
        mark = m.mark()
        m.qom_set("ge-wedge", True)
        m.gsleep(1.5)
        m.qom_set("ge-wedge", False)
        m.gsleep(12.0)          # past two "speed" lines
        check(m.find(r"hang watchdog|player exit|player screen|using CPU renderer", since=mark) is None,
              "stall: the game goes on, no mode switch")
        x = mixed(m, "stall", 8)
        check(any(v > 2 for v in x), "stall: plain pages after it")
        C.quit_game(sc, m, load_enabled=False)
        m.gsleep(0.5)
        to_systems(m)
        # and for good
        r, g = start(m, "nes")
        m.gsleep(3.0)
        mark = m.mark()
        m.qom_set("ge-wedge", True)
        C.wait_or_fail(m, r"using CPU renderer", 60, since=mark)
        m.gsleep(4.0)
        check(m.find(r"hang watchdog|frog2000: player exit", since=mark) is None,
              "stall: an engine that stays away: the game goes on with the CPU renderer")
        C.quit_game(sc, m, load_enabled=False)
        m.close()
        ss = sessions(img, "stall")
        for s in ss:
            sc.log(" ".join("%s=%s" % (k, s.get(k)) for k in "follow gap_us ge ge1 ge_wait ge_irq gap_max frames late".split()))
        check(len(ss) == 2 and all(s.get("follow") == "engine" and s.get("ge", "0/0")[0] == "1" and
                                   "ge1" in s and int(s["gap_us"].split("@")[0]) < 100000 for s in ss),
              "stall: no pause over 100 ms, one fault in the log")
        text = open(os.path.join(sc.dir, "stall-log.txt")).read()
        check(not any(l.startswith("display ") and " trim=" not in l for l in text.splitlines()
                      if "req=auto" in l), "stall: the session lines are whole")

    smap = os.path.join(os.path.dirname(os.path.abspath(C.ASD)), "System.map")
    if "submit" in PHASES and not os.path.exists(smap):
        sc.log("submit: left out, no System.map next to the boot image (os/build.sh)")
    elif "submit" in PHASES:
        ioctl = [int(l.split()[0], 16) for l in open(smap) if l.split()[2] == "sf2000_ge_ioctl"]
        check(len(ioctl) == 1, "submit: the driver is in System.map")
        img, m = boot("submit")
        r, g = start(m, "gb")
        check(g and g.group(3) == "1", "submit: follow on at first")
        m.gsleep(3.0)
        for nth in (1, 2, 3):           # so many lists later
            mark = m.mark()
            d = Gdb(m)
            d.stop_at(ioctl[0], 5, GE_SUBMIT, nth)
            m.qom_set("ge-wedge", True)
            d.close()
            r = C.wait_or_fail(m, r"player engine fault at=(\S+) n=(\d+) down=1", 60, since=mark)
            check(r.group(1) in ("submit", "strips") and r.group(2) == str(nth),
                  "submit: list %d: the player sees it there (%s)" % (nth, r.text))
            m.gsleep(0.3)
            m.qom_set("ge-wedge", False)
            C.wait_or_fail(m, r"player engine back", 60, since=mark)
            m.gsleep(1.0)
        C.quit_game(sc, m, load_enabled=False)
        m.close()
        ss = sessions(img, "submit")
        for s in ss:
            sc.log(" ".join("%s=%s" % (k, s.get(k)) for k in "follow gap_us ge ge1 ge2 ge_wait frames late".split()))
        check(len(ss) == 1 and ss[0]["follow"] == "engine" and ss[0]["ge"].split("/")[0] == "3" and
              int(ss[0]["gap_us"].split("@")[0]) < 100000, "submit: three faults, no pause over 100 ms")

    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "%d phases" % len(PHASES)


if __name__ == "__main__":
    C.Scenario("s22-follow", "Follow: refreshes of one game frame, pause, failing reads, "
               "an engine that stops for a while and for good, one that loses copies").run(body)

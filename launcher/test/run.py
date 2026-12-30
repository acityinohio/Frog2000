#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""launcher/test/run.py: scripted tests of frog2000-launcher (docs/design.md §5).

  run.py [--mode host|mips] [--launcher BIN] [--shots DIR] [TEST...]

Runs the FROG_HOST launcher ($OUT/launcher/host/frog2000-launcher, or with
--mode mips the MIPS FROG_HOST build under qemu-mipsel -cpu 24Kc) against
the fixture trees of mkfixtures.py, with scripted input on a virtual clock
(hostio.c: FROG_LAUNCHER_SCRIPT, FROG_LAUNCHER_VCLOCK=1), the stand-in
player (standin.c) installed as every frog2000-<core> and as frogbench-run,
and checks the frog2000: markers, the host accounting lines, the stand-in's
argv records and the screenshots.  TEST selects tests by name prefix.

The host build has FROG_SD=$OUT/launcher/fx/sd compiled in; every run
copies its fixture tree to $OUT/launcher/fx/work/<mode>-<test>/ and points
that symlink at the copy (tests therefore run one at a time).

Output: one line per check ("ok"/"FAIL"), one per test, and a final
"run.py: PASS|FAIL mode=<m> tests=<n> checks=<n> failures=<n>".  Run
directories: $OUT/launcher/test-out/<mode>/<test>/.  Screenshots of the
"shots" test go to $OUT/launcher/shots/ (host mode) by default.
Exit status 0 only when every check passed.
"""
import argparse
import io
import os
import re
import resource
import shutil
import struct
import subprocess
import sys
import time
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
FROG2000 = os.path.dirname(os.path.dirname(HERE))
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or \
    FROG2000 + "/build/out"
L = os.path.join(OUT, "launcher")
FX = os.path.join(L, "fx")
QEMU = os.environ.get("FROG2000_QEMU_USER",
                      FROG2000 + "/build/in/qemu-user/inst/bin/qemu-mipsel")
STANDIN = os.path.join(L, "host", "standin")
SD = os.path.join(FX, "sd")                      # compiled into the host builds
TMP = os.path.join(FX, "tmp")                    # FROG_TMP_DIR of the host builds
TMPROM = os.path.join(TMP, "frog2000")             # FROG_TMP_ROM_DIR
SDFAIL = os.path.join(TMP, "frog2000-sd-failed")   # the host build's FROG_SD_FAIL_FLAG
SPLASHLIT = os.path.join(TMP, "frog2000-splash-lit")  # sf2000-screen's lit time (host build)
BOOTREC = os.path.join(TMP, "frog2000-boot")       # frog2000-init's boot record (host build)

FRAME_US = 1000000 / 60.0
# main.c pacing (launcher.h): IDLE scans the pad every IDLE_FRAMES frames,
# ACTIVE lasts HOLDOVER_US after the last input edge.
IDLE_FRAMES = 3
HOLDOVER_US = 1000000

# frog_draw.h palette, as the screenshots store it (RGB565 expanded)


def c565(r, g, b):
    v = ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | ((b & 0xff) >> 3)
    r5, g6, b5 = v >> 11, (v >> 5) & 0x3f, v & 0x1f
    return (r5 << 3 | r5 >> 2, g6 << 2 | g6 >> 4, b5 << 3 | b5 >> 2)


C_BG = c565(0x10, 0x14, 0x1c)
C_HEADER = c565(0x1c, 0x24, 0x34)
C_PANEL = c565(0x20, 0x28, 0x38)
C_SEL = c565(0x3a, 0x7b, 0x4c)
C_TEXT = c565(0xf0, 0xf0, 0xf0)
C_DIM = c565(0x90, 0x98, 0xa8)
C_ACCENT = c565(0x7c, 0xd0, 0x6c)
C_WARN = c565(0xf0, 0x40, 0x30)

FROG_SYS_H = os.path.join(FROG2000, "lib", "include", "frog_sys.h")


def toast_table():
    """The exit-status toasts, parsed from the normative comment in
    frog_sys.h (the same parse as test/qemu/common.py), so the
    tests check the launcher against the header, not against a copy."""
    with open(FROG_SYS_H) as f:
        text = f.read()
    vals = {k: int(v) for k, v in re.findall(r"(FROG_EXIT_\w+)\s*=\s*(\d+)", text)}
    table = {}
    for k in ("FROG_EXIT_OK", "FROG_EXIT_LOADFAIL", "FROG_EXIT_INITFAIL", "FROG_EXIT_HANG",
              "FROG_EXIT_NOMEM", "FROG_EXIT_EXECFAIL"):
        m = re.search(r"\*\s+%s\s+(no toast|\"([^\"]*)\")" % k, text)
        if not m or k not in vals:
            raise SystemExit("run.py: cannot parse the toast of %s in %s" % (k, FROG_SYS_H))
        table[vals[k]] = None if m.group(1) == "no toast" else m.group(2)
    m = re.search(r"status >= 128, killed by a signal, or any other code:\s*\n\s*\*\s+\"([^\"]*)\"", text)
    if not m:
        raise SystemExit("run.py: cannot parse the crash toast in %s" % FROG_SYS_H)
    return table, m.group(1)


TOAST, CRASH = toast_table()


def toast_for(status=None, signal=None):
    if signal is not None or status >= 128:
        return CRASH
    return TOAST.get(status, CRASH)


# ---------------------------------------------------------------- results

class Results:
    def __init__(self):
        self.checks = 0
        self.fails = []
        self.test = ""

    def ok(self, cond, msg):
        self.checks += 1
        if cond:
            print("  ok   %s" % msg)
        else:
            print("  FAIL %s" % msg)
            self.fails.append("%s: %s" % (self.test, msg))
        return cond


R = Results()


# ---------------------------------------------------------------- scripts

class Script:
    def __init__(self):
        self.lines = []

    def add(self, f, cmd):
        self.lines.append((f, len(self.lines), "%d %s" % (f, cmd)))
        return self

    def pad(self, f, buttons):
        return self.add(f, "pad " + buttons)

    def tap(self, f, buttons):
        """press at frame f, release at f+1: a 16.7 ms press, always seen
        while the launcher is ACTIVE (within 1 s of the previous input)"""
        self.pad(f, buttons)
        return self.pad(f + 1, "none")

    def press(self, f, buttons):
        """press at frame f for IDLE_FRAMES frames (50 ms): the shortest
        press always seen out of IDLE pacing (main.c "Pacing"; on the
        virtual clock, with no wake latency and no contact bounce); it
        counts on the first wake at or after f, at most IDLE_FRAMES - 1
        frames late"""
        self.pad(f, buttons)
        return self.pad(f + IDLE_FRAMES, "none")

    def taps(self, f, buttons, n, every=2):
        for i in range(n):
            self.tap(f + i * every, buttons)
        return f + n * every

    def shot(self, f, name):
        return self.add(f, "shot " + name)

    def loadshot(self, f, name):
        return self.add(f, "loadshot " + name)

    def batt(self, f, raw, acked=1):
        return self.add(f, "batt %d %d" % (raw, acked))

    def looks(self, f, first, *buttons):
        """while the list opened in frame f opens: these buttons, each down from
        one look at the pad to the next (5 ms) and then up as long"""
        for i, b in enumerate(buttons):
            self.add(f, "look %d %s" % (first + 2 * i, b))
            self.add(f, "look %d none" % (first + 2 * i + 1))
        return self

    def onreturn(self, f, buttons):
        return self.add(f, "onreturn " + buttons)

    def stat(self, f, label):
        return self.add(f, "stat " + label)

    def quit(self, f):
        return self.add(f, "quit")

    def text(self):
        return "\n".join(t for _, _, t in sorted(self.lines)) + "\n"


# ---------------------------------------------------------------- runs

class Ev:
    __slots__ = ("frame", "t", "text")

    def __init__(self, frame, t, text):
        self.frame, self.t, self.text = frame, t, text


class Run:
    """One launcher process: prepare the SD tree, run, parse."""

    def __init__(self, args, name, tree, script, work=None, fresh=True, sdfail=False, env=None,
                 vclock=True, max_frames=20000, shots=None, timeout=600, splash_lit=None,
                 boot_record=None, files=None):
        self.name = name
        self.dir = os.path.join(L, "test-out", args.mode, name)
        if os.path.isdir(self.dir):
            shutil.rmtree(self.dir)
        os.makedirs(self.dir)
        self.shots = shots or os.path.join(self.dir, "shots")
        os.makedirs(self.shots, exist_ok=True)
        self.work = work or os.path.join(FX, "work", "%s-%s" % (args.mode, name))
        if fresh:
            if os.path.isdir(self.work):
                shutil.rmtree(self.work)
            shutil.copytree(os.path.join(FX, "trees", tree), self.work, symlinks=True)
        for rel, data in (files or {}).items():     # extra card files: {rel path: bytes}
            p = os.path.join(self.work, rel)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(data)
        if os.path.isdir(SD) and not os.path.islink(SD):
            os.rmdir(SD)                 # test/pr-saves.py leaves an empty folder here
        elif os.path.lexists(SD):
            os.unlink(SD)
        os.symlink(self.work, SD)
        if os.path.isdir(TMP):
            shutil.rmtree(TMP)
        os.makedirs(TMPROM)              # the player creates it on the device
        if sdfail:
            open(SDFAIL, "w").close()
        if splash_lit is not None:
            with open(SPLASHLIT, "w") as f:
                f.write("%s\n" % splash_lit)
        if boot_record is not None:
            with open(BOOTREC, "w") as f:
                f.write(boot_record)
        self.marks = os.path.join(self.dir, "marks")
        self.standin_log = os.path.join(self.dir, "standin.log")
        sp = os.path.join(self.dir, "script")
        with open(sp, "w") as f:
            f.write(script.text())
        e = dict(os.environ)
        for k in list(e):
            if k.startswith(("FROG_", "STANDIN_")):
                del e[k]
        e.update({
            "FROG_HOST_DEBUG": "1", "FROG_HOST_MARK_FILE": self.marks,
            "FROG_LAUNCHER_SCRIPT": sp, "FROG_LAUNCHER_SHOTS": self.shots,
            "FROG_LAUNCHER_MAX_FRAMES": str(max_frames),
            "STANDIN_LOG": self.standin_log, "STANDIN_TMP": TMPROM,
        })
        if vclock:
            e["FROG_LAUNCHER_VCLOCK"] = "1"
        e.update(env or {})
        if args.mode == "mips":
            cmd = [QEMU, "-cpu", "24Kc", args.launcher]
        else:
            cmd = [args.launcher]
        t0 = time.monotonic()
        p = subprocess.run(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           timeout=timeout, preexec_fn=lambda: resource.setrlimit(
                               resource.RLIMIT_CORE, (0, 0)))
        self.wall = time.monotonic() - t0
        self.rc = p.returncode
        self.output = p.stdout.decode("utf-8", "replace")
        with open(os.path.join(self.dir, "output"), "w") as f:
            f.write(self.output)
        self.parse()

    def parse(self):
        self.ev = []
        self.ft = {}
        frame, t = -1, 0
        with open(self.marks, encoding="utf-8", errors="replace") as f:
            for line in f:
                line = line.rstrip("\n")
                if not line.startswith("frog2000: "):
                    continue
                text = line[len("frog2000: "):]
                m = re.match(r"host: f=(\d+) t_us=(\d+)$", text)
                if m:
                    frame, t = int(m.group(1)), int(m.group(2))
                    self.ft.setdefault(frame, t)
                    continue
                self.ev.append(Ev(frame, t, text))
        self.runs = []
        if os.path.exists(self.standin_log):
            cur = None
            with open(self.standin_log, encoding="utf-8", errors="replace") as f:
                for line in f:
                    line = line.rstrip("\n")
                    if line.startswith("run pid="):
                        cur = {"argc": int(line.split("argc=")[1]), "argv": [], "fds": None, "tmp": None}
                    elif cur is None:
                        continue
                    elif line.startswith("argv["):
                        cur["argv"].append(line.split("]=", 1)[1])
                    elif line.startswith("fds="):
                        cur["fds"] = line[4:]
                    elif line.startswith("tmp="):
                        cur["tmp"] = line[4:]
                    elif line == "end":
                        self.runs.append(cur)
                        cur = None

    # queries
    def find(self, pattern, after=-2):
        """events matching pattern (regex, search) in frames > after"""
        rx = re.compile(pattern)
        out = []
        for e in self.ev:
            if e.frame > after:
                m = rx.search(e.text)
                if m:
                    out.append((e, m))
        return out

    def first(self, pattern, after=-2):
        r = self.find(pattern, after)
        return r[0] if r else (None, None)

    def last(self, pattern, upto=None):
        r = [x for x in self.find(pattern) if upto is None or x[0].frame <= upto]
        return r[-1] if r else (None, None)

    def screen_at(self, frame):
        """the last screen= marker at or before frame"""
        e, m = self.last(r"^screen=", frame)
        return e.text if e else None

    def kv(self, text):
        return dict(re.findall(r'(\w+)=("[^"]*"|\S+)', text))

    def quit_line(self):
        e, m = self.last(r"^host: quit ")
        return self.kv(e.text) if e else {}

    def stat(self, label):
        e, m = self.last(r"^host: stat %s " % re.escape(label))
        return self.kv(e.text) if e else {}

    def items(self, sysid):
        """[(disp, path)] logged when the list of sysid was (last) opened"""
        out, cur = [], None
        for e in self.ev:
            m = re.match(r"host: list sys=(\S+) n=(\d+)", e.text)
            if m:
                cur = m.group(1)
                if cur == sysid:
                    out = []
                continue
            m = re.match(r'host: item (\d+) disp="(.*)" path="(.*)"$', e.text)
            if m and cur == sysid:
                out.append((m.group(2), m.group(3)))
        return out

    def rows(self):
        e, m = self.first(r"^host: rows n=(\d+)(.*)$")
        if not e:
            return None
        return [(a, int(b)) for a, b in re.findall(r"(\w+):(\d+)", m.group(2))]

    def sane(self, label, expect_quit=True):
        R.ok(self.rc == 0, "%s: launcher exit 0 (rc=%s)" % (label, self.rc))
        if expect_quit:
            R.ok(bool(self.quit_line()), "%s: reached the scripted end" % label)
        bad = [e.text for e in self.ev if re.search(r"present while closed|heap-leak-in-decode|"
                                                    r"canvas=differs|art: arena", e.text)]
        R.ok(not bad, "%s: no present-while-closed, decode leak, stale-row or arena failure %s"
             % (label, bad[:3]))


# the end of a games marker: the display title, when debug markers carry it
TITLE_END = r'( title="[^"]*")?$'


def games_marker(sysid, sel, key, art=None):
    s = r'^screen=games sys=%s sel=%d key="%s"' % (re.escape(sysid), sel, re.escape(key))
    if art:
        s += " art=%s" % art
    return s


# ---------------------------------------------------------------- tests

def t_systems(args):
    """SYSTEMS screen: rows, order, counts, wrap, B does nothing."""
    s = Script()
    s.stat(30, "idle0").stat(150, "idle1")
    s.press(160, "DOWN")                   # out of IDLE (2.7 s without input)
    f = s.taps(164, "DOWN", 5, 3)          # gb -> ... -> bench
    s.tap(f + 2, "DOWN")                   # wraps to gb
    s.tap(f + 6, "UP")                     # wraps back to bench
    s.tap(f + 10, "B")                     # nothing
    s.quit(f + 20)
    r = Run(args, "systems", "all6", s)
    r.sane("systems")
    R.ok(r.rows() == [("gb", 2), ("gbc", 2), ("gba", 2), ("nes", 2), ("snes", 3), ("genesis", 3),
                      ("bench", 2)],
         "6 systems + Benchmark in table order with ROM counts (gb/gbc/gba/nes/snes/genesis/bench) %s"
         % r.rows())
    sels = [m.group(1) for e, m in r.find(r"^screen=systems sel=(\S+)$")]
    R.ok(sels == ["gb", "gbc", "gba", "nes", "snes", "genesis", "bench", "gb", "bench"],
         "Up/Down move, wrap both ways, B does nothing: %s" % sels)
    a, b = r.stat("idle0"), r.stat("idle1")
    R.ok(a and a["presents"] == b["presents"],
         "idle SYSTEMS screen presents nothing for 2 s (presents %s -> %s)"
         % (a.get("presents"), b.get("presents")))

    s = Script().pad(10, "DOWN").pad(10 + 18 + 4 * 4 + 1, "none").quit(60)
    r = Run(args, "systems-repeat", "all6", s)
    r.sane("systems-repeat")
    sels = [(e.frame, m.group(1)) for e, m in r.find(r"^screen=systems sel=(\S+)$")]
    R.ok([x[1] for x in sels] == ["gb", "gbc", "gba", "nes", "snes", "genesis"] and
         [x[0] for x in sels][1:3] == [10, 28],
         "SYSTEMS Up/Down repeat when held (press at 10, repeat at 28 = 300 ms, then 15 Hz): %s" % sels)

    s = Script().stat(20, "x").quit(30)
    r = Run(args, "systems-one", "one", s)
    r.sane("systems-one")
    R.ok(r.rows() == [("gb", 1)], "one system with one ROM, three folders without games: one row %s" % r.rows())


ROWS_ALL = ["gb", "gbc", "gba", "nes", "snes", "genesis", "sms", "gg", "pce", "bench"]


def t_scroll(args):
    """More systems than rows: the SYSTEMS list scrolls, one row at a time and only when it must."""
    last = len(ROWS_ALL) - 1
    s = Script()
    s.shot(1, "r-0")
    for i in range(1, last + 1):
        s.tap(2 + 4 * i, "DOWN").shot(4 + 4 * i, "r-%d" % i)
    s.taps(52, "UP", 6)
    s.shot(76, "r-up6")                             # the first row seen: nothing moves
    s.tap(78, "UP").shot(80, "r-up7")               # one up
    s.taps(82, "UP", last - 7)                      # to the first row
    s.tap(100, "UP").shot(102, "r-wrap")
    s.tap(104, "DOWN").shot(106, "r-first")
    s.quit(112)
    r = Run(args, "scroll", "allsys", s)
    r.sane("scroll")
    R.ok(r.rows() == list(zip(ROWS_ALL, [2, 2, 2, 2, 3, 3, 3, 3, 2, 2])),
         "9 systems + Benchmark, the new ones after Genesis; a .gg in rom/sms and a .cue in rom/pce are left out %s"
         % r.rows())
    sels = [m.group(1) for e, m in r.find(r"^screen=systems sel=(\S+)$")]
    R.ok(sels == ROWS_ALL + ROWS_ALL[last - 1:0:-1] + ["gb", "bench", "gb"], "every row is reached, both ways round: %s" % sels)
    if args.pil:
        def shot(n):
            return args.pil.open(os.path.join(r.shots, "r-%s.png" % n)).convert("RGB")

        def bar(im):
            """rows (of 28 lines from y = 22) with the selection bar"""
            return [i for i in range(7) if im.getpixel((2, 22 + 28 * i + 14)) == C_SEL]
        bars = {n: bar(shot(n)) for n in list(range(last + 1)) + ["up6", "up7", "wrap", "first"]}
        R.ok([bars[n] for n in range(last + 1)] == [[min(n, 6)] for n in range(last + 1)],
             "going down the bar walks to the last row and stays there %s" % bars)
        R.ok(bars["up6"] == [0] and bars["up7"] == [0] and bars["wrap"] == [6] and bars["first"] == [0],
             "going up it walks back first, then the list moves; the wrap shows the other end")
        same = shot(6).crop((0, 50, 320, 190)).tobytes(), shot(7).crop((0, 22, 320, 162)).tobytes()
        R.ok(same[0] == same[1], "one step past the end moves the rows up by one")
        R.ok(all(im.getpixel((x, y)) == C_BG for im in (shot(0), shot(last)) for y in (218, 219) for x in (5, 160, 300)),
             "nothing below the seventh row")
        hdr = {n: shot(n).crop((200, 0, 286, 20)).tobytes() for n in (0, 1, last)}
        R.ok(len(set(hdr.values())) == 3, "the header tells the cursor's place")
    for n in ("r-0", "r-%d" % last):
        args.copy_shot(os.path.join(r.shots, n + ".png"), n.replace("r-", "systems-all-"))
    s = Script().shot(1, "a").tap(4, "DOWN").shot(8, "b").quit(12)
    r = Run(args, "rows7", "all6", s)
    if args.pil:
        a, b = (args.pil.open(os.path.join(r.shots, n + ".png")).convert("RGB").crop((0, 0, 286, 20)).tobytes()
                for n in "ab")
        R.ok(a == b, "with 7 rows there is no place in the header")


def t_sega8(args):
    """Master System and Game Gear: titles by name, by CRC, by the CRC after a 512-byte header, in a zip too."""
    s = Script().tap(4, "A").tap(120, "B").tap(126, "DOWN").tap(132, "A").quit(200)
    r = Run(args, "sega8", "sega8", s)
    r.sane("sega8")
    got = {sid: sorted(items_when(r, sid, "identified") or []) for sid in ("sms", "gg")}
    R.ok(got["sms"] == [("Angular Quest", "Angular Quest (World).sms"), ("Moon Lander", "lander.sms"),
                        ("Penguin Way", "wai.zip")], "Master System titles %s" % got["sms"])
    R.ok(got["gg"] == [("The Cotton Swab", "swab.gg")], "Game Gear titles %s" % got["gg"])


def t_pce(args):
    """PC Engine: titles by name, by CRC, by the CRC after a 512-byte header, in a zip too."""
    s = Script().tap(4, "A").quit(200)
    r = Run(args, "pce", "pce", s)
    r.sane("pce")
    got = sorted(items_when(r, "pce", "identified") or [])
    R.ok(got == [("Boat Rally", "boat.zip"), ("Drill Star", "drill.pce"), ("Jade Hopper", "Jade Hopper (USA).pce"),
                 ("The Quiet Ninja", "ninja.pce")], "PC Engine titles %s" % got)


def t_nav(args):
    """Game list navigation: wrap, repeat 300 ms then 15 Hz, L/R 11 (a page) clamped, B back."""
    s = Script()
    s.tap(2, "A")                     # open gba (the only system)
    s.tap(10, "UP")                   # 0 -> 39 (wrap)
    s.tap(20, "DOWN")                 # 39 -> 0 (wrap)
    for i, b in enumerate(["R", "R", "R", "R", "L", "L", "L", "L", "L"]):
        s.tap(30 + 10 * i, b)
    s.pad(130, "DOWN").pad(220, "none")   # hold 1.5 s
    s.pad(240, "UP").pad(330, "none")     # hold back up
    s.tap(350, "B")
    s.quit(360)
    r = Run(args, "nav", "nav", s)
    r.sane("nav")
    items = r.items("gba")
    R.ok([d for d, p in items] == ["Game %d" % i for i in range(1, 41)],
         "40 games in natural order (Game 1, Game 2, ..., Game 10, ...)")
    g = [(e, int(m.group(1)), m.group(2)) for e, m in
         r.find(r'^screen=games sys=gba sel=(\d+) key="([^"]*)"')]
    seq = [x[1] for x in g]
    R.ok(seq[:12] == [0, 39, 0, 11, 22, 33, 39, 28, 17, 6, 0, 1],
         "open at 0, UP wraps to 39, DOWN wraps to 0, R +11 x4 clamped at 39, L -11 clamped at 0: %s"
         % seq[:12])
    R.ok(all(key == "Game %d" % (sel + 1) for _, sel, key in g), "markers carry the key of the selection")
    # held DOWN from frame 130 to 219: the press, then 300 ms, then every
    # 1/15 s (66667 us), each on the first frame at or after its deadline
    held = [(e.frame, sel) for e, sel, _ in g if 130 <= e.frame < 220]
    exp_frames, d = [130], r.ft[130] + 300000
    for fr in range(131, 220):
        if r.ft[fr] >= d:
            exp_frames.append(fr)
            d += 66667
            if d <= r.ft[fr]:
                d = r.ft[fr] + 66667
    R.ok(held and held[0][1] == 1 and all(b[1] == a[1] + 1 for a, b in zip(held, held[1:])),
         "held DOWN moves one row per event (%d events)" % len(held))
    R.ok([fr for fr, sel in held] == exp_frames,
         "press, first repeat 300 ms later, then 15 Hz: event frames %s" % [fr for fr, sel in held])
    gaps = [r.ft[b] - r.ft[a] for a, b in zip(exp_frames, exp_frames[1:])]
    R.ok(gaps and 300000 <= gaps[0] < 300000 + FRAME_US + 1 and
         abs((r.ft[exp_frames[-1]] - r.ft[exp_frames[1]]) / (len(exp_frames) - 2) - 1e6 / 15) < FRAME_US / 8,
         "first gap %s us, mean repeat period %.0f us (15 Hz = 66667)"
         % (gaps[0] if gaps else None,
            (r.ft[exp_frames[-1]] - r.ft[exp_frames[1]]) / max(1, len(exp_frames) - 2)))
    up = [sel for e, sel, _ in g if 240 <= e.frame < 330]
    R.ok(up and all(b == a - 1 for a, b in zip([held[-1][1]] + up, up)), "held UP moves back one row per event")
    # every marker: selection visible, top within range
    bad = []
    for e, m in r.find(r"^host: at frame=\d+ t_us=\d+ top=(-?\d+)"):
        nxt = [x for x in g if x[0].frame == e.frame]
        if nxt:
            top, sel = int(m.group(1)), nxt[0][1]
            if not (0 <= top <= 40 - 11 and top <= sel < top + 11):
                bad.append((e.frame, top, sel))
    R.ok(not bad, "selection always inside the 11 visible rows, top in [0, 29] %s" % bad[:3])
    e, m = r.first(r"^screen=systems sel=(\S+)$", 349)
    R.ok(e is not None and m.group(1) == "gba", "B returns to SYSTEMS on gba")


def t_aliases(args):
    """Folder aliases (any case, spaces/-/_ ignored, /rom and /roms), foreign folders ignored."""
    s = Script()
    f = 2
    for i in range(6):
        s.tap(f, "A")
        s.tap(f + 4, "B")
        s.tap(f + 8, "DOWN")
        f += 12
    s.quit(f + 4)
    r = Run(args, "aliases", "aliases", s)
    r.sane("aliases")
    R.ok(r.rows() == [("gb", 2), ("gbc", 4), ("gba", 2), ("nes", 3), ("snes", 3), ("genesis", 3)],
         "rows and counts from every alias folder, no N64/arcade/hidden: %s" % r.rows())
    want = {
        "gb": {"rom/Gameboy/a-gb.gb", "roms/GB/b-gb.gb"},
        "gbc": {"rom/Gameboy Color/a-gbc.gbc", "rom/Gameboy Color/b-gbc.gb",
                "rom/Game Boy Colour/c-gbc.cgb", "rom/Gameboy Color/d-gbc.zip"},
        "gba": {"rom/Gameboy Advance/a-gba.gba", "ROMS/gameboy-advance/b-gba.gba"},
        "nes": {"rom/NES/a-nes.nes", "rom/FC/b-nes.nes", "rom/Famicom/c-nes.nes"},
        "snes": {"rom/SNES/a-snes.smc", "rom/snes/b-snes.sfc", "roms/Super_Nintendo/c-snes.smc"},
        "genesis": {"rom/Sega Genesis/a-md.gen", "rom/Mega Drive/b-md.md", "rom/MD/c-md.smd"},
    }
    for sysid, paths in want.items():
        got = {os.path.relpath(p, SD) for d, p in r.items(sysid)}
        R.ok(got == paths, "%s list = %s" % (sysid, sorted(got)))


def t_mixed(args):
    """Common folders and file names; hidden, ._, foreign and folder entries excluded."""
    s = Script()
    f = 2
    for i in range(7):                    # gb gbc gba nes snes genesis bench
        s.tap(f, "A")
        s.tap(f + 4, "B")
        s.tap(f + 8, "DOWN")
        f += 12
    s.quit(f + 4)
    r = Run(args, "mixed", "mixed", s)
    r.sane("mixed")
    R.ok(r.rows() == [("gb", 2), ("gbc", 2), ("gba", 6), ("nes", 3), ("snes", 8), ("genesis", 3),
                      ("bench", 3)], "mixed rows %s" % r.rows())
    want = {
        "gb": [("Poketan Red", "rom/Gameboy/Poketan Red.zip"), ("Tetrap", "rom/Gameboy/Tetrap.gb")],
        "gbc": [("Legend of Zebra - Lynx's Awakening DX",
                 "rom/Gameboy Color/Legend of Zebra - Lynx's Awakening DX.zip"),
                ("Shandra", "rom/Gameboy Color/Shandra.zip")],
        "gba": [("Castlemania - Aria of Sunset", "rom/Gameboy Advance/Castlemania - Aria of Sunset.gba"),
                ("Golden Sea", "rom/Gameboy Advance/Golden Sea.gba"),
                ("Mango & Lilac - Superstar Saga + Extra Long Subtitle Edition",
                 "rom/Gameboy Advance/Mango & Lilac - Superstar Saga + Extra Long Subtitle Edition (USA).gba"),
                ("Mango Kart - Super Circuit", "rom/Gameboy Advance/Mango Kart - Super Circuit.gba"),
                ("Pokétan Émeraude", "rom/Gameboy Advance/Pokétan Émeraude (France).gba"),
                ("Tony Duck's Pro Skater 2", "rom/Gameboy Advance/Tony Duck's Pro Skater 2.gba")],
        "nes": [("Battlefrogs", "rom/NES/Battlefrogs.nes"), ("Kitty's Adventure", "rom/NES/Kitty_s Adventure.nes"),
                ("Super Mango Bros 3", "rom/NES/Super Mango Bros 3.nes")],
        "snes": [("Donkey Zap Country 2 - Daisy's Trek Quest",
                  "rom/SNES/Donkey Zap Country 2 - Daisy_s Trek Quest.smc"),
                 ("Star Fog", "rom/SNES/Star Fog.smc"),
                 ("Super Mango Kart", "rom/SNES/Super Mango Kart.smc"),
                 ("Super Mango RPG - Legend of the Seven Ferns",
                  "rom/SNES/Super Mango RPG - Legend of the Seven Ferns.smc"),
                 ("Super Mango World", "rom/SNES/Super Mango World (USA) (Rev 1) [!].sfc"),
                 ("Super Mango World 2 - Yucca's Island", "rom/SNES/Super Mango World 2 - Yucca_s Island.smc"),
                 ("Super Meteors", "rom/SNES/Super Meteors.smc"),
                 ("The Legend of Zebra - A Lynx to the Past",
                  "rom/SNES/Legend of Zebra, The - A Lynx to the Past (USA).sfc")],
        "genesis": [("Grapes 'N Gravel", "rom/Sega Genesis/Grapes _N Gravel.gen"),
                    ("Sunny the Squirrel 2", "rom/Sega Genesis/Sunny the Squirrel 2.gen"),
                    ("Vectorcat", "rom/Sega Genesis/Vectorcat.gen")],
        "bench": [("A very long benchmark job file name that needs the marquee",
                   "bench/A very long benchmark job file name that needs the marquee.fbench"),
                  ("homebrew", "bench/homebrew.fbench"), ("mixed", "bench/mixed.fbench")],
    }
    for sysid, items in want.items():
        got = [(d, os.path.relpath(p, SD)) for d, p in r.items(sysid)]
        R.ok(got == items, "%s: display names, order and paths; hidden/._/foreign/folders excluded%s"
             % (sysid, "" if got == items else " got %s" % got))


def t_omni(args):
    """Omni-Bench is the first job of the Benchmark list, whatever sorts before
    it, and the list opens on it even when another job is remembered."""
    p = os.path.join(SD, "bench/omni-bench.FBENCH")
    s = Script().tap(2, "UP").tap(6, "A").shot(10, "bench-omni")
    s.taps(12, "DOWN", 2)
    s.tap(20, "A").tap(30, "B").tap(34, "A").tap(40, "A").quit(50)
    r = Run(args, "omni", "mixed", s, files={"bench/omni-bench.FBENCH": b"# x\n"})
    r.sane("omni")
    R.ok([d for d, _ in r.items("bench")] == ["omni-bench", "A very long benchmark job file name that needs the marquee",
                                              "homebrew", "mixed"], "Omni-Bench first %s" % r.items("bench"))
    jobs = [x["argv"][1] for x in r.runs]
    R.ok(jobs == [os.path.join(SD, "bench/homebrew.fbench"), p],
         "after homebrew ran, the list opens on Omni-Bench again: A, A runs it %s" % jobs)


def t_release(args):
    """A released build never shows Benchmark, also with an old /bench on the card."""
    s = Script().tap(4, "UP").shot(10, "release-systems").quit(20)
    r = Run(args, "release", "all6", s, env={"FROG2000_RELEASE": "1"}, files={"bench/homebrew.fbench": b"# x\n"})
    r.sane("release")
    R.ok([x for x, _ in r.rows()] == ["gb", "gbc", "gba", "nes", "snes", "genesis"],
         "no Benchmark row in a released build %s" % r.rows())
    R.ok([m.group(1) for e, m in r.find(r"^screen=systems sel=(\S+)$")][-1] == "genesis", "Up from the first row wraps to the last system")


def t_launch(args):
    """Launch protocol: loading card, argv exactly per §5.3, fds, /tmp/frog2000 emptied, back on the game."""
    s = Script()
    # SYSTEMS rows: gb gbc gba nes snes genesis bench; SNES is row 4
    s.taps(2, "DOWN", 4)
    s.tap(12, "A")                          # SNES list, sel 0
    s.taps(20, "DOWN", 4)                   # -> Super Mango World (tagged file name)
    s.loadshot(40, "loading-smw")
    s.tap(40, "A")                          # launch 1
    s.taps(50, "DOWN", 2)                   # -> Super Meteors
    s.tap(60, "A")                          # launch 2
    s.tap(70, "B")
    s.taps(80, "UP", 4)                     # -> gb
    s.tap(90, "DOWN")                       # -> gbc
    s.tap(94, "A")
    s.tap(100, "A")                         # launch 3: Lynx's Awakening DX.zip
    s.tap(110, "B")
    s.tap(114, "DOWN")                      # gba
    s.tap(118, "A")
    s.taps(122, "DOWN", 2)                  # Mango & Lilac (ampersand, plus, long)
    s.tap(130, "A")                         # launch 4
    s.taps(136, "DOWN", 2)                  # Pokétan Émeraude (UTF-8)
    s.tap(142, "A")                         # launch 5
    s.quit(160)
    r = Run(args, "launch", "mixed", s)
    r.sane("launch")
    exp = [
        ("snes", "snes9x2005", "rom/SNES/Super Mango World (USA) (Rev 1) [!].sfc",
         "Super Mango World (USA) (Rev 1) [!]", "Super Mango World", 4),
        ("snes", "snes9x2005", "rom/SNES/Super Meteors.smc", "Super Meteors", "Super Meteors", 6),
        ("gbc", "gambatte", "rom/Gameboy Color/Legend of Zebra - Lynx's Awakening DX.zip",
         "Legend of Zebra - Lynx's Awakening DX", "Legend of Zebra - Lynx's Awakening DX", 0),
        ("gba", "gpsp_multicore",
         "rom/Gameboy Advance/Mango & Lilac - Superstar Saga + Extra Long Subtitle Edition (USA).gba",
         "Mango & Lilac - Superstar Saga + Extra Long Subtitle Edition (USA)",
         "Mango & Lilac - Superstar Saga + Extra Long Subtitle Edition", 2),
        ("gba", "gpsp_multicore", "rom/Gameboy Advance/Pokétan Émeraude (France).gba",
         "Pokétan Émeraude (France)", "Pokétan Émeraude", 4),
    ]
    R.ok(len(r.runs) == len(exp), "%d player runs (got %d)" % (len(exp), len(r.runs)))
    launches = r.find(r'^launch sys=(\S+) core=(\S+) rom="(.*)"$')
    seed = None
    for i, (sysid, core, rel, key, name, sel) in enumerate(exp):
        if i >= len(r.runs):
            break
        run = r.runs[i]
        rom = os.path.join(SD, rel)
        b = r.last(r"^batt raw=\d+ filt=(\d+) ", launches[i][0].frame if i < len(launches) else None)[1]
        seed = b.group(1) if b else None
        want = [os.path.join(SD, "system/cores/frog2000-" + core), "--system=" + sysid, "--rom=" + rom,
                "--key=" + key, "--name=" + name, "--batt=%s" % seed]
        R.ok(run["argc"] == 6 and run["argv"] == want,
             "argv %d exactly %s%s" % (i + 1, want, "" if run["argv"] == want else " GOT %s" % run["argv"]))
        R.ok(run["fds"] == "0,1,2", "player %d inherits only fds 0,1,2 (%s)" % (i + 1, run["fds"]))
        R.ok(run["tmp"] == "", "player %d finds /tmp/frog2000 empty (%r)" % (i + 1, run["tmp"]))
        if i < len(launches):
            e, m = launches[i]
            R.ok(m.groups() == (sysid, core, rom), "marker: %s" % e.text)
            ex, mx = r.first(r"^player exit status=(\d+)$", e.frame - 1)
            R.ok(ex is not None and ex.frame == e.frame and mx.group(1) == "0",
                 "player exit status=0 marker in the launch frame")
            back, mb = r.first(r"^screen=games ", e.frame - 1)
            R.ok(back is not None and back.frame == e.frame and
                 re.search(games_marker(sysid, sel, key), back.text) is not None,
                 "back on the same game right after the exit: %s" % (back.text if back else None))
    R.ok(seed == "51200", "--batt carries frog_batt_seed (raw 200 -> 51200 Q8): %s" % seed)
    R.ok(os.listdir(TMPROM) == [], "/tmp/frog2000 empty after the last exit (%s)" % os.listdir(TMPROM))
    # loading card: presented before the child started
    lp = os.path.join(r.shots, "loading-smw.png")
    R.ok(os.path.exists(lp), "loading card captured before the spawn")
    sp = r.find(r"^host: spawn fb_open=(\d)")
    R.ok(len(sp) == len(exp) and all(m.group(1) == "0" for e, m in sp),
         "frog_fb_close() before every spawn %s" % [m.group(1) for e, m in sp])
    if os.path.exists(lp):
        args.copy_shot(lp, "loading")
    # order: loading card, ui.dat write, launch marker
    e1, _ = r.first(r"^launch ")
    R.ok(e1 is not None, "launch marker present")


def t_toasts(args):
    """Every exit status -> toast of the frog_sys.h table, 2 s; missing/non-executable player -> 127."""
    keys = ["exit1", "exit2", "exit3", "exit4", "exit5", "exit127", "exit129", "exit139", "kill9", "kill11",
            "kill15", "ok0", "segv"]
    s = Script()
    s.tap(2, "A")                     # gb list (rows: gb nes genesis)
    f = 10
    plan = []
    for i, k in enumerate(keys):
        if i:
            s.press(f, "DOWN")        # 2.3 s after the last input: IDLE
            f += 4
        s.tap(f, "A")
        s.shot(f + 3, "toast-" + k)
        plan.append(("gb", k, f))
        f += 140                      # past the 2 s toast
    s.press(f, "B")
    s.tap(f + 4, "DOWN")              # nes: non-executable player file
    s.tap(f + 8, "A")
    s.tap(f + 12, "A")
    s.shot(f + 15, "toast-noexec")
    plan.append(("nes", "noexec", f + 12))
    f += 160
    s.press(f, "B")
    s.tap(f + 4, "DOWN")              # genesis: no player at all
    s.tap(f + 8, "A")
    s.tap(f + 12, "A")
    s.shot(f + 15, "toast-missing")
    plan.append(("genesis", "missing", f + 12))
    s.quit(f + 160)
    r = Run(args, "toasts", "toast", s)
    r.sane("toasts")
    want_status = {"exit1": 1, "exit2": 2, "exit3": 3, "exit4": 4, "exit5": 5, "exit127": 127,
                   "exit129": 129, "exit139": 139, "ok0": 0, "noexec": 127, "missing": 127}
    want_signal = {"kill9": 9, "kill11": 11, "kill15": 15, "segv": 11}
    for sysid, k, fr in plan:
        e, m = r.first(r"^player exit (status|signal)=(\d+)$", fr - 1)
        if k in want_signal:
            exp_exit, exp_toast = ("signal", want_signal[k]), toast_for(signal=want_signal[k])
        else:
            exp_exit, exp_toast = ("status", want_status[k]), toast_for(status=want_status[k])
        got_exit = (m.group(1), int(m.group(2))) if e and e.frame == fr else None
        R.ok(got_exit == exp_exit, "%s: player exit %s=%d (got %s)" % (k, exp_exit[0], exp_exit[1], got_exit))
        te, tm = r.first(r'^toast text="([^"]*)"$', fr - 1)
        got_toast = tm.group(1) if te and te.frame == fr else None
        R.ok(got_toast == exp_toast, "%s -> toast %r (got %r)" % (k, exp_toast, got_toast))
        if exp_toast:
            end, _ = r.first(r"^host: toast end$", fr)
            # the toast starts when the child has returned: the frame clock
            # restarts there, so frame fr+1 is one frame after it
            start = r.ft.get(fr + 1, 0) - 16666
            dur = (r.ft[end.frame] - start) if end else None
            R.ok(dur is not None and 2000000 <= dur < 2000000 + FRAME_US + 1,
                 "%s: toast lasts 2 s (%s us)" % (k, dur))
            if not args.mutant:
                args.copy_shot(os.path.join(r.shots, "toast-%s.png" % k), "toast-" + k)
        back, _ = r.first(r'^screen=games sys=%s sel=\d+ key="%s"' % (sysid, k), fr - 1)
        R.ok(back is not None and back.frame == fr, "%s: back on the same game" % k)
    if args.pil:
        Image = args.pil

        def warn_rows(n):
            im = Image.open(os.path.join(r.shots, n + ".png")).convert("RGB")
            return [y for y in range(20, 240) if im.getpixel((160, y)) == C_WARN]
        # exit2: selection in row 1 -> toast at the bottom, above the
        # footer (y 186..213); segv: selection in the last visible row
        # (y 196..212) -> the toast moves to the top of the list (y 30..57)
        # and leaves the row visible
        wb, wt = warn_rows("toast-exit2"), warn_rows("toast-segv")
        R.ok(wb == [186, 213], "toast panel at y 186..213 with a 1 px WARN outline (%s)" % wb)
        R.ok(wt == [30, 57], "toast over the selected bottom row moves to y 30..57 (%s)" % wt)
        im = Image.open(os.path.join(r.shots, "toast-segv.png")).convert("RGB")
        R.ok(all(im.getpixel((x, 196)) == C_SEL for x in range(0, 168, 7)),
             "the selected bottom row stays visible under a toast")
    R.ok(len(r.runs) == 13, "13 stand-in runs (the two 127 cases never start a player): %d" % len(r.runs))
    R.ok(all(x["fds"] == "0,1,2" and x["tmp"] == "" for x in r.runs),
         "every run: fds 0,1,2 only and /tmp/frog2000 emptied after the previous exit (incl. crashes)")
    R.ok(os.listdir(TMPROM) == [], "/tmp/frog2000 empty at the end (after a SIGSEGV run too)")


def t_held(args):
    """A button held when the player returns does not fire (A, DOWN, START)."""
    s = Script()
    s.tap(2, "A")                     # gb list (one ROM: one tree)
    s.onreturn(10, "A")
    s.pad(10, "A")                    # launch 1; A still held when it returns
    s.pad(100, "none")                # held 1.5 s: must not relaunch
    s.onreturn(110, "DOWN+START")
    s.tap(110, "A")                   # launch 2; DOWN+START held when it returns
    s.pad(111, "DOWN+START")
    s.pad(200, "none")
    s.tap(210, "A")                   # a new press launches (3)
    s.quit(230)
    r = Run(args, "held", "nav", s)   # 40 games: a DOWN would move
    r.sane("held")
    R.ok(len(r.runs) == 3, "3 launches: held A after return did not relaunch (%d)" % len(r.runs))
    moves = r.find(r"^screen=games sys=gba sel=([1-9]\d*)")
    R.ok(not moves, "held DOWN after return neither moved nor repeated (%s)" % [e.text for e, m in moves][:2])
    ls = r.find(r"^launch ")
    R.ok([e.frame for e, m in ls] == [10, 110, 210], "launch frames %s" % [e.frame for e, m in ls])


def t_persist(args):
    """ui.dat: last system and per-system cursor survive a restart; key first, index fallback;
    not written at CUTOFF."""
    work = os.path.join(FX, "work", "%s-persist" % args.mode)
    ui = os.path.join(work, "system/ui/ui.dat")
    # run 1: gba list -> sel 1, back; snes -> sel 2, launch
    s = Script()
    s.taps(2, "DOWN", 2)              # gba (row 2)
    s.tap(8, "A")
    s.tap(12, "DOWN")                 # voxelburg? (gba: tigermoth, voxelburg_jam)
    s.tap(16, "B")
    s.taps(20, "DOWN", 2)             # snes (row 4)
    s.tap(26, "A")
    s.taps(30, "DOWN", 2)             # moonbase_m7test
    s.tap(36, "A")
    s.quit(50)
    r = Run(args, "persist-1", "all6", s, work=work)
    r.sane("persist-1")
    R.ok(r.first(r"^screen=systems sel=gb$")[0] is not None, "no ui.dat: SYSTEMS starts on the first row")
    R.ok(os.path.exists(ui), "ui.dat written at launch")
    sys.path.insert(0, os.path.join(FROG2000, "test"))
    try:
        import abcheck
        st = abcheck.check_file(ui, {"kind": 3})["status"]
    except Exception as ex:  # noqa: BLE001
        st = "abcheck error %s" % ex
    R.ok(st == "OK", "ui.dat is a valid A/B container of kind UI (test/abcheck.py: %s)" % st)
    before = open(ui, "rb").read() if os.path.exists(ui) else b""
    # run 2: restart
    s = Script()
    s.tap(10, "A")
    s.tap(20, "B")
    s.taps(24, "UP", 2)               # gba
    s.tap(30, "A")
    s.quit(40)
    r = Run(args, "persist-2", "all6", s, work=work, fresh=False)
    r.sane("persist-2")
    e, m = r.first(r"^screen=systems sel=(\S+)$")
    R.ok(m is not None and m.group(1) == "snes", "restart: SYSTEMS on the last-used system (%s)" % (e.text if e else None))
    R.ok(r.first(games_marker("snes", 2, "moonbase_m7test"))[0] is not None, "restart: SNES list on moonbase_m7test (index 2)")
    R.ok(r.first(games_marker("gba", 1, "voxelburg_jam"))[0] is not None,
         "restart: GBA list on the cursor left with B before the launch (voxelburg_jam, 1)")
    # run 3: a new ROM sorts first -> cursor follows the key
    open(os.path.join(work, "rom/SNES/aaa first.sfc"), "wb").write(b"x" * 512)
    s = Script().tap(10, "A").quit(30)
    r = Run(args, "persist-3", "all6", s, work=work, fresh=False)
    r.sane("persist-3")
    R.ok(r.first(games_marker("snes", 3, "moonbase_m7test"))[0] is not None,
         "an added ROM shifts the index: the cursor follows the key (moonbase_m7test now 3) %s"
         % r.screen_at(29))
    # run 4: the remembered ROM is gone -> index fallback
    os.unlink(os.path.join(work, "rom/SNES/moonbase_m7test.smc"))
    s = Script().tap(10, "A").quit(30)
    r = Run(args, "persist-4", "all6", s, work=work, fresh=False)
    r.sane("persist-4")
    R.ok(r.first(games_marker("snes", 2, "kannagi_mode7"))[0] is not None,
         "remembered key gone: falls back to the index (2 = kannagi_mode7) %s" % r.screen_at(29))
    after4 = open(ui, "rb").read()
    R.ok(after4 == before, "no launch, no ui.dat write (file unchanged)")
    # run 5: CUTOFF battery -> launch without writing ui.dat
    s = Script().batt(0, 165).tap(10, "A").tap(14, "DOWN").tap(20, "A").quit(40)
    r = Run(args, "persist-5", "all6", s, work=work, fresh=False)
    r.sane("persist-5")
    b, mb = r.first(r"^batt raw=\d+ filt=\d+ pct=\d+ bars=\d+ level=(\S+)")
    R.ok(mb is not None and mb.group(1) == "cutoff", "battery at CUTOFF (%s)" % (b.text if b else None))
    R.ok(len(r.runs) == 1, "the game still launches at CUTOFF")
    R.ok(r.first(r"^ui\.dat skipped \(battery cutoff\)$")[0] is not None, "marker: ui.dat skipped")
    R.ok(open(ui, "rb").read() == before, "ui.dat bytes unchanged by the CUTOFF launch")
    # run 6: normal battery again: written (seq advances)
    s = Script().tap(10, "A").tap(20, "A").quit(40)
    r = Run(args, "persist-6", "all6", s, work=work, fresh=False)
    r.sane("persist-6")
    R.ok(open(ui, "rb").read() != before, "ui.dat rewritten by a normal launch")
    # run 7..9: a CRC-valid ui.dat whose gb index is out of range (no key):
    # 2^32-1 and 2^31 would be negative as a 32-bit long; 5000 is past
    # L_MAX_GAMES.  The cursor must land on the last game (gb has 2), never
    # on a negative or out-of-range row.
    import struct
    import abcheck
    for idx in (0xffffffff, 0x80000000, 5000):
        pay = bytearray(8 + 7 * 132)
        struct.pack_into("<II", pay, 0, 0x31495546, 0)          # "FUI1", last = gb
        struct.pack_into("<I", pay, 8, idx)                      # gb slot, empty key
        blob = abcheck.build_container(1024, a=(1, bytes(pay)),
                                       ident={"kind": 3, "core": "launcher", "name": "ui"})
        with open(ui, "wb") as f:
            f.write(blob)
        R.ok(abcheck.check_file(ui, {"kind": 3})["status"] == "OK", "crafted ui.dat (gb index %#x) is CRC-valid" % idx)
        s = Script().tap(10, "A").tap(14, "DOWN").quit(24)
        r = Run(args, "persist-idx-%x" % idx, "all6", s, work=work, fresh=False)
        r.sane("persist-idx-%x" % idx)
        e, m = r.first(r"^screen=games sys=gb sel=(-?\d+) ")
        R.ok(m is not None and int(m.group(1)) == 1,
             "ui.dat gb index %#x: list opens on the last game (sel=1, got %s)" % (idx, e.text if e else None))
        e = [x for x, _ in r.find(r"^screen=games sys=gb sel=")]
        R.ok(len(e) >= 2 and re.match(r"^screen=games sys=gb sel=0 ", e[-1].text) is not None,
             "ui.dat gb index %#x: Down from the last game wraps to 0 (%s)" % (idx, e[-1].text if e else None))


def t_later(args):
    """ui.dat with the later systems, and between this version and older ones."""
    sys.path.insert(0, os.path.join(FROG2000, "test"))
    import abcheck
    work = os.path.join(FX, "work", "%s-later" % args.mode)
    ui = os.path.join(work, "system/ui/ui.dat")
    ident = {"kind": 3, "core": "launcher", "name": "ui"}

    def payload():
        d = abcheck.check_file(ui, {"kind": 3})
        return d["payload"] if d["status"] == "OK" else b""
    # PC Engine on its second game, Master System on its third, Game Gear on
    # its second, launched
    s = Script()
    s.taps(2, "UP", 2)
    s.tap(8, "A").tap(11, "DOWN").tap(14, "B")
    s.taps(18, "UP", 2)
    s.tap(26, "A")
    s.taps(30, "DOWN", 2)
    s.tap(36, "B").tap(40, "DOWN").tap(44, "A").tap(48, "DOWN").tap(52, "A").quit(70)
    r = Run(args, "later-1", "allsys", s, work=work)
    r.sane("later-1")
    pay = payload()
    # (what older launchers do with it: at most 1024 bytes read, 932 used,
    # last row 7 or more = none)
    R.ok(932 < len(pay) <= 1024 and pay[:4] == b"FUI1", "ui.dat payload fits older launchers' 1024 bytes (%d)" % len(pay))
    R.ok(struct.unpack_from("<I", pay, 4)[0] == 8, "last row 8 = Game Gear; 6 stays Benchmark")
    R.ok(struct.unpack_from("<6I", pay, 932) == (2, zlib.crc32(b"waimanu"), 1, zlib.crc32(b"swab"),
                                                1, zlib.crc32(b"santatlantean")),
         "the later systems: index and checksum of the name")
    s = Script().tap(10, "A").tap(14, "B").tap(18, "UP").tap(22, "A").tap(26, "B")
    s.taps(30, "DOWN", 2)
    s.tap(38, "A").quit(50)
    r = Run(args, "later-2", "allsys", s, work=work, fresh=False)
    r.sane("later-2")
    R.ok(r.first(r"^screen=systems sel=(\S+)$")[1].group(1) == "gg", "restart: SYSTEMS on Game Gear")
    R.ok(r.first(games_marker("gg", 1, "swab"))[0] is not None and
         r.first(games_marker("sms", 2, "waimanu"))[0] is not None and
         r.first(games_marker("pce", 1, "santatlantean"))[0] is not None, "restart: all three cursors")
    # a new file sorts first: the cursor follows the name, and a launch in
    # another list keeps what was not opened
    open(os.path.join(work, "rom/sms/aaa.sms"), "wb").write(b"x" * 512)
    s = Script()
    s.taps(10, "UP", 7)
    s.tap(28, "A").tap(32, "A").quit(50)            # gg -> gb, launch
    r = Run(args, "later-3", "allsys", s, work=work, fresh=False)
    r.sane("later-3")
    s = Script()
    s.taps(10, "DOWN", 6)
    s.tap(26, "A").tap(30, "B")
    s.taps(34, "DOWN", 2)
    s.tap(42, "A").quit(54)
    r = Run(args, "later-4", "allsys", s, work=work, fresh=False)
    r.sane("later-4")
    R.ok(r.first(games_marker("sms", 3, "waimanu"))[0] is not None,
         "an added ROM: the cursor follows the name's checksum (%s)" % r.screen_at(29))
    R.ok(r.first(games_marker("pce", 1, "santatlantean"))[0] is not None, "and PC Engine still where it was")
    # a file of an older version: 932 bytes, row 6 = Benchmark
    old = bytearray(932)
    struct.pack_into("<II", old, 0, 0x31495546, 6)
    struct.pack_into("<I", old, 8 + 5 * 132, 1)
    old[8 + 5 * 132 + 4:8 + 5 * 132 + 4 + 23] = b"miniplanets_remix_rev04"
    struct.pack_into("<I", old, 8 + 6 * 132, 1)
    old[8 + 6 * 132 + 4:8 + 6 * 132 + 4 + 5] = b"mixed"
    with open(ui, "wb") as f:
        f.write(abcheck.build_container(1024, a=(1, bytes(old)), ident=ident))
    s = Script().tap(10, "A").tap(14, "B")
    s.taps(18, "UP", 4)
    s.tap(32, "A").tap(40, "B").tap(44, "DOWN").tap(48, "A").quit(60)
    r = Run(args, "later-old", "allsys", s, work=work, fresh=False)
    r.sane("later-old")
    R.ok(r.first(r"^screen=systems sel=(\S+)$")[1].group(1) == "bench", "ui.dat of an older version: row 6 is Benchmark")
    R.ok(r.first(games_marker("genesis", 1, "miniplanets_remix_rev04"))[0] is not None and
         r.first(games_marker("sms", 0, "aaa"))[0] is not None, "its cursors, and the new systems on their first game")


def t_cycles(args):
    """50 launch cycles: no fd or heap growth, no allocation outside box-art decodes."""
    s = Script()
    s.stat(1, "start")
    s.tap(2, "A")                     # gb list, one ROM
    f = 20
    for i in range(50):
        s.tap(f, "A")
        f += 10
    s.stat(f, "end")
    s.quit(f + 2)
    r = Run(args, "cycles", "one", s)
    r.sane("cycles")
    cyc = [r.kv(e.text) for e, m in r.find(r"^host: cycle n=\d+ ")]
    R.ok(len(cyc) == 50 and len(r.runs) == 50, "50 launches, 50 player runs (%d, %d)" % (len(cyc), len(r.runs)))
    if cyc:
        fds = {c["fds"] for c in cyc}
        heap = {c["heap_live"] for c in cyc}
        blocks = {c["blocks"] for c in cyc}
        R.ok(len(fds) == 1, "open fds constant over 50 launches: %s" % sorted(fds))
        R.ok(len(heap) == 1 and len(blocks) == 1,
             "live heap constant over 50 launches: %s bytes in %s blocks" % (sorted(heap), sorted(blocks)))
        R.ok(cyc[-1]["outside_big"] == "0", "no allocation >= 16 KiB after start-up (%s)" % cyc[-1]["outside_big"])
        if args.mode == "host":
            R.ok(cyc[-1]["outside_decode"] == "0",
                 "no launcher allocation at all after start-up (%s)" % cyc[-1]["outside_decode"])
    st, en = r.stat("start"), r.stat("end")
    R.ok(st and en and st["fds"] == en["fds"] and st["heap_live"] == en["heap_live"],
         "start vs end: fds %s -> %s, heap %s -> %s" % (st.get("fds"), en.get("fds"), st.get("heap_live"),
                                                         en.get("heap_live")))
    q = r.quit_line()
    R.ok(q.get("live_drift_max") == "0", "heap back at its start-up size at every frame (drift %s)"
         % q.get("live_drift_max"))
    R.ok(q.get("fb_opens") == "51" and q.get("fb_closes") == "50",
         "frog_fb_close before each launch, frog_fb_open after (%s opens, %s closes)"
         % (q.get("fb_opens"), q.get("fb_closes")))
    R.ok(all(x["fds"] == "0,1,2" for x in r.runs), "every player inherits fds 0,1,2 only")


def t_art(args):
    """Box art: the selected art in the list's first frame (no name flash), then after 120 ms rest
    prefetch +1 -1 +2 -2 and on, one per frame, none while scrolling, LRU of 48 slots allocated once,
    evictions, decode times."""
    s = Script()
    s.stat(1, "start")
    s.tap(2, "A")                     # SNES list: Game 01..60, all with art
    s.shot(2, "art-open")             # the first presented frame of the list
    s.stat(40, "after-open")
    s.pad(50, "DOWN").pad(150, "none")   # held: repeat moves, never rests 120 ms
    s.stat(149, "held")
    f = 200
    for i in range(75):               # taps 200 ms apart: each lands, rests, prefetches
        s.tap(f, "DOWN")
        f += 12
    s.stat(f + 20, "end")
    s.quit(f + 22)
    r = Run(args, "art", "art", s)
    r.sane("art")
    dec = [(e.frame, int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)))
           for e, m in r.find(r"^host: art decode idx=(\d+) sel=(\d+) r=(-?\d+) us=(\d+) frame=")]
    first5 = [(fr, i) for fr, i, sel, rc, us in dec[:5]]
    R.ok(first5 == [(2, 0), (10, 1), (11, 59), (12, 2), (13, 58)],
         "list opened at frame 2: the selected art (a file under 256 KiB) decoded in that frame, then "
         "after 120 ms rest +1, -1, +2, -2, one per frame: %s" % first5)
    R.ok(all(rc == 0 for fr, i, sel, rc, us in dec), "every decode succeeded")
    e, m = r.first(games_marker("snes", 0, "Game 01"))
    e2, m2 = r.first(games_marker("snes", 0, "Game 01", "pending"))
    R.ok(e is not None and e.frame == 2 and " art=loaded" in e.text and e2 is None,
         "no flash: the list's first marker (frame 2) is already art=loaded, never art=pending (%s)"
         % (e.text if e else None))
    if args.pil:
        im = args.pil.open(os.path.join(r.shots, "art-open.png")).convert("RGB")
        mid = {im.getpixel((172 + x, 26 + 96)) for x in range(0, 144, 3)}
        R.ok(len(mid - {C_BG, C_PANEL, C_DIM}) >= 3,
             "first presented list frame shows the picture in the art slot (%d colours mid-row)" % len(mid))
    args.copy_shot(os.path.join(r.shots, "art-open.png"), "art-open")
    # held DOWN from 50: the first repeat comes 300 ms later (frame 68), so
    # the cursor rests 120 ms once (one decode, frame 58); after that the
    # 15 Hz repeat never lets it rest
    during = [x for x in dec if 68 <= x[0] < 150]
    R.ok(not during, "no decode while the held DOWN repeats (every 67 ms < 120 ms rest): %d" % len(during))
    early = [x[0] for x in dec if 50 <= x[0] < 68]
    R.ok(early == [58, 59], "decodes in the 300 ms before the first repeat only after 120 ms rest, one per frame "
         "(frames %s)" % early)
    q = r.quit_line()
    st, ao, en = r.stat("start"), r.stat("after-open"), r.stat("end")
    # the identity cache's writer: a header and the largest file (4096 games), and its stack
    writer = 512 + 8 + 28 * 4096 + 52 + 16384
    R.ok(st.get("heap_live") == str(144 * 192 * 2 * 48 + writer),
         "one arena of 48 x 144x192 RGB565 slots and the cache writer's memory allocated at start (%s bytes live at frame 1)"
         % st.get("heap_live"))
    R.ok(int(en.get("evictions", 0)) > 0 and en.get("slots") == "48",
         "LRU full (48 slots) and evicting (%s evictions, %s decodes)" % (en.get("evictions"), en.get("decodes")))
    R.ok(q.get("outside_big") == "0" and (args.mode != "host" or q.get("outside_decode") == "0"),
         "no allocation outside decodes after start (all %s, >=16 KiB %s)"
         % (q.get("outside_decode"), q.get("outside_big")))
    R.ok(q.get("live_drift_max") == "0" and en.get("heap_live") == st.get("heap_live"),
         "heap at every frame = the arena (drift %s); decode buffers freed (peak %s bytes)"
         % (q.get("live_drift_max"), q.get("decode_peak")))
    # after the taps every visible selection got its art
    last_sel = [m for e, m in r.find(r'^screen=games sys=snes sel=(\d+) key="([^"]*)" art=(\w+)')]
    R.ok(last_sel and last_sel[-1].group(3) == "loaded", "final selection shows its art (%s)"
         % (last_sel[-1].group(0) if last_sel else None))
    us = [x[4] for x in dec]
    if us:
        us_sorted = sorted(us)
        args.note("art decode (%s, %d decodes): min %.1f ms, median %.1f ms, max %.1f ms"
                  % (args.mode, len(us), us_sorted[0] / 1e3, us_sorted[len(us) // 2] / 1e3, us_sorted[-1] / 1e3))


def t_art_shots(args):
    """Game list with portrait/landscape/square/tiny/huge art, broken art and missing art."""
    s = Script()
    s.taps(2, "DOWN", 4)              # SNES (row 4 of gb gbc gba nes snes genesis bench)
    s.tap(12, "A")                    # sel 0 DKC2: broken PNG -> placeholder
    s.shot(40, "games-art-broken")
    s.tap(44, "DOWN")                 # 1 Star Fog 256x256
    s.shot(70, "games-art-square")
    s.tap(74, "DOWN")                 # 2 Super Mango Kart 640x360 JPEG
    s.shot(100, "games-art-landscape")
    s.tap(104, "DOWN")                # 3 RPG 64x48 (upscaled)
    s.shot(130, "games-art-tiny")
    s.tap(134, "DOWN")                # 4 SMW 1000x1000
    s.shot(160, "games-art-huge")
    s.tap(164, "DOWN")                # 5 Yucca .JPEG progressive, upper-case name
    s.shot(190, "games-art-pjpeg")
    s.tap(194, "DOWN")                # 6 Super Meteors 300x420 portrait
    s.shot(220, "games-art-portrait")
    s.tap(224, "DOWN")                # 7 Zebra: no art file in art/
    s.shot(250, "games-art-none")
    s.tap(254, "B")
    s.tap(258, "UP")                  # nes: no art folder at all
    s.tap(262, "A")
    s.shot(290, "games-noart")
    s.tap(294, "B")
    s.tap(298, "UP")                  # gba: Art/ (case), Golden Sea RGBA 240x160
    s.tap(302, "A")
    s.tap(306, "DOWN")
    s.shot(340, "games-art-alpha")
    s.taps(342, "DOWN", 4)            # 5 Tony Duck: 1500x1500 PNG, over the 2 Mpx budget
    s.shot(380, "games-art-toobig")
    s.tap(382, "B")
    s.tap(386, "UP")                  # gbc: LADX 1200x1600 JPEG scan
    s.tap(390, "A")
    s.shot(430, "games-art-scan")
    s.quit(432)
    r = Run(args, "art-shots", "mixed", s)
    r.sane("art-shots")
    exp = [("Donkey Zap Country 2 - Daisy_s Trek Quest", "missing", 40),
           ("Star Fog", "loaded", 70), ("Super Mango Kart", "loaded", 100),
           ("Super Mango RPG - Legend of the Seven Ferns", "loaded", 130),
           ("Super Mango World (USA) (Rev 1) [!]", "loaded", 160),
           ("Super Mango World 2 - Yucca_s Island", "loaded", 190), ("Super Meteors", "loaded", 220),
           ("Legend of Zebra, The - A Lynx to the Past (USA)", "missing", 250)]
    for i, (key, art, fr) in enumerate(exp):
        txt = r.screen_at(fr) or ""
        R.ok(re.search(games_marker("snes", i, key, art) + TITLE_END, txt) is not None,
             "snes %d %s: art=%s (%s)" % (i, key, art, txt))
    R.ok(re.search(r'sys=nes sel=0 key="Battlefrogs" art=missing' + TITLE_END, r.screen_at(290) or ""),
         "NES without art folder: art=missing at once")
    R.ok(re.search(r'sys=gba sel=1 key="Golden Sea" art=loaded' + TITLE_END, r.screen_at(340) or ""),
         "GBA Art/ folder in another case: loaded")
    R.ok(re.search(r'sys=gba sel=5 key="Tony Duck\'s Pro Skater 2" art=missing' + TITLE_END, r.screen_at(380) or ""),
         "1500x1500 art (over the 2 Mpx budget): placeholder, art=missing (%s)" % r.screen_at(380))
    e, m = r.first(r"^host: art decode idx=5 sel=\d+ r=(-?\d+) .*Tony Duck")
    R.ok(m is not None and m.group(1) == "-7", "its decode returned -E2BIG (%s)" % (m.group(1) if m else None))
    R.ok(re.search(r'sys=gbc sel=0 key="Legend of Zebra - Lynx\'s Awakening DX" art=loaded' + TITLE_END,
                   r.screen_at(430) or ""), "1200x1600 JPEG scan: loaded (%s)" % r.screen_at(430))
    # NOMMU decode budget (frog_image.c): file + stb buffers at most 12 MiB
    # live, so no decode needs more than two order-11 blocks
    peak = int(r.quit_line().get("decode_peak", "-1"))
    R.ok(0 < peak <= 12 << 20, "largest decode (1200x1600 scan) peaked at %d bytes <= 12 MiB" % peak)
    for n in ["games-art-broken", "games-art-square", "games-art-landscape", "games-art-tiny",
              "games-art-huge", "games-art-pjpeg", "games-art-portrait", "games-art-none", "games-noart",
              "games-art-alpha", "games-art-toobig", "games-art-scan"]:
        p = os.path.join(r.shots, n + ".png")
        if R.ok(os.path.exists(p), "shot %s" % n):
            args.copy_shot(p, n)
    if args.pil:
        Image = args.pil
        im = Image.open(os.path.join(r.shots, "games-art-landscape.png")).convert("RGB")
        # 640x360 into 144x192: 144x81 centred -> bands of bg above and below
        top = [im.getpixel((172 + x, 26 + y)) for y in range(0, 50, 7) for x in range(0, 144, 13)]
        mid = [im.getpixel((172 + x, 26 + 96)) for x in range(0, 144, 13)]
        R.ok(all(p == C_BG for p in top) and any(p != C_BG for p in mid),
             "landscape art keeps its aspect: bg bands above/below, image in the middle")
        im = Image.open(os.path.join(r.shots, "games-art-portrait.png")).convert("RGB")
        # 300x420 -> 137x192: 3-4 px side bands, full height
        R.ok(im.getpixel((172, 26 + 96)) == C_BG and im.getpixel((172 + 72, 26)) != C_BG,
             "portrait art fills the height, centred")
        im = Image.open(os.path.join(r.shots, "games-art-none.png")).convert("RGB")
        R.ok(im.getpixel((172, 26)) == C_DIM and im.getpixel((172 + 143, 26 + 191)) == C_DIM and
             im.getpixel((174, 30)) == C_PANEL, "placeholder: PANEL box with a 1 px DIM outline at (172,26) 144x192")


def t_marquee(args):
    """Long names: cut with '..' until 0.5 s, then 30 px/s, 1 s pause at each end; partial presents."""
    s = Script()
    s.tap(2, "A")                     # gb list (manynames)
    land = s.taps(10, "DOWN", 8)      # -> index 8 (the very long name); last tap at frame 24
    rest0 = land - 2
    s.stat(rest0 + 1, "m0")
    s.shot(rest0 + 24, "marquee-0")   # 0.4 s: not yet
    s.shot(rest0 + 210, "marquee-1")  # 3.5 s: 90 px
    s.stat(rest0 + 211, "m1")
    over = len("Supercalifragilisticexpialidocious Adventures of the Very Long Word") * 8 - 160
    f_pause = rest0 + int((0.5 + over / 30.0 + 0.5) * 60)
    s.shot(f_pause, "marquee-2")      # in the 1 s pause at the end
    s.stat(f_pause + 1, "m2")
    s.quit(rest0 + 1720)
    r = Run(args, "marquee", "manynames", s)
    r.sane("marquee")
    items = [d for d, p in r.items("gb")]
    want = ["A", "game 1", "Game 2", "Game 10", "Kitty's Dream Land 2", "Mega Man - Dr. Wily's Revenge",
            "Pokétan Pinball", "Super Mango Land 2 - 6 Golden Coins",
            "Supercalifragilisticexpialidocious Adventures of the Very Long Word",
            "The Legend of Zebra - Lynx's Awakening DX", "日本語のゲーム"]
    R.ok(items == want, "display names (tags stripped, ', The' moved) in natural case-insensitive order %s"
         % ("" if items == want else items))
    px = [(e, int(m.group(1))) for e, m in r.find(r"^host: marquee px=(-?\d+)$", rest0)]

    def px_at(fr):
        v = [p for e, p in px if e.frame <= fr]
        return v[-1] if v else -1          # not logged yet: never started (-1)
    over = len(want[8]) * 8 - 160
    R.ok(px_at(rest0 + 24) == -1, "at 0.4 s the name is cut, no scroll (%s)" % px_at(rest0 + 24))
    R.ok(px_at(rest0 + 210) in (89, 90, 91), "at 3.5 s scrolled 90 px (30 px/s): %s" % px_at(rest0 + 210))
    t_end = 0.5 + over / 30.0
    f_pause = rest0 + int((t_end + 0.5) * 60)
    s_note = "at %.1f s in the end pause at %d px: %s" % (t_end + 0.5, over, px_at(f_pause))
    R.ok(px_at(f_pause) == over, s_note)
    starts = [e.t for e, p in px if p == 0]
    R.ok(starts and abs((starts[0] - r.first(r"^screen=games sys=gb sel=8 ")[0].t) - 500000) <= FRAME_US,
         "scrolling starts 0.5 s after the cursor stopped")
    ends = [e for e, p in px if p == over]
    leave = [e for e, p in px if e.frame > (ends[0].frame if ends else 0) and p < over]
    if ends and leave:
        pause = leave[0].t - ends[0].t
        R.ok(1000000 <= pause <= 1000000 + 2 * FRAME_US + 33334, "1 s pause at the end (%d us)" % pause)
    back0 = [e for e, p in px if p == 0 and ends and e.frame > ends[0].frame]
    R.ok(bool(back0), "scrolls back to the start")
    m1, m2 = r.stat("m1"), r.stat("m2")
    if m1 and m2:
        dp = int(m2["presents"]) - int(m1["presents"])
        dr = int(m2["rows"]) - int(m1["rows"])
        R.ok(dp > 0 and dr == 17 * dp, "marquee presents only the 17-row line (%d presents, %d rows)" % (dp, dr))
    for n in ["marquee-0", "marquee-1", "marquee-2"]:
        p = os.path.join(r.shots, n + ".png")
        if R.ok(os.path.exists(p), "shot " + n):
            args.copy_shot(p, n)


def t_battery(args):
    """Header battery icon: full, LOW (red), CRITICAL (0 bars), CUTOFF, UNKNOWN (outline + '?'); marker every 10 s."""
    shots = {}
    for name, raw, acked, exp_level in [("full", 200, 1, "ok"), ("low", 184, 1, "low"),
                                        ("critical", 183, 1, "critical"), ("cutoff", 165, 1, "cutoff"),
                                        ("unknown", 0, 1, "unknown")]:
        s = Script().batt(0, raw, acked)
        s.shot(90, "header-" + name)  # LOW needs 10 samples at <= 10% (1 s)
        if name == "low":
            s.press(92, "A")          # game list with the low header (from IDLE)
            s.shot(120, "header-low-games")
        s.quit(1300 if name == "full" else 130)
        r = Run(args, "batt-" + name, "mixed", s)
        r.sane("batt-" + name)
        e, m = r.last(r"^host: header batt valid=(\d) level=(\S+) bars=(\d+) pct=(-?\d+)$", 90)
        R.ok(m is not None and m.group(2) == exp_level,
             "raw %d -> header level %s at the shot (%s)" % (raw, exp_level, e.text if e else None))
        if name == "low":
            R.ok(m and int(m.group(4)) <= 10, "LOW at <= 10%% (%s%%, %s bars)" % (m.group(4), m.group(3)))
            e1, m1 = r.first(r"^host: header batt valid=1 level=low ")
            # The host ADC model starts warm (frog_batt.c): 9 agreeing fresh
            # conversions complete a LOW run at once, as on a return from
            # the player (frog_batt.h "Start-up"; the cold start is in
            # lib/test/t_batt.c and test/qemu/batt_coldboot.py).
            R.ok(e1 is not None and e1.frame <= 1,
                 "LOW from the first frame (warm start: a LOW run carries over; frame %s)"
                 % (e1.frame if e1 else None))
        if name == "critical":
            R.ok(m and m.group(3) == "0", "CRITICAL shows 0 bars")
        if name == "unknown":
            R.ok(m and m.group(1) == "0", "raw 0 is never accepted: no valid sample, icon UNKNOWN")
        if name == "full":
            ms = [x.t for x, mm in r.find(r"^batt raw=")]
            gaps = {b - a for a, b in zip(ms, ms[1:])}
            R.ok(len(ms) >= 3 and all(10000000 <= g < 10000000 + FRAME_US + 1 for g in gaps),
                 "batt marker every 10 s (%d markers, gaps %s)" % (len(ms), sorted(gaps)))
        for f in os.listdir(r.shots):
            shots[f[:-4]] = os.path.join(r.shots, f)
    for n, p in sorted(shots.items()):
        args.copy_shot(p, n)
    if args.pil:
        Image = args.pil

        def icon(n):
            im = Image.open(shots[n]).convert("RGB")
            return [[im.getpixel((292 + x, 5 + y)) for x in range(20)] for y in range(10)]
        full, low, crit, unk = icon("header-full"), icon("header-low"), icon("header-critical"), icon("header-unknown")
        R.ok(full[0][0] == C_TEXT and sum(p == C_ACCENT for row in full for p in row) == 4 * 18,
             "full: white outline, 4 green bars")
        R.ok(low[0][0] == C_WARN and sum(p == C_WARN for row in low for p in row[1:18]) >= 18,
             "LOW: red outline and red bar(s)")
        R.ok(crit[0][0] == C_WARN and not any(p == C_WARN for row in crit[2:8] for p in row[2:17]),
             "CRITICAL: red outline, no bars")
        R.ok(unk[0][0] == C_DIM and any(p == C_DIM for row in unk[2:7] for p in row[8:11]) and
             not any(p in (C_ACCENT, C_WARN) for row in unk for p in row), "UNKNOWN: DIM outline with '?'")


def t_screens(args):
    """SYSTEMS (1 row, 7 rows), no games, SD not readable, Benchmark list, backlight order."""
    out = {}
    s = Script().shot(20, "systems-1").quit(22)
    r = Run(args, "scr-one", "one", s)
    r.sane("scr-one")
    R.ok(r.first(r"^host: backlight on presents=1$")[0] is not None,
         "backlight on right after the first present %s" % [e.text for e, m in r.find("backlight")])
    out.update({f[:-4]: os.path.join(r.shots, f) for f in os.listdir(r.shots)})

    s = Script().shot(20, "systems-7").tap(22, "UP").shot(30, "systems-7-bench").quit(32)
    r = Run(args, "scr-all6", "all6", s)
    r.sane("scr-all6")
    out.update({f[:-4]: os.path.join(r.shots, f) for f in os.listdir(r.shots)})

    s = Script().shot(20, "nogames").tap(22, "A").tap(26, "DOWN").quit(40)
    r = Run(args, "scr-empty", "empty", s)
    r.sane("scr-empty")
    R.ok(r.first(r"^screen=systems sel=none msg=no-games$")[0] is not None, "no ROMs: no-games message")
    R.ok(r.first(r"^host: backlight on presents=0$")[0] is not None, "error UI: backlight on before the first present")
    out.update({f[:-4]: os.path.join(r.shots, f) for f in os.listdir(r.shots)})

    s = Script().shot(20, "sdfail").tap(22, "A").quit(40)
    r = Run(args, "scr-sdfail", "mixed", s, sdfail=True)
    r.sane("scr-sdfail")
    R.ok(r.first(r"^screen=systems sel=none msg=sd-not-readable$")[0] is not None,
         "SD-failed flag: SD-not-readable message (not the game list)")
    R.ok(r.first(r"^host: backlight on presents=0$")[0] is not None, "error UI: backlight on before the first present")
    out.update({f[:-4]: os.path.join(r.shots, f) for f in os.listdir(r.shots)})

    s = Script().tap(2, "UP").tap(6, "A").shot(30, "bench-list").shot(60, "bench-list-marquee")
    s.tap(62, "DOWN").loadshot(66, "bench-loading").tap(66, "A").tap(70, "B").quit(80)
    r = Run(args, "scr-bench", "mixed", s, env={"STANDIN_BENCH_EXIT": "0"})
    r.sane("scr-bench")
    R.ok(r.first(r'^screen=bench sel=0 key="A very long benchmark job file name that needs the marquee"$')[0]
         is not None, "Benchmark list opens on its first job")
    R.ok(len(r.runs) == 1 and r.runs[0]["argv"] == [os.path.join(SD, "bench/bin/frogbench-run"),
                                                    os.path.join(SD, "bench/homebrew.fbench")],
         "frogbench-run gets the job file: %s" % (r.runs[0]["argv"] if r.runs else None))
    R.ok(r.first(r'^launch bench job=".*/bench/homebrew\.fbench"$')[0] is not None, "bench launch marker")
    e, m = r.first(r'^screen=bench sel=1 key="homebrew"$', 65)
    R.ok(e is not None and e.frame == 66, "back on the job right after the run")
    e, m = r.first(r'^screen=systems sel=(\S+)$', 69)
    R.ok(e is not None and e.frame == 70 and m.group(1) == "bench", "B leaves the Benchmark list to SYSTEMS")
    out.update({f[:-4]: os.path.join(r.shots, f) for f in os.listdir(r.shots)})

    for code, toast in [(1, "The benchmark failed")]:
        s = Script().tap(2, "UP").tap(6, "A").tap(10, "A").shot(14, "toast-bench-failed").quit(20)
        r = Run(args, "scr-bench-fail", "mixed", s, env={"STANDIN_BENCH_EXIT": str(code)})
        r.sane("scr-bench-fail")
        R.ok(r.first(r'^toast text="%s"$' % toast)[0] is not None, "frogbench-run exit %d -> %r" % (code, toast))
        out.update({f[:-4]: os.path.join(r.shots, f) for f in os.listdir(r.shots)})

    # no framebuffer at start: backlight first, then the screen appears when it opens
    s = Script().add(0, "fbfail on").add(30, "fbfail off").stat(29, "nofb").shot(100, "fb-late").quit(102)
    r = Run(args, "scr-fbfail", "one", s)
    r.sane("scr-fbfail")
    R.ok(r.stat("nofb").get("presents") == "0" and
         r.first(r"^host: backlight on presents=0$")[0] is not None,
         "no framebuffer: backlight on, nothing presented")
    q = r.quit_line()
    R.ok(int(q.get("presents", 0)) >= 1, "framebuffer retried once a second: screen presented when it opens")
    for n, p in sorted(out.items()):
        args.copy_shot(p, n)
    if args.pil:
        Image = args.pil
        im = Image.open(out["systems-7"]).convert("RGB")
        R.ok(im.getpixel((0, 22)) == C_SEL and im.getpixel((319, 49)) == C_SEL and im.getpixel((0, 50)) == C_BG
             and im.getpixel((0, 21)) == C_BG, "systems: selected row 0 is a SEL bar y 22..49 (28 px)")
        last_row = [im.getpixel((x, y)) for y in range(190, 218) for x in range(0, 320, 4)]
        R.ok(any(p != C_BG for p in last_row) and all(im.getpixel((x, y)) == C_BG
                                                     for y in range(218, 220) for x in range(0, 320, 7)),
             "7 rows end at y=218 (row 7 drawn at y 190..217, y 218..219 empty)")
        R.ok(all(im.getpixel((x, y)) in (C_HEADER, C_TEXT, C_ACCENT, C_DIM) for y in range(0, 20)
                 for x in range(0, 320, 3)), "header band y 0..19")
        foot = [im.getpixel((x, y)) for y in range(220, 240) for x in range(0, 320)]
        R.ok(all(p in (C_HEADER, C_DIM) for p in foot) and foot.count(C_DIM) > 100 and
             all(im.getpixel((x, 230)) == C_HEADER for x in range(120, 320, 5)),
             "footer band y 220..239: one hint (A badge + label) at the left, nothing else")
        im = Image.open(out["systems-7-bench"]).convert("RGB")
        R.ok(im.getpixel((0, 190)) == C_SEL and im.getpixel((319, 217)) == C_SEL,
             "Benchmark row selectable at y 190..217, above the footer")


def t_splash(args):
    """Boot splash: the boot's first start (frog2000-init's boot record) presents the splash
    itself and holds the first menu frame until lit + 2000 ms (virtual clock), once; no
    record (a relaunch): no splash, no hold; boot log on a debug card."""
    hold = r"^launcher splash-hold lit_t_ms=(\d+) waited_ms=(\d+) lit_by=(\S+)$"
    own = r"^launcher splash t_ms=(\d+) lit_by=(\S+)$"
    rec = "init_start_ms=152\nscreen=ready screen_ms=2189\nlauncher_spawn_ms=2239\n"
    # the virtual clock starts at 1 s: lit then, lit 300 ms before, lit at
    # 1 us (999.999 ms before), a time in the future (capped at one hold);
    # "past" (lit more than 2 s ago) needs the real clock (host uptime)
    for name, lit, waited in (("now", 1000000, 2000), ("earlier", 700000, 1700),
                              ("start", 1, 1000), ("past", 1, 0), ("future", 99000000, 2000)):
        s = Script().shot(20, "systems").quit(22)
        vc = name != "past"
        r = Run(args, "splash-" + name, "mixed", s, splash_lit=lit, boot_record=rec, vclock=vc)
        r.sane("splash-" + name)
        e, m = r.first(hold)
        R.ok(m is not None and int(m.group(2)) == waited and m.group(3) == "screen",
             "splash %s: waited %s ms (want %d, lit_by=screen)" % (name, m.group(2) if m else None,
                                                                  waited))
        e, m = r.first(own)
        R.ok(m is not None and m.group(2) == "screen",
             "splash %s: the launcher presents the splash itself first (%s)" % (name, e.text if e else None))
        R.ok(not vc or r.ft.get(1, 0) >= 1000000 + waited * 1000,
             "splash %s: the loop starts after the hold (frame 1 at %s us)" % (name, r.ft.get(1)))
        R.ok(r.first(r"^host: backlight on presents=1$")[0] is not None,
             "splash %s: backlight on right after the splash present" % name)
        R.ok(not os.path.exists(SPLASHLIT), "splash %s: the flag is removed at the first frame" % name)
        R.ok(not os.path.exists(BOOTREC), "splash %s: the boot record is removed at the first frame" % name)
    # first start, no lit flag (the screen lit nothing): the launcher's own
    # present is the lit time, held the full 2000 ms, never a dark hold
    s = Script().shot(20, "systems").quit(22)
    r = Run(args, "splash-nolit", "mixed", s, boot_record=rec)
    r.sane("splash-nolit")
    e, m = r.first(own)
    R.ok(m is not None and m.group(2) == "launcher", "no lit flag: the launcher lights the splash itself (%s)"
         % (e.text if e else None))
    e, m = r.first(hold)
    R.ok(m is not None and m.group(2) == "2000" and m.group(3) == "launcher",
         "no lit flag: held 2000 ms from its own present (%s)" % (e.text if e else None))
    R.ok(r.first(r"^host: backlight on presents=1$")[0] is not None,
         "no lit flag: backlight on right after the splash present")
    # no boot record (a relaunch), with or without a flag: no splash, no wait, no marker
    for name, lit in (("none", None), ("relaunch", 1000000)):
        s = Script().shot(20, "systems").quit(22)
        r = Run(args, "splash-" + name, "mixed", s, splash_lit=lit)
        r.sane("splash-" + name)
        R.ok(r.first(hold)[0] is None and r.first(own)[0] is None and r.ft.get(1, 0) < 1000000 + 100000,
             "no boot record (%s): no splash, no hold (frame 1 at %s us)" % (name, r.ft.get(1)))
    # an error screen waits too
    s = Script().shot(20, "sdfail").quit(22)
    r = Run(args, "splash-sdfail", "mixed", s, sdfail=True, splash_lit=1000000, boot_record=rec)
    r.sane("splash-sdfail")
    e, m = r.first(hold)
    R.ok(m is not None and m.group(2) == "2000", "SD error screen: held 2000 ms (%s)" % (e.text if e else None))
    R.ok(r.first(r"^host: backlight on presents=1$")[0] is not None,
         "SD error screen: backlight on over the splash, before the error screen's present")
    # the screen never started the display (no lit flag, record without
    # screen=ready): nothing reaches the panel, so no splash and no hold
    for name, rc_ in (("noready", rec.replace("screen=ready", "screen=exit status=1")),
                      ("timeout", rec.replace("screen=ready", "screen=timeout"))):
        s = Script().shot(20, "systems").quit(22)
        r = Run(args, "splash-" + name, "mixed", s, boot_record=rc_)
        r.sane("splash-" + name)
        R.ok(r.first(hold)[0] is None and r.first(own)[0] is None and
             r.first(r"^launcher splash none: the screen did not start the display$")[0] is not None and
             r.ft.get(1, 0) < 1000000 + 100000,
             "screen not ready, no lit flag (%s): no splash, no hold (frame 1 at %s us)"
             % (name, r.ft.get(1)))
        R.ok(r.first(r"^host: backlight on presents=1$")[0] is not None and
             len(r.find(r"^host: backlight on")) == 1,
             "screen not ready (%s): backlight on once, after the first menu present" % name)
    # ... but a lit flag counts as a hand-off whatever the record says
    s = Script().shot(20, "systems").quit(22)
    r = Run(args, "splash-litnoready", "mixed", s, splash_lit=1000000,
            boot_record=rec.replace("screen=ready", "screen=timeout"))
    r.sane("splash-litnoready")
    e, m = r.first(hold)
    R.ok(m is not None and m.group(2) == "2000" and r.first(own)[0] is not None,
         "lit flag, screen timed out: splash and hold as usual (%s)" % (e.text if e else None))
    # the battery's cold start-up runs under the splash (on the console
    # once: red/empty icon after power-on): wrong cold conversions (raw
    # 170, CUTOFF) for the init and the first 1.5 s, then the true 200: the
    # first menu frame shows 4 bars, never red; without a boot record (no
    # splash, no hold) the same start shows the start-up's provisional
    # "?" at the first frame (a LOW-or-worse value is not shown before
    # the start-up confirms it; the old order: the hold did not tick)
    def first_header(r):
        hdr, out = None, None
        for e in r.ev:
            m = re.search(r"^host: header batt valid=(\d) level=(\S+) bars=(\d+)", e.text)
            if m:
                hdr = (m.group(2), int(m.group(3)))
            if e.text.startswith("host: first frame presented"):
                out = hdr
                break
        return out
    for name, rc_ in (("batt-cold", rec), ("batt-cold-norec", None)):
        s = Script().shot(20, "systems").quit(40)
        r = Run(args, "splash-" + name, "mixed", s, splash_lit=1000000 if rc_ else None, boot_record=rc_,
                env={"FROG_HOST_BATT_COLD": "170,40"})
        r.sane("splash-" + name)
        h = first_header(r)
        red = [e.text for e, m in r.find(r"^host: header batt valid=1 level=(low|critical|cutoff) ")]
        if rc_:
            R.ok(h == ("ok", 4), "cold battery under the splash: the first menu frame shows 4 bars (%s)" % (h,))
            R.ok(not red, "cold battery under the splash: never red (%s)" % red[:2])
        else:
            R.ok(h is not None and h[0] == "unknown" and h[1] == 0,
                 "cold battery, no splash: the first frame shows the start-up's \"?\" (raw 170 "
                 "is not confirmed yet) (%s)" % (h,))
    # a game and back: one hold only, the return is not held; the boot log
    # (FROG_HOST_DEBUG: a debug card) is written before the game starts,
    # into the card's pre-allocated file
    s = Script().tap(2, "A").tap(10, "A").shot(30, "back").quit(40)
    r = Run(args, "splash-return", "mixed", s, splash_lit=1000000, boot_record=rec,
            files={"system/frog2000-boot.log": BOOTLOG_PLACEHOLDER})
    r.sane("splash-return")
    R.ok(len(r.runs) == 1, "splash-return: one player run (%d)" % len(r.runs))
    R.ok(len(r.find(hold)) == 1, "splash-return: one hold, none on the return (%d)" % len(r.find(hold)))
    R.ok(len(r.find(own)) == 1, "splash-return: one splash, none on the return (%d)" % len(r.find(own)))
    log = os.path.join(r.work, "system", "frog2000-boot.log")
    data = open(log, "rb").read() if os.path.exists(log) else b""
    text = data.split(b"--- end ---")[0].decode("utf-8", "replace")
    R.ok(len(data) == 8192 and b"--- end ---" in data and rec in text and
         "lit_by=sf2000-screen" in text and "waited_ms=2000" in text,
         "boot log written before the game: 8192 bytes, init's record, lit_by and the hold (%d bytes)"
         % len(data))
    R.ok(len(r.find(r"^bootlog: written ")) == 1, "boot log written once (%d)"
         % len(r.find(r"^bootlog: written ")))
    # the launcher never creates or resizes the log: missing -> none; a
    # file of another size -> left as it is
    for name, files, why in (("nofile", {}, r"no pre-allocated file, errno=2"),
                             ("short", {"system/frog2000-boot.log": b"x" * 100}, r"size 100, not 8192"),
                             ("long", {"system/frog2000-boot.log": BOOTLOG_PLACEHOLDER + b"\n"},
                              r"size 8193, not 8192")):
        s = Script().tap(2, "A").tap(10, "A").quit(40)
        r = Run(args, "bootlog-" + name, "mixed", s, splash_lit=1000000, boot_record=rec, files=files)
        r.sane("bootlog-" + name)
        log = os.path.join(r.work, "system", "frog2000-boot.log")
        after = open(log, "rb").read() if os.path.exists(log) else None
        R.ok(after == files.get("system/frog2000-boot.log") and
             r.first(r"^bootlog: skipped \(" + why)[0] is not None and
             r.first(r"^bootlog: written ")[0] is None,
             "boot log %s: not created or changed, marker 'skipped (%s)'" % (name, why.replace("\\", "")))
    # battery CUTOFF: no card write; the log waits (looked at once a second,
    # no busy loop) and is not written before a game either
    s = Script().batt(0, 165).press(700, "A").tap(720, "A").quit(800)
    r = Run(args, "bootlog-cutoff", "mixed", s, splash_lit=1000000, boot_record=rec,
            files={"system/frog2000-boot.log": BOOTLOG_PLACEHOLDER})
    r.sane("bootlog-cutoff")
    log = os.path.join(r.work, "system", "frog2000-boot.log")
    # (the first marker can fall in the cold start-up, "?" for a value at
    # LOW or worse until it ends 5 s after the launcher start: the level
    # must have reached cutoff by the boot log's due time)
    lv = [mm.group(1) for e, mm in r.find(r"^batt raw=\d+ filt=\d+ pct=\d+ bars=\d+ level=(\S+)")]
    mb = lv and "cutoff" in lv and all(x in ("unknown", "cutoff") for x in lv)
    late = sorted(t for f, t in r.ft.items() if f >= 1)
    gaps = [y - x for x, y in zip(late, late[1:])]
    R.ok(mb and len(r.runs) == 1 and
         open(log, "rb").read() == BOOTLOG_PLACEHOLDER and
         len(r.find(r"^bootlog: deferred \(battery cutoff\)$")) == 1 and
         r.first(r"^bootlog: written ")[0] is None,
         "battery CUTOFF: boot log deferred once, not written (not before the game either), file unchanged")
    dfr, ln = r.first(r"^bootlog: deferred "), r.first(r"^launch sys=")[0]
    R.ok(gaps and min(gaps) >= 16000 and dfr[0] is not None and ln is not None and dfr[0].t < ln.t,
         "battery CUTOFF: due before the game, deferred, no busy loop (min frame gap %s us; deferred "
         "at %s us, launch at %s us)" % (min(gaps) if gaps else None, dfr[0].t if dfr[0] else None,
                                         ln.t if ln else None))


# the card's pre-allocated boot log (shipped by tools/mksd.sh)
BOOTLOG_PLACEHOLDER = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "os",
                                        "frog2000-boot.log"), "rb").read()


def t_pacing(args):
    """Real clock: 60 frames take 1 s (sleep to the next 16.67 ms deadline); IDLE wakes 20 times a second."""
    s = Script().tap(5, "A").quit(61)
    r = Run(args, "pacing", "one", s, vclock=False)
    r.sane("pacing")
    if 1 in r.ft and 61 in r.ft:
        dt = r.ft[61] - r.ft[1]
        R.ok(abs(dt - 1000000) < 60000, "frames 1..61 took %.3f s on the real clock" % (dt / 1e6))
    else:
        R.ok(False, "pacing timestamps missing")
    # IDLE on the real clock (frog_sleep_until_us): about 20 wakes a second
    s = Script().quit(300)
    r = Run(args, "pacing-idle", "all6", s, vclock=False)
    r.sane("pacing-idle")
    ws = wakes(r)
    if ws:
        t0 = ws[0][1]
        x = rate(ws, t0 + 1500000, t0 + 4500000)
        R.ok(17 <= x <= 23, "real clock, IDLE systems screen: %.1f wakes/s (1.5..4.5 s)" % x)
    else:
        R.ok(False, "pacing-idle timestamps missing")


# ---------------------------------------------------------------- pacing (main.c "Pacing")

def wakes(r):
    """[(frame, t_us)] of every loop iteration ("host: f=" marks)"""
    return sorted(r.ft.items())


def rate(ws, t_from, t_to):
    """wakes per second of virtual time in [t_from, t_to)"""
    n = sum(1 for f, t in ws if t_from <= t < t_to)
    return n * 1e6 / (t_to - t_from)


def marquee_model(name_px, text_w, rest_us, delay=500000, pause=1000000, speed=30):
    """ui_marquee_px() of ui.c, for the 60 Hz reference"""
    over = name_px - text_w
    if over <= 0 or rest_us < delay:
        return -1
    scroll = over * 1000000 // speed
    period = 2 * scroll + 2 * pause
    t = (rest_us - delay) % period
    if t < scroll:
        return t * speed // 1000000
    t -= scroll
    if t < pause:
        return over
    t -= pause
    if t < scroll:
        return over - t * speed // 1000000
    return 0


def t_idle(args):
    """Idle pacing: 60 Hz for 1 s after input, then 20 wakes/s on a static screen; same screen as 60 Hz."""
    def runs(name, tree, s):
        a = Run(args, name, tree, s)
        a.sane(name)
        b = Run(args, name + "-ref", tree, s, env={"FROG_LAUNCHER_FIXED60": "1"})
        b.sane(name + "-ref")
        return a, b

    # SYSTEMS screen, nothing pressed for 15 s
    s = Script().shot(898, "end").quit(900)
    r, ref = runs("idle-systems", "all6", s)
    ws, t0 = wakes(r), r.ft[0]
    first = [f for f, t in ws if t < t0 + HOLDOVER_US]
    R.ok(first == list(range(len(first))) and len(first) == 60,
         "ACTIVE for the 1 s after start: every frame (%d wakes, frames %s..%s)"
         % (len(first), first[:1], first[-1:]))
    per_s = [rate(ws, t0 + k * 1000000, t0 + (k + 1) * 1000000) for k in range(2, 15)]
    R.ok(all(19 <= x <= 21 for x in per_s), "IDLE systems screen: %s wakes per second (2..15 s)" % per_s)
    gaps = [b - a for (a, _), (b, _) in zip(ws, ws[1:])]
    R.ok(max(gaps) <= IDLE_FRAMES, "no sleep longer than %d frames (pad scan >= 20 Hz): max %d"
         % (IDLE_FRAMES, max(gaps)))
    R.ok(r.first(r"^host: pace idle frame=(\d+)")[1] is not None and
         int(r.first(r"^host: pace idle frame=(\d+)")[1].group(1)) == 60,
         "IDLE from frame 60 (1 s hold-over after start)")
    R.ok(19.5 <= rate(ws, t0 + 2000000, t0 + 15000000) <= 20.5 and
         59.5 <= rate(wakes(ref), t0 + 2000000, t0 + 15000000) <= 60.5,
         "15 s: %.2f wakes/s vs %.2f in the 60 Hz reference"
         % (rate(ws, t0 + 2000000, t0 + 15000000), rate(wakes(ref), t0 + 2000000, t0 + 15000000)))
    qa, qb = r.quit_line(), ref.quit_line()
    same = open(os.path.join(r.shots, "end.png"), "rb").read() == open(os.path.join(ref.shots, "end.png"), "rb").read()
    R.ok(same and qa.get("presents") == qb.get("presents"),
         "same screen and presents as the 60 Hz reference (%s, %s)" % (qa.get("presents"), qb.get("presents")))
    args.note("idle wakes/s (vclock): systems screen %.1f (60 Hz loop: %.1f)"
              % (rate(ws, t0 + 2000000, t0 + 15000000), rate(wakes(ref), t0 + 2000000, t0 + 15000000)))

    # game list at rest on a short name with its art (prefetch done)
    s = Script()
    s.taps(2, "DOWN", 4)              # SNES row
    s.tap(12, "A").tap(16, "DOWN")    # Star Fog: art, short name
    s.stat(200, "g0").stat(800, "g1").shot(898, "end").quit(900)
    r, ref = runs("idle-games", "mixed", s)
    ws, t0 = wakes(r), r.ft[0]
    g = rate(ws, t0 + 4000000, t0 + 15000000)
    R.ok(19.5 <= g <= 20.5, "IDLE game list (short name, art loaded): %.2f wakes/s" % g)
    R.ok(r.stat("g0").get("presents") == r.stat("g1").get("presents"), "nothing presented at rest")
    same = open(os.path.join(r.shots, "end.png"), "rb").read() == open(os.path.join(ref.shots, "end.png"), "rb").read()
    R.ok(same and r.quit_line().get("presents") == ref.quit_line().get("presents"),
         "game list: same screen and presents as the 60 Hz reference")
    args.note("idle wakes/s (vclock): game list without marquee %.1f" % g)


def t_idlepress(args):
    """A press out of IDLE counts on the first wake at or after it (<= 2 frames, < 50 ms), then ACTIVE."""
    s = Script()
    presses = []
    f = 180
    for i in range(9):                    # 3.0 s apart: IDLE again before each
        s.press(f, "DOWN")
        s.tap(f + 8, "UP")                # ACTIVE right after the press: a 1-frame tap counts
        presses.append(f)
        f += 181                          # the next press one frame later on the idle scan grid
    s.quit(f)
    r = Run(args, "idle-press", "all6", s)
    r.sane("idle-press")
    ws = wakes(r)
    sels = r.find(r"^screen=systems sel=(\S+)$")
    lat, bad, phases = [], [], set()
    for p in presses:
        idle_before = [x for x in r.find(r"^host: pace (idle|active) frame=(\d+)") if x[0].frame < p]
        wake = min(fr for fr, t in ws if fr >= p)
        hit = [e for e, m in sels if e.frame >= p and m.group(1) == "gbc" and e.frame < p + 8]
        back = [e for e, m in sels if e.frame >= p + 8 and m.group(1) == "gb" and e.frame < p + 60]
        if not hit or not back or not idle_before or idle_before[-1][1].group(1) != "idle":
            bad.append((p, hit and hit[0].frame, back and back[0].frame))
            continue
        lat.append(hit[0].frame - p)
        phases.add(wake - p)
        if hit[0].frame != wake or back[0].frame != p + 8:
            bad.append((p, hit[0].frame, wake, back[0].frame))
        run_ = [fr for fr, t in ws if hit[0].frame <= fr <= hit[0].frame + 30]
        if run_ != list(range(hit[0].frame, hit[0].frame + 31)):
            bad.append((p, "not ACTIVE after the press"))
    R.ok(not bad and len(lat) == len(presses),
         "every press from IDLE counted on the first wake at or after it (same scan), the UP tap 8 frames "
         "later on its own frame, every frame ACTIVE after it: bad %s" % bad)
    frames = sorted(set(lat))
    R.ok(frames and max(frames) <= IDLE_FRAMES - 1 and max(frames) * FRAME_US < 50000,
         "press latency %s frames (<= %d, < 50 ms)" % (frames, IDLE_FRAMES - 1))
    R.ok(phases == set(range(IDLE_FRAMES)), "presses landed on every phase of the idle scan grid %s" % sorted(phases))


def t_holdover(args):
    """Held button and release keep ACTIVE: every frame while held, 1 s after the release, then a tap counts."""
    s = Script()
    s.pad(180, "B").pad(300, "none")      # from IDLE; B does nothing on SYSTEMS and does not repeat
    s.tap(310, "DOWN")                    # a 1-frame tap 10 frames after the release
    s.quit(500)
    r = Run(args, "holdover", "all6", s)
    r.sane("holdover")
    ws = wakes(r)
    pace = [(e.frame, m.group(1)) for e, m in r.find(r"^host: pace (idle|active) frame=\d+")]
    before = [p for f, p in pace if f < 180]
    R.ok(before and before[-1] == "idle", "IDLE before the press (%s)" % pace[:4])
    seen = min(fr for fr, t in ws if fr >= 180)
    R.ok(seen - 180 <= IDLE_FRAMES - 1, "the press is seen on the first wake at or after it (frame %d)" % seen)
    held = [x for x in range(seen, 300) if x not in r.ft]
    R.ok(not held, "every frame a wake while B is held, 2 s, long past the hold-over of the press (missing %s)"
         % held[:8])
    after = [x for x in range(300, 300 + 60) if x not in r.ft]
    R.ok(not after, "every frame a wake for 1 s after the release (hold-over restarted by the release edge; "
         "missing %s)" % after[:8])
    d = [e.frame for e, m in r.find(r"^screen=systems sel=gbc$")]
    R.ok(d and d[0] == 310, "1-frame DOWN tap 10 frames after the release counted on its frame: %s" % d[:1])
    idle = [f for f, p in pace if p == "idle" and f > 310]
    R.ok(idle and idle[0] == 311 + 60, "IDLE again 1 s after the last edge (the tap's release at frame 311; "
         "frame 371's sleep decision): %s" % idle[:1])


def t_holdreturn(args):
    """Player return: ACTIVE for 1 s after a run started from IDLE (nothing held), a 1-frame tap counts, then IDLE."""
    def script(extra=None):
        s = Script()
        s.tap(2, "A")                     # gb list (one game)
        s.onreturn(150, "none")           # nothing held when the player returns
        s.press(150, "A")                 # launch from IDLE (a 50 ms press)
        if extra:
            extra(s)
        return s
    s = script().quit(600)
    r = Run(args, "hold-return", "one", s)
    r.sane("hold-return")
    pace = [(e.frame, m.group(1)) for e, m in r.find(r"^host: pace (idle|active) frame=\d+")]
    before = [p for f, p in pace if f < 150]
    R.ok(before and before[-1] == "idle", "IDLE before the launch press (%s)" % pace[:4])
    ls = r.find(r"^launch ")
    R.ok(len(ls) == 1 and 150 <= ls[0][0].frame <= 150 + IDLE_FRAMES - 1 and len(r.runs) == 1,
         "launched from IDLE at frame %s (pressed at 150)" % [e.frame for e, m in ls])
    lf = ls[0][0].frame if ls else 150
    after = [fr for fr in sorted(r.ft) if lf < fr <= lf + 60]
    R.ok(after == list(range(lf + 1, lf + 61)),
         "every frame a wake for 1 s after the return (the child ran 1 s, longer than the press's hold-over; "
         "%d of 60)" % len(after))
    idle = [f for f, p in pace if p == "idle" and f > lf]
    R.ok(idle and idle[0] == lf + 60, "IDLE again 1 s after the return (frame %d's sleep decision): %s"
         % (lf + 60, idle[:1]))
    # a 16.7 ms tap 30 frames after the return, inside the hold-over: B back to SYSTEMS on its frame
    s2 = script(lambda s: s.tap(lf + 30, "B")).quit(lf + 200)
    r2 = Run(args, "hold-return2", "one", s2)
    r2.sane("hold-return2")
    ls2 = r2.find(r"^launch ")
    bs = [e.frame for e, m in r2.find(r"^screen=systems") if e.frame > lf]
    R.ok(len(ls2) == 1 and ls2[0][0].frame == lf and bs and bs[0] == lf + 30,
         "1-frame B tap 30 frames after the return counted on its frame: %s" % bs[:1])


def t_marqueenext(args):
    """ui_marquee_next() equals the exact next change of ui_marquee_px() (brute-force scan, many widths)."""
    cmd = ([QEMU, "-cpu", "24Kc"] if args.mode == "mips" else []) + [args.launcher]
    e = dict((k, v) for k, v in os.environ.items() if not k.startswith(("FROG_", "STANDIN_")))
    e["FROG_LAUNCHER_UNIT"] = "marquee"
    p = subprocess.run(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=600)
    out = p.stdout.decode("utf-8", "replace")
    d = os.path.join(L, "test-out", args.mode, "marqueenext")
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, "output"), "w") as f:
        f.write(out)
    lines = [l for l in out.splitlines() if l.startswith("unit marquee:")]
    m = re.search(r"^unit marquee: (PASS|FAIL) widths=(\d+) queries=(\d+) mismatches=(\d+)$",
                  lines[-1] if lines else "")
    R.ok(p.returncode == 0 and m and m.group(1) == "PASS" and int(m.group(2)) >= 60 and int(m.group(3)) > 100000,
         "%s (rc=%d)%s" % (lines[-1] if lines else "no result line", p.returncode,
                           "" if len(lines) <= 1 else "; " + "; ".join(lines[:3])))


def t_marqueeref(args):
    """Marquee under idle pacing: the same pixel at the same virtual time as the 60 Hz loop and ui_marquee_px."""
    s = Script()
    s.tap(2, "A")                     # gb list (manynames)
    land = s.taps(10, "DOWN", 8)      # -> index 8 (the very long name)
    s.quit(land + 1900)               # 31 s: past one full bounce (27 s)
    r = Run(args, "marquee-idle", "manynames", s)
    r.sane("marquee-idle")
    ref = Run(args, "marquee-idle-ref", "manynames", s, env={"FROG_LAUNCHER_FIXED60": "1"})
    ref.sane("marquee-idle-ref")
    seq = [(e.t, int(m.group(1))) for e, m in r.find(r"^host: marquee px=(-?\d+)$")]
    seq_ref = [(e.t, int(m.group(1))) for e, m in ref.find(r"^host: marquee px=(-?\d+)$")]
    R.ok(len(seq) > 700 and seq == seq_ref,
         "marquee (t, px) sequence identical to the 60 Hz loop (%d vs %d changes%s)"
         % (len(seq), len(seq_ref), "" if seq == seq_ref else
            ", first difference %s" % (next(((a, b) for a, b in zip(seq, seq_ref) if a != b), None),)))
    # the model: ui_marquee_px of the time since the cursor rested, sampled
    # on the 60 Hz frame grid; a change shows on the first frame at or after it
    e0 = r.first(r"^screen=games sys=gb sel=8 ")[0]
    name = "Supercalifragilisticexpialidocious Adventures of the Very Long Word"
    model, last = [], -1
    fr = e0.frame
    while fr in ref.ft and fr <= max(ref.ft):
        t = ref.ft[fr]
        px = marquee_model(len(name) * 8, 160, t - e0.t)
        if px != last and px >= 0:
            model.append((t, px))
        last = px
        fr += 1
    seq0 = [x for x in seq if x[1] >= 0]
    R.ok(seq0 == model[:len(seq0)] and len(seq0) >= len(model) - 1,
         "matches ui_marquee_px on the 60 Hz grid (%d changes; first difference %s)"
         % (len(seq0), next(((a, b) for a, b in zip(seq0, model) if a != b), None)))
    over = len(name) * 8 - 160
    ws = wakes(r)
    ends = [t for t, p in seq if p == over]
    pause = rate(ws, ends[0] + 100000, ends[0] + 900000) if ends else 0
    scroll = rate(ws, e0.t + 2000000, e0.t + 12000000)
    R.ok(19.5 <= pause <= 21 and 29.5 <= scroll <= 40.5,
         "wakes/s: %.1f while scrolling (30 px/s = a pixel every 2nd frame, plus battery samples), %.1f in "
         "the 1 s end pause" % (scroll, pause))
    args.note("idle wakes/s (vclock): marquee scrolling %.1f, marquee pause %.1f" % (scroll, pause))


def t_timing(args):
    """Toast end, art arrival, battery samples and icon: same virtual times as the 60 Hz loop."""
    def cmp(name, tree, s, pats):
        r = Run(args, name, tree, s)
        r.sane(name)
        ref = Run(args, name + "-ref", tree, s, env={"FROG_LAUNCHER_FIXED60": "1"})
        ref.sane(name + "-ref")
        def norm(text):
            return re.sub(r" us=\d+", "", text)       # decode times are host time
        for label, pat in pats:
            a = [(e.t, norm(e.text)) for e, m in r.find(pat)]
            b = [(e.t, norm(e.text)) for e, m in ref.find(pat)]
            diff = next(((x, y) for x, y in zip(a, b) if x != y), None)
            R.ok(a and a == b, "%s: %s: %d events at the same times as the 60 Hz loop%s"
                 % (name, label, len(a), "" if a == b else " (%d vs %d; first difference %s)"
                    % (len(a), len(b), diff)))
        q, qr = r.quit_line(), ref.quit_line()
        R.ok(q.get("presents") == qr.get("presents") and q.get("rows") == qr.get("rows"),
             "%s: same presents (%s/%s) and rows (%s/%s)" % (name, q.get("presents"), qr.get("presents"),
                                                             q.get("rows"), qr.get("rows")))
        return r

    # toast after a player exit, ending in IDLE; battery falling to LOW and
    # CRITICAL while IDLE; all input in ACTIVE windows (same frames in both)
    s = Script().tap(2, "A").tap(10, "A")     # gb list, launch "exit1": toast 2 s
    s.batt(200, 184).batt(700, 178).batt(1100, 200).quit(1500)
    r = cmp("timing-toast", "toast", s, [
        ("toast", r"^(toast text=|host: toast end)"),
        ("battery samples (10 s marker)", r"^batt raw="),
        ("battery icon", r"^host: header batt "),
        ("screens", r"^screen=")])
    R.ok(r.first(r"^host: header batt valid=1 level=critical")[0] is not None, "the battery reached CRITICAL")
    # box art: decode after the 120 ms rest, prefetch, a move every 2 s
    s = Script().tap(2, "A")
    for i in range(6):
        s.tap(40 + 50 * i, "DOWN")
    s.quit(500)
    cmp("timing-art", "art", s, [("art decodes", r"^host: art (decode|none) "),
                                 ("screens", r"^screen=")])


def t_repeat(args):
    """Auto-repeat out of IDLE: press, 300 ms, then 15 Hz, every frame ACTIVE, as in the 60 Hz loop."""
    s = Script().tap(2, "A")                  # gba list (nav: 40 games)
    s.pad(200, "DOWN").pad(290, "none")       # held 1.5 s, starting in IDLE
    s.quit(400)
    r = Run(args, "idle-repeat", "nav", s)
    r.sane("idle-repeat")

    def events(x):
        return [e.frame for e, m in x.find(r"^screen=games sys=gba sel=(\d+) ") if 200 <= e.frame < 290]
    ev = events(r)
    # the 60 Hz loop with the press on the frame the idle loop saw it
    s = Script().tap(2, "A").pad(ev[0] if ev else 200, "DOWN").pad(290, "none").quit(400)
    ref = Run(args, "idle-repeat-ref", "nav", s, env={"FROG_LAUNCHER_FIXED60": "1"})
    ref.sane("idle-repeat-ref")
    evr = events(ref)
    R.ok(r.first(r"^host: pace idle")[0] is not None and r.first(r"^host: pace idle")[0].frame < 200,
         "IDLE before the press")
    d = ev[0] if ev else None
    held = [fr for fr in sorted(r.ft) if d is not None and d <= fr < 290]
    R.ok(d is not None and held == list(range(d, 290)), "every frame from the press to the release ACTIVE")
    exp, dl = [d], r.ft[d] + 300000 if d is not None else 0
    for fr in range(d + 1 if d is not None else 0, 290):
        if fr in r.ft and r.ft[fr] >= dl:
            exp.append(fr)
            dl += 66667
            if dl <= r.ft[fr]:
                dl = r.ft[fr] + 66667
    R.ok(ev == exp and len(ev) >= 15, "press at frame %s, first repeat 300 ms later, then 15 Hz: %s" % (d, ev))
    R.ok(ev and ev == evr, "same repeat frames as the 60 Hz loop with the press on frame %s (%s vs %s)"
         % (d, ev, evr))


# ---------------------------------------------------------------- identification

def ident_data():
    """mkfixtures' made-up ROMs and DAT (the ident tree)"""
    sys.path.insert(0, HERE)
    import mkfixtures
    roms, dat = mkfixtures.ident_roms()
    return {f: data for _s, _d, f, data in roms}, dat, mkfixtures


def idents(r, sysid):
    """{key: (crc, full, id, frame)} from the ident markers"""
    out = {}
    for e, m in r.find(r'^ident sys=%s key="([^"]*)" crc=([0-9a-f]{8}) full=([0-9a-f]{8}) id=(\w+)$' % sysid):
        out[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16), m.group(4), e.frame)
    return out


def items_when(r, sysid, when):
    """[(disp, file)] of the list logged at "open" or "identified" (last one)"""
    out, cur = None, None
    for e in r.ev:
        m = re.match(r"host: list sys=(\S+) n=\d+ truncated=\d+ (\w+)$", e.text)
        if m:
            cur = m.group(1) == sysid and m.group(2) == when
            if cur:
                out = []
            continue
        m = re.match(r'host: item \d+ disp="(.*)" path="(.*)"$', e.text)
        if m and cur:
            out.append((m.group(1), os.path.basename(m.group(2))))
    return out


def art_mid_colours(args, path):
    im = args.pil.open(path).convert("RGB")
    return {im.getpixel((172 + x, 26 + y)) for y in (60, 96, 130) for x in range(0, 144, 3)}


def t_ident(args):
    """ROM identification: file name, raw CRC (iNES, copier, SMD), zip CRC, GBC db from rom/gb, titles,
    disambiguation, sort, pack art on the first frame, user art first, background hashing, hints."""
    files, dat, mk = ident_data()
    crc = zlib.crc32
    s = Script()
    s.tap(2, "DOWN")                  # rows gb nes snes genesis -> nes
    s.tap(4, "A")
    s.shot(4, "ident-open")
    land = s.taps(6, "DOWN", 4)       # -> 4: Super Mango Bros. (by file-name order)
    s.shot(land - 2, "ident-smb-first")
    s.shot(80, "ident-nes")
    s.press(82, "UP")                 # idle by now: a press, then taps
    s.taps(86, "UP", 2)               # -> Kitty (user art)
    s.shot(110, "ident-user-art")
    s.taps(112, "DOWN", 4)            # -> Tetrap (Europe): no art anywhere
    s.shot(150, "ident-noart")
    s.tap(152, "B")
    s.tap(154, "DOWN")
    s.tap(156, "A")                   # snes
    s.shot(200, "ident-snes")
    s.tap(202, "B")
    s.tap(204, "DOWN")
    s.tap(206, "A")                   # genesis (titles, no pack)
    s.shot(250, "ident-genesis")
    s.tap(252, "B")
    s.taps(256, "UP", 3)
    s.tap(262, "A")                   # gb: GBC database and pack too
    s.shot(300, "ident-gb")
    s.quit(302)
    r = Run(args, "ident", "ident", s)
    r.sane("ident")
    e, m = r.first(r"^ident open sys=nes db=(\S+) pak=(\S+) cache=(\d+)$")
    R.ok(m is not None and m.groups() == ("1,0", "1,0", "0"), "nes: database and pack open, no cache yet (%s)"
         % ((m.groups() if m else None),))
    at_open = items_when(r, "nes", "open")
    R.ok(at_open == [("big", "big.nes"), ("kitty", "kitty.nes"),
                     ("meteors", "meteors.zip"), ("my homebrew game", "my_homebrew_game.nes"),
                     ("Super Mango Bros.", "Super Mango Bros. (World).nes"), ("t1", "t1.nes"),
                     ("t2", "t2.nes"), ("zebra", "zebra.zip")],
         "at open: the No-Intro-named file already titled (no I/O), the rest file-name titles, sorted: %s"
         % at_open)
    ids = idents(r, "nes")
    R.ok("Super Mango Bros. (World)" not in ids, "the No-Intro-named file is never read")
    k = files["kitty.nes"]
    R.ok(ids.get("kitty", (0,))[:3] == (crc(k[16:]), crc(k), "known"),
         "iNES ROM: CRC without the 16-byte header -> known (%s)" % (ids.get("kitty"),))
    z = zipfile.ZipFile(io.BytesIO(files["zebra.zip"])).read("zebra.nes")
    R.ok(ids.get("zebra", (0,))[:3] == (crc(z[16:]), crc(z), "known"),
         "zipped headered NES ROM: CD CRC misses, extracted and hashed without the header -> known (%s)"
         % (ids.get("zebra"),))
    mz = zipfile.ZipFile(io.BytesIO(files["meteors.zip"])).read("Meteors (USA).nes")
    R.ok(ids.get("meteors", (0,))[:3] == (crc(mz), crc(mz), "known"),
         "zip: central-directory CRC (the DAT's headered entry) -> known without extracting (%s)"
         % (ids.get("meteors"),))
    R.ok(ids.get("my_homebrew_game", (0, 0, ""))[2] == "unknown", "unknown ROM -> unknown")
    big = ids.get("big")
    R.ok(big is not None and big[2] == "unknown" and big[3] - 4 >= (len(files["big.nes"]) // (256 * 1024)),
         "2 MiB ROM hashed in the background over %s frames (>= size / 256 KiB per frame: never blocks)"
         % (big[3] - 4 if big else None))
    gaps = [r.ft[f + 1] - r.ft[f] for f in range(4, big[3] if big else 4) if f + 1 in r.ft]
    R.ok(gaps and max(gaps) < 17000, "frames keep their 60 Hz pace while hashing (max gap %s us)"
         % (max(gaps) if gaps else None))
    final = items_when(r, "nes", "identified")
    R.ok(final == [("big", "big.nes"), ("Kitty's Adventure", "kitty.nes"), ("Meteors", "meteors.zip"),
                   ("my homebrew game", "my_homebrew_game.nes"), ("Super Mango Bros.", "Super Mango Bros. (World).nes"),
                   ("Tetrap (Europe)", "t2.nes"), ("Tetrap (USA)", "t1.nes"),
                   ("The Legend of Zebra", "zebra.zip")],
         "identified: No-Intro titles without tags, the region kept only for the two Tetrap, unknown "
         "ROMs by file name ('_' -> ' '), sorted by title: %s" % final)
    e, m = r.first(r"^titles sorted sys=nes n=8$")
    R.ok(e is not None, "list sorted again once identified")
    # no flash while identification is pending: big.nes (row 0 at open) is
    # hashed over many frames; its panel shows the system icon, never its name
    e, m = r.first(games_marker("nes", 0, "big"))
    R.ok(e is not None and e.frame <= 5 and " art=pending" in e.text,
         "row 0 at open is still being identified: art=pending (%s)" % (e.text if e else None))
    if args.pil:
        im = args.pil.open(os.path.join(r.shots, "ident-open.png")).convert("RGB")
        panel = [im.getpixel((172 + x, 26 + y)) for y in range(4, 188) for x in range(4, 140)]
        R.ok(C_TEXT not in panel and len(set(panel) - {C_PANEL, C_DIM, C_BG}) >= 2,
             "pending identification: the art panel holds the system icon placeholder, no name text "
             "the art would replace (colours %d, text %s)" % (len(set(panel)), C_TEXT in panel))
    # gb: the selected dx.gb (row 0 by file name) moves to row 2 by title
    e, m = r.first(r"^titles sorted sys=gb n=3$")
    after = r.first(r"^screen=games sys=gb sel=(\d+) key=\"([^\"]*)\"", e.frame - 1 if e else 10 ** 6)[1]
    R.ok(after is not None and after.group(1) == "2" and after.group(2) == "dx",
         "the cursor stays on its game through the re-sort (%s)" % (after.group(0) if after else None))
    # first frame: the pack art of an entry identified by name
    e, m = r.first(games_marker("nes", 4, "Super Mango Bros. (World)"))
    R.ok(e is not None and e.frame == land - 2 and " art=loaded" in e.text,
         "moving onto a game with pack art: art=loaded in that same frame (%s at %s)"
         % (e.text if e else None, e.frame if e else None))
    R.ok(not r.find(r'key="Super Mango Bros\. \(World\)" art=pending'), "never art=pending for it")
    pk = r.first(r"^host: art pack idx=4 sel=4 img=\d+ r=0 frame=(\d+)$")[1]
    pk = pk or r.first(r"^host: art pack idx=4 sel=\d+ img=\d+ r=0 frame=(\d+)$")[1]
    R.ok(pk is not None and int(pk.group(1)) <= land - 2, "decoded from the pack in that frame, or ahead of it")
    if args.pil:
        R.ok(len(art_mid_colours(args, os.path.join(r.shots, "ident-smb-first.png")) - {C_BG, C_PANEL, C_DIM}) >= 3,
             "the first presented frame on it shows the pack picture")
    # user art beats the pack
    e, m = r.last(r"^screen=games sys=nes sel=(\d+) key=\"kitty\" art=(\w+)", 110)
    R.ok(m is not None and m.group(2) == "loaded", "Kitty: art loaded (%s)" % (e.text if e else None))
    R.ok(r.first(r"^host: art decode idx=\d+ sel=\d+ r=0 .*path=.*/rom/NES/art/kitty\.png$")[0] is not None and
         not [e for e, m in r.find(r"^host: art pack idx=1 ") if e.frame < 152],
         "Kitty's art is the user's file, never the pack's")
    e, m = r.last(r"^screen=games sys=nes sel=5 key=\"t2\" art=(\w+)", 150)
    R.ok(m is not None and m.group(1) == "missing", "Tetrap (Europe): no art -> art=missing (name panel)")
    # snes, genesis, gb
    sids = idents(r, "snes")
    R.ok(sids.get("sm", (0,))[:3] == (crc(files["sm.smc"][512:]), crc(files["sm.smc"]), "known"),
         "SNES with a 512-byte copier header: CRC without it -> known (%s)" % (sids.get("sm"),))
    R.ok(sids.get("fzero", (0, 0, ""))[2] == "known", "plain SNES ROM -> known")
    R.ok(items_when(r, "snes", "identified") == [("F-Zero", "fzero.sfc"), ("Super Meteors", "sm.smc")],
         "snes titles %s" % items_when(r, "snes", "identified"))
    e, m = r.last(r'^screen=games sys=snes sel=0 key="fzero" art=(\w+)', 200)
    R.ok(m is not None and m.group(1) == "loaded" and
         r.first(r"^host: art pack idx=\d+ sel=0 img=\d+ r=0 frame=\d+$", 152)[0] is not None,
         "F-Zero: pack image found by the ROM's CRC (its pack has no name key for it) (%s)"
         % (e.text if e else None))
    gids = idents(r, "genesis")
    sunny = dat["genesis"][0][3]
    R.ok(gids.get("sunny", (0,))[0] == sunny and gids["sunny"][2] == "known",
         "SMD-interleaved Genesis ROM: CRC of the de-interleaved data -> known (%s)" % (gids.get("sunny"),))
    R.ok(items_when(r, "genesis", "identified") == [("Sunny The Squirrel (smd)", "sunny.smd"),
                                                    ("Sunny The Squirrel (zip)", "sunny.zip"),
                                                    ("Sunny The Squirrel 2 (sunny2 copy.bin)", "sunny2 copy.bin"),
                                                    ("Sunny The Squirrel 2 (sunny2.bin)", "sunny2.bin")],
         "genesis titles: one dump twice gets the file type on both entries (smd/zip), two copies "
         "of one type the file name on both: %s" % items_when(r, "genesis", "identified"))
    e, m = r.first(r"^ident open sys=genesis db=(\S+) pak=(\S+) ")
    R.ok(m is not None and m.groups() == ("1,0", "0,0"), "genesis: database, no art pack")
    R.ok(r.last(r"^screen=games sys=genesis sel=0 [^\n]*art=missing", 250)[0] is not None,
         "no pack: art=missing, the name panel")
    e, m = r.first(r"^ident open sys=gb db=(\S+) pak=(\S+) ")
    R.ok(m is not None and m.groups() == ("1,1", "1,1"), "gb: the Game Boy and Game Boy Color databases and packs")
    gb = items_when(r, "gb", "identified")
    R.ok(gb == [("Puzzle Bobble", "Puzzle_Bobble.gb"), ("Tetrap", "Tetrap (World) (Rev 1).gb"),
                ("The Legend of Zebra - Lynx's Awakening DX", "dx.gb")],
         "gb titles (a GBC game in rom/gb found in the GBC database) %s" % gb)
    # cache written when the NES list was left
    e, m = r.first(r"^idcache write end sys=nes n=(\d+) r=(-?\d+)$")
    R.ok(m is not None and m.groups() == ("7", "0"), "nes identity cache written: 7 hashed ROMs (%s)"
         % ((m.groups() if m else None),))
    ent = read_idcache(os.path.join(r.work, "system/cache/nes.ids"))
    want = {mk.artpack.name_hash(os.path.join(SD, "rom/NES", f)) for f in
            ["kitty.nes", "zebra.zip", "meteors.zip", "t1.nes", "t2.nes", "my_homebrew_game.nes", "big.nes"]}
    R.ok(ent is not None and set(ent) == want and
         ent[mk.artpack.name_hash(os.path.join(SD, "rom/NES/kitty.nes"))][2] == crc(k[16:]),
         "cache file: one entry per hashed ROM, keyed by the path hash, with its CRC")
    if args.pil:
        im = args.pil.open(os.path.join(r.shots, "ident-nes.png")).convert("RGB")
        dims = [x for x in range(0, 320) for y in range(222, 238) if im.getpixel((x, y)) == C_DIM]
        R.ok(dims and min(dims) < 30 and max(dims) > 90 and max(dims) < 200 and
             all(im.getpixel((x, y)) in (C_HEADER, C_DIM) for y in range(220, 240) for x in range(0, 320, 2)),
             "game list footer: two hints (A Play, B Back) from the left (x %s..%s)"
             % (min(dims) if dims else None, max(dims) if dims else None))
    for n in ["ident-open", "ident-smb-first", "ident-nes", "ident-user-art", "ident-noart", "ident-snes",
              "ident-genesis", "ident-gb"]:
        p = os.path.join(r.shots, n + ".png")
        if R.ok(os.path.exists(p), "shot %s" % n):
            args.copy_shot(p, n)


def guesses(r):
    """{file key: right|corrected|kept} from the ident guess markers"""
    return {m.group(1): m.group(2) for _e, m in r.find(r'^ident guess sys=nes key="([^"]*)" (\w+)$')}


def t_loose(args):
    """The loose match: files not named like No-Intro's have title and picture at once; the ROM's hash
    corrects a wrong guess, decides between games of one name, and changes nothing when the guess was right."""
    _files, _dat, mk = ident_data()
    crc = zlib.crc32

    def art_of(r, sel, key, upto=None):
        e, m = r.last(r'^screen=games sys=nes sel=%s key="%s" art=(\w+)' % (sel, re.escape(key)), upto)
        return m.group(1) if m else None
    # the title and picture of a guess, in the frame after the list opened: nothing was decoded ahead
    s = Script()
    s.pad(2, "A").pad(3, "DOWN").pad(4, "none")
    s.shot(3, "mk2")
    s.quit(120)
    r = Run(args, "loose", "loose", s)
    r.sane("loose")
    at_open = items_when(r, "nes", "open")
    R.ok(at_open == [("big", "big.nes"), ("Mortal Kombat II", "MORTAL_KOMBAT_2 [!].nes"),
                     ("The Guess", "012 guess (U).nes"), ("Twin", "Twin.nes"),
                     ("Zebra - Lynx to the Past", "Zebra- Lynx to the Past [T+Fre].nes"),
                     ("zz alpha", "zz_alpha.nes")],
         "at open, before any ROM is read: the titles of the guessed games: %s" % at_open)
    e, m = r.first(r"^ident names sys=nes n=6 guessed=(\d+)$")
    R.ok(m is not None and m.group(1) == "3", "three guesses: %s" % (e.text if e else None))
    e, m = r.first(games_marker("nes", 1, "MORTAL_KOMBAT_2 [!]"))
    R.ok(e is not None and e.frame == 3 and " art=loaded" in e.text,
         "its picture in the frame it is highlighted (%s at frame %s)" % (e.text if e else None, e.frame if e else None))
    e2, _m = r.first(r'^ident sys=nes key="MORTAL_KOMBAT_2')
    R.ok(e2 is not None and e2.frame > 4, "its ROM is hashed later (frame %s)" % (e2.frame if e2 else None))
    if args.pil:
        R.ok(len(art_mid_colours(args, os.path.join(r.shots, "mk2.png")) - {C_BG, C_PANEL, C_DIM}) >= 3,
             "that frame on the screen shows a picture")
    R.ok(guesses(r) == {"MORTAL_KOMBAT_2 [!]": "right", "012 guess (U)": "corrected",
                        "Zebra- Lynx to the Past [T+Fre]": "kept"},
         "the hash confirms, corrects, or (a ROM no database has) keeps a guess; Twin was none: %s" % guesses(r))
    ids = idents(r, "nes")
    R.ok(all(ids.get(f[:-4], (0,))[0] == crc(mk.loose_rom(f)) for f in mk.LOOSE_FILES),
         "every ROM's CRC is its own")
    R.ok(ids["Twin"][3] < ids["MORTAL_KOMBAT_2 [!]"][3] or ids["MORTAL_KOMBAT_2 [!]"][3] <= ids["big"][3] + 1,
         "the cursor's game, then the ones without a guess (%s)" % {k: v[3] for k, v in ids.items()})
    # a wrong guess under the cursor: the picture is replaced, never by the placeholder
    s = Script()
    s.tap(2, "A")
    s.taps(4, "DOWN", 2)
    s.shot(6, "guessed")
    s.shot(119, "corrected")
    s.quit(120)
    r = Run(args, "loose-wrong", "loose", s)
    r.sane("loose-wrong")
    if args.pil:
        a, b = (args.pil.open(os.path.join(r.shots, n + ".png")).convert("RGB").crop((172, 26, 316, 218))
                for n in ("guessed", "corrected"))
        R.ok(a.tobytes() != b.tobytes() and
             len(art_mid_colours(args, os.path.join(r.shots, "corrected.png")) - {C_BG, C_PANEL, C_DIM}) >= 3,
             "the guessed release's picture, then the right one's")
    R.ok(not r.find(r'^screen=games .*key="012 guess \(U\)" art=(pending|missing)'), "no placeholder in between")
    # two games with one name: wait for the hash
    s = Script()
    s.tap(2, "A")
    s.taps(10, "DOWN", 3)             # the big ROM is being hashed by then
    s.quit(120)
    r = Run(args, "loose-twin", "loose", s)
    r.sane("loose-twin")
    e, _m = r.first(games_marker("nes", 3, "Twin"))
    ids = idents(r, "nes")
    R.ok(e is not None and " art=pending" in e.text and art_of(r, r"\d+", "Twin") == "loaded",
         "Twin: the placeholder until the ROM is read, then the picture")
    R.ok(ids["Twin"][3] <= 16 and ids["Twin"][3] < ids["big"][3],
         "the cursor's game without a guess goes before the big ROM being hashed (frames %s, %s)"
         % (ids["Twin"][3], ids["big"][3]))
    # the hash agrees: nothing is drawn or decoded again
    s = Script()
    s.tap(2, "A")
    s.stat(3, "guess")
    s.stat(100, "hashed")
    s.quit(101)
    r = Run(args, "loose-same", "looseone", s)
    r.sane("loose-same")
    a, b = r.stat("guess"), r.stat("hashed")
    R.ok(guesses(r) == {"MORTAL_KOMBAT_2 [!]": "right"} and
         all(a.get(k) == b.get(k) and a.get(k) for k in ("presents", "decodes")),
         "guess and hash agree: no present and no decode after the first frame (%s, %s)"
         % ([a.get(k) for k in ("presents", "decodes")], [b.get(k) for k in ("presents", "decodes")]))
    # left while the big ROM is being hashed, opened again with another order (zz_alpha is Aardvark now)
    s = Script()
    s.tap(2, "A")
    s.tap(4, "UP")
    s.tap(8, "B")
    s.tap(10, "A")
    s.quit(120)
    r = Run(args, "loose-reopen", "loose", s)
    r.sane("loose-reopen")
    last = items_when(r, "nes", "open")
    big = [(e.frame, m.group(1)) for e, m in r.find(r'^ident sys=nes key="big" crc=(\w+)')]
    R.ok(last[0] == ("Aardvark", "zz_alpha.nes") and len(big) == 1 and big[0][0] > 10 and
         int(big[0][1], 16) == crc(mk.loose_rom("big.nes")),
         "a hash begun before the list was read again stays with its ROM (%s, %s)" % (last[:2], big))
    R.ok(all(v[0] == crc(mk.loose_rom(f + ".nes")) for f, v in idents(r, "nes").items()), "so do all others")
    # it goes on while the system screen is shown, and the second visit reads no ROM
    s = Script()
    s.tap(2, "A")
    s.tap(4, "B")
    s.shot(6, "systems")
    s.shot(99, "systems-later")
    s.press(100, "A")
    s.quit(200)
    r = Run(args, "loose-systems", "loose", s)
    r.sane("loose-systems")
    ids = [e.frame for e, _m in r.find(r"^ident sys=nes key=")]
    e, _m = r.last(r"^idcache write end sys=nes n=6 r=0$", 99)
    R.ok(len(ids) == 6 and max(ids) < 99 and e is not None,
         "the system screen goes on with the hashing and writes the cache (frames %s)" % ids)
    if args.pil:
        R.ok(open(os.path.join(r.shots, "systems.png"), "rb").read() ==
             open(os.path.join(r.shots, "systems-later.png"), "rb").read(), "without a change of that screen")
    R.ok([d for d, _f in items_when(r, "nes", "open")] == ["Aardvark", "big", "Mortal Kombat II", "The Guess",
                                                           "Twin", "Zebra - Lynx to the Past"],
         "the second visit has every title at once")
    # a button held: no ROM is read
    s = Script()
    s.tap(2, "A")
    s.pad(4, "DOWN").pad(150, "none")
    s.quit(250)
    r = Run(args, "loose-held", "loose", s)
    r.sane("loose-held")
    ids = [e.frame for e, _m in r.find(r"^ident sys=nes key=")]
    R.ok(len(ids) == 6 and not [f for f in ids if 4 <= f < 150], "nothing hashed while a button is held (%s)" % ids)
    # a database without the loose match (an older card)
    s = Script()
    s.tap(2, "A")
    s.quit(120)
    r = Run(args, "loose-old", "looseold", s)
    r.sane("loose-old")
    R.ok(r.first(r"^ident names sys=nes n=6 guessed=0$")[0] is not None and
         sorted(f for d, f in items_when(r, "nes", "identified") if d in ("Mortal Kombat II", "The Guess", "Twin",
                                                                          "Aardvark")) ==
         ["012 guess (U).nes", "MORTAL_KOMBAT_2 [!].nes", "Twin.nes", "zz_alpha.nes"],
         "an older database: every title from the hash as before (%s)" % items_when(r, "nes", "identified"))


def t_code(args):
    """The code in a Game Boy Advance header: title and picture before the list is drawn where the file name
    says nothing; the ROM's hash corrects it, and drops it for a changed game."""
    s = Script()
    s.tap(2, "A")
    s.quit(120)
    r = Run(args, "code", "code", s)
    r.sane("code")
    at_open = dict((f, d) for d, f in items_when(r, "gba", "open"))
    R.ok(at_open == {"one.gba": "Alpha Racer", "two.gba": "Beta Quest", "three.gba": "three",
                     "four.gba": "Gamma Golf (four.gba)", "Gamma Golf.gba": "Gamma Golf (Gamma Golf.gba)"},
         "at open: the titles of the codes; a file name that names a game goes first: %s" % at_open)
    e, _m = r.first(games_marker("gba", 0, "one"))
    R.ok(e is not None and e.frame <= 3 and " art=loaded" in e.text,
         "the picture in the list's first frame (%s)" % (e.text if e else None))
    g = {m.group(1): m.group(2) for _e, m in r.find(r'^ident guess sys=gba key="([^"]*)" (\w+)$')}
    R.ok(g == {"one": "right", "two": "dropped", "four": "corrected", "Gamma Golf": "kept"},
         "the hash confirms, corrects, and drops the code's game when no database has the ROM: %s" % g)
    end = dict((f, d) for d, f in items_when(r, "gba", "identified"))
    R.ok(end.get("two.gba") == "two" and end.get("three.gba", "").startswith("Gamma Golf") and end.get("four.gba") == "Beta Quest",
         "a changed game has its file's name in the end (%s)" % end)
    # its picture goes too
    s = Script()
    s.tap(2, "A")
    s.tap(60, "UP")
    s.quit(120)
    r = Run(args, "code-changed", "code", s)
    r.sane("code-changed")
    e, m = r.last(r'^screen=games sys=gba sel=\d+ key="two" art=(\w+)')
    R.ok(m is not None and m.group(1) == "missing", "and no picture (%s)" % (e.text if e else None))
    # more games than are looked up while the list opens
    s = Script()
    s.tap(2, "A")
    s.shot(20, "many")
    s.quit(200)
    r = Run(args, "code-many", "codemany", s)
    r.sane("code-many")
    at_open = [d for d, _f in items_when(r, "gba", "open")]
    n = sum(d.startswith("Delta") for d in at_open)
    R.ok(len(at_open) == 40 and n == 32, "32 of 40 before the list is drawn (%d)" % n)
    end = [d for d, _f in items_when(r, "gba", "identified")]
    R.ok(end == ["Delta %02d" % i for i in range(40)], "the others behind it")


def read_idcache(path):
    """{key: (size, mtime, crc, full, flags)} from the newest valid half of an A/B cache file"""
    try:
        d = open(path, "rb").read()
    except OSError:
        return None
    best = None
    cap = struct.unpack_from("<I", d, 56)[0] if len(d) >= 60 else 0
    half = (512 + cap + 4095) // 4096 * 4096
    for off in (0, half):
        h = d[off:off + 512]
        if len(h) < 512 or h[:8] != b"FROGAB01" or zlib.crc32(h[:508]) != struct.unpack_from("<I", h, 508)[0]:
            continue
        seq, plen, pcrc = struct.unpack_from("<QII", h, 40)
        pl = d[off + 512:off + 512 + plen]
        if zlib.crc32(pl) != pcrc:
            continue
        if best is None or seq > best[0]:
            best = (seq, pl)
    if best is None:
        return None
    pl = best[1]
    if pl[:4] != b"FID1":
        return None
    n = struct.unpack_from("<I", pl, 4)[0]
    out = {}
    for i in range(n):
        lo, hi, size, mt, c, f, fl = struct.unpack_from("<IIIIIII", pl, 8 + 28 * i)
        out[lo | hi << 32] = (size, mt, c, f, fl)
    return out


def t_idcache(args):
    """Identity cache: reused across runs (no re-read), invalidated by size or mtime, a damaged cache is
    rebuilt, no art pack / no database still works."""
    files, dat, mk = ident_data()
    work = os.path.join(FX, "work", "%s-idcache" % args.mode)

    def visit(name, fresh=True, batt=None):
        s = Script()
        if batt:
            s.batt(0, batt)
        s.tap(2, "DOWN")
        s.tap(4, "A")
        s.tap(70, "B")
        s.quit(74)
        return Run(args, name, "ident", s, work=work, fresh=fresh)
    r1 = visit("idcache-1")
    r1.sane("idcache-1")
    R.ok(len(idents(r1, "nes")) == 7 and r1.first(r"^idcache write end sys=nes n=7 r=0$")[0] is not None,
         "run 1: 7 ROMs hashed, cache written")
    R.ok(r1.first(r"^titles verify .*/system/titles/nes\.db$")[0] is not None and
         r1.first(r"^art pack verify .*/system/art/nes\.pak$")[0] is not None,
         "run 1: the database and the pack are CRC-checked whole (no stamp saved yet)")
    t1 = os.path.join(work, "rom/NES/t1.nes")
    hb = os.path.join(work, "rom/NES/my_homebrew_game.nes")
    st1, sthb = os.stat(t1), os.stat(hb)
    with open(t1, "r+b") as f:        # same size, new content, new mtime
        f.seek(100)
        f.write(b"changed!")
    os.utime(t1, (st1.st_atime, st1.st_mtime + 100))
    with open(hb, "ab") as f:         # new size, same mtime
        f.write(bytes(1024))
    os.utime(hb, (sthb.st_atime, sthb.st_mtime))
    r2 = visit("idcache-2", fresh=False)
    r2.sane("idcache-2")
    R.ok(r2.first(r"^idcache load sys=nes n=7$")[0] is not None, "run 2: cache loaded (7 entries)")
    R.ok(not r2.find(r"^(titles|art pack) verify "),
         "run 2: database and pack unchanged since their check (stamps in the cache): not read whole again")
    at_open = dict((f, d) for d, f in items_when(r2, "nes", "open"))
    R.ok(at_open.get("kitty.nes") == "Kitty's Adventure" and at_open.get("zebra.zip") == "The Legend of Zebra",
         "run 2: cached games titled in the first frame (%s)" % at_open)
    ids2 = idents(r2, "nes")
    R.ok(sorted(ids2) == ["my_homebrew_game", "t1"],
         "run 2: only the ROM with a new mtime and the one with a new size are read again (%s)" % sorted(ids2))
    R.ok(ids2.get("t1", (0, 0, ""))[2] == "unknown", "the changed t1.nes is no longer Tetrap (USA)")
    fin = dict((f, d) for d, f in items_when(r2, "nes", "identified") or [])
    R.ok(fin.get("t1.nes") == "t1" and fin.get("t2.nes") == "Tetrap",
         "titles follow: t1 by file name, the remaining Tetrap without a region tag (%s)" % fin)
    cp = os.path.join(work, "system/cache/nes.ids")
    # a changed database (new mtime) is checked whole again, once; a damaged
    # one is refused (file-name titles), and checked again once repaired
    dbp = os.path.join(work, "system/titles/nes.db")
    good, st = open(dbp, "rb").read(), os.stat(dbp)
    os.utime(dbp, (st.st_atime, st.st_mtime + 100))
    rv = visit("idcache-dbtouch", fresh=False)
    rv.sane("idcache-dbtouch")
    R.ok(rv.first(r"^titles verify .*/nes\.db$")[0] is not None and not rv.find(r"^art pack verify ") and
         rv.first(r"^idcache write end sys=nes n=7 r=0$")[0] is not None and not idents(rv, "nes"),
         "database with a new mtime: checked whole once, the new stamp written with the cache, nothing re-hashed")
    rv2 = visit("idcache-dbtouch2", fresh=False)
    R.ok(not rv2.find(r"^(titles|art pack) verify ") and not rv2.find(r"^idcache write begin"),
         "and not on the next run (no cache write either)")
    bad = bytearray(good)
    bad[-3] ^= 0x20                   # one bit in the name strings
    open(dbp, "wb").write(bytes(bad))
    os.utime(dbp, (st.st_atime, st.st_mtime + 200))
    rb = visit("idcache-dbbad", fresh=False)
    fin_b = dict((f, d) for d, f in items_when(rb, "nes", "open") or [])
    ebadmsg = 77 if args.mode == "mips" else 74   # EBADMSG: MIPS Linux numbers it 77
    R.ok(rb.first(r"^titles .*/nes\.db err=-%d$" % ebadmsg)[0] is not None and fin_b.get("kitty.nes") == "kitty",
         "a damaged database (one bit, new mtime) is refused: file-name titles (%s)" % fin_b.get("kitty.nes"))
    open(dbp, "wb").write(good)
    os.utime(dbp, (st.st_atime, st.st_mtime))
    rg = visit("idcache-dbgood", fresh=False)
    fin_g = dict((f, d) for d, f in items_when(rg, "nes", "open") or [])
    R.ok(rg.first(r"^titles verify .*/nes\.db$")[0] is not None and
         fin_g.get("kitty.nes") == "Kitty's Adventure",
         "repaired: checked again, titles back (%s)" % fin_g.get("kitty.nes"))
    # CUTOFF battery: identification goes on, the cache is not written
    before = open(cp, "rb").read()
    with open(os.path.join(work, "rom/NES/new.nes"), "wb") as f:
        f.write(bytes(4096))
    rc = visit("idcache-cutoff", fresh=False, batt=165)
    rc.sane("idcache-cutoff")
    R.ok("new" in idents(rc, "nes") and rc.first(r"^idcache skipped \(battery cutoff\)$")[0] is not None and
         not rc.find(r"^idcache write begin") and open(cp, "rb").read() == before,
         "CUTOFF battery: the new ROM is identified, the cache write is skipped, the file unchanged")
    os.unlink(os.path.join(work, "rom/NES/new.nes"))
    # damaged cache: both halves overwritten
    n = os.path.getsize(cp)
    with open(cp, "wb") as f:
        f.write(b"\xa5" * n)
    os.unlink(os.path.join(work, "system/art/nes.pak"))
    r3 = visit("idcache-3", fresh=False)
    r3.sane("idcache-3")
    R.ok(r3.first(r"^idcache read sys=nes err=-\d+ \(rebuilt\)$")[0] is not None and
         len(idents(r3, "nes")) == 7 and r3.first(r"^idcache write end sys=nes n=7 r=0$")[0] is not None,
         "run 3: damaged cache reported, every ROM hashed again, cache rewritten")
    R.ok(r3.first(r"^ident open sys=nes db=1,0 pak=0,0 ")[0] is not None, "run 3: no art pack, titles still")
    fin3 = dict((f, d) for d, f in items_when(r3, "nes", "identified") or [])
    R.ok(fin3.get("kitty.nes") == "Kitty's Adventure", "run 3 titles %s" % fin3)
    R.ok(read_idcache(cp) is not None and len(read_idcache(cp)) == 7, "the rewritten cache reads back")
    # no database at all: plain file-name titles, nothing hashed
    shutil.rmtree(os.path.join(work, "system/titles"))
    r4 = visit("idcache-4", fresh=False)
    r4.sane("idcache-4")
    R.ok(not idents(r4, "nes") and r4.first(r"^ident open sys=nes db=0,0 pak=0,0 cache=0$")[0] is not None,
         "run 4: no database and no pack: nothing read, no cache used")
    R.ok([d for d, f in items_when(r4, "nes", "open")][:3] == ["big", "kitty", "meteors"],
         "run 4: file-name titles")


def t_idwrite(args):
    """The identity cache is written by a child: while it waits for the card every button works, no ROM is
    read, and a player starts only when it is done."""
    # a write of 3 s = 180 frames; it begins some frames later or earlier, as fast as this computer reads
    busy, took = {"FROG_LAUNCHER_WRITE_US": "3000000"}, range(180, 185)
    begin, end = r"^idcache write begin sys=%s n=(\d+)$", r"^idcache write end sys=%s n=(\d+) r=(-?\d+)$"

    def one(r, pattern, sysid):
        e = [x for x, _m in r.find(pattern % sysid)]
        return e[0].frame if len(e) == 1 else None

    # rows gb nes snes genesis; the list of nes has 7 ROMs to identify
    s = Script()
    s.tap(2, "DOWN")
    s.tap(4, "A")
    s.quit(400)
    r = Run(args, "idwrite-ref", "ident", s, env=busy)
    r.sane("idwrite-ref")
    f0, f1 = one(r, begin, "nes"), one(r, end, "nes")
    if not R.ok(f0 is not None and f1 is not None and f1 - f0 in took,
                "the loop goes on while the child writes for 3 s (frames %s to %s)" % (f0, f1)):
        return
    f0 += 30                                           # in the other runs it has begun by then
    # taps all through the write: down the list, back, into another list
    s = Script()
    s.tap(2, "DOWN")
    s.tap(4, "A")
    downs = [f0 + 5 + 10 * i for i in range(5)]
    s.press(downs[0], "DOWN")
    for f in downs[1:]:
        s.tap(f, "DOWN")
    s.tap(f0 + 60, "B")
    s.tap(f0 + 70, "DOWN")
    s.tap(f0 + 80, "A")
    s.quit(f0 + 500)
    r = Run(args, "idwrite-press", "ident", s, env=busy)
    r.sane("idwrite-press")
    b, f1 = one(r, begin, "nes"), one(r, end, "nes")
    if not R.ok(b is not None and f1 is not None and b < f0 and f1 - b in took and f0 + 83 < f1,
                "all of it falls into the write (frames %s to %s)" % (b, f1)):
        return
    at = [r.screen_at(f + 3) for f in downs]
    want = [int(re.search(r"sel=(\d+)", r.screen_at(downs[0] - 1)).group(1)) + 1 + i for i in range(5)]
    R.ok([int(re.search(r"sel=(\d+)", x).group(1)) for x in at] == want, "five times Down moves five rows (%s)" % at)
    R.ok(r.screen_at(f0 + 63) == "screen=systems sel=nes" and r.screen_at(f0 + 73) == "screen=systems sel=snes" and
         r.screen_at(f0 + 83).startswith("screen=games sys=snes "),
         "B, Down, A leave the list and open the next one before the write is done")
    seq = [m.group(0) for _e, m in r.find(r"^(ident sys=snes|idcache write \w+ sys=\w+)")]
    R.ok(seq == ["idcache write begin sys=nes", "idcache write end sys=nes", "ident sys=snes", "ident sys=snes",
                 "idcache write begin sys=snes", "idcache write end sys=snes"],
         "no ROM is read before the write is done; then the next list's cache is written (%s)" % seq)
    for x, n in (("nes", 7), ("snes", 2)):
        c = read_idcache(os.path.join(r.work, "system/cache/%s.ids" % x))
        R.ok(c is not None and len(c) == n, "%s.ids is whole and has %d entries" % (x, n))
    # away and back into the same list while its file is being written
    s = Script()
    s.tap(2, "DOWN")
    s.tap(4, "A")
    s.press(f0 + 5, "B")
    s.tap(f0 + 15, "UP")
    s.tap(f0 + 25, "A")
    s.tap(f0 + 35, "B")
    s.tap(f0 + 45, "DOWN")
    s.tap(f0 + 55, "A")
    s.quit(f0 + 500)
    r = Run(args, "idwrite-again", "ident", s, env=busy)
    r.sane("idwrite-again")
    seq = [m.group(0) for _e, m in r.find(r"^idcache (write|load|read) .*sys=nes.*")]
    R.ok(seq == ["idcache write begin sys=nes n=7", "idcache write end sys=nes n=7 r=0", "idcache load sys=nes n=7"] and
         len(r.find(r"^ident sys=nes key=")) == 7,
         "the list opened again waits for its file and reads no ROM twice (%s)" % seq)
    # a user's picture in the next list: looked up when the write is done, and then shown without a button
    with open(os.path.join(FX, "trees", "ident", "rom/NES/art/kitty.png"), "rb") as f:
        png = f.read()
    s = Script()
    s.tap(2, "DOWN")
    s.tap(4, "A")
    s.press(f0 + 5, "B")
    s.tap(f0 + 15, "DOWN")
    s.tap(f0 + 25, "A")
    s.quit(f0 + 400)
    r = Run(args, "idwrite-art", "ident", s, env=busy, files={"rom/SNES/art/fzero.png": png})
    r.sane("idwrite-art")
    f1 = one(r, end, "nes")
    art = [(e.frame, m.group(1)) for e, m in r.find(r'^screen=games sys=snes sel=0 key="fzero" art=(\w+)')]
    R.ok(f1 is not None and [a for _f, a in art[:2]] == ["pending", "loaded"] and
         all(a == "loaded" for _f, a in art[1:]) and art[0][0] <= f0 + 26 and f1 <= art[1][0] <= f1 + 3, "a picture in rom/<sys>/art waits for the write (%s, done %s)" % (art, f1))
    # a game started meanwhile
    s = Script()
    s.tap(2, "DOWN")
    s.tap(4, "A")
    s.press(f0 + 5, "A")
    s.quit(f0 + 300)
    r = Run(args, "idwrite-launch", "ident", s, env=busy)
    r.sane("idwrite-launch")
    seq = [e.text.split(" sys=")[0] for e in r.ev if re.match(r"(idcache write|launch sys=)", e.text)]
    R.ok(seq == ["idcache write begin", "idcache write end", "launch"] and len(r.runs) == 1,
         "the player starts when the write is done (%s)" % seq)
    # a write that fails is tried again
    cdir = os.path.join(FX, "work", "%s-idwrite-fail" % args.mode, "system", "cache")
    s = Script()
    s.tap(2, "DOWN")
    s.tap(4, "A")
    s.press(f0 + 200, "B")
    s.quit(f0 + 450)
    r = Run(args, "idwrite-fail", "ident", s, env=busy, files={"system/cache": b"a file, not a folder"})
    r.sane("idwrite-fail")
    rs = [int(m.group(2)) for _e, m in r.find(end % "nes")]
    R.ok(len(rs) == 2 and all(x < 0 for x in rs) and os.path.isfile(cdir),
         "a write that failed is reported and tried again when the list is left (%s)" % rs)


def t_openkeys(args):
    """Buttons while a list opens: none is lost, in their order, but the A that is only the first one again."""
    def sel(r, f):
        m = re.match(r"screen=games sys=(\w+) sel=(\d+)", r.screen_at(f) or "")
        return (m.group(1), int(m.group(2))) if m else r.screen_at(f)

    def one(name, looks, env=None, more=None, files=None):
        # rows gb nes snes genesis; nes has 7 games
        s = Script()
        s.tap(2, "DOWN")
        s.tap(4, "A")
        s.looks(4, 1, *looks)
        if more:
            more(s)
        s.quit(400)
        r = Run(args, "openkeys-" + name, "ident", s, env=env, files=files)
        r.sane("openkeys-" + name)
        R.ok(not r.find(r"^host: looks left over"), "%s: every press falls into the opening" % name)
        return r

    r = one("moves", ("DOWN", "DOWN", "UP", "DOWN", "DOWN"))
    e, m = r.first(r"^list open sys=nes ms=(\d+) longest_ms=(\d+) kept=(\d+)$")
    R.ok(e is not None and m.group(3) == "5", "five presses wait for the list (%s)" % (e.text if e else None))
    R.ok(sel(r, 30) == ("nes", 3), "Down, Down, Up, Down, Down: the fourth game (%s)" % (sel(r, 30),))
    r = one("order", ("DOWN",) * 4, more=lambda s: s.tap(6, "B"))
    R.ok(r.screen_at(60) == "screen=systems sel=nes", "a press after the opening waits for those in it (%s)" % r.screen_at(60))
    # 60 games more: a look for each file of the folder and one for each game of the list
    r = one("long", (), more=lambda s: s.add(4, "look 30 DOWN").add(4, "look 40 none").add(4, "look 90 DOWN").add(4, "look 100 none"),
            files={"rom/NES/more %02d.nes" % i: b"%d" % i for i in range(60)})
    R.ok(sel(r, 60) == ("nes", 2), "a long list: the pad is read all the time (%s)" % (sel(r, 60),))
    r = one("again", ("A", "A"))
    R.ok(sel(r, 60) == ("nes", 0) and not r.runs, "A again while the list opens starts no game (%s)" % (sel(r, 60),))
    r = one("start", ("DOWN", "A", "DOWN", "DOWN"))
    second_game = r.first(r'^host: item 1 .*path="(.*)"$')[1].group(1)
    R.ok([x["argv"][2] for x in r.runs] == ["--rom=" + second_game], "Down, A starts the second game, once")
    R.ok(sel(r, 380) == ("nes", 1), "what was pressed after it is forgotten when the game ends (%s)" % (sel(r, 380),))
    r = one("back", ("DOWN", "B", "DOWN", "A"))
    R.ok(sel(r, 60) == ("snes", 0) and not r.runs, "Down, B, Down, A: back and into the next list (%s)" % (sel(r, 60),))

    # another list is opened while the first write makes its folder: 1.5 s of 2 s
    slow = {"FROG_LAUNCHER_WRITE_US": "2000000", "FROG_LAUNCHER_FOLDER_US": "1500000"}

    def second(*looks):
        def more(s):
            s.tap(40, "B")
            s.tap(44, "DOWN")
            s.tap(48, "A")
            for n, b in looks:
                s.add(48, "look %d %s" % (n, b))
        return more

    r = one("folder", (), slow, second((20, "DOWN"), (24, "none"), (50, "B"), (54, "none"), (70, "UP"), (74, "none"),
                                       (90, "UP"), (94, "none")))
    b, _ = r.first(r"^idcache write begin sys=nes")
    o, _ = r.first(r"^ident open sys=snes")
    d, _ = r.first(r"^idcache write end sys=nes")
    R.ok(b and o and d and b.frame < 40 and r.ev.index(b) < r.ev.index(o) < r.ev.index(d),
         "the next list opens when the folder is there, before the write is done")
    _e, m = r.first(r"^list open sys=snes ms=(\d+) longest_ms=(\d+) kept=(\d+)$")
    R.ok(m is not None and 700 <= int(m.group(1)) <= 1500 and int(m.group(2)) <= 20 and m.group(3) == "4",
         "the pad is read all that time (%s)" % (m.group(0) if m else None))
    R.ok(r.screen_at(120) == "screen=systems sel=gb", "Down, B, Up, Up count (%s)" % r.screen_at(120))
    r = one("held", (), slow, second((20, "DOWN"), (100, "none")))
    R.ok(sel(r, 120) == ("snes", 1), "a button held for half a second in it moves once (%s)" % (sel(r, 120),))


def t_wrap(args):
    """Name panel: names wrap at word boundaries (16 glyphs a line), long words cut, at most 10 lines."""
    names = ["The Legend of Zebra - A Lynx to the Past", "Mango & Lilac - Superstar Saga",
             "Supercalifragilisticexpialidocious Adventures", "A", "Pokétan Émeraude",
             "Mega Man - Dr. Wily's Revenge", "x" * 200, "Kitty's Dream Land 2",
             "Tom Clancy's Splinter Cell - Pandora Tomorrow", "Castlemania-Aria-of-Sorrow-Long"]
    d = os.path.join(L, "test-out", args.mode, "wrap")
    os.makedirs(d, exist_ok=True)
    fin = os.path.join(d, "names.txt")
    with open(fin, "w", encoding="utf-8") as f:
        f.write("\n".join(names) + "\n")
    cmd = ([QEMU, "-cpu", "24Kc"] if args.mode == "mips" else []) + [args.launcher]
    e = dict((k, v) for k, v in os.environ.items() if not k.startswith(("FROG_", "STANDIN_")))
    e.update({"FROG_LAUNCHER_UNIT": "wrap", "FROG_LAUNCHER_UNIT_ARG": fin})
    p = subprocess.run(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
    out = [l for l in p.stdout.decode("utf-8", "replace").splitlines() if l.startswith("unit wrap n=")]
    R.ok(p.returncode == 0 and len(out) == len(names), "unit wrap ran (%d names)" % len(out))
    got = {}
    for name, line in zip(names, out):
        b = name.encode()
        parts = [tuple(map(int, x.split(":"))) for x in line.split()[3:]]
        got[name] = [b[a:a + n].decode("utf-8", "replace") for a, n in parts]
    for name, lines in got.items():
        # the last line takes the rest (drawn cut with "..")
        ok = all(len(l) <= 16 for l in lines[:-1]) and len(lines) <= 10
        # words of at most 16 characters are never split
        words = name.split()
        ok = ok and all(any(w in l for l in lines) for w in words if len(w) <= 16 and len(lines) < 10)
        R.ok(ok, "%r -> %s" % (name, lines))
    R.ok(got["The Legend of Zebra - A Lynx to the Past"] == ["The Legend of", "Zebra - A Lynx to", "the Past"]
         or got["The Legend of Zebra - A Lynx to the Past"] == ["The Legend of", "Zebra - A Lynx", "to the Past"],
         "word wrap example: %s" % got["The Legend of Zebra - A Lynx to the Past"])
    R.ok(got["Castlemania-Aria-of-Sorrow-Long"][0].endswith("-"), "no space: broken after a '-' (%s)"
         % got["Castlemania-Aria-of-Sorrow-Long"])


def t_tick(args):
    """Menu tick: one per step that moves, none queued, the device closed before a child, idle and low battery."""
    PRE, TONE, POST = 176, 882, 529     # 4 + 20 + 12 ms at 44.1 kHz

    def writes(r):
        """[(frame, t, kv)] of the ticks written"""
        out = []
        for e, m in r.find(r"^host: pcm write "):
            kv = {k: int(v) for k, v in r.kv(e.text).items()}
            out.append((e.frame, kv["t_us"], kv))
        return out

    def times(r, ev):
        return [(e.frame, int(m.group(1))) for e, m in r.find(r"^host: pcm %s t_us=(\d+)" % ev)]

    # systems: single presses, a pause, quick presses, a held key, enter, back
    s = Script()
    s.press(60, "DOWN")
    s.press(120, "UP")
    s.press(420, "DOWN")                        # 5 s later: the stream has stopped
    for i in range(20):
        s.tap(480 + 6 * i, "DOWN")              # 10 a second
    s.pad(700, "DOWN").pad(880, "none")         # 3 s held: 15 steps a second
    s.press(1200, "A").press(1260, "B")
    s.quit(1700)
    r = Run(args, "tick-systems", "all6", s)
    r.sane("tick-systems")
    ws, op = writes(r), times(r, "open")
    R.ok(len(op) == 1 and 6 <= op[0][0] <= 9, "device opened once, 0.1 s after the first frame (%s)" % op)
    R.ok(all(100 <= w[2]["peak"] <= 8192 for w in ws), "peaks at most -12 dBFS (%s)"
         % sorted({w[2]["peak"] for w in ws}))
    R.ok(all(PRE <= w[2]["lead"] <= PRE + 8 and w[2]["tail"] >= POST - 2 and
             w[2]["n"] <= PRE + TONE + POST + 2 for w in ws), "each write: 4 ms zeros, 20 ms, 12 ms zeros")
    fr = [w[0] for w in ws]
    R.ok([f for f in fr if f < 480] == [60, 120, 420], "single presses tick in their frame (%s)" % fr[:4])
    lat = {f: (k["at_us"] - t) / 1000 for f, t, k in ws}
    R.ok(100 <= lat[60] <= 140 and 100 <= lat[420] <= 140 and lat[120] <= 50,
         "lead: out of silence %.0f and %.0f ms (amplifier), running %.0f ms" % (lat[60], lat[420], lat[120]))
    q = [f for f in fr if 480 <= f < 600]
    R.ok(len(q) == 20, "20 quick presses, 10 a second: 20 ticks (%d)" % len(q))
    held = [t for f, t, k in ws if 700 <= f < 885]
    per_s = (len(held) - 1) * 1e6 / (held[-1] - held[0])
    R.ok(6 <= per_s <= 9 and min(b - a for a, b in zip(held, held[1:])) >= 75000,
         "held key: %.1f ticks a second" % per_s)
    R.ok(not [t for f, t, k in ws if f >= 890 and f < 1200], "no tick after the key is released")
    late = [k["at_us"] - t for f, t, k in ws if held[0] < t <= held[-1]]
    R.ok(max(late) <= 50000, "none queued behind another (at most %d us late)" % max(late))
    hz = {f: k["hz"] for f, t, k in ws}
    R.ok(1200 in hz and 1260 in hz and hz[1200] > hz[60] > hz[1260],
         "enter higher, back lower than a move (%s, %s, %s Hz)" % (hz.get(1200), hz[60], hz.get(1260)))
    st, dr = times(r, "start"), times(r, "drop")
    R.ok([f for f, t in st] == [60, 420, 1200] and len(dr) == 3, "stream started 3 times, stopped 3 times (%s, %s)"
         % (st, dr))
    last = [max(k["at_us"] for f, t, k in ws if t < d) for _, d in dr]
    R.ok(all(1800000 <= d - x <= 2100000 for (_, d), x in zip(dr, last)),
         "stopped 2 s after the last tick, before the driver's 3 s (%s)" % [d - x for (_, d), x in zip(dr, last)])
    R.ok(len(times(r, "prepare")) == 3, "prepared once at the open and once per restart")
    wk, t0 = wakes(r), r.ft[0]
    R.ok(rate(wk, t0 + 25000000, t0 + 28000000) <= 21, "idle wakes as before: %.1f a second"
         % rate(wk, t0 + 25000000, t0 + 28000000))

    # one row, a list's end, empty presses: nothing moves, nothing sounds
    s = Script()
    s.press(60, "LEFT").press(80, "RIGHT").press(100, "X").press(120, "START").press(140, "B")
    s.press(160, "A")                           # enter
    s.press(300, "L").press(320, "UP").press(400, "R").press(420, "B").quit(700)
    r = Run(args, "tick-list", "mixed", s)
    r.sane("tick-list")
    fr = [w[0] for w in writes(r)]
    R.ok(160 in fr and not [f for f in fr if f < 160] and 300 not in fr, "no tick when nothing moves (%s)" % fr)
    s = Script()
    s.press(60, "DOWN").press(80, "UP").quit(120)
    r = Run(args, "tick-one", "one", s) if os.path.isdir(os.path.join(FX, "trees", "one")) else None
    if r:
        R.ok(not writes(r), "one row: silent")

    # a game starts in the middle of a tick; back in the menu the ticks are back
    s = Script()
    s.press(60, "A").press(150, "DOWN").press(154, "A").press(300, "DOWN").press(400, "UP")
    s.pad(500, "DOWN").tap(502, "A").quit(700)
    r = Run(args, "tick-launch", "nav", s)
    r.sane("tick-launch")
    order = [re.sub(r" .*", "", e.text.replace("host: pcm ", "pcm-")) for e in r.ev
             if re.match(r"launch |player exit|host: pcm (open|close|drop|start)", e.text)]
    R.ok("".join(o[0] if o[0] != "p" else {"pcm-open": "O", "pcm-close": "C", "pcm-drop": "D", "pcm-start": "S",
                                           "player": "X"}[o] for o in order).startswith("OSDlCXOS"),
         "stopped, launch, closed, player, opened again (%s)" % order)
    R.ok(not r.find(r"TWICE|RUNNING"), "never opened twice, prepared or closed while it ran")
    drop, _ = r.first(r"^host: pcm drop t_us=\d+ left_us=[1-9]")
    R.ok(drop is not None and drop.frame <= 157, "the tick was cut short by A, in its frame")
    fds = {x["fds"] for x in r.runs}
    R.ok(len(r.runs) >= 1 and len(fds) == 1, "the player gets no extra descriptor (%s)" % fds)

    # low battery: silent; no device, an engine that does not run: menus go on
    s = Script().batt(0, 184, 1).press(120, "DOWN").press(140, "DOWN").quit(200)
    r = Run(args, "tick-low", "all6", s)
    r.sane("tick-low")
    R.ok(not writes(r) and not times(r, "open"), "LOW battery: no tick, device not opened")
    s = Script().press(60, "DOWN").batt(70, 184, 1)
    for i in range(12):
        s.press(1000 + 500 * i, "DOWN")
    s.quit(7000)
    r = Run(args, "tick-lowlater", "all6", s)
    r.sane("tick-lowlater")
    low = r.first(r"^host: header batt valid=1 level=low ")[0]
    cl = times(r, "close")
    R.ok(low is not None and cl and abs(cl[0][0] - low.frame) <= 1 and len(times(r, "open")) == 1 and
         not [w for w in writes(r) if w[0] > low.frame] and [w for w in writes(r) if w[0] < low.frame],
         "battery falls to LOW (frame %s): closed (%s), silent" % (low.frame if low else None, cl[:1]))
    for mode in ("none", "stuck"):
        s = Script()
        for i in range(10):
            s.press(60 + 40 * i, "DOWN")
        s.press(500, "A").press(600, "B").quit(900)
        r = Run(args, "tick-" + mode, "all6", s, env={"FROG_LAUNCHER_PCM": mode})
        ref = Run(args, "tick-ref-" + mode, "all6", s)
        r.sane("tick-" + mode)
        scr = lambda x: [(e.frame, e.text) for e, m in x.find(r"^screen=")]
        R.ok(scr(r) == scr(ref) and scr(r), "%s: the menu does the same as with sound" % mode)
        n = len(times(r, "open failed" if mode == "none" else "start"))
        R.ok(n == (1 if mode == "none" else 2), "%s: given up after %d tries" % (mode, n))
    r = Run(args, "tick-safe", "all6", Script().press(60, "DOWN").quit(200), files={".run-frog2000-safe": b""})
    R.ok(not writes(r) and not times(r, "open"), "after an L+R start: silent")


TESTS = [("systems", t_systems), ("scroll", t_scroll), ("nav", t_nav), ("aliases", t_aliases), ("mixed", t_mixed), ("omni", t_omni),
         ("release", t_release),
         ("launch", t_launch), ("toasts", t_toasts), ("held", t_held), ("persist", t_persist),
         ("later", t_later), ("sega8", t_sega8), ("pce", t_pce),
         ("cycles", t_cycles), ("art", t_art), ("artshots", t_art_shots), ("marquee", t_marquee),
         ("battery", t_battery), ("screens", t_screens), ("splash", t_splash), ("pacing", t_pacing),
         ("idle", t_idle),
         ("idlepress", t_idlepress), ("holdover", t_holdover), ("holdreturn", t_holdreturn),
         ("marqueeref", t_marqueeref), ("marqueenext", t_marqueenext), ("timing", t_timing),
         ("repeat", t_repeat), ("ident", t_ident), ("loose", t_loose), ("code", t_code),
         ("idcache", t_idcache), ("idwrite", t_idwrite), ("openkeys", t_openkeys), ("wrap", t_wrap),
         ("tick", t_tick)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mode", choices=["host", "mips"], default="host")
    ap.add_argument("--launcher")
    ap.add_argument("--shots", help="where the required screenshots go (default $OUT/launcher/shots in "
                    "host mode, test-out/mips/shots in mips mode)")
    ap.add_argument("--mutant", action="store_true", help="mutation run: no screenshot copies")
    ap.add_argument("tests", nargs="*")
    args = ap.parse_args()
    if not args.launcher:
        args.launcher = os.path.join(L, args.mode if args.mode == "host" else "mipshost", "frog2000-launcher")
    if not args.shots:
        args.shots = os.path.join(L, "shots") if args.mode == "host" and not args.mutant else \
            os.path.join(L, "test-out", args.mode, "shots")
    os.makedirs(args.shots, exist_ok=True)
    try:
        from PIL import Image
        args.pil = Image
    except ImportError:
        args.pil = None
    notes = []
    args.note = notes.append

    def copy_shot(src, name):
        if not args.mutant and os.path.exists(src):
            shutil.copy(src, os.path.join(args.shots, name + ".png"))
    args.copy_shot = copy_shot
    trees = os.path.join(FX, "trees")
    mk = os.path.join(HERE, "mkfixtures.py")
    ap_py = os.path.join(FROG2000, "tools", "artpack", "artpack.py")
    if not os.path.isdir(trees) or os.path.getmtime(mk) > os.path.getmtime(trees) or \
            os.path.getmtime(ap_py) > os.path.getmtime(trees) or \
            os.path.getmtime(STANDIN) > os.path.getmtime(trees):
        subprocess.run([sys.executable, mk, trees, STANDIN], check=True, stdout=subprocess.DEVNULL)
        os.utime(trees)
    sel = [t for t in TESTS if not args.tests or any(t[0].startswith(x) for x in args.tests)]
    t0 = time.monotonic()
    for name, fn in sel:
        R.test = name
        print("test %s (%s): %s" % (name, args.mode, fn.__doc__.strip().splitlines()[0]))
        n0, f0 = R.checks, len(R.fails)
        try:
            fn(args)
        except Exception as ex:  # noqa: BLE001
            import traceback
            traceback.print_exc()
            R.ok(False, "exception %r" % ex)
        print("test %s: %s (%d checks)" % (name, "PASS" if len(R.fails) == f0 else "FAIL", R.checks - n0))
    for n in notes:
        print("note: " + n)
    verdict = "PASS" if not R.fails else "FAIL"
    print("run.py: %s mode=%s tests=%d checks=%d failures=%d (%.0f s)"
          % (verdict, args.mode, len(sel), R.checks, len(R.fails), time.monotonic() - t0))
    for f in R.fails:
        print("  failed: " + f)
    sys.exit(0 if not R.fails else 1)


if __name__ == "__main__":
    main()

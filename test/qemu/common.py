# SPDX-License-Identifier: MIT
"""Shared scenario plumbing for the Frog2000 QEMU tests.

Every scenario script prints exactly one result line
    SCENARIO <name>: PASS|FAIL|SKIP <detail>
writes its artefacts to $OUT/test/<name>/ (qemu.log, timeline.txt,
screenshots, result.txt; its overlays, SD images and variant boot images
in overlays/, img/ and asd/ below it) and exits 0 (PASS), 1 (FAIL) or 77 (SKIP).

Inputs (environment):
  FROG2000_OUT        build outputs (default build/out)
  FROG2000_QEMU       qemu-system-mipsel (default the patched in-place build)
  FROG2000_ASD        boot image under test (default $OUT/os/dev/bisrv.asd, else $OUT/os/bisrv.asd)
  FROG2000_LAUNCHER   real launcher binary (default $OUT/launcher/frog2000-launcher)
  FROG2000_PLAYER_DIR players (default $OUT/player)
  FROG2000_BENCH_DIR  Frog2000 bench binaries (default $OUT/bench/device)
  FROG2000_ICOUNT     -icount option (default "shift=1,sleep=on,align=off";
                    "off" disables it)
  FROG2000_TEST_ROMS  homebrew test ROMs (default build/roms)
  FROG2000_BOOT_TIMEOUT  seconds to wait for boot markers (default 120)
  FROG2000_SD_BASE    card tree the scenarios' base card is copied from
                    (default $OUT/sd or $OUT/sd-dev, written by mksd.sh)
  FROG2000_NAME_SUFFIX   appended to every scenario name (artefact directory
                    and SCENARIO line), e.g. "-fallback" when FROG2000_ASD is
                    the fallback image, so both runs keep their artefacts

A scenario that SKIPs keeps the artefacts of its previous run (they are
moved aside when it starts and moved back on SKIP); the SKIP line goes to
last-skip.txt next to them.
"""
import os
import re
import shutil
import subprocess
import sys
import traceback

import frogqemu as fq

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
OUT = fq.OUT
TEST_OUT = os.path.join(OUT, "test")
ASD = os.environ.get("FROG2000_ASD", fq.FROG2000_ASD)
LAUNCHER = os.environ.get("FROG2000_LAUNCHER", os.path.join(OUT, "launcher/frog2000-launcher"))
PLAYER_DIR = os.environ.get("FROG2000_PLAYER_DIR", os.path.join(OUT, "player"))
BENCH_DIR = os.environ.get("FROG2000_BENCH_DIR", os.path.join(OUT, "bench/device"))
# -icount by default: without it the board's watchdogs run on host time,
# and on a loaded host the kernel's 8 s boot watchdog fired before its
# late_initcall disarmed it (selftest run 1, load average 15).  With icount
# the guest's virtual clock follows executed instructions.  FROG2000_ICOUNT=off
# runs without it.
ICOUNT = os.environ.get("FROG2000_ICOUNT", "shift=1,sleep=on,align=off")
if ICOUNT in ("", "off", "0", "none"):
    ICOUNT = None
BOOT_TIMEOUT = float(os.environ.get("FROG2000_BOOT_TIMEOUT", "120"))
TEST_ROMS = os.environ.get("FROG2000_TEST_ROMS",
                           FROG2000 + "/build/roms")
GUEST_BIN = os.path.join(TEST_OUT, "bin")
CORES = {"gb": "gambatte", "gbc": "gambatte", "gba": "gpsp_multicore", "nes": "quicknes",
         "snes": "snes", "genesis": "picodrive", "sms": "picodrive", "gg": "picodrive",
         "pce": "pce_fast"}
SYSTEMS = ["gb", "gbc", "gba", "nes", "snes", "genesis", "sms", "gg", "pce"]
# One homebrew ROM per system (relative to TEST_ROMS); for the last three a
# cartridge that rom_file() makes.
ROM_FOR = {"gb": "gb/tobu.gb", "gbc": "gbc/ucity.gbc", "gba": "gba/tigermoth-20210617-jamedition.gba",
           "nes": "nes/thwaite.nes", "snes": "snes/gothicvania.sfc",
           "genesis": "genesis/dragons_castle_witch.bin", "sms": "sms/phases.sms", "gg": "gg/phases.gg",
           "pce": "pce/battery-2k.pce"}

# Product markers (docs/design.md §3.2, §5, §6).
M_INIT_LAUNCHER = r"frog2000: init launcher t_ms=(\d+)"
M_SYSTEMS = r"frog2000: screen=systems sel=(\S+)"
M_GAMES = r'frog2000: screen=games sys=(\S+) sel=(\d+) key="([^"]*)" art=(\w+)'
M_LAUNCH = r'frog2000: launch sys=(\S+) core=(\S+) rom="([^"]*)"'
# The launcher's marker only (the player's own "player exit status=N
# reason=..." line carries a reason and must not match).
M_EXIT = r"frog2000: player exit (?:status|signal)=(\d+)\s*$"
M_TOAST = r'frog2000: toast text="([^"]*)"'
M_PLAYER_FIRST = r"frog2000: player first-frame"
# Navigation steps wait this long (host seconds) for the launcher's marker
# after a key press; the press itself is timed in guest time.
STEP_TIMEOUT = float(os.environ.get("FROG2000_STEP_TIMEOUT", "60"))


class Skip(Exception):
    pass


class Fail(Exception):
    pass


# The running scenario's directory: overlays, images and variant boot
# images go below it, so scenarios can run in parallel (and a mutation run
# with --name never shares inputs with the plain run).
SC_DIR = None


def scratch(*parts):
    """A path below the running scenario's directory (or $OUT/test/misc)."""
    return os.path.join(SC_DIR or os.path.join(TEST_OUT, "misc"), *parts)


NAME_SUFFIX = os.environ.get("FROG2000_NAME_SUFFIX", "")


class Scenario:
    def __init__(self, name, title):
        global SC_DIR
        self.name = name + NAME_SUFFIX
        self.title = title
        self.dir = os.path.join(TEST_OUT, self.name)
        self.prev = self.dir + ".prev"
        if os.path.isdir(self.prev):
            shutil.rmtree(self.prev)
        if os.path.isdir(self.dir):
            os.rename(self.dir, self.prev)
        os.makedirs(self.dir)
        SC_DIR = self.dir
        self.notes = []
        self.machines = []

    def log(self, msg):
        line = "[%s] %s" % (self.name, msg)
        print(line, flush=True)
        self.notes.append(msg)

    def check(self, cond, msg):
        if not cond:
            raise Fail(msg)
        self.log("ok: " + msg)

    def machine(self, image, asd, **kw):
        kw.setdefault("icount", ICOUNT)
        sub = kw.pop("sub", None)
        d = os.path.join(self.dir, sub) if sub else self.dir
        m = fq.Machine(d, image, asd, **kw)
        self.machines.append(m)
        return m

    def _diagnose(self, when):
        """Slow or stuck?  Every wait is host-timed; say which, for each
        machine still running (frogqemu.Machine.diagnose)."""
        for m in self.machines:
            if m.alive():
                self.log("%s: %s" % (when, m.diagnose()))

    def run(self, body):
        status, detail, code = "FAIL", "", 1
        try:
            detail = body(self) or ""
            status, code = "PASS", 0
        except Skip as e:
            status, detail, code = "SKIP", str(e), 77
        except Fail as e:
            detail = str(e)
            self._diagnose("at the failure")
        except fq.QemuError as e:
            detail = "%s: %s" % (type(e).__name__, e)
            if isinstance(e, fq.Timeout):
                self._diagnose("at the timeout")
        except Exception as e:  # harness bug: still one result line
            detail = "harness error %s: %s" % (type(e).__name__, e)
            traceback.print_exc()
        finally:
            for m in self.machines:
                try:
                    m.close()
                except Exception:
                    pass
        # G-P (frogqemu.snd_pins_problems): the sound pins of every machine
        bad = [p for m in self.machines for p in (getattr(m, "snd_pins", None) or [])]
        if any(getattr(m, "snd_pins", None) is not None for m in self.machines):
            self.notes.append("G-P sound pins: %s" % (", ".join(bad) or "ok"))
        if bad and status == "PASS":
            status, code = "FAIL", 1
            detail = "G-P sound pins: %s" % ", ".join(bad)
        line = "SCENARIO %s: %s %s" % (self.name, status, detail)
        res = "result.txt"
        if status == "SKIP" and os.path.isdir(self.prev):
            # Keep the previous run's artefacts (e.g. a PASS) instead of
            # replacing them with an empty SKIP directory.
            shutil.rmtree(self.dir, ignore_errors=True)
            os.rename(self.prev, self.dir)
            res = "last-skip.txt"
        elif os.path.isdir(self.prev):
            shutil.rmtree(self.prev, ignore_errors=True)
        with open(os.path.join(self.dir, res), "w") as f:
            f.write(line + "\n")
            for n in self.notes:
                f.write("  " + n + "\n")
        print(line, flush=True)
        sys.exit(code)


# ---- availability -------------------------------------------------------------

def need_frog2000_asd():
    if not os.path.isfile(ASD):
        raise Skip("no Frog2000 boot image at %s (image lane output)" % ASD)
    return ASD


def has_real_launcher():
    """The real launcher is in the image when its binary exists and the ASD's
    /usr/bin/frog2000-launcher has the same bytes."""
    if not os.path.isfile(LAUNCHER) or not os.path.isfile(ASD):
        return False
    import tempfile
    with tempfile.TemporaryDirectory(dir=TEST_OUT) as t:
        r = subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", ASD, t],
                           capture_output=True)
        p = os.path.join(t, "usr/bin/frog2000-launcher")
        if r.returncode != 0 or not os.path.isfile(p):
            return False
        with open(p, "rb") as a, open(LAUNCHER, "rb") as b:
            return a.read() == b.read()


def need_real_launcher():
    need_frog2000_asd()
    if not os.path.isfile(LAUNCHER):
        raise Skip("real launcher absent (%s)" % LAUNCHER)
    if not has_real_launcher():
        raise Skip("boot image %s does not carry the real launcher %s" % (ASD, LAUNCHER))


def player(core):
    return os.path.join(PLAYER_DIR, "frog2000-" + core)


def dev_image():
    """Is ASD a development image?  The released one never shows Benchmark."""
    import tempfile
    with tempfile.TemporaryDirectory(dir=TEST_OUT) as t:
        r = subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", ASD, t], capture_output=True)
        if r.returncode != 0:
            raise Fail("cannot read " + ASD)
        return os.path.isfile(os.path.join(t, "etc/frog2000-dev"))


def need_dev_image():
    """For scenarios that open Benchmark."""
    need_frog2000_asd()
    if not dev_image():
        raise Skip("%s is not a development image (tools/build-card.sh --dev): it has no Benchmark" % ASD)


def need_players(cores):
    miss = [c for c in cores if not os.path.isfile(player(c))]
    if miss:
        raise Skip("players absent: %s" % ", ".join("frog2000-" + c for c in miss))


def need_guest_bins():
    want = ["adcprobe", "screen-standin", "screen-standin-termpet", "screen-standin-mutant",
            "player-standin",
            "exitcode-driver", "exitcode-driver-mutant", "sigprobe", "fatnames",
            "frog2000-placeholder", "screen-sigterm", "screen-noready", "kfault", "stray"]
    if not all(os.path.isfile(os.path.join(GUEST_BIN, w)) for w in want):
        r = subprocess.run([os.path.join(fq.FROG2000, "test/guest/build.sh")],
                           capture_output=True, text=True)
        if r.returncode != 0:
            raise Fail("guest test programs do not build: " + r.stderr[-400:])
    return GUEST_BIN


# ---- trees and images ---------------------------------------------------------

# Parts of the mksd card left out of the scenarios' base tree: each
# scenario adds exactly the players and /bench it needs (s09's missing-player
# case needs /system/cores/frog2000-picodrive to be absent, s11/s08 make their
# own /bench), so what $OUT/sd happens to hold cannot change a result.
SD_BASE_EXCLUDE = ("system/cores/", "bench/")
# The card tree the base comes from (FROG2000_SD_BASE, default $OUT/sd): the
# integration script points it at the tree it is about to ship.
SD_BASE = os.environ.get("FROG2000_SD_BASE") or next((p for p in [os.path.join(OUT, "sd")] if os.path.isdir(p)),
                                                     os.path.join(OUT, "sd-dev"))


def sd_tree(full=False):
    """The scenarios' base card: $FROG2000_SD_BASE (default $OUT/sd, mksd.sh)
    without the players and /bench (full=True: as is), else a minimal
    skeleton tree.  The
    filtered copy lives in $OUT/test/sd-base-<hash of $OUT/sd's listing>,
    made once and renamed into place, so parallel scenarios share it."""
    import hashlib
    src = SD_BASE
    if not os.path.isdir(os.path.join(src, "system")):
        t = os.path.join(TEST_OUT, "skeleton")
        for d in ["bios", "save", "system/cores", "system/bios", "system/ui", "system/fallback",
                  "system/licenses"] + ["rom/" + s for s in SYSTEMS]:
            os.makedirs(os.path.join(t, d), exist_ok=True)
        return t
    if full:
        return src
    listing = []
    for root, dirs, files in os.walk(src):
        dirs.sort()
        for n in sorted(files):
            p = os.path.join(root, n)
            st = os.stat(p)
            listing.append("%s %d %d" % (os.path.relpath(p, src), st.st_size, st.st_mtime_ns))
    key = hashlib.sha256("\n".join(listing).encode()).hexdigest()[:12]
    t = os.path.join(TEST_OUT, "sd-base-" + key)
    if os.path.isdir(t):
        return t

    def ignore(d, names):
        rel = os.path.relpath(d, src)
        rel = "" if rel == "." else rel + "/"
        return [n for n in names if (rel + n + "/").startswith(SD_BASE_EXCLUDE) and
                os.path.isfile(os.path.join(d, n))] + \
               [n for n in names if rel + n + "/" == "bench/"]
    tmp = t + ".tmp-%d" % os.getpid()
    shutil.rmtree(tmp, ignore_errors=True)
    shutil.copytree(src, tmp, ignore=ignore)
    os.makedirs(os.path.join(tmp, "system/cores"), exist_ok=True)
    try:
        os.rename(tmp, t)
    except OSError:                   # another scenario made it first
        shutil.rmtree(tmp, ignore_errors=True)
    return t


def overlay(name):
    d = scratch("overlays", name)
    if os.path.isdir(d):
        shutil.rmtree(d)
    os.makedirs(d)
    return d


def debug_overlay():
    d = overlay("debug")
    os.makedirs(os.path.join(d, "system"))
    with open(os.path.join(d, "system/frog2000-debug"), "w") as f:
        f.write("frog2000: markers on\n")
    return d


def put(d, rel, src=None, data=None, mode=None):
    p = os.path.join(d, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    if src is not None:
        shutil.copyfile(src, p)
    else:
        with open(p, "wb") as f:
            f.write(data if isinstance(data, bytes) else (data or "").encode())
    if mode:
        os.chmod(p, mode)
    return p


def make_art(path, label, seed=0):
    """A 144x192 PNG box-art fixture (generated, no third-party art)."""
    from PIL import Image, ImageDraw
    im = Image.new("RGB", (144, 192), ((50 + seed * 40) % 256, 80, (160 + seed * 30) % 256))
    d = ImageDraw.Draw(im)
    for i in range(0, 192, 12):
        d.line([(0, i), (143, (i + 64) % 192)], fill=(255, 255, 255))
    d.rectangle([8, 150, 135, 184], fill=(0, 0, 0))
    d.text((12, 160), label[:18], fill=(255, 255, 0))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    im.save(path)
    return path


def rom_file(system):
    """The test ROM of a system on this computer."""
    if system not in ("sms", "gg", "pce"):
        p = os.path.join(TEST_ROMS, ROM_FOR[system])
        if not os.path.isfile(p):
            raise Skip("test ROM missing: %s" % p)
        return p
    p = scratch("made", ROM_FOR[system])
    if not os.path.isfile(p):
        os.makedirs(os.path.dirname(p), exist_ok=True)
        cmd = ["tools/pr-carts.py", os.path.dirname(p)] if system == "pce" else ["cores/picodrive/test/mksmsrom.py", p]
        subprocess.run([sys.executable, "-I", os.path.join(FROG2000, cmd[0]), cmd[1]], check=True, stdout=subprocess.DEVNULL)
    return p


def rom_overlay(systems=SYSTEMS, art_for=(), zip_rom=False):
    """/rom/<sys>/ with one homebrew ROM each (from TEST_ROMS), box art for
    the systems in art_for, and optionally a .zip ROM (nes)."""
    import zipfile
    d = overlay("roms")
    for s in systems:
        src = rom_file(s)
        name = os.path.basename(src)
        put(d, "rom/%s/%s" % (s, name), src=src)
        if s in art_for:
            make_art(os.path.join(d, "rom", s, "art", os.path.splitext(name)[0] + ".png"),
                     os.path.splitext(name)[0], SYSTEMS.index(s))
    if zip_rom:
        src = os.path.join(TEST_ROMS, ROM_FOR["nes"])
        zp = os.path.join(d, "rom/nes/zipped_thwaite.zip")
        with zipfile.ZipFile(zp, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(src, "thwaite.nes")
    return d


def bench_overlay(jobs):
    """A small /bench: bin/ from $OUT/bench/device (frogbench-run + the
    frogbench-<core>-frog2000 binaries of the cores that a card has; an older
    build can have left others there) and job files given as {name: text}."""
    src = BENCH_DIR
    run = os.path.join(src, "frogbench-run")
    if not os.path.isfile(run):
        raise Skip("no Frog2000 frogbench-run at %s" % run)
    d = overlay("bench")
    put(d, "bench/bin/frogbench-run", src=run, mode=0o755)
    for f in ["frogbench-%s-frog2000" % c for c in sorted(set(CORES.values()))]:
        if os.path.isfile(os.path.join(src, f)):
            put(d, "bench/bin/" + f, src=os.path.join(src, f), mode=0o755)
    os.makedirs(os.path.join(d, "bench/results"))
    for name, text in jobs.items():
        put(d, "bench/" + name, data=text)
    return d


def image(name, trees, layout="mbr", size="256M"):
    p = scratch("img", name + ".img")
    os.makedirs(os.path.dirname(p), exist_ok=True)
    return fq.mkimg(p, trees, size=size, layout=layout)


def boot_to_launcher(sc, m):
    """Wait for frog2000-init's launcher marker, then the systems screen (real
    launcher) or any launcher marker.  Returns the init Match (or None)."""
    m.start()
    i, mm = m.wait_any([M_INIT_LAUNCHER, r"Kernel panic", r"frog2000: "], BOOT_TIMEOUT)
    if i == 1:
        raise Fail("kernel panic: " + mm.text)
    return mm


def guest_ms(match):
    return match.guest * 1000.0 if match and match.guest is not None else None


# ---- boot images, failure patterns, contract tables --------------------------

FAIL_PATTERNS = [r"Kernel panic", r"sf2000: watchdog timeout reset", r"frog2000: init error",
                 r"frog2000: fb: (?:re)?open failed"]


def wait_or_fail(m, pattern, timeout, since=None):
    """m.wait(pattern) that raises Fail at once on a panic, a watchdog reset
    or a frog2000-init error line."""
    i, mm = m.wait_any([pattern] + FAIL_PATTERNS, timeout, since=since)
    if i:
        raise Fail("while waiting for %r: %s" % (pattern, mm.text))
    return mm


def variant(name, puts=(), rms=(), base=None):
    """A copy of the boot image under test with initramfs files replaced
    (tools/asdvariant.py), in $OUT/test/<scenario>/asd/<name>.asd."""
    out = scratch("asd", name + ".asd")
    os.makedirs(os.path.dirname(out), exist_ok=True)
    return fq.asd_variant(base or need_frog2000_asd(), out, puts, rms)


def launcher_kind():
    """'real' when the image carries $OUT/launcher/frog2000-launcher, else
    'placeholder' (the image lane's stand-in)."""
    return "real" if has_real_launcher() else "placeholder"


FROG_SYS_H = os.path.join(fq.FROG2000, "lib/include/frog_sys.h")


def toast_table():
    """The launcher's exit-status toasts, parsed from the normative comment
    in lib/include/frog_sys.h:  {0: "", 2: "...", ..., "crash": "..."}"""
    import re
    names = {"FROG_EXIT_OK": None, "FROG_EXIT_LOADFAIL": None, "FROG_EXIT_INITFAIL": None,
             "FROG_EXIT_HANG": None, "FROG_EXIT_NOMEM": None, "FROG_EXIT_EXECFAIL": None}
    with open(FROG_SYS_H) as f:
        text = f.read()
    vals = {k: int(v) for k, v in re.findall(r"(FROG_EXIT_\w+)\s*=\s*(\d+)", text)}
    table = {}
    for k in names:
        m = re.search(r"\*\s+%s\s+(no toast|\"([^\"]*)\")" % k, text)
        if not m or k not in vals:
            raise Fail("frog_sys.h: cannot parse the toast for %s" % k)
        table[vals[k]] = "" if m.group(1) == "no toast" else m.group(2)
    m = re.search(r"status >= 128, killed by a signal, or any other code:\s*\n\s*\*\s+\"([^\"]*)\"", text)
    if not m:
        raise Fail("frog_sys.h: cannot parse the crash toast")
    table["crash"] = m.group(1)
    return table


def expected_toast(table, status=None, signal=None):
    if signal is not None:
        return table["crash"]
    return table.get(status, table["crash"]) if status < 128 else table["crash"]


def guest_rate(m, a, b):
    """Guest-seconds per wall-second between two matches (icount pacing)."""
    if a.guest is None or b.guest is None or b.wall <= a.wall:
        return None
    return (b.guest - a.guest) / (b.wall - a.wall)


# ---- launcher / player navigation (real launcher only) ------------------------

M_PAUSE_OPEN = r"frog2000: pause open"
M_PAUSE_DRAWN = r"frog2000: pause drawn"
M_PAUSE_RESUME = r"frog2000: pause resume"
M_SAVE = r"frog2000: state save (ok bytes=(\d+) seq=(\d+)|fail.*)"
M_LOAD = r"frog2000: state load (ok|fail)"
M_SLOT = r"frog2000: pause slot=(\d)"
M_QUIT = r"frog2000: quit"
M_BATT = r"frog2000: batt raw=(\d+) filt=(\d+) pct=(\d+) bars=(\d+) level=(\S+)"


def last(m, pattern):
    hits = m.find_all(pattern, since=0)
    return hits[-1] if hits else None


def goto_system(sc, m, sys_id, max_moves=8):
    """On SYSTEMS, move the cursor down until sel=<sys_id> (regex)."""
    import re
    cur = last(m, M_SYSTEMS)
    for _ in range(max_moves + 1):
        if cur is not None and re.fullmatch(sys_id, cur.group(1)):
            return cur
        mark = m.mark()
        m.press("down")
        cur = wait_or_fail(m, M_SYSTEMS, STEP_TIMEOUT, since=mark)
    raise Fail("system %s not reached on SYSTEMS (last %s)" % (sys_id, cur.text if cur else None))


def open_system(sc, m, sys_id):
    goto_system(sc, m, sys_id)
    mark = m.mark()
    m.press("a")
    g = wait_or_fail(m, M_GAMES, STEP_TIMEOUT, since=mark)
    if g.group(1) != sys_id:
        raise Fail("opened %s, wanted %s" % (g.group(1), sys_id))
    return g


def goto_game(sc, m, key, max_moves=40):
    cur = last(m, M_GAMES)
    for _ in range(max_moves + 1):
        if cur is not None and cur.group(3) == key:
            return cur
        mark = m.mark()
        m.press("down")
        cur = wait_or_fail(m, M_GAMES, STEP_TIMEOUT, since=mark)
    raise Fail("game %s not reached (last %s)" % (key, cur.text if cur else None))


def launch(sc, m, sys_id, key, identified=False):
    """SYSTEMS -> <sys_id> -> <key> -> A.  Returns the launch Match.
    identified: first wait until the launcher knows which game it is, so
    that the list shot is the list as it stays (before that the art slot
    has the "checking" icon), for scenarios that compare it later."""
    open_system(sc, m, sys_id)
    cur = goto_game(sc, m, key)
    if identified and cur.group(4) == "pending":
        # the launcher prints this after it has drawn the frame
        wait_or_fail(m, r'frog2000: screen=games sys=%s sel=\d+ key="%s" art=(?:loaded|missing)'
                     % (sys_id, re.escape(key)), STEP_TIMEOUT, since=cur.line.idx)
    # The list as it is before A: first_frame() requires the player's frame
    # to differ from it.
    m.list_shot = m.screendump("%s-%s-list.png" % (sys_id, key), freeze=True)
    mark = m.mark()
    m.press("a")
    return wait_or_fail(m, M_LAUNCH, STEP_TIMEOUT, since=mark)


def first_frame(sc, m, name, timeout=60.0):
    """Wait for the player's "player first-frame" marker, then take
    VM-stopped screenshots every 0.5 s of guest time (up to `timeout` guest
    seconds) until one is not blank and differs from the launcher's list
    shot taken by launch(), with the player still running.  Returns the
    screenshot path."""
    since = m.cursor
    i, mm = m.wait_any([M_PLAYER_FIRST, M_EXIT] + FAIL_PATTERNS, STEP_TIMEOUT * 5, since=since)
    if i:
        raise Fail("player ended before its first frame: " + mm.text)
    ref = getattr(m, "list_shot", None)
    waited = 0.0
    while waited < timeout:
        waited += m.gsleep(0.5)
        ex = m.find(M_EXIT, since=since)
        if ex:
            raise Fail("player exited before its first frame: " + ex.text)
        shot = m.screendump(name + "-first.png", freeze=True)
        if fq.nonblack_fraction(shot) > 0.02 and (ref is None or fq.diff_bbox(ref, shot) is not None):
            return shot
    raise Fail("no game frame within %.0f s of guest time" % timeout)


def pause(sc, m):
    mark = m.mark()
    m.chord(["start", "select"], hold_ms=150)
    wait_or_fail(m, M_PAUSE_OPEN, STEP_TIMEOUT, since=mark)
    return wait_or_fail(m, M_PAUSE_DRAWN, STEP_TIMEOUT, since=mark)


def pause_select(sc, m, row):
    """In the pause menu: row 0 Save State, 1 Load State, 2 Quit Game.
    The cursor starts on Save State; Load State is skipped when disabled."""
    for _ in range(row):
        m.press("down")            # guest-timed hold and release gap
    mark = m.mark()
    m.press("a")
    return mark


def pause_slot(sc, m, slot, since):
    """In the pause menu, opened after the mark `since`: Right until that slot."""
    cur = wait_or_fail(m, M_SLOT, STEP_TIMEOUT, since=since)
    cur = m.find_all(M_SLOT, since=since)[-1]
    while int(cur.group(1)) != slot:
        mark = m.mark()
        m.press("right")
        cur = wait_or_fail(m, M_SLOT, STEP_TIMEOUT, since=mark)


def save_state(sc, m, back=True):
    """In the pause menu: Save State; the menu stays open: B, unless back is 0."""
    mark = pause_select(sc, m, 0)
    sv = wait_or_fail(m, M_SAVE, STEP_TIMEOUT, since=mark)
    if back:
        m.gsleep(0.5)
        resume(sc, m)
    return sv


def resume(sc, m):
    mark = m.mark()
    m.press("b")
    return wait_or_fail(m, M_PAUSE_RESUME, STEP_TIMEOUT, since=mark)


def quit_game(sc, m, load_enabled=True):
    pause(sc, m)
    mark = pause_select(sc, m, 2 if load_enabled else 1)
    wait_or_fail(m, M_QUIT, STEP_TIMEOUT, since=mark)
    ex = wait_or_fail(m, M_EXIT, STEP_TIMEOUT, since=mark)
    back = wait_or_fail(m, M_GAMES, STEP_TIMEOUT, since=ex.line.idx)
    return ex, back


def rom_identity(path):
    sys.path.insert(0, os.path.dirname(HERE_TEST))
    import abcheck
    return abcheck.rom_identity_file(path)


HERE_TEST = os.path.dirname(os.path.abspath(__file__))

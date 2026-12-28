#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""launcher/test/qemu_launcher.py: the device launcher in the Frog2000
image under the QEMU sf2000 board (one machine at a time).

Exercises the device-only paths the host tests replace: the GE presenter
(frog_fb), the keypad shift register (frog_pad MMIO), the SAR ADC
(frog_batt) and the real vfork/execve/waitpid under frog2000-init and the
NOMMU kernel.  It uses the QEMU harness library of the OS stream
(test/qemu/frogqemu.py, read only) and writes only under
$OUT/launcher/qemu/.

The boot image is $OUT/os/bisrv.asd when its /usr/bin/frog2000-launcher is
this tree's $OUT/launcher/frog2000-launcher, otherwise a copy of it with the
launcher replaced (tools/asdvariant.py).  Players are the stand-in
($OUT/launcher/guest/standin: test/standin.c as a device program; it
prints its argv, inherited fds and the /tmp/frog2000 listing to /dev/kmsg
and ends by its ROM key).  ROM files are fake bytes; art is generated.

Every button press lasts 120 ms and is followed by a 120 ms release gap:
the launcher scans the keypad once per 16.7 ms frame while ACTIVE and
every 50 ms while IDLE (main.c "Pacing"), so (like on the device) a
release shorter than a frame between two presses of the same button, or a
press shorter than 50 ms out of IDLE, may not be seen.

Checks: boot to SYSTEMS (7 rows, wrap both ways), GE presenter, box art
decoded on the device (art=loaded, pixels), art=missing, argv exactly per
docs/design.md §5.3 with --batt = the filtered seed, fds 0,1,2 only, /tmp/frog2000
emptied after every exit, the exit-status toasts of frog_sys.h (2, 3, 4,
139, SIGKILL, 0, missing player 127) shown and gone after 2 s, back on the
same game, the loading card, a held A across the return does not
relaunch, the Benchmark entry, CUTOFF (battery-raw 165) skips the ui.dat
write, ui.dat validates offline (test/abcheck.py) and the next
boot starts on the last-used row.

Output: "qemu_launcher: PASS|FAIL checks=<n> failures=<n>"; artefacts
(qemu.log, timeline.txt, screenshots, ui.dat) in $OUT/launcher/qemu/.
"""
import os
import re
import shutil
import struct
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FROG2000 = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(FROG2000, "test", "qemu"))
sys.path.insert(0, os.path.join(FROG2000, "test"))
import frogqemu as fq  # noqa: E402
import abcheck  # noqa: E402

OUT = fq.OUT
D = os.path.join(OUT, "launcher", "qemu")
LAUNCHER = os.path.join(OUT, "launcher", "frog2000-launcher")
STANDIN = os.path.join(OUT, "launcher", "guest", "standin")
ICOUNT = os.environ.get("FROG2000_ICOUNT", "shift=1,sleep=on,align=off")
FROG_SYS_H = os.path.join(FROG2000, "lib", "include", "frog_sys.h")

GB_KEYS = ["exit2", "exit3", "exit4", "exit139", "kill9", "ok0", "sleep800", "Tobu Tobu Girl"]

checks = 0
fails = []


def ok(cond, msg):
    global checks
    checks += 1
    print(("  ok   " if cond else "  FAIL ") + msg, flush=True)
    if not cond:
        fails.append(msg)
    return cond


def toast_table():
    text = open(FROG_SYS_H).read()
    vals = {k: int(v) for k, v in re.findall(r"(FROG_EXIT_\w+)\s*=\s*(\d+)", text)}
    t = {}
    for k in ("FROG_EXIT_OK", "FROG_EXIT_LOADFAIL", "FROG_EXIT_INITFAIL", "FROG_EXIT_HANG", "FROG_EXIT_EXECFAIL"):
        m = re.search(r"\*\s+%s\s+(no toast|\"([^\"]*)\")" % k, text)
        t[vals[k]] = None if m.group(1) == "no toast" else m.group(2)
    crash = re.search(r"status >= 128, killed by a signal, or any other code:\s*\n\s*\*\s+\"([^\"]*)\"",
                      text).group(1)
    return t, crash


def make_art(path, w, h, seed):
    from PIL import Image, ImageDraw
    im = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(im)
    for y in range(h):
        d.line([(0, y), (w - 1, y)], fill=((40 * seed + y) % 256, (90 + y // 2) % 256, (200 - y // 3) % 256))
    d.line([(0, 0), (w - 1, h - 1)], fill=(255, 255, 0), width=3)
    d.rectangle([0, 0, w - 1, h - 1], outline=(255, 255, 255))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    im.save(path)


def put(root, rel, data=b"", src=None, mode=0o644):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    if src:
        shutil.copyfile(src, p)
    else:
        open(p, "wb").write(data if isinstance(data, bytes) else data.encode())
    os.chmod(p, mode)


def sd_tree(root):
    if os.path.isdir(root):
        shutil.rmtree(root)
    for d in ("bios", "save", "system/cores", "system/bios", "system/ui", "system/fallback",
              "system/licenses"):
        os.makedirs(os.path.join(root, d))
    put(root, "system/frog2000-debug", "frog2000: markers on\n")
    for core in ("gambatte", "quicknes", "snes9x2005", "gpsp_multicore"):   # no picodrive: 127
        put(root, "system/cores/frog2000-" + core, src=STANDIN, mode=0o755)
    for k in GB_KEYS:
        put(root, "rom/Gameboy/%s.gb" % k, ("Frog2000 test ROM %s\n" % k) * 64)
    make_art(os.path.join(root, "rom/Gameboy/art/Tobu Tobu Girl.png"), 300, 420, 1)
    put(root, "rom/Gameboy Color/ucity.gbc", "x" * 4096)
    put(root, "rom/GBA/tigermoth.gba", "x" * 4096)
    put(root, "rom/NES/thwaite.nes", "x" * 4096)
    put(root, "rom/SNES/gothicvania.sfc", "x" * 4096)
    put(root, "rom/Sega Genesis/missing.bin", "x" * 4096)
    put(root, "bench/homebrew.fbench", "# launcher QEMU test\n")
    put(root, "bench/bin/frogbench-run", src=STANDIN, mode=0o755)


def boot_image():
    base = fq.FROG2000_ASD
    tmp = os.path.join(D, "asd-extract")
    if os.path.isdir(tmp):
        shutil.rmtree(tmp)
    import subprocess
    subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, tmp],
                   capture_output=True)
    p = os.path.join(tmp, "usr/bin/frog2000-launcher")
    same = os.path.isfile(p) and open(p, "rb").read() == open(LAUNCHER, "rb").read()
    shutil.rmtree(tmp, ignore_errors=True)
    if same:
        return base, "the OS stream's image carries this launcher"
    out = os.path.join(D, "launcher.asd")
    fq.asd_variant(base, out, puts=[("/usr/bin/frog2000-launcher", LAUNCHER)])
    return out, "variant of %s with this launcher" % base


def press(m, name):
    m.press(name, 120)
    time.sleep(0.12)


def art_error(shot, src_path):
    """Mean abs error (0-255) of the art box against the source fitted with PIL."""
    from PIL import Image
    src = Image.open(src_path).convert("RGB")
    s = min(144 / src.width, 192 / src.height)
    w, h = round(src.width * s), round(src.height * s)
    x0, y0 = 172 + (144 - w) // 2, 26 + (192 - h) // 2
    exp = src.resize((w, h), Image.BILINEAR)
    im = Image.open(shot).convert("RGB")
    tot = 0
    for y in range(h):
        for x in range(w):
            tot += sum(abs(p - q) for p, q in zip(exp.getpixel((x, y)), im.getpixel((x0 + x, y0 + y))))
    return tot / (3.0 * w * h)


def near(p, c, tol=12):
    return all(abs(a - b) <= tol for a, b in zip(p, c))


WARN = (0xf0, 0x40, 0x30)
PANEL = (0x20, 0x28, 0x38)
DIM = (0x90, 0x98, 0xa8)


def standin_run(m, since):
    """The stand-in's record after line index since: (argv, fds, tmp, end Match)."""
    e = m.wait(r"frog2000-test: standin end$", 30, since=since)
    argv = [x.group(2) for x in m.find_all(r"frog2000-test: standin argv\[(\d+)\]=(.*)$", since=since)
            if x.line.idx < e.line.idx]
    fds = m.find(r"frog2000-test: standin fds=(.*)$", since=since, until=e.line.idx + 1)
    tmp = m.find(r"frog2000-test: standin tmp=(.*)$", since=since, until=e.line.idx + 1)
    return argv, fds.group(1) if fds else None, tmp.group(1) if tmp else None, e


def main():
    os.makedirs(D, exist_ok=True)
    if not os.path.isfile(LAUNCHER) or not os.path.isfile(STANDIN):
        sys.exit("qemu_launcher: build the launcher first (launcher/build.sh)")
    if not os.path.isfile(fq.FROG2000_ASD):
        print("qemu_launcher: SKIP no Frog2000 boot image %s" % fq.FROG2000_ASD)
        sys.exit(77)
    table, crash = toast_table()
    run = os.path.join(D, "run")
    if os.path.isdir(run):
        shutil.rmtree(run)
    os.makedirs(run)
    sd = os.path.join(D, "sd")
    sd_tree(sd)
    asd, why = boot_image()
    print("boot image: %s (%s)" % (asd, why))
    img = fq.mkimg(os.path.join(D, "sd.img"), [sd], size="64M")
    m = fq.Machine(run, img, asd, icount=ICOUNT)
    try:
        body(m, table, crash, run)
    except fq.QemuError as ex:
        ok(False, "harness: %s: %s" % (type(ex).__name__, ex))
    finally:
        with open(os.path.join(run, "timeline.txt"), "w") as f:
            for ln in m.lines:
                if not ln.text.startswith("sf2000: storage-progress"):
                    f.write("%r\n" % ln)
        m.close()
    if not fails:
        ui = os.path.join(D, "ui.dat")
        fq.pull(img, "/system/ui/ui.dat", ui)
        r = abcheck.check_file(ui, {"kind": 3})
        ok(r["status"] == "OK", "ui.dat valid A/B container of kind UI (abcheck %s, half %s, seq %s)"
           % (r["status"], r["half"], r["seq"]))
        if r["status"] == "OK":
            p = r["payload"]
            last = struct.unpack_from("<I", p, 4)[0]
            gb_idx = struct.unpack_from("<I", p, 8)[0]
            gb_key = p[12:12 + 128].split(b"\0")[0].decode()
            ok(last == 6 and gb_key == "sleep800" and gb_idx == 6,
               "ui.dat payload: last row 6 (Benchmark, the last launch before CUTOFF), gb cursor "
               "sleep800 at 6 (got last=%d gb=%r/%d)" % (last, gb_key, gb_idx))
            ok(r["seq"] == 9, "ui.dat seq 9 = the 9 launches before CUTOFF (6 exit cases, held A, "
               "missing player, benchmark); the CUTOFF launch wrote nothing (seq %s)" % r["seq"])
        # second boot: the cursor starts on the last-used row
        m2 = fq.Machine(os.path.join(D, "run2"), img, asd, icount=ICOUNT)
        try:
            m2.start()
            s = m2.wait(r"frog2000: screen=systems sel=(\S+)", 180)
            ok(s.group(1) == "bench", "second boot starts on the last-used row (sel=%s)" % s.group(1))
        except fq.QemuError as ex:
            ok(False, "second boot: %s" % ex)
        finally:
            m2.close()
    print("qemu_launcher: %s checks=%d failures=%d" % ("PASS" if not fails else "FAIL", checks, len(fails)))
    for f in fails:
        print("  failed: " + f)
    sys.exit(0 if not fails else 1)


def body(m, table, crash, run):
    from PIL import Image
    m.start()
    m.wait(r"frog2000: init launcher t_ms=", 180)
    s = m.wait(r"frog2000: screen=systems sel=(\S+)", 60)
    ff = m.find(r"frog2000: launcher first-frame t_ms=(\d+)", since=0)
    ok(ff is not None, "launcher first frame at t_ms=%s after power-on" % (ff.group(1) if ff else None))
    ok(m.find(r"frog2000: fb: open presenter=GE", since=0) is not None, "frog_fb uses the GE presenter")
    b = m.wait(r"frog2000: batt raw=200 filt=\d+ pct=\d+ bars=4 level=ok acked=[1-9]\d* unacked=0", 30, since=0,
               advance=False)
    ok(True, "ADC sampled through the MMIO path, 4 bars: %s" % b.text)
    time.sleep(0.5)
    shot = m.screendump("systems.png")
    sels = [s.group(1)]
    for _ in range(6):
        mk = m.mark()
        press(m, "down")
        sels.append(m.wait(r"frog2000: screen=systems sel=(\S+)", 10, since=mk).group(1))
    ok(sels == ["gb", "gbc", "gba", "nes", "snes", "genesis", "bench"], "7 rows, table order: %s" % sels)
    m.screendump("systems-bench.png")
    im = Image.open(os.path.join(run, "systems-bench.png")).convert("RGB")
    ok(near(im.getpixel((0, 190)), (0x3a, 0x7b, 0x4c)) and near(im.getpixel((319, 217)), (0x3a, 0x7b, 0x4c)),
       "Benchmark row's SEL bar at y 190..217 on the device screen (7 rows of 28 px from y 22)")
    mk = m.mark()
    press(m, "down")
    w1 = m.wait(r"frog2000: screen=systems sel=(\S+)", 10, since=mk).group(1)
    mk = m.mark()
    press(m, "up")
    w2 = m.wait(r"frog2000: screen=systems sel=(\S+)", 10, since=mk).group(1)
    mk = m.mark()
    press(m, "down")
    w3 = m.wait(r"frog2000: screen=systems sel=(\S+)", 10, since=mk).group(1)
    ok((w1, w2, w3) == ("gb", "bench", "gb"), "Down wraps to gb, Up wraps to Benchmark: %s" % [w1, w2, w3])

    # game list: art missing, then art loaded
    mk = m.mark()
    press(m, "a")
    g = m.wait(r'frog2000: screen=games sys=gb sel=0 key="exit2" art=missing', 10, since=mk)
    ok(g is not None, "gb list opens on exit2, art=missing (art/ folder, no file)")
    mk = m.mark()
    press(m, "up")
    t0 = m.wait(r'frog2000: screen=games sys=gb sel=7 key="Tobu Tobu Girl" art=(pending|loaded)', 10, since=mk)
    t1 = m.wait(r'frog2000: screen=games sys=gb sel=7 key="Tobu Tobu Girl" art=loaded', 10, since=mk)
    ok(True, "Up wraps to the last game; art %s on arrival, loaded %.0f ms (guest) after the move"
       % (t0.group(1), (t1.guest - t0.guest) * 1000 if t1.guest and t0.guest else -1))
    time.sleep(0.3)
    m.screendump("games-art.png")
    err = art_error(os.path.join(run, "games-art.png"),
                    os.path.join(D, "sd", "rom/Gameboy/art/Tobu Tobu Girl.png"))
    ok(err < 8.0, "box art fitted into (172,26) 144x192 and presented through the GE: mean abs error "
       "%.2f vs the source fitted with PIL (bilinear)" % err)

    # exit-status cases (down from Tobu wraps to exit2)
    cases = [("exit2", 2, None), ("exit3", 3, None), ("exit4", 4, None), ("exit139", 139, None),
             ("kill9", None, 9), ("ok0", 0, None)]
    mk = m.mark()
    press(m, "down")
    m.wait(r'frog2000: screen=games sys=gb sel=0 key="exit2"', 10, since=mk)
    seed_ok = True
    for i, (key, st, sig) in enumerate(cases):
        if i:
            mk = m.mark()
            press(m, "down")
            m.wait(r'frog2000: screen=games sys=gb sel=%d key="%s"' % (i, key), 10, since=mk)
        time.sleep(0.2)
        mk = m.mark()
        press(m, "a")
        ln = m.wait(r'frog2000: launch sys=gb core=gambatte rom="([^"]*)"', 20, since=mk)
        ok(ln.group(1) == "/mnt/sd/rom/Gameboy/%s.gb" % key, "launch marker %s" % ln.text)
        argv, fds, tmp, _ = standin_run(m, ln.line.idx)
        bm = [x for x in m.find_all(r"frog2000: batt raw=\d+ filt=(\d+) ", since=0) if x.line.idx < ln.line.idx]
        seed = bm[-1].group(1) if bm else "?"
        want = ["/mnt/sd/system/cores/frog2000-gambatte", "--system=gb", "--rom=/mnt/sd/rom/Gameboy/%s.gb" % key,
                "--key=" + key, "--name=" + key, "--batt=" + seed]
        if argv != want:
            seed_ok = False
        ok(argv == want, "%s: argv exactly %s%s" % (key, want, "" if argv == want else " GOT %s" % argv))
        ok(fds is not None and set(fds.split(",")) <= {"0", "1", "2"},
           "%s: the player inherits only fds 0-2 (%s)" % (key, fds))
        ok(tmp == "", "%s: /tmp/frog2000 empty when the player starts (%r)" % (key, tmp))
        ex = m.wait(r"frog2000: player exit (status|signal)=(\d+)", 20, since=ln.line.idx)
        got = (ex.group(1), int(ex.group(2)))
        ok(got == (("signal", sig) if sig else ("status", st)), "%s: %s" % (key, ex.text))
        want_toast = crash if sig or st >= 128 else table.get(st, crash)
        tm = m.find(r'frog2000: toast text="([^"]*)"', since=ex.line.idx)
        ok((tm.group(1) if tm else None) == want_toast, "%s: toast %r (%s)" % (key, want_toast, tm.text if tm else None))
        back = m.wait(r'frog2000: screen=games sys=gb sel=(\d+) key="([^"]*)"', 10, since=ex.line.idx)
        ok(back.group(2) == key, "%s: back on the same game (%s)" % (key, back.text))
        time.sleep(0.3)
        a = m.screendump("toast-%s.png" % key)
        pa = Image.open(a).convert("RGB").getpixel((160, 186))
        if want_toast:
            # the toast lasts 2 s of guest time; under -icount the guest
            # clock runs slower than the wall clock, so poll for its end
            gone = None
            t_end = time.monotonic() + 10
            while time.monotonic() < t_end:
                time.sleep(0.5)
                c = m.screendump("after-%s.png" % key)
                if not near(Image.open(c).convert("RGB").getpixel((160, 186)), WARN):
                    gone = m.elapsed() - back.wall
                    break
            # 2 s of guest time; -icount sleep=on,align=off lets the guest
            # clock run ahead of or behind the wall clock, so only a loose
            # wall window (the exact 2.0 s is the host test's virtual clock)
            ok(near(pa, WARN) and gone is not None and 1.5 <= gone <= 10,
               "%s: toast shown (y 186 WARN outline), gone %.1f s (wall) after the return"
               % (key, gone if gone is not None else -1))
        else:
            ok(not near(pa, WARN), "%s: no toast for status 0" % key)
    ok(seed_ok, "--batt=<frog_batt_seed>: the filtered value of the last batt marker")

    # held A across the return: one launch only; the loading card stays up while the player runs
    mk = m.mark()
    press(m, "down")
    m.wait(r'frog2000: screen=games sys=gb sel=6 key="sleep800"', 10, since=mk)
    time.sleep(0.2)
    mk = m.mark()
    m.hold(["a"])
    ln = m.wait(r'frog2000: launch sys=gb core=gambatte rom="[^"]*sleep800.gb"', 20, since=mk)
    time.sleep(0.3)
    card = m.screendump("loading-device.png")
    ex = m.wait(r"frog2000: player exit status=0", 20, since=ln.line.idx)
    time.sleep(1.5)
    m.release(["a"])
    time.sleep(0.5)
    n = len(m.find_all(r"frog2000: launch ", since=mk))
    ok(n == 1, "A held across the return does not relaunch (%d launches)" % n)
    im = Image.open(card).convert("RGB")
    ok(near(im.getpixel((160, 86)), PANEL) and near(im.getpixel((160, 84)), DIM),
       "loading card (240x72 PANEL at (40,84), DIM outline) on screen while the player runs (%s %s)"
       % (im.getpixel((160, 86)), im.getpixel((160, 84))))

    # missing player (Genesis: no frog2000-picodrive)
    press(m, "b")
    m.wait(r"frog2000: screen=systems sel=gb", 10)
    for want in ("gbc", "gba", "nes", "snes", "genesis"):
        mk = m.mark()
        press(m, "down")
        m.wait(r"frog2000: screen=systems sel=%s" % want, 10, since=mk)
    mk = m.mark()
    press(m, "a")
    m.wait(r'frog2000: screen=games sys=genesis sel=0 key="missing"', 10, since=mk)
    time.sleep(0.2)
    mk = m.mark()
    press(m, "a")
    ex = m.wait(r"frog2000: player exit (status|signal)=(\d+)", 20, since=mk)
    ok(ex.group(1) == "status" and ex.group(2) == "127", "missing player: %s" % ex.text)
    tm = m.find(r'frog2000: toast text="([^"]*)"', since=ex.line.idx)
    ok(tm is not None and tm.group(1) == table[127], "missing player toast %r" % (tm.group(1) if tm else None))
    ok(m.find(r"frog2000-test: standin run", since=mk) is None, "no player ran (execve failed in the vfork child)")

    # Benchmark entry
    time.sleep(2.2)
    press(m, "b")
    m.wait(r"frog2000: screen=systems sel=genesis", 10)
    mk = m.mark()
    press(m, "down")
    m.wait(r"frog2000: screen=systems sel=bench", 10, since=mk)
    mk = m.mark()
    press(m, "a")
    m.wait(r'frog2000: screen=bench sel=0 key="homebrew"', 10, since=mk)
    m.screendump("bench-list.png")
    time.sleep(0.2)
    mk = m.mark()
    press(m, "a")
    ln = m.wait(r'frog2000: launch bench job="([^"]*)"', 20, since=mk)
    argv, fds, tmp, _ = standin_run(m, ln.line.idx)
    ok(argv == ["/mnt/sd/bench/bin/frogbench-run", "/mnt/sd/bench/homebrew.fbench"],
       "frogbench-run argv %s" % argv)
    m.wait(r"frog2000: bench exit status=0", 20, since=ln.line.idx)
    m.wait(r'frog2000: screen=bench sel=0 key="homebrew"', 10, since=ln.line.idx)

    # CUTOFF: no ui.dat write
    m.qom_set("battery-raw", 165)
    b = m.wait(r"frog2000: batt raw=\d+ filt=\d+ pct=\d+ bars=\d+ level=cutoff", 90)
    ok(True, "launcher reaches CUTOFF: %s" % b.text)
    time.sleep(0.2)
    m.screendump("header-cutoff-device.png")
    press(m, "b")
    m.wait(r"frog2000: screen=systems sel=bench", 10)
    mk = m.mark()
    press(m, "down")
    m.wait(r"frog2000: screen=systems sel=gb", 10, since=mk)
    mk = m.mark()
    press(m, "a")
    m.wait(r'frog2000: screen=games sys=gb sel=6 key="sleep800"', 10, since=mk)
    mk = m.mark()
    press(m, "up")
    m.wait(r'frog2000: screen=games sys=gb sel=5 key="ok0"', 10, since=mk)
    time.sleep(0.2)
    mk = m.mark()
    press(m, "a")
    sk = m.wait(r"frog2000: ui\.dat skipped \(battery cutoff\)", 20, since=mk)
    ok(sk is not None, "CUTOFF launch skips the ui.dat write")
    ln = m.wait(r'frog2000: launch sys=gb core=gambatte rom="[^"]*ok0.gb"', 20, since=mk)
    argv, fds, tmp, _ = standin_run(m, ln.line.idx)
    ok(len(argv) == 6 and argv[5].startswith("--batt=") and int(argv[5][7:]) <= 172 * 256,
       "CUTOFF seed passed to the player: %s" % (argv[5] if len(argv) == 6 else argv))
    m.wait(r"frog2000: player exit status=0", 20, since=ln.line.idx)
    time.sleep(0.5)
    ok(m.find(r"Kernel panic|Oops|frog2000: init launcher-exit", since=0) is None,
       "no kernel panic, no oops, the launcher never exited")
    m.close(settle=0.5)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench/test/qemu_bench.py: the benchmark on the Frog2000 image under
the QEMU sf2000 board, with the real launcher, frogbench-run, the Frog2000
headless frogbench AND the real player in bench mode (docs/design.md §6.10, §8),
then box art decoded after that game ran (frog_image NOMMU budget).

What the OS stream's scenario s08 does not check, this does:
  - the results file holds results: "## summary jobs=3 ok=3 skipped=0
    failed=0", a hash=v2, frame_us and realtime_pct line per job
    (test/check_results.py, which s08 can use as well);
  - a player:gambatte job ran the real player under the real kernel, GE
    and vfork/execve (player_split and underruns=n/a lines), on a plain ROM
    and on a .zip, and printed the same hash=v2 line as the Frog2000 headless
    frogbench-gambatte-frog2000 job on the same ROM and frames;
  - back in the launcher after those games, art near the NOMMU decode
    budget decodes on the device (1200x1600 RGB PNG, 1.92 Mpx, about
    11.6 MB live in two order-11 blocks; 1024x1024 RGBA PNG) and art over
    it is refused without harm (2048x1024 RGBA: an 8 MiB block, refused
    before decoding; 1448x1448 RGB: 2.1 Mpx, refused by the live budget in
    the middle of the decode), then a small image still decodes.

Uses the QEMU harness library of the OS stream (test/qemu/
frogqemu.py, read only).  Boot image: $OUT/os/bisrv.asd, or a variant of
it with this tree's launcher.  Writes only under $OUT/bench/qemu-sys/.

Output: "qemu_bench: PASS|FAIL checks=<n> failures=<n>" (exit 0/1; 77 when
the boot image or a binary is missing).
"""
import os
import shutil
import subprocess
import sys
import time
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
FROG2000 = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(FROG2000, "test", "qemu"))
sys.path.insert(0, HERE)
import frogqemu as fq  # noqa: E402
import check_results  # noqa: E402

OUT = fq.OUT
D = os.path.join(OUT, "bench", "qemu-sys")
LAUNCHER = os.path.join(OUT, "launcher", "frog2000-launcher")
PLAYER = os.path.join(OUT, "player", "frog2000-gambatte")
RUN = os.path.join(OUT, "bench", "device", "frogbench-run")
FB = os.path.join(OUT, "bench", "device", "frogbench-gambatte-frog2000")
ROMS = os.environ.get("FROG2000_TEST_ROMS", FROG2000 + "/build/roms")
ICOUNT = os.environ.get("FROG2000_ICOUNT", "shift=1,sleep=on,align=off")
W, F = 60, 120

# (key, width, height, mode, expected art state)
ART = [
    ("art1 scan rgb 1200x1600", 1200, 1600, "RGB", "loaded"),
    ("art2 rgba 1024x1024", 1024, 1024, "RGBA", "loaded"),
    ("art3 rgba 2048x1024", 2048, 1024, "RGBA", "missing"),
    ("art4 rgb 1448x1448", 1448, 1448, "RGB", "missing"),
    ("art5 small 300x420", 300, 420, "RGB", "loaded"),
]

checks = 0
fails = []


def ok(cond, msg):
    global checks
    checks += 1
    print(("  ok   " if cond else "  FAIL ") + msg, flush=True)
    if not cond:
        fails.append(msg)
    return cond


def put(root, rel, data=b"", src=None, mode=0o644):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    if src:
        shutil.copyfile(src, p)
    else:
        with open(p, "wb") as f:
            f.write(data if isinstance(data, bytes) else data.encode())
    os.chmod(p, mode)


def make_art(path, w, h, mode, seed):
    """Row-constant colours (tiny PNG files, so the decode budget is spent
    on pixels, not on the file) with a frame and a diagonal."""
    from PIL import Image, ImageDraw
    im = Image.new(mode, (w, h))
    d = ImageDraw.Draw(im)
    for y in range(h):
        c = ((40 * seed + y // 4) % 256, (90 + y // 8) % 256, (200 - y // 6) % 256)
        d.line([(0, y), (w - 1, y)], fill=c + ((255,) if mode == "RGBA" else ()))
    d.line([(0, 0), (w - 1, h - 1)], fill=(255, 255, 0) + ((255,) if mode == "RGBA" else ()), width=5)
    d.rectangle([0, 0, w - 1, h - 1], outline=(255, 255, 255) + ((255,) if mode == "RGBA" else ()))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    im.save(path, optimize=True)


def art_error(shot, src_path):
    """Mean abs error (0-255) of the art box against the source fitted with PIL."""
    from PIL import Image
    src = Image.open(src_path).convert("RGB")
    s = min(144 / src.width, 192 / src.height)
    w, h = round(src.width * s), round(src.height * s)
    x0, y0 = 172 + (144 - w) // 2, 26 + (192 - h) // 2
    exp = src.resize((w, h), Image.BOX)
    im = Image.open(shot).convert("RGB")
    tot = 0
    for y in range(h):
        for x in range(w):
            tot += sum(abs(p - q) for p, q in zip(exp.getpixel((x, y)), im.getpixel((x0 + x, y0 + y))))
    return tot / (3.0 * w * h)


def sd_tree(root):
    if os.path.isdir(root):
        shutil.rmtree(root)
    for d in ("bios", "save", "system/cores", "system/bios", "system/ui", "system/fallback",
              "system/licenses", "bench/results"):
        os.makedirs(os.path.join(root, d))
    put(root, "system/frog2000-debug", "frog2000: markers on\n")
    put(root, "system/cores/frog2000-gambatte", src=PLAYER, mode=0o755)
    put(root, "bench/bin/frogbench-run", src=RUN, mode=0o755)
    put(root, "bench/bin/frogbench-gambatte-frog2000", src=FB, mode=0o755)
    tobu = open(os.path.join(ROMS, "gb", "tobu.gb"), "rb").read()
    put(root, "rom/gb/tobu.gb", tobu)
    with zipfile.ZipFile(os.path.join(root, "rom/gb/tobu zipped.zip"), "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("tobu.gb", tobu)
    for i, (key, w, h, mode, _) in enumerate(ART):
        put(root, "rom/gb/%s.gb" % key, ("Frog2000 art test ROM %s\n" % key) * 64)
        make_art(os.path.join(root, "rom/gb/art/%s.png" % key), w, h, mode, i + 1)
    put(root, "bench/qemu.fbench",
        "# bench/test/qemu_bench.py\n#!timeout=900\n#!hold=2\n"
        "frogbench-gambatte-frog2000 rom:gb/tobu.gb --frog2000 --warmup=%d --frames=%d\n"
        "player:gambatte rom:gb/tobu.gb --warmup=%d --frames=%d\n"
        "player:gambatte \"rom:gb/tobu zipped.zip\" --warmup=%d --frames=%d\n" % (W, F, W, F, W, F))


def boot_image():
    base = fq.FROG2000_ASD
    tmp = os.path.join(D, "asd-extract")
    shutil.rmtree(tmp, ignore_errors=True)
    subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, tmp],
                   capture_output=True)
    p = os.path.join(tmp, "usr/bin/frog2000-launcher")
    same = os.path.isfile(p) and open(p, "rb").read() == open(LAUNCHER, "rb").read()
    shutil.rmtree(tmp, ignore_errors=True)
    if same:
        return base, "the OS stream's image carries this launcher"
    out = os.path.join(D, "launcher.asd")
    fq.asd_variant(base, out, puts=[("/usr/bin/frog2000-launcher", LAUNCHER)])
    return out, "variant of %s with this tree's launcher" % base


def press(m, name):
    m.press(name, 120)
    time.sleep(0.12)


def body(m, run, sd):
    m.start()
    m.wait(r"frog2000: init launcher t_ms=", 180)
    s = m.wait(r"frog2000: screen=systems sel=(\S+)", 60)
    ok(s.group(1) == "gb", "boot to SYSTEMS on gb (%s)" % s.text)
    mk = m.mark()
    press(m, "down")
    m.wait(r"frog2000: screen=systems sel=bench", 10, since=mk)
    mk = m.mark()
    press(m, "a")
    m.wait(r'frog2000: screen=bench sel=0 key="qemu"', 10, since=mk)
    time.sleep(0.2)
    mk = m.mark()
    press(m, "a")
    ln = m.wait(r'frog2000: launch bench job="([^"]*)"', 20, since=mk)
    ok(ln.group(1).endswith("/bench/qemu.fbench"), "launch marker %s" % ln.text)
    t0 = time.monotonic()
    ex = m.wait(r"frog2000: bench exit (status|signal)=(\d+)", 1800, since=ln.line.idx)
    ok(ex.group(1) == "status" and ex.group(2) == "0",
       "frogbench-run exit 0 after %.0f s wall (%s)" % (time.monotonic() - t0, ex.text))
    m.wait(r'frog2000: screen=bench sel=0 key="qemu"', 20, since=ex.line.idx)
    # box art after the games ran: the decode budget on the real kernel
    press(m, "b")
    m.wait(r"frog2000: screen=systems sel=bench", 10, since=ex.line.idx)
    mk = m.mark()
    press(m, "down")
    m.wait(r"frog2000: screen=systems sel=gb", 10, since=mk)
    for i, (key, w, h, mode, want) in enumerate(ART):
        mk = m.mark()
        press(m, "a" if i == 0 else "down")
        a = m.wait(r'frog2000: screen=games sys=gb sel=%d key="%s" art=(loaded|missing)' % (i, key), 30, since=mk)
        ok(a.group(1) == want, "after the games: %s %s PNG %dx%d (%.2f Mpx): art=%s (want %s)"
           % (key, mode, w, h, w * h / 1e6, a.group(1), want))
        if want == "loaded" and a.group(1) == "loaded":
            time.sleep(0.4)
            shot = m.screendump("art-%d.png" % (i + 1))
            err = art_error(shot, os.path.join(sd, "rom/gb/art/%s.png" % key))
            ok(err < 8.0, "%s decoded on the device and presented through the GE: mean abs error %.2f "
               "vs the source fitted with PIL (box filter)" % (key, err))
        elif a.group(1) == "missing":
            time.sleep(0.4)
            m.screendump("art-%d.png" % (i + 1))
    time.sleep(0.5)
    ok(m.find(r"Kernel panic|Oops|frog2000: init launcher-exit|allocation (malloc|calloc)-failed", since=0) is None,
       "no kernel panic, no oops, the launcher never exited")
    m.close(settle=0.5)


def main():
    os.makedirs(D, exist_ok=True)
    for p in (LAUNCHER, PLAYER, RUN, FB, os.path.join(ROMS, "gb", "tobu.gb")):
        if not os.path.isfile(p):
            print("qemu_bench: SKIP missing %s (build launcher, player gambatte and bench first)" % p)
            sys.exit(77)
    if not os.path.isfile(fq.FROG2000_ASD):
        print("qemu_bench: SKIP no Frog2000 boot image %s" % fq.FROG2000_ASD)
        sys.exit(77)
    run = os.path.join(D, "run")
    shutil.rmtree(run, ignore_errors=True)
    os.makedirs(run)
    sd = os.path.join(D, "sd")
    sd_tree(sd)
    for key, w, h, mode, _ in ART:
        sz = os.path.getsize(os.path.join(sd, "rom/gb/art/%s.png" % key))
        ok(sz < 256 * 1024, "art file %s is small (%d bytes): the budget is spent on pixels" % (key, sz))
    asd, why = boot_image()
    print("boot image: %s (%s)" % (asd, why))
    img = fq.mkimg(os.path.join(D, "sd.img"), [sd], size="64M")
    m = fq.Machine(run, img, asd, icount=ICOUNT)
    try:
        body(m, run, sd)
    except fq.QemuError as ex:
        ok(False, "harness: %s: %s" % (type(ex).__name__, ex))
    finally:
        with open(os.path.join(run, "timeline.txt"), "w") as f:
            for ln in m.lines:
                if not ln.text.startswith("sf2000: storage-progress"):
                    f.write("%r\n" % ln)
        m.close()
    names = fq.ls(img, "/bench/results") or []
    got = [n for n in names if n.lower().startswith("qemu-001")]
    if ok(got, "results file /bench/results/qemu-001.txt written (%s)" % names):
        res = os.path.join(D, "results.txt")
        fq.pull(img, "/bench/results/" + got[0], res)
        text = open(res, errors="replace").read()
        for good, msg in check_results.check(text, jobs=3, require_twin=False):
            ok(good, "check_results: " + msg)
        r = check_results.parse(text)
        hs = {}
        for j in r["jobs"]:
            for x in j["body"]:
                if x.startswith("hash=v2 "):
                    hs[j["n"]] = x
        ok(len(hs) == 3 and hs[1] == hs[2] == hs[3],
           "the player on tobu.gb and on the zip print the Frog2000 headless job's hash=v2 line (%s)"
           % sorted(set(hs.values())))
        for n in (2, 3):
            body_ = r["jobs"][n - 1]["body"] if len(r["jobs"]) >= n else []
            ok(any(x.startswith("player_split run_us=") for x in body_) and "underruns=n/a" in body_,
               "job %d is the real player's bench output (player_split, underruns=n/a)" % n)
    print("qemu_bench: %s checks=%d failures=%d" % ("PASS" if not fails else "FAIL", checks, len(fails)))
    for f in fails:
        print("  failed: " + f)
    sys.exit(0 if not fails else 1)


if __name__ == "__main__":
    main()

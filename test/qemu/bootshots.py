# SPDX-License-Identifier: MIT
"""bootshots: sample what the panel shows during a Frog2000 boot.

    s = BootSampler(m, outdir, period_ms=10)
    s.run(until=lambda: m.find(PATTERN, since=0), after_ms=300)
    s.timeline()        # [(guest ms since the first sample, backlight, class, frame)]

Every period_ms of guest time the VM is stopped, the guest clock (SoC
TIMER7), the 320x240 frame (QMP screendump) and the backlight (GPIO-R05,
active low) are read in that frozen instant, then the VM continues.  So the
sampling density is exact in guest time whatever the host load; a picture
shorter than period_ms can still fall between two samples.

Frames are classified:
  splash    exactly the Frog2000 splash (os/screen/mksplash.py,
            regenerated from the repository and expanded RGB565 -> RGB888 as
            the board model does)
  black     (nearly) all pixels black: no picture yet
  magenta   the board model's VPO background (0x800080), shown while the
            RGB scanout is not latched (the panel handoff)
  console   frog2k sf2000-screen's kmsg console (its background colour
            rgb565(0,2,3) dominates)
  error     frog2000-init's red error screen
  picture   anything else (the launcher, the placeholder's colour bars)
"""
import hashlib
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FROG2000 = os.path.dirname(os.path.dirname(HERE))
MKSPLASH = os.path.join(FROG2000, "os/screen/mksplash.py")
GPIO_R_OUT = 0x188000F4
R05 = 1 << 5


def expected_splash(outdir):
    """The splash as RGB bytes (320*240*3), regenerated from the repo."""
    from PIL import Image
    os.makedirs(outdir, exist_ok=True)
    h = os.path.join(outdir, "frog2000-splash.h")
    png = os.path.join(outdir, "splash-expected.png")
    subprocess.run([sys.executable, "-I", MKSPLASH, h, png], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return Image.open(png).convert("RGB").tobytes(), png


def classify(im, splash_rgb):
    raw = im.tobytes()
    if raw == splash_rgb:
        return "splash"
    n = im.size[0] * im.size[1]
    cs = im.getcolors(1 << 20) or []
    cs.sort(reverse=True)
    top_n, top = cs[0] if cs else (0, (0, 0, 0))
    share = top_n / float(n)
    dark = sum(k for k, c in cs if max(c) <= 8)
    if dark / float(n) > 0.995:
        return "black"
    if share > 0.9 and top == (128, 0, 128):
        return "magenta"
    if share > 0.5 and top == (0, 8, 24):
        return "console"
    if share > 0.5 and top[0] > 100 and top[1] < 40 and top[2] < 40:
        return "error"
    return "picture"


class BootSampler:
    def __init__(self, m, outdir, period_ms=10.0, splash_dir=None):
        self.m = m
        self.dir = os.path.join(outdir, "frames")
        os.makedirs(self.dir, exist_ok=True)
        self.period_us = int(period_ms * 1000)
        self.splash_rgb, self.splash_png = expected_splash(splash_dir or outdir)
        self.samples = []          # (guest_us, backlight, class, frame index)
        self.frames = {}           # sha1 -> (index, class, png path)
        self.t0 = None

    def backlight(self):
        r = self.m.hmp("xp /1wx 0x%x" % GPIO_R_OUT)
        try:
            v = int(r.split(":", 1)[1].split()[0], 16)
        except (IndexError, ValueError):
            return None
        return 0 if v & R05 else 1

    def sample(self):
        from PIL import Image
        tmp = os.path.join(self.dir, "cur.ppm")
        self.m.qmp("stop")
        try:
            t = self.m.guest_us()
            self.m.qmp("screendump", {"filename": tmp})
            bl = self.backlight()
        finally:
            self.m.qmp("cont")
        if self.t0 is None:
            self.t0 = t
        with open(tmp, "rb") as f:
            raw = f.read()
        h = hashlib.sha1(raw).hexdigest()
        if h not in self.frames:
            im = Image.open(tmp).convert("RGB")
            cls = classify(im, self.splash_rgb)
            idx = len(self.frames) + 1
            png = os.path.join(self.dir, "%03d-%s.png" % (idx, cls))
            im.save(png)
            self.frames[h] = (idx, cls, png)
        idx, cls, png = self.frames[h]
        self.samples.append((t, bl, cls, idx))
        return t, bl, cls

    def run(self, until, after_ms=300.0, wall_timeout=900.0, guest_limit_ms=30000.0):
        """Samples every period until until() is true, then for after_ms
        more of guest time.  Returns the guest time (us) until() became
        true, or None if it did not within guest_limit_ms of guest time
        (or wall_timeout host seconds, or QEMU exited)."""
        end = time.monotonic() + wall_timeout
        nxt = None
        t_hit = None
        while time.monotonic() < end:
            if not self.m.alive():
                break
            g = self.m.guest_us()
            if nxt is None:
                nxt = g
            if g < nxt:
                time.sleep(min(0.005, max(0.001, (nxt - g) / 1e6 / 4)))
                continue
            t, bl, cls = self.sample()
            nxt = max(nxt + self.period_us, t)
            if t_hit is None and t - self.t0 > guest_limit_ms * 1000:
                return None
            if t_hit is None and until():
                t_hit = t
            if t_hit is not None and t - t_hit >= after_ms * 1000:
                return t_hit
        return t_hit

    def lit_other(self):
        """True once the latest sample is lit and neither black nor the
        splash: the first picture after the boot splash."""
        return bool(self.samples) and self.samples[-1][1] == 1 and \
            self.samples[-1][2] not in ("splash", "black")

    def timeline(self):
        """[(ms since the first sample, backlight, class, frame)]"""
        return [((t - self.t0) / 1000.0, bl, cls, idx) for t, bl, cls, idx in self.samples]

    def segments(self):
        """Runs of equal (backlight, class): [(from_ms, to_ms, bl, cls, frame)]."""
        out = []
        for ms, bl, cls, idx in self.timeline():
            if out and out[-1][2] == bl and out[-1][3] == cls:
                out[-1][1] = ms
            else:
                out.append([ms, ms, bl, cls, idx])
        return [tuple(x) for x in out]

    def write(self, path):
        with open(path, "w") as f:
            f.write("# guest ms since the first sample (about power-on), backlight (1 on), "
                    "class, frame; one line per change\n")
            for a, b, bl, cls, idx in self.segments():
                f.write("%9.1f-%9.1f  bl=%s  %-8s frame %03d\n" % (a, b, bl, cls, idx))

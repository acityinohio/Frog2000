#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tearsim.py: a film of the tear check, as a phone would take it.

    tearsim.py OUT.mp4 --offset LINES [--fps 60|240] [--exposure S] [--step S]
               [--system gb|nes|snes] [--panel HZ] [--late] [--size WxH]
               [--shake PX] [--noise SIGMA] [--lcd MS] [--seed N]
               [--cut left|right|top|bottom|SHARE,...] [--turn 0|90|180|270]
               [--file-fps FPS] [--gain G] [--drop N] [--lead S]

The glass: the stream writes the panel's memory in rows at the game's rate,
the panel scans it in columns at its own (59.2 Hz), and every page is made by
the console's own code (lib/src/frog_follow.c, compiled for this computer).
The picture on the glass starts LINES stream lines later than that code
thinks: the hidden constant that tearfilm.py is to find again.  --late: every
page is shown one stream frame later than the code thinks.
The camera: a rolling shutter over 4 ms, the exposure time (default half a
frame), pixels of the panel that need --lcd ms to change, a slanted view, a
shaking hand, noise, H.264.  A --size that is higher than wide is a phone held
upright.  --cut right=0.1: a tenth of the screen's width lies outside the
film (corner=0.1: of the lower right corner only).  --file-fps: the rate the
file is played at (a slowed-down film).  --gain: over-exposed, as in a dark
room.  --drop N: every Nth picture is missing.
Needs numpy, gcc and ffmpeg.
"""
import argparse
import ctypes as ct
import os
import subprocess
import sys
import tempfile

import numpy as np

import tearfilm as TF

HERE = os.path.dirname(os.path.abspath(__file__))
LIB = os.path.join(HERE, "..", "..", "lib")
MHZ = 459.0                     # Count ticks per us
PX = 51.0 / MHZ
SYSTEMS = TF.SYSTEMS


class Cfg(ct.Structure):
    _fields_ = [("px_q8", ct.c_uint32), ("tw_q8", ct.c_uint32), ("frame_q8", ct.c_uint32),
                ("tp_q8", ct.c_uint32), ("lines", ct.c_uint16), ("strip", ct.c_uint8),
                ("rev", ct.c_uint8), ("trim", ct.c_int16)]


class Rect(ct.Structure):
    _fields_ = [("x", ct.c_int16), ("y", ct.c_int16), ("w", ct.c_int16), ("h", ct.c_int16),
                ("frame", ct.c_uint32)]


class Page(ct.Structure):
    _fields_ = [("write_no", ct.c_uint32), ("k0", ct.c_uint32), ("g", ct.c_uint32 * 4),
                ("n", ct.c_uint8), ("plain", ct.c_uint8), ("rects", ct.c_uint16), ("r", Rect * 121)]


def follow_lib():
    d = tempfile.mkdtemp(prefix="tearsim")
    so = os.path.join(d, "follow.so")
    subprocess.check_call(["gcc", "-O2", "-shared", "-fPIC", "-I" + LIB + "/include",
                           LIB + "/src/frog_follow.c", "-o", so])
    L = ct.CDLL(so)
    os.unlink(so)
    os.rmdir(d)
    return L


class Glass:
    """Which game frame every pixel of every refresh of the panel shows."""

    def __init__(self, a):
        self.h, self.v = SYSTEMS[a.system]
        self.tw = self.h * PX
        self.Tf = self.v * self.tw
        self.Tp = 1e6 / a.panel
        self.tp = self.Tp / 344
        self.off, self.late, self.L = a.offset * self.tw, int(a.late), follow_lib()
        self.rng = np.random.default_rng(a.seed)
        self.s0 = self.rng.uniform(0, self.Tp)          # panel phase
        self.f = ct.create_string_buffer(4096)
        c = Cfg(51 << 8, int(self.h * 51) << 8, int(self.h * 51 * self.v) << 8,
                int(self.tp * MHZ * 256), 344, 8, 1, 0)
        self.trim_at = Cfg.trim.offset
        self.L.frog_follow_init(self.f, ct.byref(c), 0)
        self.n = -1
        self.age = {}
        self.y, self.x = np.mgrid[0:240, 0:320].astype(np.float32)
        self.ry = self.off + 46 * self.tw + self.y * self.tw + self.x * PX
        self.warm = 60
        for _ in range(self.warm):
            self.write(0, False)

    def tick(self, us):
        return ct.c_uint32(int(round(us * MHZ)) & 0xFFFFFFFF)

    def write(self, trim, off):
        """Compose the page of the next stream frame, as the console does: a
        scan line read in the sync before it, half a line of noise."""
        L, f = self.L, self.f
        self.n += 1
        n, e = self.n, self.n * self.Tf
        L.frog_follow_tick(f, self.tick(e))
        t = e + 6 * self.tw
        line = ((t - self.s0) % self.Tp) / self.tp
        g = int(line)
        L.frog_follow_read(f, self.tick(t), g if 13 < g <= 332 else 1)
        ct.c_int16.from_buffer(f, self.trim_at).value = trim
        p = Page()
        L.frog_follow_compose(f, self.tick(e + self.Tf), n + 1, n, int(off), ct.byref(p))
        L.frog_follow_kept(f, n, 1)
        L.frog_follow_commit(f, ct.byref(p), n + 1)
        a = np.zeros((240, 320), np.int8)
        for r in p.r[:p.rects]:
            a[r.y:r.y + r.h, r.x:r.x + r.w] = n - r.frame
        self.age[n + 1] = a                             # the page of write n + 1
        self.age.pop(n - 8, None)
        return p.plain

    def ready(self, k):
        """Writes needed before refresh k can be drawn."""
        return int((self.s0 + (k + 1) * self.Tp + 13 * self.tp) // self.Tf) + 1

    def refresh(self, k):
        """Game frame number per pixel of refresh k; the time column x is lit."""
        t = self.s0 + k * self.Tp + (13 + 319 - self.x) * self.tp
        n = np.floor((t - self.ry) / self.Tf).astype(np.int32) - self.late
        out = np.empty((240, 320), np.int32)
        for w in np.unique(n):
            m = n == w
            out[m] = w - 1 - self.age[int(w)][m]
        return out


def picture(fr, step, label, base):
    """The test picture whose pixels are of the game frames fr."""
    k = fr - base
    bars = TF.bars()[(np.arange(320)[None, :] + TF.SPEED * k) % TF.PERIOD].astype(np.float32)
    out = TF.overlay(bars, k, step, label)
    # something of its own for every step, about where the big number is
    n = np.random.default_rng(step).random((4, 6)) > 0.5
    out[12:60, 16:88] = 0.8 * np.kron(n, np.ones((12, 12)))
    return out


def film(a, steps, out):
    g = Glass(a)
    W, H = a.size
    rng = np.random.default_rng(a.seed + 1)
    ff = subprocess.Popen(["ffmpeg", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "gray", "-s", "%dx%d" % (W, H),
                           "-r", str(a.file_fps or a.fps), "-i", "-", "-c:v", "libx264", "-preset", "ultrafast", "-crf", "23", "-pix_fmt", "yuv420p", out],
                          stdin=subprocess.PIPE)
    cam_T = 1e6 / (a.fps * (1 + 3e-4))
    expo = (a.exposure or 0.5 / a.fps) * 1e6
    # the screen in the film: a slanted view that fills most of the picture
    q = np.array([[.06, .05], [.95, .03], [.93, .96], [.05, .94]]) - 0.5
    w = min(W, H * 4 / 3.0) if a.turn % 180 == 0 else min(H, W * 4 / 3.0)
    q = q * [w, w * 0.75] + rng.uniform(-4, 4, (4, 2))
    ang = np.radians(a.turn + a.tilt)
    q = q @ np.array([[np.cos(ang), np.sin(ang)], [-np.sin(ang), np.cos(ang)]]) + [W / 2.0, H / 2.0]
    if a.cut:
        side, share = a.cut.split("=")
        share = float(share)
        if side == "corner":            # only the corner: turned a little, then moved
            q += [W - q[2, 0] + share * w, 0]
        else:
            q += {"right": [W - q[1:3, 0].mean() + share * w, 0], "left": [-q[[0, 3], 0].mean() - share * w, 0],
                  "bottom": [0, H - q[2:, 1].mean() + share * w * .75], "top": [0, -q[:2, 1].mean() - share * w * .75]}[side]
    inv = TF.homography(q, TF.CORNERS)
    cy, cx = np.mgrid[0:H, 0:W].astype(np.float32)
    base = g.n + 1
    t0 = base * g.Tf + 50000.0
    t_end = t0 + a.step * 1e6 * len(steps) + 1e5
    k = int((t0 - g.s0) // g.Tp) - 3
    lit = None
    shots, light = [], {}
    gate = (13 + 319 - np.arange(320)) * g.tp
    for _ in range(int(a.lead * a.fps)):                # a still picture before the check
        o = np.full((H, W), 12.0)
        o[H // 3:H // 2, W // 4:W // 2] = 150
        ff.stdin.write(np.clip(o + rng.normal(0, a.noise, (H, W)), 0, 255).astype(np.uint8).tobytes())
    i = 0
    while t0 + i * cam_T < t_end:
        t = t0 + i * cam_T
        while g.s0 + k * g.Tp < t + 4000 + expo:
            while g.n < g.ready(k) + 1:
                s = min(len(steps) - 1, max(0, int((g.n * g.Tf - t0) / (a.step * 1e6))))
                g.write(steps[s][1] or 0, steps[s][1] is None or steps[s][0] in a.lost)
            fr = g.refresh(k)
            s = np.clip(((fr * g.Tf - t0) / (a.step * 1e6)).astype(int), 0, len(steps) - 1)
            s = int(np.bincount(s.ravel()).argmax())
            new = picture(fr, s + 1, steps[s][0], base)
            # light[k]: (when each column changes, from what, to what)
            old = lit if lit is not None else new
            light[k] = (g.s0 + k * g.Tp + gate, old, new)
            lit = new + (old - new) * np.exp(-g.Tp / (a.lcd * 1000.0))
            light.pop(k - 6, None)
            k += 1
        # rolling shutter: glass row y is seen from t + y / 240 * 4 ms on, for expo
        b0 = (t + np.arange(240) / 240.0 * 4000.0)[:, None]
        img = np.zeros((240, 320), np.float32)
        tau = a.lcd * 1000.0
        for j in sorted(light):
            on, old, new = light[j]
            lo = np.maximum(b0, on[None, :])
            hi = np.minimum(b0 + expo, on[None, :] + g.Tp)
            d = hi > lo
            if not d.any():
                continue
            lo, hi = lo - on[None, :], hi - on[None, :]
            w = np.where(d, hi - lo, 0)
            e = np.where(d, tau * (np.exp(-lo / tau) - np.exp(-hi / tau)), 0)
            img += (new * w + (old - new) * e).astype(np.float32)
        img /= expo
        sh = rng.normal(0, a.shake * 0.1, 2) if i else np.zeros(2)
        shots.append(sh)
        drift = np.sum(shots[-40:], axis=0) * 0.5 + a.shake * np.array(
            [np.sin(t / 7e5), np.cos(t / 9e5)])
        u, v = TF.project(inv, cx - drift[0], cy - drift[1])
        o = TF.sample(img, u, v, 0.0)
        fall = 1 - 0.25 * (((cx / W - .5) ** 2 + (cy / H - .5) ** 2) * 2)
        o *= a.gain
        o = 12 + 215 * (np.clip(o * fall, 0, 1) ** (1 / 2.2) if a.gamma else o * fall)
        o += rng.normal(0, a.noise, (H, W))
        if not a.drop or i % a.drop != a.drop - 1:
            ff.stdin.write(np.clip(o, 0, 255).astype(np.uint8).tobytes())
        i += 1
    ff.stdin.close()
    if ff.wait():
        sys.exit("tearsim: ffmpeg failed")
    return q


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--offset", type=float, required=True)
    ap.add_argument("--fps", type=float, default=60)
    ap.add_argument("--exposure", type=float, default=0)
    ap.add_argument("--step", type=float, default=TF.STEP_S)
    ap.add_argument("--system", default="snes", choices=sorted(SYSTEMS))
    ap.add_argument("--panel", type=float, default=59.2)
    ap.add_argument("--late", action="store_true")
    ap.add_argument("--lost", default="", help="steps whose pieces never reach the page (A, B)")
    ap.add_argument("--size", default="640x480", type=lambda s: tuple(int(x) for x in s.split("x")))
    ap.add_argument("--shake", type=float, default=1.0)
    ap.add_argument("--noise", type=float, default=4.0)
    ap.add_argument("--lcd", type=float, default=6.0)
    ap.add_argument("--cut", help="SIDE=SHARE")
    ap.add_argument("--turn", type=int, default=0)
    ap.add_argument("--tilt", type=float, default=0.0, help="degrees")
    ap.add_argument("--file-fps", type=float, default=0)
    ap.add_argument("--gain", type=float, default=1.0)
    ap.add_argument("--lead", type=float, default=0, help="seconds before the check")
    ap.add_argument("--drop", type=int, default=0)
    ap.add_argument("--linear", dest="gamma", action="store_false")
    ap.add_argument("--seed", type=int, default=1)
    a = ap.parse_args()
    q = film(a, TF.steps(), a.out)
    print("corners " + ",".join("%.0f" % v for v in q.ravel()))


if __name__ == "__main__":
    main()

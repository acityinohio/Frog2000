#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tearfilm.py: reads a film of Omni-Bench's tear check (player/tearcheck.c).

    tearfilm.py FILM [--corners x,y,x,y,x,y,x,y] [--system gb|nes|snes]
                [--start S] [--seconds S] [--every N] [--width PX] [--now TRIM]

The test picture is vertical bars that jump 8 pixels to the LEFT every game
frame.  Where a page of Follow was cut in the wrong place, a slanted band of
the glass shows the game frame before or after: its bars stand 8 pixels
aside.  Each step of the check moves the cut by 4 lines, that is 4 pixels.

For every picture of the film: the screen is found and straightened, the game
frame is read off the bars, and for every slanted line x + k * y = c the
average game frame shown there is fitted (the glass and the exposure mix two
or three).  The seam wanders at a fixed speed, so all pictures of a step are
laid over each other along it.  What is left is the band: its area is its
width in pixels, its sign the side.  Over the steps the width is a V; its foot
is the offset between the reckoning and the glass: the trim to build in.

The last two steps are not in that fit: A and B have the trim of step 7 and
other ways to draw the pages (A: round 7's single engine list).  A whole-picture
tear there that step 7 does not have means that A's or B's pieces were lost.

The film may be upright or turned, start long before the check, and be slowed
down (only the pictures count, not the file's rate; dropped pictures are
noticed by the game frames).  One edge or corner of the screen may be outside
the film: the console's screen is 4:3 and the bars say how wide it is.  When
the step code in the lower right corner cannot be seen, the steps are told
apart by the big number changing, and OFF by its tear.

--corners: the screen's corners in the film (upper left, upper right, lower
right, lower left as the picture is read; they may lie outside it) when they
are not found.
Needs numpy and ffmpeg.
"""
import argparse
import re
import subprocess
import sys

import numpy as np

# ---- the picture: the twin of player/tearcheck.c (tearcheck_test.py) ----
PERIOD, SPEED = 2048, 8         # pixels; pixels a game frame, to the left
WARN_S, STEPS, STEP_LINES, STEP_S = 2.0, 16, 4, 4.5
FITTED = 14                     # OFF and the numbers; then A, B
CORNERS = np.array([[0, 0], [320, 0], [320, 240], [0, 240]], float)
PLATE = (0, 0, 104, 72)         # x, y, w, h: the number
STRIP = (208, 208, 112, 32)     # frame counter and step code
MARKS = ((304, 0), (0, 224))    # 16 x 16, white 8 x 8 on black
# the stream's pixels and lines, per system (frog_screen_follow_total())
SYSTEMS = {"gb": (458, 329), "nes": (487, 308), "snes": (447, 336)}
DARK, LIGHT = 0.02, 0.80        # luminance, for the simulation


def bars():
    """1 where the bar is light."""
    out, r, x, on = np.zeros(PERIOD, np.uint8), 1, 0, 0
    while x < PERIOD:
        r = (r * 1103515245 + 12345) & 0xFFFFFFFF
        w = 16 + (r >> 16) % 29
        if PERIOD - x - w < 16:
            w = PERIOD - x
        out[x:x + w] = on
        on ^= 1
        x += w
    return out


def steps(now=0):
    """[(what the screen says, trim in half lines or None = tear fix off)]"""
    return [("OFF", None)] + [("%d" % (i + 1), now + (i - 6) * 2 * STEP_LINES) for i in range(13)] + [
        ("A", now), ("B", now)]


def cells(frame, step):
    """[(x, y, on)] of the strip: 11 x 10 pixels each."""
    g = (frame & 255) ^ ((frame & 255) >> 1)
    b = [(g >> (7 - i)) & 1 for i in range(8)]
    s = [(step >> (3 - i)) & 1 for i in range(4)]       # step 16: 0
    s += [sum(s) & 1, 1, 0, 1]
    return [(212 + 13 * i, 212, b[i]) for i in range(8)] + [(212 + 13 * i, 226, s[i]) for i in range(8)]


def overlay(img, frames, step, _label=None):
    """The fixed parts over the bars; frames: the game frame number per pixel."""
    out = DARK + (LIGHT - DARK) * img
    x, y, w, h = PLATE
    out[y:y + h, x:x + w] = 0
    out[12:60, 16:88] = 0.35            # about what the digits are
    x, y, w, h = STRIP
    out[y:y + h, x:x + w] = 0
    f = frames[y:y + h, x:x + w]
    for n in np.unique(f):
        for cx, cy, on in cells(int(n), step):
            m = f[cy - y:cy - y + 10, cx - x:cx - x + 11] == n
            out[cy:cy + 10, cx:cx + 11][m] = float(on)
    for x, y in MARKS:
        out[y:y + 16, x:x + 16] = 0
        out[y + 4:y + 12, x + 4:x + 12] = 1
    return out.astype(np.float32)


# ---- geometry ----
def homography(src, dst):
    """3 x 3 that takes the points src to dst."""
    A = []
    for (x, y), (u, v) in zip(src, dst):
        A.append([x, y, 1, 0, 0, 0, -u * x, -u * y, -u])
        A.append([0, 0, 0, x, y, 1, -v * x, -v * y, -v])
    return np.linalg.svd(np.array(A, float))[2][-1].reshape(3, 3)


def project(H, x, y):
    w = H[2, 0] * x + H[2, 1] * y + H[2, 2]
    return (H[0, 0] * x + H[0, 1] * y + H[0, 2]) / w, (H[1, 0] * x + H[1, 1] * y + H[1, 2]) / w


def sample(img, u, v, outside=None):
    """Bilinear; pixel i covers i to i + 1."""
    h, w = img.shape
    u, v = u - 0.5, v - 0.5
    x, y = np.clip(np.floor(u), 0, w - 2).astype(np.int32), np.clip(np.floor(v), 0, h - 2).astype(np.int32)
    a, b = np.clip(u - x, 0, 1).astype(np.float32), np.clip(v - y, 0, 1).astype(np.float32)
    i = y * w + x
    p = img.ravel()
    o = (p[i] * (1 - a) + p[i + 1] * a) * (1 - b) + (p[i + w] * (1 - a) + p[i + w + 1] * a) * b
    if outside is not None:
        o = np.where((u < -1) | (v < -1) | (u > w) | (v > h), np.float32(outside), o)
    return o


def line_fit(t, s):
    """s = a + b t through most of the points."""
    rng, best = np.random.default_rng(1), None
    for _ in range(300):
        i, j = rng.choice(len(t), 2, replace=False)
        if abs(t[i] - t[j]) * 4 < t.max() - t.min():
            continue
        q = (s[j] - s[i]) / (t[j] - t[i])
        n = np.abs(s - s[i] - q * (t - t[i])) < 1.5
        if best is None or n.sum() > best.sum():
            best = n
    b, a = np.polyfit(t[best], s[best], 1)
    return a, b


def find_screen(shots):
    """The corners of the area that moves, in the order they have in the film,
    and which edge (0 top, 1 right, 2 bottom, 3 left) had to be guessed because
    it is outside the film; (None, None) when nothing like a screen moves."""
    s = np.std(shots, axis=0)
    k = np.ones(5) / 5
    s = np.apply_along_axis(lambda r: np.convolve(r, k, "same"), 1, s)
    s = np.apply_along_axis(lambda r: np.convolve(r, k, "same"), 0, s)
    on = s > max(0.4 * np.percentile(s, 97), 4)
    H, W = on.shape
    r, c = on.sum(1), on.sum(0)
    r, c = np.nonzero(r > 0.5 * np.percentile(r, 98))[0], np.nonzero(c > 0.5 * np.percentile(c, 98))[0]
    if on.sum() < 0.02 * W * H or min(len(r), len(c)) < 40 or max(len(r), len(c)) > 3 * min(len(r), len(c)):
        return None, None
    ends = [(c, np.array([np.argmax(on[:, x]) for x in c], float), 0),
            (r, np.array([W - np.argmax(on[y][::-1]) for y in r], float), W),
            (c, np.array([H - np.argmax(on[:, x][::-1]) for x in c], float), H),
            (r, np.array([np.argmax(on[y]) for y in r], float), 0)]
    fit = []
    for t, e, border in ends:       # where the screen leaves the film is no edge
        n = np.abs(e - border) > 4
        fit.append(line_fit(t[n], e[n]) if n.sum() > 0.3 * len(t) else None)
    if fit.count(None) > 1:
        return None, None
    miss = fit.index(None) if None in fit else None

    def cross(v, h):            # x = a + b y, y = p + q x
        x = (v[0] + v[1] * h[0]) / (1 - v[1] * h[1])
        return np.array([x, h[0] + h[1] * x])
    q = [None if None in (v, h) else cross(v, h) for v, h in
         ((fit[3], fit[0]), (fit[1], fit[0]), (fit[1], fit[2]), (fit[3], fit[2]))]
    if miss is not None:        # straight on from the edge opposite, for now as long as that edge
        a, b = (miss + 3) % 4, (miss + 2) % 4           # corner beside corner miss; the one opposite
        far, near = miss, (miss + 1) % 4                # the two corners that are not seen
        n = np.linalg.norm(q[a] - q[b])
        for new, old, f in ((far, a, fit[(miss + 3) % 4]), (near, b, fit[(miss + 1) % 4])):
            d = np.array([1.0, f[1]] if miss in (1, 3) else [f[1], 1.0])
            q[new] = q[old] + d / np.linalg.norm(d) * n * (1 if miss in (1, 2) else -1)
    return np.array(q), miss


def place_screen(shots, h, v, k):
    """The corners as the picture is read: the turn, and the length of an edge
    that leaves the film, are those that fit the bars best."""
    q, miss = find_screen(np.array([im[::2, ::2] for im in shots], np.float32))
    if q is None:
        return None
    q, best = q * 2.0, None
    some = [im.astype(np.float32) for im in shots[::max(1, len(shots) // 6)]]
    for turn in range(4):
        full = 1.0
        if miss is not None:        # the film's edge miss is the picture's edge miss - turn
            full = 4 / 3.0 if (miss - turn) % 2 else 3 / 4.0
        for z in ([1.0] if miss is None else np.arange(0.76, 1.33, 0.02)):
            p = q.copy()
            if miss is not None:
                for new, old in ((miss, (miss + 3) % 4), ((miss + 1) % 4, (miss + 2) % 4)):
                    p[new] = q[old] + (q[new] - q[old]) * full * z
            p = np.roll(p, -turn, axis=0)
            R = Reader(p, h, v, k)
            m = float(np.mean([R.frame_of(R.rect(im))[1] for im in some]))
            if best is None or m > best[0]:
                best = (m, p, turn, miss)
    return best


# ---- one picture of the film ----
J = np.arange(-3, 3)            # the game frames that one picture can hold


class Reader:
    def __init__(self, corners, h, v, tw_tp=1.0):
        b = bars().astype(np.float32)
        self.B = np.stack([np.roll(b, -SPEED * f)[:320] for f in range(256)])   # [frame, x]
        self.Bc = self.B - self.B.mean(1, keepdims=True)
        self.Bc /= np.linalg.norm(self.Bc, axis=1, keepdims=True)
        self.y, self.x = (np.mgrid[0:240, 0:320] + 0.5).astype(np.float32)
        self.H = homography(CORNERS, corners)
        free = np.ones((240, 320), bool)
        for x, y, w, hh in (PLATE, STRIP) + tuple((x, y, 16, 16) for x, y in MARKS):
            free[max(0, y - 2):y + hh + 2, max(0, x - 2):x + w + 2] = False
        free[:3], free[-3:], free[:, :3], free[:, -3:] = False, False, False, False
        self.free = free
        self.k = tw_tp
        self.bw = 4.0
        c = self.x + self.k * self.y
        self.nb = int((320 + 240 * self.k) / self.bw) + 1
        self.idx = np.nonzero(free.ravel())[0]
        self.bin = (c.ravel()[self.idx] / self.bw).astype(np.int64)
        self.col = np.tile(np.arange(320), 240)[self.idx]
        self.c = (np.arange(self.nb) + 0.5) * self.bw
        m = overlay(np.zeros((240, 320), np.float32), np.zeros((240, 320), int), 0)
        self.static, self.isstatic = m, ~free
        x, y, w, hh = STRIP
        self.isstatic[y:y + hh, x:x + w] = False        # its cells change
        x, y, w, hh = PLATE
        self.isstatic[y + 4:y + hh - 4, x + 4:x + w - 4] = False   # the digits
        self.f0 = None

    def rect(self, img, H=None):
        u, v = project(self.H if H is None else H, self.x, self.y)
        h, w = img.shape
        self.seen = (u > 1) & (v > 1) & (u < w - 1) & (v < h - 1)
        return sample(img, u, v)

    def frame_of(self, r):
        """The game frame (mod 256) most of the picture shows."""
        free = (self.free & self.seen)[76:204]
        n = free.sum(0)
        p = np.where(free, r[76:204], 0).sum(0) / np.maximum(n, 1)
        n = n > 20
        n[:4], n[316:] = False, False
        if n.sum() < 160:
            return 0, 0.0
        p, b = p[n] - p[n].mean(), self.Bc
        if n.sum() < 312:
            b = self.B[:, n] - self.B[:, n].mean(1, keepdims=True)
            b /= np.linalg.norm(b, axis=1, keepdims=True)
            s = b @ p
        else:
            s = b[:, n] @ p
        f = int(np.argmax(s))
        return f, float(s[f] / (np.linalg.norm(p) + 1e-9))

    def fit(self, r, f0, bins=True):
        """Weights of the game frames f0 + J, for every slanted line (or for
        the whole picture), and the level of the dark bars."""
        X = [np.ones(len(self.idx), np.float32)] + [self.B[(f0 + j) % 256][self.col] for j in J]
        Y = r.ravel()[self.idx]
        n, see = len(X), self.seen.ravel()[self.idx].astype(np.float32)
        b = self.bin if bins else np.zeros(len(self.idx), np.int64)
        nb = self.nb if bins else 1
        A, z = np.zeros((nb, n, n)), np.zeros((nb, n))
        for i in range(n):
            z[:, i] = np.bincount(b, X[i] * see * Y, nb)
            for j in range(i, n):
                A[:, i, j] = A[:, j, i] = np.bincount(b, X[i] * see * X[j], nb)
        cnt = A[:, 0, 0].copy()
        A += np.eye(n) * (np.maximum(cnt, 1) * 0.004)[:, None, None]
        return np.linalg.solve(A, z[..., None])[..., 0], cnt

    def track(self, img, r, f0, gain):
        """Move the straightening so that the fixed marks and the bars are in
        their places (8 numbers, least squares, on every third pixel)."""
        w = self.fit(r, f0, False)[0][0]
        lum = max(float(w[1:].sum()), 1e-3)
        m = sum(w[1 + i] * self.B[(f0 + j) % 256] for i, j in enumerate(J)) + w[0]
        model = np.where(self.free, m[None, :], self.static / LIGHT * lum + w[0]).astype(np.float32)
        gy, gx = np.gradient(r)
        use = (self.free | self.isstatic) & self.seen
        s = np.zeros_like(use)
        s[1::3, 1::2] = True
        s |= self.isstatic
        s &= use
        x, y = (self.x[s] - 160) / 160, (self.y[s] - 120) / 120
        gx, gy, d = gx[s], gy[s], (model - r)[s]
        d = np.clip(d, -0.5 * lum, 0.5 * lum)
        A = np.stack([gx, gx * x, gx * y, gy, gy * x, gy * y, gx * x * x + gy * x * y, gx * x * y + gy * y * y], 1)
        N = A.T @ A
        p = np.linalg.solve(N + np.eye(8) * N.trace() * 1e-4, A.T @ d) * gain
        X, Y = (CORNERS[:, 0] - 160) / 160, (CORNERS[:, 1] - 120) / 120
        dst = CORNERS + np.stack([p[0] + p[1] * X + p[2] * Y + p[6] * X * X + p[7] * X * Y,
                                  p[3] + p[4] * X + p[5] * Y + p[6] * X * Y + p[7] * Y * Y], 1)
        u, v = project(self.H, dst[:, 0], dst[:, 1])
        self.H = homography(CORNERS, np.stack([u, v], 1))
        return float(np.sqrt(np.mean((dst - CORNERS) ** 2)))

    def step_of(self, r):
        """The step's code; None when its cells are not in the film."""
        if not self.seen[212:238, 212:276].all():
            return None
        v = [r[y + 3:y + 7, x + 3:x + 8].mean() for x, y, _ in cells(0, 0)]
        lo, hi = v[14], (v[13] + v[15]) / 2
        if not self.seen[212:238, 212:316].all():       # its last cells are cut off: 1, 0, 1
            lo, hi = r[222:226, 212:276].mean(), np.percentile(r[self.seen], 85)
        bits = [int(x > (lo + hi) / 2) for x in v[8:13]]
        return bits[0] * 8 + bits[1] * 4 + bits[2] * 2 + bits[3] if (hi > lo * 1.2 + 5 and sum(bits) % 2 == 0) else -1


# ---- the film ----
def probe(path):
    t = subprocess.run(["ffmpeg", "-hide_banner", "-i", path], stderr=subprocess.PIPE).stderr.decode(errors="replace")
    v = next((l for l in t.splitlines() if "Video:" in l), "")
    m = re.search(r"(\d{3,5})x(\d{3,5})", v)
    f = re.search(r"([\d.]+) fps", v)
    if not m:
        sys.exit("tearfilm: no video in %s" % path)
    w, h = int(m.group(1)), int(m.group(2))
    r = re.search(r"rotation of (-?[\d.]+)", t)
    if r and round(abs(float(r.group(1)))) % 180 == 90:
        w, h = h, w                     # ffmpeg turns it
    return w, h, float(f.group(1)) if f else 0


def film_size(path, a):
    w, h, _ = probe(path)
    W = min(w, a.width) // 2 * 2
    return W, int(round(h * W / w)) // 2 * 2


def read_film(path, a, crop=None):
    """The pictures; crop: x, y, w, h of the part that is wanted."""
    W, H = film_size(path, a)
    vf = "scale=%d:%d:flags=area" % (W, H)
    if crop:
        x, y, W, H = crop
        vf += ",crop=%d:%d:%d:%d:exact=1" % (W, H, x, y)
    cmd = ["ffmpeg", "-v", "error"]
    if a.start:
        cmd += ["-ss", str(a.start)]
    cmd += ["-i", path]
    if a.seconds:
        cmd += ["-t", str(a.seconds)]
    p = subprocess.Popen(cmd + ["-fps_mode", "passthrough", "-vf", vf, "-f", "rawvideo", "-pix_fmt", "gray", "-"],
                         stdout=subprocess.PIPE, bufsize=1 << 22)
    n = 0
    try:
        while True:
            b = p.stdout.read(W * H)
            if len(b) < W * H:
                break
            if n % a.every == 0:
                yield np.frombuffer(b, np.uint8).reshape(H, W)
            n += 1
    finally:
        p.kill()
        p.wait()


def look(path, a, k):
    """The corners: the first second or so of film in which bars move."""
    h, v = SYSTEMS[a.system]
    if a.corners:
        q = np.array([float(x) for x in a.corners.split(",")]).reshape(4, 2)
        return q * film_size(path, a)[0] / probe(path)[0]
    shots, best = [], None
    for i, im in enumerate(read_film(path, a)):
        if i % 4 == 0:
            shots.append(im)
        if len(shots) == 60:
            got = place_screen(shots, h, v, k)
            if got and (best is None or got[0] > best[0]):
                best = got
            if best and best[0] > 0.8:
                break
            shots = shots[30:]
    if not best or best[0] < 0.5:
        sys.exit("tearfilm: no moving bars found; give --corners")
    _, q, turn, miss = best
    print("the screen in the film: %s%s" % (("upright", "turned to the right", "upside down", "turned to the left")[turn],
          "" if miss is None else "; its %s edge is outside the film" % ("top", "right", "bottom", "left")[(miss - turn) % 4]))
    return q


def measure(path, a):
    """Per picture: game frame, step, average game frame along every slanted line."""
    h, v = SYSTEMS[a.system]
    px, tw = 1 / 9.0, h / 9.0
    tp = 1e6 / a.panel / 344
    q = look(path, a, tw / (tp + px))
    print("screen corners: " + " ".join("%.0f,%.0f" % tuple(p) for p in q))
    # only the part with the screen, and room for a shaking hand
    W, H = film_size(path, a)
    room = 0.08 * np.ptp(q, axis=0).max()
    x0, y0 = [int(max(0, x)) // 2 * 2 for x in q.min(0) - room]
    x1, y1 = [int(min(b, x)) // 2 * 2 for b, x in zip((W, H), q.max(0) + room)]
    q = q - [x0, y0]
    R = Reader(q, h, v, tw / (tp + px))
    rows, good = [], 0
    for i, im in enumerate(read_film(path, a, (x0, y0, x1 - x0, y1 - y0))):
        im = im.astype(np.float32)
        r = R.rect(im)
        f0, q0 = R.frame_of(r)
        if q0 > 0.5:
            for g in ((1.0, 1.0, 1.0, 0.7) if not good else (0.5,)):
                R.track(im, r, f0, g)
                r = R.rect(im)
            f0, q0 = R.frame_of(r)
            good += 1
        if q0 <= 0.5:
            continue
        s = R.step_of(r)
        s = -2 if s is None else s or STEPS
        x, y, pw, ph = PLATE
        plate = r[y:y + ph, x:x + pw].reshape(ph // 8, 8, pw // 8, 8).mean((1, 3)).ravel()
        w, cnt = R.fit(r, f0)
        t = w[:, 1:].sum(1)
        ok = (cnt > 60) & (t > 0.3 * np.median(t))
        m = np.where(ok, (w[:, 1:] * J).sum(1) / np.where(ok, t, 1), np.nan)
        rows.append((i, f0, s, q0, m, plate / max(np.percentile(r, 90), 1)))
    if len(rows) < 20:
        sys.exit("tearfilm: the bars of the tear check are not seen; give --corners")
    return R.c, rows


# ---- the band ----
class Fold:
    """The pictures of one step laid over each other along the seam."""

    def __init__(self, i, m, c, L):
        self.w = np.isfinite(m).astype(float)
        self.m = np.where(self.w > 0, m, 0)
        self.i, self.c, self.L = i, c, L
        self.n = int(round(L / 2.0))
        x = np.linspace(-1, 1, m.shape[1])
        self.X = np.stack([np.ones(len(x)), x, x * x])
        self.r = self.flat(self.m)

    def flat(self, y):
        """The rows less their own parabola (the time from one edge of the
        screen to the other); the fit is made on y."""
        X, w = self.X, self.w
        for _ in range(2):
            A = np.einsum("ti,ai,bi->tab", w, X, X) + np.eye(3) * 1e-6
            p = np.linalg.solve(A, np.einsum("ti,ai->ta", w * y, X)[..., None])[..., 0] @ X
            w = self.w * (np.abs(y - p) < 1.5)
        self.ok = w
        return self.m - p

    def __call__(self, seam, turns=0):
        """Mean over u = c - seam (one number per picture), 2 px a bin, from
        -L/2 on.  turns: fit the parabolas again without what was found."""
        u = (self.c[None, :] - np.asarray(seam)[:, None] + self.L / 2) % self.L
        k = np.minimum((u / self.L * self.n).astype(np.int64), self.n - 1)
        r = self.r
        for j in range(turns + 1):
            n = np.bincount(k.ravel(), self.ok.ravel(), self.n)
            p = np.bincount(k.ravel(), (r * self.ok).ravel(), self.n) / np.maximum(n, 1)
            if j < turns:
                r = self.flat(self.m - (p - p.mean())[k])
        return p


def saw(n):
    """What OFF looks like: one game frame's jump at the seam, u = 0."""
    u = (np.arange(n) + 0.5) / n - 0.5
    return np.where(u < 0, u + 0.5, u - 0.5)


def tear_of(p):
    """1: the whole picture right of the seam is a game frame older (OFF)."""
    t = saw(len(p))
    return float(p @ t / (t @ t))


def band_of(p, L):
    """Signed area of the band at u = 0, px x game frames; + when it shows the
    newer frame (the cut is too far left: the picture is later than thought)."""
    n = len(p)
    u = ((np.arange(n) + 0.5) / n - 0.5) * L
    far = (np.abs(u) > 48) & (np.abs(u) < 130)
    q = p - np.polyval(np.polyfit(u[far], p[far], 1), u)
    near = np.abs(u) < 40
    return float(q[near].sum() * L / n), q, u


def find_seam(off, L, rate):
    """(jump, place at picture 0, pixels a picture) of the seam while the tear
    fix is off: a jump of a whole game frame."""
    def t(c0, r):
        return tear_of(off(c0 + r * (off.i - i0))), c0, r
    i0 = off.i.mean()
    best = max(t(c0, r) for r in np.linspace(rate * 0.7, rate * 1.3, 61) for c0 in np.arange(0, L, 6))
    for d, e in ((3, .01), (1, .003), (.5, .001)):
        best = max(t(best[1] + x, best[2] * (1 + y)) for x in np.arange(-3, 4) * d for y in np.arange(-3, 4) * e)
    return best[0], best[1] - best[2] * i0, best[2]


def even_time(i, f):
    """The picture numbers, put right where the film lost or repeated some: the
    game frames run evenly."""
    rho = np.polyfit(i, f, 1)[0]
    e = f - rho * i
    e -= np.median(e)
    n = max(5, int(12 / max(rho, 0.05)))        # a dozen game frames to each side
    m = np.array([np.median(e[max(0, j - n):j + n + 1]) for j in range(len(e))])
    return i + m / rho if np.ptp(m) > 1.5 else i


def steps_by_number(i, f, plate, m, c, L, rate, Tf, step_s, say):
    """The step of every picture without its code: the big number changes every
    STEP_S seconds, and only OFF has the tear."""
    F = step_s * 1e6 / Tf
    best = None
    for at in np.arange(0, F, 1.0):
        g = np.floor((f - f[0] - at) / F).astype(int) + 1
        e = 0.0
        for j in range(g.max() + 1):
            p = plate[g == j]
            if len(p):
                e += float(((p - p.mean(0)) ** 2).sum())
        if best is None or e < best[0]:
            best = (e, g)
    g = best[1]
    jumps = {}
    for j in range(g.max() + 1):
        n = g == j
        if n.sum() >= 20 and np.ptp(f[n]) > 0.6 * F:
            jumps[j] = find_seam(Fold(i[n], m[n], c, L), L, rate)[0]
    off = max(jumps, key=jumps.get)
    say("the step code is not in the film: %d steps told apart by their number, OFF by its tear (%.2f, the next %.2f)"
        % (len(jumps), jumps[off], sorted(jumps.values())[-2] if len(jumps) > 1 else 0))
    s = g - off + 1
    return np.where((s < 1) | (s > STEPS), -1, s)


def analyse(c, rows, a, say=print):
    """The width of the band per step, and the offset they point to (lines)."""
    i = np.array([r[0] for r in rows], float)
    f = np.unwrap(np.array([r[1] for r in rows], float), period=256)
    s = np.array([r[2] for r in rows])
    s[1:-1] = np.where((s[1:-1] == s[:-2]) & (s[1:-1] == s[2:]), s[1:-1], np.where(s[1:-1] == -2, -2, -1))   # no lone misreading
    m = np.array([r[4] for r in rows])
    i = even_time(i, f)
    rho = np.polyfit(i, f, 1)[0]                        # game frames a picture
    h, v = SYSTEMS[a.system]
    Tf, tp = h * v / 9.0, 1e6 / a.panel / 344
    L = Tf / (tp + 1 / 9.0)                             # from seam to seam
    Tp = 344 * tp
    say("%d pictures, %.3f a game frame%s" % (len(i), 1 / rho, " (%.0f a second)" % (1e6 / Tf / rho)))
    rate = (Tp - Tf) / (tp + 1 / 9.0) * rho * Tf / Tp
    if (s == -2).mean() > 0.5:
        s = steps_by_number(i, f, np.array([r[5] for r in rows]), m, c, L, rate, Tf, a.step, say)
    folds = {}
    for k in range(1, STEPS + 1):
        n = s == k
        if k == STEPS and (s == 1).any():               # code 0: not the warning page
            n &= i > i[s == 1].max()
        if n.sum() >= 20:
            # the edges of a step belong to two of them
            n &= (i > i[n].min() + 2 / rho) & (i < i[n].max() - 2 / rho)
            folds[k] = Fold(i[n], m[n], c, L)
    if 1 not in folds:
        sys.exit("tearfilm: the part with the word OFF is not in the film (or its code in the lower right corner is not readable)")
    jump, c0, rate = find_seam(folds[1], L, rate)
    jump = tear_of(folds[1](c0 + rate * folds[1].i, 8))
    say("tear fix off: %.2f of a game frame from one side of the seam to the other%s"
        % (jump, "" if jump > 0.4 else " - TOO LITTLE, the seam is not found"))
    # from step to step the seam's true place, from the bands that show
    pol = np.array([rate, c0])
    pts = [(x, rate * x + c0, 1.0) for x in (folds[1].i.min(), folds[1].i.max())]
    out = {}
    for turn in range(2):
        for k in sorted(folds):
            F = folds[k]
            p = F(np.polyval(pol, F.i), 5)
            A, q, u = band_of(p, L)
            out[k] = (A, tear_of(p), len(F.i))
            if turn == 0 and 1 < k <= FITTED and abs(A) > 3:
                n = (np.abs(u) < 40) & (np.sign(q) == np.sign(A)) & (np.abs(q) > 0.15)
                if not n.any():
                    continue
                mid = float((u[n] * np.abs(q[n])).sum() / np.abs(q[n]).sum())
                x = F.i.mean()
                pts.append((x, np.polyval(pol, x) + mid + A / 2, 1.0))
                P = np.array(pts)
                pol = np.polyfit(P[:, 0], P[:, 1], 1 if len(pts) < 6 else 2)
    trims = {k: t for k, (_, t) in enumerate(steps(a.now), 1) if t is not None and k <= FITTED}
    ks = [k for k in out if k in trims]
    if len(ks) < 5:
        sys.exit("tearfilm: fewer than five steps in the film")
    t = np.array([trims[k] / 2.0 for k in ks])
    A = np.array([out[k][0] for k in ks])
    best = None
    for h0 in np.arange(t.min() - 2, t.max() + 2.01, 0.25):
        for d in np.arange(0, 3.6, 0.5):
            x = np.sign(t - h0) * np.maximum(0, np.abs(t - h0) - d)
            g = float((x * A).sum() / max((x * x).sum(), 1e-6))
            e = float(np.abs(np.clip(A - g * x, -8, 8)).mean())
            if g > 0 and (best is None or e < best[0]):
                best = (e, h0, d, g)
    if best is None:
        sys.exit("tearfilm: the band does not follow the steps")
    say("step  trim  pictures  band px  whole-picture tear")
    names = steps(a.now)
    for k in sorted(out):
        say("%4s  %4s  %8d  %+7.1f  %.2f" % (names[k - 1][0], "-" if k == 1 else names[k - 1][1], out[k][2],
            0 if k == 1 else out[k][0], out[k][1]))
    e, h0, d, g = best
    good = 0.5 < g < 1.6 and e < 2.5 and t.min() + 2 < h0 < t.max() - 2
    n = min(ks, key=lambda k: abs(trims[k] / 2.0 - h0))
    say("the picture is %+.2f lines from its reckoned place: trim %+d (cleanest step: %s)" % (h0, round(2 * h0), names[n - 1][0]))
    say("a line of trim moves the band by %.2f px, clean for +-%.1f lines, misfit %.1f px: %s"
        % (g, d, e, "good" if good else "DOUBTFUL"))
    for k in range(FITTED + 1, STEPS + 1):
        if k in out and FITTED // 2 + 1 in out:
            say("%s, another way to draw, against 7: %s" % (names[k - 1][0],
                "ITS PIECES ARE MISSING" if out[k][1] > out[FITTED // 2 + 1][1] + 0.3 else "the same"))
    if max(abs(out[k][1]) for k in ks) > 0.6:
        say("WARNING: steps with the whole-picture tear of OFF: the composed pages did not reach the glass there")
    return h0, good, out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("film")
    ap.add_argument("--corners")
    ap.add_argument("--system", default="snes", choices=sorted(SYSTEMS), help="the game that paces it (results: hv=)")
    ap.add_argument("--now", type=int, default=0, help="trim of step 7, half lines (results: now=)")
    ap.add_argument("--panel", type=float, default=59.2, help="refreshes a second")
    ap.add_argument("--start", type=float, default=0)
    ap.add_argument("--seconds", type=float, default=0)
    ap.add_argument("--every", type=int, default=1, help="use every Nth picture")
    ap.add_argument("--width", type=int, default=960)
    ap.add_argument("--step", type=float, default=STEP_S, help=argparse.SUPPRESS)      # tearsim's
    ap.add_argument("--keep", help=argparse.SUPPRESS)
    a = ap.parse_args()
    c, rows = measure(a.film, a)
    if a.keep:
        np.savez(a.keep, c=c, **{k: np.array([r[j] for r in rows]) for j, k in enumerate("ifsqmp")})
    return 0 if analyse(c, rows, a)[1] else 1


if __name__ == "__main__":
    sys.exit(main())

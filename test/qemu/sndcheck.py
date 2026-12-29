#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""sndcheck: helpers for the sound driver gates (s18_sndmodel, s19_sndsurvive).

The driver is exercised by bench/audiotest.c running in place of the
launcher (an ASD variant: /usr/bin/frog2000-launcher replaced), driven by a
script on the SD card.  What the board model's SND0 played is read from the
model's capture (machine property snd-capture, QEMU patch 0008): one 4-byte
record per rendered frame (int16 sample, flags, FADE volume) plus an event
log with stream segments, register writes and the exerciser's marks.

The exerciser's signal carries its position (frame n = 1000 + n % 16000),
so Capture.signal() says what is missing, repeated or inserted.

Everything here is about the MODEL: a pass says the driver does what
docs/design.md 6.5 says against the behaviours written into QEMU patch 0008, not
that the console plays.

Environment:
  FROG2000_SND_QEMU   QEMU binary with patch 0008 (default: frogqemu.QEMU)
  FROG2000_SND_ASD    boot image whose kernel is under test (default
                    common.ASD); its launcher is replaced by the exerciser
  FROG2000_SND_SYNC_ASD  boot image with an old fault put back on purpose
                    (default $OUT/os/test/snd-sync/bisrv.asd, SYNC_BUILD)
  FROG2000_SND_TOOL   the exerciser (default $OUT/bench/device/audiotest)

ceiling(), over_knee() and thd() are the output ceiling of the speaker
amplifier, applied offline (the model leaves the capture exact).
"""
import os
import re
import shutil
import subprocess
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import frogqemu as fq  # noqa: E402

OUT = fq.OUT
QEMU = os.environ.get("FROG2000_SND_QEMU", fq.QEMU)
ASD = os.environ.get("FROG2000_SND_ASD", os.environ.get("FROG2000_ASD", fq.FROG2000_ASD))
TOOL = os.environ.get("FROG2000_SND_TOOL", os.path.join(OUT, "bench/device/audiotest"))
# frog2k-linux's sound driver, with the hardware's sync mode as a fault to
# switch on (`sync_mode` 1, its default): s18_sndmodel, s19_sndsurvive
SYNC_ASD = os.environ.get("FROG2000_SND_SYNC_ASD", os.path.join(OUT, "os/test/snd-sync/bisrv.asd"))
SYNC_BUILD = ("os/build.sh --without-patch=0007 --extra-patch=test/qemu/snd_syncmode.patch "
              "--placeholder --name=snd-sync")
ICOUNT = os.environ.get("FROG2000_ICOUNT", "shift=1,sleep=on,align=off")

F_AMP, F_ESC, F_UNPUB, F_SEG, F_STANDBY = 1, 2, 4, 8, 16
SIG_BASE, SIG_MOD = 1000, 16000


F_FLOAT = 32         # QEMU patch 0010: T07 undriven while the frame played

# The analog ceiling after the FADE (from
# recordings [REC]): about -20.7 dBFS (+-3 dB) of full scale in the mono
# layout, 0.0555 per channel in the 2-channel one.  It is applied here,
# offline, to the capture's sample x FADE/255 (the model's records stay
# exact, so every other gate reads the same numbers as before).
CEIL_MONO = 0.092
CEIL_2CH = 0.0555
KNEE = 0.7


def ceiling(x, fade, ch=1):
    """What the speaker gets of full-scale-relative samples x (float array,
    -1..1) at FADE byte `fade` (scalar or array): C*tanh(x*fade/255/C)."""
    c = CEIL_MONO if ch == 1 else CEIL_2CH
    return c * np.tanh(np.asarray(x, dtype=np.float64) * (np.asarray(fade) / 255.0) / c)


def over_knee(x, fade, ch=1):
    """Samples whose level after the FADE is above KNEE x the ceiling."""
    c = CEIL_MONO if ch == 1 else CEIL_2CH
    return np.abs(np.asarray(x, dtype=np.float64) * (np.asarray(fade) / 255.0)) > KNEE * c


def thd(y, rate, f0):
    """Total harmonic distortion (ratio) of a steady sine y at f0 Hz
    (harmonics 2..9, Hann window)."""
    y = np.asarray(y, dtype=np.float64)
    y = y - y.mean()
    w = np.hanning(len(y))
    sp = np.abs(np.fft.rfft(y * w))
    bw = max(2, int(round(3 * len(y) / rate)))

    def band(f):
        k = int(round(f * len(y) / rate))
        return float(np.sqrt((sp[max(0, k - bw):k + bw + 1] ** 2).sum()))
    fund = band(f0)
    harm = np.sqrt(sum(band(f0 * h) ** 2 for h in range(2, 10) if f0 * h < rate / 2))
    return harm / fund if fund > 0 else float("inf")


class Fail(Exception):
    pass


def kv(text):
    """{key: value} of the key=value words of a line."""
    return dict(re.findall(r"(\w+)=(\S+)", text))


def has_model(qemu=None):
    """Does this QEMU have the cursor device model (patch 0008)?"""
    r = subprocess.run([qemu or QEMU, "-M", "sf2000,help"], capture_output=True, text=True)
    return "snd-variant" in r.stdout + r.stderr


def has_variant(name, qemu=None):
    """Does this QEMU's SND0 model know hostile variant `name`?"""
    r = subprocess.run([qemu or QEMU, "-M", "sf2000,help"], capture_output=True, text=True)
    return re.search(r"\b%s\b" % re.escape(name), r.stdout + r.stderr) is not None


def exerciser_asd(base, out, tool=None):
    """An ASD like `base` whose launcher is the exerciser."""
    os.makedirs(os.path.dirname(out), exist_ok=True)
    return fq.asd_variant(base, out, puts=[("/usr/bin/frog2000-launcher", tool or TOOL)])


def image(path, script):
    """A small SD image: markers on, the exerciser's script."""
    tree = path + ".tree"
    if os.path.isdir(tree):
        shutil.rmtree(tree)
    os.makedirs(os.path.join(tree, "system"))
    with open(os.path.join(tree, "system/frog2000-debug"), "w") as f:
        f.write("frog2000: markers on\n")
    with open(os.path.join(tree, "audiotest.txt"), "w") as f:
        f.write("\n".join(script) + "\n")
    fq.mkimg(path, [tree], size="64M")
    shutil.rmtree(tree)
    return path


class Capture:
    """The model's capture of one run."""

    def __init__(self, path):
        raw = np.fromfile(path, dtype=np.uint8)
        raw = raw[: len(raw) // 4 * 4].reshape(-1, 4)
        self.sample = raw[:, :2].copy().view("<i2").reshape(-1)
        self.flags = raw[:, 2]
        self.fade = raw[:, 3]
        self.n = len(self.sample)
        self.segs = []      # (offset, t_us, rate, ch)
        self.events = []    # (t_us, word, text)
        self.marks = {}     # name -> {"t": us, "stats": {}, "regs": {}}
        self.writes = []    # (t_us, size, addr, value, old, run)
        last = None
        with open(path + ".log") as f:
            for ln in f:
                p = ln.rstrip("\n").split(" ", 2)
                if len(p) < 2:
                    continue
                t, word, rest = int(p[0]), p[1], p[2] if len(p) > 2 else ""
                self.events.append((t, word, rest))
                if word == "seg":
                    d = kv(rest)
                    self.segs.append((int(d["off"]), t, int(d["rate"]), int(d["ch"])))
                elif word == "mark":
                    last = rest
                    self.marks[last] = {"t": t, "stats": {}, "regs": {}}
                elif word in ("stats", "regs") and last is not None:
                    self.marks[last][word] = kv(rest)
                elif word in ("w1", "w2", "w4"):
                    q = rest.split()
                    d = kv(rest)
                    self.writes.append((t, int(word[1]), int(q[0], 16), int(q[1], 16),
                                        int(d["old"], 16), int(d["run"])))

    def off(self, mark):
        """Capture offset (frames) at a mark."""
        return int(self.marks[mark]["stats"]["frames"])

    def stat(self, mark, key):
        return int(self.marks[mark]["stats"][key])

    def dstat(self, a, b, key):
        return self.stat(b, key) - self.stat(a, key)

    def times(self, a, b):
        """Time in us of each frame in [a, b)."""
        t = np.zeros(b - a)
        for i, (off, t_us, rate, _ch) in enumerate(self.segs):
            end = self.segs[i + 1][0] if i + 1 < len(self.segs) else self.n
            lo, hi = max(off, a), min(end, b)
            if lo < hi:
                t[lo - a:hi - a] = t_us + (np.arange(lo, hi) - off) * 1e6 / rate
        return t

    def signal(self, a, b):
        """What the speaker got of the exerciser's signal between capture
        offsets a and b.  Returns a dict:
          data        frames of signal rendered
          audible     ... with the amplifier on
          first, last signal index of the first and last frame
          skipped     signal frames never rendered (sum of forward jumps)
          repeats     backward jumps (a frame rendered again)
          zero_run_ms longest run of zeros between two signal frames
          zero_ms     zeros between the first and the last signal frame
          outage_ms   longest time without an audible signal frame
          garbage     non-zero frames that are not the signal, amplifier on
          foreign     non-zero frames that are not the signal, any state
        """
        s = self.sample[a:b].astype(np.int64)
        f = self.flags[a:b]
        t = self.times(a, b)
        is_sig = (s >= SIG_BASE) & (s < SIG_BASE + SIG_MOD) & ((f & (F_ESC | F_UNPUB)) == 0)
        amp = (f & F_AMP) != 0
        foreign = (s != 0) & ~is_sig
        r = {"frames": int(len(s)), "data": int(is_sig.sum()),
             "audible": int((is_sig & amp).sum()),
             "garbage": int((foreign & amp).sum()), "foreign": int(foreign.sum()),
             "skipped": 0, "repeats": 0, "zero_run_ms": 0.0, "zero_ms": 0.0,
             "outage_ms": 0.0, "first": None, "last": None}
        idx = np.nonzero(is_sig)[0]
        if len(idx) == 0:
            return r
        v = s[idx] - SIG_BASE
        r["first"], r["last"] = int(v[0]), int(v[-1])
        d = (v[1:] - v[:-1]) % SIG_MOD
        fwd = d[(d > 1) & (d < SIG_MOD // 2)]
        r["skipped"] = int((fwd - 1).sum())
        r["repeats"] = int(((d == 0) | (d >= SIG_MOD // 2)).sum())
        # zeros between signal frames, in time (a stopped engine counts)
        tt = t[idx]
        gaps = tt[1:] - tt[:-1]
        rate = self.segs[0][2] if self.segs else 44100
        step = 1e6 / min(x[2] for x in self.segs) if self.segs else 1e6 / rate
        if len(gaps):
            r["zero_run_ms"] = float(max(0.0, gaps.max() - step) / 1000.0)
            r["zero_ms"] = float(np.clip(gaps - step, 0, None).sum() / 1000.0)
        aud = np.nonzero(is_sig & amp)[0]
        if len(aud) > 1:
            ta = t[aud]
            r["outage_ms"] = float(max(0.0, (ta[1:] - ta[:-1]).max() - step) / 1000.0)
        return r

    def amp_edges(self, t0=None, t1=None):
        """[(t_us, 'on'|'off')] of the amplifier."""
        out = []
        for t, word, rest in self.events:
            if word == "amp" and (t0 is None or t >= t0) and (t1 is None or t <= t1):
                out.append((t, rest.split()[0]))
        return out

    def find(self, word, t0=None, t1=None):
        return [(t, rest) for t, w, rest in self.events
                if w == word and (t0 is None or t >= t0) and (t1 is None or t <= t1)]


class Run:
    """One boot of the exerciser with a script."""

    def __init__(self, outdir, script, asd, qemu=None, variant=None, props=None,
                 capture=True, timeout=240.0, board=None):
        self.dir = outdir
        if os.path.isdir(outdir):
            shutil.rmtree(outdir)
        os.makedirs(outdir)
        self.script = list(script)
        with open(os.path.join(outdir, "script.txt"), "w") as f:
            f.write("\n".join(self.script) + "\n")
        self.cap_path = os.path.join(outdir, "snd.cap")
        p = dict(props or {})
        if capture:
            p["snd-capture"] = self.cap_path
        if variant:
            p["snd-variant"] = variant
        if board:
            p["board-profile"] = board
        img = image(os.path.join(outdir, "sd.img"), self.script)
        self.m = fq.Machine(outdir, img, asd, qemu=qemu or QEMU, props=p, icount=ICOUNT)
        self.timeout = timeout
        self.lines = []     # audiotest lines (text after "audiotest ")
        self.cap = None
        self.stats = {}
        self.regs = {}

    def go(self, end=r"frog2000: audiotest (done|halt)"):
        m = self.m
        try:
            m.start()
            m.wait(end + r"|Kernel panic|frog2000: init error", self.timeout)
            self.stats = kv(m.qom_get("snd-stats") or "") if has_model(m.qemu) else {}
            self.regs = kv(m.qom_get("snd-regs") or "") if self.stats else {}
        finally:
            try:
                m.write_uart()
            except Exception:
                pass
            m.close()
        self.text = [ln.text for ln in m.lines if ln.uart]
        for t in self.text:
            i = t.find("frog2000: audiotest ")
            if i >= 0:
                self.lines.append(t[i + len("frog2000: audiotest "):])
        if any("Kernel panic" in t for t in self.text):
            raise Fail("kernel panic (%s/timeline.txt)" % self.dir)
        if os.path.exists(self.cap_path) and os.path.exists(self.cap_path + ".log"):
            self.cap = Capture(self.cap_path)
        try:
            os.unlink(os.path.join(self.dir, "sd.img"))
        except OSError:
            pass
        return self

    def par(self, name):
        """Every logged value of a parameter line (health, regs, boot_regs):
        list of dicts, in order; pieces of a long line are joined."""
        out, cur = [], None
        for ln in self.lines:
            m = re.match(r"%s\[(\d+)\] (.*)" % name, ln)
            if not m:
                continue
            if m.group(1) == "0":
                cur = []
                out.append(cur)
            if cur is not None:
                cur.append(m.group(2))
        return [kv(" ".join(x)) for x in out]

    def health(self):
        return self.par("health")

    def one(self, prefix):
        return [kv(ln) for ln in self.lines if ln.startswith(prefix + " ")]

    def drop_capture(self):
        """Delete the bulky capture (the event log stays)."""
        try:
            os.unlink(self.cap_path)
        except OSError:
            pass

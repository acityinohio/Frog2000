#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present_sound.py: plays the same lists of register writes in this core and in the present one, and compares what is heard.

  PRESENT=... WORK=... python3 present_sound.py [GROUP ...]      see present.py; half a minute for all groups

A program of ours for the 68000 writes to the FM chip and to the PSG by a list in the cartridge, each write at its time.  The sound of
both cores is then compared where the ear is: pitch, level in the course of time, shape of the wave.  One line for each group; it ends
with "N compared, M different" and returns 1 if M is not 0.

The present core is a black box and no judge.  Differences that the fact sheets settle in our favour, or that they leave open, are
known by name (function known()): they must be as large as they were when they were looked at, so that a new one stands out.
"fm" is ../facts/fm.md, "machine" is ../facts/machine.md.

It gives 32,000 mono samples a second, and calculates the FM chip just as often, where the console has 53,267 (fm 97).  So waves are
compared below 11 kHz only, and sounds with strong modulation, which are near to noise, not wave by wave: ../test/fm.c does that beside
a second model.  Its samples are not tied to the clock of the picture: PLACE and SKEW below.

Needs python3-scipy, and what present.py needs.
"""
import random
import struct
import sys

import numpy as np
from scipy import signal

import present

CLOCK = present.MCLK_NTSC / 7           # of the 68000, and of the FM chip
NEW, OLD = present.MCLK_NTSC / 1008, 32000.
PLACE = 31954.3         # samples of the present core in a second of the console's time: where in its sound something is
SKEW = 1.00032          # so much lower it plays every tone
FM_LOUDER, PSG_LOUDER = 1.17, .15       # dB, this core

# the list: words "how long to wait", then bytes "what" and "register", then a word "value"
LIST = 0x1000
PLAYER = """
	move.w	#0x100, 0xa11100
	move.w	#0x100, 0xa11200
1:	btst	#0, 0xa11100
	bne.s	1b
	lea	0xa04000, %a0
	lea	0xc00011, %a1
	lea	0x1000, %a2
	lea	0xff0000, %a3
next:	move.w	(%a2)+, %d0
	bra.s	4f
2:	moveq	#11, %d1		| one unit of waiting: 146 clocks
3:	dbra	%d1, 3b
	nop
	nop
4:	dbra	%d0, 2b
	moveq	#0, %d1
	move.b	(%a2)+, %d1
	move.w	%d1, %d2
	add.w	%d2, %d2
	move.b	(%a2)+, %d3
	move.w	(%a2)+, %d4
	jmp	5f(%pc,%d2.w)
5:	bra.w	fm			| 0: the lower half of the FM chip
	bra.w	fm			| 2: the upper half
	bra.w	psg			| 4
	bra.w	get			| 6: the status goes to memory
	bra.w	stop			| 8
fm:	move.b	%d3, (%a0,%d1.w)
	nop
	nop
	move.b	%d4, 1(%a0,%d1.w)
	bra.w	next
psg:	move.b	%d4, (%a1)
	bra.w	next
get:	move.b	(%a0), (%a3)+
	bra.w	next
"""
SLOWER = 1.01665                        # the 68000 waits for the refresh of its memory now and then
UNIT, COST = 146 * SLOWER, {0: 138 * SLOWER, 2: 138 * SLOWER, 4: 110 * SLOWER, 6: 114 * SLOWER}      # in clocks


class List:
    """register writes, and when each comes"""

    def __init__(self):
        self.events, self.clocks, self.wait = b"", 0., 0
        for c in range(6):
            self.key(c, 0)
            self.channel(c, 0xb4, 0xc0)
            for s in range(4):
                self.operator(c, s)
        for v in (0x9f, 0xbf, 0xdf, 0xff):
            self.psg(v)
        self.rest(3000)

    def add(self, what, register, value):
        self.events += struct.pack(">HBBH", self.wait, what, register, value & 255)
        self.clocks += self.wait * UNIT + COST[what]
        self.wait = 0

    def rest(self, samples):
        self.wait += int(samples * 144 / UNIT)

    def now(self):
        return (self.clocks + self.wait * UNIT) / CLOCK          # seconds

    def fm(self, register, value, half=0):
        self.add(half * 2, register, value)

    def psg(self, value):
        self.add(4, 0, value)

    def status(self):
        self.add(6, 0, 0)

    def channel(self, c, register, value):
        self.fm(register + c % 3, value, c // 3)

    def operator(self, c, s, mul=1, tl=127, ar=31, dr=0, sr=0, rr=15, ssg=0):
        """rr: with SL in the upper half"""
        for i, v in enumerate((mul, tl, ar, dr, sr, rr, ssg)):
            self.channel(c, 0x30 + 16 * i + (0, 8, 4, 12)[s], v)

    def pitch(self, c, block, f):
        self.channel(c, 0xa4, block << 3 | f >> 8)
        self.channel(c, 0xa0, f)

    def key(self, c, operators):
        self.fm(0x28, operators << 4 | (c if c < 3 else c + 1))

    def tone(self, n, volume=0, c=0):
        self.psg(0x80 | c << 5 | n & 15)
        self.psg(n >> 4)
        self.psg(0x90 | c << 5 | volume)

    def play(self):
        """both cores; their sound as Sound"""
        code = present.program(PLAYER, 0)
        rom = code + bytes(LIST - len(code)) + self.events + struct.pack(">HBBH", 0, 8, 0, 0)
        rom += bytes(max(0, 0x20000 - len(rom)))
        frames = int(self.now() * present.MCLK_NTSC / present.LINE / 262) + 10
        new, old = present.here(rom, frames), present.there(rom, frames)
        return Sound(new, NEW, NEW), Sound(old, OLD, PLACE)


class Sound:
    def __init__(self, run, rate, place):
        self.x, self.rate, self.place, self.ram = run.sound[:, 0].astype(float), rate, place, run.ram

    def cut(self, a, b):
        """from a to b seconds of the console's time"""
        return self.x[int(a * self.place):int(b * self.place)]

    def tone(self, a, b):
        """the strongest tone: hertz, amplitude"""
        x = self.cut(a, b)
        w = np.hanning(len(x))
        s = abs(np.fft.rfft((x - x.mean()) * w, len(x) * 4))
        i = min(max(int(s.argmax()), 1), len(s) - 2)
        p, q, r = np.log(s[i - 1:i + 2] + 1e-9)
        d = (p - r) / (2 * (p - 2 * q + r)) if p - 2 * q + r else 0
        return (i + d) * self.rate / (len(x) * 4), 2 * np.exp(q - (p - r) * d / 4) / w.sum()

    def levels(self, a, b, window):
        """dB in windows of so many seconds, without the steady part"""
        e = np.round((a + np.arange(int((b - a) / window) + 1) * window) * self.place).astype(int)
        one, two = (np.concatenate([[0], np.cumsum(v)])[e] for v in (self.x, self.x ** 2))
        n = np.diff(e)
        return 10 * np.log10(np.maximum(np.diff(two) / n - (np.diff(one) / n) ** 2, 1e-3))


def db(a):
    return 20 * np.log10(max(abs(a), 1e-6))


def alike(new, old, a, b):
    """how far the difference of the two waves is below the sound, in dB, at the best delay and loudness: below 11 kHz"""
    more = .002
    x = signal.resample_poly(new.cut(a - more * 2, b + more * 2), 6, 1)
    x = signal.oaconvolve(x, signal.firwin(1001, 11000, fs=NEW * 6), "same")
    y = signal.oaconvolve(old.cut(a, b), signal.firwin(201, 11000, fs=OLD), "same")[150:-150]

    def at(delay):
        t = (more * 2 + 150 / OLD + delay / NEW + np.arange(len(y)) / OLD / SKEW) * NEW * 6
        z = np.interp(t, np.arange(len(x)), x)
        rest = y - (z @ y) / max(z @ z, 1e-9) * z
        return 10 * np.log10(max(y @ y, 1e-9) / max(rest @ rest, 1e-9))

    near = max(range(-int(more * NEW), int(more * NEW)), key=at)
    return max(at(near + i / 8) for i in range(-8, 9))


# ---------------------------------------------------------------- what is counted

compared = different = 0
here_compared = here_different = 0
notes = []


def same(what, ok):
    global here_compared, here_different
    here_compared += 1
    if not ok:
        here_different += 1
        notes.append("  DIFFERENT " + what)


def known(what, got, want, near):
    """a difference that is explained, and has to stay as it is"""
    same("%s: now %.2f, was %.2f" % (what, got, want), abs(got - want) <= near)
    notes.append("  known: " + what)


# ---------------------------------------------------------------- the groups

def pitches():
    """every key code with every detune; every multiple"""
    p, all_ = List(), []
    p.channel(0, 0xb0, 7)
    for code in range(32 + 4):
        for dt in ((0, 1, 2, 3, 5, 6, 7) if code < 32 else range(4)):
            block, f = (code >> 2, (600, 1000, 1100, 1300)[code & 3]) if code < 32 else (4, 800)
            mul = (15, 15, 15, 10, 5, 4, 3, 2)[block] if code < 32 else (code & 3) * 4 + dt
            p.pitch(0, block, f)
            p.operator(0, 0, (dt if code < 32 else 0) << 4 | mul, 0)
            p.key(0, 1)
            all_.append((p.now(), "block %d F %d DT %d MUL %d" % (block, f, dt, mul), mul or .5))
            p.rest(3300)
            p.key(0, 0)
            p.rest(400)
    new, old = p.play()
    skew = []
    for t, name, mul in all_:
        n, o = new.tone(t + .006, t + .06)[0], old.tone(t + .006, t + .06)[0]
        skew.append(n / o)
        same("%s: %.2f Hz, there %.2f" % (name, n, o * SKEW), abs(n - o * SKEW) < .45 * mul * NEW / 2 ** 20)
    known("all tones are 0.03 % lower there", (np.median(skew) - 1) * 100, .032, .003)


def connections():
    """algorithms, and feedback as far as the wave is no noise"""
    p, all_ = List(), []

    def one(name, algorithm, feedback, level):
        p.channel(0, 0xb0, feedback << 3 | algorithm)
        p.pitch(0, 3, 800)
        for s in range(4):
            p.operator(0, s, (1, 2, 3, 1)[s], level[s])
        p.key(0, 15)
        all_.append((p.now(), name))
        p.rest(5000)
        p.key(0, 0)
        p.rest(1500)

    for a in range(8):
        one("algorithm %d" % a, a, 0, (36, 36, 36, 6))
        for s in range(4):
            if s == 3 or a == 7 or (s == 2 and a > 4) or (s == 1 and a > 3):
                one("algorithm %d, S%d is heard" % (a, s + 1), a, 0, [0 if i == s else 127 for i in range(4)])
    for f in range(8):
        one("feedback %d" % f, 7, f, (8 if f < 5 else 24, 127, 127, 127))
    one("strong feedback", 7, 5, (0, 127, 127, 127))
    new, old = p.play()
    for t, name in all_[:-1]:
        far = alike(new, old, t + .012, t + .085)
        same("%s: the rest is only %.0f dB below" % (name, far), far > 20)
    # with much feedback the operator swings with a third of the rate at which it is calculated
    t, got = all_[-1][0], []
    for s, rate in ((new, NEW), (old, OLD)):
        x = abs(np.fft.rfft(s.cut(t + .02, t + .09) * np.hanning(len(s.cut(t + .02, t + .09)))))
        x[:len(x) // 6] = 0
        got.append(x.argmax() / len(x) * s.rate / 2 / rate)
    known("noise of feedback 5 to 7 is lower there, as it calculates 32,000 samples a second (fm 97)", got[0] / got[1], 1, .02)


def compare_levels(new, old, a, b, name, window=.002, least=40, by=FM_LOUDER):
    """the course of the level: two windows one after the other must be apart, and more than a shift of one window explains"""
    n, o = new.levels(a, b, window) - by, old.levels(a + .0006, b + .0006, window)
    m = min(len(n), len(o))
    n, o = np.maximum(n[:m], least), np.maximum(o[:m], least)
    near = np.stack([o[:-2], o[1:-1], o[2:]])
    far = np.maximum(near.min(0) - n[1:-1], n[1:-1] - near.max(0))
    far = np.minimum(far[1:], far[:-1])
    i = int(far.argmax())
    same("%s: %.1f dB apart after %.0f ms" % (name, far[i], i * window * 1000), far[i] < 2)


def envelopes():
    """one carrier with any rates, SL, KS and pitch; keys on and off at any time, also while the last note still sounds; SSG-EG"""
    dice = random.Random(3)
    p, all_ = List(), []
    for i in range(170):
        c, block, f = dice.randrange(6), dice.randrange(4, 8), dice.randrange(1000, 1500)
        ssg = 0 if i < 110 else 8 | i % 8
        rates = dict(ar=(31 if ssg or i & 1 else dice.randrange(18, 32)) | dice.randrange(4) << 6, dr=dice.randrange(32),
                     sr=dice.randrange(32), rr=dice.randrange(256), ssg=ssg)
        if ssg:         # slow: a fast run can step over the end, by chance, and is not held loud then, in both (fm 122)
            rates.update(ar=31, dr=dice.randrange(8, 17), sr=dice.randrange(8, 17))
        p.channel(c, 0xb0, 7)
        p.pitch(c, block, f)
        p.operator(c, 0, block < 6, 0, **rates)
        t = p.now()
        for _ in range(dice.randrange(1, 4)):
            p.key(c, 1)
            p.rest(dice.choice((400, 1500, 4000)))
            p.key(c, 0)
            p.rest(dice.choice((200, 800, 3000)))
        all_.append((t, p.now(), "channel %d block %d F %d %s" % (c + 1, block, f, rates)))
        p.operator(c, 0)
        p.rest(800)
    new, old = p.play()
    for a, b, name in all_:
        compare_levels(new, old, a, b, name)


def sustain():
    """the sixteen levels where the decay ends, and the last one, that is silence"""
    p, all_ = List(), []
    p.channel(0, 0xb0, 7)
    p.pitch(0, 5, 1200)
    for sl in range(16):
        p.operator(0, 0, 1, 0, dr=31, rr=sl << 4 | 15)
        p.key(0, 1)
        all_.append(p.now())
        p.rest(4000)
        p.key(0, 0)
        p.rest(1000)
    new, old = p.play()
    n, o = (np.array([s.levels(t + .03, t + .07, .035)[0] for t in all_]) for s in (new, old))
    for sl in range(15):        # the lowest are only one or two steps of the 9 bits high (fm 129)
        same("SL %d: %.1f dB, there %.1f" % (sl, n[sl] - FM_LOUDER, o[sl]), abs(n[sl] - FM_LOUDER - o[sl]) < (.2 if sl < 9 else 3))
    # what is left there is the steady part of the note on its way out; $1E0 would give 31 dB
    same("SL 15 is silent: %.1f dB, there %.1f" % (n[15], o[15]), max(n[15], o[15]) < 12)


def bends(s, a, b, f):
    """the pitch in cents in the course of time, every 2 ms"""
    x = s.cut(a, b)
    z = np.convolve(x * np.exp(-2j * np.pi * f * np.arange(len(x)) / s.rate), np.hanning(int(.006 * s.rate)), "same")
    got = f + np.gradient(np.unwrap(np.angle(z))) * s.rate / 2 / np.pi
    return 1200 * np.log2(np.maximum(got[(np.arange(4, int((b - a) / .002) - 4) * .002 * s.rate).astype(int)], 1) / f)


def slow_waves():
    """the LFO: speeds, AMS and PMS"""
    p, all_ = List(), []

    def one(name, seconds, lfo, sides):
        p.fm(0x22, 0)
        p.channel(1, 0xb0, 7)
        p.pitch(1, 6, 1536)
        p.operator(1, 0, 1, 0, dr=0x80)
        p.channel(1, 0xb4, 0xc0 | sides)
        p.key(1, 1)
        p.fm(0x22, lfo)
        all_.append((p.now(), p.now() + seconds, name))
        p.rest(int(seconds * NEW))
        p.key(1, 0)
        p.rest(700)

    for s in range(6):
        one("AMS 3, speed %d" % s, .3, 8 | s, 0x30)
    for a in range(4):
        one("AMS %d" % a, .12, 8 | 5, a << 4)
    for s in range(1, 8):
        one("PMS %d" % s, .25, 8 | 5, s)
    one("fast", .3, 8 | 7, 0x30)
    one("off", .05, 0, 0x30)
    new, old = p.play()
    hertz = 1536 * 32 * NEW / 2 ** 20
    for a, b, name in all_:
        if name[0] == "A":
            compare_levels(new, old, a, b, name)
            n, o = (np.ptp(s.levels(a + .01, b, .003)) for s in (new, old))
            same("%s: goes over %.1f dB, there %.1f" % (name, n, o), abs(n - o) < .4)
        elif name[0] == "P":
            n, o = bends(new, a, b, hertz), bends(old, a, b, hertz) + 1200 * np.log2(SKEW)
            same("%s: up to %.1f cents, there %.1f" % (name, n.max(), o.max()), abs(n.max() - o.max()) < .5 + o.max() / 50)
    known("between its ends the pitch of the LFO stands on other steps there (fm O10)", (abs(n) - abs(o)).mean(), 11.6, 4)
    a, b = all_[-2][:2]
    turns = [abs(np.fft.rfft(v - v.mean(), 8192)).argmax() for v in (s.levels(a, b, .001) for s in (new, old))]
    known("the LFO is faster there, each step a sample shorter: speed 7 by a fifth (fm 72)", turns[1] / turns[0], 1.2, .01)
    a, b = all_[-1][:2]
    known("LFO off: AMS 3 makes operators with AM on quieter by 11.8 dB here (fm 124)",
          (old.levels(a + .01, b - .01, .01) - new.levels(a + .01, b - .01, .01)).mean() + FM_LOUDER, 11.8, .2)


def third_channel():
    """channel 3 with four pitches; CSM"""
    p, all_ = List(), []
    p.channel(2, 0xb0, 7)
    p.pitch(2, 4, 600)
    for i, (block, f) in enumerate(((4, 800), (5, 700), (5, 1100))):
        p.fm(0xac + i, block << 3 | f >> 8)
        p.fm(0xa8 + i, f)
    for mode in (0, 1, 2, 3):
        for s in range(4):
            p.fm(0x27, mode << 6)
            p.operator(2, s, 1, 0)
            p.key(2, 1 << s)
            all_.append((p.now(), "mode %d S%d" % (mode, s + 1)))
            p.rest(3300)
            p.key(2, 0)
            p.operator(2, s)
            p.rest(400)
    p.operator(2, 3, 1, 0, rr=8)
    p.fm(0x24, 200)
    p.fm(0x27, 0x81)
    all_.append((p.now(), ""))
    p.rest(5000)
    p.fm(0x27, 0)
    new, old = p.play()
    for t, name in all_[:-1]:
        n, o = new.tone(t + .006, t + .06)[0], old.tone(t + .006, t + .06)[0] * SKEW
        same("%s: %.2f Hz, there %.2f" % (name, n, o), abs(n - o) < .1)
    t = all_[-1][0]
    loud = [s.cut(t + .01, t + .08).std() for s in (new, old)]
    known("CSM: timer A gives no key there (fm 110, 111)", loud[0] > 1000 and loud[1] < 100, 1, 0)


def timers():
    """the flags, read again and again"""
    p, all_ = List(), []

    def one(name, a, b, control, n):
        p.fm(0x27, 0x30)
        p.fm(0x24, a >> 2)
        p.fm(0x25, a & 3)
        p.fm(0x26, b)
        p.fm(0x27, control)
        all_.append((sum(k[1] for k in all_), n, name))
        for _ in range(n):
            p.status()

    for a in (1000, 900, 512, 0):
        one("timer A from %d" % a, a, 0, 5, 1400 - a)
    for b in (250, 200, 0):
        one("timer B from %d" % b, 0, b, 10, (258 - b) * 22)
    one("without enable", 1000, 255, 3, 100)
    one("stopped", 1000, 255, 12, 100)
    new, old = p.play()
    for at, n, name in all_:
        x, y = (np.frombuffer(s.ram[at:at + n], "u1") for s in (new, old))
        first = [int((v & 3).argmax()) if (v & 3).any() else -1 for v in (x, y)]
        # a read takes 0.8 samples; timer B starts anywhere in 16 samples (fm O12)
        same("%s: flag at read %d, there %d" % (name, *first), abs(first[0] - first[1]) <= max(first) / 100 + (22 if "B" in name else 3))
        same("%s: busy" % name, not ((x ^ y) & 0x80).any())


def samples():
    """the sample channel"""
    p, all_ = List(), []
    p.fm(0x2b, 0x80)
    for most in (127, 64, 16, 4):
        all_.append((p.now(), "square wave of +-%d" % most))
        for i in range(48):
            p.fm(0x2a, 128 + most if i & 1 else 128 - most)
            p.rest(110)
        t = p.now()
        p.fm(0x2a, 128)
        p.rest(3000)
    new, old = p.play()
    for a, name in all_:
        n, o = (s.tone(a + .01, a + .1)[1] for s in (new, old))
        same("%s: %.1f dB louder" % (name, db(n / o)), abs(db(n / o) - FM_LOUDER) < .1)
    known("the last value written is not heard there before the next one", new.levels(t + .001, t + .003, .002)[0] < 20 and
          abs(old.cut(t + .001, t + .002)).min() > 2 * abs(new.cut(t + .001, t + .002)).max(), 1, 0)


def small_chip():
    """the PSG: tones, volumes, noises"""
    p, all_ = List(), []

    def one(name, samples_, *how):
        all_.append((p.now(), name, how))
        p.rest(samples_)
        p.psg(0x9f)
        p.psg(0xff)
        p.rest(3000)

    for n in (1000, 254, 100, 40):
        p.tone(n)
        one("tone %d" % n, 3300)
    for v in range(1, 15):
        p.tone(200, v)
        one("volume %d" % v, 3300)
    for kind in range(8):
        for n in (60,) if kind & 3 < 3 else (5, 60, 120):
            p.psg(0xc0 | n & 15)
            p.psg(n >> 4)
            p.psg(0xe0 | kind)
            p.psg(0xf0)
            one("noise %d, tone 3 with %d" % (kind, n), 6000, 1)
    held = p.now()
    p.tone(1, 15)
    for i in range(48):
        p.psg(0x90 | (15 if i & 1 else 0))
        p.rest(110)
    new, old = p.play()
    louder = []
    for t, name, noise in all_:
        n, o = new.tone(t + .006, t + .06), old.tone(t + .006, t + .06)
        if noise:       # its bands, up to 11 kHz
            band = []
            for s in (new, old):
                f, power = signal.welch(s.cut(t + .01, t + .11), s.rate, nperseg=int(s.rate / 125))
                band.append([10 * np.log10(power[(f > a) & (f <= a * 2)].sum() + 1e-3) for a in (340, 690, 1375, 2750, 5500)])
            band = np.maximum(band, np.max(band) - 30)
            far = band[0] - band[1] - PSG_LOUDER
            same("%s: bands %s dB apart" % (name, far.round(1)), abs(far).max() < 1.5)
        else:
            louder.append(db(n[1] / o[1]))
            same("%s: %.2f Hz, there %.2f, %.2f dB louder" % (name, n[0], o[0], louder[-1]),
                 abs(n[0] / o[0] - .9999) < .0003 and abs(louder[-1] - PSG_LOUDER) < .12)
    known("FM is 1.17 dB louder here and the PSG only 0.15 dB: four of its channels are as loud as one of FM (fm 131)", FM_LOUDER - np.median(louder), 1.02, .05)
    known("samples through the PSG are half as loud there (machine 10.18, 10.20)", db(new.tone(held + .01, held + .1)[1] / old.tone(held + .01, held + .1)[1]), 6.17, .1)


def main():
    global compared, different, here_compared, here_different
    groups = [pitches, connections, envelopes, sustain, slow_waves, third_channel, timers, samples, small_chip]
    for g in groups:
        if sys.argv[1:] and g.__name__ not in sys.argv[1:]:
            continue
        here_compared = here_different = 0
        notes.clear()
        g()
        print("%-14s %4d compared, %d different" % (g.__name__, here_compared, here_different))
        print("\n".join(notes) if len(notes) < 60 else "\n".join(notes[:60]) + "\n  ...") if notes else None
        compared += here_compared
        different += here_different
    print("%d compared, %d different" % (compared, different))
    return different != 0


if __name__ == "__main__":
    sys.exit(main())

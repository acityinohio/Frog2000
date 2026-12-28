# SPDX-License-Identifier: MIT
"""frogqemu: drive the SF2000 QEMU board model for Frog2000 system tests.

Grown from the prototypes in understand/qemu/tools (start.sh, qc.py,
drive.py).  One Machine is one QEMU process:

    with Machine(outdir, image, asd) as m:
        m.wait(r"frog2000: screen=systems", 90)
        m.press("down"); m.wait(r"sel=gbc")
        m.chord(["start", "select"])           # atomic input-send-event
        m.screendump("pause.png")
        m.qom_set("battery-raw", 175)
    # leaving the block sends QMP quit (no guest sync: QEMU has no power
    # switch model, quit is a power cut for the guest)

Output channel: the guest UART only reaches QEMU's -D log through
qemu_log_mask(LOG_UNIMP, "sf2000: uart: ..."), so QEMU always runs with
"-d guest_errors,unimp -D <outdir>/qemu.log" and a reader thread tails that
file.  wait() searches the UART lines (plus model lines such as
"sf2000: key ..." and "sf2000: watchdog ...") from a cursor that advances
past each match, so a step only sees what happened after the previous one.

Key names are SF2000 buttons mapped to the model's qcodes :
up/down/left/right = arrows, start=ret, select=backspace, a=x, b=z, x=s,
y=a, l=q, r=w.  Chords go down and up in one input-send-event each, so no
button is ever held alone (qemu-verify fact 10-12).

Guest time: every input and settle delay is measured on the guest's
virtual clock, not the host's.  QEMU runs under -icount, so the guest runs
at 0.1-1.2x wall speed depending on host load; a wall-clock hold can be
shorter than one guest frame and a wall-clock wait can end before the
guest has done anything.  guest_us() reads the board's SoC TIMER7 counter
(0x18818a70: QEMU_CLOCK_VIRTUAL in microseconds, hw/mips/sf2000.c
sf2000_timer_ticks(); Linux uses the CP0 count/compare timer and never
touches the SoC timers) through HMP "xp", which has no side effect.
press() holds a button for hold_ms of guest time and then keeps it
released for gap_ms of guest time before returning, so the guest's
once-per-frame scan (60 Hz, debounced) always sees a down edge, the
release and a fresh down edge on the next press; hold_ms stays below the
300 ms menu auto-repeat delay (frog_pad.h).  gsleep(s) waits s seconds of
guest time.  screendump(freeze=True) stops the VM around the dump, so the
guest time of a screenshot is exact (shot_guest_us).

Guest-clock stalls  can drop input: confirm every step with
a marker and use press_until() where a retry is safe.

The QMP socket is a Linux abstract-namespace socket (nothing on disk, no
108-byte sun_path limit however deep the run directory is).
"""
import json
import os
import re
import signal
import socket
import struct
import subprocess
import threading
import time
import uuid

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
OUT = os.environ.get("FROG2000_OUT", FROG2000 + "/build/out")
WORK = os.environ.get("FROG2000_WORK", FROG2000 + "/build/in")
QEMU = os.environ.get("FROG2000_QEMU", FROG2000 + "/build/in/qemu-system/qemu-10.2.2/build/qemu-system-mipsel")
QEMU_ORIG = QEMU + ".orig"
STOCK_ASD = os.path.join(WORK, "frog2k-linux/build/sf2000-linux-full.asd")
# the development image if there is one: the released one never shows Benchmark
FROG2000_ASD = next((p for p in [os.path.join(OUT, "os/dev/bisrv.asd")] if os.path.exists(p)), os.path.join(OUT, "os/bisrv.asd"))
HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(FROG2000, "tools")

# SoC TIMER7 count register: guest virtual time in microseconds.
GUEST_CLOCK_ADDR = 0x18818a70
# Defaults for press()/chord() in guest milliseconds (overridable for
# experiments; the scenarios use the defaults).
HOLD_MS = float(os.environ.get("FROG2000_KEY_HOLD_MS", "100"))
GAP_MS = float(os.environ.get("FROG2000_KEY_GAP_MS", "100"))
# mtools writes long names through the locale's charset: without a UTF-8
# locale "Pokémon" lands on the card as Latin-1 mojibake.
MTOOLS_ENV = {"MTOOLS_SKIP_CHECK": "1", "LC_ALL": "C.UTF-8"}

KEYMAP = {
    "up": "up", "down": "down", "left": "left", "right": "right",
    "start": "ret", "select": "backspace",
    "a": "x", "b": "z", "x": "s", "y": "a", "l": "q", "r": "w",
}

UART_RE = re.compile(r"^sf2000: uart: (?:\[\s*([0-9]+\.[0-9]+)\]\s?)?(.*)$")


class QemuError(Exception):
    pass


class Timeout(QemuError):
    pass


class Exited(QemuError):
    pass


class Line:
    __slots__ = ("idx", "wall", "guest", "text", "raw", "uart")

    def __init__(self, idx, wall, raw):
        self.idx = idx
        self.wall = wall
        self.raw = raw
        m = UART_RE.match(raw)
        if m:
            self.uart = True
            self.guest = float(m.group(1)) if m.group(1) else None
            self.text = m.group(2)
        else:
            self.uart = False
            self.guest = None
            self.text = raw

    def __repr__(self):
        g = "%9.3f" % self.guest if self.guest is not None else "        -"
        return "[%7.2f %s] %s" % (self.wall, g, self.text)


class Match:
    def __init__(self, line, m):
        self.line = line
        self.m = m
        self.text = line.text
        self.wall = line.wall
        self.guest = line.guest

    def group(self, *a):
        return self.m.group(*a)

    def groups(self):
        return self.m.groups()


# G-P (round-5 audio plan 7): the sound pins at the end of a run, from the
# board model's snd-stats (qemu-sf2000 patch 0010; without it: nothing to
# say).  T07 never driven low after it first was high, T15 an input for at
# most 6 ms in all (kernel 0011's one read at probe), never high, T19 never
# changed.  common.Scenario fails a passing scenario that breaks one.
SND_PINS = (("t07_low_events", 0), ("t15_in_us", 6000), ("t15_high_events", 0), ("t19_changes", 0))


def snd_pins_problems(m):
    """[] or the broken pin rules of a running Machine; None when the model
    has no pin counters."""
    try:
        raw = m.qom_get("snd-stats") or ""
    except Exception:
        return None
    st = dict(kv.split("=", 1) for kv in str(raw).split() if "=" in kv)
    if "t07_low_events" not in st:
        return None
    bad = []
    for k, lim in SND_PINS:
        try:
            if int(st.get(k, "0")) > lim:
                bad.append("%s=%s (at most %d)" % (k, st[k], lim))
        except ValueError:
            bad.append("%s=%r" % (k, st.get(k)))
    return bad


class Machine:
    """One QEMU sf2000 machine.

    image      raw SD image (attached as -drive if=none,id=sd0)
    asd        boot image loaded with -kernel
    props      extra machine properties, e.g. {"battery-raw": 180}
    icount     None, or an -icount option string ("shift=1,sleep=on")
    no_reboot  pass -no-reboot: a guest reset or watchdog reset ends QEMU
    env        extra environment for QEMU, e.g. {"SF2000_TRACE_SDIO": "1"}
               (the board model then logs every SD command)
    """

    def __init__(self, outdir, image, asd, qemu=None, props=None, icount=None,
                 no_reboot=True, audio_wav=None, extra=None, env=None):
        self.outdir = outdir
        self.image = image
        self.asd = asd
        self.qemu = qemu or QEMU
        self.props = dict(props or {})
        self.icount = icount
        self.no_reboot = no_reboot
        self.audio_wav = audio_wav
        self.extra = list(extra or [])
        self.env = dict(env or {})
        self.proc = None
        self.lines = []
        self.cursor = 0
        self.cv = threading.Condition()
        self.t0 = None
        self._sock = None
        self._f = None
        self._qmp_lock = threading.Lock()
        self._stop = False
        self._pos = 0
        self._part = ""
        self._reader_thread = None
        self._reader_done = threading.Event()
        self.events = []
        self.exit_code = None
        os.makedirs(outdir, exist_ok=True)
        self.log = os.path.join(outdir, "qemu.log")
        # Abstract socket name (Linux): no file, no sun_path length limit.
        self.sockname = "frogqemu-%d-%s" % (os.getpid(), uuid.uuid4().hex[:12])
        self._g_last = None
        self._g_base = 0
        self.shot_guest_us = None

    # ---- lifecycle -------------------------------------------------------
    def argv(self):
        mopt = "sf2000"
        if self.audio_wav:
            self.props.setdefault("audiodev", "wav0")
        for k, v in self.props.items():
            mopt += ",%s=%s" % (k, v)
        a = [self.qemu, "-M", mopt, "-cpu", "24Kc", "-kernel", self.asd,
             "-drive", "if=none,id=sd0,file=%s,format=raw" % self.image,
             "-display", "none", "-serial", "none", "-monitor", "none",
             "-chardev", "socket,id=qmp0,path=%s,abstract=on,server=on,wait=off" % self.sockname,
             "-mon", "chardev=qmp0,mode=control",
             "-d", "guest_errors,unimp", "-D", self.log]
        if self.audio_wav:
            a += ["-audiodev", "wav,id=wav0,path=%s" % self.audio_wav]
        if self.icount:
            a += ["-icount", self.icount]
        if self.no_reboot:
            a += ["-no-reboot"]
        return a + self.extra

    def start(self, connect_timeout=20.0):
        try:
            os.unlink(self.log)
        except FileNotFoundError:
            pass
        argv = self.argv()
        with open(os.path.join(self.outdir, "cmdline.txt"), "w") as f:
            f.write("".join("%s=%s " % kv for kv in sorted(self.env.items())) + " ".join(argv) + "\n")
        self._con = open(os.path.join(self.outdir, "console.log"), "wb")
        self.t0 = time.monotonic()
        self.proc = subprocess.Popen(argv, stdout=self._con, stderr=subprocess.STDOUT,
                                     stdin=subprocess.DEVNULL, env=dict(os.environ, **self.env))
        self._reader_thread = threading.Thread(target=self._reader, daemon=True)
        self._reader_thread.start()
        end = time.monotonic() + connect_timeout
        while True:
            if self.proc.poll() is not None:
                self._con.flush()
                try:
                    with open(os.path.join(self.outdir, "console.log"), errors="replace") as f:
                        why = " ".join(f.read().strip().splitlines()[-2:])
                except OSError:
                    why = ""
                raise Exited("QEMU exited at start (%s): %s (%s/console.log)"
                             % (self.proc.returncode, why or "no output", self.outdir))
            try:
                s = socket.socket(socket.AF_UNIX)
                s.connect("\0" + self.sockname)
                break
            except OSError:
                s.close()
                if time.monotonic() > end:
                    raise QemuError("no QMP socket after %.0f s" % connect_timeout)
                time.sleep(0.05)
        self._sock = s
        self._f = s.makefile("rwb", buffering=0)
        self._rx()  # greeting
        self.qmp("qmp_capabilities")
        return self

    def __enter__(self):
        return self.start()

    def __exit__(self, *exc):
        self.close()
        return False

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def elapsed(self):
        return time.monotonic() - self.t0

    def close(self, settle=0.0):
        """QMP quit (after `settle` seconds) and reap QEMU; idempotent."""
        if self.proc is None:
            return
        if self.alive():
            if settle:
                time.sleep(settle)
            self.snd_pins = snd_pins_problems(self)
            try:
                self.qmp("quit")
            except Exception:
                pass
            try:
                self.proc.wait(timeout=30)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self._finish()

    def quit(self, settle=0.0):
        self.close(settle)

    def quit_nosync(self):
        """QMP quit at once: the guest gets no chance to write anything back
        (the power-switch case of the durability test)."""
        self.close(0.0)

    def kill(self):
        """SIGKILL QEMU (harsher than quit: QEMU itself does not flush)."""
        if self.alive():
            self.proc.send_signal(signal.SIGKILL)
            self.proc.wait()
        self._finish()

    def wait_exit(self, timeout):
        try:
            self.proc.wait(timeout=timeout)
            return True
        except subprocess.TimeoutExpired:
            return False

    def _finish(self):
        self.exit_code = self.proc.returncode
        if self._reader_thread is not None:
            self._reader_thread.join(timeout=5)
        self._stop = True
        try:
            if self._sock:
                self._sock.close()
        except OSError:
            pass
        self._sock = None
        try:
            self._con.close()
        except Exception:
            pass
        self.write_uart()

    # ---- QMP -------------------------------------------------------------
    def _rx(self):
        while True:
            try:
                raw = self._f.readline()
            except (ConnectionResetError, BrokenPipeError) as e:
                # QEMU ended while a command was in flight (e.g. a
                # -no-reboot watchdog reset during gsleep): report it as
                # the exit it is, so the scenario can say why.
                raise Exited("QMP connection lost (%s); QEMU exit code %s"
                             % (e, self.proc.poll() if self.proc else None))
            if not raw:
                raise Exited("QMP connection closed")
            m = json.loads(raw)
            if "event" in m:
                self.events.append(m)
                continue
            return m

    def qmp(self, cmd, args=None):
        if self._f is None:
            raise Exited("QMP not connected")
        msg = {"execute": cmd}
        if args is not None:
            msg["arguments"] = args
        with self._qmp_lock:
            try:
                self._f.write((json.dumps(msg) + "\n").encode())
            except (ConnectionResetError, BrokenPipeError) as e:
                raise Exited("QMP connection lost (%s); QEMU exit code %s"
                             % (e, self.proc.poll() if self.proc else None))
            r = self._rx()
        if "error" in r:
            raise QemuError("QMP %s: %s" % (cmd, r["error"]))
        return r.get("return")

    def hmp(self, line):
        return self.qmp("human-monitor-command", {"command-line": line})

    def qom_get(self, prop, path="/machine"):
        return self.qmp("qom-get", {"path": path, "property": prop})

    def qom_set(self, prop, value, path="/machine"):
        self.note("qom-set %s %s=%r" % (path, prop, value))
        return self.qmp("qom-set", {"path": path, "property": prop, "value": value})

    def screendump(self, path, freeze=False):
        """PNG (or PPM if path ends .ppm) of the GE-presented 320x240 frame.
        freeze=True stops the VM for the dump: the picture belongs to one
        exact guest instant, recorded in self.shot_guest_us."""
        if not os.path.isabs(path):
            path = os.path.join(self.outdir, path)
        args = {"filename": path}
        if path.endswith(".png"):
            args["format"] = "png"
        if freeze:
            self.qmp("stop")
            try:
                self.shot_guest_us = self.guest_us()
                self.qmp("screendump", args)
            finally:
                self.qmp("cont")
        else:
            self.shot_guest_us = None
            self.qmp("screendump", args)
        self.note("screendump %s%s" % (os.path.basename(path),
                                       " at guest %.3f s" % (self.shot_guest_us / 1e6)
                                       if freeze else ""))
        return path

    # ---- guest time --------------------------------------------------------
    def guest_us(self):
        """Guest virtual time in microseconds (SoC TIMER7, extended past the
        32-bit wrap at 71 min).  Only differences are meaningful."""
        r = self.hmp("xp /1wx 0x%x" % GUEST_CLOCK_ADDR)
        try:
            raw = int(r.split(":", 1)[1].split()[0], 16)
        except (IndexError, ValueError):
            raise QemuError("cannot read the guest clock: %r" % r)
        if self._g_last is not None and raw < self._g_last:
            self._g_base += 1 << 32
        self._g_last = raw
        return self._g_base + raw

    def gsleep(self, seconds, wall_cap=None):
        """Wait until `seconds` of guest time have passed.  Returns the guest
        seconds actually waited.  Raises Exited if QEMU ends, Timeout if the
        guest clock does not get there within wall_cap host seconds
        (default max(60, 60 * seconds): a stalled guest)."""
        t0 = self.guest_us()
        want = t0 + int(seconds * 1e6)
        cap = wall_cap if wall_cap is not None else max(60.0, 60.0 * seconds)
        end = time.monotonic() + cap
        g = t0
        while g < want:
            if not self.alive():
                raise Exited("QEMU exited (code %s) during a %.3f s guest wait"
                             % (self.proc.returncode, seconds))
            if time.monotonic() > end:
                raise Timeout("guest clock advanced %.3f of %.3f s in %.0f s of host time"
                              % ((g - t0) / 1e6, seconds, cap))
            # The guest runs at most ~1.2x real time: sleep for part of the
            # remaining guest time, polling at least every 50 ms.
            time.sleep(max(0.003, min(0.05, (want - g) / 1e6 / 2.0)))
            g = self.guest_us()
        return (g - t0) / 1e6

    def diagnose(self, wall=1.0):
        """One line on what the guest is doing, for timeouts: how far the
        guest clock moves in `wall` host seconds (0 = stalled), the PC and
        CP0 Status/Cause/EPC, and EXL (inside an exception handler)."""
        if not self.alive() or self._f is None:
            return "QEMU not running (exit code %s)" % (self.proc.returncode if self.proc else None)
        try:
            g0 = self.guest_us()
            time.sleep(wall)
            g1 = self.guest_us()
            regs = self.hmp("info registers")
        except Exception as e:  # diagnostics must never mask the real error
            return "no diagnosis (%s)" % e
        pc = next((ln.split()[0] for ln in regs.splitlines() if ln.startswith("pc=")), "pc=?")
        cp0 = next((" ".join(ln.split()) for ln in regs.splitlines() if "CP0 Status" in ln), "")
        m = re.search(r"Status\s+0x([0-9a-f]+)", cp0)
        exl = (int(m.group(1), 16) >> 1) & 1 if m else "?"
        what = ""
        epc = re.search(r"EPC\s+0x([0-9a-f]+)", cp0)
        pcv = re.match(r"pc=0x([0-9a-f]+)", pc)
        if exl == 0 and epc and pcv and int(epc.group(1), 16) == int(pcv.group(1), 16):
            try:
                word = int(self.hmp("x /1wx 0x%s" % pcv.group(1)).split(":", 1)[1].split()[0], 16)
            except (QemuError, IndexError, ValueError):
                word = None
            if word == 0x42000018:
                what = ("; ERET LIVELOCK: an eret with EXL=0 whose EPC is the eret itself (an "
                        "interrupt was taken inside the kernel's return path after it restored a "
                        "frame with Status.EXL=0, and overwrote EPC)")
        return ("guest clock +%.1f ms in %.1f s of host time; %s %s; EXL=%s%s"
                % ((g1 - g0) / 1000.0, wall, pc, cp0, exl, what))

    # ---- input -----------------------------------------------------------
    @staticmethod
    def qcode(name):
        try:
            return KEYMAP[name.lower()]
        except KeyError:
            raise ValueError("unknown SF2000 button %r" % name)

    def _keys(self, names, down):
        ev = [{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": self.qcode(n)}}}
              for n in names]
        self.qmp("input-send-event", {"events": ev})

    def press(self, name, hold_ms=None, gap_ms=None):
        """Down for hold_ms of guest time, up, then gap_ms of guest time with
        nothing held before returning (defaults HOLD_MS / GAP_MS)."""
        self.chord([name], hold_ms, gap_ms, what="press")

    def chord(self, names, hold_ms=None, gap_ms=None, what="chord"):
        """All buttons down in one event batch, hold_ms of guest time, all up
        in one batch, then gap_ms of guest time released."""
        hold = HOLD_MS if hold_ms is None else hold_ms
        gap = GAP_MS if gap_ms is None else gap_ms
        self.note("%s %s (hold %g ms, gap %g ms guest)" % (what, "+".join(names), hold, gap))
        self._keys(names, True)
        try:
            self.gsleep(hold / 1000.0)
        finally:
            if self.alive():
                self._keys(names, False)
        self.gsleep(gap / 1000.0)

    def hold(self, names):
        self._keys(names, True)

    def release(self, names):
        self._keys(names, False)

    def press_until(self, name, pattern, timeout=10.0, tries=3, hold_ms=None):
        """Press, wait for pattern; retry the press if nothing came (input
        dropped by a guest-clock stall).  Only for idempotent steps."""
        last = None
        for _ in range(tries):
            mark = self.mark()
            self.press(name, hold_ms)
            try:
                return self.wait(pattern, timeout, since=mark)
            except Timeout as e:
                last = e
        raise last

    # ---- log -------------------------------------------------------------
    def note(self, text):
        """Record a harness action in the timeline (not a log line)."""
        with self.cv:
            self.lines.append(Line(len(self.lines), self.elapsed(), "harness: " + text))
            self.cv.notify_all()

    def _read_new(self):
        try:
            with open(self.log, "rb") as f:
                f.seek(self._pos)
                chunk = f.read()
                self._pos = f.tell()
        except FileNotFoundError:
            return
        if not chunk:
            return
        self._part += chunk.decode("utf-8", "replace")
        *full, self._part = self._part.split("\n")
        if full:
            now = self.elapsed()
            with self.cv:
                for raw in full:
                    self.lines.append(Line(len(self.lines), now, raw))
                self.cv.notify_all()

    def _reader(self):
        """The only reader of the -D log while QEMU runs."""
        try:
            while not self._stop:
                self._read_new()
                if self.proc.poll() is not None:
                    time.sleep(0.1)
                    self._read_new()
                    if self._part:
                        with self.cv:
                            self.lines.append(Line(len(self.lines), self.elapsed(), self._part))
                        self._part = ""
                    return
                time.sleep(0.02)
        finally:
            self._reader_done.set()
            with self.cv:
                self.cv.notify_all()

    def mark(self):
        with self.cv:
            return len(self.lines)

    def find(self, pattern, since=0, until=None):
        rx = re.compile(pattern)
        with self.cv:
            for ln in self.lines[since:until]:
                if ln.raw.startswith("harness: "):
                    continue
                m = rx.search(ln.text)
                if m:
                    return Match(ln, m)
        return None

    def find_all(self, pattern, since=0):
        rx = re.compile(pattern)
        with self.cv:
            out = []
            for ln in self.lines[since:]:
                if ln.raw.startswith("harness: "):
                    continue
                m = rx.search(ln.text)
                if m:
                    out.append(Match(ln, m))
            return out

    def wait(self, pattern, timeout=30.0, since=None, advance=True):
        """Wait for a log line matching pattern at or after `since` (default:
        the cursor).  Raises Timeout, or Exited if QEMU ends first."""
        rx = re.compile(pattern)
        start = self.cursor if since is None else since
        end = time.monotonic() + timeout
        with self.cv:
            i = start
            while True:
                while i < len(self.lines):
                    ln = self.lines[i]
                    i += 1
                    if ln.raw.startswith("harness: "):
                        continue
                    m = rx.search(ln.text)
                    if m:
                        if advance:
                            self.cursor = max(self.cursor, i)
                        return Match(ln, m)
                if not self.alive() and self._reader_done.is_set() and i >= len(self.lines):
                    raise Exited("QEMU exited (code %s) while waiting for %r"
                                 % (self.proc.returncode, pattern))
                left = end - time.monotonic()
                if left <= 0:
                    raise Timeout("timeout %.0f s waiting for %r" % (timeout, pattern))
                self.cv.wait(min(left, 0.25))

    def wait_any(self, patterns, timeout=30.0, since=None):
        """Wait for the first of several patterns; returns (index, Match)."""
        big = "|".join("(?:%s)" % p for p in patterns)
        m = self.wait(big, timeout, since)
        for i, p in enumerate(patterns):
            mm = re.search(p, m.text)
            if mm:
                return i, Match(m.line, mm)
        return -1, m

    def uart(self):
        with self.cv:
            return [ln for ln in self.lines if ln.uart]

    def write_uart(self):
        with self.cv:
            lines = list(self.lines)
        with open(os.path.join(self.outdir, "timeline.txt"), "w") as f:
            f.write("# wall_s guest_s text   (wall = harness time since QEMU start)\n")
            for ln in lines:
                if ln.uart or ln.raw.startswith(("harness: ", "sf2000: key", "sf2000: watchdog",
                                                 "sf2000: battery")):
                    g = "%10.3f" % ln.guest if ln.guest is not None else "         -"
                    f.write("%8.2f %s %s\n" % (ln.wall, g, ln.text if ln.uart else ln.raw))


# ---- images ------------------------------------------------------------------

def image_offset(path):
    """Byte offset of the FAT volume: first MBR partition, or 0."""
    with open(path, "rb") as f:
        s0 = f.read(512)
    if len(s0) < 512 or s0[510:512] != b"\x55\xaa":
        return 0
    if s0[82:90] == b"FAT32   " or s0[54:59] in (b"FAT12", b"FAT16"):
        return 0
    return struct.unpack_from("<I", s0, 446 + 8)[0] * 512


def mspec(image):
    return "%s@@%d" % (image, image_offset(image))


def mtools(args, check=True):
    env = dict(os.environ, **MTOOLS_ENV)
    r = subprocess.run(args, env=env, capture_output=True, text=True)
    if check and r.returncode != 0:
        raise QemuError("%s failed: %s" % (" ".join(args), r.stderr.strip()))
    return r


def pull(image, guest_path, dest):
    """Copy a file out of an image (QEMU must have exited)."""
    mtools(["mcopy", "-n", "-o", "-i", mspec(image), "::" + guest_path, dest])
    return dest


def pull_tree(image, guest_dir, dest):
    os.makedirs(dest, exist_ok=True)
    mtools(["mcopy", "-s", "-n", "-o", "-i", mspec(image), "::" + guest_dir, dest])
    return dest


def ls(image, guest_dir):
    """Long names in a directory of the image, or None if it is missing."""
    r = mtools(["mdir", "-b", "-i", mspec(image), "::" + guest_dir], check=False)
    if r.returncode != 0:
        return None
    out = []
    for p in r.stdout.splitlines():
        p = p.strip()
        if p:
            out.append(p.split("/")[-1] if not p.endswith("/") else p.rstrip("/").split("/")[-1] + "/")
    return out


def exists(image, guest_path):
    r = mtools(["mdir", "-b", "-i", mspec(image), "::" + guest_path], check=False)
    return r.returncode == 0


def fsck(image, scratch_dir):
    """fsck.fat -n on the FAT volume; returns (returncode, output)."""
    off = image_offset(image)
    src = image
    if off:
        src = os.path.join(scratch_dir, "fsck-part.img")
        with open(image, "rb") as fi, open(src, "wb") as fo:
            fi.seek(off)
            while True:
                b = fi.read(1 << 20)
                if not b:
                    break
                fo.write(b)
    r = subprocess.run(["fsck.vfat", "-n", src], capture_output=True, text=True)
    if off:
        os.unlink(src)
    return r.returncode, r.stdout + r.stderr


def mkimg(image, trees, size="256M", layout="mbr"):
    """tools/mkimg.sh wrapper."""
    r = subprocess.run([os.path.join(TOOLS, "mkimg.sh"), "-o", image, "-s", size,
                        "--layout", layout] + list(trees), capture_output=True, text=True)
    if r.returncode != 0:
        raise QemuError("mkimg failed: %s %s" % (r.stdout, r.stderr))
    return image


def asd_variant(base, out, puts=(), rms=()):
    """tools/asdvariant.py wrapper: puts = [(guest path, host file)]."""
    args = ["python3", os.path.join(TOOLS, "asdvariant.py"), "variant", base, out]
    for g, h in puts:
        args += ["--put", "%s=%s" % (g, h)]
    for g in rms:
        args += ["--rm", g]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode != 0:
        raise QemuError("asdvariant failed: %s" % r.stderr.strip())
    return out


def asd_files(asd):
    """Paths in an ASD's initramfs."""
    r = subprocess.run(["python3", os.path.join(TOOLS, "asdvariant.py"), "info", asd],
                       capture_output=True, text=True)
    out = set()
    for ln in r.stdout.splitlines():
        p = ln.split()
        if len(p) >= 4 and p[0] in ("file", "dir", "link", "chr", "blk") and "/" in ln:
            out.add([x for x in p if x.startswith("/")][0])
    return out


# ---- screenshots -------------------------------------------------------------

def load_rgb(path):
    from PIL import Image
    return Image.open(path).convert("RGB")


def pixel_hash(path):
    """SHA-256 of the decoded RGB pixels (independent of PNG encoding)."""
    import hashlib
    im = load_rgb(path)
    return hashlib.sha256(im.tobytes()).hexdigest()[:16]


def diff_bbox(a, b):
    """Bounding box (x0, y0, x1, y1) of differing pixels, or None."""
    from PIL import ImageChops
    return ImageChops.difference(load_rgb(a), load_rgb(b)).getbbox()


def crop_hash(path, box):
    import hashlib
    return hashlib.sha256(load_rgb(path).crop(box).tobytes()).hexdigest()[:16]


def nonblack_fraction(path):
    im = load_rgb(path)
    px = im.getdata()
    n = sum(1 for p in px if p != (0, 0, 0))
    return n / float(len(px))


def contact_sheet(paths, out, cols=4, labels=None):
    """Tile screenshots into one PNG for review."""
    from PIL import Image, ImageDraw
    ims = [load_rgb(p) for p in paths]
    if not ims:
        return None
    w, h = ims[0].size
    rows = (len(ims) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * w, rows * (h + 14)), (40, 40, 40))
    d = ImageDraw.Draw(sheet)
    for i, im in enumerate(ims):
        x, y = (i % cols) * w, (i // cols) * (h + 14)
        sheet.paste(im, (x, y + 14))
        d.text((x + 2, y + 1), (labels[i] if labels else os.path.basename(paths[i]))[:52],
               fill=(255, 255, 255))
    sheet.save(out)
    return out

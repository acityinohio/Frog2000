"""The menu tick's own waveforms (lib/src/frog_tick.c, compiled for this
computer), to tell ticks from any other sound in a capture."""
import ctypes
import os
import subprocess

import numpy as np

LIB = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "lib"))
KINDS = ("move", "enter", "back")


def templates(workdir, rate=44100):
    """{kind: samples} without the zeros at the ends"""
    so = os.path.join(workdir, "menutick.so")
    subprocess.check_call([os.environ.get("HOSTCC", "gcc"), "-O1", "-shared", "-fPIC", "-I", LIB + "/include",
                           "-o", so, LIB + "/src/frog_tick.c"])
    f = ctypes.CDLL(so, mode=ctypes.RTLD_LOCAL | os.RTLD_LAZY).frog_tick_synth
    f.restype = ctypes.c_uint
    out = {}
    for i, k in enumerate(KINDS):
        buf = (ctypes.c_int16 * 8192)()
        n = f(buf, len(buf), rate, i)
        x = np.array(buf[:n], float)
        nz = np.nonzero(x)[0]
        out[k] = x[nz[0]:nz[-1] + 1]
    return out


def which(seg, tpl):
    """(kind, likeness 0..1) of a sound: normalised correlation at the best
    of a few shifts, over all of the longer of the two"""
    seg = np.asarray(seg, float)
    best = ("none", 0.0)
    for k, x in tpl.items():
        n = max(len(seg), len(x)) + 16
        b = np.zeros(n)
        b[8:8 + len(x)] = x
        for d in range(17):
            if d + len(seg) > n:
                break
            a = np.zeros(n)
            a[d:d + len(seg)] = seg
            c = float(a @ b / (np.linalg.norm(a) * np.linalg.norm(b) + 1e-9))
            if c > best[1]:
                best = (k, c)
    return best

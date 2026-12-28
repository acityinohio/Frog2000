#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""audiocmp.py: compare a phone recording of the console's speaker with the
exact digital signal the console was asked to play.

README.  A phone recording of a small speaker is shaped by the speaker, the
room and the phone (AGC, response peaks at 2-4 kHz), so its spectrum alone
says little about distortion.  This tool removes everything LINEAR and
measures what is left.  Give it a digital reference WAV (what the emulator or
the test generator produced; any rate, stereo is mixed to mono) and a
recording (any rate).  It

  1. aligns them: log-envelope cross-correlation (300-4000 Hz band, 5 ms
     frames) with a clock-drift search (--drift-ppm range), then sub-sample
     lag per 0.5 s chunk and a linear fit of lag against time (drift to a few
     ppm; positive drift = the console played slow / its clock is slow
     relative to the phone, i.e. pitch error = -drift);
  2. estimates the linear transfer H(f) = Sxy/Sxx (Welch) and the
     magnitude-squared coherence C(f) by band;
  3. reports the distortion-to-signal ratio DSR = sum (1-C) Syy / sum C Syy in
     the band (energy the best linear fit does not explain: distortion,
     added noise, time-varying faults), and the same after subtracting the
     noise floor measured in --floor windows of the recording;
  4. level-dependent gain: per 20 ms frame, recorded band energy against
     the linear prediction (reference through H), binned by the reference's
     digital frame peak (dBFS); a clean channel gives 0 dB at every level,
     clipping gives a gain that falls at the top (the knee = clip point);
  5. the spectral noise floor in --floor windows (dB re. recording full
     scale per band) and in quiet frames of the aligned segment;
  6. self-similarity of the residual at given lags (--lags, seconds: ring or
     period lengths) to flag periodic dropouts or repeated blocks.

Subcommands:
  (write option values that start with '-' as --drift-ppm=-20000:20000:500)
  audiocmp.py cmp REF REC [--ref-span T0:T1] [--rec-span T0:T1] [--floor T0:T1,...]
               [--drift-ppm LO:HI:STEP] [--band LO:HI] [--lags L1,L2] [--plot PNG] [--json]
               (the output is JSON with or without --json)
  audiocmp.py tone REC T0:T1 [--f0 HZ] [--fs-nominal HZ]
               fundamental frequency (pitch error), harmonics H2-H9 and
               THD+N relative to the fundamental for a steady test tone
  audiocmp.py floor REC T0:T1[,T0:T1...]   band noise levels of the windows
  audiocmp.py ceil WAV [--fade 0x20] [--lim-tool SNDTEST] [--frame 735]
               a digital stream (what the player sends, mono or stereo
               mixed) through the console's analog ceiling as the round-5
               plan models it (C*tanh(x*FADE/255/C), C = 0.092 of full
               scale in the mono layout, about -20.7 dBFS [REC]): peak,
               share of samples over the knee (0.7 C) and the level of the
               part the ceiling bends, without and (with --lim-tool, the
               host build of lib/test/sndtest.c run as "sndtest lim N")
               with the player's -6 dBFS limiter.  Like the QEMU gate s18
               gm3, it is a model, not a measurement.

Reading the numbers (synthetic check, music through a band-pass "speaker",
-74 dB noise): clean channel coherence >= 0.98 in 250-4000 Hz; hard clip
6 dB into the peaks 0.94-1.0; hard clip 20 dB into the peaks 0.92 / 0.92 /
0.81 / 0.43 in 250-500 / 500-1k / 1-2k / 2-4k and DSR -8 dB.  Coherence
also drops when the reference is not sample-identical to what was played
(another emulator, input-dependent game audio), so against a different
emulator's output it is only a lower bound on linearity.  Harmonic levels
from "tone" are acoustic: correct them for the speaker's response at the
harmonic frequency (e.g. |H|^2 from a cmp run) before calling them
distortion.

Needs numpy and scipy (matplotlib only for --plot).  Nothing private is
stored: the tool reads the files it is given and prints numbers.
"""
import argparse
import json
import sys

import numpy as np
from scipy import signal
from scipy.io import wavfile

BANDS = [(100, 250), (250, 500), (500, 1000), (1000, 2000), (2000, 4000),
         (4000, 8000), (8000, 16000)]


# ---------------------------------------------------------------- input

def load(path):
    """Mono float (full scale 1.0) and rate."""
    fs, x = wavfile.read(path)
    if x.dtype == np.int16:
        x = x.astype(np.float64) / 32768.0
    elif x.dtype == np.int32:
        x = x.astype(np.float64) / 2147483648.0
    else:
        x = x.astype(np.float64)
    if x.ndim == 2:
        x = x.mean(axis=1)
    return x, float(fs)


def span(x, fs, s):
    if not s:
        return x
    a, b = (float(v) for v in s.split(":"))
    return x[int(a * fs):int(b * fs)]


def to_rate(x, fs, fs_out, factor=1.0):
    """Band-limited resample to fs_out, time-stretched by factor (FFT)."""
    n = int(round(len(x) * fs_out / fs * factor))
    if n <= 0:
        return np.zeros(0)
    return signal.resample(x, n)


def bandpass(x, fs, lo, hi, order=4):
    hi = min(hi, 0.45 * fs)
    sos = signal.butter(order, [lo, hi], btype="band", fs=fs, output="sos")
    return signal.sosfiltfilt(sos, x)


def db(v, floor=1e-20):
    return 10.0 * np.log10(np.maximum(v, floor))


# ---------------------------------------------------------------- alignment

def envelope(x, fs, hop_s=0.005, band=(300, 4000)):
    """Onset strength: positive part of the frame-to-frame rise of the log
    band envelope (robust to level, AGC and the speaker's response)."""
    y = bandpass(x, fs, *band)
    hop = int(fs * hop_s)
    n = len(y) // hop
    e = np.sqrt((y[:n * hop].reshape(n, hop) ** 2).mean(axis=1))
    e = np.log(e + 1e-3 * (e.max() + 1e-12))
    o = np.maximum(np.diff(e, prepend=e[0]), 0)
    return o - o.mean()


def xcorr_peak(a, b):
    """b[t] ~ a[t - lag]: best lag (samples of the inputs) by Pearson
    correlation over the overlap (the shorter fully inside the longer)."""
    swap = len(a) > len(b)
    if swap:
        a, b = b, a
    c = signal.correlate(b, a, mode="valid", method="fft")
    w = len(a)
    cs = np.concatenate([[0], np.cumsum(b)])
    cs2 = np.concatenate([[0], np.cumsum(b * b)])
    sb = cs[w:] - cs[:-w]
    sb2 = cs2[w:] - cs2[:-w]
    va = ((a - a.mean()) ** 2).sum()
    vb = np.maximum(sb2 - sb * sb / w, 1e-30)
    r = (c - a.mean() * sb) / np.sqrt(va * vb + 1e-30)
    lags = np.arange(len(r))
    if swap:
        lags = -lags
    k = int(np.argmax(r))
    return lags[k], r[k], (r, lags)


def frac_peak(c, k):
    if 0 < k < len(c) - 1:
        y0, y1, y2 = c[k - 1], c[k], c[k + 1]
        d = (y0 - 2 * y1 + y2)
        if d != 0:
            return 0.5 * (y0 - y2) / d
    return 0.0


def _fine(ref, rec, fs, ppm, lag_s, band, w_s=0.02, chunk_s=0.5, thr=0.2):
    """Waveform cross-correlation per chunk around (ppm, lag_s)."""
    f = 1 + ppm * 1e-6
    r2 = bandpass(to_rate(ref, fs, fs, f), fs, *band)
    y = bandpass(rec, fs, *band)
    chunk = int(chunk_s * fs)
    w = int(w_s * fs)
    pts = []
    for t0 in range(0, len(r2) - chunk + 1, chunk // 2):
        a = r2[t0:t0 + chunk]
        if np.sqrt((a ** 2).mean()) < 1e-4:
            continue
        c0 = t0 + int(round(lag_s * fs))
        lo_i, hi_i = c0 - w, c0 + chunk + w
        if lo_i < 0 or hi_i > len(y):
            continue
        b = y[lo_i:hi_i]
        c = signal.correlate(b, a, mode="valid", method="fft")
        k = int(np.argmax(np.abs(c)))
        nrm = np.sqrt((a ** 2).sum() * (b[k:k + chunk] ** 2).sum()) + 1e-30
        if abs(c[k]) / nrm < thr:
            continue
        pts.append((t0 / fs, (lo_i + k + frac_peak(np.abs(c), k) - t0) / fs, abs(c[k]) / nrm))
    return pts


def align(ref, rec, fs, drift_ppm=(-20000, 20000, 500), band=(200, 6000),
          max_lag_s=None, ncand=6):
    """ref, rec at the same rate fs.  Returns dict(lag_s, drift, ...):
    rec[t] ~ ref((t - lag) / (1 + drift)) (ref time-stretched by 1+drift).
    Coarse: onset-strength correlation over a drift grid (the reference is
    padded with 0.25 s of silence so its first onset counts); the best
    ncand (drift, lag) peaks then go through the waveform stage, and the
    one with the most well-correlated chunks wins."""
    hop_s = 0.005
    pad = np.zeros(int(0.25 * fs))
    er = envelope(rec, fs, hop_s)
    cands = []
    lo, hi, st = drift_ppm
    for ppm in np.arange(lo, hi + st / 2, st) if st else [lo]:
        f = 1 + ppm * 1e-6
        r2 = to_rate(ref, fs, fs, f) if ppm else ref
        ef = envelope(np.concatenate([pad, r2, pad]), fs, hop_s)
        _, _, (c, lags) = xcorr_peak(ef, er)
        lag_s_all = lags * hop_s + 0.25
        if max_lag_s is not None:
            c = np.where(np.abs(lag_s_all) <= max_lag_s, c, -np.inf)
        pk, _ = signal.find_peaks(np.nan_to_num(c, neginf=-1.0), distance=4)
        if len(c) and np.argmax(c) not in pk:
            pk = np.append(pk, np.argmax(c))
        for k in pk[np.argsort(c[pk])[-3:]]:
            cands.append((float(c[k]), float(ppm), float(lag_s_all[k])))
    cands.sort(reverse=True)
    best = None
    for score, ppm, lag_s in cands[:ncand]:
        pts = _fine(ref, rec, fs, ppm, lag_s, band)
        q = sum(p[2] for p in pts)
        if best is None or q > best[0]:
            best = (q, score, ppm, lag_s, pts)
    q, score, ppm, lag_s, pts = best
    res = {"coarse_ppm": ppm, "coarse_lag_s": lag_s, "env_score": score,
           "chunks": len(pts), "candidates": [(round(c[0], 3), c[1], round(c[2], 3)) for c in cands[:ncand]]}
    if len(pts) >= 3:
        p = np.array(pts)
        wts = p[:, 2] ** 2
        A = np.vstack([np.ones(len(p)), p[:, 0]]).T * np.sqrt(wts)[:, None]
        sol, *_ = np.linalg.lstsq(A, p[:, 1] * np.sqrt(wts), rcond=None)
        resid = p[:, 1] - (sol[0] + sol[1] * p[:, 0])
        res.update(lag_s=float(sol[0]), drift=float((1 + ppm * 1e-6) * (1 + sol[1]) - 1),
                   lag_jitter_ms=float(1e3 * np.sqrt(np.average(resid ** 2, weights=wts))),
                   chunk_corr=float(np.median(p[:, 2])))
    else:
        res.update(lag_s=lag_s, drift=ppm * 1e-6, lag_jitter_ms=None, chunk_corr=None)
    return res


def apply_alignment(ref, rec, fs, al):
    """ref resampled onto rec's time grid: returns (r, y) of equal length."""
    r2 = to_rate(ref, fs, fs, 1 + al["drift"])
    lag = al["lag_s"] * fs
    n0 = int(np.floor(lag))
    fr = lag - n0
    # fractional delay by FFT phase shift
    nf = len(r2)
    F = np.fft.rfft(r2)
    F *= np.exp(-2j * np.pi * np.fft.rfftfreq(nf) * fr)
    r2 = np.fft.irfft(F, nf)
    if n0 >= 0:
        y = rec[n0:n0 + len(r2)]
        r = r2[:len(y)]
    else:
        r = r2[-n0:]
        y = rec[:len(r)]
        r = r[:len(y)]
    return r, y


# ---------------------------------------------------------------- analysis

def transfer(r, y, fs, nper=4096):
    f, sxx = signal.welch(r, fs, nperseg=nper)
    _, syy = signal.welch(y, fs, nperseg=nper)
    _, sxy = signal.csd(r, y, fs, nperseg=nper)
    coh = np.abs(sxy) ** 2 / (sxx * syy + 1e-40)
    H = sxy / (sxx + 1e-40)
    return f, sxx, syy, sxy, coh, H


def band_table(f, sxx, syy, coh, noise=None):
    out = []
    for lo, hi in BANDS:
        m = (f >= lo) & (f < hi)
        if not m.any():
            continue
        e = syy[m].sum()
        un = ((1 - coh[m]) * syy[m]).sum()
        ex = (coh[m] * syy[m]).sum()
        row = {"band": "%d-%d" % (lo, hi), "ref_db": float(db(sxx[m].sum())),
               "rec_db": float(db(e)), "coh_w": float(ex / (e + 1e-40)),
               "dsr_db": float(db(un) - db(ex))}
        if noise is not None:
            nz = noise[m].sum()
            row["floor_db"] = float(db(nz))
            row["dsr_minus_floor_db"] = float(db(max(un - nz, 1e-30)) - db(ex))
        out.append(row)
    return out


def total_dsr(f, syy, coh, band, noise=None):
    m = (f >= band[0]) & (f < band[1])
    un = ((1 - coh[m]) * syy[m]).sum()
    ex = (coh[m] * syy[m]).sum()
    d = {"dsr_db": float(db(un) - db(ex)), "coh_w": float(ex / (syy[m].sum() + 1e-40))}
    if noise is not None:
        nz = noise[m].sum()
        d["floor_vs_explained_db"] = float(db(nz) - db(ex))
        d["dsr_minus_floor_db"] = float(db(max(un - nz, 1e-30)) - db(ex))
    return d


def psd_windows(x, fs, wins, nper=4096):
    ps = []
    for a, b in wins:
        seg = x[int(a * fs):int(b * fs)]
        if len(seg) >= nper:
            f, p = signal.welch(seg, fs, nperseg=nper)
            ps.append(p)
    if not ps:
        return None, None
    return f, np.mean(ps, axis=0)


def predict(r, f, H, fs, nper=4096):
    """r filtered by the estimated H (linear prediction of the recording)."""
    # FIR from H by inverse FFT, centred (H includes the residual sub-ms lag)
    h = np.fft.irfft(H, nper)
    h = np.roll(h, nper // 2) * signal.windows.hann(nper)
    p = signal.fftconvolve(r, h, mode="full")[nper // 2:nper // 2 + len(r)]
    return p


def level_gain(r_raw_peak_frames, r, y, p, fs, band, frame_s=0.02):
    """Per frame: reference digital peak (dBFS), recorded and predicted band energy."""
    yb = bandpass(y, fs, *band)
    pb = bandpass(p, fs, *band)
    hop = int(frame_s * fs)
    n = min(len(yb), len(pb)) // hop
    ey = (yb[:n * hop].reshape(n, hop) ** 2).mean(axis=1)
    ep = (pb[:n * hop].reshape(n, hop) ** 2).mean(axis=1)
    pk = r_raw_peak_frames(n, hop)
    return pk, db(ey), db(ep)


def gain_by_level(pk, ey, ep, edges=(-60, -40, -30, -24, -18, -12, -9, -6, -3, 0.1)):
    """Median (recorded - predicted) dB per reference-peak bin, normalised so the
    quietest populated bin with >= 5 frames is 0 dB (H is fitted on all frames,
    so absolute offsets are meaningless; the SLOPE across levels is the result)."""
    rows = []
    for lo, hi in zip(edges[:-1], edges[1:]):
        m = (pk >= lo) & (pk < hi)
        if m.sum() >= 5:
            rows.append({"peak_dbfs": "%g..%g" % (lo, hi), "frames": int(m.sum()),
                         "gain_db": float(np.median(ey[m] - ep[m]))})
    if rows:
        g0 = rows[0]["gain_db"]
        for rw in rows:
            rw["gain_rel_db"] = rw["gain_db"] - g0
    return rows


def self_similarity(x, fs, lags_s, band=(300, 6000), win_s=0.05):
    """Fraction of 50 ms windows whose normalised correlation with the same
    signal lag_s earlier exceeds 0.7, and the median correlation."""
    y = bandpass(x, fs, *band)
    w = int(win_s * fs)
    out = {}
    for L in lags_s:
        d = int(round(L * fs))
        cs = []
        for t in range(d, len(y) - w, w):
            a, b = y[t:t + w], y[t - d:t - d + w]
            e = np.sqrt((a ** 2).sum() * (b ** 2).sum())
            if e > 0 and np.sqrt((a ** 2).mean()) > 1e-4:
                cs.append((a * b).sum() / e)
        if cs:
            cs = np.array(cs)
            out["%.4f" % L] = {"windows": len(cs), "frac_gt_0.7": float((cs > 0.7).mean()),
                               "median": float(np.median(cs))}
    return out


def compare(ref, fsr, rec, fsy, fs=48000.0, floor_psd=None, drift=(-20000, 20000, 500),
            band=(200, 6000), lags=None, max_lag_s=None, plot=None, title=""):
    r = to_rate(ref, fsr, fs)
    y = to_rate(rec, fsy, fs) if fsy != fs else rec
    al = align(r, y, fs, drift, band, max_lag_s)
    ra, ya = apply_alignment(r, y, fs, al)
    f, sxx, syy, sxy, coh, H = transfer(ra, ya, fs)
    noise = floor_psd
    out = {"align": al, "seconds": len(ra) / fs, "pitch_error_pct": float(-100 * al["drift"]),
           "total": total_dsr(f, syy, coh, band, noise), "bands": band_table(f, sxx, syy, coh, noise),
           "rec_rms_dbfs": float(db((ya ** 2).mean())), "ref_rms_dbfs": float(db((ra ** 2).mean()))}
    p = predict(ra, f, H, fs)
    # reference digital peak per frame (the resampled reference keeps the peaks)
    def peaks(n, hop):
        fr = np.abs(ra[:n * hop]).reshape(n, hop).max(axis=1)
        return 20 * np.log10(fr + 1e-9)
    pk, ey, ep = level_gain(peaks, ra, ya, p, fs, band)
    out["gain_by_level"] = gain_by_level(pk, ey, ep)
    res = ya[:len(p)] - p
    out["residual_vs_rec_db"] = float(db((bandpass(res, fs, *band) ** 2).mean())
                                      - db((bandpass(ya, fs, *band) ** 2).mean()))
    if lags:
        out["self_sim_rec"] = self_similarity(ya, fs, lags)
        out["self_sim_ref"] = self_similarity(ra, fs, lags)
    if plot:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        fig, ax = plt.subplots(3, 1, figsize=(9, 9))
        ax[0].semilogx(f[1:], coh[1:])
        ax[0].set_ylabel("coherence")
        ax[0].set_xlim(50, fs / 2)
        ax[0].set_title(title)
        ax[1].semilogx(f[1:], db(syy[1:]), label="recorded")
        ax[1].semilogx(f[1:], db(np.abs(H[1:]) ** 2 * sxx[1:]), label="linear part")
        ax[1].semilogx(f[1:], db((1 - coh[1:]) * syy[1:]), label="unexplained")
        if noise is not None:
            ax[1].semilogx(f[1:], db(noise[1:]), label="floor (gaps)")
        ax[1].legend(fontsize=7)
        ax[1].set_xlim(50, fs / 2)
        ax[1].set_ylabel("dB")
        ax[2].plot(pk, ey - ep, ".", ms=2)
        ax[2].set_xlabel("reference frame peak dBFS")
        ax[2].set_ylabel("recorded - linear prediction, dB")
        fig.tight_layout()
        fig.savefig(plot, dpi=80)
        plt.close(fig)
    return out


# ---------------------------------------------------------------- tones

def tone(x, fs, f0=1000.0, nh=9):
    """Steady tone: precise frequency (Hann, zero-padded, parabolic on log
    magnitude), harmonic levels re. fundamental, THD+N re. fundamental in
    100 Hz-(nh+0.5)f0 (noise included)."""
    n = len(x)
    w = signal.windows.blackmanharris(n)
    nf = 1 << (4 * n - 1).bit_length()
    X = np.abs(np.fft.rfft((x - x.mean()) * w, nf))
    fr = np.fft.rfftfreq(nf, 1 / fs)
    m = (fr > f0 * 0.8) & (fr < f0 * 1.2)
    k = np.where(m)[0][np.argmax(X[m])]
    lx = np.log(X[k - 1:k + 2] + 1e-30)
    fpk = fr[k] + frac_peak(lx, 1) * (fr[1] - fr[0])
    # harmonic powers from a plain periodogram (energy within +-20 Hz)
    P = np.abs(np.fft.rfft((x - x.mean()) * signal.windows.hann(n))) ** 2
    fp = np.fft.rfftfreq(n, 1 / fs)

    def pw(fc, bw=20.0):
        mm = (fp > fc - bw) & (fp < fc + bw)
        return P[mm].sum()
    p1 = pw(fpk)
    harm = {"H%d" % h: float(db(pw(h * fpk)) - db(p1)) for h in range(2, nh + 1) if h * fpk < fs / 2 - 50}
    band = (fp > 100) & (fp < min(fs / 2 - 10, (nh + 0.5) * fpk))
    thdn = P[band].sum() - p1
    return {"f_hz": float(fpk), "fund_db": float(db(p1 / (np.sum(signal.windows.hann(n) ** 2) * n / 2))),
            "thdn_db": float(db(thdn) - db(p1)), "harmonics": harm}


CEIL_MONO, KNEE = 0.092, 0.7


def ceil_report(x, fade):
    """x: float samples, full scale 1.0."""
    g = fade / 255.0
    y = CEIL_MONO * np.tanh(x * g / CEIL_MONO)
    lin = x * g
    err = y - lin
    pk = float(np.max(np.abs(x))) if len(x) else 0.0
    return {"peak_dbfs": float(db(pk ** 2)) if pk > 0 else None,
            "over_knee_frac": float(np.mean(np.abs(lin) > KNEE * CEIL_MONO)),
            "bend_db": float(db(np.sum(err ** 2)) - db(np.sum(lin ** 2))) if np.any(err) else None}


def ceil_cmd(path, fade, tool, frame):
    import subprocess
    x, fs = load(path)
    out = {"fs": fs, "fade": fade, "no_limiter": ceil_report(x, fade)}
    if tool:
        q = np.clip(np.round(x * 32768), -32768, 32767).astype("<i2")
        p = subprocess.run([tool, "lim", str(frame)], input=q.tobytes(), stdout=subprocess.PIPE,
                           check=True)
        y = np.frombuffer(p.stdout, dtype="<i2").astype(np.float64) / 32768.0
        out["limiter"] = ceil_report(y, fade)
        out["limiter"]["peak_reduction_db"] = float(
            db(float(np.max(np.abs(q.astype(np.float64)))) ** 2) - db(float(np.max(np.abs(y * 32768))) ** 2))
    return out


def band_levels(x, fs):
    f, p = signal.welch(x, fs, nperseg=4096)
    return {"%d-%d" % b: float(db(p[(f >= b[0]) & (f < b[1])].sum() * (f[1] - f[0])))
            for b in BANDS if b[0] < fs / 2}


# ---------------------------------------------------------------- CLI

def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("cmp")
    c.add_argument("ref")
    c.add_argument("rec")
    c.add_argument("--ref-span")
    c.add_argument("--rec-span")
    c.add_argument("--floor", help="rec windows T0:T1,... (seconds into the WHOLE recording)")
    c.add_argument("--drift-ppm", default="-20000:20000:500")
    c.add_argument("--band", default="200:6000")
    c.add_argument("--lags")
    c.add_argument("--plot")
    c.add_argument("--json", action="store_true", help="accepted; every subcommand prints JSON")
    t = sub.add_parser("tone")
    t.add_argument("rec")
    t.add_argument("span")
    t.add_argument("--f0", type=float, default=1000.0)
    t.add_argument("--fs-nominal", type=float, help="rate the console was told: prints the implied real rate")
    fl = sub.add_parser("floor")
    fl.add_argument("rec")
    fl.add_argument("spans")
    ce = sub.add_parser("ceil")
    ce.add_argument("wav")
    ce.add_argument("--fade", type=lambda v: int(v, 0), default=0x20)
    ce.add_argument("--lim-tool")
    ce.add_argument("--frame", type=int, default=735)
    a = ap.parse_args()
    if a.cmd == "cmp":
        ref, fsr = load(a.ref)
        rec, fsy = load(a.rec)
        ref = span(ref, fsr, a.ref_span)
        floor = None
        if a.floor:  # PSD of the floor windows of the whole recording
            floor = psd_windows(rec, fsy, [tuple(float(v) for v in s.split(":"))
                                           for s in a.floor.split(",")])[1]
        rec = span(rec, fsy, a.rec_span)
        d = tuple(float(v) for v in a.drift_ppm.split(":"))
        bd = tuple(float(v) for v in a.band.split(":"))
        lags = [float(v) for v in a.lags.split(",")] if a.lags else None
        out = compare(ref, fsr, rec, fsy, fsy, floor, d, bd, lags, plot=a.plot, title=a.rec)
    elif a.cmd == "tone":
        x, fs = load(a.rec)
        out = tone(span(x, fs, a.span), fs, a.f0)
        out["pitch_error_pct"] = 100 * (out["f_hz"] / a.f0 - 1)
        if a.fs_nominal:
            out["implied_rate_hz"] = a.fs_nominal * out["f_hz"] / a.f0
    elif a.cmd == "ceil":
        out = ceil_cmd(a.wav, a.fade, a.lim_tool, a.frame)
    else:
        x, fs = load(a.rec)
        out = {s: band_levels(span(x, fs, s), fs) for s in a.spans.split(",")}
    json.dump(out, sys.stdout, indent=1)
    print()


if __name__ == "__main__":
    main()

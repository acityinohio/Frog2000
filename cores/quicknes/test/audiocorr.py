#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""audiocorr.py BASE.pcm BASE_RATE NEW.pcm NEW_RATE [--min=R] [--blip-clock=HZ]

Audio gate for a core whose output rate changed by design (docs/design.md §7.3):
the NEW stream must correlate >= MIN_R (default 0.99) with the BASE stream
resampled to NEW_RATE (R default 0.99).

--blip-clock=HZ: both cores synthesise through Blip_Buffer clocked at HZ,
which quantises the clock-to-sample factor to 16 fractional bits
(Blip_Buffer.cpp clock_rate_factor, BLIP_BUFFER_ACCURACY 16), so each stream's
true rate is round(rate / HZ * 65536) * HZ / 65536 (QuickNES at 1789773 Hz:
44100 -> 44105.28, 32000 -> 32007.05).  Resampling between the effective
rates keeps the streams aligned over minutes instead of drifting by about
1e-4 (67 samples per 25 s).

Both files are raw interleaved s16le stereo (nesdump output).  Each stream is
mixed to mono ((L+R)/2; QuickNES duplicates mono anyway), BASE is resampled
to NEW_RATE with an FFT band-limited resampler (spectrum truncated at
min(rates)/2), both have their mean removed, and the Pearson correlation is
taken over the common length minus EDGE seconds at each end (FFT wrap-around
ringing), at every lag in [-MAXLAG, MAXLAG] samples; the best lag is
reported (the Blip_Buffer kernel delay is a fixed number of samples, so it
differs in time between rates).  The best integer lag is then refined in
steps of 1/32 sample over +-0.5 sample (BASE delayed by a phase ramp on its
spectrum, exact for a band-limited stream): a constant delay of a few
microseconds is not a difference in the audio.  The verdict uses the refined
value; the integer-lag value is printed as corr_int.  rms_base/rms_new and
the SILENT verdict are measured over the same span.

Prints one line:
  corr=<r at best sub-sample lag> lag=<samples> corr_int=<r at best integer lag>
  lag_int=<samples> corr0=<r at lag 0> rms_base=<..> rms_new=<..> n=<..> verdict=PASS|FAIL|SILENT
Exit status 0 for PASS or SILENT (both streams below the silence threshold),
1 for FAIL.
"""
import sys

import numpy as np

MAXLAG = 16       # samples at NEW_RATE
FRAC_STEPS = 16   # sub-sample lags tried: i / (2 * FRAC_STEPS), |i| <= FRAC_STEPS
EDGE = 0.25       # seconds ignored at each end
SILENT_RMS = 4.0  # s16 units: below this a stream is treated as silence


def load_mono(path):
    a = np.fromfile(path, dtype="<i2").astype(np.float64)
    if a.size % 2:
        a = a[:-1]
    a = a.reshape(-1, 2)
    return (a[:, 0] + a[:, 1]) * 0.5


def resample(x, fin, fout):
    """Band-limited resample by spectrum truncation (periodic assumption)."""
    n = x.size
    m = int(round(n * fout / fin))
    if n == 0 or m == 0:
        return np.zeros(m)
    X = np.fft.rfft(x)
    Y = np.zeros(m // 2 + 1, dtype=complex)
    k = min(Y.size, X.size)
    Y[:k] = X[:k]
    if fout < fin and m % 2 == 0:
        Y[-1] = Y[-1].real  # Nyquist bin of the output must be real
    return np.fft.irfft(Y, m) * (m / n)


def pearson(a, b):
    a = a - a.mean()
    b = b - b.mean()
    d = np.sqrt((a * a).sum() * (b * b).sum())
    return float((a * b).sum() / d) if d > 0 else 0.0


def blip_rate(rate, clock):
    return int(rate / clock * 65536 + 0.5) * clock / 65536.0


def main(argv):
    pos = [a for a in argv[1:] if not a.startswith("--")]
    opts = dict(a[2:].split("=", 1) for a in argv[1:] if a.startswith("--") and "=" in a)
    if len(pos) != 4 or set(opts) - {"min", "blip-clock"}:
        sys.stderr.write(__doc__)
        return 2
    base_path, base_rate, new_path, new_rate = pos[0], float(pos[1]), pos[2], float(pos[3])
    min_r = float(opts.get("min", 0.99))
    if "blip-clock" in opts:
        clock = float(opts["blip-clock"])
        base_rate, new_rate = blip_rate(base_rate, clock), blip_rate(new_rate, clock)
    base = load_mono(base_path)
    new = load_mono(new_path)
    ref = resample(base - base.mean(), base_rate, new_rate)
    n = min(ref.size, new.size)
    ref, new = ref[:n], new[:n] - new[:n].mean()
    e = int(EDGE * new_rate)
    lo, hi = e + MAXLAG, n - e - MAXLAG
    if hi - lo < int(new_rate):  # need at least one second
        print("corr=nan lag=0 corr0=nan rms_base=nan rms_new=nan n=%d verdict=FAIL (too short)" % n)
        return 1
    # levels over the compared span (a click in the first EDGE seconds and
    # silence afterwards is silence)
    rb, rn = ref[lo:hi], new[lo - MAXLAG:hi + MAXLAG]
    rms_b = float(np.sqrt(np.mean((rb - rb.mean()) ** 2)))
    rms_n = float(np.sqrt(np.mean((rn - rn.mean()) ** 2)))
    if rms_b < SILENT_RMS and rms_n < SILENT_RMS:
        print("corr=nan lag=0 corr0=nan rms_base=%.2f rms_new=%.2f n=%d verdict=SILENT" % (rms_b, rms_n, n))
        return 0
    best, best_lag, r0 = -2.0, 0, 0.0
    for lag in range(-MAXLAG, MAXLAG + 1):
        r = pearson(ref[lo:hi], new[lo + lag:hi + lag])
        if lag == 0:
            r0 = r
        if r > best:
            best, best_lag = r, lag
    # sub-sample refinement: REF is band-limited, so delaying it by a
    # fraction of a sample is exact as a phase ramp on its spectrum
    fbest, flag = best, float(best_lag)
    spec = np.fft.rfft(ref)
    w = 2j * np.pi * np.arange(spec.size) / ref.size
    for i in range(-FRAC_STEPS, FRAC_STEPS + 1):
        d = i / (2.0 * FRAC_STEPS)
        if i == 0:
            continue
        shifted = np.fft.irfft(spec * np.exp(-w * d), ref.size)
        r = pearson(shifted[lo:hi], new[lo + best_lag:hi + best_lag])
        if r > fbest:
            fbest, flag = r, best_lag + d
    verdict = "PASS" if fbest >= min_r else "FAIL"
    print("corr=%.6f lag=%.3f corr_int=%.6f lag_int=%d corr0=%.6f rms_base=%.2f rms_new=%.2f n=%d verdict=%s"
          % (fbest, flag, best, best_lag, r0, rms_b, rms_n, n, verdict))
    return 0 if verdict == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))

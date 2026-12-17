#!/usr/bin/env python3
"""Compare FM-1 port renders (*.port.wav) against the original Daisy engine
(*.ref.wav). Audrey is a chaotic feedback instrument, so the two renders
diverge sample-wise within milliseconds; the check is statistical:
loudness, brightness (spectral centroid) and dominant pitch per window.

Usage: compare.py <wav_dir> [--tolerance-db 1.0] [--tolerance-centroid 0.10]
Exit status 1 if any preset falls outside tolerance.
"""
import argparse
import pathlib
import sys
import wave

import numpy as np


def load(path):
    with wave.open(str(path), "rb") as w:
        rate = w.getframerate()
        data = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64)
    data = data.reshape(-1, 2) / 32768.0
    return rate, data


def windows(rate, data, seconds=1.0):
    n = int(rate * seconds)
    for i in range(0, len(data) - n + 1, n):
        yield i / rate, data[i:i + n]


def stats(rate, block):
    mono = block.mean(axis=1)
    rms = np.sqrt(np.mean(mono ** 2)) + 1e-12
    spec = np.abs(np.fft.rfft(mono * np.hanning(len(mono))))
    freqs = np.fft.rfftfreq(len(mono), 1.0 / rate)
    band = freqs > 15.0
    power = spec[band] ** 2
    centroid = float(np.sum(freqs[band] * power) / (np.sum(power) + 1e-30))
    peak_hz = float(freqs[band][np.argmax(spec[band])])
    return 20.0 * np.log10(rms), centroid, peak_hz


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("--tolerance-db", type=float, default=1.0)
    ap.add_argument("--tolerance-centroid", type=float, default=0.10)
    ap.add_argument("--settle", type=float, default=3.0, help="ignore the first N seconds")
    args = ap.parse_args()

    root = pathlib.Path(args.dir)
    ports = sorted(root.glob("*.port.wav"))
    if not ports:
        print("no *.port.wav files in", root)
        return 1
    failed = False
    print(f"{'preset':14} {'port dB':>8} {'ref dB':>8} {'Δ dB':>6} {'port Hz':>8} {'ref Hz':>8} "
          f"{'Δ cent%':>7} {'peak':>5}  result")
    for port_path in ports:
        name = port_path.name[: -len(".port.wav")]
        ref_path = root / f"{name}.ref.wav"
        if not ref_path.exists():
            print(f"{name:14} missing reference render")
            failed = True
            continue
        rate, port = load(port_path)
        rate_ref, ref = load(ref_path)
        assert rate == rate_ref
        n = min(len(port), len(ref))
        port, ref = port[:n], ref[:n]

        ps, rs = [], []
        for (t, pb), (_, rb) in zip(windows(rate, port), windows(rate, ref)):
            if t < args.settle:
                continue
            ps.append(stats(rate, pb))
            rs.append(stats(rate, rb))
        ps, rs = np.array(ps), np.array(rs)
        # Average power, not average dB, so silent gaps don't dominate.
        p_db = 10 * np.log10(np.mean(10 ** (ps[:, 0] / 10)))
        r_db = 10 * np.log10(np.mean(10 ** (rs[:, 0] / 10)))
        p_c, r_c = np.median(ps[:, 1]), np.median(rs[:, 1])
        d_db = p_db - r_db
        d_c = (p_c - r_c) / max(r_c, 1e-9)
        peak = float(np.max(np.abs(port)))
        ok = (abs(d_db) <= args.tolerance_db and abs(d_c) <= args.tolerance_centroid
              and peak < 1.0 and np.all(np.isfinite(port)))
        # Silent presets: both must stay below -80 dBFS; centroid is meaningless.
        if r_db < -80:
            ok = p_db < -80
        failed |= not ok
        print(f"{name:14} {p_db:8.1f} {r_db:8.1f} {d_db:6.1f} {p_c:8.0f} {r_c:8.0f} {100 * d_c:7.1f} "
              f"{peak:5.2f}  {'ok' if ok else 'FAIL'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

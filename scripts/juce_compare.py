#!/usr/bin/env python3
"""Compare two renders of the factory presets (interleaved stereo float32,
<index>.f32 per preset): the plugin engine (build/engine-render) against the
web engine (tests/web-render.mjs). The C++ and the wasm that faust-rs writes
for the same program differ in the last bits (their pow, exp, sin are not the
same), and random unison phases then drift apart: the test is on the 50 ms RMS
envelope, within 30 dB of the loudest window, and on the level.

    python3 scripts/juce_compare.py build/cpp build/web [--tol 0.5]
"""
import argparse, json, os, sys
import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("a"); ap.add_argument("b")
    ap.add_argument("--tol", type=float, default=0.5, help="largest RMS envelope difference, dB")
    args = ap.parse_args()
    names = [p["name"] for p in json.load(open(os.path.join(ROOT, "presets", "factory.json")))["presets"]]
    W, bad, rows = 2400, 0, []
    for i, name in enumerate(names):
        a = np.fromfile(os.path.join(args.a, f"{i}.f32"), dtype=np.float32).reshape(-1, 2).astype(np.float64)
        b = np.fromfile(os.path.join(args.b, f"{i}.f32"), dtype=np.float32).reshape(-1, 2).astype(np.float64)
        n = min(len(a), len(b)) // W
        ra = np.sqrt((a[:n * W] ** 2).reshape(n, W, 2).mean(axis=(1, 2)))
        rb = np.sqrt((b[:n * W] ** 2).reshape(n, W, 2).mean(axis=(1, 2)))
        m = ra > ra.max() * 0.03
        d = float(np.abs(20 * np.log10(np.maximum(rb[m], 1e-30) / ra[m])).max()) if m.any() else 0.0
        exact = np.array_equal(a, b)
        rows.append((d, i, name, exact))
        bad += d > args.tol
    rows.sort(reverse=True)
    for d, i, name, exact in rows[:10]:
        print(f"{i:3d} {name:22s} max |dRMS| {d:6.3f} dB{'  (identical)' if exact else ''}")
    print(f"{sum(r[3] for r in rows)} identical, {bad} of {len(rows)} beyond {args.tol} dB")
    sys.exit(1 if bad else 0)

if __name__ == "__main__":
    main()

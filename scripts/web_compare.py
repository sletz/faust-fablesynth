#!/usr/bin/env python3
"""Compare the web version with the original engine, preset by preset.

The web engine (web/fablesynth-engine.js and the WebAssembly modules of
`make web`, single precision) renders each factory preset in Node
(tests/web-render.mjs) as the page plays it: one note through the polyphonic
host and the effect chain. The original renders the same note (build/
render_ref, Engine::render then Fx::process). Both are described by faustprobe
(see compare.py) and compared on the held level, the release level, the
centroid and the width, with compare.py's tolerances.

Start phases are random on both sides: a preset whose level depends on them
(unison, an oscillator at the sub's pitch) can be flagged here while
compare.py, which renders several seeds, accepts it.

Usage: web_compare.py [--faustprobe PATH] [--only 0,5,7] [--json out.json]
"""
import argparse
import json
import os
import subprocess
import sys
import tempfile

import numpy as np
from scipy.io import wavfile

import compare as C


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--faustprobe", default=os.environ.get(
        "FAUSTPROBE", os.path.join(C.ROOT, "..", "faust-rs", "target", "release", "faustprobe")))
    ap.add_argument("--only", default="")
    ap.add_argument("--json", default="")
    args = ap.parse_args()
    fp = args.faustprobe
    table = json.load(open(os.path.join(C.ROOT, "presets", "factory.json")))
    presets = table["presets"]
    idx = [int(i) for i in args.only.split(",")] if args.only else list(range(len(presets)))
    tmp = tempfile.mkdtemp(prefix="fsweb")
    thru = os.path.join(tmp, "thru.dsp")
    open(thru, "w").write("process = _, _;\n")
    C.run(["node", os.path.join(C.ROOT, "tests", "web-render.mjs"), tmp, "--presets", ",".join(map(str, idx)),
           "--note", str(C.NOTE), "--vel", str(C.VEL_MIDI), "--sr", str(C.SR), "--len", str(C.LEN),
           "--gate", str(C.GATE)])
    report, bad = [], 0
    for i in idx:
        name = presets[i]["name"]
        web = np.fromfile(os.path.join(tmp, "%d.f32" % i), dtype=np.float32).reshape(-1, 2)
        wavfile.write(os.path.join(tmp, "web%d.wav" % i), C.SR, web)
        pre = os.path.join(tmp, "ref%d" % i)
        C.run([os.path.join(C.ROOT, "build", "render_ref"), "--preset", str(i), "--note", str(C.NOTE),
               "--vel", "%.9g" % (C.VEL_MIDI / 127), "--sr", str(C.SR), "--len", str(C.LEN),
               "--gate", str(C.GATE), "--out", pre])
        ref = np.fromfile(pre + ".fx.f64").reshape(-1, 2).astype(np.float32)
        wavfile.write(pre + ".wav", C.SR, ref)
        f = C.describe_wav(fp, os.path.join(tmp, "web%d.wav" % i), thru)
        r = C.describe_wav(fp, pre + ".wav", thru)
        for d in (f, r):
            d["level"] = d["loudness"] + d["sustain:0.5..1.4"]
            d["tail"] = d["loudness"] + d["sustain:1.6..2.4"]
        flagged = []
        for k, tol in C.TOL.items():
            a, b = C.metric(f, k), C.metric(r, k)
            if np.isnan(a) and np.isnan(b):
                continue
            if not (abs(a - b) <= tol):
                flagged.append(k)
        bad += bool(flagged)
        report.append({"index": i, "name": name, "web": f, "ref": r, "flagged": flagged})
        print("%2d %-18s M %6.1f/%6.1f  T %6.1f/%6.1f  C %5.0f/%5.0f  W %5.1f/%5.1f%s" % (
            i, name[:18], f["level"], r["level"], f["tail"], r["tail"], f["centroid:0.1..1.4"],
            r["centroid:0.1..1.4"], max(-60, f["width:0.1..1.4"]), max(-60, r["width:0.1..1.4"]),
            ("  !" + ",".join(flagged)) if flagged else ""))
        sys.stdout.flush()
    print("# web/ref: M held level dBFS, T release level dBFS, C centroid Hz, W width dB; %d of %d presets flagged"
          % (bad, len(idx)))
    if args.json:
        json.dump(report, open(args.json, "w"), indent=1)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Compare the effect chain alone, sample by sample: the original engine's dry
render goes through both the original Fx (build/render_ref) and the port's
dsp/effect.dsp (faustprobe, --in file:), so both chains see the same input
and nothing random is left (the voices' start phases stay out of it).

For each preset, prints the level of the reference output over the held part
and the release, and the residual (port - reference) in each, in dB relative
to the louder of the two parts;
the latency of the port against the reference (it must be 0); and which FX
stages the preset turns on. A residual below about -30 dB means the chains
agree; control-rate ramps of the original and per-sample ones of the port
leave some.

Usage: fx_compare.py [--only 0,5] [--set pid=v ...] [--json out.json]
"""
import argparse
import json
import os
import sys
import tempfile

import numpy as np
from scipy.io import wavfile

import compare as C

STAGES = ("eq", "ott", "comp", "drive", "chorus", "delay", "reverb")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--faustprobe", default=os.environ.get(
        "FAUSTPROBE", os.path.join(C.ROOT, "..", "faust-rs", "target", "release", "faustprobe")))
    ap.add_argument("--only", default="")
    ap.add_argument("--set", action="append", default=[])
    ap.add_argument("--json", default="")
    args = ap.parse_args()
    fp = args.faustprobe
    table = json.load(open(os.path.join(C.ROOT, "presets", "factory.json")))
    presets = table["presets"]
    idx = [int(i) for i in args.only.split(",")] if args.only else list(range(len(presets)))
    tmp = tempfile.mkdtemp(prefix="fsfx")
    effect = os.path.join(C.ROOT, "dsp", "effect.dsp")
    epaths = C.list_params(fp, effect, [])
    warm = int(C.WARM * C.SR)
    total = warm + int(C.LEN * C.SR)
    held = slice(warm + int(0.1 * C.SR), warm + int(C.GATE * C.SR))
    rel = slice(warm + int(C.GATE * C.SR), total)
    report = []
    print("%2s %-18s %8s %8s %8s %8s %4s  %s" % ("", "preset", "ref held", "res held", "ref rel", "res rel", "lag", "stages"))
    for i in idx:
        vals = C.preset_values(table, presets[i])
        for kv in args.set:
            k, v = kv.split("=")
            vals[k] = float(v)
        pre = os.path.join(tmp, "ref%d" % i)
        cmd = [os.path.join(C.ROOT, "build", "render_ref"), "--note", str(C.NOTE), "--vel",
               "%.9g" % (C.VEL_MIDI / 127), "--sr", str(C.SR), "--len", str(C.LEN), "--gate", str(C.GATE),
               "--warm", str(C.WARM), "--out", pre]
        for k, v in vals.items():
            cmd += ["--set", "%s=%.9g" % (k, v)]
        C.run(cmd)
        dry = np.fromfile(pre + ".dry.f64").reshape(-1, 2)
        ref = np.fromfile(pre + ".fx.f64").reshape(-1, 2)
        # the FX's input: the warm-up's silence, then the dry voices (the third
        # input, voice activity, is unused by the chain)
        x = np.zeros((total, 3), dtype=np.float32)
        x[warm:, :2] = dry[:total - warm]
        wav = pre + ".in.wav"
        wavfile.write(wav, C.SR, x)
        sets = []
        for k, p in epaths.items():
            if k in vals:
                sets += ["--set", "%s=%.9g" % (p, vals[k])]
        C.run([fp, "--double", "-I", os.path.join(C.ROOT, "dsp"), "--sr", str(C.SR), "-n", str(total), "--clamp",
               "--quiet", "--in", "file:" + wav, *sets, "--out", pre + ".port.npy", effect])
        port = np.load(pre + ".port.npy")[:, :2]  # the third output is the activity gate's flag
        r = np.zeros((total, 2))
        r[warm:] = ref[:total - warm]
        # latency check: best lag of the port against the reference, on the left channel
        a, b = r[held, 0], port[held, 0]
        lags = range(-4, 5)
        lag = max(lags, key=lambda l: np.dot(a[8:-8], np.roll(b, -l)[8:-8]))

        def db(e):
            return 10 * np.log10(max(e, 1e-30))
        # residuals relative to the louder of the two parts, so that a release
        # that has faded to silence does not turn rounding into a large ratio
        e = {}
        loud = max(np.mean(r[held] ** 2), np.mean(r[rel] ** 2))
        for name, sl in (("held", held), ("rel", rel)):
            sig = np.mean(r[sl] ** 2)
            res = np.mean((port[sl] - r[sl]) ** 2)
            e[name] = (db(sig), db(res) - db(loud))
        stages = [s for s in STAGES if vals.get("fx.%s.on" % s, 0) > 0.5]
        report.append({"index": i, "name": presets[i]["name"], "ref_held": e["held"][0], "res_held": e["held"][1],
                       "ref_rel": e["rel"][0], "res_rel": e["rel"][1], "lag": lag, "stages": stages})
        print("%2d %-18s %8.1f %8.1f %8.1f %8.1f %4d  %s" % (i, presets[i]["name"][:18], e["held"][0], e["held"][1],
                                                         e["rel"][0], e["rel"][1], lag, " ".join(stages)))
        sys.stdout.flush()
    if args.json:
        json.dump(report, open(args.json, "w"), indent=1)


if __name__ == "__main__":
    main()

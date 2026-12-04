#!/usr/bin/env python3
"""Compare the Faust port with the original engine, preset by preset.

For each factory preset, one note (C4, velocity 102/127, held 1.5 s, 2.5 s
rendered at 48 kHz) is played by
  - the original engine: build/render_ref (tools/render_ref.cpp), Engine::render
    then Fx::process, written as WAV and described by faustprobe through a
    pass-through program, so that both sides use the same definitions;
  - the Faust port: faustprobe on the voice alone (dry) and through the
    polyphonic wrapper with the effect (wet), every preset in one compilation
    (--points).
Two implementations never agree sample by sample (random phases, per-block
versus per-sample modulation); their envelopes, levels and brightness must.

Both sides first run WARM seconds of silence, so that the smoothers of the FX
reach their targets before the note (the original's compressor threshold
starts at -16 dB in prepare(), the port's effect starts from its own initial
state); the descriptors are measured from the note-on.

Start phases are random on both sides (unison voices, oscillators against the
sub), and a level can move by several dB from one draw to the next. The port
is therefore rendered with several seeds (velocities around 102: the voice's
generator is seeded by key, velocity and note-on time), and a render is
flagged only when the reference lies outside the range of the seeds, widened
by the tolerance.

Usage: compare.py [--faustprobe PATH] [--only 0,5,7] [--json out.json]
"""
import argparse
import csv
import json
import os
import re
import subprocess
import sys
import tempfile

import numpy as np
from scipy.io import wavfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SR = 48000
LEN = 2.5
GATE = 1.5
WARM = 0.25
NOTE = 60
VEL_MIDI = 102
DESCRIBE = "loudness,attack,decay:20,sustain:0.5..1.4,sustain:1.6..2.4,centroid:0.1..1.4,width:0.1..1.4"
# |faust - ref| beyond these is reported. "level" is the mean level of the held
# part (loudness + sustain, dBFS), "tail" the release's (dBFS): means over many
# frames, so that random start phases matter less than in the loudest frame.
# Centroids are compared as log2 ratios.
TOL = {"level": 1.5, "tail": 4.0, "centroid:0.1..1.4": 0.15, "width:0.1..1.4": 3.0}
SEEDS = [VEL_MIDI, 100, 101, 103, 104]   # the first one is the reported render
FLOOR = -100.0                            # levels below are silence
NOT_VOICE = ("key", "gain", "gate", "bend", "glidefrom")


def metric(d, k):
    """The compared quantity: dB (floored), log2 Hz for centroids, widths floored at -60."""
    v = d.get(k, float("nan"))
    if k.startswith("width"):
        return max(v, -60.0)
    if k.startswith("centroid"):
        return np.log2(v) if v > 0 else float("nan")
    return max(v, FLOOR) if not np.isnan(v) else v


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.returncode != 0:
        raise RuntimeError("%s failed:\n%s" % (" ".join(cmd[:3]), r.stderr[-4000:]))
    return r.stdout


def list_params(fp, dsp, extra):
    out = run([fp, "-I", os.path.join(ROOT, "dsp"), *extra, "--list-params", dsp])
    paths = {}
    for line in out.splitlines()[1:]:
        f = line.split()
        if len(f) >= 2 and f[0].startswith("/") and f[1] != "bargraph":
            paths[f[0].rsplit("/", 1)[1]] = f[0]
    return paths


def wet_params(fp, dsp):
    """Controls of the polyphonic instrument: --list-params under --nvoices
    lists the voice's; the effect's (dsp/effect.dsp) are addressed by name."""
    paths = list_params(fp, dsp, ["--nvoices", "1"])
    for name in list_params(fp, os.path.join(ROOT, "dsp", "effect.dsp"), []):
        paths.setdefault(name, name)
    return paths


def preset_values(table, preset):
    vals = {p["pid"]: p["def"] for p in table["params"]}
    vals.update(preset["params"])
    return vals


def write_points(path, paths, rows):
    cols = sorted(paths)
    with open(path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow([paths[c] for c in cols])
        for vals in rows:
            w.writerow(["%.9g" % vals[c] for c in cols])


def parse_points_output(out, ncols):
    """Rows of a --points render: the control columns, then one per descriptor."""
    lines = [l for l in out.splitlines() if l and not l.startswith("#")]
    head = next(csv.reader([lines[0]]))
    desc = head[ncols:]
    res = []
    for l in lines[1:]:
        v = next(csv.reader([l]))
        res.append({d: float(x) for d, x in zip(desc, v[ncols:])})
    return res


def describe_wav(fp, wav, thru, describe=None):
    out = run([fp, "--double", "--sr", str(SR), "-n", str(int(LEN * SR)), "--in", "file:" + wav,
               "--quiet", "--describe", describe or DESCRIBE, thru])
    m = re.search(r"# describe (.*)", out)
    res = {}
    for kv in m.group(1).split():
        k, v = kv.rsplit("=", 1)
        res[k] = float(v)
    return res


def add_levels(d):
    if "loudness" in d and "sustain:0.5..1.4" in d:
        d["level"] = d["loudness"] + d["sustain:0.5..1.4"]
    if "loudness" in d and "sustain:1.6..2.4" in d:
        d["tail"] = d["loudness"] + d["sustain:1.6..2.4"]
    return d


class Faust:
    """faustprobe renders of the port, after WARM seconds of silence."""

    def __init__(self, fp, tmp, describe=None):
        self.fp, self.tmp = fp, tmp
        self.describe = describe or DESCRIBE
        self.inc = ["-I", os.path.join(ROOT, "dsp")]
        self.dry_dsp = os.path.join(tmp, "dry.dsp")
        open(self.dry_dsp, "w").write('process = library("fablesynth.dsp").voice : _, _, !;\n')
        self.wet_dsp = os.path.join(ROOT, "dsp", "fablesynth.dsp")
        self.warm = int(WARM * SR)
        self.frames = self.warm + int(LEN * SR)
        self.gate = int(GATE * SR)
        self._dpaths = self._wpaths = None

    def common(self):
        return [self.fp, "--double", *self.inc, "--sr", str(SR), "-n", str(self.frames), "--skip",
                str(self.warm), "--clamp"]

    def dry(self, rows, vel=VEL_MIDI):
        """The voice alone, one render per row (dict pid -> value; 'gain' may be in it)."""
        if self._dpaths is None:
            self._dpaths = list_params(self.fp, self.dry_dsp, [])
            for k in NOT_VOICE:
                if k != "gain":
                    self._dpaths.pop(k, None)
        rows = [dict(r, gain=r.get("gain", vel / 127)) for r in rows]
        csvp = os.path.join(self.tmp, "dry.csv")
        write_points(csvp, self._dpaths, rows)
        out = run(self.common() + ["--set", "key=%d" % NOTE, "--at", str(self.warm), "gate=1",
                                   "--at", str(self.warm + self.gate), "gate=0",
                                   "--points", csvp, "--describe", self.describe, self.dry_dsp])
        return [add_levels(d) for d in parse_points_output(out, len(self._dpaths))]

    def wet(self, rows, vel=VEL_MIDI):
        """One voice of the polyphonic instrument then the effect, one render per row."""
        if self._wpaths is None:
            self._wpaths = wet_params(self.fp, self.wet_dsp)
            for k in NOT_VOICE:
                self._wpaths.pop(k, None)
        csvp = os.path.join(self.tmp, "wet.csv")
        write_points(csvp, self._wpaths, rows)
        out = run(self.common() + ["--nvoices", "1", "--note", "%d:%d@%d..%d" % (
            NOTE, vel, self.warm, self.warm + self.gate), "--points", csvp, "--describe", self.describe,
            self.wet_dsp])
        return [add_levels(d) for d in parse_points_output(out, len(self._wpaths))]


class Reference:
    """build/render_ref renders of the original engine, described like the port's."""

    def __init__(self, fp, tmp, describe=None):
        self.fp, self.tmp = fp, tmp
        self.describe = describe or DESCRIBE
        self.thru = os.path.join(tmp, "thru.dsp")
        open(self.thru, "w").write("process = _, _;\n")
        self.n = 0

    def render(self, preset=None, values=None):
        """{"dry": descriptors, "fx": descriptors} for a preset index or a full value set."""
        self.n += 1
        pre = os.path.join(self.tmp, "ref%d" % self.n)
        cmd = [os.path.join(ROOT, "build", "render_ref"), "--note", str(NOTE), "--vel", "%.9g" % (VEL_MIDI / 127),
               "--sr", str(SR), "--len", str(LEN), "--gate", str(GATE), "--warm", str(WARM), "--out", pre]
        if preset is not None:
            cmd += ["--preset", str(preset)]
        for k, v in (values or {}).items():
            cmd += ["--set", "%s=%.9g" % (k, v)]
        run(cmd)
        res = {}
        for kind in ("dry", "fx"):
            x = np.fromfile(pre + "." + kind + ".f64").reshape(-1, 2).astype(np.float32)
            wavfile.write(pre + "." + kind + ".wav", SR, x)
            res[kind] = add_levels(describe_wav(self.fp, pre + "." + kind + ".wav", self.thru, self.describe))
        return res


def judge(seeds, ref):
    """Descriptors outside the seeds' range widened by the tolerance; the ranges."""
    flagged, spread = [], {}
    for k, tol in TOL.items():
        vals = [v for v in (metric(d, k) for d in seeds) if not np.isnan(v)]
        r = metric(ref, k)
        if not vals or np.isnan(r):
            spread[k] = (float("nan"), float("nan"))
            if bool(vals) != (not np.isnan(r)):
                flagged.append(k)
            continue
        spread[k] = (min(vals), max(vals))
        if r < spread[k][0] - tol or r > spread[k][1] + tol:
            flagged.append(k)
    return flagged, spread


def fmt(f, r, spread, flagged):
    def lv(k):
        a, b = max(FLOOR, f[k]), max(FLOOR, r[k])
        lo, hi = spread[k]
        return "%6.1f/%6.1f [%6.1f..%6.1f]" % (a, b, lo, hi) if lo == lo else "%6.1f/%6.1f" % (a, b)
    return "M %s  T %s  C %5.0f/%5.0f  W %5.1f/%5.1f%s" % (
        lv("level"), lv("tail"), f["centroid:0.1..1.4"], r["centroid:0.1..1.4"],
        max(-60, f["width:0.1..1.4"]), max(-60, r["width:0.1..1.4"]),
        ("  !" + ",".join(flagged)) if flagged else "")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--faustprobe", default=os.environ.get(
        "FAUSTPROBE", os.path.join(ROOT, "..", "faust-rs", "target", "release", "faustprobe")))
    ap.add_argument("--only", default="")
    ap.add_argument("--json", default="")
    args = ap.parse_args()
    fp = args.faustprobe
    table = json.load(open(os.path.join(ROOT, "presets", "factory.json")))
    presets = table["presets"]
    idx = [int(i) for i in args.only.split(",")] if args.only else list(range(len(presets)))
    rows = [preset_values(table, presets[i]) for i in idx]
    tmp = tempfile.mkdtemp(prefix="fscmp")
    faust, ref = Faust(fp, tmp), Reference(fp, tmp)

    # dry: every seed in one compilation (the velocity is a control of the voice);
    # wet: one compilation per seed (the velocity is the note's).
    dall = faust.dry([dict(r, gain=v / 127) for r in rows for v in SEEDS])
    dry = [dall[n * len(SEEDS):(n + 1) * len(SEEDS)] for n in range(len(idx))]
    wall = [faust.wet(rows, vel=v) for v in SEEDS]
    wet = [[w[n] for w in wall] for n in range(len(idx))]

    report, bad = [], 0
    for n, i in enumerate(idx):
        r = ref.render(preset=i)
        entry = {"index": i, "name": presets[i]["name"]}
        lines = []
        for kind, seeds in (("dry", dry[n]), ("fx", wet[n])):
            flagged, spread = judge(seeds, r[kind])
            entry[kind] = {"faust": seeds[0], "seeds": seeds, "ref": r[kind], "flagged": flagged}
            bad += bool(flagged)
            lines.append(fmt(seeds[0], r[kind], spread, flagged))
        report.append(entry)
        print("%2d %-18s dry %s" % (i, presets[i]["name"][:18], lines[0]))
        print("   %-18s fx  %s" % ("", lines[1]))
        sys.stdout.flush()
    print("# faust/ref [faust range over %d seeds]: M held level dBFS, T release level dBFS, C centroid Hz,"
          " W width dB; %d of %d renders flagged" % (len(SEEDS), bad, 2 * len(idx)))
    if args.json:
        json.dump(report, open(args.json, "w"), indent=1)


if __name__ == "__main__":
    main()

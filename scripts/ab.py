#!/usr/bin/env python3
"""A/B one patch: a factory preset with overrides, original engine against the
Faust port, described by faustprobe (see compare.py: same note, warm-up and
descriptors). Several variants run in one compilation of the port.

Usage: ab.py PRESET [--set pid=v ...] [--variant 'pid=v pid=v' ...] [--fx] [--describe LIST]
  ab.py 3 --variant '' --variant 'filter.on=0' --variant 'mat1.amt=0 mat2.amt=0'
"""
import argparse
import json
import os
import tempfile

import compare as C


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("preset", type=int)
    ap.add_argument("--set", action="append", default=[])
    ap.add_argument("--variant", action="append", default=None)
    ap.add_argument("--fx", action="store_true", help="through the effect (polyphonic wrapper)")
    ap.add_argument("--vel", type=int, default=C.VEL_MIDI, help="velocity of the port's note (its seed)")
    ap.add_argument("--describe", default=C.DESCRIBE)
    ap.add_argument("--faustprobe", default=os.environ.get(
        "FAUSTPROBE", os.path.join(C.ROOT, "..", "faust-rs", "target", "release", "faustprobe")))
    args = ap.parse_args()
    table = json.load(open(os.path.join(C.ROOT, "presets", "factory.json")))
    base = C.preset_values(table, table["presets"][args.preset])
    for kv in args.set:
        k, v = kv.split("=")
        base[k] = float(v)
    variants = args.variant if args.variant is not None else [""]
    rows = []
    for var in variants:
        r = dict(base)
        for kv in var.split():
            k, v = kv.split("=")
            r[k] = float(v)
        rows.append(r)
    tmp = tempfile.mkdtemp(prefix="fsab")
    faust = C.Faust(args.faustprobe, tmp, args.describe)
    ref = C.Reference(args.faustprobe, tmp, args.describe)
    fres = faust.wet(rows, vel=args.vel) if args.fx else faust.dry(rows, vel=args.vel)
    keys = [k for k in fres[0] if k not in ("level", "tail")]
    print("%-34s %s" % ("variant", "  ".join("%-17s" % k for k in keys)))
    for var, r, f in zip(variants, rows, fres):
        rr = ref.render(values=r)["fx" if args.fx else "dry"]
        print("%-34s %s" % ((var or "(preset)")[:34], "  ".join(
            "%8.4g/%-8.4g" % (f[k], rr.get(k, float("nan"))) for k in keys)))


if __name__ == "__main__":
    main()

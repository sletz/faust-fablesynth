#!/usr/bin/env python3
"""Generate dsp/tables.lib: the six procedural wavetables of FableSynth WT-1
and the band-limited square of its sub oscillator, as Faust waveforms.

Port of reference/fablesynth/dsp/Wavetables.cpp (generateTables, subSquareTable).
Each table has 16 frames; each frame keeps one mip level per octave, mip m
holding harmonics 1..(1024 >> m), so that no partial crosses Nyquist once the
engine picks the mip from the phase increment.

The only change is the size of the mips. The original stores every mip at
2048 samples (2.16 M floats for the six tables), which takes the Faust
compilers minutes and gigabytes to parse. Here mip 0 keeps 2048 samples (2x
oversampled, as in the original) and mip m >= 1 has 4 * (1024 >> m) samples
(at least MIN_SIZE): every mip is synthesised exactly by an inverse FFT at
its own size, from the same spectrum, with the same per-frame normalisation
(0.92 / peak of mip 0), so the tables hold the same waveforms sampled more
sparsely. The cubic Hermite read then sees each mip at least 4x oversampled.

Layout of `wt` (one waveform): table t, frame f, mip m starts at
    (t * FRAMES + f) * FRAME_STRIDE + MIP_OFF[m]
and holds MIP_SIZE[m] samples (powers of two, read with a mask).
`subsq` holds the 11 mips of the square, at SUB_OFF[m] with MIP_SIZE[m] samples.

`--preview FILE` also writes the waveforms the web page draws: every frame
of every table at PREVIEW_SIZE points (harmonics up to PREVIEW_SIZE / 4), as
JSON {"tables": [names], "frames": 16, "size": n, "data": [[[...]]]}.

Usage: gen_tables.py [output.lib] [--oversample N] [--min-size N] [--preview FILE]
"""
import argparse
import math
import sys

import numpy as np

SIZE = 2048
FRAMES = 16
MIPS = 11
PI = math.pi
SINE_PH = -PI / 2


def set_harm(spec, k, a, ph):
    # cosine convention, as setHarm(): a * e^{i ph} at bin k (and its mirror)
    spec[k] += a * complex(math.cos(ph), math.sin(ph))


def lerp(a, b, t):
    return a + (b - a) * t


def spec_prime(t, spec):
    seg = min(2.9999, t * 3)
    s = int(seg)
    f = seg - s
    for k in range(1, 1025):
        sine = 1.0 if k == 1 else 0.0
        tri = ((1.0 if ((k - 1) // 2) % 2 == 0 else -1.0) / (k * k)) if k % 2 == 1 else 0.0
        saw = 1.0 / k
        sqr = 1.27 / k if k % 2 == 1 else 0.0
        shapes = (sine, tri, saw, sqr)
        a = lerp(shapes[s], shapes[s + 1], f)
        if a != 0.0:
            set_harm(spec, k, a, SINE_PH)


def spec_bloom(t, spec):
    n = 1 + int(math.floor(t * t * 220))
    for k in range(1, 1025):
        roll = math.exp(-((k / n) ** 4))
        a = roll / (k ** 1.25)
        if a < 1e-5:
            break
        ph = SINE_PH + math.sin(k * 12.9898) * 0.7 * t
        set_harm(spec, k, a, ph)


def spec_pulse(t, spec):
    d = 0.5 - 0.44 * t
    for k in range(1, 1025):
        a = (2.0 / (k * PI)) * math.sin(PI * k * d)
        set_harm(spec, k, a, SINE_PH - PI * k * d)


VOX_F = [[730, 1090, 2440], [530, 1840, 2480], [390, 1990, 2550], [570, 840, 2410], [440, 1020, 2240]]
VOX_AMPS = [1, 0.55, 0.32]
VOX_BW = [95, 120, 160]


def spec_vox(t, spec):
    pos = t * 4
    v = min(3, int(pos))
    f = pos - v
    F = [lerp(VOX_F[v][j], VOX_F[v + 1][j], f) for j in range(3)]
    for k in range(1, 257):
        freq = k * 110.0
        g = 0.04
        for j in range(3):
            d = (freq - F[j]) / VOX_BW[j]
            g += VOX_AMPS[j] * math.exp(-0.5 * d * d)
        set_harm(spec, k, g / (k ** 0.75), SINE_PH)


PARTIALS = [1, 2, 3, 5, 7, 9, 13, 16, 19, 24]


def spec_chime(t, spec):
    for j, k in enumerate(PARTIALS):
        base = 1.0 / ((j + 1) ** 0.8)
        a = base * (max(t, 0.001) ** (j * 0.45))
        ph = SINE_PH + math.fmod(j * j * 1.7, PI * 2)
        set_harm(spec, k, a, ph)
        if j > 0 and t > 0.15:
            set_harm(spec, k + 1, a * 0.28 * t, ph + 1.1)


def wave_glitch(t):
    levels = lerp(40, 2.4, t)
    hold = 1 + int(round_half_away(t * 40))
    out = np.zeros(SIZE)
    held = 0.0
    for n in range(SIZE):
        if n % hold == 0:
            x = (math.sin((2 * PI * n) / SIZE)
                 + 0.45 * t * math.sin((2 * PI * 5 * n) / SIZE + 1.3)
                 + 0.2 * t * math.sin((2 * PI * 9 * n) / SIZE + 2.6))
            held = round_half_away(x * levels) / levels
        out[n] = held
    return out


def round_half_away(x):
    # std::round
    return math.floor(x + 0.5) if x >= 0 else -math.floor(-x + 0.5)


SPECS = [
    ("PRIME", spec_prime, None),
    ("BLOOM", spec_bloom, None),
    ("PULSE", spec_pulse, None),
    ("VOX", spec_vox, None),
    ("CHIME", spec_chime, None),
    ("GLITCH", None, wave_glitch),
]


def mip_sizes(oversample, min_size):
    sizes = [SIZE]
    for m in range(1, MIPS):
        sizes.append(max(min_size, min(SIZE, oversample * (1024 >> m))))
    return sizes


def synth(spec_pos, maxh, n):
    """Real signal of n samples from the positive-frequency bins 1..maxh of a
    SIZE-point spectrum (the full-band spectrum is Hermitian)."""
    full = np.zeros(n, dtype=complex)
    full[1:maxh + 1] = spec_pos[1:maxh + 1]
    full[n - maxh:n] = np.conj(spec_pos[1:maxh + 1][::-1])
    # the original's inverse FFT divides by SIZE; at another size the same
    # waveform needs the same scale, hence / SIZE and not / n
    return np.real(np.fft.ifft(full)) * n / SIZE


def build_frame(spec_pos, sizes):
    mips = []
    scale = 1.0
    for m in range(MIPS):
        maxh = 1024 >> m
        w = synth(spec_pos, maxh, sizes[m])
        if m == 0:
            peak = max(1e-9, float(np.max(np.abs(w))))
            scale = 0.92 / peak
        mips.append(w * scale)
    return mips


def frame_spectrum(name, spec, wave, t):
    if spec is not None:
        s = np.zeros(SIZE // 2 + 1, dtype=complex)
        spec(t, s)
    else:
        s = np.fft.fft(wave(t))[: SIZE // 2 + 1]
    s[0] = 0
    s[SIZE // 2] = 0
    return s


def sub_square(sizes):
    mips = []
    for m in range(MIPS):
        n = sizes[m]
        maxh = 1024 >> m
        i = np.arange(n)
        acc = np.zeros(n)
        for k in range(1, maxh + 1, 2):
            acc += np.sin(2 * PI * k * i / n) / k
        mips.append(acc * 4.0 / PI)
    return mips


def fmt(v):
    s = "%.8g" % v
    return "0" if s in ("0", "-0") else s


PREVIEW_SIZE = 128


def write_preview(path):
    import json
    names = ["PRIME", "BLOOM", "PULSE", "VOX", "CHIME", "GLITCH"]
    data = []
    for name, spec, wave in SPECS:
        frames = []
        for f in range(FRAMES):
            s = frame_spectrum(name, spec, wave, f / (FRAMES - 1))
            full = synth(s, 1024, SIZE)
            w = synth(s, PREVIEW_SIZE // 4, PREVIEW_SIZE)
            w = w * 0.92 / max(1e-9, float(np.max(np.abs(full))))
            frames.append([round(float(v), 4) for v in w])
        data.append(frames)
    with open(path, "w") as o:
        json.dump({"tables": names, "frames": FRAMES, "size": PREVIEW_SIZE, "data": data}, o, separators=(",", ":"))
    print("wrote %s" % path, file=sys.stderr)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", nargs="?", default="dsp/tables.lib")
    ap.add_argument("--oversample", type=int, default=4)
    ap.add_argument("--min-size", type=int, default=32)
    ap.add_argument("--preview", default="")
    args = ap.parse_args()
    if args.preview:
        write_preview(args.preview)

    sizes = mip_sizes(args.oversample, args.min_size)
    offs = [sum(sizes[:m]) for m in range(MIPS)]
    stride = sum(sizes)

    data = []
    for name, spec, wave in SPECS:
        for f in range(FRAMES):
            t = f / (FRAMES - 1)
            for w in build_frame(frame_spectrum(name, spec, wave, t), sizes):
                data.extend(w.tolist())
    sub = []
    for w in sub_square(sizes):
        sub.extend(w.tolist())

    with open(args.out, "w") as o:
        o.write("// Generated by scripts/gen_tables.py -- do not edit.\n")
        o.write("// FableSynth WT-1 procedural wavetables (PRIME BLOOM PULSE VOX CHIME GLITCH)\n")
        o.write("// and the sub oscillator's band-limited square. See the script for the layout.\n")
        o.write("declare name \"FableSynth tables\";\n\n")
        o.write("NTABLES = %d;\nFRAMES = %d;\nMIPS = %d;\n" % (len(SPECS), FRAMES, MIPS))
        o.write("FRAME_STRIDE = %d;\n" % stride)
        o.write("MIP_SIZE(m) = ba.take(m + 1, (%s));\n" % ", ".join(str(s) for s in sizes))
        o.write("MIP_OFF(m) = ba.take(m + 1, (%s));\n" % ", ".join(str(s) for s in offs))
        o.write("// mip sizes and offsets as tables, for a mip index known only at run time\n")
        o.write("mipSize = waveform{%s};\n" % ",".join(str(s) for s in sizes))
        o.write("mipOff = waveform{%s};\n" % ",".join(str(s) for s in offs))
        o.write("WT_LEN = %d;\n" % len(data))
        o.write("wt = waveform{")
        o.write(",".join(fmt(v) for v in data))
        o.write("};\n")
        o.write("SUB_LEN = %d;\n" % len(sub))
        o.write("subsq = waveform{")
        o.write(",".join(fmt(v) for v in sub))
        o.write("};\n")
    print("wrote %s: %d wavetable samples (%d per frame), %d sub samples, mip sizes %s"
          % (args.out, len(data), stride, len(sub), sizes), file=sys.stderr)


if __name__ == "__main__":
    main()

# Agent instructions for faust-fablesynth

This repository ports the WT-1 wavetable synthesiser of FableSynth
(georgi/fablesynth) to Faust: `dsp/fablesynth.dsp` (one voice),
`dsp/effect.dsp` (the effect chain, on the sum of the voices) and
`dsp/effect_web.dsp` (the same chain with `fastmath.lib`, for the page) are
the product; the web page and the JUCE plugin are hosts of it.
`reference/fablesynth/` is the original C++, as it was at the commit of
`UPSTREAM_COMMIT`: the port is checked against it.

This file is the operational summary. `README.md` describes the port, its
validation and its known differences with the original.

## Commands

```bash
make check        # compile dsp/ with faust-rs, run faustprobe on the voice
make check-robust # faustcheck 0.4 (pip install faustcheck): extremes, jumps, reinit, long, sr, precision (about 1 h 15)
make compare      # every factory preset, Faust against the original engine (needs make render-ref FABLESYNTH_DIR=...)
make fx-compare   # the effect chain alone, sample by sample against the original
make web-compare  # the web engine (WASM in Node) against the original
make web-test     # the page's load meter, in simulated time (Node)
make juce-compare # the plugin's C++ engine against the web engine
make help         # every target and variable
```

The voice needs **faust-rs**: it uses `ondemand`, which the C++ Faust
compiler does not have. Compiling it takes about a minute (faustprobe,
faust-rs `-json`), two with `faust-rs -lang cpp`. `build/`, `generated/`,
`test-results/` and `web/dsp/` are outputs, never committed.

## Rules for the DSP

1. **The original is the reference.** Each Faust definition names, in a
   comment, the function of `reference/fablesynth/dsp/` it ports. The 500
   parameters keep the original's string ids, ranges and defaults: the
   presets, the page and the plugin depend on them.
2. **Generated libraries are regenerated, never edited**: `dsp/params.lib`
   and `presets/factory.json` (`make params`), `dsp/tables.lib` (`make
   tables`), `dsp/fxfir.lib` (`make fir`).
3. **A change of `dsp/` runs `make compare` and `make fx-compare`** (and
   `make web-compare` when it reaches the page), and reports the counts in
   the commit message; the README's counts follow. A deliberate departure
   from the original goes into the README's *Known differences* table. The
   start phases are random on both sides: the comparisons judge descriptors
   against the spread of five seeds, never single samples; do not widen a
   tolerance to make a render pass.
4. **Check it as a Faust program too**: `make check-robust` (faustcheck:
   controls at their bounds and jumping between them, a second `init()`,
   two minutes at 192 kHz in single and double, the same sound at 44.1, 96
   and 192 kHz, single against double from 44.1 to 192 kHz) runs on a change of `dsp/`. Its baselines (`tests/*-baseline.json`) accept a deviation only
   with its reason, written by hand; never add or loosen an entry to
   silence a failure you caused, and remove an entry a fix makes
   unnecessary.
5. **The same voice everywhere.** The page and the plugin compile `dsp/` as
   it is; what a voice cannot do lives in the two hosts
   (`web/fablesynth-engine.js`, `juce/Source/FableEngine.h`), kept in step.

## Git

- Commit only when the user asks; one commit per coherent change, with a
  subject in the style of the history (`Web: ...`, `Effect chain: ...`).
- Name the files you stage, never `git add -A` or `git commit -a`.
- Never push, and never run `make pages` (it commits `web/` to `gh-pages`)
  unless the user asks: the web version is published from there.
- `reference/fablesynth/` changes only when following an upstream update,
  recorded in `UPSTREAM_COMMIT`.

# FableSynth WT-1 — a Faust port

The WT-1 wavetable synthesiser of [FableSynth](https://github.com/georgi/fablesynth)
ported to Faust. Two morphing wavetable oscillators with warp modes and
unison, a sub oscillator and noise, two filters (seven types, serial or
parallel), three envelopes, four LFOs with drawable shapes, a 16-slot
modulation matrix with four macros, and the effect chain (EQ, OTT,
compressor, 8× oversampled drive, chorus, tape echo, ROOM/PLATE reverb,
limiter). The 69 factory presets are included. The repository contains:

- `dsp/`: the instrument in Faust. `fablesynth.dsp` is one voice and
  `effect.dsp` the effect chain, run once on the sum of the voices
  (`effect_web.dsp` is the same chain with the fast math of the page). The 500
  parameters keep the string ids, ranges and defaults of the original
  (`params.lib`), and the six factory wavetables are regenerated from its code
  (`tables.lib`).
- `presets/`: the factory presets, shared by both hosts.
- `web/`: a WebAssembly version built with faust-rs, with a page modelled on
  the original's interface.
- `juce/`: an AU / VST3 / standalone plugin with a native JUCE editor.
- `scripts/`, `tools/`, `tests/`: the generators of the `.lib` files, and the
  comparisons against the original engine and between the two hosts.

**Play it in the browser:** <https://sletz.github.io/faust-fablesynth/web/>

![The JUCE plugin, EDIT page](docs/images/juce-edit.png)

The port covers the WT-1 instrument and its effect chain. The other machines
of FableSynth (DR-1, BL-1, SQ-4), the sequencer and arpeggiator, the LAB
effects, user wavetables and the AI agent are out of scope.

## Requirements

- `faust-rs` 0.9.7 or later. The voice uses `ondemand` (see "Computing only
  what is heard"), which the C++ Faust compiler does not have.
- The Faust libraries, with `fastmath.lib`, which the page's effect uses.
- `faust` itself, for its architecture files (the plugin).
- `faustprobe` (built from faust-rs), for the comparisons.
- Python 3 with numpy and scipy, for the comparisons;
  [faustcheck](https://github.com/grame-cncm/faustcheck) 0.3 or later for
  `make check-robust` (`python3 -m pip install faustcheck`).
- Node.js, to run the web engine offline.
- CMake, a C++17 compiler and JUCE 8, for the plugin. JUCE is downloaded when
  `JUCE_DIR` is not given. JUCE 7.0.9 no longer builds with the macOS 15+
  SDKs.

```sh
make help          # the list of targets
make web           # web/dsp/voice.wasm and effect.wasm
make web-serve     # http://127.0.0.1:8090/web/
make juce          # the plugin, in juce/build (JUCE_DIR=... to use a local JUCE)
make juce-run      # build and open the standalone application
make juce-snapshot # offscreen check of the plugin, editor PNGs in build/snapshot
make juce-compare  # the plugin's engine (C++) against the web engine (WASM)
make compare       # every factory preset, Faust against the original engine
make fx-compare    # the effect chain alone, sample by sample against the original
make web-test      # the page's load meter, in simulated time (Node)
make check-robust  # the port as a Faust program: extremes, jumps, reinit, long, sr, precision (faustcheck)
```

`compare`, `fx-compare` and `web-compare` run the original engine. Build it
from a checkout of georgi/fablesynth at the commit in
`reference/fablesynth/UPSTREAM_COMMIT`: `make render-ref FABLESYNTH_DIR=...`.

## Port

The voice and the effect are written against the original C++
(`reference/fablesynth/dsp/`, kept as it was at that commit). Each Faust
definition names, in a comment, the function it ports.

- **Voice and host.** `fablesynth.dsp` is one voice with `key`, `gain` and
  `gate`. What a single voice cannot do follows `Engine::noteOn` and is done
  by a small host, written once in JavaScript (`web/fablesynth-engine.js`) and
  once in C++ (`juce/Source/FableEngine.h`). The host handles:
  - allocation and stealing over 8 voices;
  - glide from the last note;
  - mono and legato, with a fallback to the last key still held;
  - the sustain pedal, the pitch wheel (±2 semitones), the mod wheel and
    channel pressure.
- **Modulation.** The original evaluates its matrix once per render block and
  ramps the results across the block. The port evaluates the 16 routes, the
  envelopes and the LFOs per sample, so it behaves as the original would with
  one-sample blocks.
- **Oscillators.** They read mip-mapped tables with 4-point Hermite
  interpolation, with the original's ten warp modes (sync with its 4-sample
  crossfade at the reset, bend, asymmetry, PWM, mirror, quantize, FM, AM,
  RM), unison up to 16 voices, and start phases drawn per note.
- **Effect chain.** Sample-accurate against `Fx::process`, including the 8×
  oversampled ADAA drive and its 49-sample latency, the plate and Freeverb
  reverbs, and the lookahead limiter.

### Computing only what is heard

faust-rs computes both branches of a `select2`, so a voice written in plain
Faust pays for every feature of the instrument on every sample: an LFO no
route reads, a second filter that is off, a curved envelope on a CLASSIC
preset, and so on. The voice therefore wraps everything that only some
patches need in `ondemand`:

```faust
(cond, inputs) : ondemand(f)
```

`f` runs only while `cond` is true, and its outputs are held otherwise. This
covers the LFOs and envelopes no route reads, the routes themselves, each
unison voice, the sub, the noise, each filter and each of its stages, and the
modulated forms of pitch, position and cutoff. When nothing modulates a value,
it is computed once per block from the controls.

The cost of one voice in wasm went from 45–53 % to 2.3–6.2 % of a core,
depending on the preset (Node, M5).

The effect chain (`fablefx.lib`) follows the same rule:

- The 8× oversampled drive runs only while it is heard: ON, with a mix above 0.
- The chorus, the echo and each reverb tank run while they are ON. Switched
  OFF, a stage runs on silent input with its feedback cut until what is left
  in it has stayed under −100 dBFS long enough to empty its lines, then stops.
  Switched ON again, it starts from silence, as the original resets it. Only
  the selected reverb type runs.
- On a third output (`effectHost`), the chain reports when its input, its
  output and those tails have been quiet for 0.25 s plus the echo time. Both
  hosts then skip it, as the original's `ActivityGate` does, until an input
  sample rises above −100 dBFS.

In WebAssembly every function of the C math library is a call into
JavaScript. The page's effect is therefore compiled from `dsp/effect_web.dsp`,
which sets `FASTMATH = 1` in `fablefx.lib`. The math computed at every sample
then comes from `fastmath.lib`, polynomials written in Faust: the drive's
waveshaper, the dB conversions of the dynamics, the echo's saturation, tone
filter and tape LFOs, and the LFOs of the chorus and of the plate. With every
stage on, this halves the cost of the effect in wasm. The plugin and the
comparisons keep the C library (`dsp/effect.dsp`), which is faster in C++.

Two rules that this code depends on, found while writing it:

- A body rebuilds every stateful definition it names, also one that reaches it
  through a lambda parameter bound by application (`g(x)` substitutes `x`
  into the body). Everything a body reads therefore enters as one of its
  inputs.
- A nested `ondemand` around the finer mip-map read did not compile (faust-rs
  reported an undeclared `fSlowOD…` variable, grame-cncm/faust-rs#28). That
  read is computed unconditionally.

### CPU

The protocol is the same for the port and for the original engine (its C++,
and the `wt1.wasm` its page runs):

- one factory preset per render, on a fresh engine, at 48 kHz in 128-frame
  blocks;
- one second of silence, of a held C4, and of an eight-note chord;
- the best of three rounds, on an Apple M5 with Node 22.

Median over the 69 presets, with the worst preset in parentheses, in % of one
core:

| Engine | Silence | One note | Eight notes |
| --- | --- | --- | --- |
| Original, C++ | 0.33 (1.0) | 0.70 (2.4) | 1.8 (5.1) |
| Port, C++ (plugin) | 0.28 (1.0) | 1.6 (2.4) | 6.4 (9.4) |
| Original, wasm | 0.38 (1.3) | 0.85 (3.1) | 2.4 (6.7) |
| Port, wasm (page) | 1.0 (2.8) | 7.0 (10.1) | 32 (51) |

Before the effect was gated, the port took 1.6 / 2.4 / 7.3 % in C++ and
5.1 / 10.4 / 35 % in wasm. What remains is the voice. The port evaluates the
modulation at every sample, where the original does it once per block. The
voice's wasm also calls the C math functions in JavaScript, where the
original's wasm, built with emscripten, carries its own math library.

## Validation

- **Against the original**, `make compare`. Each factory preset plays one note
  (C4, velocity 102, held 1.5 s, 2.5 s rendered at 48 kHz) on the original
  engine and on the Faust voice (faustprobe), dry and through the effect.
  Start phases are random on both sides, so the port is rendered with five
  seeds. A render is flagged when the original's held level, release level,
  centroid or width lies outside the seeds' range widened by a tolerance.
  **137 of 138 renders pass.** The exception is FUTURE CHORD dry, whose
  release level depends on the phases.
- **Effect chain**, `make fx-compare`. The original's dry render goes through
  both effect chains (`dsp/effect.dsp`, with the C library). The residual is
  at most −117 dB of the signal over the held part and −90 dB over the
  release, with zero latency between the two, on all 69 presets.
- **Web engine**, `make web-compare`. The same comparison with one render per
  preset, through the page's engine in single precision, with `fastmath.lib`
  in the effect. 12 of 69 presets are flagged, each one at the level that
  faustprobe gives with the same seed: the flags come from the phases, not
  from the web engine.
- **Plugin**, `make juce-compare` and `make juce-snapshot`. Over the 69
  presets, the C++ engine and the wasm engine differ by at most 0.007 dB of
  50 ms RMS envelope, and the plugin and its engine alone by at most
  0.023 dB. The snapshot tool also checks the following, then renders the
  editor:
  - the programs and MIDI program changes;
  - the state round trip and the edited flag;
  - voice stealing, mono, the panic and the header buttons.
- **Load meter of the page**, `make web-test`. In simulated time, with a
  clock of 1 ms steps and audio callbacks at fixed points of the millisecond,
  the meter reads loads from 0.75 % to 37.5 % within 1 % of their value, and
  within half a point when the speed of its counting loop moves by 5 %; from
  15 % it times nothing, or almost. It never waits on a heavy load or on
  voices being added. In Chrome it agrees with the same
  engine timed on the main thread: 2.5 % and 12.8 % for one note and eight
  of INIT, and 6.1 % and 27.9 % for NEURO WOBBLE.

- **As a Faust program**, `make check-robust`. The six suites of
  [faustcheck](https://github.com/grame-cncm/faustcheck) render the voice
  and the two effect chains (`faustcheck.json`) with their inputs at zero
  (sr and precision excepted) and every button (the gate) pressed for the first half of
  each render, with faust-rs's faustprobe:
  - every control at its minimum and maximum, all together then one at a
    time, at 44.1 and 192 kHz (2136 renders): the output stays finite and
    within 100 times the default peak;
  - the same controls jumping between their bounds during the render (242
    renders): the 59 controls of each effect one at a time, the 413 of the
    voice all together only, one at a time needing a compilation of a minute
    each;
  - a second `init()` at the same rate and after a rate change: equal to a
    fresh instance;
  - two minutes at 192 kHz in single and double precision;
  - two seconds at 44.1, 96 and 192 kHz, the inputs and noises a multisine
    that is the same signal at every rate: the octave bands, the level, the
    onset and the decay must not move (they do not);
  - one second in single and in double precision at 44.1, 48, 88.2, 96,
    176.4 and 192 kHz: the outputs finite, their RMS levels within 1e-3
    (the effects' worst gap is 6.1e-4, the voice's 7.8e-6).

  Their first run, in December 2026, found that a released voice kept its
  outputs at the smallest subnormal, ±1.4e-45, on more than half its
  samples: the port lacked the original's `flushState` of the DC blocker and
  the amp slew, which it now has. They take about an hour and a quarter,
  most of it compiling the voice.

### Known differences with the original

| Area | Original | Port |
| --- | --- | --- |
| Free-running LFOs (not RETRIG) | one per engine, synced to the host transport | one per voice; a voice that is not computed freezes its LFO |
| Modulation timing | evaluated per block and ramped | per sample |
| FX destinations of the matrix (43–48) | modulate the effect chain | not ported |
| Drive, chorus, echo, reverb ON/OFF | the wet signal fades over 20 ms, then the stage is reset | switches at once; the stage then empties and stops |
| Drive switched back on | FIR history cleared | its last 49 samples, under the 20 ms wet ramp |
| Effect chain asleep | the chorus LFO and the tape wow and flutter advance over the skipped span | they stop with the chain |
| Voice steal | 4 ms fade-out before the new note | the new note starts at once (the gate falls for one frame) |
| Mono retrigger | soft attack from the current level | the envelopes restart as a new note |
| Filter and reverb type changes | crossfaded over a few ms | immediate |
| EQ, drive amount, chorus, reverb size | glide over 15 ms in 32-sample steps | applied at control rate |
| Compressor side-chain, LAB effects, sequencer swing/gate/root | | not ported |
| User wavetables | | not ported; their menu entries are disabled |
| Unison start phases | random | random, from another generator: renders never match sample for sample |

## Web version

```sh
make web           # web/dsp/voice.wasm and effect.wasm, built by faust-rs
make web-serve     # http://127.0.0.1:8090/web/  (PORT=... to change)
make pages         # rebuild, then commit web/ to the gh-pages branch
git push origin gh-pages
```

The published build is served by GitHub Pages from the `gh-pages` branch. It
holds only `web/` with its compiled modules, which are ignored on `main`, and
is updated by hand with `make pages`.

The page runs the voice and the effect in an AudioWorklet
(`fablesynth-processor.js`, `fablesynth-engine.js`). Its effect is built from
`dsp/effect_web.dsp` (see "Computing only what is heard"). Its EDIT and FX
CHAIN pages carry every control of the port, with the original's displays (the
wavetable in perspective, the filter response, the envelopes, the LFO shape)
and the 16 routes of the matrix. Play it with the mouse, the computer
keyboard (A W S E D F T G Y H U J K, Z/X for the octave) or Web MIDI. The
patch and the preset are kept in the browser's storage.

The status line shows the engine's load, its compute time over the audio time
(`load-meter.js`). Chrome's AudioWorklet has no `performance.now()`, and its
callbacks start at the same few points of each millisecond of `Date.now()`, so
counting its steps can stay 6 points off. The meter times two blocks per
report exactly instead: it waits for a step before the compute, then counts
the iterations of that wait until the next step. A load marked ≈ is a report
in which no block could be timed, its steps counted instead: a heavy load, or
a counting loop whose speed is not steady enough to tell time (seen with the
page in the background, its audio thread moving between cores).

## JUCE plugin

```sh
make juce JUCE_DIR=/path/to/JUCE   # AU, VST3 and standalone in juce/build
make juce-run
make juce-snapshot                 # checks, and build/snapshot/*.png
```

`make juce-export` writes the voice and the effect as bare C++ classes with
faust-rs (`juce/arch/faust-class.cpp`, classes `FableVoice` and
`FableEffect`), and the controls, presets and wavetables as `FableData.h`. The
plugin does not use `faust2juce`: it needs faust-rs for `ondemand`, the host
rules above, and MIDI applied at its sample position.

- `FableEngine.h`: the C++ twin of the web engine, with no JUCE dependency.
  `make juce-compare` holds it against the wasm (`juce/tools/EngineRender.cpp`).
- `FableProcessor`: one host parameter per control that the port reads (467),
  named after its panel ("FILTER 1 CUTOFF"), with the same value text as the
  web page. The 69 presets are the host programs, and the state is the
  program plus every value.
- `FableEditor`: three pages, EDIT, MATRIX (the macros and the 16 routes) and
  FX CHAIN, plus a playable keyboard. It uses the colours, knobs and displays
  of the web page.

| | |
| --- | --- |
| ![MATRIX page](docs/images/juce-matrix.png) | ![FX CHAIN page](docs/images/juce-fx.png) |

## License

AGPL-3.0, as the original [FableSynth](https://github.com/georgi/fablesynth)
(see `LICENSE`).

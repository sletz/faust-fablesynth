// The FableSynth polyphonic host: 8 Faust voices (dsp/fablesynth.dsp) and the
// effect chain (dsp/effect.dsp), driven by raw MIDI messages. No browser
// dependency: runs in the AudioWorklet (fablesynth-processor.js) and in Node
// (tests/web-check.mjs).
//
// What the DSP cannot do itself follows the original engine (reference/
// fablesynth/dsp/Engine.cpp, Engine::noteOn ... allNotesOff):
// - voice allocation (polyNoteOn): the voice already playing the note, else a
//   silent one, else steal the oldest released voice, then the oldest held;
// - glide: a note starts from the last note played (lastPitch_, 60 at first),
//   written to the voice's `glidefrom` before its gate;
// - mono (master.mono): one voice carries the line; a new key retunes it
//   (master.legato: the voice glides there) or retriggers its envelopes, and a
//   released key falls back to the last key still held;
// - sustain pedal (CC 64), all notes off (CC 120 / 123), pitch wheel (+-2
//   semitones), mod wheel (CC 1) and channel pressure (perf.*).
// Deviations (README): a stolen voice restarts at once instead of fading out
// first (the Faust voice has no steal fade); a retriggered voice's gate falls
// for one frame, which the voice reads as a new note-on.
import { FaustWasmDsp } from "./faust-wasm-dsp.js";

export const blockSize = 128;
export const voiceCount = 8;   // NVOICES (Engine.h)
const quietLevel = 1e-5;       // ActivityGate::kIdleLevel, QUIET in dsp/fablefx.lib

export class FableSynthEngine {
  /**
   * @param {{module: WebAssembly.Module, json: Object}} voice compiled dsp/fablesynth.dsp
   * @param {{module: WebAssembly.Module, json: Object}} effect compiled dsp/effect.dsp
   * @param {number} sampleRate
   */
  constructor(voice, effect, sampleRate) {
    this.effect = new FaustWasmDsp(effect, sampleRate, blockSize);
    this.voices = [];
    for (let i = 0; i < voiceCount; i += 1) {
      this.voices.push({
        dsp: new FaustWasmDsp(voice, sampleRate, blockSize),
        gate: false,         // holds a note (Voice::gate)
        sustained: false,    // released while the pedal is down
        note: -1, vel: 0, age: 0,
        sounding: false,     // its activity output was non-zero in the last block
        retrigger: false,    // the gate must fall for one frame first
      });
    }
    this.fxReady = false;    // the effect's last ready flag (effectHost in dsp/fablefx.lib)
    this.clock = 0;
    this.held = [];          // keys down, oldest first (held_)
    this.sustain = false;
    this.lastPitch = 60;
    this.controls = new Map();
  }

  /** Sets a control by its Faust key (address without the DSP name). */
  set(key, value) {
    this.controls.set(key, value);
    this.effect.set(key, value);
    for (const v of this.voices) v.dsp.set(key, value);
  }

  get mono() { return (this.controls.get("master.mono") ?? 0) > 0.5; }
  get legato() { return (this.controls.get("master.legato") ?? 1) > 0.5; }

  /** A 3-byte MIDI message packed as (status << 16) | (data1 << 8) | data2. */
  midi(message) {
    const status = (message >> 16) & 0xf0;
    const d1 = (message >> 8) & 0x7f, d2 = message & 0x7f;
    if (status === 0x90 && d2 > 0) this.noteOn(d1, d2 / 127);
    else if (status === 0x80 || status === 0x90) this.noteOff(d1);
    else if (status === 0xe0) this.set("bend", ((((d2 << 7) | d1) - 8192) / 8192) * 2);
    else if (status === 0xd0) this.set("perf.aftertouch", d1 / 127);
    else if (status === 0xb0 && d1 === 1) this.set("perf.modwheel", d2 / 127);
    else if (status === 0xb0 && d1 === 64) this.sustainPedal(d2 >= 64);
    else if (status === 0xb0 && (d1 === 120 || d1 === 123)) this.allNotesOff();
  }

  noteOn(n, vel) {
    this.held = this.held.filter((k) => k !== n);
    if (this.held.length === 16) this.held.shift();
    this.held.push(n);
    if (this.mono) this.monoNoteOn(n, vel);
    else this.polyNoteOn(n, vel);
  }

  monoNoteOn(n, vel) {
    // The newest gated voice carries the line; release any other (they can
    // only exist right after a poly -> mono switch).
    let line = null;
    for (const v of this.voices) {
      if (!v.gate) continue;
      if (!line) { line = v; continue; }
      if (v.age > line.age) { this.release(line); line = v; } else this.release(v);
    }
    if (!line) { this.polyNoteOn(n, vel); return; }
    line.sustained = false;
    if (this.legato) this.retune(line, n);
    else this.retriggerVoice(line, n, vel);
    this.lastPitch = n;
  }

  monoNoteOff(n) {
    for (const v of this.voices) {
      if (!v.gate || v.note !== n) continue;
      if (this.held.length > 0) {
        const back = this.held[this.held.length - 1];
        v.sustained = false;
        if (this.legato) this.retune(v, back); else this.retriggerVoice(v, back, v.vel);
        this.lastPitch = back;
      } else if (this.sustain) v.sustained = true;
      else this.release(v);
    }
  }

  polyNoteOn(n, vel) {
    let voice = this.voices.find((v) => v.gate && v.note === n)
      ?? this.voices.find((v) => !v.gate && !v.sounding);
    if (!voice) {
      let rel = null, gated = null;
      for (const v of this.voices) {
        if (v.gate) { if (!gated || v.age < gated.age) gated = v; }
        else if (!rel || v.age < rel.age) rel = v;
      }
      voice = rel ?? gated;
    }
    const start = this.lastPitch;
    this.lastPitch = n;
    voice.retrigger = voice.gate || voice.sounding;
    Object.assign(voice, { gate: true, sustained: false, note: n, vel, age: ++this.clock });
    voice.dsp.set("glidefrom", start);
    voice.dsp.set("key", n);
    voice.dsp.set("gain", vel);
    voice.dsp.set("gate", voice.retrigger ? 0 : 1);
    voice.sounding = true;
  }

  /** Legato: a new key under the same gate, the voice glides toward it. */
  retune(v, n) {
    v.note = n;
    v.dsp.set("key", n);
  }

  /** Mono retrigger (Voice::retrigger): envelopes restart, the pitch glides on. */
  retriggerVoice(v, n, vel) {
    Object.assign(v, { note: n, vel, retrigger: true });
    v.dsp.set("glidefrom", -1);
    v.dsp.set("key", n);
    v.dsp.set("gain", vel);
    v.dsp.set("gate", 0);
  }

  noteOff(n) {
    this.held = this.held.filter((k) => k !== n);
    if (this.mono) { this.monoNoteOff(n); return; }
    for (const v of this.voices) {
      if (!v.gate || v.note !== n) continue;
      if (this.sustain) v.sustained = true;
      else this.release(v);
    }
  }

  sustainPedal(down) {
    if (down === this.sustain) return;
    this.sustain = down;
    if (!down)
      for (const v of this.voices)
        if (v.sustained) { v.sustained = false; if (v.gate) this.release(v); }
  }

  release(v) {
    v.gate = false;
    v.sustained = false;
    v.retrigger = false;
    v.dsp.set("gate", 0);
  }

  allNotesOff() {
    this.held = [];
    this.sustain = false;
    for (const v of this.voices) if (v.gate) this.release(v);
  }

  /** All notes off and silence at once (Escape / "Stop"). */
  panic() {
    this.allNotesOff();
    for (const v of this.voices) {
      v.dsp.exports.instanceClear(0);
      v.sounding = false;
    }
    this.effect.exports.instanceClear(0);
    this.fxReady = false;
  }

  /** Renders `frames` (<= blockSize) into left/right; returns { active, peak }. */
  compute(frames, left, right) {
    const inL = this.effect.input(0), inR = this.effect.input(1), activity = this.effect.input(2);
    inL.fill(0, 0, frames);
    inR.fill(0, 0, frames);
    activity.fill(0, 0, frames);
    let active = 0;
    for (const v of this.voices) {
      // A silent voice outputs zeros and its state does not move: skipping it
      // is exact, and is what keeps an idle instrument nearly free.
      if (!v.sounding && !v.gate) continue;
      let at = 0;
      if (v.retrigger) {
        // One frame with the gate low, then the rest of the block.
        v.dsp.compute(1);
        inL[0] += v.dsp.output(0)[0];
        inR[0] += v.dsp.output(1)[0];
        activity[0] += v.dsp.output(2)[0];
        v.dsp.set("gate", 1);
        v.retrigger = false;
        at = 1;
        if (frames === 1) { v.sounding = true; active += 1; continue; }
      }
      const n = frames - at;
      v.dsp.compute(n);
      const l = v.dsp.output(0), r = v.dsp.output(1), a = v.dsp.output(2);
      for (let i = 0; i < n; i += 1) {
        inL[at + i] += l[i];
        inR[at + i] += r[i];
        activity[at + i] += a[i];
      }
      v.sounding = a[n - 1] > 0 || v.gate;
      if (v.sounding) active += 1;
    }
    // Chain-level activity gate (ActivityGate in Fx::process): once the effect
    // has reported that its input, output and tails have been quiet long
    // enough, a block whose input stays under -100 dBFS skips it, its state
    // frozen, and that silent input goes out as it is. A loud or non-finite
    // sample wakes it.
    let loud = false;
    for (let i = 0; i < frames && !loud; i += 1) {
      loud = !(Math.abs(inL[i]) <= quietLevel) || !(Math.abs(inR[i]) <= quietLevel);
    }
    let l = inL, r = inR;
    if (loud || !this.fxReady) {
      this.effect.compute(frames);
      l = this.effect.output(0);
      r = this.effect.output(1);
      this.fxReady = this.effect.output(2)[frames - 1] > 0.5;
    }
    let peak = 0;
    for (let i = 0; i < frames; i += 1) {
      left[i] = l[i];
      right[i] = r[i];
      peak = Math.max(peak, Math.abs(l[i]), Math.abs(r[i]));
    }
    return { active, peak };
  }
}

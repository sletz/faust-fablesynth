// AudioWorklet side: runs the FableSynth engine. The main thread only sends MIDI
// messages and control values (see faust-patch-connection.js).
import { FableSynthEngine, blockSize } from "./fablesynth-engine.js";

class FableSynthProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const { voice, effect, controls } = options.processorOptions;
    try {
      this.engine = new FableSynthEngine(voice, effect, sampleRate);
      for (const [key, value] of controls) this.engine.set(key, value);
    } catch (e) {
      this.port.postMessage({ type: "error", message: String(e?.message ?? e) });
      throw e;
    }
    this.busy = 0;
    this.frames = 0;
    this.peak = 0;
    this.active = 0;
    this.port.onmessage = ({ data: m }) => {
      if (m.type === "midi") this.engine.midi(m.message);
      else if (m.type === "control") this.engine.set(m.key, m.value);
      else if (m.type === "panic") this.engine.panic();
    };
    this.port.postMessage({ type: "ready" });
  }

  process(_inputs, outputs) {
    const [left, right] = outputs[0];
    if (!left) return true;
    const start = globalThis.performance?.now?.() ?? Date.now();
    for (let offset = 0; offset < left.length; offset += blockSize) {
      const frames = Math.min(blockSize, left.length - offset);
      const stats = this.engine.compute(frames, left.subarray(offset), (right ?? left).subarray(offset));
      this.peak = Math.max(this.peak, stats.peak);
      this.active = Math.max(this.active, stats.active);
    }
    this.busy += (globalThis.performance?.now?.() ?? Date.now()) - start;
    this.frames += left.length;
    // About four reports a second: load = compute time / audio time.
    if (this.frames >= sampleRate / 4) {
      this.port.postMessage({ type: "stats", active: this.active, peak: this.peak,
        load: (100 * this.busy) / ((1000 * this.frames) / sampleRate) });
      this.busy = this.frames = this.peak = this.active = 0;
    }
    return true;
  }
}

registerProcessor("fablesynth", FableSynthProcessor);

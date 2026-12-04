// AudioWorklet side: runs the FableSynth engine. The main thread only sends MIDI
// messages and control values (see faust-patch-connection.js).
import { FableSynthEngine, blockSize } from "./fablesynth-engine.js";
import { LoadMeter } from "./load-meter.js";

class FableSynthProcessor extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const { voice, effect, controls, callbackFrames = 0 } = options.processorOptions;
    try {
      this.engine = new FableSynthEngine(voice, effect, sampleRate);
      for (const [key, value] of controls) this.engine.set(key, value);
    } catch (e) {
      this.port.postMessage({ type: "error", message: String(e?.message ?? e) });
      throw e;
    }
    this.meter = new LoadMeter(sampleRate, callbackFrames, { blockFrames: blockSize });
    this.peak = 0;
    this.active = 0;
    this.voices = 0; // voices of the last block, for the meter
    this.left = this.right = null;
    // One closure for every block: the meter times it, nothing is allocated.
    this.render = () => {
      const { left, right } = this;
      for (let offset = 0; offset < left.length; offset += blockSize) {
        const frames = Math.min(blockSize, left.length - offset);
        const stats = this.engine.compute(frames, left.subarray(offset), right.subarray(offset));
        this.peak = Math.max(this.peak, stats.peak);
        this.active = Math.max(this.active, stats.active);
        this.voices = stats.active;
      }
    };
    this.port.onmessage = ({ data: m }) => {
      if (m.type === "midi") this.engine.midi(m.message);
      else if (m.type === "control") this.engine.set(m.key, m.value);
      else if (m.type === "panic") this.engine.panic();
      this.meter.hold();
    };
    this.port.postMessage({ type: "ready" });
  }

  process(_inputs, outputs) {
    const [left, right] = outputs[0];
    if (!left) return true;
    this.left = left;
    this.right = right ?? left;
    // About four reports a second: load = compute time / audio time.
    if (this.meter.run(this.render, left.length, this.voices)) {
      this.port.postMessage({ type: "stats", active: this.active, peak: this.peak,
        load: this.meter.load, exact: this.meter.exact });
      this.peak = this.active = 0;
    }
    return true;
  }
}

registerProcessor("fablesynth", FableSynthProcessor);

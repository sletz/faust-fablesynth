// The patch: one value per parameter of the original engine (fablesynth-
// params.json, written from reference/fablesynth/dsp/Params.cpp), listeners,
// factory presets, and the format of each value for display.

export class Patch {
  /** @param {{params: Array<Object>, presets: Array<{name, params}>}} table */
  constructor(table) {
    this.params = table.params;
    this.presets = table.presets;
    this.meta = new Map(this.params.map((p) => [p.pid, p]));
    this.values = new Map(this.params.map((p) => [p.pid, p.def]));
    this.listeners = new Map();
    this.anyListeners = new Set();
  }

  get(pid) { return this.values.get(pid); }

  /** Sets a value (clamped, integers rounded) and tells the listeners. */
  set(pid, value) {
    const p = this.meta.get(pid);
    if (!p) return;
    let v = Math.min(p.max, Math.max(p.min, Number(value)));
    if (p.curve === "int" || p.kind !== "float") v = Math.round(v);
    if (this.values.get(pid) === v) return;
    this.values.set(pid, v);
    for (const f of this.listeners.get(pid) ?? []) f(v);
    for (const f of this.anyListeners) f(pid, v);
  }

  /** Calls f(value) now and on every change of pid (or of any of pids). */
  watch(pids, f) {
    const list = Array.isArray(pids) ? pids : [pids];
    for (const pid of list) {
      if (!this.listeners.has(pid)) this.listeners.set(pid, new Set());
      this.listeners.get(pid).add(() => f(this.get(list[0])));
    }
    f(this.get(list[0]));
  }

  onAny(f) { this.anyListeners.add(f); }

  /** Every parameter at its default, then the preset's values (applyPreset). */
  loadPreset(index) {
    const preset = this.presets[index];
    for (const p of this.params) this.set(p.pid, preset.params[p.pid] ?? p.def);
  }

  /** Changed values only, for storage. */
  snapshot() {
    const out = {};
    for (const p of this.params) if (this.values.get(p.pid) !== p.def) out[p.pid] = this.values.get(p.pid);
    return out;
  }

  restore(values) {
    for (const p of this.params) this.set(p.pid, values[p.pid] ?? p.def);
  }
}

// --- display ------------------------------------------------------------------

const HZ = /(cutoff|freq|\.tone|chorus\.rate|lfo\d\.rate|schp)$/;
const SECONDS = /(env\d\.[adrh]|delay\.time|comp\.att|comp\.rel|ott\.time|master\.glide|lfo\d\.rise)$/;
const DB = /(eq\.(low|mid|mid2|high)|comp\.thr)$/;

export function formatValue(p, v) {
  if (p.kind === "enum") return p.options?.[v] ?? String(v);
  if (p.kind === "bool") return v > 0.5 ? "ON" : "OFF";
  const id = p.pid;
  if (id.endsWith("drive.tone")) return v === 0 ? "0" : (v > 0 ? "+" : "") + v.toFixed(2);
  if (HZ.test(id)) return v >= 1000 ? (v / 1000).toFixed(v >= 10000 ? 1 : 2) + " kHz" : v.toFixed(v < 10 ? 2 : 0) + " Hz";
  if (SECONDS.test(id)) return v < 1 ? (v * 1000).toFixed(v < 0.01 ? 1 : 0) + " ms" : v.toFixed(2) + " s";
  if (DB.test(id)) return (v > 0 ? "+" : "") + v.toFixed(1) + " dB";
  if (id.endsWith("comp.ratio")) return v.toFixed(1) + ":1";
  if (id.endsWith(".oct")) return (v > 0 ? "+" : "") + v;
  if (id.endsWith(".semi")) return (v > 0 ? "+" : "") + v + " st";
  if (id.endsWith(".fine")) return (v > 0 ? "+" : "") + v + " ct";
  if (id.endsWith(".eq.lq") || /eq\.(m|m2|h)q$/.test(id)) return v.toFixed(2);
  if (p.curve === "int") return String(v);
  if (p.min === 0 && p.max <= 2) return Math.round(v * 100) + "%";
  if (p.min === -1 && p.max === 1) return (v > 0 ? "+" : "") + Math.round(v * 100) + "%";
  return v.toFixed(2);
}

/** Knob position 0..1 for a value, and back (log parameters are logarithmic). */
export function toNorm(p, v) {
  if (p.curve === "log" && p.min > 0) return Math.log(v / p.min) / Math.log(p.max / p.min);
  return (v - p.min) / (p.max - p.min);
}

export function fromNorm(p, t) {
  t = Math.min(1, Math.max(0, t));
  if (p.curve === "log" && p.min > 0) return p.min * Math.pow(p.max / p.min, t);
  return p.min + t * (p.max - p.min);
}

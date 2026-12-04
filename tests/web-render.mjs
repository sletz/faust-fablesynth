// Renders factory presets through the web engine (web/fablesynth-engine.js and
// the WebAssembly modules of `make web`) in Node, as the page plays them: one
// note through the polyphonic host and the effect chain.
//
//   node tests/web-render.mjs OUTDIR [--presets 0,5,7] [--note 60] [--vel 102]
//        [--sr 48000] [--len 2.5] [--gate 1.5]
//
// Writes OUTDIR/<index>.f32 (interleaved stereo float32) per preset and prints
// one line per preset: index, peak, rms, finite. scripts/web_compare.py reads them.
import { readFileSync, writeFileSync, mkdirSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { FableSynthEngine, blockSize } from "../web/fablesynth-engine.js";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const args = process.argv.slice(2);
const opt = (name, def) => {
  const i = args.indexOf(name);
  return i >= 0 ? args[i + 1] : def;
};
const out = args[0];
if (!out || out.startsWith("--")) {
  console.error("usage: web-render.mjs OUTDIR [--presets 0,5] [--note 60] [--vel 102] [--sr 48000] [--len 2.5] [--gate 1.5]");
  process.exit(2);
}
const sr = Number(opt("--sr", 48000)), len = Number(opt("--len", 2.5)), gate = Number(opt("--gate", 1.5));
const note = Number(opt("--note", 60)), vel = Number(opt("--vel", 102));
const table = JSON.parse(readFileSync(join(root, "presets", "factory.json"), "utf8"));
const list = opt("--presets", "") ? opt("--presets").split(",").map(Number) : table.presets.map((_, i) => i);

const load = (name) => ({
  module: new WebAssembly.Module(readFileSync(join(root, "web", "dsp", name + ".wasm"))),
  json: JSON.parse(readFileSync(join(root, "web", "dsp", name + ".json"), "utf8")),
});
const voice = load("voice"), effect = load("effect");
mkdirSync(out, { recursive: true });

const total = Math.round(len * sr), off = Math.round(gate * sr);
for (const index of list) {
  const engine = new FableSynthEngine(voice, effect, sr);
  for (const p of table.params) engine.set(p.pid, p.def);
  for (const [pid, v] of Object.entries(table.presets[index].params)) engine.set(pid, v);
  const data = new Float32Array(total * 2);
  const L = new Float32Array(blockSize), R = new Float32Array(blockSize);
  engine.midi((0x90 << 16) | (note << 8) | vel);
  let released = false;
  for (let pos = 0; pos < total;) {
    let n = Math.min(blockSize, total - pos);
    if (!released && pos + n > off) n = off - pos;
    if (n === 0) { engine.midi((0x80 << 16) | (note << 8)); released = true; continue; }
    engine.compute(n, L, R);
    for (let i = 0; i < n; i += 1) { data[2 * (pos + i)] = L[i]; data[2 * (pos + i) + 1] = R[i]; }
    pos += n;
  }
  let peak = 0, sum = 0, finite = true;
  for (const x of data) {
    if (!Number.isFinite(x)) finite = false;
    peak = Math.max(peak, Math.abs(x));
    sum += x * x;
  }
  writeFileSync(join(out, `${index}.f32`), Buffer.from(data.buffer));
  console.log(`${index} peak=${peak.toPrecision(6)} rms=${Math.sqrt(sum / data.length).toPrecision(6)} finite=${finite ? "yes" : "no"}`);
}

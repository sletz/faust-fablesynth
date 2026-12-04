// Page host: builds the WT-1 panels, keeps the patch (factory presets, the last
// session in localStorage), and runs the Faust engine in an AudioWorklet
// (fablesynth-processor.js), fed with control changes and MIDI.
import { Patch } from "./gui/patch.js";
import { el } from "./gui/widgets.js";
import { editPage, fxPage } from "./gui/layout.js";
import { keyboard } from "./gui/keyboard.js";
import { meter } from "./gui/views.js";

const $ = (id) => document.getElementById(id);
const status = (text, error = false) => { $("status").textContent = text; $("status").classList.toggle("error", error); };
const storageKey = "faust-fablesynth-state";

const [table, tables] = await Promise.all([
  fetch("fablesynth-params.json").then((r) => r.json()),
  fetch("wavetables.json").then((r) => r.json()),
]);
const patch = new Patch(table);

// --- panels ---------------------------------------------------------------------
const device = $("device");
const edit = editPage(patch, device, tables);
const fx = fxPage(patch, device);
const showPage = (which) => {
  edit.hidden = which !== "edit";
  fx.hidden = which !== "fx";
  $("page-edit").classList.toggle("on", which === "edit");
  $("page-fx").classList.toggle("on", which === "fx");
  try { localStorage.setItem(storageKey + "-page", which); } catch { /* storage unavailable */ }
};
$("page-edit").addEventListener("click", () => showPage("edit"));
$("page-fx").addEventListener("click", () => showPage("fx"));

// --- presets and storage --------------------------------------------------------
const select = $("preset");
table.presets.forEach((p, i) => {
  const o = el("option", "", select, `${String(i).padStart(2, "0")}  ${p.name}`);
  o.value = String(i);
});
const custom = el("option", "", select, "— edited —");
custom.value = "edited";
custom.hidden = true;
let presetIndex = 0, loading = false;
const choose = (i) => {
  presetIndex = (i + table.presets.length) % table.presets.length;
  loading = true;
  patch.loadPreset(presetIndex);
  loading = false;
  select.value = String(presetIndex);
  custom.hidden = true;
  save();
};
select.addEventListener("change", () => choose(Number(select.value)));
$("prev").addEventListener("click", () => choose(presetIndex - 1));
$("next").addEventListener("click", () => choose(presetIndex + 1));

let saveTimer = 0;
function save() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(() => {
    try {
      localStorage.setItem(storageKey, JSON.stringify({ preset: presetIndex, edited: !custom.hidden, values: patch.snapshot() }));
    } catch { /* storage unavailable */ }
  }, 300);
}
try {
  const saved = JSON.parse(localStorage.getItem(storageKey) ?? "null");
  if (saved) {
    presetIndex = saved.preset ?? 0;
    patch.restore(saved.values ?? {});
    select.value = saved.edited ? "edited" : String(presetIndex);
    custom.hidden = !saved.edited;
  } else choose(0);
  showPage(localStorage.getItem(storageKey + "-page") === "fx" ? "fx" : "edit");
} catch {
  choose(0);
}

// --- audio ----------------------------------------------------------------------
let context = null, node = null, starting = null;
const pendingMidi = [];
const updateMeter = meter($("meter"));

patch.onAny((pid, value) => {
  node?.port.postMessage({ type: "control", key: pid, value });
  if (!loading) {
    custom.hidden = false;
    select.value = "edited";
    save();
  }
});

async function compile(name) {
  const [module, json] = await Promise.all([
    WebAssembly.compileStreaming(fetch(`dsp/${name}.wasm`)),
    fetch(`dsp/${name}.json`).then((r) => r.json()),
  ]);
  return { module, json };
}

async function startAudio() {
  if (context) { await context.resume(); return; }
  context = new AudioContext({ latencyHint: "interactive" });
  status("Loading the engine…");
  try {
    const [voice, effect] = await Promise.all([compile("voice"), compile("effect"),
      context.audioWorklet.addModule("fablesynth-processor.js")]);
    node = new AudioWorkletNode(context, "fablesynth", {
      numberOfInputs: 0, outputChannelCount: [2],
      // callbackFrames: what the audio callback renders at once, which tells the
      // load meter how much time it may spend timing a block (load-meter.js).
      processorOptions: { voice, effect, controls: [...patch.values],
        callbackFrames: Math.round((context.baseLatency || 0) * context.sampleRate) },
    });
    node.port.onmessage = ({ data: m }) => {
      if (m.type === "error") status(`Engine error: ${m.message}`, true);
      if (m.type === "stats") {
        updateMeter(m.peak);
        // ≈: no block could be timed exactly in that report (load-meter.js).
        status(`${(context.sampleRate / 1000).toFixed(1)} kHz · ${m.active}/8 voices · load ${m.exact ? "" : "≈ "}${m.load.toFixed(1)} %`);
      }
    };
    node.connect(context.destination);
    await context.resume();
    for (const m of pendingMidi.splice(0)) node.port.postMessage({ type: "midi", message: m });
    $("audio").classList.add("on");
    $("audio").textContent = "AUDIO ON";
    status("Audio on — play the keyboard (mouse, or A W S E D F T G Y H U J K, Z/X octave)");
  } catch (e) {
    status(`Could not start audio: ${e.message}`, true);
    context = null;
    node = null;
    throw e;
  }
}
const ensureAudio = () => (starting ??= startAudio().catch(() => {}).finally(() => { starting = null; }));

function sendMidi(statusByte, d1, d2) {
  const m = (statusByte << 16) | (d1 << 8) | d2;
  if (node) node.port.postMessage({ type: "midi", message: m });
  else {
    // The first note is the user gesture that starts audio; it plays once ready.
    if ((statusByte & 0xf0) === 0x90) pendingMidi.push(m);
    else if ((statusByte & 0xf0) === 0x80) pendingMidi.push(m);
    ensureAudio();
  }
}

const keys = keyboard($("keyboard"), sendMidi);
const panic = () => {
  keys.releaseAll();
  node?.port.postMessage({ type: "panic" });
};
$("audio").addEventListener("click", ensureAudio);
$("stop").addEventListener("click", panic);
window.addEventListener("keydown", (e) => { if (e.key === "Escape") panic(); });

$("midi").addEventListener("click", async () => {
  if (!navigator.requestMIDIAccess) { status("Web MIDI is not available in this browser", true); return; }
  try {
    const access = await navigator.requestMIDIAccess({ sysex: false });
    const bind = () => {
      const names = [];
      for (const input of access.inputs.values()) {
        names.push(input.name);
        input.onmidimessage = ({ data }) => {
          if (data.length < 2 || data[0] >= 0xf0) return;
          // Program change: factory presets.
          if ((data[0] & 0xf0) === 0xc0) { choose(data[1] % table.presets.length); return; }
          sendMidi(data[0], data[1], data[2] ?? 0);
        };
      }
      status(names.length ? `MIDI: ${names.join(", ")}` : "MIDI: no input found");
    };
    access.onstatechange = bind;
    bind();
    $("midi").classList.add("on");
  } catch (e) {
    status(`MIDI refused: ${e.message}`, true);
  }
});

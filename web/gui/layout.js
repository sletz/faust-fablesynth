// The two pages of the WT-1 device, after the original's layout
// (src/components/WtDeviceBody.tsx): EDIT holds the voice, FX CHAIN the
// effects. Only the controls the Faust port reads are shown (README).
import { el, knob, toggle, menu, panel, tabs } from "./widgets.js";
import { wavetableView, envView, filterView, lfoView } from "./views.js";

const FACTORY_TABLES = 6;   // PRIME .. GLITCH; USER 1..16 are not part of the port

function knobs(patch, parent, list, accent, size) {
  const row = el("div", "knob-row", parent);
  for (const item of list) {
    if (typeof item === "string") knob(patch, item, row, { accent, size });
    else knob(patch, item[0], row, { label: item[1], accent, size });
  }
  return row;
}

function oscPanel(patch, root, prefix, title, area, accent, tables) {
  const body = panel(root, title, {
    area, accent, power: `${prefix}.on`, patch,
    extra: (x) => menu(patch, `${prefix}.table`, x, { label: null, count: FACTORY_TABLES }),
  });
  const top = el("div", "osc-top", body);
  wavetableView(patch, prefix, el("div", "well", top), tables, accent === "a" ? "--signal-cyan" : "--signal-violet");
  const side = el("div", "osc-side", top);
  knob(patch, `${prefix}.pos`, side, { accent, size: "big" });
  menu(patch, `${prefix}.warp`, side);
  knob(patch, `${prefix}.warpamt`, side, { label: "WARP", accent });
  knobs(patch, body, [`${prefix}.oct`, `${prefix}.semi`, `${prefix}.fine`, `${prefix}.unison`, `${prefix}.detune`,
    `${prefix}.spread`, `${prefix}.blend`, `${prefix}.pan`, `${prefix}.level`], accent, "small");
}

function utilPanel(patch, root) {
  const body = panel(root, "UTIL", { area: "util", accent: "s" });
  const sub = el("div", "util-block", body);
  const subHead = el("div", "util-head", sub);
  toggle(patch, "sub.on", subHead, { cls: "power" });
  el("span", "util-title", subHead, "SUB");
  menu(patch, "sub.shape", subHead, { label: null });
  knobs(patch, sub, ["sub.oct", "sub.level"], "s", "small");
  const noise = el("div", "util-block", body);
  const noiseHead = el("div", "util-head", noise);
  toggle(patch, "noise.on", noiseHead, { cls: "power" });
  el("span", "util-title", noiseHead, "NOISE");
  menu(patch, "noise.type", noiseHead, { label: null });
  knobs(patch, noise, ["noise.level"], "s", "small");
  const voice = el("div", "util-block", body);
  const voiceHead = el("div", "util-head", voice);
  el("span", "util-title", voiceHead, "VOICE");
  toggle(patch, "master.mono", voiceHead, { label: "MONO", cls: "pill" });
  toggle(patch, "master.legato", voiceHead, { label: "LEGATO", cls: "pill" });
  knobs(patch, voice, ["master.glide", ["master.volume", "OUTPUT"]], "s", "small");
}

function filterPanel(patch, root) {
  const body = panel(root, "FILTER", {
    area: "filter", accent: "f",
    extra: (x) => menu(patch, "filter.route", x, { label: null }),
  });
  filterView(patch, el("div", "well short", body));
  for (const [pre, name] of [["filter", "F1"], ["filter2", "F2"]]) {
    const row = el("div", "filter-row", body);
    const head = el("div", "filter-head", row);
    toggle(patch, `${pre}.on`, head, { cls: "power" });
    el("span", "util-title", head, name);
    menu(patch, `${pre}.type`, head, { label: null });
    knobs(patch, row, [`${pre}.cutoff`, `${pre}.res`, `${pre}.drive`, `${pre}.env`, `${pre}.key`], name === "F1" ? "a" : "b", "small");
    patch.watch(`${pre}.on`, (v) => row.classList.toggle("off", v < 0.5));
  }
}

function envBlock(patch, parent, env, accentVar, accent) {
  envView(patch, env, el("div", "well short", parent), accentVar);
  const row = el("div", "env-head", parent);
  menu(patch, `${env}.model`, row, { label: null });
  knobs(patch, parent, [`${env}.a`, `${env}.h`, `${env}.d`, `${env}.s`, `${env}.r`], accent, "small");
  const curves = knobs(patch, parent, [`${env}.ac`, `${env}.dc`, `${env}.rc`], accent, "small");
  patch.watch(`${env}.model`, (v) => curves.classList.toggle("dim", v < 0.5));
}

function envPanels(patch, root) {
  envBlock(patch, panel(root, "AMP ENV", { area: "env1", accent: "n" }), "env1", "--pointer", "n");
  const body = panel(root, "MOD ENV", { area: "env2", accent: "v" });
  const t = tabs(body, ["1", "2"]);
  envBlock(patch, t.pages[0], "env2", "--signal-violet", "v");
  envBlock(patch, t.pages[1], "env3", "--signal-violet", "v");
}

function lfoPanel(patch, root) {
  const body = panel(root, "LFO", { area: "lfos", accent: "m" });
  const t = tabs(body, ["1", "2", "3", "4"]);
  t.pages.forEach((page, i) => {
    const l = i + 1;
    lfoView(patch, l, el("div", "well short", page));
    const head = el("div", "lfo-head", page);
    menu(patch, `lfo${l}.shape`, head, { label: null });
    toggle(patch, `lfo${l}.sync`, head, { label: "SYNC", cls: "pill" });
    toggle(patch, `lfo${l}.retrig`, head, { label: "RETRIG", cls: "pill" });
    toggle(patch, `lfo${l}.oneshot`, head, { label: "1-SHOT", cls: "pill" });
    const row = el("div", "knob-row", page);
    const rate = knob(patch, `lfo${l}.rate`, row, { accent: "m", size: "small" });
    const div = menu(patch, `lfo${l}.syncrate`, row);
    knob(patch, `lfo${l}.rise`, row, { accent: "m", size: "small" });
    knob(patch, `lfo${l}.phase`, row, { accent: "m", size: "small" });
    knob(patch, "seq.bpm", row, { accent: "m", size: "small", label: "BPM" });
    patch.watch(`lfo${l}.sync`, (v) => { rate.hidden = v > 0.5; div.hidden = v < 0.5; });
  });
}

function matrixPanel(patch, root) {
  const body = panel(root, "MOD MATRIX", { area: "matrix", accent: "m" });
  const wrap = el("div", "matrix-wrap", body);
  const macros = el("div", "macros", wrap);
  el("div", "macros-title", macros, "MACROS");
  knobs(patch, macros, [["macro1", "M1"], ["macro2", "M2"], ["macro3", "M3"], ["macro4", "M4"]], "m", "small");
  knobs(patch, macros, [["perf.modwheel", "WHEEL"], ["perf.aftertouch", "PRESS"]], "m", "small");
  const grid = el("div", "matrix", wrap);
  for (const h of ["", "SOURCE", "DESTINATION", "AMOUNT", "POL", "AUX", "CURVE"]) el("div", "mx-h", grid, h);
  for (let s = 1; s <= 16; s += 1) {
    const m = `mat${s}`;
    const n = el("div", "mx-n", grid, String(s));
    const cells = [n];
    cells.push(menu(patch, `${m}.src`, grid, { label: null }));
    cells.push(menu(patch, `${m}.dst`, grid, { label: null }));
    cells.push(knob(patch, `${m}.amt`, grid, { accent: "m", size: "tiny", label: "" }));
    cells.push(menu(patch, `${m}.pol`, grid, { label: null }));
    cells.push(menu(patch, `${m}.aux`, grid, { label: null }));
    cells.push(knob(patch, `${m}.crv`, grid, { accent: "m", size: "tiny", label: "" }));
    const update = () => {
      const used = patch.get(`${m}.src`) > 0 && patch.get(`${m}.dst`) > 0;
      for (const c of cells) c.classList.toggle("unused", !used);
    };
    patch.watch(`${m}.src`, update);
    patch.watch(`${m}.dst`, update);
  }
}

export function editPage(patch, root, tables) {
  const page = el("div", "panels page-edit", root);
  oscPanel(patch, page, "oscA", "OSC A", "oscA", "a", tables);
  oscPanel(patch, page, "oscB", "OSC B", "oscB", "b", tables);
  utilPanel(patch, page);
  filterPanel(patch, page);
  envPanels(patch, page);
  lfoPanel(patch, page);
  matrixPanel(patch, page);
  return page;
}

function eqPanel(patch, root) {
  const body = panel(root, "EQ", { area: "eq", accent: "a", power: "fx.eq.on", patch });
  const bands = el("div", "eq-bands", body);
  for (const [b, gain, freq, q, type, on, name] of [
    ["l", "low", "lfreq", "lq", "ltype", "lon", "LOW"],
    ["m", "mid", "mfreq", "mq", "mtype", "mon", "MID"],
    ["m2", "mid2", "m2freq", "m2q", "m2type", "m2on", "MID 2"],
    ["h", "high", "hfreq", "hq", "htype", "hon", "HIGH"]]) {
    const col = el("div", "eq-band", bands);
    const head = el("div", "util-head", col);
    toggle(patch, `fx.eq.${on}`, head, { cls: "power" });
    el("span", "util-title", head, name);
    menu(patch, `fx.eq.${type}`, col, { label: null });
    knob(patch, `fx.eq.${gain}`, col, { label: "GAIN", accent: "a", size: "small" });
    knob(patch, `fx.eq.${freq}`, col, { label: "FREQ", accent: "a", size: "small" });
    knob(patch, `fx.eq.${q}`, col, { label: "Q", accent: "a", size: "small" });
    void b;
  }
}

export function fxPage(patch, root) {
  const page = el("div", "panels page-fx", root);
  page.hidden = true;
  eqPanel(patch, page);
  knobs(patch, panel(page, "OTT", { area: "ott", accent: "v", power: "fx.ott.on", patch }),
    ["fx.ott.depth", "fx.ott.time", "fx.ott.up", "fx.ott.down"], "v");
  knobs(patch, panel(page, "COMP", { area: "comp", accent: "v", power: "fx.comp.on", patch }),
    ["fx.comp.thr", "fx.comp.ratio", "fx.comp.att", "fx.comp.rel"], "v");
  const drive = panel(page, "DRIVE", {
    area: "drive", accent: "s", power: "fx.drive.on", patch,
    extra: (x) => menu(patch, "fx.drive.type", x, { label: null }),
  });
  knobs(patch, drive, ["fx.drive.amt", "fx.drive.tone", "fx.drive.mix"], "s");
  knobs(patch, panel(page, "CHORUS", { area: "chorus", accent: "b", power: "fx.chorus.on", patch }),
    ["fx.chorus.rate", "fx.chorus.depth", "fx.chorus.mix"], "b");
  const echo = panel(page, "TAPE ECHO", {
    area: "echo", accent: "s", power: "fx.delay.on", patch,
    extra: (x) => menu(patch, "fx.delay.mode", x, { label: null }),
  });
  const er = el("div", "knob-row", echo);
  const time = knob(patch, "fx.delay.time", er, { accent: "s", size: "small" });
  const div = menu(patch, "fx.delay.div", er);
  toggle(patch, "fx.delay.sync", er, { label: "SYNC", cls: "pill" });
  knob(patch, "fx.delay.fb", er, { accent: "s", size: "small" });
  knob(patch, "fx.delay.mix", er, { accent: "s", size: "small" });
  patch.watch("fx.delay.sync", (v) => { time.hidden = v > 0.5; div.hidden = v < 0.5; });
  knobs(patch, echo, ["fx.delay.tone", "fx.delay.sat", "fx.delay.wow", "fx.delay.flutter", "fx.delay.width"], "s", "small");
  const verb = panel(page, "REVERB", {
    area: "reverb", accent: "a", power: "fx.reverb.on", patch,
    extra: (x) => menu(patch, "fx.reverb.type", x, { label: null }),
  });
  knobs(patch, verb, ["fx.reverb.size", "fx.reverb.damp", "fx.reverb.mix"], "a");
  return page;
}

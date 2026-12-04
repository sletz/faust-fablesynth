// Displays: wavetable, envelope, filter response, LFO shape. Each draws on a
// canvas from the patch values and redraws when one of them changes.
import { el } from "./widgets.js";

const css = (name) => getComputedStyle(document.documentElement).getPropertyValue(name).trim();

/** A canvas sized to its box at the device pixel ratio; draw(ctx, w, h). */
function canvasView(parent, cls, draw) {
  const c = el("canvas", `view ${cls}`, parent);
  const ctx = c.getContext("2d");
  let queued = false;
  const paint = () => {
    queued = false;
    const r = c.getBoundingClientRect();
    if (r.width === 0) return;
    const dpr = window.devicePixelRatio || 1;
    const w = Math.round(r.width * dpr), h = Math.round(r.height * dpr);
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, r.width, r.height);
    draw(ctx, r.width, r.height);
  };
  const redraw = () => { if (!queued) { queued = true; requestAnimationFrame(paint); } };
  new ResizeObserver(redraw).observe(c);
  return redraw;
}

function grid(ctx, w, h, nx, ny) {
  ctx.strokeStyle = css("--hairline");
  ctx.lineWidth = 1;
  ctx.beginPath();
  for (let i = 1; i < nx; i += 1) { const x = Math.round((w * i) / nx) + 0.5; ctx.moveTo(x, 0); ctx.lineTo(x, h); }
  for (let i = 1; i < ny; i += 1) { const y = Math.round((h * i) / ny) + 0.5; ctx.moveTo(0, y); ctx.lineTo(w, y); }
  ctx.stroke();
}

/** The table's frames in perspective, the frame at POS in front. */
export function wavetableView(patch, prefix, parent, tables, accentVar) {
  const ids = ["table", "pos", "on"].map((k) => `${prefix}.${k}`);
  const redraw = canvasView(parent, "wt-view", (ctx, w, h) => {
    const t = patch.get(ids[0]), pos = patch.get(ids[1]);
    const accent = css(accentVar);
    grid(ctx, w, h, 8, 4);
    if (t >= tables.data.length) {
      ctx.fillStyle = css("--text-dim");
      ctx.font = "10px var(--mono)";
      ctx.textAlign = "center";
      ctx.fillText("USER TABLES ARE NOT PART OF THE PORT", w / 2, h / 2 + 3);
      return;
    }
    const frames = tables.data[t], n = tables.size, F = frames.length;
    const depth = Math.min(46, h * 0.42), shift = Math.min(70, w * 0.16);
    const x0 = 8, ww = w - 16 - shift, yBase = h - 12, amp = (h - depth - 22) / 2;
    const line = (wave, k, style, width) => {
      const dx = (shift * k) / (F - 1), dy = (depth * k) / (F - 1);
      ctx.beginPath();
      for (let i = 0; i <= n; i += 1) {
        const x = x0 + dx + (ww * i) / n, y = yBase - amp - dy - amp * wave[i % n];
        if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = style;
      ctx.lineWidth = width;
      ctx.stroke();
    };
    for (let k = F - 1; k >= 0; k -= 1) line(frames[k], k, css("--frame-ghost"), 1);
    const fpos = pos * (F - 1), f0 = Math.floor(fpos), f1 = Math.min(F - 1, f0 + 1), a = fpos - f0;
    const cur = frames[f0].map((v, i) => v + (frames[f1][i] - v) * a);
    ctx.shadowColor = accent;
    ctx.shadowBlur = 8;
    line(cur, fpos, patch.get(ids[2]) > 0.5 ? accent : css("--text-dim"), 2);
    ctx.shadowBlur = 0;
    ctx.fillStyle = css("--text-dim");
    ctx.font = "9px var(--mono)";
    ctx.fillText(`${tables.tables[t]} · FRAME ${(fpos + 1).toFixed(1)}/${F}`, 8, 12);
  });
  for (const id of ids) patch.watch(id, redraw);
}

/** Envelope: attack, hold, decay to the sustain level, release. */
export function envView(patch, env, parent, accentVar) {
  const ids = ["a", "h", "d", "s", "r", "model", "ac", "dc", "rc"].map((k) => `${env}.${k}`);
  const redraw = canvasView(parent, "env-view", (ctx, w, h) => {
    const [a, hold, d, s, r, model, ac, dc, rc] = ids.map((id) => patch.get(id));
    grid(ctx, w, h, 8, 4);
    // Times on a square-root scale, so short and long envelopes both read.
    const ta = Math.sqrt(a), th = Math.sqrt(hold), td = Math.sqrt(d), tr = Math.sqrt(r), ts = 0.6;
    const total = ta + th + td + ts + tr || 1;
    const X = (t) => 6 + ((w - 12) * t) / total, Y = (v) => h - 6 - (h - 14) * v;
    // CLASSIC: linear attack, exponential decay and release; CURVE: the curve knobs.
    const shape = (x, c, rising) => {
      const k = model > 0.5 ? (c - 0.5) * 10 : rising ? 0 : 4;
      if (Math.abs(k) < 1e-3) return x;
      return rising ? (1 - Math.exp(-k * x)) / (1 - Math.exp(-k)) : (1 - Math.exp(-k * x)) / (1 - Math.exp(-k));
    };
    const pts = [];
    const seg = (t0, t1, v0, v1, c, rising) => {
      for (let i = 0; i <= 32; i += 1) {
        const x = i / 32;
        pts.push([X(t0 + (t1 - t0) * x), Y(v0 + (v1 - v0) * shape(x, c, rising))]);
      }
    };
    let t = 0;
    seg(t, t + ta, 0, 1, ac, true); t += ta;
    seg(t, t + th, 1, 1, 0.5, true); t += th;
    seg(t, t + td, 1, s, dc, false); t += td;
    seg(t, t + ts, s, s, 0.5, true); t += ts;
    seg(t, t + tr, s, 0, rc, false);
    const accent = css(accentVar);
    ctx.beginPath();
    pts.forEach(([x, y], i) => (i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)));
    ctx.lineTo(pts[pts.length - 1][0], h);
    ctx.lineTo(pts[0][0], h);
    ctx.fillStyle = accent + "22";
    ctx.fill();
    ctx.beginPath();
    pts.forEach(([x, y], i) => (i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)));
    ctx.strokeStyle = accent;
    ctx.lineWidth = 1.6;
    ctx.stroke();
  });
  for (const id of ids) patch.watch(id, redraw);
  return redraw;
}

// Magnitude of the analog prototypes, for display only.
function filterMag(type, f, fc, res) {
  const q = 0.5 + res * res * 12;
  const x = f / fc;
  const re = 1 - x * x, im = x / q;
  const den = Math.hypot(re, im);
  switch (type) {
    case 0: return 1 / den;                                   // LP 12
    case 1: return 1 / (den * den) * Math.min(1, q * 0.7 + 0.3); // LP 24
    case 2: return (x / q) / den * Math.max(1, q * 0.5);       // BP 12
    case 3: return (x * x) / den;                              // HP 12
    case 4: return Math.abs(1 - x * x) / den;                  // NOTCH
    case 5: {                                                  // COMB
      const g = 0.3 + res * 0.65, ph = 2 * Math.PI * x;
      return (1 - g) / Math.hypot(1 - g * Math.cos(ph), g * Math.sin(ph)) * 1.4;
    }
    default: {                                                 // VOWEL: three formants
      let m = 0;
      for (const [k, gain] of [[1, 1], [2.4, 0.6], [3.6, 0.4]]) {
        const y = f / (fc * k), qq = 4 + res * 8;
        m += gain * (y / qq) / Math.hypot(1 - y * y, y / qq) * qq * 0.25;
      }
      return m;
    }
  }
}

/** Response of filter 1 and, when on, filter 2. */
export function filterView(patch, parent) {
  const ids = ["filter.on", "filter.type", "filter.cutoff", "filter.res", "filter2.on", "filter2.type",
    "filter2.cutoff", "filter2.res", "filter.route"];
  const redraw = canvasView(parent, "filter-view", (ctx, w, h) => {
    grid(ctx, w, h, 10, 4);
    const db = (m) => 20 * Math.log10(Math.max(1e-6, m));
    const Y = (d) => h * 0.35 - (d / 30) * h * 0.6;
    const curve = (pre, color) => {
      if (patch.get(`${pre}.on`) < 0.5) return;
      const type = patch.get(`${pre}.type`), fc = patch.get(`${pre}.cutoff`), res = patch.get(`${pre}.res`);
      ctx.beginPath();
      for (let i = 0; i <= w; i += 2) {
        const f = 20 * Math.pow(1000, i / w);
        const y = Math.max(-2, Math.min(h + 2, Y(db(filterMag(type, f, fc, res)))));
        if (i === 0) ctx.moveTo(i, y); else ctx.lineTo(i, y);
      }
      ctx.strokeStyle = color;
      ctx.lineWidth = 1.6;
      ctx.stroke();
    };
    curve("filter2", css("--signal-violet"));
    curve("filter", css("--signal-cyan"));
  });
  for (const id of ids) patch.watch(id, redraw);
}

/** One cycle of the LFO shape (the port's lfoShape, lfoCustom). */
export function lfoView(patch, l, parent) {
  const pre = `lfo${l}`;
  const ids = [`${pre}.shape`, `${pre}.phase`, `${pre}.pn`];
  for (let k = 1; k <= 16; k += 1) ids.push(`${pre}.p${k}.x`, `${pre}.p${k}.y`, `${pre}.p${k}.c`);
  const custom = (ph) => {
    const n = Math.round(patch.get(`${pre}.pn`));
    if (n < 1) return 0;
    const X = (i) => patch.get(`${pre}.p${i + 1}.x`), Yv = (i) => patch.get(`${pre}.p${i + 1}.y`), C = (i) => patch.get(`${pre}.p${i + 1}.c`);
    let cnt = 0;
    for (let k = 0; k < n; k += 1) if (X(k) <= ph) cnt += 1;
    const before = cnt < 1, i = before ? n - 1 : cnt - 1;
    const x0 = before ? X(i) - 1 : X(i), ya = Yv(i), c = C(i);
    const wraps = i === n - 1, j = wraps ? 0 : i + 1;
    const x1 = wraps && ph >= X(i) ? X(j) + 1 : X(j), yb = Yv(j), span = x1 - x0;
    const f0 = (ph - x0) / (span > 1e-9 ? span : 1);
    const kc = Math.max(-1, Math.min(1, c)) * 6;
    const f = Math.abs(c) >= 0.001 ? (Math.exp(kc * f0) - 1) / (Math.exp(kc) - 1) : f0;
    if (c > 1.5) return 2 * ya - 1;
    return span > 1e-9 ? 2 * (ya + (yb - ya) * f) - 1 : 2 * yb - 1;
  };
  const redraw = canvasView(parent, "lfo-view", (ctx, w, h) => {
    grid(ctx, w, h, 8, 2);
    const shape = patch.get(`${pre}.shape`), phase = patch.get(`${pre}.phase`);
    let seed = 12345, held = 0, lastStep = -1;
    ctx.beginPath();
    for (let i = 0; i <= w; i += 1) {
      const p = (i / w + phase) % 1;
      let v;
      switch (shape) {
        case 0: v = Math.sin(2 * Math.PI * p); break;
        case 1: v = 1 - 4 * Math.abs(p - 0.5); break;
        case 2: v = 1 - 2 * p; break;
        case 3: v = p < 0.5 ? 1 : -1; break;
        case 4: {
          const step = Math.floor((i / w) * 8);
          if (step !== lastStep) { seed = (seed * 1103515245 + 12345) >>> 0; held = (seed / 4294967296) * 2 - 1; lastStep = step; }
          v = held; break;
        }
        default: v = custom(p);
      }
      const y = h / 2 - v * (h / 2 - 6);
      if (i === 0) ctx.moveTo(i, y); else ctx.lineTo(i, y);
    }
    ctx.strokeStyle = css("--signal-amber");
    ctx.lineWidth = 1.6;
    ctx.stroke();
  });
  for (const id of ids) patch.watch(id, redraw);
}

/** Output meter: a bar driven by the processor's peak reports. */
export function meter(parent) {
  const m = el("div", "meter", parent);
  const bar = el("div", "meter-bar", m);
  return (peak) => {
    const dbv = peak > 0 ? 20 * Math.log10(peak) : -90;
    bar.style.width = `${Math.max(0, Math.min(100, ((dbv + 60) / 60) * 100))}%`;
    bar.classList.toggle("hot", dbv > -1);
  };
}

// Controls bound to the patch: knob, toggle (power button), menu, and the
// panel frame. Each one listens to its parameter, so presets and MIDI move it.
import { formatValue, toNorm, fromNorm } from "./patch.js";

export function el(tag, cls, parent, text) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text !== undefined) e.textContent = text;
  if (parent) parent.appendChild(e);
  return e;
}

const SVG = "http://www.w3.org/2000/svg";
const svg = (tag, attrs, parent) => {
  const e = document.createElementNS(SVG, tag);
  for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
  if (parent) parent.appendChild(e);
  return e;
};

const A0 = -135, A1 = 135;
const polar = (r, deg) => [24 + r * Math.sin((deg * Math.PI) / 180), 24 - r * Math.cos((deg * Math.PI) / 180)];
const arc = (r, a, b) => {
  if (Math.abs(b - a) < 0.01) return "";
  const [x0, y0] = polar(r, a), [x1, y1] = polar(r, b);
  return `M${x0.toFixed(2)},${y0.toFixed(2)}A${r},${r} 0 ${Math.abs(b - a) > 180 ? 1 : 0} ${b > a ? 1 : 0} ${x1.toFixed(2)},${y1.toFixed(2)}`;
};

/**
 * A knob for a float or integer parameter. Drag up/down (Shift: fine), wheel,
 * double-click for the default, arrow keys when focused.
 */
export function knob(patch, pid, parent, { label, accent = "a", size = "" } = {}) {
  const p = patch.meta.get(pid);
  const box = el("div", `knob ${size} acc-${accent}`, parent);
  box.tabIndex = 0;
  box.setAttribute("role", "slider");
  box.setAttribute("aria-label", `${pid}`);
  const s = svg("svg", { viewBox: "0 0 48 48", class: "knob-svg" }, box);
  svg("path", { d: arc(19, A0, A1), class: "knob-track" }, s);
  const valueArc = svg("path", { d: "", class: "knob-value" }, s);
  svg("circle", { cx: 24, cy: 24, r: 14, class: "knob-body" }, s);
  const pointer = svg("line", { x1: 24, y1: 24, x2: 24, y2: 13, class: "knob-pointer" }, s);
  const cap = el("div", "knob-label", box, label ?? p.label);
  const readout = el("div", "knob-readout", box);
  const bipolar = p.min < 0 && p.max > 0;
  const centre = bipolar ? A0 + (A1 - A0) * toNorm(p, 0) : A0;
  patch.watch(pid, (v) => {
    const a = A0 + (A1 - A0) * toNorm(p, v);
    valueArc.setAttribute("d", a >= centre ? arc(19, centre, a) : arc(19, a, centre));
    pointer.setAttribute("transform", `rotate(${a.toFixed(2)} 24 24)`);
    readout.textContent = formatValue(p, v);
    box.setAttribute("aria-valuetext", readout.textContent);
    box.title = `${p.label}: ${readout.textContent}`;
  });
  let drag = null;
  box.addEventListener("pointerdown", (e) => {
    if (e.button !== 0) return;
    box.setPointerCapture(e.pointerId);
    drag = { y: e.clientY, t: toNorm(p, patch.get(pid)) };
    box.classList.add("active");
    e.preventDefault();
  });
  box.addEventListener("pointermove", (e) => {
    if (!drag) return;
    const t = drag.t + (drag.y - e.clientY) / (e.shiftKey ? 800 : 160);
    patch.set(pid, fromNorm(p, t));
  });
  const end = () => { drag = null; box.classList.remove("active"); };
  box.addEventListener("pointerup", end);
  box.addEventListener("pointercancel", end);
  box.addEventListener("dblclick", () => patch.set(pid, p.def));
  box.addEventListener("wheel", (e) => {
    e.preventDefault();
    const step = p.curve === "int" ? Math.sign(-e.deltaY) / (p.max - p.min) : -e.deltaY / (e.shiftKey ? 4000 : 800);
    patch.set(pid, fromNorm(p, toNorm(p, patch.get(pid)) + step));
  }, { passive: false });
  box.addEventListener("keydown", (e) => {
    const d = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1 }[e.key];
    if (!d) return;
    e.preventDefault();
    const step = p.curve === "int" ? 1 / (p.max - p.min) : e.shiftKey ? 0.002 : 0.02;
    patch.set(pid, fromNorm(p, toNorm(p, patch.get(pid)) + d * step));
  });
  cap.addEventListener("dblclick", (e) => e.stopPropagation());
  return box;
}

/** An on/off button for a boolean parameter. */
export function toggle(patch, pid, parent, { label, cls = "" } = {}) {
  const p = patch.meta.get(pid);
  const b = el("button", `toggle ${cls}`, parent, label ?? "");
  b.type = "button";
  b.setAttribute("aria-label", `${pid}`);
  patch.watch(pid, (v) => {
    b.classList.toggle("on", v > 0.5);
    b.setAttribute("aria-pressed", v > 0.5 ? "true" : "false");
  });
  b.addEventListener("click", () => patch.set(pid, patch.get(pid) > 0.5 ? 0 : 1));
  b.title = p.label;
  return b;
}

/** A drop-down for an enum parameter; `count` limits the options shown. */
export function menu(patch, pid, parent, { label, count } = {}) {
  const p = patch.meta.get(pid);
  const wrap = el("label", "menu", parent);
  if (label !== null) el("span", "menu-label", wrap, label ?? p.label);
  const s = el("select", "", wrap);
  s.setAttribute("aria-label", pid);
  const n = Math.min(count ?? p.options.length, p.options.length);
  for (let i = 0; i < n; i += 1) {
    const o = el("option", "", s, p.options[i]);
    o.value = String(i);
  }
  patch.watch(pid, (v) => { s.value = String(v); });
  s.addEventListener("change", () => patch.set(pid, Number(s.value)));
  return wrap;
}

/** A panel: header with an optional power button bound to `power`, and a body. */
export function panel(parent, title, { area, accent = "a", power, patch, extra } = {}) {
  const sec = el("section", `panel acc-${accent}`, parent);
  if (area) sec.style.gridArea = area;
  const head = el("header", "panel-head", sec);
  if (power) toggle(patch, power, head, { cls: "power" });
  el("h2", "panel-title", head, title);
  if (extra) extra(el("div", "panel-extra", head));
  const body = el("div", "panel-body", sec);
  if (power) patch.watch(power, (v) => sec.classList.toggle("off", v < 0.5));
  return body;
}

/** Tabs inside a panel: returns the pages, shows one at a time. */
export function tabs(parent, labels, onSelect) {
  const bar = el("div", "tabs", parent);
  const pages = labels.map(() => el("div", "tab-page", parent));
  const buttons = labels.map((l, i) => {
    const b = el("button", "tab", bar, l);
    b.type = "button";
    b.addEventListener("click", () => select(i));
    return b;
  });
  function select(i) {
    buttons.forEach((b, j) => b.classList.toggle("on", i === j));
    pages.forEach((p, j) => { p.hidden = i !== j; });
    onSelect?.(i);
  }
  select(0);
  return { pages, select, bar };
}

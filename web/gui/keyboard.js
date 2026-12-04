// On-screen keyboard and computer-key playing (A W S E D F T G Y H U J K O L P,
// Z / X for the octave), sending MIDI messages through send(status, d1, d2).
import { el } from "./widgets.js";

const KEYS = "awsedftgyhujkolp;";
const BLACK = new Set([1, 3, 6, 8, 10]);

export function keyboard(parent, send, { velocity = () => 100 } = {}) {
  const bar = el("div", "keybar", parent);
  const ctl = el("div", "keybar-ctl", bar);
  const down = el("button", "pill", ctl, "OCT −");
  const label = el("span", "keybar-oct", ctl);
  const up = el("button", "pill", ctl, "OCT +");
  const keys = el("div", "keys", bar);
  let octave = 4;           // computer keys start at C4 (MIDI 60)
  const first = 36, count = 61;
  const held = new Map();   // pointerId or key -> note
  const els = new Map();
  for (let n = first; n < first + count; n += 1) {
    const k = el("div", BLACK.has(n % 12) ? "key black" : "key white", keys);
    if (n % 12 === 0) el("span", "key-label", k, `C${Math.floor(n / 12) - 1}`);
    k.dataset.note = String(n);
    els.set(n, k);
  }
  const showOctave = () => {
    label.textContent = `C${octave}`;
    for (const [n, k] of els) k.classList.toggle("mapped", n >= 12 * (octave + 1) && n < 12 * (octave + 1) + KEYS.length);
  };
  showOctave();
  const on = (id, n) => {
    if (held.has(id)) return;
    held.set(id, n);
    els.get(n)?.classList.add("down");
    send(0x90, n, velocity());
  };
  const off = (id) => {
    const n = held.get(id);
    if (n === undefined) return;
    held.delete(id);
    if (![...held.values()].includes(n)) els.get(n)?.classList.remove("down");
    send(0x80, n, 0);
  };
  keys.addEventListener("pointerdown", (e) => {
    const n = Number(e.target.closest(".key")?.dataset.note);
    if (!n) return;
    keys.setPointerCapture(e.pointerId);
    on(e.pointerId, n);
  });
  keys.addEventListener("pointermove", (e) => {
    if (!held.has(e.pointerId)) return;
    const t = document.elementFromPoint(e.clientX, e.clientY)?.closest(".key");
    const n = Number(t?.dataset.note);
    if (n && n !== held.get(e.pointerId)) { off(e.pointerId); on(e.pointerId, n); }
  });
  for (const ev of ["pointerup", "pointercancel"]) keys.addEventListener(ev, (e) => off(e.pointerId));
  const typing = (e) => e.target.closest?.("input, select, textarea") || e.metaKey || e.ctrlKey || e.altKey;
  window.addEventListener("keydown", (e) => {
    if (typing(e) || e.repeat) return;
    const k = e.key.toLowerCase();
    if (k === "z" || k === "x") {
      octave = Math.max(1, Math.min(7, octave + (k === "x" ? 1 : -1)));
      showOctave();
      return;
    }
    const i = KEYS.indexOf(k);
    if (i >= 0) { e.preventDefault(); on(`k${k}`, 12 * (octave + 1) + i); }
  });
  window.addEventListener("keyup", (e) => off(`k${e.key.toLowerCase()}`));
  window.addEventListener("blur", () => { for (const id of [...held.keys()]) off(id); });
  down.addEventListener("click", () => { octave = Math.max(1, octave - 1); showOctave(); });
  up.addEventListener("click", () => { octave = Math.min(7, octave + 1); showOctave(); });
  return { releaseAll: () => { for (const id of [...held.keys()]) off(id); } };
}

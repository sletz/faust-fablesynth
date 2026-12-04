// The page's load meter (web/load-meter.js) in simulated time, against loads
// of known duration. The clock steps by whole milliseconds like Date.now() in
// Chrome's AudioWorklet, and each reading of it takes 40 ns, which is what the
// meter's waits count. The audio callbacks follow the sound card's clock as
// Chrome runs them on a Mac: 256 frames every 5.33 ms, two blocks of 128 back
// to back, so they start at three fixed points of the millisecond.
//
//   node --test tests/load-meter.test.mjs
import { test } from "node:test";
import assert from "node:assert/strict";
import { LoadMeter } from "../web/load-meter.js";

const sr = 48000;
const blockMs = (1000 * 128) / sr;

// Deterministic generator, for the meter's choice of blocks and the hiccups.
function lcg(seed) {
  let x = seed >>> 0;
  return () => ((x = (Math.imul(x, 1664525) + 1013904223) >>> 0) / 2 ** 32);
}

// Simulated time, in ms. A reading of the clock takes readMs, times a factor
// drawn anew every millisecond within 1 ± drift (the loop's speed moves by a
// few % on a real audio thread), and with probability `hiccup` the thread is
// preempted for hiccupMs while reading it.
function simulation({ readMs = 40e-6, drift = 0, hiccup = 0, hiccupMs = 0.3, seed = 1 } = {}) {
  const rand = lcg(seed);
  const sim = { t: 0 };
  let factor = 1, until = 0;
  sim.clock = () => {
    if (drift > 0 && sim.t >= until) {
      factor = 1 + drift * (2 * rand() - 1);
      until = Math.floor(sim.t) + 1;
    }
    sim.t += readMs * factor;
    if (hiccup > 0 && rand() < hiccup) sim.t += hiccupMs;
    return Math.floor(sim.t);
  };
  return sim;
}

// Plays `seconds` of callbacks of `callbackFrames`; block i computes for
// blockLoad(i) ms with voices(i) voices. The first callback starts `phase` ms
// after a step. Per report: the meter's load and exact flag, the true load,
// and the old meter's (steps counted around each compute). Also the most time
// that the meter added to one callback.
function play(sim, meter, { seconds, phase, blockLoad, voices = () => 0, callbackFrames = 256 }) {
  const blocks = callbackFrames / 128, callbackMs = (1000 * callbackFrames) / sr;
  const reports = [];
  let start = 10 + phase, truth = 0, old = 0, frames = 0, block = 0, added = 0;
  const callbacks = Math.round((seconds * 1000) / callbackMs);
  for (let c = 0; c < callbacks; c++, start += callbackMs) {
    sim.t = Math.max(sim.t, start);
    const t0 = sim.t;
    let work = 0;
    for (let b = 0; b < blocks; b++, block++) {
      const ms = blockLoad(block);
      work += ms;
      const closed = meter.run(() => {
        const s = Math.floor(sim.t);
        sim.t += ms;
        truth += ms;
        old += Math.floor(sim.t) - s;
      }, 128, voices(block));
      frames += 128;
      if (closed) {
        const audioMs = (1000 * frames) / sr;
        reports.push({ load: meter.load, exact: meter.exact, truth: (100 * truth) / audioMs, old: (100 * old) / audioMs, block });
        truth = old = frames = 0;
      }
    }
    added = Math.max(added, sim.t - t0 - work);
  }
  return { reports, added };
}

const median = (xs) => [...xs].sort((a, b) => a - b)[xs.length >> 1];
// Reports before the meter times blocks: eight calibrations, one a report.
const WARM = 10;
const meter = (sim, callbackFrames = 256, seed = 7) =>
  new LoadMeter(sr, callbackFrames, { clock: sim.clock, fineClock: null, random: lcg(seed) });

test("at a phase where counting steps reads 0 %, the meter reads the load", () => {
  // 0.15 ms per block (5.6 %): the callbacks cover [0.02, 0.32], [0.35, 0.65]
  // and [0.69, 0.99] of a millisecond and never contain a step.
  const sim = simulation();
  const { reports, added } = play(sim, meter(sim), { seconds: 6, phase: 0.02, blockLoad: () => 0.15 });
  const settled = reports.slice(WARM);
  assert.equal(median(settled.map((r) => r.old)), 0);
  assert.ok(settled.every((r) => r.exact));
  for (const r of settled) assert.ok(Math.abs(r.load - r.truth) < 0.01 * r.truth, `${r.load} for ${r.truth}`);
  assert.ok(added <= 2.01, `the meter added ${added} ms to a callback`);
});

// Up to 1 ms per block (37.5 %): from 1.2 ms the counted steps, which the
// meter also takes into account before waiting, may already leave no room.
test("every phase and load within reach of a timed block", () => {
  let oldWorst = 0;
  for (let phase = 0; phase < 1; phase += 0.1) {
    for (const ms of [0.02, 0.1, 0.3, 0.6, 1.0]) {
      const sim = simulation();
      const { reports } = play(sim, meter(sim), { seconds: 4, phase, blockLoad: () => ms });
      for (const r of reports.slice(WARM)) {
        assert.ok(r.exact, `phase ${phase} block ${ms} ms`);
        assert.ok(Math.abs(r.load - r.truth) < 0.01 * r.truth + 0.02, `phase ${phase}, ${ms} ms: ${r.load} for ${r.truth}`);
        oldWorst = Math.max(oldWorst, Math.abs(r.old - r.truth));
      }
    }
  }
  // What the counted steps got wrong over the same reports, in points of load.
  assert.ok(oldWorst > 5, `old meter's worst error ${oldWorst}`);
});

test("a heavy load is never waited on, and is reported as approximate", () => {
  // 1.5 ms per block: 3 ms of a 5.33 ms callback leaves no room for 2 ms.
  const sim = simulation();
  const m = meter(sim);
  play(sim, m, { seconds: 0.5, phase: 0.3, blockLoad: () => 1.5 }); // the first report may wait
  const { reports, added } = play(sim, m, { seconds: 3, phase: 0.3, blockLoad: () => 1.5 });
  assert.ok(reports.every((r) => !r.exact));
  assert.ok(added < 0.001, `the meter added ${added} ms to a callback`); // reading the clock
  // Counted steps: off by less than a third of a millisecond per callback.
  for (const r of reports) assert.ok(Math.abs(r.load - r.truth) < 6.3, `${r.load} for ${r.truth}`);
});

test("voices being added are not waited on", () => {
  // One voice for 1 s, then eight at once: no wait on the estimate of one.
  const sim = simulation();
  const jump = Math.round(sr / 128);
  const { reports, added } = play(sim, meter(sim), {
    seconds: 3, phase: 0.1,
    blockLoad: (i) => (i < jump ? 0.15 : 1.5),
    voices: (i) => (i < jump ? 1 : 8),
  });
  assert.ok(reports.filter((r) => r.block >= jump).every((r) => !r.exact));
  // Before the jump the meter waits up to 2 ms; never on top of eight voices.
  assert.ok(added <= 2.01, `the meter added ${added} ms to a callback`);
});

test("a callback of one block leaves room only for a light load", () => {
  for (const [ms, exact] of [[0.1, true], [0.3, false]]) {
    const sim = simulation();
    const { reports } = play(sim, meter(sim, 128), { seconds: 4, phase: 0.5, blockLoad: () => ms, callbackFrames: 128 });
    assert.ok(reports.slice(WARM).every((r) => r.exact === exact), `${ms} ms per block`);
  }
  // An unknown callback size counts as one block.
  const sim = simulation();
  const { reports } = play(sim, meter(sim, 0), { seconds: 4, phase: 0.5, blockLoad: () => 0.3 });
  assert.ok(reports.slice(WARM).every((r) => !r.exact));
});

test("preemptions of the thread move the median report by under 3 %", () => {
  // One in a million readings preempted for 0.3 ms: about one timed block in
  // forty, and one calibration in forty.
  for (const seed of [1, 2, 3]) {
    const sim = simulation({ hiccup: 1e-6, seed });
    const { reports } = play(sim, meter(sim, 256, seed), { seconds: 20, phase: 0.4, blockLoad: () => 0.2 });
    const errors = reports.slice(WARM).map((r) => Math.abs(r.load - r.truth) / r.truth);
    assert.ok(median(errors) < 0.03, `seed ${seed}: median error ${median(errors)}`);
  }
});

test("a loop whose speed moves by 5 % reads light loads without bias", () => {
  // A block that computes nothing waits almost 1 ms after it: the error of
  // that wait must go both ways.
  for (const ms of [0, 0.03, 0.1]) {
    const sim = simulation({ drift: 0.05, seed: 5 });
    const { reports } = play(sim, meter(sim, 256, 5), { seconds: 30, phase: 0.2, blockLoad: () => ms });
    const exact = reports.slice(WARM).filter((r) => r.exact);
    assert.ok(exact.length > 0.9 * (reports.length - WARM), `${ms} ms: ${exact.length} exact reports`);
    const bias = exact.reduce((a, r) => a + r.load - r.truth, 0) / exact.length;
    // Within half a point: the rate, a trimmed mean of sixteen calibrations,
    // is itself off by a fraction of the drift. At 0 the reports, held at 0 or
    // above, keep the size of the error.
    assert.ok(Math.abs(bias) < 0.5, `${ms} ms per block: mean error ${bias.toFixed(3)} points`);
  }
});

test("a loop whose speed moves by 30 % is no clock: nothing is timed", () => {
  // As a thread moved between cores of different speeds.
  const sim = simulation({ drift: 0.3, seed: 9 });
  const { reports, added } = play(sim, meter(sim, 256, 9), { seconds: 10, phase: 0.2, blockLoad: () => 0.1 });
  assert.ok(reports.every((r) => !r.exact));
  // Only the calibrations wait, at most 2 ms once per callback.
  assert.ok(added <= 2.01, `the meter added ${added} ms to a callback`);
});

test("a fine clock times every block", () => {
  const sim = simulation();
  const m = new LoadMeter(sr, 256, { clock: sim.clock, fineClock: () => sim.t });
  const { reports, added } = play(sim, m, { seconds: 1, phase: 0.02, blockLoad: () => 0.15 });
  for (const r of reports) {
    assert.ok(r.exact);
    assert.ok(Math.abs(r.load - r.truth) < 1e-9 + 0.01 * r.truth);
  }
  assert.ok(added < 1e-9);
});

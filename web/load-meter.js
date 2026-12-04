// The load that the page shows: the engine's compute time over the audio time,
// measured in the AudioWorklet (fablesynth-processor.js).
//
// Chrome's AudioWorkletGlobalScope has no performance.now(), only Date.now(),
// whose 1 ms step is longer than a block's compute. Counting the steps that
// fall inside the compute would be right on average if the blocks started at
// random points of the millisecond. They do not: the audio callback follows
// the sound card's clock (256 frames every 5.33 ms on a Mac, two blocks), so it
// starts at three fixed points of the millisecond, and the count stays off by
// up to a third of a millisecond per callback, 6 points of load, however long
// it is averaged. One patch read 0.0 % on one load of the page and 6 % on the next.
//
// Without a finer clock, a few blocks are timed exactly instead:
// - the meter waits for the millisecond to change, so the compute starts on a
//   step;
// - after the compute, it counts the iterations of the same wait until the
//   next step, and turns them into time with the iterations of one whole
//   millisecond, counted the same way (a calibration).
//
// A timed block waits 1 ms on average and 2 at most:
// - The meter times two blocks per report (four reports a second: under 1 %
//   of a core), one at a random block of each half.
// - A report is the mean of the last eight timed blocks (about one second),
//   without the largest and the smallest, which a preemption of the thread
//   may have made.
// - The rate is the mean of the last sixteen calibrations (one a second once
//   the loop is compiled) without the two largest and the two smallest, each
//   made right after the compute of a random block, as the waits that it
//   measures. On the
//   audio thread of a Mac it moves by 5 % from one to the next (the steps of
//   Date.now() are not evenly spaced either): the largest would shorten every
//   wait, and read 1 to 2 % of load in a block that computes nothing; a
//   preemption, which lowers one, is left out. A single timed block is then
//   within about 0.05 ms.
// - When the calibrations kept differ by more than 12 %, the loop is no clock:
//   a thread moved between cores of different speeds (it happened with the
//   page in the background: 10 000 to 30 000 iterations a millisecond instead
//   of a steady 39 000, and calibrations 16 % apart already read 0.25 ms for
//   a block that computes nothing). The meter then times nothing, and
//   calibrates at every report until they agree again. It times nothing
//   either before eight calibrations (two seconds).
// - It waits once per callback at most, only when the callback has 2 ms to
//   spare by the last report, and not while voices are being added, whose
//   cost is not known yet: a voice added drops the blocks timed before it, and
//   the meter waits again after a whole report without a new voice.
// A report that timed no block counts the steps instead, and says so (`exact`
// is false).
//
// Where the scope has performance.now(), every block is timed with it.

const scopeFineClock = globalThis.performance?.now ? () => globalThis.performance.now() : null;

export class LoadMeter {
  /**
   * @param {number} sampleRate
   * @param {number} callbackFrames frames per audio callback (the context's
   *   baseLatency times its rate); 0 when unknown, taken as one block.
   * @param {{ blockFrames?: number, clock?: () => number,
   *   fineClock?: (() => number) | null, random?: () => number,
   *   timedPerReport?: number }} [options]
   *   clock, fineClock and random replace Date.now, performance.now and
   *   Math.random (tests).
   */
  constructor(sampleRate, callbackFrames, options = {}) {
    this.sampleRate = sampleRate;
    this.clock = options.clock ?? Date.now;
    this.fine = "fineClock" in options ? options.fineClock : scopeFineClock;
    this.random = options.random ?? Math.random;
    const blockFrames = options.blockFrames ?? 128;
    this.blockMs = (1000 * blockFrames) / sampleRate;
    this.callbackMs = Math.max(this.blockMs, (1000 * (callbackFrames || 0)) / sampleRate);
    this.blocksPerCallback = Math.round(this.callbackMs / this.blockMs);
    this.reportFrames = Math.round(sampleRate / 4);
    this.timedPerReport = options.timedPerReport ?? 2;
    this.segmentBlocks = Math.floor(Math.ceil(this.reportFrames / blockFrames) / this.timedPerReport);

    // The fine clock: iterations of wait() in one millisecond.
    this.rate = 0;
    this.rates = new Float64Array(16); // the last calibrations
    this.ratesNext = 0;
    this.sorted = new Float64Array(16);
    this.calibrations = 0;
    this.steady = false; // the calibrations agree
    this.maxSpin = 1e8; // bound of wait(), should the clock stop
    this.tick = 0; // the clock's value that ended the last wait()

    // Loads of the last timed blocks, in % of one core.
    this.ring = new Float64Array(8);
    this.ringCount = 0;
    this.ringNext = 0;

    // The last report, and what the next one decides by.
    this.load = 0; // % of one core
    this.exact = true;
    this.gateLoad = 0; // the larger of the load and of the steps counted
    this.voicesAtReport = 0;

    // The report being made.
    this.frames = 0;
    this.stepsMs = 0; // steps counted over the blocks not timed
    this.stepsFrames = 0;
    this.timed = 0;
    this.maxVoices = 0;
    this.grew = false; // a voice was added
    this.held = false;
    this.cooldown = 0; // blocks until the next callback that may wait
    this.block = 0; // in the report
    this.segment = 0; // the part of the report whose block is to be timed
    this.target = this.pick(0); // the block to time, or the next one that can wait
    this.calibrateIn = 0; // reports until the next calibration
    this.calibrateDue = false;
    this.calibrateAt = 0; // its block in the report
    if (!this.fine) this.calibrate();
  }

  /** A message changed the engine (MIDI, control): the next block is not timed. */
  hold() {
    this.held = true;
  }

  /**
   * Runs compute(), which renders one block of `frames`. `voices` is the
   * number of voices that the previous block computed. Returns true when a
   * report closes: read `load` and `exact`.
   */
  run(compute, frames, voices) {
    if (voices > this.voicesAtReport) {
      this.clearRing(); // blocks timed with fewer voices
      this.grew = true;
    }
    if (this.cooldown > 0) this.cooldown -= 1;
    if (this.fine) {
      const t0 = this.fine();
      compute();
      this.stepsMs += this.fine() - t0;
      this.stepsFrames += frames;
    } else if ((this.calibrateDue && this.block >= this.calibrateAt) ||
               (this.segment < this.timedPerReport && this.block >= this.target)) {
      this.waitOrCount(compute, frames, voices);
    } else {
      this.countSteps(compute, frames);
    }
    this.block += 1;
    if (this.segment < this.timedPerReport && this.block >= (this.segment + 1) * this.segmentBlocks) {
      this.segment += 1; // no room to wait in that part
      this.target = this.pick(this.segment);
    }
    this.held = false;
    if (voices > this.maxVoices) this.maxVoices = voices;
    this.frames += frames;
    if (this.frames < this.reportFrames) return false;
    this.close();
    return true;
  }

  // A block due for a calibration or for timing: done if the callback can
  // afford the wait, else its steps are counted.
  waitOrCount(compute, frames, voices) {
    const calibrating = this.calibrateDue && this.block >= this.calibrateAt;
    if (!this.canWait(voices, calibrating)) {
      this.countSteps(compute, frames);
    } else {
      this.cooldown = this.blocksPerCallback;
      if (calibrating) {
        this.countSteps(compute, frames);
        this.calibrate();
        this.calibrateDue = false;
      } else {
        const ms = this.timeBlock(compute);
        // Kept slightly below 0: a short block's wait lasts almost 1 ms, and
        // the loop runs a few % faster or slower than the rate, so its error
        // goes both ways and must average out. Dropped: a clock set back or
        // forward (NTP) during the block.
        if (ms >= -0.2 && ms <= this.callbackMs) {
          this.ring[this.ringNext] = (100 * ms * this.sampleRate) / (1000 * frames);
          this.ringNext = (this.ringNext + 1) % this.ring.length;
          this.ringCount = Math.min(this.ringCount + 1, this.ring.length);
          this.timed += 1;
        }
        this.segment += 1;
        this.target = this.pick(this.segment);
      }
    }
  }

  close() {
    const stepsLoad = this.stepsFrames > 0 ? (100 * this.stepsMs * this.sampleRate) / (1000 * this.stepsFrames) : 0;
    if (this.fine || this.timed === 0) {
      this.load = stepsLoad;
      this.exact = Boolean(this.fine);
      this.clearRing(); // older blocks no longer describe the sound
    } else {
      let sum = 0, lo = Infinity, hi = -Infinity;
      for (let i = 0; i < this.ringCount; i++) {
        const x = this.ring[i];
        sum += x;
        if (x < lo) lo = x;
        if (x > hi) hi = x;
      }
      this.load = Math.max(0, this.ringCount >= 4 ? (sum - lo - hi) / (this.ringCount - 2) : sum / this.ringCount);
      this.exact = true;
    }
    // The steps counted catch a load that the timed blocks have not seen yet;
    // a report in which voices were added measured too few of them.
    this.gateLoad = this.grew ? Infinity : Math.max(this.load, stepsLoad);
    this.voicesAtReport = this.maxVoices;
    this.frames = this.stepsMs = this.stepsFrames = this.timed = this.maxVoices = 0;
    this.grew = false;
    this.block = this.segment = 0;
    this.target = this.pick(0);
    if (!this.fine && --this.calibrateIn <= 0) {
      this.calibrateDue = true;
      this.calibrateAt = Math.floor(this.random() * this.timedPerReport * this.segmentBlocks);
      // At every report while the loop is being compiled or unsteady, then
      // every second.
      this.calibrateIn = this.calibrations >= 8 && this.steady ? 4 : 1;
    }
  }

  clearRing() {
    this.ringCount = this.ringNext = this.timed = 0;
  }

  countSteps(compute, frames) {
    const t0 = this.clock();
    compute();
    this.stepsMs += this.clock() - t0;
    this.stepsFrames += frames;
  }

  // Whether the callback can afford up to 2 ms of waiting: the load of the
  // last report for each block of the callback, plus the two waits, within
  // 90 % of its period. Not right after a message, nor with more voices than
  // the last report saw.
  canWait(voices, calibrating) {
    if (this.held || this.cooldown > 0 || voices > this.voicesAtReport) return false;
    if (!(this.calibrations >= 3 && this.steady) && !calibrating) return false;
    const blockMs = (this.gateLoad / 100) * this.blockMs;
    return this.blocksPerCallback * blockMs + 2.2 <= 0.9 * this.callbackMs;
  }

  // A random block of the segment-th part of the report.
  pick(segment) {
    return segment * this.segmentBlocks + Math.floor(this.random() * this.segmentBlocks);
  }

  // Waits for the clock to leave `t`, and returns the iterations. Its loop is
  // the unit of the fine clock: the calibration and the end of a timed block
  // both count through here, the same compiled loop.
  wait(t) {
    let n = 0;
    let now;
    while ((now = this.clock()) === t && n < this.maxSpin) n++;
    this.tick = now;
    return n;
  }

  // The iterations of wait() in one whole millisecond (up to 2 ms of waiting).
  calibrate() {
    this.wait(this.clock());
    const t = this.tick;
    const n = this.wait(t);
    if (this.tick !== t + 1 || n === 0) return;
    this.rates[this.ratesNext] = n;
    this.ratesNext = (this.ratesNext + 1) % this.rates.length;
    this.calibrations += 1;
    // Trimmed mean of the calibrations so far (insertion sort, no allocation).
    const k = Math.min(this.calibrations, this.rates.length), a = this.sorted;
    for (let i = 0; i < k; i++) {
      const x = this.rates[i];
      let j = i;
      for (; j > 0 && a[j - 1] > x; j--) a[j] = a[j - 1];
      a[j] = x;
    }
    const drop = k >= 8 ? 2 : k >= 4 ? 1 : 0;
    let sum = 0;
    for (let i = drop; i < k - drop; i++) sum += a[i];
    this.rate = sum / (k - 2 * drop);
    // Steady: from eight calibrations, the middle three quarters within 12 %.
    const out = k >> 3;
    this.steady = k >= 8 && a[k - 1 - out] - a[out] <= 0.12 * this.rate;
    this.maxSpin = 4 * this.rate;
  }

  // Time of one block, in ms (up to 2 ms of waiting).
  timeBlock(compute) {
    this.wait(this.clock());
    const t0 = this.tick;
    compute();
    const n = this.wait(this.clock());
    return this.tick - t0 - n / this.rate;
  }
}

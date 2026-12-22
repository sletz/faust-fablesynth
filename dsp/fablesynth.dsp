// FableSynth WT-1 -- a polyphonic wavetable synthesiser.
//
// Faust port of the WT-1 engine of FableSynth (https://github.com/georgi/fablesynth,
// AGPL-3.0), from reference/fablesynth/dsp/Engine.cpp: the comments name the
// function each definition ports. Every parameter keeps the string id, range
// and default of Params.cpp (dsp/params.lib, generated), and the wavetables
// are the six procedural tables of Wavetables.cpp (dsp/tables.lib, generated).
//
// Polyphony: this file is one voice (key, gain, gate). The host allocates the
// voices and runs `effect` once on their sum. The original engine evaluates
// its modulation once per render block and ramps the result across the
// block; this port evaluates everything per sample, so it is the limit of the
// original for a block of one sample.
//
// It needs faust-rs, for `ondemand` (see "Computing only what is heard").

declare name "FableSynth WT-1";
declare version "0.1.0";
declare author "Faust port of FableSynth WT-1 (georgi/fablesynth)";
declare license "AGPL-3.0-or-later";
declare description "Wavetable synthesiser: two morphing wavetable oscillators with warp and unison, sub, noise, two filters, 16-slot mod matrix";
declare nvoices "8";

import("stdfaust.lib");
import("params.lib");
import("tables.lib");

//==============================================================================
// Host voice controls. `key` is the MIDI note, `gain` the velocity / 127.

key  = nentry("key", 60, 0, 127, 1);
vel  = nentry("gain", 0.8, 0, 1, 0.001);
gate = button("gate");

// Pitch wheel in semitones: the original maps it to +-2 ((wheel - 8192) / 8192 * 2).
bend = hslider("bend[midi:pitchwheel][hidden:1]", 0, -2, 2, 0.001);

// Glide start (Engine::polyNoteOn: the previous note when glide is on). A
// host that knows the last note writes it here before the gate; -1 lets the
// voice glide from its own previous pitch.
glideFrom = nentry("glidefrom[hidden:1]", -1, -1, 127, 1);

gateOn = gate > 0;
trig = gateOn & (gateOn' == 0);   // note-on, or a mono retrigger
relE = (gateOn == 0) & (gateOn' > 0);   // note-off

//==============================================================================
// Constants and helpers

SR = ma.SR;
PI = ma.PI;
LN2 = 0.6931471805599453;
log2(x) = log(x) / LN2;
frac(x) = x - floor(x);
clip(lo, hi, x) = max(lo, min(hi, x));

// Chunk-invariant smoothers (Engine.cpp POS_TAU, CUT_TAU), per sample.
POS_TAU = 128.0 / (48000.0 * 0.4307829160924542);
CUT_TAU = 128.0 / (48000.0 * LN2);
kPos = 1 - exp(-1 / (POS_TAU * SR));
kCut = 1 - exp(-1 / (CUT_TAU * SR));
slewK = 1 - exp(-1 / (0.0003 * SR));   // AMP_SLEW_SEC

// flushState (Engine.cpp), its flushDenormal part (DriveOs.h): a state below
// 1e-24 (-480 dB) is 0; the original also zeroes a non-finite state. It
// flushes the DC blocker and the amp slew at the end of each block; without
// it, once the voice is released, both decay into the subnormals and the DC
// blocker stays at the smallest one, +-1.4e-45 in -single (its pole rounds it
// back to itself), on every sample from then on. The port flushes at every
// sample: the same values above 1e-24.
flushState(x) = select2(abs(x) < 1e-24, x, 0);
velK = 1 - exp(-1 / (0.004 * SR));     // VEL_SLEW_SEC
onStep = 1 / max(1, 0.003 * SR);        // 3 ms SUB_ON / NOISE_ON ramp

//==============================================================================
// Computing only what is heard. faust-rs computes both branches of a select2,
// so a value that is costly but needed only under a control-rate condition
// goes through `(cond, inputs) : ondemand(f)`: f runs while cond holds, and
// its last output is held otherwise. A body builds anew, in its own clock
// domain, every stateful definition it names, also through a lambda parameter
// bound outside it: the signals a body reads come in as its block inputs.
// Inside a body, its own parameters are plain values, which nested bodies can
// read. A body that is not running freezes its state.

// The n outputs of f: of the slow inputs while cond is false (computed once
// per block), of the fast inputs, on demand, while it is true.
dyn(n, cond, f, slow, fast) = (slow : f), ((cond, fast) : ondemand(f))
                            : ro.interleave(n, 2) : par(i, n, select2(cond));

// 4-point cubic Hermite (Catmull-Rom), Engine.cpp rdH.
herm(ym1, y0, y1, y2, f) = ((c3 * f + c2) * f + c1) * f + y0
with {
    c1 = 0.5 * (y1 - ym1);
    c2 = ym1 - 2.5 * y0 + 2 * y1 - 0.5 * y2;
    c3 = 0.5 * (y2 - ym1) + 1.5 * (y0 - y1);
};

//==============================================================================
// Random numbers. Each voice runs its own LCG; its increment depends on the
// key and velocity so that voices started on the same sample (a chord) do not
// draw the same numbers. `noteRand(k)` are draws latched at the note-on (Voice::
// noteOn: RANDOM source, unison start phases), `rndRun(k)` running draws (S&H).

lcgInc = 12345 + 2 * int(key) * 40503 + 2 * int(vel * 127) * 9973;
lcg = (*(1103515245) : +(lcgInc)) ~ _;
// Integer hash (lowbias32: xor-shift / multiply, logical shifts by masking).
// It must not be linear in k: draws in arithmetic progression would make the
// unison voices start on phases that realign periodically.
hash32(x) = h2 xor ((h2 >> 16) & 65535)
with {
    h1 = (x xor ((x >> 16) & 65535)) * 2146121005;
    h2 = (h1 xor ((h1 >> 15) & 131071)) * (-2073254261);
};
mixr(s, k) = hash32(s xor hash32(k * 7919 + 1));
rbits(s) = float((s >> 7) & 16777215) / 16777216.0;
noteSeed = ba.sAndH(trig, lcg);
noteRand(k) = rbits(mixr(noteSeed, k));
rndRun(k) = rbits(mixr(lcg, k + 64));

// Samples since the note-on (Lfo::elapsed, used by the LFO rise).
elapsed = (\(e).(select2(trig, min(e + 1, 1e9), 0))) ~ _;

//==============================================================================
// Glide (Engine::renderVoice): pitch moves toward the note with a one-pole of
// time constant glide * 0.3 s. Legato (a key change without a new gate, from
// a mono host) glides too.

glideOn = P_master_glide > 0.001;
glideK = 1 - exp(-1 / (P_master_glide * 0.3 * SR + 1));
pitch = step ~ _
with {
    step(p) = select2(glideOn, key, pn + (key - pn) * glideK)
    with {
        start = select2(glideFrom >= 0, select2(p > 0, key, p), glideFrom);
        pn = select2(trig, p, start);
    };
};

//==============================================================================
// Modulation matrix (Engine::evalRoutes, routeSource; Params.h polarize,
// routeCurve, auxScale). Routes read their sources, which include the LFOs and
// the mod envelopes, while LFO rates and envelope times are destinations: the
// voice state that feeds the sources therefore lives in one recursion (see
// modLoop), and every route is evaluated per sample.

mSrc(r) = int(P_mat_src(r));
mDst(r) = int(P_mat_dst(r));
mAmt(r) = P_mat_amt(r);
mPol(r) = int(P_mat_pol(r));
mAux(r) = int(P_mat_aux(r));
mCrv(r) = P_mat_crv(r);
mValid(r) = (mSrc(r) > 0) & (mSrc(r) < 16) & (mDst(r) > 0);

// A route to destination d exists; a valid route reads source s (control rate).
routed(d) = sum(r, 16, mValid(r + 1) & (mDst(r + 1) == d)) > 0;
srcUsed(s) = sum(r, 16, mValid(r + 1) & ((mSrc(r + 1) == s) | (mAux(r + 1) == s))) > 0;

isBip(s) = (s == 1) | (s == 2) | (s == 5) | (s == 6) | (s == 7);
routeBip(s, pol) = select2(pol == 1, select2(pol == 2, isBip(s), 1), 0);
polarize(x, s, pol) = select2(bi == isBip(s), select2(bi, (x + 1) * 0.5, x * 2 - 1), x)
with { bi = routeBip(s, pol); };
routeCurve(x, c, bi) = select2(abs(c) < 0.001, (abs(c) >= 0.001, x) : ondemand(curved), x)
with {
    k = clip(-1, 1, c) * 6;
    curved(v) = select2(bi & (v < 0), y, 0 - y)
    with {
        f = min(1, select2(bi, max(0, v), abs(v)));
        y = (exp(k * f) - 1) / (exp(k) - 1);
    };
};
auxScale(x, a) = select2(isBip(a), x, (x + 1) * 0.5);

// Destination indices (Params.h MOD_DESTS).
D_PITCH = 4; D_AMP = 5; D_PAN = 6;
dPos(o) = 1 + o; dLvl(o) = 7 + o;
dDet(o) = 11 + 3 * o; dSpr(o) = 12 + 3 * o; dOPan(o) = 13 + 3 * o;
dBlend(o) = 26 + o; dWarp(o) = 28 + o;
dCut(f) = ba.take(f + 1, (3, 9));
dRes(f) = ba.take(f + 1, (17, 10));
dDrv(f) = ba.take(f + 1, (18, 21));
dEnv(f) = ba.take(f + 1, (19, 22));
dKey(f) = ba.take(f + 1, (20, 23));
D_SUB = 24; D_NOISE = 25;
dLfoRate(l) = 29 + l;                         // l = 1..4
dEnvTime(k, j) = 34 + (k - 1) * 3 + j;        // k = 1..3, j = 0 attack, 1 decay, 2 release
NVOICEDST = 29;                               // destinations 1..29 leave the recursion

//==============================================================================
// LFOs (Lfo::valueOff, Lfo::advance, LfoShape.h lfoShapeValue).

lfoDiv(i) = ba.selectn(11, clip(0, 10, i), 0.25, 0.5, 1.0, 2.0 / 3.0, 1.5, 2.0, 4.0 / 3.0, 3.0, 4.0, 6.0, 8.0);
lfoHz(l) = select2(P_lfo_sync(l) > 0, P_lfo_rate(l), P_seq_bpm / 60 * lfoDiv(int(P_lfo_syncrate(l))));
lfoOneShot(l) = P_lfo_oneshot(l) > 0.5;
lfoReset(l) = trig & ((P_lfo_retrig(l) > 0) | lfoOneShot(l));
lfoRise(l) = select2(r <= 0, min(1, elapsed / (r * SR)), 1) with { r = P_lfo_rise(l); };

// The drawn shape: up to 16 points (x, y, c), sorted by x.
lfoCustom(l, ph) = select2(n < 1, val, 0)
with {
    n = int(P_lfo_pn(l));
    X(k) = P_lfo_p_x(l, k + 1);
    Xi(i) = ba.selectn(16, i, par(k, 16, X(k)));
    Yi(i) = ba.selectn(16, i, par(k, 16, P_lfo_p_y(l, k + 1)));
    Ci(i) = ba.selectn(16, i, par(k, 16, P_lfo_p_c(l, k + 1)));
    cnt = sum(k, 16, (k < n) & (X(k) <= ph));
    before = cnt < 1;
    i = select2(before, cnt - 1, n - 1);
    x0 = select2(before, Xi(i), Xi(i) - 1);
    ya = Yi(i);
    c = Ci(i);
    wraps = i == (n - 1);
    j = select2(wraps, i + 1, 0);
    x1 = select2(wraps & (ph >= Xi(i)), Xi(j), Xi(j) + 1);
    yb = Yi(j);
    span = x1 - x0;
    f0 = (ph - x0) / select2(span > 1e-9, 1, span);
    kc = clip(-1, 1, c) * 6;
    f = select2(abs(c) >= 0.001, f0, (exp(kc * f0) - 1) / (exp(kc) - 1));
    val = select2(c > 1.5, select2(span > 1e-9, 2 * yb - 1, 2 * (ya + (yb - ya) * f) - 1), 2 * ya - 1);
};

lfoShape(l, p, hold) = ba.selectn(6, sh, sine, 1 - 4 * abs(p - 0.5), 1 - 2 * p, select2(p < 0.5, -1, 1), hold, custom)
with {
    sh = clip(0, 5, int(P_lfo_shape(l)));
    sine = (sh == 0, p) : ondemand(\(x).(sin(2 * PI * x)));
    custom = (sh == 5, p) : ondemand(lfoCustom(l));
};
// LFO sources: lfo 1, 2, 3, 4 are sources 1, 2, 6, 7.
lfoUsed(l) = srcUsed(ba.take(l, (1, 2, 6, 7)));

//==============================================================================
// Envelopes (Env::set, Env::setModel, Env::process, Env::processCurve).
// States: 0 idle, 1 attack, 2 decay, 3 sustain, 4 release, 6 hold (CURVE).

envCurveExp(c) = select2(c == 0.5, pow(2, abs(c - 0.5) * 100 / 12), 1);
envRise(x, c, p) = select2(p == 1, select2(c <= 0.5, 1 - y, y), x)
with { y = pow(select2(c <= 0.5, 1 - x, x), p); };
envFall(x, c, p) = select2(p == 1, select2(c >= 0.5, 1 - y, y), 1 - x)
with { y = pow(select2(c >= 0.5, x, 1 - x), p); };

ENV_LO = (0.00100000005, 0.00499999989, 0.00499999989);
ENV_HI = (8, 10, 12);

// Segment j of envelope k at time v (s, before its range): the CLASSIC one-pole
// coefficient and the CURVE increment per sample.
segOf(k, j, v) = 1 - exp(-1 / (ba.take(j + 1, (max(0.0008, t), max(0.002, t / 4.5), max(0.002, t / 4.5))) * SR)),
                 1 / max(1, t * SR)
with { t = clip(ba.take(j + 1, ENV_LO), ba.take(j + 1, ENV_HI), v); };
// The same, the time moved by m, the route sum of its destination (envelope
// times are Log destinations): (ca, ia, cd, id, cr, ir) over the three segments.
envCoefs(k, ms) = par(j, 3, seg(j))
with {
    seg(j) = dyn(2, routed(dEnvTime(k, j)), \(m).(segOf(k, j, p * pow(2, 5 * m))), 0, ms(dEnvTime(k, j)))
    with { p = ba.take(j + 1, (P_env_a(k), P_env_d(k), P_env_r(k))); };
};

// One envelope sample: the note events (note-on tr, note-off rl), then
// process(), from the state (st0, lv, x0, fr0).
envStep(k, tr, rl, ca, ia, cd, id, cr, ir, st0, lv, x0, fr0) = stN, lvN, xN, fr
with {
    relOk = rl & (st0 != 0);
    ev = tr | relOk;
    st = select2(tr, select2(relOk, st0, 4), 1);
    x = select2(ev, x0, 0);
    fr = select2(ev, fr0, lv);
    s = P_env_s(k);

    // CLASSIC
    c1 = lv + (1.45 - lv) * ca;
    c2 = lv + (s - lv) * cd;
    c4 = lv - lv * cr;
    cSt = ba.selectn(7, st, 0, select2(c1 >= 1, 1, 2), select2(c2 - s < 0.0005, 2, 3), 3,
                     select2(c4 < 0.0001, 4, 0), 5, 6);
    cLv = ba.selectn(7, st, lv, min(1, c1), c2, s, select2(c4 < 0.0001, c4, 0), lv, lv);

    // CURVE, computed for a CURVE envelope only.
    curve = P_env_model(k) > 0.5;
    kOut = (curve, st, lv, x, fr, ia, id, ir) : ondemand(envCurve(k));
    stN = select2(curve, cSt, kOut : (_, !, !));
    lvN = select2(curve, cLv, kOut : (!, _, !));
    xN = select2(curve, x, kOut : (!, !, _));
};

// CURVE: each segment's shape is computed in its own state only.
envCurve(k, st, lv, x, fr, ia, id, ir) = kSt, kLv, kX
with {
    s = P_env_s(k);
    hold = P_env_h(k);
    ih = 1 / max(1, hold * SR);
    ac = P_env_ac(k);
    dc = P_env_dc(k);
    rc = P_env_rc(k);
    xa = x + ia;
    xh = x + ih;
    xd = x + id;
    xr = x + ir;
    atk = (st == 1, xa) : ondemand(\(v).(fr + (1 - fr) * envRise(v, ac, envCurveExp(ac))));
    dec = (st == 2, xd) : ondemand(\(v).(s + (1 - s) * envFall(v, dc, envCurveExp(dc))));
    rel = (st == 4, xr) : ondemand(\(v).(fr * envFall(v, rc, envCurveExp(rc))));
    kSt = ba.selectn(7, st, 0, select2(xa >= 1, 1, select2(hold > 0, 2, 6)), select2(xd >= 1, 2, 3), 3,
                     select2(xr >= 1, 4, 0), 5, select2(xh >= 1, 6, 2));
    kLv = ba.selectn(7, st, lv, select2(xa >= 1, atk, 1), select2(xd >= 1, dec, s), s,
                     select2(xr >= 1, rel, 0), lv, 1);
    kX = ba.selectn(7, st, x, select2(xa >= 1, xa, 0), xd, x, xr, x, select2(xh >= 1, xh, 0));
};

// Mod env 1 (filter env, source 3) and mod env 2 (source 8) run only when read.
filtEnvUsed = sum(f, 2, (P_flt_on(f) > 0.5) & ((P_flt_env(f) != 0) | routed(dEnv(f)))) > 0;
env2Used = srcUsed(3) | filtEnvUsed;
env3Used = srcUsed(8);

//==============================================================================
// The recursion of the voice state that the mod sources read (Engine::
// renderVoice up to evalRoutes, Lfo::advance, Env::processBlock):
//   LFO phases and S&H holds (4 + 4), the amp envelope (state, level, x,
//   from) and its declick slew, mod env and mod env 2 (4 + 4).
// The sources read the state before this sample advances it, as the original
// reads them at the start of a block. Outputs: the 21 next states, then
// `fresh` (a note-on on a silent voice: Voice::noteOn rather than a mono
// retrigger), the mod env level for the filter env, and the route sums of
// destinations 1..29.
//
// The body is a chain of stages joined by wires (sources -> route values ->
// amounts -> destination sums -> next state), and each stage reads the one
// before through its parameters: a definition referenced in several places is
// otherwise expanded at each of them, which made the compilers build the
// matrix thousands of times over.

NSTATE = 21;
NDST = 42;                                    // destinations 1..42 are evaluated per voice
NLOOP = NSTATE + 2 + NVOICEDST;

modLoop = body ~ si.bus(NSTATE)
with {
    body(p1, p2, p3, p4, h1, h2, h3, h4, a1s, a1l, a1x, a1f, aSm, e2s, e2l, e2x, e2f, e3s, e3l, e3x, e3f) =
        sources : routeValues : routeAmounts : destSums : next
    with {
        fresh0 = trig & (a1s == 0) & (aSm <= 0.0001);

        // LFOs: reset at the note-on (retrig or one-shot), read, advance.
        PH(l) = ba.take(l, (p1, p2, p3, p4));
        HO(l) = ba.take(l, (h1, h2, h3, h4));
        phC(l) = select2(lfoReset(l), PH(l), 0);
        hC(l) = select2(lfoReset(l), HO(l), rndRun(l) * 2 - 1);
        lfo(l) = select2(lfoUsed(l), 0, (lfoUsed(l), frac(phC(l) + P_lfo_phase(l)), hC(l)) : ondemand(lfoShape(l)))
               * lfoRise(l);

        // Sources (Params.h MOD_SOURCES).
        sources = 0, lfo(1), lfo(2), e2l, vel, (key - 60) / 24, lfo(3), lfo(4), e3l,
                  P_macro(1), P_macro(2), P_macro(3), P_macro(4), P_perf_modwheel, P_perf_aftertouch, noteRand(0);

        // Route values before their amounts: polarity, curve, aux scaling, for
        // the valid routes only.
        routeValues = si.bus(16) <: par(r, 16, va(r + 1))
        with {
            va(r) = (mValid(r), si.bus(16)) : ondemand(value(r)) : \(v).(select2(mValid(r), 0, v));
            value(r) = si.bus(16) <: ba.selectn(16, mSrc(r)), ba.selectn(16, mAux(r)) : \(x, a).(sv(x) * ax(a))
            with {
                sv(x) = routeCurve(polarize(x, mSrc(r), mPol(r)), mCrv(r), routeBip(mSrc(r), mPol(r)));
                ax(a) = select2((mAux(r) > 0) & (mAux(r) < 16), 1, auxScale(a, mAux(r)));
            };
        };

        // Amounts: "MOD n AMT" routes move route n's amount over its whole range.
        routeAmounts = si.bus(16) <: si.bus(16), par(t, 16, amtEff(t + 1)) : ro.interleave(16, 2) : par(r, 16, xr(r + 1))
        with {
            amtRouted(t) = sum(s, 16, mValid(s + 1) & (mDst(s + 1) == 48 + t)) > 0;
            amtMod(t) = par(s, 16, \(v).((mDst(s + 1) == 48 + t) * v * mAmt(s + 1))) :> _;
            amtEff(t) = (amtRouted(t), si.bus(16)) : ondemand(amtMod(t))
                      : \(am).(select2(amtRouted(t), mAmt(t), clip(-1, 1, mAmt(t) + 2 * am)));
            xr(r, v, ae) = select2(mDst(r) < 49, 0, v * ae);
        };

        // The routes summed into each routed destination 1..NDST (an invalid
        // route is 0; an unrouted destination is never read).
        destSums = si.bus(16) <: par(d, NDST, dsum(d + 1))
        with { dsum(d) = (routed(d), si.bus(16)) : ondemand(par(r, 16, *(mDst(r + 1) == d)) :> _); };

        next(m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19, m20, m21,
             m22, m23, m24, m25, m26, m27, m28, m29, m30, m31, m32, m33, m34, m35, m36, m37, m38, m39, m40, m41, m42) =
            par(l, 4, phN(l + 1)), par(l, 4, hN(l + 1)),
            amp, aSmN, env2, env3,
            fresh0, e2l, par(d, NVOICEDST, ms(d + 1))
        with {
            ms(d) = ba.take(d, (m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15, m16, m17, m18, m19,
                                m20, m21, m22, m23, m24, m25, m26, m27, m28, m29, m30, m31, m32, m33, m34, m35, m36,
                                m37, m38, m39, m40, m41, m42));
            rateMul(l) = select2(routed(dLfoRate(l)), 1, (routed(dLfoRate(l)), ms(dLfoRate(l))) : ondemand(\(m).(pow(2, 5 * m))));
            adv(l) = phC(l) + lfoHz(l) * rateMul(l) / SR;
            phN(l) = select2(lfoOneShot(l), select2(adv(l) >= 1, adv(l), frac(adv(l))), min(1 - 1e-9, adv(l)));
            hN(l) = select2((adv(l) >= 1) & (lfoOneShot(l) == 0), hC(l), rndRun(l + 4) * 2 - 1);

            // Envelopes: amp (env1, with its declick slew), mod env, mod env 2.
            amp = (trig, relE, envCoefs(1, ms), a1s, a1l, a1x, a1f) : envStep(1);
            aSmN = flushState(aSm + ((amp : (!, _, !, !)) - aSm) * slewK);
            env2 = (env2Used, trig, relE, envCoefs(2, ms), e2s, e2l, e2x, e2f) : ondemand(envStep(2));
            env3 = (env3Used, trig, relE, envCoefs(3, ms), e3s, e3l, e3x, e3f) : ondemand(envStep(3));
        };
    };
};

//==============================================================================
// The rest of the voice reads the loop through the parameters of voiceBody,
// so that the recursion is built once.

voice = modLoop : voiceBody;

voiceBody(L0, L1, L2, L3, L4, L5, L6, L7, L8, L9, L10, L11, L12, L13, L14, L15, L16, L17, L18, L19, L20,
          L21, L22, L23, L24, L25, L26, L27, L28, L29, L30, L31, L32, L33, L34, L35, L36, L37, L38, L39, L40,
          L41, L42, L43, L44, L45, L46, L47, L48, L49, L50, L51) =
    (oscLR(0), (subOut + noiseOut <: _, _), oscLR(1))
    : (ro.interleave(2, 2) : +, +), _, _
    : filterSection
    : (dcBlock : *(ampGain)), (dcBlock : *(ampGain)), active
with {

loopOut(i) = ba.take(i + 1, (L0, L1, L2, L3, L4, L5, L6, L7, L8, L9, L10, L11, L12, L13, L14, L15, L16, L17,
                             L18, L19, L20, L21, L22, L23, L24, L25, L26, L27, L28, L29, L30, L31, L32, L33, L34,
                             L35, L36, L37, L38, L39, L40, L41, L42, L43, L44, L45, L46, L47, L48, L49, L50, L51));
ampState = loopOut(8);
ampSm = loopOut(12);
fresh = loopOut(NSTATE) > 0.5;
modEnvLevel = loopOut(NSTATE + 1);
M(d) = loopOut(NSTATE + 1 + d);

// One-pole toward t, snapped to t at a fresh note.
smoothSnap(k, t) = (\(p).(select2(fresh, p + (t - p) * k, t))) ~ _;
// Linear ramp toward t by at most `step` per sample, snapped at a fresh note.
rampSnap(step, t) = (\(g).(select2(fresh, g + clip(0 - step, step, t - g), t))) ~ _;

// Modulated values of the destinations (renderVoice pm_ snapshot): a Lin
// destination moves over its range, a Log one by up to 2^5.
lin(d, p, span) = select2(routed(d), p, p + M(d) * span);
mPitch = select2(routed(D_PITCH), 0, M(D_PITCH));
mAmp = select2(routed(D_AMP), 0, M(D_AMP));
mPan = select2(routed(D_PAN), 0, M(D_PAN));

// Samples since the last fresh note-on (filter state reset).
sinceFresh = (\(c).(select2(fresh, min(c + 1, 1e9), 0))) ~ _;

//==============================================================================
// Wavetable oscillators (Engine::setupOsc, renderOsc, renderOscWarp, renderMod).
// tables.lib: table t, frame f, mip m holds MIP_SIZE(m) samples from
// (t * FRAMES + f) * FRAME_STRIDE + MIP_OFF(m); mip m carries harmonics
// 1..(1024 >> m).

rdMip(t, f, m, q) = herm(y(-1), y(0), y(1), y(2), fr)
with {
    n = rdtable(mipSize, int(m));
    base = (t * FRAMES + f) * FRAME_STRIDE + rdtable(mipOff, int(m));
    p = q * n;
    i = int(p);
    fr = p - i;
    y(k) = rdtable(wt, base + ((i + k) & (n - 1)));
};

WARP_SYNC = 1; WARP_SYNCWIN = 2; WARP_BEND = 3; WARP_ASYM = 4; WARP_PWM = 5;
WARP_MIRROR = 6; WARP_QUANT = 7; WARP_FM = 8; WARP_AM = 9; WARP_RM = 10;

oscOn(o) = (P_osc_on(o) > 0.5) & (int(P_osc_table(o)) < NTABLES);   // user tables are not ported
oscTab(o) = int(P_osc_table(o));
uni(o) = clip(1, 16, int(P_osc_unison(o)));

// Pitch moves per sample only with glide or a pitch route; otherwise every
// value that follows it is computed once per block.
pitchDyn = glideOn | routed(D_PITCH);
semis(o) = P_osc_oct(o) * 12 + P_osc_semi(o) + P_osc_fine(o) / 100;
freqOf(o, p, mp) = 440 * pow(2, (p + bend + semis(o) + mp * 12 - 69) / 12);
freq(o) = dyn(1, pitchDyn, freqOf(o), (key, 0), (pitch, mPitch));
cps(o) = freq(o) / SR;
cpsS(o) = freqOf(o, key, 0) / SR;
freqOk(o) = (freq(o) > 0) & (freq(o) <= SR * 0.45);
level(o) = l * l with { l = clip(0, 1.2, lin(dLvl(o), P_osc_level(o), 1)); };
det(o) = clip(0, 1, lin(dDet(o), P_osc_detune(o), 1));
detS(o) = clip(0, 1, P_osc_detune(o));
spr(o) = lin(dSpr(o), P_osc_spread(o), 1);
blendU(o) = clip(0, 1, lin(dBlend(o), P_osc_blend(o), 1));
basePan(o) = clip(-1, 1, lin(dOPan(o), P_osc_pan(o), 2) + mPan);
warpAmt(o) = clip(0, 1, lin(dWarp(o), P_osc_warpamt(o), 1));
warpS(o) = clip(0, 1, P_osc_warpamt(o));

// Warp mode: FM/AM/RM take the other oscillator as modulator, off without it.
rawMode(o) = clip(0, 10, int(P_osc_warp(o)));
mode(o) = select2((rawMode(o) >= WARP_FM) & (oscOn(1 - o) == 0), rawMode(o), 0);

// The mode's parameter w, and wf, the fastest read speed relative to the
// oscillator (for the mip choice), from amount a at c cycles per sample.
warpW(o, a, c) = ba.selectn(11, mode(o), 0, wSync, wSync, wBend, wBend,
                            1 - 0.9 * a, 0.5 + 0.4 * a, pow(2, 1 + 7 * (1 - a)), a * a * 2, a, a)
with {
    wSync = min(pow(2, a * 4), max(1, 0.25 / c));
    wBend = pow(2, (a - 0.5) * 6);
};
warpWf(o, a, c) = min(16, ba.selectn(11, mode(o), 1, 1.5 * wSync, wSync, max(wBend, 1 / wBend), max(wBend, 1 / wBend),
                                     1 / (1 - 0.9 * a), 1 / (1 - (0.5 + 0.4 * a)), 1, 1 + 2 * PI * a * a * 2 * pow(2, fmSemis / 12),
                                     1 + min(1, a * 4), 1 + min(1, a * 4)))
with {
    wSync = min(pow(2, a * 4), max(1, 0.25 / c));
    wBend = pow(2, (a - 0.5) * 6);
    fmSemis = semis(1 - o) - semis(o);
};
wDyn(o) = (routed(dWarp(o)) | pitchDyn) & oscOn(o) & (mode(o) > 0);
oW(o) = dyn(1, wDyn(o), \(a, c).(warpW(o, a, c)), (warpS(o), cpsS(o)), (warpAmt(o), cps(o)));

// Mip choice: the band limit follows the fastest unison voice and warp.
mipInfo(c, d, wf) = mip, max(0, mip - 1), blend
with {
    mr = pow(2, abs(d) * 50 / 1200);
    mipF = log2(c * mr * wf * 1024 / 0.475);
    mip = select2(mipF > 0, 0, min(MIPS - 1, ceil(mipF)));
    over = mipF - (mip - 1);
    blend = select2((mipF > 0) & (over < 0.07), 0, 1 - over / 0.07);
};
mipF(o, c, d, a) = mipInfo(c, d, warpWf(o, a, c));
mipDynamic(o) = pitchDyn | routed(dDet(o)) | routed(dWarp(o));
oMipInfo(o) = dyn(3, mipDynamic(o) & oscOn(o), mipF(o), (cpsS(o), detS(o), warpS(o)), (cps(o), det(o), warpAmt(o)));
oMip(o) = oMipInfo(o) : (_, !, !);
oFine(o) = oMipInfo(o) : (!, _, !);
oBlend(o) = oMipInfo(o) : (!, !, _);

// The finer mip is read only near a mip switch. Whether it is needed is known
// at control rate unless pitch, detune or warp amount move per sample: the
// test then uses the unmodulated values, and the dynamic case reads both.
blendSlow(o) = mipF(o, cpsS(o), detS(o), warpS(o)) : (!, !, _);
fineOn(o) = select2(mipDynamic(o), blendSlow(o) >= 0.001, 1);

// Morph position, smoothed (POS_TAU) and snapped at a fresh note.
posSm(o) = smoothSnap(kPos, clip(0, 1, lin(dPos(o), P_osc_pos(o), 1)));
posF(o) = posSm(o) * (FRAMES - 1);
oF0(o) = int(posF(o));
oF1(o) = min(FRAMES - 1, oF0(o) + 1);
oFt(o) = posF(o) - oF0(o);

// What a table read of oscillator o needs: frames, frame weight, mips, mip blend.
oscIn(o) = oF0(o), oF1(o), oFt(o), oMip(o), oFine(o), oBlend(o);

// Engine.cpp readFrame: the frame pair f0, f1 (weight ft) at phase q (cycles),
// in mip mp, crossfaded toward mip fn by bl near a mip switch.
oscReadV(o, f0, f1, ft, mp, fn, bl, q) = select2(fineOn(o), sc, sc + bl * (sf - sc))
with {
    frame(m, x) = s0 + ft * (s1 - s0)
    with {
        s0 = rdMip(oscTab(o), f0, m, x);
        s1 = rdMip(oscTab(o), f1, m, x);
    };
    sc = frame(mp, q);
    // Not on demand: faust-rs 0.9.7 then loses some per-block values ("use of
    // undeclared variable fSlowOD...").
    sf = frame(fn, q);
};

// Modulator for FM/AM/RM: the other oscillator's undetuned centre voice, with
// its own phase from 0 at the note-on.
modOn(o) = oscOn(o) & (mode(o) >= WARP_FM);
modSig(o) = select2(modOn(o), 0, (modOn(o), fresh, cps(1 - o), oscIn(1 - o)) : ondemand(modBody(1 - o)));
modBody(ob, fr, c, f0, f1, ft, mp, fn, bl) = mph : oscReadV(ob, f0, f1, ft, mp, fn, bl)
with { mph = (\(p).(select2(fr, frac(p + c), 0))) ~ _; };

// Warped read at oscillator phase pn (cycles), increment inc (cycles/sample),
// mode parameter w, modulator mo, through the table read rd. Every mode warps
// the read phase or scales the result, so one table read serves them all,
// except SYNC, which crossfades two reads at the master wrap. The costly
// parts of a mode are computed in that mode only.
warpRead(o, inc, w, mo, rd, pn) = rd(qA) : \(r1).(select2(isSync, r1, r1 + syncFix(r1)) * post)
with {
    m = mode(o);
    isSync = m == WARP_SYNC;
    qA = ba.selectn(11, m, pn, frac(qs), frac(qs), bendAsym : (_, !), bendAsym : (!, _), pwmMir : (_, !), pwmMir : (!, _),
                    frac(qQ), frac(pn + w * mo), pn, pn);
    post = ba.selectn(11, m, 1, 1, winPost, 1, 1, 1, 1, 1, 1, 1 - 0.5 * w + 0.5 * w * mo, 1 - w + w * mo);
    winPost = (m == WARP_SYNCWIN, pn) : ondemand(\(p).(1.63 * (0.5 - 0.5 * cos(2 * PI * p))));

    // SYNC: a SYNC_FADE (4) sample crossfade centred on the master wrap.
    qs = pn * w;
    syncFix(r1) = (isSync, r1) : ondemand(\(r).((rd(frac(xq)) - r) * edge))
    with {
        h = min(0.25, 2 * inc);
        hiZ = pn > 1 - h;
        loZ = pn < h;
        xq = select2(hiZ, select2(loZ, qs, qs + w), qs - w);
        edge = select2(hiZ, select2(loZ, 0, 0.5 + 0.5 * cos(PI * (pn + h) / (2 * h))),
                       0.5 - 0.5 * cos(PI * (pn - 1 + h) / (2 * h)));
    };

    // BEND / ASYM
    bendAsym = ((m == WARP_BEND) | (m == WARP_ASYM), pn) : ondemand(\(p).(frac(qBend(p)), frac(p / (p + w * (1 - p)))));
    qBend(p) = select2(p < 0.5, 1 - qb, qb)
    with {
        xb = select2(p < 0.5, 2 - 2 * p, 2 * p);
        qb = 0.5 * xb / (xb + w * (1 - xb));
    };

    // PWM / MIRROR: C1 quadratic fillets of half-width hf around the corners.
    pwmMir = ((m == WARP_PWM) | (m == WARP_MIRROR), pn) : ondemand(\(p).(frac(qPwm(p)), frac(qMir(p))));
    hf = min(1.5 * inc, 0.5 * min(w, 1 - w));
    inv4hw = 1 / (4 * hf * w);
    qPwm(p) = select2(w >= 1 - 1e-9, select2(hf <= 1e-12, qPwm0, select2(p < w, 1, p / w)), p)
    with {
        qPwm0 = select2(p < hf,
                  select2(p <= w - hf,
                    select2(p < w + hf,
                      select2(p <= 1 - hf, (p - (1 - hf)) ^ 2 * inv4hw, 1),
                      1 - (w + hf - p) ^ 2 * inv4hw),
                    p / w),
                  (p + hf) ^ 2 * inv4hw);
    };
    s1 = 1 / w;
    s2 = -1 / (1 - w);
    inv4h = 0.25 / hf;
    qMir(p) = select2(hf <= 1e-12, qMir0, select2(p < w, (1 - p) / (1 - w), p / w))
    with {
        edgeZ = (p < hf) | (p > 1 - hf);
        tz = select2(p > 1 - hf, p + hf, p - (1 - hf));
        qz = 0 - hf * s2 + (s2 + (s1 - s2) * tz * inv4h) * tz;
        tw = p - (w - hf);
        qw = (w - hf) * s1 + (s1 + (s2 - s1) * tw * inv4h) * tw;
        qMir0 = select2(edgeZ, select2(p <= w - hf, select2(p < w + hf, (1 - p) * (0 - s2), qw), p * s1), qz);
    };

    // QUANTIZE
    qQ = floor(pn * w) / w;
};

// Unison (setupOsc): voice u of uni spreads over +-detune * 50 cents, pans
// around the base pan, and the outer voices fade with BLEND.
sprd(o, u) = select2(uni(o) > 1, 0, float(u) / (uni(o) - 1) * 2 - 1);
ratio(o, u) = dyn(1, routed(dDet(o)) & uOn(o, u), \(d).(pow(2, sprd(o, u) * d * 50 / 1200)), detS(o), det(o));
weight(o, u) = 1 - (1 - blendU(o)) * abs(sprd(o, u));
uAngleOf(o, u, s, b) = (clip(-1, 1, sprd(o, u) * s + b) + 1) * PI / 4;
panDyn(o) = routed(dSpr(o)) | routed(dOPan(o)) | routed(D_PAN);
panLR(o, u) = dyn(2, panDyn(o) & uOn(o, u), \(s, b).(uAngleOf(o, u, s, b) <: cos, sin),
                  (P_osc_spread(o), clip(-1, 1, P_osc_pan(o) + 0)), (spr(o), basePan(o)));
sumW2(o) = sum(u, 16, (u < uni(o)) * weight(o, u) ^ 2);
gain(o) = level(o) * 0.32 / sqrt(select2(sumW2(o) > 0, 1, sumW2(o)));

// Start phase: random, except for a single-voice FM/AM/RM carrier (phaseRand).
phaseRand(o) = (rawMode(o) >= WARP_FM) & (uni(o) <= 1) == 0;

// Voice u sounds: its oscillator is on and u is within the unison count. A
// voice is computed only while it sounds; the phase of a silent voice stands
// still.
uOn(o, u) = oscOn(o) & (u < uni(o));
uBody(o, u, fr, inc, seed, w, mo, f0, f1, ft, mp, fn, bl) = ph : warpRead(o, inc, w, mo, oscReadV(o, f0, f1, ft, mp, fn, bl))
with {
    r0 = select2(phaseRand(o), 0, rbits(mixr(seed, 1 + o * 16 + u)));
    ph = (\(p).(select2(fr, frac(p + inc), r0))) ~ _;
};
uSample(o, u) = select2(uOn(o, u), 0,
    (uOn(o, u), fresh, cps(o) * ratio(o, u), noteSeed, oW(o), modSig(o), oscIn(o)) : ondemand(uBody(o, u)));
// Voice u, panned (left, right).
uLR(o, u) = (uSample(o, u) * weight(o, u), panLR(o, u))
          : \(v, c, s).(select2(uOn(o, u), 0, v * c), select2(uOn(o, u), 0, v * s));

// Oscillator o: (left, right).
oscLR(o) = par(u, 16, uLR(o, u)) :> \(l, r).(select2(oscOn(o), 0, g * l), select2(oscOn(o), 0, g * r))
with { g = freqOk(o) * gain(o); };

//==============================================================================
// Sub oscillator: sine or band-limited square (x 0.7), with a 3 ms on ramp.

subOnG = rampSnap(onStep, P_sub_on > 0.5);
subRun = (P_sub_on > 0.5) | (subOnG > 0);
subLvl = l * l * 0.3 with { l = lin(D_SUB, P_sub_level, 1); };
subIncOf(p, mp) = 440 * pow(2, (p + bend + P_sub_oct * 12 + mp * 12 - 69) / 12) / SR;
subInc = dyn(1, pitchDyn, subIncOf, (key, 0), (pitch, mPitch));
subOk = (subInc > 0) & (subInc < 0.45);
subMipOf(c) = mip, max(0, mip - 1), blend
with {
    mipF = log2(c * 1024 / 0.475);
    mip = select2(mipF > 0, 0, min(MIPS - 1, ceil(mipF)));
    over = mipF - (mip - 1);
    blend = select2((mipF > 0) & (over < 0.07), 0, 1 - over / 0.07);
};
subMip = dyn(3, pitchDyn & subRun, subMipOf, subIncOf(key, 0), subInc);
// Band-limited square at phase x (cycles).
subSq(mip, fine, blend, x) = select2(blend >= 0.001, sc, sc + blend * (rd(fine) - sc))
with {
    rd(m) = herm(y(-1), y(0), y(1), y(2), fr)
    with {
        n = rdtable(mipSize, int(m));
        p = x * n;
        i = int(p);
        fr = p - i;
        y(k) = rdtable(subsq, rdtable(mipOff, int(m)) + ((i + k) & (n - 1)));
    };
    sc = rd(mip);
};
subBody(fr, inc, mip, fine, blend, lvl, on, ok) = ph : \(p).(select2(sq, sine(p), square(p)) * lvl * on * ok)
with {
    sq = P_sub_shape > 0.5;
    ph = (\(p).(select2(fr, frac(p + inc), 0))) ~ _;
    sine(p) = (sq == 0, p) : ondemand(\(x).(sin(2 * PI * x)));
    square(p) = (sq, p) : ondemand(\(x).(subSq(mip, fine, blend, x) * 0.7));
};
subOut = select2(subRun, 0, (subRun, fresh, subInc, subMip, subLvl, subOnG, subOk) : ondemand(subBody));

//==============================================================================
// Noise: white, or Kellet pink with sample-rate mapped poles (Engine::prepare).

noiseOnG = rampSnap(onStep, P_noise_on > 0.5);
noiseRun = (P_noise_on > 0.5) | (noiseOnG > 0);
noiseLvl = l * l * 0.35 with { l = lin(D_NOISE, P_noise_level, 1); };
white = rbits(lcg) * 2 - 1;
PINK_P = (0.99886, 0.99332, 0.969, 0.8665, 0.55, 0.7616);
PINK_G = (0.0555179, 0.0750759, 0.153852, 0.3104856, 0.5329522, 0.016898);
pinkP(i) = pow(ba.take(i + 1, PINK_P), 48000 / SR);
pinkG(i) = ba.take(i + 1, PINK_G) * select2(i == 5, (1 - pinkP(i)) / (1 - ba.take(i + 1, PINK_P)),
                                             (1 + pinkP(i)) / (1 + ba.take(i + 1, PINK_P)));
pink(wh) = (sum(i, 5, (+(wh * pinkG(i))) ~ *(pinkP(i))) + ((+(0 - wh * pinkG(5))) ~ *(0 - pinkP(5)))
           + wh' * 0.115926 + wh * 0.5362) * 0.11 * sqrt(min(4, SR / 48000));
noiseBody(wh, lvl, on) = select2(P_noise_type > 0.5, wh, pink(wh)) * lvl * on;
noiseOut = select2(noiseRun, 0, (noiseRun, white, noiseLvl, noiseOnG) : ondemand(noiseBody));

//==============================================================================
// Filters (Engine::setupFilter, runFilter, runFilterSection). A filter is
// computed only while it is on.

fOn(f) = P_flt_on(f) > 0.5;
fType(f) = clip(0, 6, int(P_flt_type(f)));
fRoute = clip(0, 2, int(P_filter_route));

// Cutoff: base * 2^(env * 4 * modenv + key * (note - 60) / 12 + route * 5),
// smoothed in log2(Hz) and snapped at a fresh note. The target moves per
// sample only under a filter env amount or a route.
tgtOf(f, e, mel, ka, c) = clip(20, SR * 0.45, P_flt_cutoff(f) * pow(2, e * 4 * mel + ka * (key - 60) / 12 + c * 5));
tgtDyn(f) = routed(dCut(f)) | routed(dEnv(f)) | (P_flt_env(f) != 0) | routed(dKey(f));
logTgt(f) = dyn(1, tgtDyn(f) & fOn(f), \(e, mel, ka, c).(log2(tgtOf(f, e, mel, ka, c))),
                (P_flt_env(f), 0, P_flt_key(f), 0), (envA, modEnvLevel, keyA, mCut))
with {
    envA = lin(dEnv(f), P_flt_env(f), 2);
    keyA = lin(dKey(f), P_flt_key(f), 1);
    mCut = select2(routed(dCut(f)), 0, M(dCut(f)));
};
// Per filter, shared by both channels: the cutoff and its TPT coefficient g.
fCoef(f) = (fOn(f), fresh, logTgt(f)) : ondemand(\(fr, lt).(cut(fr, lt) <: _, tan(PI * _ / SR)))
with { cut(fr, lt) = clip(20, SR * 0.45, pow(2, (\(p).(select2(fr, p + (lt - p) * kCut, lt))) ~ _)); };
fCut(f) = fCoef(f) : (_, !);
fG(f) = fCoef(f) : (!, _);
fRes(f) = clip(0, 0.999, lin(dRes(f), P_flt_res(f), 1));
fDrive(f) = clip(0, 1, lin(dDrv(f), P_flt_drive(f), 1));

// Cytomic TPT state-variable filter: outputs v1 (band) and v2 (low); state
// cleared at a fresh note (fr).
svf(fr, g, k, x) = (step ~ (_, _)) : (!, !, _, _)
with {
    a1 = 1 / (1 + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
    step(i1p, i2p) = 2 * v1 - i1, 2 * v2 - i2, v1, v2
    with {
        i1 = i1p * (1 - fr);
        i2 = i2p * (1 - fr);
        v3 = x - i2;
        v1 = a1 * i1 + a2 * v3;
        v2 = i2 + a2 * i1 + a3 * v3;
    };
};

// COMB: y = (1 - fb) x + fb y(n - sr / cut), cubic Hermite read; the delay
// line reads as empty for `since` (samples since a fresh note) samples.
comb(cut, res, since, x) = loop ~ _
with {
    L = clip(2, 8189, SR / cut);
    c = ceil(L);
    fr = c - L;
    ci = int(c);
    fb = 0.97 * res;
    loop(yd) = (1 - fb) * x + fb * herm(t(ci), t(ci - 1), t(ci - 2), t(ci - 3), fr)
    // ci - 3 is -1 at L = 2 only, where the Hermite weight of that tap is 0.
    with { t(dd) = (yd @ max(0, dd)) * ((dd + 1) <= since); };
};

// VOWEL: three band-pass formants morphing A-E-I-O-U with the cutoff.
vowelTab = waveform{730, 1090, 2440, 530, 1840, 2480, 390, 1990, 2550, 570, 840, 2410, 440, 1020, 2240};
vowel(fr, cut, res, x) = 0.8 * (0.04 * x + sum(j, 3, ba.take(j + 1, (1, 0.55, 0.32)) * k * bp(j)))
with {
    norm = clip(0, 0.999, log(cut / 20) / log(1000));
    pos = norm * 4;
    vi = min(3, int(pos));
    fp = pos - vi;
    V(i, j) = rdtable(vowelTab, i * 3 + j);
    F(j) = clip(20, SR * 0.45, V(vi, j) + (V(vi + 1, j) - V(vi, j)) * fp);
    k = 1 / (2 + 22 * res);
    bp(j) = svf(fr, tan(PI * F(j) / SR), k, x) : (_, !);
};

// Drive (DriveOs.h DriveOs2): 2x polyphase allpass oversampler around an
// ADAA tanh, faded in over 4 ms; at drive 0 the stage is bypassed.
DOS = (0.058131122888383423, 0.21191463147606193, 0.4170395803350932, 0.63844438482644794, 0.87095859811277021);
dc(i) = ba.take(i + 1, DOS);
ap(a, x) = (\(y1).(a * (x - y1) + x')) ~ _;
lcosh(z) = abs(z) + log(1 + exp(-2 * abs(z))) - LN2;
driveOs(fr, dr, m, satOn, engage, x) = select2(w >= 1, x + w * (y - x), y)
with {
    wStep = 1 / (0.004 * SR);
    w = (\(wp).(select2(fr, wp + clip(0 - wStep, wStep, engage - wp), 0))) ~ _;
    a0 = clip(-16, 16, x : ap(dc(0)) : ap(dc(2)) : ap(dc(4)));
    a1 = clip(-16, 16, x : ap(dc(1)) : ap(dc(3)));
    xp = a1';
    dg = 1 + dr * 7;
    dcomp = pow(dg, -0.55);
    kF = dcomp / dg;
    tiny = 1e-5 / dg;
    L0 = lcosh(dg * a0);
    L1 = lcosh(dg * a1);
    sat0 = select2(abs(a0 - xp) <= tiny, kF * (L0 - L1') / (a0 - xp), dcomp * ma.tanh(dg * 0.5 * (a0 + xp)));
    sat1 = select2(abs(a1 - a0) <= tiny, kF * (L1 - L0) / (a1 - a0), dcomp * ma.tanh(dg * 0.5 * (a1 + a0)));
    o0 = select2(satOn, a0, a0 + m * (sat0 - a0));
    o1 = select2(satOn, a1, a1 + m * (sat1 - a1));
    da = o0 : ap(dc(0)) : ap(dc(2)) : ap(dc(4));
    db = o1 : ap(dc(1)) : ap(dc(3));
    y = 0.5 * (da + db');
};
driveMix(f) = smoothSnapFrom0(clip(0, 1, fDrive(f) / 0.1))
with { smoothSnapFrom0(t) = (\(p).(select2(fresh, p + (t - p) * kCut, 0))) ~ _; };
satOnF(f) = (driveMix(f) > 0.000001) | (fDrive(f) > 0);
driveSlow(f) = (P_flt_drive(f) > 0) | routed(dDrv(f));
// Parallel filters keep the same phase: both run the oversampler if one drives.
parBoth = (fRoute == 1) & fOn(0) & fOn(1);
forceOs = parBoth & (satOnF(0) | satOnF(1));

// One filter, one channel (a 1-in 1-out block). Types: LP 12, LP 24, BP 12,
// HP 12, NOTCH, COMB, VOWEL; the second stage of LP 24, the comb, the vowel
// and the drive are computed when used only. Its output is held while it is
// off, where filterSection does not read it.
filt(f) = \(x).((fOn(f), fresh, fCut(f), fG(f), fRes(f), fDrive(f), driveMix(f), satOnF(f), satOnF(f) | forceOs,
                 sinceFresh, x) : ondemand(filtBody(f)));
filtBody(f, fr, cut, g, res, dr, dmix, satOn, engage, since, x) =
    x : drv : \(xd).(svf(fr, g, k1, xd) : \(v1, v2).(ba.selectn(7, t,
        v2, lp24(v2), k1 * v1, xd - k1 * v1 - v2, xd - k1 * v1, combed(xd), vowelled(xd))))
with {
    t = fType(f);
    resT = res + 0.0035 * res ^ 4;
    k1 = select2(t == 1, 2 - 1.93 * res, max(0.002, 0.5 * (2 - 1.93 * resT) ^ 2));
    driveOn = driveSlow(f) | (parBoth & (driveSlow(0) | driveSlow(1)));
    drv(y) = select2(driveOn, y, (driveOn, y) : ondemand(driveOs(fr, dr, dmix, satOn, engage)));
    lp24(v) = (t == 1, v) : ondemand(\(y).(svf(fr, g, 2, y) : (!, _)));
    combed(v) = (t == 5, v) : ondemand(comb(cut, res, since));
    vowelled(v) = (t == 6, v) : ondemand(vowel(fr, cut, res));
};

// Routing: SERIAL f1 -> f2, PARALLEL f1 + f2, SPLIT osc A (+ sub, noise) -> f1
// and osc B -> f2. An off filter is a wire (or drops out of a parallel sum).
filterSection(aL, aR, bL, bR) = chan(aL, bL), chan(aR, bR)
with {
    chan(a, b) = select2(fRoute == 2, a + b, a) : filt(0)
               : \(f1).(f2in(a, b, f1) : filt(1) : \(f2).(out(a, b, f1, f2)));
    f2in(a, b, f1) = select2(fRoute == 2, select2((fRoute == 0) & fOn(0), a + b, f1), b);
    out(a, b, f1, f2) = ba.selectn(3, fRoute,
        select2(fOn(1), select2(fOn(0), a + b, f1), f2),
        select2(fOn(0) | fOn(1), a + b, select2(fOn(0), 0, f1) + select2(fOn(1), 0, f2)),
        select2(fOn(0), a, f1) + select2(fOn(1), b, f2));
};

//==============================================================================
// Voice output (renderVoice): DC blocker, then amp env (slewed) x velocity
// gain (slewed) x AMP route factor.

dcR = pow(0.9998, 48000 / SR);
dcBlock(x) = (\(yp).(x - x' * (1 - fresh) + dcR * flushState(yp) * (1 - fresh))) ~ _;
velSm = smoothSnap(velK, 0.25 + 0.75 * vel * vel);
ampGain = ampSm * velSm * clip(0, 2, 1 + mAmp);

// Third output: 1 while the voice sounds (Voice::active), so that a
// polyphonic host does not free a voice whose output is momentarily silent;
// `effect` discards it.
active = (ampState != 0) | (ampSm > 0.0001);

};   // voiceBody

process = voice;

//==============================================================================
// Output stage, once on the sum of the voices (dsp/fablefx.lib).

effect = library("fablefx.lib").effect;

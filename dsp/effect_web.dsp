// The FX chain as the web page runs it: effectHost (see dsp/effect.dsp) with
// the per-sample math of fastmath.lib, which spares the calls into JavaScript
// that WebAssembly makes for every C math function (FASTMATH in fablefx.lib).
import("stdfaust.lib");
process = library("fablefx.lib")[FASTMATH = 1;].effectHost;

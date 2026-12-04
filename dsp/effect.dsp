// The FX chain alone, as the hosts run it (3 inputs: L, R, voice activity;
// 3 outputs: L, R, and the activity gate's ready flag, see effectHost).
import("stdfaust.lib");
process = library("fablefx.lib").effectHost;

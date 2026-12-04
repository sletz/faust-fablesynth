// Renders one note of the original engine (reference/fablesynth/dsp, unchanged)
// for scripts/compare.py: Engine::render for the voices, then Fx::process.
//
//   render_ref [--preset N] [--set pid=value]... [--note 60] [--vel 0.8]
//              [--sr 48000] [--len 2.0] [--gate 1.0] [--block 128] [--warm 0]
//              --out PREFIX
//
// --warm S first runs S seconds of silence through the engine and the FX, so
// that their smoothers reach their targets (the compressor's threshold starts
// at -16 dB in prepare(), for instance); the note and the files start after it.
//
// Writes PREFIX.dry.f64 (the voices) and PREFIX.fx.f64 (after the FX chain),
// interleaved stereo doubles. --preset -1 keeps the defaults of Params.cpp.
#include "Engine.h"
#include "Fx.h"
#include "Params.h"
#include "Presets.h"
#include "Wavetables.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace fable;

int main(int argc, char** argv) {
    int preset = -1, note = 60, block = 128;
    double vel = 0.8, sr = 48000, len = 2.0, gate = 1.0, warm = 0.0;
    std::string out;
    std::vector<std::pair<std::string, float>> sets;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> const char* {
            if (i + 1 >= argc) { std::fprintf(stderr, "missing value after %s\n", a.c_str()); std::exit(2); }
            return argv[++i];
        };
        if (a == "--preset") preset = std::atoi(next());
        else if (a == "--note") note = std::atoi(next());
        else if (a == "--vel") vel = std::atof(next());
        else if (a == "--sr") sr = std::atof(next());
        else if (a == "--len") len = std::atof(next());
        else if (a == "--gate") gate = std::atof(next());
        else if (a == "--block") block = std::atoi(next());
        else if (a == "--warm") warm = std::atof(next());
        else if (a == "--out") out = next();
        else if (a == "--set") {
            std::string kv = next();
            size_t eq = kv.find('=');
            if (eq == std::string::npos) { std::fprintf(stderr, "--set wants pid=value\n"); return 2; }
            sets.emplace_back(kv.substr(0, eq), (float)std::atof(kv.c_str() + eq + 1));
        } else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 2; }
    }
    if (out.empty()) { std::fprintf(stderr, "--out PREFIX is required\n"); return 2; }

    ParamArray p{};
    const auto& info = paramInfo();
    for (int i = 0; i < NUM_PARAMS; i++) p[(size_t)i] = info[(size_t)i].def;
    if (preset >= 0) {
        const auto& ps = factoryPresets();
        if (preset >= (int)ps.size()) { std::fprintf(stderr, "preset %d out of range (%zu)\n", preset, ps.size()); return 2; }
        p = applyPreset(ps[(size_t)preset]);
    }
    for (const auto& kv : sets) {
        bool found = false;
        for (int i = 0; i < NUM_PARAMS; i++)
            if (info[(size_t)i].pid == kv.first) { p[(size_t)i] = kv.second; found = true; break; }
        if (!found) { std::fprintf(stderr, "unknown parameter %s\n", kv.first.c_str()); return 2; }
    }

    auto engine = std::make_unique<Engine>();
    engine->prepare(sr);
    engine->setTables(sharedFactoryTables());
    engine->setParams(p);
    auto fx = std::make_unique<Fx>();
    fx->prepare(sr);
    // prepare() settles the smoothers on targets not set yet (the master gain
    // on 0, which then fades in over 20 ms): set the patch, settle, set again.
    fx->setParams(p, p[SEQ_BPM]);
    fx->reset();
    fx->setParams(p, p[SEQ_BPM]);

    const int total = (int)(len * sr + 0.5), gateOff = (int)(gate * sr + 0.5);
    std::vector<double> dry((size_t)total * 2), wet((size_t)total * 2);
    std::vector<float> L((size_t)block), R((size_t)block);
    for (int pos = 0, w = (int)(warm * sr + 0.5); pos < w;) {
        const int n = std::min(block, w - pos);
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        engine->render(L.data(), R.data(), n);
        fx->process(L.data(), R.data(), n, nullptr);
        pos += n;
    }
    engine->noteOn(note, vel);
    bool released = false;
    for (int pos = 0; pos < total;) {
        int n = std::min(block, total - pos);
        if (!released && pos + n > gateOff) n = std::max(0, gateOff - pos);
        if (n == 0) { engine->noteOff(note); released = true; continue; }
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        engine->render(L.data(), R.data(), n);
        for (int i = 0; i < n; i++) { dry[2 * (size_t)(pos + i)] = L[(size_t)i]; dry[2 * (size_t)(pos + i) + 1] = R[(size_t)i]; }
        fx->process(L.data(), R.data(), n, nullptr);
        for (int i = 0; i < n; i++) { wet[2 * (size_t)(pos + i)] = L[(size_t)i]; wet[2 * (size_t)(pos + i) + 1] = R[(size_t)i]; }
        pos += n;
    }
    for (const char* kind : {"dry", "fx"}) {
        std::string path = out + "." + kind + ".f64";
        FILE* f = std::fopen(path.c_str(), "wb");
        if (!f) { std::perror(path.c_str()); return 1; }
        const auto& v = std::strcmp(kind, "dry") == 0 ? dry : wet;
        std::fwrite(v.data(), sizeof(double), v.size(), f);
        std::fclose(f);
    }
    return 0;
}

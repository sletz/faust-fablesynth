// Dumps the parameter table of the original engine (reference/fablesynth/dsp
// Params.cpp) and its factory presets as JSON, for scripts/gen_params.py.
#include "Params.h"
#include "Presets.h"
#include <cstdio>
#include <string>
using namespace fable;
static std::string esc(const std::string& s) { std::string o; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o; }
int main() {
    const auto& info = paramInfo();
    std::printf("{\"params\":[\n");
    for (int i = 0; i < NUM_PARAMS; ++i) {
        const auto& d = info[(size_t)i];
        std::printf("%s{\"id\":%d,\"pid\":\"%s\",\"label\":\"%s\",\"min\":%.9g,\"max\":%.9g,\"def\":%.9g,\"curve\":\"%s\",\"kind\":\"%s\",\"hidden\":%s",
            i ? "," : "", d.id, esc(d.pid).c_str(), esc(d.label).c_str(), d.min, d.max, d.def,
            d.curve == Curve::Lin ? "lin" : d.curve == Curve::Log ? "log" : "int",
            d.kind == Kind::Float ? "float" : d.kind == Kind::Bool ? "bool" : "enum", d.hidden ? "true" : "false");
        if (d.options) { std::printf(",\"options\":["); for (size_t k = 0; k < d.options->size(); ++k) std::printf("%s\"%s\"", k ? "," : "", esc((*d.options)[k]).c_str()); std::printf("]"); }
        std::printf("}\n");
    }
    std::printf("],\"presets\":[\n");
    const auto& ps = factoryPresets();
    for (size_t i = 0; i < ps.size(); ++i) {
        std::printf("%s{\"name\":\"%s\",\"params\":{", i ? "," : "", esc(ps[i].name).c_str());
        bool first = true;
        for (const auto& kv : ps[i].params) { std::printf("%s\"%s\":%.9g", first ? "" : ",", esc(kv.first).c_str(), kv.second); first = false; }
        std::printf("}}\n");
    }
    std::printf("]}\n");
}

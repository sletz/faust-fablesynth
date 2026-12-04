// The plugin's engine without JUCE: renders factory presets the way
// tests/web-render.mjs renders them with the web engine, so that the C++ of
// faust-rs can be compared with its wasm (scripts/juce_compare.py).
//
//   engine-render OUTDIR [--presets 0,5] [--note 60] [--vel 102] [--sr 48000] [--len 2.5] [--gate 1.5]
//
// Writes OUTDIR/<index>.f32 (interleaved stereo float32) per preset.
#include "FableEngine.h"
#include "FableData.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

int main (int argc, char** argv)
{
    if (argc < 2 || argv[1][0] == '-')
    {
        std::fprintf (stderr, "usage: engine-render OUTDIR [--presets 0,5] [--note 60] [--vel 102] [--sr 48000] [--len 2.5] [--gate 1.5]\n");
        return 2;
    }
    const std::string out = argv[1];
    auto opt = [&] (const char* name, const char* def) {
        for (int i = 2; i + 1 < argc; ++i)
            if (std::strcmp (argv[i], name) == 0)
                return std::string (argv[i + 1]);
        return std::string (def);
    };
    const int sr = std::atoi (opt ("--sr", "48000").c_str());
    const int note = std::atoi (opt ("--note", "60").c_str()), vel = std::atoi (opt ("--vel", "102").c_str());
    const int total = int (std::lround (std::atof (opt ("--len", "2.5").c_str()) * sr));
    const int off = int (std::lround (std::atof (opt ("--gate", "1.5").c_str()) * sr));
    std::vector<int> list;
    if (const auto s = opt ("--presets", ""); ! s.empty())
    {
        for (size_t p = 0; p < s.size();)
        {
            const size_t q = s.find (',', p);
            list.push_back (std::atoi (s.substr (p, q - p).c_str()));
            p = q == std::string::npos ? s.size() : q + 1;
        }
    }
    else
    {
        for (int i = 0; i < fable::numPresets; ++i)
            list.push_back (i);
    }

    std::filesystem::create_directories (out);
    for (const int index : list)
    {
        fable::Engine engine;
        engine.prepare (sr);
        const auto& preset = fable::presets[index];
        for (int i = 0; i < fable::numParams; ++i)
        {
            float v = fable::params[i].def;
            for (int k = 0; k < preset.numValues; ++k)
                if (preset.values[k].param == i)
                    v = preset.values[k].value;
            engine.set (fable::params[i].pid, v);
        }
        std::vector<float> data (size_t (total) * 2);
        float L[fable::Engine::blockSize], R[fable::Engine::blockSize];
        const uint8_t on[3] = { 0x90, uint8_t (note), uint8_t (vel) }, offMsg[3] = { 0x80, uint8_t (note), 0 };
        engine.midi (on, 3);
        bool released = false;
        for (int pos = 0; pos < total;)
        {
            int n = std::min (fable::Engine::blockSize, total - pos);
            if (! released && pos + n > off)
                n = off - pos;
            if (n == 0)
            {
                engine.midi (offMsg, 3);
                released = true;
                continue;
            }
            engine.compute (n, L, R);
            for (int i = 0; i < n; ++i)
            {
                data[size_t (2 * (pos + i))] = L[i];
                data[size_t (2 * (pos + i) + 1)] = R[i];
            }
            pos += n;
        }
        double peak = 0, sum = 0;
        bool finite = true;
        for (const float x : data)
        {
            finite = finite && std::isfinite (x);
            peak = std::max (peak, double (std::abs (x)));
            sum += double (x) * x;
        }
        const std::string path = out + "/" + std::to_string (index) + ".f32";
        if (FILE* f = std::fopen (path.c_str(), "wb"))
        {
            std::fwrite (data.data(), sizeof (float), data.size(), f);
            std::fclose (f);
        }
        std::printf ("%d peak=%.6g rms=%.6g finite=%s\n", index, peak, std::sqrt (sum / double (data.size())), finite ? "yes" : "no");
    }
    return 0;
}

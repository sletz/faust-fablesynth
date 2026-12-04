#include "FableProcessor.h"
#include "FableEditor.h"
#include "FableEngine.h"

#include <cmath>
#include <limits>

namespace fable
{
static juce::NormalisableRange<float> rangeOf (const ParamInfo& p)
{
    // Log parameters are logarithmic on the knob, as on the web page (toNorm).
    if (p.curve == Curve::log && p.min > 0)
        return { p.min, p.max,
                 [] (float start, float end, float t) { return start * std::pow (end / start, t); },
                 [] (float start, float end, float v) { return std::log (v / start) / std::log (end / start); },
                 {} };
    if (p.curve == Curve::integer || p.kind != Kind::real)
        return { p.min, p.max, 1.0f };
    return { p.min, p.max };
}

static juce::String sign (float v) { return v > 0 ? "+" : ""; }

juce::String formatValue (const ParamInfo& p, float v)
{
    const juce::String id (p.pid);
    if (p.kind == Kind::choice)
    {
        const int i = juce::roundToInt (v);
        return juce::isPositiveAndBelow (i, p.numOptions) ? juce::String::fromUTF8 (p.options[i]) : juce::String (i);
    }
    if (p.kind == Kind::boolean)
        return v > 0.5f ? "ON" : "OFF";
    auto matches = [&] (std::initializer_list<const char*> ends) {
        for (auto* e : ends)
            if (id.endsWith (e))
                return true;
        return false;
    };
    if (id.endsWith ("drive.tone"))
        return v == 0 ? "0" : sign (v) + juce::String (v, 2);
    const bool hz = matches ({ "cutoff", "freq", ".tone", "chorus.rate", "schp" })
                 || (id.startsWith ("lfo") && id.endsWith (".rate"));
    if (hz)
        return v >= 1000 ? juce::String (v / 1000, v >= 10000 ? 1 : 2) + " kHz" : juce::String (v, v < 10 ? 2 : 0) + " Hz";
    const bool seconds = matches ({ "delay.time", "comp.att", "comp.rel", "ott.time", "master.glide" })
                      || (id.startsWith ("env") && (id.endsWith (".a") || id.endsWith (".d") || id.endsWith (".r") || id.endsWith (".h")))
                      || (id.startsWith ("lfo") && id.endsWith (".rise"));
    if (seconds)
        return v < 1 ? juce::String (v * 1000, v < 0.01f ? 1 : 0) + " ms" : juce::String (v, 2) + " s";
    if (matches ({ "eq.low", "eq.mid", "eq.mid2", "eq.high", "comp.thr" }))
        return sign (v) + juce::String (v, 1) + " dB";
    if (id.endsWith ("comp.ratio"))
        return juce::String (v, 1) + ":1";
    const int iv = juce::roundToInt (v);
    if (id.endsWith (".oct"))
        return sign (v) + juce::String (iv);
    if (id.endsWith (".semi"))
        return sign (v) + juce::String (iv) + " st";
    if (id.endsWith (".fine"))
        return sign (v) + juce::String (iv) + " ct";
    if (matches ({ ".eq.lq", ".eq.mq", ".eq.m2q", ".eq.hq" }))
        return juce::String (v, 2);
    if (p.curve == Curve::integer)
        return juce::String (iv);
    if (p.min == 0 && p.max <= 2)
        return juce::String (juce::roundToInt (v * 100)) + "%";
    if (p.min == -1 && p.max == 1)
        return sign (v) + juce::String (juce::roundToInt (v * 100)) + "%";
    return juce::String (v, 2);
}

juce::String parameterName (const ParamInfo& p)
{
    static const std::pair<const char*, const char*> panels[] = {
        { "oscA.", "OSC A" }, { "oscB.", "OSC B" }, { "sub.", "SUB" }, { "noise.", "NOISE" }, { "master.", "VOICE" },
        { "filter2.", "F2" }, { "filter.", "F1" }, { "env1.", "AMP ENV" }, { "env2.", "MOD ENV" }, { "env3.", "MOD ENV 2" },
        { "perf.", "PERF" }, { "seq.", "SEQ" }, { "fx.eq.", "EQ" }, { "fx.ott.", "OTT" }, { "fx.comp.", "COMP" },
        { "fx.drive.", "DRIVE" }, { "fx.chorus.", "CHORUS" }, { "fx.delay.", "ECHO" }, { "fx.reverb.", "REVERB" },
        { "fx.", "FX" },
    };
    const juce::String id (p.pid), label = juce::String::fromUTF8 (p.label);
    for (auto& [prefix, name] : panels)
        if (id.startsWith (prefix))
            return juce::String (name) + " " + label;
    // lfo1.rate, lfo1.p3.x, mat5.dst, macro2
    if (id.startsWith ("lfo"))
        return "LFO " + id.substring (3, 4) + " " + id.fromFirstOccurrenceOf (".", false, false).toUpperCase();
    if (id.startsWith ("mat"))
        return "MOD " + id.substring (3).upToFirstOccurrenceOf (".", false, false) + " " + label;
    return label.isEmpty() ? id.toUpperCase() : label;
}
} // namespace fable

//==============================================================================
FableProcessor::FableProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      engine (std::make_unique<fable::Engine>())
{
    engine->prepare (48000);
    for (int i = 0; i < fable::numParams; ++i)
    {
        const auto& info = fable::params[i];
        auto zones = engine->zonesOf (info.pid);
        if (zones.empty())
            continue; // a control of the original the port does not read (README)
        auto* param = new juce::AudioParameterFloat (
            juce::ParameterID { info.pid, 1 }, fable::parameterName (info), fable::rangeOf (info), info.def,
            juce::AudioParameterFloatAttributes()
                .withStringFromValueFunction ([&info] (float v, int) { return fable::formatValue (info, v); })
                .withAutomatable (! info.hidden));
        addParameter (param);
        param->addListener (this);
        bindings.push_back ({ param, std::move (zones), std::numeric_limits<float>::quiet_NaN() });
        byInfo[size_t (i)] = param;
    }
    setCurrentProgram (0); // INIT, as the web page starts
    syncParameters();
}

FableProcessor::~FableProcessor()
{
    cancelPendingUpdate();
    for (auto& b : bindings)
        b.param->removeListener (this);
}

juce::RangedAudioParameter* FableProcessor::parameter (const juce::String& pid) const
{
    for (int i = 0; i < fable::numParams; ++i)
        if (pid == fable::params[i].pid)
            return byInfo[size_t (i)];
    return nullptr;
}

float FableProcessor::value (const juce::String& pid) const
{
    for (int i = 0; i < fable::numParams; ++i)
        if (pid == fable::params[i].pid)
        {
            if (auto* p = byInfo[size_t (i)])
                return p->convertFrom0to1 (p->getValue());
            return fable::params[i].def;
        }
    return 0.0f;
}

bool FableProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void FableProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    rate = sampleRate;
    load.reset (sampleRate, samplesPerBlock);
    engine->prepare (int (sampleRate));
    keyboard.reset();
}

// Host parameters to the DSP zones, those that moved since the last block. The
// mod wheel and channel pressure also arrive as MIDI, written to the zones
// directly, until their knob moves.
void FableProcessor::syncParameters()
{
    for (auto& b : bindings)
    {
        const float v = b.param->get();
        if (v != b.last)
        {
            for (auto* z : b.zones)
                *z = v;
            b.last = v;
        }
    }
}

void FableProcessor::render (juce::AudioBuffer<float>& buffer, int start, int end)
{
    const int channels = buffer.getNumChannels();
    float blockPeak = 0.0f;
    int active = 0;
    for (int pos = start; pos < end;)
    {
        const int n = std::min (fable::Engine::blockSize, end - pos);
        active = engine->compute (n, left.data(), right.data());
        for (int i = 0; i < n; ++i)
            blockPeak = std::max ({ blockPeak, std::abs (left[size_t (i)]), std::abs (right[size_t (i)]) });
        if (channels >= 2)
        {
            buffer.copyFrom (0, pos, left.data(), n);
            buffer.copyFrom (1, pos, right.data(), n);
        }
        else if (channels == 1)
        {
            buffer.copyFrom (0, pos, left.data(), n, 0.5f);
            buffer.addFrom (0, pos, right.data(), n, 0.5f);
        }
        pos += n;
    }
    activeVoices = active;
    float previous = peak.load();
    while (blockPeak > previous && ! peak.compare_exchange_weak (previous, blockPeak)) {}
}

void FableProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    juce::AudioProcessLoadMeasurer::ScopedTimer timer (load, n);
    for (int c = 2; c < buffer.getNumChannels(); ++c)
        buffer.clear (c, 0, n);

    keyboard.processNextMidiBuffer (midi, 0, n, true);
    if (panicRequested.exchange (false))
        engine->panic();
    syncParameters();

    // MIDI at its sample: render up to each event, then apply it.
    int pos = 0;
    for (const auto meta : midi)
    {
        const int at = juce::jlimit (0, n, meta.samplePosition);
        if (at > pos)
        {
            render (buffer, pos, at);
            pos = at;
        }
        if (meta.numBytes >= 2 && (meta.data[0] & 0xf0) == 0xc0)
        {
            // Program change: a factory preset, loaded on the message thread.
            pendingProgram = meta.data[1] % fable::numPresets;
            triggerAsyncUpdate();
            continue;
        }
        engine->midi (meta.data, meta.numBytes);
    }
    if (pos < n)
        render (buffer, pos, n);
    midi.clear();
}

//==============================================================================
// Every control at its default, then the preset's values (applyPreset).
void FableProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, fable::numPresets))
        return;
    const auto& preset = fable::presets[index];
    loading = true;
    for (int i = 0; i < fable::numParams; ++i)
        if (auto* p = byInfo[size_t (i)])
        {
            float v = fable::params[i].def;
            for (int k = 0; k < preset.numValues; ++k)
                if (preset.values[k].param == i)
                    v = preset.values[k].value;
            p->setValueNotifyingHost (p->convertTo0to1 (v));
        }
    loading = false;
    currentProgram = index;
    edited = false;
    ++programChanges;
    updateHostDisplay (ChangeDetails().withProgramChanged (true));
}

const juce::String FableProcessor::getProgramName (int index)
{
    if (! juce::isPositiveAndBelow (index, fable::numPresets))
        return {};
    return juce::String (index).paddedLeft ('0', 2) + " " + fable::presets[index].name;
}

void FableProcessor::handleAsyncUpdate()
{
    if (const int program = pendingProgram.exchange (-1); program >= 0)
        setCurrentProgram (program);
}

void FableProcessor::parameterValueChanged (int, float)
{
    if (! loading)
        edited = true;
}

void FableProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("FABLESYNTH");
    xml.setAttribute ("program", currentProgram);
    xml.setAttribute ("edited", edited.load());
    for (auto& b : bindings)
    {
        auto* e = xml.createNewChildElement ("P");
        e->setAttribute ("id", b.param->getParameterID());
        e->setAttribute ("v", double (b.param->get()));
    }
    copyXmlToBinary (xml, dest);
}

void FableProcessor::setStateInformation (const void* data, int size)
{
    const auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("FABLESYNTH"))
        return;
    loading = true;
    for (auto& b : bindings)
    {
        float v = b.param->convertFrom0to1 (static_cast<juce::AudioProcessorParameter*> (b.param)->getDefaultValue());
        for (auto* e : xml->getChildWithTagNameIterator ("P"))
            if (e->getStringAttribute ("id") == b.param->getParameterID())
                v = float (e->getDoubleAttribute ("v", v));
        b.param->setValueNotifyingHost (b.param->convertTo0to1 (v));
    }
    loading = false;
    currentProgram = juce::jlimit (0, fable::numPresets - 1, xml->getIntAttribute ("program", 0));
    edited = xml->getBoolAttribute ("edited", false);
    ++programChanges;
}

juce::AudioProcessorEditor* FableProcessor::createEditor()
{
    return new FableEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new FableProcessor();
}

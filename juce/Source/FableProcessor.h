// The FableSynth WT-1 plugin: the engine of FableEngine.h (8 Faust voices and
// the effect chain), one host parameter per control of the original that the
// port reads (FableData.h), the 69 factory presets as host programs.
#pragma once

#include "FableData.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace fable
{
class Engine; // FableEngine.h, which only FableProcessor.cpp compiles
}

class FableProcessor : public juce::AudioProcessor,
                       private juce::AsyncUpdater,
                       private juce::AudioProcessorParameter::Listener
{
public:
    FableProcessor();
    ~FableProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "FableSynth WT-1"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    int getNumPrograms() override { return fable::numPresets; }
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    //==============================================================================
    // For the editor.

    // The host parameter of a control of FableData.h (nullptr when the port does
    // not read it).
    juce::RangedAudioParameter* parameter (int info) const { return byInfo[size_t (info)]; }
    juce::RangedAudioParameter* parameter (const juce::String& pid) const;
    // Plain value of a control (its default when the port does not read it).
    float value (const juce::String& pid) const;

    // Notes from the on-screen keyboard, merged with the host MIDI.
    juce::MidiKeyboardState keyboard;

    std::atomic<int> activeVoices { 0 };
    std::atomic<float> peak { 0.0f };       // highest since the editor last read it
    std::atomic<double> rate { 0.0 };
    std::atomic<bool> edited { false };     // a control moved since the program was loaded
    std::atomic<int> programChanges { 0 };  // bumped on every program load
    juce::AudioProcessLoadMeasurer load;

    // All notes off and silence, at the next block; clears the on-screen keyboard.
    void panic()
    {
        keyboard.reset();
        panicRequested = true;
    }

private:
    struct Binding
    {
        juce::AudioParameterFloat* param;
        std::vector<float*> zones; // FAUSTFLOAT is float
        float last;
    };

    std::unique_ptr<fable::Engine> engine;
    std::vector<Binding> bindings;
    std::array<juce::RangedAudioParameter*, fable::numParams> byInfo {};
    int currentProgram = 0;
    bool loading = false;
    std::atomic<bool> panicRequested { false };
    std::atomic<int> pendingProgram { -1 };
    std::array<float, 128> left {}, right {}; // fable::Engine::blockSize

    void syncParameters();
    void render (juce::AudioBuffer<float>&, int start, int end);
    void handleAsyncUpdate() override;
    void parameterValueChanged (int, float) override;
    void parameterGestureChanged (int, bool) override {}

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FableProcessor)
};

namespace fable
{
// The text of a value, as the web page shows it (web/gui/patch.js formatValue).
juce::String formatValue (const ParamInfo&, float);
// Host parameter name: the panel and the control ("FILTER 1 CUTOFF").
juce::String parameterName (const ParamInfo&);
} // namespace fable

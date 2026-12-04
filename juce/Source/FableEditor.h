// The editor of the plugin, after the web page (web/gui): the EDIT page (two
// oscillators, sub/noise/voice, filters, envelopes, LFOs), the MATRIX page
// (macros and the 16 modulation routes) and the FX CHAIN page, with the
// displays of the web page and a playable keyboard. It talks to the DSP only
// through the host parameters and the processor's keyboard state.
#pragma once

#include "FableProcessor.h"

#include <memory>

namespace fable
{
class LookAndFeel;
class Content;
}

class FableEditor : public juce::AudioProcessorEditor
{
public:
    explicit FableEditor (FableProcessor&);
    ~FableEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // For the offscreen check (tools/Snapshot.cpp): 0 EDIT, 1 MATRIX, 2 FX CHAIN.
    void showPage (int page);

    static constexpr int width = 1360, height = 830;

private:
    std::unique_ptr<fable::LookAndFeel> lookAndFeel;
    std::unique_ptr<fable::Content> content;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FableEditor)
};

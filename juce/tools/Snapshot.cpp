// Offscreen check of the plugin.
//
//   FableSnapshot OUTDIR [--no-render]
//
// 1. Renders every factory preset through a fresh processor the way
//    engine-render does (note 60, velocity 102, 2.5 s, released at 1.5 s, 48 kHz,
//    blocks of 128) into OUTDIR/render/<index>.f32, so that
//    scripts/juce_compare.py can hold the plugin against the engine alone: what
//    differs is then the host parameters, programs and MIDI path.
// 2. Checks programs, MIDI program changes, the state round trip, the voice
//    count, the panic, the header buttons.
// 3. Renders the three pages of the editor to OUTDIR/*.png.
// Prints every measurement; exits with 1 if a check fails.
#include "FableEditor.h"

#include <iostream>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 128;
int failures = 0;

void check (bool condition, const juce::String& what)
{
    std::cout << (condition ? "  PASS  " : "  FAIL  ") << what << "\n";
    failures += condition ? 0 : 1;
}

template <typename Type>
Type* findChild (juce::Component& root, const juce::String& name)
{
    for (auto* child : root.getChildren())
    {
        if (auto* typed = dynamic_cast<Type*> (child); typed != nullptr && typed->getName() == name)
            return typed;
        if (auto* found = findChild<Type> (*child, name))
            return found;
    }
    return nullptr;
}

void pump (int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
}

struct Level
{
    float peak = 0.0f, tailRms = 0.0f;
    bool finite = true;
};

// Renders `seconds`, the events of `midi` at the start; peak, RMS of the last 50 ms.
Level render (juce::AudioProcessor& processor, juce::MidiBuffer midi, double seconds, int block = 512)
{
    juce::AudioBuffer<float> buffer (2, block);
    const int blocks = juce::jmax (1, juce::roundToInt (seconds * sampleRate / block));
    const int tailBlocks = juce::jmax (1, juce::roundToInt (0.05 * sampleRate / block));
    Level level;
    double sum = 0.0;
    int count = 0;
    for (int i = 0; i < blocks; ++i)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
        midi.clear();
        for (int c = 0; c < 2; ++c)
            for (int s = 0; s < block; ++s)
                level.finite = level.finite && std::isfinite (buffer.getSample (c, s));
        level.peak = juce::jmax (level.peak, buffer.getMagnitude (0, block));
        if (i >= blocks - tailBlocks)
            for (int s = 0; s < block; ++s, ++count)
                sum += double (buffer.getSample (0, s)) * buffer.getSample (0, s);
    }
    level.tailRms = float (std::sqrt (sum / juce::jmax (1, count)));
    return level;
}

juce::MidiBuffer events (std::initializer_list<juce::MidiMessage> messages)
{
    juce::MidiBuffer midi;
    for (const auto& message : messages)
        midi.addEvent (message, 0);
    return midi;
}

void silence (juce::AudioProcessor& processor)
{
    render (processor, events ({ juce::MidiMessage::allSoundOff (1), juce::MidiMessage::controllerEvent (1, 64, 0) }), 0.1);
    dynamic_cast<FableProcessor&> (processor).panic();
    render (processor, {}, 0.05);
}

void save (juce::Component& editor, const juce::File& file)
{
    auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
    file.deleteFile();
    juce::FileOutputStream stream (file);
    juce::PNGImageFormat().writeImageToStream (image, stream);
    std::cout << "wrote " << file.getFullPathName() << "\n";
}

// tests/web-render.mjs and juce/tools/EngineRender.cpp, through the plugin.
bool renderPreset (int index, const juce::File& out)
{
    std::unique_ptr<juce::AudioProcessor> processor (createPluginFilter());
    processor->setPlayConfigDetails (0, 2, sampleRate, blockSize);
    processor->prepareToPlay (sampleRate, blockSize);
    processor->setCurrentProgram (index);
    const int total = juce::roundToInt (2.5 * sampleRate), off = juce::roundToInt (1.5 * sampleRate);
    std::vector<float> data (size_t (total) * 2);
    juce::AudioBuffer<float> buffer (2, blockSize);
    bool finite = true;
    for (int pos = 0; pos < total; pos += blockSize)
    {
        const int n = juce::jmin (blockSize, total - pos);
        buffer.setSize (2, n, false, false, true);
        buffer.clear();
        juce::MidiBuffer midi;
        if (pos == 0)
            midi.addEvent (juce::MidiMessage::noteOn (1, 60, juce::uint8 (102)), 0);
        if (off >= pos && off < pos + n)
            midi.addEvent (juce::MidiMessage::noteOff (1, 60), off - pos);
        processor->processBlock (buffer, midi);
        for (int i = 0; i < n; ++i)
        {
            data[size_t (2 * (pos + i))] = buffer.getSample (0, i);
            data[size_t (2 * (pos + i) + 1)] = buffer.getSample (1, i);
            finite = finite && std::isfinite (buffer.getSample (0, i)) && std::isfinite (buffer.getSample (1, i));
        }
    }
    out.replaceWithData (data.data(), data.size() * sizeof (float));
    return finite;
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File folder (argc > 1 && argv[1][0] != '-' ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
                                                           : juce::File::getCurrentWorkingDirectory());
    folder.createDirectory();
    bool renders = true;
    for (int i = 1; i < argc; ++i)
        renders = renders && juce::String (argv[i]) != "--no-render";

    if (renders)
    {
        std::cout << "Factory presets through the plugin\n";
        const auto dir = folder.getChildFile ("render");
        dir.createDirectory();
        int finite = 0;
        for (int i = 0; i < fable::numPresets; ++i)
            finite += renderPreset (i, dir.getChildFile (juce::String (i) + ".f32")) ? 1 : 0;
        std::cout << "  wrote " << fable::numPresets << " renders to " << dir.getFullPathName() << "\n";
        check (finite == fable::numPresets, "every preset renders finite samples");
    }

    std::unique_ptr<juce::AudioProcessor> processor (createPluginFilter());
    auto& fable = dynamic_cast<FableProcessor&> (*processor);
    processor->setPlayConfigDetails (0, 2, sampleRate, 512);
    processor->prepareToPlay (sampleRate, 512);

    std::cout << "Programs\n";
    std::cout << "  " << processor->getNumPrograms() << " programs, current " << processor->getCurrentProgram() << " \""
              << processor->getProgramName (processor->getCurrentProgram()) << "\", " << processor->getParameters().size()
              << " host parameters\n";
    check (processor->getNumPrograms() == 69 && processor->getCurrentProgram() == 0 && processor->getProgramName (0) == "00 INIT",
           "69 host programs, 00 INIT at start");
    check (! fable.edited.load(), "a fresh instance is not edited");
    processor->setCurrentProgram (2);
    std::cout << "  program 2 \"" << processor->getProgramName (2) << "\": filter cutoff " << fable.value ("filter.cutoff")
              << " Hz, mono " << fable.value ("master.mono") << "\n";
    check (processor->getProgramName (2) == "02 ACID LINE", "program 2 is ACID LINE");

    std::cout << "Notes\n";
    processor->setCurrentProgram (1);
    silence (*processor);
    const float before = render (*processor, {}, 0.2).peak;
    const auto chord = render (*processor, events ({ juce::MidiMessage::noteOn (1, 48, 0.8f), juce::MidiMessage::noteOn (1, 55, 0.8f),
                                                     juce::MidiMessage::noteOn (1, 60, 0.8f), juce::MidiMessage::noteOn (1, 63, 0.8f) }),
                               1.0);
    std::cout << "  peak before " << before << ", while the chord plays " << chord.peak << ", voices " << fable.activeVoices.load() << "\n";
    check (before < 1.0e-6f && chord.peak > 1.0e-2f && chord.finite, "silent before the chord, sounding while it plays");
    check (fable.activeVoices.load() == 4, "four voices active");
    const auto nine = render (*processor, events ({ juce::MidiMessage::noteOn (1, 64, 0.8f), juce::MidiMessage::noteOn (1, 67, 0.8f),
                                                    juce::MidiMessage::noteOn (1, 70, 0.8f), juce::MidiMessage::noteOn (1, 72, 0.8f),
                                                    juce::MidiMessage::noteOn (1, 74, 0.8f) }),
                              0.3);
    std::cout << "  nine notes: voices " << fable.activeVoices.load() << ", peak " << nine.peak << "\n";
    check (fable.activeVoices.load() == 8 && nine.finite, "nine notes on eight voices: one stolen");
    fable.panic();
    const auto afterPanic = render (*processor, {}, 0.1);
    std::cout << "  after panic: peak " << afterPanic.peak << ", voices " << fable.activeVoices.load() << "\n";
    check (afterPanic.peak < 1.0e-6f && fable.activeVoices.load() == 0, "panic silences everything at once");

    std::cout << "Mono and legato (02 ACID LINE)\n";
    processor->setCurrentProgram (2);
    silence (*processor);
    render (*processor, events ({ juce::MidiMessage::noteOn (1, 48, 0.8f) }), 0.2);
    const auto two = render (*processor, events ({ juce::MidiMessage::noteOn (1, 51, 0.8f) }), 0.2);
    std::cout << "  two held notes: voices " << fable.activeVoices.load() << ", peak " << two.peak << "\n";
    check (fable.value ("master.mono") > 0.5f && fable.activeVoices.load() == 1, "a mono preset plays one voice");
    silence (*processor);

    std::cout << "MIDI program change\n";
    render (*processor, events ({ juce::MidiMessage::programChange (1, 9) }), 0.02);
    pump (100);
    std::cout << "  program change 9 -> program " << processor->getCurrentProgram() << " \""
              << processor->getProgramName (processor->getCurrentProgram()) << "\"\n";
    check (processor->getCurrentProgram() == 9 && ! fable.edited.load(), "MIDI program change 9 loads program 9");

    std::cout << "Editing and state\n";
    auto* cutoff = fable.parameter ("filter.cutoff");
    check (cutoff != nullptr, "filter.cutoff is a host parameter");
    const float programCutoff = fable.value ("filter.cutoff");
    if (cutoff != nullptr)
        cutoff->setValueNotifyingHost (cutoff->convertTo0to1 (1234.0f));
    check (fable.edited.load(), "moving a control marks the program edited");
    juce::MemoryBlock state;
    processor->getStateInformation (state);
    processor->setCurrentProgram (0);
    const float initCutoff = fable.value ("filter.cutoff");
    processor->setStateInformation (state.getData(), int (state.getSize()));
    std::cout << "  program cutoff " << programCutoff << ", edited to 1234, INIT " << initCutoff << ", restored "
              << fable.value ("filter.cutoff") << " (program " << processor->getCurrentProgram() << ", edited "
              << int (fable.edited.load()) << ")\n";
    check (std::abs (fable.value ("filter.cutoff") - 1234.0f) < 0.5f && processor->getCurrentProgram() == 9 && fable.edited.load(),
           "the state brings back the edited value, the program and the edited flag");

    std::cout << "Editor\n";
    // The preset with the most modulation routes, for the MATRIX page.
    int richest = 0, most = -1;
    for (int i = 0; i < fable::numPresets; ++i)
    {
        processor->setCurrentProgram (i);
        int used = 0;
        for (int r = 1; r <= 16; ++r)
            used += fable.value ("mat" + juce::String (r) + ".src") > 0 && fable.value ("mat" + juce::String (r) + ".dst") > 0 ? 1 : 0;
        if (used > most)
        {
            most = used;
            richest = i;
        }
    }
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
    auto& fableEditor = dynamic_cast<FableEditor&> (*editor);
    check (editor->getWidth() == FableEditor::width && editor->getHeight() == FableEditor::height, "editor at its design size");

    auto* next = findChild<juce::Button> (*editor, "Program Next");
    auto* previous = findChild<juce::Button> (*editor, "Program Previous");
    check (next != nullptr && previous != nullptr, "program buttons found");
    if (next != nullptr && previous != nullptr)
    {
        processor->setCurrentProgram (5);
        next->onClick();
        const int afterNext = processor->getCurrentProgram();
        processor->setCurrentProgram (68);
        next->onClick();
        const int wrappedUp = processor->getCurrentProgram();
        previous->onClick();
        const int wrappedDown = processor->getCurrentProgram();
        std::cout << "  next from 5 -> " << afterNext << ", next from 68 -> " << wrappedUp << ", previous from 0 -> " << wrappedDown << "\n";
        check (afterNext == 6 && wrappedUp == 0 && wrappedDown == 68, "program buttons step and wrap round");
    }

    processor->setCurrentProgram (1);
    silence (*processor);
    render (*processor, events ({ juce::MidiMessage::noteOn (1, 57, 0.8f), juce::MidiMessage::noteOn (1, 64, 0.8f) }), 0.4);
    pump (300);
    save (*editor, folder.getChildFile ("fablesynth-edit.png"));
    fableEditor.showPage (2);
    pump (200);
    save (*editor, folder.getChildFile ("fablesynth-fx.png"));
    processor->setCurrentProgram (richest);
    std::cout << "  preset with the most routes: " << processor->getProgramName (richest) << " (" << most << ")\n";
    fableEditor.showPage (1);
    pump (300);
    save (*editor, folder.getChildFile ("fablesynth-matrix.png"));
    fableEditor.showPage (0);
    pump (300);
    save (*editor, folder.getChildFile ("fablesynth-edit-" + juce::String (richest) + ".png"));
    if (auto* stop = findChild<juce::Button> (*editor, "Stop"))
    {
        stop->onClick();
        const auto stopped = render (*processor, {}, 0.05);
        check (stopped.peak < 1.0e-6f, "STOP silences the instrument");
    }
    silence (*processor);

    editor = nullptr;
    processor->releaseResources();
    std::cout << (failures == 0 ? "all checks passed" : juce::String (failures) + " check(s) failed") << "\n";
    return failures == 0 ? 0 : 1;
}

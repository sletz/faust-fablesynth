# FableSynth WT-1 as an AU / VST3 / standalone instrument.
# The voice and the effect are the C++ of faust-rs (make juce-export writes
# them to generated/juce, with FableData.h, the controls and presets); the
# polyphony is Source/FableEngine.h, the editor Source/FableEditor.cpp.
cmake_minimum_required(VERSION 3.22)
project(FableSynth VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

set(JUCE_DIR "" CACHE PATH "JUCE 8 checkout; downloaded when empty")
set(FABLE_EXPORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../generated/juce"
    CACHE PATH "make juce-export output: FableVoice.h, FableEffect.h, FableData.h")
option(FABLE_INSTALL_PLUGINS "Copy the AU and VST3 into ~/Library/Audio/Plug-Ins after each build" OFF)

foreach(header FableVoice.h FableEffect.h FableData.h)
    if(NOT EXISTS "${FABLE_EXPORT_DIR}/${header}")
        message(FATAL_ERROR "No ${header} in ${FABLE_EXPORT_DIR}: run make juce-export first.")
    endif()
endforeach()

if(JUCE_DIR)
    add_subdirectory("${JUCE_DIR}" JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
                         GIT_TAG 8.0.10 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(FableSynth
    PRODUCT_NAME "FableSynth WT-1"
    COMPANY_NAME "GRAME"
    BUNDLE_ID com.grame.fablesynth
    PLUGIN_MANUFACTURER_CODE Grme
    PLUGIN_CODE Fwt1
    FORMATS AU VST3 Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES Instrument Synth
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    COPY_PLUGIN_AFTER_BUILD ${FABLE_INSTALL_PLUGINS})

# Only FableProcessor.cpp includes the generated DSP (about 15 MB of C++).
set(FABLE_SOURCES Source/FableProcessor.cpp Source/FableEditor.cpp)
set(FABLE_INCLUDES Source "${FABLE_EXPORT_DIR}")
set(FABLE_DEFINITIONS FAUSTFLOAT=float JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)

target_sources(FableSynth PRIVATE ${FABLE_SOURCES})
target_include_directories(FableSynth PRIVATE ${FABLE_INCLUDES})
target_compile_definitions(FableSynth PUBLIC ${FABLE_DEFINITIONS})

# The generated classes have unused parameters and locals; the editor uses the
# juce::Font constructors JUCE 8 deprecates, so that it builds with JUCE 7 too.
set_source_files_properties(Source/FableProcessor.cpp PROPERTIES
    COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-unused-variable;-Wno-shadow")
set_source_files_properties(Source/FableEditor.cpp PROPERTIES
    COMPILE_OPTIONS "-Wno-deprecated-declarations")

# No LTO: it would re-optimise the generated voice at every link.
target_link_libraries(FableSynth
    PRIVATE
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags)

# Offscreen check (make juce-snapshot): plays notes through the processor,
# checks programs, MIDI program changes, the state round trip, and renders the
# three pages of the editor to PNG. Not part of the default build.
juce_add_console_app(FableSnapshot PRODUCT_NAME "FableSnapshot")
set_target_properties(FableSnapshot PROPERTIES EXCLUDE_FROM_ALL TRUE)
target_sources(FableSnapshot PRIVATE ${FABLE_SOURCES} tools/Snapshot.cpp)
target_include_directories(FableSnapshot PRIVATE ${FABLE_INCLUDES})
target_compile_definitions(FableSnapshot PRIVATE
    ${FABLE_DEFINITIONS}
    JUCE_MODAL_LOOPS_PERMITTED=1 # runDispatchLoopUntil lets timers and async calls run
    JucePlugin_Name="FableSynth WT-1" JucePlugin_WantsMidiInput=1 JucePlugin_ProducesMidiOutput=0)
target_link_libraries(FableSnapshot PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Plugin/AnalysisEngine.h"
#include "DSP/NotchFilterBank.h"
#include "DSP/SafetyGainDip.h"

// Parameter IDs, shared by processor and editor.
namespace ParamIDs
{
    inline constexpr const char* mode        = "mode";         // 0 Ring-out, 1 Live, 2 Freeze
    inline constexpr const char* sensitivity = "sensitivity";  // 0..100 %
    inline constexpr const char* persistence = "persistence";  // ms
    inline constexpr const char* maxDepth    = "maxdepth";     // dB (negative)
    inline constexpr const char* width       = "width";        // Q
    inline constexpr const char* release     = "release";      // s (Live mode)
    inline constexpr const char* emergencyDepth = "emergencydepth"; // dB (negative), strong feedback only
    inline constexpr const char* gainDip     = "gaindip";      // bool, safety gain dip (off by default)
}

// The audio "engine" of the plugin. Reaper calls processBlock() on the audio
// thread for every block of samples (128 at a time with your settings).
//
// A copy of the input goes to the analysis thread, which detects feedback and
// decides on notches. The audio then passes through up to 8 smoothed notch
// filters. No latency is added.
class FeedbackFinderProcessor : public juce::AudioProcessor
{
public:
    FeedbackFinderProcessor();
    ~FeedbackFinderProcessor() override = default;

    // Audio
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    // Editor (the window you see)
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // Plugin info
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // Programs (presets) - not used
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    // Saving with the Reaper project
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    AnalysisEngine& getAnalysis() noexcept { return analysis; }

    // GUI: how far the safety gain dip is currently turning things down (dB, <= 0).
    float getCurrentGainDipDb() const noexcept { return currentDipDb.load (std::memory_order_relaxed); }
    juce::AudioProcessorValueTreeState& getParameters() noexcept { return parameters; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    // Declared before `analysis`, so it's constructed first.
    juce::AudioProcessorValueTreeState parameters;
    AnalysisEngine analysis;
    ff::NotchFilterBank notches;
    ff::SafetyGainDip gainDip;

    std::atomic<float>* maxDepthParam = nullptr;
    std::atomic<float>* emergencyDepthParam = nullptr;
    std::atomic<float>* widthParam = nullptr;
    std::atomic<float> currentDipDb { 0.0f };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FeedbackFinderProcessor)
};

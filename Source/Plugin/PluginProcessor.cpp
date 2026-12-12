#include "Plugin/PluginProcessor.h"
#include "Plugin/PluginEditor.h"

FeedbackFinderProcessor::FeedbackFinderProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "FeedbackFinder", createParameterLayout())
{
    AnalysisEngine::Params p;
    p.mode          = parameters.getRawParameterValue (ParamIDs::mode);
    p.sensitivity   = parameters.getRawParameterValue (ParamIDs::sensitivity);
    p.persistenceMs = parameters.getRawParameterValue (ParamIDs::persistence);
    p.maxDepthDb    = parameters.getRawParameterValue (ParamIDs::maxDepth);
    p.q             = parameters.getRawParameterValue (ParamIDs::width);
    p.releaseSec    = parameters.getRawParameterValue (ParamIDs::release);
    p.emergencyDepthDb = parameters.getRawParameterValue (ParamIDs::emergencyDepth);
    p.gainDip       = parameters.getRawParameterValue (ParamIDs::gainDip);
    analysis.connect (p);

    maxDepthParam = p.maxDepthDb;
    emergencyDepthParam = p.emergencyDepthDb;
    widthParam    = p.q;
}

juce::AudioProcessorValueTreeState::ParameterLayout FeedbackFinderProcessor::createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    // Default to Live: the cautious mode.
    layout.add (std::make_unique<AudioParameterChoice> (
        ParameterID { ParamIDs::mode, 1 }, "Mode", StringArray { "Ring-out", "Live", "Freeze" }, 1));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::sensitivity, 1 }, "Sensitivity",
        NormalisableRange<float> (0.0f, 100.0f, 1.0f), 50.0f,
        AudioParameterFloatAttributes().withLabel ("%")));

    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::persistence, 1 }, "Persistence",
        NormalisableRange<float> (100.0f, 1000.0f, 10.0f), 300.0f,
        AudioParameterFloatAttributes().withLabel ("ms")));

    // Deepest any single notch may go. -12 dB is a safe default.
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::maxDepth, 1 }, "Max notch depth",
        NormalisableRange<float> (-24.0f, -3.0f, 0.5f), -12.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    // Notch width as Q: higher = narrower. 40 is barely audible.
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::width, 1 }, "Notch width (Q)",
        NormalisableRange<float> (10.0f, 60.0f, 1.0f), 40.0f));

    // Live mode: time for a floating notch to recover from max depth to 0 dB
    // (after the feedback has been gone for 5 s).
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::release, 1 }, "Release time (Live)",
        NormalisableRange<float> (5.0f, 120.0f, 1.0f, 0.5f), 30.0f,
        AudioParameterFloatAttributes().withLabel ("s")));

    // Strong feedback only: how deep a notch may go while a howl is still
    // growing at the normal max depth. It relaxes back to the normal max a few
    // seconds after the howl stops. Set it equal to Max depth to disable.
    layout.add (std::make_unique<AudioParameterFloat> (
        ParameterID { ParamIDs::emergencyDepth, 1 }, "Emergency max depth",
        NormalisableRange<float> (-48.0f, -12.0f, 1.0f), -32.0f,
        AudioParameterFloatAttributes().withLabel ("dB")));

    // Last resort: duck the whole signal by up to 6 dB while a runaway howl
    // is being fought. Off by default.
    layout.add (std::make_unique<AudioParameterBool> (
        ParameterID { ParamIDs::gainDip, 1 }, "Safety gain dip", false));

    return layout;
}

void FeedbackFinderProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    analysis.prepare (sampleRate);
    notches.setQ (widthParam->load());
    notches.prepare (sampleRate);
    gainDip.prepare (sampleRate);
}

bool FeedbackFinderProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& in  = layouts.getMainInputChannelSet();
    const auto& out = layouts.getMainOutputChannelSet();

    // Mono in -> mono out, or stereo in -> stereo out.
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;

    return in == out;
}

void FeedbackFinderProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    // Silence any output channels that have no matching input.
    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch)
        buffer.clear (ch, 0, buffer.getNumSamples());

    const int numChannels = getTotalNumInputChannels();

    // 1. Send a copy of the input to the analysis thread.
    analysis.pushBlock (buffer, numChannels);

    // 2. Pick up the latest notch targets (lock-free). Depth is clamped here
    //    too, as a second safety net: never deeper than the emergency max
    //    (which is never shallower than the normal max).
    const float maxDepth = juce::jmin (0.0f, maxDepthParam->load(), emergencyDepthParam->load());
    for (int i = 0; i < ff::NotchFilterBank::numSlots; ++i)
    {
        float freq, depth;
        analysis.getNotchTarget (i, freq, depth);
        notches.setTarget (i, freq, juce::jlimit (maxDepth, 0.0f, depth));
    }
    notches.setQ (widthParam->load());

    // 3. Apply the notches in place. They only ever cut, and add no latency.
    notches.process (buffer.getArrayOfWritePointers(), numChannels, buffer.getNumSamples());

    // 4. Safety gain dip (only does anything if enabled and a howl is running away).
    gainDip.setActive (analysis.isGainDipWanted());
    gainDip.process (buffer.getArrayOfWritePointers(), numChannels, buffer.getNumSamples());
    currentDipDb.store (gainDip.getCurrentDb(), std::memory_order_relaxed);
}

// Saved state (XML inside the Reaper project):
//   <FeedbackFinder>              all parameters (APVTS)
//     <NOTCHES version="1">
//       <NOTCH slot="0" freq="2512.4" depth="-9" locked="1"/>
//       ...
void FeedbackFinderProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto state = parameters.copyState();

    juce::ValueTree notchTree ("NOTCHES");
    notchTree.setProperty ("version", 1, nullptr);

    const auto saved = analysis.getNotchesForSave();
    for (size_t i = 0; i < saved.size(); ++i)
    {
        const auto& n = saved[i];
        if (! n.active)
            continue;

        juce::ValueTree t ("NOTCH");
        t.setProperty ("slot", (int) i, nullptr);
        t.setProperty ("freq", n.freqHz, nullptr);
        t.setProperty ("depth", n.depthDb, nullptr);
        t.setProperty ("locked", n.locked, nullptr);
        notchTree.appendChild (t, nullptr);
    }
    state.appendChild (notchTree, nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void FeedbackFinderProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    auto xml = getXmlFromBinary (data, sizeInBytes);
    if (xml == nullptr || ! xml->hasTagName (parameters.state.getType()))
        return;

    auto state = juce::ValueTree::fromXml (*xml);

    // Pull the notches out first, so they don't end up inside the parameter tree.
    AnalysisEngine::NotchArray restored {};
    if (auto notchTree = state.getChildWithName ("NOTCHES"); notchTree.isValid())
    {
        for (const auto& t : notchTree)
        {
            const int slot = t.getProperty ("slot", -1);
            if (slot < 0 || slot >= (int) restored.size())
                continue;

            auto& n = restored[(size_t) slot];
            n.freqHz  = (float) (double) t.getProperty ("freq", 0.0);
            n.depthDb = juce::jlimit (-48.0f, 0.0f, (float) (double) t.getProperty ("depth", 0.0));
            n.locked  = (bool) t.getProperty ("locked", false);
            n.active  = n.freqHz > 20.0f && n.depthDb < 0.0f;
        }
        state.removeChild (notchTree, nullptr);
    }

    parameters.replaceState (state);   // parameters first, so max depth is known

    // Emergency depth is temporary: a notch saved mid-emergency comes back at
    // the normal max at most.
    const float normalMax = juce::jmin (0.0f, maxDepthParam->load());
    for (auto& n : restored)
        n.depthDb = juce::jmax (n.depthDb, normalMax);

    analysis.requestRestore (restored);
}

juce::AudioProcessorEditor* FeedbackFinderProcessor::createEditor()
{
    return new FeedbackFinderEditor (*this);
}

// JUCE calls this to create the plugin.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new FeedbackFinderProcessor();
}

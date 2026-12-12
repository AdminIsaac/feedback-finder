#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Plugin/AnalysisEngine.h"

// Warning light + list of recently detected feedback frequencies.
// Polls the analysis engine 15 times per second and repaints only when
// something visible changed.
class DetectionPanel : public juce::Component,
                       private juce::Timer
{
public:
    // getGainDipDb: current safety gain dip in dB (<= 0), read from the processor.
    DetectionPanel (AnalysisEngine& engine, std::function<float()> getGainDipDb);
    ~DetectionPanel() override;

    void paint (juce::Graphics&) override;

    // Clicking a notch's "locked / floating" pill toggles its lock.
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    // The light stays on this long after the last detection, so short
    // detections are still visible.
    static constexpr double lightHoldSec = 0.4;

private:
    void timerCallback() override;
    juce::String describe() const;   // text summary used to detect changes

    AnalysisEngine& analysis;
    std::function<float()> gainDipDb;
    float dipDb = 0.0f;
    DetectionSnapshot snap;
    double lastFeedbackSec = -100.0;
    bool lightOn = false;
    juce::String lastDescription;

    // Where each notch's lock pill was drawn (empty if not shown).
    std::array<juce::Rectangle<int>, AnalysisEngine::numSlots> lockPills {};
    int slotAt (juce::Point<int> p) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DetectionPanel)
};

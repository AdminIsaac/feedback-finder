#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "Plugin/AnalysisEngine.h"
#include "DSP/NotchFilterBank.h"

// Draws the live spectrum on a log-frequency axis (20 Hz to 20 kHz).
//
// Kept light for integrated graphics:
//  - redraws at most 30 times per second, and only when a new frame arrived
//  - one point per pixel column (not per FFT bin)
//  - the grid is drawn once into a cached image
//  - no gradients and no shadows
class SpectrumDisplay : public juce::Component,
                        private juce::Timer
{
public:
    explicit SpectrumDisplay (AnalysisEngine& engine);
    ~SpectrumDisplay() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr float minFreq = 20.0f;
    static constexpr float maxFreq = 20000.0f;
    static constexpr float minDb   = -100.0f;
    static constexpr float maxDb   = 0.0f;

    float freqToX (float hz) const noexcept;
    float dbToY (float db) const noexcept;

private:
    void timerCallback() override;
    void rebuildColumnMap();
    void rebuildGrid();

    AnalysisEngine& analysis;

    std::vector<float> rawDb;      // newest spectrum (bins)
    std::vector<float> columnDb;   // smoothed, one value per pixel column
    uint32_t lastFrame = 0;
    double sampleRate = 48000.0;
    double mappedSampleRate = 0.0;

    // For each pixel column: which FFT bins it covers.
    struct Column { int firstBin, lastBin; float frac; };
    std::vector<Column> columns;

    juce::Image gridImage;
    juce::Path spectrumPath;
    DetectionSnapshot detections;   // drawn as markers on top of the spectrum

    // Combined notch response, recalculated only when the notches change.
    void rebuildNotchCurve();
    juce::Path notchPath;
    juce::Path emergencyPath;       // parts of the curve deeper than the normal max (drawn in orange-red)
    std::array<NotchInfo, ff::NotchPlanner::numSlots> curveNotches {};
    float curveQ = 0.0f;
    float curveMaxDepthDb = -12.0f;
    int curveWidth = 0;
    float notchDbToY (float db) const noexcept;
    static constexpr float notchRangeDb = 36.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SpectrumDisplay)
};

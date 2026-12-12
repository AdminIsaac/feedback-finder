#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include <functional>
#include <vector>

// Closed-loop "strong feedback" simulator.
//
//   mic      = source + room (speaker output, 10 ms ago)
//   preamp   = mic, optionally hard-clipped (an overloaded input)
//   speaker  = tanh (plugin (preamp))   (amplifier clipping)
//
// The room is a little broadband reflection plus two resonances (2480 Hz
// and 790 Hz, Q 15). Each scenario says how the loop gain moves over time,
// for example a slow push, a sudden fader jump or a very hot system.
namespace StressSim
{
    struct Scenario
    {
        juce::String name, description;
        double seconds = 30.0;
        std::function<double (double)> loopGain;   // loop gain at time t (1.0 = edge of howling at a resonance)
        float  preampClip = 0.0f;                   // > 0: input hard-clips at this level
        double driftHz = 0.0;                       // resonance 1 wanders +/- this much...
        double driftPeriodSec = 12.0;               // ...with this period (a moving mic / singer)
        bool   music = false;                       // source is music instead of speech-like noise
        double eventSec = -1.0;                     // time of a sudden change (for "time to control")
        double baselineEndSec = 2.0;                // level before this time = "normal" level
    };

    struct Options
    {
        bool  withPlugin = true;
        int   mode = 0;                  // 0 Ring-out, 1 Live
        float maxDepthDb = -12.0f;
        float emergencyDepthDb = -32.0f;
        bool  gainDip = false;
        bool  printProgress = false;
        float debugHz = 0.0f;            // > 0: print the detector's tests for the peak nearest this
        juce::File outWav;
    };

    struct NotchResult { float freqHz, depthDb, q; bool locked; };

    struct Result
    {
        float baselineDb = -200.0f;   // RMS before baselineEndSec
        float peakDb = -200.0f;       // loudest 50 ms window after baselineEndSec
        float howlSec = 0.0f;         // total time more than 10 dB above baseline
        float settleSec = -1.0f;      // after eventSec: time until it stays within 6 dB of baseline (-1 = never)
        float controlSec = -1.0f;     // after eventSec: time until it is first back within 6 dB for 0.5 s (-1 = never)
        float finalDb = -200.0f;      // RMS of the last 3 s
        float firstNotchSec = -1.0f;
        float maxGainDipDb = 0.0f;
        float finalGainDipDb = 0.0f;  // gain dip at the very end (should be back to 0)
        float deepestEverDb = 0.0f;   // deepest any notch went during the run
        int   beyondNormalAtEnd = 0;  // notches still deeper than the normal max at the end
        float musicLossDb = 0.0f;     // average broadband loss of the final notches (how much music is lost)
        int   falseNotches = 0;       // notches far from both room resonances
        std::vector<NotchResult> notches;
    };

    std::vector<Scenario> scenarios();
    Result run (const Scenario& sc, const Options& opt);

    // Prints a table of all scenarios, without and with the plugin.
    int command (const juce::StringArray& args, const juce::File& outDir);
}

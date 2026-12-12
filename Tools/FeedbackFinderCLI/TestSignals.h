#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

// Synthetic test material for tuning the detector.
namespace TestSignals
{
    // Fake feedback: low background noise, then from t = 1 s a pure sine that
    // grows by 8 dB/s from -50 dBFS until it reaches -6 dBFS. 8 s long.
    juce::AudioBuffer<float> growingFeedback (double sampleRate, float freqHz, float onsetSec = 1.0f);

    // Musical notes that must NOT trigger: sung notes with vibrato, decaying
    // keyboard notes and steady organ notes, all with harmonics. 18 s long.
    juce::AudioBuffer<float> musicalNotes (double sampleRate);

    // Music-like material (random chords, bass, loud noise) with a growing
    // sine underneath, starting at t = 3 s. 12 s long.
    juce::AudioBuffer<float> sineInMusic (double sampleRate, float freqHz, float onsetSec = 3.0f);

    // A church-band style mix: bass, sustained pads, a small choir with
    // vibrato, a piano with long reverb tails and a nearly pure flute melody
    // (some notes held straight with no vibrato). -26 dBFS RMS. No feedback.
    juce::AudioBuffer<float> musicBed (double sampleRate, double seconds, int seed);

    // Pink noise at the given RMS level, mono.
    juce::AudioBuffer<float> pinkNoise (double sampleRate, double seconds, float rmsDb, int seed);

    bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& buffer, double sampleRate);

    // Reads any WAV/AIFF file and mixes it down to mono.
    bool readMono (const juce::File& file, juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error);
}

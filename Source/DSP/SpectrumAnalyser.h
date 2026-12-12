#pragma once

#include <juce_dsp/juce_dsp.h>
#include <vector>

// Turns a stream of samples into magnitude spectra (in dBFS).
//
// - 4096-point FFT with a Hann window.
// - A new frame every `hopSize` samples (1024 by default = 75 % overlap).
//   At 48 kHz that's ~47 frames/s, with bins every 11.7 Hz.
// - A full-scale sine wave reads close to 0 dB at its peak bin.
//
// This class knows nothing about the plugin, so the command-line test tool
// (stage 3) can use exactly the same analysis code.
//
// It isn't real-time safe to construct (it allocates), but process() never
// allocates. In the plugin it runs on a background thread, not the audio thread.
class SpectrumAnalyser
{
public:
    static constexpr int fftOrder = 12;
    static constexpr int fftSize  = 1 << fftOrder;   // 4096
    static constexpr int numBins  = fftSize / 2 + 1; // 2049 (0 Hz .. Nyquist)

    explicit SpectrumAnalyser (int hopSize = 1024)
        : hop (hopSize),
          fft (fftOrder),
          ring ((size_t) fftSize, 0.0f),
          window ((size_t) fftSize),
          fftData ((size_t) fftSize * 2, 0.0f),
          magnitudesDb ((size_t) numBins, -200.0f)
    {
        juce::dsp::WindowingFunction<float>::fillWindowingTables (
            window.data(), (size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false);

        float sum = 0.0f;
        for (auto w : window)
            sum += w;

        // Single-sided amplitude correction for the window.
        amplitudeScale = 2.0f / sum;
    }

    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        std::fill (magnitudesDb.begin(), magnitudesDb.end(), -200.0f);
        writePos = 0;
        samplesSinceFrame = 0;
    }

    int getHopSize() const noexcept { return hop; }

    // Feed samples. Each time a new spectrum is ready, onFrame(const float* dB)
    // is called with numBins values.
    template <typename FrameCallback>
    void process (const float* samples, int numSamples, FrameCallback&& onFrame)
    {
        for (int i = 0; i < numSamples; ++i)
        {
            ring[(size_t) writePos] = samples[i];
            writePos = (writePos + 1) & (fftSize - 1);

            if (++samplesSinceFrame >= hop)
            {
                samplesSinceFrame = 0;
                computeFrame();
                onFrame (magnitudesDb.data());
            }
        }
    }

    const std::vector<float>& getLatestDb() const noexcept { return magnitudesDb; }

private:
    void computeFrame()
    {
        // Unroll the ring buffer (oldest sample first) and apply the window.
        for (int i = 0; i < fftSize; ++i)
            fftData[(size_t) i] = ring[(size_t) ((writePos + i) & (fftSize - 1))] * window[(size_t) i];

        std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);

        fft.performFrequencyOnlyForwardTransform (fftData.data(), true);

        for (int b = 0; b < numBins; ++b)
        {
            const float amp = fftData[(size_t) b] * amplitudeScale;
            magnitudesDb[(size_t) b] = 20.0f * std::log10 (juce::jmax (amp, 1.0e-10f));
        }
    }

    const int hop;
    juce::dsp::FFT fft;
    std::vector<float> ring, window, fftData, magnitudesDb;
    float amplitudeScale = 1.0f;
    int writePos = 0;
    int samplesSinceFrame = 0;
};

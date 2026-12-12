#pragma once

#include <array>
#include <cmath>
#include <algorithm>

// Up to 8 narrow peaking-cut filters (RBJ "peaking EQ" biquads), applied to
// every channel. Real-time safe: no allocation, no locks.
//
// Click-free:
//  - Gain (dB), frequency and Q glide smoothly towards their targets.
//    Coefficients are recalculated every 32 samples.
//  - If a slot's target frequency jumps a long way (a notch replaced by
//    another), the old notch fades out to 0 dB first, the frequency jumps
//    while the filter is silent, then the new notch fades in. It never sweeps.
//
// Safety:
//  - Gains are clamped to <= 0 dB. A peaking filter with negative gain only
//    ever cuts, so this bank can never make anything louder.
//  - A slot at 0 dB is bypassed completely.
namespace ff
{

class NotchFilterBank
{
public:
    static constexpr int numSlots    = 8;
    static constexpr int maxChannels = 2;
    static constexpr int subBlock    = 32;

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        const double blocksPerSec = sampleRate / subBlock;
        gainCoef = (float) (1.0 - std::exp (-1.0 / (0.060 * blocksPerSec)));   // ~60 ms
        freqCoef = (float) (1.0 - std::exp (-1.0 / (0.050 * blocksPerSec)));   // ~50 ms
        qCoef    = (float) (1.0 - std::exp (-1.0 / (0.100 * blocksPerSec)));   // ~100 ms
        reset();
    }

    void reset()
    {
        for (auto& s : slots)
        {
            s = Slot {};
        }
        curQ = targetQ;
        counter = 0;
    }

    // depthDb <= 0. 0 means "off".
    void setTarget (int slot, float freqHz, float depthDb) noexcept
    {
        auto& s = slots[(size_t) slot];
        s.targetF = std::clamp (freqHz, 20.0f, (float) (sampleRate * 0.45));
        s.targetG = std::clamp (depthDb, -48.0f, 0.0f);
    }

    void setQ (float q) noexcept { targetQ = std::clamp (q, 1.0f, 100.0f); }

    // Current (smoothed) gain of a slot, for testing.
    float getCurrentGainDb (int slot) const noexcept { return slots[(size_t) slot].curG; }

    void process (float* const* channels, int numChannels, int numSamples) noexcept
    {
        numChannels = std::min (numChannels, maxChannels);
        int pos = 0;

        while (pos < numSamples)
        {
            if (counter == 0)
                updateSmoothing();

            const int n = std::min (numSamples - pos, subBlock - counter);

            for (auto& s : slots)
            {
                if (! s.enabled)
                    continue;

                for (int ch = 0; ch < numChannels; ++ch)
                {
                    float* x = channels[ch] + pos;
                    double z1 = s.z1[(size_t) ch], z2 = s.z2[(size_t) ch];

                    for (int i = 0; i < n; ++i)
                    {
                        // Transposed direct form II, in double for accuracy
                        // with very narrow, low-frequency notches.
                        const double in  = x[i];
                        const double out = s.b0 * in + z1;
                        z1 = s.b1 * in - s.a1 * out + z2;
                        z2 = s.b2 * in - s.a2 * out;
                        x[i] = (float) out;
                    }

                    s.z1[(size_t) ch] = z1;
                    s.z2[(size_t) ch] = z2;
                }
            }

            pos += n;
            counter = (counter + n) % subBlock;
        }
    }

    // Magnitude in dB of one peaking-cut filter at frequency f (for drawing).
    static float responseDb (float f, float centreHz, float gainDb, float q, double sr)
    {
        if (gainDb >= -0.001f)
            return 0.0f;

        double b0, b1, b2, a1, a2;
        coefficients (centreHz, gainDb, q, sr, b0, b1, b2, a1, a2);

        const double w = 2.0 * 3.14159265358979323846 * f / sr;
        const double c1 = std::cos (w), s1 = std::sin (w), c2 = std::cos (2 * w), s2 = std::sin (2 * w);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
        const double dr = 1.0 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
        const double mag2 = (nr * nr + ni * ni) / (dr * dr + di * di);
        return (float) (10.0 * std::log10 (std::max (mag2, 1.0e-12)));
    }

private:
    struct Slot
    {
        float targetF = 1000.0f, targetG = 0.0f;
        float curF = 1000.0f, curG = 0.0f;
        bool enabled = false;
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
        std::array<double, maxChannels> z1 {}, z2 {};
    };

    static void coefficients (float f, float gainDb, float q, double sr,
                              double& b0, double& b1, double& b2, double& a1, double& a2)
    {
        const double A     = std::pow (10.0, gainDb / 40.0);
        const double w0    = 2.0 * 3.14159265358979323846 * f / sr;
        const double alpha = std::sin (w0) / (2.0 * q);
        const double cw    = std::cos (w0);
        const double a0    = 1.0 + alpha / A;

        b0 = (1.0 + alpha * A) / a0;
        b1 = (-2.0 * cw) / a0;
        b2 = (1.0 - alpha * A) / a0;
        a1 = (-2.0 * cw) / a0;
        a2 = (1.0 - alpha / A) / a0;
    }

    void updateSmoothing() noexcept
    {
        curQ += (targetQ - curQ) * qCoef;

        for (auto& s : slots)
        {
            float gainTarget = s.targetG;
            const float jump = std::abs (std::log (s.targetF / s.curF));

            if (jump > 0.01f)          // more than 1 % away
            {
                if (s.curG < -0.05f)
                    gainTarget = 0.0f; // fade out first...
                else
                    s.curF = s.targetF; // ...then jump while silent
            }
            else
            {
                s.curF *= std::exp (std::log (s.targetF / s.curF) * freqCoef);
            }

            s.curG += (gainTarget - s.curG) * gainCoef;
            s.curG = std::min (s.curG, 0.0f);

            if (gainTarget == 0.0f && s.curG > -0.01f)
            {
                if (s.enabled)
                {
                    s.enabled = false;
                    s.z1 = {};
                    s.z2 = {};
                }
                s.curG = 0.0f;
                continue;
            }

            s.enabled = true;
            coefficients (s.curF, s.curG, curQ, sampleRate, s.b0, s.b1, s.b2, s.a1, s.a2);
        }
    }

    double sampleRate = 48000.0;
    std::array<Slot, numSlots> slots {};
    float targetQ = 40.0f, curQ = 40.0f;
    float gainCoef = 0.05f, freqCoef = 0.05f, qCoef = 0.02f;
    int counter = 0;
};

} // namespace ff

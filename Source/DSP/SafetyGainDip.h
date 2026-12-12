#pragma once

#include <algorithm>
#include <cmath>

// Last-resort safety gain dip (OFF by default).
//
// While a runaway howl is being fought, the whole signal is turned down by
// up to maxDipDb (6 dB). This buys time while the notches deepen. It goes
// down quickly (~30 ms) and comes back slowly (~1.5 s) once the emergency is
// over, so it sounds like a gentle duck, not a click or a pump.
// Real-time safe; gain is always <= 1 (never boosts).
namespace ff
{

class SafetyGainDip
{
public:
    static constexpr float maxDipDb = 6.0f;

    void prepare (double sampleRate)
    {
        attackCoef  = (float) (1.0 - std::exp (-1.0 / (0.010 * sampleRate)));   // ~30 ms to full dip
        releaseCoef = (float) (1.0 - std::exp (-1.0 / (0.400 * sampleRate)));   // ~1.5 s back to 0 dB
        gain = 1.0f;
    }

    void setActive (bool shouldDip) noexcept { active = shouldDip; }

    float getCurrentDb() const noexcept { return 20.0f * std::log10 (std::max (gain, 1.0e-6f)); }

    void process (float* const* channels, int numChannels, int numSamples) noexcept
    {
        const float target = active ? dipGain : 1.0f;
        if (! active && gain > 0.9999f)
        {
            gain = 1.0f;
            return;   // nothing to do
        }

        const float coef = target < gain ? attackCoef : releaseCoef;
        for (int i = 0; i < numSamples; ++i)
        {
            gain += (target - gain) * coef;
            for (int ch = 0; ch < numChannels; ++ch)
                channels[ch][i] *= gain;
        }
        gain = std::min (gain, 1.0f);
    }

private:
    static constexpr float dipGain = 0.50118723f;   // -6 dB
    bool  active = false;
    float gain = 1.0f;
    float attackCoef = 0.002f, releaseCoef = 0.00005f;
};

} // namespace ff

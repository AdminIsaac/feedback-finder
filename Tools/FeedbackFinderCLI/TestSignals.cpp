#include "TestSignals.h"

namespace
{
    constexpr double twoPi = juce::MathConstants<double>::twoPi;

    float dbToGain (float db) { return std::pow (10.0f, db / 20.0f); }

    // Adds pink noise at the given RMS level (dBFS).
    void addPinkNoise (juce::AudioBuffer<float>& buf, float rmsDb, int seed)
    {
        juce::Random rng (seed);
        const int n = buf.getNumSamples();
        std::vector<float> tmp ((size_t) n);

        float b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;  // Paul Kellet's filter
        double sumSq = 0.0;

        for (int i = 0; i < n; ++i)
        {
            const float w = rng.nextFloat() * 2.0f - 1.0f;
            b0 = 0.99886f * b0 + w * 0.0555179f;
            b1 = 0.99332f * b1 + w * 0.0750759f;
            b2 = 0.96900f * b2 + w * 0.1538520f;
            b3 = 0.86650f * b3 + w * 0.3104856f;
            b4 = 0.55000f * b4 + w * 0.5329522f;
            b5 = -0.7616f * b5 - w * 0.0168980f;
            const float pink = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362f;
            b6 = w * 0.115926f;
            tmp[(size_t) i] = pink;
            sumSq += (double) pink * pink;
        }

        const float scale = dbToGain (rmsDb) / (float) std::sqrt (sumSq / juce::jmax (1, n));
        auto* out = buf.getWritePointer (0);
        for (int i = 0; i < n; ++i)
            out[i] += tmp[(size_t) i] * scale;
    }

    enum class Envelope { Sustain, Decay };

    struct Note
    {
        double startSec, durSec;
        double f0;
        float  amp;                      // peak amplitude of the fundamental
        int    numHarmonics;
        float  harmonicRolloff;          // harmonic n has amplitude amp * n^-rolloff
        Envelope env = Envelope::Sustain;
        double decayTau = 0.6;           // seconds, for Envelope::Decay
        double vibratoCents = 0.0;
        double vibratoHz = 5.5;
        double inharmonicity = 0.0;      // piano-like stretch (B coefficient)
        const float* harmonicAmps = nullptr;  // optional explicit amplitudes (organ drawbars)
    };

    void addNote (juce::AudioBuffer<float>& buf, double sr, const Note& note)
    {
        auto* out = buf.getWritePointer (0);
        const int start = (int) (note.startSec * sr);
        const int len   = (int) (note.durSec * sr);
        const int end   = juce::jmin (buf.getNumSamples(), start + len);

        for (int h = 1; h <= note.numHarmonics; ++h)
        {
            const float hAmp = note.harmonicAmps != nullptr ? note.amp * note.harmonicAmps[h - 1]
                                                            : note.amp * std::pow ((float) h, -note.harmonicRolloff);
            const double stretch = std::sqrt (1.0 + note.inharmonicity * h * h);
            const double fh = note.f0 * h * stretch;
            if (fh >= sr * 0.45)
                break;

            double phase = 0.0;
            for (int i = start; i < end; ++i)
            {
                const double t = (i - start) / sr;

                // Vibrato fades in after 0.25 s, like a singer.
                double vib = 1.0;
                if (note.vibratoCents > 0.0)
                {
                    const double depth = note.vibratoCents * juce::jlimit (0.0, 1.0, (t - 0.25) / 0.3);
                    vib = std::pow (2.0, depth / 1200.0 * std::sin (twoPi * note.vibratoHz * t));
                }

                phase += twoPi * fh * vib / sr;

                double env = juce::jmin (1.0, t / 0.02);                     // 20 ms attack
                if (note.env == Envelope::Decay)
                    env *= std::exp (-t / note.decayTau);
                env *= juce::jmin (1.0, (note.durSec - t) / 0.08);            // 80 ms release

                out[i] += (float) (hAmp * env * std::sin (phase));
            }
        }
    }

    juce::AudioBuffer<float> makeBuffer (double sr, double seconds)
    {
        juce::AudioBuffer<float> b (1, (int) (sr * seconds));
        b.clear();
        return b;
    }
}

namespace TestSignals
{

juce::AudioBuffer<float> growingFeedback (double sr, float freqHz, float onsetSec)
{
    auto buf = makeBuffer (sr, 8.0);
    addPinkNoise (buf, -65.0f, 1);

    auto* out = buf.getWritePointer (0);
    double phase = 0.0;
    for (int i = (int) (onsetSec * sr); i < buf.getNumSamples(); ++i)
    {
        const double t = i / sr - onsetSec;
        const float levelDb = juce::jmin (-6.0f, -50.0f + 8.0f * (float) t);
        phase += twoPi * freqHz / sr;
        out[i] += dbToGain (levelDb) * (float) std::sin (phase);
    }
    return buf;
}

juce::AudioBuffer<float> musicalNotes (double sr)
{
    auto buf = makeBuffer (sr, 18.0);
    addPinkNoise (buf, -65.0f, 2);

    // Sung notes: vibrato +/-40 cents, rich harmonics, held 2 s each.
    const double sung[] = { 220.0, 277.18, 329.63 };
    for (int i = 0; i < 3; ++i)
    {
        Note n { 0.2 + i * 2.0, 1.9, sung[i], 0.25f, 12, 1.0f };
        n.vibratoCents = 40.0;
        addNote (buf, sr, n);
    }

    // Keyboard notes: decaying, slightly inharmonic, no vibrato.
    const double keys[] = { 261.63, 392.0, 523.25 };
    for (int i = 0; i < 3; ++i)
    {
        Note n { 6.2 + i * 2.0, 1.9, keys[i], 0.3f, 10, 1.5f, Envelope::Decay, 0.7 };
        n.inharmonicity = 0.0004;
        addNote (buf, sr, n);
    }

    // Organ notes: steady level, steady pitch, no vibrato. The hardest case;
    // only the harmonic check tells these apart from feedback.
    static const float drawbars[] = { 1.0f, 0.7f, 0.5f, 0.35f, 0.25f, 0.15f };
    const double organ[] = { 440.0, 587.33 };
    for (int i = 0; i < 2; ++i)
    {
        Note n { 12.2 + i * 2.9, 2.8, organ[i], 0.2f, 6, 0.0f };
        n.harmonicAmps = drawbars;
        addNote (buf, sr, n);
    }

    return buf;
}

juce::AudioBuffer<float> sineInMusic (double sr, float freqHz, float onsetSec)
{
    auto buf = makeBuffer (sr, 12.0);
    addPinkNoise (buf, -40.0f, 3);

    // C major scale, 2 octaves
    const double scale[] = { 196.0, 220.0, 246.94, 261.63, 293.66, 329.63, 349.23, 392.0,
                             440.0, 493.88, 523.25, 587.33, 659.25, 698.46, 783.99 };
    juce::Random rng (42);

    for (double t = 0.0; t < 12.0; t += 0.5)
    {
        // Bass note
        Note bass { t, 0.5, scale[rng.nextInt (4)] / 2.0, 0.15f, 8, 1.2f, Envelope::Decay, 0.35 };
        addNote (buf, sr, bass);

        // 3-note chord
        for (int k = 0; k < 3; ++k)
        {
            Note n { t, 0.5, scale[rng.nextInt (15)], 0.08f, 8, 1.3f, Envelope::Decay, 0.4 };
            addNote (buf, sr, n);
        }
    }

    auto* out = buf.getWritePointer (0);
    double phase = 0.0;
    for (int i = (int) (onsetSec * sr); i < buf.getNumSamples(); ++i)
    {
        const double t = i / sr - onsetSec;
        const float levelDb = juce::jmin (-10.0f, -45.0f + 6.0f * (float) t);
        phase += twoPi * freqHz / sr;
        out[i] += dbToGain (levelDb) * (float) std::sin (phase);
    }

    // Keep peaks below 0 dBFS.
    const float peak = buf.getMagnitude (0, buf.getNumSamples());
    if (peak > 0.95f)
        buf.applyGain (0.95f / peak);

    return buf;
}

juce::AudioBuffer<float> musicBed (double sr, double seconds, int seed)
{
    auto buf = makeBuffer (sr, seconds);
    addPinkNoise (buf, -55.0f, seed);
    juce::Random rng (seed);

    // G - D - Em - C, two seconds per chord.
    const double chords[4][3] = { { 196.00, 246.94, 293.66 }, { 146.83, 185.00, 220.00 },
                                  { 164.81, 196.00, 246.94 }, { 130.81, 164.81, 196.00 } };
    const double melody[] = { 587.33, 659.25, 739.99, 783.99, 880.00, 987.77, 1174.66 };
    static const float fluteAmps[] = { 1.0f, 0.12f, 0.05f, 0.02f };
    static const float padAmps[]   = { 1.0f, 0.5f, 0.35f, 0.2f, 0.15f, 0.1f, 0.06f, 0.04f };

    int bar = 0;
    for (double t = 0.0; t < seconds; t += 2.0, ++bar)
    {
        const auto& c = chords[bar % 4];

        // Bass
        addNote (buf, sr, { t, 2.0, c[0] / 2.0, 0.12f, 8, 1.4f, Envelope::Decay, 0.9 });

        for (int k = 0; k < 3; ++k)
        {
            // Pad (sustained, steady: like a keyboard pad or organ)
            Note pad { t, 2.05, c[k], 0.04f, 8, 0.0f };
            pad.harmonicAmps = padAmps;
            addNote (buf, sr, pad);

            // Choir: two slightly detuned voices per chord tone, an octave up, with vibrato
            for (int v = 0; v < 2; ++v)
            {
                Note voice { t + 0.03 * v, 1.95, c[k] * 2.0 * std::pow (2.0, (v == 0 ? -6.0 : 6.0) / 1200.0),
                             0.035f, 10, 1.1f };
                voice.vibratoCents = 25.0;
                voice.vibratoHz = 5.0 + 0.4 * v + 0.2 * k;
                addNote (buf, sr, voice);
            }
        }

        // Piano chord with a long reverb-like tail
        for (int k = 0; k < 3; ++k)
        {
            Note keys { t, 2.0, c[k] * 2.0, 0.05f, 10, 1.4f, Envelope::Decay, 1.5 };
            keys.inharmonicity = 0.0003;
            addNote (buf, sr, keys);
        }

        // Flute melody: nearly pure tones. Every other bar one long straight
        // note (no vibrato), the hardest case of all.
        if (bar % 2 == 0)
        {
            Note flute { t + 0.1, 1.8, melody[rng.nextInt (7)], 0.09f, 4, 0.0f };
            flute.harmonicAmps = fluteAmps;
            addNote (buf, sr, flute);
        }
        else
        {
            for (int k = 0; k < 4; ++k)
            {
                Note flute { t + 0.5 * k, 0.48, melody[rng.nextInt (7)], 0.09f, 4, 0.0f };
                flute.harmonicAmps = fluteAmps;
                flute.vibratoCents = 12.0;
                addNote (buf, sr, flute);
            }
        }
    }

    // Normalise to -26 dBFS RMS, a typical live mix level before the PA.
    const float rms = buf.getRMSLevel (0, 0, buf.getNumSamples());
    if (rms > 0.0f)
        buf.applyGain (dbToGain (-26.0f) / rms);

    return buf;
}

juce::AudioBuffer<float> pinkNoise (double sr, double seconds, float rmsDb, int seed)
{
    auto buf = makeBuffer (sr, seconds);
    addPinkNoise (buf, rmsDb, seed);
    return buf;
}

bool writeWav (const juce::File& file, const juce::AudioBuffer<float>& buffer, double sampleRate)
{
    file.deleteFile();
    std::unique_ptr<juce::FileOutputStream> stream (file.createOutputStream());
    if (stream == nullptr)
        return false;

    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> writer (
        wav.createWriterFor (stream.get(), sampleRate, (unsigned int) buffer.getNumChannels(), 24, {}, 0));
    if (writer == nullptr)
        return false;

    stream.release();  // the writer owns the stream now
    return writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
}

bool readMono (const juce::File& file, juce::AudioBuffer<float>& out, double& sampleRate, juce::String& error)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Could not open " + file.getFullPathName() + " (missing, or not a WAV/AIFF file)";
        return false;
    }

    const int numCh = (int) reader->numChannels;
    const int len   = (int) reader->lengthInSamples;
    juce::AudioBuffer<float> tmp (numCh, len);
    reader->read (&tmp, 0, len, 0, true, true);

    out.setSize (1, len);
    out.clear();
    for (int ch = 0; ch < numCh; ++ch)
        out.addFrom (0, 0, tmp, ch, 0, len, 1.0f / (float) numCh);

    sampleRate = reader->sampleRate;
    return true;
}

} // namespace TestSignals

#include "Plugin/SpectrumDisplay.h"

namespace
{
    const juce::Colour backgroundColour (0xff15181c);
    const juce::Colour gridColour       (0xff2c323a);
    const juce::Colour labelColour      (0xff7d8794);
    const juce::Colour lineColour       (0xff4fc3f7);
}

SpectrumDisplay::SpectrumDisplay (AnalysisEngine& engine)
    : analysis (engine),
      rawDb ((size_t) SpectrumAnalyser::numBins, -200.0f)
{
    setOpaque (true);
    startTimerHz (30);
}

SpectrumDisplay::~SpectrumDisplay()
{
    stopTimer();
}

float SpectrumDisplay::freqToX (float hz) const noexcept
{
    const float norm = std::log (hz / minFreq) / std::log (maxFreq / minFreq);
    return norm * (float) getWidth();
}

float SpectrumDisplay::dbToY (float db) const noexcept
{
    return juce::jmap (db, maxDb, minDb, 0.0f, (float) getHeight());
}

void SpectrumDisplay::resized()
{
    columnDb.assign ((size_t) juce::jmax (1, getWidth()), minDb);
    rebuildColumnMap();
    rebuildGrid();
}

void SpectrumDisplay::rebuildColumnMap()
{
    const int w = getWidth();
    columns.resize ((size_t) juce::jmax (0, w));
    mappedSampleRate = sampleRate;

    const double binHz = sampleRate / SpectrumAnalyser::fftSize;
    const double ratio = maxFreq / minFreq;

    for (int x = 0; x < w; ++x)
    {
        const double f0 = minFreq * std::pow (ratio, (double) x / w);
        const double f1 = minFreq * std::pow (ratio, (double) (x + 1) / w);
        const double b0 = f0 / binHz;
        const double b1 = f1 / binHz;

        Column c;
        c.firstBin = (int) std::ceil (b0);
        c.lastBin  = (int) std::floor (b1);
        c.frac     = (float) (b0 - std::floor (b0));

        if (c.lastBin < c.firstBin)           // column narrower than one bin:
        {                                     // interpolate between two bins
            c.firstBin = (int) std::floor (b0);
            c.lastBin  = -1;
        }

        c.firstBin = juce::jlimit (0, SpectrumAnalyser::numBins - 2, c.firstBin);
        c.lastBin  = juce::jmin (c.lastBin, SpectrumAnalyser::numBins - 1);
        columns[(size_t) x] = c;
    }
}

void SpectrumDisplay::rebuildGrid()
{
    const int w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0)
        return;

    gridImage = juce::Image (juce::Image::RGB, w, h, true);
    juce::Graphics g (gridImage);
    g.fillAll (backgroundColour);
    g.setFont (juce::FontOptions (11.0f));

    // Frequency lines
    const float freqs[] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
    const char* labels[] = { "50", "100", "200", "500", "1k", "2k", "5k", "10k" };

    for (size_t i = 0; i < std::size (freqs); ++i)
    {
        const float x = freqToX (freqs[i]);
        g.setColour (gridColour);
        g.drawVerticalLine ((int) x, 0.0f, (float) h);
        g.setColour (labelColour);
        g.drawText (labels[i], (int) x + 3, h - 16, 40, 14, juce::Justification::left);
    }

    // Level lines every 20 dB
    for (float db = maxDb - 20.0f; db > minDb; db -= 20.0f)
    {
        const float y = dbToY (db);
        g.setColour (gridColour);
        g.drawHorizontalLine ((int) y, 0.0f, (float) w);
        g.setColour (labelColour);
        g.drawText (juce::String ((int) db) + " dB", 4, (int) y + 2, 50, 14, juce::Justification::left);
    }
}

void SpectrumDisplay::timerCallback()
{
    const uint32_t frame = analysis.getLatestSpectrum (rawDb, sampleRate);
    if (frame == lastFrame || columns.empty())
        return;
    lastFrame = frame;

    detections = analysis.getDetections();

    bool notchesChanged = ! exactlyEqual (detections.q, curveQ) || curveWidth != getWidth()
                          || ! exactlyEqual (detections.maxDepthDb, curveMaxDepthDb);
    for (size_t i = 0; i < curveNotches.size() && ! notchesChanged; ++i)
    {
        const auto& a = curveNotches[i];
        const auto& b = detections.notches[i];
        notchesChanged = a.active != b.active || ! exactlyEqual (a.freqHz, b.freqHz)
                         || ! exactlyEqual (a.depthDb, b.depthDb);
    }
    if (notchesChanged)
        rebuildNotchCurve();

    if (! exactlyEqual (sampleRate, mappedSampleRate))
        rebuildColumnMap();

    for (size_t x = 0; x < columns.size(); ++x)
    {
        const auto& c = columns[x];
        float v;

        if (c.lastBin < 0)
        {
            const float a = rawDb[(size_t) c.firstBin];
            const float b = rawDb[(size_t) c.firstBin + 1];
            v = a + (b - a) * c.frac;
        }
        else
        {
            v = rawDb[(size_t) c.firstBin];
            for (int b = c.firstBin + 1; b <= c.lastBin; ++b)
                v = juce::jmax (v, rawDb[(size_t) b]);
        }

        // Fast rise, slower fall: easier to read and less flicker.
        float& d = columnDb[x];
        d = v > d ? v : d + (v - d) * 0.25f;
    }

    // Build the path here (once per frame), not in paint().
    const float h = (float) getHeight();
    spectrumPath.clear();
    spectrumPath.preallocateSpace ((int) columns.size() * 3 + 12);
    spectrumPath.startNewSubPath (0.0f, h);

    for (size_t x = 0; x < columns.size(); ++x)
        spectrumPath.lineTo ((float) x, juce::jlimit (0.0f, h, dbToY (columnDb[x])));

    spectrumPath.lineTo ((float) columns.size(), h);
    spectrumPath.closeSubPath();

    repaint();
}

float SpectrumDisplay::notchDbToY (float db) const noexcept
{
    // The notch curve uses its own scale in the top 45 % of the display:
    // 0 dB at the top line, -36 dB at 45 % height.
    return 16.0f + (-db / notchRangeDb) * (float) getHeight() * 0.45f;
}

void SpectrumDisplay::rebuildNotchCurve()
{
    curveNotches = detections.notches;
    curveQ = detections.q;
    curveMaxDepthDb = detections.maxDepthDb;
    curveWidth = getWidth();
    notchPath.clear();
    emergencyPath.clear();

    bool any = false;
    for (const auto& n : curveNotches)
        any |= n.active && n.depthDb < -0.01f;
    if (! any || getWidth() <= 0)
        return;

    const double ratio = maxFreq / minFreq;
    bool inEmergency = false;
    for (int x = 0; x < getWidth(); ++x)
    {
        const float f = (float) (minFreq * std::pow (ratio, (double) x / getWidth()));
        float db = 0.0f;
        for (const auto& n : curveNotches)
            if (n.active)
                db += ff::NotchFilterBank::responseDb (f, n.freqHz, n.depthDb, curveQ, sampleRate);

        const float y = notchDbToY (juce::jmax (db, -notchRangeDb));
        if (x == 0) notchPath.startNewSubPath (0.0f, y);
        else        notchPath.lineTo ((float) x, y);

        // Deeper than the normal max (emergency depth): trace it again in orange-red.
        if (db < curveMaxDepthDb - 0.05f)
        {
            if (! inEmergency) emergencyPath.startNewSubPath ((float) x, y);
            else               emergencyPath.lineTo ((float) x, y);
            inEmergency = true;
        }
        else
        {
            inEmergency = false;
        }
    }
}

void SpectrumDisplay::paint (juce::Graphics& g)
{
    if (gridImage.isValid())
        g.drawImageAt (gridImage, 0, 0);
    else
        g.fillAll (backgroundColour);

    g.setColour (lineColour.withAlpha (0.18f));
    g.fillPath (spectrumPath);
    g.setColour (lineColour);
    g.strokePath (spectrumPath, juce::PathStrokeType (1.2f));

    // Notch curve (its own dB scale, top of the display).
    if (! notchPath.isEmpty())
    {
        g.setColour (juce::Colour (0xffffd54f).withAlpha (0.35f));
        g.drawHorizontalLine (16, 0.0f, (float) getWidth());
        g.setColour (juce::Colour (0xffffd54f));
        g.strokePath (notchPath, juce::PathStrokeType (1.6f));

        // Normal max depth line; anything below it is emergency depth.
        const float yMax = notchDbToY (curveMaxDepthDb);
        g.setColour (juce::Colour (0xffffd54f).withAlpha (0.25f));
        const float dashes[] = { 4.0f, 4.0f };
        g.drawDashedLine (juce::Line<float> (0.0f, yMax, (float) getWidth(), yMax), dashes, 2, 1.0f);

        if (! emergencyPath.isEmpty())
        {
            g.setColour (juce::Colour (0xffff5722));
            g.strokePath (emergencyPath, juce::PathStrokeType (2.4f));
        }
    }

    // Detection markers: red while active, orange for recent ones.
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    for (int i = 0; i < detections.numRecent; ++i)
    {
        const auto& r = detections.recent[(size_t) i];
        const bool active = detections.timeSec - r.lastSec < 0.4;
        const float x = freqToX (r.freqHz);
        const auto colour = active ? juce::Colour (0xffff3b30) : juce::Colour (0xffffa726).withAlpha (0.7f);

        g.setColour (colour);
        g.drawLine (x, 14.0f, x, (float) getHeight(), active ? 2.0f : 1.0f);

        const juce::String label = r.freqHz >= 1000.0f ? juce::String (r.freqHz / 1000.0f, 2) + "k"
                                                       : juce::String (juce::roundToInt (r.freqHz));
        g.drawText (label, juce::roundToInt (x) - 30, 0, 60, 14, juce::Justification::centred);
    }
}

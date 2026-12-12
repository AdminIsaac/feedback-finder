#include "Plugin/DetectionPanel.h"

namespace
{
    const juce::Colour panelColour (0xff15181c);
    const juce::Colour textColour  (0xffd0d6dd);
    const juce::Colour dimText     (0xff7d8794);
    const juce::Colour alarmRed    (0xffff3b30);
    const juce::Colour idleGreen   (0xff2e7d32);
    const juce::Colour frozenBlue  (0xff1e88e5);
    const juce::Colour emergencyOrange (0xffff5722);
    const juce::Colour notchYellow (0xffffd54f);

    juce::String formatHz (float hz)
    {
        return hz >= 1000.0f ? juce::String (hz / 1000.0f, 2) + " kHz"
                             : juce::String (hz, 1) + " Hz";
    }
}

DetectionPanel::DetectionPanel (AnalysisEngine& engine, std::function<float()> getGainDipDb)
    : analysis (engine), gainDipDb (std::move (getGainDipDb))
{
    setOpaque (true);
    startTimerHz (15);
}

DetectionPanel::~DetectionPanel()
{
    stopTimer();
}

juce::String DetectionPanel::describe() const
{
    juce::String s;
    s << (lightOn ? "1" : "0") << (snap.frozen ? "F" : "-") << (snap.emergencyNow ? "E" : "-")
      << juce::String (dipDb, 1) << "/" << snap.numRejectedAsMusic << "/" << juce::String (snap.emergencyMaxDepthDb, 0);
    for (int i = 0; i < snap.numRecent; ++i)
    {
        const auto& r = snap.recent[(size_t) i];
        s << "|" << juce::String (r.freqHz, 1) << ":" << juce::String (juce::roundToInt (r.levelDb))
          << ":" << juce::String ((int) (snap.timeSec - r.lastSec));
    }
    for (const auto& n : snap.notches)
        if (n.active)
            s << "#" << juce::String (n.freqHz, 1) << ":" << juce::String (n.depthDb, 1) << (n.locked ? "L" : "F")
              << (n.beyondNormal ? "!" : "");
    return s;
}

void DetectionPanel::timerCallback()
{
    snap = analysis.getDetections();
    dipDb = gainDipDb != nullptr ? gainDipDb() : 0.0f;
    if (dipDb > -0.05f)
        dipDb = 0.0f;

    if (snap.feedbackNow)
        lastFeedbackSec = snap.timeSec;
    if (snap.timeSec < lastFeedbackSec)   // engine was reset (new sample rate etc.)
        lastFeedbackSec = -100.0;

    lightOn = ! snap.frozen && (snap.timeSec - lastFeedbackSec) < lightHoldSec;

    const auto d = describe();
    if (d != lastDescription)
    {
        lastDescription = d;
        repaint();
    }
}

void DetectionPanel::paint (juce::Graphics& g)
{
    g.fillAll (panelColour);
    auto area = getLocalBounds().reduced (10);

    // ---- Warning light -----------------------------------------------------
    auto lightRow = area.removeFromTop (54);
    auto lamp = lightRow.removeFromLeft (54).reduced (6).toFloat();

    const bool emergency = snap.emergencyNow && ! snap.frozen;
    const auto lampColour = snap.frozen ? frozenBlue
                          : (emergency ? emergencyOrange : (lightOn ? alarmRed : idleGreen.darker (0.6f)));
    g.setColour (lampColour);
    g.fillEllipse (lamp);
    g.setColour (lampColour.brighter (0.6f));
    g.drawEllipse (lamp, 2.0f);

    g.setFont (juce::FontOptions (lightOn || emergency ? 20.0f : 15.0f, juce::Font::bold));
    g.setColour (emergency ? emergencyOrange : (lightOn ? alarmRed : dimText));
    g.drawText (snap.frozen ? "FROZEN" : (emergency ? "EMERGENCY!" : (lightOn ? "FEEDBACK!" : "No feedback")),
                lightRow.withTrimmedLeft (8), juce::Justification::centredLeft);

    // Status line: gain dip, or how many notches the music check removed.
    auto status = area.removeFromTop (18);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    if (dipDb < 0.0f)
    {
        g.setColour (emergencyOrange);
        g.drawText ("GAIN DIP " + juce::String (dipDb, 1) + " dB", status, juce::Justification::centredLeft);
    }
    else if (snap.numRejectedAsMusic > 0)
    {
        g.setColour (dimText);
        g.drawText ("Music check: " + juce::String (snap.numRejectedAsMusic) + " notch"
                        + (snap.numRejectedAsMusic == 1 ? "" : "es") + " removed",
                    status, juce::Justification::centredLeft);
    }

    area.removeFromTop (4);

    // ---- Recent detections -------------------------------------------------
    g.setColour (dimText);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("DETECTED (last " + juce::String ((int) AnalysisEngine::recentHoldSec) + " s)",
                area.removeFromTop (18), juce::Justification::centredLeft);
    g.drawHorizontalLine (area.getY(), (float) area.getX(), (float) area.getRight());
    area.removeFromTop (4);

    constexpr int rowH = 20;
    constexpr int maxDetectionRows = 4;
    auto detectionArea = area.removeFromTop (rowH * maxDetectionRows);

    g.setFont (juce::FontOptions (14.0f));
    if (snap.numRecent == 0)
    {
        g.setColour (dimText);
        g.drawText ("-", detectionArea.removeFromTop (rowH), juce::Justification::centredLeft);
    }

    // Most recently seen first
    std::array<int, DetectionSnapshot::maxRecent> order {};
    for (int i = 0; i < snap.numRecent; ++i) order[(size_t) i] = i;
    std::sort (order.begin(), order.begin() + snap.numRecent, [this] (int a, int b)
               { return snap.recent[(size_t) a].lastSec > snap.recent[(size_t) b].lastSec; });

    for (int k = 0; k < juce::jmin (snap.numRecent, maxDetectionRows); ++k)
    {
        const auto& r = snap.recent[(size_t) order[(size_t) k]];
        const double ago = snap.timeSec - r.lastSec;
        const bool active = ago < lightHoldSec;

        auto row = detectionArea.removeFromTop (rowH);
        g.setColour (active ? alarmRed : textColour);
        g.drawText (formatHz (r.freqHz), row.removeFromLeft (90), juce::Justification::centredLeft);
        g.setColour (dimText);
        g.drawText (juce::String (juce::roundToInt (r.levelDb)) + " dB", row.removeFromLeft (55),
                    juce::Justification::centredLeft);
        g.drawText (active ? "now" : juce::String ((int) ago) + " s ago", row, juce::Justification::centredRight);
    }

    // ---- Notches ---------------------------------------------------------------
    area.removeFromTop (10);
    g.setColour (dimText);
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("NOTCHES  max " + juce::String (juce::roundToInt (snap.maxDepthDb)) + " / "
                    + juce::String (juce::roundToInt (snap.emergencyMaxDepthDb)) + " dB  Q "
                    + juce::String (juce::roundToInt (snap.q)),
                area.removeFromTop (18), juce::Justification::centredLeft);
    g.drawHorizontalLine (area.getY(), (float) area.getX(), (float) area.getRight());
    area.removeFromTop (4);

    const juce::Colour lockedBlue (0xff64b5f6);

    g.setFont (juce::FontOptions (14.0f));
    int shown = 0;
    for (size_t i = 0; i < snap.notches.size(); ++i)
    {
        const auto& n = snap.notches[i];
        lockPills[i] = {};
        if (! n.active)
            continue;
        ++shown;

        auto row = area.removeFromTop (rowH + 2);
        g.setColour (dimText);
        g.drawText (juce::String ((int) i + 1), row.removeFromLeft (16), juce::Justification::centredLeft);
        g.setColour (textColour);
        g.drawText (formatHz (n.freqHz), row.removeFromLeft (78), juce::Justification::centredLeft);
        // Emergency depth (deeper than the normal max) in orange-red.
        g.setColour (n.beyondNormal ? emergencyOrange : notchYellow);
        g.drawText (juce::String (n.depthDb, 1) + " dB", row.removeFromLeft (58), juce::Justification::centredLeft);

        // Clickable lock pill
        auto pill = row.removeFromRight (70).reduced (0, 2);
        lockPills[i] = pill;
        g.setColour (n.locked ? lockedBlue.withAlpha (0.25f) : juce::Colour (0xff2a3038));
        g.fillRoundedRectangle (pill.toFloat(), 8.0f);
        g.setColour (n.locked ? lockedBlue : dimText);
        g.drawRoundedRectangle (pill.toFloat(), 8.0f, 1.0f);
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (n.locked ? "locked" : "floating", pill, juce::Justification::centred);
        g.setFont (juce::FontOptions (14.0f));
    }

    if (shown == 0)
    {
        g.setColour (dimText);
        g.drawText ("none", area.removeFromTop (rowH), juce::Justification::centredLeft);
    }
    else
    {
        g.setColour (dimText);
        g.setFont (juce::FontOptions (11.0f));
        g.drawText ("click locked / floating to toggle", area.removeFromTop (16), juce::Justification::centredRight);
    }
}

int DetectionPanel::slotAt (juce::Point<int> p) const
{
    for (size_t i = 0; i < lockPills.size(); ++i)
        if (! lockPills[i].isEmpty() && lockPills[i].contains (p))
            return (int) i;
    return -1;
}

void DetectionPanel::mouseDown (const juce::MouseEvent& e)
{
    if (const int slot = slotAt (e.getPosition()); slot >= 0)
        analysis.requestToggleLock (slot);
}

void DetectionPanel::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (slotAt (e.getPosition()) >= 0 ? juce::MouseCursor::PointingHandCursor
                                                  : juce::MouseCursor::NormalCursor);
}

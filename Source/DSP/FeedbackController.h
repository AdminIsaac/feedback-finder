#pragma once

#include <array>
#include <cmath>
#include <functional>
#include "DSP/SpectrumAnalyser.h"
#include "DSP/FeedbackDetector.h"
#include "DSP/NotchPlanner.h"

// Exact comparison on purpose: used only to notice "has this value changed
// at all", never to compare results of calculations.
template <typename T>
inline bool exactlyEqual (T a, T b) { return std::equal_to<T>{} (a, b); }

// The complete "brain": spectrum -> detector -> notch planner.
//
// No threads and no plugin code. The plugin runs it on its analysis thread,
// and the command-line tool runs it directly, so both use identical logic.
// It allocates only in its constructor and prepare().

// One entry in the "recently detected" list shown in the GUI.
struct RecentDetection
{
    float  freqHz = 0.0f;
    float  levelDb = -200.0f;
    double firstSec = 0.0;
    double lastSec = 0.0;
};

struct NotchInfo
{
    bool  active = false;
    float freqHz = 0.0f;
    float depthDb = 0.0f;
    bool  locked = false;
    bool  beyondNormal = false;   // using emergency depth (deeper than the normal max)
};

// Everything the GUI needs, copied in one go.
struct DetectionSnapshot
{
    static constexpr int maxRecent = 8;

    bool   feedbackNow = false;   // detected in the most recent frame
    bool   frozen = false;        // Freeze mode: detection paused
    double timeSec = 0.0;         // controller time of the most recent frame
    int    numRecent = 0;
    std::array<RecentDetection, maxRecent> recent {};

    std::array<NotchInfo, ff::NotchPlanner::numSlots> notches {};
    float q = 40.0f;
    float maxDepthDb = -12.0f;
    float emergencyMaxDepthDb = -32.0f;

    bool   emergencyNow = false;   // a runaway howl was acted on in the last half second
    bool   gainDipWanted = false;  // safety gain dip requested (only if enabled)
    int    numRejectedAsMusic = 0; // notches removed by the music self-check (total)
};

struct ControllerSettings
{
    int   mode = 1;               // 0 Ring-out, 1 Live, 2 Freeze
    float sensitivity = 0.5f;     // 0..1
    float persistenceMs = 300.0f;
    float maxDepthDb = -12.0f;
    float q = 40.0f;
    float releaseSec = 30.0f;
    float emergencyMaxDepthDb = -32.0f;
    bool  gainDip = false;

    bool operator== (const ControllerSettings& o) const
    {
        return mode == o.mode
            && exactlyEqual (sensitivity, o.sensitivity)
            && exactlyEqual (persistenceMs, o.persistenceMs)
            && exactlyEqual (maxDepthDb, o.maxDepthDb)
            && exactlyEqual (q, o.q)
            && exactlyEqual (releaseSec, o.releaseSec)
            && exactlyEqual (emergencyMaxDepthDb, o.emergencyMaxDepthDb)
            && gainDip == o.gainDip;
    }
    bool operator!= (const ControllerSettings& o) const { return ! (*this == o); }
};

class FeedbackController
{
public:
    static constexpr int hopSize = 1024;
    static constexpr double recentHoldSec = 5.0;

    FeedbackController() : analyser (hopSize) {}

    void prepare (double sr)
    {
        sampleRate = sr;
        analyser.reset();
        detector.prepare (sr, SpectrumAnalyser::fftSize, hopSize);
        applySettings (settings, true);
        // timeSec keeps running (never reset): notch slots store timestamps.
        // Notches themselves are kept across a sample-rate change.
        lastMode = -1;
        snapshot.feedbackNow = false;
        snapshot.numRecent = 0;
        fillNotches();
    }

    void setSettings (const ControllerSettings& s) { applySettings (s, false); }
    const ControllerSettings& getSettings() const noexcept { return settings; }

    // Feed audio (mono). onFrame(const float* dB) is called after each new
    // spectrum has been analysed.
    template <typename FrameCallback>
    void process (const float* samples, int numSamples, FrameCallback&& onFrame)
    {
        analyser.process (samples, numSamples, [&] (const float* db)
        {
            handleFrame (db);
            onFrame (db);
        });
    }

    void process (const float* samples, int numSamples)
    {
        process (samples, numSamples, [] (const float*) {});
    }

    ff::NotchPlanner& getPlanner() noexcept                { return planner; }
    const ff::FeedbackDetector& getDetector() const noexcept { return detector; }
    const DetectionSnapshot& getSnapshot() const noexcept    { return snapshot; }

    // Call after changing the planner directly (clear, lock, restore).
    void refreshSnapshot() { fillNotches(); }

    double getTimeSec() const noexcept { return timeSec; }

private:
    static ff::PlannerMode plannerMode (int mode)
    {
        return mode == 0 ? ff::PlannerMode::RingOut : (mode == 2 ? ff::PlannerMode::Freeze : ff::PlannerMode::Live);
    }

    void applySettings (const ControllerSettings& s, bool force)
    {
        if (! force && s == settings)
            return;
        settings = s;

        ff::DetectorSettings d;
        d.mode          = s.mode == 0 ? ff::DetectorMode::RingOut : ff::DetectorMode::Live;
        d.sensitivity   = s.sensitivity;
        d.persistenceMs = s.persistenceMs;
        detector.setSettings (d);

        ff::PlannerSettings p = planner.getSettings();
        p.maxDepthDb     = std::min (s.maxDepthDb, 0.0f);
        p.emergencyMaxDepthDb = std::min (s.emergencyMaxDepthDb, p.maxDepthDb);
        p.releaseTimeSec = s.releaseSec;
        // Notches closer than their own bandwidth (f/Q) are merged, so two
        // overlapping notches can't add up to more than the maximum depth.
        p.mergeRatio     = std::max (0.015f, 1.0f / std::max (s.q, 1.0f));
        planner.setSettings (p);

        snapshot.q = s.q;
        snapshot.maxDepthDb = p.maxDepthDb;
        snapshot.emergencyMaxDepthDb = planner.getSettings().emergencyMaxDepthDb;
        fillNotches();
    }

    // ---- Music self-check ---------------------------------------------------
    // The analysis sees the input BEFORE the notches. Real feedback goes
    // around the loop, so a notch on it makes its input level fall. Music
    // doesn't: a held note stays at exactly the same level however deep the
    // notch is. So a notch whose input level hasn't moved (+/-3 dB) even
    // after it has been deepened by 6 dB or more, and had half a second to
    // act, is removed and its frequency ignored for a while (Live and
    // Ring-out). Notches the user locked (or restored from a saved project)
    // are never removed. Very loud tones (> -15 dBFS) are never removed this
    // way either: saturated feedback can look steady too.
    struct NotchCheck
    {
        double createdSec = -1.0;
        float  createLevelDb = -200.0f;
        float  maxLevelDb = -200.0f;
        float  lastDepthDb = 0.0f;
        double lastDepthChangeSec = 0.0;
        bool   confirmed = false;
    };

    static constexpr float  growingDbPerSec    = 3.0f;   // "still growing" (may go past the normal max)
    static constexpr double checkAfterSec      = 1.5;
    static constexpr double checkSettleSec     = 0.5;
    static constexpr float  checkMinDeepenDb   = 5.9f;
    static constexpr float  checkSteadyDb      = 3.0f;
    static constexpr float  checkConfirmDropDb = 6.0f;
    static constexpr float  checkHotLevelDb    = -15.0f;

    float levelNear (const float* db, float freqHz) const
    {
        const float binHz = detector.getBinHz();
        const int c = (int) std::lround (freqHz / binHz);
        const int lo = std::max (1, c - 2);
        const int hi = std::min (SpectrumAnalyser::numBins - 1, c + 2);
        float best = -200.0f;
        for (int k = lo; k <= hi; ++k)
            best = std::max (best, db[k]);
        return best;
    }

    void runMusicCheck (const float* db, int mode)
    {
        const auto& slots = planner.getSlots();
        for (int i = 0; i < ff::NotchPlanner::numSlots; ++i)
        {
            const auto& s = slots[(size_t) i];
            auto& c = checks[(size_t) i];

            if (! s.active)
            {
                c.createdSec = -1.0;
                continue;
            }

            const float lvl = levelNear (db, s.freqHz);

            if (! exactlyEqual (c.createdSec, s.createdSec))
            {
                c = NotchCheck {};
                c.createdSec = s.createdSec;
                c.createLevelDb = lvl;
                c.maxLevelDb = lvl;
                c.lastDepthDb = s.depthDb;
                c.lastDepthChangeSec = timeSec;
            }

            if (! exactlyEqual (s.depthDb, c.lastDepthDb))
            {
                c.lastDepthDb = s.depthDb;
                c.lastDepthChangeSec = timeSec;
            }

            c.maxLevelDb = std::max (c.maxLevelDb, lvl);
            if (lvl <= c.maxLevelDb - checkConfirmDropDb)
                c.confirmed = true;   // it responded (or the note ended): leave it to the normal release

            if (mode == 2 || s.userLocked || c.confirmed)
                continue;

            if (timeSec - s.createdSec >= checkAfterSec
                && s.startDepthDb - s.depthDb >= checkMinDeepenDb
                && timeSec - c.lastDepthChangeSec >= checkSettleSec
                && std::abs (lvl - c.createLevelDb) <= checkSteadyDb
                && lvl < checkHotLevelDb)
            {
                planner.rejectAsMusic (i, timeSec);
                c.createdSec = -1.0;
                ++snapshot.numRejectedAsMusic;
            }
        }
    }

    void handleFrame (const float* db)
    {
        timeSec += hopSize / sampleRate;

        const int mode = settings.mode;
        const bool frozen = mode == 2;
        if (! frozen && lastMode == 2)
            detector.reset();   // leaving Freeze: start tracking fresh
        lastMode = mode;

        int numDetections = 0;
        if (! frozen)
        {
            numDetections = detector.processFrame (db);
            updateRecent();

            const auto pm = plannerMode (mode);
            planner.update (timeSec, pm);
            for (int i = 0; i < numDetections; ++i)
            {
                const auto& d = detector.getDetection (i);
                const auto act = planner.onDetection (d.freqHz, timeSec, pm, d.emergency,
                                                      d.slopeDbPerSec >= growingDbPerSec);
                if (d.emergency && act.type != ff::NotchAction::Type::Ignored)
                    lastEmergencySec = timeSec;
            }

            runMusicCheck (db, mode);
        }

        snapshot.emergencyNow  = timeSec - lastEmergencySec < 0.5;
        snapshot.gainDipWanted = settings.gainDip && ! frozen && timeSec - lastEmergencySec < 0.25;
        snapshot.feedbackNow = numDetections > 0;
        snapshot.frozen = frozen;
        snapshot.timeSec = timeSec;
        fillNotches();
    }

    void fillNotches()
    {
        const auto& slots = planner.getSlots();
        for (size_t i = 0; i < slots.size(); ++i)
            snapshot.notches[i] = { slots[i].active, slots[i].freqHz, slots[i].depthDb, slots[i].locked,
                                    planner.isBeyondNormal ((int) i) };
    }

    void updateRecent()
    {
        auto& w = snapshot;
        const double now = timeSec;

        for (int i = 0; i < w.numRecent;)
        {
            if (now - w.recent[(size_t) i].lastSec > recentHoldSec)
            {
                for (int j = i; j < w.numRecent - 1; ++j)
                    w.recent[(size_t) j] = w.recent[(size_t) j + 1];
                --w.numRecent;
            }
            else
            {
                ++i;
            }
        }

        for (int d = 0; d < detector.getNumDetections(); ++d)
        {
            const auto& det = detector.getDetection (d);

            int match = -1;
            for (int i = 0; i < w.numRecent && match < 0; ++i)
            {
                const float f = w.recent[(size_t) i].freqHz;
                if (std::abs (f - det.freqHz) <= std::max (0.015f * f, 12.0f))
                    match = i;
            }

            if (match < 0)
            {
                if (w.numRecent < DetectionSnapshot::maxRecent)
                {
                    match = w.numRecent++;
                }
                else
                {
                    match = 0;
                    for (int i = 1; i < w.numRecent; ++i)
                        if (w.recent[(size_t) i].lastSec < w.recent[(size_t) match].lastSec)
                            match = i;
                }
                w.recent[(size_t) match].firstSec = now;
            }

            auto& r = w.recent[(size_t) match];
            r.freqHz  = det.freqHz;
            r.levelDb = det.levelDb;
            r.lastSec = now;
        }
    }

    double sampleRate = 48000.0;
    SpectrumAnalyser analyser;
    ff::FeedbackDetector detector;
    ff::NotchPlanner planner;
    ControllerSettings settings;
    DetectionSnapshot snapshot;
    double timeSec = 0.0;
    double lastEmergencySec = -1.0e9;
    int lastMode = -1;
    std::array<NotchCheck, ff::NotchPlanner::numSlots> checks {};
};

#pragma once

#include <array>
#include <cstdint>

// Decides WHERE the notches go and HOW DEEP they are, based on detections.
// It doesn't filter audio; the plugin turns these slots into biquads.
// Plain C++ with no JUCE, so the command-line tool uses exactly the same rules.
//
// Rules:
//  - Up to 8 slots. A new notch starts at startDepthDb (-3 dB).
//  - Continued feedback near an existing notch deepens it by stepDb at most
//    once per deepen interval, never past maxDepthDb.
//  - Ring-out mode creates LOCKED notches. Live mode creates FLOATING ones.
//  - Live mode only: floating notches recover towards 0 dB once feedback has
//    been gone for releaseHoldSec, taking releaseTimeSec to go from max depth to 0.
//  - Slots full: Live mode replaces the shallowest floating notch (the oldest
//    if tied). Ring-out mode never replaces.
//  - Depth is always between emergencyMaxDepthDb and 0 dB. It never boosts.
//
// Emergency rules (strong feedback):
//  - An emergency detection (runaway howl) creates a notch at
//    emergencyStartDb (-6 dB) and deepens it by emergencyStepDb every
//    emergencyIntervalSec (0.1 s) while the howl continues.
//  - Feedback that is still detected AND still growing at a notch that is
//    already at maxDepthDb may also deepen it further, at the normal pace.
//    (A steady tone never goes past maxDepthDb this way.)
//  - Both may go past maxDepthDb, down to emergencyMaxDepthDb, but only for
//    as long as needed: emergencyHoldSec after the last such detection, the
//    notch relaxes back up to maxDepthDb (in every mode, locked or not).
//
// Music protection: a notch the controller found was NOT feedback (see
// FeedbackController) can be removed with rejectAsMusic(); its frequency is
// then ignored for ignoreSec.
namespace ff
{

enum class PlannerMode { RingOut, Live, Freeze };

struct NotchSlot
{
    bool     active = false;
    float    freqHz = 1000.0f;
    float    depthDb = 0.0f;      // always <= 0
    bool     locked = false;      // locked = never released or replaced automatically
    double   createdSec = 0.0;
    double   lastActionSec = 0.0;
    double   lastDetectSec = 0.0;
    double   lastEmergencySec = -1.0e9;  // last time it needed more than the normal max depth
    float    startDepthDb = 0.0f;        // depth it was created at
    bool     userLocked = false;         // locked by the user (or restored locked): never auto-removed
};

struct PlannerSettings
{
    float startDepthDb      = -3.0f;
    float stepDb            = 3.0f;    // size of each deepening step (positive)
    float maxDepthDb        = -12.0f;
    float deepenIntervalRingOutSec = 0.25f;
    float deepenIntervalLiveSec    = 0.6f;
    float releaseTimeSec    = 30.0f;   // Live: time to recover from max depth to 0 dB
    float releaseHoldSec    = 5.0f;    // Live: wait this long after the last detection
    float mergeRatio        = 0.015f;  // "very close" = within 1.5 % of the notch frequency...
    float mergeMinHz        = 12.0f;   // ...or 12 Hz, whichever is larger

    float emergencyMaxDepthDb   = -32.0f;
    float emergencyStartDb      = -6.0f;
    float emergencyStepDb       = 6.0f;
    float emergencyIntervalSec  = 0.1f;
    float emergencyHoldSec      = 4.0f;   // keep the extra depth this long after the howl stops...
    float emergencyRelaxDbPerSec = 2.0f;  // ...then relax back to maxDepthDb at this rate
    float ignoreSec             = 30.0f;  // music protection: ignore a rejected frequency this long
};

struct NotchAction
{
    enum class Type { None, Created, Deepened, Replaced, AtMaxDepth, SlotsFull, Ignored };

    Type  type = Type::None;
    int   slot = -1;
    float freqHz = 0.0f;
    float depthDb = 0.0f;
    float replacedFreqHz = 0.0f;
};

class NotchPlanner
{
public:
    static constexpr int numSlots = 8;
    static constexpr int maxIgnored = 8;

    void setSettings (const PlannerSettings& s);
    const PlannerSettings& getSettings() const noexcept { return settings; }

    // Call for every detection. Returns what (if anything) changed.
    // emergency: runaway howl. growing: the tone is still getting louder.
    NotchAction onDetection (float freqHz, double nowSec, PlannerMode mode,
                             bool emergency = false, bool growing = false);

    // Call regularly (every frame): Live release, and emergency relax.
    void update (double nowSec, PlannerMode mode);

    void clearFloating();
    void clearAll();
    void setLocked (int slot, bool shouldLock);

    // Music protection: remove this notch and ignore its frequency for a while.
    void rejectAsMusic (int slot, double nowSec);
    bool isIgnored (float freqHz, double nowSec) const;

    // For restoring saved state.
    void setSlot (int slot, const NotchSlot& s);

    const std::array<NotchSlot, numSlots>& getSlots() const noexcept { return slots; }
    int getNumActive() const noexcept;

    // True if this slot is currently deeper than the normal max depth.
    bool isBeyondNormal (int slot) const noexcept;

private:
    int findNear (float freqHz) const;
    float clampDepth (float d) const;        // to [emergencyMax, 0]
    float clampNormal (float d) const;       // to [maxDepth, 0]

    PlannerSettings settings;
    std::array<NotchSlot, numSlots> slots {};
    double lastUpdateSec = -1.0;

    struct Ignored { float freqHz = 0.0f; double untilSec = -1.0; };
    std::array<Ignored, maxIgnored> ignored {};
};

} // namespace ff

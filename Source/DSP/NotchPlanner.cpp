#include "DSP/NotchPlanner.h"

#include <algorithm>
#include <cmath>

namespace ff
{

float NotchPlanner::clampDepth (float d) const
{
    const float deepest = std::min ({ settings.emergencyMaxDepthDb, settings.maxDepthDb, 0.0f });
    return std::clamp (d, deepest, 0.0f);
}

float NotchPlanner::clampNormal (float d) const
{
    return std::clamp (d, std::min (settings.maxDepthDb, 0.0f), 0.0f);
}

void NotchPlanner::setSettings (const PlannerSettings& s)
{
    settings = s;
    settings.maxDepthDb = std::min (settings.maxDepthDb, 0.0f);
    settings.emergencyMaxDepthDb = std::min (settings.emergencyMaxDepthDb, settings.maxDepthDb);

    // Never exceed a (possibly reduced) emergency depth. Anything now past
    // the normal max relaxes back to it in update().
    for (auto& slot : slots)
        if (slot.active)
            slot.depthDb = clampDepth (slot.depthDb);
}

int NotchPlanner::getNumActive() const noexcept
{
    int n = 0;
    for (const auto& s : slots)
        n += s.active ? 1 : 0;
    return n;
}

bool NotchPlanner::isBeyondNormal (int slot) const noexcept
{
    const auto& s = slots[(size_t) slot];
    return s.active && s.depthDb < settings.maxDepthDb - 0.01f;
}

int NotchPlanner::findNear (float freqHz) const
{
    int best = -1;
    float bestDist = 1.0e9f;

    for (int i = 0; i < numSlots; ++i)
    {
        const auto& s = slots[(size_t) i];
        if (! s.active)
            continue;

        const float tol  = std::max (settings.mergeRatio * s.freqHz, settings.mergeMinHz);
        const float dist = std::abs (s.freqHz - freqHz);
        if (dist <= tol && dist < bestDist)
        {
            bestDist = dist;
            best = i;
        }
    }
    return best;
}

bool NotchPlanner::isIgnored (float freqHz, double nowSec) const
{
    for (const auto& ig : ignored)
        if (ig.untilSec > nowSec
            && std::abs (ig.freqHz - freqHz) <= std::max (settings.mergeRatio * ig.freqHz, settings.mergeMinHz))
            return true;
    return false;
}

void NotchPlanner::rejectAsMusic (int slot, double nowSec)
{
    if (slot < 0 || slot >= numSlots || ! slots[(size_t) slot].active)
        return;

    // Reuse an expired entry, or the one that expires soonest.
    size_t target = 0;
    for (size_t i = 0; i < ignored.size(); ++i)
        if (ignored[i].untilSec < ignored[target].untilSec)
            target = i;

    ignored[target] = { slots[(size_t) slot].freqHz, nowSec + settings.ignoreSec };
    slots[(size_t) slot] = NotchSlot {};
}

NotchAction NotchPlanner::onDetection (float freqHz, double nowSec, PlannerMode mode, bool emergency, bool growing)
{
    NotchAction act;
    if (mode == PlannerMode::Freeze)
        return act;

    // A frequency recently found to be music is left alone (a real runaway
    // howl overrides that).
    if (! emergency && isIgnored (freqHz, nowSec))
    {
        act.type = NotchAction::Type::Ignored;
        act.freqHz = freqHz;
        return act;
    }

    const bool ring = mode == PlannerMode::RingOut;
    const double interval = emergency ? settings.emergencyIntervalSec
                                      : (ring ? settings.deepenIntervalRingOutSec : settings.deepenIntervalLiveSec);
    const float step = emergency ? settings.emergencyStepDb : settings.stepDb;
    const float normalMax = settings.maxDepthDb;
    const float deepest = clampDepth (-1000.0f);

    // Close to an existing notch? Deepen that one.
    if (const int i = findNear (freqHz); i >= 0)
    {
        auto& s = slots[(size_t) i];
        s.lastDetectSec = nowSec;
        if (ring)
            s.locked = true;   // anything confirmed during ring-out stays

        act.slot = i;
        act.freqHz = s.freqHz;
        act.depthDb = s.depthDb;

        // Still howling while already past the normal max: keep the extra depth.
        if (emergency || (growing && s.depthDb < normalMax - 0.01f))
            s.lastEmergencySec = nowSec;

        if (nowSec - s.lastActionSec < interval)
            return act;   // Type::None - too soon to deepen again

        // Normal detections deepen down to the normal max. Feedback that is
        // STILL growing at the normal max (or a runaway howl) may go
        // further, down to the emergency max.
        const bool atNormalMax = s.depthDb <= normalMax + 0.01f;
        const float limit = (emergency || (atNormalMax && growing)) ? deepest : normalMax;

        if (s.depthDb <= limit + 0.01f)
        {
            act.type = NotchAction::Type::AtMaxDepth;
            s.lastActionSec = nowSec;
            return act;
        }

        float newDepth = s.depthDb - step;
        if (! emergency && (! atNormalMax || ! growing))
            newDepth = std::max (newDepth, normalMax);   // stop at the normal max first
        newDepth = std::max (newDepth, limit);

        if (newDepth < normalMax - 0.01f)
            s.lastEmergencySec = nowSec;

        s.depthDb = clampDepth (newDepth);
        s.lastActionSec = nowSec;
        act.type = NotchAction::Type::Deepened;
        act.depthDb = s.depthDb;
        return act;
    }

    // New notch: find a free slot, or (Live only) a floating one to replace.
    int target = -1;
    for (int i = 0; i < numSlots && target < 0; ++i)
        if (! slots[(size_t) i].active)
            target = i;

    act.type = NotchAction::Type::Created;

    if (target < 0)
    {
        if (ring)
        {
            act.type = NotchAction::Type::SlotsFull;
            act.freqHz = freqHz;
            return act;
        }

        // Shallowest floating notch, oldest if tied (within 0.5 dB).
        for (int i = 0; i < numSlots; ++i)
        {
            const auto& s = slots[(size_t) i];
            if (s.locked)
                continue;

            if (target < 0)
            {
                target = i;
                continue;
            }

            const auto& t = slots[(size_t) target];
            if (s.depthDb > t.depthDb + 0.5f
                || (std::abs (s.depthDb - t.depthDb) <= 0.5f && s.createdSec < t.createdSec))
                target = i;
        }

        if (target < 0)
        {
            act.type = NotchAction::Type::SlotsFull;
            act.freqHz = freqHz;
            return act;
        }

        act.type = NotchAction::Type::Replaced;
        act.replacedFreqHz = slots[(size_t) target].freqHz;
    }

    auto& s = slots[(size_t) target];
    s = NotchSlot {};
    s.active        = true;
    s.freqHz        = freqHz;
    s.depthDb       = emergency ? std::max (clampDepth (settings.emergencyStartDb), deepest)
                                : clampNormal (settings.startDepthDb);
    s.startDepthDb  = s.depthDb;
    s.locked        = ring;
    s.createdSec    = nowSec;
    s.lastActionSec = nowSec;
    s.lastDetectSec = nowSec;
    if (emergency)
        s.lastEmergencySec = nowSec;

    act.slot = target;
    act.freqHz = s.freqHz;
    act.depthDb = s.depthDb;
    return act;
}

void NotchPlanner::update (double nowSec, PlannerMode mode)
{
    // Capped, so a pause (Freeze, transport stopped) doesn't release notches in one jump.
    const double dt = lastUpdateSec < 0.0 ? 0.0 : std::clamp (nowSec - lastUpdateSec, 0.0, 0.25);
    lastUpdateSec = nowSec;

    if (mode == PlannerMode::Freeze || dt <= 0.0)
        return;

    const float normalMax = settings.maxDepthDb;
    const float rate = std::abs (std::min (normalMax, -1.0f))
                       / std::max (settings.releaseTimeSec, 0.5f);   // dB per second

    for (auto& s : slots)
    {
        if (! s.active)
            continue;

        // Emergency depth is temporary, in every mode and even when locked:
        // once the howl has been gone for a while, relax back to the normal max.
        if (s.depthDb < normalMax - 0.001f)
        {
            if (nowSec - s.lastEmergencySec >= settings.emergencyHoldSec)
                s.depthDb = std::min (normalMax, s.depthDb + settings.emergencyRelaxDbPerSec * (float) dt);
            continue;
        }

        if (mode != PlannerMode::Live || s.locked || nowSec - s.lastDetectSec < settings.releaseHoldSec)
            continue;

        s.depthDb = std::min (0.0f, s.depthDb + rate * (float) dt);
        if (s.depthDb > -0.3f)
            s = NotchSlot {};   // fully released: free the slot
    }
}

void NotchPlanner::clearFloating()
{
    for (auto& s : slots)
        if (s.active && ! s.locked)
            s = NotchSlot {};
}

void NotchPlanner::clearAll()
{
    for (auto& s : slots)
        s = NotchSlot {};
    for (auto& ig : ignored)
        ig = Ignored {};
}

void NotchPlanner::setLocked (int slot, bool shouldLock)
{
    if (slot >= 0 && slot < numSlots && slots[(size_t) slot].active)
    {
        slots[(size_t) slot].locked = shouldLock;
        slots[(size_t) slot].userLocked = shouldLock;
    }
}

void NotchPlanner::setSlot (int slot, const NotchSlot& s)
{
    if (slot < 0 || slot >= numSlots)
        return;

    // Restored notches never come back deeper than the normal max.
    slots[(size_t) slot] = s;
    slots[(size_t) slot].depthDb = clampNormal (s.depthDb);
    slots[(size_t) slot].startDepthDb = slots[(size_t) slot].depthDb;
    slots[(size_t) slot].lastEmergencySec = -1.0e9;
    slots[(size_t) slot].userLocked = s.locked;   // a saved, locked notch was kept on purpose
}

} // namespace ff

#include "DSP/FeedbackDetector.h"

#include <algorithm>
#include <cmath>

namespace ff
{

namespace
{
    float lerp (float a, float b, float t) { return a + (b - a) * t; }

    constexpr float matchToleranceBins = 1.5f;  // how far a peak may move and still be "the same"
    constexpr int   maxMissFrames      = 3;     // a track survives this many frames without its peak
    constexpr int   floorInner         = 3;     // neighbourhood used for PNR: bins k+/-3 ... k+/-20
    constexpr int   floorOuter         = 20;

    // Emergency (runaway) path
    constexpr float runawayStepDb       = 2.0f;   // rise per frame (~90 dB/s at 48 kHz)...
    constexpr int   runawayMinFrames    = 3;      // ...for this many frames in a row
    constexpr float runawayMinRiseDb    = 15.0f;  // and at least this much in total
    constexpr float runawayAbovePeakDb  = 10.0f;  // ending this far above anything the tone did before
    constexpr float runawayMaxBinMove   = 0.12f;  // pitch moves less than this per frame during the last 2 rises
    constexpr float runawayKeepRatio    = 0.5f;   // the last 3 rises within 2:1 of each other (steady exponential growth)
    constexpr float runawayMinPnrDb     = 20.0f;
    constexpr float runawayKeepWithinDb = 10.0f;  // keep acting while within 10 dB of its loudest

    // Saturated howl (already screaming, often clipped): over the last ~0.2 s
    constexpr double saturatedWindowSec = 0.2;
    constexpr float saturatedMinLevelDb = -12.0f;  // very loud at the input
    constexpr float saturatedMaxRangeDb = 2.0f;    // level rock-steady
    constexpr float saturatedMaxSpread  = 0.5f;    // pitch rock-steady (bins)
    constexpr float saturatedMinPnrDb   = 35.0f;

    // "Overtone of a louder tone": a peak at f/n this much louder and this sharp
    constexpr float overtoneMarginDb    = 6.0f;
    constexpr float overtoneMinPnrDb    = 25.0f;
    constexpr int   overtoneMaxN        = 8;
}

void FeedbackDetector::prepare (double sr, int newFftSize, int newHop)
{
    sampleRate = sr;
    fftSize    = newFftSize;
    hop        = newHop;
    numBins    = std::min (fftSize / 2 + 1, maxBins);
    binHz      = (float) (sr / fftSize);
    frameSec   = hop / sr;

    updateThresholds();
    reset();
}

void FeedbackDetector::setSettings (const DetectorSettings& s)
{
    settings = s;
    updateThresholds();
}

void FeedbackDetector::reset()
{
    for (auto& t : tracks)
        t.active = false;
    holdDb.fill (-200.0f);

    frameIndex    = -1;
    numDetections = 0;
    nextTrackId   = 1;
}

double FeedbackDetector::getTimeSec() const noexcept
{
    return (double) (frameIndex + 1) * frameSec + (fftSize - hop) / sampleRate;
}

void FeedbackDetector::updateThresholds()
{
    const float s    = std::clamp (settings.sensitivity, 0.0f, 1.0f);
    const bool  ring = settings.mode == DetectorMode::RingOut;

    // Ring-out: faster and more sensitive.  Live: needs stronger evidence.
    th.pnrDb                = lerp (24.0f, 12.0f, s) + (ring ? -3.0f : 3.0f);
    th.candidatePnrDb       = std::max (8.0f, th.pnrDb - 6.0f);
    th.minLevelDb           = lerp (-50.0f, -75.0f, s);
    th.minSlopeDbPerSec     = ring ? -4.0f : -2.0f;
    th.maxResidualDb        = ring ? 3.5f : 2.5f;
    th.maxFreqSpreadBins    = ring ? 1.2f : 0.8f;
    th.harmonicRangeDb      = 30.0f;
    th.harmonicProminenceDb = 12.0f;
    // Same in both modes: harmonics seen in more than 15 % of frames = a note.
    // (Clipped feedback with harmonics is handled by the runaway path.)
    th.maxMusicalFraction   = 0.15f;
    th.minHitRatio          = ring ? 0.8f : 0.9f;

    const double frames = settings.persistenceMs * (ring ? 0.7 : 1.5) / 1000.0 / frameSec;
    th.windowFrames = std::clamp ((int) std::lround (frames), 4, historySize - 1);
}

// Median level of the bins around k, skipping the peak's own main lobe.
float FeedbackDetector::neighbourFloor (const float* db, int k) const
{
    std::array<float, 2 * (floorOuter - floorInner + 1)> vals {};
    int n = 0;

    for (int d = floorInner; d <= floorOuter; ++d)
    {
        if (k - d >= 1)       vals[(size_t) n++] = db[k - d];
        if (k + d < numBins)  vals[(size_t) n++] = db[k + d];
    }

    if (n == 0)
        return -200.0f;

    auto mid = vals.begin() + n / 2;
    std::nth_element (vals.begin(), mid, vals.begin() + n);
    return *mid;
}

float FeedbackDetector::peakNear (const float* db, float binPos, int radius) const
{
    const int c  = (int) std::lround (binPos);
    const int lo = std::max (1, c - radius);
    const int hi = std::min (numBins - 2, c + radius);

    float best = -200.0f;
    for (int k = lo; k <= hi; ++k)
        best = std::max (best, db[k]);
    return best;
}

// True if the peak looks like part of a harmonic series, i.e. a musical note
// (voice, instrument) rather than a single pure feedback tone.
//
// We test whether the peak could be harmonic n (n = 1..16) of some note at
// f0 = f/n by looking for that note's other harmonics m*f0:
//   n = 1 (peak is the fundamental): one clear harmonic at 2f or 3f is enough.
//   n > 1 (peak is an overtone):     need two other harmonics of f0, one of
//                                    them adjacent, so random coincidences
//                                    don't count.
int FeedbackDetector::hasHarmonics (const float* db, float bin, float levelDb) const
{
    auto prominentPeakAt = [&] (float pos, float rangeDb)
    {
        if (pos < (float) (floorInner + 1) || pos > (float) (numBins - floorInner - 2))
            return false;

        // Real harmonics sit almost exactly at m*f0 (within the same frame, even
        // with vibrato). So we need a true local maximum whose interpolated
        // centre is within ~0.6 bin (+0.3 % higher up) of pos. The skirt of a
        // nearby but different peak doesn't count.
        const float tol = 0.4f + pos * 0.002f;
        const int lo = std::max (2, (int) std::floor (pos - tol));
        const int hi = std::min (numBins - 3, (int) std::ceil (pos + tol));

        float bestLevel = -200.0f;
        int bestK = -1;
        for (int k = lo; k <= hi; ++k)
            if (db[k] >= db[k - 1] && db[k] >= db[k + 1] && db[k] > bestLevel)
            {
                bestLevel = db[k];
                bestK = k;
            }

        if (bestK < 0)
            return false;

        const float a = db[bestK - 1], b = db[bestK], c = db[bestK + 1];
        const float denom = a - 2.0f * b + c;
        const float p = denom < 0.0f ? std::clamp (0.5f * (a - c) / denom, -0.5f, 0.5f) : 0.0f;

        if (std::abs ((float) bestK + p - pos) > tol)
            return false;

        return b > levelDb - rangeDb
            && b - neighbourFloor (db, bestK) > th.harmonicProminenceDb;
    };

    if (prominentPeakAt (bin * 2.0f, th.harmonicRangeDb)) return 2;
    if (prominentPeakAt (bin * 3.0f, th.harmonicRangeDb)) return 3;

    // Partials of one note have broadly similar levels. Feedback that has grown
    // well above the music shouldn't be blamed on quieter chord partials.
    const float seriesRangeDb = th.harmonicRangeDb * 0.5f;

    // Could the peak be overtone n of a note at f0 = f/n? A real overtone always
    // has at least one ADJACENT partial (n-1 or n+1). That's required, plus one
    // more partial anywhere in the note (n-2, n+2, 1, 2 or 3). Without the
    // adjacency rule, a bass line's dense low harmonics would match by chance.
    constexpr int maxHarmonic = 16;
    const float minF0Bin = std::max ((float) (floorInner + 1), 50.0f / binHz);  // notes below 50 Hz: ignore

    for (int n = 2; n <= maxHarmonic; ++n)
    {
        const float f0 = bin / (float) n;
        if (f0 < minF0Bin)
            break;

        const bool below = prominentPeakAt (f0 * (float) (n - 1), seriesRangeDb);
        const bool above = prominentPeakAt (f0 * (float) (n + 1), seriesRangeDb);
        if (! below && ! above)
            continue;
        if (below && above)
            return 100 + n;

        const int others[] = { n - 2, n + 2, 1, 2, 3 };
        unsigned checked = (1u << n) | (1u << (n - 1)) | (1u << (n + 1));  // don't count twice

        for (int m : others)
        {
            if (m < 1 || (checked & (1u << m)) != 0)
                continue;
            checked |= 1u << m;

            if (prominentPeakAt (f0 * (float) m, seriesRangeDb))
                return 100 + n;
        }
    }

    return 0;
}

bool FeedbackDetector::isOvertoneOfLouder (const float* db, float bin, float levelDb) const
{
    for (int n = 2; n <= overtoneMaxN; ++n)
    {
        const float pos = bin / (float) n;
        if (pos < (float) (floorInner + 1))
            break;

        const float tol = 0.5f + pos * 0.002f;
        const int lo = std::max (2, (int) std::floor (pos - tol));
        const int hi = std::min (numBins - 3, (int) std::ceil (pos + tol));

        for (int k = lo; k <= hi; ++k)
        {
            if (! (db[k] >= db[k - 1] && db[k] >= db[k + 1]))
                continue;
            if (db[k] < levelDb + overtoneMarginDb)
                continue;
            if (db[k] - neighbourFloor (db, k) >= overtoneMinPnrDb)
                return true;
        }
    }
    return false;
}

// A howl that is already screaming (it may have grown while the input was
// clipping, so the fast-growth pattern was never seen). Clipping adds odd
// harmonics (3f, 5f...) but hardly any 2f, while voices, flutes, organs,
// pianos and guitars all have a strong 2f. So 3f-only harmonics are allowed.
bool FeedbackDetector::isSaturatedHowl (const Track& t) const
{
    const int n = std::max (4, (int) std::lround (saturatedWindowSec / frameSec));
    if (frameIndex - t.startFrame + 1 < n)
        return false;

    float lo = 1.0e9f, hi = -1.0e9f, binLo = 1.0e9f, binHi = -1.0e9f;
    double pnr = 0.0;
    for (int64_t i = frameIndex - n + 1; i <= frameIndex; ++i)
    {
        const auto& h = t.hist[(size_t) (i % historySize)];
        if (! h.hit || h.overtoneOfLouder || h.levelDb < saturatedMinLevelDb)
            return false;
        if (h.harmonicReason != 0 && h.harmonicReason != 3)
            return false;
        lo = std::min (lo, h.levelDb);  hi = std::max (hi, h.levelDb);
        binLo = std::min (binLo, h.bin); binHi = std::max (binHi, h.bin);
        pnr += h.pnrDb;
    }

    return hi - lo <= saturatedMaxRangeDb
        && binHi - binLo <= saturatedMaxSpread
        && pnr / n >= saturatedMinPnrDb;
}

void FeedbackDetector::updateRunaway (Track& t, const HistoryEntry& now, const HistoryEntry& prev, bool prevHit)
{
    const float peakBefore = t.peakLevelDb;
    t.peakLevelDb = std::max (t.peakLevelDb, now.levelDb);

    if (! t.runaway && isSaturatedHowl (t))
        t.runaway = true;

    const float step = prevHit ? now.levelDb - prev.levelDb : 0.0f;
    if (! prevHit || step < runawayStepDb || std::abs (now.bin - prev.bin) > 0.5f)
    {
        t.risingRun = 0;
        return;
    }

    if (t.risingRun == 0)
    {
        t.runStartLevelDb = prev.levelDb;
        t.runStartBin     = prev.bin;
        // Loudest this frequency had been before the climb (hold is not yet
        // updated with the current frame).
        t.runPrevPeakDb   = std::max ({ peakBefore, prev.levelDb, recentPeakNear (prev.bin) });
    }

    ++t.risingRun;
    t.lastSteps[0] = t.lastSteps[1];
    t.lastSteps[1] = t.lastSteps[2];
    t.lastSteps[2] = step;
    t.lastBinMoves[0] = t.lastBinMoves[1];
    t.lastBinMoves[1] = std::abs (now.bin - prev.bin);

    // Feedback is pitch-locked while it grows; a note starting on top of
    // other sounds wobbles.
    const bool pitchLocked = std::max (t.lastBinMoves[0], t.lastBinMoves[1]) <= runawayMaxBinMove;

    // Exponential growth = (nearly) the same number of dB every frame. A
    // note's onset, smeared by the FFT window, is lumpy (small, big, medium).
    const float minStep = std::min ({ t.lastSteps[0], t.lastSteps[1], t.lastSteps[2] });
    const float maxStep = std::max ({ t.lastSteps[0], t.lastSteps[1], t.lastSteps[2] });

    if (! t.runaway
        && t.risingRun >= runawayMinFrames
        && now.levelDb - t.runStartLevelDb >= runawayMinRiseDb
        && now.levelDb - t.runPrevPeakDb >= runawayAbovePeakDb   // not just recovering from a dip
        && minStep >= runawayKeepRatio * maxStep
        && pitchLocked
        && now.pnrDb >= runawayMinPnrDb
        && std::abs (now.bin - t.runStartBin) <= 1.0f)
    {
        t.runaway = true;
    }
}

float FeedbackDetector::recentPeakNear (float bin) const
{
    const int c = (int) std::lround (bin);
    float best = -200.0f;
    for (int k = std::max (0, c - 1); k <= std::min (numBins - 1, c + 1); ++k)
        best = std::max (best, holdDb[(size_t) k]);
    return best;
}

bool FeedbackDetector::evaluateEmergency (const Track& t, Detection& out) const
{
    if (! t.runaway)
        return false;

    const auto& h = t.hist[(size_t) (frameIndex % historySize)];
    if (! h.hit || h.overtoneOfLouder)
        return false;
    if (h.pnrDb < runawayMinPnrDb || h.levelDb < th.minLevelDb)
        return false;
    if (h.levelDb < t.peakLevelDb - runawayKeepWithinDb)
        return false;   // the notch is working: back to the normal rules

    out.freqHz        = h.bin * binHz;
    out.levelDb       = h.levelDb;
    out.pnrDb         = h.pnrDb;
    out.slopeDbPerSec = 0.0f;
    out.ageSec        = (float) ((double) (frameIndex - t.startFrame + 1) * frameSec);
    out.trackId       = t.id;
    out.emergency     = true;
    return true;
}

int FeedbackDetector::allocateTrack()
{
    for (int i = 0; i < maxTracks; ++i)
        if (! tracks[(size_t) i].active)
            return i;

    // All in use: steal the one that was seen least recently (and isn't
    // already claimed this frame).
    int victim = -1;
    int64_t oldest = frameIndex + 1;
    for (int i = 0; i < maxTracks; ++i)
    {
        const auto& t = tracks[(size_t) i];
        if (! t.updated && t.lastHitFrame < oldest)
        {
            oldest = t.lastHitFrame;
            victim = i;
        }
    }
    return victim;
}

int FeedbackDetector::processFrame (const float* db)
{
    ++frameIndex;
    numDetections = 0;
    numCandidates = 0;

    const size_t slot = (size_t) (frameIndex % historySize);

    // ---- 1. Find sharp local peaks ---------------------------------------
    const int kMin = std::max (floorInner + 1, (int) std::ceil (settings.minFreqHz / binHz));
    const int kMax = std::min (numBins - floorInner - 2, (int) std::floor (settings.maxFreqHz / binHz));

    for (int k = kMin; k <= kMax; ++k)
    {
        const float v = db[k];
        if (v < th.minLevelDb)
            continue;
        if (! (v > db[k - 1] && v >= db[k + 1] && v >= db[k - 2] && v >= db[k + 2]))
            continue;

        const float pnr = v - neighbourFloor (db, k);
        if (pnr < th.candidatePnrDb)
            continue;

        // Parabolic interpolation on the dB values of the 3 top bins.
        const float a = db[k - 1], b = v, c = db[k + 1];
        const float denom = a - 2.0f * b + c;
        float p = denom < 0.0f ? 0.5f * (a - c) / denom : 0.0f;
        p = std::clamp (p, -0.5f, 0.5f);

        Candidate cand { (float) k + p, b - 0.25f * (a - c) * p, pnr, 0, false };

        // Keep only the SHARPEST maxCandidates peaks (feedback is defined by
        // sharpness; in dense music many broader peaks can be louder).
        if (numCandidates < maxCandidates)
        {
            candidates[(size_t) numCandidates++] = cand;
        }
        else
        {
            auto bluntest = std::min_element (candidates.begin(), candidates.end(),
                [] (const Candidate& x, const Candidate& y) { return x.pnrDb < y.pnrDb; });
            if (cand.pnrDb > bluntest->pnrDb)
                *bluntest = cand;
        }
    }

    // Strongest first, so the loudest peak claims the nearest track.
    std::sort (candidates.begin(), candidates.begin() + numCandidates,
               [] (const Candidate& x, const Candidate& y) { return x.levelDb > y.levelDb; });

    for (int i = 0; i < numCandidates; ++i)
    {
        auto& c = candidates[(size_t) i];
        c.harmonicReason   = hasHarmonics (db, c.bin, c.levelDb);
        c.overtoneOfLouder = isOvertoneOfLouder (db, c.bin, c.levelDb);
    }

    // ---- 2. Match peaks to tracks -----------------------------------------
    for (auto& t : tracks)
        t.updated = false;

    for (int i = 0; i < numCandidates; ++i)
    {
        const auto& c = candidates[(size_t) i];

        int best = -1;
        float bestDist = matchToleranceBins;
        for (int j = 0; j < maxTracks; ++j)
        {
            const auto& t = tracks[(size_t) j];
            if (! t.active || t.updated)
                continue;
            const float d = std::abs (t.bin - c.bin);
            if (d < bestDist) { bestDist = d; best = j; }
        }

        if (best < 0)
        {
            best = allocateTrack();
            if (best < 0)
                continue;

            auto& t = tracks[(size_t) best];
            t.active = true;
            t.id = nextTrackId++;
            t.startFrame = frameIndex;
            t.risingRun = 0;
            t.runaway = false;
            t.peakLevelDb = -200.0f;
        }

        auto& t = tracks[(size_t) best];
        t.updated = true;
        t.lastHitFrame = frameIndex;
        t.bin = c.bin;
        t.hist[slot] = { true, c.harmonicReason != 0, c.levelDb, c.pnrDb, c.bin, c.harmonicReason, c.overtoneOfLouder };

        const auto& prev = t.hist[(size_t) ((frameIndex + historySize - 1) % historySize)];
        updateRunaway (t, t.hist[slot], prev, t.startFrame < frameIndex && prev.hit);
    }

    for (auto& t : tracks)
    {
        if (! t.active || t.updated)
            continue;

        t.hist[slot].hit = false;
        if (frameIndex - t.lastHitFrame > maxMissFrames)
            t.active = false;
    }

    // ---- 3. Decide which tracks are feedback ------------------------------
    for (const auto& t : tracks)
    {
        if (numDetections >= maxDetections)
            break;
        if (! t.active || ! t.updated)
            continue;

        Detection d {};
        if (evaluateEmergency (t, d) || evaluate (t, d))
            detections[(size_t) numDetections++] = d;
    }

    // ---- 4. Update the per-bin peak hold (after use this frame) -----------
    const float decay = (float) (8.0 * frameSec);
    for (int k = 0; k < numBins; ++k)
        holdDb[(size_t) k] = std::max (db[k], holdDb[(size_t) k] - decay);

    return numDetections;
}

// Measures everything about a track over the persistence window, and records
// the first test it fails (rejectedBy == "" means it IS feedback).
TrackStats FeedbackDetector::measure (const Track& t) const
{
    TrackStats s;
    s.valid   = true;
    s.freqHz  = t.bin * binHz;
    s.levelDb = t.hist[(size_t) (frameIndex % historySize)].levelDb;
    s.runaway = t.runaway;

    const int W = th.windowFrames;
    const int64_t age = frameIndex - t.startFrame + 1;
    s.ageSec = (float) ((double) age * frameSec);

    if (age < W)
    {
        s.rejectedBy = "too young";
        return s;
    }

    // Linear regression of level (dB) against time over frames [from, frameIndex].
    auto regress = [&] (int64_t from, int& count, double& slope, double& intercept)
    {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        count = 0;
        for (int64_t i = from; i <= frameIndex; ++i)
        {
            const auto& h = t.hist[(size_t) (i % historySize)];
            if (! h.hit)
                continue;
            const double x = (double) (i - frameIndex) * frameSec;
            sx += x; sy += h.levelDb; sxx += x * x; sxy += x * h.levelDb;
            ++count;
        }
        const double n = count;
        const double d = n * sxx - sx * sx;
        slope = (count >= 3 && d > 1.0e-12) ? (n * sxy - sx * sy) / d : 0.0;
        intercept = count > 0 ? (sy - slope * sx) / n : 0.0;
    };

    const int64_t from = frameIndex - W + 1;
    int hits = 0, musical = 0;
    double sumPnr = 0, sumBin = 0;
    float binMin = 1.0e9f, binMax = -1.0e9f;

    for (int64_t i = from; i <= frameIndex; ++i)
    {
        const auto& h = t.hist[(size_t) (i % historySize)];
        if (! h.hit)
            continue;
        ++hits;
        musical += h.musical ? 1 : 0;
        sumPnr += h.pnrDb;
        sumBin += h.bin;
        binMin = std::min (binMin, h.bin);
        binMax = std::max (binMax, h.bin);
    }

    {
        int counts[2 + 100 + 17] = {};
        for (int64_t i = from; i <= frameIndex; ++i)
        {
            const auto& h = t.hist[(size_t) (i % historySize)];
            if (h.hit && h.harmonicReason > 0 && h.harmonicReason < (int) std::size (counts))
                ++counts[h.harmonicReason];
        }
        int best = 0;
        for (int r = 1; r < (int) std::size (counts); ++r)
            if (counts[r] > counts[best]) best = r;
        s.harmonicReason = counts[best] > 0 ? best : 0;
    }

    s.hitRatio = (float) hits / (float) W;
    if (hits > 0)
    {
        s.freqHz          = (float) (sumBin / hits) * binHz;
        s.meanPnrDb       = (float) (sumPnr / hits);
        s.musicalFraction = (float) musical / (float) hits;
        s.freqSpreadBins  = binMax - binMin;
    }

    int n = 0;
    double slope = 0, intercept = 0;
    regress (from, n, slope, intercept);
    s.slopeDbPerSec = (float) slope;

    double resid = 0.0;
    for (int64_t i = from; i <= frameIndex; ++i)
    {
        const auto& h = t.hist[(size_t) (i % historySize)];
        if (! h.hit)
            continue;
        const double e = h.levelDb - (intercept + slope * (double) (i - frameIndex) * frameSec);
        resid += e * e;
    }
    s.residualDb = n > 0 ? (float) std::sqrt (resid / n) : 0.0f;

    // The recent half of the window must not be fading either. This stops a
    // note's attack (rise, then decay) from looking like growth overall.
    int hn = 0;
    double hSlope = 0, hIntercept = 0;
    regress (frameIndex - std::max (3, W / 2) + 1, hn, hSlope, hIntercept);
    s.recentSlopeDbPerSec = (float) hSlope;

    // The tests, in order:
    if (hits < 3 || s.hitRatio < th.minHitRatio)                s.rejectedBy = "not persistent";
    else if (t.hist[(size_t) (frameIndex % historySize)].overtoneOfLouder)
                                                                 s.rejectedBy = "harmonic of a louder tone";
    else if (s.meanPnrDb < th.pnrDb)                             s.rejectedBy = "not sharp (PNR)";
    else if (s.musicalFraction > th.maxMusicalFraction)          s.rejectedBy = "has harmonics";
    else if (s.freqSpreadBins > th.maxFreqSpreadBins)            s.rejectedBy = "frequency moving";
    else if (s.slopeDbPerSec < th.minSlopeDbPerSec)              s.rejectedBy = "fading";
    else if (s.recentSlopeDbPerSec < th.minSlopeDbPerSec)        s.rejectedBy = "fading (recent)";
    else if (s.residualDb > th.maxResidualDb)                    s.rejectedBy = "level unsteady";

    return s;
}

bool FeedbackDetector::evaluate (const Track& t, Detection& out) const
{
    const auto s = measure (t);
    if (s.rejectedBy[0] != '\0')
        return false;

    out.freqHz        = s.freqHz;
    out.levelDb       = s.levelDb;
    out.pnrDb         = s.meanPnrDb;
    out.slopeDbPerSec = s.slopeDbPerSec;
    out.ageSec        = s.ageSec;
    out.trackId       = t.id;
    out.emergency     = false;
    return true;
}

TrackStats FeedbackDetector::getStatsNear (float freqHz) const
{
    const float bin = freqHz / binHz;
    const Track* best = nullptr;
    float bestDist = 3.0f;

    for (const auto& t : tracks)
    {
        if (! t.active)
            continue;
        const float d = std::abs (t.bin - bin);
        if (d < bestDist) { bestDist = d; best = &t; }
    }

    return best != nullptr ? measure (*best) : TrackStats {};
}

} // namespace ff

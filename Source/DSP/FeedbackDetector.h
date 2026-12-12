#pragma once

#include <array>
#include <cstdint>

// Feedback detector: plain C++ with no JUCE and no plugin code.
//
// Feed it one magnitude spectrum (in dB) per FFT frame. It tracks spectral
// peaks over time and reports a peak as feedback only when ALL of these hold
// over the persistence window:
//
//   1. Sharp:      peak-to-neighbour ratio (PNR) is high
//   2. Persistent: present in (almost) every frame for the whole window
//   3. Steady:     frequency barely moves (no vibrato or glide)
//   4. Not fading: level slope is flat or rising, and smooth
//   5. Pure:       no harmonics (2f, 3f) or sub-harmonics (f/2, f/3) nearby,
//                  which would suggest a sung or played note
//
// Peak frequencies are refined with parabolic interpolation.
//
// EMERGENCY (runaway) path: a sharp tone whose level climbs exponentially,
// at least ~2 dB per frame (~90 dB/s) for 4+ frames in a row, is a howl
// that is out of control. Music doesn't do that: a note's attack is over in
// 2-3 frames and slows down. Such a track is reported immediately (~0.1 s)
// with emergency = true, and keeps being reported while it is still within
// 10 dB of its peak level. Once it runs away, any harmonics it has are
// treated as clipping distortion of the howl, not as a musical note.
// A howl that is already saturated (very loud, rock-steady, extremely sharp,
// with only clipping-style 3f harmonics and no 2f) also counts as runaway.
//
// Any peak with a much louder peak at f/2 ... f/8 is a harmonic (distortion
// product) of that louder tone and is never notched by itself.
//
// No allocation after prepare(): all storage is fixed-size.
namespace ff
{

enum class DetectorMode { RingOut, Live };

struct DetectorSettings
{
    float sensitivity   = 0.5f;    // 0 = cautious ... 1 = very sensitive
    float persistenceMs = 300.0f;  // how long a peak must last
    DetectorMode mode   = DetectorMode::Live;
    float minFreqHz     = 60.0f;
    float maxFreqHz     = 16000.0f;
};

// The actual numbers the detector uses, derived from DetectorSettings.
struct DetectorThresholds
{
    float minLevelDb;           // ignore peaks quieter than this (dBFS)
    float candidatePnrDb;       // PNR needed to start tracking a peak
    float pnrDb;                // average PNR needed to call it feedback
    float minSlopeDbPerSec;     // level must not fall faster than this
    float maxResidualDb;        // level wobble allowed around the trend line
    float maxFreqSpreadBins;    // max peak-to-peak frequency drift in the window
    float harmonicRangeDb;      // a harmonic counts if within this many dB of the peak...
    float harmonicProminenceDb; // ...and sticks out of its own neighbourhood by this much
    float maxMusicalFraction;   // allowed fraction of frames where harmonics were seen
    float minHitRatio;          // fraction of frames the peak must be present
    int   windowFrames;         // persistence window, in FFT frames
};

struct Detection
{
    float freqHz;
    float levelDb;
    float pnrDb;
    float slopeDbPerSec;
    float ageSec;
    int   trackId;
    bool  emergency;    // runaway feedback: act now, fast and deep
};

// Per-track measurements for one frame (for tuning and debugging).
struct TrackStats
{
    bool  valid = false;        // a track exists near the requested frequency
    float freqHz = 0.0f;
    float ageSec = 0.0f;
    float hitRatio = 0.0f;
    float meanPnrDb = 0.0f;
    float musicalFraction = 0.0f;
    float freqSpreadBins = 0.0f;
    float slopeDbPerSec = 0.0f;
    float recentSlopeDbPerSec = 0.0f;
    float residualDb = 0.0f;
    float levelDb = -200.0f;
    const char* rejectedBy = "";  // first failed test, or "" if it's feedback
    int   harmonicReason = 0;     // most common harmonic match: 2 = 2f, 3 = 3f, 100+n = overtone n of f/n
    bool  runaway = false;        // emergency path triggered for this track
};

class FeedbackDetector
{
public:
    static constexpr int maxDetections = 8;
    static constexpr int maxTracks     = 24;
    static constexpr int maxCandidates = 24;
    static constexpr int historySize   = 128;   // frames (~2.7 s at 48 kHz / 1024 hop)
    static constexpr int maxBins       = 8193;  // supports FFT sizes up to 16384

    void prepare (double sampleRate, int fftSize, int hopSize);
    void setSettings (const DetectorSettings& s);
    void reset();

    // Analyse one frame (numBins = fftSize/2 + 1 values in dB). Returns the
    // number of detections in this frame.
    int processFrame (const float* magnitudesDb);

    int getNumDetections() const noexcept                 { return numDetections; }
    const Detection& getDetection (int i) const noexcept  { return detections[(size_t) i]; }

    // Time (seconds since reset) of the most recent frame's newest sample.
    double getTimeSec() const noexcept;

    const DetectorSettings&   getSettings() const noexcept   { return settings; }
    const DetectorThresholds& getThresholds() const noexcept { return th; }
    float getBinHz() const noexcept                          { return binHz; }

    // Measurements for the active track closest to freqHz (within 3 bins).
    TrackStats getStatsNear (float freqHz) const;

private:
    struct Candidate { float bin, levelDb, pnrDb; int harmonicReason; bool overtoneOfLouder; };

    struct HistoryEntry { bool hit; bool musical; float levelDb, pnrDb, bin; int harmonicReason; bool overtoneOfLouder; };

    struct Track
    {
        bool active = false;
        bool updated = false;
        int id = 0;
        int64_t startFrame = 0, lastHitFrame = 0;
        float bin = 0.0f;
        std::array<HistoryEntry, historySize> hist {};

        // Emergency (runaway) tracking
        int   risingRun = 0;          // consecutive frames rising by >= runawayStepDb
        float runStartLevelDb = 0.0f;
        float runPrevPeakDb = -200.0f;
        std::array<float, 3> lastSteps {};   // the most recent rises (dB per frame)
        std::array<float, 2> lastBinMoves {}; // how far the peak moved in the last 2 frames (bins)
        float runStartBin = 0.0f;
        bool  runaway = false;
        float peakLevelDb = -200.0f;
    };

    void updateThresholds();
    float neighbourFloor (const float* db, int k) const;
    float peakNear (const float* db, float binPos, int radius) const;
    // Returns 0 if no harmonic pattern found, otherwise a reason code (see TrackStats).
    int hasHarmonics (const float* db, float bin, float levelDb) const;
    // True if a much louder, sharp peak sits at bin/n (n = 2..8).
    bool isOvertoneOfLouder (const float* db, float bin, float levelDb) const;
    void updateRunaway (Track& t, const HistoryEntry& now, const HistoryEntry& prev, bool prevHit);
    bool isSaturatedHowl (const Track& t) const;
    bool evaluateEmergency (const Track& t, Detection& out) const;
    int allocateTrack();
    bool evaluate (const Track& t, Detection& out) const;
    TrackStats measure (const Track& t) const;

    DetectorSettings settings;
    DetectorThresholds th {};

    double sampleRate = 48000.0;
    int fftSize = 4096, hop = 1024, numBins = 2049;
    float binHz = 11.72f;
    double frameSec = 1024.0 / 48000.0;

    int64_t frameIndex = -1;
    int nextTrackId = 1;

    std::array<Track, maxTracks> tracks {};
    std::array<Candidate, maxCandidates> candidates {};
    int numCandidates = 0;

    std::array<Detection, maxDetections> detections {};
    int numDetections = 0;

    // Per-bin peak hold, decaying ~8 dB/s: "how loud was this frequency
    // recently", independent of track identity.
    std::array<float, maxBins> holdDb {};
    float recentPeakNear (float bin) const;
};

} // namespace ff

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <mutex>
#include <vector>
#include "DSP/FeedbackController.h"

// Connects the audio thread to the analysis.
//
//   audio thread  --(lock-free FIFO, copy of the audio)-->  analysis thread
//   analysis thread: FeedbackController (FFT -> detector -> notch planner)
//   analysis thread --(notch targets, atomics)-->            audio thread
//   analysis thread --(spectrum + snapshot, mutex)-->        GUI timers
//
// The audio thread never waits, locks or allocates.
class AnalysisEngine : private juce::Thread
{
public:
    // Parameter values, read lock-free by the analysis thread.
    struct Params
    {
        std::atomic<float>* mode = nullptr;           // 0 Ring-out, 1 Live, 2 Freeze
        std::atomic<float>* sensitivity = nullptr;    // 0..100
        std::atomic<float>* persistenceMs = nullptr;
        std::atomic<float>* maxDepthDb = nullptr;     // negative
        std::atomic<float>* q = nullptr;
        std::atomic<float>* releaseSec = nullptr;     // Live mode release time
        std::atomic<float>* emergencyDepthDb = nullptr; // negative; deepest a notch may go during strong feedback
        std::atomic<float>* gainDip = nullptr;        // 0/1: safety gain dip enabled
    };

    using NotchArray = std::array<NotchInfo, ff::NotchPlanner::numSlots>;

    // ---- Commands from the GUI (any thread). Applied by the analysis thread
    //      within ~5 ms, even when no audio is flowing.
    void requestClearFloating() noexcept     { clearFloatingRequested.store (true); }
    void requestClearAll() noexcept          { clearAllRequested.store (true); }
    void requestToggleLock (int slot) noexcept
    {
        if (slot >= 0 && slot < ff::NotchPlanner::numSlots)
            lockToggleMask.fetch_or (1u << slot);
    }

    // ---- Saving / loading notches (message thread).
    // Restore: the notches are applied by the analysis thread as soon as it runs.
    // Until then, getNotchesForSave() returns the pending set, so saving a
    // project right after loading it doesn't lose the notches.
    void requestRestore (const NotchArray& notches);
    NotchArray getNotchesForSave();

    static constexpr int numSlots = ff::NotchPlanner::numSlots;
    static constexpr double recentHoldSec = FeedbackController::recentHoldSec;

    AnalysisEngine();
    ~AnalysisEngine() override;

    // Message thread, before prepare().
    void connect (const Params& p) { params = p; }

    // Message thread, from prepareToPlay (audio is stopped at that point).
    void prepare (double newSampleRate);

    // AUDIO THREAD. Mixes all channels down to mono and copies them into the FIFO.
    // If the FIFO is full (analysis thread stalled), extra samples are dropped.
    void pushBlock (const juce::AudioBuffer<float>& buffer, int numChannels) noexcept;

    // AUDIO THREAD. Current notch target for a slot (depth 0 = off).
    void getNotchTarget (int slot, float& freqHz, float& depthDb) const noexcept
    {
        freqHz  = notchTargets[(size_t) slot].freqHz.load (std::memory_order_relaxed);
        depthDb = notchTargets[(size_t) slot].depthDb.load (std::memory_order_relaxed);
    }

    // AUDIO THREAD. True while the safety gain dip should be applied.
    bool isGainDipWanted() const noexcept { return gainDipWanted.load (std::memory_order_relaxed); }

    // GUI thread. Copies the newest spectrum into `dest`. Returns the frame
    // counter, so the caller can tell whether anything changed.
    uint32_t getLatestSpectrum (std::vector<float>& dest, double& sr);

    // GUI thread.
    DetectionSnapshot getDetections();

private:
    static constexpr int fifoSize  = 1 << 15; // ~0.7 s at 48 kHz: plenty of headroom
    static constexpr int readChunk = 1024;

    void run() override;
    ControllerSettings readSettings() const;
    void publishNotchTargets();
    bool handleCommands();   // analysis thread; true if anything changed

    std::atomic<bool> clearFloatingRequested { false }, clearAllRequested { false };
    std::atomic<uint32_t> lockToggleMask { 0 };
    bool restorePending = false;   // guarded by sharedMutex
    NotchArray pendingRestore {};  // guarded by sharedMutex

    Params params;

    juce::AbstractFifo fifo { fifoSize };
    std::vector<float> fifoBuffer;
    std::vector<float> readScratch;

    std::atomic<double> sampleRate { 48000.0 };
    std::atomic<bool> resetRequested { true };

    FeedbackController controller;   // analysis thread only

    struct NotchTarget
    {
        std::atomic<float> freqHz { 1000.0f };
        std::atomic<float> depthDb { 0.0f };
    };
    std::array<NotchTarget, numSlots> notchTargets;
    std::atomic<bool> gainDipWanted { false };

    // Shared with the GUI (guarded by sharedMutex; never touched by the audio thread)
    std::mutex sharedMutex;
    std::vector<float> latestDb;
    double latestSampleRate = 48000.0;
    uint32_t frameCounter = 0;
    DetectionSnapshot published;
};

#include "Plugin/AnalysisEngine.h"

AnalysisEngine::AnalysisEngine()
    : juce::Thread ("Feedback Finder analysis"),
      fifoBuffer ((size_t) fifoSize, 0.0f),
      readScratch ((size_t) readChunk, 0.0f),
      latestDb ((size_t) SpectrumAnalyser::numBins, -200.0f)
{
}

AnalysisEngine::~AnalysisEngine()
{
    stopThread (2000);
}

void AnalysisEngine::prepare (double newSampleRate)
{
    sampleRate.store (newSampleRate);
    resetRequested.store (true);

    if (! isThreadRunning())
        startThread (juce::Thread::Priority::normal);
}

void AnalysisEngine::pushBlock (const juce::AudioBuffer<float>& buffer, int numChannels) noexcept
{
    const int numSamples = buffer.getNumSamples();
    if (numChannels <= 0 || numSamples <= 0)
        return;

    const float gain = 1.0f / (float) numChannels;
    const auto scope = fifo.write (juce::jmin (numSamples, fifo.getFreeSpace()));

    auto copyRange = [&] (int fifoStart, int count, int srcOffset)
    {
        for (int i = 0; i < count; ++i)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                sum += buffer.getSample (ch, srcOffset + i);
            fifoBuffer[(size_t) (fifoStart + i)] = sum * gain;
        }
    };

    copyRange (scope.startIndex1, scope.blockSize1, 0);
    copyRange (scope.startIndex2, scope.blockSize2, scope.blockSize1);
}

uint32_t AnalysisEngine::getLatestSpectrum (std::vector<float>& dest, double& sr)
{
    std::lock_guard<std::mutex> lock (sharedMutex);
    dest = latestDb;   // same size every time, so no reallocation after the first call
    sr = latestSampleRate;
    return frameCounter;
}

DetectionSnapshot AnalysisEngine::getDetections()
{
    std::lock_guard<std::mutex> lock (sharedMutex);
    return published;
}

ControllerSettings AnalysisEngine::readSettings() const
{
    ControllerSettings s;
    if (params.mode != nullptr)          s.mode          = juce::jlimit (0, 2, (int) std::lround (params.mode->load()));
    if (params.sensitivity != nullptr)   s.sensitivity   = params.sensitivity->load() / 100.0f;
    if (params.persistenceMs != nullptr) s.persistenceMs = params.persistenceMs->load();
    if (params.maxDepthDb != nullptr)    s.maxDepthDb    = params.maxDepthDb->load();
    if (params.q != nullptr)             s.q             = params.q->load();
    if (params.releaseSec != nullptr)    s.releaseSec    = params.releaseSec->load();
    if (params.emergencyDepthDb != nullptr) s.emergencyMaxDepthDb = params.emergencyDepthDb->load();
    if (params.gainDip != nullptr)       s.gainDip       = params.gainDip->load() > 0.5f;
    return s;
}

void AnalysisEngine::requestRestore (const NotchArray& notches)
{
    {
        std::lock_guard<std::mutex> lock (sharedMutex);
        pendingRestore = notches;
        restorePending = true;
        published.notches = notches;   // GUI shows them straight away
    }

    // Let the audio thread use them immediately too. The analysis thread will
    // publish the same values once it applies the restore.
    for (size_t i = 0; i < notches.size(); ++i)
    {
        notchTargets[i].freqHz.store (notches[i].freqHz);
        notchTargets[i].depthDb.store (notches[i].active ? notches[i].depthDb : 0.0f);
    }
}

AnalysisEngine::NotchArray AnalysisEngine::getNotchesForSave()
{
    std::lock_guard<std::mutex> lock (sharedMutex);
    return restorePending ? pendingRestore : published.notches;
}

bool AnalysisEngine::handleCommands()
{
    bool changed = false;
    auto& planner = controller.getPlanner();
    const double now = controller.getTimeSec();

    // 1. Restore from a saved project
    {
        NotchArray toRestore {};
        bool doRestore = false;
        {
            std::lock_guard<std::mutex> lock (sharedMutex);
            if (restorePending)
            {
                toRestore = pendingRestore;
                restorePending = false;
                doRestore = true;
            }
        }

        if (doRestore)
        {
            for (int i = 0; i < numSlots; ++i)
            {
                const auto& n = toRestore[(size_t) i];
                ff::NotchSlot s;
                if (n.active && n.depthDb < 0.0f && n.freqHz > 20.0f)
                {
                    s.active = true;
                    s.freqHz = n.freqHz;
                    s.depthDb = n.depthDb;      // clamped to max depth by the planner
                    s.locked = n.locked;
                    s.createdSec = s.lastActionSec = s.lastDetectSec = now;
                }
                planner.setSlot (i, s);
            }
            changed = true;
        }
    }

    // 2. Buttons
    if (clearAllRequested.exchange (false))
    {
        planner.clearAll();
        changed = true;
    }

    if (clearFloatingRequested.exchange (false))
    {
        planner.clearFloating();
        changed = true;
    }

    if (const uint32_t mask = lockToggleMask.exchange (0); mask != 0)
    {
        for (int i = 0; i < numSlots; ++i)
            if ((mask & (1u << i)) != 0)
            {
                const auto& s = planner.getSlots()[(size_t) i];
                planner.setLocked (i, ! s.locked);
            }
        changed = true;
    }

    if (changed)
    {
        controller.refreshSnapshot();
        publishNotchTargets();

        std::lock_guard<std::mutex> lock (sharedMutex);
        published.notches = controller.getSnapshot().notches;
    }

    return changed;
}

void AnalysisEngine::publishNotchTargets()
{
    const auto& slots = controller.getPlanner().getSlots();
    for (size_t i = 0; i < slots.size(); ++i)
    {
        notchTargets[i].freqHz.store (slots[i].freqHz, std::memory_order_relaxed);
        notchTargets[i].depthDb.store (slots[i].active ? slots[i].depthDb : 0.0f, std::memory_order_relaxed);
    }
}

void AnalysisEngine::run()
{
    while (! threadShouldExit())
    {
        if (resetRequested.exchange (false))
        {
            controller.setSettings (readSettings());
            controller.prepare (sampleRate.load());
        }

        controller.setSettings (readSettings());   // cheap; only applies real changes
        handleCommands();

        if (params.gainDip != nullptr && params.gainDip->load() < 0.5f)
            gainDipWanted.store (false, std::memory_order_relaxed);   // switched off: release at once

        const int ready = fifo.getNumReady();
        if (ready == 0)
        {
            wait (5);
            continue;
        }

        const int n = juce::jmin (ready, readChunk);
        {
            const auto scope = fifo.read (n);
            for (int i = 0; i < scope.blockSize1; ++i)
                readScratch[(size_t) i] = fifoBuffer[(size_t) (scope.startIndex1 + i)];
            for (int i = 0; i < scope.blockSize2; ++i)
                readScratch[(size_t) (scope.blockSize1 + i)] = fifoBuffer[(size_t) (scope.startIndex2 + i)];
        }

        const double sr = sampleRate.load();
        controller.process (readScratch.data(), n, [this, sr] (const float* db)
        {
            publishNotchTargets();
            gainDipWanted.store (controller.getSnapshot().gainDipWanted, std::memory_order_relaxed);

            std::lock_guard<std::mutex> lock (sharedMutex);
            std::copy (db, db + SpectrumAnalyser::numBins, latestDb.begin());
            latestSampleRate = sr;
            ++frameCounter;
            published = controller.getSnapshot();
        });
    }
}

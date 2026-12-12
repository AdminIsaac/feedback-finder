// FeedbackFinderCLI: runs the plugin's detector on WAV files.
//
//   FeedbackFinderCLI generate [outDir]
//   FeedbackFinderCLI analyse <file.wav> [--mode live|ringout] [--sensitivity 0.5]
//                             [--persistence 300] [--maxdepth -12] [--verbose]
//   FeedbackFinderCLI selftest [dir]

#include <juce_audio_formats/juce_audio_formats.h>
#include <iostream>

#include "DSP/SpectrumAnalyser.h"
#include "DSP/FeedbackDetector.h"
#include "DSP/NotchPlanner.h"
#include "TestSignals.h"
#include "StressSim.h"
#include "Plugin/AnalysisEngine.h"
#include "DSP/FeedbackController.h"
#include "DSP/NotchFilterBank.h"

namespace
{
    struct Options
    {
        ff::DetectorSettings detector;
        ff::PlannerSettings  planner;
        bool verbose = false;
        bool quiet = false;
        float debugHz = 0.0f;   // > 0: print the tests for the peak nearest this frequency
    };

    struct Report
    {
        int framesWithDetection = 0;
        double firstDetectionSec = -1.0;
        std::vector<float> frequencies;   // distinct detected frequencies
        int notchesCreated = 0;
    };

    void print (const juce::String& s) { std::cout << s << std::endl; }

    juce::String fmt (double v, int decimals) { return juce::String (v, decimals); }

    ff::PlannerMode plannerMode (ff::DetectorMode m)
    {
        return m == ff::DetectorMode::RingOut ? ff::PlannerMode::RingOut : ff::PlannerMode::Live;
    }

    Report analyse (const juce::AudioBuffer<float>& mono, double sampleRate, const Options& opt)
    {
        SpectrumAnalyser analyser (1024);
        ff::FeedbackDetector detector;
        detector.prepare (sampleRate, SpectrumAnalyser::fftSize, analyser.getHopSize());
        detector.setSettings (opt.detector);

        ff::NotchPlanner planner;
        planner.setSettings (opt.planner);
        const auto mode = plannerMode (opt.detector.mode);

        Report rep;

        if (! opt.quiet)
        {
            const auto& t = detector.getThresholds();
            print ("Sample rate " + fmt (sampleRate, 0) + " Hz, bin width " + fmt (detector.getBinHz(), 2)
                   + " Hz, mode " + (opt.detector.mode == ff::DetectorMode::RingOut ? "RING-OUT" : "LIVE")
                   + ", sensitivity " + fmt (opt.detector.sensitivity, 2));
            print ("Thresholds: PNR >= " + fmt (t.pnrDb, 1) + " dB, level >= " + fmt (t.minLevelDb, 0)
                   + " dBFS, window " + juce::String (t.windowFrames) + " frames ("
                   + fmt (t.windowFrames * analyser.getHopSize() / sampleRate * 1000.0, 0) + " ms), slope >= "
                   + fmt (t.minSlopeDbPerSec, 1) + " dB/s");
            print ("");
            print ("  time      freq        level    PNR    slope    action");
        }

        auto addFrequency = [&rep] (float f)
        {
            for (float g : rep.frequencies)
                if (std::abs (g - f) <= juce::jmax (0.015f * g, 12.0f))
                    return;
            rep.frequencies.push_back (f);
        };

        analyser.process (mono.getReadPointer (0), mono.getNumSamples(), [&] (const float* db)
        {
            const int n = detector.processFrame (db);
            const double now = detector.getTimeSec();
            planner.update (now, mode);

            if (opt.debugHz > 0.0f)
            {
                const auto s = detector.getStatsNear (opt.debugHz);
                if (s.valid)
                    print ("  [debug] " + fmt (now, 3) + " s  " + fmt (s.freqHz, 1) + " Hz  lvl " + fmt (s.levelDb, 1)
                           + "  age " + fmt (s.ageSec, 2) + "  hits " + fmt (s.hitRatio, 2)
                           + "  PNR " + fmt (s.meanPnrDb, 1) + "  harm " + fmt (s.musicalFraction, 2)
                           + (s.harmonicReason == 0 ? juce::String() : s.harmonicReason < 100 ? " (" + juce::String (s.harmonicReason) + "f)" : " (n=" + juce::String (s.harmonicReason - 100) + ")")
                           + "  spread " + fmt (s.freqSpreadBins, 2) + "  slope " + fmt (s.slopeDbPerSec, 1)
                           + "/" + fmt (s.recentSlopeDbPerSec, 1) + "  resid " + fmt (s.residualDb, 2)
                           + "  -> " + (s.rejectedBy[0] != '\0' ? juce::String (s.rejectedBy) : juce::String ("FEEDBACK")));
                else
                    print ("  [debug] " + fmt (now, 3) + " s  (no peak tracked near " + fmt (opt.debugHz, 1) + " Hz)");
            }

            if (n > 0)
            {
                ++rep.framesWithDetection;
                if (rep.firstDetectionSec < 0.0)
                    rep.firstDetectionSec = now;
            }

            for (int i = 0; i < n; ++i)
            {
                const auto& d = detector.getDetection (i);
                addFrequency (d.freqHz);

                const auto act = planner.onDetection (d.freqHz, now, mode);

                juce::String action;
                using T = ff::NotchAction::Type;
                switch (act.type)
                {
                    case T::Created:    action = "NEW notch #" + juce::String (act.slot + 1) + " at " + fmt (act.depthDb, 1) + " dB";
                                        ++rep.notchesCreated; break;
                    case T::Replaced:   action = "REPLACE notch #" + juce::String (act.slot + 1) + " (was " + fmt (act.replacedFreqHz, 1)
                                                 + " Hz) at " + fmt (act.depthDb, 1) + " dB";
                                        ++rep.notchesCreated; break;
                    case T::Deepened:   action = "DEEPEN notch #" + juce::String (act.slot + 1) + " to " + fmt (act.depthDb, 1) + " dB"; break;
                    case T::AtMaxDepth: action = "notch #" + juce::String (act.slot + 1) + " already at max depth"; break;
                    case T::SlotsFull:  action = "all 8 slots full (locked) - no notch"; break;
                    case T::Ignored:    action = "ignored (music check removed a notch here recently)"; break;
                    case T::None:       break;
                }

                if (! opt.quiet && (opt.verbose || action.isNotEmpty()))
                    print ("  " + fmt (now, 3).paddedLeft (' ', 6) + " s  "
                           + (fmt (d.freqHz, 1) + " Hz").paddedLeft (' ', 10) + "  "
                           + (fmt (d.levelDb, 1)).paddedLeft (' ', 6) + " dB  "
                           + fmt (d.pnrDb, 0).paddedLeft (' ', 3) + " dB  "
                           + (fmt (d.slopeDbPerSec, 1)).paddedLeft (' ', 5) + " dB/s  "
                           + action);
            }
        });

        if (! opt.quiet)
        {
            print ("");
            if (rep.frequencies.empty())
            {
                print ("Result: no feedback detected.");
            }
            else
            {
                juce::String freqs;
                for (float f : rep.frequencies)
                    freqs << fmt (f, 1) << " Hz  ";
                print ("Result: feedback detected at " + freqs);
                print ("First detection at " + fmt (rep.firstDetectionSec, 3) + " s, "
                       + juce::String (rep.framesWithDetection) + " frames with detections.");
            }

            print ("Final notches:");
            for (int i = 0; i < ff::NotchPlanner::numSlots; ++i)
            {
                const auto& s = planner.getSlots()[(size_t) i];
                if (s.active)
                    print ("  #" + juce::String (i + 1) + "  " + fmt (s.freqHz, 1) + " Hz  "
                           + fmt (s.depthDb, 1) + " dB  " + (s.locked ? "locked" : "floating"));
            }
        }

        return rep;
    }

    struct TestFile { juce::String name; double sampleRate; std::function<juce::AudioBuffer<float> (double)> make; };

    std::vector<TestFile> testFiles()
    {
        return {
            { "feedback_growing_48k.wav", 48000.0, [] (double sr) { return TestSignals::growingFeedback (sr, 2512.3f); } },
            { "feedback_growing_44k.wav", 44100.0, [] (double sr) { return TestSignals::growingFeedback (sr, 2512.3f); } },
            { "feedback_low_48k.wav",     48000.0, [] (double sr) { return TestSignals::growingFeedback (sr, 187.4f); } },
            { "musical_notes_48k.wav",    48000.0, [] (double sr) { return TestSignals::musicalNotes (sr); } },
            // 1150 Hz is not a harmonic of any note in the music's scale.
            { "sine_in_music_48k.wav",    48000.0, [] (double sr) { return TestSignals::sineInMusic (sr, 1150.0f); } },
            // 1234.7 Hz = 5 x B3 (246.94 Hz): sits ON the harmonic series of notes being played.
            // The hardest case, which is only caught once the tone dominates.
            { "sine_on_harmonic_48k.wav", 48000.0, [] (double sr) { return TestSignals::sineInMusic (sr, 1234.7f); } },
            // Church band: pads, choir with vibrato, piano with long tails, nearly
            // pure flute (some notes held straight). No feedback at all.
            { "music_bed_48k.wav",        48000.0, [] (double sr) { return TestSignals::musicBed (sr, 30.0, 5); } },
            { "music_bed_44k.wav",        44100.0, [] (double sr) { return TestSignals::musicBed (sr, 30.0, 9); } },
        };
    }

    int generate (const juce::File& dir)
    {
        if (! dir.createDirectory())
        {
            print ("Could not create " + dir.getFullPathName());
            return 1;
        }

        for (const auto& t : testFiles())
        {
            const auto file = dir.getChildFile (t.name);
            if (! TestSignals::writeWav (file, t.make (t.sampleRate), t.sampleRate))
            {
                print ("FAILED to write " + file.getFullPathName());
                return 1;
            }
            print ("Wrote " + file.getFullPathName());
        }
        return 0;
    }

    bool near (float f, float target, float tolHz) { return std::abs (f - target) <= tolHz; }

    // ------------------------------------------------------------------------
    // Feedback loop simulator
    //
    //   mic     = voice + room (speaker output, 10 ms ago)
    //   speaker = plugin (mic)          [or just mic, without the plugin]
    //
    // The "room" is a little broadband reflection plus two resonances
    // (2480 Hz and 790 Hz). The loop gain rises slowly, like someone pushing
    // the mic gain up during a ring-out. Without the plugin the system howls;
    // with it, the notches should keep it stable.
    // ------------------------------------------------------------------------
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

        void bandpass (double f, double q, double sr)   // 0 dB at the centre
        {
            const double w0 = juce::MathConstants<double>::twoPi * f / sr;
            const double alpha = std::sin (w0) / (2.0 * q), a0 = 1.0 + alpha;
            b0 = alpha / a0; b1 = 0.0; b2 = -alpha / a0;
            a1 = -2.0 * std::cos (w0) / a0; a2 = (1.0 - alpha) / a0;
        }

        double process (double x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    struct LoopResult
    {
        float maxRmsDb = -200.0f;        // loudest 0.5 s window after the first 2 s
        float baselineRmsDb = -200.0f;   // level during the first 2 s (no feedback yet)
        float deepestNotchDb = 0.0f;
        std::vector<float> notchFreqs;
    };

    LoopResult loopSim (bool withPlugin, int mode, float maxDepthDb, bool printProgress,
                        const juce::File& outWav = {})
    {
        const double sr = 48000.0;
        const double seconds = 30.0;
        const int total = (int) (sr * seconds);
        const int block = 128;
        const int delay = 480;   // 10 ms speaker-to-mic

        auto voice = TestSignals::pinkNoise (sr, seconds, -40.0f, 7);
        juce::AudioBuffer<float> output (1, total);
        output.clear();

        Biquad room1, room2;
        room1.bandpass (2480.0, 15.0, sr);
        room2.bandpass (790.0, 15.0, sr);

        FeedbackController controller;
        ControllerSettings cs;
        cs.mode = mode;
        cs.maxDepthDb = maxDepthDb;
        cs.emergencyMaxDepthDb = maxDepthDb;   // strict: never deeper than maxDepthDb
        controller.setSettings (cs);
        controller.prepare (sr);

        ff::NotchFilterBank bank;
        bank.setQ (cs.q);
        bank.prepare (sr);

        std::vector<float> mic ((size_t) block);
        LoopResult res;
        double windowSum = 0.0, baselineSum = 0.0;
        int windowCount = 0, baselineCount = 0;

        for (int pos = 0; pos < total; pos += block)
        {
            const int n = juce::jmin (block, total - pos);

            for (int i = 0; i < n; ++i)
            {
                const int t = pos + i;
                const double g = 0.3 + (1.7 - 0.3) * t / (double) total;   // rising loop gain
                const double d = t >= delay ? output.getSample (0, t - delay) : 0.0;
                const double fb = g * (0.1 * d + room1.process (d) + 0.75 * room2.process (d));
                mic[(size_t) i] = voice.getSample (0, t) + (float) fb;
            }

            if (withPlugin)
            {
                controller.process (mic.data(), n);   // analysis copy (input, before the notches)

                const auto& slots = controller.getPlanner().getSlots();
                for (int s = 0; s < ff::NotchFilterBank::numSlots; ++s)
                    bank.setTarget (s, slots[(size_t) s].freqHz,
                                    slots[(size_t) s].active ? juce::jmax (maxDepthDb, slots[(size_t) s].depthDb) : 0.0f);

                float* chans[] = { mic.data() };
                bank.process (chans, 1, n);
            }

            for (int i = 0; i < n; ++i)
            {
                const float y = std::tanh (mic[(size_t) i]);   // amplifier clipping
                output.setSample (0, pos + i, y);

                if (pos + i < (int) (2.0 * sr)) { baselineSum += (double) y * y; ++baselineCount; }
                windowSum += (double) y * y;
                ++windowCount;
            }

            if (windowCount >= (int) (0.5 * sr))
            {
                const float rmsDb = 10.0f * std::log10 ((float) (windowSum / windowCount) + 1.0e-20f);
                const double tSec = (pos + n) / sr;
                if (tSec > 2.0)
                    res.maxRmsDb = juce::jmax (res.maxRmsDb, rmsDb);

                if (printProgress && std::fmod (tSec, 2.0) < 0.5)
                {
                    juce::String notchText;
                    for (const auto& s : controller.getPlanner().getSlots())
                        if (s.active)
                            notchText << fmt (s.freqHz, 0) << "Hz/" << fmt (s.depthDb, 0) << "dB  ";

                    print ("  t=" + fmt (tSec, 1).paddedLeft (' ', 4) + " s  loop gain "
                           + fmt (0.3 + 1.4 * tSec / seconds, 2) + "  output " + fmt (rmsDb, 1).paddedLeft (' ', 6)
                           + " dBFS  " + (withPlugin ? notchText : juce::String()));
                }
                windowSum = 0.0;
                windowCount = 0;
            }
        }

        res.baselineRmsDb = 10.0f * std::log10 ((float) (baselineSum / juce::jmax (1, baselineCount)) + 1.0e-20f);
        for (const auto& s : controller.getPlanner().getSlots())
            if (s.active)
            {
                res.notchFreqs.push_back (s.freqHz);
                res.deepestNotchDb = juce::jmin (res.deepestNotchDb, s.depthDb);
            }

        if (outWav != juce::File())
            TestSignals::writeWav (outWav, output, sr);

        return res;
    }

    int loopSimCommand (int mode, const juce::File& dir)
    {
        dir.createDirectory();

        print ("=== WITHOUT the plugin ===");
        const auto off = loopSim (false, mode, -12.0f, true, dir.getChildFile ("loop_without_plugin.wav"));
        print ("  loudest: " + fmt (off.maxRmsDb, 1) + " dBFS (baseline " + fmt (off.baselineRmsDb, 1) + ")");
        print ("");
        print (juce::String ("=== WITH the plugin (") + (mode == 0 ? "Ring-out" : "Live") + " mode) ===");
        const auto on = loopSim (true, mode, -12.0f, true, dir.getChildFile ("loop_with_plugin.wav"));
        print ("  loudest: " + fmt (on.maxRmsDb, 1) + " dBFS (baseline " + fmt (on.baselineRmsDb, 1) + ")");
        print ("");
        print ("Output WAVs written to " + dir.getFullPathName() + " - listen to both!");
        return 0;
    }

    int selftest (const juce::File& dir)
    {
        if (generate (dir) != 0)
            return 1;

        int failures = 0;
        auto check = [&failures] (bool ok, const juce::String& what)
        {
            print (juce::String (ok ? "  PASS  " : "  FAIL  ") + what);
            failures += ok ? 0 : 1;
        };

        for (auto mode : { ff::DetectorMode::Live, ff::DetectorMode::RingOut })
        {
            Options opt;
            opt.detector.mode = mode;

            print ("");
            print (juce::String ("===== ") + (mode == ff::DetectorMode::Live ? "LIVE" : "RING-OUT") + " mode =====");

            for (const auto& t : testFiles())
            {
                juce::AudioBuffer<float> mono;
                double sr = 0.0;
                juce::String err;
                if (! TestSignals::readMono (dir.getChildFile (t.name), mono, sr, err))
                {
                    check (false, err);
                    continue;
                }

                print ("");
                print ("--- " + t.name + " ---");
                const auto rep = analyse (mono, sr, opt);

                juce::String found;
                for (float f : rep.frequencies)
                    found << fmt (f, 1) << " Hz ";

                if (t.name.startsWith ("feedback_growing"))
                {
                    check (rep.frequencies.size() == 1 && near (rep.frequencies[0], 2512.3f, 2.0f),
                           "detects exactly 2512.3 Hz (+/-2 Hz). Found: " + found);
                    check (rep.firstDetectionSec > 1.0 && rep.firstDetectionSec < 3.5,
                           "caught within 2.5 s of onset (first at " + fmt (rep.firstDetectionSec, 2) + " s)");
                }
                else if (t.name.startsWith ("feedback_low"))
                {
                    check (rep.frequencies.size() == 1 && near (rep.frequencies[0], 187.4f, 2.0f),
                           "detects exactly 187.4 Hz (+/-2 Hz). Found: " + found);
                }
                else if (t.name.startsWith ("musical_notes"))
                {
                    check (rep.frequencies.empty(), "no detections on musical notes. Found: " + found);
                }
                else if (t.name.startsWith ("music_bed"))
                {
                    check (rep.frequencies.empty(), "no detections on the church-band mix (pads, choir, flute, reverb). Found: " + found);
                }
                else if (t.name.startsWith ("sine_in_music"))
                {
                    check (rep.frequencies.size() == 1 && near (rep.frequencies[0], 1150.0f, 2.0f),
                           "detects only 1150 Hz (+/-2 Hz). Found: " + found);
                    check (rep.firstDetectionSec > 3.0 && rep.firstDetectionSec < 6.0,
                           "caught within 3 s of onset (first at " + fmt (rep.firstDetectionSec, 2) + " s)");
                }
                else if (t.name.startsWith ("sine_on_harmonic"))
                {
                    check (rep.frequencies.size() == 1 && near (rep.frequencies[0], 1234.7f, 2.0f),
                           "eventually detects only 1234.7 Hz (+/-2 Hz). Found: " + found
                           + "(first at " + fmt (rep.firstDetectionSec, 2) + " s)");
                }
            }
        }

        // ---- Closed-loop feedback simulation ----------------------------------
        print ("");
        print ("===== Feedback loop simulation (loop gain rises 0.3 -> 1.7 over 30 s) =====");
        {
            const auto off = loopSim (false, 0, -12.0f, false);
            check (off.maxRmsDb > -10.0f, "without plugin the loop howls (loudest " + fmt (off.maxRmsDb, 1) + " dBFS)");

            for (int mode : { 0, 1 })
            {
                const juce::String name = mode == 0 ? "Ring-out" : "Live";
                const auto on = loopSim (true, mode, -12.0f, false);
                check (on.maxRmsDb < on.baselineRmsDb + 6.0f,
                       name + ": plugin keeps it stable (loudest " + fmt (on.maxRmsDb, 1) + " dBFS, baseline "
                       + fmt (on.baselineRmsDb, 1) + ")");
                check (on.deepestNotchDb >= -12.0f - 0.01f,
                       name + ": no notch deeper than max -12 dB (deepest " + fmt (on.deepestNotchDb, 1) + ")");

                bool hasResonance = false;
                for (float f : on.notchFreqs)
                    hasResonance |= std::abs (f - 2480.0f) < 120.0f;
                check (hasResonance, name + ": notch placed near the 2480 Hz room resonance");
            }

            const auto shallow = loopSim (true, 0, -6.0f, false);
            check (shallow.deepestNotchDb >= -6.0f - 0.01f,
                   "max depth -6 dB respected (deepest " + fmt (shallow.deepestNotchDb, 1) + " dB)");
        }

        // ---- Strong feedback (closed loop) ------------------------------------
        print ("");
        print ("===== Strong feedback (fader jumps, clipping, drift, music) =====");
        {
            auto findScenario = [] (const juce::String& name)
            {
                for (auto& s : StressSim::scenarios())
                    if (s.name == name)
                        return s;
                return StressSim::Scenario {};
            };

            for (int mode : { 0, 1 })
            {
                const juce::String name = mode == 0 ? "Ring-out" : "Live";
                StressSim::Options o;
                o.mode = mode;

                const auto jump = StressSim::run (findScenario ("jump"), o);
                check (jump.controlSec >= 0.0f && jump.controlSec < 1.0f,
                       name + ": +12 dB fader jump under control within 1 s (took " + fmt (jump.controlSec, 2) + " s)");

                const auto jc = StressSim::run (findScenario ("jumpclip"), o);
                check (jc.controlSec >= 0.0f && jc.controlSec < 2.0f,
                       name + ": +16 dB jump with clipping under control within 2 s (took " + fmt (jc.controlSec, 2) + " s)");
                check (jc.deepestEverDb >= -32.01f,
                       name + ": never deeper than emergency max -32 dB (deepest " + fmt (jc.deepestEverDb, 1) + ")");
                check (jc.maxGainDipDb == 0.0f, name + ": gain dip stays off when disabled");

                const auto back = StressSim::run (findScenario ("jumpback"), o);
                check (back.controlSec >= 0.0f && back.controlSec < 2.0f,
                       name + ": shove-and-recover under control within 2 s (took " + fmt (back.controlSec, 2) + " s)");
                check (back.deepestEverDb < -12.5f && back.beyondNormalAtEnd == 0,
                       name + ": emergency depth used (deepest " + fmt (back.deepestEverDb, 0)
                       + " dB) and relaxed back to the normal max afterwards");

                for (const char* sn : { "rising", "hot", "drift" })
                {
                    const auto r = StressSim::run (findScenario (sn), o);
                    check (r.howlSec <= 1.0f,
                           name + ": '" + sn + "' howls for at most 1 s (" + fmt (r.howlSec, 2) + " s)");
                }

                const auto music = StressSim::run (findScenario ("music"), o);
                check (music.falseNotches == 0 && music.howlSec <= 0.5f,
                       name + ": band playing into a rising loop: no notches on the music ("
                       + juce::String (music.falseNotches) + "), howl " + fmt (music.howlSec, 2) + " s");
            }

            // Emergency depth range and the gain dip
            StressSim::Options deep;
            deep.emergencyDepthDb = -48.0f;
            const auto d48 = StressSim::run (findScenario ("jumpclip"), deep);
            check (d48.deepestEverDb >= -48.01f && d48.controlSec >= 0.0f,
                   "emergency max -48 dB: respected and controlled (deepest " + fmt (d48.deepestEverDb, 1) + ")");

            StressSim::Options off12;
            off12.emergencyDepthDb = -12.0f;
            const auto d12 = StressSim::run (findScenario ("jump"), off12);
            check (d12.deepestEverDb >= -12.01f,
                   "emergency max = max depth: never deeper than -12 dB (deepest " + fmt (d12.deepestEverDb, 1) + ")");

            StressSim::Options dipOn;
            dipOn.gainDip = true;
            const auto dj = StressSim::run (findScenario ("jumpclip"), dipOn);
            check (dj.maxGainDipDb <= -5.0f && dj.maxGainDipDb >= -6.01f && dj.finalGainDipDb > -0.1f,
                   "gain dip: dips up to -6 dB during the howl (" + fmt (dj.maxGainDipDb, 1)
                   + ") and is fully back at the end (" + fmt (dj.finalGainDipDb, 2) + ")");
            for (int mode : { 0, 1 })
            {
                dipOn.mode = mode;
                const auto dm = StressSim::run (findScenario ("music"), dipOn);
                const auto dr = StressSim::run (findScenario ("rising"), dipOn);
                check (dm.maxGainDipDb == 0.0f && dr.maxGainDipDb == 0.0f,
                       juce::String (mode == 0 ? "Ring-out" : "Live") + ": gain dip never triggers on music or a slow push");
            }
        }

        // ---- Music self-check --------------------------------------------------
        print ("");
        print ("===== Music self-check (a steady tone that does not respond to its notch) =====");
        for (int mode : { 0, 1 })
        {
            const juce::String name = mode == 0 ? "Ring-out" : "Live";
            const double sr = 48000.0;

            // Open loop: a steady, pure 1000 Hz tone at -30 dBFS (a test tone,
            // a very pure synth or flute note held for 12 s). A notch can't
            // change it, so it must be recognised as not-feedback.
            auto tone = TestSignals::pinkNoise (sr, 12.0, -60.0f, 3);
            for (int i = 0; i < tone.getNumSamples(); ++i)
                tone.addSample (0, i, 0.0316f * (float) std::sin (juce::MathConstants<double>::twoPi * 1000.0 * i / sr));

            FeedbackController c;
            ControllerSettings cs;
            cs.mode = mode;
            c.setSettings (cs);
            c.prepare (sr);

            bool everNotched = false;
            for (int pos = 0; pos < tone.getNumSamples(); pos += 128)
            {
                c.process (tone.getReadPointer (0, pos), juce::jmin (128, tone.getNumSamples() - pos));
                everNotched |= c.getPlanner().getNumActive() > 0;
            }

            check (everNotched && c.getSnapshot().numRejectedAsMusic >= 1 && c.getPlanner().getNumActive() == 0,
                   name + ": steady tone notched, then removed by the music check and left alone ("
                   + juce::String (c.getSnapshot().numRejectedAsMusic) + " removal(s), "
                   + juce::String (c.getPlanner().getNumActive()) + " notch(es) at the end)");

            // A notch the user locked on that same frequency is never removed.
            FeedbackController c2;
            c2.setSettings (cs);
            c2.prepare (sr);
            ff::NotchSlot s;
            s.active = true; s.freqHz = 1000.0f; s.depthDb = -9.0f; s.locked = true;
            c2.getPlanner().setSlot (0, s);
            for (int pos = 0; pos < tone.getNumSamples(); pos += 128)
                c2.process (tone.getReadPointer (0, pos), juce::jmin (128, tone.getNumSamples() - pos));
            check (c2.getPlanner().getSlots()[0].active && c2.getSnapshot().numRejectedAsMusic == 0,
                   name + ": a user-locked notch is never removed by the music check");
        }

        print ("");
        print (failures == 0 ? "ALL TESTS PASSED" : juce::String (failures) + " TEST(S) FAILED");
        return failures == 0 ? 0 : 1;
    }

    // Runs a WAV through the plugin's real AnalysisEngine (FIFO + background
    // thread) in 128-sample blocks, like Reaper's audio thread would, and
    // polls the published detections like the GUI does.
    int engineTest (const juce::File& file, int mode)
    {
        juce::AudioBuffer<float> mono;
        double sr = 0.0;
        juce::String err;
        if (! TestSignals::readMono (file, mono, sr, err))
        {
            print (err);
            return 1;
        }

        std::atomic<float> modeParam { (float) mode }, sensParam { 50.0f }, persistParam { 300.0f };
        AnalysisEngine engine;
        engine.connect ({ &modeParam, &sensParam, &persistParam });
        engine.prepare (sr);

        const int block = 128;
        juce::AudioBuffer<float> stereo (2, block);
        juce::String lastList;
        bool everDetected = false;

        for (int pos = 0; pos < mono.getNumSamples(); pos += block)
        {
            const int n = juce::jmin (block, mono.getNumSamples() - pos);
            stereo.setSize (2, n, false, false, true);
            stereo.copyFrom (0, 0, mono, 0, pos, n);
            stereo.copyFrom (1, 0, mono, 0, pos, n);
            engine.pushBlock (stereo, 2);

            // Run ~4x faster than real time so the FIFO never overflows.
            if ((pos / block) % 4 == 0)
                juce::Thread::sleep ((int) (block * 1000.0 / sr));

            const auto snap = engine.getDetections();
            everDetected |= snap.feedbackNow;

            juce::String list;
            for (int i = 0; i < snap.numRecent; ++i)
                list << fmt (snap.recent[(size_t) i].freqHz, 1) << " Hz  ";
            if (list != lastList)
            {
                print ("  audio " + fmt (pos / sr, 2) + " s   engine " + fmt (snap.timeSec, 2) + " s   "
                       + (snap.feedbackNow ? "LIGHT ON   " : "light off  ") + "list: " + (list.isEmpty() ? "-" : list));
                lastList = list;
            }
        }

        juce::Thread::sleep (200);
        print (everDetected ? "Engine detected feedback." : "Engine detected nothing.");
        return 0;
    }

    // Exercises the plugin engine's restore / save / lock / clear commands
    // across threads, the same way the plugin's GUI and host do.
    int stateTest()
    {
        int failures = 0;
        auto check = [&failures] (bool ok, const juce::String& what)
        {
            print (juce::String (ok ? "  PASS  " : "  FAIL  ") + what);
            failures += ok ? 0 : 1;
        };

        std::atomic<float> mode { 1.0f }, sens { 50.0f }, persist { 300.0f }, maxDepth { -12.0f }, q { 40.0f }, release { 30.0f };
        AnalysisEngine engine;
        engine.connect ({ &mode, &sens, &persist, &maxDepth, &q, &release });

        // Like Reaper loading a project: state arrives BEFORE prepareToPlay.
        AnalysisEngine::NotchArray saved {};
        saved[0] = { true, 2512.4f, -9.0f, true };     // locked (ring-out)
        saved[3] = { true, 797.0f, -6.0f, false };     // floating
        saved[5] = { true, 4100.0f, -30.0f, true };    // deeper than max: must be clamped to -12
        engine.requestRestore (saved);

        auto beforeRun = engine.getNotchesForSave();
        check (beforeRun[0].active && beforeRun[3].active && beforeRun[5].active,
               "saving right after loading (before audio starts) keeps the notches");

        float f, d;
        engine.getNotchTarget (0, f, d);
        check (std::abs (f - 2512.4f) < 0.1f && d < 0.0f, "audio thread sees restored notch straight away");

        engine.prepare (48000.0);
        juce::AudioBuffer<float> silence (1, 128);
        silence.clear();

        auto pump = [&] (double seconds)
        {
            for (int i = 0; i < (int) (seconds * 48000.0 / 128.0); ++i)
            {
                engine.pushBlock (silence, 1);
                if (i % 8 == 0)
                    juce::Thread::sleep (2);
            }
            juce::Thread::sleep (50);
        };

        pump (0.5);
        auto snap = engine.getDetections();
        check (snap.notches[0].active && snap.notches[0].locked && std::abs (snap.notches[0].freqHz - 2512.4f) < 0.1f,
               "notch #1 restored: 2512.4 Hz, locked");
        check (snap.notches[3].active && ! snap.notches[3].locked && std::abs (snap.notches[3].depthDb + 6.0f) < 0.01f,
               "notch #4 restored: 797 Hz, -6 dB, floating");
        check (snap.notches[5].active && snap.notches[5].depthDb >= -12.0f - 0.01f,
               "notch #6 depth clamped to max depth (" + fmt (snap.notches[5].depthDb, 1) + " dB)");

        engine.requestToggleLock (3);
        pump (0.1);
        snap = engine.getDetections();
        check (snap.notches[3].locked, "lock toggle: notch #4 now locked");

        engine.requestToggleLock (3);
        pump (0.1);
        engine.requestClearFloating();
        pump (0.1);
        snap = engine.getDetections();
        check (! snap.notches[3].active && snap.notches[0].active && snap.notches[5].active,
               "clear floating: removes #4, keeps locked #1 and #6");

        // Commands must work with NO audio flowing (transport stopped).
        engine.requestClearAll();
        juce::Thread::sleep (100);
        snap = engine.getDetections();
        bool anyActive = false;
        for (const auto& n : snap.notches) anyActive |= n.active;
        check (! anyActive, "clear all works even with no audio flowing");

        engine.getNotchTarget (0, f, d);
        check (d == 0.0f, "audio thread notch targets cleared too");

        auto afterClear = engine.getNotchesForSave();
        bool anySaved = false;
        for (const auto& n : afterClear) anySaved |= n.active;
        check (! anySaved, "saving after clear all stores no notches");

        // Freeze: notches must not release, even long after detection stopped.
        mode.store (1.0f);
        engine.requestRestore (saved);
        release.store (5.0f);
        pump (0.2);
        mode.store (2.0f);
        pump (8.0);   // > 5 s hold + would release fully at 5 s release time if not frozen
        snap = engine.getDetections();
        check (snap.notches[3].active && std::abs (snap.notches[3].depthDb + 6.0f) < 0.01f,
               "Freeze: floating notch kept as-is (" + fmt (snap.notches[3].depthDb, 1) + " dB)");

        // Live: the same floating notch releases; locked ones stay.
        mode.store (1.0f);
        pump (8.0);
        snap = engine.getDetections();
        check (! snap.notches[3].active, "Live: floating notch released after hold + release time");
        check (snap.notches[0].active && std::abs (snap.notches[0].depthDb + 9.0f) < 0.01f,
               "Live: locked ring-out notch untouched");

        print (failures == 0 ? "STATE TESTS PASSED" : juce::String (failures) + " STATE TEST(S) FAILED");
        return failures == 0 ? 0 : 1;
    }

    void usage()
    {
        print ("Feedback Finder CLI");
        print ("");
        print ("  FeedbackFinderCLI generate [outDir]          write test WAV files (default: test-signals)");
        print ("  FeedbackFinderCLI analyse <file.wav> [opts]  run the detector on a WAV file");
        print ("  FeedbackFinderCLI selftest [dir]             generate + analyse + check expectations");
        print ("  FeedbackFinderCLI statetest                  test save/restore, lock, clear, freeze (plugin engine)");
        print ("  FeedbackFinderCLI loopsim [live]            simulate a real feedback loop, with and without the plugin");
        print ("  FeedbackFinderCLI stress [live] [name] [--verbose]");
        print ("                                               strong-feedback scenarios (fader jump, clipping, drift, music)");
        print ("  FeedbackFinderCLI enginetest <file.wav> [ringout|freeze]");
        print ("                                               run the file through the plugin's threaded engine");
        print ("");
        print ("Options for analyse:");
        print ("  --mode live|ringout     (default live)");
        print ("  --sensitivity 0..1      (default 0.5)");
        print ("  --persistence <ms>      (default 300)");
        print ("  --maxdepth <dB>         (default -12)");
        print ("  --verbose               print every frame with a detection, not just notch changes");
        print ("  --debug <Hz>            print every test, frame by frame, for the peak nearest <Hz>");
    }
}

int main (int argc, char* argv[])
{
    juce::StringArray args;
    for (int i = 1; i < argc; ++i)
        args.add (juce::String::fromUTF8 (argv[i]));

    if (args.isEmpty())
    {
        usage();
        return 1;
    }

    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto cmd = args[0].toLowerCase();

    if (cmd == "generate")
        return generate (cwd.getChildFile (args.size() > 1 ? args[1] : "test-signals"));

    if (cmd == "selftest")
        return selftest (cwd.getChildFile (args.size() > 1 ? args[1] : "test-signals"));

    if (cmd == "statetest")
        return stateTest();

    if (cmd == "peaks" && args.size() > 2)
    {
        // peaks <file.wav> <timeSec>: the 12 strongest spectral peaks at that time
        juce::AudioBuffer<float> mono;
        double sr = 0.0;
        juce::String err;
        if (! TestSignals::readMono (cwd.getChildFile (args[1]), mono, sr, err)) { print (err); return 1; }

        SpectrumAnalyser an (1024);
        const int endSample = juce::jmin (mono.getNumSamples(), (int) (args[2].getDoubleValue() * sr));
        std::vector<float> last ((size_t) SpectrumAnalyser::numBins, -200.0f);
        an.process (mono.getReadPointer (0), endSample, [&] (const float* db) { std::copy (db, db + SpectrumAnalyser::numBins, last.begin()); });

        std::vector<std::pair<float, int>> pk;
        for (int k = 2; k < SpectrumAnalyser::numBins - 2; ++k)
            if (last[(size_t) k] > last[(size_t) k - 1] && last[(size_t) k] >= last[(size_t) k + 1])
                pk.push_back ({ last[(size_t) k], k });
        std::sort (pk.begin(), pk.end(), [] (auto& a, auto& b) { return a.first > b.first; });
        for (size_t i = 0; i < juce::jmin ((size_t) 12, pk.size()); ++i)
            print ("  " + fmt (pk[i].second * sr / SpectrumAnalyser::fftSize, 1).paddedLeft (' ', 8) + " Hz  "
                   + fmt (pk[i].first, 1) + " dB");
        return 0;
    }

    if (cmd == "musicsweep")
    {
        // musicsweep [n]: n different random church-band mixes, both modes, both
        // sample rates. Any detection at all is a false positive.
        const int n = args.size() > 1 ? args[1].getIntValue() : 12;
        int falsePositives = 0, runs = 0;
        for (int seed = 100; seed < 100 + n; ++seed)
            for (double sr : { 48000.0, 44100.0 })
            {
                const auto music = TestSignals::musicBed (sr, 30.0, seed);
                for (auto mode : { ff::DetectorMode::Live, ff::DetectorMode::RingOut })
                {
                    Options opt;
                    opt.quiet = true;
                    opt.detector.mode = mode;
                    const auto rep = analyse (music, sr, opt);
                    ++runs;
                    if (! rep.frequencies.empty())
                    {
                        ++falsePositives;
                        juce::String f;
                        for (float x : rep.frequencies) f << fmt (x, 1) << " Hz ";
                        const auto file = cwd.getChildFile ("test-signals/sweep_" + juce::String (seed) + "_" + fmt (sr, 0) + ".wav");
                        TestSignals::writeWav (file, music, sr);
                        print ("  seed " + juce::String (seed) + " " + fmt (sr, 0) + " Hz "
                               + (mode == ff::DetectorMode::Live ? "Live" : "Ring-out") + ": " + f + " -> " + file.getFileName());
                    }
                }
            }
        print (juce::String (runs) + " runs of 30 s, " + juce::String (falsePositives) + " with a false detection");
        return falsePositives == 0 ? 0 : 1;
    }

    if (cmd == "stress")
        return StressSim::command (args, cwd.getChildFile ("stress-output"));

    if (cmd == "loopsim")
        return loopSimCommand (args.contains ("live") ? 1 : 0, cwd.getChildFile ("test-signals"));

    if (cmd == "enginetest" && args.size() > 1)
        return engineTest (cwd.getChildFile (args[1]), args.contains ("ringout") ? 0 : (args.contains ("freeze") ? 2 : 1));

    if (cmd == "analyse" || cmd == "analyze")
    {
        if (args.size() < 2)
        {
            usage();
            return 1;
        }

        Options opt;
        for (int i = 2; i < args.size(); ++i)
        {
            const auto a = args[i].toLowerCase();
            const auto next = i + 1 < args.size() ? args[i + 1] : juce::String();

            if (a == "--mode")              { opt.detector.mode = next.toLowerCase().startsWith ("ring") ? ff::DetectorMode::RingOut : ff::DetectorMode::Live; ++i; }
            else if (a == "--sensitivity")  { opt.detector.sensitivity = next.getFloatValue(); ++i; }
            else if (a == "--persistence")  { opt.detector.persistenceMs = next.getFloatValue(); ++i; }
            else if (a == "--maxdepth")     { opt.planner.maxDepthDb = -std::abs (next.getFloatValue()); ++i; }
            else if (a == "--verbose")      { opt.verbose = true; }
            else if (a == "--debug")        { opt.debugHz = next.getFloatValue(); ++i; }
            else { print ("Unknown option: " + args[i]); usage(); return 1; }
        }

        juce::AudioBuffer<float> mono;
        double sr = 0.0;
        juce::String err;
        if (! TestSignals::readMono (cwd.getChildFile (args[1]), mono, sr, err))
        {
            print (err);
            return 1;
        }

        analyse (mono, sr, opt);
        return 0;
    }

    usage();
    return 1;
}

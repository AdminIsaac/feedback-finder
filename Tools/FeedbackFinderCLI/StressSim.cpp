#include "StressSim.h"
#include "TestSignals.h"
#include "DSP/FeedbackController.h"
#include "DSP/NotchFilterBank.h"
#include "DSP/SafetyGainDip.h"

#include <iostream>

namespace StressSim
{
namespace
{
    void print (const juce::String& s) { std::cout << s << std::endl; }
    juce::String fmt (double v, int decimals) { return juce::String (v, decimals); }

    constexpr double res1Hz = 2480.0, res2Hz = 790.0, resQ = 15.0;

    struct Bandpass
    {
        double b0 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;

        void set (double f, double q, double sr)   // 0 dB at the centre
        {
            const double w0 = juce::MathConstants<double>::twoPi * f / sr;
            const double alpha = std::sin (w0) / (2.0 * q), a0 = 1.0 + alpha;
            b0 = alpha / a0; b2 = -alpha / a0;
            a1 = -2.0 * std::cos (w0) / a0; a2 = (1.0 - alpha) / a0;
        }

        double process (double x)
        {
            const double y = b0 * x + z1;
            z1 = -a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    float toDb (double meanSquare) { return 10.0f * std::log10 ((float) meanSquare + 1.0e-20f); }
}

std::vector<Scenario> scenarios()
{
    std::vector<Scenario> v;

    {
        Scenario s;
        s.name = "rising";
        s.description = "slow push: loop gain 0.3 -> 1.7 over 30 s (the original test)";
        s.loopGain = [] (double t) { return 0.3 + 1.4 * t / 30.0; };
        v.push_back (s);
    }
    {
        Scenario s;
        s.name = "hot";
        s.description = "very hot: loop gain 0.3 -> 2.5 over 30 s, input clips";
        s.loopGain = [] (double t) { return 0.3 + 2.2 * t / 30.0; };
        s.preampClip = 0.5f;
        v.push_back (s);
    }
    {
        Scenario s;
        s.name = "jump";
        s.description = "fader shove: loop gain 0.5, jumps to 2.0 (+12 dB) at 4 s";
        s.seconds = 20.0;
        s.loopGain = [] (double t) { return t < 4.0 ? 0.5 : 2.0; };
        s.eventSec = 4.0;
        s.baselineEndSec = 3.5;
        v.push_back (s);
    }
    {
        Scenario s;
        s.name = "jumpclip";
        s.description = "worst case: loop gain 0.5, jumps to 3.0 (+16 dB) at 4 s, input clips";
        s.seconds = 20.0;
        s.loopGain = [] (double t) { return t < 4.0 ? 0.5 : 3.0; };
        s.preampClip = 0.5f;
        s.eventSec = 4.0;
        s.baselineEndSec = 3.5;
        v.push_back (s);
    }
    {
        Scenario s;
        s.name = "jumpback";
        s.description = "shove and recover: loop gain 0.5 -> 3.0 at 4 s, back to 0.5 at 8 s (emergency depth must relax)";
        s.seconds = 26.0;
        s.loopGain = [] (double t) { return (t >= 4.0 && t < 8.0) ? 3.0 : 0.5; };
        s.preampClip = 0.5f;
        s.eventSec = 4.0;
        s.baselineEndSec = 3.5;
        v.push_back (s);
    }
    {
        Scenario s;
        s.name = "drift";
        s.description = "moving mic: loop gain up to 1.8, 2480 Hz resonance wanders +/-60 Hz";
        s.loopGain = [] (double t) { return juce::jmin (1.8, 0.3 + 1.5 * t / 10.0); };
        s.driftHz = 60.0;
        v.push_back (s);
    }
    {
        Scenario s;
        s.name = "music";
        s.description = "worship band playing: music source, loop gain 0.3 -> 1.7";
        s.loopGain = [] (double t) { return 0.3 + 1.4 * t / 30.0; };
        s.music = true;
        v.push_back (s);
    }
    return v;
}

Result run (const Scenario& sc, const Options& opt)
{
    const double sr = 48000.0;
    const int total = (int) (sr * sc.seconds);
    const int block = 128;
    const int delay = 480;   // 10 ms speaker-to-mic

    auto source = sc.music ? TestSignals::musicBed (sr, sc.seconds, 11)
                           : TestSignals::pinkNoise (sr, sc.seconds, -40.0f, 7);

    juce::AudioBuffer<float> output (1, total);
    output.clear();

    Bandpass room1, room2;
    room1.set (res1Hz, resQ, sr);
    room2.set (res2Hz, resQ, sr);

    FeedbackController controller;
    ControllerSettings cs;
    cs.mode = opt.mode;
    cs.maxDepthDb = opt.maxDepthDb;
    cs.emergencyMaxDepthDb = opt.emergencyDepthDb;
    cs.gainDip = opt.gainDip;
    controller.setSettings (cs);
    controller.prepare (sr);

    ff::NotchFilterBank bank;
    bank.setQ (cs.q);
    bank.prepare (sr);

    ff::SafetyGainDip dip;
    dip.prepare (sr);

    std::vector<float> mic ((size_t) block);
    Result res;

    const int win = (int) (0.05 * sr);   // 50 ms level windows
    double winSum = 0.0, baseSum = 0.0, finalSum = 0.0;
    int winCount = 0, baseCount = 0, finalCount = 0;
    double lastLoudSec = -1.0;
    int quietWindows = 0;
    double progressSum = 0.0;
    int progressCount = 0;

    for (int pos = 0; pos < total; pos += block)
    {
        const int n = juce::jmin (block, total - pos);
        const double tBlock = pos / sr;

        if (sc.driftHz > 0.0)
            room1.set (res1Hz + sc.driftHz * std::sin (juce::MathConstants<double>::twoPi * tBlock / sc.driftPeriodSec), resQ, sr);

        const double g = sc.loopGain (tBlock);

        for (int i = 0; i < n; ++i)
        {
            const int t = pos + i;
            const double d = t >= delay ? output.getSample (0, t - delay) : 0.0;
            const double fb = g * (0.1 * d + room1.process (d) + 0.75 * room2.process (d));
            float x = source.getSample (0, t) + (float) fb;
            if (sc.preampClip > 0.0f)
                x = juce::jlimit (-sc.preampClip, sc.preampClip, x);
            mic[(size_t) i] = x;
        }

        if (opt.withPlugin)
        {
            controller.process (mic.data(), n, [&] (const float*)
            {
                if (opt.debugHz <= 0.0f)
                    return;
                const auto s = controller.getDetector().getStatsNear (opt.debugHz);
                if (s.valid)
                    print ("  [debug] " + fmt (controller.getTimeSec(), 3) + " s  " + fmt (s.freqHz, 1) + " Hz  lvl "
                           + fmt (s.levelDb, 1) + "  age " + fmt (s.ageSec, 2) + "  hits " + fmt (s.hitRatio, 2)
                           + "  PNR " + fmt (s.meanPnrDb, 1) + "  harm " + fmt (s.musicalFraction, 2)
                           + " (" + juce::String (s.harmonicReason) + ")  spread " + fmt (s.freqSpreadBins, 2)
                           + "  slope " + fmt (s.slopeDbPerSec, 1) + "/" + fmt (s.recentSlopeDbPerSec, 1)
                           + "  resid " + fmt (s.residualDb, 2) + (s.runaway ? "  RUNAWAY" : "") + "  -> "
                           + (s.rejectedBy[0] != '\0' ? juce::String (s.rejectedBy) : juce::String ("FEEDBACK")));
                else
                    print ("  [debug] " + fmt (controller.getTimeSec(), 3) + " s  (no peak near " + fmt (opt.debugHz, 0) + " Hz)");
            });

            const auto& slots = controller.getPlanner().getSlots();
            for (int s = 0; s < ff::NotchFilterBank::numSlots; ++s)
            {
                const auto& slot = slots[(size_t) s];
                if (slot.active)
                    res.deepestEverDb = juce::jmin (res.deepestEverDb, slot.depthDb);
                bank.setTarget (s, slot.freqHz, slot.active ? juce::jmax (juce::jmin (opt.emergencyDepthDb, opt.maxDepthDb), slot.depthDb) : 0.0f);
            }

            if (res.firstNotchSec < 0.0f && controller.getPlanner().getNumActive() > 0)
                res.firstNotchSec = (float) tBlock;

            float* chans[] = { mic.data() };
            bank.process (chans, 1, n);

            dip.setActive (controller.getSnapshot().gainDipWanted);
            dip.process (chans, 1, n);
            res.maxGainDipDb = juce::jmin (res.maxGainDipDb, dip.getCurrentDb());
        }

        for (int i = 0; i < n; ++i)
        {
            const float y = std::tanh (mic[(size_t) i]);   // amplifier clipping
            output.setSample (0, pos + i, y);

            const double tt = (pos + i) / sr;
            const double e = (double) y * y;
            if (tt < sc.baselineEndSec) { baseSum += e; ++baseCount; }
            if (tt >= sc.seconds - 3.0) { finalSum += e; ++finalCount; }
            winSum += e; ++winCount;
            progressSum += e; ++progressCount;

            if (winCount >= win)
            {
                const float db = toDb (winSum / winCount);
                const float base = toDb (baseSum / juce::jmax (1, baseCount));

                if (tt > sc.baselineEndSec)
                {
                    res.peakDb = juce::jmax (res.peakDb, db);
                    if (db > base + 10.0f)
                        res.howlSec += (float) (win / sr);
                }
                if (sc.eventSec >= 0.0 && tt > sc.eventSec)
                {
                    if (db > base + 6.0f)
                    {
                        lastLoudSec = tt;
                        quietWindows = 0;
                    }
                    else if (++quietWindows == 10 && res.controlSec < 0.0f)
                    {
                        res.controlSec = (float) juce::jmax (0.0, tt - 0.5 - sc.eventSec);
                    }
                }

                winSum = 0.0;
                winCount = 0;
            }

            if (opt.printProgress && progressCount >= (int) sr)
            {
                juce::String notchText;
                for (const auto& s : controller.getPlanner().getSlots())
                    if (s.active)
                        notchText << fmt (s.freqHz, 0) << "/" << fmt (s.depthDb, 0) << " ";

                print ("    t=" + fmt (tt, 0).paddedLeft (' ', 3) + "  gain " + fmt (sc.loopGain (tt), 2)
                       + "  out " + fmt (toDb (progressSum / progressCount), 1).paddedLeft (' ', 6) + " dBFS  "
                       + notchText);
                progressSum = 0.0;
                progressCount = 0;
            }
        }
    }

    res.finalGainDipDb = dip.getCurrentDb();
    for (int s = 0; s < ff::NotchPlanner::numSlots; ++s)
        res.beyondNormalAtEnd += controller.getPlanner().isBeyondNormal (s) ? 1 : 0;

    res.baselineDb = toDb (baseSum / juce::jmax (1, baseCount));
    res.finalDb    = toDb (finalSum / juce::jmax (1, finalCount));

    if (sc.eventSec >= 0.0)
        res.settleSec = lastLoudSec < 0.0 ? 0.0f
                      : (lastLoudSec > sc.seconds - 0.5 ? -1.0f : (float) (lastLoudSec - sc.eventSec));

    // Final notches, and how much they cost the music: the power-average of
    // the combined notch response over 100 Hz - 10 kHz (log spaced).
    double lossSum = 0.0;
    int lossCount = 0;
    for (double f = 100.0; f <= 10000.0; f *= 1.005)
    {
        float db = 0.0f;
        for (const auto& s : controller.getPlanner().getSlots())
            if (s.active)
                db += ff::NotchFilterBank::responseDb ((float) f, s.freqHz, s.depthDb, cs.q, sr);
        lossSum += std::pow (10.0, db / 10.0);
        ++lossCount;
    }
    res.musicLossDb = toDb (lossSum / lossCount);

    for (const auto& s : controller.getPlanner().getSlots())
    {
        if (! s.active)
            continue;
        res.notches.push_back ({ s.freqHz, s.depthDb, cs.q, s.locked });

        const bool nearRes = std::abs (s.freqHz - res1Hz) < 300.0 || std::abs (s.freqHz - res2Hz) < 120.0;
        res.falseNotches += nearRes ? 0 : 1;
    }

    if (opt.outWav != juce::File())
        TestSignals::writeWav (opt.outWav, output, sr);

    return res;
}

int command (const juce::StringArray& args, const juce::File& outDir)
{
    outDir.createDirectory();

    const bool verbose = args.contains ("--verbose");
    int mode = args.contains ("live") ? 1 : 0;
    juce::String only;
    float debugHz = 0.0f, maxDepth = -12.0f, emergencyMax = -32.0f;
    const bool gainDip = args.contains ("--dip");
    for (int i = 1; i < args.size(); ++i)
    {
        if (args[i] == "--debug" && i + 1 < args.size())
            debugHz = args[++i].getFloatValue();
        else if (args[i] == "--maxdepth" && i + 1 < args.size())
            maxDepth = args[++i].getFloatValue();
        else if (args[i] == "--emax" && i + 1 < args.size())
            emergencyMax = args[++i].getFloatValue();
        else if (! args[i].startsWith ("-") && args[i] != "live" && args[i] != "ringout")
            only = args[i];
    }

    print ("Strong-feedback stress test, " + juce::String (mode == 0 ? "Ring-out" : "Live") + " mode, max depth "
           + fmt (maxDepth, 0) + " dB, emergency max " + fmt (emergencyMax, 0) + " dB, gain dip "
           + (gainDip ? "ON" : "off"));
    print ("Levels are output dBFS. 'over' = time spent >10 dB above normal. 'settle' = time to get back");
    print ("within 6 dB of normal after a sudden jump. 'loss' = average music level lost to the notches.");
    print ("");

    for (const auto& sc : scenarios())
    {
        if (only.isNotEmpty() && sc.name != only)
            continue;

        print ("=== " + sc.name + ": " + sc.description);

        Options off;
        off.withPlugin = false;
        off.outWav = outDir.getChildFile ("stress_" + sc.name + "_off.wav");
        const auto r0 = run (sc, off);

        Options on;
        on.mode = mode;
        on.printProgress = verbose;
        on.debugHz = debugHz;
        on.maxDepthDb = maxDepth;
        on.emergencyDepthDb = emergencyMax;
        on.gainDip = gainDip;
        on.outWav = outDir.getChildFile ("stress_" + sc.name + (mode == 0 ? "_ringout" : "_live") + ".wav");
        const auto r1 = run (sc, on);

        auto line = [&sc] (const juce::String& label, const Result& r)
        {
            return "  " + label.paddedRight (' ', 8)
                 + " normal " + fmt (r.baselineDb, 1).paddedLeft (' ', 6)
                 + "  peak " + fmt (r.peakDb, 1).paddedLeft (' ', 6)
                 + "  over " + (fmt (r.howlSec, 2) + " s").paddedLeft (' ', 8)
                 + "  end " + fmt (r.finalDb, 1).paddedLeft (' ', 6)
                 + (sc.eventSec >= 0.0 ? "  control " + (r.controlSec < 0.0f ? juce::String ("never") : fmt (r.controlSec, 2) + " s")
                                         + "  settle " + (r.settleSec < 0.0f ? juce::String ("never") : fmt (r.settleSec, 2) + " s")
                                       : juce::String());
        };

        print (line ("off", r0));
        print (line ("plugin", r1) + "  loss " + fmt (r1.musicLossDb, 2) + " dB"
               + "  deepest " + fmt (r1.deepestEverDb, 0) + " dB"
               + (gainDip ? "  dip " + fmt (r1.maxGainDipDb, 1) + " dB" : juce::String()));

        juce::String notchText;
        for (const auto& nr : r1.notches)
            notchText << fmt (nr.freqHz, 0) << " Hz " << fmt (nr.depthDb, 0) << " dB" << (nr.locked ? "L" : "") << ", ";
        print ("  notches (" + juce::String ((int) r1.notches.size()) + ", " + juce::String (r1.falseNotches)
               + " away from the resonances): " + notchText);
        print ("");
    }

    print ("Output WAVs written to " + outDir.getFullPathName());
    return 0;
}

} // namespace StressSim

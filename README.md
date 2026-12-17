# Feedback Finder

[![Build](https://github.com/AdminIsaac/FeedbackFinderVST3/actions/workflows/build.yml/badge.svg)](https://github.com/AdminIsaac/FeedbackFinderVST3/actions/workflows/build.yml)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20macOS%20(Intel%20%2B%20Apple%20Silicon)-blue)
![Format](https://img.shields.io/badge/format-VST3%20%2B%20Standalone-informational)
![License](https://img.shields.io/badge/license-AGPL--3.0-green)

**Feedback Finder is a free, real-time feedback suppressor for live sound**: an audio plugin that listens to a microphone channel, recognises the onset of acoustic feedback (the howl when a mic picks up its own speaker), and removes it with narrow notch filters before the audience hears more than a chirp. It leaves the music and voices alone.

It does the job of the hardware "feedback eliminator" boxes found in many PA racks, as a VST3 plugin for Reaper or any other VST3 host. It is written in C++17 with [JUCE](https://juce.com), and designed for a small live event running on an ordinary laptop with integrated graphics.

**Highlights**

- **Automatic detection** from a 4096-point FFT. Six independent tests separate feedback (one pure, steady, growing tone) from music (notes with harmonics, vibrato and decay).
- **An emergency fast path for runaway howls.** In the room simulator, a sudden +12 dB fader shove is under control in **0.35 s**, and a +16 dB shove with input clipping in **1.25 s**.
- **A closed-loop music self-check**: notches that turn out to be sitting on music are found and removed automatically.
- **Zero added latency, real-time safe**: no allocation, locks or system calls on the audio thread. All analysis runs on a background thread fed by a lock-free FIFO.
- **Click-free filtering**: every gain, frequency and Q change glides. The filters can only cut, never boost.
- **Ring-out, Live and Freeze modes**, per-notch locking, and full save/restore with the DAW project.
- **One plugin bundle for Windows and macOS** (Intel and Apple Silicon), built, tested and merged by GitHub Actions.
- **Tested in simulation**: a command-line tool runs synthetic feedback, a closed-loop room simulator and an hour of generated music through exactly the same DSP code as the plugin, with an automated self-test on every push.

---

## Contents

1. [Download and install](#download-and-install)
2. [Using it](#using-it)
3. [How it works](#how-it-works)
4. [Testing and validation](#testing-and-validation)
5. [Building from source](#building-from-source)
6. [Project layout](#project-layout)
7. [Limitations](#limitations)
8. [License and credits](#license-and-credits)

---

## Download and install

Every push to `main` produces a ready-to-use bundle. Open the latest green run under **[Actions → Build](https://github.com/AdminIsaac/FeedbackFinderVST3/actions/workflows/build.yml)** and download the **FeedbackFinder-VST3-mac-win** artifact (you need to be signed in to GitHub). Unzip it, then unzip the zip inside it, and you have `Feedback Finder.vst3`.

The same bundle works on both systems. It contains `Contents/x86_64-win` for Windows and a universal `Contents/MacOS` binary for Macs, and each host loads only its own part.

### Windows

Close your DAW, then run this from a PowerShell window opened **as Administrator**:

```powershell
Copy-Item -Recurse -Force ".\Feedback Finder.vst3" "C:\Program Files\Common Files\VST3\"
```

### macOS (10.13 or newer, Intel or Apple Silicon)

The plugin is ad-hoc signed but not notarized by Apple, so macOS blocks it until you remove the download quarantine. Close your DAW, then run this in Terminal (assuming the bundle is in Downloads):

```sh
mkdir -p ~/Library/Audio/Plug-Ins/VST3
rm -rf ~/Library/Audio/Plug-Ins/VST3/"Feedback Finder.vst3"
cp -R ~/Downloads/"Feedback Finder.vst3" ~/Library/Audio/Plug-Ins/VST3/
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Feedback Finder.vst3"
chmod +x ~/Library/Audio/Plug-Ins/VST3/"Feedback Finder.vst3"/Contents/MacOS/*
```

Without the `xattr` line, macOS reports the plugin as "damaged" or says it "can't be opened". The `chmod` line only matters for bundles zipped on Windows (see [`merge-vst3.ps1`](merge-vst3.ps1)) and is harmless otherwise. Your DAW also needs microphone access: **System Settings → Privacy & Security → Microphone**.

### Rescan in Reaper

1. Open **Options → Preferences** (Windows, Ctrl+P) or **REAPER → Settings** (macOS, Cmd+,), then **Plug-ins → VST**.
2. Check that the VST3 folder above is in the plug-in paths.
3. Click **Re-scan → Re-scan VST paths for new/modified plug-ins**. If the plugin still doesn't appear, use **Clear cache and re-scan**.
4. On a track, click **FX** and search for `Feedback Finder`.

Projects saved on one system open on the other with all settings and notches intact.

---

## Using it

Put Feedback Finder on each vocal mic channel, or on the master bus if there is only one mic.

### Modes

| Mode | Use it for | Behaviour |
|---|---|---|
| **Ring-out** | Setting up, before the audience arrives | Fast and sensitive. Its notches are **locked**: they never release and are never replaced. |
| **Live** (default) | During the event | Needs stronger evidence before acting. Its notches are **floating**: they release slowly once the feedback has gone, and the shallowest one is replaced if all 8 slots are full. Locked ring-out notches stay. |
| **Freeze** | When nothing should change | Stops detecting and keeps every notch exactly as it is. |

### Controls

| Control | Range (default) | What it does |
|---|---|---|
| Sensitivity | 0–100 % (**50**) | Higher catches quieter, less sharp peaks. |
| Persistence | 100–1000 ms (**300**) | How long a peak must last before it counts. Ring-out uses 0.7× this, Live 1.5×. |
| Max depth | −3 to −24 dB (**−12**) | The deepest a notch normally goes. |
| Emergency depth | −12 to −48 dB (**−32**) | How deep a notch may go while a howl is running away, or is still growing at Max depth. It relaxes back to Max depth about 4 s after the howl stops. Set it equal to Max depth to disable it. |
| Width (Q) | 10 (wide) to 60 (narrow) (**40**) | Notch width. At Q 40 a notch is about 1/40 of its centre frequency wide, which is barely audible on voice. |
| Release (Live) | 5–120 s (**30**) | How long a floating notch takes to recover from Max depth to 0 dB, starting 5 s after its feedback stops. |
| Gain dip | on / **off** | A last resort. While a runaway howl is being fought, it turns the whole signal down by up to 6 dB, then restores it over about 1.5 s. It never triggers on music or on slowly building feedback. |
| Clear floating / Clear all | buttons | Remove the floating notches only, or every notch. |
| locked / floating pill | click | Toggles the lock on one notch. |

### Display

- **Warning light**: red while feedback is being detected, orange **EMERGENCY!** during a runaway howl, blue in Freeze.
- **Spectrum** (at most 30 fps): red markers for active feedback, orange for recent detections.
- **Notch curve**: the combined response of all notches. The dashed line is Max depth; anything deeper (emergency depth) is drawn orange-red.
- **Notch list**: the frequency, depth and lock state of each of the 8 slots.
- **Status line**: the current gain dip, or how many notches the music self-check has removed.

### How to ring out safely

A ring-out finds the frequencies where your room wants to feed back *before* the event, so they are already notched when it starts.

1. Set **Mode = Ring-out**, Max depth −12 dB, Width 40. **Turn the master fader all the way down** and set the mic gain to its normal level.
2. Stand where the performer will stand, holding the mic the way it will be used. Wear hearing protection if you have it. **Keep one hand on the master fader throughout.**
3. Raise the master **slowly** while talking into the mic, pausing a few seconds after each step.
4. When a tone starts to ring, the light goes red, a notch appears and the ring dies away. Wait until it's quiet, then continue.
5. If a ring doesn't die away within about 2 s, or anything gets loud, **pull the fader down immediately**, then continue more slowly.
6. Stop 3–6 dB above the level you'll need, or once 5–6 notches are in use. Leave a few slots free for Live mode.
7. Bring the fader back down, switch to **Live**, and **save the project**. The notches are saved with it.

Rules of thumb:
- If a notch at Max depth doesn't stop a ring, the system is simply too loud for that mic position. Lower the gain or move the mic or speaker; no notch filter can fix that.
- Emergency depth is a safety net for accidents during the event, not a way to ring out louder. If notches turn orange-red during a ring-out, you've gone too far.
- Fewer, shallower notches sound better. If voices start to sound thin, clear everything and ring out again at a slightly lower level.

---

## How it works

### Architecture

```mermaid
flowchart LR
    subgraph AT["Audio thread (real-time)"]
        IN[Input] --> FB["Notch filter bank<br/>8 RBJ peaking-cut biquads"]
        FB --> GD["Safety gain dip<br/>(optional)"]
        GD --> OUT[Output]
        IN -- copy --> FIFO[("Lock-free FIFO<br/>32768 samples")]
    end
    subgraph BT["Analysis thread"]
        FIFO --> SA["Spectrum analyser<br/>4096-pt FFT, Hann, 75% overlap"]
        SA --> DET["Feedback detector<br/>peak tracking, 6 tests,<br/>emergency path"]
        DET --> PL["Notch planner<br/>8 slots, depths, modes"]
        PL <--> MC[Music self-check]
    end
    PL -- atomic targets --> FB
    PL -- atomic flag --> GD
    BT -- snapshot under mutex --> GUI["Editor (max 30 fps)"]
```

The audio thread does only three things: it copies the input into a lock-free `juce::AbstractFifo`, runs the filter bank, and (optionally) applies the gain dip. It never allocates, locks, logs or waits. A background thread drains the FIFO in 1024-sample chunks and does everything else. The resulting notch targets (frequency, depth and Q per slot) are published through atomics, which the audio thread reads at the start of each block. The GUI reads a snapshot of the detector state under a mutex that the audio thread never touches. GUI and host actions (lock, clear, project restore) are passed to the analysis thread as atomic request flags, so only one thread ever modifies the planner.

The analysis sees the input **before** the notches. This is deliberate and essential for the music self-check (below).

The detector, planner and controller in `Source/DSP/` are plain C++ with no plugin code, so the command-line test tool runs exactly the same code as the plugin.

### 1. Spectrum analysis

- 4096-point FFT with a Hann window, and a new frame every 1024 samples (75 % overlap). At 48 kHz that gives about 47 frames per second, with bins every 11.7 Hz.
- Magnitudes are in dBFS, calibrated so that a full-scale sine reads about 0 dB.
- Each spectral peak's frequency is refined with **parabolic interpolation** over the log-magnitudes of the three bins around it. This is accurate to about 0.2 Hz on the test signals, so a Q-40 notch lands squarely on the tone.

### 2. Peak tracking

In each frame, local maxima that stand out from their surroundings become *candidates*. A candidate is matched to an existing *track* if it lies within 1.5 bins of it, and a track survives up to 3 frames without a match. Each track keeps a 128-frame history (about 2.7 s) of level, interpolated frequency, sharpness and harmonic evidence. Every decision is made on a track's history, never on a single frame.

**Sharpness** is the peak-to-neighbour ratio (PNR): the peak level minus the *median* level of the bins 3 to 20 bins away on either side. Using the median skips the peak's own main lobe and isn't fooled by other nearby peaks.

### 3. The six tests (normal path)

A track counts as feedback only when all of these hold over its persistence window (Persistence × 0.7 in Ring-out, × 1.5 in Live):

| # | Test | Why | Threshold |
|---|---|---|---|
| 1 | **Persistent** | Feedback doesn't come and go | present in ≥ 80 % (Ring-out) / 90 % (Live) of frames |
| 2 | **Not an overtone of a louder tone** | Clipped feedback creates distortion products at 2f, 3f, … | no sharp peak (PNR ≥ 25 dB) that is ≥ 6 dB louder at f/2 … f/8 |
| 3 | **Sharp** | Feedback is a single pure sinusoid | mean PNR ≥ 12–24 dB depending on Sensitivity, −3 dB in Ring-out, +3 dB in Live |
| 4 | **No harmonics** | Sung, played and keyboard notes have harmonic series | harmonic evidence in ≤ 15 % of frames |
| 5 | **Steady pitch** | Vibrato and glides move; feedback is locked to the room | frequency spread ≤ 0.8 bin (Live) / 1.2 bin (Ring-out) |
| 6 | **Not fading, and smooth** | Notes decay; feedback holds or grows | linear-regression slope ≥ −2 dB/s (Live) / −4 dB/s (Ring-out) over the whole window **and** over its recent half, with an RMS residual about the trend ≤ 2.5 / 3.5 dB |

**Harmonic evidence** (test 4) means a real local maximum, within about ±0.4 bin, at 2f or 3f, or the peak being overtone *n* (up to 16) of a note at f/n, confirmed by an adjacent partial plus one more. Requiring genuine local maxima at precise positions stops broadband noise from "finding" harmonics everywhere.

The detector records which test rejected each track, so `FeedbackFinderCLI analyse --debug <Hz>` can explain, frame by frame, why something was or wasn't detected.

### 4. The emergency path (runaway howls)

The normal path needs a full persistence window of evidence (roughly 0.2–0.45 s) and then deepens notches gently. That suits slowly building feedback, but it is far too slow for a fader shove, where a howl goes from silence to full scale in about 0.1 s. So a separate check runs alongside it, and marks a track **runaway** when either of these is true:

- **Exponential growth.** Above unity loop gain, feedback grows by a constant number of dB per unit time, so it looks for:
  - at least 3 consecutive frames, each rising ≥ 2 dB (about 90 dB/s);
  - the last three rises within a 2:1 ratio of each other (steady growth, not a lumpy note attack);
  - pitch locked to within 0.12 bin per frame;
  - a total rise of ≥ 15 dB, ending ≥ 10 dB above anything that frequency did recently. This uses a per-bin peak hold decaying at 8 dB/s, so a note re-attacking after a dip doesn't count;
  - PNR ≥ 20 dB.
- **Already saturated.** The howl is already at full level by the time analysis catches it: above −12 dBFS, level within 2 dB and pitch within 0.5 bin for 0.2 s, mean PNR ≥ 35 dB, and harmonics only at 3f. Clipping produces odd harmonics, while voices, flutes and organs always have a strong 2f.

A runaway track's harmonics are treated as distortion rather than as evidence of music, and the track stays in the emergency state while it is within 10 dB of its loudest level.

### 5. Notch planning

`NotchPlanner` owns the 8 slots and turns detections into notches:

- **Normal detection**: a new notch starts at −3 dB and deepens 3 dB at a time (every 0.25 s in Ring-out, 0.6 s in Live) down to **Max depth**. If the tone is still growing (≥ 3 dB/s) at Max depth, it may continue towards Emergency depth.
- **Emergency detection**: a new notch starts at −6 dB and deepens 6 dB every 0.1 s, down to **Emergency depth**.
- **Merging**: a detection within an existing notch's bandwidth (f/Q) deepens that notch instead of creating another, so overlapping notches can never stack beyond the limit.
- **Emergency relax**: 4 s after the last emergency detection, any notch deeper than Max depth relaxes back at 2 dB/s. This applies in every mode, even to locked notches, so a one-off accident doesn't leave a permanent −30 dB hole.
- **Live release**: a floating notch starts recovering 5 s after its feedback stops, reaches 0 dB after the Release time, and is then freed.
- **Slots full**: Live mode replaces the shallowest floating notch. Ring-out mode never replaces anything.

### 6. The music self-check (closed-loop verification)

This is the most important safeguard for sound quality. Real feedback circulates through the speaker → room → mic loop, so cutting it *also reduces it at the input*. A sustained note from a singer or instrument doesn't circulate, so its level at the input stays the same however deep the notch goes. Because the analysis sees the signal before the notches, the controller can test every notch it has made:

> If, at least 1.5 s after it was created, a notch has been deepened by ≥ 6 dB and hasn't changed for 0.5 s, and the input level at its frequency is still within ±3 dB of the level when the notch was created, then the notch is having no effect. It must be on music, so it is removed and that frequency is ignored for 30 s.

A notch whose input level has dropped by 6 dB or more is marked *confirmed* and isn't checked again. Very loud tones (above −15 dBFS) are exempt, because saturated feedback can also look steady. Notches the user locked, or that were restored from a saved project, are never removed. The check runs in Ring-out and Live, and is suspended in Freeze.

### 7. The notch filter bank

- 8 RBJ "peaking EQ" biquads with negative gain, applied to every channel. They run in transposed direct form II with **double-precision state**, which matters for very narrow low-frequency notches, where single precision drifts.
- Targets are smoothed with one-pole glides: gain about 60 ms, frequency about 50 ms, Q about 100 ms. Coefficients are recalculated every 32 samples, a balance between smoothness and CPU cost.
- When a slot is reassigned to a distant frequency (more than 1 % away), the old notch fades out to 0 dB, the frequency jumps while the filter is silent, and the new notch fades in. A notch never audibly sweeps across the spectrum.
- Gains are clamped to ≤ 0 dB, and a negative-gain peaking filter can only cut, so the bank can never make anything louder. A slot at 0 dB is bypassed entirely.
- The audio thread clamps every requested depth again, to no deeper than the deeper of Max depth and Emergency depth, so nothing upstream can exceed the user's limits.

### 8. The safety gain dip

Optional, and off by default. While an emergency detection is less than 0.25 s old, the output is ducked by up to 6 dB, with an attack of about 30 ms and a release of about 1.5 s, smoothed in the linear-gain domain to avoid zipper noise. It buys the notches time against the most violent howls. In the room simulator it cuts the audible duration of a clipped +16 dB howl from about 1.25 s to about 0.5 s.

### State

All parameters live in a JUCE `AudioProcessorValueTreeState`. The notches (frequency, depth, lock) are saved as part of the plugin state, so they come back with the project. Restored depths are clamped to the normal Max depth.

---

## Testing and validation

Whether the plugin "stops a howl without hurting the music" can't be tested on real hardware in CI. So the project includes a command-line tool, **FeedbackFinderCLI**, that runs the plugin's own DSP code against generated and simulated audio.

```powershell
.\build\FeedbackFinderCLI_artefacts\Release\FeedbackFinderCLI.exe selftest
```

`selftest` generates the test signals, runs every check in both modes and at both sample rates (44.1 and 48 kHz), and exits non-zero if any check fails. CI runs it on Windows and macOS on every push.

### Generated test signals

| Signal | Content | Expected |
|---|---|---|
| `feedback_growing` | 2512.3 Hz sine growing 8 dB/s from −50 dBFS | caught within 2.5 s, at the exact frequency |
| `feedback_low` | 187.4 Hz growing sine | caught |
| `musical_notes` | sung notes with vibrato, decaying keyboard notes, steady organ notes | nothing detected |
| `sine_in_music` | random chords, bass and loud noise, with a 1150 Hz tone growing underneath | only 1150 Hz, within 3 s |
| `sine_on_harmonic` | the same, with the tone at exactly 5 × a note in the music | caught (a hard case) |
| `music_bed` | a 30 s band mix: bass, pads, a choir with vibrato, piano with long tails, a nearly pure flute with some straight-held notes | nothing detected |

### Closed-loop room simulator

Analysing a WAV can't show whether a notch *stops* feedback: in a recording, the feedback keeps growing whatever you do. So the tool also simulates the acoustic loop, sample by sample. The model has:
- two room resonances (2480 Hz and 790 Hz, Q 15);
- a 10 ms speaker-to-mic delay;
- broadband reflections, which produce comb-filter teeth about every 100 Hz;
- optional preamp hard clipping;
- a `tanh` power amp.

The plugin's controller and filter bank sit inside the loop, mirroring `processBlock` exactly.

`FeedbackFinderCLI stress [live] [scenario] [--dip] [--emax <dB>]` runs each scenario with and without the plugin, and writes WAVs you can listen to.

| Scenario | What happens | Without the plugin | With it (defaults) |
|---|---|---|---|
| `jump` | +12 dB fader shove | howls indefinitely | under control in **0.35 s** |
| `jumpclip` | +16 dB shove with input clipping | howls indefinitely | under control in **1.25 s** (about 0.5 s with the gain dip) |
| `jumpback` | +16 dB for 4 s, then back down | howls for 4 s | controlled, and the emergency depth relaxes back to Max depth afterwards |
| `rising` | loop gain 0.3 → 1.7 over 30 s | howls | each ring caught within 1 s |
| `hot` | loop gain 0.3 → 2.5, with clipping | howls | each ring caught within 1 s |
| `drift` | the resonance wanders ±60 Hz | howls | followed and caught within 1 s |
| `music` | a band playing while the loop gain rises | howls | feedback caught, **no notches on the music** |

Before the emergency path existed, `jump` and `jumpclip` howled for the full 16 s of the test, and in Ring-out the `music` scenario got a false −12 dB notch on a chord note.

### False-positive sweep

`FeedbackFinderCLI musicsweep 30` generates 30 different random band mixes and runs each one through both modes at both sample rates. The result is **120 runs (an hour of music) with 0 false detections**. Each time this sweep found a false positive during development, the mix was saved, the failing rule was diagnosed with `--debug`, and the rule was tightened without slowing down the real-feedback cases.

### Other tools

| Command | Purpose |
|---|---|
| `analyse <file.wav> [--mode ringout] [--debug <Hz>]` | Analyse any recording (mono or stereo, 44.1 or 48 kHz) and print detections, or a frame-by-frame explanation for one frequency |
| `loopsim [live]` | The basic closed-loop simulation (slowly rising gain) |
| `enginetest <file.wav>` | Run a file through the plugin's real threaded engine, exactly as in a DAW |
| `statetest` | Save/restore, lock, clear and Freeze across threads, including saving a project right after loading it |
| `peaks <file.wav> <seconds>` | The 12 strongest spectral peaks at a given moment |

---

## Building from source

You need **CMake 3.22+**, **Git** and a C++17 compiler. CMake downloads JUCE 8.0.4 automatically (`FetchContent`). The first build takes about 5–10 minutes.

### Windows (Visual Studio 2022)

Install the tools if needed. Visual Studio needs the **Desktop development with C++** workload:

```powershell
winget install --id Git.Git -e
winget install --id Kitware.CMake -e
winget install --id Microsoft.VisualStudio.2022.Community -e --override "--add Microsoft.VisualStudio.Workload.NativeDesktop --includeRecommended --passive --wait"
```

Then, from the project folder:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Outputs:
- `build\FeedbackFinder_artefacts\Release\VST3\Feedback Finder.vst3`
- `build\FeedbackFinder_artefacts\Release\Standalone\Feedback Finder.exe`
- `build\FeedbackFinderCLI_artefacts\Release\FeedbackFinderCLI.exe`

### macOS (Xcode command-line tools)

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

This builds a universal (x86_64 + arm64), ad-hoc-signed binary for macOS 10.13 and later. The Standalone app asks for microphone access with its own message.

### Continuous integration

[`.github/workflows/build.yml`](.github/workflows/build.yml) runs on every push and pull request:

1. **Windows**: build, run `selftest` and `statetest`, and upload the VST3.
2. **macOS**: build the universal binary; verify both architectures (`lipo`), the minimum OS version (`otool`) and the signature (`codesign --verify`); run `selftest` and `statetest`; and upload the bundle as a tar, which keeps the executable bit.
3. **Merge**: copy the Windows binary into the Mac bundle, re-sign it, and publish **FeedbackFinder-VST3-mac-win.zip**.

To combine a downloaded Mac build with a local Windows build:

```powershell
.\merge-vst3.ps1 -Mac "$HOME\Downloads\FeedbackFinder-VST3-mac-win.zip"
```

---

## Project layout

| Path | Contents |
|---|---|
| `Source/DSP/SpectrumAnalyser.h` | Windowed FFT → dBFS magnitude frames |
| `Source/DSP/FeedbackDetector.*` | Peak tracking, the six tests, the emergency path, the overtone check |
| `Source/DSP/NotchPlanner.*` | The 8 notch slots: creation, deepening, merging, release, emergency relax, ignore list |
| `Source/DSP/FeedbackController.h` | Ties analyser → detector → planner together and runs the music self-check |
| `Source/DSP/NotchFilterBank.h` | Real-time, click-free biquad bank |
| `Source/DSP/SafetyGainDip.h` | The optional emergency duck |
| `Source/Plugin/` | JUCE processor, analysis thread and FIFO (`AnalysisEngine`), editor, spectrum display, detection panel |
| `Tools/FeedbackFinderCLI/` | Test signals, room simulator, stress scenarios, self-test |
| `docs/design-brief.md` | The original requirements the project was built against |

The project is about 5,000 lines of C++.

---

## Limitations

- Notch filters only help up to a point. If the system's gain is far above the feedback threshold, the howl simply moves to the next frequency. Automatic notching buys a few dB of extra gain before feedback, but it can't replace good mic and speaker placement.
- The detector has been tuned and validated on synthetic signals and a simulated room, and is now being tested with live microphones. Every room and every band is different: start with the defaults, ring out carefully, and keep a hand on the fader.
- The FFT's 11.7 Hz resolution makes it harder to separate low-frequency feedback from bass notes, so feedback below about 150 Hz is caught more slowly.
- The Mac build isn't notarized by Apple, so it needs the one-time `xattr` command above. VST3 and Standalone only: no AU or AAX.

---

## License and credits

Feedback Finder is released under the **GNU Affero General Public License v3.0**; see [LICENSE](LICENSE). It is built with [JUCE](https://juce.com), which is also available under the AGPLv3 (or a commercial license), and with the Steinberg VST3 SDK as bundled by JUCE. VST is a registered trademark of Steinberg Media Technologies GmbH.

Designed, tested and tuned by Isaac Akurunwa, with AI pair-programming assistance from Claude Code (Anthropic). The original design brief is in [docs/design-brief.md](docs/design-brief.md).

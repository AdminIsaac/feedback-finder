# Feedback Finder

A free feedback-suppression plugin (VST3 + Standalone) for live sound, built with JUCE and CMake.

**Current stage: 7a. Strong-feedback protection: an emergency fast path for runaway howls, emergency notch depth, clipping-aware detection, a music self-check, and an optional safety gain dip.**

## Controls

| Control | Range (default) | What it does |
|---|---|---|
| Mode | Ring-out / **Live** / Freeze | **Ring-out**: fast and sensitive, for setup before the event. Its notches are *locked*. **Live**: needs stronger evidence. Its notches are *floating* and slowly release. **Freeze**: stops detecting and keeps every notch exactly as it is. |
| Sensitivity | 0â€“100 % (**50**) | Higher catches quieter, less sharp peaks. |
| Persistence | 100â€“1000 ms (**300**) | How long a peak must last before it counts. Ring-out uses 0.7Ã— this, Live 1.5Ã—. |
| Max depth | -3 to -24 dB (**-12**) | The deepest a notch normally goes. |
| Emergency depth | -12 to -48 dB (**-32**) | Strong feedback only: how deep a notch may go while a howl is running away, or is still *growing* at Max depth. It relaxes back to Max depth about 4 s after the howl stops, even for locked notches. Set it to the same value as Max depth to switch it off. It's never exceeded. |
| Width (Q) | 10 (wide) to 60 (narrow) (**40**) | Notch width. 40 is barely audible on voice. |
| Release (Live) | 5â€“120 s (**30**) | Live mode only: how long a floating notch takes to recover from max depth to 0 dB, starting 5 s after its feedback stops. |
| Gain dip | on / **off** | Last resort, off by default. While a runaway howl is being fought, it turns the whole signal down by up to 6 dB (in about 30 ms), then brings it back over about 1.5 s. It never triggers on music or on slowly building feedback. |
| Clear floating notches | button | Removes all floating notches. Locked ones stay. |
| Clear all notches | button | Removes every notch, including locked ring-out notches. |
| locked / floating pill | click | Toggles the lock on one notch. Locked notches never release and are never replaced. |

**Everything saves with the Reaper project**: all controls and every notch (frequency, depth, locked or floating). Reopen the project and the ring-out notches are back.

## How the notches work

- A new notch starts at **-3 dB**. If the feedback continues, it deepens by 3 dB at a time (every 0.25 s in Ring-out, 0.6 s in Live) up to **Max depth**.
- **Strong feedback (emergency):** a runaway howl gets a notch at **-6 dB** within about 0.1 s, deepening by 6 dB every 0.1 s until the howl collapses, down to **Emergency depth** at most. Feedback that is still growing at Max depth may also go past it, at the normal pace. Once the howl has been gone for about 4 s, the notch relaxes back up to Max depth at 2 dB/s.
- A detection close to an existing notch (within the notch's own bandwidth, f/Q) deepens that notch instead of adding a new one. So overlapping notches can never add up to more than the limit.
- **Music self-check:** the plugin analyses the signal *before* its own notches. Real feedback travels round the loop, so notching it makes it drop at the input. Music doesn't: a held note stays at exactly the same level however deep the notch is. So a notch whose input level hasn't moved after being deepened by 6 dB is removed, and that frequency is left alone for 30 s. This applies in Ring-out and Live. Notches you lock yourself, and notches loaded from a saved project, are never removed this way. Neither are very loud tones (above -15 dBFS), since saturated feedback can look steady too.
- When all 8 slots are full, Live mode replaces the shallowest floating notch. Ring-out mode never replaces anything; if that happens, clear some notches or lower the gain.
- Every change glides smoothly (about 60 ms). A notch that moves to a new frequency fades out first, jumps while silent and fades back in, so there are no clicks or sweeps.
- The filters only ever cut, never boost, and add no latency.

The display shows:
- **Warning light:** red while feedback is detected, **orange "EMERGENCY!"** while a runaway howl is being fought, blue in Freeze.
- **Status line:** "GAIN DIP -x dB" while the gain dip is active, or how many notches the music check has removed.
- **Detected list:** frequencies found in the last 5 s.
- **Spectrum markers:** red lines for active feedback, orange for recent.
- **Yellow curve:** the combined notch response, on its own 0 to -36 dB scale. The dashed line is Max depth. Any part of the curve deeper than that (emergency depth) is drawn in **orange-red**.
- **NOTCHES list:** each notch with its lock toggle. A depth shown in orange-red is emergency depth.

## How to do a ring-out safely

A ring-out finds the frequencies where your room and speakers want to feed back, before anyone arrives, so they're already notched when the event starts.

**Before you start**
1. Put Feedback Finder on each vocal mic channel (or on the master bus if you only have one). Set **Mode = Ring-out**, Max depth -12 dB, Width 40.
2. **Turn the master fader (or amp) all the way down.** Set the mic channel's gain to its normal level.
3. Stand where the performer will stand. Point the mic the way it will be used. Wear hearing protection if you have it.
4. **Keep one hand on the master fader for the whole procedure.** If anything gets loud, pull it down first and think second.

**Ringing out**
1. Raise the master fader **slowly** until the speakers are at a quiet speaking level. Talk into the mic ("one, two, check").
2. Keep raising it **a little at a time**, pausing a few seconds after each step.
3. When a tone starts to ring, the light goes red, a notch appears in the list and the ring dies away. **Pause there** until it's quiet, then continue raising.
4. If a ring doesn't die away within about 2 seconds, or anything gets loud: **pull the master fader down immediately.** Wait, then continue more slowly.
5. Stop when you're **3â€“6 dB above** the level you'll need for the event, or once 5â€“6 notches are in use. Don't use all 8: leave some for Live mode.
6. Bring the fader back down to the normal event level.

**After the ring-out**
1. The ring-out notches are **locked**. Check the list: they should show "locked".
2. Switch **Mode = Live** for the event. Locked notches stay; Live mode adds floating notches only if something new rings.
3. **Save the Reaper project.** The notches are saved with it.
4. If the stage layout or mic positions change a lot, press **Clear all notches** and do the ring-out again.

**Rules of thumb**
- Never ring out at full volume in one go. Feedback grows fast once it starts.
- If a notch reaches max depth and the ring still comes back, you're simply too loud for that mic position. Lower the gain or move the speaker or mic. No notch filter can fix that.
- Emergency depth is a safety net for accidents during the event (someone pushes a fader, a mic is pointed at a speaker). It is **not** a way to ring out louder. If you see orange-red notches during the ring-out, you've gone too far: bring the fader down.
- Fewer, shallower notches sound better. If the voice starts to sound thin, you have too many: clear and redo the ring-out at a slightly lower level.

## How it's organised

| Folder | What's in it |
|---|---|
| `Source/DSP/` | Code with no dependency on the plugin: the FFT spectrum analyser, `FeedbackDetector` (finds feedback) and `NotchPlanner` (decides notch slots and depths). The detector and planner are plain C++ with no JUCE. |
| `Source/Plugin/` | The plugin: audio processor, analysis thread and lock-free FIFO, and the GUI |
| `Tools/FeedbackFinderCLI/` | Command-line test tool that uses the same detector and planner |

## How detection works

A peak counts as feedback only when all of these hold over the persistence window (300 ms by default; Ring-out uses 0.7Ã— that, Live 1.5Ã—):

1. **Sharp**: it stands well above the nearby bins (peak-to-neighbour ratio, PNR).
2. **Persistent**: it's present in almost every frame of the window.
3. **Steady pitch**: the frequency barely moves (vibrato fails this).
4. **Not fading**: the level is flat or rising over the whole window *and* over its recent half, with a smooth trend.
5. **Pure**: there's no harmonic pattern. It checks 2f and 3f, and whether the peak could be overtone *n* (up to 16) of a note at f/n, which requires an adjacent partial plus one more. Harmonic matches must be real local maxima within about Â±0.4 bin.

6. **Not an overtone of something louder**: a peak with a much louder, sharp peak at f/2 â€¦ f/8 is a harmonic of that tone (for example clipping distortion of a howl) and is never notched by itself.

The frequency is refined with parabolic interpolation, which is accurate to about 0.2 Hz on the test files.

**Emergency path (runaway howls).** When someone shoves a fader, a howl can go from silence to full level in about 0.1 s, long before the normal persistence window fills up. So a separate check marks a peak as *runaway* when any of these happen:
- **Exponential growth:** it climbs by at least 2 dB per frame (about 90 dB/s) for 3+ frames. The rises must be steady (within 2:1 of each other), the pitch must stay locked (under about 1.3 Hz movement per frame), and it must end 15 dB above where it started and 10 dB above anything that frequency did in the last few seconds.
- **Already saturated:** it is very loud (above -12 dBFS), rock-steady in pitch and level for 0.2 s, extremely sharp, and its only harmonics look like clipping (3f with no 2f).

A runaway peak is notched immediately and keeps being deepened while it is still within 10 dB of its loudest. Its harmonics are treated as clipping distortion, not as a musical note. Music doesn't pass these tests: a note's attack is lumpy and levels off, and voices, flutes, organs and pianos all have a strong 2f.

## Command-line test tool

After building, the tool is at `build\FeedbackFinderCLI_artefacts\Release\FeedbackFinderCLI.exe`.

```powershell
.\build\FeedbackFinderCLI_artefacts\Release\FeedbackFinderCLI.exe selftest
```

This generates the test WAVs into `test-signals\`, analyses them in both modes and prints PASS or FAIL for each check.

```powershell
.\build\FeedbackFinderCLI_artefacts\Release\FeedbackFinderCLI.exe analyse test-signals\feedback_growing_48k.wav --mode ringout
```

`loopsim [live]` simulates a real feedback loop: a room with resonances at 2480 and 790 Hz, a 10 ms speaker-to-mic delay, and loop gain rising from 0.3 to 1.7 over 30 s. It runs once without the plugin (it howls) and once with it, then writes `test-signals\loop_without_plugin.wav` and `loop_with_plugin.wav` so you can listen to the difference. The selftest includes these runs.

`stress [live] [scenario] [--dip] [--emax <dB>] [--maxdepth <dB>] [--verbose] [--debug <Hz>]` runs the strong-feedback scenarios, each with and without the plugin, and writes WAVs into `stress-output\`:

| Scenario | What happens |
|---|---|
| `rising` | slow push: loop gain 0.3 â†’ 1.7 over 30 s |
| `hot` | very hot: loop gain 0.3 â†’ 2.5, and the input clips |
| `jump` | fader shove: +12 dB in one go at 4 s |
| `jumpclip` | worst case: +16 dB in one go, and the input clips |
| `jumpback` | +16 dB shove for 4 s, then back (emergency depth must relax afterwards) |
| `drift` | moving mic: the 2480 Hz resonance wanders Â±60 Hz |
| `music` | a church band playing while the loop gain rises |

Results with default settings:

| | Before stage 7 | Now |
|---|---|---|
| `jump` | howled for 16 s, never controlled | under control in **0.35 s** |
| `jumpclip` | howled for 16 s, never controlled | under control in **1.25 s** (0.5 s with the gain dip) |
| `music`, Ring-out | false -12 dB notch on a chord note | no false notches |

`musicsweep [n]` runs *n* different random church-band mixes (pads, choir with vibrato, piano with reverb tails, nearly pure flute with some straight-held notes) through both modes at both sample rates. Any detection at all counts as a false positive. The last run was 120 runs (an hour of music) with **0** false detections.

`peaks <file.wav> <seconds>` lists the 12 strongest spectral peaks at that moment.

`statetest` checks the plugin engine's save/restore, lock, clear and Freeze behaviour across threads, including saving a project right after loading it.

`enginetest <file.wav> [ringout|freeze]` runs a file through the plugin's own threaded engine, the same code path as in Reaper, and prints when the warning light and list change.

Options for `analyse`: `--mode live|ringout`, `--sensitivity 0..1`, `--persistence <ms>`, `--maxdepth <dB>`, `--verbose` (print every frame with a detection), and `--debug <Hz>` (print every test, frame by frame, for the peak nearest that frequency, to see *why* something is or isn't detected).

You can analyse your own recordings too. Reaper can render any WAV, mono or stereo, at 44.1 or 48 kHz.

Test files:

| File | Content | Expected |
|---|---|---|
| `feedback_growing_48k/44k` | 2512.3 Hz sine growing 8 dB/s from -50 dBFS | caught within 2.5 s, exact frequency |
| `feedback_low_48k` | 187.4 Hz growing sine | caught, exact frequency |
| `musical_notes_48k` | sung notes with vibrato, decaying keyboard notes, steady organ notes | nothing detected |
| `sine_in_music_48k` | random chords, bass and loud noise, with 1150 Hz growing underneath | only 1150 Hz, within 3 s |
| `sine_on_harmonic_48k` | the same music, tone at 1234.7 Hz = exactly 5 Ã— B3, a note in the music | caught eventually (hard case) |
| `music_bed_48k/44k` | 30 s church-band mix: bass, pads, choir with vibrato, piano with long tails, nearly pure flute | nothing detected |

Note: `analyse` only reads a file. In a WAV, the feedback keeps growing no matter what notch is "applied", so the notch keeps deepening to the maximum. Use `loopsim` to see the notches actually stopping feedback.

The audio thread only copies samples into a lock-free FIFO. A background thread runs the 4096-point FFT (75 % overlap), and the GUI redraws at most 30 times per second. The audio passing through is never delayed.

## 1. Install the tools (one time)

You need three things. Open PowerShell and check each one:

| Tool | Check command | Needed for |
|---|---|---|
| Git | `git --version` | CMake uses it to download JUCE |
| CMake 3.22+ | `cmake --version` | Generates the Visual Studio project |
| Visual Studio 2022 with "Desktop development with C++" | open *Visual Studio Installer* | The C++ compiler (MSVC) |

To install whatever is missing, run these in PowerShell. Each one can take a while, and Visual Studio can take 20â€“40 minutes.

```powershell
winget install --id Git.Git -e
winget install --id Kitware.CMake -e
winget install --id Microsoft.VisualStudio.2022.Community -e --override "--add Microsoft.VisualStudio.Workload.NativeDesktop --includeRecommended --passive --wait"
```

If you already have Visual Studio 2022 without the C++ part: open **Visual Studio Installer**, click **Modify**, tick **Desktop development with C++**, then click **Modify** again.

**Close PowerShell and open a new window afterwards**, so it picks up the new PATH.

## 2. Build

From the project folder:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

The first build downloads JUCE (about 100 MB) and compiles it, which takes around 5â€“10 minutes. Later builds are much faster.

Output:

- VST3: `build\FeedbackFinder_artefacts\Release\VST3\Feedback Finder.vst3` (this is a *folder*, so copy the whole thing)
- Standalone: `build\FeedbackFinder_artefacts\Release\Standalone\Feedback Finder.exe`

If you'd rather use the Visual Studio editor, you can open `build\FeedbackFinder.sln` after the first build.

## 3. Install the VST3

Copying into `C:\Program Files` needs admin rights. Right-click PowerShell, choose **Run as administrator**, `cd` into the project folder, then run:

```powershell
Copy-Item -Recurse -Force ".\build\FeedbackFinder_artefacts\Release\VST3\Feedback Finder.vst3" "C:\Program Files\Common Files\VST3\"
```

Close Reaper (or remove the plugin from all tracks) before copying over an older version. Otherwise Windows may report the file as in use.

## 4. Rescan in Reaper

1. **Options â†’ Preferences** (Ctrl+P), then **Plug-ins â†’ VST**.
2. Make sure `C:\Program Files\Common Files\VST3` is in the VST plug-in paths list.
3. Click **Re-scan** and choose **Re-scan VST paths for new/modified plug-ins**. If the plugin still doesn't show up, use **Clear cache and re-scan**.
4. Click **OK**, then on a track click **FX** and search for `Feedback Finder`. It's listed as *VST3: Feedback Finder (FeedbackFinder)*.

## 5. Mac (Intel or Apple Silicon): no building needed

GitHub builds the Mac version for you. Every push runs `.github/workflows/build.yml`, which:
1. builds and self-tests the plugin on a Windows machine and a Mac in the cloud,
2. merges both into **one** `Feedback Finder.vst3` that works on Windows *and* on Macs (Intel and Apple Silicon, macOS 10.13 or newer).

The bundle contains `Contents/x86_64-win` (Windows) and `Contents/MacOS` (Mac), and each computer only loads its own part. It's ad-hoc signed, not notarized by Apple, so macOS blocks it until you unblock it (step 3 below).

**Download**
1. On GitHub, open the repository, then **Actions â†’ Build**, then the latest run with a green tick.
2. Scroll down to **Artifacts** and download **FeedbackFinder-VST3-mac-win**. You must be signed in to GitHub.
3. Unzip it on the Mac (double-click in Finder). You get `FeedbackFinder-VST3-mac-win.zip`; double-click that too, and you get the `Feedback Finder.vst3` bundle.

**Install** (Reaper closed). Open **Terminal** and run these, assuming the bundle is in Downloads:

```sh
mkdir -p ~/Library/Audio/Plug-Ins/VST3
rm -rf ~/Library/Audio/Plug-Ins/VST3/"Feedback Finder.vst3"
cp -R ~/Downloads/"Feedback Finder.vst3" ~/Library/Audio/Plug-Ins/VST3/
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Feedback Finder.vst3"
chmod +x ~/Library/Audio/Plug-Ins/VST3/"Feedback Finder.vst3"/Contents/MacOS/*
```

The `xattr` line removes the "downloaded from the internet" block. Without it, macOS says the plugin "can't be opened" or that it is damaged. The `chmod` line is only needed for a bundle that was zipped on Windows (with `merge-vst3.ps1`); it's harmless otherwise.

**Rescan in Reaper (Mac)**
1. **Reaper â†’ Settings** (Cmd+,), then **Plug-ins â†’ VST**.
2. Make sure `~/Library/Audio/Plug-Ins/VST3` is in the VST plug-in paths list.
3. Click **Re-scan** and choose **Re-scan VST paths for new/modified plug-ins** (or **Clear cache and re-scan**).
4. On a track click **FX** and search for `Feedback Finder`.

**Microphone access.** Reaper itself must be allowed to use the microphone: **System Settings â†’ Privacy & Security â†’ Microphone â†’ Reaper** on. (The plugin uses Reaper's audio; only the Standalone app asks for access itself, with its own message.)

**Using the same bundle on Windows:** copy the downloaded `Feedback Finder.vst3` folder to `C:\Program Files\Common Files\VST3` as in step 3. Reaper projects saved on either computer open on the other, with all settings and notches.

**Combining a Mac build with your own Windows build**

If you have changed the code and built it on Windows, you can put your Windows build into a downloaded Mac bundle:

```powershell
.\merge-vst3.ps1 -Mac "$HOME\Downloads\FeedbackFinder-VST3-mac-win.zip"
```

This writes `dist\Feedback Finder.vst3` and `dist\FeedbackFinder-VST3-mac-win.zip`. The Mac half must come from a build of the *same* code; push your changes and download the new cloud build first.

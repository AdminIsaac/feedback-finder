# Design brief

The original requirements Feedback Finder was built against, written before any code. Stages 1-6 below were delivered as described. Stage 7 grew into strong-feedback protection (the emergency path, emergency depth, the music self-check and the safety gain dip) and the cross-platform Windows + macOS build. See the main [README](../README.md) for how it all works.

---

I want you to build a free feedback-suppression audio plugin for live sound, as a VST3 for Windows. I'm a Computer Systems Engineering student. Write all the code, set up the build, and explain clearly what I need to do at each step. Don't assume I know JUCE.

## My setup
- Windows laptop: AMD Ryzen 7 (8 cores), about 30 GB RAM, integrated Vega graphics only (no dedicated GPU). Keep the plugin light on CPU and graphics.
- Host DAW: Reaper.
- Audio interface: Focusrite Scarlett 18i6, running at 48 kHz with a buffer of 128 samples or lower.
- Use case: a small church event. Mics go into the interface, through Reaper, and out to a basic mixer and speakers. The plugin goes on each vocal mic channel, or on the master bus.

## Tech choices
- C++ with JUCE, pulled in with CMake FetchContent. Do not use Projucer.
- Build with Visual Studio 2022 Community (MSVC) and CMake.
- Output: VST3 format, plus a Standalone build for quick testing.
- Plugin name: "Feedback Finder".
- Before you start, check which of these I have installed: Git, CMake, and Visual Studio with "Desktop development with C++". Tell me exactly what to install if anything is missing.

## What the plugin does
1. Analysis: it continuously runs an FFT on the input (around 4096 points, with overlap) on a copy of the audio. The analysis must never add latency or delay to the audio that passes through.
2. Detection: it flags a frequency as feedback only when all of these are true:
   - It is a sharp, narrow peak that stands well above the nearby frequency bins (a high peak-to-neighbour ratio).
   - It persists at the same frequency for a set time (adjustable, default around 300 ms).
   - Its level is stable or growing, not fading like a normal note.
   - It has weak or no harmonics. A musical note usually has harmonics; feedback is usually a single pure tone. Use this to avoid notching sung notes or keyboard notes.
   Refine the peak frequency with parabolic interpolation so the notch lands accurately.
3. Fixing: it places a narrow notch (a peaking EQ cut, using IIR biquads) on each detected frequency.
   - Up to 8 notch slots.
   - Each new notch starts at about -3 dB. If the feedback continues, it deepens step by step to a maximum depth (default -12 dB).
   - A narrow width (Q around 30 to 50) so the overall sound is barely affected.
   - If a new detection is very close to an existing notch, deepen that notch instead of adding another.
   - When all 8 slots are full, replace the oldest notch, or the shallowest one, in Live mode only.
4. Modes:
   - Ring-out mode (for setup before the event): faster and more sensitive. Notches it creates stay locked until I clear them.
   - Live mode (during the event): more cautious, so it needs stronger evidence before acting. Notches it creates are "floating" and slowly release over time. Ring-out notches stay locked in this mode.
   - Bypass / Freeze: stop detecting and keep the current notches as they are.
5. Controls:
   - Mode selector, Sensitivity, Maximum notch depth, Notch width, and Release time (for Live mode only).
   - Buttons: "Clear floating notches", "Clear all notches", and lock/unlock on each notch.
   - All settings and notches must save with the Reaper project and reload correctly.
6. Display:
   - A simple, light spectrum display, redrawn at no more than about 30 frames per second.
   - The notches drawn on top of the spectrum.
   - A list showing each notch: its frequency in Hz, its depth in dB, and whether it is locked or floating.
   - A clear warning light when feedback is being detected right now.
   - Keep it efficient, since my laptop has integrated graphics.

## Rules for the audio code
- Real-time safe: no memory allocation, locks, file access or logging on the audio thread.
- Pass the FFT data to the analysis safely, using a lock-free FIFO or a similar approach.
- Smooth all filter changes so there are no clicks or pops.
- Support mono and stereo, at 44.1 kHz and 48 kHz.
- Default to safe settings. It must never cut more than the maximum depth I set, and it must never make anything louder.

## Testing tool
Write the detector as its own class that doesn't depend on the plugin. Then build a small command-line test program that uses that same class:
- It reads a WAV file and prints each detection: the time, the frequency, and the notch it would apply.
- It can also generate test WAV files: a pure growing sine wave (fake feedback), a sung or keyboard-like note with harmonics, and a sine wave buried in music-like noise.
- Use these files to tune the detection so it catches the fake feedback and ignores the musical notes.

## Build it in stages
Build in this order, and STOP after each stage. At each stop, tell me exactly how to test it, and wait for my results before continuing.
1. Project setup and an empty pass-through plugin that loads in Reaper.
2. Spectrum display only.
3. The detector class and the command-line test program, with the generated test files.
4. Detection shown in the plugin (the warning light and the detected frequencies), with no cutting yet.
5. Automatic notch filters.
6. Ring-out and Live modes, the lock/clear buttons, and saving with the project.
7. Final polish: check CPU use, check for clicks, and tidy up the interface.

At the end of each build, tell me:
- where the VST3 file is,
- how to copy it to C:\Program Files\Common Files\VST3,
- and how to rescan plugins in Reaper.

Also write a README with the build steps, and a short how-to for doing a ring-out safely: start at low volume, raise the mic gain slowly, and keep a hand on the master fader.

Start now with stage 1.

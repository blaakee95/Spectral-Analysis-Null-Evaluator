# SANE: Spectral Analysis Null Evaluator

Sanity check your stems: evaluate stem frequency, phase and transient response against the reference.

## Getting Started 

- Download the zip for Windows or macOS from the [releases page](https://github.com/blaakee95/Spectral-Analysis-Null-Evaluator/releases).
- Extract supported format into your DAW plugin folder (defaults below):
```
VST3 [REAPER, FL Studio, Cubase, Ableton, etc.]

Windows: C:\Program Files\Common Files\VST3
Mac: ~/Library/Audio/Plug-Ins/VST3
```
```
AU [Logic]

Mac: ~/Library/Audio/Plug-Ins/Components
```
*Mac only*: run the Terminal line in *Read me first.txt* before opening your DAW, or macOS blocks SANE.
- Search for "SANE" inside the DAW plugin browser. If it does not show up initially, try a plugin re-scan.
- Attach plugin to stem bus and sidechain the reference track.
- Reference [user manual](docs/manual.md) for more details on the views and controls.



Additional setup information available in *Read me first.txt* and [user manual](docs/manual.md) if needed.

**Found a bug, or have a question?** [Open an issue](https://github.com/blaakee95/Spectral-Analysis-Null-Evaluator/issues) with your DAW, your OS and the version shown at the top right of SANE's window.

## Overview

**Status: beta** (0.1.2). Tried in REAPER and Ableton Live 12 on Windows. The macOS build passes Apple's Audio Unit validation but hasn't been verified in Logic yet, and it isn't notarized, so macOS blocks it until you run the one Terminal line in the read-me.

SANE compares the stems vs reference in three views, each with a history strip:

- **Spectrum:** Red/blue areas show where stems are louder/quieter vs reference. Spectrum also includes null residual and stem fit view modes.
- **Phase:** Phase and coherence by frequency. Timing offset and polarity.
- **Transients:** Attack envelopes, with each hit's attack difference and pre-echo.

A **summary line** above the views gives the broadband figures: level, left-over (think residual but a bit more general depending on what's in your stem bus), stem fit, timing offset and polarity. **Mid/Side** switch moves every view between the mono sum and the stereo difference. **Capture** freezes the last 30 s into a snapshot you can play, scrub, zoom into and step through while the mouse stays free to hover. Walk through the snapshot timeline with A/D keys: 1x spectrum frame at a time, or 1x hit at a time in the Transients view; hold Shift for 5x step. The same views also check a single stem (or a few) against the mix: how much of the mix it is, and whether it holds all of its own sound and nothing else. See the [user manual](docs/manual.md).

Built with [iPlug2](https://github.com/iPlug2/iPlug2) and the Steinberg VST3 SDK. See `THIRD_PARTY_NOTICES.md`.

## DAW setup

Should show up as **SANE** by **blaakee95** in your DAW's plugin browser.

SANE compares two signals: **summed stems** (main input) and the **reference mix** (sidechain).

1. Route all stem tracks to a **group/bus** track and insert SANE on it, **first in the chain**. Leave the group fader at unity.
2. Put the reference master/main mix on its own audio track and route that track to **SANE's sidechain input**.
3. Don't also send the reference track to the master bus, or you'll hear it doubled.

On the bus, SANE sees the stems' sum, so it tells you *that* they deviate from the reference, not *which* stem does. To check one stem, insert SANE on that stem's track instead (see the manual's "Checking a single stem").

## Repository layout

```
config.h              iPlug2 plugin config: name, IDs, channel I/O (stems + reference sidechain)
resources/            Windows resource script, icon, font
source/
  SANE.h / SANE.cpp   iPlug2 plugin class and UI
  dsp/analysis/       analysis in plain C++ (no framework), unit-tested
  dsp/safety/         output guard (NaN/Inf -> silence)
  ui/                 editor controls (spectrum, phase, transients, summary line, capture bar) and their
                      plain-C++ helpers (colour maps, spectrum geometry, capture keys), unit-tested
tests/                Catch2 tests; test signals are generated in code
tools/                sane_analyze: offline null/passthrough checks on rendered WAVs, tap and frame dumps
scripts/              render_check.py: headless REAPER render checks; plugin_check.py: pluginval + VST3 validator;
                      reference_check.py: numpy reimplementation of the analysis, compared frame by frame;
                      make_calibration_project.py: synthetic REAPER project with known answers;
                      onset_check.py: scores hit detection against an isolated drum stem;
                      backup_test_audio.py: zip/restore the test songs;
                      make_release.py: build the shipped plugin (no test hooks) and zip it for testers;
                      sane_common.py / sane_audio.py: helpers the scripts share (finding sane_analyze; WAV I/O)
external/iPlug2/      iPlug2 framework (git submodule, pinned)
docs/                 user-facing: manual.md (setup, reading the views)
.dev/docs/            developer docs: metrics.md (what each analysis computes), dev-env-restore.md (rebuild runbook),
                      dev-environment.md, release-checklist.md, index
local/                git-ignored: test songs (local/test-audio/<song>/) and personal sessions
```

**No audio goes in this repo.** `.gitignore` excludes common audio formats everywhere. Keep personal test sessions and audio in `local/`, which is ignored.

## Building

Clone with submodules:

```bash
git clone --recurse-submodules https://github.com/blaakee95/Spectral-Analysis-Null-Evaluator.git
# or, in an existing clone:
git submodule update --init
```

**DSP tests (Linux, macOS or Windows; no iPlug2 needed):**

```bash
cmake --preset tests && cmake --build --preset tests && ctest --preset tests
```

**Plugin (Windows, Visual Studio 2022):** fetch the VST3 SDK once, then build from the repository root:

```bash
cd external/iPlug2/Dependencies/IPlug && ./download-vst3-sdk.sh v3.8.1_build_84   # Git Bash
```
```bat
cmake --preset vs
cmake --build --preset vs-release --target SANE-vst3
```

The plugin is written to `build/vs/out/SANE.vst3` and copied to `%LOCALAPPDATA%\Programs\Common\VST3`. This is a development build, with test hooks.

**Plugin (macOS: Audio Unit and VST3):** you need Xcode's command-line tools, CMake and Ninja. Fetch the VST3 SDK as above, then build from the repository root:

```bash
cmake --preset mac-ship && cmake --build --preset mac-ship
```

The plugins are written to `build/mac-ship/out`.

**Release builds**, without test hooks, come from `python scripts/make_release.py`; see [.dev/docs/release-checklist.md](.dev/docs/release-checklist.md).

For the development setup, debugging and testing in a DAW, see [.dev/docs/dev-environment.md](.dev/docs/dev-environment.md).

## Licence

MIT. See `LICENSE`. Third-party components and their licences are in `THIRD_PARTY_NOTICES.md`.

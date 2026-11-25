# SANE: Spectral Analysis Null Effector

A VST3 plugin for checking, and eventually correcting, stems against the mix they came from. Its main use is quality-checking stem separation: do the stems sum back to the master, and where don't they?

Status: early scaffold. The plugin passes audio through unchanged; the null-residual analysis exists in `source/dsp` with unit tests but isn't wired into the plugin yet.

## DAW setup

SANE compares two signals: the **summed stems** (its main input) and the **reference mix** (its sidechain input).

1. Route all stem tracks to one **group/bus** track and insert SANE on it, **first in the chain**. Leave the group fader at unity.
2. Put the reference master/main mix on its own audio track and route that track to **SANE's sidechain input**.
3. Don't also send the reference track to the master bus, or you'll hear it doubled.

DAW latency compensation keeps the two signals aligned. SANE only sees the sum, so it can tell you *that* the stems deviate from the reference, not *which* stem does.

## Repository layout

```
source/
  PluginProcessor.*   JUCE processor: main bus (stems) + sidechain bus (reference)
  PluginEditor.*      UI entry point
  dsp/analysis/       analysis in plain C++ (no JUCE), unit-tested
  dsp/correction/     artifact-correction processors (planned)
  ui/                 UI components (planned)
tests/                Catch2 tests; test signals are generated in code
docs/metrics.md       what each analysis/correction measures or does
cmake/                CMake helper modules
```

**No audio goes in this repo.** `.gitignore` excludes common audio formats everywhere. Keep personal test sessions and audio in `local/`, which is ignored.

## Building

Requires CMake 3.22+ and a C++20 compiler. JUCE 8.0.15 and Catch2 v3.16.1 are fetched automatically on first configure.

```bash
cmake --preset debug          # plugin + tests
cmake --build --preset debug
ctest --preset debug
```

To build only the DSP tests (no JUCE, no GUI dependencies):

```bash
cmake --preset tests && cmake --build --preset tests && ctest --preset tests
```

The built plugin is at `build/<preset>/SANE_artefacts/<config>/VST3/SANE.vst3`.

- **Windows DAWs:** build on Windows (Visual Studio 2022 / MSVC). A build made inside WSL produces a Linux plugin that Windows DAWs can't load.
- **Linux:** JUCE needs development packages:
  `sudo apt install libasound2-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxext-dev libfreetype-dev libfontconfig1-dev`

## Licensing note

JUCE 8 is dual-licensed (AGPLv3 or commercial). Sort out the licence before distributing the plugin.

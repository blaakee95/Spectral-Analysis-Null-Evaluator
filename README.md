# SANE: Spectral Analysis Null Evaluator

An open-source (MIT) VST3 plugin for checking, and eventually correcting, stems against the mix they came from. Its main use is quality-checking stem separation: do the stems sum back to the master, and where don't they?

Status: early development. The plugin passes audio through unchanged (behind an output safety guard) and compares the stems against the reference in three views: **Spectrum** (red where the stems are louder, blue where they're quieter, with switches to the null residual and the stem fit), **Phase** (phase and coherence by frequency, plus offset and polarity) and **Transients** (attack envelopes and per-onset attack differences), each with a history strip. **Capture** freezes the last 30 s into a snapshot you can scrub through, step hit by hit and zoom into; a Live/Snapshot switch moves between it and the live views. A summary line above the views gives the broadband figures: level, what's left over, stem fit, timing offset and polarity. The same views also check a single stem (or a few) against the mix: how much of the mix it is, and whether it holds all of its own sound and nothing else (stem fit, also a third Spectrum mode). See the [user manual](docs/manual.md).

Built with [iPlug2](https://github.com/iPlug2/iPlug2) and the Steinberg VST3 SDK. Both are permissively licensed, so SANE can stay MIT. See `THIRD_PARTY_NOTICES.md`.

## DAW setup

SANE compares two signals: the **summed stems** (its main input) and the **reference mix** (its sidechain input).

1. Route all stem tracks to one **group/bus** track and insert SANE on it, **first in the chain**. Leave the group fader at unity.
2. Put the reference master/main mix on its own audio track and route that track to **SANE's sidechain input**.
3. Don't also send the reference track to the master bus, or you'll hear it doubled.

DAW latency compensation keeps the two signals aligned. SANE only sees the sum, so it can tell you *that* the stems deviate from the reference, not *which* stem does.

## Repository layout

```
config.h              iPlug2 plugin config: name, IDs, channel I/O (stems + reference sidechain)
resources/            Windows resource script, icon, font
source/
  SANE.h / SANE.cpp   iPlug2 plugin class and UI
  dsp/analysis/       analysis in plain C++ (no framework), unit-tested
  dsp/correction/     artifact-correction processors (planned)
  dsp/safety/         output guard (NaN/Inf -> silence, hard clip at 0 dBFS)
  ui/                 editor controls: spectrum overlay, delta history, colour maps, shared drawing helpers
tests/                Catch2 tests; test signals are generated in code
tools/                sane_analyze: offline null/passthrough checks on rendered WAVs, tap and frame dumps
scripts/              render_check.py: headless REAPER render checks; plugin_check.py: pluginval + VST3 validator;
                      reference_check.py: numpy reimplementation of the analysis, compared frame by frame;
                      make_calibration_project.py: synthetic REAPER project with known answers;
                      backup_test_audio.py: zip/restore the test songs;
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

**DSP tests (WSL/Linux, macOS or Windows; no iPlug2 needed):**

```bash
cmake --preset tests && cmake --build --preset tests && ctest --preset tests
```

**Plugin (Windows, Visual Studio 2022):** fetch the VST3 SDK once, then build:

```bash
cd external/iPlug2/Dependencies/IPlug && ./download-vst3-sdk.sh v3.8.1_build_84   # Git Bash
```
```bat
cmake --preset vs
cmake --build --preset vs-release --target SANE-vst3
```

Plugin development happens in an isolated Hyper-V VM. See [.dev/docs/dev-environment.md](.dev/docs/dev-environment.md) for the setup, the build/debug workflow and DAW testing, and [.dev/docs/dev-env-restore.md](.dev/docs/dev-env-restore.md) to rebuild the environment from scratch.

## Licence

MIT. See `LICENSE`. Third-party components and their licences are listed in `THIRD_PARTY_NOTICES.md`.

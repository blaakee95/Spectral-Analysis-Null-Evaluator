# SANE: notes for coding agents

SANE is a VST3 plugin (iPlug2) that compares summed stems (main input) against a reference mix (sidechain). Read `README.md` for the layout, `.dev/docs/architecture.md` for how the parts, threads and data flow fit together (the single source of truth: update it when a change moves a boundary it describes), `.dev/docs/dev-environment.md` for the environment and testing, `.dev/docs/metrics.md` for what each analysis computes, and `docs/manual.md` for how users read the views. Developer docs are in `.dev/docs/` (index: `.dev/docs/README.md`); `docs/` is for user-facing material.

**Rebuilding or setting up a VM?** Follow `.dev/docs/dev-env-restore.md` step by step. It says which steps need the user (GUI, accounts, the cloud drive): stop and ask at those instead of guessing.

## Build and test

```bash
cmake --preset vs                                              # once, or after CMakeLists changes
cmake --build --preset vs-release --target SANE-vst3 sane_analyze  # plugin (Release: the build REAPER uses) + analysis tool
cmake --build --preset vs-debug --target sane_tests                # unit tests
./build/vs/tests/Debug/sane_tests.exe                              # run them (Catch2)
cmake --build --preset vs-release --target sane_tests              # known-answer accuracy tests: Release only (hidden, too slow in Debug)
./build/vs/tests/Release/sane_tests.exe "[accuracy]"
```

Debug and Release plugin builds deploy to the same place, so a Debug `SANE-vst3` build replaces the Release one in REAPER. That's fine for debugging with breakpoints, but rebuild Release afterwards, because Debug captures are about 25x slower.

```bash
```

## Verify changes against the test songs

The standard test project is `local/test-audio/love-come-down/Love Come Down.rpp` (git-ignored, never commit it). In this VM, REAPER is at `C:\.DEV\REAPER\reaper.exe`.

Test songs (details and expected results in `.dev/docs/dev-environment.md`, "Test songs"):
- **Love Come Down** (`local/test-audio/love-come-down/`): MP3, 44.1 kHz, the standard test. Partial separation: "other" holds all the remaining instruments plus the residual. Its stems sum +2.49 dB hot, so its broadband null (−9.5 dB) is dominated by that offset.
- **Hangar 18** (`local/test-audio/hangar-18/`): WAV, 44.1 kHz, lossless, with no level offset, so it's the cleaner residual test. Full separation: every instrument has its own stem, and "other" is only the separation residual.

Run the render check on all three (Hangar 18 at 48 kHz reuses Hangar 18's audio, with the project rate forced to 48 kHz):

```bash
SANE_REAPER="C:/.DEV/REAPER/reaper.exe" python scripts/render_check.py "local/test-audio/love-come-down/Love Come Down.rpp"
SANE_REAPER="C:/.DEV/REAPER/reaper.exe" python scripts/render_check.py "local/test-audio/hangar-18/Hangar 18.rpp"
SANE_REAPER="C:/.DEV/REAPER/reaper.exe" python scripts/render_check.py "local/test-audio/hangar-18-48k/Hangar 18 48k.rpp"   # the same song at 48 kHz
```

- Run the unit tests after any change, and the render check after any change to the plugin or to analysis code. After any change to analysis code (`source/dsp/analysis/`), also run the Release `[accuracy]` tests and `python scripts/reference_check.py` (the numpy reference; see `.dev/docs/verification-plan.md`). It must print `RESULT: PASS`. The expected figures and what they mean are in `.dev/docs/dev-environment.md` ("Test songs").
- After changes to the plugin class (`source/SANE.*`), its parameters, buses, state or editor lifetime, also run `python scripts/plugin_check.py` (pluginval at strictness 10 plus Steinberg's VST3 validator; no REAPER needed). It must print `RESULT: PASS`. See `.dev/docs/dev-environment.md`.
- Never pass `--save-baseline` to make a failing check pass. Explain what moved and why, and let the user decide.
- `local/test-audio/` is backed up only as a zip on the user's cloud drive (`scripts/backup_test_audio.py`). After saving a baseline or changing a test project, remind the user to run `backup_test_audio.py create` (with `SANE_REAPER` set, so REAPER's settings go in too) and upload the new zip. The same applies after changing REAPER's settings.
- You can't see the editor. For UI changes, say what the user should look at in REAPER instead of claiming it works. The calibration project (`python scripts/make_calibration_project.py`, then `local/test-audio/calibration/Calibration.rpp`) has a known answer per section, listed in its `expected.md`: point the user at the sections the change affects.
- Captures (`dsp/analysis/Capture`) live in memory only, so agents can't inspect a user's capture. Capture logic is covered by `tests/test_Capture.cpp`, and the snapshot transport (`dsp/analysis/CapturePlayer`) by `tests/test_CapturePlayer.cpp`. The render check and `sane_analyze` are the deterministic offline equivalent.

## Gotchas

- **macOS builds only happen on GitHub Actions** (`.github/workflows/mac-build.yml`; see `.dev/docs/dev-environment.md`). Code in `source/` must compile with Apple clang as well as MSVC; the workflow's unit tests and `auval` are the only Mac checks.
- **Close REAPER before building the plugin.** A running REAPER locks `SANE.vst3`, and the build fails in its post-build step with `MSB3073`. Ask the user to close it; don't kill their REAPER.
- **SANE's pin mapping in REAPER must stay at the default.** A scrambled pin map once made SANE pass stems R on both channels and compare stems against stems. `render_check.py` checks for this.
- Git Bash heredocs can mangle backslashes. Put Python with regexes or Windows paths in a file rather than inline.

## Conventions

- `source/dsp/` is plain C++ with no framework, unit-tested, 4-space indent, `f (x)` call spacing. Keep `.dev/docs/metrics.md` in step with it.
- Plugin and UI code (`source/SANE.*`, `source/ui/`) follows iPlug2's style: 2-space indent, `f(x)`.
- Keep the views uncluttered: on screen, short legends and labels only. How to read a view (what a shape or colour means, what to do about it) goes in `docs/manual.md`. Keep the manual in step with the UI.
- **`docs/` is for users, not developers.** Write for musicians and engineers in plain language: no formulas, constants, algorithms, class names or tool internals. Describe each view by what's on screen, its controls and what the user does with them, then how to read it. Technical detail belongs in `.dev/docs/`.
- Nothing heavier than copying samples runs on the audio thread; analysis runs in `OnIdle`.
- No audio in the repo, ever. Test signals are generated in code (`tests/TestSignals.h`); test songs live in `local/`.
- **Everything the plugin does must work in any host and format SANE supports, not just REAPER.** Use only what the plugin formats provide (iPlug2's `ITimeInfo` for transport state, the standard sidechain bus), never host-specific APIs. Plugins can't control the host's transport, so the host's play/stop must never change SANE's state (captures are switched Live/Snapshot by the user). Some hosts stop calling `ProcessBlock` while stopped. REAPER-specific code belongs only in test tooling (`scripts/`).
- Work on a feature branch, not `main`.

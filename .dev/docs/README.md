# Developer docs

Docs for working on SANE. User-facing material is in [`docs/`](../../docs/): the user manual ([`manual.md`](../../docs/manual.md), how to set up and read SANE).

| Doc | What it's for | Read it when |
|---|---|---|
| [dev-env-restore.md](dev-env-restore.md) | **The ordered procedure** for rebuilding the whole dev environment, from a fresh VM to passing render checks | Setting up a new or rebuilt VM; checking the environment is complete |
| [dev-environment.md](dev-environment.md) | Reference: why a VM, VM settings, building and debugging, REAPER settings, Mesa, testing in REAPER, the test songs and their expected results, captures, backups | You need the detail or reasoning behind a step |
| [`CLAUDE.md`](../../CLAUDE.md) | Working rules for coding agents: build and test commands, what to verify after changes, gotchas, conventions | Every session (agents read it automatically) |
| [`docs/manual.md`](../../docs/manual.md) | The user manual: setup, how to read each view, messages, troubleshooting. Holds the finer details kept off the screen | Changing anything a user sees; keep it in step with the UI |
| [architecture.md](architecture.md) | How SANE is put together: parts and dependency rules, threads, live data flow, captures, editor messages, error handling | Before changing anything that crosses a boundary (a thread, a layer, a message, a buffer); keep it current when one moves |
| [metrics.md](metrics.md) | What each analysis computes: formulas, constants, sign conventions | Changing or interpreting analysis code; keep it in step with `source/dsp/` |
| [`scripts/render_check.py`](../../scripts/render_check.py) | Headless render checks against a test project; usage in its docstring | Verifying a plugin or analysis change |
| [`scripts/reference_check.py`](../../scripts/reference_check.py) | Independent numpy reimplementation of the spectrum analysis, compared frame by frame with SANE's | After changing `source/dsp/analysis/SpectrumAnalyzer.*` or its spec |
| [`scripts/make_calibration_project.py`](../../scripts/make_calibration_project.py) | Generates the calibration REAPER project: synthetic sections with known answers (`expected.md`) | Checking the views by eye after UI changes |
| [`scripts/plugin_check.py`](../../scripts/plugin_check.py) | Host-independent stress tests: pluginval and Steinberg's VST3 validator | After changing the plugin class, parameters, buses, state or editor lifetime |
| [verification-plan.md](verification-plan.md) | How we prove the display is accurate: the tap, known-answer tests, what's done and what's next | Working on analysis correctness, or wondering how far it's verified |
| [release-checklist.md](release-checklist.md) | What must be settled before the first public build, and why some of it can never change afterwards | Before any build leaves the VM |
| [`scripts/make_release.py`](../../scripts/make_release.py) | Builds the shipped plugin (`vs-ship`: no test hooks, not deployed) and zips it with a read-me, the manual and the licences | Making any build for testers; see the release checklist |
| [`scripts/backup_test_audio.py`](../../scripts/backup_test_audio.py) | Backs up and restores the test songs and REAPER's settings; usage in its docstring | After changing baselines or test projects, or restoring |
| [`scripts/sane_common.py`](../../scripts/sane_common.py), [`scripts/sane_audio.py`](../../scripts/sane_audio.py) | Helpers the scripts share: the repo layout, finding `sane_analyze`, setup errors (standard library only); WAV I/O, the plugin's mid, a peaking EQ (numpy) | Writing or changing a script |

Where things live:
- `.dev/` holds developer material.
- `docs/` holds user material, written for musicians and engineers: plain language, each view described by its controls and what the user does with them. No formulas or implementation details.
- `local/` (git-ignored) holds the test songs, renders and backups.
- The test audio itself lives only on the user's cloud drive, never in git.

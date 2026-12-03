# Development environment

> **Rebuilding from scratch?** Follow [dev-env-restore.md](dev-env-restore.md), the ordered procedure. This guide is the reference behind its steps. All developer docs: [index](README.md).

SANE is developed in two places:

| Where | What happens there |
|---|---|
| **WSL (Linux)** | DSP code in `source/dsp/` and its unit tests. No framework, no GUI, fast to iterate. |
| **Windows Hyper-V VM** | Building, debugging and testing the VST3 plugin in a DAW. Isolated from your personal Windows install. |

Code moves between them through GitHub: write and test DSP in WSL, push, then pull in the VM to build and try the plugin.

## Why a VM

A VST3 is a native DLL loaded into the DAW's process with your user's full privileges, and dev builds are buggy by definition. Keeping the toolchain, the DAW and any AI agent working on the plugin inside a VM means:

- a crash or bad build can't touch your real DAW setup, projects or plugin folders;
- build scripts and downloaded SDKs run with access only to the VM;
- an AI coding agent (e.g. Claude Code) running in the VM can only reach the VM's files;
- a checkpoint restores a known-good state in seconds.

## One-time VM setup

Requires Windows 10/11 **Pro, Enterprise or Education** on the host (Hyper-V isn't available on Home).

1. **Enable Hyper-V** (admin PowerShell on the host, then reboot):
   `Enable-WindowsOptionalFeature -Online -FeatureName Microsoft-Hyper-V -All`
   WSL2 already uses the same hypervisor, so they run side by side.
2. **Get Windows 11**: the free 90-day *Windows 11 Enterprise evaluation* ISO from Microsoft's Evaluation Center, or a licensed ISO.
   The evaluation expires after 90 days, and restoring a checkpoint does not reset that clock. Before it runs out, rebuild the VM or activate it with a licence.
3. **Create the VM** in Hyper-V Manager → *New → Virtual Machine*:
   - Generation 2; 8 GB+ RAM (dynamic memory is fine); 100 GB+ disk.
   - Network: *Default Switch*.
   - After creating it, and before first boot, open *Settings*:
     - *Processor*: set **4+ virtual processors**. The wizard doesn't ask and defaults to 1.
     - *Security*: enable **Secure Boot** and the **Trusted Platform Module** (Windows 11 requires both).
4. **Install Windows**, using a **local account** in the VM, not your personal Microsoft account.
5. **Enhanced Session** (*View → Enhanced Session*) gives clipboard sharing and audio playback through the host. Audio latency is high; fine for correctness checks, not for critical listening.
6. **Install the toolchain** inside the VM:
   - Visual Studio 2022 with the C++ workload: either the **Build Tools** (what this VM uses) or *Community* with **Desktop development with C++**. Free for individuals and open-source projects.
   - CMake 3.25 or newer (standalone, or the one bundled with Visual Studio). `CMakePresets.json` uses preset version 6, which needs 3.25.
   - Git for Windows (includes Git Bash, needed for iPlug2's download scripts).
   - Python 3.12 or newer, for `scripts/` (render checks, backups).
   - GitHub CLI (`gh`), to sign in to GitHub and download Mesa.
   - Optional: Ninja.

   The runbook has the `winget` commands for all of these.
7. **Take a checkpoint** named e.g. `toolchain-clean`.
8. **Install REAPER as a portable install** (installer → *Portable install* → e.g. `C:\dev\reaper`). In *Preferences → Plug-ins → VST*, make sure `%LOCALAPPDATA%\Programs\Common\VST3` is a VST3 path, because that's where the build deploys SANE. REAPER's default list includes it. Take another checkpoint.

## Getting the code into the VM

Clone *inside* the VM, not through a shared folder (shared folders are slow and blur the isolation):

```bat
git clone --recurse-submodules https://github.com/blaakee95/Spectral-Analysis-Null-Evaluator.git C:\dev\SANE
```

If you cloned without `--recurse-submodules`, `external/iPlug2` will be empty and the build steps below will fail. Fetch it with:

```bat
cd C:\dev\SANE
git submodule update --init
```

The examples in this guide use `C:\dev\SANE` and `C:\dev\reaper`. This VM actually uses `C:\.DEV\repos\Spectral-Analysis-Null-Evaluator` and `C:\.DEV\REAPER` (see the runbook). Use whichever paths you chose.

Cloning needs no sign-in, but pushing does. Give the VM a **fine-grained personal access token scoped to this one repository** (Contents: read/write), not your main login. If the VM is ever compromised, only this repo is exposed, and you can revoke the token on its own.

## Building the plugin (in the VM)

```bash
# Once, from Git Bash: fetch the VST3 SDK (pinned to an MIT-licensed release)
cd /c/dev/SANE/external/iPlug2/Dependencies/IPlug
./download-vst3-sdk.sh v3.8.1_build_84
```

```bat
cd C:\dev\SANE
cmake --preset vs
cmake --build --preset vs-release --target SANE-vst3 sane_analyze
cmake --build --preset vs-debug --target sane_tests
ctest --preset vs-debug
```

Build the plugin and `sane_analyze` in **Release**: Release is the plugin REAPER should load (Debug makes captures slow), and the render checks below use `sane_analyze`. Build `sane_tests` before running `ctest`, or it reports "No tests were found". Debug and Release plugin builds deploy to the same place, so building a Debug `SANE-vst3` for breakpoints replaces the Release one; rebuild Release afterwards. These commands work from any shell (Git Bash, PowerShell or cmd). You don't need a Developer Command Prompt, because the Visual Studio generator finds MSVC by itself.

Output: `build\vs\out\SANE.vst3`. iPlug2 also deploys a copy to `%LOCALAPPDATA%\Programs\Common\VST3` (per-user, no admin rights needed). To debug, open `build\vs\SANE.sln` in Visual Studio, set REAPER as the debug host (`-DIPLUG2_DEBUG_HOST=C:/dev/reaper/reaper.exe` at configure time), and press F5.

## REAPER settings for the VM

Hyper-V has no virtual sound card. The only output is **Remote Audio**, which Enhanced Session redirects to the host over RDP.

- **Audio device** (*Preferences → Audio → Device*): **WASAPI, Shared mode**, output *Remote Audio*. ASIO and exclusive mode don't work in the VM, and ASIO4ALL doesn't help.
  - Buffer **1024–2048 samples**. RDP audio is jittery, and small buffers cause dropouts that look like plugin bugs but aren't.
  - Match the sample rate to the device (usually 48 kHz) so REAPER isn't resampling.
  - For correctness work where you don't need to hear anything, choose **Dummy Audio** instead. It avoids RDP glitches completely, and rendering still works.
- **Anticipative FX** (*Preferences → Audio → Buffering*): turn it **off** while debugging. It runs FX ahead of time on worker threads, which makes breakpoints and timing logs confusing.
- **One plugin path only** (*Preferences → Plug-ins → VST*): add either `build\vs\out` or `%LOCALAPPDATA%\Programs\Common\VST3`, not both. With both, two copies of SANE appear and it's easy to load the old one.
- **Re-scan after each rebuild**: *Re-scan*, or *Clear cache/re-scan* if parameters or channel I/O changed. REAPER caches plugin info, and stale entries cause confusing behaviour.
- **Crash isolation**: on the SANE FX instance, right-click → *Run as → Dedicated process*, so a crash kills only the plugin host, not REAPER. Switch back to in-process when debugging with F5, or Visual Studio's breakpoints won't be hit.

### OpenGL for the plugin UI (Mesa)

Hyper-V's video adapter only provides Windows' software OpenGL 1.1 ("GDI Generic"), and SANE's UI needs OpenGL 2.0. Without a better driver, SANE runs but its window stays empty. To fix that for REAPER only, use Mesa's software OpenGL driver:

1. Download `mesa3d-<version>-release-msvc.7z` from [mesa-dist-win releases](https://github.com/pal1000/mesa-dist-win/releases). Windows 11's built-in `tar -xf` can extract it.
2. Copy `opengl32.dll`, `libgallium_wgl.dll` and `dxil.dll` from its `x64` folder into the REAPER folder, next to `reaper.exe`.

REAPER then gets OpenGL 4.6, rendered on the CPU. Nothing else on the system changes, and deleting the three DLLs undoes it. Don't put Mesa in `System32`: the empty-editor fallback is the behaviour real users without OpenGL 2.0 get, so keep it testable with other hosts.

Save the configured setup as a template project, then take a checkpoint (e.g. `reaper-configured`).

## Testing in REAPER

1. Put the stems on tracks routed to a folder/bus track; insert SANE first on the bus.
2. Put the reference mix on its own track. Set the SANE bus track to 4 channels, add a send from the reference track to that bus on channels 3/4 (SANE's sidechain), and turn off the reference track's master send.
3. Leave SANE's **pin mapping at the default**: inputs 1–4 on track channels 1–4 (stems L/R, reference L/R), outputs 1–2 on channels 1–2. Don't route the sidechain in the pin connector; the 3/4 send does that. A scrambled pin map makes SANE pass the wrong channels, and its display then compares the wrong signals. `render_check.py` refuses to run on one.
4. **Keep monitoring volume low** when trying a dev build. SANE passes its input through unchanged, and its output guard replaces NaN/Inf with silence, but nothing limits the level: a bug, or stems that sum hot, can still be loud.

### Test audio

Keep test audio in the VM's clone of the repo, under `local/`. Git ignores that folder, and audio file types are ignored everywhere, so nothing there can be committed. Copy audio into the VM rather than reading it through a shared folder.

Each song gets one self-contained folder: the REAPER project sits next to its audio and refers to it by relative path, so the folder works wherever the repo is cloned.

```
local/test-audio/<song-name>/
  <Song Name>.rpp     routing set up as above; media paths like reference\mix.wav, stems\drums.wav
  reference/          the reference mix (SANE's sidechain)
  stems/              the stems (routed to the SANE bus)
  renders/            written by render_check.py (renders and reports)
  baseline.json       the accepted null report for this song (render_check.py --save-baseline)
```

A song's stems and reference should share a sample rate and length and start at the same sample. Any offset between them shows up as a residual (mostly at high frequencies) that looks like a separation error.

### Backing up and restoring the test songs

`local/test-audio/` is git-ignored, so a VM rebuilt from a fresh image starts without it. Keep a backup zip on a private cloud drive (OneDrive, Google Drive or similar), in a folder named "SANE test audio". The zip also carries REAPER's settings, so a rebuilt REAPER comes back configured.

**Back up** after saving a baseline (`--save-baseline`), editing a test project, adding a song or changing REAPER's settings. Set `SANE_REAPER` so REAPER's settings are included:

```bat
python scripts\backup_test_audio.py create
```

This writes `local\sane-test-audio-<date>.zip` (about 160 MB for the two songs), containing:
- every song's project, `baseline.json`, `reference/` and `stems/`;
- REAPER's settings: the `.ini` files in the REAPER folder, such as plugin paths, audio device and preferences.

It leaves out `renders/` (regenerated by `render_check.py`), REAPER's `peaks/` and `Backups/`, and **REAPER's license file** (`reaper-reginfo2.ini`). Upload it to the cloud folder; keep the latest, or a few if you want history.

**Restore** is step 9 of the [runbook](dev-env-restore.md). In short, with REAPER closed:

```bat
python scripts\backup_test_audio.py restore path\to\sane-test-audio-<date>.zip
python scripts\render_check.py "local\test-audio\love-come-down\Love Come Down.rpp"
python scripts\render_check.py "local\test-audio\hangar-18\Hangar 18.rpp"
```

`restore` checks the zip's checksums before unpacking, so a damaged download is refused with the bad file named. It won't overwrite songs that already exist unless you pass `--force`. It copies the settings into the folder of `SANE_REAPER` (or `--reaper-dir`), keeping each replaced file as `<name>.before-restore`. It refuses while REAPER is running, because REAPER rewrites its settings when it exits. `--skip-reaper` restores only the songs. Both render checks should print `RESULT: PASS`.

The test songs are commercial music, so they never go in the git repo. That includes Git LFS: the repo is public, and files in its history can't be removed without rewriting it.

### Test songs

Both songs have a project in `local/test-audio/<song>/` and a baseline, and both are checked with `render_check.py`:

| Song | Format | Length | Separation | Stems | Project |
|---|---|---|---|---|---|
| **Love Come Down** (standard) | **MP3** (320 kbps), 44.1 kHz | 6:05 | **partial** | bass, drums, electric guitars, keys, other, vocals | `love-come-down/Love Come Down.rpp` |
| **Hangar 18** (demo) | **WAV** (24-bit PCM), 44.1 kHz | 0:57 | **full** | bass, drums, lead guitars, rhythm guitars, other, vocals | `hangar-18/Hangar 18.rpp` |

The two separate the "other" stem differently:

- **Hangar 18: full separation.** Every instrument has its own stem, and "other" holds only the separation residual: whatever the separator couldn't assign to an instrument.
- **Love Come Down: partial separation.** Only some instruments have their own stems. "Other" holds all the remaining instruments as well as the residual.

So Hangar 18's "other" stem shows directly how much the separator left unassigned, while Love Come Down's can't be read that way. Keep this in mind for any per-stem feature. In both songs the stems still sum to the full mix, so the null checks treat them the same.

Accepted results (`baseline.json` in each folder). **Hangar 18 at 48 kHz** (`local/test-audio/hangar-18-48k/Hangar 18 48k.rpp`) is the same project with its sample rate forced to 48 kHz: it points at Hangar 18's audio files, and REAPER resamples them, so SANE runs at 48 kHz on real music. It has its own baseline.

| | Love Come Down | Hangar 18 | Hangar 18 at 48 kHz |
|---|---|---|---|
| Passthrough (SANE vs bypassed) | sample-identical | sample-identical | sample-identical |
| Alignment | 0 samples | 0 samples | 0 samples |
| Stems vs reference level | **+2.49 dB**, the same in every band | −0.04 dB | −0.04 dB |
| Broadband null | −9.5 dB (almost all that level offset) | −28.9 dB | −28.9 dB |
| Null with the level offset removed | −29.2 dB | −29.0 dB | −29.0 dB |
| Null depth by band | flat, about −9.5 dB (the offset dominates) | −36 to −40 dB in the bass, getting worse with frequency to −16 dB at 16 kHz | the same |
| Polarity / phase | normal, 0° in every band | normal, 0° in every band | normal, 0° in every band |
| Coherence | ≥ 0.999 up to 1 kHz, 0.935 at 16 kHz | ≥ 0.999 up to 1 kHz, 0.953 at 16 kHz | the same |
| Onsets in the reference | 1,621 | 216 | 218 |
| Median attack difference / pre-echo (after gain) | +0.00 / +0.00 dB | +0.01 / +0.00 dB | +0.02 / +0.00 dB |

What they show:

- **Love Come Down's +2.5 dB offset is in its stem files.** The projects are routed identically and everything is at unity, and Hangar 18 shows no offset. Expect a uniform thin red band in SANE's level view for Love Come Down.
- **Attacks survive in the sum.** Both songs' transients match the reference once the gain is removed (softest single hit: −1.2 dB in Love Come Down, −0.3 dB in Hangar 18). As [metrics.md](metrics.md) explains, per-stem smearing cancels out in the stem sum, so this isn't evidence that individual stems are clean.
- **Separation, not MP3, limits both nulls.** Once Love Come Down's offset is removed it nulls as deeply as the lossless Hangar 18 (about −29 dB). The MP3 codec noise sits below the separation residual.
- **Hangar 18 is the cleaner test for the residual and frequency-dependent errors.** It has no level offset to see past, and its stems are lossless.
- **48 kHz gives the same answer.** Hangar 18 at 48 kHz matches the 44.1 kHz figures to 0.002 dB. Two more hits are found because the analysis steps through the audio at different points. Rates above 48 kHz are covered only by the unit tests, `reference_check.py` and pluginval (generated signals).

The `-441hz` / `-442hz` in the stem file names is the separation service's tuning reference (A4 = 441/442 Hz), not the sample rate.

Love Come Down is the standard check: run it after every plugin or analysis change. Hangar 18 takes about 4 s per render, so run it too.

If a change moves any of these, find out why before accepting a new baseline.

### Calibration project

A third project, made of synthetic audio with a known answer in each section, for checking the views by eye after UI changes. It isn't a song and has no baseline: it's generated, so there's nothing to back up.

```bat
python scripts\make_calibration_project.py
```

That writes `local/test-audio/calibration/Calibration.rpp`, its audio, and `expected.md` (also in the project's notes, *View → Project notes*). It's laid out like the test songs (a Reference track into SANE's sidechain, SANE on a STEM SUM folder), so `render_check.py` runs on it too. Each section is a named region of 12 s of pink noise (or hits) with one known change in the stems:

1. Matched
2. +6 dB bell at 1 kHz
3. −3 dB level
4. Stems late by 10 samples
5. Polarity flipped
6. Highs missing above 11 kHz (a zero-phase mask, like a separator that stops there)
7. A missing 440 Hz tone
8. Softened attacks (the stems' hits fade in over 20 ms)

`expected.md` says what each view and the summary line should show in each section, with the numbers SANE actually produces for it (checked from `sane_analyze frames` and `sane_analyze null` on each section). After a UI change, play it through, or take a Snapshot per section, and compare.

### Automated render checks

`scripts/render_check.py` renders a test project headlessly with REAPER's command line and checks the result. It needs only the Python standard library.

```bat
cmake --build --preset vs-release --target SANE-vst3 sane_analyze
set SANE_REAPER=C:\dev\reaper\reaper.exe
python scripts\render_check.py "local\test-audio\love-come-down\Love Come Down.rpp"
```

It writes three variants of the project (with absolute media paths) to `renders\_variants\` and renders each one's master mix:

| Render | What it is |
|---|---|
| `sane.wav` | the stem bus through SANE |
| `bypass.wav` | the stem bus with SANE bypassed: the raw stem sum |
| `reference.wav` | the reference track alone |

Then it checks:

1. **Passthrough:** `sane.wav` must be sample-identical to `bypass.wav`.
2. **Null report:** `bypass.wav` against `reference.wav`. This covers alignment, best-fit gain, the null with and without that gain, octave-band level delta and null depth (the same analysis the editor shows), and the worst 1-second windows. It's saved as `renders\report.txt` and `report.json`.
3. **Baseline:** if `baseline.json` exists, every figure must be within 0.1 dB of it, and the alignment must be equal.
4. **Analysis tap:** while `sane.wav` renders, the script sets `SANE_TAP_DUMP`, and the plugin records every packet its analysis receives to `renders\tap.bin` (about 130 MB for Love Come Down). `sane_analyze tap` checks each packet against the mid of `bypass.wav` and `reference.wav` at its song position. This proves the analysis sees exactly the audio SANE receives. It needs a plugin built with `SANE_TEST_HOOKS` (the default); without it, the step is skipped with a note. The render runs faster than real time, so some packets are dropped before analysis; the report counts them, and at least half the song must be covered. Each packet also carries how many were dropped just before it (the marks the editor uses to show gaps), and the check verifies every mark against the jump in song position.

Exit code 0 means everything passed, 1 means a check failed, and 2 means a setup problem, such as REAPER missing, the pin map wrong, or the routing missing. Useful options: `--skip-render` (re-check existing renders), `--save-baseline` (accept this run's report), `--analyze <exe>`. A render takes about 15 s for this song.

Close REAPER before rebuilding the plugin: a running REAPER locks `SANE.vst3`, and the build's post-build copy step fails with `MSB3073`. The headless renders start their own REAPER instance (`-newinst`), which exits when done.

`sane_analyze` also works on its own, for any pair of renders:

```bat
build\vs\Release\sane_analyze.exe identical a.wav b.wav
build\vs\Release\sane_analyze.exe null stems.wav reference.wav [--json]
```

`null` also takes a single stem, or a subset of stems, as `stems.wav`. Its energy share and stem fit figures are for that case (see `metrics.md`, "Stem fit").

**Single-stem report:** `render_check.py --stems` also renders each stem track in the SANE bus's folder on its own (SANE bypassed) to `renders\stems\<stem>.wav`. It then prints a table of each stem's energy share and stem fit, overall and per octave band, with the full sum's row for comparison. The reports are saved next to the renders. It's a report, not a check: it doesn't change PASS/FAIL and has no baseline. With `--skip-render` it reuses the stem renders from an earlier `--stems` run. It's skipped for projects with fewer than two stem tracks, such as the calibration project.

**Hit detection score:** `python scripts/onset_check.py <drums.wav> <mix.wav>` scores the transient analyzer's hits against a ground truth computed independently in numpy from an isolated drum stem. It reports the share of drum hits found, the detections that aren't drum hits, and the onset timing error. `render_check.py --stems` makes the drum stem render. Run it on both songs after changing `TransientAnalyzer`, and compare with the figures in `metrics.md` ("Transients"):

```bat
python scripts\onset_check.py local\test-audio\hangar-18\renders\stems\drums.wav local\test-audio\hangar-18\renders\reference.wav
python scripts\onset_check.py local\test-audio\love-come-down\renders\stems\drums.wav local\test-audio\love-come-down\renders\reference.wav
```

It uses `sane_analyze onsets <stems.wav> <reference.wav>`, which lists every hit as CSV.

### Host-independent checks: pluginval and the VST3 validator

The render checks only exercise REAPER. `scripts/plugin_check.py` stress-tests the built `SANE.vst3` the way other hosts use it, without any DAW:

```bat
cmake --build --preset vs-release --target SANE-vst3
python scripts\plugin_check.py
```

- **Steinberg's VST3 validator:** the SDK's conformance suite (47 tests: bus arrangements, parameters, state, processing at 22.05 to 384 kHz).
- **pluginval** (Tracktion), strictness 10 by default: cold and warm opens, the editor (also while processing), audio at 22.05 to 192 kHz with block sizes 1, 17, 64, 333, 512, 1024 and 4096, state save and restore, automation, enabling and disabling the sidechain bus, and parameter fuzzing. It runs the VST3 validator again as one of its tests.

The first run fetches both tools into `local/tools/` (git-ignored): pluginval's pinned release zip, checked against its SHA-256, and the validator, built from the full VST3 SDK at the version iPlug2 uses (a few minutes; the SDK iPlug2 downloads leaves out the validator's sources). Logs go to `local/plugin-check/`. It prints `RESULT: PASS` or `FAIL`, with the same exit codes as the render check. `--strictness 5` is quicker, and `--skip-gui` avoids opening the editor. A run takes about 30 s.

Run it after changes to the plugin class (`source/SANE.*`), its parameters, buses or state, or the editor's lifetime. It doesn't need REAPER closed, but it does need a built plugin, so close REAPER for the build.

### macOS builds (GitHub Actions)

The VM can't build for macOS, so `.github/workflows/mac-build.yml` does it on a GitHub-hosted Mac (`macos-15`). It runs the unit tests (the `tests` preset), builds the `mac-ship` preset (Ninja, Release, universal arm64 + x86_64, macOS 10.15 and up, no test hooks, with symbols), packages with `make_release.py` (ad-hoc signing, dSYMs, the Mac read-me), and validates the Audio Unit with `auval -strict -v aufx Sane BE95`, the check Logic runs on new plug-ins. The zip and the symbols are the run's artifacts.

It runs by hand (*Actions > Mac build > Run workflow*), on pushes to branches named `mac-*`, and for every `beta-v*` tag. Runs are free while the repo is public; in a private repo they use the account's Actions minutes, and Mac minutes count ten times. Artifacts of a public repo can be downloaded by anyone signed in to GitHub, so nothing private may go into a build. The Info.plists are templates (`resources/SANE-*-Info.plist.in`), configured by `CMakeLists.txt` so their versions follow `project()`.

Neither pluginval nor the render checks run on macOS: `auval` and a tester's Logic are the Mac's only host checks so far.

### Tested hosts

Which DAWs a shipped build has been run in, by hand, outside the automated checks. The render checks only drive REAPER in this VM, and pluginval loads the plugin like a host but routes nothing, so this is the only record of real sidechain routing in other hosts. Add a row whenever a build is tried in a host; leave a field blank rather than guess.

| Build | Host | Windows | Machine | Display scaling | What was checked | Date |
|---|---|---|---|---|---|---|
| every dev build | REAPER (`C:\.DEV\REAPER`) | 11 (this VM) | VM, Mesa software OpenGL | | render checks and calibration project | ongoing |
| 0.1.1 beta | Ableton Live 12 | 10 | real hardware, 4K monitor | 150% | loaded, sidechain routed, working (user's report) | 2026-11-29 |

Not tried yet: Cubase, Studio One, Bitwig, FL Studio, Pro Tools (no AAX build).

### Independent reference: numpy

`scripts/reference_check.py` reimplements the spectrum analysis in numpy from `metrics.md` and compares every frame with SANE's (`sane_analyze frames`). It needs numpy (`python -m pip install numpy`) and a Release `sane_analyze`; no REAPER.

```bat
python scripts\reference_check.py
python scripts\reference_check.py local\test-audio\hangar-18\renders\bypass.wav local\test-audio\hangar-18\renders\reference.wav
```

The first runs synthetic signals at 44.1 to 192 kHz (about 2 minutes). The second runs on a pair of renders from the render check (Love Come Down takes about a minute). It prints `RESULT: PASS` or `FAIL`. Run it after any change to `source/dsp/analysis/SpectrumAnalyzer.*`. A failure means SANE and its spec disagree: decide which is right and change the other (and the script, if the spec changed).

### Captures: Live and Snapshot

The live views move too fast to read individual hits. SANE always keeps the last 30 s of both signals in memory, even while its window is closed, and can freeze it into a **snapshot** you can step through. The bar at the bottom has a **Live | Snapshot** switch, a **Capture** button and a **Trash** button.

1. Play the passage, then press **Capture**. The analysis runs in the background (the button says "Analyzing...", and the plugin stays responsive). Then SANE switches to **Snapshot**, with the cursor 1 s before the end.
2. **Scrub:** click or drag in the bar's overview (gray: reference level; ticks: hits, colored by attack difference). Every tab shows the moment under the cursor.
3. **Step hit by hit** with the hit buttons. The Transients tab centres on each hit and shows its numbers (attack difference, pre-echo, reference peak, song time).
4. **Zoom** the Transients tab with the mouse wheel or its `-`/`+` buttons, from 30 s down to 50 ms. You can also click inside the view to move the cursor there.
5. **Play** steps through the snapshot in real time, or at ½× or ¼×.
6. **Live** shows live analysis again. The snapshot is kept: switch back to **Snapshot** and it returns exactly as you left it (cursor, zoom, selected hit).

The rules are simple:
- **Only you change the mode.** Starting or stopping the DAW never switches it and never discards the snapshot, so you can replay the song while studying a snapshot.
- **One snapshot, until you trash it.** Capture is greyed out while a snapshot is held; **Trash** discards it and goes Live. The 30 s recording keeps running throughout, so Capture right after Trash gets the latest audio. A capture is shown when it finishes, unless you switched to Live while it was analysing; then it's kept for when you switch.
- **A sample-rate change** discards the snapshot, because its positions no longer match.

A plugin can't pause the DAW (VST3, AU and AAX have no way to), so SANE deliberately ignores the transport for everything except the song-time readout, which works the same in every host.

A snapshot is analysed in one deterministic pass, so the same audio always gives the same picture. Snapshots are kept in memory only, and closing the plugin discards one. Analysing 30 s takes about 0.4 s at 44.1 kHz in a Release build but about 9 s in a Debug build, so use Release for real listening. Song times come from the host's transport, and read as "capture 0:12.400" for audio recorded while it was stopped. The only keyboard shortcuts are A and D (Shift: five) to step through a snapshot, and every action also has a button: REAPER only forwards keys to plugin windows when *Send all keyboard input to plug-in* is on, and other hosts keep letter keys for themselves.

### Render, don't just listen

Live playback in the VM depends on RDP timing, so judge results from offline renders: `render_check.py` above, or manually:

1. Render the SANE bus with *File → Render* (offline, full speed) to WAV.
2. To compare two builds, or a render against an expected result, put both on tracks, invert the polarity of one and sum them. The residual is the difference. `sane_analyze identical` does the same check sample by sample.

Renders don't depend on the VM's audio timing, so you can repeat them and compare across builds.

### Limits of the VM

CPU usage and latency in the VM are not representative of real hardware. Do performance tuning and critical listening with a release build on bare metal.

## Using Claude Code

- **In WSL:** fine for DSP and tests. Turn on its Bash sandbox (`/sandbox`) so commands are limited to the project folder; WSL can otherwise reach your Windows drives under `/mnt/`.
- **In the VM:** install it there for Windows-side work. Its reach is then limited to the VM.

## Checkpoint habits

- Before installing anything new (another DAW, SDK, driver): checkpoint.
- If the VM gets into a strange state: apply the last good checkpoint instead of debugging the environment.

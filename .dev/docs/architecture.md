# Architecture

How SANE is put together: its parts and their dependencies, which thread runs what, how audio becomes
what the editor draws, the capture lifecycle, and how errors are handled. This is the one place for
that picture. Other documents hold the detail:
- [metrics.md](metrics.md): what each analysis computes.
- [verification-plan.md](verification-plan.md): how it is proved correct.
- [dev-environment.md](dev-environment.md): building and testing.
- [`CLAUDE.md`](../../CLAUDE.md): working rules.

Update this document when a change moves a boundary described here: a new thread, layer, message,
buffer or ownership rule. Changes inside one box don't need it.

## What SANE is

A VST3 effect built on iPlug2. The main input is the summed stems and the sidechain is the reference
mix. SANE passes the main input through unchanged, behind an output guard, and shows how the stems
differ from the reference: spectrum, phase, transients and a broadband summary. It also lets the user
freeze the last 30 s into a snapshot and step through it. It never changes the audio, and it never
drives the host.

## Parts and dependencies

```
                    iPlug2 (external/iPlug2)
                        │
   ┌────────────────────┴─────────────────────┐
   │ plugin: source/SANE.*  +  source/ui/     │   framework code, iPlug2 style
   └────────────────────┬─────────────────────┘
                        │ uses
   ┌────────────────────┴─────────────────────┐        ┌──────────────────────────────┐
   │ sane_dsp: source/dsp/  (plain C++)       │◄───────│ sane_tools: tools/  (+ main  │
   │   analysis/  safety/                     │        │ sane_analyze.cpp)            │
   └────────────────────▲─────────────────────┘        └──────────────▲───────────────┘
                        │                                             │
                 tests/ (Catch2, sane_tests) ─────────────────────────┘
   scripts/ (Python): drive REAPER, sane_analyze and the validators; no C++ dependency
```

Rules:
- **`source/dsp/` has no framework.** It doesn't include iPlug2, IGraphics or the OS, and it is fully
  unit-tested. Anything that computes a number the user sees lives here. This is what lets
  `sane_analyze` and the tests run the same analysis as the plugin.
- **`source/ui/` depends on `dsp/`, never the reverse.** Two UI headers are plain C++ and are tested
  without IGraphics: `ColorMaps.h` (colours) and `SpectrumGeometry.h` (positions and the band polygons).
  The rest are IGraphics controls.
- **The plugin class (`SANE.*`) is the only code that talks to the host.** It does so only through
  iPlug2 and the standard bus layout, never host-specific APIs (see "Host independence" below).
  It holds the plumbing (queue, threads, clock, messages) and leaves decisions to `dsp/`: what the
  capture transport does with a click, for example, is `CapturePlayer`'s, so it is unit-tested.
- **`source/testhooks/`** is compiled only into plugin builds with `SANE_TEST_HOOKS` (the default for
  development; the `vs-ship` preset, which builds what testers get, turns it off). It holds the analysis
  tap dump, which `sane_analyze tap` reads back.
- **No audio in the repo.** Test signals are generated in `tests/TestSignals.h`. Test songs live in
  `local/` (git-ignored).

| Path | Holds |
|---|---|
| `source/SANE.h/.cpp` | The plugin: parameters, buses, `ProcessBlock`, `OnIdle`, the capture state machine, the editor layout |
| `source/dsp/analysis/InputTap.h` | Picks the stem and reference channels and writes their mid and side (audio thread) |
| `source/dsp/analysis/SpectrumAnalyzer` | Banded spectra, residual, phase, coherence, stem fit, timing offset → `DisplayFrame` |
| `source/dsp/analysis/TransientAnalyzer` | 1 ms envelopes and hit detection (spectral flux) → `EnvelopeBlock`, `OnsetEvent` |
| `source/dsp/analysis/NullSummary` | Broadband null, level, left over and fit over a rolling 10 s window (`NullSummaryWindow`) |
| `source/dsp/analysis/NullResidual` | Broadband null of two signals, for the offline tools |
| `source/dsp/analysis/Capture` | `CaptureRing` (always recording), `CaptureSnapshot`, `CaptureAnalysis` (a snapshot analysed one way) |
| `source/dsp/analysis/CapturePlayer` | The snapshot transport: mode, cursor, play/pause and speed, zoom, selected hit. No clock: the plugin passes elapsed time |
| `source/dsp/analysis/Fft`, `DspMath.h` | The FFT and the shared numeric helpers |
| `source/dsp/safety/OutputGuard.h` | NaN/Inf → silence |
| `source/ui/` | One header per view, plus `DrawHelpers.h`, `Messages.h`, `CaptureView.h`, `ColorMaps.h`, `SpectrumGeometry.h`, `GLSupport.h` |
| `tools/` | `sane_analyze`: null reports, onsets, frame dumps and tap checks on WAV files |

## Signal routing

- **Buses:** "Stems" is the main input and "Reference" is the sidechain. The channel layouts are
  `1-1`, `1.1-1`, `2-2` and `2.2-2` (`config.h`), so SANE also runs without a sidechain. Hosts see the
  bus names from `SANE::GetBusName`, and the views' legends use the same names.
- **Tap channels** (`selectTapChannels`): input channels are numbered across both buses. The
  sidechain starts after the largest possible main bus, so a mono main input leaves channel 1
  unconnected. The first two connected channels on each side are used.
- **Mid and side:** the mid is (L + R) / 2 and the side is (L − R) / 2. A mono side has no side
  signal and writes zeros. Both are always computed. The `Mid/Side` parameter only chooses which one
  the live analysis and the views use.
- **Output:** the main input, copied sample for sample, then `guardSamples`. The reference is never
  output.

## Threads

| Thread | Runs | Must not |
|---|---|---|
| **Audio** (the host's) | `ProcessBlock`: tap the inputs into 256-sample `AnalysisPacket`s, push them onto the queue, copy input to output, guard it | allocate, lock, wait, or do anything heavier than copying samples |
| **Main / UI** (the host's message thread) | `OnIdle`, in steps: `ApplyPendingReset`, `FollowStereoParam`, `PollPendingCapture`, then with the editor open `AnalyseQueuedPackets` (record, analyse, send to the controls) and `AdvancePlayback`, or with it closed only `RecordPacket` for each packet. Also every editor callback (`OnParamChangeUI`, the controls' mouse handlers, `Draw`) | block for long: the queue fills up and packets are dropped |
| **Capture workers** (two, from `std::async`) | `CaptureAnalysis` of one snapshot: mid on one thread, side on the other | touch plugin state: they get a copy of the audio and return immutable results |

What the threads share, and how:
- **Audio → main:** `IPlugQueue<AnalysisPacket> mAnalysisQueue{512}`, single producer and single
  consumer, never waited on. That holds about 3 s at 44.1/48 kHz. When it's full the audio thread
  drops the packet and counts it. The next packet that gets through carries `droppedBefore`, so a gap
  in the analysed audio is always marked and never silently joined. `mDroppedPackets` (atomic) is the
  running total, used by the test hook.
- **Reset → main:** `OnReset` stores the sample rate in `mAnalysisSampleRate` and bumps
  `mAnalysisGeneration` (atomics). `OnIdle` sees the new generation and re-prepares the analyzers
  there, because `prepare` allocates.
- **Main → workers:** the snapshot, moved into the worker's lambda. The result comes back through
  `std::future<CapturePair>`, which `OnIdle` polls. Nothing else is shared.

## Live data flow

```
ProcessBlock (audio)                       OnIdle (main), per packet
────────────────────                       ──────────────────────────────────────────────────────────────
midSideTap ─► AnalysisPacket ─► queue ─►   always:  CaptureRing.push (mid + side)
  stems/ref mid, stems/ref side                     NullSummaryWindow.push (selected part, if reference present)
  songSamplePos, refPresent,                        drop bookkeeping, tap dump (test hooks)
  droppedBefore                            editor open only:
                                                    SpectrumAnalyzer.push ─► DisplayFrame per hop
                                                        every frame ─► delta history
                                                        latest frame ─► spectrum overlay, phase view
                                                    TransientAnalyzer.push ─► EnvelopeBlock / OnsetEvent
                                                        batched into TransientChunk ─► transient view, transient history
                                           about 4 times a second (live): SummaryMsg ─► summary; capture bar refresh
```

- The capture ring and the summary keep running with the editor closed, so a capture or summary taken
  after reopening covers the time it was closed. The spectrum and transient analysis run only while
  something is drawing them.
- **Switching Mid/Side** (`SwitchStereoPart`) resets the live analyzers and the summary, and clears
  every view's live history (`ICaptureView::ClearLive`), so mid and side never mix. A snapshot was
  analysed both ways, so the view flips to the other analysis at the same cursor.
- **Messages to controls** go through `ui::sendMessage` and `ui::readMessage` (`source/ui/Messages.h`).
  That file holds every message tag. Payloads are trivially copyable structs sent by value
  (`DisplayFrame`, `TransientChunk`, `SummaryMsg`), and both helpers `static_assert` it. In the
  single-component VST3 build SANE uses, iPlug2 calls the control's `OnMsgFromDelegate` directly, on the
  main thread, before `sendMessage` returns. A message sent with the editor closed is dropped.

## Captures

```
CaptureRing (30 s, always recording)
   │ Capture button: snapshot() copies it (main thread)
   ▼
CaptureSnapshot ──► worker: CaptureAnalysis(mid) ┐
   (shared_ptr,     worker: CaptureAnalysis(side)┴─► CapturePair ──► future ──► PollPendingCapture (OnIdle)
    immutable)                                                                          │
                                                  mCapturePair (latest) ──► CapturePlayer (the part shown)
                                                                                        │
                       CaptureViewState {capture, cursor, zoom, selectedOnset} ──► every ICaptureView + capture bar
```

- **The transport** is `CapturePlayer` (`tests/test_CapturePlayer.cpp`). The plugin's handlers (the
  capture bar's buttons, clicks in the transient view) pass the user's action to it and redraw.
- **Keys:** the editor's `SetKeyHandlerFunc` takes only A and D, alone or with Shift (five steps),
  only while a snapshot is shown (`ui/CaptureKeys.h`, `tests/test_CaptureKeys.cpp`): spectrum frames
  back or forward (`CapturePlayer::stepFrame`) in the Spectrum and Phase views, hits in the Transients view. Every
  other key is returned unhandled, and iPlug2 passes it to the host. Whether a key reaches SANE at
  all is up to the host and keyboard focus, so nothing may depend on it.
- **Modes:** Live or Snapshot. Only the user switches between them; the host's transport never does.
  Switching to Live keeps the snapshot, cursor and zoom for when the user comes back.
- **One snapshot, held until trashed:** Capture is refused while a snapshot is held, and Trash
  (`DiscardSnapshot`, also used on a sample-rate change) drops it and goes Live. The rule is
  `ui/CaptureButtons.h` (`tests/test_CaptureButtons.cpp`): the capture bar greys out its buttons with
  it and `CaptureNow` refuses with it. Trash doesn't touch the `CaptureRing`, which keeps recording.
  A finished capture is shown unless the user went Live while it was being analysed.
- **What a `CaptureAnalysis` holds:** every `DisplayFrame`, `EnvelopeBlock` and `OnsetEvent` of the
  snapshot, its gaps (dropped packets), its `NullSummary`, and the song position of each packet. Views
  read the frame at the cursor (`frameAt`), whether the reference was connected there
  (`refPresentAt`), and so on. They never re-run the analysis.
- **Ownership:** the snapshot's audio is shared, immutable, by both analyses. Views hold
  `shared_ptr`s, so a capture stays valid while any view still shows it.
- **Discarded** only when the sample rate changes, because its positions no longer match. The ring
  is re-allocated then too, after the snapshot is dropped and after its own old buffers are freed, so
  the old and new memory are never needed at once. A worker
  can't be cancelled, so a result that arrives after a discard is dropped (`mDiscardPendingCapture`).
  Hosts also reset plugins when the transport starts or stops; those resets keep the capture.
- **Playback:** `AdvancePlayback` passes the wall-clock time since the last tick to
  `CapturePlayer::advance`, which moves the cursor at 1×, 0.5× or 0.25× (never more than 0.25 s per
  tick) and follows the most recent hit.
- **Memory:** captures live in memory only. They are never saved with the project, and agents can't
  inspect a user's capture. The render check and `sane_analyze` are the offline equivalent.

## Parameters and state

| Parameter | Values | Read by |
|---|---|---|
| `kParamDeltaMode` ("Spectrum mode") | Level, Residual, Fit | Spectrum overlay and delta history (linked controls) |
| `kParamView` ("View") | Spectrum, Phase, Transients | `UpdateViewVisibility` |
| `kParamStereo` ("Mid/Side") | Mid, Side | `OnIdle`, so it works when automated with the editor closed |

Each enum's labels are defined once in `SANE.cpp`, and `static_assert`s tie them to the enum counts.
Saved state is iPlug2's default parameter serialisation: there is no custom chunk, and captures are not
saved. IDs and names that can never change after release are listed in
[release-checklist.md](release-checklist.md).

## Host independence

Everything uses what the plugin formats provide: `ITimeInfo` for the song position (only to label
snapshot times), the standard sidechain bus, and idle callbacks. SANE never controls the transport, and
the host's play/stop never changes SANE's state. Some hosts stop calling `ProcessBlock` while stopped,
which simply means nothing new is recorded. REAPER-specific code exists only in `scripts/`.

## Error handling

| Where | Strategy |
|---|---|
| Audio thread | Nothing can fail: no allocation, and a full queue drops (and counts) instead of waiting. Non-finite input is treated as 0 in every analyzer (`sanitize`), and the output guard turns NaN/Inf into silence |
| Main thread, editor | Without OpenGL 2.0 the editor isn't created (`hasOpenGL2`) and audio still passes through. Missing or silent inputs show a notice in the view (`referenceNotice`), never an error |
| Captures | Starting a capture and getting its result are wrapped so that no exception (out of memory, no thread) reaches the host. The earlier snapshot is kept and the capture bar says "Capture failed" for 10 s. Re-allocating the 30 s ring after a sample-rate change (about 92 MB at 192 kHz) is wrapped the same way. A ring that couldn't be allocated stays empty and consistent, records nothing, and is allocated again on the next Capture press |
| Dropped audio | Marked, never hidden: the capture bar shows "Skipped … of audio", and snapshots mark the gaps |
| `dsp/` | No exceptions by design. Functions take any input (empty, silent, non-finite) and return defined values: floors, `valid` flags, -1 for "none" |
| Tools | Functions return `bool` plus an error string. `sane_analyze` exits non-zero with a message |
| Scripts | Setup problems exit 2 with `setup error:` (`sane_common.fail_setup`). A failed check prints `RESULT: FAIL` |
| Test hooks | Best effort: the tap dump ignores write errors |

## Verification hooks

The plugin's own numbers are checked offline, without the editor:
- **The analysis tap** (`testhooks/TapDump.h`, enabled by `SANE_TAP_DUMP`) records every packet the
  analysis receives. `render_check.py` renders a REAPER project and `sane_analyze tap` compares the
  record with the rendered audio.
- **`sane_analyze frames`** dumps the analyzer's frames for `reference_check.py`, an independent numpy
  implementation of `metrics.md`.
- **Known-answer tests** (`[accuracy]`, Release) and the calibration project cover the rest.

See [verification-plan.md](verification-plan.md).

## Known gaps

Findings from the code review that change the structure described here:
- A capture failure that happens while a snapshot is shown isn't visible until the user returns to
  Live, because the capture bar shows notices only in Live mode.

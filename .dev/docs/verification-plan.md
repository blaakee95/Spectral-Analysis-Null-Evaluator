# Verification plan: is the display accurate?

**Goal:** be able to say, with evidence, that what SANE draws matches the audio it receives. That means comparing each stage of the signal chain against an answer worked out independently. Comparing SANE with itself (baselines, capture vs live) only proves consistency.

Status: ☐ to do · ◐ in progress · ☑ done

## Where we started (2026-11-26)

| Stage | Checks at the start | What they proved |
|---|---|---|
| 1. Input tap (`ProcessBlock`: channel selection, mid downmix, sidechain) | none directly; `render_check` only proves passthrough | nothing about what the analyzer receives |
| 2. Analysis (FFT, banding, ballistics) | unit tests: 0 dB sine, −6 dB gain, a missing tone, polarity flip, 1-sample delay "rises", release timing | a few exact checks, mostly direction |
| 3. Capture vs live | "capture matches the live analyzers exactly" | consistency |
| 4. Offline report | `sane_analyze` baselines | regressions only (same analyzer code) |
| 5. Drawing (`DisplayFrame` to pixels) | colour-map tests | curve and band geometry untested |

## Part 1: the input tap

Prove the analyzer is fed exactly what SANE receives.

- ☑ **1a. Extract the tap.** `source/dsp/analysis/InputTap.h` (header-only, templated on the sample type): `selectTapChannels` (which channels are stems and which reference) and `downmixTap` (the mid of each). `ProcessBlock` calls them and keeps no tap logic of its own.
- ☑ **1b. Unit tests** (`tests/test_InputTap.cpp`): every layout SANE declares (`1-1`, `1.1-1`, `2-2`, `2.2-2`), disconnected channels, no sidechain, a mono sidechain, extra channels ignored; downmix values (L only gives −6 dB, anti-phase L/R gives 0), sample-type conversion, start and length offsets.
- ☑ **1c. Count dropped packets.** `mAnalysisQueue.Push` drops packets silently when the main thread falls behind, so the analyzer sees spliced audio. Add an atomic counter, incremented on a failed push.
- ☑ **1d. Check the tap inside a real render.**
  - Behind a CMake option `SANE_TEST_HOOKS` (off for release builds, see `release-checklist.md`): when the environment variable `SANE_TAP_DUMP=<file>` is set, `OnIdle` (main thread) appends every packet the analyzer receives to a binary file: song position, reference-present flag, 256 + 256 samples. The file ends with the dropped-packet count.
  - `sane_analyze tap <dump> <stems.wav> <reference.wav>` compares each packet with the mid of the renders at its song position. The renders are 24-bit, so the tolerance is about 2⁻²³.
  - `render_check.py` step [4], "Analysis tap", sets the variable for the `sane` render. FAIL on any mismatch or missing-reference packet, or if fewer than about 90% of packets arrived. It always reports the drops.
  - To verify first: does REAPER report a running transport and song positions during a command-line render (if not, line packets up by the matching offset), and does `OnIdle` keep up with a faster-than-realtime render?

**Results (2026-11-26):** every packet the analysis received matches the rendered audio.
- **Love Come Down:** 62,491 packets compared, 0 mismatched. The largest difference is 5.96e-8, exactly 2⁻²⁴: the rounding of its 24-bit render.
- **Hangar 18:** 9,313 packets compared, 0 mismatched, largest difference exactly 0 (sample-exact).
- **Song positions:** REAPER reports them during a command-line render. About 60–80 packets per render have none, at its edges.
- **Drops:** a render runs far faster than real time and outruns `OnIdle`: 0.7% of packets dropped in Love Come Down, about 6% in Hangar 18. So the check requires 50% coverage by default (`--min-coverage`), not 90%; what it proves is that every packet that arrived is exact. In real-time playback the queue holds about 3 s, so drops should only follow a main-thread stall of that length.
- `tests/test_TapCheck.cpp` covers the dump format (round trip, truncation) and shows the check catches a one-sample offset, swapped inputs, one channel instead of the mid, and a missing reference.

## Part 2: known-answer tests

`tests/test_SpectrumAccuracy.cpp`. Expected values come from the **spec** (`metrics.md`), not from the analyzer's code: a test helper rebuilds each display point's bins independently (1/6 octave around the point, interpolated where narrower than a bin) and applies the expected maths over those bins. Every test runs at 44.1, 48, 96 and 192 kHz, averaged over settled frames.

| # | Input | Expected | Tolerance |
|---|---|---|---|
| ☑ T1 | stems = g × ref, g = −24, −0.5, +0.5, +12 dB | delta = 20·log10 g at every point; residual = 20·log10\|g − 1\| | 0.01 / 0.05 dB |
| ☑ T2 | stems = ref through RBJ biquads: +6 dB bell at 1 kHz (Q 1), −12 dB cut at 200 Hz (Q 2), +6 dB high shelf at 4 kHz | delta = band average of \|H\|² weighted by the window kernel | 0.2 dB (40 Hz to 16 kHz), 0.5 dB outside |
| ☑ T3 | stems late by d = 1 and 3 samples | residual = band average of exactly 2·(1 − ρ_d·cos ωd), ρ_d the window's autocorrelation; with ρ_d = 1 this is (2·\|sin(π·f·d/fs)\|)² | 0.3 dB where above −50 dB |
| ☑ T4 | the same delays | phase = angle of the band's sum of e^(−jωd), at every point from 50 Hz to 10 kHz | 1° |
| ☑ T5 | a tone exactly on a bin (150 Hz, 1, 5, 15 kHz) | every point: the band mean of A² in its bin and A²/4 in each neighbour (Hann); points the tone doesn't reach read below −100 dB | 0.05 dB |
| ☑ T6 | white noise in both inputs | absolute display flat | **not flat, by design** (below): now guards the documented bias, +0 to +3.5 dB (+0 to +1.5 dB above 5 kHz) |
| ☐ T7 | a mask "separator" in the test: leaky, time-varying masks | the known deficit | deferred (below) |

**How the tests work** (`tests/test_SpectrumAccuracy.cpp`): the expected values model the spec completely, including the Hann window's own smoothing. A windowed bin of a stationary signal measures its power spectrum weighted by the window's kernel |W(ν)|², which the test computes by direct DTFT of the window, not with the FFT code. Without that, the −12 dB notch "failed" by 0.4 dB: the window smooths a feature that narrow. The noise-driven cases need about 8 s of signal per rate to average out. That takes 10 s in Release but minutes in Debug, so they're hidden (`[.accuracy]`) and run in Release after analysis changes (see `CLAUDE.md`).

**Results (2026-11-26):** T1–T5 pass at 44.1, 48, 96 and 192 kHz: 12,517 checks.
- **The analysis matches its spec.** Deltas, residuals, phase and banded tone levels are exact to within the tolerances above, at every display point, once the window is modelled.
- **Resolution (by design):** each bin sees about ±2 bins (±23 Hz at 48 kHz) through the Hann window. Features that narrow are smoothed: the −12 dB, Q 2 cut at 200 Hz reads about 0.4 dB shallower than the filter itself. Documented in `metrics.md`.
- **T6, a real bias in the absolute display:** white noise reads +1.5 to +2.8 dB high below 1 kHz and +0.4 to +0.9 dB above 5 kHz, at every rate. Noisy content is drawn tilted by about 2 dB. The cause is the ballistics: dB-domain smoothing with a fast attack and a slow release follows the peaks of a fluctuating level, and narrow low bands (few bins) fluctuate more than wide high ones. Deltas aren't affected when both inputs fluctuate alike (T1–T4 pass). **Decided (2026-11-26): keep it.** SANE's display is peak-reading by design, documented in `metrics.md` and, in plain words, in the user manual. T6 now checks the bias stays within its documented size.
- **T7, deferred:** a mask separator with time-varying masks needs overlap-add resynthesis, whose output has no exact closed-form spectrum, so it can't be a known-answer test at this precision. A fixed mask is a filter, which T2 covers. Time-varying behaviour (ballistics) is covered by the T6 decision.

## Later

- ☑ **Show dropped packets in the UI.** Each queued packet carries how many were dropped just before it. Live, the capture bar shows an orange "Skipped … of audio (SANE was busy)" for 10 s after a drop; a snapshot marks each gap in its overview and counts them in the summary line. Verified in the render checks: the tap dump records the marks, and every step between consecutive packets' song positions must equal (1 + dropped) packets. Both test songs: all marks exact (471 and 691 dropped packets marked, matching the counter; 71,600 steps, 0 wrong).
- ☑ **Drawing geometry:** value-to-y, point-to-x (and x back to the nearest point, for the hover readout) and the red/blue band's polygons (`ui::forEachBandPolygon`, which `detail::fillDeltaBand` only turns into paths) are pure functions in `ui/SpectrumGeometry.h`, tested in `tests/test_SpectrumGeometry.cpp`. The band tests cover identical curves, one-sided quads, red and blue meeting exactly at a crossing, gated points, and, on 256 wandering curves with silent stretches, that red and blue cover exactly the area between the curves (against independent fine sampling, to 0.1%) and stay on their own side of the reference line.
- ☑ **Hover readout** on the Spectrum view: a line at the display point under the mouse, dots on both curves, and a box with the point's frequency, the reference and stems levels as drawn, and the delta (or residual depth in Residual mode). The point is chosen with the tested geometry, so the readout reports the point actually drawn under the mouse.
- ☑ **Independent numpy reference:** `scripts/reference_check.py` reimplements the spectrum, residual, phase, coherence, stem fit and broadband offset in numpy (float64), written from `metrics.md` alone, and compares every display point of every frame with `sane_analyze frames` (the analyzer's own output, `tools/FrameDump`). Tolerances: 0.01 dB for levels above −100 dB, 0.1° for phase where coherent, 0.001 for coherence and correlation, 0.01 dB for stem fit where it's well defined (coherence above 0.05, both levels above −80 dB; its clamped values exactly), and the offset exactly. Coherence is skipped only at points within 0.01 dB of the silence gate, where float rounding decides which side they fall.
  - **Results (2026-11-26):** passes on 6 synthetic cases (level offset with extra noise, a peaking cut with a 5-sample delay, a polarity flip, gated tones with one missing, stereo whose L and R differ, signals at the gate) at 44.1, 48, 96 and 192 kHz, and on both test songs' renders (Love Come Down: 15,735 frames, Hangar 18: 2,452). The worst differences are float rounding: 0.0007 dB, 0.0002°.
  - **The spec was incomplete.** Writing the reference needed details `metrics.md` didn't state: the periodic Hann window, when frames start, the calibration factor, inclusive band edges, the ballistics' starting point and which level the phase gate uses, how narrow bands interpolate for phase, and how the correlation is normalized. Each was written as the most natural reading, matched SANE, and is now in the spec.
  - **It catches errors.** Eight deliberate changes to the reference, each caught at 44.1 kHz: a symmetric Hann window, ballistics starting at 0 dB, a 12 ms attack, 1/7-octave bands, frames one sample early, a 200 ms phase average, the offset's sign flipped, and a 1% calibration error (0.04 dB).
- ☑ **Calibration REAPER project:** `scripts/make_calibration_project.py` generates `local/test-audio/calibration/` (audio, project and `expected.md`): eight 12 s sections, each a named region with one known change (matched, +6 dB bell at 1 kHz, −3 dB, stems 10 samples late, polarity flip, highs removed above 11 kHz, a missing 440 Hz tone, softened attacks), for checking the views by eye after UI changes. `render_check.py` passes on it (passthrough identical, tap exact). Every figure in `expected.md` was checked against SANE's own output for that section (frame dump and null report), and three first guesses were corrected that way: the bell is still +2 dB an octave away; an IIR low-pass also shifts phase well below its cutoff, so the "separator" section uses a zero-phase mask; and a 5 ms fade-in doesn't soften the attack measure (its 10 ms window still sees the peak), so the hits fade in over 20 ms. It also exposed a `render_check.py` bug: it located the SANE track and its BYPASS line before adding render settings a project lacked, so in a project without `RENDER_*` lines the bypass variant edited the wrong line (REAPER then stalled on a dialog). The settings are now applied first; the test songs were unaffected (they have every setting) and still match their baselines.
- ☐ **Reality check against a real separator** (skipped for now: the calibration project was judged enough; not a correctness proof: a separator's output has no known answer). For example, Spleeter's standard models only separate up to about 11 kHz, so SANE should show a blue shelf above that.
- ☑ **Mid/Side switch:** a header switch (`kParamStereo`) selects whether every view and the summary analyse the mid or the side, `(L − R) / 2`. The tap forms both (`midSideTap`, tested: the mid is bit-identical to the old downmix, the side exact, mono inputs have none); the capture buffer records both and a snapshot is analysed both ways, so it flips instantly (`tests/test_Capture.cpp`: the side analysis equals the live analyzer fed the side). The tap dump (`SANETAP3`) records the side too, and `render_check.py` now proves it exact against the renders' (L − R) / 2. Switching resets the live analysis, the summary and the live views.

## Order

1a + 1b, Part 2 and 1c + 1d are done, and T6 is decided. Next: the later items. After each step: unit tests, the Release accuracy tests, `reference_check.py`, `plugin_check.py` and both render checks.

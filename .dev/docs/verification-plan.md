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
- ☐ **1c. Count dropped packets.** `mAnalysisQueue.Push` drops packets silently when the main thread falls behind, so the analyzer sees spliced audio. Add an atomic counter, incremented on a failed push.
- ☐ **1d. Check the tap inside a real render.**
  - Behind a CMake option `SANE_TEST_HOOKS` (off for release builds, see `release-checklist.md`): when the environment variable `SANE_TAP_DUMP=<file>` is set, `OnIdle` (main thread) appends every packet the analyzer receives to a binary file: song position, reference-present flag, 256 + 256 samples. The file ends with the dropped-packet count.
  - `sane_analyze tap <dump> <stems.wav> <reference.wav>` compares each packet with the mid of the renders at its song position. The renders are 24-bit, so the tolerance is about 2⁻²³.
  - `render_check.py` step [4], "Analysis tap", sets the variable for the `sane` render. FAIL on any mismatch or missing-reference packet, or if fewer than about 90% of packets arrived. It always reports the drops.
  - To verify first: does REAPER report a running transport and song positions during a command-line render (if not, line packets up by the matching offset), and does `OnIdle` keep up with a faster-than-realtime render?

## Part 2: known-answer tests

`tests/test_SpectrumAccuracy.cpp`. Expected values come from the **spec** (`metrics.md`), not from the analyzer's code: a test helper rebuilds each display point's bins independently (1/6 octave around the point, interpolated where narrower than a bin) and applies the expected maths over those bins. Every test runs at 44.1, 48, 96 and 192 kHz, averaged over settled frames.

| # | Input | Expected | Tolerance |
|---|---|---|---|
| ☐ T1 | stems = g × ref, g from −24 to +12 dB | delta = 20·log10 g at every point; residual = 20·log10\|g − 1\| | 0.01 / 0.05 dB |
| ☐ T2 | stems = ref through RBJ biquads: +6 dB bell at 1 kHz, −12 dB cut, high shelf | delta = band average of \|H\|² from the analytic response | 0.2 dB (40 Hz to 16 kHz), looser below |
| ☐ T3 | stems late by d = 1 and 3 samples | residual = band average of 20·log10(2·\|sin(π·f·d/fs)\|), skipping nulls | 0.3 dB where above −40 dB |
| ☐ T4 | the same delays | phase = band average of −360·f·d/fs at every point, 50 Hz to 10 kHz | 1° |
| ☐ T5 | tones at known levels | peak at the right point; banded level via Parseval | 0.1 dB |
| ☐ T6 | white noise in both inputs | absolute display flat | exploratory |
| ☐ T7 | a mask "separator" in the test: leaky, time-varying masks | the known deficit | to be set |

T6 may expose a real bias: dB-domain ballistics (fast attack, slow release) on noisy narrow low bands vs wide high bands. Deltas are unaffected because both inputs are biased alike. If it fails, decide whether to smooth power instead of dB, or to document it.

## Later

- ☐ **Drawing geometry:** move value-to-y, point-to-x and the red/blue band construction into pure functions with unit tests.
- ☐ **Hover readout** on the Spectrum view (frequency, reference dB, stems dB, delta), so users and developers can check the plot against known input.
- ☐ **Independent numpy reference**, written from `metrics.md`, compared frame by frame with a `sane_analyze` frame dump.
- ☐ **Calibration REAPER project** with known answers (a +6 dB bump at 1 kHz, stems late by 10 samples) for a quick visual check after UI changes.
- ☐ **Reality check against a real separator** (not a correctness proof: a separator's output has no known answer). For example, Spleeter's standard models only separate up to about 11 kHz, so SANE should show a blue shelf above that.
- ☐ **Mid/Side switch** (after the verification above is complete). SANE analyses only mid, (L + R) / 2, so differences only between left and right (stereo-width artifacts, a mirrored channel error) are invisible in every view and in the summary. The tap test documents this: anti-phase L/R reads as silence. `sane_analyze` already reports L and R separately.

## Order

1a + 1b, then Part 2, then 1c + 1d, then the later items. After each step: unit tests, `plugin_check.py` and both render checks.

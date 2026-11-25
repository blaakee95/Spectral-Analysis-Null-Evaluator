# SANE metrics and processors

What each analysis, correction and safety stage does, with formulas and units. Keep this in step with `source/dsp/`.

## Analysis

### Null residual (`dsp/analysis/NullResidual`)
Subtracts the reference (sidechain) from the stem sum (main input), sample by sample, and measures what is left:

    residual_dB = 20 * log10( RMS(stems - reference) / RMS(reference) )

Lower is better: -inf is a perfect null. Results are clamped to -200 dB. A missing stem shows up at roughly that stem's level, a 1% gain error at about -40 dB, and a timing offset of even one sample can ruin the null on bright material.

### Spectral delta (`dsp/analysis/SpectrumAnalyzer`)
Shows *where in frequency* the stem sum and the reference differ. Both inputs are downmixed to mid, `(L + R) / 2`, on the audio thread and analysed on the main thread, so the audio path is unaffected.

- **STFT:** Hann window, 75% overlap. The FFT size scales with the sample rate so the resolution stays the same: 4096 points at 44.1/48 kHz, 8192 at 88.2/96 kHz, 16384 at 176.4/192 kHz (the power of two nearest to 4096 × rate / 48 kHz). That keeps about 11 Hz per bin and 43–47 frames per second at every rate.
- **Calibration:** a full-scale sine reads 0 dBFS in the FFT bin at its frequency.
- **Banding:** 256 log-spaced points from 20 Hz to 20 kHz. Each point is the mean power over 1/6 octave around it (interpolated between bins where the band is narrower than one bin). Averaging spreads a pure tone's power across the band, so tones read lower than 0 dBFS, more so at high frequencies. Both signals are banded identically, so the delta between them is unaffected.
- **Ballistics:** per point, in dB: attack 10 ms, release 300 ms (one-pole, `coeff = 1 - exp(-hop / tau)`).
- **Floor:** -120 dBFS.

Two deltas are shown, selected by the *Level / Residual* switch:

    level delta    = stems_dB - reference_dB                 (signed)
    residual depth = residual_dB - reference_dB,  residual = FFT(stems - reference)

- **Level delta** is negative where the stems are missing energy (blue) and positive where they have extra (red). It ignores phase, so a polarity flip or a small timing offset reads as a perfect match.
- **Residual depth** is the spectrum of the time-domain null, relative to the reference. 0 dB means the null removes nothing at that frequency, and lower is better. It catches phase and timing errors: a polarity flip reads +6 dB, and a one-sample offset rises with frequency (about -38 dB at 100 Hz, +1.7 dB at 10 kHz at 48 kHz).
- **Gate:** where both signals are below -90 dBFS the level delta reads 0, so silence shows as a match.

**Display:** the overlay shows the reference as a gray fill and the stems as a yellow line. In level mode the gap between them is filled red/blue; in residual mode the residual spectrum is drawn as an orange fill instead. The history strip below shows the last 8–9 s (384 frames) (time × log frequency). Level colours saturate at ±12 dB with a square-root curve, so a 1 dB error is visible. Residual colours run from neutral (null deeper than -48 dB) to orange (0 dB). Cells fade to the background as the louder signal approaches the gate.

_Planned: level match, correlation._

## Correction

_Planned: artifact-correction processors (see `dsp/correction/`)._

## Safety

### Output guard (`dsp/safety/OutputGuard`)
Applied to every output channel at the end of each block:
- NaN and ±Inf samples are replaced with 0.
- All other samples are hard-clipped to ±1.0 (0 dBFS).

It exists to protect ears and monitors from numerical bugs in correction code. It is not a limiter and should never engage on healthy audio.

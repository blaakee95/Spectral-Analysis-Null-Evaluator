# SANE metrics and processors

What each analysis, correction and safety stage does, with formulas and units. Keep this in step with `source/dsp/`.

## Analysis

### Null residual (`dsp/analysis/NullResidual`)
Subtracts the reference (sidechain) from the stem sum (main input), sample by sample, and measures what is left:

    residual_dB = 20 * log10( RMS(stems - reference) / RMS(reference) )

Lower is better: -inf is a perfect null. Results are clamped to -200 dB. A missing stem shows up at roughly that stem's level, a 1% gain error at about -40 dB, and a timing offset of even one sample can ruin the null on bright material.

### Summary readout (`dsp/analysis/NullSummary`)
One line above every view with the broadband figures, so a problem that affects the whole mix reads at a glance. Over the stems `s` and reference `r` (mid or side, as the Mid/Side switch selects), it keeps four sums: Σs², Σr², Σs·r and Σ(s − r)².

    level offset        = 20 · log10( Σs·r / Σr² )                   best-fit gain of the stems, dB
    null                = 10 · log10( Σ(s − r)² / Σr² )              as the null residual above
    null without offset = 10 · log10( Σs² · Σr² / (Σs·r)² − 1 )      the null after dividing the stems by that gain

- **Level offset** is the gain that, applied to the reference, best matches the stems (least squares). Uncorrelated error doesn't move it, so it measures only a real level difference. Red when it's +0.5 dB or more, blue at −0.5 dB or less.
- **Null without offset** is what's left once the level offset is removed: separation residual, timing and phase errors. When the plain null is much worse than this, the level offset dominates it. Love Come Down's stems sum +2.5 dB hot: null −9.5 dB, null without offset −29 dB.
- **Timing** and **polarity** are the broadband offset and polarity from the Phase tab (the latest spectrum frame, or the frame at the cursor in a snapshot). Red when the offset isn't 0 or the polarity is inverted. The level and null figures are taken at zero offset, so with a timing offset they include its damage.
- **Span:** live, the last 10 s of signal, in 0.1 s blocks. Blocks where both signals are below −90 dBFS are skipped, so the figures hold through silence and a stopped transport. While the window fills it says how much it covers ("Last 3.2 s"). In a snapshot, the whole capture.
- **Gates:** no figures (`--`) while the reference RMS over the span is below −60 dBFS, or without a sidechain. Audio received without a sidechain is left out. With inverted polarity (Σs·r ≤ 0) there's no meaningful gain, so only the null is shown (a pure flip reads +6 dB).

`sane_analyze` reports the same figures over the whole file as "Best-fit gain" and "Null after gain" (computed by the same code), so the readout and `render_check.py` agree.

### Stem fit (`sane_analyze` only, for now)
For comparing **one stem, or a subset of stems**, against the full mix. On a single stem the figures above change meaning: the level offset reads about twice the stem's energy share in dB (−20 dB of energy shows as about −41 dB), and the nulls read the rest of the mix, not an error. `sane_analyze null` reports two figures for this case, from the same sums:

    energy share = 10 · log10( Σs² / Σr² )        the stem's energy relative to the mix
    stem fit     = 20 · log10( Σs·r / Σs² )       the gain that best scales the stem onto the mix

Write the mix as r = s + o, with o the other stems plus anything not separated. The fit gain is then 1 + Σs·o / Σs²: it measures how the stem correlates with *everything else*.

- **0 dB:** the stem's content is in the mix as is, and nothing else carries any of it. A clean stem.
- **Positive:** other stems carry content correlated with this one. Where some content is split between stems, the stem holds about 1 / gain of it: +6 dB means half, +20 dB a tenth. A large fit where the stem's share is small means the stem holds a faint copy (bleed) of something louder elsewhere. A moderate fit where the stem is strong means part of its own instrument ended up in another stem.
- **Negative:** the stem holds content the mix doesn't have, which the other stems cancel: separation residual and artifacts.
- **Not shown (`--`):** the stem correlates negatively with the mix (cancellation outweighs content), or it has no signal there.

Read each figure relative to the **full stem sum's own fit**, which is 0 dB for stems that sum to the mix. Love Come Down's stems sum +2.5 dB hot, so its full sum, and every clean stem, reads −2.5 dB.

**Per octave band:** fit = Re(Σ S·conj R) / Σ|S|² over the band's FFT bins and over the whole file. This uses a Hann-windowed STFT at half overlap, the FFT size as in the spectrum below. A band counts as empty (`--`) where the stem is more than 100 dB below the mix there, or below −110 dBFS. Each band also gets an **uncertainty**: the rest of the mix is uncorrelated with the stem only on average, which leaves a random term with standard deviation √(Σ|S|² · rest / 2K) in the cross sum. Here rest = Σ|R − S|², and K = bins × frames / 2 counts the independent estimates. On independent noise this predicts the measured scatter to within about 25%. It grows as the stem's share of the band shrinks and in the low bands, which hold few bins: for a stem at half the mix over 5 s, about 0.5 dB at 31 Hz and 0.1 dB at 1 kHz.

What the test songs show (`.dev/docs/dev-environment.md`, "Test songs"):

| Song, stem | Share | Fit | What it means |
|---|---|---|---|
| Hangar 18, bass / drums | −5.9 / −7.3 dB | +0.6 / +0.7 dB | Mostly clean; their 2–8 kHz parts are partly in other stems (fit +3 to +8 dB). |
| Hangar 18, rhythm guitars | −12.1 dB | +4.5 dB | About 60% of the rhythm guitar is in this stem; the rest is elsewhere, most likely in lead guitars (+1.9 dB). |
| Hangar 18, other | −15.3 dB | −12.4 dB | Mostly separation residual that cancels against the other stems. |
| Love Come Down, keys | −42 dB | +18 dB (−2.5 is clean) | The keys are almost entirely in "other". |

It isn't in the plugin yet. The Phase analysis already averages the cross-spectrum and the stems' power per bin, so a live per-band fit would cost little.

### Spectral delta (`dsp/analysis/SpectrumAnalyzer`)
Shows *where in frequency* the stem sum and the reference differ. The tap (`dsp/analysis/InputTap`, `midSideTap`) forms each input's mid, `(L + R) / 2`, and side, `(L − R) / 2`, on the audio thread; the analysis runs on the main thread, so the audio path is unaffected. It takes the first two connected channels of the main bus as the stems and of the sidechain bus as the reference; a side with one channel passes it at full level as the mid and has no side (zeros), and a missing sidechain gives silence and the "No reference connected" notice.

**Mid / Side** (`kParamStereo`): every analysis (spectrum, phase, transients, summary) runs on the mid or on the side, never a mix of both. The mid can't see differences that exist only between left and right (anti-phase content cancels); the side shows exactly those (stereo width, reverb, panned sources, a flipped channel). Switching resets the live analyzers and the summary, and clears the live views, since their history was of the other signal. The capture buffer records both, and a snapshot is analysed both ways (two analyses sharing the snapshot's audio, on worker threads), so the switch flips a snapshot instantly at the same cursor. Notices in Side: *No side signal* when both inputs' side is below −90 dBFS (mono material), *The reference has no side signal* when only the reference's is. Packets travel to the main thread through a queue that holds about 3 s; if the main thread falls further behind, packets are dropped rather than waited for. The next queued packet carries the number dropped just before it, so the capture buffer records where the audio skips (`CapturePacketInfo::droppedBefore`, `CaptureAnalysis::gaps()`), and the editor shows a notice for 10 s after a drop.

- **STFT:** periodic Hann window (0.5 − 0.5·cos(2πn/N)), 75% overlap. A frame is produced after every hop of input and covers the last N samples, with silence before the first sample (so the first frame comes one hop in). The FFT size scales with the sample rate so the resolution stays the same: 4096 points at 44.1/48 kHz, 8192 at 88.2/96 kHz, 16384 at 176.4/192 kHz (the power of two nearest to 4096 × rate / 48 kHz). That keeps about 11 Hz per bin and 43–47 frames per second at every rate.
- **Calibration:** a full-scale sine reads 0 dBFS in the FFT bin at its frequency: power = |X|² · (2 / Σw)².
- **Banding:** 256 log-spaced points from 20 Hz to 20 kHz. Each point is the mean power of the bins whose frequencies lie within 1/6 octave around it (f·2^(−1/12) to f·2^(1/12) inclusive, clipped at Nyquist). Where fewer than two bins lie inside (below about 200 Hz), the power is interpolated linearly between the two bins either side of the point's frequency (in power, by fractional bin). Points above Nyquist read the floor. Averaging spreads a pure tone's power across the band, so tones read lower than 0 dBFS, more so at high frequencies. Both signals are banded identically, so the delta between them is unaffected.
- **Ballistics:** per point, in dB, after the floor is applied: attack 10 ms while the level rises, release 300 ms while it falls (one-pole, `coeff = 1 - exp(-hop / tau)`), starting from the floor.
- **Resolution:** through the Hann window each bin sees about ±2 bins (±23 Hz at 48 kHz), so features narrower than that are smoothed. A −12 dB, Q 2 cut at 200 Hz reads about 0.4 dB shallower than the filter.
- **Peak-reading, by design:** the fast attack and slow release in dB make the curves follow the peaks of a fluctuating level rather than its average power, which keeps them lively and readable. Steady tones read their exact level (T5). Noise-like content (hiss, cymbals, reverb tails, separation artifacts) reads above its average power, more in narrow bands where the level fluctuates more: white noise reads +1.5 to +2.8 dB high below 1 kHz and +0.4 to +1.0 dB above 5 kHz, so noisy material is drawn tilted by about 2 dB. Deltas between two signals that fluctuate alike are unaffected (T1–T4). Decided on 2026-11-26 to keep this rather than smooth power with symmetric time constants (which would read the true level but look sluggish). `tests/test_SpectrumAccuracy.cpp` T6 guards the size of the effect; if a change moves it, update these figures and the user manual.
- **Floor:** -120 dBFS.

Two deltas are shown, selected by the *Level / Residual* switch:

    level delta    = stems_dB - reference_dB                 (signed)
    residual depth = residual_dB - reference_dB,  residual = FFT(stems - reference)

- **Level delta** is negative where the stems are missing energy (blue) and positive where they have extra (red). It ignores phase, so a polarity flip or a small timing offset reads as a perfect match.
- **Residual depth** is the spectrum of the time-domain null, relative to the reference. 0 dB means the null removes nothing at that frequency, and lower is better. It catches phase and timing errors: a polarity flip reads +6 dB, and a one-sample offset rises with frequency (about -38 dB at 100 Hz, +1.7 dB at 10 kHz at 48 kHz).
- **Gate:** where both signals are below -90 dBFS the level delta reads 0, so silence shows as a match.

**Display:** the overlay shows the reference as a gray fill and the stems as a yellow line. A legend above it names them by input, *Reference (sidechain)* and *Stems (main input)*, matching the bus names SANE gives the host. The Transients tab uses the same keys, and the Phase tab labels its curve *Main vs Sidechain*. How to read each view is in the user manual, [docs/manual.md](../../docs/manual.md). In level mode the gap between them is filled red/blue; in residual mode the residual spectrum is drawn as an orange fill instead. The history strip below shows the last 8–9 s (384 frames) (time × log frequency). Level colours saturate at ±12 dB with a square-root curve, so a 1 dB error is visible. Residual colours run from neutral (null deeper than -48 dB) to orange (0 dB). Cells fade to the background as the louder signal approaches the gate.

### Phase and coherence (`dsp/analysis/SpectrumAnalyzer`, Phase tab)
Shows whether the stems and the reference line up in time and polarity at each frequency. It uses the same STFT frames as the spectral delta.

- **Averaging:** per FFT bin, the cross-spectrum `C = S · conj(R)` and both power spectra are averaged over time (one-pole, τ = 250 ms, starting from 0). The scale doesn't matter: everything below is a ratio.
- **Per display point**, summed over the same 1/6-octave bands as the spectrum:

      phase     = arg(Σ C)                       (stems relative to reference, −180° to +180°)
      coherence = |Σ C|² / (Σ|S|² · Σ|R|²)       (0 to 1)

  Coherence is 1 when the stems are a fixed gain and phase shift of the reference in that band, and falls as the relationship varies over time (separation artifacts, unrelated content); it is clamped to 1. Points narrower than two bins interpolate the averaged C and powers between the two bins either side, as the spectrum does. Where both signals' displayed (smoothed) levels are below −90 dBFS, phase and coherence are 0, and nothing is drawn.
- **Broadband offset:** the peak of |cross-correlation| (the inverse FFT of the averaged cross-spectrum) within ±¼ FFT size. A positive offset means the stems are late. The sign of the peak gives the polarity, and its value normalized by the zero-lag autocorrelations of the two averaged power spectra gives the correlation.

`scripts/reference_check.py` reimplements this section and the spectral delta above in numpy, from this text, and compares every frame with SANE's (see `verification-plan.md`). If you change the analysis, change this spec and the script with it.

What to expect:

| Situation | Phase | Coherence | Offset / polarity |
|---|---|---|---|
| Matched | flat at 0° | about 1 | 0, normal |
| Polarity flip | flat at ±180° | about 1 | 0, INVERTED |
| Stems late by d samples | slope of −360°·f·d/fs (wraps at high frequencies) | about 1 | +d |
| Separation smear | 0° on average, but noisy | falling with frequency | 0, normal |

**History strip:** phase deviation |phase|, neutral at 0° and full violet from 90°, faded where coherence is low.

### Transients (`dsp/analysis/TransientAnalyzer`, Transients tab)
Compares the attacks of the stems with the reference's. Spectrum frames (about 23 ms) are too coarse for this, so it runs in the time domain on the mid (or side) signals.

- **Envelope:** per 1 ms block, the peak |x|, with instant attack and a 20 ms release, in dBFS. Both signals are treated identically.
- **Onsets** are detected in the reference: the envelope rises ≥ 6 dB above its minimum over the previous 10 ms, is at least −50 dBFS, and is ≥ 50 ms after the previous onset.
- **Per onset**, reported 20 ms after it:

      attack difference = peak(stems) − peak(reference)       over [onset, onset + 10 ms)     negative: softer attack
      pre-echo          = energy(stems) − energy(reference)   over [onset − 20 ms, onset − 2 ms)  positive: energy before the hit

  Pre-echo is 0 where both signals are below −90 dBFS.

In the live view both are raw level ratios, so a broadband level offset shows up in them too, as it does in the spectrum view: Love Come Down's +2.5 dB reads as an even thin red band. `sane_analyze` (and so `render_check.py`) reports them **after removing the best-fit gain**, the same way as the "null after gain" figure, so its transient figures show only transient-specific differences. Removing the gain assumes sustained content sets it: in material that's almost all hits, softened attacks also lower the best-fit gain, and the corrected figures understate the damage. The live view is unaffected.

**SANE only sees the stem sum.** A separator that smears one stem's attack but puts the missing energy in another stem (usually "other") still sums to an intact attack. These measures catch transient damage that survives in the sum: separators whose stems don't add back up to the mix.

**View:** the last 2 s of both envelopes. The reference is a gray fill and the stems a yellow line, with the gap red where the stems are louder and blue where they're softer. Each onset gets a ▼ marker labelled with its attack difference. **History strip:** the onsets of the last 8 s as bars (up/red = sharper, down/blue = softer, full height at ±6 dB), with an orange dot where pre-echo exceeds 6 dB.

_Planned: level match._

## Correction

_Planned: artifact-correction processors (see `dsp/correction/`)._

## Safety

### Output guard (`dsp/safety/OutputGuard`)
Applied to every output channel at the end of each block:
- NaN and ±Inf samples are replaced with 0.
- All other samples are hard-clipped to ±1.0 (0 dBFS).

It exists to protect ears and monitors from numerical bugs in correction code. It is not a limiter and should never engage on healthy audio.

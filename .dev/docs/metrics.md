# SANE metrics

What each analysis and the safety stage does, with formulas and units. Keep this in step with `source/dsp/`. SANE measures; it doesn't correct. Its output is its main input, passed through unchanged behind the output guard.

## Analysis

### Null residual (`dsp/analysis/NullResidual`)
Subtracts the reference (sidechain) from the stem sum (main input), sample by sample, and measures what is left:

    residual_dB = 20 * log10( RMS(stems - reference) / RMS(reference) )

Lower is better: -inf is a perfect null. Results are clamped to -200 dB. A missing stem shows up at roughly that stem's level, a 1% gain error at about -40 dB, and a timing offset of even one sample can ruin the null on bright material.

### Summary readout (`dsp/analysis/NullSummary`)
One line above every view with the broadband figures, so a problem that affects the whole mix reads at a glance. Over the stems `s` and reference `r` (mid or side, as the Mid/Side switch selects), it keeps four sums: Σs², Σr², Σs·r and Σ(s − r)².

    level      = 10 · log10( Σs² / Σr² )                     the stems' energy against the reference's
    left over  = 10 · log10( Σs² · Σr² / (Σs·r)² − 1 )       what the stems don't account for, relative to what they do
    fit        = 20 · log10( Σs² / Σs·r )                    the stems against their own content in the reference (see "Stem fit")

Every figure reads correctly whether the main input carries all the stems or only some of them (one stem, or a few). There is no mode to set.

- **Level** (`energyShareDb`): for all the stems, the level offset. It matches the least-squares gain below to within the residual's share: Love Come Down +2.50 dB against +2.49, Hangar 18 −0.04 dB both. For one stem, its share of the mix: Hangar 18's rhythm guitars −12.1 dB. Red when it's +0.5 dB or more, blue at −0.5 dB or less.
- **Left over** (`offsetRemovedNullDb`): what the reference holds that the stems, scaled to their best-fit gain, don't account for, relative to what they do (1/ρ² − 1, with ρ the correlation). For all the stems it's the null with the level offset removed: separation residual, timing and phase errors. Love Come Down −29 dB, Hangar 18 −29 dB. For one stem it's the rest of the mix relative to the stem's part: Love Come Down's bass +4.5 dB. Not shown (`--`) with inverted polarity.
- **Fit** (`stemFitDb`): see "Stem fit" below. For all the stems it reads about the same as Level. Blue at −1 dB or less, red at +1 dB or more.
- **Timing** and **polarity** are the broadband offset and polarity from the Phase tab (the latest spectrum frame, or the frame at the cursor in a snapshot). Red when the offset isn't 0 or the polarity is inverted. The other figures are taken at zero offset, so with a timing offset they include its damage. The calibration project's 10-sample section reads Left over +4.7 dB and Fit +6.0 dB.
- **Span:** live, the last 10 s of signal, in 0.1 s blocks. Blocks where both signals are below −90 dBFS are skipped, so the figures hold through silence and a stopped transport. While the window fills it says how much it covers ("Last 3.2 s"). In a snapshot, the whole capture.
- **Gates:** no figures (`--`) while the reference RMS over the span is below −60 dBFS, or without a sidechain. Audio received without a sidechain is left out. With inverted polarity (Σs·r ≤ 0) Left over and Fit aren't defined, so only Level is shown.

`NullSummary` also computes, and `sane_analyze` reports, the least-squares **best-fit gain** 20 · log10( Σs·r / Σr² ) and the plain **null** 10 · log10( Σ(s − r)² / Σr² ). `render_check.py` baselines use them. The readout doesn't show them: on a single stem the best-fit gain reads about twice its share in dB (−20 dB of energy shows as about −41 dB), and the plain null reads the rest of the mix. `sane_analyze` reports Level as "Energy share" and Left over as "Null after gain", from the same code as the readout.

### Stem fit (`NullSummary`, `SpectrumAnalyzer`, `sane_analyze`)
For checking **one stem, or a few**, against the full mix. Put SANE on the stem (or a bus of a few stems) with the mix on the sidechain; nothing needs switching. The summary's Level then reads the stem's share of the mix, and Fit reads whether the stem holds all of its own sound and nothing else:

    stem fit = 20 · log10( Σs² / Σs·r )       the stem against its own content in the mix

Write the mix as r = s + o, with o the other stems plus anything not separated. Then Σs·r = Σs² + Σs·o, so the fit departs from 0 only where the stem correlates with *everything else*.

- **0 dB:** the stem's content is in the mix as is, and nothing else carries any of it. A clean stem.
- **Negative (blue):** other stems carry content correlated with this one. Where some content is split between stems, this stem holds about 10^(fit/20) of it: −6 dB means half, −20 dB a tenth. A strongly negative fit where the stem's share is small means the stem holds a faint copy (bleed) of something louder elsewhere. A moderately negative fit where the stem is strong means part of its own instrument ended up in another stem.
- **Positive (red):** the stem holds content the mix doesn't have, which the other stems cancel: separation residual and artifacts.
- With no positive correlation (Σs·r ≤ 0) there's no fit. The summary and `sane_analyze` show `--`, and the per-frequency value is +40 dB (none of the stem lines up with the mix).
- Missing content doesn't move the fit. Stems that lack the highs read 0 dB there, because what they hold is in the mix as is; the Level and Residual views show what's missing.

Read each figure relative to the **full stem sum's own fit**, which is 0 dB for stems that sum to the mix. Love Come Down's stems sum +2.5 dB hot, so its full sum, and every clean stem, reads +2.5 dB, the same as its Level.

**Per display point** (`DisplayFrame::fitDb`, `stemFitDb()`): from the Phase analysis's averaged cross-spectrum and stem power over the point's band (τ = 250 ms), fit = 20 · log10( Σ|S|² / Re Σ C ), clamped to ±40 dB. With Re Σ C ≤ 0 it reads +40 dB, and with no stem power −40 dB. It's 0 where both signals are below the −90 dBFS gate, and above Nyquist, as phase and coherence are. `reference_check.py` checks it to 0.01 dB where coherence is above 0.05 and both levels are above −80 dB, and checks the clamped values exactly.

**Display:** the Spectrum view's third mode, **Fit** (`kParamDeltaMode` = 2), plots it on ±24 dB around 0. It fills blue below 0 and red above. It fades with the stems' level relative to the reference at each point: hidden below −30 dB, full from −15 dB (`ui::fitVisibility`), and faded near silence like the other views. Its history strip uses the delta colours (±12 dB) with the same fading. Hovering shows the point's level relative to the reference, and the fit.

**Uncertainty:** the rest of the mix is uncorrelated with the stem only on average, which leaves a random term with standard deviation √(Σ|S|² · rest / 2K) in the cross sum. Here rest = Σ|R − S|², and K counts the independent estimates. For `sane_analyze`'s octave bands (over the whole file, Hann-windowed STFT at half overlap) K = bins × frames / 2, which predicts the scatter measured on independent noise to within about 25%. It grows as the stem's share of the band shrinks and in the low bands, which hold few bins: for a stem at half the mix over 5 s, about 0.5 dB at 31 Hz and 0.1 dB at 1 kHz. The live per-point fit averages only about 250 ms over a 1/6-octave band, so it's far noisier, hence the fading by share.

`sane_analyze null` reports the share and fit overall and per octave band, with each band's uncertainty, and `render_check.py --stems` tabulates them for every stem of a test project. What the test songs show (`.dev/docs/dev-environment.md`, "Test songs"):

| Song, stem | Level (share) | Fit | What it means |
|---|---|---|---|
| Hangar 18, bass / drums | −5.9 / −7.3 dB | −0.6 / −0.7 dB | Mostly clean; their 2–8 kHz parts are partly in other stems (fit −3 to −8 dB). |
| Hangar 18, rhythm guitars | −12.1 dB | −4.5 dB | About 60% of the rhythm guitar is in this stem; the rest is elsewhere, most likely in lead guitars (−1.9 dB). |
| Hangar 18, other | −15.3 dB | +12.4 dB | Mostly separation residual that cancels against the other stems. |
| Love Come Down, keys | −42 dB | −18 dB (+2.5 is clean) | The keys are almost entirely in "other". |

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

Two deltas are shown, selected by the *Level / Residual / Fit* switch (Fit is under "Stem fit" above):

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
Compares the attacks of the stems with the reference's. It runs on the mid (or side) signals, at 1 ms resolution: the spectrum's frames (about 23 ms) are too coarse for this.

- **Envelope:** per 1 ms block, the peak |x|, with instant attack and a 20 ms release, in dBFS. Both signals are treated identically. This is what the view draws.
- **Hits are found in the reference, in two steps.** Detection finds *that* there's a hit; refinement finds *where* its attack starts and peaks.

**1. Detection, by spectral flux.** This is the standard onset-detection function: it sees hits in high frequencies that a dense mix's broadband level hides.
- A Hann-windowed STFT of the reference, a quarter of the spectrum's FFT size (1024 points at 44.1/48 kHz), every 2 ms.
- Per frame, each bin's level is log10(1 + 10⁴·|X|), with |X| scaled so a full-scale sine reads 1. The flux is the mean, over bins, of how far each level rises above the level 3 frames (6 ms) earlier, max-filtered over ±1 bin. Max-filtering keeps vibrato and tremolo from reading as hits.
- A frame is a candidate when its flux is higher than that of the next frame and of every frame in the previous 20 ms, and at least 2 × the median flux of the previous 100 ms, plus 0.02. The median tracks how busy the music is, so busy passages need a clearer hit. A single hit doesn't move the median, so a second hit just after it (a flam) still counts. Candidates are at least 25 ms apart. The two threshold values were chosen by sweeping them on both test songs (below): 2 × median + 0.02 cut false hits by about a third against a fixed margin, for a few percent of drum hits.

**2. Onset and peak**, on the reference's 1 ms block peaks and envelope, so the markers line up with what the view draws:
- **Floor:** the envelope's lowest block in the 25 ms before the candidate (the latest, if several).
- **Peak:** the highest block peak from the floor to 20 ms after the candidate.
- **Onset:** where the attack starts. The threshold is 10% of the way from the floor to the peak (in amplitude), but at least the highest block peak in the 8 ms before the floor (the background just before the hit). Walking back from the peak, the onset is the last crossing of that threshold. Dips below it of up to 3 ms are stepped over, because a low tone's block peaks dip at its zero crossings. In a dense mix the background bobs above a low threshold well before the hit, so the first crossing would be early.
- If the envelope rises less than 3 dB (the hit is masked by sustained sound), the onset stays at the candidate's frame.
- Hits whose peak is below −50 dBFS, or whose onset is within 25 ms of the previous one, are dropped.

**Does the main input carry the hit?** Hits are found in the reference only. The stems get the same spectral flux, from the same FFT, and each hit records `stemsHit`: the stems' largest flux over the candidate frame and its neighbours, divided by the reference's, capped at 4. A full stem sum reads about 1 (0.86–1.1 on the test songs). With one stem on the main input, that stem's own hits read 1 or more, because the stem is clearer than the mix. Hits by instruments that aren't on the main input read near 0. The view draws a hit faint (20% opacity) at 0.25 or less, fading in until 0.6 (`ui::hitOpacity`): its marker, its history bar and its tick in the capture bar. With only the drum stem on the main input, 2–4% of drum hits fade. On Love Come Down 70% of other instruments' hits fade (median 0.09). On Hangar 18 only about 25% do, because in thrash the drums mostly hit along with the guitars, so many of those hits have drums in them. The figures don't change: a faint hit is measured like any other.

**Onset, not peak.** The marker sits at the onset: that's a hit's timing, where DAW transient markers and drum triggers put it, and the reference point for pre-echo. A peak's position moves with the attack's speed, and on a kick it's often a low-frequency crest several ms after the click. The peak is where the level is measured.

**Per hit**, reported 23 ms after its candidate:

      attack difference = peak(stems) − peak(reference)       over [onset, peak + 2 ms]           negative: softer attack
      rise              = peak − onset (ms)
      pre-echo          = energy(stems) − energy(reference)   over [onset − 20 ms, onset − 2 ms)  positive: energy before the hit

  The attack window runs to the reference's actual peak, so slow attacks aren't cut short. Pre-echo is 0 where both signals are below −90 dBFS.

**Accuracy** (`tests/test_TransientAnalyzer.cpp`, `scripts/onset_check.py`):
- On synthetic hits over a dense bed (bass, tones, noise), the onset is within 1.5 ms of an instant attack's start. For slower attacks it's within a third of the rise, where the hit clears the bed.
- Sustained sound with tremolo, vibrato or a slow bass swell gives no hits, and a flam 30 ms apart gives two.
- On the test songs, `onset_check.py` scores the hits found in the full mix against an independent ground truth taken from the isolated drum stem. "Not a hit" counts the mix's hits that match no hit in any isolated stem (an upper bound on false hits, since the stems' own detection can miss some):

| | Drum hits found | Onset within 2 ms / 5 ms of the drum's attack | Not a hit |
|---|---|---|---|
| Hangar 18, drum stem alone | 99% (old: 96%) | 98% / 99% (old: 67% / –) | |
| Hangar 18, full mix | 80% (old: 41%) | 46% / 82% (old: 23% / –) | 22 of 216 (10%) |
| Love Come Down, full mix | 86% (old: 72%) | 57% / 74% (old: 49% / –) | 106 of 1621 (7%) |

  Most of the mix's other hits belong to other instruments (guitar, bass, vocals, "other"). They're real hits in the reference, so they're marked even when only the drums play on the main input. Hits are always found in the reference.

  In a mix, the first milliseconds of a drum attack are often under other instruments, so the visible rise starts a little later. Love Come Down is an MP3, whose encoding smears energy up to about 13 ms ahead of attacks.

In the live view both figures are raw level ratios, so a broadband level offset shows up in them too, as it does in the spectrum view: Love Come Down's +2.5 dB reads as an even thin red band. `sane_analyze` (and so `render_check.py`) reports them **after removing the best-fit gain**, the same way as the "null after gain" figure, so its transient figures show only transient-specific differences. Removing the gain assumes sustained content sets it: in material that's almost all hits, softened attacks also lower the best-fit gain, and the corrected figures understate the damage. The live view is unaffected. `sane_analyze onsets` lists every hit (onset, peak, attack difference, pre-echo) as CSV.

**SANE only sees the stem sum.** A separator that smears one stem's attack but puts the missing energy in another stem (usually "other") still sums to an intact attack. These measures catch transient damage that survives in the sum: separators whose stems don't add back up to the mix.

**View:** the last 2 s of both envelopes. The reference is a gray fill and the stems a yellow line, with the gap red where the stems are louder and blue where they're softer. Each hit gets a ▼ marker at its onset, labelled with its attack difference. In a snapshot, the selected hit also gets a dotted line at its peak, and its line above the view gives the rise. **History strip:** the hits of the last 8 s as bars (up/red = sharper, down/blue = softer, full height at ±6 dB), with an orange dot where pre-echo exceeds 6 dB.

## Safety

### Output guard (`dsp/safety/OutputGuard`)
Applied to every output channel at the end of each block: NaN and ±Inf samples are replaced with 0, so non-finite samples (from a bug, or a misbehaving plugin upstream) never reach the host. Every finite sample passes untouched, including overs above 0 dBFS, which are legitimate on a floating-point bus. It is not a limiter and doesn't clip: SANE never changes healthy audio. Until 2026-11-28 it also hard-clipped at 0 dBFS, as protection against correction code that SANE no longer plans to have.

# SANE metrics and processors

What each analysis and correction does, with formulas and units. Keep this in step with `source/dsp/`.

## Analysis

### Null residual (`dsp/analysis/NullResidual`)
Subtracts the reference (sidechain) from the stem sum (main input), sample by sample, and measures what is left:

    residual_dB = 20 * log10( RMS(stems - reference) / RMS(reference) )

Lower is better: -inf is a perfect null. Results are clamped to -200 dB. A missing stem shows up at roughly that stem's level, a 1% gain error at about -40 dB, and a timing offset of even one sample can ruin the null on bright material.

_Planned: level match, correlation, spectral (per-band) difference._

## Correction

_Planned: artifact-correction processors (see `dsp/correction/`)._

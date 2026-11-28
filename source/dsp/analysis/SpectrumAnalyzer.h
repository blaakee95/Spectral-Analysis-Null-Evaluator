#pragma once

#include "dsp/analysis/DspMath.h"
#include "dsp/analysis/Fft.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <vector>

namespace sane::analysis
{
/** Number of log-spaced frequency points in a DisplayFrame. */
inline constexpr std::size_t kSpectrumPoints = 256;
inline constexpr double kSpectrumMinHz = 20.0;
inline constexpr double kSpectrumMaxHz = 20000.0;

/** Lowest level reported, in dBFS. Avoids log(0) and marks points above Nyquist. */
inline constexpr float kSpectrumFloorDb = -120.0f;

/** Below this level (dBFS) in both signals, a delta is reported as 0 so silence reads as a match. */
inline constexpr float kDeltaGateDb = -90.0f;

/** One analysis frame, already banded to kSpectrumPoints log-spaced points and smoothed. */
struct DisplayFrame
{
    std::array<float, kSpectrumPoints> stemsDb {};    ///< stem sum (main input), dBFS
    std::array<float, kSpectrumPoints> refDb {};      ///< reference (sidechain), dBFS
    std::array<float, kSpectrumPoints> residualDb {}; ///< null residual (stems - reference), dBFS
    std::array<float, kSpectrumPoints> phaseDeg {};   ///< phase of stems relative to reference, -180..180 degrees
    std::array<float, kSpectrumPoints> coherence {};  ///< magnitude-squared coherence, 0..1 (0 where both are silent)
    std::array<float, kSpectrumPoints> fitDb {};      ///< stem fit, dB, within +-kFitLimitDb (0 where both are silent; see stemFitDb)
    int lagSamples = 0;                               ///< broadband offset: positive when the stems are late
    float correlation = 0.0f;                         ///< signed broadband correlation at that offset; negative = inverted polarity
    float hopSeconds = 0.0f;                          ///< time between frames, seconds
    float sampleRate = 0.0f;                          ///< analysis sample rate, Hz
    bool refPresent = true;                           ///< false when no sidechain is connected (set by the caller)
    bool side = false;                                ///< analysing the side (L - R) / 2 rather than the mid (set by the caller)
};

/** Centre frequency of display point `i` (log-spaced from kSpectrumMinHz to kSpectrumMaxHz). */
inline double spectrumPointHz (std::size_t i) noexcept
{
    const double t = static_cast<double> (i) / static_cast<double> (kSpectrumPoints - 1);
    return kSpectrumMinHz * std::pow (kSpectrumMaxHz / kSpectrumMinHz, t);
}

/** Signed level difference stems - reference in dB, gated to 0 where both are near silence.
    Negative: the stems are missing energy. Positive: the stems have extra energy. */
inline float levelDeltaDb (float stemsDb, float refDb) noexcept
{
    if (stemsDb < kDeltaGateDb && refDb < kDeltaGateDb)
        return 0.0f;
    return stemsDb - refDb;
}

/** Null depth: residual level relative to the reference, in dB. 0 dB means the residual is
    as loud as the reference, and lower is a better null. Returns kSpectrumFloorDb where both
    inputs are near silence. */
inline float residualRelativeDb (float residualDb, float stemsDb, float refDb) noexcept
{
    if (stemsDb < kDeltaGateDb && refDb < kDeltaGateDb)
        return kSpectrumFloorDb;
    return residualDb - refDb;
}

/** Absolute phase difference in degrees, 0..180 (the sign of a phase error rarely matters for display). */
inline float phaseDeviationDeg (float phaseDeg) noexcept
{
    const float a = std::fabs (std::remainder (phaseDeg, 360.0f));
    return a > 180.0f ? 360.0f - a : a;
}

/** Stem fit is reported within +-this many dB. */
inline constexpr float kFitLimitDb = 40.0f;

/** Stem fit from a band's summed stems power `stemsPower` (sum |S|^2) and cross-spectrum real part
    `crossRe` (Re sum S conj R): the stems relative to their own content in the reference, 20 log10
    (stemsPower / crossRe), clamped to +-kFitLimitDb. 0 dB: the stems' content is in the reference as
    is. Negative: the reference has more of it (part of it is in other stems). Positive: the stems hold
    content the reference lacks. With no positive correlation (crossRe <= 0) none of the stems lines
    up with the reference: +kFitLimitDb. With no stems signal: -kFitLimitDb. */
inline float stemFitDb (double stemsPower, double crossRe) noexcept
{
    if (stemsPower <= 0.0)
        return -kFitLimitDb;
    if (crossRe <= 0.0)
        return kFitLimitDb;
    return static_cast<float> (std::clamp (20.0 * std::log10 (stemsPower / crossRe), -static_cast<double> (kFitLimitDb),
                                           static_cast<double> (kFitLimitDb)));
}

/** True when the stems are polarity-inverted relative to the reference. */
inline bool polarityInverted (const DisplayFrame& f) noexcept { return f.correlation < 0.0f; }

/** Short-time spectra of the stem sum, the reference and their null residual, for display.

    Hann-windowed FFT with 75% overlap. The FFT size scales with the sample rate (fftSizeFor), so
    frequency resolution (about 11 Hz) and frame rate (about 43-47 per second) stay the same at
    44.1 to 192 kHz. Each frame is banded to kSpectrumPoints log-spaced points by averaging power
    over 1/6 octave around each point, then smoothed per point with attack/release ballistics in dB.

    Calibration: a full-scale sine reads 0 dB in the raw bin at its frequency (binDb). Banding
    averages power over the band, so tones read lower in the banded output, increasingly so at
    high frequencies where the bands are wider. Stems and reference are treated identically, so
    the delta between them is unaffected.

    Phase: the cross-spectrum S * conj(R) and both power spectra are averaged per bin over time
    (one-pole, kPhaseAveragingMs). Per display point, phase is the angle of the band's summed
    cross-spectrum and coherence is |sum C|^2 / (sum |S|^2 * sum |R|^2). The broadband offset is the
    peak of the averaged cross-correlation (the inverse FFT of the cross-spectrum) within a quarter
    of the FFT size; its sign gives the polarity.

    Runs on a non-realtime thread: prepare() allocates. push() doesn't allocate. */
class SpectrumAnalyzer
{
public:
    /** FFT size at kReferenceSampleRate; other rates scale it to keep the same resolution in Hz. */
    static constexpr std::size_t kReferenceFftSize = 4096;
    static constexpr double kReferenceSampleRate = 48000.0;
    static constexpr std::size_t kMinFftSize = 1024;
    static constexpr std::size_t kMaxFftSize = 32768;
    static constexpr std::size_t kOverlap = 4; ///< hop = FFT size / kOverlap
    static constexpr double kBandOctaves = 1.0 / 6.0;
    static constexpr double kAttackMs = 10.0;
    static constexpr double kReleaseMs = 300.0;
    static constexpr double kPhaseAveragingMs = 250.0;

    enum class Signal { Stems, Reference, Residual };

    SpectrumAnalyzer();

    /** FFT size used at `sampleRate`: the power of two nearest (in log terms) to
        kReferenceFftSize * sampleRate / kReferenceSampleRate, clamped to [kMinFftSize, kMaxFftSize].
        4096 at 44.1/48 kHz, 8192 at 88.2/96 kHz, 16384 at 176.4/192 kHz. */
    static std::size_t fftSizeFor (double sampleRate) noexcept;

    /** Sets the sample rate (and with it the FFT size) and clears all state. Allocates. */
    void prepare (double sampleRate);

    /** Clears the input history and the smoothed levels. */
    void reset() noexcept;

    double sampleRate() const noexcept { return fs; }

    /** Seconds between frames. */
    double hopSeconds() const noexcept { return static_cast<double> (hopLen) / fs; }

    std::size_t fftSize() const noexcept { return fftLen; }
    std::size_t hopSize() const noexcept { return hopLen; }
    std::size_t numBins() const noexcept { return binCount; }

    /** Feeds `n` sample-aligned samples of each signal (any block size). Calls
        `onFrame (const DisplayFrame&)` once per completed hop. Non-finite samples are treated as 0. */
    template <typename OnFrame>
    void push (const float* stems, const float* ref, std::size_t n, OnFrame&& onFrame)
    {
        for (std::size_t i = 0; i < n; ++i)
        {
            stemsHistory[writePos] = sanitize (stems[i]);
            refHistory[writePos] = sanitize (ref[i]);
            writePos = (writePos + 1) & (fftLen - 1);

            if (++samplesSinceHop == hopLen)
            {
                samplesSinceHop = 0;
                analyse();
                onFrame (static_cast<const DisplayFrame&> (frame));
            }
        }
    }

    /** Unbanded, unsmoothed level of FFT bin `bin` in the most recent frame, dBFS. For tests and diagnostics. */
    float binDb (Signal s, std::size_t bin) const noexcept;

    /** Frequency of FFT bin `bin` at the current sample rate. */
    double binHz (std::size_t bin) const noexcept { return static_cast<double> (bin) * fs / static_cast<double> (fftLen); }

private:
    struct Band
    {
        std::size_t firstBin = 0, lastBin = 0; // inclusive range to average, used when lastBin >= firstBin
        double fractionalBin = 0.0;           // otherwise: interpolate power at this fractional bin
        bool aboveNyquist = false;

        bool averaged() const noexcept { return lastBin >= firstBin; }
    };

    /** For a band that interpolates (! averaged()): the lower of the two bins, and in `frac` how far
        towards the next one the band's centre lies. */
    std::size_t interpolationBin (const Band& band, double& frac) const noexcept
    {
        const auto k0 = std::min (static_cast<std::size_t> (band.fractionalBin), binCount - 2);
        frac = band.fractionalBin - static_cast<double> (k0);
        return k0;
    }

    void analyse() noexcept;
    void analysePhase() noexcept;
    float bandPowerDb (const std::vector<float>& power, const Band& band) const noexcept;
    static float powerToDb (float power) noexcept;

    double fs = kReferenceSampleRate;
    std::size_t fftLen = kReferenceFftSize;
    std::size_t hopLen = kReferenceFftSize / kOverlap;
    std::size_t binCount = kReferenceFftSize / 2 + 1;
    Fft fft;
    std::vector<float> window;
    float powerScale = 1.0f; // makes a full-scale sine read 0 dB in its bin

    std::vector<float> stemsHistory, refHistory;
    std::size_t writePos = 0, samplesSinceHop = 0;

    std::vector<float> stemsIn, refIn, residualIn;
    std::vector<Fft::Complex> stemsSpec, refSpec, residualSpec;
    std::vector<float> stemsPower, refPower, residualPower;

    // Phase: per-bin time averages of the cross-spectrum and both power spectra (unscaled).
    std::vector<std::complex<double>> crossAvg;
    std::vector<double> stemsPowAvg, refPowAvg;
    std::vector<Fft::Complex> xcorr; // full-length buffer for the inverse FFT
    double phaseCoeff = 1.0;

    std::array<Band, kSpectrumPoints> bands {};
    float attackCoeff = 1.0f, releaseCoeff = 1.0f;
    DisplayFrame frame;
};
} // namespace sane::analysis

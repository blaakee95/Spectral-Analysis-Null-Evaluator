#pragma once

#include "dsp/analysis/Fft.h"

#include <array>
#include <cmath>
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
    bool refPresent = true;                           ///< false when no sidechain is connected (set by the caller)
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

/** Short-time spectra of the stem sum, the reference and their null residual, for display.

    Fixed configuration: 4096-point Hann-windowed FFT, hop 1024 (75% overlap). Each frame is
    banded to kSpectrumPoints log-spaced points by averaging power over 1/6 octave around each
    point, then smoothed per point with attack/release ballistics in dB.

    Calibration: a full-scale sine reads 0 dB in the raw bin at its frequency (binDb). Banding
    averages power over the band, so tones read lower in the banded output, increasingly so at
    high frequencies where the bands are wider. Stems and reference are treated identically, so
    the delta between them is unaffected.

    Runs on a non-realtime thread: prepare() allocates. push() doesn't allocate. */
class SpectrumAnalyzer
{
public:
    static constexpr std::size_t kFftSize = 4096;
    static constexpr std::size_t kHopSize = 1024;
    static constexpr std::size_t kNumBins = kFftSize / 2 + 1;
    static constexpr double kBandOctaves = 1.0 / 6.0;
    static constexpr double kAttackMs = 10.0;
    static constexpr double kReleaseMs = 300.0;

    enum class Signal { Stems, Reference, Residual };

    SpectrumAnalyzer();

    /** Sets the sample rate and clears all state. */
    void prepare (double sampleRate);

    /** Clears the input history and the smoothed levels. */
    void reset() noexcept;

    double sampleRate() const noexcept { return fs; }

    /** Seconds between frames. */
    double hopSeconds() const noexcept { return static_cast<double> (kHopSize) / fs; }

    /** Feeds `n` sample-aligned samples of each signal (any block size). Calls
        `onFrame (const DisplayFrame&)` once per completed hop. Non-finite samples are treated as 0. */
    template <typename OnFrame>
    void push (const float* stems, const float* ref, std::size_t n, OnFrame&& onFrame)
    {
        for (std::size_t i = 0; i < n; ++i)
        {
            stemsHistory[writePos] = std::isfinite (stems[i]) ? stems[i] : 0.0f;
            refHistory[writePos] = std::isfinite (ref[i]) ? ref[i] : 0.0f;
            writePos = (writePos + 1) & (kFftSize - 1);

            if (++samplesSinceHop == kHopSize)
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
    double binHz (std::size_t bin) const noexcept { return static_cast<double> (bin) * fs / static_cast<double> (kFftSize); }

private:
    struct Band
    {
        std::size_t firstBin = 0, lastBin = 0; // inclusive range to average, used when lastBin >= firstBin
        double fractionalBin = 0.0;           // otherwise: interpolate power at this fractional bin
        bool aboveNyquist = false;
    };

    void analyse() noexcept;
    float bandPowerDb (const std::vector<float>& power, const Band& band) const noexcept;
    static float powerToDb (float power) noexcept;

    double fs = 48000.0;
    Fft fft;
    std::vector<float> window;
    float powerScale = 1.0f; // makes a full-scale sine read 0 dB in its bin

    std::vector<float> stemsHistory, refHistory;
    std::size_t writePos = 0, samplesSinceHop = 0;

    std::vector<float> stemsIn, refIn, residualIn;
    std::vector<Fft::Complex> stemsSpec, refSpec, residualSpec;
    std::vector<float> stemsPower, refPower, residualPower;

    std::array<Band, kSpectrumPoints> bands {};
    float attackCoeff = 1.0f, releaseCoeff = 1.0f;
    DisplayFrame frame;
};
} // namespace sane::analysis

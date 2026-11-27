#pragma once

#include "dsp/analysis/NullResidual.h" // kNullFloorDb

#include <cstddef>
#include <vector>

namespace sane::analysis
{
/** Running sums over sample-aligned stems (s) and reference (r): everything a broadband null
    summary needs, so windows can be combined by adding their sums. */
struct NullSums
{
    double stemsEnergy = 0.0;    ///< sum s^2
    double refEnergy = 0.0;      ///< sum r^2
    double cross = 0.0;          ///< sum s*r
    double residualEnergy = 0.0; ///< sum (s - r)^2, kept directly for precision near a perfect null
    std::size_t samples = 0;

    /** Adds `n` samples of each signal. Non-finite samples count as 0. */
    void add (const float* stems, const float* ref, std::size_t n) noexcept;

    NullSums& operator+= (const NullSums& o) noexcept;
};

/** Below this reference RMS (dBFS) over the summarised span there is no meaningful summary. */
inline constexpr double kSummaryGateDb = -60.0;

/** Broadband comparison of the stems with the reference over one span. See .dev/docs/metrics.md. */
struct NullSummary
{
    bool valid = false;               ///< the reference RMS reached kSummaryGateDb
    double seconds = 0.0;             ///< length of the summarised span
    double referenceDb = 0.0;         ///< reference RMS, dBFS
    double nullDb = 0.0;              ///< residual relative to the reference, as computeNullResidual
    bool offsetValid = false;         ///< the stems correlate positively with the reference (cross > 0)
    double levelOffsetDb = 0.0;       ///< best-fit gain of the stems relative to the reference: 20 log10 (cross / refEnergy)
    double offsetRemovedNullDb = 0.0; ///< the null after dividing the stems by that gain

    // For a single stem (or a few) against the full mix. See .dev/docs/metrics.md, "Stem fit".
    double energyShareDb = 0.0; ///< 10 log10 (stemsEnergy / refEnergy): the stem's share of the mix's energy
    bool fitValid = false;      ///< the stems have signal and correlate positively with the reference (cross > 0)
    double stemFitDb = 0.0;     ///< 20 log10 (stemsEnergy / cross): 0 clean, < 0 part of it is elsewhere, > 0 content the mix lacks
};

/** Derives the summary from `sums`. Results are clamped to kNullFloorDb. */
NullSummary summariseNull (const NullSums& sums, double sampleRate) noexcept;

/** Null summary over the most recent `windowSeconds` of signal. Audio arrives in blocks of
    kBlockSeconds; blocks where both signals are below kSilenceDb (RMS) are skipped, so the
    summary holds its last value through silence (and a stopped transport) instead of decaying.
    prepare() allocates; push() and summary() don't. */
class NullSummaryWindow
{
public:
    static constexpr double kWindowSeconds = 10.0;
    static constexpr double kBlockSeconds = 0.1;
    static constexpr double kSilenceDb = -90.0;

    /** Sizes the window and clears it. Allocates. */
    void prepare (double sampleRate, double windowSeconds = kWindowSeconds);
    void reset() noexcept;

    /** Adds `n` sample-aligned samples of each signal (any count). */
    void push (const float* stems, const float* ref, std::size_t n) noexcept;

    /** Summary over the blocks in the window (a partly filled block is not included). */
    NullSummary summary() const noexcept;

    double sampleRate() const noexcept { return fs; }

private:
    double fs = 0.0;
    std::size_t blockLen = 1;
    NullSums current;
    std::vector<NullSums> blocks; // ring of completed, non-silent blocks
    std::size_t nextBlock = 0, filledBlocks = 0;
};
} // namespace sane::analysis

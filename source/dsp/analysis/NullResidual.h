#pragma once

#include <cstddef>
#include <span>

namespace sane::analysis
{
/** Result of nulling a signal (stem sum) against a reference (master). */
struct NullResult
{
    double referenceRms = 0.0; ///< RMS of the reference signal
    double residualRms  = 0.0; ///< RMS of (signal - reference)
    double residualDb   = 0.0; ///< residual level relative to the reference, in dB (lower is a better null)
};

/** Smallest residualDb reported; used when the null is exact or the reference is silent. */
inline constexpr double kNullFloorDb = -200.0;

/** Subtracts reference from signal sample by sample and measures what is left.
    Both spans are analysed over their common length. */
NullResult computeNullResidual (std::span<const float> signal, std::span<const float> reference) noexcept;
} // namespace sane::analysis

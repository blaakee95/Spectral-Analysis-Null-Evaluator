#pragma once

// Small numeric helpers shared by the analysers and the offline tools.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace sane::analysis
{
inline constexpr double kTwoPi = 6.28318530717958647692;
inline constexpr double kRadToDeg = 57.29577951308232;

/** Periodic Hann window of length `n` (what an FFT analysis wants; its first sample is 0, its last isn't). */
inline std::vector<float> hannWindow (std::size_t n)
{
    std::vector<float> w (n);
    for (std::size_t i = 0; i < n; ++i)
        w[i] = static_cast<float> (0.5 - 0.5 * std::cos (kTwoPi * static_cast<double> (i) / static_cast<double> (n)));
    return w;
}

/** `x`, or 0 when it isn't finite (NaN or Inf from a misbehaving host or plugin upstream). */
inline float sanitize (float x) noexcept { return std::isfinite (x) ? x : 0.0f; }

/** 10 log10 (power), never below `floorDb` (which is also returned for power <= 0 or NaN). */
template <typename T>
T powerToDb (T power, T floorDb) noexcept
{
    return power > T (0) ? std::max (floorDb, T (10) * std::log10 (power)) : floorDb;
}
} // namespace sane::analysis

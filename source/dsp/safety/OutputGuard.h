#pragma once

#include <cmath>
#include <cstddef>

namespace sane::safety
{
/** Default ceiling for guardSamples: 0 dBFS. */
inline constexpr double kDefaultCeiling = 1.0;

/** Makes one block of output safe to send to speakers.
    - NaN and +/-Inf become 0 (silence), so a numerical bug can't blast the monitors.
    - Everything else is hard-clipped to [-ceiling, +ceiling].
    Returns the number of samples that had to be changed (0 means the block was already safe).
    Realtime-safe: no allocation, no locks. Works for float and double buffers. */
template <typename Sample>
std::size_t guardSamples (Sample* data, std::size_t numSamples, Sample ceiling = static_cast<Sample> (kDefaultCeiling)) noexcept
{
    std::size_t changed = 0;
    for (std::size_t i = 0; i < numSamples; ++i)
    {
        const Sample x = data[i];
        Sample y = x;

        if (! std::isfinite (x))
            y = Sample (0);
        else if (x > ceiling)
            y = ceiling;
        else if (x < -ceiling)
            y = -ceiling;

        if (y != x || ! std::isfinite (x))
        {
            data[i] = y;
            ++changed;
        }
    }
    return changed;
}
} // namespace sane::safety

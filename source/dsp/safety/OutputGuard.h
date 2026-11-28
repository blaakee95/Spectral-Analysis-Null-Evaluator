#pragma once

#include <cmath>
#include <cstddef>

namespace sane::safety
{
/** Makes one block of output safe to send on: NaN and +/-Inf become 0 (silence), so non-finite samples
    (from a bug, or from a misbehaving plugin upstream) never reach the host. Every finite sample passes
    through untouched, including overs above 0 dBFS, which are legitimate on a floating-point bus.
    Returns the number of samples that had to be changed (0 means the block was already safe).
    Realtime-safe: no allocation, no locks. Works for float and double buffers. */
template <typename Sample>
std::size_t guardSamples (Sample* data, std::size_t numSamples) noexcept
{
    std::size_t changed = 0;
    for (std::size_t i = 0; i < numSamples; ++i)
    {
        if (! std::isfinite (data[i]))
        {
            data[i] = Sample (0);
            ++changed;
        }
    }
    return changed;
}
} // namespace sane::safety

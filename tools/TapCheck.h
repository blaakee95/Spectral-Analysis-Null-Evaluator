#pragma once

#include "WavFile.h"
#include "testhooks/TapDump.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace sane::tools
{
/** How a plugin's tap dump compares with the audio the host rendered (verification plan, step 1d). */
struct TapCheckResult
{
    std::size_t packets = 0;          ///< packets in the dump
    std::size_t compared = 0;         ///< packets compared against the renders
    std::size_t comparedSamples = 0;
    std::size_t noPosition = 0;       ///< packets without a song position (transport stopped or unknown): not comparable
    std::size_t outside = 0;          ///< packets entirely outside the rendered range (e.g. after the end)
    std::size_t noReference = 0;      ///< packets the plugin received without a sidechain
    std::size_t mismatched = 0;       ///< compared packets with any sample beyond the tolerance
    long long firstMismatchSample = -1;
    double maxStemsDiff = 0.0, maxRefDiff = 0.0;         ///< largest absolute sample difference, mid
    double maxStemsSideDiff = 0.0, maxRefSideDiff = 0.0; ///< ...and side
    std::uint32_t drops = 0;          ///< packets the plugin dropped before analysis (its counter)
    std::uint64_t markedDrops = 0;    ///< the same, summed from the packets' gap marks
    std::size_t gapsChecked = 0;      ///< consecutive packets whose song positions show the gap (or its absence)
    std::size_t gapMismatches = 0;    ///< ...where the jump in song position disagrees with the gap mark
    bool truncated = false;
    double coverage = 0.0;            ///< compared samples / rendered length

    /** Every comparable packet matched, none lacked a reference, and at least `minCoverage` of the render was seen. */
    bool passed (double minCoverage) const noexcept
    {
        return compared > 0 && mismatched == 0 && noReference == 0 && gapMismatches == 0 && coverage >= minCoverage;
    }
};

/** Compares each dumped packet with the mid (mean of the channels) and the side ((L - R) / 2, or
    silence for a mono file) of `stems` and `reference` at the packet's song position. A sample matches
    when it's within `tolerance` of the render. Also checks the
    gap marks: between consecutive packets with song positions, the position must advance by exactly
    (1 + droppedBefore) packets, as it does in a render where the transport runs continuously. */
TapCheckResult checkTap (const testhooks::TapDump& dump, const AudioFile& stems, const AudioFile& reference, double tolerance);

std::string formatTapCheck (const TapCheckResult& r, double tolerance, double minCoverage);
} // namespace sane::tools

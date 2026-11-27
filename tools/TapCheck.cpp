#include "TapCheck.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace sane::tools
{
namespace
{
std::vector<double> mid (const AudioFile& audio)
{
    std::vector<double> out (audio.numFrames(), 0.0);
    if (audio.channels.empty())
        return out;
    const double scale = 1.0 / static_cast<double> (audio.channels.size());
    for (const auto& ch : audio.channels)
        for (std::size_t i = 0; i < out.size(); ++i)
            out[i] += ch[i] * scale;
    return out;
}

std::vector<double> side (const AudioFile& audio)
{
    std::vector<double> out (audio.numFrames(), 0.0);
    if (audio.channels.size() < 2)
        return out;
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = (static_cast<double> (audio.channels[0][i]) - audio.channels[1][i]) * 0.5;
    return out;
}
} // namespace

TapCheckResult checkTap (const testhooks::TapDump& dump, const AudioFile& stems, const AudioFile& reference, double tolerance)
{
    TapCheckResult r;
    r.packets = dump.packets.size();
    r.drops = dump.drops;
    r.truncated = dump.truncated;

    // Gap marks against song positions.
    for (std::size_t k = 0; k < dump.packets.size(); ++k)
    {
        const auto& p = dump.packets[k];
        r.markedDrops += p.droppedBefore;
        if (k == 0 || p.songSamplePos < 0.0 || dump.packets[k - 1].songSamplePos < 0.0)
            continue;
        const double step = p.songSamplePos - dump.packets[k - 1].songSamplePos;
        const double expected = static_cast<double> (p.stems.size()) * (1.0 + p.droppedBefore);
        ++r.gapsChecked;
        if (std::abs (step - expected) > 0.5)
            ++r.gapMismatches;
    }

    const auto s = mid (stems), ref = mid (reference);
    const auto sSide = side (stems), refSide = side (reference);
    const auto frames = static_cast<long long> (std::min (s.size(), ref.size()));

    for (const auto& p : dump.packets)
    {
        if (! p.refPresent)
            ++r.noReference;
        if (p.songSamplePos < 0.0)
        {
            ++r.noPosition;
            continue;
        }
        const long long start = std::llround (p.songSamplePos);
        const auto size = static_cast<long long> (p.stems.size());
        const long long from = std::max (0LL, start), to = std::min (frames, start + size);
        if (from >= to)
        {
            ++r.outside;
            continue;
        }

        bool mismatch = false;
        for (long long t = from; t < to; ++t)
        {
            const auto i = static_cast<std::size_t> (t - start);
            const double ds = std::abs (p.stems[i] - s[static_cast<std::size_t> (t)]);
            const double dr = std::abs (p.ref[i] - ref[static_cast<std::size_t> (t)]);
            const bool haveSide = p.stemsSide.size() == p.stems.size() && p.refSide.size() == p.ref.size();
            const double dss = haveSide ? std::abs (p.stemsSide[i] - sSide[static_cast<std::size_t> (t)]) : 0.0;
            const double drs = haveSide ? std::abs (p.refSide[i] - refSide[static_cast<std::size_t> (t)]) : 0.0;
            r.maxStemsDiff = std::max (r.maxStemsDiff, ds);
            r.maxRefDiff = std::max (r.maxRefDiff, dr);
            r.maxStemsSideDiff = std::max (r.maxStemsSideDiff, dss);
            r.maxRefSideDiff = std::max (r.maxRefSideDiff, drs);
            if (std::max ({ ds, dr, dss, drs }) > tolerance && ! mismatch)
            {
                mismatch = true;
                if (r.firstMismatchSample < 0 || t < r.firstMismatchSample)
                    r.firstMismatchSample = t;
            }
        }
        ++r.compared;
        r.comparedSamples += static_cast<std::size_t> (to - from);
        r.mismatched += mismatch ? 1 : 0;
    }
    r.coverage = frames > 0 ? static_cast<double> (r.comparedSamples) / static_cast<double> (frames) : 0.0;
    return r;
}

std::string formatTapCheck (const TapCheckResult& r, double tolerance, double minCoverage)
{
    const auto db = [] (double x) { return x > 0.0 ? 20.0 * std::log10 (x) : -999.0; };
    char buf[512];
    std::string out;
    std::snprintf (buf, sizeof (buf), "%s: %zu packets, %zu compared (%.1f%% of the render), %zu mismatched\n",
                   r.passed (minCoverage) ? "MATCH" : "MISMATCH", r.packets, r.compared, 100.0 * r.coverage, r.mismatched);
    out += buf;
    std::snprintf (buf, sizeof (buf), "  largest difference, mid:  stems %.3g (%.1f dBFS), reference %.3g (%.1f dBFS); tolerance %.3g\n",
                   r.maxStemsDiff, db (r.maxStemsDiff), r.maxRefDiff, db (r.maxRefDiff), tolerance);
    out += buf;
    std::snprintf (buf, sizeof (buf), "  largest difference, side: stems %.3g (%.1f dBFS), reference %.3g (%.1f dBFS)\n", r.maxStemsSideDiff,
                   db (r.maxStemsSideDiff), r.maxRefSideDiff, db (r.maxRefSideDiff));
    out += buf;
    std::snprintf (buf, sizeof (buf), "  dropped before analysis: %u; without song position: %zu; outside the render: %zu; without reference: %zu%s\n",
                   r.drops, r.noPosition, r.outside, r.noReference, r.truncated ? "; dump truncated" : "");
    out += buf;
    std::snprintf (buf, sizeof (buf), "  gap marks: %llu dropped packets marked; %zu steps checked against song positions, %zu wrong\n",
                   static_cast<unsigned long long> (r.markedDrops), r.gapsChecked, r.gapMismatches);
    out += buf;
    if (r.firstMismatchSample >= 0)
    {
        std::snprintf (buf, sizeof (buf), "  first mismatch at song sample %lld\n", r.firstMismatchSample);
        out += buf;
    }
    if (r.coverage < minCoverage)
    {
        std::snprintf (buf, sizeof (buf), "  coverage below %.0f%%\n", 100.0 * minCoverage);
        out += buf;
    }
    return out;
}
} // namespace sane::tools

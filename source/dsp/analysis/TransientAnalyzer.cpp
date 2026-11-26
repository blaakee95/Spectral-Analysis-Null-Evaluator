#include "dsp/analysis/TransientAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace sane::analysis
{
void TransientAnalyzer::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    blockLen = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (fs * kBlockMs * 0.001)));
    releaseFactor = std::exp (-blockSeconds() / (kReleaseMs * 0.001));
    reset();
}

void TransientAnalyzer::reset() noexcept
{
    accStemsPeak = accRefPeak = 0.0f;
    accStemsEnergy = accRefEnergy = 0.0;
    accCount = 0;
    stemsEnv = refEnv = 0.0;
    ring.fill (BlockStats {});
    current = 0;
    lastOnset = 0;
    haveOnset = false;
    numPending = 0;
}

void TransientAnalyzer::detectOnset() noexcept
{
    const float now = ring[current % kRing].refEnvDb;
    if (now < kOnsetMinDb)
        return;
    if (haveOnset && current - lastOnset < static_cast<std::uint64_t> (kOnsetHoldoffMs))
        return;
    if (current < static_cast<std::uint64_t> (kPreEchoStartMs)) // not enough history yet
        return;

    float lowest = now;
    for (int b = 1; b <= kOnsetWindowMs; ++b)
        lowest = std::min (lowest, ring[(current - static_cast<std::uint64_t> (b)) % kRing].refEnvDb);
    if (now - lowest < kOnsetRiseDb)
        return;

    lastOnset = current;
    haveOnset = true;
    if (numPending < kMaxPending)
        pending[numPending++] = current;
}

bool TransientAnalyzer::computeOnset (std::uint64_t onset, OnsetEvent& out) const noexcept
{
    float stemsPeak = 0.0f, refPeak = 0.0f;
    for (int b = 0; b < kAttackMs; ++b)
    {
        const BlockStats& st = ring[(onset + static_cast<std::uint64_t> (b)) % kRing];
        stemsPeak = std::max (stemsPeak, st.stemsPeak);
        refPeak = std::max (refPeak, st.refPeak);
    }

    double stemsEnergy = 0.0, refEnergy = 0.0;
    std::size_t samples = 0;
    for (int b = kPreEchoEndMs + 1; b <= kPreEchoStartMs; ++b)
    {
        const BlockStats& st = ring[(onset - static_cast<std::uint64_t> (b)) % kRing];
        stemsEnergy += st.stemsEnergy;
        refEnergy += st.refEnergy;
        samples += blockLen;
    }

    out.block = onset;
    out.timeSeconds = static_cast<double> (onset) * blockSeconds();
    out.refPeakDb = toDb (refPeak);
    out.attackDeltaDb = toDb (stemsPeak) - toDb (refPeak);

    const double meanS = stemsEnergy / static_cast<double> (samples);
    const double meanR = refEnergy / static_cast<double> (samples);
    const float sDb = toDb (std::sqrt (meanS));
    const float rDb = toDb (std::sqrt (meanR));
    out.preEchoDb = (sDb < kGateDb && rDb < kGateDb) ? 0.0f : sDb - rDb;
    return true;
}
} // namespace sane::analysis

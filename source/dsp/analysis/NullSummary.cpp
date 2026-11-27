#include "dsp/analysis/NullSummary.h"

#include "dsp/analysis/NullResidual.h"

#include <algorithm>
#include <cmath>

namespace sane::analysis
{
namespace
{
double ratioDb (double powerRatio) noexcept
{
    return powerRatio > 0.0 ? std::max (kNullFloorDb, 10.0 * std::log10 (powerRatio)) : kNullFloorDb;
}
} // namespace

void NullSums::add (const float* stems, const float* ref, std::size_t n) noexcept
{
    for (std::size_t i = 0; i < n; ++i)
    {
        const double s = std::isfinite (stems[i]) ? stems[i] : 0.0;
        const double r = std::isfinite (ref[i]) ? ref[i] : 0.0;
        stemsEnergy += s * s;
        refEnergy += r * r;
        cross += s * r;
        residualEnergy += (s - r) * (s - r);
    }
    samples += n;
}

NullSums& NullSums::operator+= (const NullSums& o) noexcept
{
    stemsEnergy += o.stemsEnergy;
    refEnergy += o.refEnergy;
    cross += o.cross;
    residualEnergy += o.residualEnergy;
    samples += o.samples;
    return *this;
}

NullSummary summariseNull (const NullSums& sums, double sampleRate) noexcept
{
    NullSummary out;
    if (sums.samples == 0 || sampleRate <= 0.0)
        return out;

    out.seconds = static_cast<double> (sums.samples) / sampleRate;
    out.referenceDb = ratioDb (sums.refEnergy / static_cast<double> (sums.samples));
    out.valid = out.referenceDb >= kSummaryGateDb;
    if (sums.refEnergy <= 0.0)
        return out;

    out.nullDb = ratioDb (sums.residualEnergy / sums.refEnergy);
    out.energyShareDb = ratioDb (sums.stemsEnergy / sums.refEnergy);

    // Stem fit: the stems relative to their own content in the reference. With r = s + o (o the rest),
    // cross = stemsEnergy + sum s*o, so the ratio departs from 1 only where s correlates with the rest.
    if (sums.cross > 0.0 && sums.stemsEnergy > 0.0)
    {
        out.fitValid = true;
        out.stemFitDb = 20.0 * std::log10 (sums.stemsEnergy / sums.cross);
    }

    // Best-fit gain g = cross / refEnergy minimises sum (s - g r)^2. Removing it leaves
    // sum (s / g - r)^2 = stemsEnergy * refEnergy^2 / cross^2 - refEnergy, so relative to the
    // reference: stemsEnergy * refEnergy / cross^2 - 1 (i.e. 1 / rho^2 - 1, rho the correlation).
    if (sums.cross > 0.0)
    {
        out.offsetValid = true;
        out.levelOffsetDb = 20.0 * std::log10 (sums.cross / sums.refEnergy);
        out.offsetRemovedNullDb = ratioDb (sums.stemsEnergy * sums.refEnergy / (sums.cross * sums.cross) - 1.0);
    }
    return out;
}

void NullSummaryWindow::prepare (double sampleRate, double windowSeconds)
{
    fs = sampleRate;
    blockLen = std::max<std::size_t> (1, static_cast<std::size_t> (std::llround (sampleRate * kBlockSeconds)));
    const auto numBlocks = static_cast<std::size_t> (std::ceil (std::max (windowSeconds, kBlockSeconds) / kBlockSeconds - 1e-9));
    blocks.assign (numBlocks, NullSums {});
    reset();
}

void NullSummaryWindow::reset() noexcept
{
    current = NullSums {};
    nextBlock = 0;
    filledBlocks = 0;
}

void NullSummaryWindow::push (const float* stems, const float* ref, std::size_t n) noexcept
{
    if (blocks.empty())
        return;
    const double silence = std::pow (10.0, kSilenceDb / 10.0) * static_cast<double> (blockLen);
    while (n > 0)
    {
        const std::size_t take = std::min (n, blockLen - current.samples);
        current.add (stems, ref, take);
        stems += take;
        ref += take;
        n -= take;
        if (current.samples == blockLen)
        {
            if (current.stemsEnergy >= silence || current.refEnergy >= silence)
            {
                blocks[nextBlock] = current;
                nextBlock = (nextBlock + 1) % blocks.size();
                filledBlocks = std::min (filledBlocks + 1, blocks.size());
            }
            current = NullSums {};
        }
    }
}

NullSummary NullSummaryWindow::summary() const noexcept
{
    // Re-summed on each call (at most a few hundred blocks) rather than kept as a running
    // total, so rounding errors can't build up over a long session.
    NullSums total;
    for (std::size_t i = 0; i < filledBlocks; ++i)
        total += blocks[i];
    return summariseNull (total, fs);
}
} // namespace sane::analysis

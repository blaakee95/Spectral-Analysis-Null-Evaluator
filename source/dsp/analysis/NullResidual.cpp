#include "dsp/analysis/NullResidual.h"

#include <algorithm>
#include <cmath>

namespace sane::analysis
{
NullResult computeNullResidual (std::span<const float> signal, std::span<const float> reference) noexcept
{
    const std::size_t n = std::min (signal.size(), reference.size());

    NullResult result;
    if (n == 0)
    {
        result.residualDb = kNullFloorDb;
        return result;
    }

    double refSumSq = 0.0;
    double resSumSq = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const double ref = reference[i];
        const double res = static_cast<double> (signal[i]) - ref;
        refSumSq += ref * ref;
        resSumSq += res * res;
    }

    result.referenceRms = std::sqrt (refSumSq / static_cast<double> (n));
    result.residualRms  = std::sqrt (resSumSq / static_cast<double> (n));

    if (result.referenceRms <= 0.0 || result.residualRms <= 0.0)
        result.residualDb = kNullFloorDb;
    else
        result.residualDb = std::max (kNullFloorDb, 20.0 * std::log10 (result.residualRms / result.referenceRms));

    return result;
}
} // namespace sane::analysis

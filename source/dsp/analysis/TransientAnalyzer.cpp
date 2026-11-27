#include "dsp/analysis/TransientAnalyzer.h"

#include "dsp/analysis/SpectrumAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace sane::analysis
{
std::size_t TransientAnalyzer::fluxFftSize (double sampleRate) noexcept
{
    return std::max<std::size_t> (256, SpectrumAnalyzer::fftSizeFor (sampleRate) / 4);
}

void TransientAnalyzer::prepare (double sampleRate)
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;
    blockLen = std::max<std::size_t> (1, static_cast<std::size_t> (std::lround (fs * kBlockMs * 0.001)));
    releaseFactor = std::exp (-blockSeconds() / (kReleaseMs * 0.001));

    fluxLen = fluxFftSize (fs);
    fluxBins = fluxLen / 2 + 1;
    fluxFft = Fft (fluxLen);
    refHistory.assign (fluxLen, 0.0f);
    stemsHistory.assign (fluxLen, 0.0f);
    fluxIn.assign (fluxLen, 0.0f);
    fluxInStems.assign (fluxLen, 0.0f);
    fluxWindow.resize (fluxLen);
    double windowSum = 0.0;
    for (std::size_t i = 0; i < fluxLen; ++i)
    {
        fluxWindow[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * 3.14159265358979323846 * static_cast<double> (i) / static_cast<double> (fluxLen)));
        windowSum += fluxWindow[i];
    }
    magScale = static_cast<float> (2.0 / windowSum);
    fluxSpec.assign (fluxBins, {});
    fluxSpecStems.assign (fluxBins, {});
    logMag.assign (fluxBins * (kFluxLagFrames + 1), 0.0f);
    logMagStems.assign (fluxBins * (kFluxLagFrames + 1), 0.0f);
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

    std::fill (refHistory.begin(), refHistory.end(), 0.0f);
    std::fill (stemsHistory.begin(), stemsHistory.end(), 0.0f);
    historyPos = 0;
    std::fill (logMag.begin(), logMag.end(), 0.0f);
    std::fill (logMagStems.begin(), logMagStems.end(), 0.0f);
    frameCount = 0;
    flux.fill (0.0f);
    fluxStems.fill (0.0f);
    fluxBlock.fill (0);
    lastCandidate = 0;
    haveCandidate = false;
    lastOnset = 0;
    haveOnset = false;
    numPending = 0;
}

float TransientAnalyzer::spectralFlux (const std::vector<Fft::Complex>& spec, std::vector<float>& levels, std::vector<float>& ring) noexcept
{
    const std::size_t slots = kFluxLagFrames + 1;
    float* now = &ring[(frameCount % slots) * fluxBins];
    const float* lagged = &ring[((frameCount + 1) % slots) * fluxBins]; // kFluxLagFrames frames ago, max-filtered

    // Rise of each bin against the lagged frame, then store this frame max-filtered over +-1 bin.
    double sum = 0.0;
    for (std::size_t k = 0; k < fluxBins; ++k)
    {
        const float level = static_cast<float> (std::log10 (1.0 + kFluxLambda * magScale * std::abs (spec[k])));
        if (frameCount >= static_cast<std::size_t> (kFluxLagFrames))
            sum += std::max (0.0f, level - lagged[k]);
        levels[k] = level;
    }
    for (std::size_t k = 0; k < fluxBins; ++k)
    {
        const float lo = levels[k > 0 ? k - 1 : 0], hi = levels[k + 1 < fluxBins ? k + 1 : k];
        now[k] = std::max ({ lo, levels[k], hi });
    }
    return static_cast<float> (sum / static_cast<double> (fluxBins));
}

void TransientAnalyzer::fluxFrame() noexcept
{
    // The last fluxLen samples of each signal, oldest first (historyPos is the oldest). Both in one FFT.
    for (std::size_t i = 0; i < fluxLen; ++i)
    {
        const std::size_t h = (historyPos + i) & (fluxLen - 1);
        fluxIn[i] = refHistory[h] * fluxWindow[i];
        fluxInStems[i] = stemsHistory[h] * fluxWindow[i];
    }
    fluxFft.forwardTwoReal (fluxIn.data(), fluxInStems.data(), fluxSpec.data(), fluxSpecStems.data());

    // The reference's flux finds the hits; the stems', the same measure, says whether they carry them.
    const float refFlux = spectralFlux (fluxSpec, fluxIn, logMag);
    const float stemsFlux = spectralFlux (fluxSpecStems, fluxInStems, logMagStems);
    const std::size_t frame = frameCount++;
    flux[frame % kFluxFrames] = refFlux;
    fluxStems[frame % kFluxFrames] = stemsFlux;
    fluxBlock[frame % kFluxFrames] = current;

    // Is the previous frame a peak of the detection function?
    if (frame < 1)
        return;
    const std::size_t k = frame - 1;
    const float dk = flux[k % kFluxFrames];
    if (! (dk > flux[frame % kFluxFrames]))
        return;
    constexpr std::size_t hopMs = static_cast<std::size_t> (kFluxHopBlocks * kBlockMs);
    const std::size_t peakFrames = static_cast<std::size_t> (kFluxPeakWindowMs) / hopMs;
    const std::size_t medianFrames = std::min<std::size_t> (static_cast<std::size_t> (kFluxMedianMs) / hopMs, k);
    for (std::size_t j = 1; j <= std::min (peakFrames, k); ++j)
        if (flux[(k - j) % kFluxFrames] > dk)
            return;
    // Threshold: the median of the recent flux (how busy the music is), scaled, plus a margin. A median
    // rather than a mean, so a hit just before (a flam) doesn't raise it.
    float median = 0.0f;
    if (medianFrames > 0)
    {
        std::array<float, kFluxFrames> recent {};
        for (std::size_t j = 1; j <= medianFrames; ++j)
            recent[j - 1] = flux[(k - j) % kFluxFrames];
        const auto mid = recent.begin() + static_cast<std::ptrdiff_t> (medianFrames / 2);
        std::nth_element (recent.begin(), mid, recent.begin() + static_cast<std::ptrdiff_t> (medianFrames));
        median = *mid;
    }
    if (dk < kFluxRatio * median + kFluxDelta)
        return;

    const std::uint64_t block = fluxBlock[k % kFluxFrames];
    if (haveCandidate && block - lastCandidate < static_cast<std::uint64_t> (kMinGapMs))
        return;
    lastCandidate = block;
    haveCandidate = true;
    if (numPending < kMaxPending)
    {
        // How much of the hit's spectral rise the stems have too: their largest flux around the peak
        // frame, against the reference's.
        float stems = 0.0f;
        for (std::size_t j = k > 0 ? k - 1 : 0; j <= k + 1; ++j)
            stems = std::max (stems, fluxStems[j % kFluxFrames]);
        pendingStems[numPending] = std::min (kStemsHitMax, stems / dk);
        pending[numPending++] = block;
    }
}

bool TransientAnalyzer::computeOnset (std::uint64_t candidate, float stemsHit, OnsetEvent& out) noexcept
{
    constexpr auto back = static_cast<std::uint64_t> (kSearchBackMs), ahead = static_cast<std::uint64_t> (kSearchAheadMs);
    if (candidate < back + static_cast<std::uint64_t> (kPreEchoStartMs) + 1)
        return false; // not enough history yet
    const auto at = [this] (std::uint64_t b) -> const BlockStats& { return ring[b % kRing]; };

    // Floor: the envelope's lowest block before the candidate (the latest, if several).
    std::uint64_t floorBlock = candidate - back;
    for (std::uint64_t b = candidate - back; b <= candidate; ++b)
        if (at (b).refEnvDb <= at (floorBlock).refEnvDb)
            floorBlock = b;

    // Peak: the highest block peak from the floor to kSearchAheadMs after the candidate.
    std::uint64_t peak = floorBlock;
    for (std::uint64_t b = floorBlock; b <= candidate + ahead; ++b)
        if (at (b).refPeak > at (peak).refPeak)
            peak = b;
    if (toDb (at (peak).refPeak) < kOnsetMinDb)
        return false;

    // Onset: where the rise reaches kOnsetFraction of the way from the floor to the peak.
    std::uint64_t onset = candidate;
    const float floorDb = at (floorBlock).refEnvDb;
    if (toDb (at (peak).refPeak) - floorDb >= kMinRiseDb)
    {
        const double floorAmp = std::pow (10.0, floorDb / 20.0);
        // The attack must also clear what the background reached just before the trough, or the walk
        // below runs back through background that bobs above a low threshold.
        double background = 0.0;
        for (std::uint64_t b = floorBlock - static_cast<std::uint64_t> (kBackgroundMs); b <= floorBlock; ++b)
            background = std::max (background, static_cast<double> (at (b).refPeak));
        const double level = std::min (static_cast<double> (at (peak).refPeak),
                                       std::max (floorAmp + kOnsetFraction * (at (peak).refPeak - floorAmp), background));
        // The last crossing before the peak: in a dense mix the background bobs above the level well
        // before the hit, so the first crossing would be early. Walking back, dips shorter than
        // kDipToleranceMs are stepped over: a low tone's block peaks dip at its zero crossings.
        onset = peak;
        std::uint64_t b = peak;
        while (b > floorBlock)
        {
            std::uint64_t back = 1;
            while (back <= static_cast<std::uint64_t> (kDipToleranceMs) && b - back > floorBlock && at (b - back).refPeak < level)
                ++back;
            if (back > static_cast<std::uint64_t> (kDipToleranceMs) || b - back <= floorBlock || at (b - back).refPeak < level)
                break;
            b -= back;
            onset = b;
        }
    }
    else if (peak < candidate)
    {
        // Masked: no clear rise in the broadband envelope. Keep the detection's time and its peak.
        peak = candidate;
        for (std::uint64_t b = candidate; b <= candidate + ahead; ++b)
            if (at (b).refPeak > at (peak).refPeak)
                peak = b;
    }

    if (haveOnset && onset < lastOnset + static_cast<std::uint64_t> (kMinGapMs))
        return false; // the same hit, found twice
    lastOnset = onset;
    haveOnset = true;

    float stemsPeak = 0.0f, refPeak = 0.0f;
    for (std::uint64_t b = onset; b <= peak + static_cast<std::uint64_t> (kPeakMarginMs); ++b)
    {
        stemsPeak = std::max (stemsPeak, at (b).stemsPeak);
        refPeak = std::max (refPeak, at (b).refPeak);
    }

    double stemsEnergy = 0.0, refEnergy = 0.0;
    std::size_t samples = 0;
    for (int b = kPreEchoEndMs + 1; b <= kPreEchoStartMs; ++b)
    {
        const BlockStats& st = at (onset - static_cast<std::uint64_t> (b));
        stemsEnergy += st.stemsEnergy;
        refEnergy += st.refEnergy;
        samples += blockLen;
    }

    out.block = onset;
    out.peakBlock = peak;
    out.stemsHit = stemsHit;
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

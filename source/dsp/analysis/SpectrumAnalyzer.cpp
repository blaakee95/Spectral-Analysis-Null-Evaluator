#include "dsp/analysis/SpectrumAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace sane::analysis
{
SpectrumAnalyzer::SpectrumAnalyzer()
    : fft (kReferenceFftSize)
{
    prepare (fs);
}

std::size_t SpectrumAnalyzer::fftSizeFor (double sampleRate) noexcept
{
    if (! (sampleRate > 0.0))
        return kReferenceFftSize;
    const double ideal = static_cast<double> (kReferenceFftSize) * sampleRate / kReferenceSampleRate;
    std::size_t size = kMinFftSize;
    while (size < kMaxFftSize && std::abs (std::log2 (static_cast<double> (size * 2) / ideal)) < std::abs (std::log2 (static_cast<double> (size) / ideal)))
        size *= 2;
    return size;
}

void SpectrumAnalyzer::prepare (double sampleRate)
{
    fs = sampleRate > 0.0 ? sampleRate : kReferenceSampleRate;
    fftLen = fftSizeFor (fs);
    hopLen = fftLen / kOverlap;
    binCount = fftLen / 2 + 1;
    if (fft.size() != fftLen)
        fft = Fft (fftLen);
    frame.hopSeconds = static_cast<float> (hopSeconds());
    frame.sampleRate = static_cast<float> (fs);

    // Periodic Hann window. A sine of amplitude A peaks at A * sum(w) / 2 in its bin.
    constexpr double kTwoPi = 6.28318530717958647692;
    window.resize (fftLen);
    double windowSum = 0.0;
    for (std::size_t i = 0; i < fftLen; ++i)
    {
        window[i] = static_cast<float> (0.5 - 0.5 * std::cos (kTwoPi * static_cast<double> (i) / static_cast<double> (fftLen)));
        windowSum += window[i];
    }
    const double ampScale = 2.0 / windowSum;
    powerScale = static_cast<float> (ampScale * ampScale);

    stemsHistory.assign (fftLen, 0.0f);
    refHistory.assign (fftLen, 0.0f);
    stemsIn.assign (fftLen, 0.0f);
    refIn.assign (fftLen, 0.0f);
    residualIn.assign (fftLen, 0.0f);
    stemsSpec.assign (binCount, {});
    refSpec.assign (binCount, {});
    residualSpec.assign (binCount, {});
    stemsPower.assign (binCount, 0.0f);
    refPower.assign (binCount, 0.0f);
    residualPower.assign (binCount, 0.0f);
    crossAvg.assign (binCount, {});
    stemsPowAvg.assign (binCount, 0.0);
    refPowAvg.assign (binCount, 0.0);
    xcorr.assign (fftLen, {});

    // Bands: 1/6 octave around each display point.
    const double nyquist = fs * 0.5;
    const double binWidth = fs / static_cast<double> (fftLen);
    const double halfBand = std::pow (2.0, kBandOctaves * 0.5);
    for (std::size_t i = 0; i < kSpectrumPoints; ++i)
    {
        Band& b = bands[i];
        const double centre = spectrumPointHz (i);
        b = Band {};
        b.aboveNyquist = centre >= nyquist;
        if (b.aboveNyquist)
            continue;

        const double lo = centre / halfBand / binWidth;
        const double hi = std::min (centre * halfBand, nyquist) / binWidth;
        const auto first = static_cast<std::size_t> (std::ceil (lo));
        const auto last = static_cast<std::size_t> (std::floor (hi));
        if (last >= first + 1) // at least two bins in the band: average them
        {
            b.firstBin = first;
            b.lastBin = std::min (last, binCount - 1);
        }
        else // band narrower than the bin spacing: interpolate at the centre frequency
        {
            b.firstBin = 1;
            b.lastBin = 0;
            b.fractionalBin = centre / binWidth;
        }
    }

    // One-pole ballistics per frame: coefficient = 1 - exp(-hop / tau).
    const double hop = hopSeconds();
    attackCoeff = static_cast<float> (1.0 - std::exp (-hop / (kAttackMs * 0.001)));
    releaseCoeff = static_cast<float> (1.0 - std::exp (-hop / (kReleaseMs * 0.001)));
    phaseCoeff = 1.0 - std::exp (-hop / (kPhaseAveragingMs * 0.001));

    reset();
}

void SpectrumAnalyzer::reset() noexcept
{
    std::fill (stemsHistory.begin(), stemsHistory.end(), 0.0f);
    std::fill (refHistory.begin(), refHistory.end(), 0.0f);
    writePos = 0;
    samplesSinceHop = 0;
    frame.stemsDb.fill (kSpectrumFloorDb);
    frame.refDb.fill (kSpectrumFloorDb);
    frame.residualDb.fill (kSpectrumFloorDb);
    frame.phaseDeg.fill (0.0f);
    frame.coherence.fill (0.0f);
    frame.lagSamples = 0;
    frame.correlation = 0.0f;
    std::fill (crossAvg.begin(), crossAvg.end(), std::complex<double> {});
    std::fill (stemsPowAvg.begin(), stemsPowAvg.end(), 0.0);
    std::fill (refPowAvg.begin(), refPowAvg.end(), 0.0);
}

float SpectrumAnalyzer::powerToDb (float power) noexcept
{
    if (! (power > 0.0f))
        return kSpectrumFloorDb;
    return std::max (kSpectrumFloorDb, 10.0f * std::log10 (power));
}

float SpectrumAnalyzer::bandPowerDb (const std::vector<float>& power, const Band& band) const noexcept
{
    if (band.aboveNyquist)
        return kSpectrumFloorDb;

    if (band.lastBin >= band.firstBin)
    {
        double sum = 0.0;
        for (std::size_t k = band.firstBin; k <= band.lastBin; ++k)
            sum += power[k];
        return powerToDb (static_cast<float> (sum / static_cast<double> (band.lastBin - band.firstBin + 1)));
    }

    const auto k0 = std::min (static_cast<std::size_t> (band.fractionalBin), binCount - 2);
    const auto frac = static_cast<float> (band.fractionalBin - static_cast<double> (k0));
    return powerToDb (power[k0] + frac * (power[k0 + 1] - power[k0]));
}

float SpectrumAnalyzer::binDb (Signal s, std::size_t bin) const noexcept
{
    if (bin >= binCount)
        return kSpectrumFloorDb;
    switch (s)
    {
        case Signal::Stems: return powerToDb (stemsPower[bin]);
        case Signal::Reference: return powerToDb (refPower[bin]);
        case Signal::Residual: return powerToDb (residualPower[bin]);
    }
    return kSpectrumFloorDb;
}

void SpectrumAnalyzer::analyse() noexcept
{
    // writePos is the oldest sample, so the window runs from there.
    for (std::size_t i = 0; i < fftLen; ++i)
    {
        const std::size_t idx = (writePos + i) & (fftLen - 1);
        const float w = window[i];
        const float s = stemsHistory[idx];
        const float r = refHistory[idx];
        stemsIn[i] = w * s;
        refIn[i] = w * r;
        residualIn[i] = w * (s - r); // exactly 0 when the inputs match
    }

    fft.forwardTwoReal (stemsIn.data(), refIn.data(), stemsSpec.data(), refSpec.data());
    fft.forwardReal (residualIn.data(), residualSpec.data());

    for (std::size_t k = 0; k < binCount; ++k)
    {
        // DC and Nyquist appear once in a real spectrum, not twice, so halve their scaling.
        const float scale = (k == 0 || k == binCount - 1) ? powerScale * 0.25f : powerScale;
        stemsPower[k] = std::norm (stemsSpec[k]) * scale;
        refPower[k] = std::norm (refSpec[k]) * scale;
        residualPower[k] = std::norm (residualSpec[k]) * scale;
    }

    const auto smooth = [this] (float& current, float target) noexcept {
        const float coeff = target > current ? attackCoeff : releaseCoeff;
        current += coeff * (target - current);
    };

    for (std::size_t i = 0; i < kSpectrumPoints; ++i)
    {
        smooth (frame.stemsDb[i], bandPowerDb (stemsPower, bands[i]));
        smooth (frame.refDb[i], bandPowerDb (refPower, bands[i]));
        smooth (frame.residualDb[i], bandPowerDb (residualPower, bands[i]));
    }

    analysePhase();
}

void SpectrumAnalyzer::analysePhase() noexcept
{
    // Per-bin time averages. Scaling is irrelevant: phase and coherence are ratios.
    const double a = phaseCoeff;
    for (std::size_t k = 0; k < binCount; ++k)
    {
        const std::complex<double> s (stemsSpec[k]);
        const std::complex<double> r (refSpec[k]);
        crossAvg[k] += a * (s * std::conj (r) - crossAvg[k]);
        stemsPowAvg[k] += a * (std::norm (s) - stemsPowAvg[k]);
        refPowAvg[k] += a * (std::norm (r) - refPowAvg[k]);
    }

    // Per display point: sum over the band (or interpolate between the two nearest bins).
    constexpr double kRadToDeg = 57.29577951308232;
    for (std::size_t i = 0; i < kSpectrumPoints; ++i)
    {
        const Band& b = bands[i];
        const bool silent = frame.stemsDb[i] < kDeltaGateDb && frame.refDb[i] < kDeltaGateDb;
        if (b.aboveNyquist || silent)
        {
            frame.phaseDeg[i] = 0.0f;
            frame.coherence[i] = 0.0f;
            frame.fitDb[i] = 0.0f;
            continue;
        }

        std::complex<double> c;
        double ss = 0.0, rr = 0.0;
        if (b.lastBin >= b.firstBin)
        {
            for (std::size_t k = b.firstBin; k <= b.lastBin; ++k)
            {
                c += crossAvg[k];
                ss += stemsPowAvg[k];
                rr += refPowAvg[k];
            }
        }
        else
        {
            const auto k0 = std::min (static_cast<std::size_t> (b.fractionalBin), binCount - 2);
            const double frac = b.fractionalBin - static_cast<double> (k0);
            c = crossAvg[k0] + frac * (crossAvg[k0 + 1] - crossAvg[k0]);
            ss = stemsPowAvg[k0] + frac * (stemsPowAvg[k0 + 1] - stemsPowAvg[k0]);
            rr = refPowAvg[k0] + frac * (refPowAvg[k0 + 1] - refPowAvg[k0]);
        }

        const double denom = ss * rr;
        frame.coherence[i] = denom > 0.0 ? static_cast<float> (std::min (1.0, std::norm (c) / denom)) : 0.0f;
        frame.phaseDeg[i] = static_cast<float> (std::arg (c) * kRadToDeg);
        frame.fitDb[i] = stemFitDb (ss, c.real());
    }

    // Broadband offset: inverse FFT of the averaged cross-spectrum is the cross-correlation
    // c[tau] = sum_t s[t + tau] * r[t], so a positive peak lag means the stems are late.
    // Inverse via conj(FFT(conj(X))) / N, with X filled out to full length by Hermitian symmetry.
    const std::size_t n = fftLen;
    double totalS = 0.0, totalR = 0.0;
    for (std::size_t k = 0; k < binCount; ++k)
    {
        const double weight = (k == 0 || k == binCount - 1) ? 1.0 : 2.0; // each inner bin appears twice in the full spectrum
        totalS += weight * stemsPowAvg[k];
        totalR += weight * refPowAvg[k];
        xcorr[k] = std::conj (Fft::Complex (crossAvg[k]));
        if (k > 0 && k < binCount - 1)
            xcorr[n - k] = Fft::Complex (crossAvg[k]); // conj of conj(X[k])
    }
    fft.forward (xcorr.data());

    const auto maxLag = static_cast<std::ptrdiff_t> (n / 4);
    double best = 0.0;
    std::ptrdiff_t bestLag = 0;
    for (std::ptrdiff_t lag = -maxLag; lag <= maxLag; ++lag)
    {
        const std::size_t idx = static_cast<std::size_t> ((lag + static_cast<std::ptrdiff_t> (n)) % static_cast<std::ptrdiff_t> (n));
        const double v = xcorr[idx].real(); // conj of a real value is itself
        if (std::abs (v) > std::abs (best))
        {
            best = v;
            bestLag = lag;
        }
    }

    // Parseval: sum over the full spectrum of |S|^2 = n * sum over time of (w s)^2, and the
    // unnormalised inverse FFT above is n * c[tau], so the n's cancel against sqrt(totalS * totalR).
    const double norm = std::sqrt (totalS * totalR);
    frame.lagSamples = static_cast<int> (bestLag);
    frame.correlation = norm > 0.0 ? static_cast<float> (std::clamp (best / norm, -1.0, 1.0)) : 0.0f;
}
} // namespace sane::analysis

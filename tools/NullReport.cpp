#include "NullReport.h"

#include "dsp/analysis/DspMath.h"
#include "dsp/analysis/Fft.h"
#include "dsp/analysis/NullSummary.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "dsp/analysis/TransientAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace sane::tools
{
namespace
{
std::vector<float> mid (const AudioFile& audio, std::size_t frames)
{
    std::vector<float> out (frames, 0.0f);
    const float scale = 1.0f / static_cast<float> (audio.channels.size());
    for (const auto& ch : audio.channels)
        for (std::size_t i = 0; i < frames; ++i)
            out[i] += ch[i] * scale;
    return out;
}

double toDb (double power) { return power > 0.0 ? 10.0 * std::log10 (power) : analysis::kSpectrumFloorDb; }

/** The report's octave bands: centres from 31.25 Hz, doubling, below 20 kHz. */
template <typename F>
void forEachOctaveBand (F&& f)
{
    for (double centre = 31.25; centre < 20000.0; centre *= 2.0)
        f (centre);
}

/** True when `hz` lies in the octave band around `centre` and below Nyquist. */
bool inOctaveBand (double hz, double centre, double sampleRate)
{
    return hz >= centre / std::sqrt (2.0) && hz < centre * std::sqrt (2.0) && hz < sampleRate * 0.5;
}

/** Lag (in samples) maximising the correlation of `s` against `r`, from a handful of chunks spread across the file. */
void estimateLag (const std::vector<float>& s, const std::vector<float>& r, int maxLag, int& lag, double& correlation)
{
    const std::size_t n = std::min (s.size(), r.size());
    const auto margin = static_cast<std::size_t> (maxLag);
    lag = 0;
    correlation = 0.0;
    if (n <= 2 * margin + 1)
        return;

    constexpr std::size_t kChunk = 32768, kChunks = 8;
    const std::size_t usable = n - 2 * margin;
    const std::size_t chunk = std::min (kChunk, usable);
    const std::size_t numChunks = usable >= kChunk * kChunks ? kChunks : 1;

    std::vector<std::size_t> starts;
    for (std::size_t c = 0; c < numChunks; ++c)
        starts.push_back (margin + (usable - chunk) * c / std::max<std::size_t> (1, numChunks - 1));

    double energyS = 0.0, energyR = 0.0;
    for (std::size_t st : starts)
        for (std::size_t t = st; t < st + chunk; ++t)
        {
            energyS += static_cast<double> (s[t]) * s[t];
            energyR += static_cast<double> (r[t]) * r[t];
        }
    if (energyS <= 0.0 || energyR <= 0.0)
        return;

    double best = 0.0;
    for (int l = -maxLag; l <= maxLag; ++l)
    {
        double sum = 0.0;
        for (std::size_t st : starts)
            for (std::size_t t = st; t < st + chunk; ++t)
                sum += static_cast<double> (s[static_cast<std::size_t> (static_cast<std::ptrdiff_t> (t) + l)]) * r[t];
        if (std::abs (sum) > std::abs (best))
        {
            best = sum;
            lag = l;
        }
    }
    correlation = best / std::sqrt (energyS * energyR);
}

/** Long-term stem fit per octave band: sum |S|^2 / Re(sum S conj R) over the band's bins, from a
    Hann-windowed STFT (half overlap) over the whole file. The window and overlap cancel in the ratio. */
std::vector<BandFit> fitBands (const std::vector<float>& s, const std::vector<float>& r, double sampleRate)
{
    const std::size_t size = analysis::SpectrumAnalyzer::fftSizeFor (sampleRate);
    const std::size_t hop = size / 2, bins = size / 2 + 1;
    analysis::Fft fft (size);
    const std::vector<float> window = analysis::hannWindow (size);
    std::vector<float> bufS (size), bufR (size);
    std::vector<analysis::Fft::Complex> specS (bins), specR (bins);
    std::vector<double> cross (bins, 0.0), powS (bins, 0.0), powR (bins, 0.0);

    const std::size_t n = std::min (s.size(), r.size());
    std::size_t frames = 0;
    for (std::size_t start = 0; start + size <= n; start += hop, ++frames)
    {
        for (std::size_t i = 0; i < size; ++i)
        {
            bufS[i] = s[start + i] * window[i];
            bufR[i] = r[start + i] * window[i];
        }
        fft.forwardTwoReal (bufS.data(), bufR.data(), specS.data(), specR.data());
        for (std::size_t k = 0; k < bins; ++k)
        {
            const std::complex<double> a (specS[k].real(), specS[k].imag()), b (specR[k].real(), specR[k].imag());
            cross[k] += (a * std::conj (b)).real();
            powS[k] += std::norm (a);
            powR[k] += std::norm (b);
        }
    }

    // The stems count as absent from a band below either gate: relative to the reference there, or
    // in absolute level (mean power per frame, calibrated so a full-scale sine reads 0 dBFS).
    constexpr double kMinRelativePower = 1e-10; // -100 dB
    constexpr double kMinAbsoluteDb = -110.0;
    double windowSum = 0.0;
    for (float w : window)
        windowSum += w;
    const double calibration = frames > 0 ? (2.0 / windowSum) * (2.0 / windowSum) / static_cast<double> (frames) : 0.0;
    std::vector<BandFit> out;
    forEachOctaveBand ([&] (double centre) {
        double c = 0.0, ps = 0.0, pr = 0.0;
        std::size_t count = 0;
        for (std::size_t k = 1; k < bins; ++k)
        {
            const double hz = static_cast<double> (k) * sampleRate / static_cast<double> (size);
            if (inOctaveBand (hz, centre, sampleRate))
            {
                c += cross[k];
                ps += powS[k];
                pr += powR[k];
                ++count;
            }
        }
        if (count == 0)
            return;
        BandFit f;
        f.centreHz = centre;
        f.valid = ps > 0.0 && ps >= kMinRelativePower * pr && toDb (ps * calibration) >= kMinAbsoluteDb && c > 0.0;
        f.fitDb = f.valid ? 20.0 * std::log10 (ps / c) : 0.0;
        if (f.valid)
        {
            // Whatever else the reference holds (rest = |R - S|^2) is uncorrelated with the stems only on
            // average: over K independent bin-frames it leaves a random term in the cross sum with standard
            // deviation sqrt (ps * rest / 2K). Hann-windowed neighbouring bins and half-overlapping frames
            // are not independent; K = bins x frames / 2 matches the scatter measured on noise within
            // about 25% (.dev/docs/metrics.md, "Stem fit").
            const double rest = std::max (0.0, pr - 2.0 * c + ps);
            const double k = std::max (1.0, static_cast<double> (count) * static_cast<double> (frames) / 2.0);
            const double relError = std::sqrt (rest / (2.0 * k * ps)) / (c / ps);
            f.uncertaintyDb = 20.0 * std::log10 (1.0 + relError);
        }
        out.push_back (f);
    });
    return out;
}

std::string timestamp (double seconds)
{
    char buf[32];
    const int m = static_cast<int> (seconds / 60.0);
    std::snprintf (buf, sizeof (buf), "%d:%04.1f", m, seconds - 60.0 * m);
    return buf;
}
/** The broadband figures: best-fit gain and the null without it, the same as the plugin's summary
    readout, and for a single stem, its energy share and stem fit. */
void summariseBroadband (const std::vector<float>& s, const std::vector<float>& r, double sampleRate, NullReport& report)
{
    analysis::NullSums sums;
    sums.add (s.data(), r.data(), s.size());
    const auto summary = analysis::summariseNull (sums, sampleRate);
    report.gainDb = summary.offsetValid ? summary.levelOffsetDb : 0.0;
    report.gainCorrectedNullDb = summary.offsetValid ? summary.offsetRemovedNullDb : summary.nullDb;
    report.energyShareDb = summary.energyShareDb;
    report.stemFitValid = summary.valid && summary.fitValid;
    report.stemFitDb = report.stemFitValid ? summary.stemFitDb : 0.0;
}

/** The broadband null of each channel over the first `n` frames, and of the mids (`s`, `r`) when there's more than one. */
void channelNulls (const AudioFile& stems, const AudioFile& reference, const std::vector<float>& s, const std::vector<float>& r,
                   std::size_t n, NullReport& report)
{
    const std::size_t common = std::min (stems.channels.size(), reference.channels.size());
    for (std::size_t c = 0; c < common; ++c)
    {
        report.channelNames.push_back (common == 2 ? (c == 0 ? "L" : "R") : "ch" + std::to_string (c + 1));
        report.channelNulls.push_back (analysis::computeNullResidual (std::span<const float> (stems.channels[c].data(), n),
                                                                      std::span<const float> (reference.channels[c].data(), n)));
    }
    if (common > 1)
    {
        report.channelNames.push_back ("mid");
        report.channelNulls.push_back (analysis::computeNullResidual (s, r));
    }
}

/** Long-term octave-band levels, residual depth and phase, from the same analysis the editor shows. */
void spectralBands (const std::vector<float>& s, const std::vector<float>& r, double sampleRate, NullReport& report)
{
    std::array<double, analysis::kSpectrumPoints> powS {}, powR {}, powRes {};
    std::array<double, analysis::kSpectrumPoints> phaseRe {}, phaseIm {}, cohSum {}, cohCount {};
    analysis::SpectrumAnalyzer analyzer;
    analyzer.prepare (sampleRate);
    std::size_t frames = 0;
    analyzer.push (s.data(), r.data(), s.size(), [&] (const analysis::DisplayFrame& f) {
        for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        {
            powS[i] += std::pow (10.0, f.stemsDb[i] / 10.0);
            powR[i] += std::pow (10.0, f.refDb[i] / 10.0);
            powRes[i] += std::pow (10.0, f.residualDb[i] / 10.0);
            if (f.coherence[i] > 0.0f) // 0 only where both signals are silent
            {
                const double rad = f.phaseDeg[i] / analysis::kRadToDeg;
                phaseRe[i] += f.coherence[i] * std::cos (rad);
                phaseIm[i] += f.coherence[i] * std::sin (rad);
                cohSum[i] += f.coherence[i];
                cohCount[i] += 1.0;
            }
        }
        ++frames;
    });

    forEachOctaveBand ([&] (double centre) {
        double bs = 0.0, br = 0.0, bres = 0.0, pre = 0.0, pim = 0.0, csum = 0.0, ccount = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        {
            if (inOctaveBand (analysis::spectrumPointHz (i), centre, sampleRate))
            {
                bs += powS[i];
                br += powR[i];
                bres += powRes[i];
                pre += phaseRe[i];
                pim += phaseIm[i];
                csum += cohSum[i];
                ccount += cohCount[i];
                ++count;
            }
        }
        if (count == 0 || frames == 0)
            return;
        BandDelta b;
        b.centreHz = centre;
        b.referenceDb = toDb (br / static_cast<double> (count * frames));
        b.levelDeltaDb = toDb (bs) - toDb (br);
        b.residualDepthDb = toDb (bres) - toDb (br);
        report.bands.push_back (b);

        BandPhase ph;
        ph.centreHz = centre;
        ph.phaseDeg = (pre != 0.0 || pim != 0.0) ? std::atan2 (pim, pre) * analysis::kRadToDeg : 0.0;
        ph.coherence = ccount > 0.0 ? csum / ccount : 0.0;
        report.phaseBands.push_back (ph);
    });
}

/** Onsets in the reference and how the stems' attacks compare: the count, the medians and the softest.
    Measured after removing report.gainDb, so a broadband level offset doesn't read as transient
    damage; summariseBroadband must have run. */
void onsets (const std::vector<float>& s, const std::vector<float>& r, double sampleRate, const NullReportOptions& options,
             NullReport& report)
{
    analysis::TransientAnalyzer transients;
    transients.prepare (sampleRate);
    std::vector<OnsetSummary> found;
    // A pre-echo of exactly 0 means both signals were silent (gated): keep it 0.
    transients.push (s.data(), r.data(), s.size(), [] (const analysis::EnvelopeBlock&) {}, [&] (const analysis::OnsetEvent& e) {
        const double preEcho = e.preEchoDb == 0.0f ? 0.0 : e.preEchoDb - report.gainDb;
        found.push_back ({ e.timeSeconds, e.attackDeltaDb - report.gainDb, preEcho, e.refPeakDb });
    });
    report.onsetCount = found.size();
    if (found.empty())
        return;
    const auto median = [&] (auto member) {
        std::vector<double> v;
        for (const auto& o : found)
            v.push_back (o.*member);
        std::nth_element (v.begin(), v.begin() + static_cast<std::ptrdiff_t> (v.size() / 2), v.end());
        return v[v.size() / 2];
    };
    report.medianAttackDeltaDb = median (&OnsetSummary::attackDeltaDb);
    report.medianPreEchoDb = median (&OnsetSummary::preEchoDb);
    std::sort (found.begin(), found.end(), [] (const OnsetSummary& a, const OnsetSummary& b) { return a.attackDeltaDb < b.attackDeltaDb; });
    found.resize (std::min (found.size(), options.numSoftestOnsets));
    report.softestOnsets = std::move (found);
}

/** The windows with the worst broadband null, worst first, skipping those quieter than options.windowGateDb. */
void worstWindows (const std::vector<float>& s, const std::vector<float>& r, double sampleRate, const NullReportOptions& options,
                   NullReport& report)
{
    const std::size_t n = s.size();
    const auto window = static_cast<std::size_t> (options.windowSeconds * sampleRate);
    std::vector<NullWindow> windows;
    for (std::size_t start = 0; window > 0 && start + window <= n; start += window)
    {
        const auto res = analysis::computeNullResidual (std::span<const float> (s.data() + start, window),
                                                        std::span<const float> (r.data() + start, window));
        const double refDb = res.referenceRms > 0.0 ? 20.0 * std::log10 (res.referenceRms) : analysis::kNullFloorDb;
        if (refDb < options.windowGateDb)
            continue;
        windows.push_back ({ static_cast<double> (start) / sampleRate, res.residualDb, refDb });
    }
    std::sort (windows.begin(), windows.end(), [] (const NullWindow& a, const NullWindow& b) { return a.residualDb > b.residualDb; });
    windows.resize (std::min (windows.size(), options.numWorstWindows));
    report.worstWindows = std::move (windows);
}
} // namespace

bool analyseNull (const AudioFile& stems, const AudioFile& reference, const NullReportOptions& options, NullReport& report,
                  std::string& error)
{
    if (stems.channels.empty() || reference.channels.empty())
    {
        error = "empty input";
        return false;
    }
    if (stems.sampleRate != reference.sampleRate)
    {
        error = "sample rates differ: " + std::to_string (stems.sampleRate) + " vs " + std::to_string (reference.sampleRate);
        return false;
    }

    report = NullReport {};
    report.sampleRate = stems.sampleRate;
    report.stemsFrames = stems.numFrames();
    report.referenceFrames = reference.numFrames();
    const std::size_t n = std::min (report.stemsFrames, report.referenceFrames);
    report.comparedFrames = n;

    // Everything but the per-channel nulls compares the mids, over the common length.
    const auto s = mid (stems, n);
    const auto r = mid (reference, n);
    const double fs = stems.sampleRate;

    estimateLag (s, r, options.maxLagSamples, report.lagSamples, report.lagCorrelation);
    report.polarityInverted = report.lagCorrelation < 0.0;
    summariseBroadband (s, r, fs, report);
    report.fitBands = fitBands (s, r, fs);
    channelNulls (stems, reference, s, r, n, report);
    spectralBands (s, r, fs, report);
    onsets (s, r, fs, options, report); // after summariseBroadband: uses report.gainDb
    worstWindows (s, r, fs, options, report);
    return true;
}

std::string formatReport (const NullReport& rep)
{
    std::ostringstream o;
    char buf[160];

    std::snprintf (buf, sizeof (buf), "Sample rate      %.0f Hz\n", rep.sampleRate);
    o << buf;
    std::snprintf (buf, sizeof (buf), "Length           stems %.2f s, reference %.2f s, compared %.2f s\n",
                   rep.stemsFrames / rep.sampleRate, rep.referenceFrames / rep.sampleRate, rep.comparedFrames / rep.sampleRate);
    o << buf;
    std::snprintf (buf, sizeof (buf), "Alignment        %+d samples (correlation %.4f)%s\n", rep.lagSamples, rep.lagCorrelation,
                   rep.lagSamples != 0 ? "  <-- stems and reference are offset" : "");
    o << buf;
    std::snprintf (buf, sizeof (buf), "Polarity         %s\n", rep.polarityInverted ? "INVERTED  <-- stems are polarity-flipped" : "normal");
    o << buf;
    std::snprintf (buf, sizeof (buf), "Best-fit gain    %+.3f dB (stems relative to reference)\n", rep.gainDb);
    o << buf;
    std::snprintf (buf, sizeof (buf), "Null after gain  %.2f dB (mid, with the best-fit gain removed)\n", rep.gainCorrectedNullDb);
    o << buf;
    std::snprintf (buf, sizeof (buf), "Energy share     %+.2f dB (stems energy relative to reference)\n", rep.energyShareDb);
    o << buf;
    if (rep.stemFitValid)
        std::snprintf (buf, sizeof (buf), "Stem fit         %+.2f dB (stems relative to their content in the reference)\n\n", rep.stemFitDb);
    else
        std::snprintf (buf, sizeof (buf), "Stem fit         --\n\n");
    o << buf;

    o << "Broadband null (residual relative to reference)\n";
    for (std::size_t i = 0; i < rep.channelNames.size(); ++i)
    {
        std::snprintf (buf, sizeof (buf), "  %-4s %8.2f dB\n", rep.channelNames[i].c_str(), rep.channelNulls[i].residualDb);
        o << buf;
    }

    o << "\nOctave bands (long-term, mid)\n";
    o << "  centre     ref dBFS   level delta   null depth     phase   coherence    stem fit\n";
    for (std::size_t i = 0; i < rep.bands.size(); ++i)
    {
        const auto& b = rep.bands[i];
        const BandPhase ph = i < rep.phaseBands.size() ? rep.phaseBands[i] : BandPhase {};
        BandFit fit;
        for (const auto& f : rep.fitBands)
            if (f.centreHz == b.centreHz)
                fit = f;
        char fitText[40];
        if (fit.valid)
            std::snprintf (fitText, sizeof (fitText), "%+8.2f dB  +/-%.2f", fit.fitDb, fit.uncertaintyDb);
        else
            std::snprintf (fitText, sizeof (fitText), "%8s", "--");
        char centre[16];
        if (b.centreHz >= 1000.0)
            std::snprintf (centre, sizeof (centre), "%5.1fk", b.centreHz / 1000.0);
        else
            std::snprintf (centre, sizeof (centre), "%5.0f ", b.centreHz);
        std::snprintf (buf, sizeof (buf), "  %s   %9.1f   %+9.2f dB   %8.1f dB   %+6.1f deg   %6.3f   %s\n", centre, b.referenceDb, b.levelDeltaDb,
                       b.residualDepthDb, ph.phaseDeg, ph.coherence, fitText);
        o << buf;
    }

    o << "\nTransients (onsets in the reference; differences after removing the best-fit gain)\n";
    std::snprintf (buf, sizeof (buf), "  %zu onsets, median attack difference %+.2f dB, median pre-echo %+.2f dB\n", rep.onsetCount,
                   rep.medianAttackDeltaDb, rep.medianPreEchoDb);
    o << buf;
    if (! rep.softestOnsets.empty())
        o << "  Softest stems attacks:\n";
    for (const auto& on : rep.softestOnsets)
    {
        std::snprintf (buf, sizeof (buf), "    %-8s  attack %+6.2f dB   pre-echo %+6.2f dB   ref peak %6.1f dBFS\n", timestamp (on.timeSeconds).c_str(),
                       on.attackDeltaDb, on.preEchoDb, on.refPeakDb);
        o << buf;
    }

    o << "\nWorst 1-second windows (mid)\n";
    if (rep.worstWindows.empty())
        o << "  (none above the gate)\n";
    for (const auto& w : rep.worstWindows)
    {
        std::snprintf (buf, sizeof (buf), "  %-8s  null %7.2f dB   ref %6.1f dBFS\n", timestamp (w.startSeconds).c_str(), w.residualDb, w.referenceDb);
        o << buf;
    }
    return o.str();
}

std::string formatReportJson (const NullReport& rep)
{
    std::ostringstream o;
    o.precision (6);
    o << "{\n";
    o << "  \"sampleRate\": " << rep.sampleRate << ",\n";
    o << "  \"stemsFrames\": " << rep.stemsFrames << ", \"referenceFrames\": " << rep.referenceFrames
      << ", \"comparedFrames\": " << rep.comparedFrames << ",\n";
    o << "  \"lagSamples\": " << rep.lagSamples << ", \"lagCorrelation\": " << rep.lagCorrelation
      << ", \"polarityInverted\": " << (rep.polarityInverted ? "true" : "false") << ",\n";
    o << "  \"gainDb\": " << rep.gainDb << ", \"gainCorrectedNullDb\": " << rep.gainCorrectedNullDb << ",\n";
    o << "  \"energyShareDb\": " << rep.energyShareDb << ", \"stemFitDb\": ";
    if (rep.stemFitValid)
        o << rep.stemFitDb;
    else
        o << "null";
    o << ",\n";
    o << "  \"broadbandNullDb\": {";
    for (std::size_t i = 0; i < rep.channelNames.size(); ++i)
        o << (i ? ", " : " ") << "\"" << rep.channelNames[i] << "\": " << rep.channelNulls[i].residualDb;
    o << " },\n  \"bands\": [\n";
    for (std::size_t i = 0; i < rep.bands.size(); ++i)
    {
        const auto& b = rep.bands[i];
        o << "    { \"centreHz\": " << b.centreHz << ", \"referenceDb\": " << b.referenceDb << ", \"levelDeltaDb\": " << b.levelDeltaDb
          << ", \"residualDepthDb\": " << b.residualDepthDb << " }" << (i + 1 < rep.bands.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"worstWindows\": [\n";
    for (std::size_t i = 0; i < rep.worstWindows.size(); ++i)
    {
        const auto& w = rep.worstWindows[i];
        o << "    { \"startSeconds\": " << w.startSeconds << ", \"residualDb\": " << w.residualDb << ", \"referenceDb\": " << w.referenceDb
          << " }" << (i + 1 < rep.worstWindows.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"phaseBands\": [\n";
    for (std::size_t i = 0; i < rep.phaseBands.size(); ++i)
    {
        const auto& p = rep.phaseBands[i];
        o << "    { \"centreHz\": " << p.centreHz << ", \"phaseDeg\": " << p.phaseDeg << ", \"coherence\": " << p.coherence << " }"
          << (i + 1 < rep.phaseBands.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"fitBands\": [\n";
    for (std::size_t i = 0; i < rep.fitBands.size(); ++i)
    {
        const auto& f = rep.fitBands[i];
        o << "    { \"centreHz\": " << f.centreHz << ", \"fitDb\": ";
        if (f.valid)
            o << f.fitDb << ", \"uncertaintyDb\": " << f.uncertaintyDb;
        else
            o << "null, \"uncertaintyDb\": null";
        o << " }" << (i + 1 < rep.fitBands.size() ? "," : "") << "\n";
    }
    o << "  ],\n  \"onsetCount\": " << rep.onsetCount << ", \"medianAttackDeltaDb\": " << rep.medianAttackDeltaDb
      << ", \"medianPreEchoDb\": " << rep.medianPreEchoDb << ",\n  \"softestOnsets\": [\n";
    for (std::size_t i = 0; i < rep.softestOnsets.size(); ++i)
    {
        const auto& on = rep.softestOnsets[i];
        o << "    { \"timeSeconds\": " << on.timeSeconds << ", \"attackDeltaDb\": " << on.attackDeltaDb << ", \"preEchoDb\": " << on.preEchoDb
          << ", \"refPeakDb\": " << on.refPeakDb << " }" << (i + 1 < rep.softestOnsets.size() ? "," : "") << "\n";
    }
    o << "  ]\n}\n";
    return o.str();
}

IdentityResult compareIdentical (const AudioFile& a, const AudioFile& b)
{
    IdentityResult r;
    if (a.sampleRate != b.sampleRate)
        r.shapeMismatch = "sample rates differ";
    else if (a.channels.size() != b.channels.size())
        r.shapeMismatch = "channel counts differ";
    else if (a.numFrames() != b.numFrames())
        r.shapeMismatch = "lengths differ (" + std::to_string (a.numFrames()) + " vs " + std::to_string (b.numFrames()) + " frames)";
    r.sameShape = r.shapeMismatch.empty();
    if (! r.sameShape)
        return r;

    bool first = true;
    for (std::size_t c = 0; c < a.channels.size(); ++c)
        for (std::size_t i = 0; i < a.numFrames(); ++i)
        {
            const double d = std::abs (static_cast<double> (a.channels[c][i]) - b.channels[c][i]);
            if (d != 0.0)
            {
                ++r.differingSamples;
                r.maxDifference = std::max (r.maxDifference, d);
                if (first || i < r.firstDifferenceFrame)
                    r.firstDifferenceFrame = i;
                first = false;
            }
        }
    return r;
}
} // namespace sane::tools

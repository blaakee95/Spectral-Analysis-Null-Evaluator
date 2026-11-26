#include "NullReport.h"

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

std::string timestamp (double seconds)
{
    char buf[32];
    const int m = static_cast<int> (seconds / 60.0);
    std::snprintf (buf, sizeof (buf), "%d:%04.1f", m, seconds - 60.0 * m);
    return buf;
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

    const auto s = mid (stems, n);
    const auto r = mid (reference, n);

    estimateLag (s, r, options.maxLagSamples, report.lagSamples, report.lagCorrelation);
    report.polarityInverted = report.lagCorrelation < 0.0;

    double sr = 0.0, rr = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        sr += static_cast<double> (s[i]) * r[i];
        rr += static_cast<double> (r[i]) * r[i];
    }
    report.gainDb = (sr > 0.0 && rr > 0.0) ? 20.0 * std::log10 (sr / rr) : 0.0;
    {
        const double g = (sr > 0.0 && rr > 0.0) ? sr / rr : 1.0;
        std::vector<float> corrected (n);
        for (std::size_t i = 0; i < n; ++i)
            corrected[i] = static_cast<float> (s[i] / g);
        report.gainCorrectedNullDb = analysis::computeNullResidual (corrected, r).residualDb;
    }

    // Broadband null, per channel and mid.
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

    // Long-term octave-band levels from the same analysis the editor shows.
    std::array<double, analysis::kSpectrumPoints> powS {}, powR {}, powRes {};
    std::array<double, analysis::kSpectrumPoints> phaseRe {}, phaseIm {}, cohSum {}, cohCount {};
    analysis::SpectrumAnalyzer analyzer;
    analyzer.prepare (stems.sampleRate);
    std::size_t frames = 0;
    analyzer.push (s.data(), r.data(), n, [&] (const analysis::DisplayFrame& f) {
        for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        {
            powS[i] += std::pow (10.0, f.stemsDb[i] / 10.0);
            powR[i] += std::pow (10.0, f.refDb[i] / 10.0);
            powRes[i] += std::pow (10.0, f.residualDb[i] / 10.0);
            if (f.coherence[i] > 0.0f) // 0 only where both signals are silent
            {
                const double rad = f.phaseDeg[i] / 57.29577951308232;
                phaseRe[i] += f.coherence[i] * std::cos (rad);
                phaseIm[i] += f.coherence[i] * std::sin (rad);
                cohSum[i] += f.coherence[i];
                cohCount[i] += 1.0;
            }
        }
        ++frames;
    });

    for (double centre = 31.25; centre < 20000.0; centre *= 2.0)
    {
        double bs = 0.0, br = 0.0, bres = 0.0, pre = 0.0, pim = 0.0, csum = 0.0, ccount = 0.0;
        std::size_t count = 0;
        for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        {
            const double hz = analysis::spectrumPointHz (i);
            if (hz >= centre / std::sqrt (2.0) && hz < centre * std::sqrt (2.0) && hz < stems.sampleRate * 0.5)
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
            continue;
        BandDelta b;
        b.centreHz = centre;
        b.referenceDb = toDb (br / static_cast<double> (count * frames));
        b.levelDeltaDb = toDb (bs) - toDb (br);
        b.residualDepthDb = toDb (bres) - toDb (br);
        report.bands.push_back (b);

        BandPhase ph;
        ph.centreHz = centre;
        ph.phaseDeg = (pre != 0.0 || pim != 0.0) ? std::atan2 (pim, pre) * 57.29577951308232 : 0.0;
        ph.coherence = ccount > 0.0 ? csum / ccount : 0.0;
        report.phaseBands.push_back (ph);
    }

    // Transients: onsets in the reference and how the stems' attacks compare.
    {
        analysis::TransientAnalyzer transients;
        transients.prepare (stems.sampleRate);
        std::vector<OnsetSummary> onsets;
        // Measured after removing the best-fit gain, so a broadband level offset doesn't read as
        // transient damage. A pre-echo of exactly 0 means both signals were silent (gated): keep it 0.
        transients.push (s.data(), r.data(), n, [] (const analysis::EnvelopeBlock&) {}, [&] (const analysis::OnsetEvent& e) {
            const double preEcho = e.preEchoDb == 0.0f ? 0.0 : e.preEchoDb - report.gainDb;
            onsets.push_back ({ e.timeSeconds, e.attackDeltaDb - report.gainDb, preEcho, e.refPeakDb });
        });
        report.onsetCount = onsets.size();
        if (! onsets.empty())
        {
            const auto median = [&] (auto member) {
                std::vector<double> v;
                for (const auto& o : onsets)
                    v.push_back (o.*member);
                std::nth_element (v.begin(), v.begin() + static_cast<std::ptrdiff_t> (v.size() / 2), v.end());
                return v[v.size() / 2];
            };
            report.medianAttackDeltaDb = median (&OnsetSummary::attackDeltaDb);
            report.medianPreEchoDb = median (&OnsetSummary::preEchoDb);
            std::sort (onsets.begin(), onsets.end(), [] (const OnsetSummary& a, const OnsetSummary& b) { return a.attackDeltaDb < b.attackDeltaDb; });
            onsets.resize (std::min (onsets.size(), options.numSoftestOnsets));
            report.softestOnsets = std::move (onsets);
        }
    }

    // Worst windows by broadband null.
    const auto window = static_cast<std::size_t> (options.windowSeconds * stems.sampleRate);
    std::vector<NullWindow> windows;
    for (std::size_t start = 0; window > 0 && start + window <= n; start += window)
    {
        const auto res = analysis::computeNullResidual (std::span<const float> (s.data() + start, window),
                                                        std::span<const float> (r.data() + start, window));
        const double refDb = res.referenceRms > 0.0 ? 20.0 * std::log10 (res.referenceRms) : analysis::kNullFloorDb;
        if (refDb < options.windowGateDb)
            continue;
        windows.push_back ({ static_cast<double> (start) / stems.sampleRate, res.residualDb, refDb });
    }
    std::sort (windows.begin(), windows.end(), [] (const NullWindow& a, const NullWindow& b) { return a.residualDb > b.residualDb; });
    windows.resize (std::min (windows.size(), options.numWorstWindows));
    report.worstWindows = std::move (windows);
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
    std::snprintf (buf, sizeof (buf), "Null after gain  %.2f dB (mid, with the best-fit gain removed)\n\n", rep.gainCorrectedNullDb);
    o << buf;

    o << "Broadband null (residual relative to reference)\n";
    for (std::size_t i = 0; i < rep.channelNames.size(); ++i)
    {
        std::snprintf (buf, sizeof (buf), "  %-4s %8.2f dB\n", rep.channelNames[i].c_str(), rep.channelNulls[i].residualDb);
        o << buf;
    }

    o << "\nOctave bands (long-term, mid)\n";
    o << "  centre     ref dBFS   level delta   null depth     phase   coherence\n";
    for (std::size_t i = 0; i < rep.bands.size(); ++i)
    {
        const auto& b = rep.bands[i];
        const BandPhase ph = i < rep.phaseBands.size() ? rep.phaseBands[i] : BandPhase {};
        char centre[16];
        if (b.centreHz >= 1000.0)
            std::snprintf (centre, sizeof (centre), "%5.1fk", b.centreHz / 1000.0);
        else
            std::snprintf (centre, sizeof (centre), "%5.0f ", b.centreHz);
        std::snprintf (buf, sizeof (buf), "  %s   %9.1f   %+9.2f dB   %8.1f dB   %+6.1f deg   %6.3f\n", centre, b.referenceDb, b.levelDeltaDb,
                       b.residualDepthDb, ph.phaseDeg, ph.coherence);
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

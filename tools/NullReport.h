#pragma once

#include "WavFile.h"
#include "dsp/analysis/NullResidual.h"

#include <cstddef>
#include <string>
#include <vector>

namespace sane::tools
{
/** Long-term level difference in one octave band. */
struct BandDelta
{
    double centreHz = 0.0;
    double referenceDb = 0.0;    ///< reference level in the band (dBFS, banded as in the display)
    double levelDeltaDb = 0.0;   ///< stems - reference, long-term power average
    double residualDepthDb = 0.0; ///< null residual relative to the reference (lower is better)
};

/** Long-term phase relationship in one octave band. */
struct BandPhase
{
    double centreHz = 0.0;
    double phaseDeg = 0.0;  ///< coherence-weighted mean phase of the stems relative to the reference
    double coherence = 0.0; ///< mean coherence where there was signal (0..1)
};

/** Long-term stem fit in one octave band: the stems relative to their own content in the reference
    there, sum |S|^2 / Re(sum S conj R) over the band's bins. See .dev/docs/metrics.md ("Stem fit"). */
struct BandFit
{
    double centreHz = 0.0;
    bool valid = false;   ///< the stems have signal in the band and correlate positively with the reference
    double fitDb = 0.0;   ///< 0 dB clean; negative: part of the stems' content is elsewhere; positive: content the reference lacks
    double uncertaintyDb = 0.0; ///< about one standard error of fitDb, from how much of the band is the stems (see metrics.md)
};

/** One onset in the reference and how the stems' attack compares. */
struct OnsetSummary
{
    double timeSeconds = 0.0;
    double attackDeltaDb = 0.0; ///< after removing the best-fit gain; negative: the stems' attack is softer
    double preEchoDb = 0.0;     ///< after removing the best-fit gain; positive: the stems have energy just before the onset
    double refPeakDb = 0.0;
};

/** One analysis window with a poor null. */
struct NullWindow
{
    double startSeconds = 0.0;
    double residualDb = 0.0; ///< broadband null residual in the window, relative to the reference
    double referenceDb = 0.0; ///< reference RMS in the window, dBFS
};

/** Offline comparison of a stem-sum render against its reference. */
struct NullReport
{
    double sampleRate = 0.0;
    std::size_t stemsFrames = 0, referenceFrames = 0, comparedFrames = 0;

    int lagSamples = 0;            ///< positive: the stems are late relative to the reference
    double lagCorrelation = 0.0;   ///< signed normalised correlation at that lag (1 = identical, -1 = inverted)
    bool polarityInverted = false; ///< lagCorrelation < 0
    double gainDb = 0.0;           ///< best-fit gain of the stems relative to the reference
    double gainCorrectedNullDb = 0.0; ///< broadband null (mid) after removing that gain: what's left besides a level offset

    // For a single stem or a subset of stems compared against the full mix (see metrics.md, "Stem fit").
    double energyShareDb = 0.0; ///< 10 log10 (sum s^2 / sum r^2): the stems' energy relative to the reference
    bool stemFitValid = false;  ///< the stems have signal and correlate positively with the reference
    double stemFitDb = 0.0;     ///< 20 log10 (sum s^2 / sum s*r): the stems relative to their own content in the reference

    std::vector<std::string> channelNames;                ///< e.g. "L", "R", "mid"
    std::vector<analysis::NullResult> channelNulls;       ///< broadband null, whole file, per channel
    std::vector<BandDelta> bands;                         ///< octave bands, 31.5 Hz .. 16 kHz
    std::vector<NullWindow> worstWindows;                 ///< worst 1-second windows, worst first
    std::vector<BandPhase> phaseBands;                    ///< octave bands, as `bands`
    std::vector<BandFit> fitBands;                        ///< octave bands, as `bands`

    std::size_t onsetCount = 0;           ///< onsets detected in the reference (TransientAnalyzer)
    double medianAttackDeltaDb = 0.0;     ///< median over all onsets
    double medianPreEchoDb = 0.0;
    std::vector<OnsetSummary> softestOnsets; ///< the onsets with the softest stems attacks, softest first
};

struct NullReportOptions
{
    int maxLagSamples = 256;        ///< search range for the alignment estimate
    double windowSeconds = 1.0;     ///< length of the windows ranked in worstWindows
    std::size_t numWorstWindows = 5;
    double windowGateDb = -60.0;    ///< windows whose reference is quieter than this are not ranked
    std::size_t numSoftestOnsets = 5;
};

/** Compares `stems` against `reference` over their common length. Both must have the same sample
    rate (returns false and sets `error` otherwise). Multichannel files are compared per channel
    and as mid (mean of all channels); the spectral and windowed figures use mid. */
bool analyseNull (const AudioFile& stems, const AudioFile& reference, const NullReportOptions& options, NullReport& report,
                  std::string& error);

/** Human-readable multi-line report. */
std::string formatReport (const NullReport& report);

/** The same report as JSON. */
std::string formatReportJson (const NullReport& report);

/** Sample-exact comparison of two files. */
struct IdentityResult
{
    bool sameShape = false;        ///< same sample rate, channel count and length
    std::size_t differingSamples = 0;
    double maxDifference = 0.0;    ///< largest absolute sample difference
    std::size_t firstDifferenceFrame = 0;
    std::string shapeMismatch;     ///< what differs, when !sameShape

    bool identical() const noexcept { return sameShape && differingSamples == 0; }
};

IdentityResult compareIdentical (const AudioFile& a, const AudioFile& b);
} // namespace sane::tools

#pragma once

#include "dsp/analysis/Fft.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sane::analysis
{
/** Envelope of both signals over one block (about 1 ms). */
struct EnvelopeBlock
{
    std::uint64_t index = 0; ///< block number since prepare()/reset()
    float stemsDb = 0.0f;    ///< stems envelope, dBFS
    float refDb = 0.0f;      ///< reference envelope, dBFS
};

/** One detected hit in the reference, with how the stems compare around it. */
struct OnsetEvent
{
    std::uint64_t block = 0;     ///< block number of the onset: where the reference's attack starts
    std::uint64_t peakBlock = 0; ///< block number of the reference's peak in the attack
    double timeSeconds = 0.0;    ///< onset time since prepare()/reset()
    float refPeakDb = 0.0f;      ///< reference peak in the attack, dBFS
    float attackDeltaDb = 0.0f;  ///< stems peak - reference peak over the attack; negative = softer attack
    float preEchoDb = 0.0f;      ///< stems energy - reference energy just before the onset; positive = pre-echo
    float stemsHit = 1.0f;       ///< the stems' spectral rise at the hit relative to the reference's: about 1 (or more) when
                                 ///< the stems carry the hit, near 0 when it's another instrument's (main input is part of the mix)
};

/** Envelopes and hit comparisons of the stem sum against the reference, for the transient view.
    See .dev/docs/metrics.md ("Transients").

    Envelopes: both signals get identical processing: per block of kBlockMs, the peak |x|, followed
    by an envelope with instant attack and a kReleaseMs release, in dBFS.

    Hits are found in the reference in two steps:
      1. Detection, by spectral flux: a Hann-windowed STFT of the reference (fluxFftSize(), a hop of
         kFluxHopBlocks blocks), log-compressed magnitudes log10 (1 + kFluxLambda |X|) with |X|
         scaled so a full-scale sine reads 1, and per frame the mean over bins of the rise against
         the frame kFluxLagFrames earlier, max-filtered over +-1 bin (rises only). A frame is a
         candidate when its flux is the largest of the last kFluxPeakWindowMs and of the next frame,
         and is at least kFluxRatio x the median flux over the previous kFluxMedianMs, plus kFluxDelta
         (a median, so a hit just before doesn't raise it). Candidates are at least kMinGapMs apart.
      2. Onset and peak, on the reference's block peaks and envelope (what the view draws): the
         floor is the envelope's lowest block in the kSearchBackMs before the candidate, the peak the
         highest block peak from there up to kSearchAheadMs after it. The onset is the first block
         whose peak reaches the floor plus kOnsetFraction of the rise (in amplitude). A hit whose
         envelope rises less than kMinRiseDb (masked by sustained sound) keeps the candidate's block
         as its onset. Hits below kOnsetMinDb, or within kMinGapMs of the previous onset, are dropped.

    Each hit is reported kReportDelayMs after its candidate block, with:
      attackDeltaDb = max block peak of the stems - that of the reference, over [onset, peak + kPeakMarginMs]
      preEchoDb     = stems energy - reference energy over [onset - kPreEchoStartMs, onset - kPreEchoEndMs),
                      0 where both are below kGateDb.

    Runs on a non-realtime thread. prepare() sets the sample rate and allocates; push() doesn't allocate. */
class TransientAnalyzer
{
public:
    static constexpr double kBlockMs = 1.0;
    static constexpr double kReleaseMs = 20.0;
    static constexpr float kFloorDb = -120.0f;
    static constexpr float kGateDb = -90.0f;
    static constexpr float kOnsetMinDb = -50.0f;
    static constexpr int kPreEchoStartMs = 20;
    static constexpr int kPreEchoEndMs = 2;

    // Detection (spectral flux).
    static constexpr int kFluxHopBlocks = 2;
    static constexpr double kFluxLambda = 1.0e4;
    static constexpr int kFluxLagFrames = 3;
    static constexpr int kFluxPeakWindowMs = 20;
    static constexpr int kFluxMedianMs = 100;
    static constexpr float kFluxDelta = 0.02f;
    static constexpr float kFluxRatio = 2.0f;
    static constexpr int kMinGapMs = 25;
    static constexpr float kStemsHitMax = 4.0f; ///< OnsetEvent::stemsHit is clamped to this

    // Onset and peak.
    static constexpr int kSearchBackMs = 25;
    static constexpr int kSearchAheadMs = 20;
    static constexpr float kOnsetFraction = 0.1f;
    static constexpr float kMinRiseDb = 3.0f;
    static constexpr int kDipToleranceMs = 3;
    static constexpr int kBackgroundMs = 8;
    static constexpr int kPeakMarginMs = 2;
    static constexpr int kReportDelayMs = kSearchAheadMs + kPeakMarginMs + 1;

    TransientAnalyzer() { prepare (48000.0); }

    void prepare (double sampleRate);
    void reset() noexcept;

    double sampleRate() const noexcept { return fs; }
    std::size_t blockSize() const noexcept { return blockLen; }
    double blockSeconds() const noexcept { return static_cast<double> (blockLen) / fs; }

    /** FFT size for detection: a quarter of SpectrumAnalyzer::fftSizeFor (1024 at 44.1/48 kHz, about 21-23 ms). */
    static std::size_t fluxFftSize (double sampleRate) noexcept;

    /** Feeds `n` sample-aligned samples of each signal (any block size). Calls
        `onBlock (const EnvelopeBlock&)` once per completed block and `onOnset (const OnsetEvent&)`
        once per hit, kReportDelayMs after its candidate. Non-finite samples are treated as 0. */
    template <typename OnBlock, typename OnOnset>
    void push (const float* stems, const float* ref, std::size_t n, OnBlock&& onBlock, OnOnset&& onOnset)
    {
        for (std::size_t i = 0; i < n; ++i)
        {
            const float s = std::isfinite (stems[i]) ? stems[i] : 0.0f;
            const float r = std::isfinite (ref[i]) ? ref[i] : 0.0f;
            accStemsPeak = std::max (accStemsPeak, std::fabs (s));
            accRefPeak = std::max (accRefPeak, std::fabs (r));
            accStemsEnergy += static_cast<double> (s) * s;
            accRefEnergy += static_cast<double> (r) * r;
            refHistory[historyPos] = r;
            stemsHistory[historyPos] = s;
            historyPos = (historyPos + 1) & (fluxLen - 1);

            if (++accCount == blockLen)
                finishBlock (onBlock, onOnset);
        }
    }

private:
    static constexpr std::size_t kRing = 128; // must hold kSearchBackMs + kPreEchoStartMs before to kReportDelayMs after a candidate
    static constexpr std::size_t kMaxPending = 16;
    static constexpr std::size_t kFluxFrames = 64; // detection-function history, in frames (> kFluxMedianMs / hop)

    struct BlockStats
    {
        float stemsPeak = 0.0f, refPeak = 0.0f;
        double stemsEnergy = 0.0, refEnergy = 0.0;
        float refEnvDb = kFloorDb;
    };

    static float toDb (double amplitude) noexcept
    {
        return amplitude > 0.0 ? std::max (kFloorDb, static_cast<float> (20.0 * std::log10 (amplitude))) : kFloorDb;
    }

    template <typename OnBlock, typename OnOnset>
    void finishBlock (OnBlock& onBlock, OnOnset& onOnset)
    {
        BlockStats& st = ring[current % kRing];
        st.stemsPeak = accStemsPeak;
        st.refPeak = accRefPeak;
        st.stemsEnergy = accStemsEnergy;
        st.refEnergy = accRefEnergy;

        stemsEnv = std::max (static_cast<double> (accStemsPeak), stemsEnv * releaseFactor);
        refEnv = std::max (static_cast<double> (accRefPeak), refEnv * releaseFactor);
        st.refEnvDb = toDb (refEnv);

        onBlock (EnvelopeBlock { current, toDb (stemsEnv), st.refEnvDb });
        if ((current + 1) % kFluxHopBlocks == 0)
            fluxFrame();
        reportDueOnsets (onOnset);

        accStemsPeak = accRefPeak = 0.0f;
        accStemsEnergy = accRefEnergy = 0.0;
        accCount = 0;
        ++current;
    }

    /** One detection frame, ending with the current block: computes its flux and decides whether the
        previous frame is a candidate. */
    void fluxFrame() noexcept;
    /** Spectral flux of one frame's spectrum against the frame kFluxLagFrames earlier in `ring`, which
        then takes this frame (max-filtered). `levels` is scratch, fluxBins long. */
    float spectralFlux (const std::vector<Fft::Complex>& spec, std::vector<float>& levels, std::vector<float>& ring) noexcept;
    /** Onset, peak and comparisons for the candidate at block `candidate`; false if it's dropped. */
    bool computeOnset (std::uint64_t candidate, float stemsHit, OnsetEvent& out) noexcept;

    template <typename OnOnset>
    void reportDueOnsets (OnOnset& onOnset)
    {
        std::size_t kept = 0;
        for (std::size_t p = 0; p < numPending; ++p)
        {
            if (current >= pending[p] + kReportDelayMs)
            {
                OnsetEvent e;
                if (computeOnset (pending[p], pendingStems[p], e))
                    onOnset (static_cast<const OnsetEvent&> (e));
            }
            else
            {
                pendingStems[kept] = pendingStems[p];
                pending[kept++] = pending[p];
            }
        }
        numPending = kept;
    }

    double fs = 48000.0;
    std::size_t blockLen = 48;
    double releaseFactor = 0.0;

    float accStemsPeak = 0.0f, accRefPeak = 0.0f;
    double accStemsEnergy = 0.0, accRefEnergy = 0.0;
    std::size_t accCount = 0;

    double stemsEnv = 0.0, refEnv = 0.0;
    std::array<BlockStats, kRing> ring {};
    std::uint64_t current = 0; // index of the block being accumulated

    // Detection.
    std::size_t fluxLen = 1024, fluxBins = 513;
    Fft fluxFft { 1024 };
    std::vector<float> refHistory, stemsHistory, fluxWindow, fluxIn, fluxInStems;
    std::size_t historyPos = 0;
    std::vector<Fft::Complex> fluxSpec, fluxSpecStems;
    std::vector<float> logMag, logMagStems; // fluxBins x (kFluxLagFrames + 1), rings of max-filtered frames
    std::size_t frameCount = 0;            // frames analysed since reset()
    float magScale = 1.0f;                 // makes a full-scale sine read 1
    std::array<float, kFluxFrames> flux {};          // detection function, ring by frame
    std::array<float, kFluxFrames> fluxStems {};     // the same for the stems
    std::array<std::uint64_t, kFluxFrames> fluxBlock {}; // the block each frame ends with
    std::uint64_t lastCandidate = 0;
    bool haveCandidate = false;
    std::uint64_t lastOnset = 0;
    bool haveOnset = false;

    std::array<std::uint64_t, kMaxPending> pending {};
    std::array<float, kMaxPending> pendingStems {};
    std::size_t numPending = 0;
};
} // namespace sane::analysis

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace sane::analysis
{
/** Envelope of both signals over one block (about 1 ms). */
struct EnvelopeBlock
{
    std::uint64_t index = 0; ///< block number since prepare()/reset()
    float stemsDb = 0.0f;    ///< stems envelope, dBFS
    float refDb = 0.0f;      ///< reference envelope, dBFS
};

/** One detected onset in the reference, with how the stems compare around it. */
struct OnsetEvent
{
    std::uint64_t block = 0;     ///< block number of the onset
    double timeSeconds = 0.0;    ///< onset time since prepare()/reset()
    float refPeakDb = 0.0f;      ///< reference peak in the attack window, dBFS
    float attackDeltaDb = 0.0f;  ///< stems peak - reference peak over the attack window; negative = softer attack
    float preEchoDb = 0.0f;      ///< stems energy - reference energy just before the onset; positive = pre-echo
};

/** Envelopes and onset comparisons of the stem sum against the reference, for the transient view.

    Both signals get identical processing: per block of kBlockMs, the peak |x|, followed by an
    envelope with instant attack and a kReleaseMs release, in dBFS.

    An onset is detected in the reference when its envelope rises at least kOnsetRiseDb above its
    minimum over the previous kOnsetWindowMs, is at least kOnsetMinDb, and is at least
    kOnsetHoldoffMs after the previous onset. Each onset is reported kReportDelayMs later, with:
      attackDeltaDb = max block peak of the stems - that of the reference, over [onset, onset + kAttackMs)
      preEchoDb     = stems energy - reference energy over [onset - kPreEchoStartMs, onset - kPreEchoEndMs),
                      0 where both are below kGateDb.

    Runs on a non-realtime thread. prepare() sets the sample rate; push() doesn't allocate. */
class TransientAnalyzer
{
public:
    static constexpr double kBlockMs = 1.0;
    static constexpr double kReleaseMs = 20.0;
    static constexpr float kFloorDb = -120.0f;
    static constexpr float kGateDb = -90.0f;
    static constexpr float kOnsetRiseDb = 6.0f;
    static constexpr int kOnsetWindowMs = 10;
    static constexpr float kOnsetMinDb = -50.0f;
    static constexpr int kOnsetHoldoffMs = 50;
    static constexpr int kAttackMs = 10;
    static constexpr int kPreEchoStartMs = 20;
    static constexpr int kPreEchoEndMs = 2;
    static constexpr int kReportDelayMs = 20;

    TransientAnalyzer() { prepare (48000.0); }

    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    double sampleRate() const noexcept { return fs; }
    std::size_t blockSize() const noexcept { return blockLen; }
    double blockSeconds() const noexcept { return static_cast<double> (blockLen) / fs; }

    /** Feeds `n` sample-aligned samples of each signal (any block size). Calls
        `onBlock (const EnvelopeBlock&)` once per completed block and `onOnset (const OnsetEvent&)`
        once per onset, kReportDelayMs after it. Non-finite samples are treated as 0. */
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

            if (++accCount == blockLen)
                finishBlock (onBlock, onOnset);
        }
    }

private:
    static constexpr std::size_t kRing = 64; // must hold kPreEchoStartMs before to kReportDelayMs after an onset
    static constexpr std::size_t kMaxPending = 8;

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
        detectOnset();
        reportDueOnsets (onOnset);

        accStemsPeak = accRefPeak = 0.0f;
        accStemsEnergy = accRefEnergy = 0.0;
        accCount = 0;
        ++current;
    }

    void detectOnset() noexcept;
    bool computeOnset (std::uint64_t onset, OnsetEvent& out) const noexcept;

    template <typename OnOnset>
    void reportDueOnsets (OnOnset& onOnset)
    {
        std::size_t kept = 0;
        for (std::size_t p = 0; p < numPending; ++p)
        {
            if (current >= pending[p] + kReportDelayMs - 1)
            {
                OnsetEvent e;
                if (computeOnset (pending[p], e))
                    onOnset (static_cast<const OnsetEvent&> (e));
            }
            else
            {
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
    std::uint64_t lastOnset = 0;
    bool haveOnset = false;
    std::array<std::uint64_t, kMaxPending> pending {};
    std::size_t numPending = 0;
};
} // namespace sane::analysis

#include "dsp/analysis/TransientAnalyzer.h"
#include "TestSignals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace sane;
using analysis::EnvelopeBlock;
using analysis::OnsetEvent;
using analysis::TransientAnalyzer;

namespace
{
constexpr double kHitTimes[] = { 0.2, 0.5, 0.8, 1.1 };

/** Decaying noise bursts (30 ms time constant) at kHitTimes over a quiet noise floor. */
std::vector<float> bursts (double sr, std::size_t length)
{
    auto out = test::noise (length, 0.0003f, 7); // about -70 dBFS floor
    const auto burst = test::noise (length, 1.0f, 8);
    for (double t : kHitTimes)
    {
        const auto start = static_cast<std::size_t> (t * sr);
        for (std::size_t i = start; i < length && i < start + static_cast<std::size_t> (0.2 * sr); ++i)
            out[i] += 0.5f * burst[i] * static_cast<float> (std::exp (-static_cast<double> (i - start) / (0.03 * sr)));
    }
    return out;
}

struct Result
{
    std::vector<EnvelopeBlock> blocks;
    std::vector<OnsetEvent> onsets;
};

Result run (double sr, const std::vector<float>& stems, const std::vector<float>& ref, std::size_t chunk = 512)
{
    TransientAnalyzer a;
    a.prepare (sr);
    Result r;
    for (std::size_t pos = 0; pos < stems.size(); pos += chunk)
    {
        const std::size_t n = std::min (chunk, stems.size() - pos);
        a.push (stems.data() + pos, ref.data() + pos, n, [&] (const EnvelopeBlock& b) { r.blocks.push_back (b); },
                [&] (const OnsetEvent& e) { r.onsets.push_back (e); });
    }
    return r;
}
} // namespace

TEST_CASE ("Onsets are found at the hits", "[transients]")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("sample rate " << sr);
        const auto ref = bursts (sr, static_cast<std::size_t> (1.5 * sr));
        const auto r = run (sr, ref, ref);

        REQUIRE (r.onsets.size() == std::size (kHitTimes));
        for (std::size_t i = 0; i < r.onsets.size(); ++i)
        {
            CHECK (std::abs (r.onsets[i].timeSeconds - kHitTimes[i]) <= 0.0011);
            CHECK (r.onsets[i].refPeakDb > -12.0f);
        }
    }
}

TEST_CASE ("Identical inputs show no attack difference or pre-echo", "[transients]")
{
    const auto ref = bursts (44100.0, 66150);
    const auto r = run (44100.0, ref, ref);
    REQUIRE_FALSE (r.onsets.empty());
    for (const auto& e : r.onsets)
    {
        CHECK (e.attackDeltaDb == 0.0f);
        CHECK (e.preEchoDb == 0.0f);
    }
    for (const auto& b : r.blocks)
        CHECK (b.stemsDb == b.refDb);
}

TEST_CASE ("A smeared attack reads as a softer attack", "[transients]")
{
    constexpr double sr = 44100.0;
    const auto ref = bursts (sr, 66150);
    auto stems = ref;
    for (double t : kHitTimes)
    {
        // Ramp the first 10 ms of each hit in: the peak in the attack window drops to about exp(-1/3) = -2.9 dB.
        const auto start = static_cast<std::size_t> (t * sr);
        const auto ramp = static_cast<std::size_t> (0.01 * sr);
        for (std::size_t i = 0; i < ramp && start + i < stems.size(); ++i)
            stems[start + i] = ref[start + i] * static_cast<float> (i) / static_cast<float> (ramp);
    }
    const auto r = run (sr, stems, ref);
    REQUIRE (r.onsets.size() == std::size (kHitTimes));
    for (const auto& e : r.onsets)
        CHECK (e.attackDeltaDb < -2.0f);
}

TEST_CASE ("Energy before a hit reads as pre-echo", "[transients]")
{
    constexpr double sr = 44100.0;
    const auto ref = bursts (sr, 66150);
    auto stems = ref;
    const auto early = static_cast<std::size_t> (0.01 * sr); // a copy 10 ms early at -20 dB
    for (std::size_t i = 0; i + early < ref.size(); ++i)
        stems[i] += 0.1f * ref[i + early];

    const auto r = run (sr, stems, ref);
    REQUIRE (r.onsets.size() == std::size (kHitTimes));
    for (const auto& e : r.onsets)
        CHECK (e.preEchoDb > 10.0f);
}

TEST_CASE ("Transient results don't depend on the host block size", "[transients]")
{
    constexpr double sr = 48000.0;
    const auto ref = bursts (sr, 72000);
    const auto stems = test::scaled (ref, 0.8f);
    const auto a = run (sr, stems, ref, 1);
    const auto b = run (sr, stems, ref, 37);
    const auto c = run (sr, stems, ref, 4096);

    REQUIRE (a.blocks.size() == b.blocks.size());
    REQUIRE (a.blocks.size() == c.blocks.size());
    for (std::size_t i = 0; i < a.blocks.size(); ++i)
    {
        CHECK (a.blocks[i].stemsDb == b.blocks[i].stemsDb);
        CHECK (a.blocks[i].refDb == c.blocks[i].refDb);
    }
    REQUIRE (a.onsets.size() == c.onsets.size());
    for (std::size_t i = 0; i < a.onsets.size(); ++i)
    {
        CHECK (a.onsets[i].block == c.onsets[i].block);
        CHECK (a.onsets[i].attackDeltaDb == Catch::Approx (-1.94).margin (0.01)); // 0.8x
    }
}

TEST_CASE ("Silence has no onsets and a floor envelope", "[transients]")
{
    const std::vector<float> silence (44100, 0.0f);
    const auto r = run (44100.0, silence, silence);
    CHECK (r.onsets.empty());
    REQUIRE_FALSE (r.blocks.empty());
    for (const auto& b : r.blocks)
        CHECK (b.refDb == TransientAnalyzer::kFloorDb);
}

TEST_CASE ("Non-finite input doesn't poison the envelopes", "[transients]")
{
    auto ref = bursts (44100.0, 44100);
    auto stems = ref;
    stems[1000] = std::numeric_limits<float>::quiet_NaN();
    ref[2000] = std::numeric_limits<float>::infinity();
    for (const auto& b : run (44100.0, stems, ref).blocks)
    {
        REQUIRE (std::isfinite (b.stemsDb));
        REQUIRE (std::isfinite (b.refDb));
    }
}

namespace
{
/** A dense bed: a loud 60 Hz bass, three sustained tones and noise, about -17 dBFS peak. */
std::vector<float> bed (double sr, std::size_t length, float bass = 0.1f)
{
    auto out = test::noise (length, 0.01f, 21);
    for (std::size_t i = 0; i < length; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        out[i] += bass * static_cast<float> (std::sin (2.0 * test::kPi * 60.0 * t));
        for (double f : { 220.0, 440.0, 880.0 })
            out[i] += 0.03f * static_cast<float> (std::sin (2.0 * test::kPi * f * t));
    }
    return out;
}

/** Adds noise hits starting at `starts` (seconds): a linear rise over `riseMs`, peaking at `peak`, then a 30 ms decay. */
void addHits (std::vector<float>& x, double sr, const std::vector<double>& starts, double riseMs, float peak = 0.5f, unsigned seed = 22)
{
    const auto burst = test::noise (x.size(), 1.0f, seed);
    const double rise = riseMs * 0.001 * sr;
    for (double t : starts)
    {
        const auto start = static_cast<std::size_t> (t * sr);
        for (std::size_t i = start; i < x.size() && i < start + static_cast<std::size_t> (rise + 0.25 * sr); ++i)
        {
            const double k = static_cast<double> (i - start);
            const double env = k < rise ? k / rise : std::exp (-(k - rise) / (0.03 * sr));
            x[i] += peak * burst[i] * static_cast<float> (env);
        }
    }
}

const std::vector<double> kDenseHits = { 0.30, 0.55, 0.80, 1.05, 1.30, 1.55 };
} // namespace

TEST_CASE ("Onsets mark where each attack starts, and peaks where it tops out, in a dense mix", "[transients][onset]")
{
    for (double sr : { 44100.0, 96000.0 })
        for (double riseMs : { 0.0, 5.0, 20.0 })
        {
            INFO ("sample rate " << sr << ", rise " << riseMs << " ms");
            auto ref = bed (sr, static_cast<std::size_t> (1.9 * sr));
            addHits (ref, sr, kDenseHits, riseMs);
            const auto r = run (sr, ref, ref);

            REQUIRE (r.onsets.size() == kDenseHits.size());
            for (std::size_t i = 0; i < r.onsets.size(); ++i)
            {
                const auto& e = r.onsets[i];
                const double onsetMs = (e.timeSeconds - kDenseHits[i]) * 1000.0;
                const double peakMs = (static_cast<double> (e.peakBlock) * 0.001 - kDenseHits[i]) * 1000.0;
                // At the start: within a block, or, for a slow attack, before a third of the way up
                // (where the hit clears the bed). The peak is the loudest block of the attack: the top
                // of the rise, or a little later for these noise hits, whose loudest sample can fall
                // a few ms into the decay.
                CHECK (onsetMs >= -1.5);
                CHECK (onsetMs <= std::max (1.5, riseMs / 3.0));
                CHECK (peakMs >= riseMs - 1.5);
                CHECK (peakMs <= riseMs + 10.0);
                CHECK (e.peakBlock >= e.block);
            }
        }
}

TEST_CASE ("Hits are found under a loud bass", "[transients][onset]")
{
    constexpr double sr = 48000.0;
    auto ref = bed (sr, static_cast<std::size_t> (1.9 * sr), 0.4f); // bass about 8 dB below the hits
    addHits (ref, sr, kDenseHits, 2.0);
    const auto r = run (sr, ref, ref);
    REQUIRE (r.onsets.size() == kDenseHits.size());
    for (std::size_t i = 0; i < r.onsets.size(); ++i)
        CHECK (std::abs (r.onsets[i].timeSeconds - kDenseHits[i]) <= 0.003);
}

TEST_CASE ("Sustained sound without hits gives no onsets", "[transients][onset]")
{
    constexpr double sr = 44100.0;
    const std::size_t n = static_cast<std::size_t> (2.0 * sr);
    std::vector<float> x (n);
    for (std::size_t i = 0; i < n; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        const double tremolo = std::pow (10.0, -3.0 * (1.0 + std::sin (2.0 * test::kPi * 6.0 * t)) / 20.0); // 6 dB at 6 Hz
        const double vibrato = 440.0 * (t + 0.0012 * std::sin (2.0 * test::kPi * 5.0 * t));                // about +-20 cents
        const double swell = 0.5 * (1.0 - std::cos (2.0 * test::kPi * 0.5 * t));                             // a slow bass swell
        x[i] = static_cast<float> (0.2 * tremolo * std::sin (2.0 * test::kPi * 220.0 * t) + 0.1 * std::sin (2.0 * test::kPi * vibrato)
                                   + 0.3 * swell * std::sin (2.0 * test::kPi * 55.0 * t));
    }
    CHECK (run (sr, x, x).onsets.empty());
}

TEST_CASE ("A flam reads as two hits", "[transients][onset]")
{
    constexpr double sr = 44100.0;
    auto ref = bed (sr, static_cast<std::size_t> (1.0 * sr));
    addHits (ref, sr, { 0.40, 0.43 }, 0.0, 0.5f); // 30 ms apart
    const auto r = run (sr, ref, ref);
    REQUIRE (r.onsets.size() == 2);
    CHECK (std::abs (r.onsets[0].timeSeconds - 0.40) <= 0.0015);
    CHECK (std::abs (r.onsets[1].timeSeconds - 0.43) <= 0.0015);
}

TEST_CASE ("A slow attack is measured at its peak", "[transients][onset]")
{
    // The reference's hits rise over 20 ms. The stems are the same, but 6 dB down from 10 to 40 ms
    // into each hit, through the peak: a fixed 10 ms window from the onset would miss that.
    constexpr double sr = 44100.0;
    auto ref = bed (sr, static_cast<std::size_t> (1.9 * sr));
    addHits (ref, sr, kDenseHits, 20.0);
    auto stems = ref;
    for (double t : kDenseHits)
        for (auto i = static_cast<std::size_t> ((t + 0.010) * sr); i < static_cast<std::size_t> ((t + 0.040) * sr); ++i)
            stems[i] *= 0.5f;
    const auto r = run (sr, stems, ref);
    REQUIRE (r.onsets.size() == kDenseHits.size());
    for (const auto& e : r.onsets)
        CHECK (e.attackDeltaDb == Catch::Approx (-6.0).margin (1.0));
}

TEST_CASE ("Each hit says whether the stems carry it", "[transients][onset]")
{
    constexpr double sr = 44100.0;
    const auto plain = bed (sr, static_cast<std::size_t> (1.9 * sr));
    auto ref = plain;
    addHits (ref, sr, kDenseHits, 0.0);

    // All the stems: they carry every hit, exactly as the reference does.
    for (const auto& e : run (sr, ref, ref).onsets)
        CHECK (e.stemsHit == Catch::Approx (1.0).margin (1e-4));

    // A main input without the hits (another instrument's hits in the reference).
    const auto without = run (sr, plain, ref);
    REQUIRE (without.onsets.size() == kDenseHits.size());
    for (const auto& e : without.onsets)
        CHECK (e.stemsHit < 0.25f);

    // A main input with only the hits: they're clearer there than in the mix.
    std::vector<float> hitsOnly (ref.size(), 0.0f);
    addHits (hitsOnly, sr, kDenseHits, 0.0);
    const auto only = run (sr, hitsOnly, ref);
    REQUIRE (only.onsets.size() == kDenseHits.size());
    for (const auto& e : only.onsets)
        CHECK (e.stemsHit >= 0.9f);
}

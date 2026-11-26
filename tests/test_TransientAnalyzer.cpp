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

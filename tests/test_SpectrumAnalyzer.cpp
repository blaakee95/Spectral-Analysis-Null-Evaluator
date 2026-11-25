#include "dsp/analysis/SpectrumAnalyzer.h"
#include "TestSignals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace sane;
using analysis::DisplayFrame;
using analysis::SpectrumAnalyzer;

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr std::size_t kTwoSeconds = 96000;

std::vector<DisplayFrame> run (SpectrumAnalyzer& a, const std::vector<float>& stems, const std::vector<float>& ref,
                               std::size_t blockSize = 512)
{
    std::vector<DisplayFrame> frames;
    for (std::size_t pos = 0; pos < stems.size(); pos += blockSize)
    {
        const std::size_t n = std::min (blockSize, stems.size() - pos);
        a.push (stems.data() + pos, ref.data() + pos, n, [&] (const DisplayFrame& f) { frames.push_back (f); });
    }
    return frames;
}

std::vector<DisplayFrame> run (const std::vector<float>& stems, const std::vector<float>& ref, std::size_t blockSize = 512)
{
    SpectrumAnalyzer a;
    a.prepare (kSampleRate);
    return run (a, stems, ref, blockSize);
}

std::size_t pointNear (double hz)
{
    std::size_t best = 0;
    for (std::size_t i = 1; i < analysis::kSpectrumPoints; ++i)
        if (std::abs (std::log (analysis::spectrumPointHz (i) / hz)) < std::abs (std::log (analysis::spectrumPointHz (best) / hz)))
            best = i;
    return best;
}
} // namespace

TEST_CASE ("Display points span 20 Hz to 20 kHz logarithmically", "[spectrum]")
{
    CHECK (analysis::spectrumPointHz (0) == Catch::Approx (20.0));
    CHECK (analysis::spectrumPointHz (analysis::kSpectrumPoints - 1) == Catch::Approx (20000.0));
    const double ratio = analysis::spectrumPointHz (1) / analysis::spectrumPointHz (0);
    CHECK (analysis::spectrumPointHz (101) / analysis::spectrumPointHz (100) == Catch::Approx (ratio));
}

TEST_CASE ("A full-scale sine reads 0 dB in its bin", "[spectrum]")
{
    constexpr std::size_t bin = 85; // 996.09 Hz: centred on a bin, so no scalloping loss
    SpectrumAnalyzer a;
    a.prepare (kSampleRate);
    const auto tone = test::sine (a.binHz (bin), kSampleRate, kTwoSeconds, 1.0f);
    run (a, tone, tone);

    CHECK (a.binDb (SpectrumAnalyzer::Signal::Stems, bin) == Catch::Approx (0.0).margin (0.2));
    CHECK (a.binDb (SpectrumAnalyzer::Signal::Reference, bin) == Catch::Approx (0.0).margin (0.2));
    CHECK (a.binDb (SpectrumAnalyzer::Signal::Stems, bin + 20) < -60.0f);
}

TEST_CASE ("Frames don't depend on the host block size", "[spectrum]")
{
    const auto ref = test::noise (20000, 0.25f, 5);
    const auto stems = test::scaled (ref, 0.8f);

    const auto a = run (stems, ref, 1);
    const auto b = run (stems, ref, 37);
    const auto c = run (stems, ref, 512);

    REQUIRE (a.size() == 20000 / SpectrumAnalyzer::kHopSize);
    REQUIRE (b.size() == a.size());
    REQUIRE (c.size() == a.size());
    for (std::size_t f = 0; f < a.size(); ++f)
    {
        CHECK (a[f].stemsDb == b[f].stemsDb);
        CHECK (a[f].refDb == c[f].refDb);
        CHECK (a[f].residualDb == c[f].residualDb);
    }
}

TEST_CASE ("Identical inputs show no delta and no residual", "[spectrum]")
{
    const auto ref = test::noise (kTwoSeconds, 0.25f);
    const DisplayFrame f = run (ref, ref).back();

    for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
    {
        CHECK (analysis::levelDeltaDb (f.stemsDb[i], f.refDb[i]) == Catch::Approx (0.0).margin (1e-3));
        CHECK (f.residualDb[i] == analysis::kSpectrumFloorDb);
    }
}

TEST_CASE ("Stems at half level show a -6 dB delta everywhere", "[spectrum]")
{
    const auto ref = test::noise (kTwoSeconds, 0.25f);
    const DisplayFrame f = run (test::scaled (ref, 0.5f), ref).back();

    for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        CHECK (analysis::levelDeltaDb (f.stemsDb[i], f.refDb[i]) == Catch::Approx (-6.02).margin (0.1));
}

TEST_CASE ("A missing component shows up as a negative delta at its frequency only", "[spectrum]")
{
    const auto low = test::sine (200.0, kSampleRate, kTwoSeconds, 0.5f);
    const auto high = test::sine (5000.0, kSampleRate, kTwoSeconds, 0.5f);
    const DisplayFrame f = run (low, test::sum (low, high)).back();

    const std::size_t at5k = pointNear (5000.0);
    const std::size_t at200 = pointNear (200.0);
    CHECK (analysis::levelDeltaDb (f.stemsDb[at5k], f.refDb[at5k]) < -20.0f);
    CHECK (analysis::levelDeltaDb (f.stemsDb[at200], f.refDb[at200]) == Catch::Approx (0.0).margin (0.1));
}

TEST_CASE ("A polarity flip hides from the level delta but not from the residual", "[spectrum]")
{
    const auto ref = test::noise (kTwoSeconds, 0.25f);
    const DisplayFrame f = run (test::scaled (ref, -1.0f), ref).back();

    for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
    {
        CHECK (analysis::levelDeltaDb (f.stemsDb[i], f.refDb[i]) == Catch::Approx (0.0).margin (1e-3));
        // stems - ref = -2 * ref: the residual is 6 dB above the reference.
        CHECK (analysis::residualRelativeDb (f.residualDb[i], f.stemsDb[i], f.refDb[i]) == Catch::Approx (6.02).margin (0.05));
    }
}

TEST_CASE ("A one-sample offset leaves levels matched but the residual rises with frequency", "[spectrum]")
{
    const auto ref = test::noise (kTwoSeconds, 0.25f);
    const DisplayFrame f = run (test::delayed (ref, 1), ref).back();

    for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        CHECK (std::abs (analysis::levelDeltaDb (f.stemsDb[i], f.refDb[i])) < 0.5f);

    // |1 - e^{-jw}| = 2 sin(w/2): about -38 dB at 100 Hz, +1.7 dB at 10 kHz (48 kHz).
    const auto rel = [&] (double hz) {
        const std::size_t i = pointNear (hz);
        return analysis::residualRelativeDb (f.residualDb[i], f.stemsDb[i], f.refDb[i]);
    };
    CHECK (rel (100.0) < -30.0f);
    CHECK (rel (1000.0) > rel (100.0) + 15.0f);
    CHECK (rel (10000.0) == Catch::Approx (1.7).margin (1.0));
}

TEST_CASE ("Levels rise quickly and fall at the release rate", "[spectrum]")
{
    SpectrumAnalyzer a;
    a.prepare (kSampleRate);
    const std::size_t bin = 85;
    const std::size_t point = pointNear (a.binHz (bin));

    const std::vector<float> silence (8 * SpectrumAnalyzer::kHopSize, 0.0f);
    const auto tone = test::sine (a.binHz (bin), kSampleRate, kTwoSeconds, 0.5f);

    run (a, silence, silence);
    const auto rising = run (a, tone, tone);
    const float settled = rising.back().stemsDb[point];

    // The window fills over kFftSize / kHopSize = 4 frames; two frames later the 10 ms attack has caught up.
    CHECK (rising[5].stemsDb[point] == Catch::Approx (settled).margin (1.0));

    const std::vector<float> longSilence (kTwoSeconds, 0.0f);
    const auto falling = run (a, longSilence, longSilence);

    // Once the window holds only silence (frame 4 on), each frame closes the same fraction of the gap to the floor.
    const double expected = std::exp (-a.hopSeconds() / (SpectrumAnalyzer::kReleaseMs * 0.001));
    const float floor = analysis::kSpectrumFloorDb;
    for (std::size_t f = 4; f < 10; ++f)
        CHECK ((falling[f + 1].stemsDb[point] - floor) / (falling[f].stemsDb[point] - floor) == Catch::Approx (expected).margin (1e-3));
}

TEST_CASE ("Silence reports the floor and a zero delta", "[spectrum]")
{
    const std::vector<float> silence (kTwoSeconds, 0.0f);
    const DisplayFrame f = run (silence, silence).back();
    for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
    {
        CHECK (f.stemsDb[i] == analysis::kSpectrumFloorDb);
        CHECK (analysis::levelDeltaDb (f.stemsDb[i], f.refDb[i]) == 0.0f);
        CHECK (analysis::residualRelativeDb (f.residualDb[i], f.stemsDb[i], f.refDb[i]) == analysis::kSpectrumFloorDb);
    }
}

TEST_CASE ("Non-finite input doesn't poison the analysis", "[spectrum]")
{
    auto ref = test::noise (kTwoSeconds, 0.25f);
    auto stems = ref;
    stems[100] = std::numeric_limits<float>::quiet_NaN();
    ref[200] = std::numeric_limits<float>::infinity();

    for (const auto& f : run (stems, ref))
        for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        {
            REQUIRE (std::isfinite (f.stemsDb[i]));
            REQUIRE (std::isfinite (f.refDb[i]));
            REQUIRE (std::isfinite (f.residualDb[i]));
        }
}

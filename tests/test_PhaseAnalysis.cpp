#include "dsp/analysis/SpectrumAnalyzer.h"
#include "TestSignals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace sane;
using analysis::DisplayFrame;
using analysis::SpectrumAnalyzer;

namespace
{
DisplayFrame lastFrame (double sr, const std::vector<float>& stems, const std::vector<float>& ref)
{
    SpectrumAnalyzer a;
    a.prepare (sr);
    DisplayFrame last;
    for (std::size_t pos = 0; pos < stems.size(); pos += 512)
    {
        const std::size_t n = std::min<std::size_t> (512, stems.size() - pos);
        a.push (stems.data() + pos, ref.data() + pos, n, [&] (const DisplayFrame& f) { last = f; });
    }
    return last;
}

std::size_t pointNear (double hz)
{
    std::size_t best = 0;
    for (std::size_t i = 1; i < analysis::kSpectrumPoints; ++i)
        if (std::abs (std::log (analysis::spectrumPointHz (i) / hz)) < std::abs (std::log (analysis::spectrumPointHz (best) / hz)))
            best = i;
    return best;
}

constexpr double kRates[] = { 44100.0, 96000.0, 192000.0 };
} // namespace

TEST_CASE ("Identical inputs are in phase and fully coherent", "[phase]")
{
    for (double sr : kRates)
    {
        INFO ("sample rate " << sr);
        const auto ref = test::noise (static_cast<std::size_t> (2 * sr), 0.25f);
        const auto f = lastFrame (sr, ref, ref);

        CHECK (f.lagSamples == 0);
        CHECK (f.correlation == Catch::Approx (1.0).margin (1e-3));
        CHECK_FALSE (analysis::polarityInverted (f));
        for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        {
            if (analysis::spectrumPointHz (i) >= sr / 2)
                continue;
            CHECK (std::abs (f.phaseDeg[i]) < 0.1f);
            CHECK (f.coherence[i] == Catch::Approx (1.0).margin (1e-3));
        }
    }
}

TEST_CASE ("A polarity flip reads as 180 degrees and inverted polarity", "[phase]")
{
    for (double sr : kRates)
    {
        INFO ("sample rate " << sr);
        const auto ref = test::noise (static_cast<std::size_t> (2 * sr), 0.25f);
        const auto f = lastFrame (sr, test::scaled (ref, -1.0f), ref);

        CHECK (f.lagSamples == 0);
        CHECK (f.correlation == Catch::Approx (-1.0).margin (1e-3));
        CHECK (analysis::polarityInverted (f));
        for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
        {
            if (analysis::spectrumPointHz (i) >= sr / 2)
                continue;
            CHECK (analysis::phaseDeviationDeg (f.phaseDeg[i]) == Catch::Approx (180.0).margin (0.1));
            CHECK (f.coherence[i] == Catch::Approx (1.0).margin (1e-3));
        }
    }
}

TEST_CASE ("A delay gives a lag and a phase slope", "[phase]")
{
    for (double sr : kRates)
    {
        INFO ("sample rate " << sr);
        const int d = 2;
        const auto ref = test::noise (static_cast<std::size_t> (2 * sr), 0.25f);
        const auto f = lastFrame (sr, test::delayed (ref, d), ref); // stems late by d samples

        CHECK (f.lagSamples == d);
        CHECK (f.correlation > 0.99f);

        // Phase of the stems relative to the reference: -360 * f * d / fs degrees.
        for (double hz : { 200.0, 1000.0, 5000.0 })
        {
            INFO (hz << " Hz");
            const std::size_t i = pointNear (hz);
            const double expected = -360.0 * analysis::spectrumPointHz (i) * d / sr;
            CHECK (f.phaseDeg[i] == Catch::Approx (expected).margin (2.0));
            CHECK (f.coherence[i] > 0.98f);
        }
    }

    // Stems early: negative lag.
    const auto ref = test::noise (96000, 0.25f);
    const auto early = test::delayed (ref, 5);
    CHECK (lastFrame (48000.0, ref, early).lagSamples == -5);
}

TEST_CASE ("Unrelated signals have low coherence", "[phase]")
{
    const auto a = test::noise (2 * 44100, 0.25f, 1);
    const auto b = test::noise (2 * 44100, 0.25f, 2);
    const auto f = lastFrame (44100.0, a, b);

    double sum = 0.0;
    for (float c : f.coherence)
        sum += c;
    CHECK (sum / static_cast<double> (analysis::kSpectrumPoints) < 0.2);
    CHECK (std::abs (f.correlation) < 0.1f);
}

TEST_CASE ("Silence has no coherence or phase", "[phase]")
{
    const std::vector<float> silence (2 * 44100, 0.0f);
    const auto f = lastFrame (44100.0, silence, silence);
    for (std::size_t i = 0; i < analysis::kSpectrumPoints; ++i)
    {
        CHECK (f.coherence[i] == 0.0f);
        CHECK (f.phaseDeg[i] == 0.0f);
    }
    CHECK (f.correlation == 0.0f);
}

TEST_CASE ("Phase deviation wraps to 0..180 degrees", "[phase]")
{
    CHECK (analysis::phaseDeviationDeg (0.0f) == 0.0f);
    CHECK (analysis::phaseDeviationDeg (-90.0f) == Catch::Approx (90.0f));
    CHECK (analysis::phaseDeviationDeg (180.0f) == Catch::Approx (180.0f));
    CHECK (analysis::phaseDeviationDeg (-180.0f) == Catch::Approx (180.0f));
    CHECK (analysis::phaseDeviationDeg (350.0f) == Catch::Approx (10.0f));
    CHECK (analysis::phaseDeviationDeg (-270.0f) == Catch::Approx (90.0f));
}

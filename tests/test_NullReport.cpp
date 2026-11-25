#include "NullReport.h"
#include "TestSignals.h"
#include "WavFile.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

using namespace sane;
using tools::AudioFile;

namespace
{
constexpr double kSampleRate = 44100.0;

AudioFile stereo (std::vector<float> left, std::vector<float> right)
{
    AudioFile a;
    a.sampleRate = kSampleRate;
    a.channels = { std::move (left), std::move (right) };
    return a;
}

tools::NullReport analyse (const AudioFile& stems, const AudioFile& ref)
{
    tools::NullReport report;
    std::string error;
    REQUIRE (tools::analyseNull (stems, ref, {}, report, error));
    return report;
}

const tools::BandDelta& band (const tools::NullReport& r, double hz)
{
    for (const auto& b : r.bands)
        if (hz >= b.centreHz / 1.5 && hz < b.centreHz * 1.5)
            return b;
    FAIL ("no band near " << hz);
    return r.bands.front();
}
} // namespace

TEST_CASE ("WAV files round-trip in every supported format", "[tools][wav]")
{
    const auto dir = std::filesystem::temp_directory_path() / "sane_wav_test";
    std::filesystem::create_directories (dir);
    const auto original = stereo (test::sine (440.0, kSampleRate, 4410, 0.9f), test::noise (4410, 0.5f));

    for (auto [format, tolerance] : { std::pair { tools::WavFormat::Float32, 0.0f },
                                      std::pair { tools::WavFormat::Pcm24, 1.0f / 8388608.0f },
                                      std::pair { tools::WavFormat::Pcm16, 1.0f / 32768.0f } })
    {
        const auto path = dir / "roundtrip.wav";
        std::string error;
        REQUIRE (tools::writeWav (path, original, format, error));
        const auto back = tools::readWav (path, error);
        REQUIRE (back);
        CHECK (back->sampleRate == kSampleRate);
        REQUIRE (back->channels.size() == 2);
        REQUIRE (back->numFrames() == original.numFrames());
        for (std::size_t c = 0; c < 2; ++c)
            for (std::size_t i = 0; i < original.numFrames(); ++i)
                REQUIRE (std::abs (back->channels[c][i] - original.channels[c][i]) <= tolerance);
    }
    std::filesystem::remove_all (dir);
}

TEST_CASE ("Reading a missing or non-WAV file fails cleanly", "[tools][wav]")
{
    std::string error;
    CHECK_FALSE (tools::readWav ("definitely/not/here.wav", error));
    CHECK_FALSE (error.empty());
}

TEST_CASE ("Identity check finds the first differing sample", "[tools]")
{
    const auto a = stereo (test::noise (1000, 0.5f, 1), test::noise (1000, 0.5f, 2));
    CHECK (tools::compareIdentical (a, a).identical());

    auto b = a;
    b.channels[1][700] += 0.001f;
    b.channels[0][900] += 0.002f;
    const auto r = tools::compareIdentical (a, b);
    CHECK_FALSE (r.identical());
    CHECK (r.differingSamples == 2);
    CHECK (r.firstDifferenceFrame == 700);
    CHECK (r.maxDifference == Catch::Approx (0.002).margin (1e-6));

    auto shorter = a;
    shorter.channels[0].resize (999);
    shorter.channels[1].resize (999);
    CHECK_FALSE (tools::compareIdentical (a, shorter).sameShape);
}

TEST_CASE ("Matching stems null completely", "[tools][null]")
{
    const auto ref = stereo (test::noise (5 * 44100, 0.25f, 1), test::noise (5 * 44100, 0.25f, 2));
    const auto r = analyse (ref, ref);
    CHECK (r.lagSamples == 0);
    CHECK (r.gainDb == Catch::Approx (0.0).margin (1e-6));
    for (const auto& n : r.channelNulls)
        CHECK (n.residualDb == analysis::kNullFloorDb);
    for (const auto& b : r.bands)
        CHECK (b.levelDeltaDb == Catch::Approx (0.0).margin (1e-3));
}

TEST_CASE ("A timing offset is measured", "[tools][null]")
{
    const auto l = test::noise (5 * 44100, 0.25f, 1);
    const auto rr = test::noise (5 * 44100, 0.25f, 2);
    const auto r = analyse (stereo (test::delayed (l, 3), test::delayed (rr, 3)), stereo (l, rr));
    CHECK (r.lagSamples == 3);
    CHECK (r.lagCorrelation > 0.99);
}

TEST_CASE ("A gain error is measured broadband and per band", "[tools][null]")
{
    const auto l = test::noise (5 * 44100, 0.25f, 1);
    const auto rr = test::noise (5 * 44100, 0.25f, 2);
    const auto r = analyse (stereo (test::scaled (l, 0.5f), test::scaled (rr, 0.5f)), stereo (l, rr));
    CHECK (r.gainDb == Catch::Approx (-6.02).margin (0.01));
    CHECK (r.gainCorrectedNullDb < -100.0); // nothing left once the gain is removed
    CHECK (r.channelNulls[0].residualDb == Catch::Approx (-6.02).margin (0.01));
    for (const auto& b : r.bands)
        CHECK (b.levelDeltaDb == Catch::Approx (-6.02).margin (0.05));
}

TEST_CASE ("A missing component shows in its octave band", "[tools][null]")
{
    const std::size_t n = 5 * 44100;
    const auto bed = test::noise (n, 0.05f, 3);
    const auto tone = test::sine (4000.0, kSampleRate, n, 0.5f);
    const auto mix = test::sum (bed, tone);
    const auto r = analyse (stereo (bed, bed), stereo (mix, mix));

    CHECK (band (r, 4000.0).levelDeltaDb < -10.0);
    CHECK (band (r, 250.0).levelDeltaDb == Catch::Approx (0.0).margin (0.5));
}

TEST_CASE ("The worst window is where the stems go wrong", "[tools][null]")
{
    const std::size_t n = 6 * 44100;
    const auto ref = test::noise (n, 0.25f, 4);
    auto stems = ref;
    for (std::size_t i = 3 * 44100; i < 4 * 44100; ++i)
        stems[i] *= 0.5f; // one bad second
    const auto r = analyse (stereo (stems, stems), stereo (ref, ref));

    REQUIRE_FALSE (r.worstWindows.empty());
    CHECK (r.worstWindows.front().startSeconds == Catch::Approx (3.0));
    CHECK (r.worstWindows.front().residualDb == Catch::Approx (-6.02).margin (0.05));
}

TEST_CASE ("Mismatched sample rates are rejected", "[tools][null]")
{
    auto a = stereo (test::noise (1000), test::noise (1000));
    auto b = a;
    b.sampleRate = 48000.0;
    tools::NullReport report;
    std::string error;
    CHECK_FALSE (tools::analyseNull (a, b, {}, report, error));
    CHECK_FALSE (error.empty());
}

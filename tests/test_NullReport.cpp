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

TEST_CASE ("Report: polarity and per-band phase", "[tools][null][phase]")
{
    const auto l = test::noise (5 * 44100, 0.25f, 1);
    const auto rr = test::noise (5 * 44100, 0.25f, 2);

    const auto same = analyse (stereo (l, rr), stereo (l, rr));
    CHECK_FALSE (same.polarityInverted);
    REQUIRE (same.phaseBands.size() == same.bands.size());
    for (const auto& p : same.phaseBands)
    {
        CHECK (std::abs (p.phaseDeg) < 0.5);
        CHECK (p.coherence == Catch::Approx (1.0).margin (1e-3));
    }

    const auto flipped = analyse (stereo (test::scaled (l, -1.0f), test::scaled (rr, -1.0f)), stereo (l, rr));
    CHECK (flipped.polarityInverted);
    CHECK (flipped.lagSamples == 0);
    for (const auto& p : flipped.phaseBands)
        CHECK (std::abs (p.phaseDeg) == Catch::Approx (180.0).margin (0.5));

    // Stems 2 samples late: phase lags more with frequency (-360 * f * 2 / fs: about -16 deg at 1 kHz).
    const auto late = analyse (stereo (test::delayed (l, 2), test::delayed (rr, 2)), stereo (l, rr));
    CHECK (late.lagSamples == 2);
    const auto phaseAt = [&] (double hz) {
        for (const auto& p : late.phaseBands)
            if (hz >= p.centreHz / 1.5 && hz < p.centreHz * 1.5)
                return p.phaseDeg;
        return 0.0;
    };
    CHECK (phaseAt (1000.0) == Catch::Approx (-16.3).margin (1.5));
    CHECK (phaseAt (4000.0) < phaseAt (1000.0));
}

TEST_CASE ("Report: transient summary", "[tools][null][transients]")
{
    // Like music: a sustained bed (which sets the best-fit gain) with hits on top.
    const std::size_t n = 3 * 44100;
    const auto bed = test::noise (n, 0.2f, 7);
    const auto burstNoise = test::noise (n, 1.0f, 8);
    std::vector<float> hits (n, 0.0f);
    std::vector<std::size_t> starts;
    for (double t = 0.3; t < 2.7; t += 0.4)
        starts.push_back (static_cast<std::size_t> (t * kSampleRate));
    for (std::size_t st : starts)
        for (std::size_t i = st; i < st + 8820 && i < n; ++i)
            hits[i] = 0.5f * burstNoise[i] * static_cast<float> (std::exp (-static_cast<double> (i - st) / 1323.0));
    const auto ref = test::sum (bed, hits);

    const auto same = analyse (stereo (ref, ref), stereo (ref, ref));
    CHECK (same.onsetCount == starts.size());
    CHECK (same.medianAttackDeltaDb == 0.0);
    CHECK (same.medianPreEchoDb == 0.0);

    // Smear only the hits: their first 10 ms ramps in, the bed is untouched.
    auto smearedHits = hits;
    for (std::size_t st : starts)
        for (std::size_t i = 0; i < 441; ++i)
            smearedHits[st + i] = hits[st + i] * static_cast<float> (i) / 441.0f;
    const auto smeared = test::sum (bed, smearedHits);
    const auto soft = analyse (stereo (smeared, smeared), stereo (ref, ref));
    CHECK (soft.onsetCount == starts.size());
    CHECK (soft.gainDb > -0.5); // the bed dominates the gain
    CHECK (soft.medianAttackDeltaDb < -1.5);
    REQUIRE_FALSE (soft.softestOnsets.empty());
    CHECK (soft.softestOnsets.front().attackDeltaDb <= soft.medianAttackDeltaDb);

    // A broadband level offset isn't transient damage: the report removes the best-fit gain.
    const auto quiet = analyse (stereo (test::scaled (ref, 0.5f), test::scaled (ref, 0.5f)), stereo (ref, ref));
    CHECK (quiet.gainDb == Catch::Approx (-6.02).margin (0.01));
    CHECK (quiet.medianAttackDeltaDb == Catch::Approx (0.0).margin (0.05));
    CHECK (quiet.medianPreEchoDb == Catch::Approx (0.0).margin (0.05));
}

TEST_CASE ("Stem fit: a stem against the full mix", "[tools][null][fit]")
{
    const std::size_t n = 5 * 44100;
    const auto a = test::noise (n, 0.25f, 11); // the part this stem should hold
    const auto b = test::noise (n, 0.25f, 12); // the rest of the mix
    const auto mix = test::sum (a, b);

    SECTION ("a clean stem fits at 0 dB and holds its share of the energy")
    {
        const auto r = analyse (stereo (a, a), stereo (mix, mix));
        REQUIRE (r.stemFitValid);
        CHECK (r.stemFitDb == Catch::Approx (0.0).margin (0.05));
        CHECK (r.energyShareDb == Catch::Approx (-3.01).margin (0.05));
        // Independent noise is never exactly uncorrelated over a finite file: the per-band estimate
        // scatters by about 1 / sqrt(bins x frames), most in the low bands, which hold few bins.
        for (const auto& f : r.fitBands)
        {
            CAPTURE (f.centreHz);
            REQUIRE (f.valid);
            CHECK (f.fitDb == Catch::Approx (0.0).margin (f.centreHz < 125.0 ? 0.4 : 0.2));
        }
    }

    SECTION ("a stem holding only half its part (the rest bled elsewhere) reads -6 dB")
    {
        const auto r = analyse (stereo (test::scaled (a, 0.5f), test::scaled (a, 0.5f)), stereo (mix, mix));
        REQUIRE (r.stemFitValid);
        CHECK (r.stemFitDb == Catch::Approx (-6.02).margin (0.05));
    }

    SECTION ("a stem carrying as much junk as content (not in the mix) reads +6 dB")
    {
        const auto junk = test::noise (n, 0.25f, 13);
        const auto stem = test::sum (a, junk);
        const auto r = analyse (stereo (stem, stem), stereo (mix, mix));
        REQUIRE (r.stemFitValid);
        CHECK (r.stemFitDb == Catch::Approx (6.02).margin (0.05));
    }

    SECTION ("an inverted stem has no fit")
    {
        const auto r = analyse (stereo (test::scaled (a, -1.0f), test::scaled (a, -1.0f)), stereo (mix, mix));
        CHECK_FALSE (r.stemFitValid);
    }
}

TEST_CASE ("Stem fit per octave band", "[tools][null][fit]")
{
    const std::size_t n = 5 * 44100;
    const auto low = test::sine (125.0, kSampleRate, n, 0.25f);
    const auto high = test::sine (2000.0, kSampleRate, n, 0.25f);
    const auto mix = test::sum (low, high);
    // The low part is all here; only half the high part is (the rest is in another stem).
    const auto stem = test::sum (low, test::scaled (high, 0.5f));
    const auto r = analyse (stereo (stem, stem), stereo (mix, mix));

    const auto fitAt = [&] (double hz) {
        for (const auto& f : r.fitBands)
            if (hz >= f.centreHz / 1.5 && hz < f.centreHz * 1.5)
                return f;
        FAIL ("no fit band near " << hz);
        return tools::BandFit {};
    };
    REQUIRE (fitAt (125.0).valid);
    CHECK (fitAt (125.0).fitDb == Catch::Approx (0.0).margin (0.05));
    REQUIRE (fitAt (2000.0).valid);
    CHECK (fitAt (2000.0).fitDb == Catch::Approx (-6.02).margin (0.05));
    CHECK_FALSE (fitAt (8000.0).valid); // nothing there in either signal
}

TEST_CASE ("Stem fit uncertainty grows as the stem's share of a band shrinks", "[tools][null][fit]")
{
    const std::size_t n = 5 * 44100;
    const auto a = test::noise (n, 0.25f, 21);
    const auto rest = test::noise (n, 0.25f, 22);
    const auto bandAt = [] (const tools::NullReport& r, double hz) {
        for (const auto& f : r.fitBands)
            if (hz >= f.centreHz / 1.5 && hz < f.centreHz * 1.5)
                return f;
        return tools::BandFit {};
    };

    const auto equal = analyse (stereo (a, a), stereo (test::sum (a, rest), test::sum (a, rest)));
    const auto quiet = test::scaled (a, 0.01f); // -40 dB against the rest
    const auto small = analyse (stereo (quiet, quiet), stereo (test::sum (quiet, rest), test::sum (quiet, rest)));

    for (double hz : { 62.5, 1000.0 })
    {
        const auto e = bandAt (equal, hz), s = bandAt (small, hz);
        REQUIRE (e.valid);
        CHECK (e.uncertaintyDb < 0.5);
        CHECK (std::abs (e.fitDb) < 3.0 * e.uncertaintyDb + 0.01); // the scatter is the size the estimate predicts
        CHECK ((! s.valid || s.uncertaintyDb > 10.0 * e.uncertaintyDb));
    }
}

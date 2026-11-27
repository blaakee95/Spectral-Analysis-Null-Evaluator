#include "dsp/analysis/Capture.h"
#include "dsp/analysis/NullResidual.h"
#include "dsp/analysis/NullSummary.h"
#include "NullReport.h"
#include "TestSignals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace sane;
using analysis::NullSummary;
using analysis::NullSummaryWindow;
using analysis::NullSums;
using Catch::Approx;

namespace
{
constexpr double kSampleRate = 44100.0;

NullSummary summarise (const std::vector<float>& stems, const std::vector<float>& ref)
{
    NullSums sums;
    sums.add (stems.data(), ref.data(), std::min (stems.size(), ref.size()));
    return analysis::summariseNull (sums, kSampleRate);
}

double dbToGain (double db) { return std::pow (10.0, db / 20.0); }
} // namespace

TEST_CASE ("Identical signals: no level offset and a perfect null", "[analysis][summary]")
{
    const auto x = test::noise (44100);
    const auto s = summarise (x, x);
    CHECK (s.valid);
    CHECK (s.seconds == Approx (1.0));
    CHECK (s.offsetValid);
    CHECK (s.levelOffsetDb == Approx (0.0).margin (1e-9));
    CHECK (s.nullDb == analysis::kNullFloorDb);
    CHECK (s.offsetRemovedNullDb < -120.0);
}

TEST_CASE ("A pure level offset is reported and removed", "[analysis][summary]")
{
    // Love Come Down's stems sum about +2.5 dB hot: the plain null is poor, the null after the offset is near perfect.
    const auto ref = test::noise (44100);
    const auto stems = test::scaled (ref, static_cast<float> (dbToGain (2.5)));
    const auto s = summarise (stems, ref);
    CHECK (s.levelOffsetDb == Approx (2.5).margin (1e-4));
    CHECK (s.nullDb == Approx (20.0 * std::log10 (dbToGain (2.5) - 1.0)).margin (1e-3)); // about -9.5 dB
    CHECK (s.offsetRemovedNullDb < -100.0);
}

TEST_CASE ("Uncorrelated error is not mistaken for a level offset", "[analysis][summary]")
{
    const auto ref = test::noise (441000, 0.25f, 1);
    const auto error = test::noise (441000, 0.025f, 2); // -20 dB relative to the reference
    const auto s = summarise (test::sum (ref, error), ref);
    CHECK (s.levelOffsetDb == Approx (0.0).margin (0.02));
    CHECK (s.nullDb == Approx (-20.0).margin (0.1));
    CHECK (s.offsetRemovedNullDb == Approx (-20.0).margin (0.1));
}

TEST_CASE ("Inverted polarity: null about +6 dB, no level offset", "[analysis][summary]")
{
    const auto ref = test::noise (44100);
    const auto s = summarise (test::scaled (ref, -1.0f), ref);
    CHECK (s.valid);
    CHECK_FALSE (s.offsetValid);
    CHECK (s.nullDb == Approx (20.0 * std::log10 (2.0)).margin (1e-6));
}

TEST_CASE ("A silent reference gives no valid summary", "[analysis][summary]")
{
    const auto stems = test::noise (44100);
    const std::vector<float> silence (44100, 0.0f);
    CHECK_FALSE (summarise (stems, silence).valid);
    CHECK_FALSE (summarise (stems, test::scaled (test::noise (44100), 1e-4f)).valid); // -80 dBFS: under the gate
    CHECK_FALSE (analysis::summariseNull (NullSums {}, kSampleRate).valid);
}

TEST_CASE ("The summary's null matches computeNullResidual", "[analysis][summary]")
{
    const auto ref = test::sum (test::sine (440.0, kSampleRate, 44100), test::noise (44100, 0.1f));
    const auto stems = test::sum (test::scaled (ref, 0.9f), test::noise (44100, 0.01f, 9));
    CHECK (summarise (stems, ref).nullDb == Approx (analysis::computeNullResidual (stems, ref).residualDb).margin (1e-6));
}

TEST_CASE ("sane_analyze's gain figures come from the same summary", "[analysis][summary][tools]")
{
    const auto ref = test::noise (88200, 0.25f, 3);
    const auto stems = test::sum (test::scaled (ref, static_cast<float> (dbToGain (2.49))), test::noise (88200, 0.02f, 4));
    tools::AudioFile s, r;
    s.sampleRate = r.sampleRate = kSampleRate;
    s.channels = { stems, stems };
    r.channels = { ref, ref };
    tools::NullReport report;
    std::string error;
    REQUIRE (tools::analyseNull (s, r, {}, report, error));
    const auto summary = summarise (stems, ref);
    CHECK (report.gainDb == Approx (summary.levelOffsetDb).margin (1e-9));
    CHECK (report.gainCorrectedNullDb == Approx (summary.offsetRemovedNullDb).margin (1e-9));
    CHECK (report.channelNulls.back().residualDb == Approx (summary.nullDb).margin (1e-6)); // mid
}

TEST_CASE ("The window covers only the most recent signal", "[analysis][summary][window]")
{
    NullSummaryWindow w;
    w.prepare (kSampleRate, 2.0);
    CHECK_FALSE (w.summary().valid);

    const auto ref = test::noise (5 * 44100);
    const auto hot = test::scaled (ref, static_cast<float> (dbToGain (6.0)));
    const auto matched = ref;

    // 3 s at +6 dB, then 2 s matched: only the matched part is left in a 2 s window.
    w.push (hot.data(), ref.data(), 3 * 44100);
    CHECK (w.summary().levelOffsetDb == Approx (6.0).margin (1e-3));
    w.push (matched.data() + 3 * 44100, ref.data() + 3 * 44100, 2 * 44100);
    const auto s = w.summary();
    CHECK (s.seconds == Approx (2.0));
    CHECK (s.levelOffsetDb == Approx (0.0).margin (1e-6));
}

TEST_CASE ("The window holds its value through silence", "[analysis][summary][window]")
{
    NullSummaryWindow w;
    w.prepare (kSampleRate, 2.0);
    const auto ref = test::noise (2 * 44100);
    const auto stems = test::scaled (ref, static_cast<float> (dbToGain (-3.0)));
    w.push (stems.data(), ref.data(), ref.size());
    const auto before = w.summary();

    const std::vector<float> silence (10 * 44100, 0.0f);
    w.push (silence.data(), silence.data(), silence.size());
    const auto after = w.summary();
    CHECK (after.valid);
    CHECK (after.seconds == Approx (before.seconds));
    CHECK (after.levelOffsetDb == Approx (-3.0).margin (1e-3));
}

TEST_CASE ("The window doesn't depend on how the audio is split into blocks", "[analysis][summary][window]")
{
    const auto ref = test::noise (3 * 44100, 0.25f, 5);
    const auto stems = test::sum (test::scaled (ref, 1.1f), test::noise (3 * 44100, 0.01f, 6));

    NullSummaryWindow whole, pieces;
    whole.prepare (kSampleRate, 10.0);
    pieces.prepare (kSampleRate, 10.0);
    whole.push (stems.data(), ref.data(), ref.size());
    for (std::size_t i = 0, step = 1; i < ref.size(); i += step, step = step * 3 % 1000 + 1)
        pieces.push (stems.data() + i, ref.data() + i, std::min (step, ref.size() - i));

    const auto a = whole.summary(), b = pieces.summary();
    CHECK (a.seconds == b.seconds);
    CHECK (a.levelOffsetDb == Approx (b.levelOffsetDb).margin (1e-9));
    CHECK (a.nullDb == Approx (b.nullDb).margin (1e-9));
    CHECK (a.offsetRemovedNullDb == Approx (b.offsetRemovedNullDb).margin (1e-9));
}

TEST_CASE ("A capture summarises the whole snapshot, skipping packets without a reference", "[analysis][summary][capture]")
{
    using analysis::kCapturePacketSize;
    analysis::CaptureRing ring;
    ring.prepare (kSampleRate, 5.0);

    const std::size_t packets = 2 * 44100 / kCapturePacketSize;
    const auto ref = test::noise (packets * kCapturePacketSize, 0.25f, 11);
    const auto stems = test::scaled (ref, static_cast<float> (dbToGain (1.5)));
    const auto junk = test::noise (kCapturePacketSize, 0.9f, 12); // unrelated stems while the sidechain was disconnected
    const std::vector<float> noRef (kCapturePacketSize, 0.0f);

    for (std::size_t p = 0; p < packets; ++p)
    {
        if (p % 10 == 5)
        {
            analysis::CapturePacketInfo missing;
            missing.refPresent = false;
            ring.push (junk.data(), noRef.data(), missing);
        }
        ring.push (stems.data() + p * kCapturePacketSize, ref.data() + p * kCapturePacketSize, {});
    }

    const analysis::CaptureAnalysis capture (ring.snapshot());
    const auto& s = capture.nullSummary();
    CHECK (s.valid);
    CHECK (s.levelOffsetDb == Approx (1.5).margin (1e-3));
    CHECK (s.offsetRemovedNullDb < -100.0);
    // Summed over whole 0.1 s blocks of the packets with a reference.
    CHECK (s.seconds == Approx (static_cast<double> (packets * kCapturePacketSize) / kSampleRate).margin (0.1));
}

TEST_CASE ("Single stem: energy share and stem fit", "[analysis][summary][fit]")
{
    const std::size_t n = 5 * 44100;
    const auto a = test::noise (n, 0.25f, 31);    // this stem's part of the mix
    const auto rest = test::noise (n, 0.25f, 32); // everything else
    const auto mix = test::sum (a, rest);

    const auto clean = summarise (a, mix);
    CHECK (clean.energyShareDb == Approx (-3.01).margin (0.05));
    REQUIRE (clean.fitValid);
    CHECK (clean.stemFitDb == Approx (0.0).margin (0.05));

    const auto partial = summarise (test::scaled (a, 0.5f), mix); // half of it is in another stem
    REQUIRE (partial.fitValid);
    CHECK (partial.stemFitDb == Approx (-6.02).margin (0.05));

    const auto extra = summarise (test::sum (a, test::noise (n, 0.25f, 33)), mix); // as much junk as content
    REQUIRE (extra.fitValid);
    CHECK (extra.stemFitDb == Approx (6.02).margin (0.05));

    CHECK_FALSE (summarise (test::scaled (a, -1.0f), mix).fitValid); // inverted: no fit

    // The full sum against itself: fit 0, share 0.
    const auto full = summarise (mix, mix);
    CHECK (full.energyShareDb == Approx (0.0).margin (1e-9));
    CHECK (full.stemFitDb == Approx (0.0).margin (1e-9));
}

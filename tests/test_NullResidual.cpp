#include "dsp/analysis/NullResidual.h"
#include "TestSignals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using namespace sane;

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr std::size_t kLength = 48000;
} // namespace

TEST_CASE ("Stems that sum exactly to the master null completely", "[null]")
{
    const auto stemA = test::sine (220.0, kSampleRate, kLength);
    const auto stemB = test::noise (kLength);
    const auto master = test::sum (stemA, stemB);

    const auto r = analysis::computeNullResidual (test::sum (stemA, stemB), master);
    CHECK (r.residualDb == analysis::kNullFloorDb);
}

TEST_CASE ("A missing stem leaves a residual at that stem's level", "[null]")
{
    const auto stemA = test::sine (220.0, kSampleRate, kLength, 0.5f);
    const auto stemB = test::sine (1000.0, kSampleRate, kLength, 0.5f);
    const auto master = test::sum (stemA, stemB);

    // Only stem A present: residual is -stemB, equal in level to half the master's power -> about -3 dB.
    const auto r = analysis::computeNullResidual (stemA, master);
    CHECK (r.residualDb == Catch::Approx (-3.01).margin (0.05));
}

TEST_CASE ("A small gain error gives the expected residual", "[null]")
{
    const auto master = test::noise (kLength);
    const auto stems = test::scaled (master, 1.01f); // +1% gain

    const auto r = analysis::computeNullResidual (stems, master);
    CHECK (r.residualDb == Catch::Approx (-40.0).margin (0.05));
}

TEST_CASE ("A timing offset ruins the null", "[null]")
{
    const auto master = test::noise (kLength);
    const auto stems = test::delayed (master, 1);

    const auto r = analysis::computeNullResidual (stems, master);
    CHECK (r.residualDb > -6.0); // uncorrelated noise offset by one sample: about +3 dB
}

TEST_CASE ("Empty or silent input reports the floor", "[null]")
{
    CHECK (analysis::computeNullResidual ({}, {}).residualDb == analysis::kNullFloorDb);

    const std::vector<float> silence (128, 0.0f);
    CHECK (analysis::computeNullResidual (silence, silence).residualDb == analysis::kNullFloorDb);
}

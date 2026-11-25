#include "dsp/safety/OutputGuard.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <vector>

using sane::safety::guardSamples;

TEST_CASE ("Safe audio passes through untouched", "[guard]")
{
    std::vector<float> x { 0.0f, 0.5f, -0.5f, 1.0f, -1.0f };
    const auto original = x;

    CHECK (guardSamples (x.data(), x.size()) == 0);
    CHECK (x == original);
}

TEST_CASE ("NaN and infinities become silence", "[guard]")
{
    std::vector<double> x { std::numeric_limits<double>::quiet_NaN(),
                            std::numeric_limits<double>::infinity(),
                            -std::numeric_limits<double>::infinity(),
                            0.25 };

    CHECK (guardSamples (x.data(), x.size()) == 3);
    CHECK (x == std::vector<double> { 0.0, 0.0, 0.0, 0.25 });
}

TEST_CASE ("Overs are hard-clipped to the ceiling", "[guard]")
{
    std::vector<float> x { 2.0f, -3.0f, 0.9f };

    CHECK (guardSamples (x.data(), x.size()) == 2);
    CHECK (x == std::vector<float> { 1.0f, -1.0f, 0.9f });

    std::vector<float> y { 0.75f, -0.75f };
    CHECK (guardSamples (y.data(), y.size(), 0.5f) == 2);
    CHECK (y == std::vector<float> { 0.5f, -0.5f });
}

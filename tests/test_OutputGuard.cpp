#include "dsp/safety/OutputGuard.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <vector>

using sane::safety::guardSamples;

TEST_CASE ("Finite audio passes through untouched, overs included", "[guard]")
{
    std::vector<float> x { 0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 2.0f, -3.0f, 1e30f, std::numeric_limits<float>::max() };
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

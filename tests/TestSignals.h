#pragma once

#include <cmath>
#include <cstddef>
#include <random>
#include <vector>

/** Deterministic test signals generated in code, so no audio files are needed. */
namespace sane::test
{
inline constexpr double kPi = 3.14159265358979323846;

inline std::vector<float> sine (double freqHz, double sampleRate, std::size_t numSamples, float amplitude = 0.5f)
{
    std::vector<float> out (numSamples);
    for (std::size_t i = 0; i < numSamples; ++i)
        out[i] = amplitude * static_cast<float> (std::sin (2.0 * kPi * freqHz * static_cast<double> (i) / sampleRate));
    return out;
}

inline std::vector<float> noise (std::size_t numSamples, float amplitude = 0.25f, unsigned seed = 1234)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> dist (-amplitude, amplitude);
    std::vector<float> out (numSamples);
    for (auto& s : out)
        s = dist (rng);
    return out;
}

inline std::vector<float> sum (const std::vector<float>& a, const std::vector<float>& b)
{
    std::vector<float> out (std::min (a.size(), b.size()));
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = a[i] + b[i];
    return out;
}

inline std::vector<float> scaled (std::vector<float> x, float gain)
{
    for (auto& s : x)
        s *= gain;
    return x;
}

/** Delays x by `samples`, padding the start with silence and keeping the length. */
inline std::vector<float> delayed (const std::vector<float>& x, std::size_t samples)
{
    std::vector<float> out (x.size(), 0.0f);
    for (std::size_t i = samples; i < x.size(); ++i)
        out[i] = x[i - samples];
    return out;
}
} // namespace sane::test

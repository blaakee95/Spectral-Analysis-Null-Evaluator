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

/** A biquad filter from the RBJ Audio EQ Cookbook, with its exact frequency response, so tests can
    check the display against the analytic answer. Coefficients normalised by a0. */
struct Biquad
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

    static Biquad peaking (double freqHz, double gainDb, double q, double sampleRate)
    {
        const double a = std::pow (10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * freqHz / sampleRate;
        const double alpha = std::sin (w0) / (2.0 * q);
        const double a0 = 1.0 + alpha / a;
        return { (1.0 + alpha * a) / a0, -2.0 * std::cos (w0) / a0, (1.0 - alpha * a) / a0, -2.0 * std::cos (w0) / a0, (1.0 - alpha / a) / a0 };
    }

    /** High shelf with slope S = 1. */
    static Biquad highShelf (double freqHz, double gainDb, double sampleRate)
    {
        const double a = std::pow (10.0, gainDb / 40.0);
        const double w0 = 2.0 * kPi * freqHz / sampleRate;
        const double c = std::cos (w0);
        const double alpha = std::sin (w0) / 2.0 * std::sqrt (2.0); // S = 1
        const double sa = 2.0 * std::sqrt (a) * alpha;
        const double a0 = (a + 1.0) - (a - 1.0) * c + sa;
        return { a * ((a + 1.0) + (a - 1.0) * c + sa) / a0, -2.0 * a * ((a - 1.0) + (a + 1.0) * c) / a0,
                 a * ((a + 1.0) + (a - 1.0) * c - sa) / a0, 2.0 * ((a - 1.0) - (a + 1.0) * c) / a0,
                 ((a + 1.0) - (a - 1.0) * c - sa) / a0 };
    }

    /** Filters x (direct form I, in double). */
    std::vector<float> apply (const std::vector<float>& x) const
    {
        std::vector<float> out (x.size());
        double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
        for (std::size_t i = 0; i < x.size(); ++i)
        {
            const double y = b0 * x[i] + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1;
            x1 = x[i];
            y2 = y1;
            y1 = y;
            out[i] = static_cast<float> (y);
        }
        return out;
    }

    /** |H|^2 at freqHz, from the transfer function. */
    double powerResponse (double freqHz, double sampleRate) const
    {
        const double w = 2.0 * kPi * freqHz / sampleRate;
        const double cr1 = std::cos (w), ci1 = -std::sin (w), cr2 = std::cos (2.0 * w), ci2 = -std::sin (2.0 * w);
        const double nr = b0 + b1 * cr1 + b2 * cr2, ni = b1 * ci1 + b2 * ci2;
        const double dr = 1.0 + a1 * cr1 + a2 * cr2, di = a1 * ci1 + a2 * ci2;
        return (nr * nr + ni * ni) / (dr * dr + di * di);
    }
};
} // namespace sane::test

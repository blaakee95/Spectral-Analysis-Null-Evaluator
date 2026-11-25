#include "dsp/analysis/Fft.h"

#include <cassert>
#include <cmath>
#include <utility>

namespace sane::analysis
{
Fft::Fft (std::size_t size)
    : n (size), bitReversed (size), twiddles (size / 2), scratch (size)
{
    assert (size >= 2 && (size & (size - 1)) == 0);

    std::size_t bits = 0;
    while ((std::size_t { 1 } << bits) < n)
        ++bits;

    for (std::size_t i = 0; i < n; ++i)
    {
        std::size_t r = 0;
        for (std::size_t b = 0; b < bits; ++b)
            if (i & (std::size_t { 1 } << b))
                r |= std::size_t { 1 } << (bits - 1 - b);
        bitReversed[i] = r;
    }

    constexpr double kTwoPi = 6.28318530717958647692;
    for (std::size_t k = 0; k < n / 2; ++k)
    {
        const double phase = -kTwoPi * static_cast<double> (k) / static_cast<double> (n);
        twiddles[k] = Complex (static_cast<float> (std::cos (phase)), static_cast<float> (std::sin (phase)));
    }
}

void Fft::forward (Complex* data) const noexcept
{
    for (std::size_t i = 0; i < n; ++i)
        if (i < bitReversed[i])
            std::swap (data[i], data[bitReversed[i]]);

    for (std::size_t len = 2; len <= n; len <<= 1)
    {
        const std::size_t half = len / 2;
        const std::size_t stride = n / len;
        for (std::size_t start = 0; start < n; start += len)
        {
            for (std::size_t k = 0; k < half; ++k)
            {
                const Complex t = twiddles[k * stride] * data[start + k + half];
                const Complex u = data[start + k];
                data[start + k] = u + t;
                data[start + k + half] = u - t;
            }
        }
    }
}

void Fft::forwardReal (const float* in, Complex* out) noexcept
{
    for (std::size_t i = 0; i < n; ++i)
        scratch[i] = Complex (in[i], 0.0f);

    forward (scratch.data());

    for (std::size_t k = 0; k <= n / 2; ++k)
        out[k] = scratch[k];
}

void Fft::forwardTwoReal (const float* a, const float* b, Complex* outA, Complex* outB) noexcept
{
    // Transform z = a + i*b. Since a and b are real, their spectra are Hermitian, so
    // A[k] = (Z[k] + conj(Z[n-k])) / 2 and B[k] = (Z[k] - conj(Z[n-k])) / (2i).
    for (std::size_t i = 0; i < n; ++i)
        scratch[i] = Complex (a[i], b[i]);

    forward (scratch.data());

    for (std::size_t k = 0; k <= n / 2; ++k)
    {
        const Complex z = scratch[k];
        const Complex zc = std::conj (scratch[(n - k) & (n - 1)]);
        outA[k] = 0.5f * (z + zc);
        outB[k] = Complex (0.0f, -0.5f) * (z - zc);
    }
}
} // namespace sane::analysis

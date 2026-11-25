#include "dsp/analysis/Fft.h"
#include "TestSignals.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <complex>
#include <vector>

using namespace sane;
using Complex = analysis::Fft::Complex;

namespace
{
std::vector<std::complex<double>> naiveDft (const std::vector<float>& re, const std::vector<float>& im)
{
    const std::size_t n = re.size();
    std::vector<std::complex<double>> out (n);
    for (std::size_t k = 0; k < n; ++k)
    {
        std::complex<double> sum;
        for (std::size_t t = 0; t < n; ++t)
        {
            const double phase = -2.0 * test::kPi * static_cast<double> ((k * t) % n) / static_cast<double> (n);
            sum += std::complex<double> (re[t], im[t]) * std::polar (1.0, phase);
        }
        out[k] = sum;
    }
    return out;
}

// Error relative to the transform's natural scale (sqrt(n) for unit-variance input).
template <typename A, typename B>
double maxScaledError (const A& got, const B& want, std::size_t count, std::size_t n)
{
    double worst = 0.0;
    for (std::size_t k = 0; k < count; ++k)
        worst = std::max (worst, std::abs (std::complex<double> (got[k]) - want[k]));
    return worst / std::sqrt (static_cast<double> (n));
}
} // namespace

TEST_CASE ("Complex FFT matches a naive DFT", "[fft]")
{
    for (std::size_t n : { 8u, 64u, 512u, 4096u })
    {
        const auto re = test::noise (n, 1.0f, 11);
        const auto im = test::noise (n, 1.0f, 22);

        std::vector<Complex> data (n);
        for (std::size_t i = 0; i < n; ++i)
            data[i] = Complex (re[i], im[i]);

        analysis::Fft fft (n);
        fft.forward (data.data());

        INFO ("n = " << n);
        CHECK (maxScaledError (data, naiveDft (re, im), n, n) < 1e-5);
    }
}

TEST_CASE ("Real-input FFT helpers match a naive DFT", "[fft]")
{
    for (std::size_t n : { 8u, 256u, 4096u })
    {
        const auto a = test::noise (n, 1.0f, 33);
        const auto b = test::noise (n, 1.0f, 44);
        const std::vector<float> zeros (n, 0.0f);
        const auto wantA = naiveDft (a, zeros);
        const auto wantB = naiveDft (b, zeros);

        analysis::Fft fft (n);
        std::vector<Complex> outA (n / 2 + 1), outB (n / 2 + 1), single (n / 2 + 1);

        fft.forwardReal (a.data(), single.data());
        fft.forwardTwoReal (a.data(), b.data(), outA.data(), outB.data());

        INFO ("n = " << n);
        CHECK (maxScaledError (single, wantA, n / 2 + 1, n) < 1e-5);
        CHECK (maxScaledError (outA, wantA, n / 2 + 1, n) < 1e-5);
        CHECK (maxScaledError (outB, wantB, n / 2 + 1, n) < 1e-5);
    }
}

TEST_CASE ("FFT of silence is exactly silent", "[fft]")
{
    analysis::Fft fft (1024);
    const std::vector<float> zeros (1024, 0.0f);
    std::vector<Complex> out (513, Complex (1.0f, 1.0f));
    fft.forwardReal (zeros.data(), out.data());
    for (const auto& c : out)
        CHECK (c == Complex (0.0f, 0.0f));
}

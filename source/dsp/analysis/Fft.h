#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace sane::analysis
{
/** Iterative radix-2 FFT for power-of-two sizes. No dependencies, so the DSP tests
    build without iPlug2.

    Not realtime-safe to construct (it allocates); forward() and the real-input helpers
    don't allocate. One instance must not be used from two threads at once. */
class Fft
{
public:
    using Complex = std::complex<float>;

    /** `size` must be a power of two, at least 2. */
    explicit Fft (std::size_t size);

    std::size_t size() const noexcept { return n; }

    /** In-place forward transform of `size()` complex values (no scaling). */
    void forward (Complex* data) const noexcept;

    /** Forward transform of one real signal of `size()` samples.
        Writes the `size()/2 + 1` non-negative-frequency bins to `out`. */
    void forwardReal (const float* in, Complex* out) noexcept;

    /** Forward transforms of two real signals at the cost of one complex FFT.
        Writes `size()/2 + 1` bins of each to `outA` and `outB`. */
    void forwardTwoReal (const float* a, const float* b, Complex* outA, Complex* outB) noexcept;

private:
    std::size_t n;
    std::vector<std::size_t> bitReversed;
    std::vector<Complex> twiddles; // e^{-2*pi*i*k/n}, k < n/2
    std::vector<Complex> scratch;
};
} // namespace sane::analysis

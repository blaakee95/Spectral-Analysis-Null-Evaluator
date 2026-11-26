// Known-answer tests for the spectrum display (.dev/docs/verification-plan.md, Part 2).
//
// Each expected value is computed from the documented spec (.dev/docs/metrics.md, "Spectral delta"),
// not from the analyzer's code: specBand() below rebuilds each display point's bins independently,
// and the expected figures apply analytic maths (filter responses, delay responses, Parseval) over
// exactly those bins, including the Hann window's own smoothing (its kernel |W|^2, computed by direct
// DTFT). If the analyzer and the spec disagree, these fail.
//
// The noise-driven cases need several seconds of signal at every sample rate to average out, which is
// too slow for the Debug suite, so they're hidden. Run them in Release after any analysis change:
//   cmake --build --preset vs-release --target sane_tests
//   ./build/vs/tests/Release/sane_tests.exe "[accuracy]"
// T6 guards a documented, deliberate bias (the peak-reading display) rather than an exact answer.

#include "dsp/analysis/SpectrumAnalyzer.h"
#include "TestSignals.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <complex>
#include <vector>

using namespace sane;
using analysis::DisplayFrame;
using analysis::kSpectrumPoints;
using analysis::SpectrumAnalyzer;

namespace
{
constexpr double kRates[] = { 44100.0, 48000.0, 96000.0, 192000.0 };

/** The bins a display point covers, from the spec: the bins inside 1/6 octave around the point
    (clipped at Nyquist). With at least two bins inside, the point is their mean power; otherwise
    the power is interpolated linearly at the point's own frequency. */
struct SpecBand
{
    bool aboveNyquist = false;
    bool interpolated = false;
    std::size_t first = 0, last = 0; ///< averaged bins, inclusive
    double fractionalBin = 0.0;      ///< interpolation position
};

SpecBand specBand (std::size_t point, double fs)
{
    const double n = static_cast<double> (SpectrumAnalyzer::fftSizeFor (fs));
    const double binHz = fs / n;
    const double centre = analysis::spectrumPointHz (point);
    SpecBand b;
    if (centre >= fs / 2.0)
    {
        b.aboveNyquist = true;
        return b;
    }
    const double lo = centre * std::pow (2.0, -1.0 / 12.0), hi = std::min (centre * std::pow (2.0, 1.0 / 12.0), fs / 2.0);
    std::size_t first = 0;
    while (static_cast<double> (first) * binHz < lo)
        ++first;
    std::size_t last = first;
    while (static_cast<double> (last + 1) * binHz <= hi)
        ++last;
    const bool twoOrMore = static_cast<double> (first) * binHz <= hi && last > first;
    if (twoOrMore)
    {
        b.first = first;
        b.last = last;
    }
    else
    {
        b.interpolated = true;
        b.fractionalBin = centre / binHz;
    }
    return b;
}

double binHz (std::size_t k, double fs) { return static_cast<double> (k) * fs / static_cast<double> (SpectrumAnalyzer::fftSizeFor (fs)); }

/** The spec's window: periodic Hann of length n, w(i) = 0.5 - 0.5 cos (2 pi i / n). */
double hann (std::size_t i, std::size_t n) { return 0.5 - 0.5 * std::cos (2.0 * test::kPi * static_cast<double> (i) / static_cast<double> (n)); }

/** |W(nu)|^2 of that window at offsets nu (in bins) from -kRange to +kRange, by direct DTFT (not the FFT code).
    A bin of a windowed stationary signal measures the signal's power spectrum weighted by this kernel. */
struct WindowKernel
{
    static constexpr double kRange = 8.0, kStep = 1.0 / 16.0;
    std::vector<double> nu, weight;
    double total = 0.0;
};

const WindowKernel& windowKernel (std::size_t n)
{
    static std::vector<std::pair<std::size_t, WindowKernel>> cache;
    for (const auto& [size, k] : cache)
        if (size == n)
            return k;
    WindowKernel k;
    for (double v = -WindowKernel::kRange; v <= WindowKernel::kRange + 1e-9; v += WindowKernel::kStep)
    {
        std::complex<double> sum;
        for (std::size_t i = 0; i < n; ++i)
            sum += hann (i, n) * std::polar (1.0, -2.0 * test::kPi * v * static_cast<double> (i) / static_cast<double> (n));
        k.nu.push_back (v);
        k.weight.push_back (std::norm (sum));
        k.total += std::norm (sum);
    }
    cache.emplace_back (n, std::move (k));
    return cache.back().second;
}

/** Expected power of bin k, relative to white noise of the same variance, for white noise shaped by a
    power response `response (hz)`: the response weighted by the window kernel around the bin. */
template <typename Response>
double windowedResponse (std::size_t k, double fs, Response response)
{
    const std::size_t n = SpectrumAnalyzer::fftSizeFor (fs);
    const auto& kernel = windowKernel (n);
    double sum = 0.0;
    for (std::size_t j = 0; j < kernel.nu.size(); ++j)
        sum += kernel.weight[j] * response ((static_cast<double> (k) + kernel.nu[j]) * fs / static_cast<double> (n));
    return sum / kernel.total;
}

/** Window autocorrelation at lag d, relative to lag 0: sum w(i) w(i + d) / sum w(i)^2. */
double windowCorrelation (std::size_t d, std::size_t n)
{
    double num = 0.0, den = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        den += hann (i, n) * hann (i, n);
        if (i + d < n)
            num += hann (i, n) * hann (i + d, n);
    }
    return num / den;
}

/** Applies a band to a per-bin quantity (any type that interpolates linearly: power, complex cross-spectrum). */
template <typename T, typename PerBin>
T bandValue (const SpecBand& b, PerBin perBin)
{
    if (b.interpolated)
    {
        const auto k0 = static_cast<std::size_t> (b.fractionalBin);
        const double frac = b.fractionalBin - static_cast<double> (k0);
        const T v0 = perBin (k0), v1 = perBin (k0 + 1);
        return v0 + frac * (v1 - v0);
    }
    T sum {};
    for (std::size_t k = b.first; k <= b.last; ++k)
        sum += perBin (k);
    return sum / static_cast<double> (b.last - b.first + 1);
}

/** Runs the analyzer over the signals and returns the frames after `settleSeconds`. */
std::vector<DisplayFrame> settledFrames (double fs, const std::vector<float>& stems, const std::vector<float>& ref, double settleSeconds = 0.5)
{
    SpectrumAnalyzer a;
    a.prepare (fs);
    std::vector<DisplayFrame> frames;
    std::size_t pos = 0;
    const auto settle = static_cast<std::size_t> (settleSeconds * fs);
    for (; pos < stems.size(); pos += 1000)
    {
        const std::size_t n = std::min<std::size_t> (1000, stems.size() - pos);
        a.push (stems.data() + pos, ref.data() + pos, n, [&] (const DisplayFrame& f) {
            if (pos >= settle)
                frames.push_back (f);
        });
    }
    REQUIRE (frames.size() > 10);
    return frames;
}

/** Per point, the mean over frames of `value (frame, point)`. */
template <typename Value>
std::vector<double> meanOverFrames (const std::vector<DisplayFrame>& frames, Value value)
{
    std::vector<double> out (kSpectrumPoints, 0.0);
    for (const auto& f : frames)
        for (std::size_t i = 0; i < kSpectrumPoints; ++i)
            out[i] += value (f, i);
    for (auto& v : out)
        v /= static_cast<double> (frames.size());
    return out;
}

std::vector<double> meanDelta (const std::vector<DisplayFrame>& frames)
{
    return meanOverFrames (frames, [] (const DisplayFrame& f, std::size_t i) { return static_cast<double> (f.stemsDb[i] - f.refDb[i]); });
}

std::vector<double> meanResidualDepth (const std::vector<DisplayFrame>& frames)
{
    return meanOverFrames (frames, [] (const DisplayFrame& f, std::size_t i) { return static_cast<double> (f.residualDb[i] - f.refDb[i]); });
}

double toDb (double power) { return 10.0 * std::log10 (power); }

std::vector<float> noiseFor (double fs, double seconds, unsigned seed = 21)
{
    return test::noise (static_cast<std::size_t> (fs * seconds), 0.25f, seed);
}
} // namespace

TEST_CASE ("Accuracy: the spec's bands cover the expected bins", "[spectrum][bands]")
{
    // Sanity check of the test's own band helper: every point below Nyquist is either averaged or
    // interpolated, and averaged bands are about 1/6 octave wide.
    for (double fs : kRates)
        for (std::size_t i = 0; i < kSpectrumPoints; ++i)
        {
            const auto b = specBand (i, fs);
            REQUIRE_FALSE (b.aboveNyquist); // 20 kHz is below every supported Nyquist frequency
            if (! b.interpolated)
            {
                const double width = binHz (b.last, fs) - binHz (b.first, fs);
                CHECK (width <= analysis::spectrumPointHz (i) * (std::pow (2.0, 1.0 / 12.0) - std::pow (2.0, -1.0 / 12.0)) + 1e-9);
            }
        }
}

TEST_CASE ("Accuracy T1: a gain change reads exactly at every point", "[spectrum][.accuracy]")
{
    for (double fs : kRates)
    {
        const auto ref = noiseFor (fs, 1.0);
        for (double gainDb : { -24.0, -0.5, 0.5, 12.0 })
        {
            INFO (fs << " Hz, gain " << gainDb << " dB");
            const double g = std::pow (10.0, gainDb / 20.0);
            const auto frames = settledFrames (fs, test::scaled (ref, static_cast<float> (g)), ref);
            const auto delta = meanDelta (frames);
            const auto depth = meanResidualDepth (frames);
            const double expectedDepth = 20.0 * std::log10 (std::abs (g - 1.0));
            int deltaMisses = 0, depthMisses = 0;
            for (std::size_t i = 0; i < kSpectrumPoints; ++i)
            {
                deltaMisses += std::abs (delta[i] - gainDb) > 0.01;
                depthMisses += std::abs (depth[i] - expectedDepth) > 0.05;
            }
            CHECK (deltaMisses == 0);
            CHECK (depthMisses == 0);
        }
    }
}

TEST_CASE ("Accuracy T2: an EQ'd copy reads as the filter's exact response", "[spectrum][.accuracy]")
{
    for (double fs : kRates)
    {
        const auto ref = noiseFor (fs, 8.0);
        struct Case
        {
            const char* name;
            test::Biquad filter;
        };
        for (const auto& c : { Case { "+6 dB bell at 1 kHz, Q 1", test::Biquad::peaking (1000.0, 6.0, 1.0, fs) },
                               Case { "-12 dB cut at 200 Hz, Q 2", test::Biquad::peaking (200.0, -12.0, 2.0, fs) },
                               Case { "+6 dB high shelf at 4 kHz", test::Biquad::highShelf (4000.0, 6.0, fs) } })
        {
            const auto delta = meanDelta (settledFrames (fs, c.filter.apply (ref), ref));
            for (std::size_t i = 0; i < kSpectrumPoints; ++i)
            {
                const double hz = analysis::spectrumPointHz (i);
                // White noise: each bin measures |H|^2 weighted by the window kernel, and a point reads the band mean of that.
                const double expected = toDb (bandValue<double> (specBand (i, fs), [&] (std::size_t k) {
                    return windowedResponse (k, fs, [&] (double f) { return c.filter.powerResponse (std::abs (f), fs); });
                }));
                const double tolerance = hz >= 40.0 && hz <= 16000.0 ? 0.2 : 0.5;
                const double err = std::abs (delta[i] - expected);
                INFO (fs << " Hz, " << c.name << ": " << hz << " Hz reads " << delta[i] << " dB, expected " << expected);
                CHECK (err <= tolerance);
            }
        }
    }
}

TEST_CASE ("Accuracy T3: a delay's residual follows 2|sin(pi f d / fs)|, through the window", "[spectrum][.accuracy]")
{
    // For white noise r and stems s(t) = r(t - d), the residual in bin k relative to the reference is exactly
    // 2 (1 - rho_d cos (w_k d)), rho_d the window's autocorrelation at lag d. With rho_d = 1 that is
    // 4 sin^2 (w_k d / 2) = (2 |sin (pi f d / fs)|)^2; the window's edges make rho_d slightly less than 1.
    for (double fs : kRates)
    {
        const auto ref = noiseFor (fs, 8.0);
        const std::size_t n = SpectrumAnalyzer::fftSizeFor (fs);
        for (std::size_t d : { std::size_t { 1 }, std::size_t { 3 } })
        {
            const double rho = windowCorrelation (d, n);
            const auto depth = meanResidualDepth (settledFrames (fs, test::delayed (ref, d), ref));
            for (std::size_t i = 0; i < kSpectrumPoints; ++i)
            {
                const double expected = toDb (bandValue<double> (specBand (i, fs), [&] (std::size_t k) {
                    return 2.0 * (1.0 - rho * std::cos (2.0 * test::kPi * binHz (k, fs) * static_cast<double> (d) / fs));
                }));
                if (expected < -50.0)
                    continue;
                INFO (fs << " Hz, d = " << d << ": " << analysis::spectrumPointHz (i) << " Hz reads " << depth[i] << " dB, expected " << expected);
                CHECK (std::abs (depth[i] - expected) <= 0.3);
            }
        }
    }
}

TEST_CASE ("Accuracy T4: a delay's phase follows -360 f d / fs at every point", "[spectrum][.accuracy][phase]")
{
    for (double fs : kRates)
    {
        const auto ref = noiseFor (fs, 8.0);
        for (std::size_t d : { std::size_t { 1 }, std::size_t { 3 } })
        {
            const auto frames = settledFrames (fs, test::delayed (ref, d), ref);
            const auto& f = frames.back();
            for (std::size_t i = 0; i < kSpectrumPoints; ++i)
            {
                const double hz = analysis::spectrumPointHz (i);
                if (hz < 50.0 || hz > 10000.0)
                    continue;
                // Phase is the angle of the band's summed cross-spectrum; for white noise each bin contributes e^(-j w d).
                const auto c = bandValue<std::complex<double>> (specBand (i, fs), [&] (std::size_t k) {
                    return std::polar (1.0, -2.0 * test::kPi * binHz (k, fs) * static_cast<double> (d) / fs);
                });
                const double expected = std::arg (c) * 180.0 / test::kPi;
                const double err = std::abs (std::remainder (f.phaseDeg[i] - expected, 360.0));
                INFO (fs << " Hz, d = " << d << ": " << hz << " Hz reads " << f.phaseDeg[i] << " deg, expected " << expected);
                CHECK (err <= 1.0);
            }
        }
    }
}

TEST_CASE ("Accuracy T5: a tone reads its exact level through the banding", "[spectrum][.accuracy]")
{
    // A sine of amplitude A exactly on bin k0, through a periodic Hann window scaled so a full-scale sine
    // reads 0 dB in its bin: power A^2 in bin k0 and A^2 / 4 in each neighbour, nothing elsewhere
    // (the Hann window's spectrum has three non-zero bins). Each point reads the band mean of that.
    for (double fs : kRates)
    {
        const double n = static_cast<double> (SpectrumAnalyzer::fftSizeFor (fs));
        for (double targetHz : { 150.0, 1000.0, 5000.0, 15000.0 })
        {
            const auto k0 = static_cast<std::size_t> (std::lround (targetHz * n / fs));
            const double toneHz = static_cast<double> (k0) * fs / n;
            const double amplitude = 0.5;
            const auto tone = test::sine (toneHz, fs, static_cast<std::size_t> (fs * 2.0), static_cast<float> (amplitude));
            const auto frames = settledFrames (fs, tone, tone);
            const auto& f = frames.back();
            const auto power = [&] (std::size_t k) {
                const double a2 = amplitude * amplitude;
                return k == k0 ? a2 : (k + 1 == k0 || k == k0 + 1) ? a2 / 4.0 : 0.0;
            };
            for (std::size_t i = 0; i < kSpectrumPoints; ++i)
            {
                const double expectedPower = bandValue<double> (specBand (i, fs), power);
                INFO (fs << " Hz, tone " << toneHz << " Hz: point " << analysis::spectrumPointHz (i) << " Hz reads " << f.refDb[i]);
                if (expectedPower > 1e-10)
                    CHECK (std::abs (f.refDb[i] - toDb (expectedPower)) <= 0.05);
                else
                    CHECK (f.refDb[i] < -100.0f); // the tone doesn't reach this point's bins
            }
        }
    }
}

TEST_CASE ("Accuracy T6: the display reads noise on its peaks, by design", "[spectrum][.accuracy]")
{
    // Expected per-bin power of white noise with variance s2 through the scaled Hann window: 6 s2 / N.
    // The display smooths in dB with a fast attack and slow release, so it follows the peaks of a
    // fluctuating level and reads noise above its average power, more so in narrow (low) bands with
    // few bins. That's a deliberate design decision (2026-11-26, see .dev/docs/metrics.md "Peak-reading").
    // This guards the documented size of the effect, so a change to the ballistics or banding that
    // alters it is noticed and the docs updated: measured +1.5..+2.8 dB below 1 kHz, +0.4..+1.0 above 5 kHz.
    for (double fs : kRates)
    {
        const auto ref = noiseFor (fs, 4.0);
        const double variance = 0.25 * 0.25 / 3.0; // uniform in [-0.25, 0.25]
        const double expected = toDb (6.0 * variance / static_cast<double> (SpectrumAnalyzer::fftSizeFor (fs)));
        const auto level = meanOverFrames (settledFrames (fs, ref, ref), [] (const DisplayFrame& f, std::size_t i) { return static_cast<double> (f.refDb[i]); });
        for (double hz : { 25.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 5000.0, 15000.0 })
        {
            std::size_t best = 0;
            for (std::size_t i = 0; i < kSpectrumPoints; ++i)
                if (std::abs (std::log (analysis::spectrumPointHz (i) / hz)) < std::abs (std::log (analysis::spectrumPointHz (best) / hz)))
                    best = i;
            const double over = level[best] - expected;
            INFO (fs << " Hz: " << hz << " Hz reads " << over << " dB above the average power");
            CHECK (over > 0.0);
            CHECK (over < (hz >= 5000.0 ? 1.5 : 3.5));
        }
    }
}

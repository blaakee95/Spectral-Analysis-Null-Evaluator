#pragma once

// Helpers for the capture tests: filling a CaptureRing and a signal with hits at known times.

#include "dsp/analysis/Capture.h"
#include "TestSignals.h"

#include <cmath>
#include <cstddef>
#include <vector>

namespace sane::test
{
inline constexpr double kCaptureRate = 44100.0;

/** Pushes whole packets of `stems`/`ref` into `ring`; packet p gets song position songStart + p * packet size. */
inline void feed (analysis::CaptureRing& ring, const std::vector<float>& stems, const std::vector<float>& ref, double songStart = 0.0,
                  bool transport = true)
{
    using analysis::kCapturePacketSize;
    for (std::size_t p = 0; (p + 1) * kCapturePacketSize <= stems.size(); ++p)
    {
        analysis::CapturePacketInfo info;
        info.songSamplePos = transport ? songStart + static_cast<double> (p * kCapturePacketSize) : -1.0;
        ring.push (stems.data() + p * kCapturePacketSize, ref.data() + p * kCapturePacketSize, info);
    }
}

/** Decaying noise bursts at the given times (seconds at kCaptureRate) over a quiet floor. */
inline std::vector<float> bursts (std::size_t length, const std::vector<double>& times)
{
    auto out = noise (length, 0.0003f, 7);
    const auto burst = noise (length, 1.0f, 8);
    for (double t : times)
    {
        const auto start = static_cast<std::size_t> (t * kCaptureRate);
        for (std::size_t i = start; i < length && i < start + 8820; ++i)
            out[i] += 0.5f * burst[i] * static_cast<float> (std::exp (-static_cast<double> (i - start) / 1323.0));
    }
    return out;
}
} // namespace sane::test

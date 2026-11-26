#include "dsp/analysis/Capture.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace sane::analysis
{
void CaptureRing::prepare (double sampleRate, double seconds)
{
    fs = sampleRate;
    const auto packets = static_cast<std::size_t> (std::ceil (std::max (0.0, sampleRate * seconds) / static_cast<double> (kCapturePacketSize)));
    stemsBuf.assign (packets * kCapturePacketSize, 0.0f);
    refBuf.assign (packets * kCapturePacketSize, 0.0f);
    infoBuf.assign (packets, CapturePacketInfo {});
    reset();
}

void CaptureRing::reset() noexcept
{
    nextPacket = 0;
    filledPackets = 0;
}

void CaptureRing::push (const float* stems, const float* ref, const CapturePacketInfo& info) noexcept
{
    if (infoBuf.empty())
        return;
    const std::size_t offset = nextPacket * kCapturePacketSize;
    std::copy (stems, stems + kCapturePacketSize, stemsBuf.begin() + static_cast<std::ptrdiff_t> (offset));
    std::copy (ref, ref + kCapturePacketSize, refBuf.begin() + static_cast<std::ptrdiff_t> (offset));
    infoBuf[nextPacket] = info;
    nextPacket = (nextPacket + 1) % infoBuf.size();
    filledPackets = std::min (filledPackets + 1, infoBuf.size());
}

CaptureSnapshot CaptureRing::snapshot() const
{
    CaptureSnapshot s;
    s.sampleRate = fs;
    const std::size_t total = infoBuf.size();
    const std::size_t first = (nextPacket + total - filledPackets) % std::max<std::size_t> (1, total); // oldest packet
    s.stems.reserve (size());
    s.ref.reserve (size());
    s.packets.reserve (filledPackets);
    for (std::size_t p = 0; p < filledPackets; ++p)
    {
        const std::size_t packet = (first + p) % total;
        const auto begin = static_cast<std::ptrdiff_t> (packet * kCapturePacketSize);
        const auto end = begin + static_cast<std::ptrdiff_t> (kCapturePacketSize);
        s.stems.insert (s.stems.end(), stemsBuf.begin() + begin, stemsBuf.begin() + end);
        s.ref.insert (s.ref.end(), refBuf.begin() + begin, refBuf.begin() + end);
        s.packets.push_back (infoBuf[packet]);
    }
    return s;
}

// -------------------------------------------------------------------------------------------------

CaptureAnalysis::CaptureAnalysis (CaptureSnapshot snapshot)
    : snap (std::move (snapshot))
{
    const std::size_t n = snap.numSamples();
    if (n == 0 || snap.sampleRate <= 0.0)
        return;

    SpectrumAnalyzer spectrum;
    spectrum.prepare (snap.sampleRate);
    hop = spectrum.hopSize();
    fftLen = spectrum.fftSize();
    frameList.reserve (n / hop + 1);
    std::size_t pushed = 0;
    for (std::size_t p = 0; p < snap.packets.size(); ++p)
    {
        const bool refPresent = snap.packets[p].refPresent;
        spectrum.push (snap.stems.data() + pushed, snap.ref.data() + pushed, kCapturePacketSize, [&] (const DisplayFrame& f) {
            frameList.push_back (f);
            frameList.back().refPresent = refPresent;
        });
        pushed += kCapturePacketSize;
    }

    for (std::size_t p = 1; p < snap.packets.size(); ++p)
        if (snap.packets[p].droppedBefore > 0)
            gapList.push_back ({ static_cast<long long> (p * kCapturePacketSize), snap.packets[p].droppedBefore });

    NullSummaryWindow window;
    window.prepare (snap.sampleRate, static_cast<double> (n) / snap.sampleRate);
    for (std::size_t p = 0; p < snap.packets.size(); ++p)
        if (snap.packets[p].refPresent)
            window.push (snap.stems.data() + p * kCapturePacketSize, snap.ref.data() + p * kCapturePacketSize, kCapturePacketSize);
    summary = window.summary();

    TransientAnalyzer transients;
    transients.prepare (snap.sampleRate);
    blockLen = transients.blockSize();
    blockList.reserve (n / blockLen + 1);
    transients.push (snap.stems.data(), snap.ref.data(), n, [&] (const EnvelopeBlock& b) { blockList.push_back (b); },
                     [&] (const OnsetEvent& e) { onsetList.push_back (e); });
}

double CaptureAnalysis::skippedSeconds() const noexcept
{
    if (snap.sampleRate <= 0.0)
        return 0.0;
    double packets = 0.0;
    for (const auto& g : gapList)
        packets += g.droppedPackets;
    return packets * static_cast<double> (kCapturePacketSize) / snap.sampleRate;
}

long long CaptureAnalysis::frameCentre (std::size_t index) const noexcept
{
    // Frame `index` is computed once (index + 1) hops have arrived; its window ends there.
    return static_cast<long long> ((index + 1) * hop) - static_cast<long long> (fftLen / 2);
}

long long CaptureAnalysis::frameIndexAt (long long sample) const noexcept
{
    if (frameList.empty())
        return -1;
    const double k = std::round (static_cast<double> (sample + static_cast<long long> (fftLen / 2)) / static_cast<double> (hop) - 1.0);
    return std::clamp (static_cast<long long> (k), 0LL, static_cast<long long> (frameList.size()) - 1);
}

long long CaptureAnalysis::onsetSample (std::size_t index) const noexcept
{
    return static_cast<long long> (onsetList[index].block * blockLen);
}

int CaptureAnalysis::onsetIndexAt (long long sample) const noexcept
{
    int best = -1;
    long long bestDistance = 0;
    for (std::size_t i = 0; i < onsetList.size(); ++i)
    {
        const long long d = std::llabs (onsetSample (i) - sample);
        if (best < 0 || d < bestDistance)
        {
            best = static_cast<int> (i);
            bestDistance = d;
        }
    }
    return best;
}

int CaptureAnalysis::nextOnset (long long sample) const noexcept
{
    for (std::size_t i = 0; i < onsetList.size(); ++i)
        if (onsetSample (i) > sample + static_cast<long long> (blockLen))
            return static_cast<int> (i);
    return -1;
}

int CaptureAnalysis::prevOnset (long long sample) const noexcept
{
    for (std::size_t i = onsetList.size(); i-- > 0;)
        if (onsetSample (i) < sample - static_cast<long long> (blockLen))
            return static_cast<int> (i);
    return -1;
}

std::optional<double> CaptureAnalysis::songTimeAt (long long sample) const noexcept
{
    if (sample < 0 || snap.packets.empty() || snap.sampleRate <= 0.0)
        return std::nullopt;
    const auto packet = std::min (static_cast<std::size_t> (sample) / kCapturePacketSize, snap.packets.size() - 1);
    const double start = snap.packets[packet].songSamplePos;
    if (start < 0.0)
        return std::nullopt;
    const auto offset = static_cast<double> (sample - static_cast<long long> (packet * kCapturePacketSize));
    return (start + offset) / snap.sampleRate;
}
} // namespace sane::analysis

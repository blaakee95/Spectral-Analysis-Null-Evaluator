#include "dsp/analysis/Capture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace sane::analysis
{
void CaptureRing::prepare (double sampleRate, double seconds)
{
    // Empty first (consistent: push() checks infoBuf), then build the new buffers aside and move them in.
    for (auto* buf : { &stemsBuf, &refBuf, &stemsSideBuf, &refSideBuf })
        std::vector<float>().swap (*buf);
    std::vector<CapturePacketInfo>().swap (infoBuf);
    reset();
    fs = sampleRate;

    const auto packets = static_cast<std::size_t> (std::ceil (std::max (0.0, sampleRate * seconds) / static_cast<double> (kCapturePacketSize)));
    std::vector<float> stems (packets * kCapturePacketSize, 0.0f), ref (stems.size(), 0.0f), stemsSide (stems.size(), 0.0f),
        refSide (stems.size(), 0.0f);
    std::vector<CapturePacketInfo> info (packets);
    stemsBuf = std::move (stems);
    refBuf = std::move (ref);
    stemsSideBuf = std::move (stemsSide);
    refSideBuf = std::move (refSide);
    infoBuf = std::move (info);
}

void CaptureRing::reset() noexcept
{
    nextPacket = 0;
    filledPackets = 0;
}

void CaptureRing::push (const float* stems, const float* ref, const float* stemsSide, const float* refSide,
                        const CapturePacketInfo& info) noexcept
{
    if (infoBuf.empty())
        return;
    const auto offset = static_cast<std::ptrdiff_t> (nextPacket * kCapturePacketSize);
    std::copy (stems, stems + kCapturePacketSize, stemsBuf.begin() + offset);
    std::copy (ref, ref + kCapturePacketSize, refBuf.begin() + offset);
    std::copy (stemsSide, stemsSide + kCapturePacketSize, stemsSideBuf.begin() + offset);
    std::copy (refSide, refSide + kCapturePacketSize, refSideBuf.begin() + offset);
    infoBuf[nextPacket] = info;
    nextPacket = (nextPacket + 1) % infoBuf.size();
    filledPackets = std::min (filledPackets + 1, infoBuf.size());
}

void CaptureRing::push (const float* stems, const float* ref, const CapturePacketInfo& info) noexcept
{
    static const std::array<float, kCapturePacketSize> silence {};
    push (stems, ref, silence.data(), silence.data(), info);
}

CaptureSnapshot CaptureRing::snapshot() const
{
    CaptureSnapshot s;
    s.sampleRate = fs;
    const std::size_t total = infoBuf.size();
    const std::size_t first = (nextPacket + total - filledPackets) % std::max<std::size_t> (1, total); // oldest packet
    for (auto* v : { &s.stems, &s.ref, &s.stemsSide, &s.refSide })
        v->reserve (size());
    s.packets.reserve (filledPackets);
    for (std::size_t p = 0; p < filledPackets; ++p)
    {
        const std::size_t packet = (first + p) % total;
        const auto begin = static_cast<std::ptrdiff_t> (packet * kCapturePacketSize);
        const auto end = begin + static_cast<std::ptrdiff_t> (kCapturePacketSize);
        s.stems.insert (s.stems.end(), stemsBuf.begin() + begin, stemsBuf.begin() + end);
        s.ref.insert (s.ref.end(), refBuf.begin() + begin, refBuf.begin() + end);
        s.stemsSide.insert (s.stemsSide.end(), stemsSideBuf.begin() + begin, stemsSideBuf.begin() + end);
        s.refSide.insert (s.refSide.end(), refSideBuf.begin() + begin, refSideBuf.begin() + end);
        s.packets.push_back (infoBuf[packet]);
    }
    return s;
}

// -------------------------------------------------------------------------------------------------

CaptureAnalysis::CaptureAnalysis (CaptureSnapshot snapshot, StereoPart part)
    : CaptureAnalysis (std::make_shared<const CaptureSnapshot> (std::move (snapshot)), part)
{
}

CaptureAnalysis::CaptureAnalysis (std::shared_ptr<const CaptureSnapshot> snapshot, StereoPart part)
    : snap (snapshot ? std::move (snapshot) : std::make_shared<const CaptureSnapshot>()), analysedPart (part)
{
    const CaptureSnapshot& s = *snap;
    const std::size_t n = s.numSamples();
    if (n == 0 || s.sampleRate <= 0.0)
        return;
    const bool side = part == StereoPart::Side;
    const float* stemsIn = side ? s.stemsSide.data() : s.stems.data();
    const float* refIn = side ? s.refSide.data() : s.ref.data();
    std::vector<float> silence; // a snapshot built without side signals has none: analyse silence
    if (side && (s.stemsSide.size() != n || s.refSide.size() != n))
    {
        silence.assign (n, 0.0f);
        stemsIn = refIn = silence.data();
    }

    SpectrumAnalyzer spectrum;
    spectrum.prepare (s.sampleRate);
    hop = spectrum.hopSize();
    fftLen = spectrum.fftSize();
    frameList.reserve (n / hop + 1);
    std::size_t pushed = 0;
    for (std::size_t p = 0; p < s.packets.size(); ++p)
    {
        const bool refPresent = s.packets[p].refPresent;
        spectrum.push (stemsIn + pushed, refIn + pushed, kCapturePacketSize, [&] (const DisplayFrame& f) {
            frameList.push_back (f);
            frameList.back().refPresent = refPresent;
            frameList.back().side = side;
        });
        pushed += kCapturePacketSize;
    }

    for (std::size_t p = 1; p < s.packets.size(); ++p)
        if (s.packets[p].droppedBefore > 0)
            gapList.push_back ({ static_cast<long long> (p * kCapturePacketSize), s.packets[p].droppedBefore });

    NullSummaryWindow window;
    window.prepare (s.sampleRate, static_cast<double> (n) / s.sampleRate);
    for (std::size_t p = 0; p < s.packets.size(); ++p)
        if (s.packets[p].refPresent)
            window.push (stemsIn + p * kCapturePacketSize, refIn + p * kCapturePacketSize, kCapturePacketSize);
    summary = window.summary();

    TransientAnalyzer transients;
    transients.prepare (s.sampleRate);
    blockLen = transients.blockSize();
    blockList.reserve (n / blockLen + 1);
    transients.push (stemsIn, refIn, n, [&] (const EnvelopeBlock& b) { blockList.push_back (b); },
                     [&] (const OnsetEvent& e) { onsetList.push_back (e); });
}

double CaptureAnalysis::skippedSeconds() const noexcept
{
    if (snap->sampleRate <= 0.0)
        return 0.0;
    double packets = 0.0;
    for (const auto& g : gapList)
        packets += g.droppedPackets;
    return packets * static_cast<double> (kCapturePacketSize) / snap->sampleRate;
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

const DisplayFrame* CaptureAnalysis::frameAt (long long sample) const noexcept
{
    const long long k = frameIndexAt (sample);
    return k >= 0 ? &frameList[static_cast<std::size_t> (k)] : nullptr;
}

bool CaptureAnalysis::refPresentAt (long long sample) const noexcept
{
    const auto& packets = snap->packets;
    if (packets.empty())
        return true;
    const auto p = std::clamp<long long> (sample / static_cast<long long> (kCapturePacketSize), 0, static_cast<long long> (packets.size()) - 1);
    return packets[static_cast<std::size_t> (p)].refPresent;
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
    if (sample < 0 || snap->packets.empty() || snap->sampleRate <= 0.0)
        return std::nullopt;
    const auto packet = std::min (static_cast<std::size_t> (sample) / kCapturePacketSize, snap->packets.size() - 1);
    const double start = snap->packets[packet].songSamplePos;
    if (start < 0.0)
        return std::nullopt;
    const auto offset = static_cast<double> (sample - static_cast<long long> (packet * kCapturePacketSize));
    return (start + offset) / snap->sampleRate;
}
} // namespace sane::analysis

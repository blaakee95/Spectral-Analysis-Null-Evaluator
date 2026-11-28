#include "dsp/analysis/Capture.h"
#include "TestSignals.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <cmath>
#include <vector>

using namespace sane;
using analysis::CaptureAnalysis;
using analysis::CapturePacketInfo;
using analysis::CaptureRing;
using analysis::kCapturePacketSize;

namespace
{
constexpr double kSampleRate = 44100.0;

/** Pushes whole packets of `stems`/`ref` into `ring`; packet p gets song position songStart + p * packet size. */
void feed (CaptureRing& ring, const std::vector<float>& stems, const std::vector<float>& ref, double songStart = 0.0, bool transport = true)
{
    for (std::size_t p = 0; (p + 1) * kCapturePacketSize <= stems.size(); ++p)
    {
        CapturePacketInfo info;
        info.songSamplePos = transport ? songStart + static_cast<double> (p * kCapturePacketSize) : -1.0;
        ring.push (stems.data() + p * kCapturePacketSize, ref.data() + p * kCapturePacketSize, info);
    }
}

/** Decaying noise bursts at the given times over a quiet floor. */
std::vector<float> bursts (std::size_t length, const std::vector<double>& times)
{
    auto out = test::noise (length, 0.0003f, 7);
    const auto burst = test::noise (length, 1.0f, 8);
    for (double t : times)
    {
        const auto start = static_cast<std::size_t> (t * kSampleRate);
        for (std::size_t i = start; i < length && i < start + 8820; ++i)
            out[i] += 0.5f * burst[i] * static_cast<float> (std::exp (-static_cast<double> (i - start) / 1323.0));
    }
    return out;
}

std::vector<float> ramp (std::size_t n)
{
    std::vector<float> v (n);
    for (std::size_t i = 0; i < n; ++i)
        v[i] = static_cast<float> (i);
    return v;
}
} // namespace

TEST_CASE ("Capture ring keeps the newest audio, oldest first", "[capture]")
{
    CaptureRing ring;
    ring.prepare (kSampleRate, 0.1); // 4410 samples -> 18 packets (4608 samples)
    REQUIRE (ring.capacity() == 18 * kCapturePacketSize);

    // Part-filled: a shorter capture of exactly what was pushed.
    const auto first = ramp (5 * kCapturePacketSize);
    feed (ring, first, first);
    auto snap = ring.snapshot();
    REQUIRE (snap.numSamples() == 5 * kCapturePacketSize);
    CHECK (snap.stems.front() == 0.0f);
    CHECK (snap.stems.back() == static_cast<float> (5 * kCapturePacketSize - 1));

    // Wrapped: only the newest 18 packets remain, in order.
    ring.reset();
    const auto many = ramp (40 * kCapturePacketSize);
    feed (ring, many, many);
    snap = ring.snapshot();
    REQUIRE (snap.numSamples() == ring.capacity());
    for (std::size_t i = 0; i < snap.numSamples(); ++i)
        REQUIRE (snap.stems[i] == static_cast<float> (22 * kCapturePacketSize + i));
    REQUIRE (snap.packets.size() == 18);
    CHECK (snap.packets.front().songSamplePos == static_cast<double> (22 * kCapturePacketSize));
}

TEST_CASE ("Capture analysis matches the live analyzers exactly", "[capture]")
{
    const std::size_t n = 2 * 44100 / kCapturePacketSize * kCapturePacketSize;
    const auto ref = bursts (n, { 0.3, 0.9, 1.5 });
    const auto stems = test::scaled (ref, 0.9f);

    CaptureRing ring;
    ring.prepare (kSampleRate, 10.0);
    feed (ring, stems, ref);
    const CaptureAnalysis capture (ring.snapshot());

    // The same samples through the live analyzers in an awkward block size.
    analysis::SpectrumAnalyzer spectrum;
    spectrum.prepare (kSampleRate);
    analysis::TransientAnalyzer transients;
    transients.prepare (kSampleRate);
    std::vector<analysis::DisplayFrame> frames;
    std::vector<analysis::EnvelopeBlock> blocks;
    std::vector<analysis::OnsetEvent> onsets;
    for (std::size_t pos = 0; pos < n; pos += 37)
    {
        const std::size_t len = std::min<std::size_t> (37, n - pos);
        spectrum.push (stems.data() + pos, ref.data() + pos, len, [&] (const analysis::DisplayFrame& f) { frames.push_back (f); });
        transients.push (stems.data() + pos, ref.data() + pos, len, [&] (const analysis::EnvelopeBlock& b) { blocks.push_back (b); },
                         [&] (const analysis::OnsetEvent& e) { onsets.push_back (e); });
    }

    REQUIRE (capture.frames().size() == frames.size());
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        REQUIRE (capture.frames()[i].stemsDb == frames[i].stemsDb);
        REQUIRE (capture.frames()[i].phaseDeg == frames[i].phaseDeg);
    }
    REQUIRE (capture.blocks().size() == blocks.size());
    for (std::size_t i = 0; i < blocks.size(); ++i)
        REQUIRE (capture.blocks()[i].stemsDb == blocks[i].stemsDb);
    REQUIRE (capture.onsets().size() == 3);
    REQUIRE (onsets.size() == 3);
    for (std::size_t i = 0; i < onsets.size(); ++i)
    {
        CHECK (capture.onsets()[i].block == onsets[i].block);
        CHECK (capture.onsets()[i].attackDeltaDb == onsets[i].attackDeltaDb);
    }

    // Analysing the same snapshot again is bit-identical.
    const CaptureAnalysis again (ring.snapshot());
    REQUIRE (again.frames().size() == capture.frames().size());
    for (std::size_t i = 0; i < frames.size(); ++i)
        REQUIRE (again.frames()[i].refDb == capture.frames()[i].refDb);
}

TEST_CASE ("Capture positions: frames, onsets and stepping", "[capture]")
{
    const std::size_t n = 3 * 44100 / kCapturePacketSize * kCapturePacketSize;
    const auto ref = bursts (n, { 0.5, 1.0, 2.0 });
    CaptureRing ring;
    ring.prepare (kSampleRate, 10.0);
    feed (ring, ref, ref);
    const CaptureAnalysis c (ring.snapshot());
    REQUIRE (c.onsets().size() == 3);

    // Frames: the nearest window centre, clamped to the ends.
    const auto k = c.frameIndexAt (44100);
    REQUIRE (k >= 0);
    CHECK (std::llabs (c.frameCentre (static_cast<std::size_t> (k)) - 44100) <= static_cast<long long> (c.hopSize() / 2));
    CHECK (c.frameIndexAt (-100000) == 0);
    CHECK (c.frameIndexAt (100000000) == static_cast<long long> (c.frames().size()) - 1);
    CHECK (c.frameAt (44100) == &c.frames()[static_cast<std::size_t> (k)]);
    CHECK (c.frameAt (100000000) == &c.frames().back());

    // Onsets: within a block of the hit times.
    for (std::size_t i = 0; i < 3; ++i)
        CHECK (std::llabs (c.onsetSample (i) - static_cast<long long> (std::vector<double> { 0.5, 1.0, 2.0 }[i] * kSampleRate))
               <= static_cast<long long> (c.blockSize()));
    CHECK (c.onsetIndexAt (static_cast<long long> (0.98 * kSampleRate)) == 1);

    // Stepping from each onset moves to its neighbours and stops at the ends.
    CHECK (c.nextOnset (0) == 0);
    CHECK (c.nextOnset (c.onsetSample (0)) == 1);
    CHECK (c.nextOnset (c.onsetSample (2)) == -1);
    CHECK (c.prevOnset (c.onsetSample (2)) == 1);
    CHECK (c.prevOnset (c.onsetSample (0)) == -1);
}

TEST_CASE ("Capture song time follows the transport, across a seek", "[capture]")
{
    CaptureRing ring;
    ring.prepare (kSampleRate, 10.0);
    const std::vector<float> silence (10 * kCapturePacketSize, 0.0f);
    feed (ring, silence, silence, 44100.0 * 60.0);         // 10 packets from 1:00
    feed (ring, silence, silence, 44100.0 * 120.0);        // then a seek to 2:00
    feed (ring, silence, silence, 0.0, /*transport*/ false); // then the transport stops

    const CaptureAnalysis c (ring.snapshot());
    REQUIRE (c.numSamples() == 30 * kCapturePacketSize);
    CHECK (*c.songTimeAt (0) == Catch::Approx (60.0));
    CHECK (*c.songTimeAt (300) == Catch::Approx (60.0 + 300.0 / kSampleRate));
    CHECK (*c.songTimeAt (10 * kCapturePacketSize) == Catch::Approx (120.0));
    CHECK_FALSE (c.songTimeAt (20 * kCapturePacketSize).has_value());
    CHECK_FALSE (c.songTimeAt (-1).has_value());
}

TEST_CASE ("An empty capture is harmless", "[capture]")
{
    CaptureRing ring;
    ring.prepare (kSampleRate, 1.0);
    const CaptureAnalysis c (ring.snapshot());
    CHECK (c.numSamples() == 0);
    CHECK (c.frames().empty());
    CHECK (c.frameIndexAt (0) == -1);
    CHECK (c.frameAt (0) == nullptr);
    CHECK (c.refPresentAt (0));
    CHECK (c.onsetIndexAt (0) == -1);
    CHECK (c.nextOnset (0) == -1);
    CHECK_FALSE (c.songTimeAt (0).has_value());
    CHECK (c.gaps().empty());
    CHECK (c.skippedSeconds() == 0.0);
}

TEST_CASE ("Capture ring: a failed allocation leaves it empty and usable", "[capture]")
{
    CaptureRing ring;
    ring.prepare (kSampleRate, 1.0);
    const std::vector<float> signal (kCapturePacketSize, 0.5f);
    ring.push (signal.data(), signal.data(), CapturePacketInfo {});
    REQUIRE (ring.size() == kCapturePacketSize);

    // More samples than a vector can hold (but no size_t overflow): throws without allocating.
    REQUIRE_THROWS (ring.prepare (48000.0, 6.25e13));
    CHECK (ring.capacity() == 0);
    CHECK (ring.size() == 0);
    CHECK (ring.sampleRate() == 48000.0);
    ring.push (signal.data(), signal.data(), CapturePacketInfo {}); // a no-op, not a crash
    CHECK (ring.size() == 0);
    CHECK (ring.snapshot().numSamples() == 0);

    // And it recovers on the next prepare.
    ring.prepare (48000.0, 1.0);
    CHECK (ring.capacity() >= 48000);
    ring.push (signal.data(), signal.data(), CapturePacketInfo {});
    CHECK (ring.size() == kCapturePacketSize);
}

TEST_CASE ("Capture records where the reference was connected", "[capture]")
{
    CaptureRing ring;
    ring.prepare (kSampleRate, 10.0);
    const std::vector<float> silence (kCapturePacketSize, 0.0f);
    for (int p = 0; p < 4; ++p)
    {
        CapturePacketInfo info;
        info.refPresent = p != 2; // the sidechain was disconnected for packet 2
        ring.push (silence.data(), silence.data(), info);
    }
    const CaptureAnalysis c (ring.snapshot());
    CHECK (c.refPresentAt (0));
    CHECK (c.refPresentAt (2 * kCapturePacketSize - 1));
    CHECK_FALSE (c.refPresentAt (2 * kCapturePacketSize));
    CHECK_FALSE (c.refPresentAt (3 * kCapturePacketSize - 1));
    CHECK (c.refPresentAt (3 * kCapturePacketSize));
    // Outside the capture: the nearest packet.
    CHECK (c.refPresentAt (-5));
    CHECK (c.refPresentAt (100 * kCapturePacketSize));
}

TEST_CASE ("Capture gaps: dropped packets are marked where the audio skips", "[capture][gaps]")
{
    CaptureRing ring;
    ring.prepare (kSampleRate, 1.0);
    const std::vector<float> silence (kCapturePacketSize, 0.0f);
    for (std::uint32_t p = 0; p < 20; ++p)
    {
        CapturePacketInfo info;
        info.droppedBefore = p == 5 ? 3u : p == 12 ? 1u : 0u;
        ring.push (silence.data(), silence.data(), info);
    }

    const CaptureAnalysis c (ring.snapshot());
    REQUIRE (c.gaps().size() == 2);
    CHECK (c.gaps()[0].sample == static_cast<long long> (5 * kCapturePacketSize));
    CHECK (c.gaps()[0].droppedPackets == 3);
    CHECK (c.gaps()[1].sample == static_cast<long long> (12 * kCapturePacketSize));
    CHECK (c.gaps()[1].droppedPackets == 1);
    CHECK (c.skippedSeconds() == Catch::Approx (4.0 * kCapturePacketSize / kSampleRate));
}

TEST_CASE ("Capture gaps: a gap before the oldest packet lies outside the snapshot", "[capture][gaps]")
{
    // A 1 s ring holds 173 packets at 44.1 kHz: push more, so the packet after a drop becomes the oldest.
    CaptureRing ring;
    ring.prepare (kSampleRate, 1.0);
    const std::size_t capacityPackets = ring.capacity() / kCapturePacketSize;
    const std::vector<float> silence (kCapturePacketSize, 0.0f);
    for (std::size_t p = 0; p < capacityPackets + 10; ++p)
    {
        CapturePacketInfo info;
        info.droppedBefore = p == 10 ? 2u : 0u; // packet 10 ends up first in the snapshot
        ring.push (silence.data(), silence.data(), info);
    }
    const auto snap = ring.snapshot();
    REQUIRE (snap.packets.front().droppedBefore == 2);
    const CaptureAnalysis c (snap);
    CHECK (c.gaps().empty());
}

// Hidden (run with "[.bench]"): how long analysing a full 30 s capture takes on this machine.
TEST_CASE ("Capture analysis timing", "[.bench]")
{
    for (double sr : { 44100.0, 96000.0 })
    {
        CaptureRing ring;
        ring.prepare (sr, CaptureRing::kSeconds);
        const auto audio = test::noise (ring.capacity(), 0.25f);
        feed (ring, audio, audio);
        const auto start = std::chrono::steady_clock::now();
        const CaptureAnalysis c (ring.snapshot());
        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count();
        WARN (sr << " Hz, " << c.seconds() << " s capture: " << ms << " ms (" << c.frames().size() << " frames, " << c.blocks().size()
                 << " blocks)");
        CHECK (c.frames().size() > 0);
    }
}

TEST_CASE ("Capture side: the ring keeps mid and side, and each analysis matches the live analyzers", "[capture][side]")
{
    // Stereo where the stems' side is the reference's side 6 dB down: the mid matches, the side doesn't.
    const std::size_t n = 2 * 44100 / kCapturePacketSize * kCapturePacketSize;
    const auto refMid = bursts (n, { 0.3, 1.2 });
    const auto refSide = test::scaled (test::noise (n, 0.2f, 21), 1.0f);
    const auto stemsSide = test::scaled (refSide, 0.5f);

    CaptureRing ring;
    ring.prepare (kSampleRate, 10.0);
    for (std::size_t p = 0; (p + 1) * kCapturePacketSize <= n; ++p)
    {
        const std::size_t o = p * kCapturePacketSize;
        ring.push (refMid.data() + o, refMid.data() + o, stemsSide.data() + o, refSide.data() + o, CapturePacketInfo {});
    }
    const auto snap = std::make_shared<const analysis::CaptureSnapshot> (ring.snapshot());
    REQUIRE (snap->stemsSide == stemsSide);
    REQUIRE (snap->refSide == refSide);

    const CaptureAnalysis mid (snap, analysis::StereoPart::Mid), side (snap, analysis::StereoPart::Side);
    CHECK (&mid.snapshot() == &side.snapshot()); // shared, not copied
    CHECK (mid.part() == analysis::StereoPart::Mid);
    CHECK (side.part() == analysis::StereoPart::Side);

    // The side analysis is exactly the live analyzer fed the side signals.
    analysis::SpectrumAnalyzer live;
    live.prepare (kSampleRate);
    std::vector<analysis::DisplayFrame> frames;
    live.push (stemsSide.data(), refSide.data(), n, [&] (const analysis::DisplayFrame& f) { frames.push_back (f); });
    REQUIRE (side.frames().size() == frames.size());
    for (std::size_t i = 0; i < frames.size(); ++i)
    {
        REQUIRE (side.frames()[i].stemsDb == frames[i].stemsDb);
        REQUIRE (side.frames()[i].refDb == frames[i].refDb);
        REQUIRE (side.frames()[i].side);
        REQUIRE_FALSE (mid.frames()[i].side);
    }

    // And reads what it should: the mid matches, the side is 6 dB down; the mid's hits aren't in the side.
    CHECK (mid.nullSummary().levelOffsetDb == Catch::Approx (0.0).margin (0.01));
    CHECK (side.nullSummary().levelOffsetDb == Catch::Approx (20.0 * std::log10 (0.5)).margin (0.01));
    CHECK (mid.onsets().size() == 2);
    CHECK (side.onsets().empty());
}

TEST_CASE ("Capture side: packets pushed without a side, or a snapshot without one, read as silence", "[capture][side]")
{
    CaptureRing ring;
    ring.prepare (kSampleRate, 1.0);
    const auto audio = test::noise (20 * kCapturePacketSize, 0.3f, 5);
    feed (ring, audio, audio); // the three-argument push: mono content
    const auto snap = ring.snapshot();
    for (float v : snap.stemsSide)
        REQUIRE (v == 0.0f);

    analysis::CaptureSnapshot bare = snap;
    bare.stemsSide.clear();
    bare.refSide.clear();
    const CaptureAnalysis side (bare, analysis::StereoPart::Side);
    REQUIRE_FALSE (side.frames().empty());
    for (const auto& f : side.frames())
        REQUIRE (*std::max_element (f.stemsDb.begin(), f.stemsDb.end()) == analysis::kSpectrumFloorDb);
}

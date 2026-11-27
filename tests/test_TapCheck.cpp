#include "TapCheck.h"
#include "TestSignals.h"
#include "testhooks/TapDump.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>

using namespace sane;
using testhooks::TapDump;
using testhooks::TapPacket;
using tools::AudioFile;

namespace
{
constexpr std::uint32_t kPacket = 256;

AudioFile stereo (const std::vector<float>& l, const std::vector<float>& r)
{
    AudioFile a;
    a.sampleRate = 44100.0;
    a.channels = { l, r };
    return a;
}

/** Packets of the mid and side of `stems` and `ref`, as the plugin's tap would produce them, at song position = index. */
TapDump tapOf (const AudioFile& stems, const AudioFile& ref)
{
    TapDump d;
    d.packetSize = kPacket;
    for (std::size_t start = 0; start + kPacket <= stems.numFrames(); start += kPacket)
    {
        TapPacket p;
        p.songSamplePos = static_cast<double> (start);
        for (std::size_t i = start; i < start + kPacket; ++i)
        {
            p.stems.push_back ((stems.channels[0][i] + stems.channels[1][i]) * 0.5f);
            p.ref.push_back ((ref.channels[0][i] + ref.channels[1][i]) * 0.5f);
            p.stemsSide.push_back ((stems.channels[0][i] - stems.channels[1][i]) * 0.5f);
            p.refSide.push_back ((ref.channels[0][i] - ref.channels[1][i]) * 0.5f);
        }
        d.packets.push_back (std::move (p));
    }
    return d;
}
} // namespace

TEST_CASE ("Tap dump: what the writer writes, the reader reads", "[tools][tap]")
{
    const auto path = (std::filesystem::temp_directory_path() / "sane_tap_test.bin").string();
    const auto a = test::noise (kPacket, 0.5f, 1), b = test::noise (kPacket, 0.5f, 2);
    {
        testhooks::TapDumpWriter w;
        REQUIRE (w.open (path, kPacket));
        w.writePacket (1024.0, true, 0, a.data(), b.data(), b.data(), a.data());
        w.writeDrops (3);
        w.writePacket (-1.0, false, 7, b.data(), a.data(), a.data(), b.data());
        w.writeDrops (3); // unchanged: not written again
        w.writeDrops (5);
    }
    TapDump d;
    std::string error;
    REQUIRE (testhooks::readTapDump (path, d, error));
    CHECK (d.packetSize == kPacket);
    REQUIRE (d.packets.size() == 2);
    CHECK (d.packets[0].songSamplePos == 1024.0);
    CHECK (d.packets[0].refPresent);
    CHECK (d.packets[0].stems == a);
    CHECK (d.packets[0].ref == b);
    CHECK (d.packets[0].stemsSide == b);
    CHECK (d.packets[0].refSide == a);
    CHECK (d.packets[1].songSamplePos == -1.0);
    CHECK_FALSE (d.packets[1].refPresent);
    CHECK (d.packets[1].droppedBefore == 7);
    CHECK (d.drops == 5);
    CHECK_FALSE (d.truncated);

    // A dump cut off mid-record (host killed) keeps the whole packets before the cut.
    const auto full = std::filesystem::file_size (path);
    std::filesystem::resize_file (path, full - 100);
    REQUIRE (testhooks::readTapDump (path, d, error));
    CHECK (d.truncated);
    CHECK (d.packets.size() == 1);

    // Not a dump.
    std::ofstream (path, std::ios::binary) << "RIFF....WAVE";
    CHECK_FALSE (testhooks::readTapDump (path, d, error));
    std::filesystem::remove (path);
}

TEST_CASE ("Tap check: the plugin's packets match the renders they came from", "[tools][tap]")
{
    const std::size_t n = 40 * kPacket;
    const auto stems = stereo (test::noise (n, 0.5f, 3), test::noise (n, 0.5f, 4));
    const auto ref = stereo (test::noise (n, 0.5f, 5), test::noise (n, 0.5f, 6));
    auto dump = tapOf (stems, ref);

    SECTION ("an exact tap matches, with full coverage")
    {
        const auto r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK (r.compared == 40);
        CHECK (r.mismatched == 0);
        CHECK (r.maxStemsDiff < 1e-7);
        CHECK (r.maxStemsSideDiff < 1e-7);
        CHECK (r.maxRefSideDiff < 1e-7);
        CHECK (r.coverage == 1.0);
        CHECK (r.passed (0.5));
    }
    SECTION ("dropped packets lower the coverage but not the match")
    {
        dump.packets.erase (dump.packets.begin() + 10, dump.packets.begin() + 30); // half of them
        dump.packets[10].droppedBefore = 20;                                      // marked on the next packet
        dump.drops = 20;
        const auto r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK (r.mismatched == 0);
        CHECK (r.markedDrops == 20);
        CHECK (r.gapMismatches == 0);
        CHECK (r.coverage == 0.5);
        CHECK (r.passed (0.5));
        CHECK_FALSE (r.passed (0.9));
    }
    SECTION ("a gap mark that disagrees with the song positions is caught")
    {
        dump.packets.erase (dump.packets.begin() + 10, dump.packets.begin() + 13);
        dump.packets[10].droppedBefore = 2; // 3 were dropped
        const auto r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK (r.gapMismatches == 1);
        CHECK_FALSE (r.passed (0.5));
    }
    SECTION ("an unmarked gap is caught")
    {
        dump.packets.erase (dump.packets.begin() + 10);
        CHECK (tools::checkTap (dump, stems, ref, 1e-6).gapMismatches == 1);
    }
    SECTION ("a one-sample offset is caught")
    {
        for (auto& p : dump.packets)
            p.songSamplePos += 1.0;
        const auto r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK (r.mismatched > 30);
        CHECK_FALSE (r.passed (0.5));
    }
    SECTION ("swapped inputs are caught")
    {
        for (auto& p : dump.packets)
            std::swap (p.stems, p.ref);
        CHECK_FALSE (tools::checkTap (dump, stems, ref, 1e-6).passed (0.5));
    }
    SECTION ("one channel instead of the mid is caught")
    {
        for (std::size_t k = 0; k < dump.packets.size(); ++k)
            for (std::size_t i = 0; i < kPacket; ++i)
                dump.packets[k].stems[i] = stems.channels[0][k * kPacket + i];
        const auto r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK (r.mismatched == 40);
        CHECK (r.firstMismatchSample == 0);
    }
    SECTION ("a wrong side is caught: inverted, or silent")
    {
        for (auto& p : dump.packets)
            for (auto& v : p.refSide)
                v = -v;
        auto r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK (r.mismatched == 40);
        CHECK (r.maxRefSideDiff > 0.1);
        CHECK (r.maxRefDiff < 1e-7); // the mid is still right

        dump = tapOf (stems, ref);
        for (auto& p : dump.packets)
            std::fill (p.stemsSide.begin(), p.stemsSide.end(), 0.0f);
        r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK_FALSE (r.passed (0.5));
    }
    SECTION ("a packet without a reference fails the check")
    {
        dump.packets[3].refPresent = false;
        CHECK_FALSE (tools::checkTap (dump, stems, ref, 1e-6).passed (0.5));
    }
    SECTION ("packets without a song position, or past the end, aren't compared")
    {
        dump.packets[0].songSamplePos = -1.0;
        dump.packets[1].songSamplePos = static_cast<double> (n + 1000);
        const auto r = tools::checkTap (dump, stems, ref, 1e-6);
        CHECK (r.noPosition == 1);
        CHECK (r.outside == 1);
        CHECK (r.compared == 38);
        CHECK (r.mismatched == 0);
    }
}

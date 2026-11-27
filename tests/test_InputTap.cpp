#include "dsp/analysis/InputTap.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

using namespace sane;
using analysis::TapChannels;

namespace
{
/** Channel selection for a plugin whose main bus can have up to `mainMax` channels, with `connected` per input channel. */
TapChannels select (int mainMax, const std::vector<bool>& connected)
{
    return analysis::selectTapChannels (static_cast<int> (connected.size()), mainMax, [&] (int c) { return connected[static_cast<std::size_t> (c)]; });
}

/** Runs downmixTap over whole buffers. */
template <typename Sample>
void downmix (const std::vector<std::vector<Sample>>& in, const TapChannels& ch, int start, int n, std::vector<float>& stems, std::vector<float>& ref)
{
    std::vector<const Sample*> ptrs;
    for (const auto& c : in)
        ptrs.push_back (c.data());
    stems.assign (static_cast<std::size_t> (n), -99.0f);
    ref.assign (static_cast<std::size_t> (n), -99.0f);
    analysis::downmixTap (ptrs.data(), ch, start, n, stems.data(), ref.data());
}
} // namespace

// SANE declares "1-1 1.1-1 2-2 2.2-2": the main bus has up to 2 channels, so the sidechain starts at channel 2.

TEST_CASE ("Tap: stereo stems and a stereo sidechain", "[tap]")
{
    const auto t = select (2, { true, true, true, true });
    CHECK (t.numStems == 2);
    CHECK (t.stems[0] == 0);
    CHECK (t.stems[1] == 1);
    CHECK (t.numRef == 2);
    CHECK (t.ref[0] == 2);
    CHECK (t.ref[1] == 3);
    CHECK (t.refPresent());
}

TEST_CASE ("Tap: mono stems leave channel 1 unconnected; the sidechain still starts at 2", "[tap]")
{
    SECTION ("1.1-1: mono stems, mono sidechain")
    {
        const auto t = select (2, { true, false, true, false });
        CHECK (t.numStems == 1);
        CHECK (t.stems[0] == 0);
        CHECK (t.numRef == 1);
        CHECK (t.ref[0] == 2);
    }
    SECTION ("mono stems, stereo sidechain")
    {
        const auto t = select (2, { true, false, true, true });
        CHECK (t.numStems == 1);
        CHECK (t.numRef == 2);
        CHECK (t.ref[0] == 2);
        CHECK (t.ref[1] == 3);
    }
}

TEST_CASE ("Tap: without a sidechain there is no reference", "[tap]")
{
    for (const auto& connected : { std::vector<bool> { true, true, false, false }, std::vector<bool> { true, true } })
    {
        const auto t = select (2, connected);
        CHECK (t.numStems == 2);
        CHECK (t.numRef == 0);
        CHECK_FALSE (t.refPresent());
    }
}

TEST_CASE ("Tap: a sidechain without stems is still a reference, never stems", "[tap]")
{
    const auto t = select (2, { false, false, true, true });
    CHECK (t.numStems == 0);
    CHECK (t.numRef == 2);
    CHECK (t.ref[0] == 2);
}

TEST_CASE ("Tap: channels beyond two per side are ignored", "[tap]")
{
    // A host offering more channels than SANE declares: never mixed into either side, never moved across sides.
    const auto t = select (2, { true, true, true, true, true, true });
    CHECK (t.numStems == 2);
    CHECK (t.numRef == 2);
    CHECK (t.ref[0] == 2);
    CHECK (t.ref[1] == 3);
}

TEST_CASE ("Tap: a gap in the connected channels is skipped", "[tap]")
{
    const auto t = select (2, { false, true, false, true });
    CHECK (t.numStems == 1);
    CHECK (t.stems[0] == 1);
    CHECK (t.numRef == 1);
    CHECK (t.ref[0] == 3);
}

TEST_CASE ("Tap: the downmix is the mid, (L + R) / 2", "[tap][downmix]")
{
    const auto stereo = select (2, { true, true, true, true });
    std::vector<float> stems, ref;

    SECTION ("identical L and R keep their level")
    {
        downmix<float> ({ { 0.5f, -0.25f }, { 0.5f, -0.25f }, { 0.1f, 0.2f }, { 0.1f, 0.2f } }, stereo, 0, 2, stems, ref);
        CHECK (stems == std::vector<float> { 0.5f, -0.25f });
        CHECK (ref == std::vector<float> { 0.1f, 0.2f });
    }
    SECTION ("one-sided content reads 6 dB down")
    {
        downmix<float> ({ { 1.0f }, { 0.0f }, { 0.0f }, { 0.8f } }, stereo, 0, 1, stems, ref);
        CHECK (stems[0] == 0.5f);
        CHECK (ref[0] == 0.4f);
    }
    SECTION ("anti-phase L and R cancel: the mid can't see side-only differences")
    {
        downmix<float> ({ { 0.7f }, { -0.7f }, { 0.3f }, { -0.3f } }, stereo, 0, 1, stems, ref);
        CHECK (stems[0] == 0.0f);
        CHECK (ref[0] == 0.0f);
    }
    SECTION ("each side uses only its own channels")
    {
        downmix<float> ({ { 1.0f }, { 1.0f }, { 0.0f }, { 0.0f } }, stereo, 0, 1, stems, ref);
        CHECK (stems[0] == 1.0f);
        CHECK (ref[0] == 0.0f);
    }
}

TEST_CASE ("Tap: mono inputs pass at full level, a missing sidechain writes zeros", "[tap][downmix]")
{
    std::vector<float> stems, ref;
    downmix<float> ({ { 0.6f }, { 123.0f }, { -0.2f }, { 456.0f } }, select (2, { true, false, true, false }), 0, 1, stems, ref);
    CHECK (stems[0] == 0.6f); // channel 1 isn't connected: its contents never leak in
    CHECK (ref[0] == -0.2f);

    downmix<float> ({ { 0.6f }, { 0.6f } }, select (2, { true, true }), 0, 1, stems, ref);
    CHECK (stems[0] == 0.6f);
    CHECK (ref[0] == 0.0f);
}

TEST_CASE ("Tap: double input converts to float like a direct cast", "[tap][downmix]")
{
    // iPlug2 passes doubles. Each sample is converted to float before summing.
    const double a = 0.1234567890123, b = -0.9876543210987;
    std::vector<float> stems, ref;
    downmix<double> ({ { a }, { b }, { b }, { a } }, select (2, { true, true, true, true }), 0, 1, stems, ref);
    CHECK (stems[0] == (static_cast<float> (a) + static_cast<float> (b)) * 0.5f);
    CHECK (ref[0] == (static_cast<float> (b) + static_cast<float> (a)) * 0.5f);
}

TEST_CASE ("Tap: start and length select the right samples, and nothing outside them is written", "[tap][downmix]")
{
    std::vector<std::vector<float>> in (4, std::vector<float> (16));
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 16; ++i)
            in[static_cast<std::size_t> (c)][static_cast<std::size_t> (i)] = static_cast<float> (c * 100 + i);

    const auto ch = select (2, { true, true, true, true });
    std::vector<const float*> ptrs;
    for (const auto& c : in)
        ptrs.push_back (c.data());
    std::vector<float> stems (8, -1.0f), ref (8, -1.0f);
    analysis::downmixTap (ptrs.data(), ch, 5, 3, stems.data() + 2, ref.data() + 2);

    CHECK (stems == std::vector<float> { -1, -1, 55, 56, 57, -1, -1, -1 });   // (i + 100 + i) / 2 at i = 5..7
    CHECK (ref == std::vector<float> { -1, -1, 255, 256, 257, -1, -1, -1 }); // (200 + i + 300 + i) / 2
}

TEST_CASE ("Tap: splitting a block into pieces gives the same samples", "[tap][downmix]")
{
    // ProcessBlock fills 256-sample packets from host blocks of any size, one downmixTap call per piece.
    std::vector<std::vector<double>> in (4, std::vector<double> (1000));
    for (std::size_t c = 0; c < 4; ++c)
        for (std::size_t i = 0; i < 1000; ++i)
            in[c][i] = std::sin (0.01 * static_cast<double> (i * (c + 1)));
    const auto ch = select (2, { true, true, true, true });

    std::vector<float> wholeStems, wholeRef;
    downmix<double> (in, ch, 0, 1000, wholeStems, wholeRef);

    std::vector<const double*> ptrs;
    for (const auto& c : in)
        ptrs.push_back (c.data());
    std::vector<float> stems (1000), ref (1000);
    for (int s = 0, step = 1; s < 1000; s += step, step = step * 7 % 300 + 1)
    {
        const int n = std::min (step, 1000 - s);
        analysis::downmixTap (ptrs.data(), ch, s, n, stems.data() + s, ref.data() + s);
    }
    CHECK (stems == wholeStems);
    CHECK (ref == wholeRef);
}

namespace
{
/** Runs midSideTap over whole buffers. */
template <typename Sample>
void midSide (const std::vector<std::vector<Sample>>& in, const TapChannels& ch, int start, int n, std::vector<float>& stemsMid,
              std::vector<float>& refMid, std::vector<float>& stemsSide, std::vector<float>& refSide)
{
    std::vector<const Sample*> ptrs;
    for (const auto& c : in)
        ptrs.push_back (c.data());
    for (auto* v : { &stemsMid, &refMid, &stemsSide, &refSide })
        v->assign (static_cast<std::size_t> (n), -99.0f);
    analysis::midSideTap (ptrs.data(), ch, start, n, stemsMid.data(), refMid.data(), stemsSide.data(), refSide.data());
}
} // namespace

TEST_CASE ("Tap: the side is (L - R) / 2, and the mid is exactly the downmix", "[tap][side]")
{
    const auto stereo = select (2, { true, true, true, true });
    std::vector<float> sm, rm, ss, rs;

    SECTION ("anti-phase L and R: invisible in the mid, full level in the side")
    {
        midSide<float> ({ { 0.7f }, { -0.7f }, { 0.3f }, { -0.3f } }, stereo, 0, 1, sm, rm, ss, rs);
        CHECK (sm[0] == 0.0f);
        CHECK (rm[0] == 0.0f);
        CHECK (ss[0] == 0.7f);
        CHECK (rs[0] == 0.3f);
    }
    SECTION ("identical L and R have no side")
    {
        midSide<float> ({ { 0.5f }, { 0.5f }, { 0.1f }, { 0.1f } }, stereo, 0, 1, sm, rm, ss, rs);
        CHECK (ss[0] == 0.0f);
        CHECK (rs[0] == 0.0f);
    }
    SECTION ("the sign follows left minus right")
    {
        midSide<float> ({ { 1.0f }, { 0.0f }, { 0.0f }, { 0.8f } }, stereo, 0, 1, sm, rm, ss, rs);
        CHECK (ss[0] == 0.5f);
        CHECK (rs[0] == -0.4f);
    }
    SECTION ("a mid/side pair rebuilds the channels: L = M + S, R = M - S")
    {
        midSide<float> ({ { 0.9f }, { -0.2f }, { 0.25f }, { 0.75f } }, stereo, 0, 1, sm, rm, ss, rs);
        CHECK (sm[0] + ss[0] == Catch::Approx (0.9f));
        CHECK (sm[0] - ss[0] == Catch::Approx (-0.2f));
        CHECK (rm[0] + rs[0] == Catch::Approx (0.25f));
        CHECK (rm[0] - rs[0] == Catch::Approx (0.75f));
    }
}

TEST_CASE ("Tap: mono inputs and a missing sidechain have no side", "[tap][side]")
{
    std::vector<float> sm, rm, ss, rs;
    midSide<float> ({ { 0.6f }, { 123.0f }, { -0.2f }, { 456.0f } }, select (2, { true, false, true, false }), 0, 1, sm, rm, ss, rs);
    CHECK (sm[0] == 0.6f);
    CHECK (ss[0] == 0.0f); // one channel: nothing to take the difference of (channel 1's contents never leak in)
    CHECK (rs[0] == 0.0f);

    midSide<float> ({ { 0.6f }, { -0.6f } }, select (2, { true, true }), 0, 1, sm, rm, ss, rs);
    CHECK (ss[0] == 0.6f);
    CHECK (rm[0] == 0.0f);
    CHECK (rs[0] == 0.0f);
}

TEST_CASE ("Tap: the mid from midSideTap is bit-identical to downmixTap, in pieces too", "[tap][side]")
{
    std::vector<std::vector<double>> in (4, std::vector<double> (1000));
    for (std::size_t c = 0; c < 4; ++c)
        for (std::size_t i = 0; i < 1000; ++i)
            in[c][i] = std::sin (0.013 * static_cast<double> (i * (c + 2)));
    const auto ch = select (2, { true, true, true, true });

    std::vector<float> stems, ref;
    downmix<double> (in, ch, 0, 1000, stems, ref);

    std::vector<const double*> ptrs;
    for (const auto& c : in)
        ptrs.push_back (c.data());
    std::vector<float> sm (1000), rm (1000), ss (1000), rs (1000);
    for (int s = 0, step = 1; s < 1000; s += step, step = step * 7 % 300 + 1)
    {
        const int n = std::min (step, 1000 - s);
        analysis::midSideTap (ptrs.data(), ch, s, n, sm.data() + s, rm.data() + s, ss.data() + s, rs.data() + s);
    }
    CHECK (sm == stems);
    CHECK (rm == ref);
    for (std::size_t i = 0; i < 1000; ++i)
    {
        REQUIRE (ss[i] == (static_cast<float> (in[0][i]) - static_cast<float> (in[1][i])) * 0.5f);
        REQUIRE (rs[i] == (static_cast<float> (in[2][i]) - static_cast<float> (in[3][i])) * 0.5f);
    }
}

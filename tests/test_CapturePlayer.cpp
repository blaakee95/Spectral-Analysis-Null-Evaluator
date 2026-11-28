#include "dsp/analysis/CapturePlayer.h"
#include "CaptureFixtures.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>

using namespace sane;
using analysis::CaptureAnalysis;
using analysis::CapturePlayer;
using analysis::CaptureRing;
using analysis::CaptureSnapshot;
using analysis::kCapturePacketSize;
using analysis::StereoPart;

namespace
{
constexpr double kRate = test::kCaptureRate;

/** About 3 s with hits at 0.5, 1.0 and 2.0 s (mono content, so its side is silent). */
std::shared_ptr<const CaptureSnapshot> threeHits()
{
    const std::size_t n = 3 * 44100 / kCapturePacketSize * kCapturePacketSize;
    const auto audio = test::bursts (n, { 0.5, 1.0, 2.0 });
    CaptureRing ring;
    ring.prepare (kRate, 10.0);
    test::feed (ring, audio, audio);
    return std::make_shared<const CaptureSnapshot> (ring.snapshot());
}

std::shared_ptr<const CaptureAnalysis> analyse (StereoPart part = StereoPart::Mid)
{
    static const auto snapshot = threeHits();
    return std::make_shared<const CaptureAnalysis> (snapshot, part);
}

long long lastSample (const CapturePlayer& p) { return static_cast<long long> (p.capture()->numSamples()) - 1; }
long long hit (const CapturePlayer& p, int i) { return p.capture()->onsetSample (static_cast<std::size_t> (i)); }
} // namespace

TEST_CASE ("Capture player: a new snapshot starts paused, one second before its end", "[capture][player]")
{
    const auto c = analyse();
    REQUIRE (c->onsets().size() == 3);

    CapturePlayer p;
    CHECK_FALSE (p.showing());
    p.load (c, /*show*/ false);
    CHECK (p.capture() == c);
    CHECK_FALSE (p.showing()); // still Live: the user went Live while it was analysed
    CHECK_FALSE (p.playing());
    CHECK (p.cursor() == static_cast<long long> (c->numSamples()) - static_cast<long long> (kRate));
    CHECK (p.selectedOnset() == 2); // the hit at 2.0 s, nearest to 1.99 s

    p.load (c, /*show*/ true);
    CHECK (p.showing());
}

TEST_CASE ("Capture player: modes are switched only by the user, and Live keeps the place", "[capture][player]")
{
    CapturePlayer p;
    CHECK_FALSE (p.setSnapshotMode (true)); // nothing to show yet
    CHECK_FALSE (p.snapshotMode());

    p.load (analyse(), false);
    REQUIRE (p.setSnapshotMode (true));
    p.seek (20000);
    p.zoom (-2);
    REQUIRE (p.togglePlay());

    CHECK (p.setSnapshotMode (false));
    CHECK_FALSE (p.showing());
    CHECK_FALSE (p.playing()); // Live stops playback...
    CHECK (p.setSnapshotMode (true));
    CHECK (p.cursor() == 20000); // ...but keeps the cursor and zoom
    CHECK (p.zoomStep() == analysis::kDefaultCaptureZoom - 2);
}

TEST_CASE ("Capture player: moving through a capture does nothing unless it is shown", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), false);
    const long long cursor = p.cursor();
    const int selected = p.selectedOnset();
    CHECK_FALSE (p.togglePlay());
    p.stepHit (-1);
    p.stepFrame (+1);
    p.seek (0);
    CHECK_FALSE (p.advance (0.1));
    CHECK (p.cursor() == cursor);
    CHECK (p.selectedOnset() == selected);
    CHECK_FALSE (p.playing());
}

TEST_CASE ("Capture player: playback advances by elapsed time, capped, at the chosen speed", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), true);
    p.seek (0);
    REQUIRE (p.togglePlay());
    REQUIRE (p.advance (0.1));
    CHECK (p.cursor() == std::llround (0.1 * kRate));
    REQUIRE (p.advance (5.0)); // a stalled UI: at most kMaxStepSeconds
    CHECK (p.cursor() == std::llround (0.1 * kRate) + std::llround (CapturePlayer::kMaxStepSeconds * kRate));

    const long long before = p.cursor();
    p.cycleSpeed(); // 0.5x
    REQUIRE (p.advance (0.1));
    CHECK (p.cursor() == before + std::llround (0.1 * kRate * 0.5));
}

TEST_CASE ("Capture player: playback stops at the end, and play again starts from the beginning", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), true);
    p.seek (lastSample (p) - 100);
    REQUIRE (p.togglePlay());
    CHECK (p.advance (0.25)); // it was playing...
    CHECK (p.cursor() == lastSample (p));
    CHECK_FALSE (p.playing()); // ...and has stopped
    CHECK_FALSE (p.advance (0.25));

    REQUIRE (p.togglePlay());
    CHECK (p.playing());
    CHECK (p.cursor() == 0);
}

TEST_CASE ("Capture player: playback selects the latest hit at or before the cursor", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), true);
    p.zoom (-100); // narrowest window, so the seek below selects nothing
    p.seek (hit (p, 0) + 3000);
    REQUIRE (p.selectedOnset() == -1);
    REQUIRE (p.togglePlay());

    REQUIRE (p.advance (0.05));
    CHECK (p.selectedOnset() == 0);
    while (p.playing() && p.cursor() <= hit (p, 1)) // at the hit itself, it's still the one before
    {
        CHECK (p.selectedOnset() == 0);
        p.advance (0.05);
    }
    CHECK (p.selectedOnset() == 1);
}

TEST_CASE ("Capture player: speed cycles 1x, 0.5x, 0.25x", "[capture][player]")
{
    CapturePlayer p;
    CHECK (p.speed() == 1.0);
    p.cycleSpeed();
    CHECK (p.speed() == 0.5);
    p.cycleSpeed();
    CHECK (p.speed() == 0.25);
    p.cycleSpeed();
    CHECK (p.speed() == 1.0);
}

TEST_CASE ("Capture player: stepping goes hit to hit, pauses, and stops at the ends", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), true);
    p.seek (0);
    REQUIRE (p.togglePlay());

    p.stepHit (+1);
    CHECK_FALSE (p.playing());
    CHECK (p.selectedOnset() == 0);
    CHECK (p.cursor() == hit (p, 0));
    p.stepHit (+1);
    p.stepHit (+1);
    CHECK (p.selectedOnset() == 2);
    p.stepHit (+1); // past the last: stays
    CHECK (p.selectedOnset() == 2);
    CHECK (p.cursor() == hit (p, 2));
    p.stepHit (-1);
    CHECK (p.selectedOnset() == 1);
    CHECK (p.cursor() == hit (p, 1));
}

TEST_CASE ("Capture player: frame stepping goes frame to frame, pauses, and stops at the ends", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), true);
    const auto& c = *p.capture();
    REQUIRE (c.frames().size() > 4);
    const long long frame = c.frameIndexAt (p.cursor());
    REQUIRE (p.togglePlay());

    p.stepFrame (+1);
    CHECK_FALSE (p.playing());
    CHECK (p.cursor() == c.frameCentre (static_cast<std::size_t> (frame + 1)));
    p.stepFrame (+1);
    p.stepFrame (-1);
    CHECK (p.cursor() == c.frameCentre (static_cast<std::size_t> (frame + 1)));

    // From between two frames: to the frame after the nearest one.
    p.seek (c.frameCentre (10) + static_cast<long long> (c.hopSize() / 4));
    p.stepFrame (+1);
    CHECK (p.cursor() == c.frameCentre (11));

    // Several at once (Shift), clamped at the end.
    p.stepFrame (+5);
    CHECK (p.cursor() == c.frameCentre (16));
    p.stepFrame (-5);
    CHECK (p.cursor() == c.frameCentre (11));
    const auto lastFrame5 = c.frames().size() - 1;
    p.seek (c.frameCentre (lastFrame5 - 2));
    p.stepFrame (+5);
    CHECK (p.cursor() == c.frameCentre (lastFrame5));

    const auto lastFrame = c.frames().size() - 1;
    p.seek (1LL << 40);
    p.stepFrame (+1); // past the last: stays on it
    CHECK (c.frameIndexAt (p.cursor()) == static_cast<long long> (lastFrame));
    p.seek (0);
    const long long first = c.frameIndexAt (p.cursor());
    p.stepFrame (-1); // nothing before the capture's start
    CHECK (c.frameIndexAt (p.cursor()) == first);
    CHECK (p.cursor() >= 0);
}

TEST_CASE ("Capture player: seeking clamps, and selects a hit only within a quarter of the window", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), true);
    p.seek (-500);
    CHECK (p.cursor() == 0);
    p.seek (1LL << 40);
    CHECK (p.cursor() == lastSample (p));

    p.zoom (-1); // 1 s window: a quarter is 11025 samples
    REQUIRE (p.zoomSeconds() == 1.0);
    p.seek (hit (p, 1) + 10000);
    CHECK (p.selectedOnset() == 1);
    p.seek (hit (p, 1) + 12000);
    CHECK (p.selectedOnset() == -1);
}

TEST_CASE ("Capture player: zoom is clamped to its steps", "[capture][player]")
{
    CapturePlayer p;
    CHECK (p.zoomSeconds() == 2.0);
    p.zoom (+100);
    CHECK (p.zoomStep() == analysis::kNumCaptureZoomSteps - 1);
    CHECK (p.zoomSeconds() == 30.0);
    p.zoom (-100);
    CHECK (p.zoomStep() == 0);
    CHECK (p.zoomSeconds() == 0.05);
}

TEST_CASE ("Capture player: switching mid/side keeps the place and reselects the hit", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse (StereoPart::Mid), true);
    p.seek (0);
    p.stepHit (+1);
    const long long cursor = p.cursor();
    REQUIRE (p.selectedOnset() == 0);

    p.setPart (analyse (StereoPart::Side)); // mono content: a silent side, no hits
    CHECK (p.cursor() == cursor);
    CHECK (p.selectedOnset() == -1);
    CHECK (p.showing());

    p.setPart (analyse (StereoPart::Mid));
    CHECK (p.cursor() == cursor);
    CHECK (p.selectedOnset() == 0);

    p.setPart (nullptr); // no snapshot for that part
    CHECK_FALSE (p.showing());
}

TEST_CASE ("Capture player: discarding goes Live and forgets the capture", "[capture][player]")
{
    CapturePlayer p;
    p.load (analyse(), true);
    REQUIRE (p.togglePlay());
    p.discard();
    CHECK (p.capture() == nullptr);
    CHECK_FALSE (p.snapshotMode());
    CHECK_FALSE (p.playing());
    CHECK (p.selectedOnset() == -1);
    CHECK_FALSE (p.setSnapshotMode (true));
}

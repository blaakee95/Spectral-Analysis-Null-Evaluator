#pragma once

#include "dsp/analysis/Capture.h"

#include <memory>

namespace sane::analysis
{
/** Transient-view zoom steps (seconds shown across the view) while a snapshot is shown. */
inline constexpr double kCaptureZoomSeconds[] = { 0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0 };
inline constexpr int kNumCaptureZoomSteps = static_cast<int> (sizeof (kCaptureZoomSeconds) / sizeof (kCaptureZoomSeconds[0]));
inline constexpr int kDefaultCaptureZoom = 5; // 2 s, the same span as the live transient view

/** The snapshot transport: which capture is shown, whether it is shown (Live or Snapshot mode), and
    where in it the user is: the cursor, play/pause and speed, the transient view's zoom and the
    selected hit. Plain state with no clock or threads. The caller passes elapsed time to advance(),
    and decides when to redraw. Main thread only.

    Only the user switches modes, never the host's transport. Switching to Live keeps the capture,
    cursor, zoom and selected hit for when the user comes back. Moving through the capture (play,
    step, seek, advance) does nothing unless it is shown. */
class CapturePlayer
{
public:
    using CapturePtr = std::shared_ptr<const CaptureAnalysis>;

    /** Playback never jumps more than this per advance(), so a stalled UI doesn't skip ahead. */
    static constexpr double kMaxStepSeconds = 0.25;

    /** A new snapshot (not empty) replaces the old one. The cursor starts one second before its end,
        roughly where whatever prompted the capture happened, paused. `show`: switch to Snapshot. */
    void load (CapturePtr capture, bool show);

    /** The other analysis (mid or side) of the same snapshot, or nullptr: same cursor, nearest hit. */
    void setPart (CapturePtr capture);

    /** Drops the capture (its positions no longer match, after a sample-rate change) and goes Live. */
    void discard() noexcept;

    /** Live (false) or Snapshot (true). Snapshot is refused (returns false) without a capture. */
    bool setSnapshotMode (bool on) noexcept;

    /** Play or pause; at the end, play from the start. Returns false (doing nothing) unless shown. */
    bool togglePlay() noexcept;

    /** 1x -> 0.5x -> 0.25x -> 1x. */
    void cycleSpeed() noexcept;

    /** To the previous (-1) or next (+1) hit, pausing. Nothing past the first or last. */
    void stepHit (int direction) noexcept;

    /** To the centre of the spectrum frame `frames` away (negative: back), pausing, and selecting a hit
        as seek() does. Clamped to the first and last frame (a frame centred before the capture starts
        can't be reached). */
    void stepFrame (int frames) noexcept;

    /** Moves the cursor (clamped to the capture) and selects the nearest hit if it lies within a
        quarter of the zoomed window, else none. */
    void seek (long long sample) noexcept;

    /** +1 wider, -1 narrower, clamped to kCaptureZoomSeconds. */
    void zoom (int direction) noexcept;

    /** Playing and shown: moves the cursor on by `elapsedSeconds` (at most kMaxStepSeconds) at the
        current speed, stops at the end, and selects the latest hit at or before the cursor.
        Returns whether it was playing (so the views need redrawing). */
    bool advance (double elapsedSeconds) noexcept;

    const CapturePtr& capture() const noexcept { return shown; }
    bool snapshotMode() const noexcept { return inSnapshotMode; }
    /** A capture is shown: Snapshot mode, with a capture. */
    bool showing() const noexcept { return inSnapshotMode && shown != nullptr; }
    bool playing() const noexcept { return isPlaying; }
    double speed() const noexcept { return playSpeed; }
    long long cursor() const noexcept { return cursorPos; }
    int zoomStep() const noexcept { return zoomIndex; }
    double zoomSeconds() const noexcept { return kCaptureZoomSeconds[zoomIndex]; }
    /** Index into capture()->onsets(), or -1. */
    int selectedOnset() const noexcept { return selected; }

private:
    long long lastSample() const noexcept { return static_cast<long long> (shown->numSamples()) - 1; }

    CapturePtr shown;
    bool inSnapshotMode = false;
    bool isPlaying = false;
    double playSpeed = 1.0;
    long long cursorPos = 0;
    int zoomIndex = kDefaultCaptureZoom;
    int selected = -1;
};
} // namespace sane::analysis

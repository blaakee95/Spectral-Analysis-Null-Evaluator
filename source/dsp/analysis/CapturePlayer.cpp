#include "dsp/analysis/CapturePlayer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace sane::analysis
{
void CapturePlayer::load (CapturePtr capture, bool show)
{
    shown = std::move (capture);
    if (show)
        inSnapshotMode = true;
    cursorPos = std::max (0LL, static_cast<long long> (shown->numSamples()) - static_cast<long long> (shown->sampleRate()));
    isPlaying = false;
    selected = shown->onsetIndexAt (cursorPos);
}

void CapturePlayer::setPart (CapturePtr capture)
{
    shown = std::move (capture);
    if (shown)
        selected = shown->onsetIndexAt (cursorPos);
}

void CapturePlayer::discard() noexcept
{
    shown.reset();
    inSnapshotMode = false;
    isPlaying = false;
    selected = -1;
}

bool CapturePlayer::setSnapshotMode (bool on) noexcept
{
    if (on && ! shown)
        return false; // nothing to show yet
    inSnapshotMode = on;
    if (! on)
        isPlaying = false; // the cursor, zoom and selected hit are kept for when the user comes back
    return true;
}

bool CapturePlayer::togglePlay() noexcept
{
    if (! showing())
        return false;
    if (! isPlaying && cursorPos >= lastSample())
        cursorPos = 0; // at the end: play from the start
    isPlaying = ! isPlaying;
    return true;
}

void CapturePlayer::cycleSpeed() noexcept
{
    playSpeed = playSpeed >= 1.0 ? 0.5 : playSpeed >= 0.5 ? 0.25 : 1.0;
}

void CapturePlayer::stepHit (int direction) noexcept
{
    if (! showing())
        return;
    const int index = direction < 0 ? shown->prevOnset (cursorPos) : shown->nextOnset (cursorPos);
    if (index < 0)
        return;
    isPlaying = false;
    selected = index;
    cursorPos = shown->onsetSample (static_cast<std::size_t> (index));
}

void CapturePlayer::stepFrame (int frames) noexcept
{
    if (! showing() || shown->frames().empty())
        return;
    const long long last = static_cast<long long> (shown->frames().size()) - 1;
    const long long target = std::clamp (shown->frameIndexAt (cursorPos) + frames, 0LL, last);
    isPlaying = false;
    seek (shown->frameCentre (static_cast<std::size_t> (target)));
}

void CapturePlayer::seek (long long sample) noexcept
{
    if (! showing())
        return;
    cursorPos = std::clamp (sample, 0LL, lastSample());
    const int nearest = shown->onsetIndexAt (cursorPos);
    const double window = zoomSeconds() * shown->sampleRate();
    selected = nearest >= 0 && std::llabs (shown->onsetSample (static_cast<std::size_t> (nearest)) - cursorPos) < window / 4.0 ? nearest : -1;
}

void CapturePlayer::zoom (int direction) noexcept
{
    zoomIndex = std::clamp (zoomIndex + direction, 0, kNumCaptureZoomSteps - 1);
}

bool CapturePlayer::advance (double elapsedSeconds) noexcept
{
    if (! showing() || ! isPlaying)
        return false;
    const long long end = lastSample();
    cursorPos += static_cast<long long> (std::llround (std::min (elapsedSeconds, kMaxStepSeconds) * shown->sampleRate() * playSpeed));
    if (cursorPos >= end)
    {
        cursorPos = end;
        isPlaying = false;
    }
    // Follow the latest hit at or before the cursor.
    const int next = shown->nextOnset (cursorPos - static_cast<long long> (shown->blockSize()) - 1);
    const int current = next < 0 ? static_cast<int> (shown->onsets().size()) - 1 : next - 1;
    if (current >= 0 && shown->onsetSample (static_cast<std::size_t> (current)) <= cursorPos)
        selected = current;
    return true;
}
} // namespace sane::analysis

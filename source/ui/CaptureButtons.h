#pragma once

// Which of the capture bar's Capture and Trash buttons work. SANE holds at most one snapshot, and the
// buttons show it: Capture works only while none is held, Trash only while one is. So a snapshot is
// never replaced by accident, and the state reads from the buttons without any text.
// Trash discards the snapshot only; the 30 s recording keeps running, so Capture straight after Trash
// takes the audio that played meanwhile.
// Plain C++ (no IGraphics) so it can be unit-tested. The capture bar draws and handles clicks with it,
// and SANE::CaptureNow refuses a capture it disallows.

namespace sane::ui
{
struct CaptureButtons
{
    bool capture = false; // take a snapshot of the last 30 s
    bool trash = false;   // discard the snapshot
};

/** `hasSnapshot`: one is held (shown or not). `analysing`: a capture is being analysed. `hasAudio`:
    the recording holds some audio. */
inline CaptureButtons captureButtons (bool hasSnapshot, bool analysing, bool hasAudio) noexcept
{
    CaptureButtons b;
    if (analysing)
        return b;
    b.capture = ! hasSnapshot && hasAudio;
    b.trash = hasSnapshot;
    return b;
}
} // namespace sane::ui

#pragma once

// Keyboard shortcuts for a snapshot: A and D step back and forward (SANE's key handler picks a spectrum
// frame or a hit, by view), so the mouse stays free for hovering the views. Plain C++ (no IGraphics) so
// it can be unit-tested; the handler passes it iPlug2's IKeyPress fields.
//
// Deliberately narrow, because a key SANE handles never reaches the host: only A and D, alone or with
// Shift (a bigger step), and only while a snapshot is shown. Every other key, and A or D with Ctrl or
// Alt, goes to the host as usual.

namespace sane::ui
{
/** Windows virtual-key codes (iPlug2's IKeyPress::VK uses them on every platform) for the letters. */
inline constexpr int kCaptureKeyBack = 0x41;    // A
inline constexpr int kCaptureKeyForward = 0x44; // D

/** Steps per key press with Shift held. */
inline constexpr int kCaptureKeyShiftSteps = 5;

/** Signed steps for a key press: -1 (back) for A, +1 (forward) for D, times kCaptureKeyShiftSteps with
    Shift. 0 when SANE should leave the key to the host: any other key, Ctrl or Alt held, or no
    snapshot shown. */
inline int captureKeyStep (int virtualKey, bool shift, bool ctrl, bool alt, bool snapshotShown) noexcept
{
    if (! snapshotShown || ctrl || alt)
        return 0;
    const int steps = shift ? kCaptureKeyShiftSteps : 1;
    if (virtualKey == kCaptureKeyBack)
        return -steps;
    if (virtualKey == kCaptureKeyForward)
        return steps;
    return 0;
}
} // namespace sane::ui

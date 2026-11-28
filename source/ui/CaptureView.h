#pragma once

// Shared state for showing a frozen capture instead of live data. SANE owns the capture and the
// cursor; each view implements ICaptureView and draws the capture at the cursor while one is set.

#include "dsp/analysis/Capture.h"

#include <cstddef>
#include <cstdio>
#include <memory>

namespace sane::ui
{
/** Transient-view zoom steps (seconds shown across the view) in capture mode. */
inline constexpr double kCaptureZoomSeconds[] = {0.05, 0.1, 0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 30.0};
inline constexpr int kNumCaptureZoomSteps = static_cast<int>(sizeof(kCaptureZoomSeconds) / sizeof(kCaptureZoomSeconds[0]));
inline constexpr int kDefaultCaptureZoom = 5; // 2 s, the same span as the live transient view

struct CaptureViewState
{
  std::shared_ptr<const analysis::CaptureAnalysis> capture;
  long long cursor = 0;            ///< sample index into the capture
  int zoom = kDefaultCaptureZoom;  ///< index into kCaptureZoomSeconds
  int selectedOnset = -1;          ///< index into capture->onsets(), or -1

  double ZoomSeconds() const { return kCaptureZoomSeconds[zoom]; }
};

/** What a view keeps of SetCaptureView's `state`: a copy while a capture is shown, and an empty state
    (no capture) for live data. */
inline CaptureViewState captureStateOrLive(const CaptureViewState* state)
{
  return state != nullptr && state->capture != nullptr ? *state : CaptureViewState {};
}

/** A view that can show a capture. `state` is nullptr for live data; otherwise it stays valid only
    for the duration of the call, so implementations copy what they need. */
class ICaptureView
{
public:
  virtual ~ICaptureView() = default;
  virtual void SetCaptureView(const CaptureViewState* state) = 0;
  /** Forgets the live data shown so far, because the analysed signal changed (Mid to Side or back). */
  virtual void ClearLive() {}
};

/** "1:02.345" for a time in seconds. */
inline const char* FormatTime(double seconds, char* buf, std::size_t size)
{
  const bool negative = seconds < 0.0;
  if (negative)
    seconds = -seconds;
  const int minutes = static_cast<int>(seconds / 60.0);
  std::snprintf(buf, size, "%s%d:%06.3f", negative ? "-" : "", minutes, seconds - 60.0 * minutes);
  return buf;
}

/** Song time of `sample` in a capture ("2:22.315"), or capture-relative time ("capture 0:12.400")
    when the transport wasn't running. */
inline const char* FormatCaptureTime(const analysis::CaptureAnalysis& c, long long sample, char* buf, std::size_t size)
{
  char t[32];
  if (const auto song = c.songTimeAt(sample))
    std::snprintf(buf, size, "%s", FormatTime(*song, t, sizeof(t)));
  else
    std::snprintf(buf, size, "capture %s", FormatTime(static_cast<double>(sample) / c.sampleRate(), t, sizeof(t)));
  return buf;
}
} // namespace sane::ui

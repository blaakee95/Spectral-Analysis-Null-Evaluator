#pragma once

// The capture bar along the bottom of the editor.
//   [Live | Snapshot]  [Capture]  then
//     Live:     a hint (how much audio is buffered, or that a snapshot is kept)
//     Snapshot: [play/pause] [speed] [< hit] [hit >]  song time  [scrubber]
// Only the user switches modes; the host's transport never does. Switching to Live keeps the
// snapshot, and switching back shows it as it was left. Capture replaces the snapshot.
// The scrubber shows the snapshot's reference level with hit ticks coloured by attack difference, and
// an orange mark wherever the audio skips (packets dropped before analysis); click or drag it to move
// the cursor. While live, a drop or a failed capture in the last few seconds replaces the hint with an orange notice. Icons are drawn as shapes, so no special glyphs are needed.

#include "ui/CaptureView.h"
#include "ui/DrawHelpers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>

namespace sane::ui
{
class CaptureBarControl : public IControl
{
public:
  struct Callbacks
  {
    std::function<void()> capture, playPause, speed, prevHit, nextHit;
    std::function<void(bool snapshot)> setMode;
    std::function<void(long long)> seek;
  };

  CaptureBarControl(const IRECT& bounds, Callbacks callbacks)
  : IControl(bounds)
  , mCallbacks(std::move(callbacks))
  {
  }

  /** Called by SANE whenever the capture state changes. `snapshot` is nullptr when none has been taken. */
  void SetBarState(const CaptureViewState* snapshot, bool showSnapshot, bool playing, double speed, double bufferedSeconds, bool analyzing,
                   double recentSkippedSeconds, bool captureFailed)
  {
    mRecentSkipped = recentSkippedSeconds;
    mCaptureFailed = captureFailed;
    std::shared_ptr<const analysis::CaptureAnalysis> capture = snapshot ? snapshot->capture : nullptr;
    if (capture != mCapture)
      mOverviewWidth = -1; // rebuild the overview
    mCapture = std::move(capture);
    mCursor = snapshot ? snapshot->cursor : 0;
    mShowSnapshot = showSnapshot && mCapture != nullptr;
    mPlaying = playing;
    mSpeed = speed;
    mBuffered = bufferedSeconds;
    mAnalyzing = analyzing;
    SetDirty(false);
  }

  void OnMouseDown(float x, float y, const IMouseMod& mod) override
  {
    if (mLiveSegment.Contains(x, y))
      mCallbacks.setMode(false);
    else if (mSnapshotSegment.Contains(x, y) && mCapture)
      mCallbacks.setMode(true);
    else if (mCaptureButton.Contains(x, y) && !mAnalyzing)
      mCallbacks.capture();
    else if (!mShowSnapshot)
      return;
    else if (mPlayButton.Contains(x, y))
      mCallbacks.playPause();
    else if (mSpeedButton.Contains(x, y))
      mCallbacks.speed();
    else if (mPrevButton.Contains(x, y))
      mCallbacks.prevHit();
    else if (mNextButton.Contains(x, y))
      mCallbacks.nextHit();
    else if (mScrubber.Contains(x, y))
    {
      mDragging = true;
      Seek(x);
    }
  }

  void OnMouseDrag(float x, float y, float dX, float dY, const IMouseMod& mod) override
  {
    if (mDragging && mShowSnapshot)
      Seek(x);
  }

  void OnMouseUp(float x, float y, const IMouseMod& mod) override { mDragging = false; }

  void Draw(IGraphics& g) override
  {
    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT row = mRECT.GetCentredInside(mRECT.W(), 30.f);
    const IText text = detail::labelText(EAlign::Near, EVAlign::Middle);

    float x = row.L;
    const auto next = [&](float w) {
      const IRECT r(x, row.T, x + w, row.B);
      x += w + 6.f;
      return r;
    };

    // Mode switch: two segments, the active one highlighted.
    const IRECT modeSwitch = next(150.f);
    mLiveSegment = modeSwitch.GetFromLeft(modeSwitch.W() / 2.f);
    mSnapshotSegment = modeSwitch.GetFromRight(modeSwitch.W() / 2.f);
    g.FillRoundRect(toIColor(palette::historyNeutral), modeSwitch, 4.f);
    g.FillRoundRect(IColor(255, 90, 90, 100), mShowSnapshot ? mSnapshotSegment : mLiveSegment, 4.f);
    const IText segText(13.f, COLOR_WHITE, kFont, EAlign::Center, EVAlign::Middle);
    g.DrawText(segText, "Live", mLiveSegment);
    IText snapText = segText;
    if (!mCapture)
      snapText.mFGColor = IColor(255, 110, 110, 118); // nothing to show yet
    g.DrawText(snapText, "Snapshot", mSnapshotSegment);

    // Capture.
    mCaptureButton = next(110.f);
    DrawButton(g, mCaptureButton, mAnalyzing ? "Analyzing..." : "      Capture");
    if (!mAnalyzing)
      g.FillCircle(IColor(255, 230, 60, 60), mCaptureButton.L + 18.f, mCaptureButton.MH(), 5.f);

    if (!mShowSnapshot)
    {
      mPlayButton = mSpeedButton = mPrevButton = mNextButton = mScrubber = IRECT();
      char buf[220];
      if (mCaptureFailed)
      {
        IText warn = text;
        warn.mFGColor = toIColor(palette::historyResidual);
        g.DrawText(warn, mCapture ? "Capture failed: not enough memory. The earlier snapshot is kept; try again."
                                  : "Capture failed: not enough memory. Try again, or close other programs.",
                   IRECT(x + 6.f, row.T, row.R, row.B));
        return;
      }
      if (mRecentSkipped > 0.0)
      {
        // The main thread fell behind and audio never reached the analysis: say so, because the
        // views and the capture buffer silently join the audio either side of the gap.
        std::snprintf(buf, sizeof(buf), "Skipped %.1f s of audio just now (SANE was busy): the views and any capture have a gap there.",
                      std::max(mRecentSkipped, 0.1));
        IText warn = text;
        warn.mFGColor = toIColor(palette::historyResidual);
        g.DrawText(warn, buf, IRECT(x + 6.f, row.T, row.R, row.B));
        return;
      }
      if (mCapture)
      {
        char when[48];
        FormatCaptureTime(*mCapture, static_cast<long long>(mCapture->numSamples()) - 1, when, sizeof(when));
        std::snprintf(buf, sizeof(buf), "Snapshot up to %s is kept: switch to Snapshot to return to it. Capture replaces it.", when);
      }
      else
      {
        std::snprintf(buf, sizeof(buf), "SANE keeps the last %.0f s of audio (%.1f s buffered). Capture freezes it into a snapshot.",
                      analysis::CaptureRing::kSeconds, mBuffered);
      }
      g.DrawText(text, buf, IRECT(x + 6.f, row.T, row.R, row.B));
      return;
    }

    // Snapshot transport.
    mPlayButton = next(34.f);
    mSpeedButton = next(48.f);
    mPrevButton = next(58.f);
    mNextButton = next(58.f);
    const IRECT readout = next(120.f);
    mScrubber = IRECT(x, row.T, row.R, row.B);

    DrawButton(g, mPlayButton, "");
    const float cx = mPlayButton.MW(), cy = mPlayButton.MH();
    if (mPlaying)
    {
      g.FillRect(COLOR_WHITE, IRECT(cx - 5.f, cy - 6.f, cx - 2.f, cy + 6.f));
      g.FillRect(COLOR_WHITE, IRECT(cx + 2.f, cy - 6.f, cx + 5.f, cy + 6.f));
    }
    else
    {
      g.FillTriangle(COLOR_WHITE, cx - 4.f, cy - 7.f, cx - 4.f, cy + 7.f, cx + 6.f, cy);
    }
    char speed[16];
    std::snprintf(speed, sizeof(speed), "%gx", mSpeed);
    DrawButton(g, mSpeedButton, speed);
    DrawButton(g, mPrevButton, "    hit");
    g.FillTriangle(COLOR_WHITE, mPrevButton.L + 16.f, cy - 5.f, mPrevButton.L + 16.f, cy + 5.f, mPrevButton.L + 8.f, cy);
    DrawButton(g, mNextButton, "hit    ");
    g.FillTriangle(COLOR_WHITE, mNextButton.R - 16.f, cy - 5.f, mNextButton.R - 16.f, cy + 5.f, mNextButton.R - 8.f, cy);

    char when[48];
    FormatCaptureTime(*mCapture, mCursor, when, sizeof(when));
    IText t = text;
    t.mFGColor = COLOR_WHITE;
    t.mSize = 13.f;
    g.DrawText(t, when, readout);

    DrawScrubber(g);
  }

private:
  void DrawButton(IGraphics& g, const IRECT& r, const char* label)
  {
    g.FillRoundRect(toIColor(palette::historyNeutral), r, 4.f);
    if (label[0])
      g.DrawText(IText(13.f, COLOR_WHITE, kFont, EAlign::Center, EVAlign::Middle), label, r);
  }

  void DrawScrubber(IGraphics& g)
  {
    const IRECT& s = mScrubber;
    g.FillRect(IColor(255, 28, 28, 32), s);
    const int width = std::max(1, static_cast<int>(s.W()));
    const auto& blocks = mCapture->blocks();

    // Overview: the reference's level per pixel column (cached until the snapshot or width changes).
    if (mOverviewWidth != width)
    {
      mOverviewWidth = width;
      mOverview.assign(static_cast<std::size_t>(width), analysis::TransientAnalyzer::kFloorDb);
      for (std::size_t b = 0; b < blocks.size(); b++)
      {
        const auto col = std::min<std::size_t>(static_cast<std::size_t>(width) - 1, b * static_cast<std::size_t>(width) / blocks.size());
        mOverview[col] = std::max(mOverview[col], blocks[b].refDb);
      }
    }
    const IColor level = toIColor(palette::referenceLine);
    for (int c = 0; c < width; c++)
    {
      const float t = std::clamp((mOverview[static_cast<std::size_t>(c)] + 60.f) / 60.f, 0.f, 1.f);
      const float h = t * (s.H() - 4.f);
      g.DrawLine(level, s.L + c + 0.5f, s.MH() - h / 2.f, s.L + c + 0.5f, s.MH() + h / 2.f);
    }

    // Hit ticks along the bottom, coloured by attack difference, faint where the stems hardly have the hit.
    const double n = static_cast<double>(std::max<std::size_t>(1, mCapture->numSamples()));
    for (std::size_t i = 0; i < mCapture->onsets().size(); i++)
    {
      const float xp = s.L + s.W() * static_cast<float>(static_cast<double>(mCapture->onsetSample(i)) / n);
      const auto& e = mCapture->onsets()[i];
      IColor colour = toIColor(onsetColor(e.attackDeltaDb));
      colour.A = static_cast<int>(colour.A * hitOpacity(e.stemsHit));
      g.DrawLine(colour, xp, s.B - 7.f, xp, s.B, nullptr, 1.5f);
    }

    // Gaps: where packets were dropped, the audio either side is joined. Mark them full height.
    for (const auto& gap : mCapture->gaps())
    {
      const float xp = s.L + s.W() * static_cast<float>(static_cast<double>(gap.sample) / n);
      g.DrawLine(toIColor(palette::historyResidual), xp, s.T, xp, s.B, nullptr, 2.f);
    }

    detail::drawCursorLine(g, s.L + s.W() * static_cast<float>(static_cast<double>(mCursor) / n), s.T, s.B, 2.f);
  }

  void Seek(float x)
  {
    const double frac = std::clamp((x - mScrubber.L) / mScrubber.W(), 0.f, 1.f);
    mCallbacks.seek(static_cast<long long>(frac * static_cast<double>(mCapture->numSamples())));
  }

  Callbacks mCallbacks;
  std::shared_ptr<const analysis::CaptureAnalysis> mCapture; // the latest snapshot, shown or not
  long long mCursor = 0;
  bool mShowSnapshot = false;
  bool mPlaying = false;
  double mSpeed = 1.0;
  double mBuffered = 0.0;
  double mRecentSkipped = 0.0; // seconds skipped in a recent drop, or 0
  bool mCaptureFailed = false;  // the last capture couldn't be taken or analysed (recently)
  bool mAnalyzing = false;
  bool mDragging = false;

  IRECT mLiveSegment, mSnapshotSegment, mCaptureButton, mPlayButton, mSpeedButton, mPrevButton, mNextButton, mScrubber;
  std::vector<float> mOverview;
  int mOverviewWidth = -1;
};
} // namespace sane::ui

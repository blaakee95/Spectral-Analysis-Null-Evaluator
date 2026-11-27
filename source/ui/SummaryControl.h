#pragma once

// Summary readout: one line above the views with the broadband figures, so the big picture reads at a
// glance in every view: level, left over, stem fit, timing offset, polarity. Each reads correctly whether
// the main input is all the stems or one of them (.dev/docs/metrics.md, "Summary readout").
//
// Live: SANE::OnIdle sends a SummaryMsg a few times a second (the last NullSummaryWindow::kWindowSeconds
// of signal, timing and polarity from the latest spectrum frame). Snapshot: the capture's own summary
// (the whole capture) and the frame at the cursor, through ICaptureView.

#include "dsp/analysis/NullSummary.h"
#include "ui/SpectrumControls.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace sane::ui
{
inline constexpr int kMsgTagSummary = 3;

/** A level difference at least this large (dB, either way) is highlighted. */
inline constexpr double kSummaryOffsetWarnDb = 0.5;

/** A stem fit at least this large (dB, either way) is highlighted. */
inline constexpr double kSummaryFitWarnDb = 1.0;

struct SummaryMsg
{
  analysis::NullSummary summary;
  double windowSeconds = 0.0; ///< the window's full length (live)
  int gaps = 0;               ///< snapshot only: places where its audio skips
  int lagSamples = 0;         ///< from the latest DisplayFrame
  float correlation = 0.f;
  float sampleRate = 0.f;
  bool refPresent = true;
};

class SummaryControl : public IControl, public ICaptureView
{
public:
  explicit SummaryControl(const IRECT& bounds)
  : IControl(bounds)
  {
    SetIgnoreMouse(true);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    if (mCaptureMode || msgTag != kMsgTagSummary || dataSize != static_cast<int>(sizeof(SummaryMsg)) || pData == nullptr)
      return;
    std::memcpy(&mMsg, pData, sizeof(SummaryMsg));
    SetDirty(false);
  }

  void SetCaptureView(const CaptureViewState* state) override
  {
    const bool wasCapture = mCaptureMode;
    mCaptureMode = state != nullptr && state->capture != nullptr;
    if (mCaptureMode)
    {
      const auto& c = *state->capture;
      mMsg.summary = c.nullSummary();
      mMsg.windowSeconds = c.seconds();
      mMsg.gaps = static_cast<int>(c.gaps().size());
      const long long k = c.frameIndexAt(state->cursor);
      const auto* f = k >= 0 ? &c.frames()[static_cast<std::size_t>(k)] : nullptr;
      mMsg.lagSamples = f ? f->lagSamples : 0;
      mMsg.correlation = f ? f->correlation : 0.f;
      mMsg.sampleRate = static_cast<float>(c.sampleRate());
      mMsg.refPresent = f ? f->refPresent : true;
    }
    else if (wasCapture)
      mMsg = SummaryMsg{}; // back to live: wait for the next live summary rather than show the capture's
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    const IText label(13.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Middle);
    const auto& s = mMsg.summary;
    const bool valid = s.valid && mMsg.refPresent;
    char buf[96];
    float x = mRECT.L;

    const auto segment = [&](const char* text, Rgba colour = palette::gridLabel) {
      IText t = label;
      t.mFGColor = toIColor(colour);
      IRECT measured;
      const float w = g.MeasureText(t, text, measured);
      g.DrawText(t, text, IRECT(x, mRECT.T, x + w + 2.f, mRECT.B));
      x += w + 22.f;
    };

    // What the figures cover.
    if (mCaptureMode && mMsg.gaps > 0)
    {
      std::snprintf(buf, sizeof(buf), "Capture (%.1f s, %d gap%s):", s.seconds, mMsg.gaps, mMsg.gaps == 1 ? "" : "s");
      segment(buf, palette::historyResidual);
    }
    else if (mCaptureMode)
      std::snprintf(buf, sizeof(buf), "Capture (%.1f s):", s.seconds);
    else if (s.seconds > 0.0 && s.seconds < mMsg.windowSeconds - 0.05)
      std::snprintf(buf, sizeof(buf), "Last %.1f s:", s.seconds);
    else
      std::snprintf(buf, sizeof(buf), "Last %.0f s:", mMsg.windowSeconds);
    if (!(mCaptureMode && mMsg.gaps > 0))
      segment(buf);

    if (!mMsg.refPresent)
    {
      segment("No reference connected");
      return;
    }

    // Level: the stems' energy against the mix's. All the stems: the level offset. One stem: its share.
    if (valid)
    {
      std::snprintf(buf, sizeof(buf), "Level %+.2f dB", s.energyShareDb);
      segment(buf, s.energyShareDb >= kSummaryOffsetWarnDb    ? palette::historyLouder
                   : s.energyShareDb <= -kSummaryOffsetWarnDb ? palette::historyQuieter
                                                              : palette::gridLabel);
    }
    else
      segment("Level --");

    // Left over: what the stems don't account for, relative to what they do. All the stems: the
    // separation residual. One stem: the rest of the mix.
    segment(valid && s.offsetValid ? FormatDb("Left over", s.offsetRemovedNullDb, buf, sizeof(buf)) : "Left over --");

    // Fit: blue where part of the stems' sound is in other stems, red where they have sound the mix lacks.
    if (valid && s.fitValid)
    {
      std::snprintf(buf, sizeof(buf), "Fit %+.1f dB", s.stemFitDb);
      segment(buf, s.stemFitDb >= kSummaryFitWarnDb    ? palette::historyLouder
                   : s.stemFitDb <= -kSummaryFitWarnDb ? palette::historyQuieter
                                                       : palette::gridLabel);
    }
    else
      segment("Fit --");

    if (valid)
    {
      const double ms = mMsg.sampleRate > 0.f ? 1000.0 * mMsg.lagSamples / mMsg.sampleRate : 0.0;
      std::snprintf(buf, sizeof(buf), "Timing %+d smp (%+.2f ms)", mMsg.lagSamples, ms);
      segment(buf, mMsg.lagSamples != 0 ? palette::historyLouder : palette::gridLabel);
      const bool inverted = mMsg.correlation < 0.f;
      segment(inverted ? "Polarity INVERTED" : "Polarity normal", inverted ? palette::historyLouder : palette::gridLabel);
    }
    else
    {
      segment("Timing --");
      segment("Polarity --");
    }
  }

private:
  static const char* FormatDb(const char* name, double db, char* buf, std::size_t size)
  {
    if (db <= analysis::kNullFloorDb)
      std::snprintf(buf, size, "%s < %.0f dB", name, analysis::kNullFloorDb);
    else
      std::snprintf(buf, size, "%s %.1f dB", name, db);
    return buf;
  }

  SummaryMsg mMsg;
  bool mCaptureMode = false;
};
} // namespace sane::ui

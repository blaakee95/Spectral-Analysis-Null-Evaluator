#pragma once

// Phase view: phase of the stems relative to the reference against log frequency, drawn fainter
// where coherence is low, with a readout of the broadband offset, polarity and correlation.
// Fed DisplayFrames like SpectrumOverlayControl (see SpectrumControls.h).

#include "ui/SpectrumControls.h"

#include <cmath>
#include <cstdio>

namespace sane::ui
{
class PhaseControl : public IControl, public ICaptureView
{
public:
  explicit PhaseControl(const IRECT& bounds)
  : IControl(bounds)
  {
    SetIgnoreMouse(true);
    mFrame.stemsDb.fill(analysis::kSpectrumFloorDb);
    mFrame.refDb.fill(analysis::kSpectrumFloorDb);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    if (mCaptureMode)
      return; // showing a capture: ignore live frames
    if (detail::readFrame(msgTag, dataSize, pData, mFrame))
      SetDirty(false);
  }

  void SetCaptureView(const CaptureViewState* state) override
  {
    mCaptureMode = state != nullptr && state->capture != nullptr;
    if (mCaptureMode)
    {
      const long long k = state->capture->frameIndexAt(state->cursor);
      if (k >= 0)
        mFrame = state->capture->frames()[static_cast<std::size_t>(k)];
    }
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    using detail::kSpectrumPoints;

    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT readout = mRECT.GetFromTop(20.f);
    const IRECT legend = mRECT.GetFromTop(38.f).GetReducedFromTop(20.f);
    const IRECT plot = mRECT.GetReducedFromTop(42.f).GetReducedFromLeft(34.f).GetReducedFromBottom(18.f).GetReducedFromRight(4.f);

    detail::drawFreqGrid(g, plot, mRECT.B);
    DrawPhaseGrid(g, plot);

    const auto& f = mFrame;
    const char* notice = detail::referenceNotice(f);
    if (!notice)
    {
      const auto x = [&](std::size_t i) { return plot.L + plot.W() * static_cast<float>(i) / static_cast<float>(kSpectrumPoints - 1); };
      const auto y = [&](float deg) { return plot.T + plot.H() * (180.f - std::clamp(deg, -180.f, 180.f)) / 360.f; };

      g.PathClipRegion(plot);
      // One segment at a time: opacity follows coherence, and the curve breaks where the phase wraps.
      for (std::size_t i = 0; i + 1 < kSpectrumPoints; i++)
      {
        const float c = std::min(f.coherence[i], f.coherence[i + 1]);
        if (c <= 0.f || std::fabs(f.phaseDeg[i + 1] - f.phaseDeg[i]) > 180.f)
          continue;
        IColor color = toIColor(palette::stemsLine);
        color.A = static_cast<int>(255.f * (0.12f + 0.88f * c));
        g.DrawLine(color, x(i), y(f.phaseDeg[i]), x(i + 1), y(f.phaseDeg[i + 1]), nullptr, 1.5f);
      }
      g.PathClipRegion();
    }

    DrawReadout(g, readout, notice == nullptr);
    g.DrawText(detail::labelText(EAlign::Near, EVAlign::Middle),
               "Yellow: phase of the stems relative to the reference (fainter where less coherent).  "
               "Flat at 0 = aligned,  at \xC2\xB1" "180 = polarity inverted,  sloping = time offset.",
               legend.GetReducedFromLeft(34.f));
    detail::drawNotice(g, plot, notice);
  }

private:
  void DrawPhaseGrid(IGraphics& g, const IRECT& plot)
  {
    const IColor gridColor = toIColor(palette::grid);
    const IText text = detail::labelText(EAlign::Far, EVAlign::Middle);
    char buf[16];
    for (int deg = 180; deg >= -180; deg -= 90)
    {
      const float yp = plot.T + plot.H() * (180.f - static_cast<float>(deg)) / 360.f;
      IColor c = gridColor;
      if (deg == 0)
        c.A = std::min(255, c.A * 3); // in-phase line stands out
      g.DrawLine(c, plot.L, yp, plot.R, yp);
      std::snprintf(buf, sizeof(buf), "%+d", deg);
      g.DrawText(text, deg == 0 ? "0" : buf, IRECT(mRECT.L, yp - 7.f, plot.L - 5.f, yp + 7.f));
    }
  }

  void DrawReadout(IGraphics& g, const IRECT& area, bool valid)
  {
    const IText text(14.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Middle);
    if (!valid)
    {
      g.DrawText(text, "Offset --    Polarity --    Correlation --", area.GetReducedFromLeft(34.f));
      return;
    }

    const auto& f = mFrame;
    const double ms = f.sampleRate > 0.f ? 1000.0 * f.lagSamples / f.sampleRate : 0.0;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Offset %+d smp (%+.2f ms)    Polarity %s    Correlation %.3f", f.lagSamples, ms,
                  analysis::polarityInverted(f) ? "INVERTED" : "normal", std::fabs(f.correlation));
    const bool problem = f.lagSamples != 0 || analysis::polarityInverted(f);
    IText t = text;
    if (problem)
      t.mFGColor = toIColor(palette::historyLouder);
    g.DrawText(t, buf, area.GetReducedFromLeft(34.f));
  }

  analysis::DisplayFrame mFrame;
  bool mCaptureMode = false;
};
} // namespace sane::ui

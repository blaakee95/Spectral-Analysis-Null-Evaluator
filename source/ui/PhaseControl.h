#pragma once

// Phase view: phase of the stems relative to the reference against log frequency, drawn fainter
// where coherence is low, with a readout of the broadband offset, polarity and correlation.
// Fed DisplayFrames like SpectrumOverlayControl (see FrameViewBase in SpectrumControls.h).

#include "ui/SpectrumControls.h"

#include <cmath>
#include <cstdio>

namespace sane::ui
{
class PhaseControl : public FrameViewBase
{
public:
  explicit PhaseControl(const IRECT& bounds)
  : FrameViewBase(bounds)
  {
    SetIgnoreMouse(true);
  }

  void Draw(IGraphics& g) override
  {
    using detail::kSpectrumPoints;

    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT readout = mRECT.GetFromTop(20.f);
    const IRECT legend = mRECT.GetFromTop(38.f).GetReducedFromTop(20.f);
    const IRECT plot = detail::plotRect(mRECT, 42.f);
    const auto y = [&](float deg) { return plot.T + plot.H() * (180.f - std::clamp(deg, -180.f, 180.f)) / 360.f; };

    detail::drawFreqGrid(g, plot, mRECT.B);
    detail::drawValueAxis(g, plot, mRECT.L, 180.f, -180.f, 90.f, y, true, true); // the in-phase line stands out

    const auto& f = mFrame;
    const char* notice = detail::referenceNotice(f);
    if (!notice)
    {
      const auto x = [&](std::size_t i) { return plot.L + plot.W() * static_cast<float>(i) / static_cast<float>(kSpectrumPoints - 1); };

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

    DrawReadout(g, readout.GetReducedFromLeft(detail::kAxisGutter), notice == nullptr);
    // How to read the curve (coherence, flat/inverted/sloping) is in docs/manual.md, not on screen.
    using Item = detail::LegendItem;
    detail::drawLegend(g, legend.GetReducedFromLeft(detail::kAxisGutter), {Item{Item::Kind::Line, palette::stemsLine, "Main vs Sidechain"}});
    detail::drawNotice(g, plot, notice);
  }

private:
  void DrawReadout(IGraphics& g, const IRECT& area, bool valid)
  {
    const IText text(14.f, toIColor(palette::gridLabel), kFont, EAlign::Near, EVAlign::Middle);
    if (!valid)
    {
      g.DrawText(text, "Offset --    Polarity --    Correlation --", area);
      return;
    }

    const auto& f = mFrame;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "Offset %+d smp (%+.2f ms)    Polarity %s    Correlation %.3f", f.lagSamples,
                  detail::lagMs(f.lagSamples, f.sampleRate), analysis::polarityInverted(f) ? "INVERTED" : "normal", std::fabs(f.correlation));
    const bool problem = f.lagSamples != 0 || analysis::polarityInverted(f);
    IText t = text;
    if (problem)
      t.mFGColor = toIColor(palette::historyLouder);
    g.DrawText(t, buf, area);
  }
};
} // namespace sane::ui

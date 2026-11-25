#pragma once

// SANE's spectrum views:
//   SpectrumOverlayControl - live spectra: reference as a gray fill, stems as a yellow line, and
//                            the gap between them filled red (stems louder) or blue (stems quieter).
//                            In residual mode the gap is replaced by the null residual's spectrum.
//   DeltaHistoryControl    - the delta over the last few seconds, time x log frequency.
//
// Both are fed DisplayFrames from SANE::OnIdle via SendControlMsgFromDelegate and are linked to
// kParamDeltaMode (read-only) so they follow the Level/Residual switch.

#include "IControl.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "ui/ColorMaps.h"

#ifdef IGRAPHICS_NANOVG
#include "nanovg.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace sane::ui
{
using namespace iplug;
using namespace iplug::igraphics;

/** Message tag for a sane::analysis::DisplayFrame sent to these controls. */
inline constexpr int kMsgTagDisplayFrame = 1;

inline IColor toIColor(Rgba c) { return IColor(c.a, c.r, c.g, c.b); }

namespace detail
{
using analysis::DisplayFrame;
using analysis::kSpectrumPoints;

inline bool readFrame(int msgTag, int dataSize, const void* pData, DisplayFrame& out)
{
  if (msgTag != kMsgTagDisplayFrame || dataSize != static_cast<int>(sizeof(DisplayFrame)) || pData == nullptr)
    return false;
  std::memcpy(&out, pData, sizeof(DisplayFrame));
  return true;
}

/** Horizontal position (0..1) of frequency `hz` on the display's log axis. */
inline float logFreqPos(double hz)
{
  return static_cast<float>(std::log(hz / analysis::kSpectrumMinHz) / std::log(analysis::kSpectrumMaxHz / analysis::kSpectrumMinHz));
}

inline const char* freqLabel(double hz, char* buf, std::size_t size)
{
  if (hz >= 1000.0)
    std::snprintf(buf, size, "%gk", hz / 1000.0);
  else
    std::snprintf(buf, size, "%g", hz);
  return buf;
}

inline constexpr double kGridFreqs[] = {20., 50., 100., 200., 500., 1000., 2000., 5000., 10000., 20000.};
} // namespace detail

// ---------------------------------------------------------------------------------------------

class SpectrumOverlayControl : public IControl
{
public:
  static constexpr float kTopDb = 6.f;
  static constexpr float kBottomDb = -96.f;

  SpectrumOverlayControl(const IRECT& bounds, int modeParamIdx)
  : IControl(bounds, modeParamIdx)
  {
    SetIgnoreMouse(true);
    mFrame.stemsDb.fill(analysis::kSpectrumFloorDb);
    mFrame.refDb.fill(analysis::kSpectrumFloorDb);
    mFrame.residualDb.fill(analysis::kSpectrumFloorDb);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    if (detail::readFrame(msgTag, dataSize, pData, mFrame))
      SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    using detail::kSpectrumPoints;

    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT plot = mRECT.GetReducedFromLeft(34.f).GetReducedFromBottom(18.f).GetReducedFromTop(4.f).GetReducedFromRight(4.f);
    DrawGrid(g, plot);

    const auto x = [&](std::size_t i) { return plot.L + plot.W() * static_cast<float>(i) / static_cast<float>(kSpectrumPoints - 1); };
    const auto y = [&](float db) { return plot.T + plot.H() * (kTopDb - std::clamp(db, kBottomDb, kTopDb)) / (kTopDb - kBottomDb); };
    const bool residualMode = GetValue() > 0.5;
    const auto& f = mFrame;

    g.PathClipRegion(plot);

    // Reference: gray fill down to the bottom of the plot, with a faint outline.
    if (f.refPresent)
    {
      FillUnder(g, plot, f.refDb, x, y, palette::referenceFill);
      StrokeCurve(g, f.refDb, x, y, palette::referenceLine, 1.f);
    }

    if (f.refPresent && residualMode)
    {
      FillUnder(g, plot, f.residualDb, x, y, palette::residualFill);
    }
    else if (f.refPresent)
    {
      // Level mode: fill between the curves, red where the stems are louder and blue where quieter.
      // Each colour is one path of quads; a segment that changes sign is split at the crossing.
      for (int pass = 0; pass < 2; pass++)
      {
        const bool louder = pass == 0;
        bool any = false;
        g.PathClear();
        for (std::size_t i = 0; i + 1 < kSpectrumPoints; i++)
        {
          const float d0 = analysis::levelDeltaDb(f.stemsDb[i], f.refDb[i]);
          const float d1 = analysis::levelDeltaDb(f.stemsDb[i + 1], f.refDb[i + 1]);
          // Gated points draw no band: use the reference line for the stems there.
          const float s0 = d0 == 0.f ? f.refDb[i] : f.stemsDb[i];
          const float s1 = d1 == 0.f ? f.refDb[i + 1] : f.stemsDb[i + 1];
          const float x0 = x(i), x1 = x(i + 1);

          const bool in0 = louder ? d0 > 0.f : d0 < 0.f;
          const bool in1 = louder ? d1 > 0.f : d1 < 0.f;
          if (!in0 && !in1)
            continue;
          any = true;

          if (in0 && in1)
          {
            g.PathMoveTo(x0, y(f.refDb[i]));
            g.PathLineTo(x0, y(s0));
            g.PathLineTo(x1, y(s1));
            g.PathLineTo(x1, y(f.refDb[i + 1]));
            g.PathClose();
          }
          else
          {
            // Crossing at t along the segment, where the delta passes through zero.
            const float t = d0 / (d0 - d1);
            const float xc = x0 + (x1 - x0) * t;
            const float yc = y(f.refDb[i] + (f.refDb[i + 1] - f.refDb[i]) * t);
            if (in0)
            {
              g.PathMoveTo(x0, y(f.refDb[i]));
              g.PathLineTo(x0, y(s0));
              g.PathLineTo(xc, yc);
            }
            else
            {
              g.PathMoveTo(xc, yc);
              g.PathLineTo(x1, y(s1));
              g.PathLineTo(x1, y(f.refDb[i + 1]));
            }
            g.PathClose();
          }
        }
        if (any)
          g.PathFill(toIColor(louder ? palette::bandLouder : palette::bandQuieter));
      }
    }

    // Stems: yellow line on top.
    StrokeCurve(g, f.stemsDb, x, y, palette::stemsLine, 1.5f);

    g.PathClipRegion();

    DrawNotice(g, plot);
  }

private:
  template <typename X, typename Y>
  static void FillUnder(IGraphics& g, const IRECT& plot, const std::array<float, detail::kSpectrumPoints>& db, X x, Y y, Rgba color)
  {
    g.PathClear();
    g.PathMoveTo(x(0), plot.B);
    for (std::size_t i = 0; i < detail::kSpectrumPoints; i++)
      g.PathLineTo(x(i), y(db[i]));
    g.PathLineTo(x(detail::kSpectrumPoints - 1), plot.B);
    g.PathClose();
    g.PathFill(toIColor(color));
  }

  template <typename X, typename Y>
  static void StrokeCurve(IGraphics& g, const std::array<float, detail::kSpectrumPoints>& db, X x, Y y, Rgba color, float thickness)
  {
    g.PathClear();
    g.PathMoveTo(x(0), y(db[0]));
    for (std::size_t i = 1; i < detail::kSpectrumPoints; i++)
      g.PathLineTo(x(i), y(db[i]));
    g.PathStroke(toIColor(color), thickness, IStrokeOptions());
  }

  void DrawGrid(IGraphics& g, const IRECT& plot)
  {
    const IColor gridColor = toIColor(palette::grid);
    const IText hzText(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Center, EVAlign::Top);
    const IText dbText(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Far, EVAlign::Middle);
    char buf[16];

    for (double hz : detail::kGridFreqs)
    {
      const float xp = plot.L + plot.W() * detail::logFreqPos(hz);
      g.DrawLine(gridColor, xp, plot.T, xp, plot.B);
      g.DrawText(hzText, detail::freqLabel(hz, buf, sizeof(buf)), IRECT(xp - 20.f, plot.B + 3.f, xp + 20.f, mRECT.B));
    }

    for (float db = 0.f; db >= kBottomDb; db -= 12.f)
    {
      const float yp = plot.T + plot.H() * (kTopDb - db) / (kTopDb - kBottomDb);
      g.DrawLine(gridColor, plot.L, yp, plot.R, yp);
      std::snprintf(buf, sizeof(buf), "%.0f", db);
      g.DrawText(dbText, buf, IRECT(mRECT.L, yp - 7.f, plot.L - 5.f, yp + 7.f));
    }
  }

  void DrawNotice(IGraphics& g, const IRECT& plot)
  {
    const char* notice = nullptr;
    if (!mFrame.refPresent)
    {
      notice = "No reference connected: route the reference mix to SANE's sidechain input";
    }
    else
    {
      const float refPeak = *std::max_element(mFrame.refDb.begin(), mFrame.refDb.end());
      const float stemsPeak = *std::max_element(mFrame.stemsDb.begin(), mFrame.stemsDb.end());
      if (refPeak < analysis::kDeltaGateDb && stemsPeak >= analysis::kDeltaGateDb)
        notice = "Reference input is silent";
    }

    if (notice)
      g.DrawText(IText(15.f, toIColor(palette::gridLabel), "Roboto-Regular"), notice, plot.GetFromTop(40.f));
  }

  analysis::DisplayFrame mFrame;
};

// ---------------------------------------------------------------------------------------------

#ifdef IGRAPHICS_NANOVG

class DeltaHistoryControl : public IControl
{
public:
  /** Columns of history, one per analysis frame: about 8-9 s at any sample rate. */
  static constexpr int kColumns = 384;
  static constexpr int kRows = static_cast<int>(analysis::kSpectrumPoints);

  DeltaHistoryControl(const IRECT& bounds, int modeParamIdx)
  : IControl(bounds, modeParamIdx)
  , mLevelDelta(kColumns * kRows, 0.f)
  , mResidualRel(kColumns * kRows, analysis::kSpectrumFloorDb)
  , mLevel(kColumns * kRows, -200.f)
  , mPixels(kColumns * kRows * 4, 0)
  {
    SetIgnoreMouse(true);
    RecolorAll();
  }

  ~DeltaHistoryControl() override
  {
    // IGraphicsNanoVG removes all controls before it deletes its context, so the context is still valid here.
    if (mImage > 0 && mVG)
      nvgDeleteImage(mVG, mImage);
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    analysis::DisplayFrame f;
    if (!detail::readFrame(msgTag, dataSize, pData, f))
      return;

    if (f.hopSeconds > 0.f)
      mHopSeconds = f.hopSeconds;

    const int col = mWriteCol;
    for (int r = 0; r < kRows; r++)
    {
      const std::size_t p = static_cast<std::size_t>(kRows - 1 - r); // top row = highest frequency
      const std::size_t idx = Index(col, r);
      if (f.refPresent)
      {
        mLevelDelta[idx] = analysis::levelDeltaDb(f.stemsDb[p], f.refDb[p]);
        mResidualRel[idx] = analysis::residualRelativeDb(f.residualDb[p], f.stemsDb[p], f.refDb[p]);
        mLevel[idx] = std::max(f.stemsDb[p], f.refDb[p]);
      }
      else
      {
        mLevelDelta[idx] = 0.f;
        mResidualRel[idx] = analysis::kSpectrumFloorDb;
        mLevel[idx] = -200.f;
      }
    }
    RecolorColumn(col);
    mWriteCol = (mWriteCol + 1) % kColumns;
    mPixelsDirty = true;
    SetDirty(false);
  }

  void SetValueFromDelegate(double value, int valIdx = 0) override
  {
    const bool wasResidual = ResidualMode();
    IControl::SetValueFromDelegate(value, valIdx);
    if (ResidualMode() != wasResidual)
      RecolorAll();
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(toIColor(palette::background), mRECT);

    const IRECT legend = mRECT.GetFromRight(58.f);
    const IRECT strip = mRECT.GetReducedFromLeft(34.f).GetReducedFromRight(62.f).GetReducedFromBottom(18.f).GetReducedFromTop(4.f);

    auto* vg = static_cast<NVGcontext*>(g.GetDrawContext());
    if (vg && vg != mVG)
    {
      // First draw, or the editor was reopened with a new context.
      mVG = vg;
      mImage = nvgCreateImageRGBA(vg, kColumns, kRows, NVG_IMAGE_NEAREST, mPixels.data());
      mPixelsDirty = false;
    }
    if (mImage > 0 && mPixelsDirty)
    {
      nvgUpdateImage(vg, mImage, mPixels.data());
      mPixelsDirty = false;
    }

    if (mImage > 0)
    {
      // Oldest column (the write head) at the left edge, newest at the right; the image is drawn
      // in two pieces split at the head, so nothing has to be copied to scroll.
      const float colW = strip.W() / static_cast<float>(kColumns);
      const float imageW = strip.W();
      const float splitX = strip.L + colW * static_cast<float>(kColumns - mWriteCol);

      nvgBeginPath(vg);
      nvgRect(vg, strip.L, strip.T, splitX - strip.L, strip.H());
      nvgFillPaint(vg, nvgImagePattern(vg, strip.L - colW * static_cast<float>(mWriteCol), strip.T, imageW, strip.H(), 0.f, mImage, 1.f));
      nvgFill(vg);

      if (mWriteCol > 0)
      {
        nvgBeginPath(vg);
        nvgRect(vg, splitX, strip.T, strip.R - splitX, strip.H());
        nvgFillPaint(vg, nvgImagePattern(vg, splitX, strip.T, imageW, strip.H(), 0.f, mImage, 1.f));
        nvgFill(vg);
      }
    }

    DrawAxes(g, strip);
    DrawLegend(g, legend.GetReducedFromBottom(18.f).GetReducedFromTop(4.f));
  }

private:
  static std::size_t Index(int col, int row) { return static_cast<std::size_t>(row) * kColumns + static_cast<std::size_t>(col); }

  bool ResidualMode() const { return GetValue() > 0.5; }

  void RecolorColumn(int col)
  {
    const bool residual = ResidualMode();
    for (int r = 0; r < kRows; r++)
    {
      const std::size_t idx = Index(col, r);
      const Rgba c = residual ? residualColor(mResidualRel[idx], mLevel[idx]) : deltaColor(mLevelDelta[idx], mLevel[idx]);
      std::uint8_t* px = &mPixels[idx * 4];
      px[0] = c.r;
      px[1] = c.g;
      px[2] = c.b;
      px[3] = 255;
    }
  }

  void RecolorAll()
  {
    for (int col = 0; col < kColumns; col++)
      RecolorColumn(col);
    mPixelsDirty = true;
    SetDirty(false);
  }

  void DrawAxes(IGraphics& g, const IRECT& strip)
  {
    const IText label(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Far, EVAlign::Middle);
    const IColor gridColor = toIColor(palette::grid);
    char buf[16];
    for (double hz : {100., 1000., 10000.})
    {
      const float yp = strip.B - strip.H() * detail::logFreqPos(hz);
      g.DrawLine(gridColor, strip.L, yp, strip.R, yp);
      g.DrawText(label, detail::freqLabel(hz, buf, sizeof(buf)), IRECT(mRECT.L, yp - 7.f, strip.L - 5.f, yp + 7.f));
    }

    std::snprintf(buf, sizeof(buf), "-%.1f s", static_cast<double>(kColumns) * mHopSeconds);
    const IText timeText(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Top);
    g.DrawText(timeText, buf, IRECT(strip.L, strip.B + 3.f, strip.L + 60.f, mRECT.B));
    g.DrawText(IText(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Far, EVAlign::Top), "now",
               IRECT(strip.R - 60.f, strip.B + 3.f, strip.R, mRECT.B));
  }

  void DrawLegend(IGraphics& g, const IRECT& area)
  {
    const bool residual = ResidualMode();
    const IRECT bar = area.GetFromLeft(12.f);
    const int steps = 48;
    for (int i = 0; i < steps; i++)
    {
      const float t = 1.f - (static_cast<float>(i) + 0.5f) / static_cast<float>(steps); // 1 at the top
      const Rgba c = residual ? residualColor(-kResidualRangeDb * (1.f - t), 0.f)
                              : deltaColor(kDeltaRangeDb * (2.f * t - 1.f), 0.f);
      g.FillRect(toIColor(c), bar.SubRectVertical(steps, i));
    }

    const IText text(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Middle);
    const IRECT labels = area.GetReducedFromLeft(16.f);
    if (residual)
    {
      g.DrawText(text, "0 dB", labels.GetFromTop(14.f));
      g.DrawText(text, "null", labels.GetCentredInside(labels.W(), 14.f));
      g.DrawText(text, "-48", labels.GetFromBottom(14.f));
    }
    else
    {
      g.DrawText(text, "+12", labels.GetFromTop(14.f));
      g.DrawText(text, "0", labels.GetCentredInside(labels.W(), 14.f));
      g.DrawText(text, "-12", labels.GetFromBottom(14.f));
    }
  }

  int mWriteCol = 0;
  float mHopSeconds = static_cast<float>(analysis::SpectrumAnalyzer::kReferenceFftSize / analysis::SpectrumAnalyzer::kOverlap /
                                         analysis::SpectrumAnalyzer::kReferenceSampleRate);
  std::vector<float> mLevelDelta, mResidualRel, mLevel; // per cell, row-major (kRows x kColumns)
  std::vector<std::uint8_t> mPixels;                    // RGBA, same layout
  bool mPixelsDirty = true;

  NVGcontext* mVG = nullptr;
  int mImage = 0;
};

#endif // IGRAPHICS_NANOVG
} // namespace sane::ui

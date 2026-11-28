#pragma once

// SANE's spectrum views:
//   SpectrumOverlayControl - live spectra, with a legend naming the inputs: reference (sidechain)
//                            as a gray fill, stems (main input) as a yellow line, and
//                            the gap between them filled red (stems louder) or blue (stems quieter).
//                            In residual mode the gap is replaced by the null residual's spectrum.
//                            In fit mode, the stem fit around 0 dB instead (mainly for a single stem
//                            against the mix; see .dev/docs/metrics.md, "Stem fit").
//                            Hovering shows the values at the display point under the mouse.
//   DeltaHistoryControl    - the delta over the last few seconds, time x log frequency.
//
// Both are fed DisplayFrames from SANE::OnIdle via SendControlMsgFromDelegate and are linked to
// kParamDeltaMode (read-only) so they follow the Level / Residual / Fit switch. FrameViewBase is the
// live/capture plumbing shared with the phase view.

#include "IControl.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "ui/CaptureView.h"
#include "ui/ColorMaps.h"
#include "ui/DrawHelpers.h"
#include "ui/SpectrumGeometry.h"

#ifdef IGRAPHICS_NANOVG
#include "nanovg.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace sane::ui
{
/** Message tag for a sane::analysis::DisplayFrame sent to these controls. */
inline constexpr int kMsgTagDisplayFrame = 1;

/** What the Spectrum view and its history show: kParamDeltaMode, in the same order. */
enum class DeltaView { Level, Residual, Fit };
inline constexpr int kNumDeltaViews = 3;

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

/** kParamDeltaMode from a linked control's normalised value (an enum parameter steps by 1 / (n - 1)). */
inline DeltaView deltaView(double normalised)
{
  return static_cast<DeltaView>(std::clamp(static_cast<int>(std::lround(normalised * (kNumDeltaViews - 1))), 0, kNumDeltaViews - 1));
}

/** True where both inputs are below the delta gate at display point `i`. */
inline bool bothSilent(const DisplayFrame& f, std::size_t i)
{
  return f.stemsDb[i] < analysis::kDeltaGateDb && f.refDb[i] < analysis::kDeltaGateDb;
}

/** An empty frame: every level at the floor. */
inline void clearFrame(DisplayFrame& f)
{
  const bool refPresent = f.refPresent;
  f = DisplayFrame {};
  f.stemsDb.fill(analysis::kSpectrumFloorDb);
  f.refDb.fill(analysis::kSpectrumFloorDb);
  f.residualDb.fill(analysis::kSpectrumFloorDb);
  f.refPresent = refPresent;
}
} // namespace detail

// ---------------------------------------------------------------------------------------------

/** A view of one DisplayFrame: the latest live one, or the capture's frame at the cursor. */
class FrameViewBase : public IControl, public ICaptureView
{
public:
  explicit FrameViewBase(const IRECT& bounds, int paramIdx = kNoParameter)
  : IControl(bounds, paramIdx)
  {
    detail::clearFrame(mFrame);
  }

  void ClearLive() override
  {
    detail::clearFrame(mFrame); // a capture shown is set again right after
    SetDirty(false);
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
      if (const auto* f = state->capture->frameAt(state->cursor))
        mFrame = *f;
    SetDirty(false);
  }

protected:
  analysis::DisplayFrame mFrame;
  bool mCaptureMode = false;
};

// ---------------------------------------------------------------------------------------------

class SpectrumOverlayControl : public FrameViewBase
{
public:
  static constexpr float kTopDb = 6.f;
  static constexpr float kBottomDb = -96.f;
  static constexpr float kFitRangeDb = 24.f; ///< fit view: +-this many dB

private:
  /** Vertical position of a level (dB) in `plot`. */
  static auto LevelY(const IRECT& plot)
  {
    return [plot](float db) { return spectrumLevelY(db, plot.T, plot.H(), kTopDb, kBottomDb); };
  }

public:
  SpectrumOverlayControl(const IRECT& bounds, int modeParamIdx)
  : FrameViewBase(bounds, modeParamIdx)
  {
    // Takes the mouse only for the hover readout; clicks do nothing.
  }

  void OnMouseOver(float x, float y, const IMouseMod& mod) override
  {
    IControl::OnMouseOver(x, y, mod);
    mHover = PlotRect().Contains(x, y);
    mHoverX = x;
    SetDirty(false);
  }

  void OnMouseOut() override
  {
    IControl::OnMouseOut();
    mHover = false;
    SetDirty(false);
  }

  void Draw(IGraphics& g) override
  {
    using detail::kSpectrumPoints;

    g.FillRect(toIColor(palette::background), mRECT);
    const IRECT legend = mRECT.GetFromTop(18.f).GetReducedFromLeft(detail::kAxisGutter);
    const IRECT plot = PlotRect();
    const DeltaView mode = detail::deltaView(GetValue());
    const bool residualMode = mode == DeltaView::Residual;
    const auto& f = mFrame;

    if (mode == DeltaView::Fit)
    {
      DrawFitView(g, legend, plot);
      return;
    }
    detail::drawFreqGrid(g, plot, mRECT.B);
    detail::drawValueAxis(g, plot, mRECT.L, 0.f, kBottomDb, 12.f, LevelY(plot), false, false);

    const auto x = [&](std::size_t i) { return spectrumPointX(i, plot.L, plot.W()); };
    const auto y = LevelY(plot);

    g.PathClipRegion(plot);

    // Reference: gray fill down to the bottom of the plot, with a faint outline.
    const auto stems = [&](std::size_t i) { return f.stemsDb[i]; };
    const auto ref = [&](std::size_t i) { return f.refDb[i]; };
    if (f.refPresent)
    {
      detail::fillUnder(g, kSpectrumPoints, plot.B, x, ref, y, palette::referenceFill);
      detail::strokeCurve(g, kSpectrumPoints, x, ref, y, palette::referenceLine, 1.f);
    }

    if (f.refPresent && residualMode)
      detail::fillUnder(g, kSpectrumPoints, plot.B, x, [&](std::size_t i) { return f.residualDb[i]; }, y, palette::residualFill);
    else if (f.refPresent)
      detail::fillDeltaBand(g, kSpectrumPoints, x, stems, ref, y); // red: stems louder, blue: quieter

    // Stems: yellow line on top.
    detail::strokeCurve(g, kSpectrumPoints, x, stems, y, palette::stemsLine, 1.5f);

    g.PathClipRegion();

    // Red/blue need no key (the colours and the history scale say it); the residual fill does.
    using Item = detail::LegendItem;
    if (residualMode)
      detail::drawLegend(g, legend, {Item{Item::Kind::Fill, palette::referenceFill, detail::kLegendReference, palette::referenceLine},
                                     Item{Item::Kind::Line, palette::stemsLine, detail::kLegendStems},
                                     Item{Item::Kind::Fill, palette::residualFill, "Null residual (stems - reference)"}});
    else
      detail::drawInputsLegend(g, legend);

    const char* notice = detail::referenceNotice(f);
    detail::drawNotice(g, plot, notice);
    if (mHover)
      DrawHover(g, plot, residualMode);
  }

private:
  IRECT PlotRect() const { return detail::plotRect(mRECT, 22.f); }

  // Rows of the hover box: a label on the left and, where there is one, a value right-aligned in a
  // column, so the numbers line up. Rows without a value (the frequency, notices) span the box.
  struct HoverRows
  {
    struct Row
    {
      char label[32];
      char value[32];
      Rgba colour;
    };
    static constexpr int kMaxRows = 5;
    Row rows[kMaxRows];
    int n = 0;

    void add(Rgba colour, const char* label, const char* fmt = "", double v = 0.0)
    {
      if (n == kMaxRows)
        return;
      std::snprintf(rows[n].label, sizeof(rows[n].label), "%s", label);
      std::snprintf(rows[n].value, sizeof(rows[n].value), fmt, v);
      rows[n++].colour = colour;
    }
  };

  /** Starts the hover readout at display point `i`: the line there, and the frequency row. */
  static HoverRows BeginHover(IGraphics& g, const IRECT& plot, std::size_t i)
  {
    const float xp = spectrumPointX(i, plot.L, plot.W());
    g.DrawLine(IColor(140, 255, 255, 255), xp, plot.T, xp, plot.B);
    HoverRows rows;
    char freq[32];
    rows.add(palette::gridLabel, FreqText(i, freq, sizeof(freq)));
    return rows;
  }

  /** Hover readout: a line at the display point under the mouse, a dot on each curve there, and a box
      with that point's frequency and the values drawn at it (the smoothed display values). */
  void DrawHover(IGraphics& g, const IRECT& plot, bool residualMode)
  {
    const auto& f = mFrame;
    const std::size_t i = spectrumPointAtX(mHoverX, plot.L, plot.W());
    const float xp = spectrumPointX(i, plot.L, plot.W());
    const auto y = LevelY(plot);
    const float stems = f.stemsDb[i], ref = f.refDb[i];

    HoverRows rows = BeginHover(g, plot, i);
    if (f.refPresent)
      g.FillCircle(toIColor(palette::referenceLine), xp, y(ref), 3.f);
    g.FillCircle(toIColor(palette::stemsLine), xp, y(stems), 3.f);

    if (f.refPresent)
      rows.add(palette::referenceLine, "Reference:", "%.1f dB", ref);
    rows.add(palette::stemsLine, "Stems:", "%.1f dB", stems);
    if (!f.refPresent)
      rows.add(palette::gridLabel, "No reference");
    else if (detail::bothSilent(f, i))
      rows.add(palette::gridLabel, "Both silent");
    else if (residualMode)
      rows.add(palette::historyResidual, "Residual:", "%.1f dB", analysis::residualRelativeDb(f.residualDb[i], stems, ref));
    else
    {
      // Stems minus reference, signed. Anything that rounds to 0.0 shows as an unsigned, gray 0.0
      // (no "-0.0"); otherwise red when the stems are louder, blue when quieter.
      const float d = analysis::levelDeltaDb(stems, ref);
      if (std::fabs(d) < 0.05f)
        rows.add(palette::gridLabel, "Diff:", "0.0 dB");
      else
        rows.add(detail::signedColour(d, 0.05f), "Diff:", "%+.1f dB", d);
    }
    DrawReadoutBox(g, plot, xp, rows);
  }

  static const char* FreqText(std::size_t i, char* buf, std::size_t size)
  {
    const double hz = analysis::spectrumPointHz(i);
    if (hz >= 1000.0)
      std::snprintf(buf, size, "%.2f kHz", hz / 1000.0);
    else
      std::snprintf(buf, size, "%.0f Hz", hz);
    return buf;
  }

  /** The hover box beside the line at `xp`, at the top of the plot. */
  static void DrawReadoutBox(IGraphics& g, const IRECT& plot, float xp, const HoverRows& hover)
  {
    const auto* rows = hover.rows;
    const int n = hover.n;
    const IText text(12.f, toIColor(palette::gridLabel), kFont, EAlign::Near, EVAlign::Middle);
    const float gap = 10.f; // between the label column and the value column
    float labelW = 0.f, valueW = 0.f, spanW = 0.f;
    for (int k = 0; k < n; k++)
    {
      IRECT measured;
      const float lw = g.MeasureText(text, rows[k].label, measured);
      if (rows[k].value[0] == '\0')
        spanW = std::max(spanW, lw);
      else
      {
        labelW = std::max(labelW, lw);
        valueW = std::max(valueW, g.MeasureText(text, rows[k].value, measured));
      }
    }
    const float lineH = 16.f, pad = 6.f;
    const float boxW = std::max(spanW, labelW + gap + valueW) + 2.f * pad, boxH = n * lineH + pad;
    // Beside the line, flipped to the left near the right edge, at the top of the plot.
    const float left = xp + 10.f + boxW <= plot.R ? xp + 10.f : xp - 10.f - boxW;
    const IRECT box(left, plot.T + 4.f, left + boxW, plot.T + 4.f + boxH);
    g.FillRoundRect(IColor(225, 24, 24, 28), box, 4.f);
    g.DrawRoundRect(toIColor(palette::grid), box, 4.f);
    for (int k = 0; k < n; k++)
    {
      IText t = text;
      t.mFGColor = toIColor(rows[k].colour);
      const float top = box.T + pad / 2.f + k * lineH;
      const IRECT row(box.L + pad, top, box.R - pad, top + lineH);
      g.DrawText(t, rows[k].label, row);
      if (rows[k].value[0] != '\0')
      {
        t.mAlign = EAlign::Far;
        g.DrawText(t, rows[k].value, row);
      }
    }
  }

  /** Fit: the stem fit at each frequency around 0 dB, blue below (part of the stems' content is in
      other stems), red above (content the mix lacks). Faded where the stems are too small a part of
      the mix for their fit to mean much (fitVisibility). For all the stems together it reads about
      the level difference; it's meant for checking one stem, or a few, against the mix. */
  void DrawFitView(IGraphics& g, const IRECT& legend, const IRECT& plot)
  {
    using detail::kSpectrumPoints;
    const auto& f = mFrame;
    const auto x = [&](std::size_t i) { return spectrumPointX(i, plot.L, plot.W()); };
    const auto y = [&](float db) { return plot.T + plot.H() * (kFitRangeDb - std::clamp(db, -kFitRangeDb, kFitRangeDb)) / (2.f * kFitRangeDb); };
    // How much each point counts: nothing where both are silent, faded where the stem is a small part.
    const auto weight = [&](std::size_t i) {
      if (detail::bothSilent(f, i))
        return 0.f;
      return fitVisibility(analysis::levelDeltaDb(f.stemsDb[i], f.refDb[i])) *
             detail::levelVisibility(std::max(f.stemsDb[i], f.refDb[i]));
    };

    // Grid: frequency, and the fit every 12 dB with 0 stronger.
    detail::drawFreqGrid(g, plot, mRECT.B);
    detail::drawValueAxis(g, plot, mRECT.L, kFitRangeDb, -kFitRangeDb, 12.f, y, true, true);

    const char* notice = detail::referenceNotice(f);
    if (!notice)
    {
      g.PathClipRegion(plot);
      const float y0 = y(0.f);
      for (std::size_t i = 0; i + 1 < kSpectrumPoints; i++)
      {
        const float w = std::min(weight(i), weight(i + 1));
        if (w <= 0.f)
          continue;
        const float x0 = x(i), x1 = x(i + 1), v0 = f.fitDb[i], v1 = f.fitDb[i + 1];
        // Fill between 0 and the curve, split where it crosses 0 so each part takes its own colour.
        const auto fill = [&](float xa, float va, float xb, float vb) {
          const Rgba hue = (va + vb) > 0.f ? palette::bandLouder : palette::bandQuieter;
          IColor c = toIColor(hue);
          c.A = static_cast<int>(c.A * w);
          g.PathClear();
          g.PathMoveTo(xa, y0);
          g.PathLineTo(xa, y(va));
          g.PathLineTo(xb, y(vb));
          g.PathLineTo(xb, y0);
          g.PathClose();
          g.PathFill(c);
        };
        if ((v0 > 0.f) != (v1 > 0.f) && v0 != v1)
        {
          const float t = v0 / (v0 - v1);
          const float xc = x0 + t * (x1 - x0);
          fill(x0, v0, xc, 0.f);
          fill(xc, 0.f, x1, v1);
        }
        else
          fill(x0, v0, x1, v1);
        IColor line = toIColor(palette::stemsLine);
        line.A = static_cast<int>(255.f * w);
        g.DrawLine(line, x0, y(v0), x1, y(v1), nullptr, 1.5f);
      }
      g.PathClipRegion();
    }

    using Item = detail::LegendItem;
    detail::drawLegend(g, legend, {Item{Item::Kind::Fill, palette::bandQuieter, "Part is in other stems"},
                                   Item{Item::Kind::Fill, palette::bandLouder, "Not in the mix"}});
    detail::drawNotice(g, plot, notice);

    if (mHover && !notice)
    {
      const std::size_t i = spectrumPointAtX(mHoverX, plot.L, plot.W());
      const float xp = spectrumPointX(i, plot.L, plot.W());
      HoverRows rows = BeginHover(g, plot, i);
      if (detail::bothSilent(f, i))
        rows.add(palette::gridLabel, "Both silent");
      else
      {
        const float share = analysis::levelDeltaDb(f.stemsDb[i], f.refDb[i]);
        rows.add(palette::stemsLine, "Level:", "%+.1f dB", share);
        if (fitVisibility(share) <= 0.f)
          rows.add(palette::gridLabel, "Too small a part to judge");
        else
        {
          const float fit = f.fitDb[i];
          rows.add(detail::signedColour(fit, 0.05f), "Fit:", std::fabs(fit) >= analysis::kFitLimitDb ? "%+.0f dB or more" : "%+.1f dB", fit);
          g.FillCircle(toIColor(palette::stemsLine), xp, y(fit), 3.f);
        }
      }
      DrawReadoutBox(g, plot, xp, rows);
    }
  }

  bool mHover = false; // the mouse is over the plot
  float mHoverX = 0.f;
};

// ---------------------------------------------------------------------------------------------

#ifdef IGRAPHICS_NANOVG

class DeltaHistoryControl : public IControl, public ICaptureView
{
public:
  /** Columns of history, one per analysis frame: about 8-9 s at any sample rate. */
  static constexpr int kColumns = 384;
  static constexpr int kRows = static_cast<int>(analysis::kSpectrumPoints);

  DeltaHistoryControl(const IRECT& bounds, int modeParamIdx)
  : IControl(bounds, modeParamIdx)
  , mHistory(kColumns, EmptyFrame())
  , mPixels(kColumns * kRows * 4, 0)
  , mCapturePixels(kColumns * kRows * 4, 0)
  {
    SetIgnoreMouse(true);
    RecolorAll();
  }

  ~DeltaHistoryControl() override
  {
    // IGraphicsNanoVG removes all controls before it deletes its context, so the context is still valid here.
    if (mImage > 0 && mVG)
      nvgDeleteImage(mVG, mImage);
    if (mCaptureImage > 0 && mVG)
      nvgDeleteImage(mVG, mCaptureImage);
  }

  void ClearLive() override
  {
    std::fill(mHistory.begin(), mHistory.end(), EmptyFrame());
    mWriteCol = 0;
    RecolorAll();
  }

  void OnMsgFromDelegate(int msgTag, int dataSize, const void* pData) override
  {
    const int col = mWriteCol;
    if (!detail::readFrame(msgTag, dataSize, pData, mHistory[static_cast<std::size_t>(col)]))
      return;

    const auto& f = mHistory[static_cast<std::size_t>(col)];
    if (f.hopSeconds > 0.f)
      mHopSeconds = f.hopSeconds;

    RecolorColumn(col);
    mWriteCol = (mWriteCol + 1) % kColumns;
    mPixelsDirty = true;
    if (!mCaptureMode)
      SetDirty(false);
  }

  /** Capture mode: the kColumns frames centred on the cursor, from the capture. Live columns keep
      being recorded in the background, so returning to live shows recent history. */
  void SetCaptureView(const CaptureViewState* state) override
  {
    mCaptureMode = state != nullptr && state->capture != nullptr;
    if (mCaptureMode)
    {
      mCapture = state->capture;
      mCaptureCursor = state->cursor;
      RebuildCapturePixels();
    }
    else
    {
      mCapture.reset();
    }
    SetDirty(false);
  }

  /** Phase mode (the Phase tab) shows phase deviation instead of the level/residual delta. */
  void SetPhaseMode(bool phase)
  {
    if (phase == mPhaseMode)
      return;
    mPhaseMode = phase;
    RecolorAll();
    if (mCaptureMode)
      RebuildCapturePixels();
  }

  void SetValueFromDelegate(double value, int valIdx = 0) override
  {
    const DeltaView was = detail::deltaView(GetValue());
    IControl::SetValueFromDelegate(value, valIdx);
    if (detail::deltaView(GetValue()) != was)
    {
      RecolorAll();
      if (mCaptureMode)
        RebuildCapturePixels();
    }
  }

  void Draw(IGraphics& g) override
  {
    g.FillRect(toIColor(palette::background), mRECT);

    const IRECT strip = detail::stripRect(mRECT);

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

    if (mCaptureMode && mVG)
    {
      if (mCaptureImage <= 0)
        mCaptureImage = nvgCreateImageRGBA(mVG, kColumns, kRows, NVG_IMAGE_NEAREST, mCapturePixels.data());
      else if (mCapturePixelsDirty)
        nvgUpdateImage(mVG, mCaptureImage, mCapturePixels.data());
      mCapturePixelsDirty = false;

      // Not a ring: column 0 is the oldest frame shown. The cursor sits on the centre column.
      nvgBeginPath(mVG);
      nvgRect(mVG, strip.L, strip.T, strip.W(), strip.H());
      nvgFillPaint(mVG, nvgImagePattern(mVG, strip.L, strip.T, strip.W(), strip.H(), 0.f, mCaptureImage, 1.f));
      nvgFill(mVG);
      const float colW = strip.W() / static_cast<float>(kColumns);
      const float xc = strip.L + colW * (static_cast<float>(kColumns / 2) + 0.5f);
      detail::drawCursorLine(g, xc, strip.T, strip.B, 1.5f);
    }
    else if (mImage > 0)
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
    DrawLegend(g, detail::stripLegendRect(mRECT));
  }

private:
  static std::size_t Index(int col, int row) { return static_cast<std::size_t>(row) * kColumns + static_cast<std::size_t>(col); }

  /** A column with nothing recorded: drawn as background. */
  static analysis::DisplayFrame EmptyFrame()
  {
    analysis::DisplayFrame f;
    f.refPresent = false;
    return f;
  }

  static void WritePixel(std::uint8_t* px, Rgba c)
  {
    px[0] = c.r;
    px[1] = c.g;
    px[2] = c.b;
    px[3] = 255;
  }

  enum class Mode { Level, Residual, Phase, Fit };
  Mode CurrentMode() const
  {
    if (mPhaseMode)
      return Mode::Phase;
    switch (detail::deltaView(GetValue()))
    {
      case DeltaView::Residual: return Mode::Residual;
      case DeltaView::Fit: return Mode::Fit;
      case DeltaView::Level: break;
    }
    return Mode::Level;
  }

  /** Colour of display point `p` of a frame in `mode`: the one place a history cell's colour is decided. */
  static Rgba CellColor(const analysis::DisplayFrame& f, std::size_t p, Mode mode)
  {
    if (!f.refPresent)
      return palette::background;
    const float level = std::max(f.stemsDb[p], f.refDb[p]);
    switch (mode)
    {
      case Mode::Phase: return phaseColor(analysis::phaseDeviationDeg(f.phaseDeg[p]), f.coherence[p], level);
      case Mode::Residual: return residualColor(analysis::residualRelativeDb(f.residualDb[p], f.stemsDb[p], f.refDb[p]), level);
      case Mode::Fit: return fitColor(f.fitDb[p], analysis::levelDeltaDb(f.stemsDb[p], f.refDb[p]), level);
      case Mode::Level: break;
    }
    return deltaColor(analysis::levelDeltaDb(f.stemsDb[p], f.refDb[p]), level);
  }

  /** Colours one column of `pixels` from `f`; the top row is the highest frequency. */
  static void ColorColumn(std::vector<std::uint8_t>& pixels, int col, const analysis::DisplayFrame* f, Mode mode)
  {
    for (int r = 0; r < kRows; r++)
      WritePixel(&pixels[Index(col, r) * 4], f ? CellColor(*f, static_cast<std::size_t>(kRows - 1 - r), mode) : palette::background);
  }

  void RecolorColumn(int col) { ColorColumn(mPixels, col, &mHistory[static_cast<std::size_t>(col)], CurrentMode()); }

  void RebuildCapturePixels()
  {
    if (!mCapture)
      return;
    const Mode mode = CurrentMode();
    const auto& frames = mCapture->frames();
    const long long centre = mCapture->frameIndexAt(mCaptureCursor);
    for (int col = 0; col < kColumns; col++)
    {
      const long long k = centre - kColumns / 2 + col;
      const bool inside = centre >= 0 && k >= 0 && k < static_cast<long long>(frames.size());
      ColorColumn(mCapturePixels, col, inside ? &frames[static_cast<std::size_t>(k)] : nullptr, mode);
    }
    mCapturePixelsDirty = true;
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
    const IText label = detail::labelText(EAlign::Far, EVAlign::Middle);
    const IColor gridColor = toIColor(palette::grid);
    char buf[16];
    for (double hz : {100., 1000., 10000.})
    {
      const float yp = strip.B - strip.H() * detail::logFreqPos(hz);
      g.DrawLine(gridColor, strip.L, yp, strip.R, yp);
      g.DrawText(label, detail::freqLabel(hz, buf, sizeof(buf)), IRECT(mRECT.L, yp - 7.f, strip.L - 5.f, yp + 7.f));
    }

    const double span = static_cast<double>(kColumns) * (mCaptureMode && mCapture ? mCapture->hopSize() / mCapture->sampleRate() : mHopSeconds);
    if (mCaptureMode)
      std::snprintf(buf, sizeof(buf), "-%.1f s", span / 2.0);
    else
      std::snprintf(buf, sizeof(buf), "-%.1f s", span);
    g.DrawText(detail::labelText(EAlign::Near, EVAlign::Top), buf, IRECT(strip.L, strip.B + 3.f, strip.L + 60.f, mRECT.B));
    char right[16];
    std::snprintf(right, sizeof(right), "+%.1f s", span / 2.0);
    g.DrawText(detail::labelText(EAlign::Far, EVAlign::Top), mCaptureMode ? right : "now", IRECT(strip.R - 60.f, strip.B + 3.f, strip.R, mRECT.B));
  }

  void DrawLegend(IGraphics& g, const IRECT& area)
  {
    const Mode mode = CurrentMode();
    const IRECT bar = area.GetFromLeft(12.f);
    const int steps = 48;
    for (int i = 0; i < steps; i++)
    {
      const float t = 1.f - (static_cast<float>(i) + 0.5f) / static_cast<float>(steps); // 1 at the top
      Rgba c;
      switch (mode)
      {
        case Mode::Phase: c = phaseColor(kPhaseRangeDeg * t, 1.f, 0.f); break;
        case Mode::Residual: c = residualColor(-kResidualRangeDb * (1.f - t), 0.f); break;
        case Mode::Fit: c = fitColor(kDeltaRangeDb * (2.f * t - 1.f), 0.f, 0.f); break;
        case Mode::Level: c = deltaColor(kDeltaRangeDb * (2.f * t - 1.f), 0.f); break;
      }
      g.FillRect(toIColor(c), bar.SubRectVertical(steps, i));
    }

    const IText text = detail::labelText(EAlign::Near, EVAlign::Middle);
    const IRECT labels = area.GetReducedFromLeft(16.f);
    const char* top = mode == Mode::Phase ? "90\xC2\xB0+" : mode == Mode::Residual ? "0 dB" : "+12"; // \xC2\xB0 = UTF-8 degree sign
    const char* mid = mode == Mode::Phase ? "45\xC2\xB0" : mode == Mode::Residual ? "null" : "0";
    const char* bottom = mode == Mode::Phase ? "0\xC2\xB0" : mode == Mode::Residual ? "-48" : "-12";
    g.DrawText(text, top, labels.GetFromTop(14.f));
    g.DrawText(text, mid, labels.GetCentredInside(labels.W(), 14.f));
    g.DrawText(text, bottom, labels.GetFromBottom(14.f));
  }

  int mWriteCol = 0;
  float mHopSeconds = static_cast<float>(analysis::SpectrumAnalyzer::kReferenceFftSize / analysis::SpectrumAnalyzer::kOverlap /
                                         analysis::SpectrumAnalyzer::kReferenceSampleRate);
  std::vector<analysis::DisplayFrame> mHistory; // one frame per column, a ring written at mWriteCol
  bool mPhaseMode = false;
  std::vector<std::uint8_t> mPixels; // RGBA, row-major (kRows x kColumns), top row = highest frequency
  bool mPixelsDirty = true;

  NVGcontext* mVG = nullptr;
  int mImage = 0;

  bool mCaptureMode = false;
  std::shared_ptr<const analysis::CaptureAnalysis> mCapture;
  long long mCaptureCursor = 0;
  std::vector<std::uint8_t> mCapturePixels; // RGBA, same layout, column 0 = oldest frame shown
  bool mCapturePixelsDirty = true;
  int mCaptureImage = 0;
};

#endif // IGRAPHICS_NANOVG
} // namespace sane::ui

#pragma once

// SANE's spectrum views:
//   SpectrumOverlayControl - live spectra, with a legend naming the inputs: reference (sidechain)
//                            as a gray fill, stems (main input) as a yellow line, and
//                            the gap between them filled red (stems louder) or blue (stems quieter).
//                            In residual mode the gap is replaced by the null residual's spectrum.
//                            Hovering shows the values at the display point under the mouse.
//   DeltaHistoryControl    - the delta over the last few seconds, time x log frequency.
//
// Both are fed DisplayFrames from SANE::OnIdle via SendControlMsgFromDelegate and are linked to
// kParamDeltaMode (read-only) so they follow the Level/Residual switch.

#include "IControl.h"
#include "dsp/analysis/SpectrumAnalyzer.h"
#include "ui/CaptureView.h"
#include "ui/ColorMaps.h"
#include "ui/SpectrumGeometry.h"

#ifdef IGRAPHICS_NANOVG
#include "nanovg.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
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

inline IText labelText(EAlign align, EVAlign valign) { return IText(11.f, toIColor(palette::gridLabel), "Roboto-Regular", align, valign); }

/** Vertical log-frequency grid lines across `plot`, labelled below it (down to `labelBottom`). */
inline void drawFreqGrid(IGraphics& g, const IRECT& plot, float labelBottom)
{
  const IColor gridColor = toIColor(palette::grid);
  const IText hzText = labelText(EAlign::Center, EVAlign::Top);
  char buf[16];
  for (double hz : kGridFreqs)
  {
    const float xp = plot.L + plot.W() * logFreqPos(hz);
    g.DrawLine(gridColor, xp, plot.T, xp, plot.B);
    g.DrawText(hzText, freqLabel(hz, buf, sizeof(buf)), IRECT(xp - 20.f, plot.B + 3.f, xp + 20.f, labelBottom));
  }
}

/** Fills between a stems curve and a reference curve: red where the stems are louder, blue where
    quieter (per analysis::levelDeltaDb, so gated points draw nothing). Each colour is one path of
    quads; a segment whose delta changes sign is split at the crossing.
    x(i): position of point i. stems(i), ref(i): levels in dB. y(dB): vertical position. */
template <typename X, typename S, typename R, typename Y>
void fillDeltaBand(IGraphics& g, std::size_t count, X x, S stems, R ref, Y y)
{
  for (int pass = 0; pass < 2; pass++)
  {
    const bool louder = pass == 0;
    bool any = false;
    g.PathClear();
    for (std::size_t i = 0; i + 1 < count; i++)
    {
      const float r0 = ref(i), r1 = ref(i + 1);
      const float d0 = analysis::levelDeltaDb(stems(i), r0);
      const float d1 = analysis::levelDeltaDb(stems(i + 1), r1);
      // Gated points draw no band: use the reference line for the stems there.
      const float s0 = d0 == 0.f ? r0 : stems(i);
      const float s1 = d1 == 0.f ? r1 : stems(i + 1);
      const float x0 = x(i), x1 = x(i + 1);

      const bool in0 = louder ? d0 > 0.f : d0 < 0.f;
      const bool in1 = louder ? d1 > 0.f : d1 < 0.f;
      if (!in0 && !in1)
        continue;
      any = true;

      if (in0 && in1)
      {
        g.PathMoveTo(x0, y(r0));
        g.PathLineTo(x0, y(s0));
        g.PathLineTo(x1, y(s1));
        g.PathLineTo(x1, y(r1));
        g.PathClose();
      }
      else
      {
        // Crossing at t along the segment, where the delta passes through zero.
        const float t = d0 / (d0 - d1);
        const float xc = x0 + (x1 - x0) * t;
        const float yc = y(r0 + (r1 - r0) * t);
        if (in0)
        {
          g.PathMoveTo(x0, y(r0));
          g.PathLineTo(x0, y(s0));
          g.PathLineTo(xc, yc);
        }
        else
        {
          g.PathMoveTo(xc, yc);
          g.PathLineTo(x1, y(s1));
          g.PathLineTo(x1, y(r1));
        }
        g.PathClose();
      }
    }
    if (any)
      g.PathFill(toIColor(louder ? palette::bandLouder : palette::bandQuieter));
  }
}

/** Fills under a curve down to `bottom`. */
template <typename X, typename V, typename Y>
void fillUnder(IGraphics& g, std::size_t count, float bottom, X x, V value, Y y, Rgba color)
{
  g.PathClear();
  g.PathMoveTo(x(0), bottom);
  for (std::size_t i = 0; i < count; i++)
    g.PathLineTo(x(i), y(value(i)));
  g.PathLineTo(x(count - 1), bottom);
  g.PathClose();
  g.PathFill(toIColor(color));
}

template <typename X, typename V, typename Y>
void strokeCurve(IGraphics& g, std::size_t count, X x, V value, Y y, Rgba color, float thickness)
{
  g.PathClear();
  g.PathMoveTo(x(0), y(value(0)));
  for (std::size_t i = 1; i < count; i++)
    g.PathLineTo(x(i), y(value(i)));
  g.PathStroke(toIColor(color), thickness, IStrokeOptions());
}

/** Legend labels for the two inputs: what each signal should be, and where SANE receives it. They
    match the bus names SANE gives the host (SANE::GetBusName), so they read the same in any DAW. */
inline constexpr const char* kLegendReference = "Reference (sidechain)";
inline constexpr const char* kLegendStems = "Stems (main input)";

struct LegendItem
{
  enum class Kind { Fill, Line };
  Kind kind;
  Rgba colour;
  const char* label;
  Rgba outline{0, 0, 0, 0}; ///< Fill only: drawn around the swatch when not transparent
};

/** Draws swatch + label items left to right from area.L, vertically centred. Returns the x after the last item. */
inline float drawLegend(IGraphics& g, const IRECT& area, std::initializer_list<LegendItem> items)
{
  const IText text = labelText(EAlign::Near, EVAlign::Middle);
  float x = area.L;
  for (const auto& item : items)
  {
    const IRECT swatch(x, area.MH() - 4.f, x + 14.f, area.MH() + 4.f);
    if (item.kind == LegendItem::Kind::Fill)
    {
      g.FillRect(toIColor(item.colour), swatch);
      if (item.outline.a > 0)
        g.DrawRect(toIColor(item.outline), swatch);
    }
    else
      g.DrawLine(toIColor(item.colour), swatch.L, swatch.MH(), swatch.R, swatch.MH(), nullptr, 2.f);
    x = swatch.R + 5.f;
    IRECT measured;
    const float w = g.MeasureText(text, item.label, measured);
    g.DrawText(text, item.label, IRECT(x, area.T, x + w + 2.f, area.B));
    x += w + 16.f;
  }
  return x;
}

/** Why the comparison can't be shown, or nullptr: no sidechain, or a silent reference with live stems. */
inline const char* referenceNotice(bool refPresent, float refPeakDb, float stemsPeakDb)
{
  if (!refPresent)
    return "No reference connected: route the reference mix to SANE's sidechain input";
  if (refPeakDb < analysis::kDeltaGateDb && stemsPeakDb >= analysis::kDeltaGateDb)
    return "Reference input is silent";
  return nullptr;
}

inline const char* referenceNotice(const DisplayFrame& f)
{
  return referenceNotice(f.refPresent, *std::max_element(f.refDb.begin(), f.refDb.end()),
                         *std::max_element(f.stemsDb.begin(), f.stemsDb.end()));
}

inline void drawNotice(IGraphics& g, const IRECT& plot, const char* notice)
{
  if (notice)
    g.DrawText(IText(15.f, toIColor(palette::gridLabel), "Roboto-Regular"), notice, plot.GetFromTop(40.f));
}
} // namespace detail

// ---------------------------------------------------------------------------------------------

class SpectrumOverlayControl : public IControl, public ICaptureView
{
public:
  static constexpr float kTopDb = 6.f;
  static constexpr float kBottomDb = -96.f;

  SpectrumOverlayControl(const IRECT& bounds, int modeParamIdx)
  : IControl(bounds, modeParamIdx)
  {
    // Takes the mouse only for the hover readout; clicks do nothing.
    mFrame.stemsDb.fill(analysis::kSpectrumFloorDb);
    mFrame.refDb.fill(analysis::kSpectrumFloorDb);
    mFrame.residualDb.fill(analysis::kSpectrumFloorDb);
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
    const IRECT legend = mRECT.GetFromTop(18.f).GetReducedFromLeft(34.f);
    const IRECT plot = PlotRect();
    DrawGrid(g, plot);

    const auto x = [&](std::size_t i) { return spectrumPointX(i, plot.L, plot.W()); };
    const auto y = [&](float db) { return spectrumLevelY(db, plot.T, plot.H(), kTopDb, kBottomDb); };
    const bool residualMode = GetValue() > 0.5;
    const auto& f = mFrame;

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
    const Item reference{Item::Kind::Fill, palette::referenceFill, detail::kLegendReference, palette::referenceLine};
    const Item stemsItem{Item::Kind::Line, palette::stemsLine, detail::kLegendStems};
    if (residualMode)
      detail::drawLegend(g, legend, {reference, stemsItem, Item{Item::Kind::Fill, palette::residualFill, "Null residual (stems - reference)"}});
    else
      detail::drawLegend(g, legend, {reference, stemsItem});

    const char* notice = detail::referenceNotice(f);
    detail::drawNotice(g, plot, notice);
    if (mHover)
      DrawHover(g, plot, residualMode);
  }

private:
  IRECT PlotRect() const { return mRECT.GetReducedFromLeft(34.f).GetReducedFromBottom(18.f).GetReducedFromTop(22.f).GetReducedFromRight(4.f); }

  /** Hover readout: a line at the display point under the mouse, a dot on each curve there, and a box
      with that point's frequency and the values drawn at it (the smoothed display values). */
  void DrawHover(IGraphics& g, const IRECT& plot, bool residualMode)
  {
    const auto& f = mFrame;
    const std::size_t i = spectrumPointAtX(mHoverX, plot.L, plot.W());
    const float xp = spectrumPointX(i, plot.L, plot.W());
    const auto y = [&](float db) { return spectrumLevelY(db, plot.T, plot.H(), kTopDb, kBottomDb); };
    const float stems = f.stemsDb[i], ref = f.refDb[i];
    const bool silent = stems < analysis::kDeltaGateDb && ref < analysis::kDeltaGateDb;

    g.DrawLine(IColor(140, 255, 255, 255), xp, plot.T, xp, plot.B);
    if (f.refPresent)
      g.FillCircle(toIColor(palette::referenceLine), xp, y(ref), 3.f);
    g.FillCircle(toIColor(palette::stemsLine), xp, y(stems), 3.f);

    // Rows of the box: a label on the left and, where there is one, a value right-aligned in a
    // column, so the numbers line up. Rows without a value (the frequency, notices) span the box.
    struct Row
    {
      char label[32];
      char value[32];
      Rgba colour;
    };
    Row rows[5];
    int n = 0;
    const auto add = [&](Rgba colour, const char* label, const char* fmt = "", double v = 0.0) {
      std::snprintf(rows[n].label, sizeof(rows[n].label), "%s", label);
      std::snprintf(rows[n].value, sizeof(rows[n].value), fmt, v);
      rows[n++].colour = colour;
    };
    const double hz = analysis::spectrumPointHz(i);
    char freq[32];
    if (hz >= 1000.0)
      std::snprintf(freq, sizeof(freq), "%.2f kHz", hz / 1000.0);
    else
      std::snprintf(freq, sizeof(freq), "%.0f Hz", hz);
    add(palette::gridLabel, freq);
    if (f.refPresent)
      add(palette::referenceLine, "Reference:", "%.1f dB", ref);
    add(palette::stemsLine, "Stems:", "%.1f dB", stems);
    if (!f.refPresent)
      add(palette::gridLabel, "No reference");
    else if (silent)
      add(palette::gridLabel, "Both silent");
    else if (residualMode)
      add(palette::historyResidual, "Residual:", "%.1f dB", analysis::residualRelativeDb(f.residualDb[i], stems, ref));
    else
    {
      // Stems minus reference, signed. Anything that rounds to 0.0 shows as an unsigned, gray 0.0
      // (no "-0.0"); otherwise red when the stems are louder, blue when quieter.
      const float d = analysis::levelDeltaDb(stems, ref);
      if (std::fabs(d) < 0.05f)
        add(palette::gridLabel, "Diff:", "0.0 dB");
      else
        add(d > 0.f ? palette::historyLouder : palette::historyQuieter, "Diff:", "%+.1f dB", d);
    }

    const IText text(12.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Middle);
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

  void DrawGrid(IGraphics& g, const IRECT& plot)
  {
    detail::drawFreqGrid(g, plot, mRECT.B);

    const IColor gridColor = toIColor(palette::grid);
    const IText dbText = detail::labelText(EAlign::Far, EVAlign::Middle);
    char buf[16];
    for (float db = 0.f; db >= kBottomDb; db -= 12.f)
    {
      const float yp = spectrumLevelY(db, plot.T, plot.H(), kTopDb, kBottomDb);
      g.DrawLine(gridColor, plot.L, yp, plot.R, yp);
      std::snprintf(buf, sizeof(buf), "%.0f", db);
      g.DrawText(dbText, buf, IRECT(mRECT.L, yp - 7.f, plot.L - 5.f, yp + 7.f));
    }
  }

  analysis::DisplayFrame mFrame;
  bool mCaptureMode = false;
  bool mHover = false;  // the mouse is over the plot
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
  , mLevelDelta(kColumns * kRows, 0.f)
  , mResidualRel(kColumns * kRows, analysis::kSpectrumFloorDb)
  , mLevel(kColumns * kRows, -200.f)
  , mPhaseDev(kColumns * kRows, 0.f)
  , mCoherence(kColumns * kRows, 0.f)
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
        mPhaseDev[idx] = analysis::phaseDeviationDeg(f.phaseDeg[p]);
        mCoherence[idx] = f.coherence[p];
      }
      else
      {
        mLevelDelta[idx] = 0.f;
        mResidualRel[idx] = analysis::kSpectrumFloorDb;
        mLevel[idx] = -200.f;
        mPhaseDev[idx] = 0.f;
        mCoherence[idx] = 0.f;
      }
    }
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
    const bool wasResidual = ResidualMode();
    IControl::SetValueFromDelegate(value, valIdx);
    if (ResidualMode() != wasResidual)
    {
      RecolorAll();
      if (mCaptureMode)
        RebuildCapturePixels();
    }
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
      g.DrawLine(COLOR_WHITE, xc, strip.T, xc, strip.B, nullptr, 1.5f);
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
    DrawLegend(g, legend.GetReducedFromBottom(18.f).GetReducedFromTop(4.f));
  }

private:
  static std::size_t Index(int col, int row) { return static_cast<std::size_t>(row) * kColumns + static_cast<std::size_t>(col); }

  bool ResidualMode() const { return GetValue() > 0.5; }

  enum class Mode { Level, Residual, Phase };
  Mode CurrentMode() const { return mPhaseMode ? Mode::Phase : ResidualMode() ? Mode::Residual : Mode::Level; }

  void RecolorColumn(int col)
  {
    const Mode mode = CurrentMode();
    for (int r = 0; r < kRows; r++)
    {
      const std::size_t idx = Index(col, r);
      const Rgba c = mode == Mode::Phase      ? phaseColor(mPhaseDev[idx], mCoherence[idx], mLevel[idx])
                     : mode == Mode::Residual ? residualColor(mResidualRel[idx], mLevel[idx])
                                              : deltaColor(mLevelDelta[idx], mLevel[idx]);
      std::uint8_t* px = &mPixels[idx * 4];
      px[0] = c.r;
      px[1] = c.g;
      px[2] = c.b;
      px[3] = 255;
    }
  }

  /** Colour of display point `p` of a frame in the current mode (used for capture columns). */
  Rgba FrameCellColor(const analysis::DisplayFrame& f, std::size_t p) const
  {
    if (!f.refPresent)
      return palette::background;
    const float level = std::max(f.stemsDb[p], f.refDb[p]);
    switch (CurrentMode())
    {
      case Mode::Phase: return phaseColor(analysis::phaseDeviationDeg(f.phaseDeg[p]), f.coherence[p], level);
      case Mode::Residual: return residualColor(analysis::residualRelativeDb(f.residualDb[p], f.stemsDb[p], f.refDb[p]), level);
      case Mode::Level: break;
    }
    return deltaColor(analysis::levelDeltaDb(f.stemsDb[p], f.refDb[p]), level);
  }

  void RebuildCapturePixels()
  {
    if (!mCapture)
      return;
    const auto& frames = mCapture->frames();
    const long long centre = mCapture->frameIndexAt(mCaptureCursor);
    for (int col = 0; col < kColumns; col++)
    {
      const long long k = centre - kColumns / 2 + col;
      const bool inside = centre >= 0 && k >= 0 && k < static_cast<long long>(frames.size());
      for (int r = 0; r < kRows; r++)
      {
        const Rgba c = inside ? FrameCellColor(frames[static_cast<std::size_t>(k)], static_cast<std::size_t>(kRows - 1 - r)) : palette::background;
        std::uint8_t* px = &mCapturePixels[Index(col, r) * 4];
        px[0] = c.r;
        px[1] = c.g;
        px[2] = c.b;
        px[3] = 255;
      }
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
    const IText label(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Far, EVAlign::Middle);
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
    const IText timeText(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Top);
    g.DrawText(timeText, buf, IRECT(strip.L, strip.B + 3.f, strip.L + 60.f, mRECT.B));
    char right[16];
    std::snprintf(right, sizeof(right), "+%.1f s", span / 2.0);
    g.DrawText(IText(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Far, EVAlign::Top), mCaptureMode ? right : "now",
               IRECT(strip.R - 60.f, strip.B + 3.f, strip.R, mRECT.B));
  }

  void DrawLegend(IGraphics& g, const IRECT& area)
  {
    const Mode mode = CurrentMode();
    const IRECT bar = area.GetFromLeft(12.f);
    const int steps = 48;
    for (int i = 0; i < steps; i++)
    {
      const float t = 1.f - (static_cast<float>(i) + 0.5f) / static_cast<float>(steps); // 1 at the top
      const Rgba c = mode == Mode::Phase      ? phaseColor(kPhaseRangeDeg * t, 1.f, 0.f)
                     : mode == Mode::Residual ? residualColor(-kResidualRangeDb * (1.f - t), 0.f)
                                              : deltaColor(kDeltaRangeDb * (2.f * t - 1.f), 0.f);
      g.FillRect(toIColor(c), bar.SubRectVertical(steps, i));
    }

    const IText text(11.f, toIColor(palette::gridLabel), "Roboto-Regular", EAlign::Near, EVAlign::Middle);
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
  std::vector<float> mLevelDelta, mResidualRel, mLevel, mPhaseDev, mCoherence; // per cell, row-major (kRows x kColumns)
  bool mPhaseMode = false;
  std::vector<std::uint8_t> mPixels;                    // RGBA, same layout
  bool mPixelsDirty = true;

  NVGcontext* mVG = nullptr;
  int mImage = 0;

  bool mCaptureMode = false;
  std::shared_ptr<const analysis::CaptureAnalysis> mCapture;
  long long mCaptureCursor = 0;
  std::vector<std::uint8_t> mCapturePixels; // RGBA, kRows x kColumns, column 0 = oldest frame shown
  bool mCapturePixelsDirty = true;
  int mCaptureImage = 0;
};

#endif // IGRAPHICS_NANOVG
} // namespace sane::ui
